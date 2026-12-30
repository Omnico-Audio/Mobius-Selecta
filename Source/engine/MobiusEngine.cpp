// Copyright (c) 2026 Omnico Audio. All rights reserved.
// Port of prototype/engine.js. Keep the two in step: tests/EngineGolden.cpp compares this
// engine's events with the sketch's, event for event.
#include "MobiusEngine.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>

namespace mobius
{
const char* const kRoles[kLanes] = { "Kick", "Snare", "Hat", "Rim", "Tom/Bell", "Shaker", "Texture" };
static const int kTables[2][kLanes] = { { 2, 3, 0, 1, 5, 4, 6 }, { 4, 3, 5, 1, 0, 2, 6 } };
static const int64_t kLadder[] = { 210, 315, 420, 630, 840, 1260, 1680, 2520, 3360, 5040, 6720 };
static constexpr int kLadderN = 11;
static const char* const kLadderNames[kLadderN] = { "16th", "dotted 16th", "8th", "dotted 8th", "quarter", "dotted quarter", "half", "dotted half", "whole", "dotted whole", "2 bars" };
enum Purpose { kTwist = 1, kProb = 2, kRest = 3, kBlend = 4 };

// JavaScript's Math.round (halves round up), which the sketch uses everywhere.
static double jsRound (double x) { return std::floor (x + 0.5); }
static double clampd (double x, double a, double b) { return std::max (a, std::min (b, x)); }
static int64_t mod64 (int64_t a, int64_t n) { return ((a % n) + n) % n; }
static int64_t floorDiv (int64_t a, int64_t n) { int64_t q = a / n; if ((a % n != 0) && ((a < 0) != (n < 0))) --q; return q; }

const char* kindName (Kind k) { switch (k) { case Kind::P: return "P"; case Kind::I: return "I"; case Kind::R: return "R"; case Kind::RI: return "RI"; default: return "PI"; } }
const char* kindWords (Kind k) { switch (k) { case Kind::P: return "as written"; case Kind::I: return "flipped"; case Kind::R: return "backwards"; case Kind::RI: return "flipped + back"; default: return "both layered"; } }
static bool hasI (Kind k) { return k == Kind::I || k == Kind::RI; }
static bool hasR (Kind k) { return k == Kind::R || k == Kind::RI; }
const char* cycleName (Cycle c)
{
    switch (c) { case Cycle::Same: return "same"; case Cycle::Mobius: return "M\xC3\xB6" "bius"; case Cycle::BackForth: return "back-and-forth";
                 case Cycle::UpsideBack: return "upside-back"; case Cycle::All4: return "all four"; default: return "layer"; }
}
const char* cycleKey (Cycle c)
{
    switch (c) { case Cycle::Same: return "same"; case Cycle::Mobius: return "mobius"; case Cycle::BackForth: return "backforth";
                 case Cycle::UpsideBack: return "upsideback"; case Cycle::All4: return "all4"; default: return "layer"; }
}
static std::vector<Kind> cycleShape (Cycle c)
{
    switch (c)
    {
        case Cycle::Same: return { Kind::P };
        case Cycle::Mobius: return { Kind::P, Kind::I };
        case Cycle::BackForth: return { Kind::P, Kind::R };
        case Cycle::UpsideBack: return { Kind::P, Kind::RI };
        case Cycle::All4: return { Kind::P, Kind::R, Kind::I, Kind::RI };
        default: return { Kind::PI };
    }
}
int resTicks (const std::string& r)
{
    if (r == "1/4") return 840;
    if (r == "1/8") return 420;
    if (r == "1/8T") return 280;
    if (r == "1/16") return 210;
    if (r == "1/16Q") return 168;
    if (r == "1/16T") return 140;
    if (r == "1/16S") return 120;
    if (r == "1/32") return 105;
    return 210;
}

// ---------------------------------------------------------------- data model
static VelMode velFrom (const std::string& s) { return s == "off" ? VelMode::Off : s == "axis" ? VelMode::Axis : s == "rank" ? VelMode::Rank : VelMode::Range; }
static const char* velKey (VelMode v) { return v == VelMode::Off ? "off" : v == VelMode::Axis ? "axis" : v == VelMode::Rank ? "rank" : "range"; }
static GapLen gapFrom (const std::string& s) { return s == "run" ? GapLen::Run : s == "fit" ? GapLen::Fit : GapLen::Bars; }
static const char* gapKey (GapLen g) { return g == GapLen::Run ? "run" : g == GapLen::Fit ? "fit" : "bars"; }
static Cycle cycleFrom (const std::string& s)
{
    if (s == "same") return Cycle::Same;
    if (s == "backforth") return Cycle::BackForth;
    if (s == "upsideback") return Cycle::UpsideBack;
    if (s == "all4") return Cycle::All4;
    if (s == "layer") return Cycle::Layer;
    return Cycle::Mobius;
}
static bool boolOf (const json::Value& o, const char* k, bool def)
{
    auto* v = o.find (k);
    if (! v || v->isNull()) return def;
    if (v->type == json::Value::Type::Bool) return v->b;
    if (v->isNumber()) return v->n != 0;
    return def;
}

Pattern defaultPattern()
{
    Pattern p;
    for (int i = 0; i < kLanes; ++i) p.mobius.lanes[(size_t) i].anchor = (i == 0);
    return p;
}

Pattern patternFromJson (const json::Value& v)
{
    Pattern p = defaultPattern();
    p.name = v.str ("name"); p.category = v.str ("category"); p.origin = v.str ("origin");
    p.popularisedBy = v.str ("popularisedBy"); p.keyRecord = v.str ("keyRecord"); p.utility = v.str ("utility"); p.fn = v.str ("fn");
    p.bpm = v.num ("bpm", 120); p.swing = v.num ("swing", 50); p.length16 = (int) v.num ("length16", 16); p.bar16 = (int) v.num ("bar16", 0);
    p.seed = (uint32_t) (int64_t) v.num ("seed", 1234);
    const auto& rows = v["rows"];
    for (size_t i = 0; i < (size_t) kLanes && rows.isArray() && i < rows.size(); ++i)
    {
        const auto& r = rows[i];
        Row row; row.res = r.str ("res", "1/16"); row.loopLength = (int) r.num ("loopLength", 0);
        for (auto& [k, s] : r["steps"].o)
        {
            Step st; st.velocity = s.num ("velocity", 100); st.accent = boolOf (s, "accent", false);
            st.probability = s.num ("probability", 100); st.ratchet = (int) s.num ("ratchet", 1); st.gate = s.num ("gate", 100);
            row.steps[std::atoi (k.c_str())] = st;
        }
        p.rows[i] = row;
    }
    const auto& m = v["mobius"];
    if (m.isObject())
    {
        auto& M = p.mobius;
        M.cycle = cycleFrom (m.str ("cycle", "mobius")); M.every = (int) m.num ("every", 1); M.turn = boolOf (m, "turn", false);
        M.twist = m.num ("twist", 100); M.blend = m.num ("blend", 0); M.density = m.num ("density", 50);
        M.velAxis = m.num ("velAxis", 64); M.gapAxis = m.num ("gapAxis", 3.5);
        M.laneTable = m.str ("laneTable", "register") == "subtle" ? LaneTable::Subtle : LaneTable::Register;
        const auto& L = m["lanes"];
        for (size_t i = 0; i < (size_t) kLanes && L.isArray() && i < L.size(); ++i)
        {
            const auto& o = L[i]; auto& d = M.lanes[i];
            d.anchor = boolOf (o, "anchor", i == 0); d.vel = velFrom (o.str ("vel", "range")); d.lane = boolOf (o, "lane", false);
            d.rests = boolOf (o, "rests", false); d.back = boolOf (o, "back", true); d.backAt = (int) o.num ("backAt", 0);
            d.rings = boolOf (o, "rings", false); d.gaps = boolOf (o, "gaps", false); d.gapLen = gapFrom (o.str ("gapLen", "bars"));
        }
    }
    return p;
}

static std::string esc (const std::string& s)
{
    std::string o;
    for (char c : s) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if (c == '\n') o += "\\n"; else o += c; }
    return o;
}
static std::string num (double x) { std::ostringstream ss; ss.precision (12); ss << x; return ss.str(); }

