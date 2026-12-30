// Copyright (c) 2026 Omnico Audio. All rights reserved.
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BinaryData.h"
#include <cmath>

using namespace mobius;

static const char* const kLaneKeys[kLanes] = { "kick", "snare", "hat", "rim", "tom", "shaker", "texture" };
static const int kMidiNotes[kLanes] = { 36, 38, 42, 37, 45, 70, 75 };  // GM drum map: kick, snare, closed hat, side stick, low tom, maracas, claves
juce::String MobiusProcessor::laneKey (int lane) { return kLaneKeys[lane]; }
int MobiusProcessor::midiNoteFor (int lane) { return kMidiNotes[lane]; }

static juce::StringArray cycleNames() { return { "same", juce::String::fromUTF8 ("M\xC3\xB6" "bius"), "back-and-forth", "upside-back", "all four", "layer" }; }
static juce::StringArray everyNames() { return { "1 pass", "2 passes", "4 passes", "last of 4", "last of 8" }; }
static juce::StringArray velNames() { return { "range", "axis", "rank", "off" }; }
static juce::StringArray gapAxisNames()
{
    const char* r[] = { "16th", "d.16th", "8th", "d.8th", "quarter", "d.quarter", "half", "d.half", "whole", "d.whole", "2 bars" };
    juce::StringArray a;
    for (int i = 0; i <= 20; ++i) a.add (i % 2 ? juce::String (r[i / 2]) + "|" + r[i / 2 + 1] : juce::String (r[i / 2]));
    return a;
}
static int velIndex (VelMode v) { return v == VelMode::Range ? 0 : v == VelMode::Axis ? 1 : v == VelMode::Rank ? 2 : 3; }
static VelMode velFromIndex (int i) { return i == 0 ? VelMode::Range : i == 1 ? VelMode::Axis : i == 2 ? VelMode::Rank : VelMode::Off; }
static int everyIndex (int every, bool turn) { if (turn) return every >= 8 ? 4 : 3; return every >= 4 ? 2 : every == 2 ? 1 : 0; }

juce::AudioProcessorValueTreeState::ParameterLayout MobiusProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto pct = [] (float v, int) { return String ((int) std::lround (v)) + "%"; };
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "cycle", 1 }, "Cycle", cycleNames(), 1));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "every", 1 }, "Twist every", everyNames(), 0));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "twist", 1 }, "Twist", NormalisableRange<float> (0, 100, 1), 100, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "blend", 1 }, "Blend", NormalisableRange<float> (0, 100, 1), 0, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "density", 1 }, "Rest density", NormalisableRange<float> (0, 100, 1), 50, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "velAxis", 1 }, "Velocity axis", NormalisableRange<float> (1, 127, 1), 64));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "gapAxis", 1 }, "Gap axis", gapAxisNames(), 7));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "laneTable", 1 }, "Lane pairs", StringArray { String::fromUTF8 ("kick\xE2\x86\x94hat"), String::fromUTF8 ("kick\xE2\x86\x94tom") }, 0));
    for (int i = 0; i < kLanes; ++i)
    {
        const String k = kLaneKeys[i], n = kRoles[i];
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "anchor_" + k, 1 }, n + " anchor", i == 0));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "vel_" + k, 1 }, n + " velocity flip", velNames(), 0));
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "lane_" + k, 1 }, n + " lane flip", false));
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "back_" + k, 1 }, n + " back", true));
    }
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "follow", 1 }, "Follow host", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "play", 1 }, "Play", false));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "bpm", 1 }, "Tempo", NormalisableRange<float> (60, 200, 0.1f), 120));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "level", 1 }, "Level", NormalisableRange<float> (-48, 6, 0.1f), 0,
                                                  AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; })));
    // the shared controls. "Pattern" is left out: Mobius has presets and snapshots, and its B side is the flip.
    selecta::ControlOptions o; o.decay = false; o.lanePrefix = "mix";
    auto perform = selecta::performanceControls (o);
    std::erase_if (perform, [] (auto& c) { return c.id == "pattern"; });
    for (auto& c : perform)
    {
        if (c.id == "morph") c.name = "Morph into the flip";
        if (c.id == "hold")  c.name = "Flip now";
        if (c.id == "latch") c.name = "Keep it flipped";
        if (c.id == "phraseLength") c.def = 0;              // the library starts at 16 bars; Mobius starts off, so every preset plays as designed
    }
    selecta::host::addControls (l, perform);
    std::vector<std::string> names (kRoles, kRoles + kLanes);
    selecta::host::addControls (l, selecta::laneControls (names, o));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "floorGuard", 1 }, "Floor guard", false));
    return l;
}

/** Controls a hardware controller can be taught. */
static juce::StringArray learnable()
{
    juce::StringArray a { "morph", "hold", "latch", "snapshot", "phraseLength", "cycle", "every", "twist", "blend", "density", "velAxis", "gapAxis", "level" };
    for (int i = 0; i < kLanes; ++i) a.add (MobiusProcessor::mixKey (i, "mute"));
    return a;
}

MobiusProcessor::Routing MobiusProcessor::defaultRouting()
{
    Routing r;
    for (int i = 0; i < kLanes; ++i) { r.routes[(size_t) i].note = kMidiNotes[i]; r.routes[(size_t) i].channel = 10; }
    return r;
}

