#pragma once
// Selecta Out: plays a performer's own drum machine from any lane. Per-lane note, channel and velocity,
// profiles for common gear, and internal sounds on or off. Audio-thread safe: no allocation, no locks.
#include "Core.h"
#include <span>

namespace selecta
{
struct LaneRoute
{
    bool send = true;            // MIDI out for this lane
    bool internal = true;        // the plugin's own sound for this lane
    int note = 36;               // 0..127
    int channel = 10;            // 1..16
    int fixedVelocity = 0;       // 1..127 always sends this; 0 follows the hit
    float velocityScale = 1.f;   // 0..2
    int velocityOffset = 0;      // added after scaling
    int map (float v) const
    {
        if (fixedVelocity > 0) return std::clamp (fixedVelocity, 1, 127);
        return std::clamp ((int) std::lround (v * velocityScale) + velocityOffset, 1, 127); // never 0: that is a note-off
    }
};

enum class Device : int { GeneralMidi, TR8S, Digitakt, Count };
const char* deviceName (Device d);
/** One line for the interface: what the performer has to check on the hardware. */
const char* deviceSetup (Device d);

struct RouteReport { std::vector<int> unrouted; std::vector<std::pair<int, int>> shared; }; // lanes with no slot; pairs on one sound

/** Fills notes and channels for these lanes. Velocity, send and internal settings are left alone, except that a
    lane the device has no slot for gets send = false. Message thread. */
RouteReport applyDevice (Device d, std::span<const Role> lanes, std::span<LaneRoute> routes);

struct LaneHit { int lane = 0; int offset = 0; float velocity = 100; double seconds = 0.05; };

class SelectaOut
{
public:
    std::array<LaneRoute, kMaxLanes> routes {};
    bool enabled = true;         // master switch for MIDI out
    bool internalSounds = true;  // master switch for the plugin's own sounds

    void prepare (double sampleRate) { sr = sampleRate > 0 ? sampleRate : 44100; numActive = 0; }
    bool playsInternally (int lane) const { return internalSounds && routes[(size_t) lane].internal; }

    /** Turns one block's hits into MIDI. emit (int sampleOffset, uint8_t status, uint8_t d1, uint8_t d2) is called
        in time order, a note-off always before a new note-on of the same note. Hits must be sorted by offset. */
    template <typename Emit> void process (std::span<const LaneHit> hits, int numSamples, Emit&& emit)
    {
        for (const auto& h : hits)
        {
            if (h.lane < 0 || h.lane >= kMaxLanes) continue;
            const auto& r = routes[(size_t) h.lane];
            const int at = std::clamp (h.offset, 0, std::max (0, numSamples - 1));
            releaseUpTo (at, emit);
            if (! enabled || ! r.send) continue;
            const uint8_t ch = (uint8_t) (std::clamp (r.channel, 1, 16) - 1), note = (uint8_t) std::clamp (r.note, 0, 127);
            for (int i = 0; i < numActive; ++i)
                if (active[(size_t) i].note == note && active[(size_t) i].ch == ch) { off (i, at, emit); break; }
            if (numActive == (int) active.size()) off (0, at, emit); // full: end the oldest instead of leaving it stuck
            emit (at, (uint8_t) (0x90 | ch), note, (uint8_t) r.map (h.velocity));
            active[(size_t) numActive++] = { ch, note, at + std::max<int64_t> (1, (int64_t) (h.seconds * sr)) };
        }
        releaseUpTo (numSamples - 1, emit);
        for (int i = 0; i < numActive; ++i) active[(size_t) i].at -= numSamples;
    }

    /** When playback stops, jumps, or MIDI out is switched off. */
    template <typename Emit> void releaseAll (int offset, Emit&& emit) { while (numActive > 0) off (0, offset, emit); }
    int notesHeld() const { return numActive; }

private:
    struct Active { uint8_t ch, note; int64_t at; };
    template <typename Emit> void off (int i, int at, Emit&& emit)
    {
        emit (at, (uint8_t) (0x80 | active[(size_t) i].ch), active[(size_t) i].note, (uint8_t) 0);
        for (int k = i; k + 1 < numActive; ++k) active[(size_t) k] = active[(size_t) k + 1];
        --numActive;
    }
    template <typename Emit> void releaseUpTo (int at, Emit&& emit)
    {
        while (true)
        {
            int best = -1;
            for (int i = 0; i < numActive; ++i)
                if (active[(size_t) i].at <= at && (best < 0 || active[(size_t) i].at < active[(size_t) best].at)) best = i;
            if (best < 0) return;
            off (best, (int) std::max<int64_t> (0, active[(size_t) best].at), emit);
        }
    }
    double sr = 44100;
    std::array<Active, 128> active {};
    int numActive = 0;
};
} // namespace selecta
