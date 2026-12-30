#include "HostKit.h"

namespace selecta::host
{
using juce::String;

bool isLayoutOk (const juce::AudioProcessor::BusesLayout& l)
{
    if (l.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) return false;
    for (int i = 1; i < l.outputBuses.size(); ++i)
        if (! l.outputBuses[i].isDisabled() && l.outputBuses[i] != juce::AudioChannelSet::stereo()) return false;
    return true;
}
uint32_t enabledOutputs (const juce::AudioProcessor& p)
{
    uint32_t m = 1;
    for (int i = 1; i < std::min (p.getBusCount (false), kOutputs); ++i) if (auto* b = p.getBus (false, i); b != nullptr && b->isEnabled()) m |= 1u << i;
    return m;
}

void addControls (juce::AudioProcessorValueTreeState::ParameterLayout& layout, const std::vector<ControlSpec>& specs, int hint)
{
    for (const auto& c : specs)
    {
        const juce::ParameterID id { String::fromUTF8 (c.id.c_str()), hint };
        const auto name = String::fromUTF8 (c.name.c_str());
        if (c.kind == ControlSpec::Kind::Bool) layout.add (std::make_unique<juce::AudioParameterBool> (id, name, c.def > 0.5f));
        else if (c.kind == ControlSpec::Kind::Choice)
        {
            juce::StringArray items; for (auto& s : c.choices) items.add (String::fromUTF8 (s.c_str()));
            layout.add (std::make_unique<juce::AudioParameterChoice> (id, name, items, (int) c.def));
        }
        else
        {
            juce::NormalisableRange<float> r (c.min, c.max, c.step);
            if (c.centre > c.min) r.setSkewForCentre (c.centre);
            layout.add (std::make_unique<juce::AudioParameterFloat> (id, name, r, c.def, juce::AudioParameterFloatAttributes().withLabel (String::fromUTF8 (c.unit.c_str()))));
        }
    }
}

static auto into (juce::MidiBuffer& m)
{
    return [&m] (int at, uint8_t s, uint8_t a, uint8_t b) { const uint8_t d[] { s, a, b }; m.addEvent (d, 3, at); };
}
void writeMidi (SelectaOut& out, std::span<const LaneHit> hits, int n, juce::MidiBuffer& m) { out.process (hits, n, into (m)); }
void releaseMidi (SelectaOut& out, int offset, juce::MidiBuffer& m) { out.releaseAll (offset, into (m)); }

// ---------------------------------------------------------------------------------------------------------------
LearnBridge::LearnBridge (juce::AudioProcessorValueTreeState& s, const juce::StringArray& parameterIDs) : ids (parameterIDs), waiting ((size_t) parameterIDs.size())
{
    for (auto& id : ids) { params.push_back (s.getParameter (id)); jassert (params.back() != nullptr); }
    for (auto& w : waiting) w = std::nanf ("");
    kept.ensureSize (4096);
    startTimerHz (60);
}

void LearnBridge::process (juce::MidiBuffer& midi)
{
    if (midi.isEmpty()) return;
    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked()) return;
    kept.clear();
    for (const auto m : midi)
    {
        const bool used = m.numBytes == 3
            && map.handle (m.data[0], m.data[1], m.data[2],
                           [this] (int t) { const float w = waiting[(size_t) t].load(); return std::isnan (w) ? params[(size_t) t]->getValue() : w; },
                           [this] (int t, float v) { waiting[(size_t) t] = params[(size_t) t]->convertTo0to1 (params[(size_t) t]->convertFrom0to1 (v)); });
        if (! used) kept.addEvent (m.data, m.numBytes, m.samplePosition);
    }
    midi.swapWith (kept);
}

void LearnBridge::timerCallback()
{
    for (size_t i = 0; i < waiting.size(); ++i)
    {
        const float v = waiting[i].load();
        if (std::isnan (v)) continue;
        params[i]->beginChangeGesture(); params[i]->setValueNotifyingHost (v); params[i]->endChangeGesture();
        float expected = v; waiting[i].compare_exchange_strong (expected, std::nanf ("")); // keep it if a newer value arrived meanwhile
    }
    int n; bool l;
    { const juce::SpinLock::ScopedLockType sl (lock); n = map.count(); l = map.learning() >= 0; }
    if ((n != lastCount || l != lastLearning) && onChange) onChange();
    lastCount = n; lastLearning = l;
}
void LearnBridge::learn (const String& id, MidiLearn::Mode m) { if (const int i = indexOf (id); i >= 0) { const juce::SpinLock::ScopedLockType sl (lock); map.learn (i, m); } }
void LearnBridge::forget (const String& id) { const juce::SpinLock::ScopedLockType sl (lock); map.unbind (indexOf (id)); }
void LearnBridge::cancel() { const juce::SpinLock::ScopedLockType sl (lock); map.cancelLearn(); }
String LearnBridge::learning() const { const juce::SpinLock::ScopedLockType sl (lock); return map.learning() >= 0 ? ids[map.learning()] : String(); }

