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
    return l;
}

MobiusProcessor::MobiusProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "params", createLayout())
{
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
    startTimerHz (30);
}

MobiusProcessor::~MobiusProcessor() { stopTimer(); }

bool MobiusProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() && layouts.getMainInputChannelSet().isDisabled();
}

// ---------------------------------------------------------------- snapshots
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
    auto s = std::make_unique<Snapshot>();
    s->p = pat; s->cycles = allCycles (pat); s->sel = sel; s->gen = nextGen++;
    for (int i = 0; i < kLanes; ++i) s->audible[(size_t) i] = ! muted (i) && (solos == 0 || soloed (i));
    live.store (s.get(), std::memory_order_release);
    keep.push_back (std::move (s));
}

void MobiusProcessor::timerCallback()
{
    // host automation or a parameter changed elsewhere: rebuild once
    Pattern probe = pat;
    if (applyParams (probe)) publish();
    // free snapshots the audio thread has moved past (all old ones when audio isn't running)
    const int64_t b = blocks.load();
    idleTicks = (b == lastBlocks) ? idleTicks + 1 : 0; lastBlocks = b;
    const uint64_t seen = idleTicks > 15 ? UINT64_MAX : audioGen.load (std::memory_order_acquire);
    keep.erase (std::remove_if (keep.begin(), keep.end() - 1, [&] (const std::unique_ptr<Snapshot>& s) { return s->gen < seen; }), keep.end() - 1);
}

void MobiusProcessor::loadPreset (int index)
{
    if (presetList.empty()) return;
    currentPreset = juce::jlimit (0, (int) presetList.size() - 1, index);
    pat = presetList[(size_t) currentPreset];
    const auto& m = pat.mobius;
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
    setParam ("bpm", (float) pat.bpm);
    pat.mobius = m;   // the preset's own values (setParam has already moved the parameters to match)
    publish();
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

void MobiusProcessor::setStep (int lane, int step, const Step& s) { pat.rows[(size_t) lane].steps[step] = s; publish(); }
void MobiusProcessor::clearStep (int lane, int step) { pat.rows[(size_t) lane].steps.erase (step); publish(); }
void MobiusProcessor::clearAll() { for (auto& r : pat.rows) r.steps.clear(); publish(); }
void MobiusProcessor::setLaneFlag (int lane, const char* what, bool on)
{
    auto& L = pat.mobius.lanes[(size_t) lane];
    const juce::String w (what);
    if (w == "rests") L.rests = on; else if (w == "rings") L.rings = on; else if (w == "gaps") L.gaps = on;
    publish();
}
void MobiusProcessor::setLaneGapLen (int lane, GapLen g) { pat.mobius.lanes[(size_t) lane].gapLen = g; publish(); }
void MobiusProcessor::setLaneBackAt (int lane, int step) { pat.mobius.lanes[(size_t) lane].backAt = step; publish(); }
void MobiusProcessor::setSeed (uint32_t s) { pat.seed = s; publish(); }
void MobiusProcessor::setSound (int lane, int v) { sel[(size_t) lane] = juce::jlimit (0, kSoundsPerLane - 1, v); publish(); }
void MobiusProcessor::audition (int lane) { auditionLane.store (lane); }

// ---------------------------------------------------------------- audio
void MobiusProcessor::prepareToPlay (double sr, int)
{
    if (! kit || sr != sampleRate)
    {
        sampleRate = sr;
        auto k = std::make_unique<KitBank> (makeSynthKit (sr));
        if (! recL.empty()) setRecordedTexture (*k, recL.data(), recR.empty() ? nullptr : recR.data(), (int) recL.size(), recRate);
        for (auto& v : voices) v.on = false;
        kit = std::move (k);
    }
    wasHost = wasInternal = false; unroll = 0; midiN = 0;
}

void MobiusProcessor::queueMidi (int64_t at, int note, int vel, bool on)
{
    if (midiN < (int) midiQ.size()) midiQ[(size_t) midiN++] = { at, note, vel, on };
}

void MobiusProcessor::startVoice (int sound, int lane, int sv, int vel, double gate, int delay, const Snapshot& s)
{
    if (! kit || ! s.audible[(size_t) lane]) return;
    const Sound& snd = (*kit)[(size_t) sound][(size_t) sv];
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
    v->on = true; v->snd = &snd; v->sound = sound; v->pos = 0; v->delay = delay; v->fade = fade8; v->chokeAt = -1; v->chokeLen = 0;
    v->dur = std::max ((int64_t) (0.02 * sampleRate), (int64_t) ((double) snd.l.size() * std::min (1.0, gate / 100)));
    v->dur = std::min (v->dur, (int64_t) snd.l.size());
    v->gain = (float) (std::pow (vel / 127.0, 1.6) * 0.95);
    v->age = ++voiceAge;
}

void MobiusProcessor::renderVoices (juce::AudioBuffer<float>& out, int n)
{
    auto* L = out.getWritePointer (0); auto* R = out.getWritePointer (1);
    for (auto& v : voices)
    {
        if (! v.on) continue;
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
            L[i] += sl[v.pos] * g; R[i] += sr[v.pos] * g;
            ++v.pos;
        }
    }
}

void MobiusProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    buffer.clear();
    midi.clear();
    blocks.fetch_add (1, std::memory_order_relaxed);
    Snapshot* s = live.load (std::memory_order_acquire);
    if (! s || ! kit || n <= 0) return;
    audioGen.store (s->gen, std::memory_order_release);

    if (const int a = auditionLane.exchange (-1); a >= 0) startVoice (a, a, s->sel[(size_t) a], 110, 100, 0, *s);

    // ---- where are we?
    bool running = false; double bpm = (double) pBpm->load(), tickD = 0;
    juce::Optional<juce::AudioPlayHead::PositionInfo> pos;
    if (auto* ph = getPlayHead()) pos = ph->getPosition();
    const bool follow = pFollow->load() > 0.5f;
    const bool hostPlaying = pos && pos->getIsPlaying() && pos->getPpqPosition().hasValue();
    if (follow && hostPlaying)
    {
        bpm = pos->getBpm().orFallback (120.0);
        const double hostD = *pos->getPpqPosition() * kTPB;
        if (! wasHost) { unroll = 0; nextTick = (int64_t) std::ceil (hostD - 1e-6); }
        else if (std::abs (hostD - hostExpected) > 2.0)
        {   // a jump: backwards while looping is a loop wrap, which carries on as if written out
            if (hostD < hostExpected && pos->getIsLooping()) unroll += hostExpected - hostD; else unroll = 0;
            nextTick = (int64_t) std::ceil (hostD + unroll - 1e-6);
        }
        tickD = hostD + unroll;
        hostExpected = hostD + n * (bpm * kTPB / (60.0 * sampleRate));
        running = true; wasHost = true; wasInternal = false;
    }
    else
    {
        wasHost = false; unroll = 0;
        if (pPlay->load() > 0.5f)
        {
            if (! wasInternal) { internalTick = 0; nextTick = 0; }
            tickD = internalTick; running = true; wasInternal = true;
            internalTick += n * (bpm * kTPB / (60.0 * sampleRate));
        }
        else wasInternal = false;
    }
    uiRunning.store (running); uiHost.store (follow && hostPlaying); uiBpm.store (bpm); uiTick.store (tickD);

    // ---- schedule this block's hits
    if (running && bpm > 0)
    {
        const double tps = bpm * kTPB / (60.0 * sampleRate);
        const int64_t t0 = nextTick, t1 = (int64_t) std::ceil (tickD + n * tps - 1e-6);
        if (t1 > t0)
        {
            const int count = renderInto (s->p, t0, t1, s->cycles, events.data(), (int) events.size());
            for (int i = 0; i < count; ++i)
            {
                const auto& e = events[(size_t) i];
                const double at = ((double) e.t + e.off + (double) e.k * e.span / e.n - tickD) / tps;
                const int delay = std::max (0, (int) std::floor (at + 0.5));
                startVoice (e.sound, e.lane, s->sel[(size_t) e.sound], e.vel, e.gate, delay, *s);
                if (s->audible[(size_t) e.lane])
                {
                    queueMidi (clock + delay, midiNoteFor (e.lane), e.vel, true);
                    queueMidi (clock + delay + (int64_t) (0.03 * sampleRate), midiNoteFor (e.lane), 0, false);
                }
            }
            nextTick = t1;
        }
    }

    // ---- MIDI due in this block
    for (int i = 0; i < midiN;)
    {
        auto& m = midiQ[(size_t) i];
        if (m.at < clock + n)
        {
            const int off = (int) juce::jlimit<int64_t> (0, n - 1, m.at - clock);
            midi.addEvent (m.on ? juce::MidiMessage::noteOn (10, m.note, (juce::uint8) m.vel) : juce::MidiMessage::noteOff (10, m.note), off);
            midiQ[(size_t) i] = midiQ[(size_t) --midiN];
        }
        else ++i;
    }
    clock += n;

    renderVoices (buffer, n);
    buffer.applyGain (juce::Decibels::decibelsToGain (pLevel->load(), -48.0f));
}

// ---------------------------------------------------------------- state
void MobiusProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree t ("MobiusSelecta");
    t.setProperty ("version", 1, nullptr);
    t.setProperty ("pattern", juce::String::fromUTF8 (patternToJson (pat).c_str()), nullptr);
    t.setProperty ("preset", currentPreset, nullptr);
    juce::StringArray s; for (int v : sel) s.add (juce::String (v));
    t.setProperty ("sounds", s.joinIntoString (","), nullptr);
    t.setProperty ("mutes", (int) mutes, nullptr); t.setProperty ("solos", (int) solos, nullptr);
    t.appendChild (apvts.copyState(), nullptr);
    if (auto xml = t.createXml()) copyXmlToBinary (*xml, dest);
}

void MobiusProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (! xml) return;
    const auto t = juce::ValueTree::fromXml (*xml);
    if (! t.hasType ("MobiusSelecta")) return;
    if (auto ps = t.getChildWithName (apvts.state.getType()); ps.isValid()) apvts.replaceState (ps);
    currentPreset = (int) t.getProperty ("preset", 0);
    try { pat = patternFromJson (json::parse (t.getProperty ("pattern").toString().toStdString())); }
    catch (...) { if (! presetList.empty()) pat = presetList[(size_t) juce::jlimit (0, (int) presetList.size() - 1, currentPreset)]; }
    const auto parts = juce::StringArray::fromTokens (t.getProperty ("sounds").toString(), ",", "");
    for (int i = 0; i < kLanes && i < parts.size(); ++i) sel[(size_t) i] = juce::jlimit (0, kSoundsPerLane - 1, parts[i].getIntValue());
    mutes = (uint32_t) (int) t.getProperty ("mutes", 0); solos = (uint32_t) (int) t.getProperty ("solos", 0);
    publish();
}

juce::AudioProcessorEditor* MobiusProcessor::createEditor() { return new MobiusEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MobiusProcessor(); }
