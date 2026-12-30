#include "Perform.h"

namespace selecta
{
double hitStrength (const Hit& h, Role role, int64_t barTicks)
{
    const int64_t p = floorMod (h.tick, barTicks);
    double metric = 0.25;                                     // odd 16ths, triplets and everything finer
    if (p == 0) metric = 1.0;
    else if (p % (2 * kPPQ) == 0) metric = 0.85;
    else if (p % kPPQ == 0) metric = 0.75;
    else if (p % (kPPQ / 2) == 0) metric = 0.5;
    double part = 0.8;
    if (role == Role::Kick) part = 1.2; else if (isBackbeat (role)) part = 1.1; else if (role == Role::OpenHat || role == Role::ClosedHat) part = 0.9;
    return (h.velocity / 127.0) * (0.5 + metric) * part;
}

void MorphPlan::build (std::span<const Hit> a, std::span<const Hit> b, std::span<const Role> roles, int64_t barTicks)
{
    list.clear();
    const auto role = [&] (int lane) { return lane >= 0 && lane < (int) roles.size() ? roles[(size_t) lane] : Role::Perc; };
    std::vector<char> usedB (b.size(), 0);
    std::vector<double> strength;
    for (const auto& h : a)
    {
        MorphHit m; m.hit = h; m.anchored = role (h.lane) == Role::Kick;
        for (size_t j = 0; j < b.size(); ++j)
            if (! usedB[j] && b[j].lane == h.lane && b[j].tick == h.tick) { usedB[j] = 1; m.from = MorphHit::From::Both; m.velocityB = b[j].velocity; break; }
        list.push_back (m); strength.push_back (hitStrength (h, role (h.lane), barTicks));
    }
    for (size_t j = 0; j < b.size(); ++j)
        if (! usedB[j])
        {
            MorphHit m; m.hit = b[j]; m.from = MorphHit::From::B; m.anchored = role (b[j].lane) == Role::Kick;
            list.push_back (m); strength.push_back (hitStrength (b[j], role (b[j].lane), barTicks));
        }
    // Rank inside each pattern, over the hits that will come or go, so the thinning is even across the fader's travel
    for (auto side : { MorphHit::From::A, MorphHit::From::B })
    {
        std::vector<size_t> idx;
        for (size_t i = 0; i < list.size(); ++i) if (list[i].from == side && ! list[i].anchored) idx.push_back (i);
        std::stable_sort (idx.begin(), idx.end(), [&] (size_t x, size_t y)
        {
            if (strength[x] != strength[y]) return strength[x] < strength[y];
            return hash01 ((uint32_t) list[x].hit.tick, (uint32_t) list[x].hit.lane) < hash01 ((uint32_t) list[y].hit.tick, (uint32_t) list[y].hit.lane);
        });
        for (size_t k = 0; k < idx.size(); ++k) list[idx[k]].rank = (float) (((double) k + 0.5) / (double) idx.size());
    }
    std::stable_sort (list.begin(), list.end(), [] (const MorphHit& x, const MorphHit& y) { return x.hit.time() < y.hit.time(); });
}

void morphValues (std::span<const float> a, std::span<const float> b, std::span<const bool> stepped, float x, std::span<float> out)
{
    x = std::clamp (x, 0.f, 1.f);
    const size_t n = std::min ({ a.size(), b.size(), out.size() });
    for (size_t i = 0; i < n; ++i)
        out[i] = i < stepped.size() && stepped[i] ? (x < 0.5f ? a[i] : b[i]) : (x >= 1.f ? b[i] : a[i] + (b[i] - a[i]) * x);
}

void MuteGroups::byRole (std::span<const Role> roles)
{
    lanes.fill (0);
    for (size_t i = 0; i < std::min<size_t> (roles.size(), kMaxLanes); ++i)
    {
        int g = 7;
        switch (roles[i])
        {
            case Role::Kick: g = 0; break;                       case Role::Snare: case Role::Clap: g = 1; break;
            case Role::ClosedHat: g = 2; break;                  case Role::OpenHat: g = 3; break;
            case Role::Shaker: g = 4; break;                     case Role::Rim: g = 5; break;
            case Role::Tom: case Role::Perc: g = 6; break;       default: break;
        }
        lanes[(size_t) g] |= 1u << i;
    }
}

float ControlLane::read (int64_t tick, float fallback) const
{
    if (length == 0) return fallback;
    const int64_t pos = floorMod (tick - origin, (int64_t) length * kStep);
    const int s = (int) (pos / kStep), n = (s + 1) % length;
    if (! written[(size_t) s]) return fallback;
    const float a = values[(size_t) s];
    if (! written[(size_t) n] || n == 0) return a;               // don't glide from the end of the phrase into its start
    return a + (values[(size_t) n] - a) * (float) (pos % kStep) / (float) kStep;
}

void ControlLane::restore (std::span<const float> v)
{
    length = (int) std::min<size_t> (v.size(), kMaxSteps);
    written.fill (false);
    for (int i = 0; i < length; ++i) if (! std::isnan (v[(size_t) i])) { values[(size_t) i] = v[(size_t) i]; written[(size_t) i] = true; }
    recording = false; lastStep = -1; origin = 0;
}

bool MidiLearn::bind (Binding b)
{
    if (b.target < 0) return false;
    unbind (b.target); // one controller per control
    for (int i = numBindings; --i >= 0;)
        if (list[(size_t) i].channel == b.channel && list[(size_t) i].number == b.number && list[(size_t) i].isNote == b.isNote) unbind (list[(size_t) i].target); // and one control per knob
    if (numBindings >= kMax) return false;
    state[(size_t) numBindings] = {};
    list[(size_t) numBindings++] = b;
    return true;
}

void MidiLearn::unbind (int target)
{
    for (int i = numBindings; --i >= 0;)
        if (list[(size_t) i].target == target)
        {
            for (int k = i; k + 1 < numBindings; ++k) { list[(size_t) k] = list[(size_t) k + 1]; state[(size_t) k] = state[(size_t) k + 1]; }
            --numBindings;
        }
}
} // namespace selecta
