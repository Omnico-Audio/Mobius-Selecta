#include "FloorMeter.h"

namespace selecta
{
namespace
{
constexpr int kSlots = 96; // up to 6/4 at 1/64: fixed so nothing allocates

/** Metrical level of a tick: 0 = the bar, then half bar, beat, 8th, 16th, and everything finer. */
int levelOf (int64_t t, int64_t bar)
{
    if (t == 0) return 0;
    if (bar % (2 * kPPQ) == 0 && t % (2 * kPPQ) == 0) return 1;
    if (t % kPPQ == 0) return 2;
    if (t % (kPPQ / 2) == 0) return 3;
    if (t % kTicks16 == 0) return 4;
    return 5;
}
/** For the backbeat the strong places are 2 and 4, so a plain backbeat counts as not syncopated. */
int backLevelOf (int64_t t, int64_t bar)
{
    if (t % kPPQ == 0) return (t / kPPQ) % 2 == 1 ? 0 : 2;
    return levelOf (t, bar);
}

/** Longuet-Higgins and Lee: a hit is syncopated by how much stronger the empty place it leans over is. */
double lean (const std::array<bool, kSlots * 2>& on, int n, int64_t bar, int64_t unit, int (*level) (int64_t, int64_t))
{
    int any = 0; for (int i = 0; i < n; ++i) any += on[(size_t) i];
    if (any == 0) return 0;
    double total = 0;
    for (int i = 0; i < n; ++i)
    {
        if (! on[(size_t) i]) continue;
        const int here = level (i * unit, bar);
        int strongest = here;
        for (int k = 1; k < n; ++k)
        {
            const int j = (i + k) % n;
            if (on[(size_t) j]) break;
            strongest = std::min (strongest, level (j * unit, bar));
        }
        total += here - strongest;
    }
    return total;
}

/** 100 at the typical value or better, 50 at the limit, 0 as far again beyond it. */
double grade (double v, double typical, double limit)
{
    const double x = (v - typical) / (limit - typical);
    return std::clamp (100.0 - 50.0 * std::max (0.0, x), 0.0, 100.0);
}
}

FloorReading measureFloor (std::span<const Hit> hits, std::span<const Role> roles, int64_t barStart, int64_t barTicks, const FloorLimits& l)
{
    FloorReading r;
    const int64_t unit = kTicks16 / 2;                       // 32nds; anything between counts at the nearest one
    const int n = (int) std::min<int64_t> (kSlots * 2, std::max<int64_t> (1, barTicks / unit));
    std::array<bool, kSlots * 2> kick {}, back {};
    double onBeat = 0, all = 0;
    int hats = 0;
    for (const auto& h : hits)
    {
        const int64_t t = h.tick - barStart;
        if (t < 0 || t >= barTicks || h.lane < 0 || h.lane >= (int) roles.size() || h.velocity <= 0) continue;
        const Role role = roles[(size_t) h.lane];
        ++r.hits;
        if (isHat (role)) { ++hats; continue; }
        const bool low = role == Role::Kick || role == Role::Tom, bb = isBackbeat (role);
        if (! low && ! bb) continue;
        const bool ghost = h.velocity < 50;                  // ghost notes decorate the beat; they don't move it
        const int slot = (int) (((t + unit / 2) / unit) % n);
        if (role == Role::Kick) ++r.kicks;
        if (bb && ! ghost) ++r.backbeats;
        if (! ghost) { if (role == Role::Kick) kick[(size_t) slot] = true; else if (bb) back[(size_t) slot] = true; }
        const double e = (h.velocity / 127.0) * (h.velocity / 127.0) * (role == Role::Kick ? 1.0 : bb ? 0.8 : 0.5);
        const int64_t inBeat = t % kPPQ;
        const double place = inBeat == 0 ? 1.0 : inBeat == kPPQ / 2 ? 0.35 : inBeat % kTicks16 == 0 ? 0.1 : 0.0;
        onBeat += e * place; all += e;
    }
    r.hatsPerBeat = hats / ((double) barTicks / kPPQ);
    r.beatless = r.kicks == 0 && r.backbeats == 0;
    r.pulse = all > 0 ? onBeat / all : 0;
    r.syncopation = lean (kick, n, barTicks, unit, levelOf) + lean (back, n, barTicks, unit, backLevelOf);
    const double hatGrade = grade (r.hatsPerBeat, l.typicalHatsPerBeat, l.maxHatsPerBeat);
    const double g = r.beatless ? hatGrade
                                : std::min ({ grade (r.syncopation, l.typicalSyncopation, l.maxSyncopation), grade (-r.pulse, -l.typicalPulse, -l.minPulse), hatGrade });
    r.score = (int) std::lround (g);
    r.offFloor = r.score < 50;
    return r;
}

std::string adviceFor (const FloorReading& r, const FloorLimits& l)
{
    if (r.beatless) return r.hits == 0 ? "This bar is empty." : "No kick or snare in this bar: fine for a break.";
    if (! r.offFloor) return {};
    const double s = grade (r.syncopation, l.typicalSyncopation, l.maxSyncopation), p = grade (-r.pulse, -l.typicalPulse, -l.minPulse),
                 h = grade (r.hatsPerBeat, l.typicalHatsPerBeat, l.maxHatsPerBeat);
    if (p <= s && p <= h) return "The beat is hard to find: put a kick or snare back on the beat.";
    if (s <= h) return "The kick and snare lean off the beat more than nearly all club grooves. Bring one or two back.";
    return "The hats are very busy: thin them out to let the kick through.";
}

FloorReading readFloor (std::span<const Hit> hits, std::span<const Role> roles, int bars, int64_t barTicks, const FloorLimits& l)
{
    FloorReading sum;
    if (bars <= 0) return sum;
    int withBeat = 0;
    FloorReading worst;
    for (int b = 0; b < bars; ++b)
    {
        const auto r = measureFloor (hits, roles, b * barTicks, barTicks, l);
        sum.hatsPerBeat += r.hatsPerBeat / bars; sum.hits += r.hits; sum.kicks += r.kicks; sum.backbeats += r.backbeats;
        if (! r.beatless) { sum.syncopation += r.syncopation; sum.pulse += r.pulse; ++withBeat; }
        if (r.score < sum.score) { sum.score = r.score; worst = r; }
    }
    if (withBeat > 0) { sum.syncopation /= withBeat; sum.pulse /= withBeat; }
    sum.beatless = withBeat == 0;
    sum.offFloor = sum.score < 50;
    sum.advice = sum.offFloor ? adviceFor (worst, l) : sum.beatless ? adviceFor (sum, l) : std::string();
    return sum;
}

GuardResult guardFloor (std::vector<Hit>& bar, std::span<const Hit> ref, std::span<const Role> roles, int64_t barStart, int64_t barTicks, const FloorLimits& l)
{
    GuardResult g;
    g.before = g.after = measureFloor (bar, roles, barStart, barTicks, l);
    if (! g.before.offFloor) return g;
    if (measureFloor (ref, roles, barStart, barTicks, l).score <= g.before.score) { g.writtenIsNoBetter = true; return g; }
    const auto partOf = [] (Role r) -> uint8_t
    {
        return r == Role::Kick || r == Role::Tom ? GuardResult::Kick : isBackbeat (r) ? GuardResult::Backbeat : isHat (r) ? GuardResult::Hats : 0;
    };
    for (uint8_t part : { (uint8_t) GuardResult::Kick, (uint8_t) GuardResult::Backbeat, (uint8_t) GuardResult::Hats })
    {
        const auto mine = [&] (const Hit& h)
        {
            return h.tick >= barStart && h.tick < barStart + barTicks && h.lane >= 0 && h.lane < (int) roles.size() && partOf (roles[(size_t) h.lane]) == part;
        };
        if (std::none_of (bar.begin(), bar.end(), mine) && std::none_of (ref.begin(), ref.end(), mine)) continue;
        std::erase_if (bar, mine);
        for (auto& h : ref) if (mine (h)) bar.push_back (h);
        g.restored |= part;
        g.after = measureFloor (bar, roles, barStart, barTicks, l);
        if (! g.after.offFloor) break;
    }
    for (size_t i = 1; i < bar.size(); ++i) // insertion sort: stable and allocation-free, and a bar is short
        for (size_t j = i; j > 0 && bar[j].time() < bar[j - 1].time(); --j) std::swap (bar[j], bar[j - 1]);
    return g;
}

std::string guardNote (const GuardResult& g)
{
    if (g.writtenIsNoBetter) return "Off the floor, but so is the bar as written, so the guard left it alone.";
    if (g.restored == 0) return {};
    std::string names;
    for (auto [bit, name] : { std::pair { (int) GuardResult::Kick, "kick" }, { (int) GuardResult::Backbeat, "backbeat" }, { (int) GuardResult::Hats, "hats" } })
        if (g.restored & bit) names += (names.empty() ? "" : ", ") + std::string (name);
    return "Floor guard put back the " + names + " as written.";
}
} // namespace selecta
