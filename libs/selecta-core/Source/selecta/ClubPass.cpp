#include "ClubPass.h"
#include <cstdio>

namespace selecta
{
static constexpr double kPi = 3.14159265358979323846;
static float toGain (float db) { return db > -100.f ? std::pow (10.f, db * 0.05f) : 0.f; }
static std::string fixed1 (double v) { char b[32]; std::snprintf (b, sizeof b, "%.1f", v); return b; }

namespace
{
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    enum Type { HighPass, LowPass, Peak, LowShelf, HighShelf };
    static Biquad make (Type type, double f, double q, double gainDb, double sr)
    {
        Biquad o;
        const double w = 2 * kPi * std::clamp (f, 10.0, sr * 0.45) / sr, cw = std::cos (w), sw = std::sin (w);
        const double A = std::pow (10.0, gainDb / 40.0), al = sw / (2 * q), s2 = 2 * std::sqrt (A) * al;
        double b0, b1, b2, a0, a1, a2;
        switch (type)
        {
            case HighPass: b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; break;
            case LowPass:  b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; break;
            case Peak:     b0 = 1 + al * A; b1 = -2 * cw; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * cw; a2 = 1 - al / A; break;
            case HighShelf:
                b0 = A * ((A + 1) + (A - 1) * cw + s2); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - s2);
                a0 = (A + 1) - (A - 1) * cw + s2; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - s2; break;
            default:
                b0 = A * ((A + 1) - (A - 1) * cw + s2); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - s2);
                a0 = (A + 1) + (A - 1) * cw + s2; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - s2; break;
        }
        o.b0 = b0 / a0; o.b1 = b1 / a0; o.b2 = b2 / a0; o.a1 = a1 / a0; o.a2 = a2 / a0;
        return o;
    }
    void run (std::vector<float>& x) const
    {
        double z1 = 0, z2 = 0;
        for (auto& v : x)
        {
            const double in = v, out = b0 * in + z1;
            z1 = b1 * in - a1 * out + z2;
            z2 = b2 * in - a2 * out;
            v = (float) out;
        }
    }
};
}

static float peakOf (const Audio& a) { float p = 0; for (auto& c : a.ch) for (float v : c) p = std::max (p, std::abs (v)); return p; }
static float frameMax (const Audio& a, int i) { float x = 0; for (auto& c : a.ch) x = std::max (x, std::abs (c[(size_t) i])); return x; }
static void gain (Audio& a, float g) { for (auto& c : a.ch) for (auto& v : c) v *= g; }

SoundKind soundKind (Role r)
{
    switch (r)
    {
        case Role::Kick: return SoundKind::Kick;                                  case Role::Snare: case Role::Clap: return SoundKind::Snare;
        case Role::Rim: return SoundKind::Rim;                                    case Role::ClosedHat: case Role::OpenHat: return SoundKind::Hat;
        case Role::Shaker: return SoundKind::Shaker;                              case Role::Tom: case Role::Perc: return SoundKind::Tom;
        default: return SoundKind::Texture;
    }
}

int findOnset (const Audio& a)
{
    const float pk = peakOf (a);
    for (int i = 0; i < a.frames(); ++i) if (frameMax (a, i) >= 0.1f * pk) return i;
    return 0;
}