std::string patternToJson (const Pattern& p)
{
    std::ostringstream o;
    o << "{\"name\":\"" << esc (p.name) << "\",\"category\":\"" << esc (p.category) << "\",\"origin\":\"" << esc (p.origin)
      << "\",\"popularisedBy\":\"" << esc (p.popularisedBy) << "\",\"keyRecord\":\"" << esc (p.keyRecord) << "\",\"utility\":\"" << esc (p.utility)
      << "\",\"bpm\":" << num (p.bpm) << ",\"swing\":" << num (p.swing) << ",\"length16\":" << p.length16;
    if (p.bar16) o << ",\"bar16\":" << p.bar16;
    o << ",\"seed\":" << p.seed << ",\"rows\":[";
    for (int i = 0; i < kLanes; ++i)
    {
        const auto& r = p.rows[(size_t) i];
        o << (i ? "," : "") << "{\"res\":\"" << r.res << "\",\"loopLength\":" << r.loopLength << ",\"steps\":{";
        bool first = true;
        for (auto& [k, s] : r.steps)
        {
            o << (first ? "" : ",") << "\"" << k << "\":{\"velocity\":" << num (s.velocity) << ",\"accent\":" << (s.accent ? "true" : "false")
              << ",\"probability\":" << num (s.probability) << ",\"ratchet\":" << s.ratchet << ",\"gate\":" << num (s.gate) << "}";
            first = false;
        }
        o << "}}";
    }
    const auto& M = p.mobius;
    o << "],\"mobius\":{\"cycle\":\"" << cycleKey (M.cycle) << "\",\"every\":" << M.every << ",\"turn\":" << (M.turn ? "true" : "false")
      << ",\"twist\":" << num (M.twist) << ",\"blend\":" << num (M.blend) << ",\"density\":" << num (M.density)
      << ",\"velAxis\":" << num (M.velAxis) << ",\"gapAxis\":" << num (M.gapAxis)
      << ",\"laneTable\":\"" << (M.laneTable == LaneTable::Subtle ? "subtle" : "register") << "\",\"lanes\":[";
    for (int i = 0; i < kLanes; ++i)
    {
        const auto& L = M.lanes[(size_t) i];
        o << (i ? "," : "") << "{\"anchor\":" << (L.anchor ? "true" : "false") << ",\"vel\":\"" << velKey (L.vel) << "\",\"lane\":" << (L.lane ? "true" : "false")
          << ",\"rests\":" << (L.rests ? "true" : "false") << ",\"back\":" << (L.back ? "true" : "false") << ",\"backAt\":" << L.backAt
          << ",\"rings\":" << (L.rings ? "true" : "false") << ",\"gaps\":" << (L.gaps ? "true" : "false") << ",\"gapLen\":\"" << gapKey (L.gapLen) << "\"}";
    }
    o << "]}}";
    return o.str();
}

