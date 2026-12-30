#include "HostKit.h"

namespace selecta
{
void OutputMap::byGroup (std::span<const Role> lanes)
{
    allToMain();
    for (size_t i = 0; i < std::min<size_t> (lanes.size(), kMaxLanes); ++i)
        switch (lanes[i])
        {
            case Role::Kick:                          out[i] = 1; break;
            case Role::Snare: case Role::Clap:        out[i] = 2; break;
            case Role::ClosedHat: case Role::OpenHat: out[i] = 3; break;
            case Role::Shaker:                        out[i] = 4; break;
            case Role::Rim:                           out[i] = 5; break;
            case Role::Tom: case Role::Perc:          out[i] = 6; break;
            default:                                  out[i] = 7; break;
        }
}
void OutputMap::oneEach (int numLanes)
{
    allToMain();
    for (int i = 0; i < std::min (numLanes, kOutputs); ++i) out[(size_t) i] = (uint8_t) i;
}

float DuckSource::shape (double t) const
{
    const double a = std::max (0.0001, settings.attackMs / 1000.0), h = settings.holdMs / 1000.0, r = std::max (0.001, settings.releaseMs / 1000.0);
    if (t < a) return from + (strength - from) * (float) (t / a);   // rises from wherever the last one had got to: no click
    if (t < a + h) return strength;
    const double x = (t - a - h) / r;
    return x >= 1 ? 0.f : strength * (float) (1.0 - std::pow (x, (double) std::max (0.1f, settings.curve)));
}

void DuckSource::render (float* out, float* gain, int n)
{
    for (int i = 0; i < n; ++i)
    {
        for (int k = 0; k < numPending; ++k)
            if (pending[(size_t) k].offset == i || (i == n - 1 && pending[(size_t) k].offset >= n))
            {
                from = level; strength = std::max (level, std::max (0.05f, pending[(size_t) k].velocity) * settings.depth); // a soft kick never lifts a duck in progress
                since = 0; phase = 0;
            }
        if (since >= 0)
        {
            level = shape ((double) since / sr);
            ++since;
            if (level <= 0.f && since > (int64_t) (settings.attackMs * 0.001 * sr) + 1) { since = -1; level = 0; }
        }
        if (out != nullptr)
        {
            if (settings.signal == DuckSettings::Signal::Envelope) out[i] = level;
            else { out[i] = level * (float) std::sin (phase); phase += 2.0 * 3.14159265358979323846 * 100.0 / sr; }
        }
        if (gain != nullptr) gain[i] = 1.f - level;
    }
    numPending = 0;
}

std::vector<ControlSpec> laneControls (std::span<const std::string> lanes, const ControlOptions& o)
{
    std::vector<ControlSpec> v;
    using K = ControlSpec::Kind;
    for (size_t i = 0; i < lanes.size(); ++i)
    {
        const auto n = std::to_string (i + 1), id = o.lanePrefix + n + "_";
        const auto name = lanes[i].empty() ? o.laneLabel + " " + n + " " : lanes[i] + " ";
        v.push_back ({ id + "tune", name + "Tune", "st", K::Float, -24, 24, 0, 0.01f, 0, {} });
        if (o.decay) v.push_back ({ id + "decay", name + "Decay", "ms", K::Float, 10, 4000, 600, 0, 400, {} });
        v.push_back ({ id + "level", name + "Level", "", K::Float, 0, 1, 0.8f, 0, 0, {} });
        if (o.pan) v.push_back ({ id + "pan", name + "Pan", "", K::Float, -1, 1, 0, 0, 0, {} });
        v.push_back ({ id + "mute", name + "Mute", "", K::Bool, 0, 1, 0, 1, 0, {} });
    }
    return v;
}

std::vector<ControlSpec> performanceControls (const ControlOptions& o)
{
    using K = ControlSpec::Kind;
    std::vector<std::string> pats, snaps { "None" };
    for (int i = 0; i < o.patterns; ++i) pats.push_back (std::string ("Pattern ") + (i < 26 ? std::string (1, (char) ('A' + i)) : std::to_string (i + 1)));
    for (int i = 1; i <= 8; ++i) snaps.push_back ("Snapshot " + std::to_string (i));
    return {
        { "pattern",      "Pattern",               "", K::Choice, 0, (float) (o.patterns - 1), 0, 1, 0, pats },
        { "snapshot",     "Snapshot",              "", K::Choice, 0, 8, 0, 1, 0, snaps },
        { "changeAt",     "Changes happen",        "", K::Choice, 0, 3, 2, 1, 0, { "Straight away", "On the next beat", "On the next bar", "On the next phrase" } },
        { "morph",        "Morph A to B",          "%", K::Float, 0, 100, 0, 0.1f, 0, {} },
        { "hold",         "Hold to change",        "", K::Bool, 0, 1, 0, 1, 0, {} },
        { "latch",        "Keep the change",       "", K::Bool, 0, 1, 0, 1, 0, {} },
        { "phraseLength", "Phrase length",         "", K::Choice, 0, 3, 2, 1, 0, { "Off (lanes drift)", "8 bars", "16 bars", "32 bars" } },
        { "landing",      "Uneven loops",          "", K::Choice, 0, 1, 0, 1, 0, { "Restart on the phrase", "Play their ending into it" } },
        { "midiOut",      "MIDI out",              "", K::Bool, 0, 1, 1, 1, 0, {} },
        { "internal",     "Internal sounds",       "", K::Bool, 0, 1, 1, 1, 0, {} },
    };
}
} // namespace selecta
