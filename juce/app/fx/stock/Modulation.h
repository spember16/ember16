// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxstock] CHORUS, FLANGER, PHASER (stock insert bank 0, 1, 8). Our own DSP after stock's behaviour:
#pragma once
#include "StockDsp.h"

namespace fx::stock
{
// [fxstock2] stock's sync tables (emulator 2026-11-26: SYNC on, RATE swept detent by detent; the stored value is the
// index / (n - 1), saved .prj; SYNC toggles convert at the tempo: 9.5 Hz -> 1/4 -> 8.0 Hz at 120 BPM). Shown as
// num/den, the cycle length in beats (quarter notes): 1/1 = one beat = 2 Hz at 120 BPM, 16/1 = 16 beats.
inline const float kChorusSync[10] = { 16, 8, 4, 2, 1, 0.75f, 0.5f, 0.25f, 0.125f, 0.0625f };
inline const float kFlangerSync[7] = { 64, 32, 16, 8, 4, 2, 1 };
inline const float kPhaserSync[12] = { 64, 32, 16, 8, 4, 2, 1, 0.75f, 0.5f, 0.25f, 0.125f, 0.0625f };

// ---------------------------------------------------------------------------------------------------------------------
// Modulated delay (chorus / flanger core). Stock: delay(t) = off + amp * lfo, amp = WIDTH% * DELAY ms * 0.5 (in
// samples), off = amp + 0.2 sample, so the tap sweeps 0.2 .. WIDTH% * DELAY ms; L and R LFOs differ by PHASE.
// Output = dry + MIX * wet (stock sets dry gain 1.0, wet gain MIX). Ours: Hermite taps (stock: linear) and per-sample
// ramped depth, so knob moves and LFO steps do not zipper.
class ModDelayUnit : public StockUnit
{
public:
    ModDelayUnit (const TypeInfo& t, bool flanger) : StockUnit (t), isFlanger (flanger) {}
    void prepare (double sampleRate, int mb) override
    {
        sr = sampleRate; maxBlock = mb;
        line.allocate ((int) (sr * 0.012) + 8);   // chorus max 10 ms, flanger max 7 ms
        reset();
    }
    void reset() override { line.clear(); phase = 0.25f; fbL = fbR = 0; depth.snap (targetDepth()); mix.snap (norm[5]); quiet = false; sinceLoud = 0; }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        // [opt] idle early-out (StockDsp.h). CHORUS (no feedback) is exact: after a buffer length of zero input its line
        // holds only zeros, the write position is all that moves. FLANGER: its feedback carries kAntiDenormal, so it
        // idles once nothing above -120 dBFS went into the line for a buffer length.
        const bool z = allZero (l, r, n);
        if (quiet && z)
        {
            FX_OPT_IDLE();
            for (int s = 0; s < n; s += kCtl) { depth.set (targetDepth()); depth.end(); mix.set (norm[5]); mix.end(); }
            for (int i = 0; i < n; ++i) { phase += inc; if (phase >= 1.0f) phase -= 1.0f; }
            line.w = (line.w + n) & line.mask;
            return;
        }
        quiet = false;
        float loud = 0.0f;
        const float ph = phaseOffset;
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            depth.set (targetDepth()); depth.begin (m); mix.set (norm[5]); mix.begin (m);
#if SP16_SIMD
            block (l + s, r + s, m, z, loud); depth.end(); mix.end();
            continue;
#endif
            for (int i = 0; i < m; ++i)
            {
                const float a = depth.next(), g = mix.next();
                const float dL = 1.2f + a * (1.0f + sinCycle (phase)), dR = 1.2f + a * (1.0f + sinCycle (phase + ph));
                phase += inc; if (phase >= 1.0f) phase -= 1.0f;
                const float xl = l[s + i], xr = r[s + i];
                line.push (xl + fbL, xr + fbR);
                const float wl = line.readHermite (line.bufL, dL + 1.0f), wr = line.readHermite (line.bufR, dR + 1.0f);
                if (isFlanger) { fbL = wl * fb + kAntiDenormal; fbR = wr * fb + kAntiDenormal; if (z) loud = std::max (loud, absMax (fbL, fbR)); }
                l[s + i] = xl + g * wl; r[s + i] = xr + g * wr;
            }
            depth.end(); mix.end();
        }
        // (chorus: loud stays 0 - what it pushes is exactly the zero input)
        if (z && loud < kQuiet) { sinceLoud += n; quiet = sinceLoud > line.mask; } else sinceLoud = 0;
    }
