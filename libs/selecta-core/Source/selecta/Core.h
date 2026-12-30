#pragma once
// selecta-core: the types every shared engine speaks. Plain C++20, no JUCE.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace selecta
{
constexpr int kPPQ = 840;            // ticks per quarter note, as in the family brief
constexpr int kTicks16 = kPPQ / 4;   // 210
constexpr int kTicksBar = kPPQ * 4;  // 3360, one 4/4 bar
constexpr int kMaxLanes = 32;        // Pullup has 16 pads; Nodal, Polly and Mobius use fewer

/** What a lane is for. Finer than Nodal's and Mobius's seven roles, so Pullup's pads fit too. */
enum class Role : int { Kick, Snare, Clap, Rim, ClosedHat, OpenHat, Shaker, Tom, Perc, Cymbal, Texture, Count };

inline const char* roleName (Role r)
{
    static const char* n[] { "Kick", "Snare", "Clap", "Rim", "Closed hat", "Open hat", "Shaker", "Tom", "Percussion", "Cymbal", "Texture" };
    return n[std::clamp ((int) r, 0, (int) Role::Count - 1)];
}
inline bool isHat (Role r)      { return r == Role::ClosedHat || r == Role::OpenHat || r == Role::Shaker; }
inline bool isBackbeat (Role r) { return r == Role::Snare || r == Role::Clap; }

/** One hit. `tick` is the whole-number grid position; `offset` is everything that bends it (swing, humanize,
    nudge, a ratchet's fraction), in ticks. Metering reads `tick`; anything that makes a sound reads time(). */
struct Hit
{
    int64_t tick = 0;
    double offset = 0;
    int lane = 0;
    float velocity = 100;            // 1..127
    int length = kTicks16 / 2;       // how long it is held, in ticks (MIDI note length)
    double time() const { return (double) tick + offset; }
};

inline int64_t floorDiv (int64_t a, int64_t b) { const int64_t q = a / b; return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q; }
inline int64_t floorMod (int64_t a, int64_t b) { return a - floorDiv (a, b) * b; }

inline double ticksToSeconds (double ticks, double bpm) { return ticks / kPPQ * 60.0 / bpm; }
inline double msToTicks (double ms, double bpm)         { return ms / 1000.0 * bpm / 60.0 * kPPQ; }

/** Deterministic random in [0,1) for the shared engines. Products keep their own functions for their own patterns. */
inline double hash01 (uint32_t a, uint32_t b = 0, uint32_t c = 0)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h / 4294967296.0;
}
} // namespace selecta
