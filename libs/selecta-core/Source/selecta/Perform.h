#pragma once
// Perform layer: 8 snapshots, an A/B morph that drops weak hits first and keeps the kick, hold-to-change with latch,
// mute groups, a recordable control lane and MIDI learn. Everything marked "audio" neither allocates nor locks.
#include "PhraseLock.h"
#include <optional>
#include <span>
#include <string>

namespace selecta
{
// ---- Snapshots -------------------------------------------------------------------------------------------------
/** Eight stored states of whatever the product calls its state (macros, mutes, pattern slot). Message thread;
    hand the chosen one to audio through LiveState. */
template <typename State> class SnapshotBank
{
public:
    static constexpr int kSlots = 8;
    void store (int i, State s, std::string label = {}) { slots[(size_t) i] = std::move (s); labels[(size_t) i] = label.empty() ? "Snapshot " + std::to_string (i + 1) : std::move (label); }
    void clear (int i) { slots[(size_t) i].reset(); labels[(size_t) i].clear(); }
    const State* get (int i) const { return i >= 0 && i < kSlots && slots[(size_t) i] ? &*slots[(size_t) i] : nullptr; }
    const std::string& label (int i) const { return labels[(size_t) i]; }
    int used() const { int n = 0; for (auto& s : slots) n += s.has_value(); return n; }
private:
    std::array<std::optional<State>, kSlots> slots;
    std::array<std::string, kSlots> labels;
};

// ---- Morph -----------------------------------------------------------------------------------------------------
/** How much a hit matters to the groove: 0 (first to go) and up. Loud beats quiet, on the beat beats off it. */
double hitStrength (const Hit& h, Role role, int64_t barTicks = kTicksBar);

struct MorphHit
{
    enum class From : uint8_t { A, B, Both };
    Hit hit;                 // position from A when in both
    float velocityB = 0;     // for Both
    float rank = 0;          // 0..1, 1 = strongest in its own pattern
    From from = From::A;
    bool anchored = false;   // kick: never thinned out, changes hands only on a bar line
};

/** The two patterns compared, worked out ahead of time. Build on the message thread (or into reserved storage per
    bar for a generator such as Nodal), then ask plays() on the audio thread. */
class MorphPlan
{
public:
    /** `roles` says what each lane is; kick lanes are anchored. Both patterns must cover the same range. */
    void build (std::span<const Hit> a, std::span<const Hit> b, std::span<const Role> roles, int64_t barTicks = kTicksBar);
    const std::vector<MorphHit>& hits() const { return list; }

