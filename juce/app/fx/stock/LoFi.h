// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
//   REDUCTION  slot 1: hold rate = 44.1 Hz * 1000^n (44.1 Hz .. 44.1 kHz), sample & hold of sr/rate frames
//   CUT OFF    slot 3: 20 Hz * 1000^n; RESONANCE slot 4: Q 0.2 + 9.8n; FILTER TYPE bType1 (LP/HP/BP/Off),
//   POSITION   bType2 (Pre/Post)
// Ours vs stock: same chain; stereo-linked S&H, ramped preamp and mix (no zipper on knob moves / step locks).
// [lofidust] ours: DUST / NOISE / TONE (params 8..10, SHIFT knobs + the TEXTURE box), LoFiTexture.h, between PREAMP and
// crusher: NOISE (LoFiVoice, made of the sound itself), then DUST (LoFiDust); in POSITION PRE (the filter sits before the
// preamp) DUST gets the same filter of its own, so the filter shapes it either way. DUST = NOISE = 0: not one operation
// differs from before (tools/lofidust_test.cpp).
#pragma once
#include "StockDsp.h"
#include "LoFiTexture.h"

namespace fx::stock
{
inline const int kLoFiBits[18] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 24, 32 };

class LoFiUnit : public StockUnit
{
public:
    explicit LoFiUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; dust.prepare (sampleRate); voice.prepare (sampleRate); reset(); }
    // [lofidust]
    uint32_t generators() const override { return 1u << kDust; }                  // (NOISE only changes what is there)
    void setRunning (bool on) override { dust.setRunning (on); }
    void setSeed (uint32_t s) override { dust.setSeed (s); voice.setSeed (s); }
    void setParam (int k, int v) override
    {
        if (k < kDust) { StockUnit::setParam (k, v); return; }
        if (k >= info.numParams) return;
        v = std::clamp (v, info.params[k].minValue, info.params[k].maxValue);
        if (raw[k] == v) return;
        raw[k] = v; norm[k] = normOf (info.params[k], v);
        dust.setAmount (norm[kDust], norm[kTone]); voice.setAmount (norm[kNoise], norm[kTone]);
    }
    void reset() override { dust.reset(); voice.reset(); texFilt.reset(); airFilt.reset(); filt.reset(); acc = 0; holdL = holdR = 0; dirty = true; first = true; quiet = false; }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        const bool texture = dust.active(), airy = voice.active();            // [lofidust] both false = everything below as before
        const bool z = allZero (l, r, n);                                   // [opt] idle early-out (StockDsp.h)
        if (quiet && z && ! (texture && dust.awake()))
        {
            if (airy) { voice.rest(); airFilt.reset(); }                                           // [lofidust]
            FX_OPT_IDLE();   // the hold clock and the ramps keep running (the held value stays below kQuietState)
            for (int s = 0; s < n; s += kCtl)
            {
                const int m = std::min (kCtl, n - s);
                pre.set (preGain); pre.end();
                for (int i = 0; i < m; ++i) { if (acc < 1.0f) acc += holdStep; acc -= 1.0f; }
                mix.set (norm[5]); mix.end();
            }
            return;
        }
        float dryL[kCtl], dryR[kCtl], tl[kCtl], tr[kCtl];
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            float* L = l + s; float* R = r + s;
            std::memcpy (dryL, L, sizeof (float) * m); std::memcpy (dryR, R, sizeof (float) * m);
            const bool tx = texture && addDust (dryL, dryR, tl, tr, m);     // [lofidust]
            if (filterOn && ! post) filt.process (L, R, m);
            if (airy) { air (L, R, m); if (tx) crushHold<true, false> (L, R, tl, tr, m); else crushHold<false, false> (L, R, tl, tr, m); }
            else if (tx) crushHold<true, true> (L, R, tl, tr, m); else crushHold<false, true> (L, R, tl, tr, m);
            if (filterOn && post) filt.process (L, R, m);
            mix.set (norm[5]); mix.begin (m);
            int i = 0;
#if SP16_SIMD
            float wv[kCtl]; mix.run (wv, m);
            for (const float32x4_t one = vdupq_n_f32 (1.0f); i + 4 <= m; i += 4)
            {
                const float32x4_t w = vld1q_f32 (wv + i), u = vsubq_f32 (one, w);
                vst1q_f32 (L + i, vaddq_f32 (vmulq_f32 (vld1q_f32 (dryL + i), u), vmulq_f32 (w, vld1q_f32 (L + i)))); vst1q_f32 (R + i, vaddq_f32 (vmulq_f32 (vld1q_f32 (dryR + i), u), vmulq_f32 (w, vld1q_f32 (R + i))));
            }
            for (; i < m; ++i) { const float w = wv[i]; L[i] = dryL[i] * (1 - w) + w * L[i]; R[i] = dryR[i] * (1 - w) + w * R[i]; }
