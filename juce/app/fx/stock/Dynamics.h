// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxstock] COMPRESSOR ("18InsertFxCompressor", insert bank 7) and DUCKER ("6Ducker", bank 9).
//     half-width knee*18 dB around the threshold; LEVEL DETECT (bType2) Peak / RMS (10 ms window).
//     MIX law UNVERIFIED (crossfade used).
//     ring of int(2 * sr / 1000) + 1 = 89 samples per side ALWAYS runs (reads one ahead of the write = 88 samples,
//     2.0 ms); the level detector reads the UNDELAYED input; the gain acts on x * direct + (1 - x) * delayed, x ramping
//     latency compensation anywhere. Dry of MIX RATIO: the undelayed input (stock mixes outside the gain stage; an
//     emulator MIX 50 + LOOK AHEAD capture showed a comb, UNVERIFIED beyond that one capture).
//     Trigger-driven, NOT an audio follower: stock pulses its TRIGGER parameter (index 8) when the SOURCE track
//     (bType1: SourceTrack1..16) plays a note; gain then falls from 1 to 1-DEPTH over ATTACK and recovers over RELEASE.
//     Curves: c = 100^(2n-1); shape 1 - (c^x - 1)/(c - 1) (linear when c == 1). Non-sync times: ATTACK n * 1 s,
#pragma once
#include "StockDsp.h"

