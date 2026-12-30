// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] Small DSP pieces shared by the one-file effects (fx/ours/*.h): parameter smoothing, state-variable filters (RBJ
// responses) with stereo-linked coefficients, the silent-block test. Plain C++, audio-thread safe (no allocation, no locks).
#pragma once
#include "../Simd.h"                          // [optaudio]
#include <cmath>
#include <cstddef>
#include <cstring>

namespace fx { namespace dsp {

constexpr int kSub = 16;                       // control sub-block: coefficients are recomputed at most every 16 samples
constexpr float kTiny = 1.0e-15f;              // state below this is flushed to zero (denormal guard)

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }

// true when every sample of both channels is exactly 0 (the host feeds zeros when the voice is silent)
// [optaudio] std::fmax / fmin (a NaN operand is passed over) inline: they are library calls on the unit's CPU, several a sample
inline float maxf (float a, float b) { return b > a || a != a ? b : a; }
inline float minf (float a, float b) { return b < a || a != a ? b : a; }
inline double maxf (double a, double b) { return b > a || a != a ? b : a; }
inline double minf (double a, double b) { return b < a || a != a ? b : a; }
inline bool silent (const float* L, const float* R, int n)
{
    for (int i = 0; i < n; ++i) if (L[i] != 0.0f || R[i] != 0.0f) return false;
    return true;
}

// One parameter gliding to its target per control sub-block (time constant ~ 20 ms at 44.1 kHz with kSub 16);
// lands exactly on the target (so "flat" is bit exact again once the knob stops).
struct Glide
{
    float cur = 0.0f, target = 0.0f;
    float eps = 1.0e-4f;                       // snap distance (in the parameter's own unit)
    void snap (float v) { cur = target = v; }
    bool moving() const { return cur != target; }
    bool step()                                // one sub-block; true = the value changed
    {
        if (cur == target) return false;
        cur += (target - cur) * 0.55f;         // ~ 2 sub-blocks per e-fold: 16 * 2 / 44.1 kHz ~ 0.7 ms .. full move ~ 15 ms
        if (std::fabs (target - cur) < eps) cur = target;
        return true;
    }
};

// Second-order filter in the trapezoidal state-variable form (A. Simper, Cytomic "SvfLinearTrapOptimised2"): the
// same responses as the RBJ cookbook bell / shelves / 12 dB cuts (bilinear, prewarped at f), but it stays stable and
// well-behaved while its coefficients move every sub-block (a direct-form biquad blew up to x10^4 in the
// "random knob every block" test). One coefficient set for both channels (stereo-linked).
struct Svf
{
    float a1 = 1, a2 = 0, a3 = 0, m0 = 1, m1 = 0, m2 = 0;
    float l1 = 0, l2 = 0, r1 = 0, r2 = 0;               // ic1eq / ic2eq per channel
    bool on = false;                                     // false = identity, skipped (the band is flat / the cut is OFF)

    void clear() { l1 = l2 = r1 = r2 = 0.0f; }
#if SP16_SIMD
    template <bool One> void run (float* L, float* R, int n, float32x2_t& z1, float32x2_t& z2) const                    // One: m0 = 1 (most shapes)
    {
        float32x2_t s1 = z1, s2 = z2;
        const float32x2_t A1 = vdup_n_f32 (a1), A2 = vdup_n_f32 (a2), A3 = vdup_n_f32 (a3), M0 = vdup_n_f32 (m0), M1 = vdup_n_f32 (m1), M2 = vdup_n_f32 (m2);
        simd::pairs (L, R, n, [&] (float32x2_t x)
        {
            const float32x2_t v3 = vsub_f32 (x, s2), v1 = vadd_f32 (vmul_f32 (A1, s1), vmul_f32 (A2, v3)), v2 = vadd_f32 (vadd_f32 (s2, vmul_f32 (A2, s1)), vmul_f32 (A3, v3));
            s1 = vsub_f32 (vadd_f32 (v1, v1), s1); s2 = vsub_f32 (vadd_f32 (v2, v2), s2);
            return vadd_f32 (vadd_f32 (One ? x : vmul_f32 (M0, x), vmul_f32 (M1, v1)), vmul_f32 (M2, v2));
        });
        z1 = s1; z2 = s2;
    }
#endif
    void process (float* L, float* R, int n)
    {
#if SP16_SIMD
        {   // [optaudio] both channels in one register: the same sums in the same order
            float32x2x2_t st = vtrn_f32 (vld1_f32 (&l1), vld1_f32 (&r1));                                       // { l1 l2 } { r1 r2 } -> { l1 r1 } { l2 r2 }
            static_assert (offsetof (Svf, l2) == offsetof (Svf, l1) + 4 && offsetof (Svf, r2) == offsetof (Svf, r1) + 4, "read as pairs");
            if (m0 == 1.0f) run<true> (L, R, n, st.val[0], st.val[1]); else run<false> (L, R, n, st.val[0], st.val[1]);
            // below kTiny = 0
            const uint32x4_t b = vreinterpretq_u32_f32 (vcombine_f32 (st.val[0], st.val[1]));
            const float32x4_t k = vreinterpretq_f32_u32 (vandq_u32 (b, vcgeq_u32 (vandq_u32 (b, vdupq_n_u32 (0x7fffffffu)), vreinterpretq_u32_f32 (vdupq_n_f32 (kTiny)))));
            st = vtrn_f32 (vget_low_f32 (k), vget_high_f32 (k));
            vst1_f32 (&l1, st.val[0]); vst1_f32 (&r1, st.val[1]);
            return;
        }
#endif
        float c1 = l1, c2 = l2, d1 = r1, d2 = r2;
        for (int i = 0; i < n; ++i)
        {
            const float x = L[i], v3 = x - c2, v1 = a1 * c1 + a2 * v3, v2 = c2 + a2 * c1 + a3 * v3;
            c1 = 2 * v1 - c1; c2 = 2 * v2 - c2; L[i] = m0 * x + m1 * v1 + m2 * v2;
            const float y = R[i], w3 = y - d2, w1 = a1 * d1 + a2 * w3, w2 = d2 + a2 * d1 + a3 * w3;
            d1 = 2 * w1 - d1; d2 = 2 * w2 - d2; R[i] = m0 * y + m1 * w1 + m2 * w2;
        }
        l1 = std::fabs (c1) < kTiny ? 0.0f : c1; l2 = std::fabs (c2) < kTiny ? 0.0f : c2;
        r1 = std::fabs (d1) < kTiny ? 0.0f : d1; r2 = std::fabs (d2) < kTiny ? 0.0f : d2;
    }
    bool quiet() const { return ! on || (l1 == 0.0f && l2 == 0.0f && r1 == 0.0f && r2 == 0.0f); }   // [optaudio] silence in = silence out
    float stateMax() const { return maxf (maxf (std::fabs (l1), std::fabs (l2)), maxf (std::fabs (r1), std::fabs (r2))); }