#endif
            for (; i < m; ++i) { const float w = mix.next(); L[i] = dryL[i] * (1 - w) + w * L[i]; R[i] = dryR[i] * (1 - w) + w * R[i]; }
            mix.end();
        }
        if (texture && ! dust.sounding()) texFilt.reset();                   // [lofidust]
        quiet = z && absMax (holdL, holdR) < kQuietState && (! filterOn || biquadQuiet (filt)) && (! airy || voice.still());   // [opt]
    }
private:
    // [lofidust] out of line: the plain effect's loop keeps its registers (and its cost)
    __attribute__ ((noinline)) bool addDust (const float* dl, const float* dr, float* tl, float* tr, int m)
    {
        if (! dust.step (dl, dr, tl, tr, m)) return false;
        if (filterOn && ! post)
        {
            texFilt.b0 = filt.b0; texFilt.b1 = filt.b1; texFilt.b2 = filt.b2; texFilt.a1 = filt.a1; texFilt.a2 = filt.a2;
            texFilt.process (tl, tr, m);
        }
        return true;
    }
    __attribute__ ((noinline)) void air (float* L, float* R, int m)                             // the preamp, then NOISE
    {
        pre.set (preGain); pre.begin (m);
        preamps (L, R, m);
        pre.end();
        const bool f = filterOn && ! post;
        if (f) { airFilt.b0 = filt.b0; airFilt.b1 = filt.b1; airFilt.b2 = filt.b2; airFilt.a1 = filt.a1; airFilt.a2 = filt.a2; }
        voice.process (L, R, m, f ? &airFilt : nullptr);
    }
    void preamps (float* L, float* R, int m)                     // [optdsp] the usual block: PREAMP stands still
    {
        int i = 0;
#if SP16_SIMD
        if (pre.step == 0.0f)
        {
            const float g = pre.next(), lim = 1.0f / g, out = (0.2f * g + 1.0f) * (2.0f / 3.0f);
            const float32x4_t a = vdupq_n_f32 (lim), b = vdupq_n_f32 (-lim);
            for (; i + 4 <= m; i += 4) { vst1q_f32 (L + i, vmulq_n_f32 (vmaxq_f32 (vminq_f32 (vld1q_f32 (L + i), a), b), out)); vst1q_f32 (R + i, vmulq_n_f32 (vmaxq_f32 (vminq_f32 (vld1q_f32 (R + i), a), b), out)); }
        }
#endif
        for (; i < m; ++i) preamp (L[i], R[i]);
    }
    inline void preamp (float& l, float& r)
    {
        const float g = pre.next(), lim = 1.0f / g, out = (0.2f * g + 1.0f) * (2.0f / 3.0f);
        l = clampf (l, -lim, lim) * out; r = clampf (r, -lim, lim) * out;
    }
    // Pre: preamp here (false: air() did it); Tx: add DUST; then crusher, S&H
    template <bool Tx, bool Pre> __attribute__ ((always_inline)) inline void crushHold (float* L, float* R, const float* tl, const float* tr, int m)
    {
        if constexpr (Pre) { pre.set (preGain); pre.begin (m); }
#if SP16_SIMD
        {   // [optdsp] preamp, DUST and crusher over the run, then the hold
            if constexpr (Pre) preamps (L, R, m);
            if constexpr (Tx) { simd::add (L, tl, m); simd::add (R, tr, m); }
            if (holdStep == 1.0f && acc < 1.0f)          // REDUCTION off: every sample is taken (acc comes back to where it was)
            {
                if (bits < 32) { crushes (L, m); crushes (R, m); }
                for (int i = 0; i < m; ++i) { acc += holdStep; acc -= 1.0f; }
                holdL = L[m - 1]; holdR = R[m - 1];
            }
            else for (int i = 0; i < m; ++i)
            {
                if (acc < 1.0f) { acc += holdStep; holdL = bits < 32 ? crush (L[i]) : L[i]; holdR = bits < 32 ? crush (R[i]) : R[i]; }
                acc -= 1.0f;
                L[i] = holdL; R[i] = holdR;
            }
            if constexpr (Pre) pre.end();
            return;
        }
#endif
        for (int i = 0; i < m; ++i)
        {
            float xl = L[i], xr = R[i];
            if constexpr (Pre) preamp (xl, xr);
            if constexpr (Tx) { xl += tl[i]; xr += tr[i]; }
            if (bits < 32) { xl = crush (xl); xr = crush (xr); }
            if (acc < 1.0f) { acc += holdStep; holdL = xl; holdR = xr; }
            acc -= 1.0f;
            L[i] = holdL; R[i] = holdR;
        }
        if constexpr (Pre) pre.end();
    }