MobiusProcessor::MobiusProcessor()
    : AudioProcessor (selecta::host::makeBuses (BusesProperties())),
      apvts (*this, nullptr, "params", createLayout())
{
    learn = std::make_unique<selecta::host::LearnBridge> (apvts, learnable());
    const char* ids[] = { "morph", "hold", "latch", "snapshot", "changeAt", "phraseLength", "landing", "midiOut", "internal", "floorGuard" };
    for (size_t i = 0; i < perf.size(); ++i) perf[i] = apvts.getRawParameterValue (ids[i]);
    for (int i = 0; i < kLanes; ++i)
        mix[(size_t) i] = { apvts.getRawParameterValue (mixKey (i, "tune")), apvts.getRawParameterValue (mixKey (i, "level")),
                            apvts.getRawParameterValue (mixKey (i, "pan")), apvts.getRawParameterValue (mixKey (i, "mute")) };
    due.reserve (1024); barHits.reserve (8192); writtenHits.reserve (4096);
    setRouting (defaultRouting());
    pFollow = apvts.getRawParameterValue ("follow"); pPlay = apvts.getRawParameterValue ("play");
    pBpm = apvts.getRawParameterValue ("bpm"); pLevel = apvts.getRawParameterValue ("level");

    // presets: presets/presets.json, exported from the sketch (tools/export_presets.mjs)
    try
    {
        const auto v = json::parse (std::string (BinaryData::presets_json, (size_t) BinaryData::presets_jsonSize));
        for (auto& p : v["presets"].a) presetList.push_back (patternFromJson (p));
    }
    catch (...) {}
    if (presetList.empty()) presetList.push_back (defaultPattern());

    // the recorded texture (assets/samples/texture.wav)
    {
        juce::WavAudioFormat wav;
        auto in = std::make_unique<juce::MemoryInputStream> (BinaryData::texture_wav, (size_t) BinaryData::texture_wavSize, false);
        if (std::unique_ptr<juce::AudioFormatReader> r { wav.createReaderFor (in.release(), true) })
        {
            juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
            recRate = r->sampleRate;
            recL.assign (b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples());
            if (b.getNumChannels() > 1) recR.assign (b.getReadPointer (1), b.getReadPointer (1) + b.getNumSamples());
        }
    }
    loadPreset (0);
    history = std::make_unique<selecta::UndoHistory<EditState>> (editState());
    startTimerHz (30);
}

MobiusProcessor::~MobiusProcessor() { stopTimer(); kitJobs.removeAllJobs (true, 10000); }

bool MobiusProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainInputChannelSet().isDisabled() && selecta::host::isLayoutOk (layouts);
}

// ---------------------------------------------------------------- the pattern, and handing it to audio
bool MobiusProcessor::applyParams (Pattern& p) const
{
    auto ch = [&] (const char* id) { return (int) std::lround (apvts.getRawParameterValue (id)->load()); };
    auto fl = [&] (const char* id) { return (double) apvts.getRawParameterValue (id)->load(); };
    MobiusSet m = p.mobius;
    m.cycle = (Cycle) ch ("cycle");
    const int e = ch ("every");
    m.every = e == 0 ? 1 : e == 1 ? 2 : e == 2 || e == 3 ? 4 : 8; m.turn = e >= 3;
    m.twist = fl ("twist"); m.blend = fl ("blend"); m.density = fl ("density"); m.velAxis = fl ("velAxis");
    m.gapAxis = ch ("gapAxis") * 0.5; m.laneTable = ch ("laneTable") == 1 ? LaneTable::Subtle : LaneTable::Register;
    for (int i = 0; i < kLanes; ++i)
    {
        const juce::String k = kLaneKeys[i]; auto& L = m.lanes[(size_t) i];
        L.anchor = apvts.getRawParameterValue ("anchor_" + k)->load() > 0.5f;
        L.vel = velFromIndex ((int) std::lround (apvts.getRawParameterValue ("vel_" + k)->load()));
        L.lane = apvts.getRawParameterValue ("lane_" + k)->load() > 0.5f;
        L.back = apvts.getRawParameterValue ("back_" + k)->load() > 0.5f;
    }
    const bool changed = patternToJson ([&] { Pattern a = p; a.mobius = m; return a; }()) != patternToJson (p);
    p.mobius = m;
    return changed;
}

void MobiusProcessor::publish()
{
    applyParams (pat);
    auto w = std::make_shared<Prepared> (prepare (pat)); w->sel = sel;
    work = std::move (w);
    hand();
}
void MobiusProcessor::hand()
{
    auto m = std::make_unique<Model>();
    m->work = work; m->slots = slots; m->solos = solos; m->kit = kit; m->kitGen = kitGen; m->serial = nextSerial++;
    live.publish (std::move (m));
}
const Prepared& MobiusProcessor::shown() const { const int s = playingSnapshot(); return s >= 0 ? *slots[(size_t) s] : *work; }

void MobiusProcessor::timerCallback()
{
    // host automation or a parameter changed elsewhere: rebuild once
    Pattern probe = pat;
    if (applyParams (probe)) publish();
    live.collect(); liveRoute.collect(); capture.drain();
    // a kit finished in the background, or one is waiting to be built (wait for the slider to settle)
    Kit done; { const juce::SpinLock::ScopedLockType l (kitLock); if (builtKit && builtRate == sampleRate && builtFor == clubSet) done = std::move (builtKit); builtKit = nullptr; }
    if (done) installKit (std::move (done));
    if (kitDirty && ++kitWait > 6 && kitJobs.getNumJobs() == 0)
    {
        kitDirty = false;
        kitJobs.addJob ([this, rate = sampleRate, c = clubSet] { auto k = buildKit (rate, c); const juce::SpinLock::ScopedLockType l (kitLock); builtKit = std::move (k); builtRate = rate; builtFor = c; });
    }
    std::erase_if (oldKits, [this] (auto& k) { return k.first < oldestKit.load (std::memory_order_acquire); });
}

