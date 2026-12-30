// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [master] SATURATE (ours, one-file effect, uid 5, display name "TAPE"): three analogue-flavoured waveshapers.
//   knobs 1-6: CHARACTER (TAPE / TUBE / CONSOLE) | DRIVE (0 .. 100) | AUTO LEVEL (OFF / ON) | TONE (-100 .. 100) |
//              MIX RATIO (0 .. 100) | QUALITY (1X / 2X oversampling).
// Laws:
//   pre gain   10^(DRIVE * 0.24 / 20): 0 .. +24 dB into the shaper (glides; ramps per block)
//   TAPE       rational tanh (x (27 + x^2) / (27 + 9 x^2), +-1 above |x| 3): symmetric, soft; then a head bump (bell
//              70 Hz, Q 1, +0.025 dB per DRIVE step: +2.5 dB at 100) and HF loss (12 dB/oct low-pass from 18 kHz at
//              DRIVE 0 down to 8 kHz at 100)
//   TUBE       the same curve biased: (f(x + 0.3) - f(0.3)) / f'(0.3): asymmetric -> even harmonics; a 10 Hz DC blocker
//   CONSOLE    cubic soft clip u = 2x/3 (clamped +-1), 1.5 (u - u^3 / 3): odd harmonics, hard ceiling at |x| 1.5
//              (every shaper has small-signal gain 1)
//   TONE       a high shelf at 3 kHz after the shaper, +-6 dB at +-100 (skipped at 0)
//   AUTO LEVEL ON: the wet signal is scaled by RMS(dry) / RMS(wet) (300 ms averages, clamped +-24 dB, ramped per
//              block): the level stays about where it was whatever DRIVE does. OFF: no compensation.
//   MIX        dry + (wet - dry) * MIX. At 2X the dry signal for the mix runs through its own (unshaped) up / down
//              pair, so the two stay phase-aligned.
//   QUALITY 2X 2-path polyphase IIR halfband up / down sampler (8 allpass coefficients designed at prepare(), hiir-style
//              elliptic halfband, transition 0.06 -> >= 80 dB image / alias rejection measured in tools/master_test):
//              the shaper runs at 88.2 kHz. Minimum-phase-like IIR: no fixed latency (a few samples of group delay
//              at low frequencies), so nothing is reported as latency.
// DRIVE 0 (settled) = bit-exact pass-through, whatever the other knobs say. Leaving / entering DRIVE 0 cross-fades
// over one block. Idle early-out: silent input and every filter state gone. Tree: "Sp16Saturate"; stock 1.60 shows
// NONE and passes audio through.
#pragma once
#include <cstdio>
#include <initializer_list>
#include "../FxDef.h"
#include "../FxDsp.h"

