// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [freeze] FREEZE TO PATTERN for MIDI FX (docs/MIDI_FX.md "FREEZE TO PATTERN"). JUCE-free (Mac tests compile it bare).
//  1. render(): what the track's MIDI FX chain sends for a pattern, offline on the UI thread: a heap mfx::Host + a
//     seq::Clock driven exactly as Engine::mfxBegin / mfxRunBlock drive them (64-sample blocks, the same Ctx positions,
//     the same note / velocity / length building, retriggers, the SHIFT-earlier look-ahead, seeds per track x slot reset
//     at PLAY). It plays the pattern on loop and takes a STEADY-STATE window: echo / arp tails of the previous pass are
//     in it, as on loop playback. Its length = the shortest whole number of passes after which the output repeats
//     (window [W, W + P) == [W + P, W + 2P)), up to 16 bars; output that never repeats (random effects) = 16 bars, one
//     possible take.
//  2. fit(): the notes onto the steps a pattern can hold (stock StepData: per step ONE velocity, ONE length (quarter
//     steps), ONE micro offset (1/192 beat, +/-47) for a chord of up to 4 notes). Notes at the same time with the same
//     velocity / length (tolerance) share a step as a chord; every cluster takes the free step nearest to it within the
//     offset range (playback re-adds the global SWING, so the offset is measured from the swung grid). The caller tries
//     the 1/16 grid, then the 1/32 grid (track RATE 1/32, twice the steps) when 1/16 had to move / merge notes. What
//     still does not fit is merged into a neighbouring chord (moved) or dropped; the counts go into the report.
#pragma once
#include "Core.h"
#include "../SeqCore.h"
#include <memory>
#include <vector>
#include <algorithm>