// ---------------------------------------------------------------- undo
MobiusProcessor::EditState MobiusProcessor::editState() const { return { pat, sel, solos, currentPreset, param ("bpm"), slots }; }
void MobiusProcessor::commit (const juce::String& what) { if (history) history->commit (editState(), what.toStdString(), gesture.toStdString()); }
void MobiusProcessor::restore (const EditState& s)
{
    setParam ("snapshot", 0);
    pat = s.p; sel = s.sel; solos = s.solos; currentPreset = s.preset; slots = s.slots;
    pushMobiusParams (s.p.mobius); setParam ("bpm", s.bpm);
    publish();
}
void MobiusProcessor::adoptPlaying()
{
    const int s = playingSnapshot();
    if (s < 0) return;
    pat = slots[(size_t) s]->p; sel = slots[(size_t) s]->sel;
    for (int i = 0; i < kLanes; ++i) setParam (mixKey (i, "mute"), (slots[(size_t) s]->mutes >> i) & 1u ? 1.f : 0.f);
    pushMobiusParams (pat.mobius);
    uiSlot = -1; setParam ("snapshot", 0);
}
void MobiusProcessor::storeSnapshot (int i)
{
    auto s = std::make_shared<Prepared> (shown());
    if (playingSnapshot() < 0) { s->mutes = 0; for (int l = 0; l < kLanes; ++l) if (muted (l)) s->mutes |= 1u << l; }
    slots[(size_t) i] = std::move (s);
    hand();
    commit ("snapshot " + juce::String (i + 1));
}

void MobiusProcessor::loadPreset (int index)
{
    if (presetList.empty()) return;
    uiSlot = -1; setParam ("snapshot", 0);
    currentPreset = juce::jlimit (0, (int) presetList.size() - 1, index);
    pat = presetList[(size_t) currentPreset];
    pushMobiusParams (pat.mobius);
    setParam ("bpm", (float) pat.bpm);
    publish();
    commit ("preset " + juce::String::fromUTF8 (pat.name.c_str()));
}

/** Moves the host parameters to these settings. */
void MobiusProcessor::pushMobiusParams (const MobiusSet& m)
{
    setParam ("cycle", (float) (int) m.cycle);
    setParam ("every", (float) everyIndex (m.every, m.turn));
    setParam ("twist", (float) m.twist); setParam ("blend", (float) m.blend); setParam ("density", (float) m.density);
    setParam ("velAxis", (float) m.velAxis); setParam ("gapAxis", (float) juce::jlimit (0, 20, (int) std::lround (m.gapAxis * 2)));
    setParam ("laneTable", m.laneTable == LaneTable::Subtle ? 1.f : 0.f);
    for (int i = 0; i < kLanes; ++i)
    {
        const juce::String k = kLaneKeys[i]; const auto& L = m.lanes[(size_t) i];
        setParam ("anchor_" + k, L.anchor ? 1.f : 0.f); setParam ("vel_" + k, (float) velIndex (L.vel));
        setParam ("lane_" + k, L.lane ? 1.f : 0.f); setParam ("back_" + k, L.back ? 1.f : 0.f);
    }
}

void MobiusProcessor::setParam (const juce::String& id, float v)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (v));
        p->endChangeGesture();
    }
}

static juce::String laneStep (int lane, int step) { return juce::String (kRoles[lane]) + " step " + juce::String (step + 1); }
void MobiusProcessor::editParam (const juce::String& id, float v, const juce::String& what) { adoptPlaying(); setParam (id, v); publish(); commit (what); }
void MobiusProcessor::setStep (int lane, int step, const Step& s) { adoptPlaying(); pat.rows[(size_t) lane].steps[step] = s; publish(); commit (laneStep (lane, step)); }
void MobiusProcessor::clearStep (int lane, int step) { adoptPlaying(); pat.rows[(size_t) lane].steps.erase (step); publish(); commit (laneStep (lane, step)); }
void MobiusProcessor::clearLane (int lane) { adoptPlaying(); pat.rows[(size_t) lane].steps.clear(); publish(); commit ("clear " + juce::String (kRoles[lane])); }
void MobiusProcessor::clearAll() { adoptPlaying(); for (auto& r : pat.rows) r.steps.clear(); publish(); commit ("clear"); }
void MobiusProcessor::setLaneFlag (int lane, const char* what, bool on)
{
    adoptPlaying();
    auto& L = pat.mobius.lanes[(size_t) lane];
    const juce::String w (what);
    if (w == "rests") L.rests = on; else if (w == "rings") L.rings = on; else if (w == "gaps") L.gaps = on;
    publish(); commit (juce::String (kRoles[lane]) + " " + w);
}
void MobiusProcessor::setLaneGapLen (int lane, GapLen g) { adoptPlaying(); pat.mobius.lanes[(size_t) lane].gapLen = g; publish(); commit (juce::String (kRoles[lane]) + " gaps"); }
void MobiusProcessor::setLaneBackAt (int lane, int step) { adoptPlaying(); pat.mobius.lanes[(size_t) lane].backAt = step; publish(); commit (juce::String (kRoles[lane]) + " mirror step"); }
void MobiusProcessor::setSeed (uint32_t s) { adoptPlaying(); pat.seed = s; publish(); commit ("new seed"); }
void MobiusProcessor::setSound (int lane, int v) { adoptPlaying(); sel[(size_t) lane] = juce::jlimit (0, kSoundsPerLane - 1, v); publish(); commit (juce::String (kRoles[lane]) + " sound"); }
void MobiusProcessor::audition (int lane) { auditionLane.store (lane); }

