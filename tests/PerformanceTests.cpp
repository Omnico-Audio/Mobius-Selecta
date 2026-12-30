// Copyright (c) 2026 Omnico Audio. All rights reserved.
// What makes Mobius Mobius has to survive the shared modules: the flips, the anchored kick and pass B.
// Runs every preset. Run: ms_performance <repo root>
#include "Performance.h"
#include "selecta/FirstSession.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <tuple>

using namespace mobius;
using selecta::PhraseLock;

static int checks = 0, fails = 0;
static void ok (bool c, const std::string& m) { ++checks; if (! c && ++fails < 30) std::printf ("FAIL %s\n", m.c_str()); }
using Key = std::tuple<int64_t, int, int, int, int, int, double, double>;
static Key key (const Event& e, int64_t shift = 0) { return { e.t + shift, e.lane, e.sound, e.k, e.n, e.vel, e.gate, e.off }; }
static std::vector<Key> keys (const std::vector<Event>& v) { std::vector<Key> k; for (auto& e : v) k.push_back (key (e)); std::sort (k.begin(), k.end()); return k; }
static std::vector<Event> run (const Prepared& s, const PhraseLock& l, int64_t t0, int64_t t1, PlaySettings set = {})
{
    std::vector<Event> b (20000); b.resize ((size_t) collect (s, l, t0, t1, set, b.data(), (int) b.size())); return b;
}

int main (int argc, char** argv)
{
    std::ifstream f (std::string (argc > 1 ? argv[1] : ".") + "/presets/presets.json", std::ios::binary);
    std::stringstream ss; ss << f.rdbuf();
    const auto doc = json::parse (ss.str());
    int realigned = 0, guarded = 0, flippedDiffers = 0, n = 0;
    std::vector<selecta::PresetFacts> facts;
    for (auto& v : doc["presets"].a)
    {
        const Pattern p = patternFromJson (v); const auto s = prepare (p); const auto& name = p.name;
        ++n;
        PhraseLock off; off.bars = 0;
        PhraseLock lock; lock.bars = 16; lock.barTicks = barTicks (p);
        const int64_t bar = lock.barTicks, L = lock.phraseTicks();

        // 1. Neutral settings are Mobius, event for event
        ok (keys (run (s, off, 0, 40 * bar)) == keys (render (p, 0, 40 * bar, s.cycles)), name + ": neutral settings change nothing");
        ok (keys (run (s, lock, 0, L)) == keys (render (p, 0, L, s.cycles)), name + ": the first phrase is untouched by Phrase Lock");

        // 2. Phrase Lock: every phrase starts from pass A, and awkward blocks lose nothing
        const auto two = run (s, lock, L, 2 * L); std::vector<Key> back; for (auto& e : two) back.push_back (key (e, -L));
        std::sort (back.begin(), back.end());
        auto first = keys (run (s, lock, 0, L));
        ok (back == first, name + ": phrases repeat");
        for (auto& c : s.cycles) if (c.period > 0 && L % c.period) { ++realigned; break; }
        for (float x : { 0.f, 0.4f, 1.f })
        {
            const PlaySettings set { x, x >= 0.5f, 0 };
            std::vector<Event> parts; for (int64_t t = 0; t < 2 * L; t += 977) { auto b = run (s, lock, t, std::min (2 * L, t + 977), set); parts.insert (parts.end(), b.begin(), b.end()); }
            ok (keys (parts) == keys (run (s, lock, 0, 2 * L, set)), name + ": blocks equal one render");
        }

        // 3. Flip now: anchored lanes keep playing exactly what they were, every other lane plays its flip
        const auto now = run (s, off, 0, 8 * bar, { 1.f, true, 0 }), plain = run (s, off, 0, 8 * bar);
        for (int li = 0; li < kLanes; ++li)
        {
            std::vector<Event> a, b; for (auto& e : plain) if (e.lane == li) a.push_back (e); for (auto& e : now) if (e.lane == li) b.push_back (e);
            if (p.mobius.lanes[(size_t) li].anchor) { ok (keys (a) == keys (b), name + ": anchored lane is left alone by flip now"); continue; }
            std::vector<Event> want; for (auto& e : render (p, 0, 8 * bar, s.flipped)) if (e.lane == li) want.push_back (e);
            ok (keys (b) == keys (want), name + ": flip now plays the flip in lane " + kRoles[li]);
        }
        if (keys (now) != keys (plain)) ++flippedDiffers;
        // 4. The picture is the sound: passHits() agrees with what plays
        for (int li = 0; li < kLanes; ++li)
            for (float x : { 0.3f, 1.f })
            {
                const auto& seg = s.cycles[(size_t) li].segs[0]; const auto hits = passHits (s, li, 0, x);
                std::vector<std::tuple<int64_t, int, int>> a, b;
                for (auto& h : hits) if (h.probability >= 100) a.push_back ({ h.t, h.sound, eventVelocity (h.velocity + (h.accent ? 20 : 0), 0) });
                bool chance = false; for (auto& h : hits) chance |= h.probability < 100;
                for (auto& e : run (s, off, 0, seg.len, { x, x >= 0.5f, 0 })) if (e.lane == li && e.k == 0) b.push_back ({ e.t, e.sound, e.vel });
                std::sort (a.begin(), a.end()); std::sort (b.begin(), b.end());
                ok (chance || a == b, name + ": the grid draws what plays at morph " + std::to_string (x));
            }

        // 5. The guard only ever puts written hits back
        for (int b = 0; b < 8; ++b)
        {
            std::vector<selecta::Hit> h, w; for (auto& e : run (s, off, b * bar, (b + 1) * bar)) h.push_back (toHit (e));
            for (auto& e : render (p, b * bar, (b + 1) * bar, s.written)) w.push_back (toHit (e));
            auto g = selecta::guardFloor (h, w, kSelectaRoles, b * bar, bar);
            if (! g.restored) continue;
            ++guarded; auto played = run (s, off, b * bar, (b + 1) * bar, { 0, false, g.restored });
            std::vector<std::pair<double, float>> x, y; for (auto& e : played) { auto q = toHit (e); x.push_back ({ q.time() + q.lane * 1e6, q.velocity }); } for (auto& q : h) y.push_back ({ q.time() + q.lane * 1e6, q.velocity });
            std::sort (x.begin(), x.end()); std::sort (y.begin(), y.end());
            ok (x == y, name + ": what plays is what the guard asked for");
        }
        std::vector<selecta::Hit> h; for (auto& e : render (p, 0, 4 * bar, s.cycles)) h.push_back (toHit (e));
        const auto r = selecta::readFloor (h, kSelectaRoles, 4, bar); int lanes = 0; for (auto& row : p.rows) lanes += ! row.steps.empty();
        facts.push_back ({ n - 1, name, presetFunction (p), p.bpm, h.size() / 4.0, lanes, r.score, r.kicks > 0, r.backbeats > 0 });
    }
    ok (n == 56, "all 56 presets");
    std::printf ("%d presets: flip now changes %d of them; Phrase Lock realigns %d; the guard, if switched on, would act on %d of %d bars\n", n, flippedDiffers, realigned, guarded, n * 8);
    std::printf ("Start here:"); for (int i : selecta::startHere (facts)) std::printf (" [%s: %s]", facts[(size_t) i].family.c_str(), facts[(size_t) i].name.c_str());
    std::printf ("\n%d/%d performance checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
