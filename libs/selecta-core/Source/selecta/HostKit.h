#pragma once
// Host Kit, the JUCE-free half: which lane goes to which of 8 stereo outputs, the kick/duck output, and the list of
// controls a DAW can automate. juce/selecta_juce/HostKit.h turns these into buses and parameters.
#include "Core.h"
#include <span>

namespace selecta
{
constexpr int kOutputs = 8;

/** Lane to output. Follows Pullup 1.15: output 0 is Main, and a lane sent to an output that is off plays on Main,
    so nothing goes silent because of a DAW setting. */
struct OutputMap
{
    std::array<uint8_t, kMaxLanes> out {};
    /** The output that carries the kick/duck signal instead of lanes (1..7), or 0 for none. */
    int duckOutput = 0;
    int outputFor (int lane, uint32_t enabledOutputs) const
    {
        const int o = out[(size_t) lane];
        return o > 0 && o < kOutputs && o != duckOutput && ((enabledOutputs >> o) & 1u) ? o : 0;
    }
    void allToMain() { out.fill (0); }
    /** Kicks 2, snares and claps 3, hats 4, shaker 5, rim 6, toms and percussion 7, textures and cymbals 8. */
    void byGroup (std::span<const Role> lanes);
    /** Lane 1 on output 1 ... lane 8 on output 8, the rest on Main. */
    void oneEach (int numLanes);
};

/** The kick/duck output: a signal made from the pattern itself, so a bass track can duck to the kick even when
    the kick is muted, filtered or somewhere else. */
struct DuckSettings
{
    enum class Signal : int
    {
        Key,       // a short 100 Hz burst per kick: feed it to any compressor's sidechain input
        Envelope   // 0..1 control signal, for DAWs and tools that can use audio as modulation
    };
    Signal signal = Signal::Key;
    float depth = 1.f;           // 0..1
    float attackMs = 2.f, holdMs = 30.f, releaseMs = 180.f;
    float curve = 2.f;           // 1 = straight release; higher recovers later and faster
};

class DuckSource
{
public:
    DuckSettings settings;
    void prepare (double sampleRate) { sr = sampleRate > 0 ? sampleRate : 44100; reset(); }
    void reset() { since = -1; phase = 0; level = 0; from = 0; strength = 0; numPending = 0; }
    /** Audio thread: a kick at this offset in the coming block. */
    void trigger (int offset, float velocity) { if (numPending < (int) pending.size()) pending[(size_t) numPending++] = { offset, std::clamp (velocity / 127.f, 0.f, 1.f) }; }
    /** Writes the duck signal (replacing what is there). `gain`, if given, gets 1 - envelope, ready to multiply. */
    void render (float* out, float* gain, int numSamples);
    float envelope() const { return level; }
private:
    float shape (double seconds) const;
    double sr = 44100, phase = 0;
    int64_t since = -1;
    float level = 0, from = 0, strength = 0;
    struct Trig { int offset; float velocity; };
    std::array<Trig, 32> pending {};
    int numPending = 0;
};

/** One control the DAW can automate. IDs are permanent: a project's automation is stored against them. */
struct ControlSpec
{
    enum class Kind : int { Float, Choice, Bool };
    std::string id, name, unit;
    Kind kind = Kind::Float;
    float min = 0, max = 1, def = 0, step = 0, centre = 0; // centre: skew so this value sits mid-travel, 0 = linear
    std::vector<std::string> choices;
};
struct ControlOptions
{
    int patterns = 8;             // slots in "Pattern"
    bool decay = true, pan = true;
    /** Pullup's IDs ("p1_tune"), so its saved automation keeps working. */
    std::string lanePrefix = "p", laneLabel = "Pad";
};
std::vector<ControlSpec> laneControls (std::span<const std::string> laneNames, const ControlOptions& o);
/** Pattern select, morph and its latch, hold-to-change, the 8 snapshots, phrase length, MIDI out, internal sounds. */
std::vector<ControlSpec> performanceControls (const ControlOptions& o);
} // namespace selecta