// ---------------------------------------------------------------- kit
MobiusProcessor::Kit MobiusProcessor::buildKit (double rate, const Club& c) const
{
    auto k = std::make_shared<KitBank> (makeSynthKit (rate));
    if (! recL.empty()) setRecordedTexture (*k, recL.data(), recR.empty() ? nullptr : recR.data(), (int) recL.size(), recRate);
    if (c.on)
    {
        selecta::ClubSettings cs; cs.punch = c.punch; cs.sub = c.sub; cs.key = c.key;
        for (int l = 0; l < kLanes; ++l)
            for (auto& snd : (*k)[(size_t) l])
            {
                if (snd.l.empty()) continue;
                selecta::Audio a; a.sampleRate = snd.sampleRate; a.ch.push_back (snd.l); if (! snd.r.empty()) a.ch.push_back (snd.r);
                selecta::clubPass (a, selecta::soundKind (kSelectaRoles[(size_t) l]), cs);
                snd.l = std::move (a.ch[0]); if (a.channels() > 1) snd.r = std::move (a.ch[1]);
            }
    }
    return k;
}
void MobiusProcessor::installKit (Kit k)
{
    if (kit) oldKits.push_back ({ kitGen, kit });
    kit = std::move (k); ++kitGen;
    if (work) hand();
}
void MobiusProcessor::setClub (const Club& c) { if (c == clubSet) return; clubSet = c; kitDirty = true; kitWait = 0; }
void MobiusProcessor::setRouting (const Routing& r) { route = r; liveRoute.publish (std::make_unique<Routing> (r)); }

// ---------------------------------------------------------------- audio
void MobiusProcessor::prepareToPlay (double sr, int maxBlock)
{
    if (! kit || sr != sampleRate)
    {
        sampleRate = sr;
        for (auto& v : voices) v.on = false;
        installKit (buildKit (sr, clubSet));
        kitDirty = false;
    }
    wasHost = wasInternal = false; unroll = 0; numWaiting = numKicks = 0; gainsSet = false; judged = nullptr;
    midiOut.prepare (sr); duck.prepare (sr); hold.cancel(); slotChange.cancel(); kickGate.reset();
    juce::ignoreUnused (maxBlock);
}

std::array<float, 2> MobiusProcessor::gainOf (int sound) const
{
    // The shared level control rests at 0.8, which is Mobius's own level: the kit plays as it always has.
    const auto& m = mix[(size_t) sound];
    const float level = m.level->load() / 0.8f, pan = m.pan->load();
    return { level * std::min (1.f, 1 - pan), level * std::min (1.f, 1 + pan) };
}

void MobiusProcessor::startVoice (int sound, int lane, int sv, int vel, double gate, int delay, const Model& m)
{
    juce::ignoreUnused (lane);
    if (! m.kit) return;
    const Sound& snd = (*m.kit)[(size_t) sound][(size_t) sv];
    if (snd.l.empty()) return;
    const int fade8 = std::max (1, (int) (0.008 * sampleRate));
    if (sound == 2 || sound == 6)   // hats cut each other; a new texture fades out the last one
        for (auto& v : voices)
            if (v.on && v.sound == sound)
            {
                const int64_t at = v.pos + std::max (0, delay - v.delay);
                if (v.chokeAt < 0 || at < v.chokeAt) { v.chokeAt = at; v.chokeLen = sound == 6 ? (int) (0.06 * sampleRate) : fade8; }
            }
    int active = 0; Voice* oldest = nullptr; Voice* freeV = nullptr;
    for (auto& v : voices)
    {
        if (v.on) { ++active; if (! oldest || v.age < oldest->age) oldest = &v; }
        else if (! freeV) freeV = &v;
    }
    if (active >= kVoices && oldest && oldest->chokeAt < 0) { oldest->chokeAt = oldest->pos; oldest->chokeLen = fade8; }  // steal with a fade
    Voice* v = freeV ? freeV : oldest;
    if (! v) return;
    const float tune = mix[(size_t) sound].tune->load();
    v->step = std::abs (tune) < 0.005f ? 1.0 : std::pow (2.0, tune / 12.0);
    v->kitGen = m.kitGen;
    v->on = true; v->snd = &snd; v->sound = sound; v->pos = 0; v->delay = delay; v->fade = fade8; v->chokeAt = -1; v->chokeLen = 0;
    const int64_t len = v->step == 1.0 ? (int64_t) snd.l.size() : (int64_t) ((double) (snd.l.size() - 1) / v->step);  // in output samples
    v->dur = std::max ((int64_t) (0.02 * sampleRate), (int64_t) ((double) len * std::min (1.0, gate / 100)));
    v->dur = std::min (v->dur, len);
    v->gain = (float) (std::pow (vel / 127.0, 1.6) * 0.95);
    v->age = ++voiceAge;
}

