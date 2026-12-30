#include "Demo.h"

namespace demo
{
using juce::String;

static ControlOptions controlOptions() { ControlOptions o; o.patterns = kPatterns; o.decay = false; return o; }
static juce::AudioProcessorValueTreeState::ParameterLayout layout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    std::vector<std::string> names; for (auto r : kRoles) names.push_back (roleName (r));
    host::addControls (l, performanceControls (controlOptions()));
    host::addControls (l, laneControls (names, controlOptions()));
    return l;
}

void Model::prepare()
{
    for (int i = 0; i < kPatterns; ++i) morphs[(size_t) i].build (patterns[(size_t) i], patterns[(size_t) ((i + 1) % kPatterns)], kRoles);
}

Model factoryModel()
{
    Model m;
    m.cycle = { kTicksBar, kTicksBar, kTicksBar, 5 * kTicks16, kTicksBar, kTicksBar, 7 * kPPQ }; // rim loops every 5 sixteenths, texture every 7 beats
    static const char* rows[kPatterns][kLanes] {
        { "x---x---x---x---", "----x-------x---", "--x---x---x---x-", "x--o-", "", "o-o-o-o-o-o-o-o-", "x---------------------------" },
        { "x---------x-----", "----x--o----x--o", "o-x-o-x-o-x-o-xx", "--x--", "", "--o---o---o---o-", "x---------------------------" },
        { "x--x--x---x-----", "----x-------x-o-", "x-xxx-x-x-xxx-x-", "x----", "-------------x-x", "", "" },
        { "x---x---x---x-x-", "----x-------x---", "--x---x---x---x-", "x--x-", "------x---------", "oooooooooooooooo", "" } };
    for (int p = 0; p < kPatterns; ++p)
        for (int l = 0; l < kLanes; ++l)
            for (int i = 0; rows[p][l][i] != 0; ++i)
                if (rows[p][l][i] != '-') m.patterns[(size_t) p].push_back ({ i * kTicks16, 0, l, rows[p][l][i] == 'x' ? 112.f : 48.f, kTicks16 / 2 });
    m.prepare();
    return m;
}

Processor::Processor() : AudioProcessor (host::makeBuses (BusesProperties())), params (*this, nullptr, "Params", layout())
{
    learn = std::make_unique<host::LearnBridge> (params, juce::StringArray { "morph", "hold", "latch", "pattern", "snapshot", "phraseLength" });
    for (int l = 0; l < kLanes; ++l) for (auto [k, n] : { std::pair { 0, "tune" }, { 1, "level" }, { 2, "pan" }, { 3, "mute" } })
        lanePar[(size_t) l][(size_t) k] = params.getRawParameterValue ("p" + String (l + 1) + "_" + n);
    applyDevice (Device::GeneralMidi, kRoles, routing.routes);
    routing.groups.byRole (kRoles);
    setRouting (routing);
    live.publish (std::make_unique<Model> (model()));
    hits.reserve (1024); barHits.reserve (2048);
}

void Processor::prepareToPlay (double rate, int maxBlock)
{
    sr = rate > 0 ? rate : 44100;
    midiOut.prepare (sr); duck.prepare (sr); duckBuf.assign ((size_t) std::max (1, maxBlock), 0);
    for (auto& v : voices) v.lane = -1;
    expectedTick = -1; wasPlaying = false;
}

// ---- edits: every one is undoable, and reaches the audio thread whole ------------------------------------------------
void Processor::adopt (std::shared_ptr<const Model> m) { live.publish (std::make_unique<Model> (*m)); }
void Processor::edit (const String& what, const std::function<void (Model&)>& change, const String& gesture)
{
    Model m = model(); change (m); m.prepare();
    history.commit (std::move (m), what.toStdString(), gesture.toStdString());
    adopt (history.now());
}
void Processor::setRouting (const Routing& r) { routing = r; liveRouting.publish (std::make_unique<Routing> (r)); }

void Processor::storeSnapshot (int slot)
{
    Model::Snapshot s; s.filled = true; s.morph = raw ("morph");
    for (int l = 0; l < kLanes; ++l) { s.level[(size_t) l] = lanePar[(size_t) l][1]->load(); if (lanePar[(size_t) l][3]->load() > 0.5f) s.mutedLanes |= 1u << l; }
    edit ("Store snapshot " + String (slot + 1), [&] (Model& m) { m.snapshots[(size_t) slot] = s; });
}

