//   REDUCTION  slot 1: hold rate = 44.1 Hz * 1000^n (44.1 Hz .. 44.1 kHz), sample & hold of sr/rate frames
//   CUT OFF    slot 3: 20 Hz * 1000^n; RESONANCE slot 4: Q 0.2 + 9.8n; FILTER TYPE bType1 (LP/HP/BP/Off),
//   POSITION   bType2 (Pre/Post)
// Ours vs stock: same chain; stereo-linked S&H, ramped preamp and mix (no zipper on knob moves / step locks).
#pragma once
#include "StockDsp.h"

namespace fx::stock
{
inline const int kLoFiBits[18] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 24, 32 };

class LoFiUnit : public StockUnit
{
public:
    explicit LoFiUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; reset(); }
    void reset() override { filt.reset(); acc = 0; holdL = holdR = 0; dirty = true; first = true; quiet = false; }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        const bool z = allZero (l, r, n);                                   // [opt] idle early-out (StockDsp.h)
        if (quiet && z)
        {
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
        float dryL[kCtl], dryR[kCtl];
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            float* L = l + s; float* R = r + s;
            std::memcpy (dryL, L, sizeof (float) * m); std::memcpy (dryR, R, sizeof (float) * m);
            if (filterOn && ! post) filt.process (L, R, m);
            pre.set (preGain); pre.begin (m);
            for (int i = 0; i < m; ++i)
            {
                const float g = pre.next(), lim = 1.0f / g, out = (0.2f * g + 1.0f) * (2.0f / 3.0f);
                float xl = clampf (L[i], -lim, lim) * out, xr = clampf (R[i], -lim, lim) * out;
                if (bits < 32) { xl = crush (xl); xr = crush (xr); }
                if (acc < 1.0f) { acc += holdStep; holdL = xl; holdR = xr; }
                acc -= 1.0f;
                L[i] = holdL; R[i] = holdR;
            }
            pre.end();
            if (filterOn && post) filt.process (L, R, m);
            mix.set (norm[5]); mix.begin (m);
            for (int i = 0; i < m; ++i) { const float w = mix.next(); L[i] = dryL[i] * (1 - w) + w * L[i]; R[i] = dryR[i] * (1 - w) + w * R[i]; }
            mix.end();
        }
        quiet = z && absMax (holdL, holdR) < kQuietState && (! filterOn || biquadQuiet (filt));   // [opt]
    }
private:
    inline float crush (float x) const
    {
        const float a = std::sqrt (std::fabs (x));
        const float q = std::floor (a * levels) * invLevels;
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
    Biquad filt;
    Ramp pre, mix;
    float preGain = 1, holdStep = 1, acc = 0, holdL = 0, holdR = 0, levels = 65536, invLevels = 1.0f / 65536;
    int bits = 32;
    bool filterOn = false, post = true, first = true, quiet = false;
};

inline Unit* createLoFi();
inline const TypeInfo kLoFiType {
    "FxType_LoFi", "LO-FI", 8,
    // defaults = stock's values on select (untouched LO-FI row of "Demo 01 ... stockfx.prj": 0, 1, 1, .566, 5/98, 1)
    { { "PREAMP", 0, 42, 0, "" },            // dB
      { "REDUCTION", 0, 127, 127, "" },      // hold rate 44.1 Hz * 1000^(v/127)
      { "BIT DEPTH", 0, 17, 17, "" },        // index into the bit table (UNVERIFIED values; 17 = off)
      { "CUT OFF", 0, 1000, 566, "" },       // 20 Hz * 1000^(v/1000)  (566 = 997.7 Hz, stock FILTER/LO-FI default)
      { "RESONANCE", 2, 100, 7, "" },        // Q x0.1
      { "MIX RATIO", 0, 100, 100, "" },
      { "FILTER TYPE", 0, 3, 3, "bType1" },  // 0 LPF, 1 HPF, 2 BPF, 3 OFF ([fxstock2] stock selects OFF)
      { "POSITION", 0, 1, 1, "bType2" } },   // 0 PRE, 1 POST
    createLoFi };
inline Unit* createLoFi() { return new LoFiUnit (kLoFiType); }
}
