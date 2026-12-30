// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [optaudio] The small per-block loops every part of the audio engine repeats (peaks, silence checks, gains), NEON on
// ARM, plain C++ elsewhere. Each gives exactly the bits of the scalar loop it stands for (tools/simd_test.cpp).
// Header only, no JUCE, audio thread safe.
#pragma once
#include <cmath>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define SP16_SIMD 1
#else
#define SP16_SIMD 0
#endif

namespace simd
{
// true when every sample is +-0
inline bool zero (const float* a, int n)
{
    int i = 0;
#if SP16_SIMD
    if (n > 0 && a[0] != 0.0f) return false;              // the usual sounding block: known at once
    if (n >= 8)
    {   // one test at the end (a NEON -> core register transfer costs ~20 cycles on the A9); a denormal counts as sound
        uint32x4_t x = vdupq_n_u32 (0);
        for (; i + 8 <= n; i += 8) x = vorrq_u32 (x, vorrq_u32 (vld1q_u32 (reinterpret_cast<const uint32_t*> (a + i)), vld1q_u32 (reinterpret_cast<const uint32_t*> (a + i + 4))));
        const uint32x4_t s = vshlq_n_u32 (x, 1);          // the sign bit out: any other bit left = not zero
        const uint32x2_t h = vorr_u32 (vget_low_u32 (s), vget_high_u32 (s));
        if (vget_lane_u32 (vpmax_u32 (h, h), 0) != 0) return false;
    }
#endif
    for (; i < n; ++i) if (a[i] != 0.0f) return false;
    return true;
}
inline bool zero (const float* l, const float* r, int n) { return zero (l, n) && zero (r, n); }

// NB gcc without -ffast-math turns the float compares (vcgtq_f32 ...) into scalar code with a register transfer per lane
// (seen in the unit's profile: 4 us for a 64-frame peak). |x| as an integer orders the same way, so these compare integers.

// p = max (p, |a[i]|) over the block; a NaN sample is passed over (as p = |x| > p ? |x| : p does). p >= 0
inline float peak (const float* a, int n, float p = 0.0f)
{
    int i = 0;
#if SP16_SIMD
    if (n >= 8)
    {
        const uint32x4_t abs = vdupq_n_u32 (0x7fffffffu), inf = vdupq_n_u32 (0x7f800000u);
        uint32x4_t m0 = vreinterpretq_u32_f32 (vdupq_n_f32 (p)), m1 = m0;
        for (; i + 8 <= n; i += 8)
        {
            const uint32x4_t x = vandq_u32 (vld1q_u32 (reinterpret_cast<const uint32_t*> (a + i)), abs), y = vandq_u32 (vld1q_u32 (reinterpret_cast<const uint32_t*> (a + i + 4)), abs);
            m0 = vmaxq_u32 (m0, vandq_u32 (x, vcleq_u32 (x, inf))); m1 = vmaxq_u32 (m1, vandq_u32 (y, vcleq_u32 (y, inf)));
        }
        m0 = vmaxq_u32 (m0, m1);
        const uint32x2_t h = vpmax_u32 (vget_low_u32 (m0), vget_high_u32 (m0));
        const uint32_t v = vget_lane_u32 (vpmax_u32 (h, h), 0);
        std::memcpy (&p, &v, sizeof p);
    }
#endif
    for (; i < n; ++i) { const float x = std::fabs (a[i]); if (x > p) p = x; }
    return p;
}
inline float peak (const float* l, const float* r, int n) { return peak (r, n, peak (l, n)); }

// samples that are NaN / Inf / beyond +-1e30 (the engine's guards)
inline bool wild (const float* a, int n)
{
    int i = 0;
#if SP16_SIMD
    const uint32x4_t abs = vdupq_n_u32 (0x7fffffffu);
    uint32x4_t m = vdupq_n_u32 (0);
    for (; i + 4 <= n; i += 4) m = vmaxq_u32 (m, vandq_u32 (vld1q_u32 (reinterpret_cast<const uint32_t*> (a + i)), abs));
    const uint32x2_t h = vpmax_u32 (vget_low_u32 (m), vget_high_u32 (m));
    if (vget_lane_u32 (vpmax_u32 (h, h), 0) >= 0x7149f2cau) return true;             // = 1.0e30f
#endif
    for (; i < n; ++i) if (! (a[i] > -1.0e30f && a[i] < 1.0e30f)) return true;
    return false;
}

#if SP16_SIMD
// [optdsp] a + b * c as two instructions. The A9's VMLA gives the same bits, but a VMLA waits ~19 cycles for a factor that
// was just computed (VMUL 3.5, VADD 3.5: tools/dsp_bench on the unit). Use VMLA only where nothing waits for it (long sums side by side)
inline float32x4_t mla (float32x4_t a, float32x4_t b, float32x4_t c) { return vaddq_f32 (a, vmulq_f32 (b, c)); }
inline float32x2_t mla (float32x2_t a, float32x2_t b, float32x2_t c) { return vadd_f32 (a, vmul_f32 (b, c)); }
template <int Lane> inline __attribute__ ((always_inline)) float32x4_t mlaL (float32x4_t a, float32x4_t b, float32x2_t c) { return vaddq_f32 (a, vmulq_lane_f32 (b, c, Lane)); }
template <int Lane> inline __attribute__ ((always_inline)) float32x2_t mlaL (float32x2_t a, float32x2_t b, float32x2_t c) { return vadd_f32 (a, vmul_lane_f32 (b, c, Lane)); }

// f (l, r) for every frame of a stereo pair, both channels in one register: for recursive filters, where only the two
// channels can run side by side. f: float32x2_t { l, r } in -> out. In place
template <class F> inline __attribute__ ((always_inline)) void pairs (float* l, float* r, int n, F f)
{
    int i = 0;
    for (; i + 4 <= n; i += 4)
    {
        const float32x4x2_t z = vzipq_f32 (vld1q_f32 (l + i), vld1q_f32 (r + i));
        const float32x2_t a = f (vget_low_f32 (z.val[0])), b = f (vget_high_f32 (z.val[0])), c = f (vget_low_f32 (z.val[1])), d = f (vget_high_f32 (z.val[1]));
        const float32x4x2_t o = vuzpq_f32 (vcombine_f32 (a, b), vcombine_f32 (c, d));
        vst1q_f32 (l + i, o.val[0]); vst1q_f32 (r + i, o.val[1]);
    }
    for (; i < n; ++i)
    {
        const float32x2_t o = f (vld1_lane_f32 (r + i, vld1_dup_f32 (l + i), 1));
        vst1_lane_f32 (l + i, o, 0); vst1_lane_f32 (r + i, o, 1);
    }
}
// [optdsp] a / b, correctly rounded (the A9's NEON has no division: the VFP's, lane by lane in the same registers)
inline float32x4_t div (float32x4_t a, float32x4_t b)
{
#if defined(__aarch64__)
    return vdivq_f32 (a, b);
#else
    register float32x4_t x asm ("q0") = a; register float32x4_t y asm ("q1") = b;
    asm ("vdiv.f32 s0, s0, s4\n\tvdiv.f32 s1, s1, s5\n\tvdiv.f32 s2, s2, s6\n\tvdiv.f32 s3, s3, s7" : "+w" (x) : "w" (y));
    return x;
#endif
}
// square roots, correctly rounded (as div)
inline float32x4_t root (float32x4_t a)
{
#if defined(__aarch64__)
    return vsqrtq_f32 (a);
#else
    register float32x4_t x asm ("q0") = a;
    asm ("vsqrt.f32 s0, s0\n\tvsqrt.f32 s1, s1\n\tvsqrt.f32 s2, s2\n\tvsqrt.f32 s3, s3" : "+w" (x));
    return x;
#endif
}
// rows <-> columns of four vectors
inline void turn (float32x4_t& a, float32x4_t& b, float32x4_t& c, float32x4_t& d)
{
    const float32x4x2_t p = vtrnq_f32 (a, b), q = vtrnq_f32 (c, d);
#if defined(__aarch64__)
    a = vcombine_f32 (vget_low_f32 (p.val[0]), vget_low_f32 (q.val[0])); b = vcombine_f32 (vget_low_f32 (p.val[1]), vget_low_f32 (q.val[1]));
    c = vcombine_f32 (vget_high_f32 (p.val[0]), vget_high_f32 (q.val[0])); d = vcombine_f32 (vget_high_f32 (p.val[1]), vget_high_f32 (q.val[1]));
#else
    a = p.val[0]; b = p.val[1]; c = q.val[0]; d = q.val[1];
    asm ("vswp %f0, %e2\n\tvswp %f1, %e3" : "+w" (a), "+w" (b), "+w" (c), "+w" (d));
#endif
}
// g0 + d * (i + 1), i = the first of the four
inline float32x4_t steps (int i) { static const float v[4] = { 1, 2, 3, 4 }; return vaddq_f32 (vdupq_n_f32 ((float) i), vld1q_f32 (v)); }
inline float32x2_t pair (float a, float b) { const float v[2] = { a, b }; return vld1_f32 (v); }
inline void unpair (float32x2_t v, float& a, float& b) { float t[2]; vst1_f32 (t, v); a = t[0]; b = t[1]; }
#endif

// a[i] *= g
inline void scale (float* a, float g, int n)
{
    int i = 0;
#if SP16_SIMD
    for (; i + 8 <= n; i += 8) { vst1q_f32 (a + i, vmulq_n_f32 (vld1q_f32 (a + i), g)); vst1q_f32 (a + i + 4, vmulq_n_f32 (vld1q_f32 (a + i + 4), g)); }
#endif
    for (; i < n; ++i) a[i] *= g;
}
// d[i] = a[i] * g
inline void scaleTo (float* d, const float* a, float g, int n)
{
    int i = 0;
#if SP16_SIMD
    for (; i + 8 <= n; i += 8) { vst1q_f32 (d + i, vmulq_n_f32 (vld1q_f32 (a + i), g)); vst1q_f32 (d + i + 4, vmulq_n_f32 (vld1q_f32 (a + i + 4), g)); }
#endif
    for (; i < n; ++i) d[i] = a[i] * g;
}
// d[i] += a[i] * g (product rounded, then the sum: no fused step)
inline void addScaled (float* d, const float* a, float g, int n)
{
    int i = 0;
#if SP16_SIMD
    for (; i + 8 <= n; i += 8)
    {
        vst1q_f32 (d + i, vaddq_f32 (vld1q_f32 (d + i), vmulq_n_f32 (vld1q_f32 (a + i), g)));
        vst1q_f32 (d + i + 4, vaddq_f32 (vld1q_f32 (d + i + 4), vmulq_n_f32 (vld1q_f32 (a + i + 4), g)));
    }
#endif
    for (; i < n; ++i) d[i] += a[i] * g;
}
// d[i] += a[i]
inline void add (float* d, const float* a, int n)
{
    int i = 0;
#if SP16_SIMD
    for (; i + 8 <= n; i += 8) { vst1q_f32 (d + i, vaddq_f32 (vld1q_f32 (d + i), vld1q_f32 (a + i))); vst1q_f32 (d + i + 4, vaddq_f32 (vld1q_f32 (d + i + 4), vld1q_f32 (a + i + 4))); }
#endif
    for (; i < n; ++i) d[i] += a[i];
}
}
