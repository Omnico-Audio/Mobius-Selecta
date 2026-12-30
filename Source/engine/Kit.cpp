// Copyright (c) 2026 Omnico Audio. All rights reserved.
// Port of the synth kit in prototype/app.js (SYN_GEN and TEXTURE). Texture has no broadband
// noise: its voices are a few sine partials each.
#include "Kit.h"
#include <algorithm>
#include <cmath>
#include <functional>

namespace mobius
{
static constexpr double TWO_PI = 6.2832; // the sketch's constant, kept so the sounds match it
static const double kRoleDb[kLanes] = { -2, -6, -11, -9, -9, -13, -15 };

struct Lcg { uint32_t s; explicit Lcg (uint32_t seed) : s (seed) {} double operator()() { s = s * 1664525u + 1013904223u; return (double) s / 4294967296.0 * 2 - 1; } };

static Sound make (double sr, double secs, const std::function<void (std::vector<float>&, double, int)>& fn)
{
    Sound s; s.sampleRate = sr; const int n = (int) std::floor (sr * secs); s.l.assign ((size_t) n, 0.f); fn (s.l, sr, n); return s;
}
static void normalizePeak (Sound& s, double db)
{
    double m = 1e-9;
    for (float x : s.l) m = std::max (m, (double) std::abs (x));
    for (float x : s.r) m = std::max (m, (double) std::abs (x));
    const float g = (float) (std::pow (10.0, db / 20) / m);
    for (auto& x : s.l) x *= g;
    for (auto& x : s.r) x *= g;
}
static void partials (std::vector<float>& d, double sr, int n, double f, std::initializer_list<std::array<double, 3>> P, double attack)
{
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr; double s = 0;
        for (auto& p : P) s += p[1] * std::sin (TWO_PI * f * p[0] * t) * std::exp (-t / p[2]);
        d[(size_t) i] = (float) (s * std::min (1.0, t / attack));
    }
}

static Sound synth (int li, int v, double sr)
{
    switch (li)
    {
        case 0: return make (sr, 0.5, [v] (auto& d, double sr, int n) {   // kick
            double ph = 0; const double f0 = 44 + v * 5, f1 = 150 + v * 22, dk = 0.16 + v * 0.03;
            for (int i = 0; i < n; ++i) { const double t = i / sr, f = f0 + (f1 - f0) * std::exp (-t / 0.03); ph += TWO_PI * f / sr;
                d[(size_t) i] = (float) (std::sin (ph) * std::exp (-t / dk) + (t < 0.004 ? (1 - t / 0.004) * 0.4 : 0)); } });
        case 1: return make (sr, 0.35, [v] (auto& d, double sr, int n) {  // snare
            Lcg r (11 + v); double lp = 0, prev = 0;
            for (int i = 0; i < n; ++i) { const double t = i / sr, w = r(); lp += (w - lp) * (0.35 + v * 0.06); const double hp = lp - prev; prev = lp;
                d[(size_t) i] = (float) (hp * 1.6 * std::exp (-t / (0.09 + v * 0.015)) + std::sin (TWO_PI * (178 + v * 14) * t) * 0.7 * std::exp (-t / 0.05)); } });
        case 2: return make (sr, 0.18, [v] (auto& d, double sr, int n) {  // hat
            Lcg r (23 + v); double a = 0, b = 0; const double dk = 0.022 + v * 0.011;
            auto sgn = [] (double x) { return (double) ((x > 0) - (x < 0)); };
            for (int i = 0; i < n; ++i) { const double t = i / sr, w = r(); const double h1 = w - a; a = w; const double h2 = h1 - b; b = h1;
                const double met = sgn (std::sin (TWO_PI * 3270 * t)) * sgn (std::sin (TWO_PI * (5120 + v * 300) * t));
                d[(size_t) i] = (float) ((h2 * 0.8 + met * 0.25) * std::exp (-t / dk)); } });
        case 3: return make (sr, 0.08, [v] (auto& d, double sr, int n) {  // rim
            Lcg r (31 + v);
            for (int i = 0; i < n; ++i) { const double t = i / sr;
                d[(size_t) i] = (float) (std::sin (TWO_PI * (1650 + v * 140) * t) * std::exp (-t / 0.012) + std::sin (TWO_PI * (520 + v * 40) * t) * 0.5 * std::exp (-t / 0.018) + r() * 0.5 * std::exp (-t / 0.002)); } });
        case 4: return make (sr, 0.9, [v] (auto& d, double sr, int n) {   // tom / bell
            partials (d, sr, n, 290 + v * 45, { { 1, 1, 0.35 }, { 2.76, 0.55, 0.18 }, { 5.4, 0.3, 0.09 }, { 8.93, 0.14, 0.05 } }, 0.0015); });
        case 5: return make (sr, 0.22, [v] (auto& d, double sr, int n) {  // shaker
            Lcg r (41 + v); double a = 0; const double at = 0.012 + v * 0.004, dk = 0.05 + v * 0.012;
            for (int i = 0; i < n; ++i) { const double t = i / sr, w = r(); const double h = w - a; a = w * 0.6;
                d[(size_t) i] = (float) (h * std::min (1.0, t / at) * std::exp (-std::max (0.0, t - at) / dk) * (0.7 + 0.3 * std::sin (TWO_PI * 38 * t))); } });
        default: return make (sr, 1.0, [v] (auto& d, double sr, int n) {  // texture: tonal, no noise
            switch (v)
            {
                case 0: partials (d, sr, n, 1046.5, { { 1, 1, 0.45 }, { 2.76, 0.35, 0.2 }, { 5.4, 0.12, 0.09 } }, 0.004); break;
                case 1: partials (d, sr, n, 523.25, { { 1, 1, 0.35 }, { 3.01, 0.3, 0.12 }, { 5.97, 0.08, 0.05 } }, 0.002); break;
                case 2: for (int i = 0; i < n; ++i) { const double t = i / sr;
                            d[(size_t) i] = (float) ((std::sin (TWO_PI * 1318.5 * t) + std::sin (TWO_PI * 1324.5 * t) + 0.5 * std::sin (TWO_PI * 1977.8 * t)) * std::min (1.0, t / 0.04) * std::exp (-t / 0.35)); } break;
                case 3: { const double up = 0.32; for (int i = 0; i < n; ++i) { const double t = i / sr, env = t < up ? std::pow (t / up, 2) : std::exp (-(t - up) / 0.03);
                            d[(size_t) i] = (float) ((std::sin (TWO_PI * 659.3 * t) + 0.4 * std::sin (TWO_PI * 988 * t)) * env); } } break;
                case 4: { double ph = 0; for (int i = 0; i < n; ++i) { const double t = i / sr, f = 110 * (1 + 0.004 * std::sin (TWO_PI * 5 * t)); ph += TWO_PI * f / sr;
                            d[(size_t) i] = (float) ((std::sin (ph) + 0.45 * std::sin (1.5 * ph) + 0.2 * std::sin (2 * ph)) * std::min (1.0, t / 0.06) * std::exp (-t / 0.4)); } } break;
                default: { double ph = 0; for (int i = 0; i < n; ++i) { const double t = i / sr, f = 380 + 620 * (1 - std::exp (-t / 0.035)); ph += TWO_PI * f / sr;
                            d[(size_t) i] = (float) (std::sin (ph) * std::min (1.0, t / 0.002) * std::exp (-t / 0.09)); } } break;
            }
        });
    }
}