void MobiusProcessor::renderVoices (juce::AudioBuffer<float>& audio, int n, float master)
{
    const uint32_t enabled = selecta::host::enabledOutputs (*this);
    std::array<std::array<float, 2>, kLanes> now;
    for (int i = 0; i < kLanes; ++i) now[(size_t) i] = gainOf (i);
    if (! gainsSet) { lastGain = now; gainsSet = true; }
    for (auto& v : voices)
    {
        if (! v.on) continue;
        auto out = getBusBuffer (audio, false, outs.outputFor (v.sound, enabled));
        auto* L = out.getWritePointer (0); auto* R = out.getWritePointer (1);
        const auto& g0 = lastGain[(size_t) v.sound]; const auto& g1 = now[(size_t) v.sound];
        const float dl = (g1[0] - g0[0]) / (float) n, dr = (g1[1] - g0[1]) / (float) n;
        int i = 0;
        if (v.delay > 0) { const int d = std::min (v.delay, n); v.delay -= d; i = d; }
        const float* sl = v.snd->l.data(); const float* sr = v.snd->r.empty() ? sl : v.snd->r.data();
        for (; i < n; ++i)
        {
            if (v.pos >= v.dur) { v.on = false; break; }
            float g = v.gain;
            const int64_t left = v.dur - v.pos;
            if (left < v.fade) g *= (float) left / (float) v.fade;                       // 8 ms fade at the end, always
            if (v.chokeAt >= 0 && v.pos >= v.chokeAt)
            {
                const int64_t into = v.pos - v.chokeAt;
                if (into >= v.chokeLen) { v.on = false; break; }
                g *= 1.f - (float) into / (float) v.chokeLen;
            }
            float a, b;
            if (v.step == 1.0) { a = sl[v.pos]; b = sr[v.pos]; }
            else
            {
                const double at = (double) v.pos * v.step; const auto k = (size_t) at; const float f = (float) (at - (double) k);
                const size_t k1 = std::min (k + 1, v.snd->l.size() - 1);
                a = sl[k] + (sl[k1] - sl[k]) * f; b = sr[k] + (sr[k1] - sr[k]) * f;
            }
            L[i] += a * g * (g0[0] + dl * (float) i); R[i] += b * g * (g0[1] + dr * (float) i);
            ++v.pos;
        }
    }
    lastGain = now;
    audio.applyGain (0, n, master);

    // the kick/duck output, after the level so a compressor always gets the same key
    for (int i = 0; i < numKicks;)
    {
        if (kickWaiting[(size_t) i] < clock + n)
        {
            duck.trigger ((int) std::max<int64_t> (0, kickWaiting[(size_t) i] - clock), kickVel[(size_t) i]);
            --numKicks; kickWaiting[(size_t) i] = kickWaiting[(size_t) numKicks]; kickVel[(size_t) i] = kickVel[(size_t) numKicks];
        }
        else ++i;
    }
    if (const int d = outs.duckOutput; d > 0 && ((enabled >> d) & 1u))
    {
        auto out = getBusBuffer (audio, false, d);
        duck.render (out.getWritePointer (0), nullptr, n);
        out.copyFrom (1, 0, out, 0, 0, n);
    }
    else duck.render (nullptr, nullptr, n);
}

uint32_t MobiusProcessor::audibleLanes (const Model& m, const Prepared& s) const
{
    uint32_t a = 0;
    const bool snap = &s != m.work.get();
    for (int i = 0; i < kLanes; ++i)
        if (! (snap ? ((s.mutes >> i) & 1u) != 0 : mix[(size_t) i].mute->load() > 0.5f) && (m.solos == 0 || ((m.solos >> i) & 1u))) a |= 1u << i;
    return a;
}

/** Once a bar, before it plays: reads it for the floor meter, and asks the guard (if it is on) what to put back. */
void MobiusProcessor::judgeBar (const Prepared& s, int64_t bar, const PlaySettings& set, uint32_t audible)
{
    const int64_t t0 = bar * lock.barTicks, t1 = t0 + lock.barTicks;
    const auto take = [&] (const PlaySettings& ps, std::vector<selecta::Hit>& v)
    {
        v.clear();
        const int c = collect (s, lock, t0, t1, ps, barEvents.data(), (int) barEvents.size());
        for (int i = 0; i < c && v.size() < 4096; ++i) if ((audible >> barEvents[(size_t) i].lane) & 1u) v.push_back (toHit (barEvents[(size_t) i]));
    };
    take (set, barHits);
    selecta::GuardResult g;
    if (raw (kGuard) > 0.5f)
    {
        writtenHits.clear();
        PlaySettings w; w.restore = selecta::GuardResult::Kick | selecta::GuardResult::Backbeat | selecta::GuardResult::Hats;
        take (w, writtenHits);                             // kick, backbeat and hats as written: the only parts the guard touches
        g = selecta::guardFloor (barHits, writtenHits, kSelectaRoles, t0, lock.barTicks);
    }
    else g.before = g.after = selecta::measureFloor (barHits, kSelectaRoles, t0, lock.barTicks);
    putBack = g.restored;
    uiBar = lock.barInPhrase (t0); uiBars = lock.on() ? lock.bars : 16;
    if (const juce::SpinLock::ScopedTryLockType l (floorLock); l.isLocked()) { floorNow = g; ++floorCount; }
}