// ---- audio -------------------------------------------------------------------------------------------------------------
void Processor::processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = audio.getNumSamples();
    audio.clear();
    learn->process (midi);
    midi.clear();

    const Model* m = live.acquire();                              // always a whole model: no try-lock, no skipped block
    if (const auto* r = liveRouting.acquire(); r != nullptr && r != seenRouting) { midiOut.routes = r->routes; outs = r->outs; groups = r->groups; seenRouting = r; }
    if (m == nullptr || n == 0) return;

    double ppq = 0, bpm = 120; bool playing = false;
    if (auto* head = getPlayHead()) if (const auto pos = head->getPosition()) { playing = pos->getIsPlaying(); ppq = pos->getPpqPosition().orFallback (0); bpm = juce::jlimit (20.0, 400.0, pos->getBpm().orFallback (120)); }

    static constexpr int lengths[] { 0, 8, 16, 32 };
    lock.bars = lengths[juce::jlimit (0, 3, (int) raw ("phraseLength"))];
    lock.landing = raw ("landing") > 0.5f ? Landing::Cadence : Landing::Cut;
    const bool sendMidi = raw ("midiOut") > 0.5f;
    if (midiOut.enabled && ! sendMidi) host::releaseMidi (midiOut, 0, midi);
    midiOut.enabled = sendMidi; midiOut.internalSounds = raw ("internal") > 0.5f;
    hits.clear();

    const double samplesPerTick = sr * 60.0 / (bpm * kPPQ), start = ppq * kPPQ;
    if (playing)
    {
        const bool jumped = ! wasPlaying || std::abs (start - expectedTick) > 2.0;
        // A hit belongs to the block that holds its first sample. The small nudge absorbs the host's rounding.
        const int64_t t0 = (int64_t) std::ceil ((jumped ? start : expectedTick) - 1e-6), t1 = (int64_t) std::ceil (start + n / samplesPerTick - 1e-6);
        if (jumped)
        {
            host::releaseMidi (midiOut, 0, midi);
            capture.startTake(); barHits.clear(); kickGate.reset(); currentBar = floorDiv (t0, kTicksBar);
            pattern = askedPattern = (int) raw ("pattern"); snapshot = askedSnapshot = (int) raw ("snapshot");
            patternChange.cancel(); snapshotChange.cancel();
        }
        const auto at = (Quantize) juce::jlimit (0, 3, (int) raw ("changeAt"));
        if (const int p = (int) raw ("pattern"); p != askedPattern) { askedPattern = p; patternChange.request (p, at, t0, lock); }
        if (const int s = (int) raw ("snapshot"); s != askedSnapshot) { askedSnapshot = s; snapshotChange.request (s, at, t0, lock); }
        if (const bool down = raw ("hold") > 0.5f; down != holdCtl.isHeld()) { if (down) holdCtl.press (t0, lock); else holdCtl.release (t0, lock); }
        if (raw ("latch") > 0.5f) { if (holdCtl.isHeld()) holdCtl.latch(); } else if (holdCtl.isLatched() && ! holdCtl.isHeld()) holdCtl.cancel();

        // Split the block at bar lines, so changes and the kick's handover land exactly on them
        for (int64_t a = t0; a < t1;)
        {
            const int64_t b = std::min (t1, (floorDiv (a, kTicksBar) + 1) * kTicksBar);
            int64_t cut = b;
            if (patternChange.pending() && patternChange.dueAt() > a) cut = std::min (cut, patternChange.dueAt());
            if (snapshotChange.pending() && snapshotChange.dueAt() > a) cut = std::min (cut, snapshotChange.dueAt());
            patternChange.poll (a, a + 1, [&] (int v, int64_t) { pattern = juce::jlimit (0, kPatterns - 1, v); });
            snapshotChange.poll (a, a + 1, [&] (int v, int64_t) { snapshot = v; });
            if (floorDiv (a, kTicksBar) != currentBar) finishBar (a);
            playRange (*m, a, cut, start, samplesPerTick, n, bpm);
            a = cut;
        }
        capture.advance (t1);
        expectedTick = start + n / samplesPerTick;
    }
    else if (wasPlaying) host::releaseMidi (midiOut, 0, midi);
    wasPlaying = playing;

    std::sort (hits.begin(), hits.end(), [] (const LaneHit& x, const LaneHit& y) { return x.offset < y.offset; });
    host::writeMidi (midiOut, hits, n, midi);
    renderVoices (audio, n, host::enabledOutputs (*this));
}

