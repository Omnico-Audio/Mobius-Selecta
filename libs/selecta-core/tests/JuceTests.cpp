// Drives the demo plugin like a DAW would: a moving playhead, extra outputs, MIDI in and out, saved state.
//   selecta_juce_tests            run the tests
//   selecta_juce_tests shot.png   also draw the editor
#include "Demo.h"
#include <map>
#include <set>
using namespace selecta;

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (! (x)) { ++failures; if (failures < 30) std::printf ("  FAILED line %d  %s\n", __LINE__, #x); } } while (0)

struct Head : juce::AudioPlayHead
{
    double ppq = 0, bpm = 128; bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setPpqPosition (ppq); p.setBpm (bpm); p.setIsPlaying (playing); return p; }
};
struct Note { int64_t tick; int ch, note, vel; auto operator<=> (const Note&) const = default; };
struct Rig
{
    demo::Processor p; Head head; double sr = 48000; std::vector<Note> on; long offs = 0; std::map<int, int> held; bool bad = false;
    std::array<float, 8> peak {};
    explicit Rig (bool allOutputs = false)
    {
        if (allOutputs) { auto l = p.getBusesLayout(); for (auto& b : l.outputBuses) b = juce::AudioChannelSet::stereo(); CHECK (p.setBusesLayout (l)); }
        p.setPlayHead (&head); p.setRateAndBufferSizeDetails (sr, 2048); p.prepareToPlay (sr, 2048);
    }
    void set (const char* id, float v) { auto* q = p.params.getParameter (id); q->setValueNotifyingHost (q->convertTo0to1 (v)); }
    void run (double beats, int block, juce::MidiBuffer in = {})
    {
        const double end = head.ppq + beats;
        while (head.ppq < end - 1e-9)
        {
            const int n = (int) std::min<double> (block, std::ceil ((end - head.ppq) * 60 / head.bpm * sr));
            juce::AudioBuffer<float> a (p.getTotalNumOutputChannels(), n); juce::MidiBuffer m; m.swapWith (in);
            p.processBlock (a, m);
            for (int o = 0; o < 8; ++o) if (auto* bus = p.getBus (false, o); bus->isEnabled()) peak[(size_t) o] = std::max (peak[(size_t) o], p.getBusBuffer (a, false, o).getMagnitude (0, n));
            collect (m);
            if (head.playing) head.ppq += n / sr * head.bpm / 60;
        }
    }
    void collect (const juce::MidiBuffer& m)
    {
        for (const auto x : m)
        {
            const auto msg = x.getMessage(); const int key = msg.getChannel() * 128 + msg.getNoteNumber();
            if (msg.isNoteOn()) { if (held[key]++) bad = true; on.push_back ({ (int64_t) std::llround ((head.ppq + x.samplePosition / sr * head.bpm / 60) * kPPQ / 5.0), msg.getChannel(), msg.getNoteNumber(), msg.getVelocity() }); }
            else if (msg.isNoteOff()) { if (--held[key] < 0) bad = true; ++offs; }
        }
    }
};
static std::vector<Note> between (const std::vector<Note>& v, int64_t a, int64_t b) { std::vector<Note> o; for (auto n : v) if (n.tick >= a / 5 && n.tick < b / 5 - 1) { n.tick -= a / 5; o.push_back (n); } std::sort (o.begin(), o.end()); return o; }
static bool alike (const std::vector<Note>& a, const std::vector<Note>& b) { if (a.size() != b.size()) return false; for (size_t i = 0; i < a.size(); ++i) if (std::abs (a[i].tick - b[i].tick) > 1 || a[i].note != b[i].note || a[i].vel != b[i].vel) return false; return true; }

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
    { // Phrase Lock through the whole plugin, and block size must not matter
        Rig a, b; a.set ("phraseLength", 1); b.set ("phraseLength", 1);     // 8 bars
        a.run (64, 512); b.run (64, 1531); // 16 bars
        CHECK (a.on.size() > 300 && ! a.bad && ! b.bad);
        const auto p1 = between (a.on, 0, 8 * kTicksBar), p2 = between (a.on, 8 * kTicksBar, 16 * kTicksBar);
        CHECK (alike (p1, p2));                                             // the 5-step and 7-beat lanes are back on 1
        CHECK (alike (p1, between (b.on, 0, 8 * kTicksBar)));
        Rig c; c.set ("phraseLength", 0); c.run (64, 512);
        CHECK (! alike (between (c.on, 0, 8 * kTicksBar), between (c.on, 8 * kTicksBar, 16 * kTicksBar))); // and without it they are not
        a.head.playing = false; a.run (0.0, 512); juce::AudioBuffer<float> x (2, 512); juce::MidiBuffer m; a.p.processBlock (x, m); a.collect (m);
        CHECK ((long) a.on.size() == a.offs);                              // stopping leaves no note hanging
        std::printf ("Phrase Lock in the plugin: %zu notes, phrases identical\n", a.on.size());
    }
    { // Outputs
        Rig r; r.p.routing.outs.byGroup (demo::kRoles); r.p.setRouting (r.p.routing); r.run (8, 512);
        CHECK (r.peak[0] > 0.1f && r.p.getTotalNumOutputChannels() == 2);  // outputs off: everything falls back to Main
        Rig s (true); s.p.routing.outs.byGroup (demo::kRoles); s.p.routing.outs.duckOutput = 7; s.p.setRouting (s.p.routing); s.run (8, 512);
        CHECK (s.p.getTotalNumOutputChannels() == 16);
        CHECK (s.peak[1] > 0.1f && s.peak[2] > 0.01f && s.peak[3] > 0.01f && s.peak[5] > 0.01f && s.peak[7] > 0.5f);
        Rig k (true); k.p.routing.outs = s.p.routing.outs; k.p.setRouting (k.p.routing); k.set ("p1_mute", 1); k.run (8, 512);
        CHECK (k.peak[1] == 0.f && k.peak[7] > 0.5f);                      // the kick is muted and the duck signal still runs
        Rig q; q.set ("internal", 0); q.run (8, 512); CHECK (q.peak[0] == 0.f && q.on.size() > 20); // MIDI only
        Rig z; z.set ("midiOut", 0); z.run (8, 512); CHECK (z.on.empty() && z.peak[0] > 0.1f);
        std::printf ("Outputs: 8 stereo, fallback to Main, duck output independent of the kick\n");
    }
    { // A pattern change asked for mid-bar lands on the bar; on the phrase if told to
        Rig r; r.set ("phraseLength", 1); r.run (5, 512); r.set ("pattern", 1); r.run (11, 512);
        const auto kick = [&] (int64_t t) { return std::any_of (r.on.begin(), r.on.end(), [&] (auto& n) { return n.note == 36 && std::abs (n.tick - t / 5) <= 1; }); };
        CHECK (kick (6 * 840) && kick (7 * 840));                          // rest of bar 2: still four to the floor
        CHECK (kick (8 * 840) && ! kick (9 * 840) && kick (10 * 840 + 420) && ! kick (13 * 840)); // bar 3 on: 2-step
        r.set ("changeAt", 3); r.set ("pattern", 0); r.run (24, 512);
        CHECK (! kick (29 * 840) && kick (33 * 840));                      // waits for the 8-bar line at beat 32
    }
    { // Morph: always exactly one kick pattern, full hats at 0, B at 100
        for (float x : { 0.f, 30.f, 70.f, 100.f }) { Rig r; r.set ("morph", x); r.run (4, 512); int kicks = 0; for (auto& n : r.on) kicks += n.note == 36 && n.tick < kTicksBar / 5; CHECK (kicks == (x < 50 ? 4 : 2)); }
        Rig r; r.run (4.5, 256); r.set ("hold", 1); r.run (1, 256); r.set ("hold", 0); r.run (14, 256);   // hold for a beat in bar 2
        const auto kick = [&] (int64_t t) { return std::any_of (r.on.begin(), r.on.end(), [&] (auto& n) { return n.note == 36 && std::abs (n.tick - t / 5) <= 1; }); };
        CHECK (kick (8 * 840) && kick (9 * 840) && kick (13 * 840));       // back to A by itself on the next bar
    }
    { // MIDI learn, through to the host's parameter
        Rig r; r.p.learn->learn ("morph", MidiLearn::Mode::Knob);
        juce::MidiBuffer m; m.addEvent (juce::MidiMessage::controllerEvent (3, 21, 0), 0); r.run (0.05, 512, m); CHECK (r.p.learn->learning().isEmpty());
        m.clear(); m.addEvent (juce::MidiMessage::controllerEvent (3, 21, 0), 0); m.addEvent (juce::MidiMessage::controllerEvent (3, 21, 127), 10); r.run (0.05, 512, m); pump (80);
        CHECK (r.p.params.getRawParameterValue ("morph")->load() > 99.f);
        // Saved with the project, along with routing and snapshots
        applyDevice (Device::TR8S, demo::kRoles, r.p.routing.routes); r.p.routing.outs.byGroup (demo::kRoles); r.p.routing.outs.duckOutput = 7; r.p.setRouting (r.p.routing); r.p.storeSnapshot (3); r.set ("p2_tune", -5);
        juce::MemoryBlock state; r.p.getStateInformation (state);
        Rig s; s.p.setStateInformation (state.getData(), (int) state.getSize());
        CHECK (s.p.routing.routes[5].note == 51 && s.p.routing.outs.duckOutput == 7 && s.p.routing.outs.out[2] == 3 && s.p.model().snapshots[3].filled && std::abs (s.p.model().snapshots[3].morph - 100) < 0.5f);
        CHECK (std::abs (s.p.params.getRawParameterValue ("p2_tune")->load() + 5) < 0.01f);
        CHECK (s.p.learn->toState().getNumChildren() == 1 && s.p.learn->toState().getChild (0)["num"].equals (21));
        s.p.setStateInformation ("rubbish", 7); CHECK (s.p.model().snapshots[3].filled);
    }
    { // Undo, and edits while playing never cost a hit
        Rig r; const auto before = r.p.model().patterns[0].size();
        r.p.edit ("Clear", [] (demo::Model& m) { m.patterns[0].clear(); }); CHECK (r.p.history.undoText() == "Undo Clear"); r.p.undo(); CHECK (r.p.model().patterns[0].size() == before);
        Rig quiet; quiet.run (32, 256);
        Rig busy; for (int i = 0; i < 1024; ++i) { busy.p.edit ("Touch", [] (demo::Model&) {}, "g"); busy.run (1 / 32.0, 256); }
        CHECK (quiet.on.size() == busy.on.size());
        std::printf ("1024 edits during 8 bars: %zu notes, same as without edits\n", busy.on.size());
    }
    { // MIDI clips, read back by JUCE
        Rig r; r.set ("phraseLength", 1); r.run (40, 512);
        for (bool played : { false, true })
        {
            const auto f = r.p.makeClip (played); CHECK (f.existsAsFile());
            juce::FileInputStream in (f); juce::MidiFile mf; CHECK (mf.readFrom (in) && mf.getTimeFormat() == 840 && mf.getNumTracks() == 2);
            std::vector<Note> n; for (auto* e : *mf.getTrack (1)) if (e->message.isNoteOn()) n.push_back ({ (int64_t) std::llround (e->message.getTimeStamp() / 5), e->message.getChannel(), e->message.getNoteNumber(), e->message.getVelocity() });
            std::sort (n.begin(), n.end());
            const int64_t from = played ? 2 * kTicksBar : 0; // 10 bars played: the last 8 are 3-10
            CHECK (alike (n, between (r.on, from, from + 8 * kTicksBar)));
            std::printf ("%s: %zu notes match what was played\n", played ? "Last bars played" : "Drag-out phrase", n.size());
        }
    }
    { // Parameters a DAW sees
        demo::Processor p; std::set<juce::String> ids; for (auto* q : p.getParameters()) if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*> (q)) CHECK (ids.insert (w->paramID).second && w->name.isNotEmpty());
        for (auto* id : { "pattern", "morph", "p1_tune", "p1_level", "p1_mute", "p7_mute" }) CHECK (ids.count (id) == 1);
        CHECK (p.producesMidi() && p.getBusCount (false) == 8);
    }
    if (argc > 1)
    {
        Rig r; r.p.storeSnapshot (0); r.set ("morph", 35); std::unique_ptr<juce::AudioProcessorEditor> e (r.p.createEditor());
        for (int i = 0; i < 48; ++i) { r.run (1, 512); pump (15); }
        r.p.edit ("Mutate", [] (demo::Model&) {}); pump (120);
        const auto img = e->createComponentSnapshot (e->getLocalBounds(), true, 2.f);
        juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])); out.deleteFile(); juce::FileOutputStream os (out); juce::PNGImageFormat().writeImageToStream (img, os);
    }
    std::printf ("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
