#pragma once
// Test sounds, built the same way by the tests and by the tool that recorded Pullup's output for them.
#include <cmath>
#include <cstdint>
#include <vector>
namespace signals
{
/** kind: 0 kick, 1 snare, 2 hat, 3 rim, 4 tom, 5 shaker, 6 tone, 7 texture */
inline std::vector<std::vector<float>> make (int kind, double sr, int channels)
{
    static constexpr double hz[] { 57, 190, 0, 1700, 131, 0, 660, 220 }, len[] { 0.5, 0.3, 0.12, 0.08, 0.5, 0.15, 0.4, 1.0 }, dec[] { 0.16, 0.07, 0.025, 0.015, 0.14, 0.05, 0.2, 0.6 }, noise[] { 0.02, 0.6, 1, 0.2, 0.05, 1, 0.01, 0.5 };
    const int n = (int) (len[kind] * sr), lead = (int) (0.004 * sr);
    std::vector<std::vector<float>> v ((size_t) channels, std::vector<float> ((size_t) n));
    uint32_t rng = 12345u + (uint32_t) kind;
    double ph = 0;
    for (int i = lead; i < n; ++i)
    {
        const double t = (i - lead) / sr;
        ph += 2 * 3.14159265358979323846 * hz[kind] * (kind == 0 ? 1 + 2.5 * std::exp (-t / 0.008) : 1.0) / sr;
        for (int c = 0; c < channels; ++c)
        {
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            const double w = rng / 4294967296.0 * 2 - 1;
            v[(size_t) c][(size_t) i] = (float) (0.4 * std::exp (-t / dec[kind]) * std::fmin (1.0, t / 0.0005) * ((1 - noise[kind]) * std::sin (ph) * (c ? 0.8 : 1.0) + noise[kind] * w));
        }
    }
    return v;
}
struct Case { int kind; double sr; int channels; float punch, sub, span; };
inline std::vector<Case> cases()
{
    std::vector<Case> v;
    for (int k = 0; k < 8; ++k) { v.push_back ({ k, 44100, 1, 0.5f, k == 0 ? 0.4f : 0.f, 24 }); v.push_back ({ k, 48000, 2, 1.f, k == 0 ? 0.8f : 0.f, 40 }); }
    v.push_back ({ 0, 44100, 2, 0.f, 0.f, 24 });
    return v;
}
constexpr int kEvery = 37; // the reference keeps one sample in 37
}
