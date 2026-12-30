// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
#pragma once
#include <cmath>
// [lowlat] the engine's render block (frames): 64, or the ALSA period below 64 (UTILITY AUDIO BUFFER 32 / 48). Set by
// Engine::render at the top of each block (audio thread); read by control-rate code whose per-block constants were tuned
// for 64-frame blocks (they keep the exact 64 value at 64, so 64 stays bit-identical).
namespace blk
{
inline int& len() { static int v = 64; return v; }
// the output buffer (period x periods, frames; Main sets it from the audio settings): MIDI out and Ableton Link time
// their events to when the audio is heard (128 = 64 x 2, the values they had before)
inline int& outFrames() { static int v = 128; return v; }
// [testerfix] the ALSA period and periods as granted (Main, at audio open): LIVE SAMPLING's input latency (Sampler.h)
inline int& outPeriod() { static int v = 64; return v; }
inline int& outPeriods() { static int v = 2; return v; }
// 0.75^(n/64) for n = 0..64, built once (read-only after: safe on the helper cores): the 0.25-per-64-frames smoothers
// below 64 without a pow per piece per track
inline float pow75 (int n)
{
    struct T { float v[65]; T() { for (int i = 0; i <= 64; ++i) v[i] = std::pow (0.75f, (float) i / 64.0f); } };
    static const T t;
    return t.v[n < 0 ? 0 : n > 64 ? 64 : n];
}
// the 0.25-per-64-frames coefficient (x += (t - x) * c once a block) for the current block: exactly 0.25 at 64
inline float coef25() { const int n = len(); return n == 64 ? 0.25f : 1.0f - pow75 (n); }
}
