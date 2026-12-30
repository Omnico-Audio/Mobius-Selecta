#pragma once
// MIDI clips: turn hits into a Standard MIDI File for drag-out, and capture what was really played ("print to MIDI").
#include "Core.h"
#include "SelectaOut.h"
#include <atomic>
#include <span>

namespace selecta
{
struct ClipOptions
{
    std::string name = "Selecta";
    double bpm = 120;
    int beatsPerBar = 4, beatUnit = 4;
    int64_t lengthTicks = kTicksBar;   // the clip is exactly this long, so it loops cleanly in the DAW
};

/** Writes hits (any order) as a type-1 MIDI file at 840 ticks per quarter, so nothing is rounded to another grid.
    Notes and channels come from the same routes as live MIDI out. Lanes with send = false are left out. */
std::vector<uint8_t> writeMidiClip (std::span<const Hit> hits, std::span<const LaneRoute> routes, const ClipOptions& o);

/** Records the hits that really sounded, chance rolls and edits included, for "print the last N bars".
    push() and startTake() on the audio thread; drain() and lastBars() on the message thread. */
class MidiCapture
{
public:
    explicit MidiCapture (int capacity = 8192) : ring ((size_t) capacity) {}
    /** Playback started or jumped: later hits belong to a new take. */
    void startTake() noexcept { ++take; }
    /** False (and counted) if the message thread has not drained for a very long time. */
    bool push (const Hit& h) noexcept
    {
        const auto w = writePos.load (std::memory_order_relaxed);
        const auto next = (w + 1) % ring.size();
        if (next == readPos.load (std::memory_order_acquire)) { dropped.fetch_add (1, std::memory_order_relaxed); return false; }
        ring[w] = { h, take };
        writePos.store (next, std::memory_order_release);
        return true;
    }
    /** End of each block: how far playback has got. */
    void advance (int64_t songTick) noexcept { nowTake.store (take, std::memory_order_relaxed); now.store (songTick, std::memory_order_release); }

    void drain();
    struct Take { std::vector<Hit> hits; int64_t startTick = 0; int bars = 0; };
    /** The last `bars` complete bars of the current take, moved to start at tick 0. Fewer if fewer were played. */
    Take lastBars (int bars, int64_t barTicks = kTicksBar);
    int droppedHits() const { return dropped.load(); }

private:
    struct Entry { Hit hit; uint32_t take; };
    std::vector<Entry> ring;
    std::atomic<size_t> writePos { 0 }, readPos { 0 };
    std::atomic<int64_t> now { 0 };
    std::atomic<uint32_t> nowTake { 0 };
    std::atomic<int> dropped { 0 };
    uint32_t take = 0;
    std::vector<Entry> kept;          // message thread
    static constexpr int kKeepBars = 64;
};
} // namespace selecta