protected:
#if SP16_SIMD
    // where the taps of write position w + i (the sample just written) lie: first of the four, and the fraction
    void taps (const float* ph, const float* a, float add, int m, int* at, float* fr) const
    {
        const float32x4_t c = vdupq_n_f32 (1.2f), one = vdupq_n_f32 (1.0f), vadd = vdupq_n_f32 (add); const int32x4_t mk = vdupq_n_s32 (line.mask);
        static const int32_t k0[4] = { 1, 2, 3, 4 }; int32x4_t w = vaddq_s32 (vdupq_n_s32 (line.w), vld1q_s32 (k0));
        for (int i = 0; i < m; i += 4)
        {
            const float32x4_t d = vaddq_f32 (vaddq_f32 (c, vmulq_f32 (vld1q_f32 (a + i), vaddq_f32 (one, sinCycle4 (vaddq_f32 (vld1q_f32 (ph + i), vadd))))), one);
            const float32x4_t pos = vsubq_f32 (vcvtq_f32_s32 (vandq_s32 (w, mk)), d); w = vaddq_s32 (w, vdupq_n_s32 (4));
            // floor: toward zero, one less where that was above
            int32x4_t k = vcvtq_s32_f32 (pos); const float32x4_t over = vsubq_f32 (pos, vcvtq_f32_s32 (k));          // < 0 = above
            const int32x4_t less = vshrq_n_s32 (vreinterpretq_s32_f32 (over), 31);                                    // (x - x = +0)
            k = vaddq_s32 (k, less);
            vst1q_f32 (fr + i, vsubq_f32 (pos, vcvtq_f32_s32 (k))); vst1q_s32 (at + i, vandq_s32 (vsubq_s32 (k, vdupq_n_s32 (1)), mk));
        }
    }
    float32x4_t four (const float* b, int i) const
    {
        if (i + 3 <= line.mask) return vld1q_f32 (b + i);
        const float t[4] = { b[i], b[(i + 1) & line.mask], b[(i + 2) & line.mask], b[(i + 3) & line.mask] }; return vld1q_f32 (t);
    }
    void block (float* l, float* r, int m, bool z, float& loud)
    {
        float ph[kCtl + 4], a[kCtl + 4], g[kCtl + 4], fl[kCtl + 4], fr[kCtl + 4]; int kl[kCtl + 4], kr[kCtl + 4];
        depth.run (a, m); mix.run (g, m);
        for (int i = 0; i < m; ++i) { ph[i] = phase; phase += inc; if (phase >= 1.0f) phase -= 1.0f; }
        for (int i = m; i < ((m + 3) & ~3); ++i) { ph[i] = 0.0f; a[i] = 0.0f; g[i] = 0.0f; }
        taps (ph, a, 0.0f, m, kl, fl); taps (ph, a, phaseOffset, m, kr, fr);
        const int mask = line.mask;
        if (! isFlanger || fb == 0.0f)
        {   // nothing comes back into the line: all of it written first (the longest read, 10 ms + 32, is far from coming round)
            int w = line.w;
            const float cl = isFlanger ? kAntiDenormal : 0.0f;
            for (int i = 0; i < m; ++i) { line.bufL[w] = l[i] + (i ? cl : fbL); line.bufR[w] = r[i] + (i ? cl : fbR); w = (w + 1) & mask; }
            for (int i = 0; i < m; i += 4)
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float* b = ch ? line.bufR : line.bufL; const int* k = (ch ? kr : kl) + i; float* o = (ch ? r : l) + i;
                    float32x4_t y0 = four (b, k[0]), y1 = four (b, k[1]), y2 = four (b, k[2]), y3 = four (b, k[3]); simd::turn (y0, y1, y2, y3);
                    const float32x4_t f = vld1q_f32 ((ch ? fr : fl) + i), c1 = vmulq_n_f32 (vsubq_f32 (y2, y0), 0.5f),
                                      c2 = vsubq_f32 (vaddq_f32 (vsubq_f32 (y0, vmulq_n_f32 (y1, 2.5f)), vmulq_n_f32 (y2, 2.0f)), vmulq_n_f32 (y3, 0.5f)),
                                      c3 = vaddq_f32 (vmulq_n_f32 (vsubq_f32 (y3, y0), 0.5f), vmulq_n_f32 (vsubq_f32 (y1, y2), 1.5f));
                    const float32x4_t wet = vaddq_f32 (vmulq_f32 (vaddq_f32 (vmulq_f32 (vaddq_f32 (vmulq_f32 (c3, f), c2), f), c1), f), y1), gw = vmulq_f32 (vld1q_f32 (g + i), wet);
                    if (i + 4 <= m) vst1q_f32 (o, vaddq_f32 (vld1q_f32 (o), gw));
                    else { float t[4]; vst1q_f32 (t, gw); for (int j = 0; i + j < m; ++j) o[j] += t[j]; }
                }
            line.w = w;
            if (isFlanger) { fbL = fbR = kAntiDenormal; if (z) loud = std::max (loud, kAntiDenormal); }
            return;
        }
        // FLANGER with FEEDBACK: the tap comes as near as 2 samples, so one sample after the other, both channels side by side
        int w = line.w; float32x2_t back = simd::pair (fbL, fbR), most = vdup_n_f32 (0.0f);
        const float32x2_t K = vdup_n_f32 (kAntiDenormal), F = vdup_n_f32 (fb);
        for (int i = 0; i < m; ++i)
        {
            const float32x2_t x = vld1_lane_f32 (r + i, vld1_dup_f32 (l + i), 1), in = vadd_f32 (x, back);
            vst1_lane_f32 (line.bufL + w, in, 0); vst1_lane_f32 (line.bufR + w, in, 1); w = (w + 1) & mask;
            const float32x4x2_t p = vtrnq_f32 (four (line.bufL, kl[i]), four (line.bufR, kr[i]));             // y0 y0, y2 y2 | y1 y1, y3 y3
            const float32x2_t y0 = vget_low_f32 (p.val[0]), y2 = vget_high_f32 (p.val[0]), y1 = vget_low_f32 (p.val[1]), y3 = vget_high_f32 (p.val[1]), f = vld1_lane_f32 (fr + i, vld1_dup_f32 (fl + i), 1);
            const float32x2_t c1 = vmul_n_f32 (vsub_f32 (y2, y0), 0.5f), c2 = vsub_f32 (vadd_f32 (vsub_f32 (y0, vmul_n_f32 (y1, 2.5f)), vmul_n_f32 (y2, 2.0f)), vmul_n_f32 (y3, 0.5f)),
                              c3 = vadd_f32 (vmul_n_f32 (vsub_f32 (y3, y0), 0.5f), vmul_n_f32 (vsub_f32 (y1, y2), 1.5f));
            const float32x2_t wet = vadd_f32 (vmul_f32 (vadd_f32 (vmul_f32 (vadd_f32 (vmul_f32 (c3, f), c2), f), c1), f), y1);
            back = vadd_f32 (vmul_f32 (wet, F), K); most = vmax_f32 (most, vabs_f32 (back));
            const float32x2_t o = vadd_f32 (x, vmul_f32 (vld1_dup_f32 (g + i), wet));
            vst1_lane_f32 (l + i, o, 0); vst1_lane_f32 (r + i, o, 1);
        }
        line.w = w; simd::unpair (back, fbL, fbR);
        if (z) { float a0, a1; simd::unpair (most, a0, a1); loud = std::max (loud, std::max (a0, a1)); }
    }
