// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Portions: the mid / side WIDTH and BALANCE laws follow DriftOS (hdslave) src/fx/effects/StereoImager.{h,cpp},
// AGPL-3.0-only (no copyright line in the DriftOS file; DriftOS LICENSING.md: AGPL-3.0-only).
// Ported from DriftOS (hdslave), commit dbbe6107, AGPL-3.0-only; changes: only the WIDTH (M/S scale) and BALANCE
// (L x min(1, 1 - b), R x min(1, 1 + b)) laws and the "mono low end" idea are taken; SPACE, AIR and the side-only
// high-pass were left out. DriftOS filters the SIDE only (a hard-panned input would null at the crossover once the
// split runs); here L and R are each split by a Linkwitz-Riley 4th-order crossover instead (below), so low + high
// sum to an allpass on every input. Written as a one-file EMBER16 effect (fx::Unit, int params), C++17, scalar.
//
// [master] IMAGER (ours, one-file effect, uid 7): stereo width above a crossover, optional mono below it. Also the
// third stage of the MASTER page's chain (mix/MasterChain.h: LOW END -> crossover + MONO BELOW, WIDTH -> WIDTH).
//   knobs 1-5: WIDTH (0 .. 200 %, 100 = as it was) | FREQUENCY (OFF, 40 .. 400 Hz log) | MONO BELOW (OFF / ON) |
//              BALANCE (-100 L .. +100 R) | MIX RATIO (0 .. 100).
// Laws:
//   crossover OFF   M = (L + R) / 2, S = (L - R) / 2 * WIDTH / 100, L = M + S, R = M - S (whole band)
//   crossover ON    L and R each split by a Linkwitz-Riley 24 dB/oct crossover (two Butterworth state-variable stages
//                   per side): low + high = a 2nd-order allpass, flat magnitude (WIDTH 100, MONO BELOW OFF: only the
//                   allpass phase). WIDTH acts on the highs (M/S as above); MONO BELOW replaces the lows of both
//                   channels by (lowL + lowR) / 2 (the side below the crossover is gone).
//   BALANCE         L x min(1, 1 - b), R x min(1, 1 + b), b = BALANCE / 100
//   MIX             dry + (wet - dry) * MIX (with the crossover on, MIX < 100 mixes the allpass phase with the dry:
//                   a mild comb around the crossover; MIX 100 is the intended use)
// Smoothing: WIDTH, BALANCE, MIX ramp per block; FREQUENCY glides per 16 samples (state-variable filters stay well
// behaved while moving); MONO BELOW ramps over ~10 ms; crossover OFF <-> ON cross-fades over kXfade samples (the phase
// jumps), carried across process() calls: [testhealth] it was one call, so a lock-return glide (fx::Host runs 8-sample
// pieces while it glides) or a short [lowlat] block cut it to 8 samples, a click (tools/locks_test.sh no-click).
// WIDTH 100 + BALANCE 0 + crossover OFF (settled) = bit-exact pass-through (MIX does not matter then).
// Idle early-out: silent input and the filter states gone. Tree: "Sp16Imager"; stock 1.60 shows NONE and passes audio.
#pragma once
#include <cstdio>
#include "../FxDef.h"
#include "../FxDsp.h"