    /** Audio. Velocity to play at morph x (0 = all A, 1 = all B), or 0 for silent. `kickFromB` comes from KickGate. */
    static float plays (const MorphHit& h, float x, bool kickFromB)
    {
        using F = MorphHit::From;
        if (h.anchored)
        {
            if (h.from == F::Both) return kickFromB ? h.velocityB : h.hit.velocity;
            return (h.from == F::B) == kickFromB ? h.hit.velocity : 0.f;
        }
        switch (h.from)
        {
            case F::A:    return x <= 0.f || (x < 1.f && h.rank >= x) ? h.hit.velocity : 0.f;       // weakest A hits leave first
            case F::B:    return x >= 1.f || (x > 0.f && h.rank >= 1.f - x) ? h.hit.velocity : 0.f; // strongest B hits arrive first
            case F::Both: return h.hit.velocity + (h.velocityB - h.hit.velocity) * std::clamp (x, 0.f, 1.f);
        }
        return 0.f;
    }
private:
    std::vector<MorphHit> list;
};

/** Decides, once per bar, whose kick is playing, so the kick is never doubled or lost mid-bar. Audio. */
class KickGate
{
public:
    /** Call for each hit time in order, or once per block start and at bar lines. */
    bool update (int64_t tick, float x, int64_t barTicks = kTicksBar)
    {
        const int64_t bar = floorDiv (tick, barTicks);
        if (bar != lastBar || ! started) { fromB = x >= 0.5f; lastBar = bar; started = true; }
        return fromB;
    }
    void reset() { started = false; }
private:
    int64_t lastBar = 0;
    bool fromB = false, started = false;
};

/** Settings between two snapshots. Values glide; `stepped` ones (choices, switches) change over at the middle. Audio. */
void morphValues (std::span<const float> a, std::span<const float> b, std::span<const bool> stepped, float x, std::span<float> out);

// ---- Hold to change, and latch ---------------------------------------------------------------------------------
/** Hold a button for a temporary change; let go and it returns. Press latch while holding to keep it. Audio.
    The start and the return are both quantized, and a tap shorter than the wait is still heard for one unit. */
class HoldControl
{
public:
    Quantize startAt = Quantize::Now, returnAt = Quantize::Bar;
    void press (int64_t now, const PhraseLock& p)
    {
        if (held) return;
        held = true;
        if (on && latched) { latched = false; offAt = kNever; return; } // pressing again takes over from a latched change
        if (! on) onAt = p.next (now, startAt);
        offAt = kNever;
        wanted = true;
    }
    void release (int64_t now, const PhraseLock& p)
    {
        if (! held) return;
        held = false;
        if (latched) return;
        offAt = on ? p.next (now, returnAt) : returnAt == Quantize::Now ? onAt + kTicks16 : p.next (onAt + 1, returnAt);
        wanted = false;
    }
    void latch() { if (held || on) latched = true; }
    void cancel() { on = held = latched = wanted = false; offAt = onAt = kNever; }
    /** Call at the start of each block, and it says whether the change applies at `tick`. */
    bool active (int64_t tick)
    {
        if (! on && (wanted || offAt != kNever) && tick >= onAt && onAt != kNever && tick < offAt) { on = true; }
        if (on && ! latched && offAt != kNever && tick >= offAt) { on = false; offAt = onAt = kNever; }
        return on;
    }
    bool isHeld() const { return held; }
    bool isLatched() const { return latched; }
private:
    static constexpr int64_t kNever = INT64_MAX;
    bool held = false, latched = false, on = false, wanted = false;
    int64_t onAt = kNever, offAt = kNever;
};

// ---- Mute groups -----------------------------------------------------------------------------------------------
/** Eight buttons, each muting a set of lanes, on top of the lanes' own mutes. Audio. */
class MuteGroups
{
public:
    std::array<uint32_t, 8> lanes {};      // bit n = lane n
    uint8_t muted = 0;                     // bit g = group g is muted
    void toggle (int g) { muted ^= (uint8_t) (1u << g); }
    void set (int g, bool m) { muted = (uint8_t) (m ? muted | (1u << g) : muted & ~(1u << g)); }
    uint32_t mutedLanes() const { uint32_t m = 0; for (int g = 0; g < 8; ++g) if ((muted >> g) & 1u) m |= lanes[(size_t) g]; return m; }
    bool allows (int lane) const { return ((mutedLanes() >> lane) & 1u) == 0; }
    /** A useful start: kick, snares and claps, closed hats, open hats, shaker, rim, toms and percussion, the rest. */
    void byRole (std::span<const Role> roles);
};

// ---- Recordable control ----------------------------------------------------------------------------------------
/** Records one control (the morph) over a phrase and plays it back in time. DAWs can record the parameter itself;
    this is for playing live without one. Audio. One value per 32nd note, so 32 bars take 1 KB per lane. */
class ControlLane
{
public:
    static constexpr int kStep = kTicks16 / 2, kMaxSteps = 32 * 32; // 32nds, 32 bars of 4/4
    void clear() { length = 0; recording = false; }
    void startRecording (int64_t tick, int64_t loopTicks)
    {
        const int n = (int) std::clamp<int64_t> (loopTicks / kStep, 1, kMaxSteps);
        if (n != length) { length = n; written.fill (false); }
        recording = true; lastStep = -1; origin = floorDiv (tick, (int64_t) length * kStep) * length * kStep;
    }
    void stopRecording() { recording = false; }
    bool isRecording() const { return recording; }
    bool hasData() const { return length > 0 && std::any_of (written.begin(), written.begin() + length, [] (bool b) { return b; }); }
    void write (int64_t tick, float v)
    {
        if (! recording || length == 0) return;
        const int s = stepAt (tick);
        if (lastStep >= 0 && s != lastStep) // fill the steps a long block jumped over
            for (int k = (lastStep + 1) % length, guard = 0; k != s && guard < 64; k = (k + 1) % length, ++guard) { values[(size_t) k] = v; written[(size_t) k] = true; }
        values[(size_t) s] = v; written[(size_t) s] = true; lastStep = s;
    }
    /** Value at `tick`, gliding between steps; `fallback` where nothing was recorded. */
    float read (int64_t tick, float fallback) const;
    std::span<const float> data() const { return { values.data(), (size_t) length }; }
    /** For loading a project. NaN marks a step with nothing recorded. */
    void restore (std::span<const float> v);
    float stored (int step) const { return written[(size_t) step] ? values[(size_t) step] : std::nanf (""); }
    int steps() const { return length; }
private:
    int stepAt (int64_t t) const { return (int) (floorMod (t - origin, (int64_t) length * kStep) / kStep); }
    std::array<float, kMaxSteps> values {};
    std::array<bool, kMaxSteps> written {};
    int length = 0, lastStep = -1;
    int64_t origin = 0;
    bool recording = false;
};

// ---- MIDI learn ------------------------------------------------------------------------------------------------
/** Maps controller knobs, faders and pads to controls. Audio for handle(); the rest on the message thread under the
    product's usual state handoff. */
class MidiLearn
{
public:
    enum class Mode : uint8_t { Knob, Momentary, Toggle };
    struct Binding { uint8_t channel = 1, number = 0; bool isNote = false; int target = -1; Mode mode = Mode::Knob; bool pickup = true; };
    static constexpr int kMax = 64;

