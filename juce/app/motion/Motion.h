// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [motionrec] MOTION RECORD (ours; stock 1.60 has none - emulator 2026-12-01, docs/STEP_LOCKS.md "Motion record").
// While REC + PLAY, moving a parameter (a knob on any page, or a MIDI IN CC / pitch bend) writes its value into the
// shown pattern as a MOTION LANE of that track and parameter; playback glides the parameter along the lane.
//
// Data (UI thread): per pattern a list of lanes (track, destination id = mod::Dest / the LFO destination ids, ModDest.h,
// so FX lanes are bound to their effect type like LFO destinations), each with kRes points per step (1/8 step: 15.6 ms
// at 120 BPM). A point is a float in the destination's own units (FX: the stored integer domain; VOLUME 0..127; PAN
// -64..64; SEND 0..127; PITCH cents; MIDI CC page slots and MIDI MIXER: wire values). NaN = no point.
//
// Playback rule (built once per edit into a dense table, Snap): over the track's loop, a slot with a point plays it;
// between two points at most kBridge slots apart the value is the straight line between them (a turned knob's sweep);
// across a longer gap the last point HOLDS (circularly: a lane with any point defines the whole loop) and the jump to
// the next point is spread over the one slot before it. The engine then reads the table linearly inside a slot (no
// steps at slot edges) and a one-pole smoother (kSmoothMs) rounds the corners: no zipper, no click on big jumps.
//
// Plain C++: no JUCE, no allocation on the audio thread (Player only reads Snap and its own fixed arrays).
#pragma once
#include "../SeqCore.h"
#include "../mod/ModDest.h"
#include "../fx/EchoTimes.h"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace motion
{
constexpr int kRes = 8;                                    // points per step
constexpr int kSlots = seq::kMaxSteps * kRes;              // 2048 per lane (16 bars)
constexpr int kMaxLanes = 64;                              // per pattern
constexpr int kMaxPerTrack = 12;                           // lanes one track plays at once
constexpr int kBridge = 2 * kRes;                          // points up to 2 steps apart are joined by a line
constexpr float kSmoothMs = 4.0f;                          // engine smoother time constant
inline float none() { return std::numeric_limits<float>::quiet_NaN(); }
inline bool isNone (float v) { return v != v; }

struct Lane
{
    uint8_t track = 0;
    int32_t dest = 0;
    bool off = false;                                      // switched OFF on the MOTION page: kept, not played
    std::vector<float> pt;                                 // kSlots, NaN = no point
    Lane() : pt ((size_t) kSlots, none()) {}
    int count() const { int n = 0; for (float v : pt) if (! isNone (v)) ++n; return n; }
    bool empty() const { for (float v : pt) if (! isNone (v)) return false; return true; }
};

// one pattern's lanes (Sequencer::Pat::motion)
struct Set
{
    std::vector<Lane> lanes;
    bool any() const { return ! lanes.empty(); }
    Lane* find (int t, int dest) { for (auto& l : lanes) if (l.track == t && l.dest == dest) return &l; return nullptr; }
    const Lane* find (int t, int dest) const { for (auto& l : lanes) if (l.track == t && l.dest == dest) return &l; return nullptr; }
    Lane* get (int t, int dest)                            // nullptr = full (kMaxLanes / kMaxPerTrack)
    {
        if (auto* l = find (t, dest)) return l;
        if ((int) lanes.size() >= kMaxLanes || perTrack (t) >= kMaxPerTrack) return nullptr;
        lanes.emplace_back();
        lanes.back().track = (uint8_t) t; lanes.back().dest = dest;
        return &lanes.back();
    }
    int perTrack (int t) const { int n = 0; for (auto& l : lanes) if (l.track == t) ++n; return n; }
    void prune() { for (size_t i = lanes.size(); i-- > 0;) if (lanes[i].empty()) lanes.erase (lanes.begin() + (long) i); }
    void clear() { lanes.clear(); }
    bool removeLane (int t, int dest)
    {
        for (size_t i = 0; i < lanes.size(); ++i) if (lanes[i].track == t && lanes[i].dest == dest) { lanes.erase (lanes.begin() + (long) i); return true; }
        return false;
    }
    int clearTrack (int t) { int n = 0; for (size_t i = lanes.size(); i-- > 0;) if (lanes[i].track == t) { lanes.erase (lanes.begin() + (long) i); ++n; } return n; }
    // points of steps [a, a + n) of track t (-1 = all tracks) go
    void clearSteps (int t, int a, int n)
    {
        for (auto& l : lanes)
            if (t < 0 || l.track == t)
                for (int i = a * kRes; i < (a + n) * kRes && i < kSlots; ++i) if (i >= 0) l.pt[(size_t) i] = none();
        prune();
    }
    void swapTracks (int a, int b) { for (auto& l : lanes) { if (l.track == a) l.track = (uint8_t) b; else if (l.track == b) l.track = (uint8_t) a; } }
    // steps [a, a + n) of track st (-1 = all) of `src` onto `this` from step da, track dt (-1 = the same tracks):
    // the destination range is replaced (points the source has none for go)
    void copySteps (const Set& src, int st, int a, int n, int dt, int da)
    {
        std::vector<Lane> buf;
        for (const auto& l : src.lanes)
            if (st < 0 || l.track == st)
            {
                Lane c; c.track = (uint8_t) (st < 0 || dt < 0 ? l.track : dt); c.dest = l.dest; c.off = l.off;
                for (int i = 0; i < n * kRes; ++i)
                {
                    const int f = a * kRes + i, d = da * kRes + i;
                    if (f >= 0 && f < kSlots && d >= 0 && d < kSlots) c.pt[(size_t) d] = l.pt[(size_t) f];
                }
                buf.push_back (std::move (c));
            }
        clearSteps (st < 0 ? -1 : (dt < 0 ? st : dt), da, n);
        for (auto& c : buf)
        {
            if (c.empty()) continue;
            const bool fresh = find (c.track, c.dest) == nullptr;
            Lane* l = get (c.track, c.dest);
            if (l == nullptr) continue;
            if (fresh) l->off = c.off;
            for (int i = 0; i < kSlots; ++i) if (! isNone (c.pt[(size_t) i])) l->pt[(size_t) i] = c.pt[(size_t) i];
        }
    }

    // ---- storage: our PatternData property sp16appMotion (stock ignores it; the re-save sidecar keeps it) -------------
    // 'M' 1 ([lfodest] 2 when a lane moves a 2BAND EQ: its six ids follow stock's order since 2.0; in a 1 they are turned into the ids of the
    // knobs that were recorded), then per lane: track u8, dest i32 LE, runs u16 LE; per run: start u16, count u16, count x float32 LE
    static bool isEq (int32_t dest) { return dest >= 100 && dest < 400 && dest % 100 >= 11 && dest % 100 <= 16; }
    std::vector<uint8_t> encode() const
    {
        std::vector<uint8_t> b;
        if (lanes.empty()) return b;
        bool eq = false; for (const auto& l : lanes) eq |= ! l.empty() && isEq (l.dest);
        b.push_back ('M'); b.push_back (eq ? 2 : 1);
        auto u16 = [&b] (int v) { b.push_back ((uint8_t) v); b.push_back ((uint8_t) (v >> 8)); };
        auto u32 = [&b] (uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back ((uint8_t) (v >> (8 * i))); };
        for (const auto& l : lanes)
        {
            if (l.empty()) continue;
            b.push_back ((uint8_t) (l.track | (l.off ? 0x80 : 0))); u32 ((uint32_t) l.dest);   // bit 7 = OFF
            const size_t runsAt = b.size(); u16 (0);
            int runs = 0;
            for (int i = 0; i < kSlots;)
            {
                if (isNone (l.pt[(size_t) i])) { ++i; continue; }
                int j = i;
                while (j < kSlots && ! isNone (l.pt[(size_t) j])) ++j;
                u16 (i); u16 (j - i);
                for (int k = i; k < j; ++k) { uint32_t x; std::memcpy (&x, &l.pt[(size_t) k], 4); u32 (x); }
                ++runs; i = j;
            }
            b[runsAt] = (uint8_t) runs; b[runsAt + 1] = (uint8_t) (runs >> 8);
        }
        return b;
    }
    bool decode (const uint8_t* d, size_t n)
    {
        lanes.clear();
        if (n < 2 || d[0] != 'M' || (d[1] != 1 && d[1] != 2)) return false;
        const bool old = d[1] == 1;
        size_t p = 2;
        auto u16 = [&] () { const int v = d[p] | d[p + 1] << 8; p += 2; return v; };
        auto u32 = [&] () { uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= (uint32_t) d[p + (size_t) i] << (8 * i); p += 4; return v; };
        while (p + 7 <= n)
        {
            const bool off = (d[p] & 0x80) != 0;
            const int t = d[p++] & 15;
            int32_t dest = (int32_t) u32(); if (old && isEq (dest)) { static const int8_t to[6] = { 12, 13, 11, 15, 16, 14 }; dest = dest / 100 * 100 + to[dest % 100 - 11]; }
            const int runs = u16();
            Lane* l = get (t, dest);
            if (l != nullptr) l->off = off;
            for (int r = 0; r < runs; ++r)
            {
                if (p + 4 > n) return false;
                const int a = u16(), c = u16();
                if (p + (size_t) c * 4 > n) return false;
                for (int k = 0; k < c; ++k)
                {
                    const uint32_t x = u32(); float v; std::memcpy (&v, &x, 4);
                    if (l != nullptr && a + k < kSlots && std::isfinite (v)) l->pt[(size_t) (a + k)] = v;
                }
            }
        }
        prune();
        return true;
    }
};

// ---- the dense playback table of one pattern (UI builds, the audio thread reads; immutable once published) ----------
struct PlayLane
{
    uint8_t track = 0;
    int32_t dest = 0;
    int lo = 0, hi = kSlots;                               // the track's loop in slots [lo, hi)
    bool stepped = false;                                  // a switch-like parameter: holds, never glides
    float d[kSlots];                                       // target per slot (valid in [lo, hi))
    float at (double slot) const                           // linear inside a slot, wrapping at the loop end
    {
        const int n = hi - lo;
        double x = slot - lo;
        x -= std::floor (x / n) * n;
        const int i = (int) x; const float f = (float) (x - i);
        if (stepped) return d[lo + i];
        const int j = i + 1 < n ? i + 1 : 0;
        return d[lo + i] + (d[lo + j] - d[lo + i]) * f;
    }
};
struct Snap
{
    int n = 0;
    std::unique_ptr<PlayLane[]> lane;
};
// lanes of `set` over the loops given (loop start / length in steps per track) -> a table; nullptr = no lanes.
// stepped (dest): a switch-like parameter (FX ranges of 8 values or less, types / SYNC): values hold, no line, no glide
template <typename Stepped>
inline Snap* build (const Set& set, const int* loopStart, const int* loopLen, Stepped&& stepped)
{
    int n = 0;
    for (const auto& l : set.lanes) if (! l.empty() && ! l.off) ++n;
    if (n == 0) return nullptr;
    auto* s = new Snap;
    s->lane.reset (new PlayLane[(size_t) n]);
    for (const auto& l : set.lanes)
    {
        if (l.empty() || l.off) continue;
        PlayLane& p = s->lane[s->n];
        p.track = l.track; p.dest = l.dest; p.stepped = stepped (l.dest);
        if (! p.stepped && fx::echoTimeDest (l.dest))        // [echotimes] an added DELAY TIME is a list entry: hold, no line
            for (const float v : l.pt) if (v >= (float) fx::kEchoAdded) { p.stepped = true; break; }
        p.lo = loopStart[l.track & 15] * kRes; p.hi = (loopStart[l.track & 15] + loopLen[l.track & 15]) * kRes;
        if (p.lo < 0) p.lo = 0;
        if (p.hi > kSlots) p.hi = kSlots;
        if (p.hi <= p.lo) continue;
        const int L = p.hi - p.lo;
        std::vector<int> idx;                               // points inside the loop
        for (int i = p.lo; i < p.hi; ++i) if (! isNone (l.pt[(size_t) i])) idx.push_back (i);
        if (idx.empty()) continue;                         // only points outside the loop: not played
        const int m = (int) idx.size();
        for (int q = 0; q < m; ++q)
        {
            const int a = idx[(size_t) q], b = idx[(size_t) ((q + 1) % m)];
            const float va = l.pt[(size_t) a], vb = l.pt[(size_t) b];
            int gap = b - a; if (gap <= 0) gap += L;          // circular (one point: gap = L, holds)
            for (int k = 0; k < gap; ++k)
            {
                const int i = p.lo + (a - p.lo + k) % L;
                p.d[i] = gap <= kBridge && ! p.stepped ? va + (vb - va) * (float) k / (float) gap : va;   // a line, else hold
            }
        }
        ++s->n;
    }
    if (s->n == 0) { delete s; return nullptr; }
    return s;
}

// the position of a track in steps (fraction included) on its own grid, `phase` beats after the phase origin
inline double trackPos (double phase, const seq::TrackPlay& tr, int patLen, int resetSteps)
{
    const seq::TrackGrid g (tr, patLen, resetSteps);
    const long k = g.indexAt (phase, 1e-9);
    double f = (phase - g.timeOf (k)) / g.stepBeats;
    f = f < 0.0 ? 0.0 : f > 0.999999 ? 0.999999 : f;
    return g.stepOf (k) + f;
}

// ---- engine side (audio thread reads; UI publishes) ------------------------------------------------------------------
// The values of one block, per track: destination + smoothed value (the mod bus / FX host / MIDI out apply them).
struct Out
{
    int n[16] {};
    int32_t dest[16][kMaxPerTrack] {};
    float v[16][kMaxPerTrack] {};
    float get (int t, int dest, float dflt) const { for (int i = 0; i < n[t]; ++i) if (this->dest[t][i] == dest) return v[t][i]; return dflt; }
};

class Player
{
public:
    static constexpr int kKeys = 64 * 64;                  // scene * 64 + pattern
    // ---- UI thread ----
    // a new table for pattern `key` (nullptr = none); returns the old one, to free once the audio thread moved on
    // (retire + collect below)
    const Snap* publish (int key, const Snap* s) { return key >= 0 && key < kKeys ? table[key].exchange (s, std::memory_order_acq_rel) : s; }
    // a parameter being moved live on track t: its lane is not played (the knob / controller is heard)
    void setLive (int t, int dest, bool on)
    {
        if (t < 0 || t > 15 || dest == 0) return;          // one writer (the UI thread)
        if (on)
        {
            for (auto& x : live[t]) if (x.load (std::memory_order_relaxed) == dest) return;
            for (auto& x : live[t]) if (x.load (std::memory_order_relaxed) == 0) { x.store (dest, std::memory_order_release); return; }
        }
        else for (auto& x : live[t]) if (x.load (std::memory_order_relaxed) == dest) x.store (0, std::memory_order_release);
    }
    void clearLive() { for (auto& r : live) for (auto& x : r) x.store (0); }
    bool isLive (int t, int dest) const { for (auto& x : live[t & 15]) if (x.load (std::memory_order_acquire) == dest) return true; return false; }

    // ---- audio thread, once per block before the tracks render ----
    // key = the playing pattern (-1 / stopped: nothing plays), p = its pattern snapshot (loops), phase = beats since the
    // tracks' phase origin, n = block frames
    void block (int key, const seq::PatternSnap* p, double phase, bool playing, int n, Out& out)
    {
        const Snap* s = playing && key >= 0 && key < kKeys && p != nullptr ? table[key].load (std::memory_order_acquire) : nullptr;
        const float a = 1.0f - std::exp (-(float) n / (kSmoothMs * 44.1f));
        Out o;
        if (s != nullptr)
        {
            double pos[16]; bool have[16] {};
            for (int i = 0; i < s->n; ++i)
            {
                const PlayLane& l = s->lane[i];
                const int t = l.track & 15;
                if (isLive (t, l.dest) || o.n[t] >= kMaxPerTrack) continue;
                if (! have[t]) { pos[t] = trackPos (phase, p->track[t], p->length, p->resetSteps) * kRes; have[t] = true; }
                const float target = l.at (pos[t]);
                float v = target;
                if (! l.stepped)
                    for (int j = 0; j < out.n[t]; ++j)            // smoother: from last block's value of this lane
                        if (out.dest[t][j] == l.dest) { v = out.v[t][j] + (target - out.v[t][j]) * a; break; }
                o.dest[t][o.n[t]] = l.dest; o.v[t][o.n[t]] = v; ++o.n[t];
            }
        }
        out = o;
        for (int t = 0; t < 16; ++t)                           // the UI's copy (dock values follow the lane)
        {
            if (o.n[t] == 0 && showN[t].load (std::memory_order_relaxed) == 0) continue;
            for (int i = 0; i < o.n[t]; ++i) { showD[t][i].store (o.dest[t][i], std::memory_order_relaxed); showV[t][i].store (o.v[t][i], std::memory_order_relaxed); }
            showN[t].store (o.n[t], std::memory_order_release);
        }
    }
    // UI: the value track t's lane `dest` plays now (false: none plays - stopped, no lane, OFF or moved live)
    bool shown (int t, int dest, float& v) const
    {
        if (t < 0 || t > 15) return false;
        const int n = showN[t].load (std::memory_order_acquire);
        for (int i = 0; i < n && i < kMaxPerTrack; ++i)
            if (showD[t][i].load (std::memory_order_relaxed) == dest) { v = showV[t][i].load (std::memory_order_relaxed); return true; }
        return false;
    }
private:
    std::atomic<const Snap*> table[kKeys] {};
    std::atomic<int32_t> live[16][8] {};                   // [striprec] 4 -> 8: a USER strip page moves 8 lanes at once
    std::atomic<int> showN[16] {};
    std::atomic<int32_t> showD[16][kMaxPerTrack] {};
    std::atomic<float> showV[16][kMaxPerTrack] {};
};
}
