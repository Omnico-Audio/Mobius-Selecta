#pragma once
// How each product's own data becomes selecta::Hit. Written against the real engines and used by FamilyTests.cpp.
// Copy the one you need into the plugin when it adopts the shared modules; nothing here changes the engines.
#include "Model.h"          // Pullup
#include "NodalEngine.h"
#include "MobiusEngine.h"
#include "selecta/Core.h"

namespace adapters
{
using selecta::Hit; using selecta::Role;

inline constexpr std::array<Role, 16> pullupRoles {
    Role::Kick, Role::Snare, Role::Rim, Role::Clap, Role::ClosedHat, Role::OpenHat, Role::Shaker, Role::Perc,
    Role::Kick, Role::Snare, Role::Tom, Role::Tom, Role::Perc, Role::Perc, Role::Cymbal, Role::Cymbal };
/** Nodal's Role and Mobius's lanes are the same seven, in the same order. */
inline constexpr std::array<Role, 7> sevenRoles { Role::Kick, Role::Snare, Role::ClosedHat, Role::Rim, Role::Tom, Role::Shaker, Role::Texture };

/** One pass of a Pullup pattern as written: grid positions, no groove. Steps under 50% chance are left out. */
inline std::vector<Hit> fromPullup (const ps::Pattern& p, int64_t loop = 0)
{
    std::vector<Hit> v;
    for (int r = 0; r < ps::kPads; ++r)
    {
        const auto& row = p.rows[(size_t) r];
        const int rt = ps::resTicks (row.res), steps = p.ticks() / rt;
        for (int i = 0; i < steps; ++i)
        {
            const auto it = row.steps.find (row.loopLength > 0 ? i % row.loopLength : i);
            if (it == row.steps.end() || it->second.probability < 50 || ! it->second.cond.passes (loop, false)) continue;
            const auto& s = it->second;
            for (int k = 0; k < std::max (1, s.ratchet); ++k)
                v.push_back ({ (int64_t) i * rt + k * rt / std::max (1, s.ratchet), 0, r, (float) s.velocity * (float) (1 - 0.08 * k), rt / 2 });
        }
    }
    return v;
}

/** One rendered Nodal bar, placed at a transport bar. Nodal's lanes are generators; the role is what matters here. */
inline void appendNodal (std::vector<Hit>& v, const nodal::BarRender& b, const std::vector<nodal::Lane>& lanes, int64_t atTick, double bpm)
{
    for (const auto& e : b.events)
    {
        const int n = e.hasRat ? std::max (1, e.rat.n) : 1;
        for (int k = 0; k < n; ++k)
            v.push_back ({ atTick + e.tick + (int64_t) k * e.res / n, selecta::msToTicks (e.off, bpm), (int) lanes[(size_t) e.lane].role, (float) std::clamp (e.v * 127.0, 1.0, 127.0), e.res / 2 });
    }
}

inline Hit fromMobius (const mobius::Event& e)
{
    const int64_t sub = (int64_t) e.k * e.span / e.n;
    return { e.t + sub, e.off + ((double) e.k * e.span / e.n - (double) sub), e.sound, (float) e.vel, std::max (1, (int) (e.span / e.n * e.gate / 100)) };
}
} // namespace adapters
