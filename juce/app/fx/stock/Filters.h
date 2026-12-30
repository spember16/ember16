// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxstock] 2BAND EQ ("19ParametricEqualizer", insert bank 2) and FILTER ("15MultiModeFilter", bank 3).
//        (type 0 LP / 1 HP / 2 BP; FilterOrder2 -> 12 dB/oct, else 24 dB/oct; any other type -> no filter stage),
// Ours: every coefficient change is slewed in the log-frequency / dB domain once per 32 frames, so step locks,
// LFO and knob moves sweep instead of clicking (stock rebuilds per block).
#pragma once
#include "StockDsp.h"

namespace fx::stock
{
// ---------------------------------------------------------------------------------------------------------------------
class Eq2BandUnit : public StockUnit
{
public:
    explicit Eq2BandUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; first = true; reset(); }
    void reset() override { for (auto& b : st) for (auto& q : b) q.reset(); first = true; quiet = false; }
    void process (float* l, float* r, int n) override
    {
        const bool z = allZero (l, r, n);                                   // [opt] idle early-out (StockDsp.h)
        const bool skip = quiet && z;
        if (skip) FX_OPT_IDLE();
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            for (int b = 0; b < 2; ++b) step (b);                           // (the glide runs while idle too)
            first = false;
            if (skip) continue;
            for (int b = 0; b < 2; ++b)
            {
                st[b][0].process (l + s, r + s, m);
                if (two[b]) st[b][1].process (l + s, r + s, m);
            }
        }
        if (skip) return;
        // [opt] silent input and every section's state below kQuietState: nothing left to ring out
        quiet = z && biquadQuiet (st[0][0]) && (! two[0] || biquadQuiet (st[0][1])) && biquadQuiet (st[1][0]) && (! two[1] || biquadQuiet (st[1][1]));
    }
private:
    static Biquad::Type typeOf (int v) { static const Biquad::Type t[5] = { Biquad::LowShelf, Biquad::HighShelf, Biquad::Peak, Biquad::LowPass, Biquad::HighPass }; return t[std::clamp (v, 0, 4)]; }
    void step (int b)
    {
        const int o = b * 3;
        const float tf = std::log2 (freqOf (norm[o])), tg = (float) stepIndex (norm[o + 1], -30, 16), tq = 0.1f * stepIndex (norm[o + 2], 1, 101);
        const int type = raw[6 + b];
        if (first || type != curType[b]) { lf[b] = tf; g[b] = tg; q[b] = tq; curType[b] = type; }
        else if (lf[b] == tf && g[b] == tg && q[b] == tq) return;
        else { lf[b] += (tf - lf[b]) * 0.25f; g[b] += (tg - g[b]) * 0.25f; q[b] += (tq - q[b]) * 0.25f;
               if (std::fabs (tf - lf[b]) < 1e-3f && std::fabs (tg - g[b]) < 1e-3f && std::fabs (tq - q[b]) < 1e-3f) { lf[b] = tf; g[b] = tg; q[b] = tq; } }
        const auto t = typeOf (type);
        const float f = std::exp2 (lf[b]);
        two[b] = (t == Biquad::LowPass || t == Biquad::HighPass);
        st[b][0].design (t, f, q[b], g[b], (float) sr);
        if (two[b]) st[b][1].design (t, f, 0.7071f, 0, (float) sr);  // UNVERIFIED: second section's Q
    }
    Biquad st[2][2];
    float lf[2] {}, g[2] {}, q[2] {};
    int curType[2] { -1, -1 };
    bool two[2] {}, first = true, quiet = false;
};

inline Unit* createEq2Band();
inline const TypeInfo kEq2BandType {
    "FxType_2BandEQ", "2BAND EQ", 8,
    { { "B1 FREQUENCY", 0, 1000, 566, "" },  // B1FREQUENCY  20 Hz * 1000^(v/1000)  ([fxstock2] stock 997.8 = .566)
      { "B1 GAIN", -30, 15, 0, "" },         // B1GAIN       dB
      { "B1 Q", 1, 100, 7, "" },             // B1Q          x0.1
      { "B2 FREQUENCY", 0, 1000, 566, "" },  // B2FREQUENCY  ([fxstock2] stock 997.8)
      { "B2 GAIN", -30, 15, 0, "" },
      { "B2 Q", 1, 100, 7, "" },
      { "B1 TYPE", 0, 4, 0, "bType1" },      // 0 LOSHELF, 1 HISHELF, 2 PEAK, 3 LPF, 4 HPF (see attrToInt)
      { "B2 TYPE", 0, 4, 1, "bType2" } },
    createEq2Band };
inline Unit* createEq2Band() { return new Eq2BandUnit (kEq2BandType); }

