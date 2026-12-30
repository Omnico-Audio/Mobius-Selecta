#pragma once
// Phrase Lock: one 8/16/32-bar phrase that every lane, cycle and flip comes back to.
//
// It is a pure mapping from song position to the position a lane should play, so it needs no state, works from
// any playback start, loops with the host and gives the same answer in a bounce. An engine keeps rendering the
// ranges it always did; Phrase Lock only decides which range. That is why it can sit in front of Polly's lanes,
// Mobius's pass cycles and Nodal's bars without changing any of them.
#include "Core.h"
#include <numeric>
#include <span>

namespace selecta
{
/** How an uneven loop meets the end of the phrase. Same meanings as Polly's lane resets. */
enum class Landing : int
{
    Cut,       // Polly's "truncate": the last pass stops at the phrase line and everything restarts on 1
    Cadence    // Polly's "cadence": the last short pass plays the loop's ENDING, so it lands on the phrase line
};

enum class Quantize : int { Now, Beat, Bar, Phrase };

struct PhraseLock
{
    int bars = 16;               // 8, 16 or 32; 0 turns the lock off
    int64_t barTicks = kTicksBar;
    int64_t origin = 0;          // song tick of bar 1 (move it to start phrases somewhere else)
    Landing landing = Landing::Cut;

    bool on() const { return bars > 0 && barTicks > 0; }
    int64_t phraseTicks() const { return (int64_t) bars * barTicks; }
    int64_t phraseIndex (int64_t t) const { return on() ? floorDiv (t - origin, phraseTicks()) : 0; }
    int64_t phraseStart (int64_t t) const { return on() ? origin + phraseIndex (t) * phraseTicks() : origin; }
    /** 0-based bar inside the phrase. */
    int barInPhrase (int64_t t) const { return on() ? (int) ((t - phraseStart (t)) / barTicks) : (int) floorMod (floorDiv (t - origin, barTicks), 16); }
    int64_t ticksToPhraseEnd (int64_t t) const { return on() ? phraseStart (t) + phraseTicks() - t : 0; }

    /** First boundary at or after `t`. */
    int64_t next (int64_t t, Quantize q) const
    {
        int64_t unit = 1;
        switch (q)
        {
            case Quantize::Now:    return t;
            case Quantize::Beat:   unit = kPPQ; break;
            case Quantize::Bar:    unit = barTicks; break;
            case Quantize::Phrase: unit = on() ? phraseTicks() : barTicks * 16; break;
        }
        return origin - floorDiv (origin - t, unit) * unit;
    }

    /** Where inside the phrase the lane's last, short pass begins (= the phrase length when it fits exactly,
        when it lands with Cut, or when the loop is as long as the phrase or longer). `cycle` <= 0 = no loop. */
    template <typename T> T seam (T cycle) const
    {
        const T len = (T) phraseTicks();
        if (landing != Landing::Cadence || cycle <= 0 || cycle >= len) return len;
        const T full = wholePasses (len, cycle), rem = len - full * cycle;
        return rem > epsilon<T>() ? full * cycle : len;
    }

    /** The position a lane should play at song position `t`, for a lane that loops every `cycle`.
        T is int64_t ticks, or double for lanes that live off the grid (Polly's tempo ratios). */
    template <typename T> T localPosition (T t, T cycle, bool drift = false) const
    {
        const T rel = t - (T) origin;
        if (! on() || drift) return rel;
        const T len = (T) phraseTicks();
        const T pos = rel - floorT (rel, len);
        const T s = seam (cycle);
        return pos < s ? pos : pos + cycle - (len - s); // cadence: line the loop's end up with the phrase line
    }

    template <typename T> struct Segment
    {
        T localStart, localEnd;  // render this range of the lane...
        T songStart;             // ...and place it from here: songTime = songStart + (localTime - localStart)
        int64_t phrase;
        bool restarts;           // true when this piece does not carry on from the one before it
    };

