// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
//   slots 3 (LowCut) and 4 (Spread) exist in the tree but the insert delay ignores them (send delay uses them)
// Ours: time changes glide the read head (tape-like, no click) instead of jumping.
#pragma once
#include "StockDsp.h"

namespace fx::stock
{
inline const float kDelaySync[6] = { 0.125f, 0.25f, 0.5f, 0.75f, 1.0f, 2.0f };   // [fxstock2] stock (emulator): 1/8 1/4 1/2 3/4 1/1 2/1 beats
// [echotimes] with SYNC on TIME steps through fx::kDelayTimes: these six + our triplets / dotted ones (fx/EchoTimes.h)

class InsertDelayUnit : public StockUnit
{
public:
    explicit InsertDelayUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; line.allocate ((int) (sr * 1.02) + 8); reset(); }
    bool resetStep (int step) override { if (! line.clearStep (step)) return false; resetRest(); return true; }   // [stopkill] 512 KB in 8 steps
    void resetRest() { lpL = lpR = 0; first = true; dirty = true; quiet = false; sinceLoud = 0; }
    void reset() override
    {
        line.clear(); lpL = lpR = 0; first = true; dirty = true; quiet = false; sinceLoud = 0;
    }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        const bool z = allZero (l, r, n);                                   // [opt] idle early-out (StockDsp.h)
        if (quiet && z) { FX_OPT_IDLE(); idle (n); return; }
        quiet = false;
        float loud = 0.0f;                                                  // [opt] |loop filter| this block (z only)
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            // glide the delay time toward the target (~40 ms time constant)
            const float from = cur;
            glide (m);
            const float dstep = (cur - from) / (float) m;
            float d = from;
            fbR.set (fb); fbR.begin (m); dry.set (dryT); dry.begin (m); wet.set (wetT); wet.begin (m);
#if SP16_SIMD
            if (line.runFits (m) && std::min (from, cur) > (float) (m + 2))
            {   // [optdsp] the whole sub-block's reads lie before its writes: read, filter, write, mix
                float yl[kCtl], yr[kCtl], f[kCtl], gd[kCtl], gw[kCtl];
                line.readGlide (from, dstep, m, yl, yr);
                onePoles (yl, yr, m, lpA, lpL, lpR);
                if (z) loud = std::max (loud, simd::peak (yl, yr, m));
                fbR.run (f, m); dry.run (gd, m); wet.run (gw, m);
                float* wl = line.bufL + line.w; float* wr = line.bufR + line.w; const float* xl = l + s; const float* xr = r + s;
                int i = 0;
                for (; i + 4 <= m; i += 4)
                {
                    const float32x4_t g = vld1q_f32 (f + i);
                    vst1q_f32 (wl + i, simd::mla (vld1q_f32 (xl + i), g, vld1q_f32 (yl + i))); vst1q_f32 (wr + i, simd::mla (vld1q_f32 (xr + i), g, vld1q_f32 (yr + i)));
                }
                for (; i < m; ++i) { wl[i] = xl[i] + f[i] * yl[i]; wr[i] = xr[i] + f[i] * yr[i]; }
                line.moved (m);
                mixRun (l + s, gd, gw, yl, m); mixRun (r + s, gd, gw, yr, m);
                fbR.end(); dry.end(); wet.end();
                continue;
            }
#endif
            for (int i = 0; i < m; ++i)
            {
                d += dstep;
                const float f = fbR.next(), gd = dry.next(), gw = wet.next();
                const float yl = line.readL (d), yr = line.readR (d);
                lpL += lpA * (yl - lpL) + kAntiDenormal; lpR += lpA * (yr - lpR) + kAntiDenormal;   // hi cut in the loop
                if (z) loud = std::max (loud, absMax (lpL, lpR));
                const float xl = l[s + i], xr = r[s + i];
                line.push (xl + f * lpL, xr + f * lpR);
                l[s + i] = gd * xl + gw * lpL; r[s + i] = gd * xr + gw * lpR;
            }
            fbR.end(); dry.end(); wet.end();
        }
        // [opt] silent input and nothing above -120 dBFS written for a whole buffer length: the tail is gone
        if (z && loud < kQuiet) { sinceLoud += n; quiet = sinceLoud > line.mask; } else sinceLoud = 0;
    }
private:
    void glide (int m)
    {
        if (first) { cur = target; first = false; }
        else cur += (target - cur) * (1.0f - std::exp (-(float) m / (0.04f * (float) sr)));
    }
    void idle (int n)                                                       // [opt] the control state only
    {
        for (int s = 0; s < n; s += kCtl)
        {
            glide (std::min (kCtl, n - s));
            fbR.set (fb); fbR.end(); dry.set (dryT); dry.end(); wet.set (wetT); wet.end();
        }
        // the write position moves on as if writing: reads use (float) w - d, so a different w would round the
        // fractional read position differently (up to 1/256 of a sample near w = 65535) after the silence
        line.w = (line.w + n) & line.mask;
    }
    void update()
    {
        dirty = false;
        float ms;
        if (raw[6] != 0) ms = clampf (echoBeats (info.params[0], raw[0]) * 60000.0f / (float) bpm, 10.0f, 1000.0f);
        else ms = (float) stepIndex (norm[0], 10, 1001);
        target = std::max (1.0f, ms * 0.001f * (float) sr);
        fb = 0.01f * stepIndex (norm[1], 0, 101);
        const float hiCut = 2000.0f * std::pow (10.0f, norm[2]);           // UNVERIFIED curve, 2..20 kHz
        lpA = 1.0f - std::exp (-kTwoPi * std::min (hiCut, (float) sr * 0.45f) / (float) sr);
        if (norm[2] >= 0.999f) lpA = 1.0f;                                // fully open = no filtering
        const float m = norm[5];
        if (m < 0.75f) { dryT = 1.0f; wetT = m * (4.0f / 3.0f); } else { wetT = 1.0f; dryT = 1.0f - (m - 0.75f) * 4.0f; }
    }
    DelayLine line;
    Ramp fbR, dry, wet;
    float target = 1, cur = 1, fb = 0, lpA = 1, lpL = 0, lpR = 0, dryT = 1, wetT = 0;
    bool first = true, quiet = false;
    int sinceLoud = 0;
};

inline Unit* createInsertDelay();
inline const TypeInfo kInsertDelayType {
    "FxType_InsertDelay", "DELAY", 7,
    // defaults = stock's values on select (untouched DELAY row of "Demo 01 ... stockfx.prj": 49/99, .16, 1, 0, 0, 0)
    { { "TIME", 10, 1000, 500, "", &kDelayTimes },   // ms (sync: stock's 6 note values + ours)
      { "FEEDBACK", 0, 100, 70, "" },        // % ([merge] stock's page shows 70 on select, fx1_full_delay.png; the demo row stores .16)
      { "HI CUT", 0, 100, 100, "" },
      { "", 0, 100, 0, "" },                 // DelayLoCut (send delay only)
      { "", 0, 100, 0, "" },                 // DelaySpread (send delay only)
      { "MIX RATIO", 0, 100, 0, "" },        // stock selects with MIX 0       // 75 = dry and wet both full, 100 = wet only
      { "SYNC", 0, 1, 0, "bSync" } },
    createInsertDelay };
inline Unit* createInsertDelay() { return new InsertDelayUnit (kInsertDelayType); }
}