// ---------------------------------------------------------------- seeded randomness
double hashRandom (uint32_t seed)
{
    uint32_t t = seed + 0x6D2B79F5u;
    t = (t ^ (t >> 15)) * (t | 1u);
    t = t ^ (t + (t ^ (t >> 7)) * (t | 61u));
    return (double) (t ^ (t >> 14)) / 4294967296.0;
}
uint32_t hashKey (std::initializer_list<int64_t> xs)
{
    uint32_t h = 0x811C9DC5u;
    for (int64_t x : xs) { h = (h ^ (uint32_t) x) * 0x01000193u; h ^= h >> 13; }
    return h;
}
double rnd (std::initializer_list<int64_t> xs) { return hashRandom (hashKey (xs)); }

// ---------------------------------------------------------------- geometry
int64_t barTicks (const Pattern& p)
{
    const int n = p.bar16 ? p.bar16 : (p.length16 % 16 == 0 ? 16 : p.length16);
    return (int64_t) n * kStep16;
}
Geom laneGeom (const Pattern& p, int li)
{
    const auto& row = p.rows[(size_t) li];
    Geom g; g.res = resTicks (row.res);
    const int64_t loopTicks = row.loopLength > 0 ? (int64_t) row.loopLength * g.res : (int64_t) p.length16 * kStep16;
    g.n = (int) std::max<int64_t> (1, loopTicks / g.res);
    g.len = (int64_t) g.n * g.res;
    return g;
}
std::vector<Hit> baseHits (const Pattern& p, int li)
{
    const auto g = laneGeom (p, li);
    std::vector<Hit> out;
    for (auto& [step, s] : p.rows[(size_t) li].steps)
    {
        if (step < 0 || step >= g.n) continue;
        Hit h; h.src = step; h.t = (int64_t) step * g.res; h.sound = li; h.velocity = s.velocity; h.accent = s.accent;
        h.probability = s.probability; h.ratchet = s.ratchet; h.gate = s.gate;
        out.push_back (h);
    }
    std::stable_sort (out.begin(), out.end(), [] (const Hit& a, const Hit& b) { return a.t < b.t; });
    return out;
}

