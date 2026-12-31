// Copyright (c) 2026 Omnico Audio. All rights reserved.
// The whole plugin, driven the way a DAW drives it.
#include "../Source/plugin/PluginEditor.h"
#include <cstdio>
#include <map>
#include <set>

using namespace mobius;
static int checks = 0, fails = 0;
static void ok (bool c, const juce::String& m) { ++checks; if (! c) { ++fails; std::printf ("FAIL %s\n", m.toRawUTF8()); } }
static void pump (int ms = 40) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

struct Head : juce::AudioPlayHead
{
    double ppq = 0, bpm = 120; bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo i; i.setPpqPosition (ppq); i.setBpm (bpm); i.setIsPlaying (playing); i.setTimeSignature (TimeSignature { 4, 4 }); return i;
    }
};
struct Note { double tick; int note, vel; };
struct Rig
{
    std::unique_ptr<MobiusProcessor> owned = std::make_unique<MobiusProcessor>(); MobiusProcessor& p = *owned; // on the heap: Windows gives a program 1 MB of stack
    Head head; juce::AudioBuffer<float> buf; int block; std::vector<Note> notes; std::multiset<int> held; int stuck = 0, midiEvents = 0; std::vector<float> peak;
    explicit Rig (int b = 512, bool outs = false) : block (b)
    {
        if (outs) { auto l = p.getBusesLayout(); for (auto& o : l.outputBuses) o = juce::AudioChannelSet::stereo(); ok (p.setBusesLayout (l), "eight stereo outputs are accepted"); }
        p.setRateAndBufferSizeDetails (48000, b); p.setPlayHead (&head); p.prepareToPlay (48000, b);
        buf.setSize (p.getTotalNumOutputChannels(), b); peak.assign ((size_t) buf.getNumChannels(), 0);
    }
    void run (double beats)
    {
        const double end = head.ppq + beats - 1e-9, perBlock = block * head.bpm / 60 / 48000;
        while (head.ppq < end)
        {
            juce::MidiBuffer m; p.processBlock (buf, m);
            for (const auto x : m)
            {
                const auto g = x.getMessage(); ++midiEvents;
                if (g.isNoteOn()) { notes.push_back ({ (head.ppq + x.samplePosition * head.bpm / 60 / 48000) * 840, g.getNoteNumber(), g.getVelocity() }); held.insert (g.getNoteNumber()); }
                else if (auto it = held.find (g.getNoteNumber()); it != held.end()) held.erase (it); else ++stuck;
            }
            for (int c = 0; c < buf.getNumChannels(); ++c) peak[(size_t) c] = std::max (peak[(size_t) c], buf.getMagnitude (c, 0, block));
            head.ppq += perBlock;
        }
    }
    std::vector<Note> take (double beats) { notes.clear(); run (beats); return notes; }
    int preset (const char* name) { for (size_t i = 0; i < p.presets().size(); ++i) if (p.presets()[i].name == name) { p.loadPreset ((int) i); return (int) i; } ok (false, juce::String ("preset ") + name); return -1; }
};
static bool sameNotes (const std::vector<Note>& a, const std::vector<Note>& b, double shift, double slack = 12)
{
    if (a.size() != b.size()) return false;
    std::multimap<int, double> left; for (auto& n : b) left.emplace (n.note * 1000 + n.vel, n.tick);
    for (auto& n : a)
    {
        auto [lo, hi] = left.equal_range (n.note * 1000 + n.vel); auto it = std::find_if (lo, hi, [&] (auto& x) { return std::abs (x.second - (n.tick + shift)) <= slack; });
        if (it == hi) return false; left.erase (it);
    }
    return true;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    // Every preset: MIDI out is the engine's events by the sound heard, and nothing is left hanging
    {
        Rig r (333);
        for (size_t i = 0; i < r.p.presets().size(); ++i)
        {
            r.head.playing = false; r.run (0.1); r.head.ppq = 0; r.head.playing = true;
            r.p.loadPreset ((int) i); const auto& pt = r.p.presets()[i]; r.head.bpm = pt.bpm;
            const auto got = r.take (16);
            std::multiset<int> a, b; std::map<std::pair<int64_t, int>, int> once;   // one note per sound per instant
            for (auto& e : render (pt, 0, 16 * 840, allCycles (pt))) { const auto h = toHit (e); if (h.time() < 16 * 840 - 20) { auto& v = once[{ std::llround (h.time() * 8), e.sound }]; v = std::max (v, e.vel); } }
            for (auto& [k, v] : once) a.insert (MobiusProcessor::midiNoteFor (k.second) * 1000 + v);
            for (auto& n : got) if (n.tick < 16 * 840 - 20) b.insert (n.note * 1000 + n.vel);
            ok (a == b, juce::String::fromUTF8 (pt.name.c_str()) + ": MIDI out matches the engine, flips included (" + juce::String ((int) a.size()) + " and " + juce::String ((int) b.size()) + ")");
        }
        r.head.playing = false; r.run (0.2);
        ok (r.held.empty() && r.stuck == 0, "no hanging notes");
    }
    { Rig r; ok (r.p.param ("phraseLength") < 0.5f && r.p.param ("morph") == 0 && r.p.param ("floorGuard") < 0.5f && ! r.p.club().on, "a new instance starts with every shared module neutral"); }
    { // saved straight after automation moved a flip setting, before the timer has run
        Rig a, b; a.p.setParam ("twist", 22); a.p.setParam ("cycle", 3);
        juce::MemoryBlock one, two; a.p.getStateInformation (one);
        b.p.setStateInformation (one.getData(), (int) one.getSize()); b.p.getStateInformation (two);
        ok (one == two, "a project saved mid-automation reopens and saves the same");
    }
    // Flip now: anchored kick unchanged, the rest flips, and it returns on the bar line
    {
        Rig r; r.p.loadPreset (0); r.p.editParam ("cycle", 0, "cycle"); r.p.setParam ("phraseLength", 0);   // "same": nothing flips by itself
        const auto bar = [&] (int n) { std::vector<Note> v; for (auto& x : r.notes) if (x.tick >= n * 3360 - 6 && x.tick < (n + 1) * 3360 - 6) v.push_back (x); return v; };
        const auto kicks = [] (std::vector<Note> v) { std::erase_if (v, [] (auto& n) { return n.note != 36; }); return v; };
        r.run (7.95); r.p.setParam ("hold", 1);            // just before bar 3
        r.run (5); r.p.setParam ("hold", 0);               // let go inside bar 4
        r.run (12);
        ok (! bar (0).empty() && sameNotes (bar (0), bar (1), 3360), "with the cycle on same, bars repeat");
        ok (! sameNotes (bar (0), bar (2), 2 * 3360) && sameNotes (bar (2), bar (3), 3360), "flip now flips, and holds to the end of the bar you let go in");
        ok (r.p.pattern().mobius.lanes[0].anchor && ! kicks (bar (0)).empty() && sameNotes (kicks (bar (0)), kicks (bar (2)), 2 * 3360), "the anchored kick plays on through it");
        ok (sameNotes (bar (0), bar (4), 4 * 3360), "then the loop is back");
    }
    // The dragged clip is what you hear
    for (auto* name : { "Maqsum clap swap", "Threes to twos", "Two-step kick switch" })
    {
        Rig r; r.preset (name); r.p.setParam ("morph", 40); r.p.setParam ("phraseLength", 1); r.p.setParam ("floorGuard", 1);
        r.head.bpm = r.p.pattern().bpm; r.head.playing = true;
        const auto heard = r.take (32.0);
        const auto f = r.p.makeClip (false); juce::FileInputStream in (f); juce::MidiFile mf; ok (mf.readFrom (in), "clip reads back");
        std::vector<Note> clip; for (int t = 0; t < mf.getNumTracks(); ++t) for (auto* e : *mf.getTrack (t)) if (e->message.isNoteOn()) clip.push_back ({ e->message.getTimeStamp(), e->message.getNoteNumber(), e->message.getVelocity() });
        std::vector<Note> h; for (auto& n : heard) if (n.tick < 32 * 840 - 5) h.push_back (n);
        ok (sameNotes (h, clip, 0), juce::String (name) + ": MIDI drag-out equals playback (" + juce::String ((int) h.size()) + " and " + juce::String ((int) clip.size()) + ")");
        const auto pf = r.p.makeClip (true); ok (pf.existsAsFile(), "last bars played drops a clip");
    }
    // Snapshots land on the bar, edits work on a copy, undo walks back, and everything saves
    {
        Rig r; r.p.setParam ("phraseLength", 0); r.p.loadPreset (3); const auto A = r.p.pattern().name; r.p.storeSnapshot (0); r.p.loadPreset (20); const auto B = r.p.pattern().name;
        r.run (1); r.p.setParam ("snapshot", 1); r.run (1); ok (r.p.pattern().name == B, "a snapshot waits for the bar line"); r.run (2.2); ok (r.p.pattern().name == A, "then plays");
        const int first = r.p.pattern().rows[1].steps.empty() ? 0 : r.p.pattern().rows[1].steps.begin()->first; juce::ignoreUnused (first);
        Step st; st.velocity = 77; r.p.setStep (6, 13, st); r.p.setStep (6, 14, st);      // twice before the bar turns over
        ok (r.p.pattern().name == A && r.p.pattern().rows[6].steps.count (13) && r.p.pattern().rows[6].steps.count (14), "both edits kept, on a copy of the snapshot");
        r.p.undo(); ok (! r.p.pattern().rows[6].steps.count (14) && r.p.pattern().rows[6].steps.count (13), "undo takes back one edit");
        r.p.undo(); ok (r.p.pattern().name == B, "and the next goes back to what was there"); r.p.redo(); ok (r.p.pattern().name == A, "redo");
        r.p.beginGesture(); for (int v = 20; v < 90; ++v) { st.velocity = v; r.p.setStep (5, 3, st); } r.p.endGesture(); r.p.undo(); ok (! r.p.pattern().rows[5].steps.count (3) || r.p.pattern().rows[5].steps.at (3).velocity < 20 || r.p.presets()[3].rows[5].steps.count (3), "one drag is one undo");
        r.p.toggleMute (2); auto rt = r.p.routing(); rt.routes[3].note = 61; rt.outs.oneEach (7); rt.outs.duckOutput = 7; r.p.setRouting (rt); r.p.setClub ({ true, 0.7f, 0.2f, 5 });
        juce::MemoryBlock mb; r.p.getStateInformation (mb); Rig q; q.p.setStateInformation (mb.getData(), (int) mb.getSize());
        ok (patternToJson (q.p.pattern()) == patternToJson (r.p.pattern()) && q.p.snapshotFilled (0) && ! q.p.snapshotFilled (1) && q.p.muted (2) && q.p.routing().routes[3].note == 61 && q.p.routing().outs.duckOutput == 7 && q.p.club() == r.p.club(), "a saved project comes back whole");
        for (int i = 0; i < 80 && q.p.kitIsBuilding(); ++i) { q.run (0.2); pump(); } ok (! q.p.kitIsBuilding(), "Club Pass finishes while playing"); q.run (4); ok (q.peak[0] > 0.05f && q.peak[0] < 4, "and still makes sound");
    }
    // Outputs: every sound on its own, and the kick key works with the kick muted
    {
        Rig r (256, true); r.p.loadPreset (0); auto rt = r.p.routing(); rt.outs.oneEach (7); rt.outs.duckOutput = 7; r.p.setRouting (rt); r.p.toggleMute (0); r.run (8);
        ok (r.peak[0] == 0 && r.peak[2] > 0.01f, "muted kick is silent on Main while the snare has its own output"); ok (r.peak[14] > 0.5f, "the kick key still fires");
        r.p.setParam ("internal", 0); r.run (8); std::fill (r.peak.begin(), r.peak.end(), 0.f); const auto m = r.take (4); ok (r.peak[2] == 0 && ! m.empty(), "sounds off, MIDI on");
        r.p.setParam ("midiOut", 0); r.run (1); ok (r.take (4).empty() && r.held.empty(), "MIDI off lets go of every note");
    }
    // A project saved by 0.3
    {
        Rig a; juce::MemoryBlock mb; a.p.loadPreset (7); a.p.getStateInformation (mb);
        auto t = juce::ValueTree::fromXml (*juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize()));
        t.setProperty ("version", 1, nullptr); t.setProperty ("mutes", 4, nullptr); for (auto* n : { "Routing", "MidiLearn", "Snapshots" }) t.removeChild (t.getChildWithName (n), nullptr);
        juce::MemoryBlock old; juce::AudioProcessor::copyXmlToBinary (*t.createXml(), old); Rig b; b.p.setStateInformation (old.getData(), (int) old.getSize());
        ok (b.p.muted (2) && ! b.p.muted (0) && b.p.param ("phraseLength") < 0.5f && b.p.routing().routes[4].note == 45 && b.p.routing().routes[5].note == 70 && b.p.routing().routes[6].note == 75, "0.3 state keeps its mutes, its drift and its notes");
    }
    // Dragging a macro moves from where it was, through repaints
    {
        Rig r; std::unique_ptr<juce::AudioProcessorEditor> ed (r.p.createEditor()); auto* v = dynamic_cast<MobiusView*> (ed->getChildComponent (0));
        v->showTab (2); auto shot = [&] { ed->createComponentSnapshot (ed->getLocalBounds()); }; shot();
        const auto src = juce::Desktop::getInstance().getMainMouseSource(); const juce::Point<float> at (60, 605);
        auto ev = [&] (juce::Point<float> p) { return juce::MouseEvent (src, p, juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, v, v, {}, at, {}, 1, true); };
        r.p.setParam ("twist", 80); shot(); v->mouseDown (ev (at)); shot(); v->mouseDrag (ev (at.translated (-10, 0))); shot(); v->mouseDrag (ev (at.translated (-20, 0))); const float t = r.p.param ("twist"); v->mouseUp (ev (at));
        ok (t > 60 && t < 79, "TWIST follows the drag (" + juce::String (t) + ")"); r.p.undo(); ok (std::abs (r.p.param ("twist") - 80) < 0.6f || r.p.param ("twist") > 79, "and undoes in one");
        for (int i = 0; i < 6; ++i) { v->showTab (i); shot(); pump (20); }
    }
    std::printf ("%d/%d plugin checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
