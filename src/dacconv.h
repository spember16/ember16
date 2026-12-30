/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [optaudio] float <-> DAC / ADC words for src/audio.c, NEON on the unit, the scalar rules elsewhere. Every word is the
 * one dac_s32 / dac_s24 give (tools/dacround_test.c compares them over every float in range): round x * 2^31 / 2^23 to
 * nearest, ties to even, stock's clips. x * 2^k is exact in float, so is the fraction left after truncation: the rounding
 * needs no double (it was two double conversions, a multiply and up to four compares a sample).
 * No float compares in the NEON code: gcc without -ffast-math makes scalar code of them (juce/app/Simd.h). */
#ifndef SP16_DACCONV_H
#define SP16_DACCONV_H
#include <stdint.h>
#include <string.h>

/* [opt] round to nearest, ties to even = lrint in the default rounding mode, inline. |y| < 2^31. */
static inline int32_t rne32(double y)
{
    int32_t t = (int32_t)y;                                /* toward zero */
    const double f = y - (double)t;                        /* exact: y has at most 24 significant bits */
    if (f > 0.5) t++;
    else if (f < -0.5) t--;
    else if (f == 0.5) t += t & 1;
    else if (f == -0.5) t -= t & 1;
    return t;
}
/* [r3fix] DAC words like stock (hardware A/B round 3, E1-E3): round x * 2^31 (exact scale, was trunc x 2147483520),
 * past full scale -> +-0x7fffffff, exactly -1.0 -> -0x80000000 (stock's word). S24 (PHONES): round x * 2^23, clipped
 * to -8388608 / +8388607. The word-domain value goes in (MAIN's negation already applied). */
static inline int32_t dac_s32(float x)
{
    if (x >= 1.0f) return 0x7fffffff;
    if (x < -1.0f) return -0x7fffffff;
    return rne32((double)x * 2147483648.0);
}
static inline int32_t dac_s24(float x)
{
    double y = (double)x * 8388608.0;
    if (!(y < 8388608.0)) return 8388607;                  /* also +Inf; lrint would clip the same way below */
    if (!(y > -8388609.0)) return -8388608;
    {
        const int32_t v = rne32(y);
        return v > 8388607 ? 8388607 : v < -8388608 ? -8388608 : v;
    }
}

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define DACCONV_NEON 1
/* y (exact, |y| <= 2^31) -> nearest, ties to even; saturates as vcvt does */
static inline int32x4_t rne_q(float32x4_t y)
{
    const int32x4_t t = vcvtq_s32_f32(y);                                       /* toward zero */
    const uint32x4_t f = vreinterpretq_u32_f32(vsubq_f32(y, vcvtq_f32_s32(t)));
    const uint32x4_t a = vandq_u32(f, vdupq_n_u32(0x7fffffffu)), half = vdupq_n_u32(0x3f000000u);
    const uint32x4_t odd = vtstq_s32(t, vdupq_n_s32(1));
    const int32x4_t up = vreinterpretq_s32_u32(vorrq_u32(vcgtq_u32(a, half), vandq_u32(vceqq_u32(a, half), odd)));   /* -1 = one step away from zero */
    const int32x4_t s = vorrq_s32(vshrq_n_s32(vreinterpretq_s32_u32(f), 31), vdupq_n_s32(1));   /* the fraction's sign: +-1 */
    return vaddq_s32(t, vandq_s32(up, s));
}
static inline int32x4_t s32_q(float32x4_t x)
{
    const uint32x4_t b = vreinterpretq_u32_f32(x);
    const uint32x4_t under = vandq_u32(vcgtq_u32(b, vdupq_n_u32(0xbf800000u)), vcleq_u32(b, vdupq_n_u32(0xff800000u)));   /* x < -1 */
    const uint32x4_t over = vandq_u32(vcgeq_u32(b, vdupq_n_u32(0x3f800000u)), vcleq_u32(b, vdupq_n_u32(0x7f800000u)));    /* x >= 1 */
    int32x4_t v = rne_q(vmulq_n_f32(x, 2147483648.0f));
    v = vbslq_s32(over, vdupq_n_s32(0x7fffffff), v);
    return vbslq_s32(under, vdupq_n_s32(-0x7fffffff), v);
}
static inline int32x4_t s24_q(float32x4_t x)                                    /* |x| <= 1 */
{
    return vminq_s32(rne_q(vmulq_n_f32(x, 8388608.0f)), vdupq_n_s32(8388607));
}
#else
#define DACCONV_NEON 0
#endif

