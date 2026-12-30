#pragma once
// Floor Meter: reads each bar for syncopation, low-end pulse clarity and hat density, and says when an experiment has
// left the range that dance music uses. The limits are not a theory of dancing: they are where Pullup's researched
// genre presets sit (see README), so "outside" means "unlike nearly all of those", not "bad".
#include "Core.h"
#include <span>
#include <string>

namespace selecta
{
struct FloorReading
{
    double syncopation = 0;     // kick and snare/clap hits that lean across a stronger, empty beat; 0 = none
    double pulse = 0;           // 0..1: how much of the kick, tom and backbeat energy marks the beat
    double hatsPerBeat = 0;     // hats and shaker
    int kicks = 0, backbeats = 0, hits = 0;
    bool beatless = false;      // no kick and no backbeat: a break, not a mistake
    bool offFloor = false;      // outside the limits
    int score = 100;            // 0..100; 50 is the limit, 100 is the middle of the range
    std::string advice;         // one plain sentence, empty when all is well (filled by read(), not by measure())
};

/** Set so that every bar of all 83 Pullup presets passes. Tightening pulse to 0.40 would already flag breakcore and bruk. */
struct FloorLimits
{
    double maxSyncopation = 12, typicalSyncopation = 3;
    double minPulse = 0.38, typicalPulse = 0.75;
    double maxHatsPerBeat = 9.5, typicalHatsPerBeat = 4;
};

/** Reads one bar. Hits outside [barStart, barStart + barTicks) are ignored. No allocation: safe on the audio thread
    (advice is left empty; adviceFor() writes it on the message thread). */
FloorReading measureFloor (std::span<const Hit> hits, std::span<const Role> roles, int64_t barStart = 0, int64_t barTicks = kTicksBar, const FloorLimits& l = {});
std::string adviceFor (const FloorReading& r, const FloorLimits& l = {});
/** Average over several bars, with the worst bar's score. */
FloorReading readFloor (std::span<const Hit> hits, std::span<const Role> roles, int bars, int64_t barTicks = kTicksBar, const FloorLimits& l = {});

/** The optional guard for Polly and Mobius. When a bar has left the floor it puts back as little of the bar "as
    written" as it takes: first the kick, then the backbeat, then the hats. It never invents a hit, and it leaves
    beatless bars alone. Works in place; reserve room for both bars in the vector and it does not allocate. */
struct GuardResult
{
    enum Part : uint8_t { Kick = 1, Backbeat = 2, Hats = 4 };
    FloorReading before, after;
    uint8_t restored = 0;            // which parts were put back
    bool writtenIsNoBetter = false;  // off the floor, but so is the bar as written
};
GuardResult guardFloor (std::vector<Hit>& bar, std::span<const Hit> asWritten, std::span<const Role> roles, int64_t barStart = 0,
                        int64_t barTicks = kTicksBar, const FloorLimits& l = {});
/** What the guard did, for the status line. Empty if it did nothing. */
std::string guardNote (const GuardResult& g);
} // namespace selecta