// ---------------------------------------------------------------- flips
static bool twisted (const Pattern& p, int li, const Hit& h) { return rnd ({ (int64_t) p.seed, li, h.src, kTwist }) < p.mobius.twist / 100; }

std::vector<Hit> flipVelocity (const Pattern& p, int li, const std::vector<Hit>& hits, VelMode mode)
{
    if (mode == VelMode::Off || hits.empty()) return hits;
    std::vector<double> vs, out;
    for (auto& h : hits) vs.push_back (clampd (h.velocity + (h.accent ? 20 : 0), 1, 127));
    const double a = p.mobius.velAxis;
    if (mode == VelMode::Range)
    {
        const double lo = *std::min_element (vs.begin(), vs.end()), hi = *std::max_element (vs.begin(), vs.end());
        for (double v : vs) out.push_back (lo == hi ? clampd (2 * a - v, 1, 127) : lo + hi - v);
    }
    else if (mode == VelMode::Axis) for (double v : vs) out.push_back (clampd (2 * a - v, 1, 127));
    else
    {
        std::vector<double> levels (vs); std::sort (levels.begin(), levels.end()); levels.erase (std::unique (levels.begin(), levels.end()), levels.end());
        for (double v : vs) { const size_t i = (size_t) (std::lower_bound (levels.begin(), levels.end(), v) - levels.begin()); out.push_back (levels[levels.size() - 1 - i]); }
    }
    std::vector<Hit> r = hits;
    for (size_t i = 0; i < r.size(); ++i) if (twisted (p, li, r[i])) { r[i].velocity = out[i]; r[i].accent = false; }
    return r;
}

std::vector<Hit> flipRings (const Pattern& p, int li, const std::vector<Hit>& hits)
{
    if (hits.empty()) return hits;
    double lo = 1e9, hi = -1e9;
    for (auto& h : hits) { lo = std::min (lo, h.gate); hi = std::max (hi, h.gate); }
    std::vector<Hit> r = hits;
    for (auto& h : r) if (twisted (p, li, h)) h.gate = lo + hi - h.gate;
    return r;
}

int lanePartner (const Pattern& p, int li)
{
    const int j = kTables[p.mobius.laneTable == LaneTable::Subtle ? 1 : 0][li];
    const auto& L = p.mobius.lanes;
    return (L[(size_t) li].anchor || L[(size_t) j].anchor) ? li : j;
}
static std::vector<Hit> flipLane (const Pattern& p, int li, const std::vector<Hit>& hits)
{
    const int j = lanePartner (p, li);
    if (j == li) return hits;
    std::vector<Hit> r = hits;
    for (auto& h : r) if (twisted (p, li, h)) h.sound = j;
    return r;
}

std::vector<Hit> flipRests (const Pattern& p, int li, const std::vector<Hit>& hits)
{
    if (hits.empty()) return hits;
    const auto g = laneGeom (p, li);
    std::set<int> taken; for (auto& h : hits) taken.insert (h.src);
    std::vector<int> cands;
    for (int s = 1; s < g.n; ++s) if (! taken.count (s)) cands.push_back (s);
    std::vector<double> key (cands.size());
    for (size_t i = 0; i < cands.size(); ++i) key[i] = rnd ({ (int64_t) p.seed, li, cands[i], kRest });
    std::vector<size_t> idx (cands.size()); for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
    std::stable_sort (idx.begin(), idx.end(), [&] (size_t a, size_t b) { if (key[a] != key[b]) return key[a] < key[b]; return cands[a] < cands[b]; });
    const size_t k = std::min (hits.size(), (size_t) jsRound (p.mobius.density / 100 * (double) cands.size()));
    double sum = 0; for (auto& h : hits) sum += h.velocity;
    const double vel = jsRound (sum / (double) hits.size());
    std::vector<int> pick; for (size_t i = 0; i < k; ++i) pick.push_back (cands[idx[i]]);
    std::sort (pick.begin(), pick.end());
    std::vector<Hit> out;
    for (int s : pick) { Hit h; h.src = s; h.t = (int64_t) s * g.res; h.sound = li; h.velocity = vel; out.push_back (h); }
    return out;
}

