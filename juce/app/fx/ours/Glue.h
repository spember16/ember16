// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [master] GLUE (ours, one-file effect, uid 4): an SSL-style stereo-linked bus compressor. Also the first stage of the
// MASTER page's chain (mix/MasterChain.h drives it through the public set*() methods below).
//   knobs 1-6: THRESHOLD (-40.0 .. 0.0 dB) | RATIO (1.5 / 2 / 4 / 10 : 1) | ATTACK (0.1 / 0.3 / 1 / 3 / 10 / 30 ms) |
//              RELEASE (0.1 / 0.3 / 0.6 / 1.2 s / AUTO) | MAKEUP (0 .. +20.0 dB) | MIX RATIO (0 .. 100, parallel).
// Laws:
//   detector  x = max(|L|, |R|) (stereo-linked peak), a level follower in the linear domain: rises with ATTACK, falls with
//             RELEASE. AUTO release = two followers, env = max(fast, slow): fast falls in 0.1 s; slow rises 8x slower
//             than ATTACK (at least 40 ms) and falls in 1.2 s. A short hit charges only the fast one (quick recovery);
//             a sustained loud passage charges the slow one too (slow recovery, no pumping): program-dependent release.
//   gain      every 8 samples: over = dB(env) - THRESHOLD; GR = 0 for over <= 0 (exact: no knee below the threshold),
//             (1 - 1/R) * over^2 / (2 * 3 dB) inside a 3 dB knee ABOVE the threshold, (1 - 1/R) * (over - 1.5) above it;
//             gain = 10^((MAKEUP - GR) / 20), ramped linearly over the 8 samples (no zipper).
//   THRESHOLD and MAKEUP glide (fx/FxDsp.h Glide per 8 samples), MIX ramps per block: dry + (wet - dry) * MIX.
// Neutral: while the follower stays below the threshold GR is exactly 0; with MAKEUP 0 and MIX 100 the gain stage is
// skipped, so a signal that never crosses the threshold passes bit-exact (defaults: THRESHOLD 0 dB, i.e. anything
// below 0 dBFS). meters(): in / out peaks and the GR of the last block (dB <= 0).
// Idle early-out: silent input and the followers gone. Tree: "Sp16Glue"; stock 1.60 shows NONE and passes audio.
#pragma once
#include <cstdio>
#include "../FxDef.h"
#include "../FxDsp.h"

namespace fx { namespace ours { namespace glue {

enum { Threshold, Ratio, Attack, Release, Makeup, Mix, kParams };
constexpr int kCtl = 8;
constexpr float kRatios[4] = { 1.5f, 2.0f, 4.0f, 10.0f };
constexpr float kAttackMs[6] = { 0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f };
constexpr float kReleaseS[4] = { 0.1f, 0.3f, 0.6f, 1.2f };
constexpr int kAuto = 4;
constexpr float kKneeDb = 3.0f;

class Unit final : public fx::Unit
{
public:
    void prepare (double sampleRate, int) override { fs = (float) sampleRate; times(); reset(); }
    void reset() override
    {
        envF = envS = 0.0f; g = 1.0f; grLast = 0.0f;
        thr.snap (thrTarget); thr.eps = 1.0e-4f; mk.snap (mkTarget); mk.eps = 1.0e-4f;
        mix.snap (v[Mix] * 0.01f);
    }
    void setParam (int k, int value) override
    {
        if (k < 0 || k >= kParams || v[k] == value) return;
        v[k] = value;
        switch (k)
        {
            case Threshold: setThresholdDb (value * 0.1f); break;
            case Ratio:     setRatio (kRatios[clampi (value, 0, 3)]); break;
            case Attack:    setAttackMs (kAttackMs[clampi (value, 0, 5)]); break;
            case Release:   times(); break;
            case Makeup:    setMakeupDb (value * 0.1f); break;
            case Mix:       mix.target = value * 0.01f; break;
            default: break;
        }
    }
    // [master] continuous values for mix/MasterChain.h (audio thread, like setParam)
    void setThresholdDb (float db) { thrTarget = db; thr.target = db; }
    void setRatio (float r) { ratio = r < 1.0f ? 1.0f : r; slope = 1.0f - 1.0f / ratio; }
    void setAttackMs (float ms) { attackMs = ms; times(); }
    void setMakeupDb (float db) { mkTarget = db; mk.target = db; }
    float grDb() const { return grLast; }                              // GR of the last block, dB <= 0
    // nothing to do: no GR now or pending, makeup 0, MIX 100 (the stage may be skipped)
    bool neutral() const { return g == 1.0f && envF == 0.0f && envS == 0.0f && mk.cur == 0.0f && ! mk.moving() && mix.cur == 1.0f && mix.target == 1.0f; }

