// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pitchpath] Stock 1.60's varispeed sample read (TIME STRETCH OFF and RESMPL; docs/SAMPLE_PATH.md section 2), written
//   1. 2x upsampling with an 11-coefficient (22-tap + 0.5 centre) halfband FIR: the half-sample point between x[j] and
//      x[j+1] is H(j) = sum_i c[i] (x[j-i] + x[j+1+i]); the whole-sample points are E(j) = 0.5 x[j]. Both are at 0.5
//      scale; the level below carries the x2.
//   2. 4-point 3rd-order Lagrange on that 2x grid: frac < 0.5 -> t = 2 frac over H(k-1) E(k) H(k) E(k+1); otherwise
//      t = 2 frac - 1 over E(k) H(k) E(k+1) H(k+1). At frac 0 the result is E(k) exactly.
//   3. x level (stored doubled), then two cascaded one-pole low-passes (r < 1) and a high-pass (r < 0.5), where
//      r = |speed|. Coefficients and level are recomputed only when r moves by more than 2^-23 (stock's test).
// Plain C++, no allocation: the voice keeps one PitchState (Voice.h); TrackVoices carries the level history per track
// (stock: one engine per track, so the level of a new note depends on the track's previous speed).
#pragma once
#include <algorithm>
#include <climits>
#include <cmath>
#include "Pcm.h"

namespace vc
{
namespace pp
{
constexpr float kHb[11] = { 0.3168275058269501f, -0.1017112210392952f, 0.05652264505624771f, -0.035848066210746765f,
                            0.02360585518181324f, -0.015456005930900574f, 0.009751839563250542f, -0.005728887859731913f,
                            0.002971955109387636f, -0.0012194669106975198f, 0.00028104271041229367f };
constexpr float kEps = 1.1920928955078125e-07f;
constexpr double kSnapFine = 1.0e-4;
constexpr double kSnapRate = 0.0625;

// the half-sample point H(j) (0.5 scale) of channel x (format F), indices clamped to the file [0, last]
template <int F>
inline float halfPoint (const void* x, int j, int last)
{
    float s = 0.0f;
    if (j >= 10 && j + 11 <= last)
        for (int i = 10; i >= 0; --i) s += kHb[i] * (pcm::at<F> (x, j - i) + pcm::at<F> (x, j + 1 + i));
    else
        for (int i = 10; i >= 0; --i)
        {
            const int a = std::max (0, std::min (last, j - i)), b = std::max (0, std::min (last, j + 1 + i));
            s += kHb[i] * (pcm::at<F> (x, a) + pcm::at<F> (x, b));
        }
    return s;
}
// [optaudio] halfPoint for n consecutive points: x[0] = the (clamped) file sample 10 before the first point's j
inline void halfPoints (const float* x, int n, float* h)
{
    int k = 0;
#if SP16_SIMD
    for (; k + 4 <= n; k += 4)
    {   // four points side by side, each summed outermost pair first as halfPoint does
        float32x4_t s = vdupq_n_f32 (0.0f);
        for (int i = 10; i >= 0; --i) s = vaddq_f32 (s, vmulq_n_f32 (vaddq_f32 (vld1q_f32 (x + k + 10 - i), vld1q_f32 (x + k + 11 + i)), kHb[i]));
        vst1q_f32 (h + k, s);
    }
#endif
    for (; k < n; ++k) { float s = 0.0f; for (int i = 10; i >= 0; --i) s += kHb[i] * (x[k + 10 - i] + x[k + 11 + i]); h[k] = s; }
}
// the textbook 4-point Lagrange through p0..p3 at t (p1 at t = 0, p2 at t = 1)
inline float lagrange (float p0, float p1, float p2, float p3, float t)
{
    const float tm1 = t - 1.0f, tm2 = t - 2.0f, tp1 = t + 1.0f;
    return -t * tm1 * tm2 * (1.0f / 6.0f) * p0 + tp1 * tm1 * tm2 * 0.5f * p1
           - tp1 * t * tm2 * 0.5f * p2 + tp1 * t * tm1 * (1.0f / 6.0f) * p3;
}
// one interpolated value at k + f (0 <= f < 1) at UNITY level (the voice's cached path does the same sums; tests)
template <int F>
inline float read (const void* x, int k, float f, int last)
{
    const int k1 = std::min (k + 1, last);
    if (f == 0.0f) return pcm::at<F> (x, k);
    if (f < 0.5f) return 2.0f * lagrange (halfPoint<F> (x, k - 1, last), 0.5f * pcm::at<F> (x, k), halfPoint<F> (x, k, last), 0.5f * pcm::at<F> (x, k1), f + f);
    return 2.0f * lagrange (0.5f * pcm::at<F> (x, k), halfPoint<F> (x, k, last), 0.5f * pcm::at<F> (x, k1), halfPoint<F> (x, k1, last), (f - 0.5f) * 2.0f);
}
inline float targetLevel (float r)
{
    if (r >= 1.0f) return 1.0f;
    if (r < 0.2834848463535309f) return r * r * 18.165151596069336f * (1.0f - (r + r));
    return r * (r * r + (1.0f - r) * 3.0f);
}
struct OnePole
{
    float a = 1.0f, b0 = 1.0f, b1 = 1.0f;
    void lowPass (float r) { if (r < 0.0f || r >= 1.0f) { a = b0 = b1 = 1.0f; } else { a = (r + r) - 1.0f; b0 = b1 = (a + 1.0f) * 0.5f; } }
    void highPass (float r)
    {
        if (r < 0.0f || r >= 0.5f) { a = -1.0f; b0 = 1.0f; b1 = -1.0f; return; }
        a = -0.9926000237464905f - r * 0.014800000004470348f; b0 = (1.0f - a) * 0.5f; b1 = -b0;
    }
    float run (float x, float& s) const
    {
        const float w = x - a * s;
        const float y = b0 * w + b1 * s;
        s = std::max (-2.0f, std::min (2.0f, w));
        return y;
    }
    float steady (float x) const { return std::max (-2.0f, std::min (2.0f, x / (1.0f + a))); }   // a settled DC input x
};

// the per-track level history (stock engine +0x4c last r, +0x80 the stored level, doubled; ctor: 1.0 and 2.0)
struct History { float lastR = 1.0f, level2 = 2.0f; };

// one voice's pitch-path state
struct State
{
    History h;
    OnePole lp, hp;
    float s[3][2] {};                 // LP1, LP2, HP states, L / R
    bool lpOn = false, hpOn = false, fresh = true;
    // halfband cache (4 slots by j & 3) of the source being read
    const void* src = nullptr;
    int tag[4] { INT_MIN, INT_MIN, INT_MIN, INT_MIN };
    float hl[4] {}, hr[4] {};