#endif
    float targetDepth() const { return amp; }
    void update()
    {
        dirty = false;
        // RATE (slot 0): free = stock index range * scale; sync = beats from the sync table at the project tempo
        float hz;
        if (raw[6] != 0)
        {
            const SyncTable t = isFlanger ? SyncTable { kFlangerSync, 7 } : SyncTable { kChorusSync, 10 };
            hz = (float) (bpm / 60.0) / syncBeats (t, norm[0]);
        }
        else hz = isFlanger ? 0.01f * stepIndex (norm[0], 1, 101)
                            : 0.1f * stepIndex (norm[0], 1, 101);
        inc = hz / (float) sr;
        const float widthPct = (float) stepIndex (norm[1], 0, 101);                      // 0..100 %
        const float phaseDeg = (float) stepIndex (norm[2], 0, 181);                      // 0..180 degrees
        const float delayMs = isFlanger ? 0.1f * stepIndex (norm[3], 1, 71)
                                        : 0.1f * stepIndex (norm[3], 10, 101);
        amp = widthPct * delayMs * 0.01f * (float) sr * 0.001f * 0.5f;
        phaseOffset = phaseDeg / 360.0f;   // UNVERIFIED unit: stock passes PHASE/180 to its LFO's phase setter
        if (isFlanger) fb = 0.01f * (float) stepIndex (norm[4], 0, 100);
    }
    DelayLine line;
    Ramp depth, mix;
    float phase = 0, inc = 0, amp = 0, phaseOffset = 0, fb = 0, fbL = 0, fbR = 0;
    bool isFlanger, quiet = false;
    int sinceLoud = 0;
};

// slot names are stock's tree keys; ParamInfo.name = stock's dock label text
inline Unit* createChorus();
inline Unit* createFlanger();
inline Unit* createPhaser();