    /** Splits [t0, t1) into pieces that are continuous for this lane and calls fn (Segment) for each.
        Pieces cover the range exactly once. No allocation: safe on the audio thread. */
    template <typename T, typename Fn> void segments (T t0, T t1, T cycle, bool drift, Fn&& fn) const
    {
        if (! (t0 < t1)) return;
        if (! on() || drift) { fn (Segment<T> { t0 - (T) origin, t1 - (T) origin, t0, 0, false }); return; }
        const T len = (T) phraseTicks(), s = seam (cycle), shift = cycle - (len - s);
        const bool fits = cycle > 0 && std::abs ((double) (wholePasses (len, cycle) * cycle - len)) <= (double) epsilon<T>();
        int64_t k = floorIndex (t0 - (T) origin, len);
        while (true)
        {
            const T start = (T) origin + (T) k * len;
            if (! (start < t1)) break;
            const T a = std::max (t0, start), body = start + s, end = start + len;
            if (const T b = std::min (t1, body); a < b)
                fn (Segment<T> { a - start, b - start, a, k, a == start && ! fits });
            if (const T a2 = std::max (t0, body), b2 = std::min (t1, end); a2 < b2)
                fn (Segment<T> { a2 - start + shift, b2 - start + shift, a2, k, a2 == body });
            ++k;
        }
    }

    /** What the lock does to one lane, for a tooltip or status line. */
    struct Fit { int64_t wholePasses = 0; int64_t leftover = 0; bool exact = true; };
    Fit fit (int64_t cycle) const
    {
        if (! on() || cycle <= 0) return {};
        const int64_t len = phraseTicks();
        return { len / cycle, len % cycle, len % cycle == 0 };
    }

    /** Next tick after `t` where every lane starts together. Without the lock that can be hundreds of bars away
        (or never, returned as -1); with it, it is never later than the next phrase line. */
    int64_t nextAlignment (int64_t t, std::span<const int64_t> cycles, bool anyDrift = false) const
    {
        constexpr int64_t kNever = (int64_t) 1 << 50;
        int64_t all = 1;
        for (auto c : cycles)
        {
            if (c <= 0) continue;
            all = all / std::gcd (all, c);
            if (all > kNever / c) return on() && ! anyDrift ? phraseStart (t) + phraseTicks() : -1;
            all *= c;
        }
        const int64_t start = on() && ! anyDrift ? phraseStart (t) : origin;
        const int64_t natural = start + (floorDiv (t - start, all) + 1) * all;
        return on() && ! anyDrift ? std::min (natural, start + phraseTicks()) : natural;
    }

    /** A different seed per phrase, for engines whose chance rolls are keyed by position: without it a locked
        lane repeats the same rolls every phrase. Leave it out when an exact repeat is what you want. */
    static uint32_t phraseSeed (uint32_t seed, int64_t phrase) { return phrase == 0 ? seed : seed ^ (uint32_t) (hash01 (seed, (uint32_t) phrase, 0x50u) * 4294967295.0); }

private:
    template <typename T> static constexpr T epsilon() { if constexpr (std::is_floating_point_v<T>) return (T) 1e-6; else return 0; }
    template <typename T> static T wholePasses (T len, T cycle)
    {
        if constexpr (std::is_floating_point_v<T>) return std::floor (len / cycle + 1e-9); else return len / cycle;
    }
    template <typename T> static int64_t floorIndex (T a, T len)
    {
        if constexpr (std::is_floating_point_v<T>) return (int64_t) std::floor (a / len); else return floorDiv (a, len);
    }
    template <typename T> static T floorT (T a, T len) { return (T) floorIndex (a, len) * len; }
};

/** "Change at the next bar / next phrase" for anything: a preset, a mutation, a flip, a snapshot. Audio thread. */
template <typename T> class QueuedChange
{
public:
    void request (const T& v, Quantize q, int64_t now, const PhraseLock& p) { value = v; at = p.next (now, q); waiting = true; }
    void cancel() { waiting = false; }
    bool pending() const { return waiting; }
    int64_t dueAt() const { return at; }
    /** Calls fn (value, tick) if the change falls due before t1. A change overtaken by a jump happens at t0. */
    template <typename Fn> bool poll (int64_t t0, int64_t t1, Fn&& fn)
    {
        if (! waiting || at >= t1) return false;
        waiting = false;
        fn (value, std::max (at, t0));
        return true;
    }
private:
    T value {};
    int64_t at = 0;
    bool waiting = false;
};
} // namespace selecta
