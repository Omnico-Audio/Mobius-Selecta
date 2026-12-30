// Copyright (c) 2026 Omnico Audio. All rights reserved.
#pragma once
// Playing a Mobius pattern with the shared Selecta modules around it: Phrase Lock, the A-to-B morph,
// "flip now" and the floor guard. Plain C++20, no JUCE.
//
// The flips themselves stay in MobiusEngine, untouched. With the morph at 0, no phrase length and the
// guard off, collect() gives exactly renderInto()'s events (tests/PerformanceTests.cpp checks it on every preset).
//
// The shared morph goes from "pattern A" to "pattern B". In Mobius those are the two sides of the strip:
// A is the cycle as set, B is every pass flipped. So the fader brings the flip in hit by hit, and holding
// "flip now" is the same thing at 100%.
#include "MobiusEngine.h"
#include "selecta/FloorMeter.h"
#include "selecta/Perform.h"
#include "selecta/PhraseLock.h"

namespace mobius
{
inline constexpr std::array<selecta::Role, kLanes> kSelectaRoles { selecta::Role::Kick, selecta::Role::Snare, selecta::Role::ClosedHat, selecta::Role::Rim,
                                                                   selecta::Role::Tom, selecta::Role::Shaker, selecta::Role::Texture };

/** What "flipped" means in this cycle: backwards for back-and-forth, both for upside-back, flipped otherwise. */
Kind flipKind (Cycle c);

/** A pattern with everything the audio thread needs worked out ahead. Built on the message thread, then only read. */
struct Prepared
{
    Pattern p;
    Cycles cycles;                                                       // the cycle as set
    Cycles flipped;                                                      // the same passes at the same lengths, all flipped
    Cycles written;                                                      // pass A only, for the guard
    std::array<std::vector<selecta::MorphPlan>, kLanes> plans;           // cycles against flipped, one per pass
    std::array<int, kLanes> sel {};                                      // which sound each lane plays
    uint32_t mutes = 0;                                                  // used when this is a snapshot
};
Prepared prepare (const Pattern& p);

struct PlaySettings
{
    float morph = 0;            // 0 = the cycle as set, 1 = everything flipped
    bool kickFromB = false;     // from selecta::KickGate
    uint8_t restore = 0;        // selecta::GuardResult parts that play as written
};
/** Events in [t0, t1) of song time, sorted, with the phrase lock applied. No allocation. */
int collect (const Prepared& s, const selecta::PhraseLock& lock, int64_t t0, int64_t t1, const PlaySettings& set, Event* out, int cap);

/** Where a lane is inside its own cycle at song position t. */
int64_t laneTick (const Prepared& s, const selecta::PhraseLock& lock, int lane, int64_t t);
/** The hits one pass of a lane plays at this morph, for drawing. Allocates. */
std::vector<Hit> passHits (const Prepared& s, int lane, int seg, float morph);

/** By the sound heard, not the lane that wrote it: a kick flipped onto the hat is a hat. */
selecta::Hit toHit (const Event& e);
/** The guard part a sound belongs to (selecta::GuardResult::Part), 0 for rim and texture. */
uint8_t guardPart (int sound);
} // namespace mobius