void Processor::playRange (const Model& m, int64_t t0, int64_t t1, double start, double spt, int n, double bpm)
{
    const auto* snap = snapshot > 0 && m.snapshots[(size_t) (snapshot - 1)].filled ? &m.snapshots[(size_t) (snapshot - 1)] : nullptr;
    const float x = holdCtl.active (t0) ? 1.f : (snap != nullptr ? snap->morph : raw ("morph")) / 100.f; // Hold = the other pattern, for as long as you hold it
    const bool kickB = kickGate.update (t0, x);
    const auto& plan = m.morphs[(size_t) pattern].hits();
    for (int lane = 0; lane < kLanes; ++lane)
    {
        const auto& par = lanePar[(size_t) lane];
        const bool muted = ! groups.allows (lane) || (snap != nullptr ? ((snap->mutedLanes >> lane) & 1u) != 0 : par[3]->load() > 0.5f);
        const int64_t cycle = m.cycle[(size_t) lane];
        lock.segments<int64_t> (t0, t1, cycle, false, [&] (const PhraseLock::Segment<int64_t>& seg)
        {
            for (int64_t c = floorDiv (seg.localStart, cycle) * cycle; c < seg.localEnd; c += cycle)
                for (const auto& h : plan)
                {
                    const int64_t local = c + h.hit.tick;
                    if (h.hit.lane != lane || local < seg.localStart || local >= seg.localEnd) continue;
                    const float vel = MorphPlan::plays (h, x, kickB);
                    if (vel <= 0) continue;
                    const int64_t song = seg.songStart + local - seg.localStart;
                    const int at = juce::jlimit (0, n - 1, (int) std::lround (((double) song - start) * spt));
                    if (lane == 0) duck.trigger (at, vel);                       // ducks even when the kick is muted
                    if (muted || hits.size() == hits.capacity()) continue;
                    const LaneHit out { lane, at, vel, ticksToSeconds (h.hit.length, bpm) };
                    hits.push_back (out);
                    Hit played = h.hit; played.tick = song; played.velocity = vel;
                    capture.push (played);
                    if (barHits.size() < barHits.capacity()) barHits.push_back (played);
                    if (midiOut.playsInternally (lane))
                    {
                        auto& v = voices[(size_t) nextVoice]; nextVoice = (nextVoice + 1) % (int) voices.size();
                        v = {}; v.lane = lane; v.delay = at;
                        v.gain = vel / 127.f * (snap != nullptr ? snap->level[(size_t) lane] : par[1]->load());
                    }
                }
        });
    }
}

void Processor::finishBar (int64_t nextTick)
{
    const auto r = measureFloor (barHits, kRoles, currentBar * kTicksBar);
    if (const juce::SpinLock::ScopedTryLockType l (readingLock); l.isLocked())
    {
        reading = r;
        heardBar = lock.barInPhrase (currentBar * kTicksBar); heardBars = lock.on() ? lock.bars : 16; ++heardSerial;
    }
    barHits.clear();
    currentBar = floorDiv (nextTick, kTicksBar);
}

/** Stand-in sounds: decaying sines and noise. A product uses its own sampler here. */
void Processor::renderVoices (juce::AudioBuffer<float>& audio, int n, uint32_t outputs)
{
    static constexpr float hz[] { 52, 190, 0, 1700, 120, 0, 300 }, decay[] { .18f, .09f, .03f, .015f, .16f, .04f, .5f }, noisy[] { 0, .7f, 1, .1f, 0, 1, .4f }, vol[] { .9f, .5f, .25f, .3f, .5f, .15f, .12f };
    for (auto& v : voices)
    {
        if (v.lane < 0) continue;
        const auto l = (size_t) v.lane;
        auto out = getBusBuffer (audio, false, outs.outputFor (v.lane, outputs));
        const float pan = lanePar[l][2]->load(), gl = std::min (1.f, 1 - pan) * v.gain * vol[l], gr = std::min (1.f, 1 + pan) * v.gain * vol[l];
        const double tune = std::pow (2.0, lanePar[l][0]->load() / 12.0), dec = std::exp (-1.0 / (decay[l] * sr));
        auto* L = out.getWritePointer (0); auto* R = out.getWritePointer (1);
        double env = std::pow (dec, (double) v.age);
        for (int i = v.delay; i < n; ++i, ++v.age)
        {
            noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5;
            const float w = (float) (noise / 2147483648.0 - 1.0), hiss = w - v.noiseState; v.noiseState = w;
            v.phase += juce::MathConstants<double>::twoPi * hz[l] * tune * (l == 0 ? 1 + 3 * std::exp (-(double) v.age / (0.01 * sr)) : 1) / sr;
            const float s = (float) (env * std::min (1.0, (double) v.age / 24)) * ((1 - noisy[l]) * (float) std::sin (v.phase) + noisy[l] * hiss * 0.6f);
            L[i] += s * gl; R[i] += s * gr;
            env *= dec;
        }
        v.delay = 0;
        if (env < 1e-4) v.lane = -1;
    }
    if (const int d = outs.duckOutput; d > 0 && ((outputs >> d) & 1u) && n <= (int) duckBuf.size())
    {
        duck.render (duckBuf.data(), nullptr, n);
        auto out = getBusBuffer (audio, false, d);
        for (int c = 0; c < 2; ++c) out.copyFrom (c, 0, duckBuf.data(), n);
    }
    else duck.render (nullptr, nullptr, n);
}

