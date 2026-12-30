#include "MidiClip.h"

namespace selecta
{
static void put32 (std::vector<uint8_t>& b, uint32_t v) { for (int s = 24; s >= 0; s -= 8) b.push_back ((uint8_t) (v >> s)); }
static void put16 (std::vector<uint8_t>& b, uint32_t v) { b.push_back ((uint8_t) (v >> 8)); b.push_back ((uint8_t) v); }
static void putVar (std::vector<uint8_t>& b, uint32_t v)
{
    uint8_t tmp[5]; int n = 0;
    do { tmp[n++] = (uint8_t) (v & 0x7F); v >>= 7; } while (v != 0);
    while (n > 0) { --n; b.push_back ((uint8_t) (tmp[n] | (n > 0 ? 0x80 : 0))); }
}
static void putText (std::vector<uint8_t>& t, uint8_t type, const std::string& s)
{
    putVar (t, 0); t.push_back (0xFF); t.push_back (type); putVar (t, (uint32_t) s.size());
    t.insert (t.end(), s.begin(), s.end());
}
static void putTrack (std::vector<uint8_t>& out, const std::vector<uint8_t>& t)
{
    for (char c : { 'M', 'T', 'r', 'k' }) out.push_back ((uint8_t) c);
    put32 (out, (uint32_t) t.size());
    out.insert (out.end(), t.begin(), t.end());
}

std::vector<uint8_t> writeMidiClip (std::span<const Hit> hits, std::span<const LaneRoute> routes, const ClipOptions& o)
{
    struct Note { int64_t on, off; uint8_t ch, note, vel; };
    std::vector<Note> notes;
    for (const auto& h : hits)
    {
        if (h.lane < 0 || h.lane >= (int) routes.size() || ! routes[(size_t) h.lane].send) continue;
        if (h.tick < 0 || h.tick >= o.lengthTicks) continue;
        const auto& r = routes[(size_t) h.lane];
        const int64_t on = std::clamp<int64_t> ((int64_t) std::llround (h.time()), 0, std::max<int64_t> (0, o.lengthTicks - 1));
        notes.push_back ({ on, std::min (o.lengthTicks, on + std::max (1, h.length)), (uint8_t) (std::clamp (r.channel, 1, 16) - 1),
                           (uint8_t) std::clamp (r.note, 0, 127), (uint8_t) r.map (h.velocity) });
    }
    std::stable_sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b) { return a.on < b.on; });

    struct Ev { int64_t t; int order; uint8_t s, a, b; };
    std::vector<Ev> ev;
    std::array<int, 16 * 128> last; last.fill (-1); // never leave two of the same note sounding: DAWs disagree about that
    for (size_t i = 0; i < notes.size(); ++i)
    {
        auto& slot = last[(size_t) notes[i].ch * 128 + notes[i].note];
        if (slot >= 0)
        {
            auto& p = notes[(size_t) slot];
            if (p.on == notes[i].on) { p.vel = std::max (p.vel, notes[i].vel); notes[i].vel = 0; continue; } // same instant: keep the louder
            p.off = std::min (p.off, notes[i].on);
        }
        slot = (int) i;
    }
    for (const auto& n : notes)
    {
        if (n.vel == 0) continue;
        ev.push_back ({ n.on, 1, (uint8_t) (0x90 | n.ch), n.note, n.vel });
        ev.push_back ({ n.off, 0, (uint8_t) (0x80 | n.ch), n.note, 0 });
    }
    std::stable_sort (ev.begin(), ev.end(), [] (const Ev& a, const Ev& b) { return a.t != b.t ? a.t < b.t : a.order < b.order; });

    std::vector<uint8_t> out;
    for (char c : { 'M', 'T', 'h', 'd' }) out.push_back ((uint8_t) c);
    put32 (out, 6); put16 (out, 1); put16 (out, 2); put16 (out, kPPQ);

    std::vector<uint8_t> t;
    putText (t, 0x03, o.name);
    const uint32_t us = (uint32_t) std::clamp<int64_t> (std::llround (60000000.0 / std::max (1.0, o.bpm)), 1, 0xFFFFFF);
    putVar (t, 0); t.insert (t.end(), { 0xFF, 0x51, 0x03, (uint8_t) (us >> 16), (uint8_t) (us >> 8), (uint8_t) us });
    int unit = 0; while ((1 << (unit + 1)) <= o.beatUnit) ++unit;
    putVar (t, 0); t.insert (t.end(), { 0xFF, 0x58, 0x04, (uint8_t) o.beatsPerBar, (uint8_t) unit, 24, 8 });
    putVar (t, 0); t.insert (t.end(), { 0xFF, 0x2F, 0x00 });
    putTrack (out, t);

    t.clear();
    putText (t, 0x03, o.name);
    int64_t at = 0;
    for (const auto& e : ev) { putVar (t, (uint32_t) (e.t - at)); t.insert (t.end(), { e.s, e.a, e.b }); at = e.t; }
    putVar (t, (uint32_t) std::max<int64_t> (0, o.lengthTicks - at)); t.insert (t.end(), { 0xFF, 0x2F, 0x00 });
    putTrack (out, t);
    return out;
}

void MidiCapture::drain()
{
    auto r = readPos.load (std::memory_order_relaxed);
    const auto w = writePos.load (std::memory_order_acquire);
    while (r != w)
    {
        if (! kept.empty() && kept.back().take != ring[r].take) kept.clear();
        kept.push_back (ring[r]);
        r = (r + 1) % ring.size();
    }
    readPos.store (r, std::memory_order_release);
    if (kept.size() > 4096)
    {
        const int64_t oldest = kept.back().hit.tick - (int64_t) kKeepBars * kTicksBar;
        std::erase_if (kept, [&] (const Entry& e) { return e.hit.tick < oldest; });
    }
}

MidiCapture::Take MidiCapture::lastBars (int bars, int64_t barTicks)
{
    const int64_t end = floorDiv (now.load (std::memory_order_acquire), barTicks) * barTicks;
    const auto current = nowTake.load (std::memory_order_relaxed);
    drain();
    Take t;
    if (kept.empty() || kept.back().take != current || bars <= 0) return t;
    int64_t first = kept.front().hit.tick;
    for (auto& e : kept) first = std::min (first, e.hit.tick);
    t.startTick = std::max (end - (int64_t) bars * barTicks, floorDiv (first, barTicks) * barTicks);
    t.bars = (int) std::max<int64_t> (0, (end - t.startTick) / barTicks);
    for (auto& e : kept)
        if (e.hit.tick >= t.startTick && e.hit.tick < end) { t.hits.push_back (e.hit); t.hits.back().tick -= t.startTick; }
    return t;
}
} // namespace selecta
