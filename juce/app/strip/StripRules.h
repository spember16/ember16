// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [tracktypes] The touch strip's stock rules as pure functions (see TouchStrip.h for the stock sources); tested on the
// Mac in tools/tracktypes_test.cpp.
#pragma once
#include <cmath>
namespace strip
{
constexpr int kLedFirst = 15, kLeds = 8;            // strip LEDs = mono lamps 15..22, bottom to top

// ---- stock rules (pure, tested in tools/tracktypes_test.cpp) --------------------------------------------------------
inline int round10 (int v) { const int q = v / 10 * 10, r = v % 10; return r > 4 ? q + 10 : r < -4 ? q - 10 : q; }
inline int pitchCents (int pos, int bottomCent, int topCent)
{
    constexpr int dead = 10, half = 14;
    if (pos < dead) return bottomCent / 10 * 10;
    if (pos <= 64 - half) return round10 (bottomCent * (64 - half - pos) / (64 - half - dead));
    if (pos < 63 + half) return 0;
    if (pos <= 127 - dead) return round10 (topCent * (pos - (63 + half)) / ((127 - dead) - (63 + half)));
    return topCent / 10 * 10;
}
inline int pitchBend (int pos)
{
    if (pos < 2) return -8192;
    if (pos <= 64) return round10 (-8192 * (64 - pos) / 62);
    if (pos < 126) return round10 (8191 * (pos - 63) / 62);
    return 8191;
}
inline int repeatDiv (int pos) { return pos < 16 ? 4 : pos <= 64 ? 8 : pos <= 111 ? 16 : 32; }
inline int pitchLeds (int pos)
{
    constexpr int c = 14, lo3 = (64 - c) / 3, hi0 = 64 + c, hi3 = (63 - c) / 3;
    // down grows from the centre as up does (user 2026-12-24: it lit one or two at a time, the ones by the centre went out; only the upper half
    // had been checked against stock)
    if (pos == 0) return 0x0f;                       // lamps 15..18
    if (pos <= lo3) return 0x0e;                     // 16 + 17 + 18
    if (pos <= 2 * lo3) return 0x0c;                 // 17 + 18
    if (pos < 64 - c) return 0x08;                   // 18
    if (pos <= 63 + c) return 0x18;                  // 18 + 19 (centre, also idle)
    if (pos <= hi0 + hi3) return 0x10;               // 19
    if (pos <= hi0 + 2 * hi3) return 0x30;           // 19 + 20
    if (pos <= hi0 + 3 * hi3) return 0x70;           // 19 + 20 + 21
    return 0xf0;                                     // 127: 19..22
}
inline int repeatLeds (int pos) { const int d = repeatDiv (pos); return d == 4 ? 0x03 : d == 8 ? 0x0c : d == 16 ? 0x30 : 0xc0; }
// 0 = lamp 15, 1..21 = 16, 22..42 = 17, 43..63 = 18, 64..84 = 19, 85..105 = 20, 106..126 = 21, 127 = 22
inline int squeezeLeds (int pos) { const int n = pos < 0 ? 1 : 1 + pos * 7 / 127; return (1 << n) - 1; }      // [stripsq] SQUEEZE: a bar from the bottom, how tight (at rest: one lamp)
inline int userLeds (int pos) { return pos <= 0 ? 0x01 : pos >= 127 ? 0x80 : 1 << (1 + (pos - 1) / 21); }

// [leanings] REPEAT timing of one held pad, as stock 1.60 does it (emulator, 60 BPM, 1/4 .. 1/16, 2026-12-01):
//   * transport PLAYING: the repeats fall on the transport's grid of the rate (1/4 = every beat, 1/8 = every 8th ..),
//     counted from the playhead (beats since step 0). A pad pressed while REPEAT is on does NOT sound at the press: its
//     first hit is the next grid point (Shell defers the press, TouchStrip::defersPress); at 1/32 the first hit is the
//     next 1/16 step (a 32nd before it is skipped: stock's QUANTIZE 1/16? UNVERIFIED with other QUANTIZE values). A
//     strip touch while a pad is already held: no hit at the touch either, the next grid point.
//   * transport STOPPED: free-running from the press: the press hits at once, then every period after it. A strip
//     touch while a pad is held hits at once (stock: 3 ms after the touch), then every period after the touch.
//   * SWING: 1/32 only (repeatIndex).
//   * a transport start / stop while repeating: the new rule takes over without an extra hit (UNVERIFIED on stock).
// One step per UI tick; `ahead` = the look-ahead in seconds (half a tick: hits land up to 2.5 ms early instead of late).
inline double repeatUnitBeats (int div) { return div > 0 ? 4.0 / div : 1.0; }       // 1/4 = 1 beat, 1/32 = 1/8 beat
// the grid points passed at `beats` (index of the last one). Swing (project SWING %): stock swings 1/32 only - its odd
// points late by swing / 100 x 1/3 of a 32nd (SWING 60 at 60 BPM: 25 ms, = stock's swing curve at the odd 32nds);
// 1/4 .. 1/16 stay straight (emulator, SWING 60: 1/16 repeats on the straight grid while the pattern's off-16ths swing).
inline long long repeatIndex (double beats, int div, int swing = 0)
{
    const double u = repeatUnitBeats (div), x = beats / u;
    long long i = (long long) x;
    if ((double) i > x) --i;                                                         // floor for negatives
    if (x - (double) i > 1.0 - 1e-9) ++i;                                            // exactly on a grid point
    if (div == 32 && swing > 0 && (i & 1) != 0 && x - (double) i < swing / 300.0 - 1e-9) --i;   // the odd point is late
    return i;
}
// [leanings] a press deferred while playing (stock: the hit is quantized to the next 1/16 step): where it lands and
// whether it sounds there. Stock (emulator t4 / t16): a tap let go before that step still sounds once at it when the
// step is on the rate's grid (1/16, 1/32, or a beat / 8th that falls there); off the grid it is swallowed.
inline double nextSixteenth (double beats) { return std::ceil (beats * 4.0 - 1e-9) / 4.0; }
inline bool onRepeatGrid (double beats, int div)
{
    const double x = beats / repeatUnitBeats (div);
    return std::fabs (x - std::floor (x + 0.5)) < 1e-6;
}

struct RepeatPad
{
    bool on = false, playing = false;
    int rate = 0;             // the division the state is counted in (a slide to another rate: re-based, no extra hit)
    long long idx = 0;        // playing: the grid index last seen / hit
    long long skipTo = 0;     // playing: grid points up to this one are not hit (1/32: the wait for the next 1/16 step)
    double next = 0;          // stopped: when the next hit is due (s)
    double lastHit = -1;      // playing: when the last grid hit fired (s)
    // held: the pad is down now; wasHeld: it was down the frame before (false = pressed this frame: the press was the
    // hit when stopped); returns true = re-hit the pad now
    bool step (bool held, bool wasHeld, bool isPlaying, double beats, double now, double bpm, int div, int swing = 0, double ahead = 0.0025)
    {
        if (! held || div <= 0) { on = false; return false; }
        const double period = 240.0 / (bpm < 20.0 ? 20.0 : bpm) / div;
        const long long gi = repeatIndex (beats + ahead * bpm / 60.0, div, swing);
        if (! on || isPlaying != playing)
        {
            const bool fresh = ! on;
            on = true; playing = isPlaying; rate = div; idx = gi; next = now + period; skipTo = gi;
            if (isPlaying && div > 16)                    // stock: the first repeat waits for the next 1/16 step (1/32: a
            {                                             // 32nd before it is skipped; emulator k32 / k32b / n32)
                const double b = beats + ahead * bpm / 60.0, q = std::ceil (b * 4.0 - 1e-9) / 4.0;
                skipTo = repeatIndex (q - 1e-6, div, swing);
            }
            return fresh && ! isPlaying && wasHeld;                                  // stopped: strip touched on a held pad
        }
        if (div != rate) { rate = div; idx = skipTo = gi; if (next > now + period) next = now + period; return false; }   // UNVERIFIED on stock
        if (isPlaying)
        {
            if (gi == idx) return false;
            if (gi < idx)                                 // the playhead went back to step 0 (a pattern / scene hand-over,
            {                                             // a jump): its downbeat is a grid point - unless the look-ahead
                idx = gi; skipTo = gi - 1;                // already hit it as the old pattern's end a moment ago
                const bool dup = now - lastHit < 0.02;
                if (! dup) lastHit = now;
                return ! dup;
            }
            idx = gi;
            if (gi > skipTo) { lastHit = now; return true; }
            return false;
        }
        if (now + ahead < next) return false;
        next += period;
        if (next < now) next = now + period;
        return true;
    }
};

}