inline const TypeInfo kChorusType {
    "Chorus", "CHORUS", 7,
    // defaults = stock's values on select (untouched CHORUS row of "Demo 01 ... stockfx.prj": 19/99, 1, 0, 0, 0, 0)
    { { "RATE", 1, 100, 20, "" },            // ChorusRate      0.1..10.0 Hz (sync: 10 note values)
      { "WIDTH", 0, 100, 100, "" },          // ChorusWidth     %
      { "PHASE", 0, 180, 0, "" },            // ChorusPhase     degrees
      { "DELAY", 10, 100, 10, "" },          // ChorusDelay     x0.1 ms
      { "", 0, 99, 0, "" },                  // "FlangerFeedback" (stock's key and 0..99 grid, ignored by the chorus DSP)
      { "MIX RATIO", 0, 100, 0, "" },        // ChorusMixRatio (stock selects with MIX 0)
      { "SYNC", 0, 1, 0, "bSync" } },
    createChorus };

inline const TypeInfo kFlangerType {
    "Flanger", "FLANGER", 7,
    { { "RATE", 1, 100, 20, "" },            // FlangerRate     0.01..1.00 Hz (sync: 7 note values); [fxstock2] stock 0.20
      { "WIDTH", 0, 100, 100, "" },
      { "PHASE", 0, 180, 0, "" },            // key spelled "FlangersPhase" by stock
      { "DELAY", 1, 70, 1, "" },             // x0.1 ms ([fxstock2] stock 0.1)
      { "FEEDBACK", 0, 99, 0, "" },          // % ([fxstock2] stock 0)
      { "MIX RATIO", 0, 100, 0, "" },        // [fxstock2] stock selects dry (MIX 0)
      { "SYNC", 0, 1, 0, "bSync" } },
    createFlanger };

inline Unit* createChorus() { return new ModDelayUnit (kChorusType, false); }
inline Unit* createFlanger() { return new ModDelayUnit (kFlangerType, true); }

// ---------------------------------------------------------------------------------------------------------------------
// tan-domain  t = tLow + (tHigh - tLow) * lfo^3, a = (t - 1)/(t + 1), recomputed per block and ramped), feedback
// itself is (input + all-pass)/2 to make notches. UNVERIFIED: stage count (6 here), how WIDTH sets tLow.
class PhaserUnit : public StockUnit
{
public:
    static constexpr int kStages = 6;
    PhaserUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; dirty = true; reset(); }
    void reset() override
    {
        std::memset (zl, 0, sizeof (zl)); std::memset (zr, 0, sizeof (zr)); fbl = fbr = 0; phase = 0.25f;
        if (dirty) update();
        aL = aR = coefAt (phase); mixR.snap (norm[5]); quiet = false;
    }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        const bool z = allZero (l, r, n);                                   // [opt] idle early-out (StockDsp.h)
        const bool skip = quiet && z;
        if (skip) FX_OPT_IDLE();
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            phase += inc * (float) m; phase -= floorOf (phase);
            const float tl = coefAt (phase), tr = coefAt (phase + phaseOff);
            if (skip) { mixR.set (norm[5]); mixR.end(); aL = tl; aR = tr; continue; }   // the sweep keeps moving
            const float dl = (tl - aL) / (float) m, dr = (tr - aR) / (float) m;
            mixR.set (norm[5]); mixR.begin (m);
#if SP16_SIMD
            {   // [optdsp] both channels side by side
                float g[kCtl]; mixR.run (g, m);
                float32x2_t a = simd::pair (aL, aR), b = simd::pair (fbl, fbr), z0 = simd::pair (zl[0], zr[0]), z1 = simd::pair (zl[1], zr[1]), z2 = simd::pair (zl[2], zr[2]),
                            z3 = simd::pair (zl[3], zr[3]), z4 = simd::pair (zl[4], zr[4]), z5 = simd::pair (zl[5], zr[5]);
                const float32x2_t da = simd::pair (dl, dr), F = vdup_n_f32 (fb), K = vdup_n_f32 (kAntiDenormal), one = vdup_n_f32 (1.0f), half = vdup_n_f32 (0.5f);
                static_assert (kStages == 6, "six stages");
                auto stage = [&] (float32x2_t y, float32x2_t& q) __attribute__ ((always_inline)) { const float32x2_t o = vadd_f32 (vmul_f32 (a, y), q); q = vsub_f32 (y, vmul_f32 (a, o)); return o; };
                for (int i = 0; i < m; ++i)
                {
                    const float32x2_t x = vld1_lane_f32 (r + s + i, vld1_dup_f32 (l + s + i), 1), v = vld1_dup_f32 (g + i);
                    a = vadd_f32 (a, da);
                    const float32x2_t y = stage (stage (stage (stage (stage (stage (vadd_f32 (x, vmul_f32 (b, F)), z0), z1), z2), z3), z4), z5);
                    b = vadd_f32 (y, K);
                    const float32x2_t o = vadd_f32 (vmul_f32 (x, vsub_f32 (one, v)), vmul_f32 (vmul_f32 (v, half), vadd_f32 (x, y)));
                    vst1_lane_f32 (l + s + i, o, 0); vst1_lane_f32 (r + s + i, o, 1);
                }
                simd::unpair (b, fbl, fbr); simd::unpair (z0, zl[0], zr[0]); simd::unpair (z1, zl[1], zr[1]); simd::unpair (z2, zl[2], zr[2]);
                simd::unpair (z3, zl[3], zr[3]); simd::unpair (z4, zl[4], zr[4]); simd::unpair (z5, zl[5], zr[5]);
                mixR.end(); aL = tl; aR = tr;
                continue;
            }
