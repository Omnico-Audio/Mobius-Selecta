#include "SelectaOut.h"

namespace selecta
{
const char* deviceName (Device d)
{
    switch (d) { case Device::TR8S: return "Roland TR-8S"; case Device::Digitakt: return "Elektron Digitakt"; default: return "General MIDI drums"; }
}

const char* deviceSetup (Device d)
{
    switch (d)
    {
        case Device::TR8S:     return "Channel 10 and factory notes. On the TR-8S these are set under UTILITY, MIDI, Inst Note.";
        case Device::Digitakt: return "Tracks 1-8 on channels 1-8 (the factory setting). Each lane plays its track's sample at its own pitch.";
        default:               return "Channel 10, General MIDI drum map.";
    }
}

// Notes to use for each role, best first. A second lane with the same role takes the next free one.
static std::vector<int> choices (Device d, Role r)
{
    if (d == Device::TR8S) // Roland TR-8S MIDI Implementation Chart 1.10; second values are the ALT notes
        switch (r)
        {
            case Role::Kick:      return { 36, 35 };
            case Role::Snare:     return { 38, 40 };
            case Role::Clap:      return { 39, 54 };
            case Role::Rim:       return { 37, 56 };
            case Role::ClosedHat: return { 42, 44 };
            case Role::OpenHat:   return { 46, 58 };
            case Role::Shaker:    return { 51, 63 };     // no shaker on the TR-8S: the ride track is the closest free slot
            case Role::Tom:       return { 50, 43, 47, 48, 41, 45 };
            case Role::Perc:      return { 47, 43, 50, 45, 41, 48 };
            case Role::Cymbal:    return { 49, 51, 61, 63 };
            default:              return { 49, 61 };
        }
    switch (r) // General MIDI level 1 percussion (35-81)
    {
        case Role::Kick:      return { 36, 35 };
        case Role::Snare:     return { 38, 40 };
        case Role::Clap:      return { 39 };
        case Role::Rim:       return { 37 };
        case Role::ClosedHat: return { 42, 44 };
        case Role::OpenHat:   return { 46 };
        case Role::Shaker:    return { 70, 69 };         // maracas, cabasa: 82 (shaker) is GM2 only
        case Role::Tom:       return { 50, 45, 48, 47, 43, 41 };
        case Role::Perc:      return { 63, 56, 76, 64, 62, 77 };
        case Role::Cymbal:    return { 49, 51, 57, 59 };
        default:              return { 75, 81 };
    }
}

RouteReport applyDevice (Device d, std::span<const Role> lanes, std::span<LaneRoute> routes)
{
    RouteReport rep;
    const size_t n = std::min (lanes.size(), routes.size());
    if (d == Device::Digitakt)
    {
        // Eight tracks. Give the backbone its tracks first, then everything else in lane order.
        static constexpr Role first[] { Role::Kick, Role::Snare, Role::ClosedHat, Role::OpenHat, Role::Clap };
        std::vector<size_t> order;
        for (auto want : first)
            for (size_t i = 0; i < n; ++i)
                if (lanes[i] == want) { order.push_back (i); break; }
        for (size_t i = 0; i < n; ++i) if (std::find (order.begin(), order.end(), i) == order.end()) order.push_back (i);
        std::vector<size_t> on (order.begin(), order.begin() + (long) std::min<size_t> (8, order.size()));
        std::sort (on.begin(), on.end()); // tracks run in the same order as the lanes on screen
        for (size_t i = 0; i < n; ++i) routes[i].send = false;
        for (size_t k = 0; k < on.size(); ++k) { auto& r = routes[on[k]]; r.send = true; r.channel = (int) k + 1; r.note = 60; }
        for (size_t i = 0; i < n; ++i) if (! routes[i].send) rep.unrouted.push_back ((int) i);
        return rep;
    }
    std::array<int, 128> owner; owner.fill (-1);
    for (size_t i = 0; i < n; ++i)
    {
        const auto c = choices (d, lanes[i]);
        int note = c.front();
        for (int k : c) if (owner[(size_t) k] < 0) { note = k; break; }
        if (owner[(size_t) note] >= 0) rep.shared.push_back ({ owner[(size_t) note], (int) i }); else owner[(size_t) note] = (int) i;
        routes[i].send = true; routes[i].note = note; routes[i].channel = 10;
    }
    return rep;
}
} // namespace selecta