namespace fx { namespace ours { namespace imager {

enum { Width, Freq, MonoBelow, Balance, Mix, kParams };

inline float freqHz (int v) { return v <= 0 ? 0.0f : 40.0f * std::pow (10.0f, (float) (v - 1) / 99.0f); }   // 1..100 -> 40..400

// one Linkwitz-Riley 4 split of one channel: stage 1 gives LP2 and HP2 from one state-variable filter (Butterworth,
// k = sqrt 2), stage 2 squares each (LP2 of the LP, HP2 of the HP)
struct Lr4
{
    float a1 = 1, a2 = 0, a3 = 0;
    float s1a = 0, s1b = 0, lpa = 0, lpb = 0, hpa = 0, hpb = 0;
    static constexpr float kK = 1.41421356f;
    void clear() { s1a = s1b = lpa = lpb = hpa = hpb = 0.0f; }
    void design (double fs, double f)
    {
        const double g = std::tan (3.14159265358979323846 * dsp::minf (f, 0.45 * fs) / fs);
        const double A1 = 1.0 / (1.0 + g * (g + kK));
        a1 = (float) A1; a2 = (float) (g * A1); a3 = (float) (g * g * A1);
    }
    inline void tick (float x, float& lo, float& hi)
    {
        float v3 = x - s1b, v1 = a1 * s1a + a2 * v3, v2 = s1b + a2 * s1a + a3 * v3;
        s1a = 2 * v1 - s1a; s1b = 2 * v2 - s1b;
        const float lp = v2, hp = x - kK * v1 - v2;
        v3 = lp - lpb; v1 = a1 * lpa + a2 * v3; v2 = lpb + a2 * lpa + a3 * v3;
        lpa = 2 * v1 - lpa; lpb = 2 * v2 - lpb; lo = v2;
        v3 = hp - hpb; v1 = a1 * hpa + a2 * v3; v2 = hpb + a2 * hpa + a3 * v3;
        hpa = 2 * v1 - hpa; hpb = 2 * v2 - hpb; hi = hp - kK * v1 - v2;
    }
    float stateMax() const
    {
        return dsp::maxf (dsp::maxf (dsp::maxf (std::fabs (s1a), std::fabs (s1b)), dsp::maxf (std::fabs (lpa), std::fabs (lpb))),
                          dsp::maxf (std::fabs (hpa), std::fabs (hpb)));
    }
    void flush()
    {
        float* s[6] = { &s1a, &s1b, &lpa, &lpb, &hpa, &hpb };
        for (float* p : s) if (std::fabs (*p) < dsp::kTiny) *p = 0.0f;
    }
};

class Unit final : public fx::Unit
{
public:
    void prepare (double sampleRate, int) override { fs = sampleRate; reset(); }
    void reset() override
    {
        xl.clear(); xr.clear();
        width.snap (widthTgt); hz.snap (hzTgt > 0.0f ? hzTgt : hz.cur); hz.eps = 0.01f;
        if (hz.cur > 0.0f) { xl.design (fs, hz.cur); xr.design (fs, hz.cur); }
        xo = xoTgt; xf = xo ? 1.0f : 0.0f;
        mono = monoTgt; gl.snap (glTgt); gr.snap (grTgt); mix.snap (mixTgt);
    }
    void setParam (int k, int value) override
    {
        if (k < 0 || k >= kParams || v[k] == value) return;
        v[k] = value;
        switch (k)
        {
            case Width:     setWidth ((float) value); break;
            case Freq:      setCrossoverHz (freqHz (value)); break;
            case MonoBelow: setMono (value != 0); break;
            case Balance:
            {
                const float b = value * 0.01f;
                glTgt = b > 0.0f ? 1.0f - b : 1.0f; grTgt = b < 0.0f ? 1.0f + b : 1.0f;
                gl.target = glTgt; gr.target = grTgt;
                break;
            }
            case Mix:       mixTgt = value * 0.01f; mix.target = mixTgt; break;
            default: break;
        }
    }
    // [master] continuous values for mix/MasterChain.h (audio thread, like setParam)
    void setWidth (float pct) { widthTgt = pct * 0.01f; width.target = widthTgt; }
    void setCrossoverHz (float f)                                     // 0 = OFF
    {
        hzTgt = f > 0.0f ? dsp::minf (dsp::maxf (f, 20.0f), 2000.0f) : 0.0f;
        xoTgt = hzTgt > 0.0f;
        if (xoTgt) { if (hz.cur <= 0.0f || ! xo) hz.snap (hzTgt); else hz.target = hzTgt; }
    }
    void setMono (bool on) { monoTgt = on ? 1.0f : 0.0f; }
    bool neutral() const
    {
        return ! xo && ! xoTgt && xf == 0.0f && width.cur == 1.0f && width.target == 1.0f && gl.cur == 1.0f && gl.target == 1.0f
               && gr.cur == 1.0f && gr.target == 1.0f;
    }

    bool resting() const                                              // [optaudio] silence in changes nothing any more
    {
        return xo == xoTgt && xf == (xo ? 1.0f : 0.0f) && mono == monoTgt && width.cur == width.target && gl.cur == gl.target && gr.cur == gr.target && mix.cur == mix.target
               && ((! xo && xf <= 0.0f) || dsp::maxf (xl.stateMax(), xr.stateMax()) == 0.0f);
    }

