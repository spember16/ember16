// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [quantfx3] LIVE QUANTIZE: where a live hit (pad, MIDI IN note) sounds and is recorded while the transport plays, as
// stock 1.60 does it. No JUCE: Mac-tested (tools/livequant_test.cpp).
//
// Stock (emulator sp16-1.60-ff1cc60c4b6e, 2026-12-01, 60 / 114 BPM, phase sweeps; scratchpad quantfx3/):
//   * the grid is the BPM/QUANTIZE setting (HOME top bar): OFF = the hit sounds at once (and REC writes the exact
//     position: nearest step + OFFSET); 1/32, 1/16T, 1/16, 1/8T, 1/8 = that grid. Transport stopped: at once.
//   * REC on or off: the same timing.
//   * a hit in the first QUARTER of a grid interval after a grid point sounds at once (a late hit on that point);
//     later hits wait for the NEXT grid point (not the nearest: 0.28 of a 1/16 late -> the next 16th). Boundaries
//     measured: 1/16 at 60 BPM ~0.06 beat, 1/8 ~0.12 beat, 1/16 at 114 BPM in between 0.03 and 0.08 (= 1/4 of the grid
//     at the engine's position, beat-relative, not a fixed time).
//   * the recorded step is the point the hit belongs to: a late hit = the point just passed (no OFFSET), a waiting
//     hit = the point it waits for (r16: heard 1.75 and played back 1.75, not 1.5).
//   * SWING: the decision is made on the straight grid; a waiting hit sounds on the SWUNG time of its point (60 %:
//     odd 16ths 0.05 beat late, as the steps); a late hit sounds at once.
//   * a Gate track: a tap let go before its grid point still sounds there, released at once (10-15 ms); held across
//     the point it lasts until the release.
//   * STOP while a hit waits: the hit is dropped (no sound).
//     emulator run was inconclusive).
//   * measured in PLAY pad mode only; SLICE / SCALE / TRACK and REC at triplet grids: UNVERIFIED (same trigger path).
//   same triggerSound, so MIDI IN notes are quantized (and recorded) the same way (UNVERIFIED on the unit: no MIDI in
//   the emulator).
#pragma once
#include <cmath>
#include "SeqCore.h"

namespace lq
{
// QUANTIZE choice (Sequencer::kQuant order) -> hits per beat (0 = OFF)
inline int perBeatOf (int quant) { static const int k[6] = { 0, 8, 6, 4, 3, 2 }; return quant >= 0 && quant < 6 ? k[quant] : 0; }

struct Decision
{
    bool wait = false;        // true = sound later, at `at`; false = sound now
    double point = -1.0;      // the grid point the hit belongs to (16ths, pattern position; may equal the length = the
                              // next pass's step 0); -1 = no grid (QUANTIZE OFF / stopped): REC places it exactly
    double at = -1.0;         // wait: when it sounds (16ths, the point + swing); else -1
};

// pos = the engine's play position (16ths, pattern-relative); perBeat = 0 OFF; swing = project SWING %;
// patLen = the pattern length in steps (swing restarts every pass, as the steps' swing does)
inline Decision decide (double pos, int perBeat, int swing = 0, int patLen = 0)
{
    Decision d;
    if (perBeat <= 0) return d;
    const double g = 4.0 / perBeat;                                   // grid in 16ths
    const double k = std::floor (pos / g + 1e-9);
    const double ph = pos - k * g;
    if (ph < g * 0.25) { d.point = k * g; return d; }                // late hit: at once, on the point just passed
    d.wait = true;
    d.point = (k + 1.0) * g;
    double rel = d.point;                                             // pattern time of the point (16ths)
    if (patLen > 0) rel = std::fmod (rel, (double) patLen);
    d.at = d.point + seq::swingBeats (rel / 4.0, swing) * 4.0;
    return d;
}

// where REC writes a hit at `pos` (the same rule): step index (0..len-1) + OFFSET units. QUANTIZE OFF = nearest step +
// OFFSET (stock: REC at OFF plays back where it was heard, emulator roff). `point` >= 0 = an already decided point.
inline void recPlace (double pos, int perBeat, int len, double point, int& step, int& off)
{
    double q = pos;
    if (point >= 0.0) q = point;
    else if (perBeat > 0) q = decide (pos, perBeat).point;
    step = (int) std::lround (q);
    off = (int) std::lround ((q - step) * 0.25 / seq::kOffsetBeats);
    if (off > seq::kOffsetMax) off = seq::kOffsetMax;
    if (off < -seq::kOffsetMax) off = -seq::kOffsetMax;
    if (len < 1) len = 1;
    step = ((step % len) + len) % len;
}

// Per-pad / per-note deferral on the UI side (MIDI / AS-1 tracks: their notes go out from the UI thread). A waiting
// entry fires once the engine's monotonic position (16ths) has passed its due point; let go before that = fired and
// released at once (stock Gate rule above). Stopped = dropped.
struct Waiting
{
    bool on = false, released = false;
    double due = 0.0;         // monotonic 16ths
    int key = 0;              // owner key (pad 0..15, MIDI note 1000 + track * 128 + note)
};
template <int N>
struct WaitList
{
    Waiting w[N];
    // returns the slot (-1 = full: the caller plays at once)
    int add (int key, double due)
    {
        for (int i = 0; i < N; ++i) if (! w[i].on) { w[i] = { true, false, due, key }; return i; }
        return -1;
    }
    int find (int key) const { for (int i = 0; i < N; ++i) if (w[i].on && w[i].key == key) return i; return -1; }
    // let go: true = it was waiting (the caller must not release now)
    bool release (int key) { const int i = find (key); if (i < 0) return false; w[i].released = true; return true; }
    template <class Fire> void poll (double mono, bool playing, Fire&& fire)    // fire (slot, released)
    {
        for (int i = 0; i < N; ++i)
        {
            if (! w[i].on) continue;
            if (! playing) { w[i].on = false; continue; }
            if (mono + 1e-9 >= w[i].due) { w[i].on = false; fire (i, w[i].released); }
        }
    }
    void clear() { for (auto& x : w) x.on = false; }
};
}