double detectPitch (const Audio& a, double lo, double hi, double& confidence)
{
    // Normalised autocorrelation of the body: from 10 ms after the onset, up to 250 ms, mono
    confidence = 0;
    const double sr = a.sampleRate;
    const int start = findOnset (a) + (int) (0.010 * sr), len = std::min (a.frames() - start, (int) (0.25 * sr));
    const int minLag = (int) (sr / hi), maxLag = (int) (sr / lo);
    if (len < maxLag * 2 || minLag < 2) return 0;
    std::vector<float> x ((size_t) len);
    for (int i = 0; i < len; ++i) for (auto& c : a.ch) x[(size_t) i] += c[(size_t) (start + i)];
    const int win = len - maxLag - 2;
    double e0 = 0;
    for (int i = 0; i < win; ++i) e0 += (double) x[(size_t) i] * x[(size_t) i];
    if (e0 < 1e-9) return 0;
    std::vector<double> r ((size_t) maxLag + 2, 0.0);
    for (int lag = minLag; lag <= maxLag + 1; ++lag)
    {
        double acc = 0, el = 0;
        for (int i = 0; i < win; ++i) { const double y = x[(size_t) (i + lag)]; acc += x[(size_t) i] * y; el += y * y; }
        r[(size_t) lag] = acc / std::sqrt (e0 * el + 1e-12);
    }
    double top = 0;
    for (int lag = minLag; lag <= maxLag; ++lag) top = std::max (top, r[(size_t) lag]);
    int best = 0;
    for (int lag = minLag + 1; lag <= maxLag; ++lag) // the first strong peak: a later, slightly higher one is an octave down
        if (r[(size_t) lag] >= r[(size_t) lag - 1] && r[(size_t) lag] >= r[(size_t) lag + 1] && r[(size_t) lag] >= 0.9 * top) { best = lag; break; }
    if (best == 0) return 0;
    const double p = r[(size_t) best - 1], m = r[(size_t) best], n = r[(size_t) best + 1], den = p - 2 * m + n;
    confidence = m;
    return sr / (best + (std::abs (den) > 1e-12 ? 0.5 * (p - n) / den : 0.0));
}

double semitonesToKey (double hz, int key)
{
    if (hz <= 0 || key < 0 || key > 23) return 0;
    static constexpr int minor[] { 0, 2, 3, 5, 7, 8, 10 }, major[] { 0, 2, 4, 5, 7, 9, 11 };
    const int* sc = key < 12 ? minor : major;
    const double midi = 69 + 12 * std::log2 (hz / 440.0);
    double best = 99;
    for (int oct = -1; oct <= 11; ++oct)
        for (int k = 0; k < 7; ++k)
            if (const double d = oct * 12 + key % 12 + sc[k] - midi; std::abs (d) < std::abs (best)) best = d;
    return best;
}

