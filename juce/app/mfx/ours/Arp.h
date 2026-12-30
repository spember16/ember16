// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midifx] ARP: the notes held now (pads incl. chords / SCALE pads, MIDI in, the sequencer's chords and overlapping
// step notes - a step note counts as held for its length) are played one at a time on a RATE grid (1/32 .. 1/2,
// triplets / dotted; locked to the transport, free-running while stopped), MODE UP / DOWN / UP-DN / RANDOM / PLAYED,
// over OCTAVES 1..4, each note GATE % of the rate long. The held notes themselves do not sound. LATCH ON: released
// notes keep playing until a new note arrives after all were released (it starts a new set). uid 5.
#pragma once
#include "../Core.h"

namespace mfx { namespace arpfx {
enum { Mode, Rate, Octaves, Gate, Latch, kParams };
enum { Up, Down, UpDown, Random, Played };
static const char* const kModes[] = { "UP", "DOWN", "UP-DN", "RANDOM", "PLAYED" };
static const char* const kOnOff[] = { "OFF", "ON" };
constexpr int kHeld = 16;
constexpr int kTol = 96;                      // samples: a note this late after an empty grid tick still plays on it

struct State
{
    struct H { Ev e; int64_t end; uint32_t order; bool released, fin; } h[kHeld];   // [ringout] fin: LATCH does not keep it
    int n = 0;
    uint32_t order = 0, step = 0;
    int64_t missedAt = -1;
};
inline void init (void* st) { new (st) State(); }

inline int sequence (const State& s, int mode, int octaves, uint8_t* out)    // the played order of the held notes
{
    int idx[kHeld], m = 0;
    for (int i = 0; i < s.n; ++i) idx[m++] = i;
    for (int i = 1; i < m; ++i)                                  // UP / DOWN / RANDOM: by key; PLAYED: by arrival
        for (int j = i; j > 0; --j)
        {
            const auto& a = s.h[idx[j - 1]]; const auto& b = s.h[idx[j]];
            const bool swap = mode == Played ? b.order < a.order : (b.e.key < a.e.key || (b.e.key == a.e.key && b.order < a.order));
            if (swap) { const int t = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = t; } else break;
        }
    int k = 0;
    for (int o = 0; o < octaves; ++o)
        for (int i = 0; i < m; ++i) { const int key = s.h[idx[i]].e.key + 12 * o; if (key <= 127) out[k++] = (uint8_t) idx[i] | (uint8_t) (o << 5); }
    if (mode == Down) for (int i = 0; i < k / 2; ++i) { const uint8_t t = out[i]; out[i] = out[k - 1 - i]; out[k - 1 - i] = t; }
    if (mode == UpDown && k > 2) { const int up = k; for (int i = up - 2; i >= 1; --i) out[k++] = out[i]; }
    return k;
}

inline void process (void* sv, const int32_t* p, const Ctx& c, Rng& rng, const Ev* in, int nin, Emit& em)
{
    auto& s = *static_cast<State*> (sv);
    if (c.started) s.step = 0;
    const double rate = syncSteps (p[Rate]);
    const int octaves = p[Octaves] < 1 ? 1 : p[Octaves] > 4 ? 4 : p[Octaves];
    const bool latch = p[Latch] != 0;
    const int32_t len = (int32_t) std::max (32.0, rate * c.sps * (p[Gate] < 10 ? 10 : p[Gate] > 200 ? 200 : p[Gate]) / 100.0);
    auto release = [&] (int i) { if (latch && ! s.h[i].fin) s.h[i].released = true; else s.h[i] = s.h[--s.n]; };
    auto expire = [&] (int64_t now)
    {
        for (int i = s.n - 1; i >= 0; --i) if (! s.h[i].released && s.h[i].end <= now) release (i);
    };
    auto fire = [&] (int off)
    {
        const int64_t now = c.t0 + off;
        expire (now + 1);
        uint8_t seq[kHeld * 4 * 2];
        const int k = sequence (s, p[Mode], octaves, seq);
        if (k == 0) { s.missedAt = now; return; }
        s.missedAt = -1;
        const int pick = p[Mode] == Random ? rng.below (k) : (int) (s.step % (uint32_t) k);
        ++s.step;
        const auto& src = s.h[seq[pick] & 31];
        Ev x = src.e;
        x.kind = On; x.key = (uint8_t) (src.e.key + 12 * (seq[pick] >> 5)); x.len = len; x.id = c.newId();
        em.put (x, off);
    };
    auto take = [&] (const Ev& e)
    {
        if (e.kind == On)
        {
            bool any = false;                                    // LATCH: the first note after all were released
            for (int i = 0; i < s.n; ++i) any |= ! s.h[i].released;
            if (latch && ! any) s.n = 0;
            int w = s.n;
            if (w >= kHeld) { w = 0; for (int i = 1; i < s.n; ++i) if (s.h[i].order < s.h[w].order) w = i; } else ++s.n;
            s.h[w].e = e;
            s.h[w].end = e.len > 0 ? c.t0 + e.off + e.len : INT64_MAX;
            s.h[w].order = ++s.order; s.h[w].released = s.h[w].fin = false;
            return;
        }
        for (int i = 0; i < s.n; ++i) if (s.h[i].e.id == e.id && ! s.h[i].released) { release (i); return; }
    };
    int ii = 0;
    auto group = [&] (int lim)
    {
        while (ii < nin && in[ii].off <= lim)
        {
            const int o = in[ii].off;
            while (ii < nin && in[ii].off == o) take (in[ii++]);
            if (s.missedAt >= 0 && c.t0 + o - s.missedAt <= kTol && s.n > 0) fire (o);
        }
    };
    // [freeze] one tolerance for both block edges (in grid units): a tick on a block boundary belongs to the later block
    // only. Before, a tick a hair before the boundary passed this block's end test and the next block's start test too
    // and played twice (seen in the FREEZE render; live as an ARP sequence one note off from pass to pass).
    constexpr double kEdge = 1e-7;
    const double first = std::ceil (c.pos / rate - kEdge) * rate;
    const double endG = c.pos / rate + c.n / c.sps / rate - kEdge;
    for (double g = first; g / rate < endG; g += rate)
    {
        int off = (int) ((g - c.pos) * c.sps + 1e-6);
        if (off < 0) off = 0;
        if (off >= c.n) off = c.n - 1;
        group (off);
        fire (off);
    }
    group (c.n);
}
inline void stop (void* sv)
{   // STOP: the sequencer's notes leave; held pads / MIDI-in keys stay (a latched set stays too)
    auto& s = *static_cast<State*> (sv);
    int w = 0;
    for (int i = 0; i < s.n; ++i) if (s.h[i].e.src != FromSeq) s.h[w++] = s.h[i];
    s.n = w; s.missedAt = -1;
}
inline void mute (void* sv)
{   // [ringout] MUTE = RING OUT: the sequencer's latched notes leave, its held ones end with their length (no LATCH)
    auto& s = *static_cast<State*> (sv);
    int w = 0;
    for (int i = 0; i < s.n; ++i)
    {
        if (s.h[i].e.src == FromSeq) { if (s.h[i].released) continue; s.h[i].fin = true; }
        s.h[w++] = s.h[i];
    }
    s.n = w;
}
inline void format (char* o, int k, int v, const int32_t*)
{
    switch (k)
    {
        case Mode: std::snprintf (o, 16, "%s", kModes[v < 0 ? 0 : v > 4 ? 4 : v]); break;
        case Rate: std::snprintf (o, 16, "%s", syncName (v)); break;
        case Gate: std::snprintf (o, 16, "%d%%", v); break;
        case Latch: std::snprintf (o, 16, "%s", kOnOff[v ? 1 : 0]); break;
        default: std::snprintf (o, 16, "%d", v); break;
    }
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 5; x.treeName = "Arp"; x.name = "ARP"; x.rowName = "ARP";
        x.numParams = kParams;
        x.params[Mode] = { "MODE", 0, 4, 0, kModes };
        x.params[Rate] = { "RATE", 0, kSyncN - 1, 3, nullptr };
        x.params[Octaves] = { "OCTAVES", 1, 4, 1, nullptr };
        x.params[Gate] = { "GATE", 10, 200, 50, nullptr };
        x.params[Latch] = { "LATCH", 0, 1, 0, kOnOff };
        x.stateBytes = (int) sizeof (State);
        x.init = init; x.process = process; x.stop = stop; x.mute = mute; x.format = format;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "%s", kModes[v[Mode] < 0 ? 0 : v[Mode] > 4 ? 4 : v[Mode]]); };
        return x;
    }();
    return d;
}
static_assert (sizeof (State) <= kStateBytes, "ARP state");
static const Registrar reg (&def());
}}