double ladderPos (double g)
{
    const double L0 = (double) kLadder[0];
    if (g <= L0) return std::log2 (g / L0) / std::log2 ((double) kLadder[1] / L0);
    for (int i = 0; i < kLadderN - 1; ++i)
    {
        if (g == (double) kLadder[i]) return i;
        if (g < (double) kLadder[i + 1]) return i + std::log2 (g / (double) kLadder[i]) / std::log2 ((double) kLadder[i + 1] / (double) kLadder[i]);
    }
    const int last = kLadderN - 1;
    return g == (double) kLadder[last] ? last : last + std::log2 (g / (double) kLadder[last]) / std::log2 ((double) kLadder[last] / (double) kLadder[last - 1]);
}
int64_t mirrorGap (int64_t g, double axis, bool* approx)
{
    const double q = 2 * axis - ladderPos ((double) g);
    const int idx = (int) clampd (jsRound (q), 0, kLadderN - 1);
    if (approx) *approx = std::abs (q - idx) > 1e-9;
    return kLadder[idx];
}

GapResult flipGaps (const Pattern& p, int li, const std::vector<Hit>& hits, int64_t len, GapLen policy)
{
    if (hits.empty()) return { hits, len, 0 };
    const auto g = laneGeom (p, li); const double axis = p.mobius.gapAxis;
    const size_t n = hits.size();
    std::vector<int64_t> ts (n), gaps (n), ng (n);
    for (size_t i = 0; i < n; ++i) ts[i] = hits[i].t;
    for (size_t i = 0; i < n; ++i) gaps[i] = (i + 1 < n ? ts[i + 1] : ts[0] + len) - ts[i];
    int approx = 0; int64_t total = 0;
    for (size_t i = 0; i < n; ++i) { bool a = false; ng[i] = mirrorGap (gaps[i], axis, &a); if (a) ++approx; total += ng[i]; }
    std::vector<int64_t> pos (n); int64_t acc = ts[0];
    for (size_t i = 0; i < n; ++i) { pos[i] = acc; acc += ng[i]; }
    int64_t outLen; std::vector<int64_t> outT (n);
    if (policy == GapLen::Fit)
    {
        outLen = len;
        for (size_t i = 0; i < n; ++i) outT[i] = mod64 ((int64_t) jsRound ((double) (pos[i] - ts[0]) / (double) total * (double) len / g.res) * g.res + ts[0], len);
    }
    else if (policy == GapLen::Run) { outLen = total; for (size_t i = 0; i < n; ++i) outT[i] = mod64 (pos[i], total); }
    else
    {
        const int64_t bar = barTicks (p);
        outLen = std::max (bar, ((total + bar - 1) / bar) * bar);
        for (size_t i = 0; i < n; ++i) outT[i] = mod64 (pos[i], outLen);
    }
    std::set<int64_t> seen; std::vector<Hit> out;
    for (size_t i = 0; i < n; ++i) if (! seen.count (outT[i])) { seen.insert (outT[i]); Hit h = hits[i]; h.t = outT[i]; out.push_back (h); }
    std::stable_sort (out.begin(), out.end(), [] (const Hit& a, const Hit& b) { return a.t < b.t; });
    return { out, outLen, approx };
}

std::vector<Hit> flipBack (const std::vector<Hit>& hits, int64_t len, int64_t axisTick)
{
    std::vector<Hit> r = hits;
    for (auto& h : r) h.t = mod64 (axisTick - h.t, len);
    std::stable_sort (r.begin(), r.end(), [] (const Hit& a, const Hit& b) { return a.t < b.t; });
    return r;
}

// ---------------------------------------------------------------- variants and cycles
Variant laneVariant (const Pattern& p, int li, Kind kind)
{
    const auto& L = p.mobius.lanes[(size_t) li];
    Variant v; v.hits = baseHits (p, li); v.len = laneGeom (p, li).len;
    if (L.anchor || kind == Kind::P) return v;
    if (hasI (kind))
    {
        if (L.rests) v.hits = flipRests (p, li, v.hits);
        if (L.gaps) { auto g = flipGaps (p, li, v.hits, v.len, L.gapLen); v.hits = g.hits; v.len = g.len; v.approx = g.approx; }
        v.hits = flipVelocity (p, li, v.hits, L.vel);
        if (L.rings) v.hits = flipRings (p, li, v.hits);
        if (L.lane) v.hits = flipLane (p, li, v.hits);
    }
    if (hasR (kind) && L.back) v.hits = flipBack (v.hits, v.len, (int64_t) L.backAt * laneGeom (p, li).res);
    return v;
}