namespace fx { namespace ours { namespace saturate {

enum { Character, Drive, AutoLevel, Tone, Mix, Quality, kParams };
enum { Tape, Tube, Console };

// 2-path polyphase IIR halfband (allpass sections (c + z^-1) / (1 + c z^-1) at the low rate; path 0 = even
// coefficients, path 1 = odd). Coefficient design after L. de Soras' hiir (WTFPL) PolyphaseIir2Designer, re-derived.
constexpr int kCoefs = 8;
inline void designHalfband (double* coef, int n, double transition)
{
    const double pi = 3.14159265358979323846;
    double k = std::tan ((1.0 - transition * 2.0) * pi / 4.0); k *= k;
    const double kksqrt = std::pow (1.0 - k * k, 0.25);
    const double e = 0.5 * (1.0 - kksqrt) / (1.0 + kksqrt), e2 = e * e, e4 = e2 * e2;
    const double q = e * (1.0 + e4 * (2.0 + e4 * (15.0 + 150.0 * e4)));
    const int order = n * 2 + 1;
    for (int index = 0; index < n; ++index)
    {
        const int c = index + 1;
        double num = 0.0, den = 0.0;
        {
            int i = 0, j = 1; double t;
            do { t = std::pow (q, (double) (i * (i + 1))) * std::sin ((i * 2 + 1) * c * pi / order) * j; num += t; j = -j; ++i; }
            while (std::fabs (t) > 1e-100 && i < 100);
        }
        {
            int i = 1, j = -1; double t;
            do { t = std::pow (q, (double) (i * i)) * std::cos (i * 2 * c * pi / order) * j; den += t; j = -j; ++i; }
            while (std::fabs (t) > 1e-100 && i < 100);
        }
        num *= std::pow (q, 0.25); den += 0.5;
        const double ww = num / den, wwsq = ww * ww;
        const double x = std::sqrt ((1.0 - wwsq * k) * (1.0 - wwsq / k)) / (1.0 + wwsq);
        coef[index] = (1.0 - x) / (1.0 + x);
    }
}

struct Halfband
{
    float c[kCoefs] {};
    float x[kCoefs] {}, y[kCoefs] {};
    void clear() { std::memset (x, 0, sizeof (x)); std::memset (y, 0, sizeof (y)); }
    // both paths one step: a goes through the even coefficients, b through the odd ones
    inline void step (float& a, float& b)
    {
        for (int i = 0; i < kCoefs; i += 2)
        {
            const float t0 = x[i], t1 = x[i + 1];
            x[i] = a; x[i + 1] = b;
            a = (a - y[i]) * c[i] + t0; y[i] = a;
            b = (b - y[i + 1]) * c[i + 1] + t1; y[i + 1] = b;
        }
    }
    // upsampler: one input -> two outputs (o0 first)
    inline void up (float in, float& o0, float& o1) { o0 = in; o1 = in; step (o0, o1); }
    // downsampler: two inputs (i0 first) -> one output
    inline float down (float i0, float i1) { float a = i1, b = i0; step (a, b); return 0.5f * (a + b); }
    void flush() { for (int i = 0; i < kCoefs; ++i) { if (std::fabs (x[i]) < dsp::kTiny) x[i] = 0.0f; if (std::fabs (y[i]) < dsp::kTiny) y[i] = 0.0f; } }
    float stateMax() const { float m = 0.0f; for (int i = 0; i < kCoefs; ++i) m = dsp::maxf (m, dsp::maxf (std::fabs (x[i]), std::fabs (y[i]))); return m; }
};

inline float tanhR (float x)                                       // rational tanh, |y| <= 1
{
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}
constexpr float kBias = 0.3f;
inline float tubeNorm()                                            // 1 / f'(bias)
{
    const float h = 1.0e-3f;
    return 2.0f * h / (tanhR (kBias + h) - tanhR (kBias - h));
}
inline float shape (int ch, float x, float tubeK, float tubeOff)
{
    switch (ch)
    {
        case Tube: return (tanhR (x + kBias) - tubeOff) * tubeK;
        case Console:
        {
            float u = x * (2.0f / 3.0f);
            u = u > 1.0f ? 1.0f : u < -1.0f ? -1.0f : u;
            return 1.5f * (u - u * u * u * (1.0f / 3.0f));
        }
        default: return tanhR (x);
    }
}

#if SP16_SIMD
// [optdsp] four at a time, the same bits
inline float32x4_t tanhR (float32x4_t x)
{
    const uint32x4_t b = vreinterpretq_u32_f32 (x), sign = vdupq_n_u32 (0x80000000u);
    const uint32x4_t big = vcltq_u32 (vsubq_u32 (vbicq_u32 (b, sign), vdupq_n_u32 (0x40400001u)), vdupq_n_u32 (0x7f800001u - 0x40400001u));   // 3 < |x| <= inf
    const float32x4_t x2 = vmulq_f32 (x, x), k = vdupq_n_f32 (27.0f), y = simd::div (vmulq_f32 (x, vaddq_f32 (k, x2)), simd::mla (k, vdupq_n_f32 (9.0f), x2));
    return vreinterpretq_f32_u32 (vbslq_u32 (big, vorrq_u32 (vandq_u32 (b, sign), vreinterpretq_u32_f32 (vdupq_n_f32 (1.0f))), vreinterpretq_u32_f32 (y)));
}
template <int Ch> inline float32x4_t shape4 (float32x4_t x, float tubeK, float tubeOff)
{
    if (Ch == Tube) return vmulq_n_f32 (vsubq_f32 (tanhR (vaddq_f32 (x, vdupq_n_f32 (kBias))), vdupq_n_f32 (tubeOff)), tubeK);
    if (Ch == Console)
    {
        float32x4_t u = vmulq_n_f32 (x, 2.0f / 3.0f);
        u = vminq_f32 (vmaxq_f32 (u, vdupq_n_f32 (-1.0f)), vdupq_n_f32 (1.0f));
        return vmulq_n_f32 (vsubq_f32 (u, vmulq_n_f32 (vmulq_f32 (vmulq_f32 (u, u), u), 1.0f / 3.0f)), 1.5f);
    }
    return tanhR (x);
}
// both channels' both paths of the halfband in one register { aL, bL, aR, bR }: v[i] = one step's four inputs -> outputs.
// A stage's last input is the stage before's last output, so five registers hold the whole state: none of it goes
// through memory inside the loop (on the A9 that cost 60 cycles a stage)
inline void half4 (Halfband& l, Halfband& r, float (*v)[4], int n)
{
    static_assert (kCoefs == 8, "four stages");
    auto join = [] (const float* a, const float* b) { return vcombine_f32 (vld1_f32 (a), vld1_f32 (b)); };
    const float32x4_t c0 = join (l.c, r.c), c1 = join (l.c + 2, r.c + 2), c2 = join (l.c + 4, r.c + 4), c3 = join (l.c + 6, r.c + 6);
    float32x4_t x = join (l.x, r.x), y0 = join (l.y, r.y), y1 = join (l.y + 2, r.y + 2), y2 = join (l.y + 4, r.y + 4), y3 = join (l.y + 6, r.y + 6);
    for (int i = 0; i < n; ++i)
    {
        const float32x4_t a = vld1q_f32 (v[i]);
        const float32x4_t b = vaddq_f32 (vmulq_f32 (vsubq_f32 (a, y0), c0), x);  x = a;
        const float32x4_t c = vaddq_f32 (vmulq_f32 (vsubq_f32 (b, y1), c1), y0); y0 = b;
        const float32x4_t d = vaddq_f32 (vmulq_f32 (vsubq_f32 (c, y2), c2), y1); y1 = c;
        y3 = vaddq_f32 (vmulq_f32 (vsubq_f32 (d, y3), c3), y2); y2 = d;
        vst1q_f32 (v[i], y3);
    }
    auto part = [] (float32x4_t q, float* a, float* b) { vst1_f32 (a, vget_low_f32 (q)); vst1_f32 (b, vget_high_f32 (q)); };
    part (x, l.x, r.x); part (y0, l.x + 2, r.x + 2); part (y1, l.x + 4, r.x + 4); part (y2, l.x + 6, r.x + 6);
    part (y0, l.y, r.y); part (y1, l.y + 2, r.y + 2); part (y2, l.y + 4, r.y + 4); part (y3, l.y + 6, r.y + 6);
}
// 2X and back: { l, l, r, r } * g -> up, f, down -> l, r
template <class G, class F> inline void twice (Halfband& ul, Halfband& ur, Halfband& dl, Halfband& dr, float* L, float* R, int n, G gain, F f)
{
    alignas (16) float v[64][4];
    for (int s = 0; s < n; s += 64)
    {
        const int m = n - s < 64 ? n - s : 64;
        for (int i = 0; i < m; ++i) vst1q_f32 (v[i], vmulq_n_f32 (vcombine_f32 (vld1_dup_f32 (L + s + i), vld1_dup_f32 (R + s + i)), gain (s + i)));
        half4 (ul, ur, v, m);
        for (int i = 0; i < m; ++i) vst1q_f32 (v[i], vrev64q_f32 (f (vld1q_f32 (v[i]))));                   // down: the later one through the even path
        half4 (dl, dr, v, m);
        for (int i = 0; i < m; ++i)
        {
            const float32x4_t w = vld1q_f32 (v[i]); const float32x2_t o = vmul_n_f32 (vpadd_f32 (vget_low_f32 (w), vget_high_f32 (w)), 0.5f);
            vst1_lane_f32 (L + s + i, o, 0); vst1_lane_f32 (R + s + i, o, 1);
        }
    }
}
#endif

class Unit final : public fx::Unit
{
public:
    void prepare (double sampleRate, int) override
    {
        fs = sampleRate;
        double c[kCoefs];
        designHalfband (c, kCoefs, 0.06);
        for (auto* h : { &upL, &upR, &dnL, &dnR, &dupL, &dupR, &ddnL, &ddnR })
            for (int i = 0; i < kCoefs; ++i) h->c[i] = (float) c[i];
        tubeK = tubeNorm(); tubeOff = tanhR (kBias);
        dcA = (float) std::exp (-2.0 * 3.14159265358979323846 * 10.0 / fs);
        reset();
    }
    void reset() override
    {
        for (auto* h : { &upL, &upR, &dnL, &dnR, &dupL, &dupR, &ddnL, &ddnR }) h->clear();
        bump.clear(); hf.clear(); tone.clear();
        dcxL = dcxR = dcyL = dcyR = 0.0f;
        drive.snap ((float) v[Drive]); drive.eps = 0.01f;
        eng = v[Drive] > 0 ? 1.0f : 0.0f;
        msDry = msWet = 0.0f; lvl.snap (1.0f);
        mix.snap (v[Mix] * 0.01f);
        tn.snap (v[Tone] * 0.06f); tn.eps = 1.0e-4f;
        designFilters();
    }
    void setParam (int k, int value) override
    {
        if (k < 0 || k >= kParams || v[k] == value) return;
        const int was = v[k];
        v[k] = value;
        if (k == Drive) drive.target = (float) value;
        else if (k == Mix) mix.target = value * 0.01f;
        else if (k == Tone) tn.target = value * 0.06f;
        else if (k == Quality && was != value) for (auto* h : { &upL, &upR, &dnL, &dnR, &dupL, &dupR, &ddnL, &ddnR }) h->clear();
        else if (k == Character) { bump.clear(); hf.clear(); dcxL = dcxR = dcyL = dcyR = 0.0f; designFilters(); }
    }