    // [optaudio] silence in changes nothing any more (process()'s idle branch has run)
    bool resting() const { return envF == 0.0f && envS == 0.0f && g == 1.0f && thr.cur == thr.target && mk.cur == mk.target && mix.cur == mix.target && inPk == 0.0f; }

    void process (float* L, float* R, int n) override
    {
        const float pin = simd::peak (L, R, n);
        inPk = pin;
        if (pin == 0.0f && envF < 1.0e-9f && envS < 1.0e-9f)
        {   // idle
            envF = envS = 0.0f; g = 1.0f; grLast = 0.0f; thr.snap (thr.target); mk.snap (mk.target); mix.snap (mix.target);
            outPk = 0.0f;
            return;
        }
        const bool wetDry = mix.cur != 1.0f || mix.target != 1.0f;
        if (wetDry) { std::memcpy (dry[0], L, sizeof (float) * (size_t) n); std::memcpy (dry[1], R, sizeof (float) * (size_t) n); }
        const bool autoRel = v[Release] >= kAuto;
        float grMax = 0.0f;
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = n - s < kCtl ? n - s : kCtl;
            float* l = L + s; float* r = R + s;
            float eF = envF, eS = envS;
            int i = 0;
#if SP16_SIMD
            if (m == kCtl)
            {   // [optdsp] both envelopes side by side; levels are >= 0, so they compare as integers
                float x[kCtl]; for (int k = 0; k < kCtl; k += 4) vst1q_f32 (x + k, vmaxq_f32 (vabsq_f32 (vld1q_f32 (l + k)), vabsq_f32 (vld1q_f32 (r + k))));
                float32x2_t e = simd::pair (eF, eS); const float32x2_t up = simd::pair (aAtt, aSlow), down = simd::pair (rFast, rSlow);
                for (; i < m; ++i)
                {
                    const float32x2_t v = vld1_dup_f32 (x + i);
                    e = vadd_f32 (e, vmul_f32 (vbsl_f32 (vcgt_s32 (vreinterpret_s32_f32 (v), vreinterpret_s32_f32 (e)), up, down), vsub_f32 (v, e)));
                }
                float unused; simd::unpair (e, eF, unused); if (autoRel) eS = unused;
            }
#endif
            for (; i < m; ++i)
            {
                const float x = dsp::maxf (std::fabs (l[i]), std::fabs (r[i]));
                eF += (x > eF ? aAtt : rFast) * (x - eF);
                if (autoRel) eS += (x > eS ? aSlow : rSlow) * (x - eS);
            }
            envF = eF < dsp::kTiny ? 0.0f : eF; envS = autoRel ? (eS < dsp::kTiny ? 0.0f : eS) : 0.0f;
            thr.step(); mk.step();
            const float env = dsp::maxf (envF, envS);
            float gr = 0.0f;
            if (thr.cur != belowAt) { belowAt = thr.cur; below = dsp::dbToGain (thr.cur - 0.001f); }     // [optdsp] clearly under the threshold: no logarithm
            if (env > 0.0f && ! (env < below))
            {
                const float over = 20.0f * std::log10 (env) - thr.cur;
                if (over > 0.0f) gr = over < kKneeDb ? slope * over * over / (2.0f * kKneeDb) : slope * (over - 0.5f * kKneeDb);
            }
            grMax = dsp::maxf (grMax, gr);
            const float db = mk.cur - gr;
            if (db != gainAt) { gainAt = db; gainIs = db == 0.0f ? 1.0f : dsp::dbToGain (db); }
            const float gt = gainIs;
            if (gt == 1.0f && g == 1.0f) continue;                       // unity: untouched (bit-exact)
            const float d = (gt - g) / (float) m;
            dsp::rampPair (l, r, g, d, m);
            g = gt;
        }
        grLast = -grMax;
        if (wetDry)
        {
            const float d = (mix.target - mix.cur) / (float) n;
            float w = mix.cur;
            dsp::mixRamp (L, R, dry[0], dry[1], w, d, n);
            mix.cur = std::fabs (mix.target - w) < 1.0e-6f ? mix.target : w;
        }
        outPk = simd::peak (L, R, n);
    }
    bool meters (float* inLR, float& grDb, float* outLR) override
    {
        inLR[0] = inLR[1] = inPk; outLR[0] = outLR[1] = outPk; grDb = grLast;
        return true;
    }

private:
    float fs = 44100.0f;
    int v[kParams] { 0, 1, 5, kAuto, 0, 100 };
    float thrTarget = 0.0f, mkTarget = 0.0f, ratio = 2.0f, slope = 0.5f, attackMs = 30.0f;
    float envF = 0, envS = 0, g = 1.0f, grLast = 0.0f, inPk = 0.0f, outPk = 0.0f;
    float aAtt = 0, aSlow = 0, rFast = 0, rSlow = 0;
    dsp::Glide thr, mk;
    float belowAt = 1.0e9f, below = 0.0f, gainAt = 0.0f, gainIs = 1.0f;
    dsp::GainRamp mix;                                                   // (cur / target only: the mix law is above)
    float dry[2][256] {};