static std::vector<Hit> layerHits (const std::vector<Hit>& base, const std::vector<Hit>& extra, int64_t len, double scale)
{
    std::vector<Hit> out = base;
    std::map<std::pair<int64_t, int>, size_t> at;
    for (size_t i = 0; i < out.size(); ++i) at.emplace (std::make_pair (out[i].t, out[i].sound), i);
    for (auto& h : extra)
    {
        if (h.t >= len) continue;
        const double v = std::max (1.0, jsRound (h.velocity * scale));
        const auto k = std::make_pair (h.t, h.sound);
        auto it = at.find (k);
        if (it != at.end())
        {
            auto& o = out[it->second];
            if (v > o.velocity + (o.accent ? 20 : 0)) { o.velocity = v; o.accent = false; o.layer = true; }
        }
        else { at[k] = out.size(); Hit n = h; n.velocity = v; n.layer = true; out.push_back (n); }
    }
    return out;
}

LaneCycle laneCycle (const Pattern& p, int li)
{
    const auto& m = p.mobius;
    const auto shape = cycleShape (m.cycle);
    const int every = std::max (1, m.every);
    const Variant P = laneVariant (p, li, Kind::P), I = laneVariant (p, li, Kind::I);
    std::vector<Kind> order;
    if (m.turn && every > 1 && shape.size() > 1)
        for (size_t i = 1; i < shape.size(); ++i) { for (int e = 0; e < every - 1; ++e) order.push_back (shape[0]); order.push_back (shape[i]); }
    else for (Kind k : shape) for (int e = 0; e < every; ++e) order.push_back (k);
    LaneCycle c; int64_t start = 0;
    for (Kind kind : order)
    {
        Variant v;
        if (kind == Kind::PI) { v.len = P.len; v.approx = I.approx; v.hits = layerHits (P.hits, I.hits, P.len, 1); }
        else v = laneVariant (p, li, kind);
        auto hits = v.hits;
        if (kind == Kind::P && m.blend > 0 && ! m.lanes[(size_t) li].anchor)
        {
            std::vector<Hit> extra;
            for (auto& h : I.hits) if (rnd ({ (int64_t) p.seed, li, h.src, kBlend }) < m.blend / 100) extra.push_back (h);
            hits = layerHits (hits, extra, v.len, 0.75);
        }
        std::stable_sort (hits.begin(), hits.end(), [] (const Hit& a, const Hit& b) { return a.t != b.t ? a.t < b.t : a.sound < b.sound; });
        Seg s; s.kind = kind; s.start = start; s.len = v.len; s.hits = std::move (hits); s.approx = v.approx;
        c.segs.push_back (std::move (s));
        start += v.len;
    }
    c.period = start;
    return c;
}
Cycles allCycles (const Pattern& p) { Cycles c; for (int i = 0; i < kLanes; ++i) c[(size_t) i] = laneCycle (p, i); return c; }

// ---------------------------------------------------------------- render
double swingOffset (int64_t t, double swing)
{
    const double s = clampd (swing, 50, 75) / 100, f = (double) mod64 (t, 420) / 420;
    const double w = f < 0.5 ? f / 0.5 * s : s + (f - 0.5) / 0.5 * (1 - s);
    return jsRound ((w - f) * 420 * 1000) / 1000;
}

static bool eventLess (const Event& a, const Event& b)
{
    if (a.t != b.t) return a.t < b.t;
    if (a.lane != b.lane) return a.lane < b.lane;
    const double sa = (double) a.k / a.n, sb = (double) b.k / b.n;
    if (sa != sb) return sa < sb;
    return a.sound < b.sound;
}

int renderLaneInto (const Pattern& p, int li, int64_t t0, int64_t t1, const LaneCycle& cyc, Event* out, int cap)
{
    int count = 0;
    if (t1 <= t0 || cyc.period <= 0) return 0;
    const int res = laneGeom (p, li).res;
    const int64_t nSeg = (int64_t) cyc.segs.size();
    const int64_t c0 = floorDiv (t0, cyc.period), c1 = floorDiv (t1 - 1, cyc.period);
    for (int64_t c = c0; c <= c1; ++c)
    {
        const int64_t base = c * cyc.period;
        for (int64_t si = 0; si < nSeg; ++si)
        {
            const auto& seg = cyc.segs[(size_t) si];
            const int64_t segStart = base + seg.start;
            if (segStart >= t1 || segStart + seg.len <= t0) continue;
            const int64_t pass = c * nSeg + si;
            for (const auto& h : seg.hits)
            {
                const int64_t T = segStart + h.t;
                if (T < t0 || T >= t1) continue;
                if (h.probability < 100 && rnd ({ (int64_t) p.seed, li, pass, h.src, kProb }) * 100 >= h.probability) continue;
                const int n = std::max (1, h.ratchet);
                for (int k = 0; k < n; ++k)
                {
                    if (count >= cap) return count;
                    Event& e = out[count++];
                    e.t = T; e.k = k; e.n = n; e.span = res; e.lane = li; e.sound = h.sound;
                    e.vel = eventVelocity (h.velocity + (h.accent ? 20 : 0), k);
                    e.gate = h.gate; e.pass = pass; e.kind = seg.kind; e.layer = h.layer; e.off = swingOffset (T, p.swing);
                }
            }
        }
    }
    return count;
}

