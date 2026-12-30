// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [phonesknob] The output-volume pot (src/potfilt.h gives its calibrated level 0..1023) applied as stock 1.60 does.
// Plain C++ (no JUCE): tools/mixbus_test.cpp checks it.
//
//    Index 1..4 get the level itself; index 0 and 5 get 0 when the level is 0, else their value read at construction
//  - Pairs: 0 = MAIN, 4 = PHONES (both measured on stock in the emulator: MAIN unchanged except silent at 0, PHONES
//    follows the law below), 1..3 = OUT 3-4 / 5-6 / 7-8 by the unit's pair order (UNVERIFIED: the emulator records only
//    MAIN, PHONES and the loop send), 6 = an internal pair (not a DAC; unknown, not modelled), 5 = untouched (we take it
//    to be the analog filter send: ours leaves the send alone).
//    a three-slope audio taper, linear in amplitude between rounded knees. Ours = our own 11-knot fit of it (worst
//    0.14 dB at any level 1..1023); emulator: 1023 x1, 768 -6.7 dB, 512 -14.2 dB, 256 -24.5 dB, 20 -40.7 dB.
//    100 samples from the current gain (retargeted per block whenever the target changed); no other smoothing after
//    the input filter.
//  - The HEADPHONES level (ProjectData headphoneVolume) is a separate stage before it: the two multiply.
//    in its ctor -> stock starts with MAIN + PHONES muted until the first RX frame, then climbs over 5 frames (zero
//    history). Ours: x1 until the first frame, history seeded with it (src/potfilt.h).
//  - [potfeel] deliberate difference at the bottom stop: stock's jitter hold can leave the level at 1..2 there (MAIN not
//    gated, PHONES -44 dB; seen on our unit); ours snaps to 0 at raw <= 8 with hysteresis (src/potfilt.h).
//  - To drop OUT 3-8 from it (if the unit shows stock leaves them alone): Engine::outs, the `outVol.outs` ramp.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>

namespace mix
{
// level 0..1023 -> linear gain. [r3fix] stock's u16 table regenerated from its pattern (checked entry for entry against
// the 1.60 table, tools/mixbus_test.cpp): straight lines between 16 knots, each entry rounded to the nearest integer,
// except entries 11, 27, 43 ... (index % 16 == 11), which sit 11/15 of a step further along the line. Was an 11-knot fit
// (worst 0.14 dB; hardware A/B round 3 heard PHONES +0.013 dB at the unit's pot position).
inline int outVolTable (int v)
{
    struct K { int16_t v; int16_t t; };
    static const K k[] = { { 1, 206 }, { 208, 1422 }, { 224, 1547 }, { 240, 1727 }, { 256, 1977 }, { 576, 7477 },
                           { 624, 8317 }, { 656, 8917 }, { 672, 9277 }, { 688, 9877 }, { 704, 10677 }, { 720, 11627 },
                           { 736, 12727 }, { 912, 25377 }, { 992, 31377 }, { 1008, 32767 } };
    if (v <= 0) return 0;
    if (v >= 1008) return 32767;
    if (v == 1) return 206;
    const double x = (v % 16 == 11) ? v + 11.0 / 15.0 : (double) v;
    int i = 1;
    while (k[i].v < x) ++i;
    const K a = k[i - 1], b = k[i];
    return (int) std::floor ((double) a.t + (double) (b.t - a.t) * (x - a.v) / (double) (b.v - a.v) + 0.5);
}
inline float outVolGain (int v) { return (float) outVolTable (v) / 32767.0f; }

// [r3fix] stock's PHONES runs one 64-frame period behind MAIN (hardware A/B rounds 1 and 3): a fixed 64-sample delay
struct PhonesDelay
{
    static constexpr int kLen = 64;
    float bl[kLen] {}, br[kLen] {};
    int pos = 0;
    void apply (float* l, float* r, int n)
    {
        if (pos == 0 && n == kLen)                       // [optaudio] the usual block: a swap
        {
            float t[kLen];
            std::memcpy (t, bl, sizeof t); std::memcpy (bl, l, sizeof t); std::memcpy (l, t, sizeof t);
            std::memcpy (t, br, sizeof t); std::memcpy (br, r, sizeof t); std::memcpy (r, t, sizeof t);
            return;
        }
        for (int i = 0; i < n; ++i)
        {
            const float a = bl[pos], b = br[pos];
            bl[pos] = l[i]; br[pos] = r[i];
            l[i] = a; r[i] = b;
            if (++pos == kLen) pos = 0;
        }
    }
};

// stock's per-output smoother: a target change starts a 100-sample linear ramp from where the gain is
struct OutRamp
{
    float cur = 1.0f, tgt = 1.0f, step = 0.0f;
    int left = 0;
    void set (float t)
    {
        if (t == tgt) return;
        tgt = t; step = (t - cur) / 100.0f; left = 100;
    }
    float next()
    {
        const float g = cur;
        if (left > 0 && --left == 0) cur = tgt; else if (left > 0) cur += step;
        return g;
    }
    bool unity() const { return left == 0 && cur == 1.0f; }
    // in place on a stereo pair (n samples)
    void apply (float* l, float* r, int n)
    {
        if (unity()) return;
        for (int i = 0; i < n; ++i) { const float g = next(); l[i] *= g; r[i] *= g; }
    }
};

// the level the RX thread pushes (-1 = no panel frame yet: x1, no mute) -> the three output groups, audio thread
struct OutVol
{
    std::atomic<int> level { -1 };
    OutRamp main, phones, outs;          // MAIN gate, PHONES, OUT 3-8 (one ramp: one target)
    void setLevel (int v) { level.store (v < -1 ? -1 : v > 1023 ? 1023 : v, std::memory_order_relaxed); }
    // once per block before the apply calls
    void beginBlock()
    {
        const int v = level.load (std::memory_order_relaxed);
        const float g = v < 0 ? 1.0f : outVolGain (v);
        main.set (v == 0 ? 0.0f : 1.0f);
        phones.set (g);
        outs.set (g);
    }
};
} // namespace mix