    void start (const History& from)
    {
        h = from; fresh = true; lpOn = hpOn = false;
        for (auto& c : s) c[0] = c[1] = 0.0f;
        lp.lowPass (h.lastR); hp.highPass (h.lastR);
        src = nullptr;
    }
    // once per block: r = |speed| (musical, without the file-rate ratio); stock recomputes only when r moved
    void setSpeed (float r)
    {
        if (std::fabs (h.lastR - r) > kEps)
        {
            const float g = targetLevel (r);
            float v = g + (g - h.level2 * 0.5f) * 0.0625f;            // stock: g + (g - previous) / 16, clamped 0..1
            v = v > 1.0f ? 1.0f : v < 0.0f ? 0.0f : v;
            h.level2 = v + v;
            lp.lowPass (r);
            if (r < 0.5f) hp.highPass (r);
            h.lastR = r;
        }
        lpNext = h.lastR < 1.0f; hpNext = h.lastR < 0.5f;
    }
    bool lpNext = false, hpNext = false;
    // the filters on one interpolated, levelled sample pair (called only while lpNext)
    void filter (float& l, float& r)
    {
        if (! lpOn)                       // [pitchpath] entering: settle on this sample (a new note: silence before)
        {
            if (fresh) { s[0][0] = s[0][1] = s[1][0] = s[1][1] = 0.0f; }
            else { s[0][0] = s[1][0] = lp.steady (l); s[0][1] = s[1][1] = lp.steady (r); }
            lpOn = true;
        }
        l = lp.run (lp.run (l, s[0][0]), s[1][0]);
        r = lp.run (lp.run (r, s[0][1]), s[1][1]);
        if (hpNext)
        {
            if (! hpOn) { s[2][0] = s[2][1] = 0.0f; hpOn = true; }
            l = hp.run (l, s[2][0]); r = hp.run (r, s[2][1]);
        }
        else hpOn = false;
    }
    // [optaudio] filter() over a block of pairs
    void filterBlock (float* l, float* r, int n)
    {
        int i = 0;
#if SP16_SIMD
        if (n > 0) { filter (l[0], r[0]); i = 1; }          // (the switch-on settles on the first)
        float32x2_t s0 = vld1_f32 (s[0]), s1 = vld1_f32 (s[1]), s2 = vld1_f32 (s[2]);
        const float32x2_t top = vdup_n_f32 (2.0f), bot = vdup_n_f32 (-2.0f);
        const auto run = [&] (const OnePole& p, float32x2_t x, float32x2_t& z)
        {
            const float32x2_t w = vsub_f32 (x, vmul_n_f32 (z, p.a)), y = vadd_f32 (vmul_n_f32 (w, p.b0), vmul_n_f32 (z, p.b1));
            z = vmax_f32 (bot, vmin_f32 (top, w));
            return y;
        };
        const bool h2 = hpNext;
        simd::pairs (l + i, r + i, n - i, [&] (float32x2_t x) { x = run (lp, run (lp, x, s0), s1); return h2 ? run (hp, x, s2) : x; });
        if (n > 1) { vst1_f32 (s[0], s0); vst1_f32 (s[1], s1); vst1_f32 (s[2], s2); }
        return;
#endif
        for (; i < n; ++i) filter (l[i], r[i]);
    }
    void endBlock() { if (! lpNext) lpOn = false; if (! hpNext) hpOn = false; fresh = false; }
};
} // namespace pp
} // namespace vc