namespace fx::stock
{
// [fxstock2] DUCKER SYNC tables (stock, emulator 2026-11-26: SYNC on, ATTACK / RELEASE swept through all 128 detents;
// the stored value is index / 127, saved .prj: 0.24 -> .18898 = 24/127, 2.40 -> 29/127). Values in sixteenth notes
// (30 ms -> 0.24, 300 ms -> 2.40 at 120 BPM: 125 ms a sixteenth).
inline float duckSyncAttack (int i)
{
    i = std::clamp (i, 0, 127);
    if (i <= 50) return 0.01f * i;
    if (i <= 75) return 0.50f + 0.02f * (i - 50);
    if (i <= 119) return 1.00f + 0.05f * (i - 75);
    return 3.20f + 0.10f * (i - 119);
}
inline float duckSyncRelease (int i)
{
    i = std::clamp (i, 0, 127);
    if (i <= 15) return 0.25f + 0.05f * i;
    if (i <= 45) return 1.00f + 0.10f * (i - 15);
    if (i <= 65) return 4.00f + 0.20f * (i - 45);
    if (i <= 97) return 8.00f + 0.25f * (i - 65);
    if (i <= 125) return 16.00f + 0.50f * (i - 97);
    return i == 126 ? 31.0f : 32.0f;
}
// ---------------------------------------------------------------------------------------------------------------------
class CompressorUnit : public StockUnit
{
public:
    explicit CompressorUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override
    {
        sr = sampleRate; maxBlock = mb;
        rmsLen = std::max (1, (int) (sr * 0.01));
        delete[] rmsBuf; rmsBuf = new float[rmsLen];
        laLen = (int) (2.0 * sr / 1000.0) + 1;
        delete[] laBuf; laBuf = new float[2 * laLen];
        laStep = (float) (1000.0 / (sr * 3.3333332538604736));
        reset();
    }
    ~CompressorUnit() override { delete[] rmsBuf; delete[] laBuf; }
    void reset() override
    {
        env = 0; grDb = 0; gain.snap (1); mix.snap (norm[5]); rmsSum = 0; rmsPos = 0; if (rmsBuf) std::memset (rmsBuf, 0, sizeof (float) * rmsLen); dirty = true; quiet = false; zeroRun = 0;
        if (laBuf) std::memset (laBuf, 0, sizeof (float) * 2 * laLen);   // [stockgaps]
        laPos = 0; laX = laOn() ? 0.0f : 1.0f;
    }
    static constexpr int kLookAhead = 8;                                  // [stockgaps] param index (tree key bSync)
    bool busLookAhead = false;
    bool laOn() const { return busLookAhead && raw[kLookAhead] != 0; }
    // detector per sample; the dB gain computer runs every kSub frames (log10/pow are slow on the A9) and the
    // resulting gain is ramped linearly across the sub-block
    static constexpr int kSub = 8;
    void process (float* l, float* r, int n) override
    {
        // [opt] exact idle: silent input, no gain reduction left, RMS window all zeros, ramps at their targets = a fixed
        // point whose output is exactly 0. Only the RMS write position moves. A parameter change processes normally.
        const bool z = allZero (l, r, n);
        mIn[0] = mIn[1] = mOut[0] = mOut[1] = 0.0f;                     // [fxstock2] meters of this block
        if (quiet && z && ! dirty)
        {
            FX_OPT_IDLE();
            if (rms) rmsPos = (int) ((rmsPos + n) % rmsLen);
            if (! laClean && busLookAhead) { std::memset (laBuf, 0, sizeof (float) * 2 * laLen); laClean = true; }   // [stockgaps] = stock's ring after silence
            return;
        }
        laClean = false;
        if (! z) { mIn[0] = simd::peak (l, n); mIn[1] = simd::peak (r, n); }
        if (dirty) update();
        for (int s = 0; s < n; s += kSub)
        {
            const int m = std::min (kSub, n - s);
            float lvl = 0;
            if (! rms) lvl = simd::peak (l + s, r + s, m);
            else for (int i = s; i < s + m; ++i)
            {
                if (rms)
                {
                    const float p = std::max (l[i] * l[i], r[i] * r[i]);
                    rmsSum += p - rmsBuf[rmsPos]; rmsBuf[rmsPos] = p; if (++rmsPos == rmsLen) rmsPos = 0;
                }
                else lvl = std::max (lvl, std::max (std::fabs (l[i]), std::fabs (r[i])));
            }
            if (rms) lvl = std::sqrt (std::max (rmsSum, 0.0f) * invRmsLen);
            if (busLookAhead) lookAhead (l + s, r + s, m);                  // [stockgaps] detector saw the direct input
            // dB of gain reduction (<= 0). [optdsp] clearly under the threshold (0.001 dB: more than the logarithm rounds) = 0 without it
            const float want = lvl < below ? 0.0f : reduction (lvl > 1.0e-6f ? 20.0f * std::log10 (lvl) : -120.0f);
            grDb = want < grDb ? want + (grDb - want) * atkSub : want + (grDb - want) * relSub;
            if (std::fabs (grDb) < 1.0e-6f) grDb = 0;
            if (grDb != gainAt) { gainAt = grDb; gainIs = grDb == 0.0f ? 1.0f : dbToGain (grDb); }
            gain.set (gainIs * makeup); gain.begin (m); mix.set (norm[5]); mix.begin (m);
#if SP16_SIMD
            if (m == kSub)
            {
                float g[kSub], w[kSub]; gain.run (g, m); mix.run (w, m);
                const float* a = busLookAhead ? srcL : l + s; const float* b = busLookAhead ? srcR : r + s; const float32x4_t one = vdupq_n_f32 (1.0f);
                for (int i = 0; i < m; i += 4)
                {
                    const float32x4_t v = vld1q_f32 (w + i), u = vsubq_f32 (one, v), k = vld1q_f32 (g + i), x = vld1q_f32 (l + s + i), y = vld1q_f32 (r + s + i), p = vld1q_f32 (a + i), q = vld1q_f32 (b + i);
                    vst1q_f32 (l + s + i, vaddq_f32 (vmulq_f32 (x, u), vmulq_f32 (vmulq_f32 (v, p), k))); vst1q_f32 (r + s + i, vaddq_f32 (vmulq_f32 (y, u), vmulq_f32 (vmulq_f32 (v, q), k)));
                }
                gain.end(); mix.end();
                continue;
            }
#endif
            for (int i = s; i < s + m; ++i)
            {
                const float g = gain.next(), w = mix.next();
                const float sl = busLookAhead ? srcL[i - s] : l[i], sr_ = busLookAhead ? srcR[i - s] : r[i];   // [stockgaps]
                l[i] = l[i] * (1 - w) + w * sl * g; r[i] = r[i] * (1 - w) + w * sr_ * g;
            }
            gain.end(); mix.end();
        }
        if (! z) { mOut[0] = simd::peak (l, n); mOut[1] = simd::peak (r, n); }
        if (z) zeroRun = std::min (zeroRun + n, 1 << 30); else zeroRun = 0;
        quiet = z && grDb == 0.0f && (! rms || zeroRun >= rmsLen) && gain.cur == gain.target && mix.cur == mix.target
                && (! busLookAhead || (laX == (laOn() ? 0.0f : 1.0f) && (! laOn() || zeroRun >= laLen)));   // [stockgaps] ring empty
    }
    bool meters (float* inLR, float& gr, float* outLR) override   // [fxstock2]
    {
        inLR[0] = mIn[0]; inLR[1] = mIn[1]; outLR[0] = mOut[0]; outLR[1] = mOut[1]; gr = grDb;
        return true;
    }
private:
    float mIn[2] {}, mOut[2] {};
    float srcL[kSub] {}, srcR[kSub] {};
    void lookAhead (const float* l, const float* r, int m)
    {
        const float st = laOn() ? -laStep : laStep;
        float* bl = laBuf; float* br = laBuf + laLen;
        for (int i = 0; i < m; ++i)
        {
            int rd = laPos + 1; if (rd >= laLen) rd = 0;
            const float dl = bl[rd], dr = br[rd];                        // 88 samples old (stock reads one ahead)
            bl[laPos] = l[i]; br[laPos] = r[i]; laPos = rd;
            laX += st; if (laX > 1.0f) laX = 1.0f; else if (laX < 0.0f) laX = 0.0f;
            srcL[i] = dl * (1.0f - laX) + l[i] * laX; srcR[i] = dr * (1.0f - laX) + r[i] * laX;
        }
    }
    float* laBuf = nullptr;
    int laLen = 89, laPos = 0;
    float laX = 1.0f, laStep = 0.0068f;
    bool laClean = false;
    float reduction (float x) const
    {
        const float k = knee;
        if (x <= thr - k) return 0;
        if (k > 0 && x < thr + k) { const float d = x - thr + k; return (slope - 1.0f) * d * d / (4.0f * k); }
        return (slope - 1.0f) * (x - thr);
    }
    void update()
    {
        dirty = false;
        thr = (float) stepIndex (norm[0], -52, 1);
        slope = 1.0f / (0.1f * stepIndex (norm[1], 10, 301));
        const int ai = stepIndex (norm[2], 1, 1020);
        const float atkMs = ai <= 20 ? ai * 0.05f : (float) (ai - 19);
        const float relMs = (float) stepIndex (norm[3], 10, 4001);
        atkSub = std::exp (-(float) kSub / (atkMs * 0.001f * (float) sr));
        relSub = std::exp (-(float) kSub / (relMs * 0.001f * (float) sr));
        makeup = dbToGain ((float) stepIndex (norm[4], 0, 51));
        knee = raw[6] != 0 ? 18.0f : 0.0f;
        rms = raw[7] != 0;
        below = std::max (dbToGain (thr - knee - 0.001f), 0.0f);
        invRmsLen = 1.0f / (float) rmsLen;
    }
    Ramp gain, mix;
    float* rmsBuf = nullptr;
    int rmsLen = 441, rmsPos = 0;
    float rmsSum = 0, invRmsLen = 1, env = 0, grDb = 0, thr = 0, slope = 1, atkSub = 0, relSub = 0, makeup = 1, knee = 0;
    float below = 0.0f, gainAt = 0.0f, gainIs = 1.0f;                    // [optdsp]
    bool rms = false, quiet = false;
    int zeroRun = 0;
};

inline Unit* createCompressor();
inline const TypeInfo kCompressorType {
    "FxType_Compressor", "COMPRESSOR", 9,
    { { "THRESHOLD", -52, 0, 0, "" },       // dB    [fxstock2] stock on select (saved .prj): 1, 0, 0, 0, 0, 1 = 0 dB,
      { "RATIO", 10, 300, 10, "" },          // x0.1 (1.0..30.0)            1.0 : 1, 0.05 ms, 10 ms, +0 dB, MIX 100, hard, peak
      { "ATTACK", 1, 1019, 1, "" },          // idx <= 20: x0.05 ms, else idx-19 ms (0.05..1000 ms)
      { "RELEASE", 10, 4000, 10, "" },       // ms
      { "GAIN", 0, 50, 0, "" },              // make-up dB
      { "MIX RATIO", 0, 100, 100, "" },
      { "KNEE", 0, 1, 0, "bType1" },         // 0 HARD, 1 SOFT
      { "DETECT", 0, 1, 0, "bType2" },       // 0 PEAK, 1 RMS
      { "LOOK AHEAD", 0, 1, 0, "bSync" } },  // [stockgaps] stock's LookAhead, saved as bSync (button on the MASTER/SEND page only)
    createCompressor };
inline Unit* createCompressor() { return new CompressorUnit (kCompressorType); }

// ---------------------------------------------------------------------------------------------------------------------
class DuckerUnit : public StockUnit
{
public:
    static constexpr int kTrigger = 8;
    static constexpr int kSub = 16;
    explicit DuckerUnit (const TypeInfo& t) : StockUnit (t) {}
    void setParam (int index, int value) override
    {
        if (index == kTrigger) { if (value != 0) pending = true; return; }   // pulse: every call with 1 triggers
        StockUnit::setParam (index, value);
    }
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; reset(); }
    void reset() override { state = Idle; gain = 1; pending = false; dirty = true; }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        if (pending) { pending = false; if (state != Attack) { state = Attack; x = 0; startGain = gain; } }
        if (state == Idle) return;
        const bool z = allZero (l, r, n);                                   // [opt] silent input: 0 x gain = 0, state only
        if (z) FX_OPT_IDLE();
        // gain evaluated every kSub frames (exp is slow on the A9), linear in between
        for (int s = 0; s < n; s += kSub)
        {
            const int m = std::min (kSub, n - s);
            const float from = gain;
            if (state == Attack)
            {
                x += atkInc * (float) m;
                if (x >= 1.0f) { x = 0; state = Release; gain = floorGain; }
                else gain = startGain + (floorGain - startGain) * (1.0f - curve (x, cA, lnA));
            }
            else if (state == Release)
            {
                x += relInc * (float) m;
                if (x >= 1.0f) { state = Idle; gain = 1; }
                else gain = floorGain + (1.0f - floorGain) * (1.0f - curve (x, cR, lnR));
            }
            const float d = (gain - from) / (float) m;
            float g = from;
            if (! z) for (int i = s; i < s + m; ++i) { g += d; l[i] *= g; r[i] *= g; }
            if (state == Idle) break;
        }
    }