#endif
            for (int i = 0; i < m; ++i)
            {
                aL += dl; aR += dr;
                const float g = mixR.next();
                const float xl = l[s + i], xr = r[s + i];
                float yl = xl + fbl * fb, yr = xr + fbr * fb;
                for (int k = 0; k < kStages; ++k)
                {
                    const float ol = aL * yl + zl[k]; zl[k] = yl - aL * ol; yl = ol;
                    const float orr = aR * yr + zr[k]; zr[k] = yr - aR * orr; yr = orr;
                }
                fbl = yl + kAntiDenormal; fbr = yr + kAntiDenormal;
                l[s + i] = xl * (1.0f - g) + g * 0.5f * (xl + yl);
                r[s + i] = xr * (1.0f - g) + g * 0.5f * (xr + yr);
            }
            mixR.end(); aL = tl; aR = tr;
        }
        if (skip) return;
        if (z)
        {
            float mx = absMax (fbl, fbr);
            for (int k = 0; k < kStages; ++k) mx = std::max (mx, absMax (zl[k], zr[k]));
            quiet = mx < kQuietState;
        }
        else quiet = false;
    }
private:
    float coefAt (float ph) const
    {
        const float u = 0.5f + 0.5f * sinCycle (ph), t = tLow + (tHigh - tLow) * u * u * u;
        return (t - 1.0f) / (t + 1.0f);
    }
    void update()
    {
        dirty = false;
        float hz;
        if (raw[6] != 0) hz = (float) (bpm / 60.0) / syncBeats ({ kPhaserSync, 12 }, norm[0]);
        else hz = 0.01f * stepIndex (norm[0], 1, 1001);
        inc = hz / (float) sr;
        const float topHz = std::min (300.0f * std::pow (60.0f, stepIndex (norm[3], 0, 257) / 256.0f), (float) sr * 0.45f);
        const float width = 0.01f * stepIndex (norm[1], 0, 101);
        const float lowHz = std::max (20.0f, topHz * std::pow (0.01f, width));        // UNVERIFIED: WIDTH = sweep span (0..2 decades)
        tHigh = std::tan (kPi * topHz / (float) sr); tLow = std::tan (kPi * lowHz / (float) sr);
        phaseOff = 0.5f * (stepIndex (norm[2], 0, 181) / 180.0f);
        fb = 0.01f * stepIndex (norm[4], 0, 100);
    }
    float zl[kStages] {}, zr[kStages] {}, fbl = 0, fbr = 0, phase = 0, inc = 0, aL = 0, aR = 0;
    float tLow = 0.01f, tHigh = 0.1f, phaseOff = 0, fb = 0;
    Ramp mixR;
    bool quiet = false;
};

inline const TypeInfo kPhaserType {
    "FxType_Phaser", "PHASER", 7,
    { { "RATE", 1, 1000, 200, "" },          // 0.01..10.00 Hz (sync: 12 note values); [fxstock2] stock 2.00
      { "WIDTH", 0, 100, 100, "" },
      { "PHASE", 0, 180, 0, "" },
      { "FREQUENCY", 0, 256, 256, "" },    // 300 Hz * 60^(v/256) = 300..18000 Hz ([fxstock2] stock 18000)
      { "FEEDBACK", 0, 99, 0, "" },   // [fxstock2] stock 0
      { "MIX RATIO", 0, 100, 0, "" },   // [fxstock2] stock 0
      { "SYNC", 0, 1, 0, "bSync" } },
    createPhaser };
inline Unit* createPhaser() { return new PhaserUnit (kPhaserType); }
}