#if SP16_SIMD
    void crushes (float* x, int m) const
    {
        int i = 0;
        const uint32x4_t neg = vdupq_n_u32 (0x80000000u);
        for (; i + 4 <= m; i += 4)
        {
            const float32x4_t v = vld1q_f32 (x + i), a = vmulq_n_f32 (simd::root (vabsq_f32 (v)), levels);
            const uint32x4_t small = vcltq_u32 (vreinterpretq_u32_f32 (a), vdupq_n_u32 (0x4b000000u));                          // a >= 0, below 2^23; above it is whole
            const float32x4_t q = vmulq_n_f32 (vbslq_f32 (small, vcvtq_f32_s32 (vcvtq_s32_f32 (a)), a), invLevels);
            const uint32x4_t less = vcgtq_u32 (vreinterpretq_u32_f32 (v), neg);                                                // x < 0 (not -0)
            vst1q_f32 (x + i, vreinterpretq_f32_u32 (veorq_u32 (vreinterpretq_u32_f32 (vmulq_f32 (q, q)), vandq_u32 (less, neg))));
        }
        for (; i < m; ++i) x[i] = crush (x[i]);
    }
#endif
    inline float crush (float x) const
    {
        const float a = std::sqrt (std::fabs (x));
        const float v = a * levels, q = (v < 8388608.0f ? (float) (int) v : std::floor (v)) * invLevels;   // [optaudio] floor (v >= 0) without the library call
        return x < 0 ? -q * q : q * q;
    }
    void update()
    {
        dirty = false;
        preGain = dbToGain ((float) stepIndex (norm[0], 0, 43));
        if (first) { pre.snap (preGain); }
        const float rate = 44.1f * std::pow (1000.0f, (float) stepIndex (norm[1], 0, 128) / 127.0f);
        holdStep = std::max (1.0f, (float) sr / rate);
        bits = kLoFiBits[stepIndex (norm[2], 0, 18)];
        levels = (float) (1 << std::min (bits, 24)); invLevels = 1.0f / levels;
        const int type = raw[6];
        filterOn = type >= 0 && type <= 2;
        post = raw[7] != 0;
        if (filterOn)
        {
            static const Biquad::Type t[3] = { Biquad::LowPass, Biquad::HighPass, Biquad::BandPass };
            filt.design (t[type], freqOf (stepIndex (norm[3], 0, 1001) / 1000.0f), 0.1f * stepIndex (norm[4], 2, 101), 0, (float) sr);
        }
        first = false;
    }
    static constexpr int kDust = 8, kNoise = 9, kTone = 10;       // [lofidust]
    LoFiDust dust;
    LoFiVoice voice;
    Biquad texFilt, airFilt;                                      // DUST's and the puff's own filter states (POSITION PRE)
    Biquad filt;
    Ramp pre, mix;
    float preGain = 1, holdStep = 1, acc = 0, holdL = 0, holdR = 0, levels = 65536, invLevels = 1.0f / 65536;
    int bits = 32;
    bool filterOn = false, post = true, first = true, quiet = false;
};

inline Unit* createLoFi();
inline const TypeInfo kLoFiType {
    "FxType_LoFi", "LO-FI", 11,
    // defaults = stock's values on select (untouched LO-FI row of "Demo 01 ... stockfx.prj": 0, 1, 1, .566, 5/98, 1)
    { { "PREAMP", 0, 42, 0, "" },            // dB
      { "REDUCTION", 0, 127, 127, "" },      // hold rate 44.1 Hz * 1000^(v/127)
      { "BIT DEPTH", 0, 17, 17, "" },        // index into the bit table (UNVERIFIED values; 17 = off)
      { "CUT OFF", 0, 1000, 566, "" },       // 20 Hz * 1000^(v/1000)  (566 = 997.7 Hz, stock FILTER/LO-FI default)
      { "RESONANCE", 2, 100, 7, "" },        // Q x0.1
      { "MIX RATIO", 0, 100, 100, "" },
      { "FILTER TYPE", 0, 3, 3, "bType1" },  // 0 LPF, 1 HPF, 2 BPF, 3 OFF ([fxstock2] stock selects OFF)
      { "POSITION", 0, 1, 1, "bType2" },     // 0 PRE, 1 POST
      // [lofidust] ours: side properties on stock's node, written only while not the default (fx/FxTreeCore.h)
      { "DUST", 0, 100, 0, "sp16xLoFiDust" }, { "NOISE", 0, 100, 0, "sp16xLoFiNoise" }, { "TONE", 0, 100, 50, "sp16xLoFiTone" } },
    createLoFi };
inline Unit* createLoFi() { return new LoFiUnit (kLoFiType); }
}