KitBank makeSynthKit (double sr)
{
    KitBank k;
    for (int li = 0; li < kLanes; ++li)
        for (int v = 0; v < kSoundsPerLane; ++v)
        {
            auto s = synth (li, v, sr);
            normalizePeak (s, kRoleDb[li] - v * 0.6);
            k[(size_t) li][(size_t) v] = std::move (s);
        }
    return k;
}

void setRecordedTexture (KitBank& kit, const float* l, const float* r, int n, double srcRate)
{
    if (! l || n <= 0) return;
    auto& tex = kit[6];
    const double sr = tex[0].sampleRate;
    // trim leading silence below -45 dBFS (as the sketch's MP3 was trimmed)
    const float thr = (float) std::pow (10.0, -45.0 / 20);
    int start = 0;
    while (start < n && std::abs (l[start]) < thr && (! r || std::abs (r[start]) < thr)) ++start;
    Sound s; s.sampleRate = sr; s.recorded = true;
    const double ratio = srcRate / sr;
    const int outN = (int) std::floor ((n - start - 1) / ratio);
    s.l.resize ((size_t) std::max (0, outN));
    if (r) s.r.resize (s.l.size());
    for (int i = 0; i < outN; ++i)
    {   // linear interpolation is enough for a one-off conversion of a texture
        const double x = start + i * ratio; const int i0 = (int) x; const double f = x - i0;
        s.l[(size_t) i] = (float) (l[i0] + (l[i0 + 1] - l[i0]) * f);
        if (r) s.r[(size_t) i] = (float) (r[i0] + (r[i0 + 1] - r[i0]) * f);
    }
    normalizePeak (s, -12);
    std::array<Sound, kSoundsPerLane> next;
    next[0] = std::move (s);
    for (int v = 1; v < kSoundsPerLane; ++v) next[(size_t) v] = tex[(size_t) v - 1];
    tex = std::move (next);
}
} // namespace mobius
