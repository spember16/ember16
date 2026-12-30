// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [netopt] The network senders' sample conversion (juce/app/Vban.h): float -> 24-bit PCM, eight samples at a time with
// NEON (both unit builds have it; the Mac too, so tools/vban_test.cpp compares it with the scalar form), and the test
// for a silent run. JUCE-free. The result is the scalar to24() to the bit.
#pragma once
#include <cstdint>
#if defined (__ARM_NEON) || defined (__ARM_NEON__)
 #include <arm_neon.h>
 #define SP16_NETPACK_NEON 1
#endif

namespace netpack
{
// -1 .. 1 -> a 24-bit value, clipped, rounded half away from zero
inline int32_t to24 (float v)
{
    v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
    const float y = v * 8388607.0f;
    return (int32_t) (y + (y < 0.0f ? -0.5f : 0.5f));
}

// every sample +0 or -0 (stops at the first block of eight that is not)
inline bool silent (const float* v, int n)
{
    int k = 0;
   #if SP16_NETPACK_NEON
    for (; k + 8 <= n; k += 8)
    {
        const uint32x4_t o = vshlq_n_u32 (vorrq_u32 (vreinterpretq_u32_f32 (vld1q_f32 (v + k)), vreinterpretq_u32_f32 (vld1q_f32 (v + k + 4))), 1);
        const uint32x2_t h = vorr_u32 (vget_low_u32 (o), vget_high_u32 (o));
        if (vget_lane_u64 (vreinterpret_u64_u32 (h), 0) != 0) return false;
    }
   #endif
    for (; k < n; ++k) if (v[k] != 0.0f) return false;
    return true;
}

// any sample beyond +-thr
inline bool beyond (const float* v, int n, float thr)
{
    int k = 0;
   #if SP16_NETPACK_NEON
    const float32x4_t t = vdupq_n_f32 (thr);
    for (; k + 8 <= n; k += 8)
    {
        const uint32x4_t o = vorrq_u32 (vcagtq_f32 (vld1q_f32 (v + k), t), vcagtq_f32 (vld1q_f32 (v + k + 4), t));
        const uint32x2_t h = vorr_u32 (vget_low_u32 (o), vget_high_u32 (o));
        if (vget_lane_u64 (vreinterpret_u64_u32 (h), 0) != 0) return true;
    }
   #endif
    for (; k < n; ++k) if (v[k] > thr || v[k] < -thr) return true;
    return false;
}

// n samples -> 3 n bytes; BigEndian: network order (AES67 L24), else little endian (VBAN INT24)
template <bool BigEndian>
inline void pack24 (uint8_t* p, const float* v, int n)
{
    int k = 0;
   #if SP16_NETPACK_NEON
    const float32x4_t one = vdupq_n_f32 (1.0f), neg = vdupq_n_f32 (-1.0f), full = vdupq_n_f32 (8388607.0f);
    const uint32x4_t half = vreinterpretq_u32_f32 (vdupq_n_f32 (0.5f)), sign = vdupq_n_u32 (0x80000000u);
    auto conv = [&] (const float* s) {
        const float32x4_t y = vmulq_f32 (vmaxq_f32 (vminq_f32 (vld1q_f32 (s), one), neg), full);
        const float32x4_t h = vreinterpretq_f32_u32 (vorrq_u32 (half, vandq_u32 (vreinterpretq_u32_f32 (y), sign)));   // 0.5, y's sign
        return vreinterpretq_u32_s32 (vcvtq_s32_f32 (vaddq_f32 (y, h)));                                                // towards zero
    };
    for (; k + 8 <= n; k += 8, p += 24)
    {
       #if ! defined (__aarch64__)
        __builtin_prefetch (v + k + 32);
       #endif
        const uint32x4_t a = conv (v + k), b = conv (v + k + 4);
        const uint16x8_t lo = vcombine_u16 (vmovn_u32 (a), vmovn_u32 (b));
        const uint16x8_t hi = vcombine_u16 (vshrn_n_u32 (a, 16), vshrn_n_u32 (b, 16));
        uint8x8x3_t o;
        o.val[BigEndian ? 2 : 0] = vmovn_u16 (lo);
        o.val[1] = vshrn_n_u16 (lo, 8);
        o.val[BigEndian ? 0 : 2] = vmovn_u16 (hi);
        vst3_u8 (p, o);
    }
   #endif
    for (; k < n; ++k, p += 3)
    {
        const int32_t s = to24 (v[k]);
        p[BigEndian ? 2 : 0] = (uint8_t) s; p[1] = (uint8_t) (s >> 8); p[BigEndian ? 0 : 2] = (uint8_t) (s >> 16);
    }
}
}
