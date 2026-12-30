// The shared engines on the products' real engines and presets: Pullup 1.16, Nodal 0.9 and Mobius.
// (Polly has no C++ engine yet; tests/reference/polly_resets.txt covers it.)
#include "Adapters.h"
#include "Presets.h"
#include "selecta/FirstSession.h"
#include "selecta/FloorMeter.h"
#include "selecta/MidiClip.h"
#include "selecta/Perform.h"
#include "selecta/PhraseLock.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <tuple>
using namespace selecta;

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (! (x)) { ++failures; if (failures < 30) std::printf ("  FAILED line %d  %s\n", __LINE__, #x); } } while (0)
static std::string slurp (const std::string& p) { std::ifstream f (p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }

using Key = std::tuple<int64_t, int, int, int, double>; // tick, lane, sound, velocity, sub-hit
static Key key (const mobius::Event& e, int64_t shift) { return { e.t + shift, e.lane, e.sound, e.vel, (double) e.k / e.n }; }

/** Mobius behind Phrase Lock, exactly as its audio thread would call it: block by block, lane by lane. */
static std::vector<Key> lockedMobius (const mobius::Pattern& p, const mobius::Cycles& all, const PhraseLock& lock, int64_t t0, int64_t t1, int64_t block)
{
    std::vector<Key> out; std::array<mobius::Event, 512> buf;
    for (int64_t t = t0; t < t1; t += block)
        for (int li = 0; li < mobius::kLanes; ++li)
        {
            mobius::Cycles one {}; one[(size_t) li] = all[(size_t) li];
            lock.segments<int64_t> (t, std::min (t + block, t1), all[(size_t) li].period, false, [&] (const PhraseLock::Segment<int64_t>& s)
            {
                const int n = mobius::renderInto (p, s.localStart, s.localEnd, one, buf.data(), (int) buf.size());
                for (int i = 0; i < n; ++i) out.push_back (key (buf[(size_t) i], s.songStart - s.localStart));
            });
        }
    std::sort (out.begin(), out.end());
    return out;
}

int main()
{
    const std::string root = FAMILY_DIR;
    std::vector<mobius::Pattern> mob;
    { const auto v = mobius::json::parse (slurp (root + "/mobius-selecta/presets/presets.json")); for (auto& p : v["presets"].a) mob.push_back (mobius::patternFromJson (p)); }

    // ---- Phrase Lock in front of Mobius -------------------------------------------------------------------------
    int uneven16 = 0;
    for (const auto& p : mob)
    {
        const auto cyc = mobius::allCycles (p);
        bool uneven = false;
        for (auto& c : cyc) if (c.period > 0 && (16 * kTicksBar) % c.period != 0) uneven = true;
        uneven16 += uneven;
        for (int bars : { 8, 16 })
            for (auto landing : { Landing::Cut, Landing::Cadence })
            {
                PhraseLock lock { bars, kTicksBar, 0, landing };
                const int64_t L = lock.phraseTicks();
                const auto whole = lockedMobius (p, cyc, lock, 0, 2 * L, 2 * L), blocks = lockedMobius (p, cyc, lock, 0, 2 * L, 977);
                CHECK (whole == blocks);                                              // no hit dropped or doubled at any block or phrase edge
                std::vector<Key> first, second;
                for (auto k : whole) { if (std::get<0> (k) < L) first.push_back (k); else { std::get<0> (k) -= L; second.push_back (k); } }
                CHECK (first == second);                                              // every phrase starts from the same place
                if (! uneven || landing == Landing::Cut)
                {
                    std::vector<Key> plain; for (auto& e : mobius::render (p, 0, L, cyc)) plain.push_back (key (e, 0));
                    std::sort (plain.begin(), plain.end());
                    if (bars == 16) CHECK (first == plain);                           // inside the phrase it is Mobius, untouched
                }
            }
    }
    { // The review's example: a 12-pass cycle, which on its own only comes round every 24 bars
        auto p = mob.front(); p.mobius.cycle = mobius::Cycle::All4; p.mobius.every = 3;
        const auto cyc = mobius::allCycles (p); int64_t longest = 0; for (auto& c : cyc) longest = std::max (longest, c.period);
        PhraseLock lock { 16 };
        std::printf ("Mobius: %zu presets; %d have a cycle that misses a 16-bar phrase. All-four-ways every 3 passes runs %.0f bars; locked, pass 1 returns every 16.\n",
                     mob.size(), uneven16, (double) longest / kTicksBar);
        CHECK (longest % lock.phraseTicks() != 0);
    }

    // ---- Floor Meter on presets it was not set from --------------------------------------------------------------
    { int off = 0, n = 0; for (auto& pr : ps::presets()) { auto h = adapters::fromPullup (pr.pattern); for (int b = 0; b < std::max (1, pr.pattern.length16 / 16); ++b) { ++n; off += measureFloor (h, adapters::pullupRoles, b * kTicksBar).offFloor; } }
      CHECK (off == 0); std::printf ("Floor Meter: Pullup %d of %d bars off the floor (the limits were set from these).\n", off, n); }

    int offWritten = 0, offFlipped = 0, bars = 0, saved = 0, tried = 0;
    for (const auto& p : mob)
    {
        auto same = p; same.mobius.cycle = mobius::Cycle::Same;
        std::vector<Hit> w, f;
        for (auto& e : mobius::render (same, 0, 8 * kTicksBar, mobius::allCycles (same))) w.push_back (adapters::fromMobius (e));
        for (auto& e : mobius::render (p, 0, 8 * kTicksBar, mobius::allCycles (p))) f.push_back (adapters::fromMobius (e));
        for (int b = 0; b < 8; ++b)
        {
            const int64_t at = b * kTicksBar; ++bars;
            offWritten += measureFloor (w, adapters::sevenRoles, at).offFloor;
            std::vector<Hit> bar, ref; for (auto& h : f) if (h.tick >= at && h.tick < at + kTicksBar) bar.push_back (h); for (auto& h : w) if (h.tick >= at && h.tick < at + kTicksBar) ref.push_back (h);
            const auto g = guardFloor (bar, ref, adapters::sevenRoles, at);
            offFlipped += g.before.offFloor;
            if (g.restored) { ++tried; saved += ! g.after.offFloor; CHECK (g.after.score > g.before.score); }
        }
    }
    std::printf ("Floor Meter: Mobius %d of %d bars off as written, %d with flips. Guard stepped in on %d and brought %d back.\n", offWritten, bars, offFlipped, tried, saved);

    const auto nod = nodal::loadPresets (slurp (root + "/nodal-selecta/presets/presets.json"));
    double hitsAt0 = 0; int offN = 0, nBars = 0, sparse = 0;
    for (double density : { 0.0, 0.5 })
        for (const auto& p : nod)
        {
            nodal::Engine e; e.load (p); e.reset(); e.bpm = p.bpm; e.macros.density = density;
            std::vector<Hit> v; for (int b = 0; b < 8; ++b) adapters::appendNodal (v, e.render (b), e.lanes(), b * kTicksBar, p.bpm);
            if (density == 0) { hitsAt0 += v.size() / 8.0 / (double) nod.size(); sparse += v.size() / 8.0 < kStartMinHits; }
            else for (int b = 0; b < 8; ++b) { ++nBars; offN += measureFloor (v, adapters::sevenRoles, b * kTicksBar).offFloor; }
            LaneRoute r; std::vector<LaneRoute> routes (7, r);
            CHECK (! writeMidiClip (v, routes, { p.name, p.bpm, 4, 4, 8 * kTicksBar }).empty());
        }
    std::printf ("Nodal: %zu presets average %.1f hits a bar at Density 0 (%d are under the %.0f that Start here asks for). At Density 0.5, %d of %d bars are off the floor.\n",
                 nod.size(), hitsAt0, sparse, kStartMinHits, offN, nBars);

    // ---- Start here, on Pullup's browser ---------------------------------------------------------------------------
    std::vector<PresetFacts> facts;
    for (size_t i = 0; i < ps::presets().size(); ++i)
    {
        const auto& pr = ps::presets()[i]; const auto h = adapters::fromPullup (pr.pattern); const int nb = std::max (1, pr.pattern.length16 / 16);
        const auto r = readFloor (h, adapters::pullupRoles, nb); int lanes = 0; for (auto& row : pr.pattern.rows) lanes += ! row.steps.empty();
        facts.push_back ({ (int) i, pr.def.name, pr.def.family, (double) pr.def.bpm, (double) h.size() / nb, lanes, r.score, r.kicks > 0, r.backbeats > 0 });
    }
    const auto pick = startHere (facts); CHECK (pick.size() == 8);
    std::printf ("Start here for Pullup:"); for (int i : pick) std::printf (" [%s]", facts[(size_t) i].name.c_str()); std::printf ("\n");

    // ---- Morph between every neighbouring pair of Pullup presets ----------------------------------------------------
    for (size_t i = 0; i + 1 < ps::presets().size(); ++i)
    {
        const auto a = adapters::fromPullup (ps::presets()[i].pattern), b = adapters::fromPullup (ps::presets()[i + 1].pattern);
        MorphPlan plan; plan.build (a, b, adapters::pullupRoles);
        for (float x : { 0.f, 0.25f, 0.49f, 0.5f, 0.75f, 1.f })
        {
            size_t n = 0, kicks = 0; for (auto& h : plan.hits()) if (MorphPlan::plays (h, x, x >= 0.5f) > 0) { ++n; kicks += adapters::pullupRoles[(size_t) h.hit.lane] == Role::Kick; }
            const auto& src = x < 0.5f ? a : b; size_t want = 0; for (auto& h : src) want += adapters::pullupRoles[(size_t) h.lane] == Role::Kick;
            CHECK (kicks == want);
            if (x == 0.f) CHECK (n == a.size());
            if (x == 1.f) CHECK (n == b.size());
        }
    }
    std::printf ("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