void sortEvents (Event* out, int count)
{
    // insertion sort: stable, allocation-free, and blocks hold few events
    for (int i = 1; i < count; ++i) { Event x = out[i]; int j = i - 1; while (j >= 0 && eventLess (x, out[j])) { out[j + 1] = out[j]; --j; } out[j + 1] = x; }
}

int renderInto (const Pattern& p, int64_t t0, int64_t t1, const Cycles& cycles, Event* out, int cap)
{
    int count = 0;
    for (int li = 0; li < kLanes; ++li) count += renderLaneInto (p, li, t0, t1, cycles[(size_t) li], out + count, cap - count);
    sortEvents (out, count);
    return count;
}

int eventVelocity (double velocity, int k) { return (int) clampd (jsRound (velocity * (1 - 0.08 * k)), 1, 127); }

std::vector<Event> render (const Pattern& p, int64_t t0, int64_t t1, const Cycles& cycles)
{
    // generous bound: every hit of every lane, ratchets included, for every pass in range
    size_t cap = 16;
    for (int li = 0; li < kLanes; ++li)
    {
        const auto& cyc = cycles[(size_t) li];
        if (cyc.period <= 0) continue;
        size_t perCycle = 0; for (auto& s : cyc.segs) for (auto& h : s.hits) perCycle += (size_t) std::max (1, h.ratchet);
        cap += perCycle * (size_t) ((t1 - t0) / cyc.period + 2);
    }
    std::vector<Event> out (cap);
    out.resize ((size_t) renderInto (p, t0, t1, cycles, out.data(), (int) cap));
    return out;
}

PassInfo passAt (const Pattern&, int li, int64_t T, const Cycles& cycles)
{
    const auto& cyc = cycles[(size_t) li];
    PassInfo r;
    if (cyc.period <= 0 || cyc.segs.empty()) return r;
    const int64_t c = floorDiv (T, cyc.period), rr = T - c * cyc.period, n = (int64_t) cyc.segs.size();
    for (int64_t si = 0; si < n; ++si)
    {
        const auto& s = cyc.segs[(size_t) si];
        if (rr < s.start + s.len) { r.kind = s.kind; r.pass = c * n + si; r.offset = rr - s.start; r.seg = (int) si; return r; }
    }
    const auto& s = cyc.segs.back();
    r.kind = s.kind; r.pass = c * n + n - 1; r.offset = rr - s.start; r.seg = (int) n - 1;
    return r;
}

// ---------------------------------------------------------------- words
static std::string lower (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; }

