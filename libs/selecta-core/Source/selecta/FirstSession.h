#pragma once
// First ten minutes: undo, every right-click action also available as a button, plain words for terse labels,
// colours that can be read without hovering, and a "Start here" list. JUCE-free; selecta_juce has the components.
#include "Core.h"
#include <deque>
#include <span>
#include <string>

namespace selecta
{
// ---- Undo --------------------------------------------------------------------------------------------------------
/** Whole-state undo. Every edit, including Mutate and Randomize, goes through commit(). Message thread. */
template <typename State> class UndoHistory
{
public:
    explicit UndoHistory (State initial, size_t maxSteps = 100) : limit (maxSteps) { entries.push_back ({ std::make_shared<const State> (std::move (initial)), {}, {} }); }

    /** `what` is shown to the user ("Mutate"). Commits with the same non-empty `gesture` merge into one step: use one
        id per mouse drag, so dragging a knob is one undo and not two hundred. */
    void commit (State s, std::string what, const std::string& gesture = {})
    {
        entries.erase (entries.begin() + (long) at + 1, entries.end());
        auto p = std::make_shared<const State> (std::move (s));
        if (! gesture.empty() && at > 0 && entries[at].gesture == gesture) { entries[at].state = std::move (p); return; }
        entries.push_back ({ std::move (p), std::move (what), gesture });
        if (entries.size() > limit + 1) entries.pop_front();
        at = entries.size() - 1;
    }
    /** End of a drag, so the next one is its own step. */
    void endGesture() { entries[at].gesture.clear(); }
    bool canUndo() const { return at > 0; }
    bool canRedo() const { return at + 1 < entries.size(); }
    std::shared_ptr<const State> undo() { if (canUndo()) { --at; endGesture(); } return entries[at].state; }
    std::shared_ptr<const State> redo() { if (canRedo()) { ++at; endGesture(); } return entries[at].state; }
    std::shared_ptr<const State> now() const { return entries[at].state; }
    /** "Undo Mutate" / "Redo Mutate", for the buttons and their tooltips. */
    std::string undoText() const { return canUndo() ? "Undo " + entries[at].what : "Nothing to undo"; }
    std::string redoText() const { return canRedo() ? "Redo " + entries[at + 1].what : "Nothing to redo"; }
    void reset (State s) { entries.clear(); entries.push_back ({ std::make_shared<const State> (std::move (s)), {}, {} }); at = 0; }
private:
    struct Entry { std::shared_ptr<const State> state; std::string what, gesture; };
    std::deque<Entry> entries;
    size_t at = 0, limit;
};

// ---- Actions and words ---------------------------------------------------------------------------------------------
/** One thing the user can do to a step, lane or pad. The same list feeds the visible buttons and the right-click
    menu, so an action cannot end up reachable only by right-click. */
struct Action { std::string id, label, tooltip, shortcut; bool toggles = false; };
const std::vector<Action>& stepActions();
const std::vector<Action>& laneActions();

/** Plain words for the family's short labels ("L" -> "Lock"). Returns the label itself if it is already plain. */
std::string spelledOut (const std::string& shortLabel);

// ---- Colours --------------------------------------------------------------------------------------------------------
/** WCAG contrast ratio of two 0xRRGGBB colours, 1..21. 4.5 is the usual minimum for small text. */
double contrastRatio (uint32_t rgbA, uint32_t rgbB);
struct Theme
{
    uint32_t background = 0x070807, panel = 0x0D0E0B, text = 0xE8E6DA, secondary = 0xBDBBAF, faint = 0x1A1B17, track = 0x171814;
    uint32_t idle = 0xBDBBAF;   // idle controls: was #6A6B60, which is under the 4.5 minimum until hovered
    uint32_t hint = 0x8C8D80;   // labels and captions
    uint32_t accent = 0xC9A43A;
};
Theme themeFor (const std::string& product); // "Pullup", "Nodal", "Polly", "Mobius"

// ---- Start here ----------------------------------------------------------------------------------------------------
struct PresetFacts
{
    int index = 0;
    std::string name, family;
    double bpm = 120, hitsPerBar = 0;
    int lanesUsed = 0, floorScore = 0;   // from FloorMeter
    bool hasKick = false, hasBackbeat = false;
};
/** Up to `count` presets that make sense on first play: a kick, something on top, an even density, and as many
    different families as possible. Returns indices in the order to show them. */
std::vector<int> startHere (std::span<const PresetFacts> all, int count = 8);
/** Playable band for a one-bar groove. Nodal loads every preset at Density 0, which lands under it. */
constexpr double kStartMinHits = 8, kStartMaxHits = 28;
} // namespace selecta