juce::ValueTree LearnBridge::toState() const
{
    juce::ValueTree t ("MidiLearn");
    std::vector<MidiLearn::Binding> all;
    { const juce::SpinLock::ScopedLockType sl (lock); const int n = map.count(); all.reserve (MidiLearn::kMax); for (int i = 0; i < n; ++i) all.push_back (map.binding (i)); }
    for (auto& b : all)
        t.appendChild (juce::ValueTree ("Map").setProperty ("id", ids[b.target], nullptr).setProperty ("ch", b.channel, nullptr).setProperty ("num", b.number, nullptr)
                           .setProperty ("note", b.isNote, nullptr).setProperty ("mode", (int) b.mode, nullptr).setProperty ("pickup", b.pickup, nullptr), nullptr);
    return t;
}
void LearnBridge::fromState (const juce::ValueTree& t)
{
    MidiLearn fresh;
    for (auto c : t)
        if (const int i = indexOf (c["id"].toString()); i >= 0) // a control this version doesn't have is skipped
            fresh.bind ({ (uint8_t) juce::jlimit (1, 16, (int) c["ch"]), (uint8_t) juce::jlimit (0, 127, (int) c["num"]), (bool) c["note"], i, (MidiLearn::Mode) juce::jlimit (0, 2, (int) c["mode"]), (bool) c.getProperty ("pickup", true) });
    const juce::SpinLock::ScopedLockType sl (lock);
    map = fresh;
}

// ---------------------------------------------------------------------------------------------------------------
juce::File writeClipFile (const std::vector<uint8_t>& midi, const String& name, const String& folder)
{
    const auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::File::createLegalFileName (folder)).getChildFile (juce::File::createLegalFileName (name) + ".mid");
    return f.getParentDirectory().createDirectory().wasOk() && f.replaceWithData (midi.data(), midi.size()) ? f : juce::File();
}
void DragOutButton::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || e.getDistanceFromDragStart() <= 6 || ! makeFile) return;
    dragging = true;
    if (const auto f = makeFile(); f.existsAsFile()) juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this);
}
void DragOutButton::mouseUp (const juce::MouseEvent& e)
{
    if (std::exchange (dragging, false)) setState (juce::Button::buttonNormal); else juce::TextButton::mouseUp (e);
}

// ---------------------------------------------------------------------------------------------------------------
juce::ValueTree toState (const SelectaOut& o, const OutputMap& m, const MuteGroups& g, int lanes)
{
    juce::ValueTree t ("Routing");
    t.setProperty ("version", 1, nullptr).setProperty ("duckOutput", m.duckOutput, nullptr).setProperty ("mutedGroups", (int) g.muted, nullptr);
    for (int i = 0; i < 8; ++i) t.setProperty ("group" + String (i + 1), (juce::int64) g.lanes[(size_t) i], nullptr);
    for (int i = 0; i < lanes; ++i)
    {
        const auto& r = o.routes[(size_t) i];
        t.appendChild (juce::ValueTree ("Lane").setProperty ("send", r.send, nullptr).setProperty ("internal", r.internal, nullptr).setProperty ("note", r.note, nullptr).setProperty ("ch", r.channel, nullptr)
                           .setProperty ("fixedVel", r.fixedVelocity, nullptr).setProperty ("velScale", r.velocityScale, nullptr).setProperty ("velOffset", r.velocityOffset, nullptr).setProperty ("out", (int) m.out[(size_t) i], nullptr), nullptr);
    }
    return t;
}
void fromState (const juce::ValueTree& t, SelectaOut& o, OutputMap& m, MuteGroups& g, int lanes)
{
    if (! t.isValid()) return;
    m.duckOutput = juce::jlimit (0, kOutputs - 1, (int) t["duckOutput"]);
    g.muted = (uint8_t) (int) t["mutedGroups"];
    for (int i = 0; i < 8; ++i) g.lanes[(size_t) i] = (uint32_t) (juce::int64) t.getProperty ("group" + String (i + 1), (juce::int64) g.lanes[(size_t) i]);
    for (int i = 0; i < std::min (lanes, t.getNumChildren()); ++i)
    {
        const auto c = t.getChild (i); LaneRoute r;
        r.send = c.getProperty ("send", true); r.internal = c.getProperty ("internal", true);
        r.note = juce::jlimit (0, 127, (int) c.getProperty ("note", 36)); r.channel = juce::jlimit (1, 16, (int) c.getProperty ("ch", 10));
        r.fixedVelocity = juce::jlimit (0, 127, (int) c["fixedVel"]); r.velocityScale = juce::jlimit (0.f, 2.f, (float) c.getProperty ("velScale", 1.0)); r.velocityOffset = juce::jlimit (-127, 127, (int) c["velOffset"]);
        o.routes[(size_t) i] = r;
        m.out[(size_t) i] = (uint8_t) juce::jlimit (0, kOutputs - 1, (int) c["out"]);
    }
}
juce::ValueTree toState (const ControlLane& c)
{
    juce::ValueTree t ("Recorded");
    std::vector<float> v; for (int i = 0; i < c.steps(); ++i) v.push_back (c.stored (i));
    return t.setProperty ("steps", juce::MemoryBlock (v.data(), v.size() * sizeof (float)), nullptr);
}
void fromState (const juce::ValueTree& t, ControlLane& c)
{
    if (const auto* b = t["steps"].getBinaryData())
    {
        std::vector<float> v (b->getSize() / sizeof (float));
        std::memcpy (v.data(), b->getData(), v.size() * sizeof (float));
        for (auto& x : v) if (! std::isnan (x)) x = juce::jlimit (0.f, 1.f, x);
        c.restore (v);
    }
}
} // namespace selecta::host