// ---- clips ---------------------------------------------------------------------------------------------------------------
std::vector<Hit> Processor::renderPhrase (int bars) const
{
    std::vector<Hit> v; const auto& m = model();
    PhraseLock p; p.bars = bars; p.landing = raw ("landing") > 0.5f ? Landing::Cadence : Landing::Cut;
    const auto& plan = m.morphs[(size_t) juce::jlimit (0, kPatterns - 1, (int) raw ("pattern"))].hits();
    KickGate gate; const float x = raw ("morph") / 100.f; const bool kickB = gate.update (0, x);
    for (int lane = 0; lane < kLanes; ++lane)
        if (lanePar[(size_t) lane][3]->load() < 0.5f)
            p.segments<int64_t> (0, p.phraseTicks(), m.cycle[(size_t) lane], false, [&] (const PhraseLock::Segment<int64_t>& s)
            {
                const int64_t cycle = m.cycle[(size_t) lane];
                for (int64_t c = floorDiv (s.localStart, cycle) * cycle; c < s.localEnd; c += cycle)
                    for (const auto& h : plan)
                        if (h.hit.lane == lane && c + h.hit.tick >= s.localStart && c + h.hit.tick < s.localEnd)
                            if (const float vel = MorphPlan::plays (h, x, kickB); vel > 0) { v.push_back (h.hit); v.back().tick = s.songStart + c + h.hit.tick - s.localStart; v.back().velocity = vel; }
            });
    std::sort (v.begin(), v.end(), [] (const Hit& a, const Hit& b) { return a.tick < b.tick; });
    return v;
}

juce::File Processor::makeClip (bool asPlayed)
{
    ClipOptions o; o.name = "Selecta Core Demo";
    if (auto* head = getPlayHead()) if (const auto pos = head->getPosition()) o.bpm = pos->getBpm().orFallback (120);
    std::vector<Hit> h;
    if (asPlayed) { auto t = capture.lastBars (8); h = std::move (t.hits); o.lengthTicks = (int64_t) t.bars * kTicksBar; if (t.bars == 0) return {}; }
    else { static constexpr int lengths[] { 8, 8, 16, 32 }; const int bars = lengths[juce::jlimit (0, 3, (int) raw ("phraseLength"))]; h = renderPhrase (bars); o.lengthTicks = (int64_t) bars * kTicksBar; }
    return host::writeClipFile (writeMidiClip (h, routing.routes, o), asPlayed ? "As played" : "Phrase", "Selecta Core Demo MIDI");
}