/* MAIN: l, r negated -> one 32-bit sample a side over slots `at` .. `at` + 3 of a 16-slot S16 frame, high word first */
static inline void dac_main(int16_t *frame, int slots, int at, const float *l, const float *r, int n)
{
    int i = 0;
#if DACCONV_NEON
    for (; i + 4 <= n; i += 4) {
        const int32x4_t a = s32_q(vnegq_f32(vld1q_f32(l + i))), b = s32_q(vnegq_f32(vld1q_f32(r + i)));
        const int32x4x2_t z = vzipq_s32(vreinterpretq_s32_s16(vrev32q_s16(vreinterpretq_s16_s32(a))), vreinterpretq_s32_s16(vrev32q_s16(vreinterpretq_s16_s32(b))));
        int16_t *d = frame + (long)i * slots + at;
        vst1_s16(d, vreinterpret_s16_s32(vget_low_s32(z.val[0]))); vst1_s16(d + slots, vreinterpret_s16_s32(vget_high_s32(z.val[0])));
        vst1_s16(d + 2 * slots, vreinterpret_s16_s32(vget_low_s32(z.val[1]))); vst1_s16(d + 3 * slots, vreinterpret_s16_s32(vget_high_s32(z.val[1])));
    }
#endif
    for (; i < n; i++) {
        const int32_t a = dac_s32(-l[i]), b = dac_s32(-r[i]);
        int16_t *d = frame + (long)i * slots + at;
        d[0] = (int16_t)(a >> 16); d[1] = (int16_t)(a & 0xffff); d[2] = (int16_t)(b >> 16); d[3] = (int16_t)(b & 0xffff);
    }
}
/* two floats clipped to +-1, x sign (+-1), interleaved as S32 (s24 = 0) or S24 words */
static inline void dac_pair(int32_t *o, const float *l, const float *r, int n, float sign, int s24)
{
    int i = 0;
#if DACCONV_NEON
    const float32x4_t one = vdupq_n_f32(1.0f), mone = vdupq_n_f32(-1.0f);
    for (; i + 4 <= n; i += 4) {
        const float32x4_t x = vmulq_n_f32(vmaxq_f32(vminq_f32(vld1q_f32(l + i), one), mone), sign), y = vmulq_n_f32(vmaxq_f32(vminq_f32(vld1q_f32(r + i), one), mone), sign);
        int32x4x2_t v;
        if (s24) { v.val[0] = s24_q(x); v.val[1] = s24_q(y); } else { v.val[0] = s32_q(x); v.val[1] = s32_q(y); }
        vst2q_s32(o + 2 * i, v);
    }
#endif
    for (; i < n; i++) {
        float x = l[i] < -1.f ? -1.f : l[i] > 1.f ? 1.f : l[i], y = r[i] < -1.f ? -1.f : r[i] > 1.f ? 1.f : r[i];
        x *= sign; y *= sign;
        o[2 * i] = s24 ? dac_s24(x) : dac_s32(x); o[2 * i + 1] = s24 ? dac_s24(y) : dac_s32(y);
    }
}
/* S24 (in 32-bit words, top byte ignored) -> two float channels, / 2^23 (exact) */
static inline void adc_s24(float *l, float *r, const int32_t *b, int n)
{
    int i = 0;
#if DACCONV_NEON
    for (; i + 4 <= n; i += 4) {
        const int32x4x2_t v = vld2q_s32(b + 2 * i);
        vst1q_f32(l + i, vmulq_n_f32(vcvtq_f32_s32(vshrq_n_s32(vshlq_n_s32(v.val[0], 8), 8)), 1.0f / 8388608.0f));
        vst1q_f32(r + i, vmulq_n_f32(vcvtq_f32_s32(vshrq_n_s32(vshlq_n_s32(v.val[1], 8), 8)), 1.0f / 8388608.0f));
    }
#endif
    for (; i < n; i++) {
        l[i] = (float)((int32_t)((uint32_t)b[2 * i] << 8) >> 8) / 8388608.0f;
        r[i] = (float)((int32_t)((uint32_t)b[2 * i + 1] << 8) >> 8) / 8388608.0f;
    }
}
/* p = the larger of p and every |l|, |r| (NaN passed over) */
static inline float pair_peak(const float *l, const float *r, int n, float p)
{
    int i = 0;
#if DACCONV_NEON
    if (n >= 4) {
        const uint32x4_t abs = vdupq_n_u32(0x7fffffffu), inf = vdupq_n_u32(0x7f800000u);
        uint32x4_t m = vreinterpretq_u32_f32(vdupq_n_f32(p));
        uint32x2_t h; uint32_t v;
        for (; i + 4 <= n; i += 4) {
            const uint32x4_t x = vandq_u32(vreinterpretq_u32_f32(vld1q_f32(l + i)), abs), y = vandq_u32(vreinterpretq_u32_f32(vld1q_f32(r + i)), abs);
            m = vmaxq_u32(m, vmaxq_u32(vandq_u32(x, vcleq_u32(x, inf)), vandq_u32(y, vcleq_u32(y, inf))));
        }
        h = vpmax_u32(vget_low_u32(m), vget_high_u32(m));
        v = vget_lane_u32(vpmax_u32(h, h), 0);
        memcpy(&p, &v, sizeof p);
    }
#endif
    for (; i < n; i++) { const float x = l[i] < 0 ? -l[i] : l[i], y = r[i] < 0 ? -r[i] : r[i]; if (x > p) p = x; if (y > p) p = y; }
    return p;
}
/* every sample of the pair is +-0 */
static inline int pair_still(const float *l, const float *r, int n)
{
    int i = 0;
    if (n > 0 && (l[0] != 0.0f || r[0] != 0.0f)) return 0;
#if DACCONV_NEON
    {
        uint32x4_t x = vdupq_n_u32(0);
        uint32x2_t h;
        for (; i + 4 <= n; i += 4) x = vorrq_u32(x, vorrq_u32(vreinterpretq_u32_f32(vld1q_f32(l + i)), vreinterpretq_u32_f32(vld1q_f32(r + i))));
        x = vshlq_n_u32(x, 1);
        h = vorr_u32(vget_low_u32(x), vget_high_u32(x));
        if ((vget_lane_u32(h, 0) | vget_lane_u32(h, 1)) != 0) return 0;
    }
#endif
    for (; i < n; i++) if (l[i] != 0.0f || r[i] != 0.0f) return 0;
    return 1;
}
/* any NaN / Inf / |x| >= 1e30 in the pair */
static inline int pair_wild(const float *l, const float *r, int n)
{
    int i = 0;
#if DACCONV_NEON
    const uint32x4_t abs = vdupq_n_u32(0x7fffffffu);
    uint32x4_t m = vdupq_n_u32(0);
    uint32x2_t h;
    for (; i + 4 <= n; i += 4) m = vmaxq_u32(m, vmaxq_u32(vandq_u32(vreinterpretq_u32_f32(vld1q_f32(l + i)), abs), vandq_u32(vreinterpretq_u32_f32(vld1q_f32(r + i)), abs)));
    h = vpmax_u32(vget_low_u32(m), vget_high_u32(m));
    if (vget_lane_u32(vpmax_u32(h, h), 0) >= 0x7149f2cau) return 1;                  /* = 1e30f */
#endif
    for (; i < n; i++) if (!(l[i] > -1e30f && l[i] < 1e30f) || !(r[i] > -1e30f && r[i] < 1e30f)) return 1;
    return 0;
}
#endif
