// selecta-core tests. No JUCE, no test framework: prints what failed and returns non-zero.
#include "Signals.h"
#include "selecta/ClubPass.h"
#include "selecta/FirstSession.h"
#include "selecta/FloorMeter.h"
#include "selecta/HostKit.h"
#include "selecta/LiveState.h"
#include "selecta/MidiClip.h"
#include "selecta/Perform.h"
#include "selecta/PhraseLock.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <new>
#include <set>
#include <sstream>
#include <thread>

using namespace selecta;

// ---- allocation counter: proves the audio-thread code does not allocate
static thread_local long gAllocs = 0;
void* operator new (std::size_t n) { ++gAllocs; if (void* p = std::malloc (n ? n : 1)) return p; throw std::bad_alloc(); }
void* operator new (std::size_t n, const std::nothrow_t&) noexcept { ++gAllocs; return std::malloc (n ? n : 1); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (! (x)) { ++failures; if (failures < 40) std::printf ("  FAILED %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static void section (const char* n) { std::printf ("%s\n", n); }

// ---------------------------------------------------------------------------------------------------------------
static void phraseLock()
{
    section ("Phrase Lock");
    for (int bars : { 8, 16, 32 })
        for (auto landing : { Landing::Cut, Landing::Cadence })
            for (int64_t cycle : { 210 * 3, 210 * 5, 210 * 7, 210 * 12, 210 * 16, 140 * 11, 3360 * 3, 3360 * 5, 3360 * 40 })
                for (int64_t origin : { 0, 3360 * 4, -777 })
                {
                    PhraseLock p { bars, kTicksBar, origin, landing };
                    const int64_t L = p.phraseTicks();
                    for (int k = -2; k < 4; ++k) CHECK (p.localPosition<int64_t> (origin + k * L, cycle) == 0); // every lane is on its 1 at every phrase line
                    if (landing == Landing::Cadence && cycle < L)
                        CHECK (floorMod (p.localPosition<int64_t> (origin + L - 1, cycle), cycle) == cycle - 1); // and arrives there having just finished a pass

                    // Whatever the block size, the pieces cover the range once, in order, and agree with localPosition
                    for (int64_t block : { 1000, 3361 })
                    {
                        int64_t covered = origin - 5000;
                        for (int64_t t = origin - 5000; t < origin + 2 * L + 100; t += block)
                            p.segments<int64_t> (t, t + block, cycle, false, [&] (const PhraseLock::Segment<int64_t>& s)
                            {
                                CHECK (s.songStart == covered);
                                CHECK (s.localEnd > s.localStart && s.localStart >= 0);
                                CHECK (s.localStart == p.localPosition<int64_t> (s.songStart, cycle));
                                covered += s.localEnd - s.localStart;
                                CHECK (s.localEnd - 1 == p.localPosition<int64_t> (covered - 1, cycle));
                            });
                    }
                }
    PhraseLock p { 16, kTicksBar, 0, Landing::Cut };
    CHECK (p.localPosition<int64_t> (1000000, 210 * 5, true) == 1000000);  // drift is opt-in and changes nothing
    PhraseLock off { 0 };
    CHECK (! off.on() && off.localPosition<int64_t> (1000000, 210 * 5) == 1000000);
    CHECK (p.fit (210 * 5).wholePasses == 51 && p.fit (210 * 5).leftover == 210 && ! p.fit (210 * 5).exact);
    CHECK (p.fit (3360).exact);
    const double phi = 1.6180339887 * 840; // a lane at an irrational ratio still lands on every phrase line
    for (int k = 0; k < 5; ++k) CHECK (std::abs (p.localPosition<double> (k * 53760.0, phi)) < 1e-6);

    // next boundary
    CHECK (p.next (0, Quantize::Phrase) == 0 && p.next (1, Quantize::Phrase) == 53760 && p.next (53760, Quantize::Bar) == 53760 && p.next (3361, Quantize::Bar) == 6720 && p.next (5, Quantize::Now) == 5);
    CHECK (p.next (-1, Quantize::Bar) == 0 && p.next (841, Quantize::Beat) == 1680);

    // realignment: 5 against 7 sixteenths meets only every 35 without the lock; 16/15/14/13 takes 682.5 bars
    const int64_t a[] { 210 * 16, 210 * 15, 210 * 14, 210 * 13 };
    CHECK (off.nextAlignment (0, a) == 210LL * 21840);
    CHECK (p.nextAlignment (100, a) == 53760);
    const int64_t two[] { 210 * 5, 210 * 7 };
    CHECK (off.nextAlignment (0, two) == 210 * 35 && p.nextAlignment (0, two) == 210 * 35);

    QueuedChange<int> q; int got = 0; int64_t when = 0;
    q.request (7, Quantize::Phrase, 100, p);
    CHECK (! q.poll (100, 5000, [&] (int v, int64_t t) { got = v; when = t; }));
    CHECK (q.poll (53000, 54000, [&] (int v, int64_t t) { got = v; when = t; }) && got == 7 && when == 53760 && ! q.pending());
    CHECK (PhraseLock::phraseSeed (99, 0) == 99 && PhraseLock::phraseSeed (99, 1) != 99 && PhraseLock::phraseSeed (99, 1) != PhraseLock::phraseSeed (99, 2));

    const long before = gAllocs;
    p.segments<int64_t> (0, 100000, 1050, false, [] (const auto&) {});
    CHECK (gAllocs == before);
}

/** The same lanes through Polly's own engine (recorded in polly_resets.txt) and through Phrase Lock. */
static void pollyParity()
{
    section ("Phrase Lock against Polly's own lane resets");
    std::ifstream f (SELECTA_REFERENCE_DIR "/polly_resets.txt");
    std::string line; int lanes = 0, events = 0;
    while (std::getline (f, line))
    {
        std::istringstream in (line);
        int len, div, bars, policy, n; in >> len >> div >> bars >> policy >> n;
        std::vector<std::pair<int64_t, int>> want, have;
        for (int i = 0; i < n; ++i) { int64_t t; char c; int s; in >> t >> c >> s; want.push_back ({ t, s }); }
        const int64_t step = kPPQ / div, cycle = step * len;
        PhraseLock p { bars, kTicksBar, 0, policy == 1 ? Landing::Cadence : Landing::Cut };
        for (int64_t t = 0; t < 2 * p.phraseTicks(); t += 500)
            p.segments<int64_t> (t, std::min (t + 500, 2 * p.phraseTicks()), cycle, policy == 2, [&] (const PhraseLock::Segment<int64_t>& s)
            {
                for (int64_t k = -floorDiv (-s.localStart, step); k * step < s.localEnd; ++k)
                    have.push_back ({ s.songStart + k * step - s.localStart, (int) (k % len) });
            });
        CHECK (want.size() > 0 && want == have);
        ++lanes; events += n;
    }
    CHECK (lanes == 72);
    std::printf ("  %d lanes, %d steps identical\n", lanes, events);
}

// ---------------------------------------------------------------------------------------------------------------
static void selectaOut()
{
    section ("Selecta Out");
    const std::vector<Role> seven { Role::Kick, Role::Snare, Role::ClosedHat, Role::Rim, Role::Tom, Role::Shaker, Role::Texture };
    const std::vector<Role> sixteen { Role::Kick, Role::Snare, Role::Rim, Role::Clap, Role::ClosedHat, Role::OpenHat, Role::Shaker, Role::Perc, Role::Kick, Role::Snare, Role::Tom, Role::Tom, Role::Perc, Role::Perc, Role::Cymbal, Role::Cymbal };
    std::array<LaneRoute, 16> r;
    auto rep = applyDevice (Device::TR8S, sixteen, r);
    CHECK (r[0].note == 36 && r[1].note == 38 && r[2].note == 37 && r[3].note == 39 && r[4].note == 42 && r[5].note == 46 && r[0].channel == 10 && r[8].note == 35 && r[9].note == 40);
    CHECK (rep.unrouted.empty() && rep.shared.empty());
    rep = applyDevice (Device::Digitakt, seven, std::span (r).first (7));
    for (int i = 0; i < 7; ++i) CHECK (r[(size_t) i].channel == i + 1 && r[(size_t) i].note == 60 && r[(size_t) i].send);
    rep = applyDevice (Device::Digitakt, sixteen, r);
    CHECK (rep.unrouted.size() == 8 && r[0].send && r[1].send && r[4].send);
    rep = applyDevice (Device::GeneralMidi, sixteen, r);
    for (auto& x : r) CHECK (x.note >= 35 && x.note <= 81);
    CHECK (rep.shared.empty());

    LaneRoute v; CHECK (v.map (0.2f) == 1 && v.map (300) == 127); v.fixedVelocity = 90; CHECK (v.map (5) == 90);

    // Random playing in random block sizes: every note-on gets its note-off, never two of one note at once, time in order
    SelectaOut out; out.prepare (48000);
    for (int i = 0; i < 16; ++i) out.routes[(size_t) i] = r[(size_t) i];
    std::map<int, int> held; uint32_t rng = 5; long ons = 0, offs = 0;
    const auto rand = [&] (int n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (int) (rng % (uint32_t) n); };
    std::array<LaneHit, 200> hits {};
    long allocs = 0;
    for (int b = 0; b < 4000; ++b)
    {
        const int n = 1 + rand (700), k = b % 100 == 0 ? 200 : rand (5);
        for (int i = 0; i < k; ++i) hits[(size_t) i] = { rand (16), rand (n), (float) (1 + rand (127)), rand (300) / 1000.0 };
        std::sort (hits.begin(), hits.begin() + k, [] (auto& x, auto& y) { return x.offset < y.offset; });
        if (b % 37 == 0) out.routes[3].channel = 1 + rand (16); // moving a lane to another channel must not strand its note
        int last = 0;
        const auto emit = [&] (int at, uint8_t s, uint8_t note, uint8_t vel)
        {
            CHECK (at >= last && at < n); last = at;
            const int key = (s & 15) * 128 + note;
            if ((s & 0xF0) == 0x90) { CHECK (vel > 0 && held[key] == 0); held[key] = 1; ++ons; } else { CHECK (held[key] == 1); held[key] = 0; ++offs; }
        };
        out.process (std::span<const LaneHit> (hits.data(), (size_t) k), n, emit);
    }
    out.releaseAll (0, [&] (int, uint8_t s, uint8_t note, uint8_t) { held[(s & 15) * 128 + note] = 0; ++offs; });
    CHECK (ons == offs && ons > 5000 && out.notesHeld() == 0);
    int count = 0;
    const long a0 = gAllocs;
    out.process (std::span<const LaneHit> (hits.data(), 4), 512, [&] (int, uint8_t, uint8_t, uint8_t) { ++count; });
    allocs = gAllocs - a0;
    CHECK (allocs == 0 && count >= 4);
    out.enabled = false; out.releaseAll (0, [] (int, uint8_t, uint8_t, uint8_t) {}); count = 0;
    out.process (std::span<const LaneHit> (hits.data(), 4), 512, [&] (int, uint8_t, uint8_t, uint8_t) { ++count; });
    CHECK (count == 0);
    out.internalSounds = false; CHECK (! out.playsInternally (0));
}

struct ParsedNote { int64_t on, off; int ch, note, vel; };
static bool parseMidi (const std::vector<uint8_t>& b, std::vector<ParsedNote>& notes, int64_t& end, int& ppq)
{
    size_t p = 0;
    const auto u32 = [&] { uint32_t v = 0; for (int i = 0; i < 4; ++i) v = v << 8 | b[p++]; return v; };
    const auto var = [&] { uint32_t v = 0; uint8_t c; do { c = b[p++]; v = v << 7 | (c & 127u); } while (c & 128); return v; };
    if (b.size() < 14 || u32() != 0x4D546864 || u32() != 6) return false;
    p += 2; const int tracks = b[p] << 8 | b[p + 1]; p += 2; ppq = b[p] << 8 | b[p + 1]; p += 2;
    for (int t = 0; t < tracks; ++t)
    {
        if (u32() != 0x4D54726B) return false;
        const size_t len = u32(), stop = p + len; int64_t at = 0; bool ended = false;
        std::map<int, size_t> open;
        while (p < stop)
        {
            at += var(); const uint8_t s = b[p++];
            if (s == 0xFF) { const uint8_t type = b[p++]; const uint32_t n = var(); p += n; if (type == 0x2F) { ended = true; end = at; } continue; }
            const int key = (s & 15) * 128 + b[p], v = b[p + 1]; p += 2;
            if ((s & 0xF0) == 0x90) { if (open.count (key)) return false; open[key] = notes.size(); notes.push_back ({ at, -1, (s & 15) + 1, key % 128, v }); }
            else { if (! open.count (key)) return false; notes[open[key]].off = at; open.erase (key); }
        }
        if (! ended || p != stop || ! open.empty()) return false;
    }
    return p == b.size();
}

static void midiClips()
{
    section ("MIDI clips and print to MIDI");
    std::vector<LaneRoute> routes (3); routes[1].note = 42; routes[2].send = false;
    std::vector<Hit> hits { { 0, 0, 0, 120, 100 }, { 210, 33.4, 1, 60, 400 }, { 420, 0, 1, 70, 100 }, { 3150, 100, 1, 80, 500 }, { 0, -20, 1, 50, 50 }, { 0, 0, 2, 100, 100 }, { 840, 0, 0, 90, 100 }, { 840, 0, 0, 110, 100 }, { 3360, 0, 0, 100, 100 } };
    std::vector<ParsedNote> n; int64_t end = 0; int ppq = 0;
    CHECK (parseMidi (writeMidiClip (hits, routes, { "Test \xC2\xB7 clip", 133.7, 4, 4, 3360 }), n, end, ppq));
    CHECK (ppq == 840 && end == 3360 && n.size() == 6); // the muted-out lane, the doubled kick and the hit in the next bar are gone
    for (auto& x : n) CHECK (x.off > x.on && x.off <= 3360 && x.on >= 0);
    CHECK (std::any_of (n.begin(), n.end(), [] (auto& x) { return x.on == 243 && x.off == 420 && x.note == 42; }));    // swing kept to the tick; cut by the next hat
    CHECK (std::any_of (n.begin(), n.end(), [] (auto& x) { return x.on == 840 && x.vel == 110; }));                    // the louder of two at once
    n.clear(); CHECK (parseMidi (writeMidiClip ({}, routes, { "", 120, 3, 8, 0 }), n, end, ppq) && n.empty());

    MidiCapture cap (256);
    cap.startTake();
    for (int b = 0; b < 10; ++b) for (int s = 0; s < 4; ++s) { cap.push ({ b * 3360 + s * 840, 0, 0, (float) (b + 1), 100 }); cap.advance (b * 3360 + s * 840 + 500); }
    auto t = cap.lastBars (4); // stopped in bar 10, so the last four complete bars are 6 to 9
    CHECK (t.bars == 4 && t.hits.size() == 16 && t.hits.front().tick == 0 && t.hits.front().velocity == 6 && t.hits.back().velocity == 9);
    CHECK (cap.lastBars (100).bars == 9);
    cap.startTake(); cap.advance (0); CHECK (cap.lastBars (4).hits.empty()); // a jump starts a new take
    cap.push ({ 100, 0, 0, 1, 1 }); cap.advance (3400); CHECK (cap.lastBars (4).bars == 1);
    const long a = gAllocs; cap.push ({}); cap.advance (1); cap.startTake(); CHECK (gAllocs == a);
    for (int i = 0; i < 400; ++i) cap.push ({}); CHECK (cap.droppedHits() > 0); // full: counted, never blocked
}

static void hostKit()
{
    section ("Host Kit");
    OutputMap m; const std::vector<Role> roles { Role::Kick, Role::Snare, Role::ClosedHat, Role::Texture };
    m.byGroup (roles);
    CHECK (m.outputFor (0, 0xFF) == 1 && m.outputFor (1, 0xFF) == 2 && m.outputFor (2, 0xFF) == 3 && m.outputFor (3, 0xFF) == 7);
    CHECK (m.outputFor (0, 0x01) == 0);                         // output off in the DAW: plays on Main
    m.duckOutput = 1; CHECK (m.outputFor (0, 0xFF) == 0);       // the duck output is not for lanes

    std::set<std::string> ids; const std::vector<std::string> names (16);
    for (auto& c : laneControls (names, {})) { CHECK (ids.insert (c.id).second); CHECK (c.min < c.max && c.def >= c.min && c.def <= c.max); }
    CHECK (ids.size() == 80 && ids.count ("p1_tune") && ids.count ("p16_mute")); // Pullup 1.15's own 80
    for (auto& c : performanceControls ({})) { CHECK (ids.insert (c.id).second); CHECK (c.kind != ControlSpec::Kind::Choice || (int) c.choices.size() == (int) c.max + 1); }

    DuckSource d; d.prepare (48000); d.settings.signal = DuckSettings::Signal::Envelope;
    std::vector<float> all, gain; std::array<float, 480> o {}, g {};
    const long a = gAllocs;
    float maxStep = 0, last = 0;
    for (int b = 0; b < 100; ++b)
    {
        if (b % 30 == 0) d.trigger (100, 127);
        if (b == 14) d.trigger (479, 60);                        // a softer kick while the last duck is still recovering
        d.render (o.data(), g.data(), 480);
        for (int i = 0; i < 480; ++i) { maxStep = std::max (maxStep, std::abs (o[(size_t) i] - last)); last = o[(size_t) i]; CHECK (last >= 0 && last <= 1 && std::abs (g[(size_t) i] - (1 - last)) < 1e-6); }
        if (b == 0) CHECK (o[99] == 0 && o[300] > 0.99f);
        if (b == 59) CHECK (o[479] < 1e-6f);   // fully recovered 290 ms later
    }
    CHECK (gAllocs == a && maxStep < 0.02f);                     // never jumps, so ducking with it cannot click
    d.settings.signal = DuckSettings::Signal::Key; d.reset(); d.trigger (0, 127); d.render (o.data(), nullptr, 480);
    CHECK (*std::max_element (o.begin(), o.end()) > 0.9f);
}

static void perform()
{
    section ("Perform layer");
    SnapshotBank<int> bank; CHECK (bank.get (0) == nullptr); bank.store (2, 42, "Drop"); CHECK (*bank.get (2) == 42 && bank.label (2) == "Drop" && bank.used() == 1 && bank.get (9) == nullptr);

    // Morph: A is a full groove, B a different one
    const std::vector<Role> roles { Role::Kick, Role::Snare, Role::ClosedHat };
    std::vector<Hit> A, B;
    for (int i = 0; i < 4; ++i) A.push_back ({ i * 840, 0, 0, 120, 100 });
    A.push_back ({ 840, 0, 1, 110, 100 }); A.push_back ({ 2520, 0, 1, 110, 100 });
    for (int i = 0; i < 16; ++i) A.push_back ({ i * 210, 0, 2, (float) (i % 4 == 2 ? 100 : 40), 50 });
    B = { { 0, 0, 0, 120, 100 }, { 2100, 0, 0, 115, 100 }, { 840, 0, 1, 90, 100 }, { 2520, 0, 1, 90, 100 }, { 1470, 0, 1, 35, 100 }, { 420, 0, 2, 90, 50 }, { 1260, 0, 2, 90, 50 } };
    MorphPlan plan; plan.build (A, B, roles);
    const auto play = [&] (float x) { std::vector<Hit> v; KickGate k; for (auto& h : plan.hits()) if (float vel = MorphPlan::plays (h, x, k.update (h.hit.tick, x)); vel > 0) { v.push_back (h.hit); v.back().velocity = vel; } return v; };
    const auto same = [] (std::vector<Hit> x, std::vector<Hit> y) { const auto lt = [] (const Hit& p, const Hit& q) { return std::tuple (p.tick, p.lane) < std::tuple (q.tick, q.lane); };
        std::sort (x.begin(), x.end(), lt); std::sort (y.begin(), y.end(), lt); if (x.size() != y.size()) return false;
        for (size_t i = 0; i < x.size(); ++i) if (x[i].tick != y[i].tick || x[i].lane != y[i].lane || x[i].velocity != y[i].velocity) return false; return true; };
    CHECK (same (play (0), A) && same (play (1), B));                                            // the ends are exactly A and B
    const auto kicks = [&] (float x) { int n = 0; for (auto& h : play (x)) n += h.lane == 0; return n; };
    for (float x = 0; x <= 1.001f; x += 0.02f) CHECK (kicks (x) == (x < 0.5f ? 4 : 2));          // always one whole kick pattern
    // The first hats to go are the quiet off-beat ones
    { auto v = play (0.3f); int quiet = 0, loud = 0; for (auto& h : v) if (h.lane == 2) (h.velocity < 50 ? quiet : loud)++; CHECK (loud == 4 && quiet < 12); }
    size_t prev = 99; for (float x = 0; x <= 1; x += 0.1f) { size_t n = 0; for (auto& h : play (x)) for (auto& a : A) n += a.tick == h.tick && a.lane == h.lane && a.lane == 2; CHECK (n <= prev); prev = n; } // hits leave and never come back
    { KickGate k; CHECK (! k.update (0, 0.f)); CHECK (! k.update (100, 0.9f)); CHECK (k.update (3360, 0.9f)); CHECK (k.update (3400, 0.f)); CHECK (! k.update (6720, 0.f)); } // hands over on the bar line only
    const float a1[] { 0, 0, 10 }, b1[] { 1, 1, 20 }; const bool st[] { false, true, false }; float o1[3]; morphValues (a1, b1, st, 0.4f, o1);
    CHECK (std::abs (o1[0] - 0.4f) < 1e-6 && o1[1] == 0 && std::abs (o1[2] - 14) < 1e-5);

    // Hold and latch
    PhraseLock p { 8 };
    HoldControl h; CHECK (! h.active (0));
    h.press (100, p); CHECK (h.active (100)); h.release (500, p); CHECK (h.active (3359)); CHECK (! h.active (3360));        // returns on the bar
    h.press (4000, p); h.latch(); h.release (4100, p); CHECK (h.active (4000) && h.active (900000) && h.isLatched());        // stays
    h.press (900100, p); CHECK (h.active (900100)); h.release (900200, p); CHECK (! h.active (p.next (900200, Quantize::Bar)));
    HoldControl w; w.startAt = Quantize::Bar; w.press (100, p); CHECK (! w.active (100)); w.release (200, p); CHECK (! w.active (3000)); CHECK (w.active (3360) && w.active (6719) && ! w.active (6720)); // a quick tap still gets its bar
    HoldControl z; z.startAt = Quantize::Bar; z.press (100, p); z.latch(); z.release (200, p); CHECK (z.active (3360) && z.active (99999));

    MuteGroups g; g.byRole (roles); g.toggle (0); CHECK (! g.allows (0) && g.allows (1)); g.toggle (0); CHECK (g.allows (0)); g.set (2, true); CHECK (! g.allows (2));

    ControlLane c; c.startRecording (0, 8 * kTicksBar);
    for (int64_t t = 0; t < 8 * kTicksBar; t += 300) c.write (t, (float) t / (8.f * kTicksBar));
    c.stopRecording(); CHECK (c.hasData());
    for (int64_t t = 500; t < 8 * kTicksBar - 500; t += 77) CHECK (std::abs (c.read (t + 8 * kTicksBar * 5, -1) - (float) t / (8.f * kTicksBar)) < 0.02f); // plays back in every later phrase
    std::vector<float> saved; for (int i = 0; i < c.steps(); ++i) saved.push_back (c.stored (i));
    ControlLane c2; c2.restore (saved); CHECK (c2.read (12345, -1) == c.read (12345, -1)); CHECK (ControlLane().read (5, 0.7f) == 0.7f);

    MidiLearn ml; std::map<int, float> val { { 1, 0.5f }, { 2, 0.f } };
    const auto get = [&] (int t) { return val[t]; }; const auto set = [&] (int t, float v) { val[t] = v; };
    CHECK (! ml.handle (0xB0, 20, 64, get, set)); ml.learn (1, MidiLearn::Mode::Knob); CHECK (ml.handle (0xB0, 20, 0, get, set) && ml.count() == 1 && ml.learning() == -1);
    ml.handle (0xB0, 20, 10, get, set); CHECK (val[1] == 0.5f);             // the knob is far away: no jump
    ml.handle (0xB0, 20, 70, get, set); CHECK (std::abs (val[1] - 70 / 127.f) < 1e-6); ml.handle (0xB0, 20, 90, get, set); CHECK (std::abs (val[1] - 90 / 127.f) < 1e-6);
    val[1] = 0.1f; ml.handle (0xB0, 20, 91, get, set); CHECK (val[1] == 0.1f); // a snapshot moved it: pick it up again
    ml.learn (2, MidiLearn::Mode::Toggle); CHECK (ml.handle (0x99, 40, 100, get, set)); val[2] = 0;
    ml.handle (0x99, 40, 100, get, set); CHECK (val[2] == 1); ml.handle (0x89, 40, 0, get, set); CHECK (val[2] == 1); ml.handle (0x99, 40, 90, get, set); CHECK (val[2] == 0);
    CHECK (! ml.handle (0x99, 41, 90, get, set) && ! ml.handle (0xB0, 123, 0, get, set)); // other pads and all-notes-off pass through
    ml.learn (3, MidiLearn::Mode::Knob); ml.handle (0xB0, 20, 5, get, set); CHECK (ml.count() == 2 && ml.binding (1).target == 3); // the knob now belongs to 3 alone
    { std::map<int, float> sv { { 9, 0.f } }; MidiLearn s; s.bind ({ 1, 7, false, 9, MidiLearn::Mode::Knob, true }); // a stepped control must not keep losing its knob
      const auto sg = [&] (int t) { return sv[t]; }; const auto ss = [&] (int t, float v) { sv[t] = std::round (v * 3) / 3; };
      for (int v = 0; v < 128; ++v) s.handle (0xB0, 7, (uint8_t) v, sg, ss);
      CHECK (sv[9] == 1.f); }
}

static void clubPassTests()
{
    section ("Club Pass");
    std::ifstream f (SELECTA_REFERENCE_DIR "/clubpass.txt");
    double worst = 0; int compared = 0;
    for (auto& c : signals::cases())
    {
        Audio a { signals::make (c.kind, c.sr, c.channels), c.sr };
        ClubSettings s; s.punch = c.punch; s.sub = c.sub; s.spanDb = c.span;
        const auto r = clubPass (a, (SoundKind) c.kind, s);
        CHECK (r.peakDb <= -0.99);
        int kind = -1, n = 0; f >> kind >> n; CHECK (kind == c.kind && n == a.frames());
        for (auto& ch : a.ch) for (int i = 0; i < a.frames(); i += signals::kEvery) { double want; f >> want; worst = std::max (worst, std::abs (want - ch[(size_t) i])); ++compared; }
    }
    CHECK (compared > 5000 && worst < 1e-4);
    std::printf ("  %d samples against Pullup 1.16, largest difference %.2g\n", compared, worst);

    CHECK (std::abs (semitonesToKey (440, 9)) < 1e-9);                                // A is in A minor
    CHECK (std::abs (semitonesToKey (466.16, 9)) > 0.9 && keyName (9) == "A minor" && keyName (12) == "C major" && keyName (-1) == "Off");
    for (double hz = 30; hz < 900; hz *= 1.013) for (int k = 0; k < 24; ++k) CHECK (std::abs (semitonesToKey (hz, k)) <= 1.0001);
    for (int key : { 0, 5, 9, 14 })
    {
        Audio a { signals::make (0, 44100, 1), 44100 }; ClubSettings s; s.key = key;
        const auto r = clubPass (a, SoundKind::Kick, s);
        CHECK (r.subHz >= 37 && r.subHz <= 76 && std::abs (semitonesToKey (r.subHz, key)) < 0.35);  // sub in the track's key
    }
    { Audio a { signals::make (0, 44100, 1), 44100 }, l { signals::make (1, 48000, 2), 48000 }; const int n = a.frames(); addLayer (a, l); CHECK (a.frames() == n && a.channels() == 1); }
    { Audio z { { std::vector<float> (1000) }, 44100 }; clubPass (z, SoundKind::Kick, {}); for (float v : z.ch[0]) CHECK (v == 0); Audio e; clubPass (e, SoundKind::Kick, {}); }
    double last = 1; for (auto k : { SoundKind::Kick, SoundKind::Snare, SoundKind::Rim, SoundKind::Hat, SoundKind::Shaker, SoundKind::Texture }) { CHECK (levelTargetDb (k, 24) < last); last = levelTargetDb (k, 24); }
}

static std::vector<Hit> bar (const char* k, const char* s, const char* h)
{
    std::vector<Hit> v; int lane = 0;
    for (auto* p : { k, s, h }) { for (int i = 0; p[i]; ++i) if (p[i] != '-') v.push_back ({ i * 210, 0, lane, p[i] == 'x' ? 110.f : 35.f, 100 }); ++lane; }
    return v;
}
static void floorMeter()
{
    section ("Floor Meter");
    const std::vector<Role> roles { Role::Kick, Role::Snare, Role::ClosedHat };
    const auto four = bar ("x---x---x---x---", "----x-------x---", "--x---x---x---x-"), garage = bar ("x---------x-----", "----x--o----x--o", "--x---x---x---x-");
    CHECK (measureFloor (four, roles).score == 100 && measureFloor (four, roles).syncopation == 0 && measureFloor (four, roles).pulse == 1);
    CHECK (! measureFloor (garage, roles).offFloor);
    const auto lost = bar ("-x-x---x-x---x-x", "--x--x----x---x-", "xxxxxxxxxxxxxxxx");
    const auto r = measureFloor (lost, roles); CHECK (r.offFloor && ! adviceFor (r).empty());
    const auto brk = bar ("----------------", "----------------", "x-x-x-x-x-x-x-x-"); CHECK (measureFloor (brk, roles).beatless && ! measureFloor (brk, roles).offFloor);
    CHECK (measureFloor ({}, roles).hits == 0);
    auto two = four; for (auto h : lost) { h.tick += kTicksBar; two.push_back (h); }
    CHECK (measureFloor (two, roles, kTicksBar).score == r.score && readFloor (two, roles, 2).offFloor && ! readFloor (two, roles, 2).advice.empty());

    auto fixedBar = lost; fixedBar.reserve (64); const long a = gAllocs;
    const auto g = guardFloor (fixedBar, four, roles); CHECK (gAllocs == a);
    CHECK (! g.after.offFloor && g.after.score > g.before.score && (g.restored & GuardResult::Kick) && ! guardNote (g).empty());
    for (auto& h : fixedBar) CHECK (std::any_of (lost.begin(), lost.end(), [&] (auto& x) { return x.tick == h.tick && x.lane == h.lane; }) || std::any_of (four.begin(), four.end(), [&] (auto& x) { return x.tick == h.tick && x.lane == h.lane; })); // nothing invented
    auto fine = garage; CHECK (guardFloor (fine, four, roles).restored == 0 && fine.size() == garage.size());
    auto bad = lost; CHECK (guardFloor (bad, lost, roles).writtenIsNoBetter && bad.size() == lost.size());
    auto quiet = brk; CHECK (guardFloor (quiet, four, roles).restored == 0);
}

static void firstSession()
{
    section ("First ten minutes");
    UndoHistory<int> u (0, 3); CHECK (! u.canUndo() && u.undoText() == "Nothing to undo");
    u.commit (1, "Mutate"); u.commit (2, "Tune", "drag1"); u.commit (3, "Tune", "drag1"); u.commit (4, "Tune", "drag1");
    CHECK (u.undoText() == "Undo Tune" && *u.undo() == 1 && u.redoText() == "Redo Tune" && *u.redo() == 4 && *u.undo() == 1 && *u.undo() == 0 && *u.undo() == 0);
    u.commit (9, "Clear"); CHECK (! u.canRedo() && *u.now() == 9);
    u.commit (10, "Tune", "d"); u.endGesture(); u.commit (11, "Tune", "d"); CHECK (*u.undo() == 10);  // two drags are two steps
    for (int i = 0; i < 10; ++i) u.commit (i, "x"); int n = 0; while (u.canUndo()) { u.undo(); ++n; } CHECK (n == 3);

    CHECK (spelledOut ("L") == "Lock" && spelledOut ("\xE2\x80\xB9") == "Previous sound" && spelledOut ("4x") == "Repeat 4 times" && spelledOut ("(3)") == "3 in the space of one" && spelledOut ("Kick") == "Kick" && spelledOut ("max") == "max");
    std::set<std::string> ids; for (auto* l : { &stepActions(), &laneActions() }) for (auto& a : *l) { CHECK (ids.insert (a.id).second && ! a.label.empty() && ! a.tooltip.empty()); }
    CHECK (contrastRatio (0x6A6B60, 0x070807) < 4.5);     // the old idle colour really is too dim for small text
    for (auto* p : { "Pullup", "Nodal", "Polly", "Mobius" }) { const auto t = themeFor (p); for (auto c : { t.idle, t.hint, t.text, t.secondary, t.accent }) { CHECK (contrastRatio (c, t.background) >= 4.5); CHECK (contrastRatio (c, t.panel) >= 4.5); } }

    std::vector<PresetFacts> f; for (int i = 0; i < 40; ++i) f.push_back ({ i, "P" + std::to_string (i), "F" + std::to_string (i % 5), 128, i < 10 ? 3.0 : 16.0, 4, 90, i != 20, true });
    const auto s = startHere (f); CHECK (s.size() == 8); std::set<int> fam; for (int i : s) { CHECK (i >= 10 && i != 20); fam.insert (i % 5); } CHECK (fam.size() == 5);
}

static void liveState()
{
    section ("Live state handoff (two threads)");
    struct Model { int a, b; static std::atomic<int>& alive() { static std::atomic<int> n { 0 }; return n; } Model (int v) : a (v), b (v * 3) { ++alive(); } ~Model() { a = b = -1; --alive(); } };
    {
        LiveState<Model> live (std::make_unique<Model> (0));
        std::atomic<bool> stop { false }; std::atomic<long> reads { 0 }, torn { 0 }, missed { 0 }, backwards { 0 }, allocs { 0 };
        std::thread audio ([&] { int last = 0; const long a0 = gAllocs; while (! stop) { const auto* m = live.acquire(); if (m == nullptr) ++missed; else { if (m->b != m->a * 3) ++torn; if (m->a < last) ++backwards; last = m->a; } ++reads; } allocs = gAllocs - a0; });
        for (int i = 1; i <= 200000; ++i) live.publish (std::make_unique<Model> (i));
        while (reads < 1000) std::this_thread::yield();
        stop = true; audio.join();
        CHECK (torn == 0 && missed == 0 && backwards == 0 && allocs == 0);   // the audio thread always has a whole state
        CHECK (live.acquire()->a == 200000);
        std::printf ("  200000 edits against %ld blocks: none skipped\n", reads.load());
    }
    CHECK (Model::alive() == 0);
}

int main()
{
    phraseLock(); pollyParity(); selectaOut(); midiClips(); hostKit(); perform(); clubPassTests(); floorMeter(); firstSession(); liveState();
    std::printf ("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