// ---------------------------------------------------------------------------------------------------------------------
class MultiModeFilterUnit : public StockUnit
{
public:
    explicit MultiModeFilterUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; reset(); }
    void reset() override { a.reset(); b.reset(); first = true; quiet = false; }
    void process (float* l, float* r, int n) override
    {
        const bool z = allZero (l, r, n);                                   // [opt] idle early-out (StockDsp.h)
        if (quiet && z)
        {   FX_OPT_IDLE();   // the cutoff glide and the gain / mix ramps keep their targets
            for (int s = 0; s < n; s += kCtl)
            {
                control (std::min (kCtl, n - s));
                gain.set (dbToGain ((float) stepIndex (norm[1], -30, 16))); gain.end(); mix.set (norm[5]); mix.end();
            }
            return;
        }
        float dryL[kCtl], dryR[kCtl];
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            control (m);
            std::memcpy (dryL, l + s, sizeof (float) * m); std::memcpy (dryR, r + s, sizeof (float) * m);
            if (mode >= 0) { a.process (l + s, r + s, m); if (stages == 2) b.process (l + s, r + s, m); }
            gain.set (dbToGain ((float) stepIndex (norm[1], -30, 16))); gain.begin (m);
            mix.set (norm[5]); mix.begin (m);
            for (int i = 0; i < m; ++i)
            {
                const float gg = gain.next(), w = mix.next();
                l[s + i] = dryL[i] * (1.0f - w) + w * gg * l[s + i];     // UNVERIFIED: mix law (crossfade assumed)
                r[s + i] = dryR[i] * (1.0f - w) + w * gg * r[s + i];
            }
            gain.end(); mix.end();
        }
        quiet = z && biquadQuiet (a) && biquadQuiet (b);                    // [opt]
    }
private:
    void control (int m)
    {
        const int type = raw[6], order = raw[7];
        const int newMode = (type >= 0 && type <= 2) ? type : -1;
        const int newStages = order == 1 ? 1 : 2;
        const float target = std::log2 (freqOf (stepIndex (norm[0], 0, 1001) / 1000.0f));
        const float q = 0.1f * stepIndex (norm[2], 2, 101);                   // 0.2..10.0
        // those steps as 64-frame blocks (UNVERIFIED unit) -> 0.09 .. 0.84 s for 20 Hz -> 20 kHz at 44.1 kHz
        const float glide = 0.01f * stepIndex (norm[3], 0, 101);
        const float octPerFrame = 9.966f / ((1.0f + 8.0f * glide) * 64.0f * 64.0f);
        if (first) { lf = target; first = false; }
        else
        {
            const float maxStep = octPerFrame * (float) m;
            lf += clampf (target - lf, -maxStep, maxStep);
        }
        if (newMode == mode && newStages == stages && lf == designedLf && q == designedQ) return;
        if (newMode != mode || newStages != stages) { a.reset(); b.reset(); }
        mode = newMode; stages = newStages; designedLf = lf; designedQ = q;
        if (mode < 0) return;
        static const Biquad::Type t[3] = { Biquad::LowPass, Biquad::HighPass, Biquad::BandPass };
        const float f = std::exp2 (lf);
        if (stages == 1) a.design (t[mode], f, q, 0, (float) sr);
        else
        {   // 24 dB/oct: a Butterworth-shaped pair whose resonance sits on the second section (ours)
            a.design (t[mode], f, mode == 2 ? q : 0.5412f, 0, (float) sr);
            b.design (t[mode], f, mode == 2 ? q : q * 1.8478f, 0, (float) sr);
        }
    }
    Biquad a, b;
    Ramp gain, mix;
    float lf = 0, designedLf = -1, designedQ = -1;
    int mode = -2, stages = 0;
    bool first = true, quiet = false;
};

inline Unit* createMultiModeFilter();
inline const TypeInfo kMultiModeFilterType {
    "FxType_MultiModeFilter", "FILTER", 8,
    // defaults = stock's on select (saved .prj 2026-11-26: .566 / .667 / .051 / 0 / 0 / 1, LowPass, FilterOrder2)
    { { "CUT OFF", 0, 1000, 566, "" },       // CUTOFF     20 Hz * 1000^(v/1000)
      { "GAIN", -30, 15, 0, "" },            //            output gain dB
      { "RESONANCE", 2, 100, 7, "" },        //            Q x0.1 (0.2..10.0)
      { "GLIDE", 0, 100, 0, "" },
      { "", 0, 100, 0, "" },                 // unused slot
      { "MIX RATIO", 0, 100, 100, "" },
      { "TYPE", 0, 6, 0, "bType1" },         // 0 LPF, 1 HPF, 2 BPF, 3..6 (the *24 strings and Off) = no filter stage (stock)
      { "SLOPE", 0, 2, 1, "bType2" } },      // [fxstock2] stock selects FilterOrder2 = 12 dB (saved .prj)      // 0 FilterOrder1, 1 FilterOrder2 (= 12 dB), 2 FilterOrder4 (= 24 dB); stock: only 1 is 12 dB
    createMultiModeFilter };
inline Unit* createMultiModeFilter() { return new MultiModeFilterUnit (kMultiModeFilterType); }
}