// ---- state ----------------------------------------------------------------------------------------------------------------
void Processor::getStateInformation (juce::MemoryBlock& out)
{
    juce::ValueTree root ("SelectaCoreDemo"); root.setProperty ("version", 1, nullptr);
    root.appendChild (params.copyState(), nullptr);
    SelectaOut tmp; tmp.routes = routing.routes;
    root.appendChild (host::toState (tmp, routing.outs, routing.groups, kLanes), nullptr);
    root.appendChild (learn->toState(), nullptr);
    juce::ValueTree snaps ("Snapshots");
    for (int i = 0; i < 8; ++i)
        if (const auto& s = model().snapshots[(size_t) i]; s.filled)
        {
            juce::ValueTree t ("S"); t.setProperty ("slot", i, nullptr).setProperty ("morph", s.morph, nullptr).setProperty ("mutes", (int) s.mutedLanes, nullptr);
            for (int l = 0; l < kLanes; ++l) t.setProperty ("level" + String (l + 1), s.level[(size_t) l], nullptr);
            snaps.appendChild (t, nullptr);
        }
    root.appendChild (snaps, nullptr);
    juce::MemoryOutputStream os (out, false); root.writeToStream (os);
}
void Processor::setStateInformation (const void* data, int size)
{
    const auto root = juce::ValueTree::readFromData (data, (size_t) size);
    if (! root.hasType ("SelectaCoreDemo")) return;
    if (auto p = root.getChildWithName (params.state.getType()); p.isValid()) params.replaceState (p.createCopy());
    SelectaOut tmp; tmp.routes = routing.routes; auto r = routing;
    host::fromState (root.getChildWithName ("Routing"), tmp, r.outs, r.groups, kLanes); r.routes = tmp.routes; setRouting (r);
    learn->fromState (root.getChildWithName ("MidiLearn"));
    Model m = model(); m.snapshots = {};
    for (auto t : root.getChildWithName ("Snapshots"))
        if (const int i = t["slot"]; i >= 0 && i < 8)
        {
            auto& s = m.snapshots[(size_t) i]; s.filled = true; s.morph = t["morph"]; s.mutedLanes = (uint32_t) (int) t["mutes"];
            for (int l = 0; l < kLanes; ++l) s.level[(size_t) l] = t.getProperty ("level" + String (l + 1), 0.8f);
        }
    m.prepare(); history.reset (std::move (m)); adopt (history.now());
}
juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }

// ---- editor -----------------------------------------------------------------------------------------------------------------
static uint32_t laneColour (int l) { static constexpr uint32_t c[] { 0xF09A86, 0xEBB487, 0xD9C27A, 0xB7C784, 0x93D8CA, 0x93B6DD, 0xAECDA4 }; return c[l]; }

Editor::Editor (Processor& p) : AudioProcessorEditor (p), proc (p), perform (p.params, p.learn.get())
{
    setLookAndFeel (&look);
    for (auto* c : std::initializer_list<juce::Component*> { &undoB, &redoB, &dragPhrase, &dragPlayed, &device, &patternBox, &perform, &lanes, &floor }) addAndMakeVisible (c);
    undoB.onClick = [this] { status = String (proc.history.undoText()); proc.undo(); repaint(); };
    redoB.onClick = [this] { status = String (proc.history.redoText()); proc.redo(); repaint(); };
    dragPhrase.makeFile = [this] { return proc.makeClip (false); }; dragPhrase.setTooltip ("Drag onto a MIDI track to drop one phrase as an editable clip.");
    dragPlayed.makeFile = [this] { return proc.makeClip (true); }; dragPlayed.setTooltip ("Drops exactly what you heard, with every change you made while playing.");
    for (int d = 0; d < (int) Device::Count; ++d) device.addItem (deviceName ((Device) d), d + 1);
    device.setSelectedId (1, juce::dontSendNotification); device.setTooltip ("Which drum machine or kit the MIDI output plays.");
    device.onChange = [this]
    {
        auto r = proc.routing; const auto d = (Device) (device.getSelectedId() - 1);
        applyDevice (d, kRoles, r.routes); proc.setRouting (r); status = deviceSetup (d); repaint();
    };
    if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (p.params.getParameter ("pattern"))) patternBox.addItemList (c->choices, 1);
    patternA = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.params, "pattern", patternBox);
    perform.onStore = [this] (int s) { proc.storeSnapshot (s); status = "Saved to snapshot " + String (s + 1) + "."; repaint(); };
    perform.isFilled = [this] (int s) { return proc.model().snapshots[(size_t) s].filled; };
    lanes.onAction = [this] (const std::string& id) { laneAction (id); };
    lanes.isOn = [this] (const std::string& id) { return id == "lane.mute" && proc.params.getRawParameterValue ("p" + String (selected + 1) + "_mute")->load() > 0.5f; };
    setResizable (true, true); setResizeLimits (640, 560, 1600, 1200); setSize (860, 640);
    startTimerHz (20);
}
Editor::~Editor() { stopTimer(); setLookAndFeel (nullptr); }