namespace mfz
{
// a MIDI track's own note data (TrackData MidiNoteData; midi::TrackOut) - the notes a step without NOTE locks plays
struct TrackNotes { int note1 = 60, vel = 100, lengthQ = 4; int iv[3] {}; int transpose = 0; };   // [stockgaps] TRANSPOSE

// OutCore::stepNotes + trackNotes: the notes / length / velocity one step sends (false = none)
inline bool stepNotes (const TrackNotes& tk, const int32_t* lock, uint8_t* nn, int& nk, int& lenQ, int& vel)
{
    const int32_t no = seq::kNoLock;
    nk = 0;
    const bool locked = ! (lock[0] == no && lock[1] == no && lock[2] == no && lock[3] == no && lock[6] == no);
    const int n1 = (locked && lock[0] != no ? (int) lock[0] : tk.note1) + tk.transpose;   // [stockgaps]
    if (n1 >= 0 && n1 <= 127) nn[nk++] = (uint8_t) n1;
    for (int j = 1; j < 4 && nk > 0; ++j)
        if (const int iv = locked && lock[j] != no ? (int) lock[j] : tk.iv[j - 1]; iv != 0 && n1 + iv >= 0 && n1 + iv <= 127) nn[nk++] = (uint8_t) (n1 + iv);
    lenQ = locked && lock[6] != no ? (lock[6] < 1 ? 1 : lock[6] > 4096 ? 4096 : (int) lock[6]) : tk.lengthQ;
    vel = lock[4] == no ? tk.vel : (lock[4] < 1 ? 1 : lock[4] > 127 ? 127 : (int) lock[4]);
    return nk > 0;
}

struct Note { double beat; int key, vel; double lenBeats; };       // beat: from the window start

struct RenderIn
{
    const seq::PatternSnap* snap = nullptr;   // the source pattern (other tracks are ignored)
    int track = 0;
    double bpm = 120.0;
    int swing = 0;                            // the project SWING (stock curve)
    int keyRoot = -1; bool keyMinor = false;  // MASTER KEY
    const mfx::Def* def[mfx::kSlots] {};      // the slots as the engine plays them (BYPASS = nullptr)
    int32_t p[mfx::kSlots][mfx::kParams] {};
    TrackNotes notes;
    int maxSteps = seq::kMaxSteps;            // longest result (16ths)
    int warmSteps = 256;                      // passes before the window (tails of 16 x 1/2 echoes: 128 steps)
};
struct RenderOut
{
    std::vector<Note> notes;                  // sorted by time
    int lengthSteps = 16;                     // the window (16ths) = passes x the pattern Length
    int passes = 1;
    bool repeats = true;                      // false: no period up to maxSteps (random effects): one possible take
    int drops = 0;                            // events the chain dropped (queue / fan-out caps)
    int blocks = 0;
};

namespace detail
{
struct Raw { int64_t t; int key, vel; int64_t len; };
inline size_t lowerAt (const std::vector<Raw>& r, int64_t t)
{
    return (size_t) (std::lower_bound (r.begin(), r.end(), t, [] (const Raw& x, int64_t v) { return x.t < v; }) - r.begin());
}
// every note in [t0, t1) has its twin (key, velocity, length within 2 samples) `shift` samples away (time within 2)
inline bool twins (const std::vector<Raw>& r, int64_t t0, int64_t t1, int64_t shift)
{
    for (size_t i = lowerAt (r, t0); i < r.size() && r[i].t < t1; ++i)
    {
        const Raw& x = r[i];
        bool hit = false;
        for (size_t j = lowerAt (r, x.t + shift - 2); j < r.size() && r[j].t <= x.t + shift + 2 && ! hit; ++j)
            hit = r[j].key == x.key && r[j].vel == x.vel && std::llabs (r[j].len - x.len) <= 2;
        if (! hit) return false;
    }
    return true;
}
}

// Engine::mfxBegin / mfxClockShift / clock.advance / mfxRunBlock / Host::run / endBlock for one track, offline.
inline RenderOut render (const RenderIn& in)
{
    RenderOut out;
    if (in.snap == nullptr) return out;
    const int t = in.track & 15;
    const int L = std::max (1, in.snap->length);
    const int kMax = std::max (1, in.maxSteps / L);
    const double bpm = in.bpm < 20.0 ? 20.0 : in.bpm;
    const double spb = 44100.0 * 60.0 / bpm, sps = spb / 4.0;
    auto snap = std::make_unique<seq::PatternSnap> (*in.snap);   // only this track plays
    for (int o = 0; o < seq::kTracks; ++o) if (o != t) snap->track[o].mute = true;
    snap->track[t].mute = false;
    auto host = std::make_unique<mfx::Host>();
    for (int s = 0; s < mfx::kSlots; ++s) host->setSlot (0, t, s, in.def[s], in.p[s]);
    host->setKey (in.keyRoot, in.keyMinor);
    seq::Clock clock;
    clock.reset();
    seq::Event ev[seq::Clock::kMaxEvents];
    const seq::PatternSnap* cur = snap.get();
    const seq::PatternSnap* next = nullptr;
    const uint32_t mask = 1u << t;
    // warm-up: whole passes, a multiple of every candidate period is taken per K below
    const int warm = ((std::max (L, in.warmSteps) + L - 1) / L) * L;
    const int64_t total = (int64_t) std::ceil ((warm + 3.0 * kMax * L) * sps) + 64;
    std::vector<detail::Raw> raw;
    raw.reserve (4096);
    uint32_t run = 0, shifted = 0;
    bool fired = false;
    int64_t at = 0;
    while (at < total)
    {
        const int n = 64;
        const double mono = clock.positionSteps() + (double) clock.loopCount() * L;
        run = host->beginBlock (n, sps, mono, true, mask, 0, clock.positionSteps());
        if (run != 0 || shifted != 0)
        {   // mfxClockShift
            shifted = 0;
            const double b = (run & mask) ? host->seqShiftSteps (t) / 4.0 : 0.0;
            clock.trackShift[t] = b;
            if (b != 0.0) shifted |= mask;
        }
        bool adopted = false;
        const int ne = clock.advance (n, spb, in.swing, cur, next, adopted, ev);
        for (int i = 0; i < ne; ++i)
        {
            const auto& e = ev[i];
            if ((e.track & 15) != t || seq::stepNoteless (e.params->flags)) continue;   // [testerfix] HALF too (no chain: the inputs pass as they are = dry)
            const bool fire = e.retrig ? fired : true;               // MIDI tracks: no percentage / condition
            if (! e.retrig) fired = fire;
            if (! fire) continue;
            uint8_t nn[4]; int nk = 0, nlen = 0, vel = 100;
            if (! stepNotes (in.notes, e.params->lock, nn, nk, nlen, vel)) continue;
            const int len = (int) std::max (1.0, std::max (1, nlen) * 0.25 * sps);
            for (int j = 0; j < nk; ++j)
            {
                mfx::Ev x;
                x.off = std::min (std::max (0, e.sampleOffset), n - 1);
                x.kind = mfx::On; x.key = x.key0 = nn[j]; x.vel = (uint8_t) vel; x.len = len; x.id = 0x10000000u + (uint32_t) raw.size() * 4u + (uint32_t) j;
                x.track = (uint8_t) t; x.src = mfx::FromSeq;
                host->input (x);
            }
        }
        host->run (run);
        for (int i = 0; i < host->mergedCount(); ++i)
        {
            const auto& m = host->merged_()[i];
            if (m.kind == mfx::On && (m.track & 15) == t) raw.push_back ({ at + m.off, m.key, m.vel, m.len > 0 ? (int64_t) m.len : (int64_t) sps });
        }
        host->endBlock();
        at += n;
        ++out.blocks;
    }
    out.drops = host->dropCount.load();
    std::stable_sort (raw.begin(), raw.end(), [] (const detail::Raw& a, const detail::Raw& b) { return a.t < b.t || (a.t == b.t && a.key < b.key); });
    // the shortest period (whole passes) after the warm-up
    int K = kMax; bool rep = false;
    int64_t w0 = 0;
    for (int k = 1; k <= kMax; ++k)
    {
        const int P = k * L;
        const int W = ((warm + P - 1) / P) * P;
        const int64_t a = (int64_t) std::llround (W * sps), b = (int64_t) std::llround ((W + P) * sps), c = (int64_t) std::llround ((W + 2.0 * P) * sps);
        if (c > at) break;
        // the window and the next one hold the same notes, P apart (order-free, 2 samples of block rounding)
        if (detail::twins (raw, a, b, b - a) && detail::twins (raw, b, c, a - b))
        { K = k; rep = true; w0 = a; break; }
    }
    if (! rep) { const int P = K * L; const int W = ((warm + P - 1) / P) * P; w0 = (int64_t) std::llround (W * sps); }
    out.passes = K; out.lengthSteps = K * L; out.repeats = rep;
    const int64_t span = (int64_t) std::llround (K * L * sps);
    // cut the window where no note is near (a note on the boundary may round to either side, pass to pass)
    int64_t cut = w0;
    for (int64_t d = 0; d > -(int64_t) (sps / 2); d -= 4)
    {
        const size_t i = detail::lowerAt (raw, w0 + d - 6);
        if (i >= raw.size() || raw[i].t > w0 + d + 6) { cut = w0 + d; break; }
    }
    for (size_t i = detail::lowerAt (raw, cut); i < raw.size() && raw[i].t < cut + span; ++i)
        out.notes.push_back ({ (raw[i].t - w0) / spb, raw[i].key, raw[i].vel, raw[i].len / spb });
    return out;
}

// ---- fit ------------------------------------------------------------------------------------------------------
struct Step { bool on = false; uint8_t keys[4] {}; int nk = 0, vel = 100, lenQ = 4, off = 0; double beat = 0.0; };
struct Fit
{
    bool r32 = false;                         // 1/32 grid (track RATE 1/32)
    int steps = 16;                           // track steps used (1/16: = lengthSteps, 1/32: twice)
    std::vector<Step> step;
    int notes = 0, moved = 0, merged = 0, dropped = 0;
    int lengthened = 0;                       // notes shorter than LENGTH 1 (a quarter step = 1/64 note): played that long
    int trouble() const { return moved + merged + dropped; }
};
constexpr int kVelTol = 2;                    // a chord's notes may differ this much in velocity (the first one's is kept)
constexpr int kLenTol = 1;                    // and this many quarter steps in length (the longest is kept)

// the swing playback adds to grid step j of the frozen track (SeqCore Clock::collect / trackSwingBeats)
inline double swingOf (int j, bool r32, int swing)
{
    if (swing <= 0) return 0.0;
    if (! r32) return seq::swingBeats (j * 0.25, swing);
    return (j & 1) ? 0.125 / 3.0 * swing / 100.0 : 0.0;
}

inline Fit fit (const std::vector<Note>& notes, int lengthSteps, bool r32, int swing)
{
    Fit f;
    f.r32 = r32;
    const double g = r32 ? 0.125 : 0.25, u = seq::kOffsetBeats, per = lengthSteps / 4.0;
    const int N = r32 ? lengthSteps * 2 : lengthSteps;
    f.steps = N;
    f.step.assign ((size_t) N, Step());
    f.notes = (int) notes.size();
    struct Cl { double beat; uint8_t keys[4]; int nk, vel, lenQ; };
    std::vector<Cl> cl;
    auto lenQOf = [] (double lb) { const long q = std::lround (lb * 16.0); return (int) (q < 1 ? 1 : q > 4096 ? 4096 : q); };
    for (const auto& n : notes)
    {
        const int lq = lenQOf (n.lenBeats);
        if (n.lenBeats * 16.0 < 0.5) ++f.lengthened;
        bool joined = false;
        // only the latest clusters can be at the same time (sorted input)
        for (int c = (int) cl.size() - 1; c >= 0 && n.beat - cl[(size_t) c].beat <= 0.5 * u + 1e-9; --c)
        {
            auto& x = cl[(size_t) c];
            if (x.nk >= 4 || std::abs (x.vel - n.vel) > kVelTol || std::abs (x.lenQ - lq) > kLenTol) continue;
            bool dup = false; for (int i = 0; i < x.nk; ++i) dup |= x.keys[i] == n.key;
            if (dup) continue;
            x.keys[x.nk++] = (uint8_t) n.key; x.lenQ = std::max (x.lenQ, lq);
            joined = true; break;
        }
        if (! joined) { Cl x {}; x.beat = n.beat; x.keys[0] = (uint8_t) n.key; x.nk = 1; x.vel = n.vel; x.lenQ = lq; cl.push_back (x); }
    }
    for (const auto& c : cl)
    {
        // candidates: the steps around it whose swung grid point is within the offset range (wrapping the pattern)
        const int j0 = (int) std::floor (c.beat / g);
        int best = -1, bestOff = 0; double bestCost = 1e30;
        int near = -1, nearOff = 0; double nearCost = 1e30;
        for (int d = -2; d <= 2; ++d)
        {
            const int jj = j0 + d;
            const int j = ((jj % N) + N) % N;
            const double grid = jj * g + swingOf (j, r32, swing);
            const long o = std::lround ((c.beat - grid) / u);
            if (o < -seq::kOffsetMax || o > seq::kOffsetMax) continue;
            // a step 1 with a negative offset is dropped on the first pass after PLAY: the last step with a positive one is better
            const double cost = std::abs ((double) o) + (j == 0 && o < 0 ? 200.0 : 0.0) + (jj < 0 || jj >= N ? 0.5 : 0.0);
            if (! f.step[(size_t) j].on) { if (cost < bestCost) { bestCost = cost; best = j; bestOff = (int) o; } }
            else if (cost < nearCost) { nearCost = cost; near = j; nearOff = (int) o; }
        }
        if (best >= 0)
        {
            auto& s = f.step[(size_t) best];
            s.on = true; s.nk = c.nk; std::copy (c.keys, c.keys + 4, s.keys); s.vel = c.vel; s.lenQ = c.lenQ; s.off = bestOff; s.beat = c.beat;
            continue;
        }
        // too dense: into the nearest chord (its time / velocity / length) when there is room, else dropped
        if (near >= 0)
        {
            auto& s = f.step[(size_t) near];
            int took = 0;
            for (int i = 0; i < c.nk; ++i)
            {
                bool dup = false; for (int q = 0; q < s.nk; ++q) dup |= s.keys[q] == c.keys[i];
                if (dup) { ++f.merged; ++took; continue; }        // the same key at (almost) the same time: one note
                if (s.nk < 4) { s.keys[s.nk++] = c.keys[i]; ++f.moved; ++took; }
            }
            f.dropped += c.nk - took;
            (void) nearOff;
            continue;
        }
        f.dropped += c.nk;
    }
    (void) per;
    return f;
}

// the beat a fitted step plays at (frozen pattern, steady state), for tests
inline double stepBeat (const Fit& f, int j, int swing)
{
    const double g = f.r32 ? 0.125 : 0.25;
    return j * g + swingOf (j, f.r32, swing) + f.step[(size_t) j].off * seq::kOffsetBeats;
}
}