void MobiusProcessor::playRange (const Model& m, const Prepared& s, int64_t t0, int64_t t1, double tickD, double tps, uint32_t audible)
{
    PlaySettings set; set.morph = hold.active (t0) ? 1.f : raw (kMorph) / 100.f;
    uiMorph.store (set.morph);
    set.kickFromB = kickGate.update (t0, set.morph, lock.barTicks);
    const int64_t bar = selecta::floorDiv (t0, lock.barTicks);
    if (bar != judgedBar || judged != &s || judgedMorph != set.morph) { judgeBar (s, bar, set, audible); judgedBar = bar; judged = &s; judgedMorph = set.morph; }
    set.restore = putBack;
    const int count = collect (s, lock, t0, t1, set, events.data(), (int) events.size());
    for (int i = 0; i < count; ++i)
    {
        const auto& e = events[(size_t) i];
        const double at = ((double) e.t + e.off + (double) e.k * e.span / e.n - tickD) / tps;
        const int delay = std::max (0, (int) std::floor (at + 0.5));
        if (e.sound == 0 && numKicks < (int) kickWaiting.size()) { kickWaiting[(size_t) numKicks] = clock + delay; kickVel[(size_t) numKicks++] = (float) e.vel; }  // ducks even when the kick is muted
        if (! ((audible >> e.lane) & 1u)) continue;
        if (midiOut.playsInternally (e.sound)) startVoice (e.sound, e.lane, s.sel[(size_t) e.sound], e.vel, e.gate, delay, m);
        const auto h = toHit (e);
        capture.push (h);
        // MIDI follows the sound you hear, so a kick that flips onto the hat goes out as a hat
        if (numWaiting < (int) waiting.size()) waiting[(size_t) numWaiting++] = { clock + delay, e.sound, (float) e.vel, (double) h.length / tps / sampleRate };
    }
}

selecta::PhraseLock MobiusProcessor::lockFor (int64_t bar) const
{
    selecta::PhraseLock l; l.bars = phraseBars ((int) raw (kLength)); l.barTicks = std::max<int64_t> (kStep16, bar);
    l.landing = raw (kLanding) > 0.5f ? selecta::Landing::Cadence : selecta::Landing::Cut;
    return l;
}
int64_t MobiusProcessor::displayLaneTick (int lane) const
{
    const auto& s = shown(); const int64_t hostBar = uiBarTicks.load();
    return laneTick (s, lockFor (hostBar > 0 ? hostBar : barTicks (s.p)), lane, (int64_t) std::floor (uiTick.load()));
}

void MobiusProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    buffer.clear();
    learn->process (midi);
    midi.clear();
    const Model* m = live.acquire();                       // always a whole pattern: an edit never costs a hit
    if (const auto* r = liveRoute.acquire()) { midiOut.routes = r->routes; outs = r->outs; duck.settings.signal = r->duck; }
    if (! m || ! m->kit || n <= 0) return;
    if (m->serial != judgedSerial) { judgedSerial = m->serial; judged = nullptr; }

    if (const int a = auditionLane.exchange (-1); a >= 0) startVoice (a, a, m->work->sel[(size_t) a], 110, 100, 0, *m);

    const bool sendMidi = raw (kMidi) > 0.5f;
    if (midiOut.enabled && ! sendMidi) selecta::host::releaseMidi (midiOut, 0, midi);
    midiOut.enabled = sendMidi; midiOut.internalSounds = raw (kInternal) > 0.5f;

    // ---- where are we?
    bool running = false, jumped = false; double bpm = (double) pBpm->load(), tickD = 0;
    int64_t hostBar = 0;
    juce::Optional<juce::AudioPlayHead::PositionInfo> pos;
    if (auto* ph = getPlayHead()) pos = ph->getPosition();
    const bool follow = pFollow->load() > 0.5f;
    const bool hostPlaying = pos && pos->getIsPlaying() && pos->getPpqPosition().hasValue();
    if (follow && hostPlaying)
    {
        bpm = pos->getBpm().orFallback (120.0);
        if (const auto sig = pos->getTimeSignature(); sig && sig->numerator > 0 && sig->denominator > 0) hostBar = (int64_t) kTPB * 4 * sig->numerator / sig->denominator;
        const double hostD = *pos->getPpqPosition() * kTPB;
        if (! wasHost) { unroll = 0; nextTick = (int64_t) std::ceil (hostD - 1e-6); jumped = true; }
        else if (std::abs (hostD - hostExpected) > 2.0)
        {   // a jump: backwards while looping is a loop wrap, which carries on as if written out
            if (hostD < hostExpected && pos->getIsLooping()) unroll += hostExpected - hostD; else { unroll = 0; jumped = true; }
            nextTick = (int64_t) std::ceil (hostD + unroll - 1e-6);
        }
        tickD = hostD + unroll;
        hostExpected = hostD + n * (bpm * kTPB / (60.0 * sampleRate));
        running = true; wasHost = true; wasInternal = false;
    }
    else
    {
        if (wasHost) jumped = true;
        wasHost = false; unroll = 0;
        if (pPlay->load() > 0.5f)
        {
            if (! wasInternal) { internalTick = 0; nextTick = 0; jumped = true; }
            tickD = internalTick; running = true; wasInternal = true;
            internalTick += n * (bpm * kTPB / (60.0 * sampleRate));
        }
        else { if (wasInternal) jumped = true; wasInternal = false; }
    }
    uiRunning.store (running); uiHost.store (follow && hostPlaying); uiBpm.store (bpm); uiTick.store (tickD); uiBarTicks.store (hostBar);

    if (jumped)
    {
        numWaiting = 0; selecta::host::releaseMidi (midiOut, 0, midi);
        capture.startTake(); kickGate.reset(); judged = nullptr;
    }
    const auto slotOf = [m] (int i) -> const Prepared* { return i > 0 && m->slots[(size_t) i - 1] ? m->slots[(size_t) i - 1].get() : m->work.get(); };
    const int wantSlot = (int) raw (kSnap);
    if (jumped || ! running) { slot = askedSlot = wantSlot; slotChange.cancel(); }
    if (! running)
    {
        if (! hold.isLatched()) hold.cancel(); else if (raw (kLatch) < 0.5f) hold.cancel();
        uiMorph.store (raw (kHold) > 0.5f || hold.isLatched() ? 1.f : raw (kMorph) / 100.f);
    }

    // ---- schedule this block's hits
    if (running && bpm > 0)
    {
        const double tps = bpm * kTPB / (60.0 * sampleRate);
        const int64_t t0 = nextTick, t1 = (int64_t) std::ceil (tickD + n * tps - 1e-6);
        lock = lockFor (hostBar > 0 ? hostBar : barTicks (slotOf (slot)->p));
        if (wantSlot != askedSlot) { askedSlot = wantSlot; slotChange.request (wantSlot, (selecta::Quantize) juce::jlimit (0, 3, (int) raw (kChangeAt)), t0, lock); }
        const bool down = raw (kHold) > 0.5f, keep = raw (kLatch) > 0.5f;
        if (down != hold.isHeld()) { if (down) hold.press (t0, lock); else if (! keep) hold.release (t0, lock); else { hold.latch(); hold.release (t0, lock); } }
        if (keep) { if (hold.isHeld()) hold.latch(); }
        else if (hold.isLatched() && ! hold.isHeld()) hold.cancel();
        // split at bar lines, so snapshots, the kick's handover and the guard land exactly on them
        for (int64_t a = t0; a < t1;)
        {
            slotChange.poll (a, a + 1, [&] (int v, int64_t) { slot = v; lock = lockFor (hostBar > 0 ? hostBar : barTicks (slotOf (slot)->p)); });
            int64_t b = std::min (t1, (selecta::floorDiv (a, lock.barTicks) + 1) * lock.barTicks);
            if (slotChange.pending() && slotChange.dueAt() > a) b = std::min (b, slotChange.dueAt());
            const auto& s = *slotOf (slot);
            playRange (*m, s, a, b, tickD, tps, audibleLanes (*m, s));
            a = b;
        }
        if (t1 > t0) nextTick = t1;
        capture.advance (nextTick);
    }
    uiSlot.store (slot > 0 && m->slots[(size_t) slot - 1] ? slot - 1 : -1);

    // ---- MIDI due in this block
    due.clear();
    for (int i = 0; i < numWaiting;)
    {
        const auto& w = waiting[(size_t) i];
        if (w.at < clock + n && due.size() < due.capacity()) { due.push_back ({ w.sound, (int) std::max<int64_t> (0, w.at - clock), w.vel, w.seconds }); waiting[(size_t) i] = waiting[(size_t) --numWaiting]; }
        else ++i;
    }
    std::sort (due.begin(), due.end(), [] (const selecta::LaneHit& a, const selecta::LaneHit& b) { return a.offset != b.offset ? a.offset < b.offset : a.lane < b.lane; });
    size_t kept = 0;                                       // two lanes flipped onto one sound: one note, the louder (as in the dragged clip)
    for (size_t i = 0; i < due.size(); ++i)
        if (kept > 0 && due[kept - 1].offset == due[i].offset && due[kept - 1].lane == due[i].lane) due[kept - 1].velocity = std::max (due[kept - 1].velocity, due[i].velocity);
        else due[kept++] = due[i];
    due.resize (kept);
    selecta::host::writeMidi (midiOut, due, n, midi);

    renderVoices (buffer, n, juce::Decibels::decibelsToGain (pLevel->load(), -48.0f));
    clock += n;
    uint64_t oldest = m->kitGen; for (auto& v : voices) if (v.on) oldest = std::min (oldest, v.kitGen);
    oldestKit.store (oldest, std::memory_order_release);
}