    /** The next controller moved is bound to this target. */
    void learn (int target, Mode m) { armed = target; armedMode = m; }
    void cancelLearn() { armed = -1; }
    int learning() const { return armed; }
    bool bind (Binding b);
    void unbind (int target);
    int count() const { return numBindings; }
    const Binding& binding (int i) const { return list[(size_t) i]; }

    /** Feed raw MIDI. current (target) -> 0..1 and set (target, 0..1). Returns true if the message was used, so it can
        be kept from also triggering a pad. With pickup, a knob does nothing until it passes the control's value. */
    template <typename Get, typename Set> bool handle (uint8_t status, uint8_t d1, uint8_t d2, Get&& current, Set&& set)
    {
        const uint8_t type = status & 0xF0, ch = (uint8_t) ((status & 0x0F) + 1);
        const bool cc = type == 0xB0, on = type == 0x90 && d2 > 0, offMsg = type == 0x80 || (type == 0x90 && d2 == 0);
        if (! cc && ! on && ! offMsg) return false;
        if (cc && d1 >= 120) return false; // channel mode messages
        if (armed >= 0 && (cc || on))
        {
            const Mode m = ! cc && armedMode == Mode::Knob ? Mode::Momentary : armedMode;
            bind ({ ch, d1, ! cc, armed, m, true });
            armed = -1;
            return true;
        }
        bool used = false;
        for (int i = 0; i < numBindings; ++i)
        {
            const auto& b = list[(size_t) i];
            if (b.channel != ch || b.number != d1 || b.isNote == cc) continue;
            used = true;
            const float v = cc ? d2 / 127.f : (on ? 1.f : 0.f);
            auto& st = state[(size_t) i];
            if (b.mode == Mode::Toggle)
            {
                const bool down = v >= 0.5f;
                if (down && ! st.down) set (b.target, current (b.target) >= 0.5f ? 0.f : 1.f);
                st.down = down;
            }
            else if (b.mode == Mode::Momentary) set (b.target, v >= 0.5f ? 1.f : 0.f);
            else
            {
                const float now = current (b.target);
                if (b.pickup && std::abs (now - st.sent) > 0.02f) st.caught = false;            // moved elsewhere (mouse, snapshot)
                if (b.pickup && ! st.caught)
                    st.caught = std::abs (v - now) <= 0.03f || (st.last >= 0 && (st.last - now) * (v - now) <= 0.f);
                st.last = v;
                if (! b.pickup || st.caught) { set (b.target, v); st.sent = current (b.target); } // read back: a stepped control rounds what it is given
            }
        }
        return used;
    }
private:
    struct St { float last = -1, sent = -1; bool caught = false, down = false; };
    std::array<Binding, kMax> list {};
    std::array<St, kMax> state {};
    int numBindings = 0, armed = -1;
    Mode armedMode = Mode::Knob;
};
} // namespace selecta
