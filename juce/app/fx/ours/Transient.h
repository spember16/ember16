// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] TRANSIENT (ours, one-file effect, uid 3): transient shaper for drums.
//   knobs 1-6: ATTACK (-100..100) | SUSTAIN (-100..100) | SPEED (0..100, detector time) | OUTPUT GAIN (+-15 dB) |
//              MIX RATIO (0..100) | CLIP (OFF / ON: soft clip after the output gain).  No SHIFT layer.
// Level independent (envelope-difference design, no threshold): one stereo-linked detector max(|L|,|R|), peak-held
// for 12 ms (a steady tone or noise reads flat: ATTACK +-100 moves a steady 150 Hz sine 0.00 dB, noise 0.3 dB), feeds three
// one-pole envelopes:  e1 fast attack / short release,  e2 slow attack / short release,  e3 fast attack / long release.
//   attack amount  = dB(e1 / e2)  (>= 0 while the level rises: the onset)
//   sustain amount = dB(e3 / e1)  (>= 0 while the level falls: the body / tail)
//   gain dB = ATTACK/100 * attack amount + 1.5 * SUSTAIN/100 * sustain amount, limited to +-24 dB, computed every 8
//   samples and ramped linearly in between (no zipper). Ratios do not depend on the input level.
// SPEED: slow attack Ts = 30 ms * 10^(-SPEED/100) (30 .. 3 ms; 50 -> 9.5 ms), short release 2 Ts + 5 ms, long
// release 8x that. At ATTACK 0 / SUSTAIN 0, OUTPUT 0 dB, MIX 100, CLIP OFF the effect is bit-exact pass-through
// (the gain stage is skipped), so nothing pumps at the defaults. Idle early-out: silent input + envelopes gone.
// Tree: "Sp16Transient" (six pairs); stock 1.60 shows NONE and passes audio through.
#pragma once
#include <cstdio>
#include "../FxDef.h"
#include "../FxDsp.h"

namespace fx { namespace ours { namespace transient {

enum { Attack, Sustain, Speed, Output, Mix, Clip, kParams };
constexpr int kCtl = 8;                                    // gain computed every 8 samples

class Unit final : public fx::Unit
{
public:
    void prepare (double sampleRate, int) override { fs = (float) sampleRate; times(); reset(); }
    void reset() override
    {
        e1 = e2 = e3 = pk = 0.0f; hold = 0; g = 1.0f;
        out.snap (outTarget()); mix.snap (v[Mix] * 0.01f);
    }
    void setParam (int k, int value) override
    {
        if (k < 0 || k >= kParams || v[k] == value) return;
        v[k] = value;
        if (k == Speed) times();
        else if (k == Output) out.target = outTarget();
        else if (k == Mix) mix.target = value * 0.01f;
    }
    void process (float* L, float* R, int n) override
    {
        if (dsp::silent (L, R, n) && pk < 1.0e-9f && e1 < 1.0e-9f && e2 < 1.0e-9f && e3 < 1.0e-9f)
        {   // idle: nothing left to shape
            e1 = e2 = e3 = pk = 0.0f; hold = 0; g = 1.0f; out.snap (out.target); mix.snap (mix.target);
            return;
        }
        const float ka = v[Attack] * 0.01f, ks = v[Sustain] * 0.01f;
        const bool shape = ka != 0.0f || ks != 0.0f || g != 1.0f;
        const bool wetDry = mix.cur != 1.0f || mix.target != 1.0f;
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = n - s < kCtl ? n - s : kCtl;
            float* l = L + s; float* r = R + s;
            int i = 0;
#if SP16_SIMD
            if (m == kCtl)
            {   // [optdsp] the peak hold, then the three followers side by side (levels >= 0: they compare as integers)
                float x[kCtl]; for (int k = 0; k < kCtl; k += 4) vst1q_f32 (x + k, vmaxq_f32 (vabsq_f32 (vld1q_f32 (l + k)), vabsq_f32 (vld1q_f32 (r + k))));
                for (int k = 0; k < kCtl; ++k)
                {
                    const float in = x[k];
                    if (in >= pk) { pk = in; hold = holdN; }
                    else if (hold > 0) --hold;
                    else pk += rShort * (in - pk);
                    x[k] = pk;
                }
                const float up[4] = { aFast, aSlow, aFast, 0 }, down[4] = { rShort, rShort, rLong, 0 }, e0[4] = { e1, e2, e3, 0 };
                float32x4_t e = vld1q_f32 (e0); const float32x4_t u = vld1q_f32 (up), d = vld1q_f32 (down);
                for (; i < m; ++i)
                {
                    const float32x4_t v = vld1q_dup_f32 (x + i);
                    e = vaddq_f32 (e, vmulq_f32 (vbslq_f32 (vcgtq_s32 (vreinterpretq_s32_f32 (v), vreinterpretq_s32_f32 (e)), u, d), vsubq_f32 (v, e)));
                }
                float o[4]; vst1q_f32 (o, e); e1 = o[0]; e2 = o[1]; e3 = o[2];
            }
#endif
            for (; i < m; ++i)                                            // detector
            {
                const float in = dsp::maxf (std::fabs (l[i]), std::fabs (r[i]));
                // peak hold (12 ms, then the short release): a steady tone / noise floor gives a flat detector, so
                // only real level changes count as attack or sustain (raw |x| ripple leaked 2-6 dB into steady sounds)
                if (in >= pk) { pk = in; hold = holdN; }
                else if (hold > 0) --hold;
                else pk += rShort * (in - pk);
                const float x = pk;
                e1 += (x > e1 ? aFast : rShort) * (x - e1);
                e2 += (x > e2 ? aSlow : rShort) * (x - e2);
                e3 += (x > e3 ? aFast : rLong) * (x - e3);
            }
            if (! shape) continue;
            float gt = 1.0f;
            if (ka != 0.0f || ks != 0.0f)
            {
                const float eps = 1.0e-7f;
                // [optdsp] a ratio <= 1 gives <= 0 dB, which counts as 0 below: no logarithm
                const float ra = (e1 + eps) / (e2 + eps), rs = (e3 + eps) / (e1 + eps);
                const float atk = ka != 0.0f && ra > 1.0f ? 20.0f * std::log10 (ra) : 0.0f, sus = ks != 0.0f && rs > 1.0f ? 20.0f * std::log10 (rs) : 0.0f;
                float db = ka * dsp::maxf (atk, 0.0f) + ks * 1.5f * dsp::maxf (sus, 0.0f);   // sustain x1.5: tails differ by fewer dB than onsets
                db = db > 24.0f ? 24.0f : db < -24.0f ? -24.0f : db;
                gt = db == 0.0f ? 1.0f : dsp::dbToGain (db);
            }
            float* dl = dry[0] + s; float* dr = dry[1] + s;
            if (wetDry) { std::memcpy (dl, l, sizeof (float) * (size_t) m); std::memcpy (dr, r, sizeof (float) * (size_t) m); }
            const float d = (gt - g) / (float) m;
            dsp::rampPair (l, r, g, d, m);
            g = gt;
        }
        if (wetDry && ! shape) { std::memcpy (dry[0], L, sizeof (float) * (size_t) n); std::memcpy (dry[1], R, sizeof (float) * (size_t) n); }
        out.apply (L, R, n);
        if (wetDry)
        {   // MIX: dry + (wet - dry) * mix, mix ramped over the block
            const float d = (mix.target - mix.cur) / (float) n;
            float w = mix.cur;
            dsp::mixRamp (L, R, dry[0], dry[1], w, d, n);
            mix.cur = std::fabs (mix.target - w) < 1.0e-6f ? mix.target : w;
        }
        if (v[Clip] != 0)
            for (int i = 0; i < n; ++i) { L[i] = soft (L[i]); R[i] = soft (R[i]); }
        if (e1 < dsp::kTiny) e1 = 0.0f;
        if (e2 < dsp::kTiny) e2 = 0.0f;
        if (e3 < dsp::kTiny) e3 = 0.0f;
        if (pk < dsp::kTiny) pk = 0.0f;
    }
    float envFast() const { return e1; }                                // tests

private:
    float fs = 44100.0f;
    int v[kParams] { 0, 0, 50, 0, 100, 0 };
    float e1 = 0, e2 = 0, e3 = 0, g = 1.0f, pk = 0;
    int hold = 0, holdN = 529;
    float aFast = 0, aSlow = 0, rShort = 0, rLong = 0;
    dsp::GainRamp out;
    dsp::GainRamp mix;                                                   // (cur/target only: the mix law is above)
    float dry[2][256] {};                                                // fx::kHostMaxBlock