// ---------------------------------------------------------------- MIDI clips
juce::File MobiusProcessor::makeClip (bool asPlayed)
{
    const auto& s = shown(); const int64_t hostBar = uiBarTicks.load(), bar = hostBar > 0 ? hostBar : barTicks (s.p);
    selecta::ClipOptions o; o.name = s.p.name; o.bpm = displayBpm();
    o.beatsPerBar = (int) (bar % kTPB == 0 ? bar / kTPB : bar % (kTPB / 2) == 0 ? bar / (kTPB / 2) : bar / kStep16);
    o.beatUnit = bar % kTPB == 0 ? 4 : bar % (kTPB / 2) == 0 ? 8 : 16;
    std::vector<selecta::Hit> hits;
    if (asPlayed)
    {
        capture.drain();
        auto t = capture.lastBars (8, bar);
        if (t.bars == 0) return {};
        hits = std::move (t.hits); o.lengthTicks = t.bars * bar;
    }
    else
    {
        auto l = lockFor (bar); const int bars = l.on() ? l.bars : 16;
        std::vector<Event> ev (20000); selecta::KickGate gate; const float x = uiMorph.load();
        uint32_t audible = 0; const bool snap = playingSnapshot() >= 0;
        for (int i = 0; i < kLanes; ++i) if (! (snap ? ((s.mutes >> i) & 1u) != 0 : muted (i)) && (solos == 0 || soloed (i))) audible |= 1u << i;
        for (int b = 0; b < bars; ++b)
        {
            PlaySettings set { x, gate.update (b * bar, x, bar), 0 };
            const auto take = [&] (PlaySettings ps) { std::vector<selecta::Hit> v; const int c = collect (s, l, b * bar, (b + 1) * bar, ps, ev.data(), (int) ev.size()); for (int i = 0; i < c; ++i) if ((audible >> ev[(size_t) i].lane) & 1u) v.push_back (toHit (ev[(size_t) i])); return v; };
            auto h = take (set);
            if (raw (kGuard) > 0.5f)
            {
                PlaySettings w; w.restore = selecta::GuardResult::Kick | selecta::GuardResult::Backbeat | selecta::GuardResult::Hats;
                selecta::guardFloor (h, take (w), kSelectaRoles, b * bar, bar);
            }
            hits.insert (hits.end(), h.begin(), h.end());
        }
        o.lengthTicks = bars * bar;
    }
    const auto name = juce::String::fromUTF8 (s.p.name.c_str()) + (asPlayed ? " (as played)" : "");
    return selecta::host::writeClipFile (selecta::writeMidiClip (hits, route.routes, o), name, "Mobius Selecta MIDI");
}