private:
    enum State { Idle, Attack, Release };
    static inline float curve (float t, float c, float lnc)
    {
        if (lnc == 0) return 1.0f - t;
        return 1.0f - (std::exp (lnc * t) - 1.0f) / (c - 1.0f);
    }
    void update()
    {
        dirty = false;
        auto c = [] (float n) { return std::pow (100.0f, 2.0f * n - 1.0f); };
        cA = c (norm[1]); cR = c (norm[3]);
        lnA = std::fabs (cA - 1.0f) < 1.0e-3f ? 0.0f : std::log (cA);
        lnR = std::fabs (cR - 1.0f) < 1.0e-3f ? 0.0f : std::log (cR);
        float aS, rS;
        if (raw[6] != 0)
        {   // sync: a sixteenth note times stock's table value ([fxstock2] tables above)
            const float six = (float) sr * 0.25f * 60.0f / (float) bpm;
            aS = six * duckSyncAttack ((int) std::floor (norm[0] * 127.0f + 0.5f));
            rS = six * duckSyncRelease ((int) std::floor (norm[2] * 127.0f + 0.5f));
        }
        else { aS = (float) sr * norm[0]; rS = (float) sr * norm[2] * 8.0f; }
        atkInc = 1.0f / std::max (1.0f, aS);
        relInc = 1.0f / std::max ((float) sr * 0.001f, rS);
        floorGain = 1.0f - norm[5];
    }
    State state = Idle;
    bool pending = false;
    float gain = 1, startGain = 1, x = 0, atkInc = 1, relInc = 1, floorGain = 1, cA = 1, cR = 1, lnA = 0, lnR = 0;
};

inline Unit* createDucker();
inline const TypeInfo kDuckerType {
    "FxType_Ducker", "DUCKER", 9,
    { { "ATTACK", 0, 10000, 300, "" },       // x0.1 ms (0..1000 ms)  [fxstock2] stock 30.0 (.03); sync: index/127 (kDuckSync)
      { "CURVE", 0, 127, 64, "" },           // attack curve 100^(2v/127-1), 64 ~ linear
      { "RELEASE", 1, 80000, 3000, "" },     // x0.1 ms (0.1..8000 ms)  [fxstock2] stock 300.0 (.037488)
      { "CURVE", 0, 127, 64, "" },           // release curve
      { "", 0, 100, 0, "" },                 // unused slot
      { "DEPTH", 0, 100, 100, "" },          // %
      { "SYNC", 0, 1, 0, "bSync" },
      { "SOURCE", 0, 16, 0, "bType1" },      // 0 NONE, v = SourceTrack v (1..16)
      { "", 0, 1, 0, "" } },                 // TRIGGER pulse (host: setParam(8, 1) on each source-track note)
    createDucker };
inline Unit* createDucker() { return new DuckerUnit (kDuckerType); }
}
