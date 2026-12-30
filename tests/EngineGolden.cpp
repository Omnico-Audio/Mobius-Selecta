// Copyright (c) 2026 Omnico Audio. All rights reserved.
// The C++ engine must render exactly the sketch's events: every preset in presets/presets.json,
// 16 bars, compared event for event with tests/reference/events.json (written by the sketch's
// engine, tests/engine_check.mjs --update). Also checks that splitting the range into blocks
// of any size gives the same events. Run: mobius_golden <repo root>
#include "MobiusEngine.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace mobius;

static std::string readFile (const std::string& path)
{
    std::ifstream f (path, std::ios::binary);
    if (! f) throw std::runtime_error ("cannot open " + path);
    std::stringstream ss; ss << f.rdbuf(); return ss.str();
}

int main (int argc, char** argv)
{
    const std::string root = argc > 1 ? argv[1] : ".";
    int checks = 0, fails = 0;
    auto ok = [&] (bool c, const std::string& msg) { ++checks; if (! c) { ++fails; if (fails < 40) std::cerr << "FAIL " << msg << "\n"; } };
    try
    {
        const auto presets = json::parse (readFile (root + "/presets/presets.json"));
        const auto ref = json::parse (readFile (root + "/tests/reference/events.json"));
        const int bars = (int) ref.num ("bars", 16);
        const auto& refP = ref["presets"];
        ok (presets["presets"].size() == refP.size(), "preset count matches the reference");
        for (auto& pv : presets["presets"].a)
        {
            const Pattern p = patternFromJson (pv);
            const auto cyc = allCycles (p);
            const auto ev = render (p, 0, (int64_t) kBar * bars, cyc);
            const auto* want = refP.find (p.name);
            if (! want) { ok (false, p.name + ": missing from the reference"); continue; }
            ok (ev.size() == want->size(), p.name + ": event count " + std::to_string (ev.size()) + " vs " + std::to_string (want->size()));
            const size_t n = std::min (ev.size(), want->size());
            int bad = 0;
            for (size_t i = 0; i < n && bad < 3; ++i)
            {
                const auto& w = (*want)[i]; const auto& e = ev[i];
                const std::string sub = std::to_string (e.k) + "/" + std::to_string (e.n);
                const bool same = e.t == (int64_t) w.num ("t") && sub == w.str ("sub") && e.lane == (int) w.num ("lane") && e.sound == (int) w.num ("sound")
                               && e.vel == (int) w.num ("vel") && std::abs (e.gate - w.num ("gate")) < 1e-9 && std::string (kindName (e.kind)) == w.str ("kind")
                               && std::abs (e.off - w.num ("off")) < 1e-6;
                if (! same)
                {
                    ++bad;
                    ok (false, p.name + ": event " + std::to_string (i) + " got t=" + std::to_string (e.t) + " sub=" + sub + " lane=" + std::to_string (e.lane)
                               + " sound=" + std::to_string (e.sound) + " vel=" + std::to_string (e.vel) + " kind=" + kindName (e.kind)
                               + "; want t=" + std::to_string ((int64_t) w.num ("t")) + " sub=" + w.str ("sub") + " lane=" + std::to_string ((int) w.num ("lane"))
                               + " sound=" + std::to_string ((int) w.num ("sound")) + " vel=" + std::to_string ((int) w.num ("vel")) + " kind=" + w.str ("kind"));
                }
            }
            if (! bad) ok (true, "");

            // blocks of awkward sizes give the same events as one long render
            std::vector<Event> parts; std::vector<Event> buf (4096);
            const int64_t N = (int64_t) kBar * 4; int64_t t = 0; uint32_t s = 7;
            while (t < N)
            {
                s ^= s << 13; s ^= s >> 17; s ^= s << 5;
                const int64_t step = 1 + (int64_t) (s % 3000);
                const int c = renderInto (p, t, std::min (N, t + step), cyc, buf.data(), (int) buf.size());
                parts.insert (parts.end(), buf.begin(), buf.begin() + c);
                t += step;
            }
            const auto whole = render (p, 0, N, cyc);
            bool eq = parts.size() == whole.size();
            for (size_t i = 0; eq && i < parts.size(); ++i)
                eq = parts[i].t == whole[i].t && parts[i].k == whole[i].k && parts[i].lane == whole[i].lane && parts[i].sound == whole[i].sound && parts[i].vel == whole[i].vel;
            ok (eq, p.name + ": rendering in blocks equals one render");

            // saved state round-trips
            const Pattern back = patternFromJson (json::parse (patternToJson (p)));
            ok (patternToJson (back) == patternToJson (p), p.name + ": saved pattern reloads identically");
        }
    }
    catch (const std::exception& e) { std::cerr << "ERROR " << e.what() << "\n"; return 2; }
    std::cout << (checks - fails) << "/" << checks << " engine checks passed\n";
    return fails ? 1 : 0;
}