// ---------------------------------------------------------------- state
static juce::String soundsText (const std::array<int, kLanes>& a) { juce::StringArray s; for (int v : a) s.add (juce::String (v)); return s.joinIntoString (","); }
static void soundsFrom (const juce::String& t, std::array<int, kLanes>& a)
{
    const auto parts = juce::StringArray::fromTokens (t, ",", "");
    for (int i = 0; i < kLanes && i < parts.size(); ++i) a[(size_t) i] = juce::jlimit (0, kSoundsPerLane - 1, parts[i].getIntValue());
}

void MobiusProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree t ("MobiusSelecta");
    t.setProperty ("version", 2, nullptr);
    Pattern now = pat; applyParams (now);                  // a parameter the timer hasn't picked up yet must not be saved as two different values
    t.setProperty ("pattern", juce::String::fromUTF8 (patternToJson (now).c_str()), nullptr);
    t.setProperty ("preset", currentPreset, nullptr);
    t.setProperty ("sounds", soundsText (sel), nullptr);
    t.setProperty ("solos", (int) solos, nullptr);
    t.setProperty ("clubOn", clubSet.on, nullptr); t.setProperty ("clubPunch", clubSet.punch, nullptr); t.setProperty ("clubSub", clubSet.sub, nullptr); t.setProperty ("clubKey", clubSet.key, nullptr);
    t.appendChild (apvts.copyState(), nullptr);
    selecta::SelectaOut tmp; tmp.routes = route.routes;
    t.appendChild (selecta::host::toState (tmp, route.outs, {}, kLanes).setProperty ("duckSignal", (int) route.duck, nullptr), nullptr);
    t.appendChild (learn->toState(), nullptr);
    juce::ValueTree snaps ("Snapshots");
    for (int i = 0; i < 8; ++i)
        if (const auto& s = slots[(size_t) i])
            snaps.appendChild (juce::ValueTree ("Snapshot").setProperty ("slot", i, nullptr).setProperty ("pattern", juce::String::fromUTF8 (patternToJson (s->p).c_str()), nullptr)
                                   .setProperty ("sounds", soundsText (s->sel), nullptr).setProperty ("mutes", (int) s->mutes, nullptr), nullptr);
    t.appendChild (snaps, nullptr);
    if (auto xml = t.createXml()) copyXmlToBinary (*xml, dest);
}

void MobiusProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (! xml) return;
    const auto t = juce::ValueTree::fromXml (*xml);
    if (! t.hasType ("MobiusSelecta")) return;
    const int version = t.getProperty ("version", 1);
    if (auto ps = t.getChildWithName (apvts.state.getType()); ps.isValid()) apvts.replaceState (ps.createCopy());
    currentPreset = (int) t.getProperty ("preset", 0);
    try { pat = patternFromJson (json::parse (t.getProperty ("pattern").toString().toStdString())); }
    catch (...) { if (! presetList.empty()) pat = presetList[(size_t) juce::jlimit (0, (int) presetList.size() - 1, currentPreset)]; }
    soundsFrom (t.getProperty ("sounds").toString(), sel);
    solos = (uint32_t) (int) t.getProperty ("solos", 0);
    if (version < 2)
    {   // saved by 0.3: its lanes drifted freely, and its mutes were not parameters
        setParam ("phraseLength", 0);
        const int mutes = t.getProperty ("mutes", 0);
        for (int i = 0; i < kLanes; ++i) setParam (mixKey (i, "mute"), (mutes >> i) & 1 ? 1.f : 0.f);
    }
    setClub ({ (bool) t.getProperty ("clubOn", false), juce::jlimit (0.f, 1.f, (float) t.getProperty ("clubPunch", 0.5)), juce::jlimit (0.f, 1.f, (float) t.getProperty ("clubSub", 0.0)), juce::jlimit (-1, 23, (int) t.getProperty ("clubKey", -1)) });
    {
        auto r = defaultRouting(); selecta::SelectaOut tmp; tmp.routes = r.routes; selecta::MuteGroups unused;
        const auto rt = t.getChildWithName ("Routing");
        selecta::host::fromState (rt, tmp, r.outs, unused, kLanes); r.routes = tmp.routes;
        r.duck = (selecta::DuckSettings::Signal) juce::jlimit (0, 1, (int) rt.getProperty ("duckSignal", 0));
        setRouting (r);
    }
    learn->fromState (t.getChildWithName ("MidiLearn"));
    slots = {};
    for (auto c : t.getChildWithName ("Snapshots"))
        if (const int i = c["slot"]; i >= 0 && i < 8)
            try
            {
                auto s = std::make_shared<Prepared> (prepare (patternFromJson (json::parse (c["pattern"].toString().toStdString()))));
                soundsFrom (c["sounds"].toString(), s->sel); s->mutes = (uint32_t) (int) c["mutes"];
                slots[(size_t) i] = std::move (s);
            }
            catch (...) {}
    publish();
    if (history) history->reset (editState());
}

juce::AudioProcessorEditor* MobiusProcessor::createEditor() { return new MobiusEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MobiusProcessor(); }