    static float coef (float ms, float fs) { return 1.0f - std::exp (-1.0f / (ms * 0.001f * fs)); }
    void times()
    {
        const float ts = 30.0f * std::pow (10.0f, -v[Speed] * 0.01f), rs = 2.0f * ts + 5.0f;
        holdN = (int) (0.012f * fs);
        aFast = coef (0.2f, fs); aSlow = coef (ts, fs); rShort = coef (rs, fs); rLong = coef (8.0f * rs, fs);
    }
    float outTarget() const { return v[Output] == 0 ? 1.0f : dsp::dbToGain (v[Output] * 0.1f); }
    static float soft (float x)                                          // rational tanh-like, |y| <= 1
    {
        if (x > 3.0f) return 1.0f;
        if (x < -3.0f) return -1.0f;
        const float x2 = x * x;
        return x * (27.0f + x2) / (27.0f + 9.0f * x2);
    }
};

inline void format (char* o, int k, int val, const int*, double)
{
    switch (k)
    {
        case Attack: case Sustain: std::snprintf (o, 16, val > 0 ? "+%d" : "%d", val); break;
        case Output: if (val == 0) std::snprintf (o, 16, "0.0dB"); else std::snprintf (o, 16, "%+.1fdB", val * 0.1); break;
        case Clip:   std::snprintf (o, 16, "%s", val ? "ON" : "OFF"); break;
        default:     std::snprintf (o, 16, "%d", val); break;
    }
}

inline const TypeInfo& type()
{
    static const TypeInfo t { "Sp16Transient", "TRANSIENT", kParams, {
        { "ATTACK", -100, 100, 0, "" }, { "SUSTAIN", -100, 100, 0, "" }, { "SPEED", 0, 100, 50, "" },
        { "OUTPUT GAIN", -150, 150, 0, "" }, { "MIX RATIO", 0, 100, 100, "" }, { "CLIP", 0, 1, 0, "" } },
        [] () -> fx::Unit* { return new Unit(); } };
    return t;
}

inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.type = &type();
        x.uid = 3;                                      // NEVER change: LFO ids 472..507 (fx/FxDef.h)
        x.abbr = "TRN";
        const char* pa[kParams] = { "ATK", "SUS", "SPD", "OUT", "MIX", "CLIP" };
        for (int k = 0; k < kParams; ++k) x.pabbr[k] = pa[k];
        x.lfoMask = 0x1f;                               // CLIP (an on/off switch) is no modulation destination
        x.format = format;
        return x;
    }();
    return d;
}
}}}

SP16_REGISTER_FX (Transient, fx::ours::transient::def());