    void process (float* L, float* R, int n) override
    {
        if (n <= 0) return;
        if (xoTgt != xo)
        {   // OFF <-> ON: start the cross-fade (filters from silence when turning on; still running when an OFF fade
            // was under way)
            if (xoTgt) { if (xf <= 0.0f) { xl.clear(); xr.clear(); } xl.design (fs, hz.cur); xr.design (fs, hz.cur); }
            xo = xoTgt;
        }
        if (neutral()) { mix.snap (mix.target); mono = monoTgt; return; }   // bit-exact
        const bool split = xo || xf > 0.0f;
        if (dsp::silent (L, R, n) && (! split || dsp::maxf (xl.stateMax(), xr.stateMax()) < 1.0e-9f))
        {   // idle
            xl.clear(); xr.clear(); width.snap (width.target); gl.snap (gl.target); gr.snap (gr.target); mix.snap (mix.target);
            mono = monoTgt; xf = xo ? 1.0f : 0.0f;
            return;
        }
        const bool wetDry = mix.cur != 1.0f || mix.target != 1.0f;
        if (wetDry) { std::memcpy (dry[0], L, sizeof (float) * (size_t) n); std::memcpy (dry[1], R, sizeof (float) * (size_t) n); }
        const float inv = 1.0f / (float) n;
        const float w0 = width.cur, dw = (width.target - w0) * inv;
        const float xt = xo ? 1.0f : 0.0f, xs = 1.0f / (float) kXfade;
        const float monoStep = 64.0f / (float) (0.01 * fs) / 64.0f;      // ~10 ms full swing
        if (! split)
        {   // whole-band width
            int i = 0;
#if SP16_SIMD
            for (const float32x4_t half = vdupq_n_f32 (0.5f); i + 4 <= n; i += 4)
            {
                const float32x4_t l = vld1q_f32 (L + i), r = vld1q_f32 (R + i), w = simd::mla (vdupq_n_f32 (w0), vdupq_n_f32 (dw), simd::steps (i));
                const float32x4_t m = vmulq_f32 (half, vaddq_f32 (l, r)), s = vmulq_f32 (vmulq_f32 (half, vsubq_f32 (l, r)), w);
                vst1q_f32 (L + i, vaddq_f32 (m, s)); vst1q_f32 (R + i, vsubq_f32 (m, s));
            }
#endif
            for (; i < n; ++i)
            {
                const float w = w0 + dw * (float) (i + 1);
                const float m = 0.5f * (L[i] + R[i]), s = 0.5f * (L[i] - R[i]) * w;
                L[i] = m + s; R[i] = m - s;
            }
        }
        else
        {
            for (int s0 = 0; s0 < n; s0 += dsp::kSub)
            {
                const int m = n - s0 < dsp::kSub ? n - s0 : dsp::kSub;
                if (hz.step()) { xl.design (fs, hz.cur); xr.design (fs, hz.cur); }
#if SP16_SIMD
                if (m % 4 == 0 && xf == xt && xf >= 1.0f && mono == monoTgt) { split4 (L + s0, R + s0, m, w0, dw, s0); continue; }
#endif
                for (int j = 0; j < m; ++j)
                {
                    const int i = s0 + j;
                    if (xf != xt) xf = xt > xf ? dsp::minf (xt, xf + xs) : dsp::maxf (xt, xf - xs);
                    const float w = w0 + dw * (float) (i + 1), f = xf;
                    mono += mono < monoTgt ? dsp::minf (monoStep, monoTgt - mono) : mono > monoTgt ? -dsp::minf (monoStep, mono - monoTgt) : 0.0f;
                    float ll, lh, rl, rh;
                    xl.tick (L[i], ll, lh); xr.tick (R[i], rl, rh);
                    if (mono > 0.0f) { const float lm = 0.5f * (ll + rl); ll += (lm - ll) * mono; rl += (lm - rl) * mono; }
                    const float hm = 0.5f * (lh + rh), hs = 0.5f * (lh - rh) * w;
                    const float sl = ll + hm + hs, sr = rl + hm - hs;
                    if (f >= 1.0f) { L[i] = sl; R[i] = sr; }
                    else
                    {   // cross-fade with the whole-band result
                        const float fm = 0.5f * (L[i] + R[i]), fsd = 0.5f * (L[i] - R[i]) * w;
                        L[i] = fm + fsd + (sl - fm - fsd) * f; R[i] = fm - fsd + (sr - fm + fsd) * f;
                    }
                }
            }
            xl.flush(); xr.flush();
            if (! xo && xf <= 0.0f) { xl.clear(); xr.clear(); }
        }
        if (! xo && xf <= 0.0f) mono = monoTgt;                            // nothing to ramp without the split
        width.cur = width.target;
        if (gl.cur != 1.0f || gl.target != 1.0f || gr.cur != 1.0f || gr.target != 1.0f)
        {
            const float l0 = gl.cur, dl = (gl.target - l0) * inv, r0 = gr.cur, dr = (gr.target - r0) * inv;
            int i = 0;
#if SP16_SIMD
            for (; i + 4 <= n; i += 4)
            {
                const float32x4_t k = simd::steps (i);
                vst1q_f32 (L + i, vmulq_f32 (vld1q_f32 (L + i), simd::mla (vdupq_n_f32 (l0), vdupq_n_f32 (dl), k))); vst1q_f32 (R + i, vmulq_f32 (vld1q_f32 (R + i), simd::mla (vdupq_n_f32 (r0), vdupq_n_f32 (dr), k)));
            }
#endif
            for (; i < n; ++i) { L[i] *= l0 + dl * (float) (i + 1); R[i] *= r0 + dr * (float) (i + 1); }
            gl.cur = gl.target; gr.cur = gr.target;
        }
        if (wetDry)
        {
            const float d = (mix.target - mix.cur) * inv;
            float a = mix.cur;
            dsp::mixRamp (L, R, dry[0], dry[1], a, d, n);
            mix.cur = mix.target;
        }
    }

private:
#if SP16_SIMD
    // [optdsp] the split and the width with nothing cross-fading, m = a multiple of 4: the two channels' filters side by
    // side, the second stage's four (low, high of each) in one register
    void split4 (float* L, float* R, int m, float w0, float dw, int s0)
    {
        float lo[2][dsp::kSub], hi[2][dsp::kSub];
        {
            float32x2_t s1a = simd::pair (xl.s1a, xr.s1a), s1b = simd::pair (xl.s1b, xr.s1b);
            float32x4_t a = vcombine_f32 (simd::pair (xl.lpa, xr.lpa), simd::pair (xl.hpa, xr.hpa)), b = vcombine_f32 (simd::pair (xl.lpb, xr.lpb), simd::pair (xl.hpb, xr.hpb));
            const float32x2_t A1 = vdup_n_f32 (xl.a1), A2 = vdup_n_f32 (xl.a2), A3 = vdup_n_f32 (xl.a3), K = vdup_n_f32 (Lr4::kK);
            for (int j = 0; j < m; ++j)
            {
                const float32x2_t x = vld1_lane_f32 (R + j, vld1_dup_f32 (L + j), 1);
                const float32x2_t v3 = vsub_f32 (x, s1b), v1 = vadd_f32 (vmul_f32 (A1, s1a), vmul_f32 (A2, v3)), v2 = vadd_f32 (vadd_f32 (s1b, vmul_f32 (A2, s1a)), vmul_f32 (A3, v3));
                s1a = vsub_f32 (vadd_f32 (v1, v1), s1a); s1b = vsub_f32 (vadd_f32 (v2, v2), s1b);
                const float32x2_t h = vsub_f32 (vsub_f32 (x, vmul_f32 (K, v1)), v2);
                const float32x4_t y = vcombine_f32 (v2, h);
                const float32x4_t w3 = vsubq_f32 (y, b), w1 = vaddq_f32 (vmulq_lane_f32 (a, A1, 0), vmulq_lane_f32 (w3, A2, 0)), w2 = vaddq_f32 (vaddq_f32 (b, vmulq_lane_f32 (a, A2, 0)), vmulq_lane_f32 (w3, A3, 0));
                a = vsubq_f32 (vaddq_f32 (w1, w1), a); b = vsubq_f32 (vaddq_f32 (w2, w2), b);
                const float32x2_t l = vget_low_f32 (w2), g = vsub_f32 (vsub_f32 (h, vmul_f32 (K, vget_high_f32 (w1))), vget_high_f32 (w2));
                vst1_lane_f32 (lo[0] + j, l, 0); vst1_lane_f32 (lo[1] + j, l, 1); vst1_lane_f32 (hi[0] + j, g, 0); vst1_lane_f32 (hi[1] + j, g, 1);
            }
            simd::unpair (s1a, xl.s1a, xr.s1a); simd::unpair (s1b, xl.s1b, xr.s1b);
            simd::unpair (vget_low_f32 (a), xl.lpa, xr.lpa); simd::unpair (vget_high_f32 (a), xl.hpa, xr.hpa); simd::unpair (vget_low_f32 (b), xl.lpb, xr.lpb); simd::unpair (vget_high_f32 (b), xl.hpb, xr.hpb);
        }
        const float32x4_t half = vdupq_n_f32 (0.5f), mo = vdupq_n_f32 (mono);
        for (int j = 0; j < m; j += 4)
        {
            float32x4_t ll = vld1q_f32 (lo[0] + j), rl = vld1q_f32 (lo[1] + j); const float32x4_t lh = vld1q_f32 (hi[0] + j), rh = vld1q_f32 (hi[1] + j);
            const float32x4_t w = simd::mla (vdupq_n_f32 (w0), vdupq_n_f32 (dw), simd::steps (s0 + j));
            if (mono > 0.0f) { const float32x4_t c = vmulq_f32 (half, vaddq_f32 (ll, rl)); ll = simd::mla (ll, vsubq_f32 (c, ll), mo); rl = simd::mla (rl, vsubq_f32 (c, rl), mo); }
            const float32x4_t hm = vmulq_f32 (half, vaddq_f32 (lh, rh)), hs = vmulq_f32 (vmulq_f32 (half, vsubq_f32 (lh, rh)), w);
            vst1q_f32 (L + j, vaddq_f32 (vaddq_f32 (ll, hm), hs)); vst1q_f32 (R + j, vsubq_f32 (vaddq_f32 (rl, hm), hs));
        }
    }
#endif
    static constexpr int kXfade = 64;                                     // OFF <-> ON cross-fade (samples)
    double fs = 44100.0;
    int v[kParams] { 100, 0, 0, 0, 100 };
    float widthTgt = 1.0f, hzTgt = 0.0f, glTgt = 1.0f, grTgt = 1.0f, mixTgt = 1.0f, monoTgt = 0.0f, mono = 0.0f, xf = 0.0f;
    bool xo = false, xoTgt = false;
    dsp::GainRamp width, gl, gr, mix;                                     // cur / target only
    dsp::Glide hz;
    Lr4 xl, xr;
    float dry[2][256] {};
};

inline void format (char* o, int k, int val, const int*, double)
{
    switch (k)
    {
        case Width:     std::snprintf (o, 16, "%d%%", val); break;
        case Freq:      if (val <= 0) std::snprintf (o, 16, "OFF"); else std::snprintf (o, 16, "%dHz", (int) std::lround (freqHz (val))); break;
        case MonoBelow: std::snprintf (o, 16, "%s", val ? "ON" : "OFF"); break;
        case Balance:   if (val == 0) std::snprintf (o, 16, "C"); else std::snprintf (o, 16, "%s%d", val < 0 ? "L" : "R", val < 0 ? -val : val); break;
        default:        std::snprintf (o, 16, "%d", val); break;
    }
}

inline const TypeInfo& type()
{
    static const TypeInfo t { "Sp16Imager", "IMAGER", kParams, {
        { "WIDTH", 0, 200, 100, "" }, { "FREQUENCY", 0, 100, 0, "" }, { "MONO BELOW", 0, 1, 0, "" },
        { "BALANCE", -100, 100, 0, "" }, { "MIX RATIO", 0, 100, 100, "" } },
        [] () -> fx::Unit* { return new Unit(); } };
    return t;
}

inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.type = &type();
        x.uid = 7;                                      // NEVER change: LFO ids 616..651 (fx/FxDef.h)
        x.abbr = "IMG";
        const char* pa[kParams] = { "WID", "FREQ", "MONO", "BAL", "MIX" };
        for (int k = 0; k < kParams; ++k) x.pabbr[k] = pa[k];
        x.lfoMask = (1u << Width) | (1u << Freq) | (1u << Balance) | (1u << Mix);   // MONO BELOW is a switch
        x.format = format;
        return x;
    }();
    return d;
}
}}}

SP16_REGISTER_FX (Imager, fx::ours::imager::def());