void Editor::laneAction (const std::string& id)
{
    if (id == "lane.mute") { auto* p = proc.params.getParameter ("p" + String (selected + 1) + "_mute"); p->beginChangeGesture(); p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.f : 1.f); p->endChangeGesture(); }
    else if (id == "lane.clear") { const int l = selected; proc.edit ("Clear " + String (roleName (kRoles[(size_t) l])), [l] (Model& m) { for (auto& pat : m.patterns) std::erase_if (pat, [l] (const Hit& h) { return h.lane == l; }); }); status = "Cleared. Undo brings it back."; }
    else status = "This demo shows the button; the product supplies the action.";
    repaint();
}
juce::Rectangle<int> Editor::laneRow (int l) const { return { 16, 84 + l * 24, getWidth() - 32, 22 }; }
void Editor::mouseDown (const juce::MouseEvent& e)
{
    for (int l = 0; l < kLanes; ++l) if (laneRow (l).contains (e.getPosition())) { selected = l; lanes.refresh(); repaint(); if (e.mods.isPopupMenu()) lanes.showMenu (*this); }
}
void Editor::timerCallback()
{
    proc.capture.drain();
    undoB.setEnabled (proc.history.canUndo()); undoB.setTooltip (String (proc.history.undoText()));
    redoB.setEnabled (proc.history.canRedo()); redoB.setTooltip (String (proc.history.redoText()));
    if (const auto s = proc.heardSerial.load(); s != seen) { seen = s; floor.setBar (proc.heardBar, proc.heardBars, proc.lastReading()); }
}
void Editor::resized()
{
    juce::Component* top[] { &undoB, &redoB, &patternBox, &dragPhrase, &dragPlayed, &device };
    patternBox.setSize (130, 24); device.setSize (170, 24);
    ui::flow (top, { 16, 44, getWidth() - 32, 24 });
    auto r = getLocalBounds().reduced (16).withTop (84 + kLanes * 24 + 10);
    lanes.setBounds (r.removeFromTop (lanes.heightFor (r.getWidth()))); r.removeFromTop (16);
    perform.setBounds (r.removeFromTop (ui::PerformRow::kHeight)); r.removeFromTop (12);
    r.removeFromBottom (18); floor.setBounds (r);
}
void Editor::paint (juce::Graphics& g)
{
    const auto& t = look.theme;
    g.fillAll (ui::colour (t.background));
    g.setColour (ui::colour (t.text)); g.setFont (ui::mono (16, true)); g.drawText ("SELECTA_CORE demo", 16, 12, 300, 22, juce::Justification::centredLeft);
    const auto& m = proc.model(); const auto pat = (size_t) juce::jlimit (0, kPatterns - 1, patternBox.getSelectedId() - 1);
    for (int l = 0; l < kLanes; ++l)
    {
        const auto r = laneRow (l); const auto c = ui::colour (laneColour (l));
        if (l == selected) { g.setColour (ui::colour (t.faint)); g.fillRect (r); }
        g.setColour (c); g.fillRect (r.getX() + 4, r.getY() + 6, 10, 10);
        g.setFont (ui::mono (13)); g.setColour (ui::colour (t.secondary)); g.drawText (roleName (kRoles[(size_t) l]), r.getX() + 22, r.getY(), 90, r.getHeight(), juce::Justification::centredLeft);
        PhraseLock p; const auto fit = p.fit (m.cycle[(size_t) l]);
        const int steps = (int) (m.cycle[(size_t) l] / kTicks16), x0 = r.getX() + 236; const float w = (float) (r.getRight() - x0) / 28.f;
        g.setColour (ui::colour (t.hint)); g.drawText (String (steps) + " steps" + (fit.exact ? "" : ", uneven"), r.getX() + 104, r.getY(), 128, r.getHeight(), juce::Justification::centredLeft);
        for (int s = 0; s < steps; ++s) { g.setColour (ui::colour (s % 4 == 0 ? 0x5A5C52 : 0x34362E)); g.fillRect ((float) x0 + (float) s * w + w / 2 - 1.5f, (float) r.getCentreY() - 1.5f, 3.f, 3.f); }
        g.setColour (c);
        for (const auto& h : m.patterns[pat]) if (h.lane == l) { const float d = 7 + 9 * h.velocity / 127.f; g.fillRect (juce::Rectangle<float> (d, d).withCentre ({ (float) x0 + (float) h.tick / kTicks16 * w + w / 2, (float) r.getCentreY() })); }
    }
    g.setColour (ui::colour (t.secondary)); g.setFont (ui::mono (12));
    g.drawText (status, 16, getHeight() - 24, getWidth() - 32, 18, juce::Justification::centredLeft);
}
} // namespace demo

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new demo::Processor(); }