std::string describe (const Pattern& p)
{
    const auto& m = p.mobius;
    auto hasSteps = [&] (int i) { return ! p.rows[(size_t) i].steps.empty(); };
    auto on = [&] (auto pred) { for (int i = 0; i < kLanes; ++i) if (! m.lanes[(size_t) i].anchor && hasSteps (i) && pred (m.lanes[(size_t) i])) return true; return false; };
    std::vector<std::string> parts;
    if (on ([] (const LaneSet& L) { return L.lane; }))
    {
        std::set<int> said; int count = 0;
        for (int i = 0; i < kLanes && count < 2; ++i)
        {
            const int j = lanePartner (p, i);
            if (m.lanes[(size_t) i].lane && j != i && ! said.count (i) && hasSteps (i))
            {
                said.insert (i); said.insert (j); ++count;
                parts.push_back (lower (kRoles[i]) + "s become " + lower (kRoles[kTables[m.laneTable == LaneTable::Subtle ? 1 : 0][i]]) + "s");
            }
        }
    }
    if (on ([] (const LaneSet& L) { return L.vel != VelMode::Off; })) parts.push_back ("loud becomes soft");
    if (on ([] (const LaneSet& L) { return L.rests; })) parts.push_back ("hits move into the gaps");
    if (on ([] (const LaneSet& L) { return L.gaps; }))
    {
        const double a = m.gapAxis;
        std::string w = kLadderNames[(int) std::floor (a)];
        if (std::fmod (a, 1.0) != 0) w += std::string ("|") + kLadderNames[(int) std::ceil (a)];
        parts.push_back ("gaps mirror on the " + w + " axis");
    }
    if (on ([] (const LaneSet& L) { return L.rings; })) parts.push_back ("long notes become short");
    std::string flip;
    for (size_t i = 0; i < parts.size(); ++i) flip += (i ? ", " : "") + parts[i];
    if (flip.empty()) flip = "nothing flips yet";
    const std::string back = on ([] (const LaneSet& L) { return L.back; }) ? "plays backwards" : "nothing plays backwards";
    const std::string when = m.turn && m.every > 1 ? " (last pass of " + std::to_string (m.every) + ")" : m.every > 1 ? " (every " + std::to_string (m.every) + " passes)" : "";
    switch (m.cycle)
    {
        case Cycle::Same: return "Same every pass: the M\xC3\xB6" "bius loop is off.";
        case Cycle::BackForth: return "Pass B" + when + ": the phrase " + back + ".";
        case Cycle::UpsideBack: return "Pass B" + when + ": " + flip + ", and it " + back + ".";
        case Cycle::All4: return "Four passes: as written, backwards, flipped (" + flip + "), then both.";
        case Cycle::Layer: return "Every pass plays the phrase and its flip together: " + flip + ".";
        default: return "Pass B" + when + ": " + flip + ".";
    }
}

int backIsShift (const Pattern& p, int li)
{
    const auto g = laneGeom (p, li);
    std::vector<int> s;
    for (auto& [k, st] : p.rows[(size_t) li].steps) if (k < g.n) s.push_back (k);
    if (s.size() < 2) return -1;
    const int a = p.mobius.lanes[(size_t) li].backAt;
    std::set<int> set (s.begin(), s.end());
    for (int k = 0; k < g.n; ++k)
    {
        bool all = true;
        for (int x : s) if (! set.count ((int) mod64 (mod64 (a - x, g.n) + k, g.n))) { all = false; break; }
        if (all) return k;
    }
    return -1;
}

const char* const kFunctions[9] = { "Flipped \xC2\xB7 loud and soft", "Flipped \xC2\xB7 sounds swap", "Flipped \xC2\xB7 into the gaps", "Flipped \xC2\xB7 gaps mirrored",
                                    "Flipped \xC2\xB7 long and short", "Backwards", "Flipped and backwards", "All four ways", "Layered" };

std::string presetFunction (const Pattern& p)
{
    for (auto* f : kFunctions) if (p.fn == f) return p.fn;
    const auto& m = p.mobius;
    if (m.cycle == Cycle::BackForth) return kFunctions[5];
    if (m.cycle == Cycle::UpsideBack) return kFunctions[6];
    if (m.cycle == Cycle::All4) return kFunctions[7];
    if (m.cycle == Cycle::Layer || m.blend > 0) return kFunctions[8];
    int rests = 0, gaps = 0, lane = 0, rings = 0, vel = 0;
    for (int i = 0; i < kLanes; ++i)
    {
        const auto& L = m.lanes[(size_t) i];
        if (L.anchor || p.rows[(size_t) i].steps.empty()) continue;
        const auto a = laneVariant (p, i, Kind::P).hits, b = laneVariant (p, i, Kind::I).hits;
        if (L.rests) ++rests;
        if (L.gaps) ++gaps;
        if (L.lane) for (auto& h : b) if (h.sound != i) { ++lane; break; }
        if (L.rings) for (size_t k = 0; k < a.size() && k < b.size(); ++k) if (b[k].gate != a[k].gate) { ++rings; break; }
        if (L.vel != VelMode::Off && ! L.rests && ! L.gaps) for (size_t k = 0; k < a.size() && k < b.size(); ++k) if (b[k].velocity != a[k].velocity) { ++vel; break; }
    }
    if (rests) return kFunctions[2];
    if (gaps) return kFunctions[3];
    if (lane) return kFunctions[1];
    if (rings) return kFunctions[4];
    if (vel) return kFunctions[0];
    return m.cycle == Cycle::Same ? kFunctions[8] : kFunctions[0];
}
} // namespace mobius
