// Copyright (c) 2026 Omnico Audio. All rights reserved.
#include "Performance.h"
#include <algorithm>
#include <cmath>

namespace mobius
{
using selecta::GuardResult; using selecta::MorphHit; using selecta::MorphPlan;

Kind flipKind (Cycle c) { return c == Cycle::BackForth ? Kind::R : c == Cycle::UpsideBack ? Kind::RI : Kind::I; }

static float loud (const Hit& h) { return (float) (h.velocity + (h.accent ? 20 : 0)); }
static std::vector<selecta::Hit> forPlan (const std::vector<Hit>& hits)
{
    std::vector<selecta::Hit> v;
    for (auto& h : hits) v.push_back ({ h.t, 0, h.sound, loud (h) });
    return v;
}

Prepared prepare (const Pattern& p)
{
    Prepared s; s.p = p;
    s.cycles = allCycles (p);
    Pattern w = p; w.mobius.cycle = Cycle::Same; w.mobius.blend = 0;
    s.written = allCycles (w);
    s.flipped = s.cycles;
    const Kind fk = flipKind (p.mobius.cycle);
    for (int li = 0; li < kLanes; ++li)
    {
        if (! p.mobius.lanes[(size_t) li].anchor)
        {
            const auto f = laneVariant (p, li, fk).hits;
            for (auto& seg : s.flipped[(size_t) li].segs)
                if (seg.kind == Kind::P || seg.kind == Kind::PI)
                {   // same length as the pass it stands in for, so nothing after it moves
                    seg.kind = fk; seg.hits.clear();
                    for (auto& h : f) if (h.t < seg.len) seg.hits.push_back (h);
                }
        }
        for (size_t i = 0; i < s.cycles[(size_t) li].segs.size(); ++i)
        {
            MorphPlan plan;
            plan.build (forPlan (s.cycles[(size_t) li].segs[i].hits), forPlan (s.flipped[(size_t) li].segs[i].hits), kSelectaRoles, barTicks (p));
            s.plans[(size_t) li].push_back (std::move (plan));
        }
    }
    return s;
}

static const MorphHit* find (const MorphPlan& plan, int64_t t, int sound)
{
    for (auto& h : plan.hits()) if (h.hit.tick == t && h.hit.lane == sound) return &h;
    return nullptr;
}
/** Whether this side's version of the hit is the one to play, and how loud (0 = not). */
static float play (const MorphHit* m, bool sideB, const PlaySettings& set)
{
    if (m == nullptr) return 0;
    if (m->from == MorphHit::From::Both)
    {   // the hit is on both sides: play it once, with the nearer side's repeats and length
        const bool useB = m->anchored ? set.kickFromB : set.morph >= 0.5f;
        if (useB != sideB) return 0;
    }
    else if ((m->from == MorphHit::From::B) != sideB) return 0;
    return MorphPlan::plays (*m, set.morph, set.kickFromB);
}

int collect (const Prepared& s, const selecta::PhraseLock& lock, int64_t t0, int64_t t1, const PlaySettings& set, Event* out, int cap)
{
    int count = 0;
    const auto add = [&] (int li, const LaneCycle& cyc, auto&& keep)
    {
        if (cyc.period <= 0) return;
        lock.segments<int64_t> (t0, t1, cyc.period, false, [&] (const selecta::PhraseLock::Segment<int64_t>& seg)
        {
            const int n = renderLaneInto (s.p, li, seg.localStart, seg.localEnd, cyc, out + count, cap - count);
            const int from = count;
            for (int i = from; i < from + n; ++i)
            {
                Event e = out[i];
                if (! keep (e)) continue;
                const int64_t t = seg.songStart + e.t - seg.localStart;
                if (t != e.t) { e.t = t; e.off = swingOffset (t, s.p.swing); }   // swing belongs to the song's grid
                out[count++] = e;
            }
        });
    };
    const bool morphing = set.morph > 0 || set.kickFromB;
    for (int li = 0; li < kLanes; ++li)
    {
        const auto& cyc = s.cycles[(size_t) li];
        const auto side = [&] (bool sideB)
        {
            return [&, sideB] (Event& e)
            {
                if (set.restore != 0 && (guardPart (e.sound) & set.restore) != 0) return false;
                if (! morphing) return true;
                const auto nSeg = (int64_t) cyc.segs.size();
                const int64_t c = selecta::floorDiv (e.pass, nSeg), i = e.pass - c * nSeg;
                const float v = play (find (s.plans[(size_t) li][(size_t) i], e.t - c * cyc.period - cyc.segs[(size_t) i].start, e.sound), sideB, set);
                if (v <= 0) return false;
                e.vel = eventVelocity (v, e.k);
                return true;
            };
        };
        add (li, cyc, side (false));
        if (morphing) add (li, s.flipped[(size_t) li], side (true));
        if (set.restore != 0) add (li, s.written[(size_t) li], [&] (Event& e) { return (guardPart (e.sound) & set.restore) != 0; });
    }
    sortEvents (out, count);
    return count;
}

int64_t laneTick (const Prepared& s, const selecta::PhraseLock& lock, int lane, int64_t t) { return lock.localPosition<int64_t> (t, s.cycles[(size_t) lane].period); }

std::vector<Hit> passHits (const Prepared& s, int lane, int seg, float morph)
{
    const auto& a = s.cycles[(size_t) lane].segs[(size_t) seg].hits;
    if (morph <= 0) return a;
    const auto& plan = s.plans[(size_t) lane][(size_t) seg];
    const PlaySettings set { morph, morph >= 0.5f, 0 };
    std::vector<Hit> out;
    for (bool sideB : { false, true })
        for (auto h : sideB ? s.flipped[(size_t) lane].segs[(size_t) seg].hits : a)
            if (const float v = play (find (plan, h.t, h.sound), sideB, set); v > 0)
            {
                if (v != loud (h)) { h.velocity = v; h.accent = false; }
                out.push_back (h);
            }
    std::stable_sort (out.begin(), out.end(), [] (const Hit& x, const Hit& y) { return x.t != y.t ? x.t < y.t : x.sound < y.sound; });
    return out;
}

selecta::Hit toHit (const Event& e)
{
    const int64_t sub = (int64_t) e.k * e.span / e.n;
    return { e.t + sub, e.off + ((double) e.k * e.span / e.n - (double) sub), e.sound, (float) e.vel, std::max (1, (int) (e.span / e.n * e.gate / 100)) };
}

uint8_t guardPart (int sound)
{
    switch (sound)
    {
        case 0: case 4: return GuardResult::Kick;      // kick, tom
        case 1:         return GuardResult::Backbeat;  // snare
        case 2: case 5: return GuardResult::Hats;      // hat, shaker
        default:        return 0;
    }
}
} // namespace mobius