    enum Shape { Bell, LowShelf, HighShelf, HighPass, LowPass };
    void design (Shape s, double fs, double f, double q, double gainDb)
    {
        f = std::fmin (std::fmax (f, 10.0), 0.45 * fs);
        const double A = std::pow (10.0, gainDb / 40.0), t = std::tan (3.14159265358979323846 * f / fs);
        double g = t, k = 1.0 / q, M0 = 1, M1 = 0, M2 = 0;
        switch (s)
        {
            case Bell:      k = 1.0 / (q * A); M1 = k * (A * A - 1); break;
            case LowShelf:  g = t / std::sqrt (A); M1 = k * (A - 1); M2 = A * A - 1; break;
            case HighShelf: g = t * std::sqrt (A); M0 = A * A; M1 = k * (1 - A) * A; M2 = 1 - A * A; break;
            case HighPass:  M1 = -k; M2 = -1; break;
            default:        M0 = 0; M2 = 1; break;
        }
        const double A1 = 1.0 / (1.0 + g * (g + k)), A2 = g * A1, A3 = g * A2;
        a1 = (float) A1; a2 = (float) A2; a3 = (float) A3; m0 = (float) M0; m1 = (float) M1; m2 = (float) M2;
    }
};

// [optdsp] L = dry + (L - dry) * w with w += d before each sample; w ends as the sample loop leaves it
inline void mixRamp (float* L, float* R, const float* dl, const float* dr, float& w, float d, int n)
{
    int i = 0;
#if SP16_SIMD
    for (; i + 4 <= n; i += 4)
    {
        float t[4]; for (int k = 0; k < 4; ++k) { w += d; t[k] = w; }
        const float32x4_t v = vld1q_f32 (t), a = vld1q_f32 (dl + i), b = vld1q_f32 (dr + i);
        vst1q_f32 (L + i, simd::mla (a, vsubq_f32 (vld1q_f32 (L + i), a), v)); vst1q_f32 (R + i, simd::mla (b, vsubq_f32 (vld1q_f32 (R + i), b), v));
    }
#endif
    for (; i < n; ++i) { w += d; L[i] = dl[i] + (L[i] - dl[i]) * w; R[i] = dr[i] + (R[i] - dr[i]) * w; }
}

// [optdsp] L, R *= g with g += d before each sample; g ends as the sample loop leaves it
inline void rampPair (float* L, float* R, float& g, float d, int n)
{
    int i = 0;
#if SP16_SIMD
    for (; i + 4 <= n; i += 4)
    {
        float t[4]; for (int k = 0; k < 4; ++k) { g += d; t[k] = g; }
        const float32x4_t v = vld1q_f32 (t); vst1q_f32 (L + i, vmulq_f32 (vld1q_f32 (L + i), v)); vst1q_f32 (R + i, vmulq_f32 (vld1q_f32 (R + i), v));
    }
#endif
    for (; i < n; ++i) { g += d; L[i] *= g; R[i] *= g; }
}

// Linear gain ramp over a block (output level / mix): no zipper when the knob moves, exact when still.
struct GainRamp
{
    float cur = 1.0f, target = 1.0f;
    void snap (float v) { cur = target = v; }
    // y = x * g (g ramps to target over this block)
    void apply (float* L, float* R, int n)
    {
        if (cur == target)
        {
            if (cur == 1.0f) return;
            simd::scale (L, cur, n); simd::scale (R, cur, n);
            return;
        }
        const float d = (target - cur) / (float) n;
        float g = cur;
#if SP16_SIMD
        for (int i = 0; i < n;)                      // [optdsp] the gains one after the other (their sums round), the products four at a time
        {
            float t[64]; const int m = n - i < 64 ? n - i : 64;
            for (int k = 0; k < m; ++k) { g += d; t[k] = g; }
            int k = 0;
            for (; k + 4 <= m; k += 4) { const float32x4_t v = vld1q_f32 (t + k); vst1q_f32 (L + i + k, vmulq_f32 (vld1q_f32 (L + i + k), v)); vst1q_f32 (R + i + k, vmulq_f32 (vld1q_f32 (R + i + k), v)); }
            for (; k < m; ++k) { L[i + k] *= t[k]; R[i + k] *= t[k]; }
            i += m;
        }
#else
        for (int i = 0; i < n; ++i) { g += d; L[i] *= g; R[i] *= g; }
#endif
        cur = std::fabs (target - g) < 1.0e-6f ? target : g;
    }
};
}}