std::string keyName (int key)
{
    static const char* n[] { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    return key < 0 || key > 23 ? "Off" : std::string (n[key % 12]) + (key < 12 ? " minor" : " major");
}

static void resample (Audio& a, double st)
{
    if (std::abs (st) < 0.01) return;
    const double ratio = std::pow (2.0, st / 12.0);
    const int n = a.frames(), m = std::max (2, (int) (n / ratio));
    for (auto& c : a.ch)
    {
        std::vector<float> o ((size_t) m);
        for (int i = 0; i < m; ++i)
        {
            const double pos = i * ratio; const int i0 = (int) pos; const float fr = (float) (pos - i0);
            o[(size_t) i] = i0 + 1 < n ? c[(size_t) i0] + (c[(size_t) i0 + 1] - c[(size_t) i0]) * fr : (i0 < n ? c[(size_t) i0] : 0.f);
        }
        c = std::move (o);
    }
}

double loudestWindowDb (const Audio& in, double seconds, bool weighted)
{
    if (in.frames() == 0) return -100;
    Audio k = in;
    if (weighted)
    {
        const auto hp = Biquad::make (Biquad::HighPass, 60, 0.5, 0, in.sampleRate), hs = Biquad::make (Biquad::HighShelf, 1500, 0.707, 4, in.sampleRate);
        for (auto& c : k.ch) { hp.run (c); hs.run (c); }
    }
    const int n = k.frames(), w = std::max (1, std::min (n, (int) (seconds * in.sampleRate)));
    std::vector<double> e ((size_t) n);
    for (auto& c : k.ch) for (int i = 0; i < n; ++i) e[(size_t) i] += (double) c[(size_t) i] * c[(size_t) i] / k.channels();
    double acc = 0, best = 0;
    for (int i = 0; i < n; ++i) { acc += e[(size_t) i]; if (i >= w) acc -= e[(size_t) (i - w)]; best = std::max (best, acc / w); }
    return best > 1e-12 ? 10 * std::log10 (best) : -100;
}

double levelTargetDb (SoundKind k, double spanDb)
{
    static constexpr double rel[] { 0, -2, -10, -6, -6, -12, -8, -18 }; // kick, snare, hat, rim, tom, shaker, tone, texture
    return -9.0 + rel[(int) k] * spanDb / 24.0;
}

void shapeTransient (Audio& a, SoundKind kind, float amount)
{
    static constexpr double attackDb[] { 6, 6, 3, 4, 4, 2, 2, 0 }, tailDb[] { 3, 2, 1, 2, 1, 0, 0, 0 };
    const double aDb = attackDb[(int) kind], sDb = tailDb[(int) kind], sr = a.sampleRate;
    if (amount <= 0.001f || aDb <= 0) return;
    const double fa = std::exp (-1.0 / (0.0005 * sr)), fr = std::exp (-1.0 / (0.040 * sr)), sa = std::exp (-1.0 / (0.020 * sr));
    double ef = 0, es = 0;
    const int tailFrom = findOnset (a) + (int) (0.030 * sr);
    for (int i = 0; i < a.frames(); ++i)
    {
        const double x = frameMax (a, i);
        ef = x > ef ? fa * ef + (1 - fa) * x : fr * ef + (1 - fr) * x;
        es = x > es ? sa * es + (1 - sa) * x : fr * es + (1 - fr) * x;
        const double amt = std::clamp (20 * std::log10 ((ef + 1e-9) / (es + 1e-9)) / 6.0, 0.0, 1.0);
        double gDb = aDb * amount * amt;
        if (i > tailFrom) gDb -= sDb * amount * (1 - amt);
        const float g = (float) std::pow (10.0, gDb / 20.0);
        for (auto& c : a.ch) c[(size_t) i] *= g;
    }
}

static double addSub (Audio& a, float amount, float peak, int key)
{
    double conf = 0, f0 = detectPitch (a, 35, 110, conf);
    if (conf < 0.4 || f0 <= 0) f0 = 50;
    if (key >= 0) f0 *= std::pow (2.0, semitonesToKey (f0, key) / 12.0); // in key even when the kick itself has no clear pitch
    while (f0 > 75) f0 *= 0.5;
    while (f0 < 38) f0 *= 2;
    const double sr = a.sampleRate;
    const int on = findOnset (a);
    double ph = 0;
    for (int i = on; i < a.frames(); ++i)
    {
        const double t = (i - on) / sr;
        ph += 2 * kPi * f0 * (1.0 + 0.8 * std::exp (-t / 0.012)) / sr;
        const double env = std::min (1.0, t / 0.002) * std::exp (-t / 0.22);
        if (env < 1e-4 && t > 0.01) break;
        const float x = (float) (std::sin (ph) * env * amount * 0.8 * peak);
        for (auto& c : a.ch) c[(size_t) i] += x;
    }
    return f0;
}

static void glue (Audio& a)
{
    const float peak = peakOf (a);
    if (peak <= 1e-6f) return;
    const float sr = (float) a.sampleRate, thr = peak * toGain (-8.f), att = std::exp (-1.f / (0.003f * sr)), rel = std::exp (-1.f / (0.080f * sr));
    float env = 0;
    for (int i = 0; i < a.frames(); ++i)
    {
        const float x = frameMax (a, i);
        env = x > env ? att * env + (1 - att) * x : rel * env + (1 - rel) * x;
        const float g = env > thr ? std::pow (thr / env, 1.f - 1.f / 3.f) : 1.f;
        for (auto& c : a.ch) c[(size_t) i] *= g;
    }
    if (const float p = peakOf (a), top = toGain (-1.f); p > top) gain (a, top / p);
}

void addLayer (Audio& a, const Audio& layerIn, float gainDb)
{
    if (a.frames() == 0 || layerIn.frames() == 0) return;
    Audio layer = layerIn;
    if (std::abs (layer.sampleRate - a.sampleRate) >= 1) { resample (layer, 12.0 * std::log2 (layer.sampleRate / a.sampleRate)); layer.sampleRate = a.sampleRate; }
    const int shift = findOnset (layer) - findOnset (a);
    const float pl = peakOf (layer), g = pl > 1e-6f ? peakOf (a) / pl * toGain (gainDb) : 0.f;
    for (int c = 0; c < a.channels(); ++c)
    {
        const auto& src = layer.ch[(size_t) std::min (c, layer.channels() - 1)];
        for (int i = 0; i < a.frames(); ++i) if (const int j = i + shift; j >= 0 && j < layer.frames()) a.ch[(size_t) c][(size_t) i] += src[(size_t) j] * g;
    }
}

ClubReport clubPass (Audio& a, SoundKind kind, const ClubSettings& s)
{
    ClubReport r;
    const double sr = a.sampleRate, q = 0.707;
    if (a.frames() < 16 || peakOf (a) < 1e-6f) { r.text = "silent, left alone"; return r; }

    if (s.key >= 0 && (kind == SoundKind::Kick || kind == SoundKind::Tom || kind == SoundKind::Tone))
    {
        double conf = 0;
        const double hz = kind == SoundKind::Kick ? detectPitch (a, 35, 160, conf) : detectPitch (a, 60, 1000, conf);
        if (conf >= 0.5 && hz > 0)
        {
            r.pitchHz = hz; r.shiftSemitones = semitonesToKey (hz, s.key);
            resample (a, r.shiftSemitones);
            r.text += "tuned " + std::string (r.shiftSemitones >= 0 ? "+" : "") + fixed1 (r.shiftSemitones) + " st to " + keyName (s.key) + ", ";
        }
    }
    if (s.filter)
    {
        using B = Biquad;
        std::vector<B> f;
        switch (kind)
        {
            case SoundKind::Kick:    f = { B::make (B::HighPass, 25, q, 0, sr), B::make (B::LowPass, 3000, q, 0, sr), B::make (B::LowShelf, 80, q, 3, sr) }; break;
            case SoundKind::Snare:   f = { B::make (B::HighPass, 90, q, 0, sr), B::make (B::Peak, 220, 1.0, 2, sr), B::make (B::LowPass, 11000, q, 0, sr) }; break;
            case SoundKind::Hat:     f = { B::make (B::HighPass, 2200, q, 0, sr) }; break;
            case SoundKind::Rim:     f = { B::make (B::HighPass, 250, q, 0, sr), B::make (B::Peak, 1600, 1.2, 3, sr), B::make (B::LowPass, 9000, q, 0, sr) }; break;
            case SoundKind::Tom:     f = { B::make (B::HighPass, 60, q, 0, sr), B::make (B::LowPass, 9000, q, 0, sr) }; break;
            case SoundKind::Shaker:  f = { B::make (B::HighPass, 1200, q, 0, sr), B::make (B::LowPass, 14000, q, 0, sr) }; break;
            case SoundKind::Tone:    f = { B::make (B::HighPass, 150, q, 0, sr), B::make (B::LowPass, 10000, q, 0, sr) }; break;
            case SoundKind::Texture: f = { B::make (B::HighPass, 80, q, 0, sr), B::make (B::LowPass, 6000, q, 0, sr) }; break;
        }
        for (auto& c : a.ch) for (auto& b : f) b.run (c);
        r.text += "filtered for its role, ";
    }
    const float pk = peakOf (a);
    if (pk < 1e-6f) { r.text = "nothing left after its filters"; return r; }
    if (kind == SoundKind::Kick && s.sub > 0.001f) { r.subHz = addSub (a, s.sub, pk, s.key); r.text += "sub at " + fixed1 (r.subHz) + " Hz, "; }
    if (s.punch > 0.001f) { shapeTransient (a, kind, s.punch); r.text += "punch " + std::to_string ((int) std::lround (s.punch * 100)) + "%, "; }
    if (s.level)
    {
        r.targetDb = levelTargetDb (kind, s.spanDb);
        if (const double loud = loudestWindowDb (a); loud > -90) gain (a, toGain ((float) (r.targetDb - loud)));
        r.text += "hit level " + fixed1 (r.targetDb) + " dB, ";
    }
    if (s.glue) glue (a);
    const float p = peakOf (a);
    r.peakDb = p > 0 ? 20 * std::log10 (p) : -100;
    r.text += "peak " + fixed1 (r.peakDb) + " dB";
    return r;
}
} // namespace selecta
