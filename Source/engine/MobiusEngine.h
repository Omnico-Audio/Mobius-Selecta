// Copyright (c) 2026 Omnico Audio. All rights reserved.
#pragma once
// Mobius Selecta engine: patterns, Möbius flips, pass cycles and event rendering.
// Plain C++20, no JUCE. A line-for-line port of prototype/engine.js: every decision is a
// pure function of (pattern, settings, seed, position), and tests/EngineGolden.cpp checks
// that this code renders exactly the events in tests/reference/events.json.
//
// Time is whole ticks at 840 per quarter note. A ratchet sub-hit is the parent tick plus
// an exact fraction k/n of the step; swing is a separate offset in ticks.

#include "Json.h"
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace mobius
{
constexpr int kTPB = 840, kBar = 3360, kStep16 = 210, kLanes = 7;
extern const char* const kRoles[kLanes];          // Kick, Snare, Hat, Rim, Tom/Bell, Shaker, Texture

enum class VelMode { Off, Range, Axis, Rank };
enum class GapLen { Bars, Run, Fit };
enum class Cycle { Same, Mobius, BackForth, UpsideBack, All4, Layer };
enum class Kind { P, I, R, RI, PI };
enum class LaneTable { Register, Subtle };

const char* kindName (Kind k);                     // "P", "I", "R", "RI", "PI"
const char* kindWords (Kind k);                    // "as written", "flipped", ...
const char* cycleName (Cycle c);                   // "Möbius", "back-and-forth", ...
const char* cycleKey (Cycle c);                    // "mobius", "backforth", ...
int resTicks (const std::string& res);             // "1/16" -> 210

struct Step { double velocity = 100; bool accent = false; double probability = 100; int ratchet = 1; double gate = 100; };
struct Row { std::string res = "1/16"; int loopLength = 0; std::map<int, Step> steps; };

struct LaneSet
{
    bool anchor = false; VelMode vel = VelMode::Range; bool lane = false, rests = false, back = true;
    int backAt = 0; bool rings = false, gaps = false; GapLen gapLen = GapLen::Bars;
};
struct MobiusSet
{
    Cycle cycle = Cycle::Mobius; int every = 1; bool turn = false;
    double twist = 100, blend = 0, density = 50, velAxis = 64, gapAxis = 3.5;
    LaneTable laneTable = LaneTable::Register;
    std::array<LaneSet, kLanes> lanes;
};
struct Pattern
{
    std::string name, category, origin, popularisedBy, keyRecord, utility, fn;
    double bpm = 120, swing = 50; int length16 = 16, bar16 = 0; uint32_t seed = 1234;
    std::array<Row, kLanes> rows;
    MobiusSet mobius;
};

/** Fills a Pattern from preset JSON (missing fields take the sketch's defaults). */
Pattern patternFromJson (const json::Value& v);
/** Writes a pattern as JSON in the same shape the sketch uses (for saved state). */
std::string patternToJson (const Pattern& p);
Pattern defaultPattern();

// ---- seeded randomness (unsigned 32-bit, identical to the sketch)
double hashRandom (uint32_t seed);
uint32_t hashKey (std::initializer_list<int64_t> xs);
double rnd (std::initializer_list<int64_t> xs);

struct Hit
{
    int src = 0; int64_t t = 0; int sound = 0; double velocity = 100; bool accent = false;
    double probability = 100; int ratchet = 1; double gate = 100; bool layer = false;
};
struct Seg { Kind kind = Kind::P; int64_t start = 0, len = 0; std::vector<Hit> hits; int approx = 0; };
struct LaneCycle { std::vector<Seg> segs; int64_t period = 0; };
using Cycles = std::array<LaneCycle, kLanes>;

struct Geom { int res = 210, n = 16; int64_t len = 3360; };
Geom laneGeom (const Pattern& p, int li);
int64_t barTicks (const Pattern& p);
std::vector<Hit> baseHits (const Pattern& p, int li);

std::vector<Hit> flipVelocity (const Pattern& p, int li, const std::vector<Hit>& hits, VelMode mode);
std::vector<Hit> flipRings (const Pattern& p, int li, const std::vector<Hit>& hits);
int lanePartner (const Pattern& p, int li);
std::vector<Hit> flipRests (const Pattern& p, int li, const std::vector<Hit>& hits);
double ladderPos (double g);
int64_t mirrorGap (int64_t g, double axis, bool* approx = nullptr);
struct GapResult { std::vector<Hit> hits; int64_t len; int approx; };
GapResult flipGaps (const Pattern& p, int li, const std::vector<Hit>& hits, int64_t len, GapLen policy);
std::vector<Hit> flipBack (const std::vector<Hit>& hits, int64_t len, int64_t axisTick = 0);

struct Variant { std::vector<Hit> hits; int64_t len = 0; int approx = 0; };
Variant laneVariant (const Pattern& p, int li, Kind kind);
LaneCycle laneCycle (const Pattern& p, int li);
Cycles allCycles (const Pattern& p);

/** One sound to play. `sub` is k of n: the hit sounds k/n of the way through its step. */
struct Event
{
    int64_t t = 0; int k = 0, n = 1, span = 210, lane = 0, sound = 0, vel = 100;
    double gate = 100; int64_t pass = 0; Kind kind = Kind::P; bool layer = false; double off = 0;
};
double swingOffset (int64_t t, double swing);

/** Every event in [t0, t1) of virtual ticks, sorted. Allocates; for tests and the editor. */
std::vector<Event> render (const Pattern& p, int64_t t0, int64_t t1, const Cycles& cycles);
/** The same events written into `out` (capacity `cap`) without allocating; for the audio thread.
    Returns how many were written (extra events past `cap` are dropped). */
int renderInto (const Pattern& p, int64_t t0, int64_t t1, const Cycles& cycles, Event* out, int cap);

/** One lane of renderInto, unsorted, for callers that place each lane themselves (Phrase Lock). */
int renderLaneInto (const Pattern& p, int lane, int64_t t0, int64_t t1, const LaneCycle& cycle, Event* out, int cap);
void sortEvents (Event* events, int count);
/** The velocity an event sends: rounded, 1..127, with each repeat (k) 8% softer. */
int eventVelocity (double velocity, int k);

struct PassInfo { Kind kind = Kind::P; int64_t pass = 0, offset = 0; int seg = 0; };
PassInfo passAt (const Pattern& p, int li, int64_t T, const Cycles& cycles);

std::string describe (const Pattern& p);
/** Steps by which the lane's backwards version is a plain shift of itself (0 = identical), or -1. */
int backIsShift (const Pattern& p, int li);

extern const char* const kFunctions[9];
/** What pass B does, for grouping presets ("Backwards", "Flipped · into the gaps", ...). */
std::string presetFunction (const Pattern& p);
} // namespace mobius