    bool resting() const { return (drive.target <= 0.0f && eng == 0.0f && drive.cur == 0.0f) || (stateMax() == 0.0f && eng == (drive.target > 0.0f ? 1.0f : 0.0f)); }   // [optaudio] silence in changes nothing any more

    void process (float* L, float* R, int n) override
    {
        if (n <= 0) return;
        const bool want = drive.target > 0.0f;
        if (! want && eng == 0.0f)
        {   // DRIVE 0: bit-exact pass-through
            if (drive.cur != 0.0f) { drive.snap (0.0f); reset(); }
            return;
        }
        if (dsp::silent (L, R, n) && stateMax() < 1.0e-9f)
        {   // idle
            reset(); eng = want ? 1.0f : 0.0f;
            return;
        }
        std::memcpy (dry[0], L, sizeof (float) * (size_t) n); std::memcpy (dry[1], R, sizeof (float) * (size_t) n);
        const int ch = v[Character];
        const bool os = v[Quality] != 0;
        // pre gain ramp (drive glides once per block)
        const float g0 = preGainOf (drive.cur);
        if (drive.step()) designFilters();
        const float g1 = preGainOf (drive.cur), dg = (g1 - g0) / (float) n;
        int from = 0;
#if SP16_SIMD
        from = ch == Tube ? drive4<Tube> (L, R, n, os, g0, dg) : ch == Console ? drive4<Console> (L, R, n, os, g0, dg) : drive4<Tape> (L, R, n, os, g0, dg);
#endif
        if (! os)
            for (int i = from; i < n; ++i)
            {
                const float g = g0 + dg * (float) (i + 1);
                L[i] = shape (ch, L[i] * g, tubeK, tubeOff); R[i] = shape (ch, R[i] * g, tubeK, tubeOff);
            }
        else
            for (int i = from; i < n; ++i)
            {
                const float g = g0 + dg * (float) (i + 1);
                float a0, a1, b0, b1;
                upL.up (L[i] * g, a0, a1); upR.up (R[i] * g, b0, b1);
                L[i] = dnL.down (shape (ch, a0, tubeK, tubeOff), shape (ch, a1, tubeK, tubeOff));
                R[i] = dnR.down (shape (ch, b0, tubeK, tubeOff), shape (ch, b1, tubeK, tubeOff));
            }
        // character filters
        if (ch == Tape) { bump.process (L, R, n); hf.process (L, R, n); }
        else if (ch == Tube)
#if SP16_SIMD
        {   // DC blocker y = x - x1 + a y1, |y| below kTiny = 0
            float32x2_t x1 = simd::pair (dcxL, dcxR), y1 = simd::pair (dcyL, dcyR);
            const float32x2_t A = vdup_n_f32 (dcA); const uint32x2_t tiny = vreinterpret_u32_f32 (vdup_n_f32 (dsp::kTiny)), abs = vdup_n_u32 (0x7fffffffu);
            simd::pairs (L, R, n, [&] (float32x2_t x)
            {
                const float32x2_t y = vadd_f32 (vsub_f32 (x, x1), vmul_f32 (A, y1)); x1 = x;
                const uint32x2_t b = vreinterpret_u32_f32 (y);
                y1 = vreinterpret_f32_u32 (vand_u32 (b, vcge_u32 (vand_u32 (b, abs), tiny)));
                return y1;
            });
            simd::unpair (x1, dcxL, dcxR); simd::unpair (y1, dcyL, dcyR);
        }
#else
            for (int i = 0; i < n; ++i)
            {   // DC blocker y = x - x1 + a y1
                float yl = L[i] - dcxL + dcA * dcyL; dcxL = L[i]; if (std::fabs (yl) < dsp::kTiny) yl = 0.0f; dcyL = yl; L[i] = yl;
                float yr = R[i] - dcxR + dcA * dcyR; dcxR = R[i]; if (std::fabs (yr) < dsp::kTiny) yr = 0.0f; dcyR = yr; R[i] = yr;
            }
#endif
        if (std::fabs (dcyL) < dsp::kTiny) dcyL = 0.0f;
        if (std::fabs (dcyR) < dsp::kTiny) dcyR = 0.0f;
        // tone
        if (tn.cur != 0.0f || tn.target != 0.0f)
        {
            if (tn.step() || ! tone.on) { tone.design (dsp::Svf::HighShelf, fs, 3000.0, 0.707, tn.cur); tone.on = true; }
            tone.process (L, R, n);
            if (tn.cur == 0.0f && tn.target == 0.0f) { tone.clear(); tone.on = false; }
        }
        // auto level
        if (v[AutoLevel] != 0)
        {
            double sd = 0.0, sw = 0.0;
            int i = 0;
#if SP16_SIMD
            for (; i + 4 <= n; i += 4)
            {
                float t[8]; const float32x4_t p = vld1q_f32 (dry[0] + i), q = vld1q_f32 (dry[1] + i), x = vld1q_f32 (L + i), y = vld1q_f32 (R + i);
                vst1q_f32 (t, simd::mla (vmulq_f32 (p, p), q, q)); vst1q_f32 (t + 4, simd::mla (vmulq_f32 (x, x), y, y));
                sd += t[0]; sw += t[4]; sd += t[1]; sw += t[5]; sd += t[2]; sw += t[6]; sd += t[3]; sw += t[7];
            }
#endif
            for (; i < n; ++i) { sd += dry[0][i] * dry[0][i] + dry[1][i] * dry[1][i]; sw += L[i] * L[i] + R[i] * R[i]; }
            if (n != avgN) { avgN = n; avgA = 1.0f - (float) std::exp (-n / (0.3 * fs)); }
            const float a = avgA;
            msDry += a * ((float) (sd / n) - msDry); msWet += a * ((float) (sw / n) - msWet);
            if (msDry < 1e-20f) msDry = 0.0f;
            if (msWet < 1e-20f) msWet = 0.0f;
            float t = lvl.target;
            if (msWet > 1e-12f && msDry > 1e-12f) t = std::sqrt (msDry / msWet);
            lvl.target = t < 0.063f ? 0.063f : t > 15.85f ? 15.85f : t;
            lvl.apply (L, R, n);
        }
        else if (lvl.cur != 1.0f) { lvl.target = 1.0f; lvl.apply (L, R, n); }
        // mix (and the DRIVE 0 <-> on cross-fade): dry aligned through its own up / down pair at 2X
        const float m0 = mix.cur * eng;
        const float eng1 = want ? dsp::minf (1.0f, eng + 1.0f) : 0.0f;    // one block
        const float m1 = mix.target * eng1;
        if (m0 != 1.0f || m1 != 1.0f)
        {
            if (os)
#if SP16_SIMD
            {
                twice (dupL, dupR, ddnL, ddnR, dry[0], dry[1], n, [] (int) { return 1.0f; }, [] (float32x4_t x) { return x; });
            }
#else
                for (int i = 0; i < n; ++i)
                {
                    float a0, a1, b0, b1;
                    dupL.up (dry[0][i], a0, a1); dupR.up (dry[1][i], b0, b1);
                    dry[0][i] = ddnL.down (a0, a1); dry[1][i] = ddnR.down (b0, b1);
                }
#endif
            const float d = (m1 - m0) / (float) n;
            int i = 0;
#if SP16_SIMD
            const float32x4_t vm = vdupq_n_f32 (m0), vd = vdupq_n_f32 (d);
            for (; i + 4 <= n; i += 4)
            {
                const float32x4_t w = simd::mla (vm, vd, simd::steps (i)), p = vld1q_f32 (dry[0] + i), q = vld1q_f32 (dry[1] + i);
                vst1q_f32 (L + i, simd::mla (p, vsubq_f32 (vld1q_f32 (L + i), p), w)); vst1q_f32 (R + i, simd::mla (q, vsubq_f32 (vld1q_f32 (R + i), q), w));
            }
#endif
            for (; i < n; ++i)
            {
                const float w = m0 + d * (float) (i + 1);
                L[i] = dry[0][i] + (L[i] - dry[0][i]) * w; R[i] = dry[1][i] + (R[i] - dry[1][i]) * w;
            }
        }
        mix.cur = mix.target; eng = eng1;
        int k = 0;
#if SP16_SIMD
        for (const uint32x4_t abs = vdupq_n_u32 (0x7fffffffu), least = vdupq_n_u32 (0x00800000u); k + 4 <= n; k += 4)
            for (float* z : { L + k, R + k }) { const uint32x4_t b = vld1q_u32 (reinterpret_cast<const uint32_t*> (z)); vst1q_u32 (reinterpret_cast<uint32_t*> (z), vandq_u32 (b, vcgeq_u32 (vandq_u32 (b, abs), least))); }
#endif
        for (int i = k; i < n; ++i)
        {   // the tube's DC blocker / mix cross-fade can cancel a near-silent signal down to subnormals: flush those
            if (std::fabs (L[i]) < 1.17549435e-38f) L[i] = 0.0f;
            if (std::fabs (R[i]) < 1.17549435e-38f) R[i] = 0.0f;
        }
        for (auto* h : { &upL, &upR, &dnL, &dnR, &dupL, &dupR, &ddnL, &ddnR }) h->flush();
        if (eng == 0.0f) reset();                                         // DRIVE reached 0: back to pass-through
    }

private:
    double fs = 44100.0;
    int v[kParams] { Tape, 0, 1, 0, 100, 0 };
    dsp::Glide drive, tn;
    float eng = 0.0f;                                                     // 0 = bypassed, 1 = engaged
    Halfband upL, upR, dnL, dnR, dupL, dupR, ddnL, ddnR;
    dsp::Svf bump, hf, tone;
    float tubeK = 1.0f, tubeOff = 0.0f, dcA = 0.999f, dcxL = 0, dcxR = 0, dcyL = 0, dcyR = 0;
    float msDry = 0.0f, msWet = 0.0f;
    dsp::GainRamp lvl, mix;
    float dry[2][256] {};