    static int clampi (int x, int a, int b) { return x < a ? a : x > b ? b : x; }
    static float coef (float ms, float fs) { return 1.0f - std::exp (-1.0f / (ms * 0.001f * fs)); }
    void times()
    {
        aAtt = coef (attackMs, fs);
        aSlow = coef (dsp::maxf (attackMs * 8.0f, 40.0f), fs);
        rSlow = coef (1200.0f, fs);
        rFast = v[Release] >= kAuto ? coef (100.0f, fs) : coef (kReleaseS[clampi (v[Release], 0, 3)] * 1000.0f, fs);
    }
};

inline void format (char* o, int k, int val, const int*, double)
{
    switch (k)
    {
        case Threshold: std::snprintf (o, 16, "%.1fdB", val * 0.1); break;
        case Ratio:     std::snprintf (o, 16, "%s:1", val <= 0 ? "1.5" : val == 1 ? "2" : val == 2 ? "4" : "10"); break;
        case Attack:    if (val < 2) std::snprintf (o, 16, "%.1fms", kAttackMs[val < 0 ? 0 : val]); else std::snprintf (o, 16, "%dms", (int) kAttackMs[val > 5 ? 5 : val]); break;
        case Release:   if (val >= kAuto) std::snprintf (o, 16, "AUTO"); else std::snprintf (o, 16, "%.1fs", kReleaseS[val < 0 ? 0 : val]); break;
        case Makeup:    std::snprintf (o, 16, val == 0 ? "0.0dB" : "+%.1fdB", val * 0.1); break;
        default:        std::snprintf (o, 16, "%d", val); break;
    }
}

inline const TypeInfo& type()
{
    static const TypeInfo t { "Sp16Glue", "GLUE", kParams, {
        { "THRESHOLD", -400, 0, 0, "" }, { "RATIO", 0, 3, 1, "" }, { "ATTACK", 0, 5, 5, "" },
        { "RELEASE", 0, kAuto, kAuto, "" }, { "MAKEUP", 0, 200, 0, "" }, { "MIX RATIO", 0, 100, 100, "" } },
        [] () -> fx::Unit* { return new Unit(); } };
    return t;
}

inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.type = &type();
        x.uid = 4;                                      // NEVER change: LFO ids 508..543 (fx/FxDef.h)
        x.abbr = "GLU";
        const char* pa[kParams] = { "THR", "RAT", "ATK", "REL", "MKUP", "MIX" };
        for (int k = 0; k < kParams; ++k) x.pabbr[k] = pa[k];
        x.lfoMask = (1u << Threshold) | (1u << Makeup) | (1u << Mix);   // RATIO / ATTACK / RELEASE are steps
        x.format = format;
        return x;
    }();
    return d;
}
}}}

SP16_REGISTER_FX (Glue, fx::ours::glue::def());
