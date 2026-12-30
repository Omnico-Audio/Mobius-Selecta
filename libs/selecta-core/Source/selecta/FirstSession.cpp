#include "FirstSession.h"
#include <map>

namespace selecta
{
const std::vector<Action>& stepActions()
{
    static const std::vector<Action> v {
        { "step.velocity",    "Louder / softer", "How hard this step hits. You can also drag the step up or down.", "drag", false },
        { "step.accent",      "Accent",          "Makes this step stand out by the lane's accent amount.", "A", true },
        { "step.probability", "Chance",          "How often this step plays: 50% is about every other time round.", "", false },
        { "step.ratchet",     "Repeats",         "Plays the step 2 to 8 times in the space of one, for rolls.", "", false },
        { "step.condition",   "Play when...",    "Only on some passes, only in fills, or only the first time.", "", false },
        { "step.nudge",       "Early / late",    "Moves this step up to 30 ms earlier or later.", "", false },
        { "step.pitch",       "Pitch",           "Tunes this step up or down in semitones.", "", false },
        { "step.clear",       "Clear step",      "Removes the hit and its settings.", "Delete", false } };
    return v;
}
const std::vector<Action>& laneActions()
{
    static const std::vector<Action> v {
        { "lane.prevSound",  "Previous sound", "Tries the sound before this one.", "", false },
        { "lane.nextSound",  "Next sound",     "Tries the sound after this one.", "", false },
        { "lane.lock",       "Lock",           "Keeps this lane as it is when you use Mutate or Randomize.", "", true },
        { "lane.mute",       "Mute",           "Silences this lane.", "M", true },
        { "lane.solo",       "Solo",           "Plays only this lane and any others on Solo.", "S", true },
        { "lane.length",     "Loop length",    "Lets this lane loop at its own length. Phrase length brings it back in time.", "", false },
        { "lane.resolution", "Step size",      "What each step is worth: 1/16, triplets and so on.", "", false },
        { "lane.output",     "Output",         "Sends this lane to its own track in your DAW.", "", false },
        { "lane.midi",       "MIDI note",      "The note, channel and velocity this lane sends.", "", false },
        { "lane.clear",      "Clear lane",     "Removes every step in this lane.", "", false } };
    return v;
}

std::string spelledOut (const std::string& s)
{
    static const std::map<std::string, std::string> m {
        { "\xE2\x80\xB9", "Previous sound" }, { "\xE2\x80\xBA", "Next sound" }, { "L", "Lock" }, { "M", "Mute" }, { "S", "Solo" },
        { "BPM", "Tempo (BPM)" }, { "RES", "Step size" }, { "LEN", "Loop length" }, { "VEL", "Velocity" }, { "PROB", "Chance" },
        { "SENS", "Sensitivity" }, { "SPAN", "Loudness spread" }, { "OUT", "Output" } };
    if (auto it = m.find (s); it != m.end()) return it->second;
    const auto digits = [] (const std::string& t) { return ! t.empty() && t.size() <= 3 && t.find_first_not_of ("0123456789") == std::string::npos; };
    if (s.size() > 1 && s.back() == 'x' && digits (s.substr (0, s.size() - 1))) return "Repeat " + s.substr (0, s.size() - 1) + " times"; // Nodal's 1x, 4x, 16x and ratchets
    if (s.size() > 2 && s.front() == '(' && s.back() == ')' && digits (s.substr (1, s.size() - 2))) return s.substr (1, s.size() - 2) + " in the space of one";
    return s;
}

static double luminance (uint32_t c)
{
    const auto f = [] (double v) { v /= 255; return v <= 0.04045 ? v / 12.92 : std::pow ((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * f ((c >> 16) & 255) + 0.7152 * f ((c >> 8) & 255) + 0.0722 * f (c & 255);
}
double contrastRatio (uint32_t a, uint32_t b)
{
    const double x = luminance (a), y = luminance (b);
    return (std::max (x, y) + 0.05) / (std::min (x, y) + 0.05);
}
Theme themeFor (const std::string& p)
{
    Theme t;
    if (p == "Nodal") t.accent = 0x7FD1C1;
    else if (p == "Polly") t.accent = 0xA98BDB;
    else if (p == "Mobius") t.accent = 0xC79BE8;
    return t;
}

std::vector<int> startHere (std::span<const PresetFacts> all, int count)
{
    std::vector<const PresetFacts*> ok;
    for (auto& p : all)
        if (p.hasKick && p.lanesUsed >= 3 && p.hitsPerBar >= kStartMinHits && p.hitsPerBar <= kStartMaxHits && p.floorScore >= 60) ok.push_back (&p);
    const auto appeal = [] (const PresetFacts& p) { return p.floorScore + (p.hasBackbeat ? 15.0 : 0.0) - 2.0 * std::abs (p.hitsPerBar - 16.0); };
    std::stable_sort (ok.begin(), ok.end(), [&] (auto* a, auto* b) { return appeal (*a) > appeal (*b); });
    std::vector<int> out;
    std::map<std::string, int> used;
    for (int round = 0; (int) out.size() < count && round < 4; ++round) // one per family, then a second each, and so on
        for (auto* p : ok)
            if ((int) out.size() < count && used[p->family] == round && std::find (out.begin(), out.end(), p->index) == out.end()) { out.push_back (p->index); ++used[p->family]; }
    return out;
}
} // namespace selecta