    // [optdsp] the block's constants, worked out again only when what they depend on changed
    float gainAt = -1.0f, gainIs = 1.0f, avgA = 0.0f; int avgN = 0;
    float preGainOf (float d) { if (d != gainAt) { gainAt = d; gainIs = preGain (d); } return gainIs; }
#if SP16_SIMD
    template <int Ch> int drive4 (float* L, float* R, int n, bool os, float g0, float dg)
    {
        const float32x4_t vg = vdupq_n_f32 (g0), vd = vdupq_n_f32 (dg);
        const float k = tubeK, off = tubeOff;
        int i = 0;
        if (! os)
        {
            for (; i + 4 <= n; i += 4)
            {
                const float32x4_t g = simd::mla (vg, vd, simd::steps (i));
                vst1q_f32 (L + i, shape4<Ch> (vmulq_f32 (vld1q_f32 (L + i), g), k, off)); vst1q_f32 (R + i, shape4<Ch> (vmulq_f32 (vld1q_f32 (R + i), g), k, off));
            }
            return i;
        }
        twice (upL, upR, dnL, dnR, L, R, n, [=] (int i) { return g0 + dg * (float) (i + 1); }, [=] (float32x4_t x) { return shape4<Ch> (x, k, off); });
        return n;
    }
#endif
    static float preGain (float d) { return d <= 0.0f ? 1.0f : dsp::dbToGain (d * 0.24f); }
    void designFilters()
    {
        const float d = drive.cur;
        bump.design (dsp::Svf::Bell, fs, 70.0, 1.0, 0.025 * d); bump.on = true;
        hf.design (dsp::Svf::LowPass, fs, 18000.0 - 100.0 * d, 0.707, 0.0); hf.on = true;
    }
    float stateMax() const
    {
        float m = dsp::maxf (dsp::maxf (bump.stateMax(), hf.stateMax()), tone.stateMax());
        m = dsp::maxf (m, dsp::maxf (std::fabs (dcyL), std::fabs (dcyR)));
        for (const auto* h : { &upL, &upR, &dnL, &dnR, &dupL, &dupR, &ddnL, &ddnR }) m = dsp::maxf (m, h->stateMax());
        return m;
    }
};

inline void format (char* o, int k, int val, const int*, double)
{
    switch (k)
    {
        case Character: std::snprintf (o, 16, "%s", val <= 0 ? "TAPE" : val == 1 ? "TUBE" : "CONSOLE"); break;
        case AutoLevel: std::snprintf (o, 16, "%s", val ? "ON" : "OFF"); break;
        case Tone:      std::snprintf (o, 16, val > 0 ? "+%d" : "%d", val); break;
        case Quality:   std::snprintf (o, 16, "%s", val ? "2X" : "1X"); break;
        default:        std::snprintf (o, 16, "%d", val); break;
    }
}

inline const TypeInfo& type()
{
    static const TypeInfo t { "Sp16Saturate", "TAPE", kParams, {
        { "CHARACTER", 0, 2, Tape, "" }, { "DRIVE", 0, 100, 0, "" }, { "AUTO LEVEL", 0, 1, 1, "" },
        { "TONE", -100, 100, 0, "" }, { "MIX RATIO", 0, 100, 100, "" }, { "QUALITY", 0, 1, 0, "" } },
        [] () -> fx::Unit* { return new Unit(); } };
    return t;
}

inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.type = &type();
        x.uid = 5;                                      // NEVER change: LFO ids 544..579 (fx/FxDef.h)
        x.abbr = "SAT";
        const char* pa[kParams] = { "CHAR", "DRV", "AUTO", "TONE", "MIX", "QUAL" };
        for (int k = 0; k < kParams; ++k) x.pabbr[k] = pa[k];
        x.lfoMask = (1u << Drive) | (1u << Tone) | (1u << Mix);   // CHARACTER / AUTO LEVEL / QUALITY are switches
        x.format = format;
        return x;
    }();
    return d;
}
}}}

SP16_REGISTER_FX (Saturate, fx::ours::saturate::def());
