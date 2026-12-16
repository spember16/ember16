// signal, max x100, drops fast on peaks) -> drive gain 10^(dB/20) -> cubic soft clip c = 1.5s - 0.5s^3 (hard at |s|>1)
// blended toward s^3 by w = min(dB/20, 1) * (1-|c|)^3 -> * 0.7 -> 1-pole low-pass at TONE.
// (strip/StripTargets.h); a fresh stock slot saves [0, 1.0, 0.0, 1.0, 0, 1.0] = DRIVE 0, TONE 20000, LO 20, HI 20000.
// Ours had LO / HI / TONE in slots 1 / 2 / 3, which read every stock-saved DISTORTION as HP 20 kHz + LP 20 Hz =
// silence (unit 2026-11-27, Live Set Meadow tracks 1 / 2; tools/meadow_fx_test). The knobs keep our order DRIVE, LO,
// HI, TONE, DYNAMICS, MIX (user decision, docs/FX_COMPARE.md) through fxvis::knobSlot.
//   DYNAMICS slot 4: raw 0..1 into the auto-gain; thresholds and rates UNVERIFIED (ours below)
#pragma once
#include "StockDsp.h"

namespace fx::stock
{
constexpr float kDistDriveMaxDb = 40.0f;

class DistortionUnit : public StockUnit
{
public:
    explicit DistortionUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; reset(); }
    void reset() override { hpL = hpR = lpL = lpR = toL = toR = 0; dyn = 1; dirty = true; quiet = false; }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        const bool z = allZero (l, r, n);                                   // [opt] idle early-out (StockDsp.h)
        if (quiet && z) { FX_OPT_IDLE(); idle (n); return; }
        quiet = false;
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            drv.set (driveGain); drv.begin (m); mix.set (norm[5]); mix.begin (m);
            for (int i = 0; i < m; ++i)
            {
                const float xl = l[s + i], xr = r[s + i];
                hpL += aLo * (xl - hpL) + kAntiDenormal; hpR += aLo * (xr - hpR) + kAntiDenormal;
                lpL += aHi * ((xl - hpL) - lpL); lpR += aHi * ((xr - hpR) - lpR);
                // auto-gain: fast down above hi threshold, slow up below lo threshold (ours: rates/thresholds)
                const float pk = std::max (std::fabs (lpL), std::fabs (lpR)) * dyn;
                if (pk >= 0.5f) dyn = std::max (1.0f, dyn * down);
                else if (pk < 0.25f) dyn = std::min (dynMax, dyn * up);
                const float g = drv.next() * dyn, k = shapeK;
                const float yl = shape (lpL * g, k), yr = shape (lpR * g, k);
                toL += aTone * (yl - toL); toR += aTone * (yr - toR);
                const float w = mix.next();
                l[s + i] = xl * (1 - w) + w * toL; r[s + i] = xr * (1 - w) + w * toR;
            }
            drv.end(); mix.end();
        }
        // [opt] silent input and filter states that the largest possible drive (40 dB) x auto-gain (100) still keeps below
        // -120 dBFS (they only decay; a DRIVE / DYNAMICS change while idle cannot lift them)
        if (z) quiet = std::max (absMax (hpL, hpR), absMax (lpL, lpR)) * (100.0f * 100.0f * 1.5f) < kQuiet && absMax (toL, toR) < kQuiet;
    }
private:
    void idle (int n)                                                       // [opt] the control state only
    {
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            drv.set (driveGain); drv.end(); mix.set (norm[5]); mix.end();
            for (int i = 0; i < m; ++i) dyn = std::min (dynMax, dyn * up);     // the auto-gain recovers (pk < 0.25)
        }
    }
    static inline float shape (float s, float k)
    {
        if (s >= 1.0f) return 0.7f;
        if (s <= -1.0f) return -0.7f;
        const float s3 = s * s * s, c = 1.5f * s - 0.5f * s3, a = 1.0f - std::fabs (c), w = k * a * a * a;
        return (w * s3 + (1.0f - w) * c) * 0.7f;
    }
    void update()
    {
        dirty = false;
        const float db = norm[0] * kDistDriveMaxDb;
        driveGain = dbToGain (db); shapeK = std::min (db * 0.05f, 1.0f);
        auto coef = [this] (float f) { return 1.0f - std::exp (-kTwoPi * std::min (f, (float) sr * 0.45f) / (float) sr); };
        aTone = coef (freqOf (stepIndex (norm[1], 0, 1001) / 1000.0f));   // [unitfix] stored slots: 1 TONE, 2 LO, 3 HI
        aLo = coef (freqOf (stepIndex (norm[2], 0, 1001) / 1000.0f));
        aHi = coef (freqOf (stepIndex (norm[3], 0, 1001) / 1000.0f));
        dynMax = 1.0f + 99.0f * 0.01f * stepIndex (norm[4], 0, 101);
        up = std::pow (2.0f, 1.0f / (0.05f * (float) sr));     // +6 dB per 50 ms
        down = std::pow (0.5f, 1.0f / (0.001f * (float) sr));  // -6 dB per 1 ms
        if (dyn > dynMax) dyn = dynMax;
    }
    Ramp drv, mix;
    float hpL = 0, hpR = 0, lpL = 0, lpR = 0, toL = 0, toR = 0, dyn = 1, dynMax = 1, up = 1, down = 1;
    float aLo = 0, aHi = 1, aTone = 1, driveGain = 1, shapeK = 0;
    bool quiet = false;
};

inline Unit* createDistortion();
inline const TypeInfo kDistortionType {
    "FxType_Distortion", "DISTORTION", 6,
    // defaults: ours (stock keeps these in c_distortion, not readable statically). Step ranges UNVERIFIED.
    { { "DRIVE", 0, 100, 0, "" },           // [fxstock2] stock on select: DRIVE 0.0, LO 20.0, HI 20000, TONE 20000 (clean)
      { "TONE", 0, 1000, 1000, "" },         // [unitfix] stock slot order (see top); 20 Hz * 1000^(v/1000)
      { "LO FREQ", 0, 1000, 0, "" },
      { "HI FREQ", 0, 1000, 1000, "" },
      { "DYNAMICS", 0, 100, 0, "" },
      { "MIX RATIO", 0, 100, 100, "" } },
    createDistortion };
inline Unit* createDistortion() { return new DistortionUnit (kDistortionType); }
}
