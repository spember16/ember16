// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxstock] Shared DSP pieces for the stock insert effects (fx/stock/*.h). Plain C++, no JUCE, no allocation after
//
// Parameter domain (the fx::Unit contract): every value is the integer stock's UI steps through. Stock stores each
// of the six knob values as a double in 0..1 inside the InsertFx node's "params" blob; that double is exactly
// (v - min) / (max - min) for the ParamInfo range we give, so loading = min + round(norm * (max - min)). Inside a
// address the mapping was read from).
#pragma once
#include "../../Simd.h"                                   // [optaudio]
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include "../FxUnit.h"
#include "../EchoTimes.h"               // [echotimes]

namespace fx::stock
{
constexpr float kPi = 3.14159265358979f;
constexpr float kTwoPi = 6.28318530717959f;
constexpr int kCtl = 32;          // control-rate sub-block: coefficients/LFO/gain ramps are updated every 32 frames

inline float clampf (float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
// [optaudio] std::floor for |x| < 2^31 without the library call (the A9 has no rounding instruction; it was up to 6 calls a
// sample in the modulated delays)
inline float floorOf (float x) { const float f = (float) (int) x; return f > x ? f - 1.0f : f; }
inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
// denormal guard: an inaudible constant added inside recursive paths (cheaper than FTZ checks per sample)
constexpr float kAntiDenormal = 1.0e-18f;

// [opt] idle early-out (OPTIMIZATION_NOTES A2). A Unit skips its DSP when its input block is exactly zero and its own
// state can no longer sound: units with an exact zero fixed point (CHORUS, COMPRESSOR, DUCKER, RING MOD, TREMOLO,
// AUTO PAN, LIMITER) skip only once they are on it, so their output stays bit-identical; units that never reach exact
// zero (kAntiDenormal / decaying tails: DELAY, FLANGER, PHASER, DISTORTION, 2BAND EQ, FILTER, LO-FI, AUTO WAH) skip
// once their tail is below kQuiet (delay lines, -120 dBFS) / kQuietState (recursive filter states) and output exact
// zeros. In both cases the control-rate state (LFO phase, Ramp targets, glides, auto-gain) keeps advancing with the
// same arithmetic, so a sound after the silence starts exactly where it would have.
#ifdef FX_OPT_COUNT                                       // tests: count the blocks that took an idle path
inline long fxIdleBlocks = 0;
#define FX_OPT_IDLE() (++fx::stock::fxIdleBlocks)
#else
#define FX_OPT_IDLE() ((void) 0)
#endif
constexpr float kQuiet = 1.0e-6f;
constexpr float kQuietState = 1.0e-9f;
// true when every sample is exactly 0 (stops at the first non-zero one: a sounding block pays one compare)
inline bool allZero (const float* l, const float* r, int n)
{
    for (int i = 0; i < n; ++i) if (l[i] != 0.0f || r[i] != 0.0f) return false;
    return true;
}
inline float absMax (float a, float b) { return std::max (std::fabs (a), std::fabs (b)); }

// norm 0..1 of an integer against its ParamInfo range (what stock stores)
inline float normOf (const ParamInfo& p, int v)
{
    v = echoStored (p, v);                                               // [echotimes] an added TIME: stock's nearest entry
    const int span = p.maxValue - p.minValue;
    return span <= 0 ? 0.0f : clampf ((float) (v - p.minValue) / (float) span, 0.0f, 1.0f);
}
inline int stepIndex (float norm, int begin, int endExclusive)
{
    return begin + (int) std::floor (norm * (float) (endExclusive - 1 - begin) + 0.5f);
}
inline float freqOf (float norm) { return 20.0f * std::pow (1000.0f, norm); }

// fast sine for LFOs: x in cycles (any value), 5th order odd polynomial on the folded phase, error < 0.0002
inline float sinCycle (float x)
{
    x -= floorOf (x);                 // 0..1
    float t = x < 0.5f ? x : x - 1.0f;   // -0.5..0.5
    // fold to -0.25..0.25 (quarter wave)
    if (t > 0.25f) t = 0.5f - t; else if (t < -0.25f) t = -0.5f - t;
    const float y = t * kTwoPi, y2 = y * y;
    return y * (1.0f - y2 * (1.0f / 6.0f - y2 * (1.0f / 120.0f - y2 * (1.0f / 5040.0f - y2 * (1.0f / 362880.0f)))));
}

#if SP16_SIMD
// [optdsp] sinCycle of four phases >= 0
static inline float32x4_t sinCycle4 (float32x4_t x)
{
    x = vsubq_f32 (x, vcvtq_f32_s32 (vcvtq_s32_f32 (x)));                                              // (>= 0: the integer part is the floor)
    const float32x4_t half = vdupq_n_f32 (0.5f), one = vdupq_n_f32 (1.0f);
    const uint32x4_t low = vcltq_s32 (vreinterpretq_s32_f32 (x), vreinterpretq_s32_f32 (half));        // compares as integers: gcc makes float ones scalar code
    const float32x4_t t = vbslq_f32 (low, x, vsubq_f32 (x, one));
    const uint32x4_t b = vreinterpretq_u32_f32 (t), sign = vandq_u32 (b, vdupq_n_u32 (0x80000000u)), far = vcgtq_u32 (vbicq_u32 (b, vdupq_n_u32 (0x80000000u)), vreinterpretq_u32_f32 (vdupq_n_f32 (0.25f)));
    const float32x4_t f = vsubq_f32 (vreinterpretq_f32_u32 (vorrq_u32 (sign, vreinterpretq_u32_f32 (half))), t);
    const float32x4_t y = vmulq_n_f32 (vbslq_f32 (far, f, t), kTwoPi), y2 = vmulq_f32 (y, y);
    float32x4_t p = vsubq_f32 (vdupq_n_f32 (1.0f / 5040.0f), vmulq_n_f32 (y2, 1.0f / 362880.0f));
    p = vsubq_f32 (vdupq_n_f32 (1.0f / 120.0f), vmulq_f32 (y2, p)); p = vsubq_f32 (vdupq_n_f32 (1.0f / 6.0f), vmulq_f32 (y2, p));
    return vmulq_f32 (y, vsubq_f32 (one, vmulq_f32 (y2, p)));
}
#endif

// tempo-synced cycle lengths in BEATS (quarter notes). Stock keeps these as packed {num,den} uint16 pairs in tables its
struct SyncTable { const float* beats; int n; };
inline float syncBeats (const SyncTable& t, float norm) { return t.beats[std::clamp ((int) std::floor (norm * (t.n - 1) + 0.5f), 0, t.n - 1)]; }

// [echotimes] DELAY / SEND DELAY TIME with SYNC on: beats of a value (stock's entry, or one of ours)
inline float echoBeats (const ParamInfo& p, int v) { return (float) echoEntry (*p.times, echoIndex (p, v)).beats; }

// ---- smoothed value: linear ramp over one control block -----------------------------------------------------------
struct Ramp
{
    float cur = 0, target = 0, step = 0;
    void set (float v) { target = v; }
    void snap (float v) { cur = target = v; step = 0; }
    void begin (int n) { step = (target - cur) / (float) n; }
    float next() { cur += step; return cur; }
    void end() { cur = target; }
    // [optdsp] the next n values (one after the other: the sums round)
    void run (float* o, int n)
    {
        int i = 0;
        if (step == 0.0f)
        {
#if SP16_SIMD
            const float32x4_t c = vdupq_n_f32 (cur + step); for (; i + 4 <= n; i += 4) vst1q_f32 (o + i, c);
#endif
        }
        for (; i < n; ++i) { cur += step; o[i] = cur; }
    }
};

#if SP16_SIMD
// [optdsp] z += a * (x - z) + kAntiDenormal for both channels, x[i] -> z after it (in place)
inline void onePoles (float* l, float* r, int m, float a, float& zl, float& zr)
{
    float32x2_t z = simd::pair (zl, zr); const float32x2_t A = vdup_n_f32 (a), K = vdup_n_f32 (kAntiDenormal);
    simd::pairs (l, r, m, [&] (float32x2_t x) { z = vadd_f32 (z, vadd_f32 (vmul_f32 (A, vsub_f32 (x, z)), K)); return z; });
    simd::unpair (z, zl, zr);
}
// io[i] = a[i] * io[i] + b[i] * y[i]
inline void mixRun (float* io, const float* a, const float* b, const float* y, int m)
{
    int i = 0;
    for (; i + 4 <= m; i += 4) vst1q_f32 (io + i, vaddq_f32 (vmulq_f32 (vld1q_f32 (a + i), vld1q_f32 (io + i)), vmulq_f32 (vld1q_f32 (b + i), vld1q_f32 (y + i))));
    for (; i < m; ++i) io[i] = a[i] * io[i] + b[i] * y[i];
}
#endif

// ---- biquad (RBJ cookbook, transposed direct form II) --------------------------------------------------------------
struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float zL1 = 0, zL2 = 0, zR1 = 0, zR2 = 0;
    enum Type { LowPass, HighPass, BandPass, Peak, LowShelf, HighShelf, Through };
    void reset() { zL1 = zL2 = zR1 = zR2 = 0; }
    void design (Type t, float freq, float q, float gainDb, float sr)
    {
        if (t == Through) { b0 = 1; b1 = b2 = a1 = a2 = 0; return; }
        freq = clampf (freq, 10.0f, sr * 0.49f);
        q = std::max (q, 0.05f);
        const float w = kTwoPi * freq / sr, cw = std::cos (w), sw = std::sin (w), alpha = sw / (2.0f * q);
        const float A = std::pow (10.0f, gainDb / 40.0f);
        float nb0, nb1, nb2, na0, na1, na2;
        switch (t)
        {
            case LowPass:  nb0 = (1 - cw) * 0.5f; nb1 = 1 - cw; nb2 = nb0; na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha; break;
            case HighPass: nb0 = (1 + cw) * 0.5f; nb1 = -(1 + cw); nb2 = nb0; na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha; break;
            case BandPass: nb0 = alpha; nb1 = 0; nb2 = -alpha; na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha; break;   // 0 dB peak
            case Peak:     nb0 = 1 + alpha * A; nb1 = -2 * cw; nb2 = 1 - alpha * A; na0 = 1 + alpha / A; na1 = -2 * cw; na2 = 1 - alpha / A; break;
            case LowShelf:
            {
                const float s = 2 * std::sqrt (A) * alpha;
                nb0 = A * ((A + 1) - (A - 1) * cw + s); nb1 = 2 * A * ((A - 1) - (A + 1) * cw); nb2 = A * ((A + 1) - (A - 1) * cw - s);
                na0 = (A + 1) + (A - 1) * cw + s; na1 = -2 * ((A - 1) + (A + 1) * cw); na2 = (A + 1) + (A - 1) * cw - s; break;
            }
            case HighShelf:
            default:
            {
                const float s = 2 * std::sqrt (A) * alpha;
                nb0 = A * ((A + 1) + (A - 1) * cw + s); nb1 = -2 * A * ((A - 1) + (A + 1) * cw); nb2 = A * ((A + 1) + (A - 1) * cw - s);
                na0 = (A + 1) - (A - 1) * cw + s; na1 = 2 * ((A - 1) - (A + 1) * cw); na2 = (A + 1) - (A - 1) * cw - s; break;
            }
        }
        const float inv = 1.0f / na0;
        b0 = nb0 * inv; b1 = nb1 * inv; b2 = nb2 * inv; a1 = na1 * inv; a2 = na2 * inv;
    }
    inline float tickL (float x) { const float y = b0 * x + zL1; zL1 = b1 * x - a1 * y + zL2; zL2 = b2 * x - a2 * y; return y; }
    inline float tickR (float x) { const float y = b0 * x + zR1; zR1 = b1 * x - a1 * y + zR2; zR2 = b2 * x - a2 * y; return y; }
    void process (float* l, float* r, int n)
    {
#if SP16_SIMD
        // [optaudio] both channels in one register: the same products and sums
        float32x2_t s1 = simd::pair (zL1 + kAntiDenormal, zR1 + kAntiDenormal), s2 = simd::pair (zL2, zR2);
        const float32x2_t c0 = vdup_n_f32 (b0), c1 = vdup_n_f32 (b1), c2 = vdup_n_f32 (b2), d1 = vdup_n_f32 (a1), d2 = vdup_n_f32 (a2);   // (B0 is a termios macro)
        simd::pairs (l, r, n, [&] (float32x2_t x)
        {
            const float32x2_t y = vadd_f32 (vmul_f32 (c0, x), s1);
            s1 = vadd_f32 (vsub_f32 (vmul_f32 (c1, x), vmul_f32 (d1, y)), s2);
            s2 = vsub_f32 (vmul_f32 (c2, x), vmul_f32 (d2, y));
            return y;
        });
        simd::unpair (s1, zL1, zR1); simd::unpair (s2, zL2, zR2);
        return;
#endif
        float l1 = zL1 + kAntiDenormal, l2 = zL2, r1 = zR1 + kAntiDenormal, r2 = zR2;
        for (int i = 0; i < n; ++i)
        {
            const float xl = l[i], yl = b0 * xl + l1; l1 = b1 * xl - a1 * yl + l2; l2 = b2 * xl - a2 * yl; l[i] = yl;
            const float xr = r[i], yr = b0 * xr + r1; r1 = b1 * xr - a1 * yr + r2; r2 = b2 * xr - a2 * yr; r[i] = yr;
        }
        zL1 = l1; zL2 = l2; zR1 = r1; zR2 = r2;
    }
};

inline bool biquadQuiet (const Biquad& q) { return std::max (absMax (q.zL1, q.zL2), absMax (q.zR1, q.zR2)) < kQuietState; }

// ---- one-pole low-pass / high-pass (stereo state) ----------------------------------------------------------------
struct OnePole
{
    float a = 0, zl = 0, zr = 0;     // y += a * (x - y)
    void setFreq (float f, float sr) { a = 1.0f - std::exp (-kTwoPi * clampf (f, 1.0f, sr * 0.49f) / sr); }
    void reset() { zl = zr = 0; }
};

// ---- fractional delay line (stereo, power-of-two ring) ---------------------------------------------------------------
struct DelayLine
{
    float* bufL = nullptr; float* bufR = nullptr; int mask = 0, w = 0;
    ~DelayLine() { delete[] bufL; delete[] bufR; }
    void allocate (int minSamples)      // loader thread
    {
        int n = 1; while (n < minSamples + 4) n <<= 1;
        delete[] bufL; delete[] bufR;
        bufL = new float[n]; bufR = new float[n]; mask = n - 1; clear();
    }
    void clear() { if (bufL) { std::memset (bufL, 0, sizeof (float) * (mask + 1)); std::memset (bufR, 0, sizeof (float) * (mask + 1)); } w = 0; }
    // [stopkill] clear() in steps of 8192 frames (64 KB, both channels); true = done (then w = 0, as clear())
    static constexpr int kClearStep = 8192;
    bool clearStep (int step)
    {
        if (bufL == nullptr) { w = 0; return true; }
        const int n = mask + 1, a = step * kClearStep, k = std::min (kClearStep, n - a);
        if (k > 0) { std::memset (bufL + a, 0, sizeof (float) * (size_t) k); std::memset (bufR + a, 0, sizeof (float) * (size_t) k); }
        if (a + kClearStep < n) return false;
        w = 0; return true;
    }
    inline void push (float l, float r) { bufL[w] = l; bufR[w] = r; w = (w + 1) & mask; }
    inline float readL (float d) const { return read (bufL, d); }
    inline float readR (float d) const { return read (bufR, d); }
    inline float read (const float* b, float d) const
    {
        const float pos = (float) w - d;
        const float fl = floorOf (pos);
        const int i0 = (int) fl & mask, i1 = (i0 + 1) & mask;
        const float f = pos - fl;
        return b[i0] + f * (b[i1] - b[i0]);
    }
    // [optdsp] read (b, d) for the write positions w .. w + m - 1 (no wrap of w inside: runFits), all from frames already
    // written (d > m). While (float) w - d keeps its sign and rounds the same way the fraction is one number: a plain
    // block; else (a few blocks a turn of the ring) sample by sample. The same bits as read()
    bool runFits (int m) const { return w + m <= mask + 1; }
    void readRun (const float* b, float d, int m, float* out) const
    {
        int i = 0;
#if SP16_SIMD
        const float p0 = (float) w - d, p1 = (float) (w + m - 1) - d, l0 = floorOf (p0), l1 = floorOf (p1), f = p0 - l0;
        const int k = (int) l0 & mask;
        if (f == p1 - l1 && (p0 < 0.0f) == (p1 < 0.0f) && (int) l1 - (int) l0 == m - 1 && k + m <= mask)
        {
            const float* q = b + k; const float32x4_t vf = vdupq_n_f32 (f);
            for (; i + 8 <= m; i += 8)
            {
                __builtin_prefetch (q + i + 40);
                const float32x4_t x = vld1q_f32 (q + i), y = vld1q_f32 (q + i + 4), x1 = vld1q_f32 (q + i + 1), y1 = vld1q_f32 (q + i + 5);
                vst1q_f32 (out + i, simd::mla (x, vsubq_f32 (x1, x), vf)); vst1q_f32 (out + i + 4, simd::mla (y, vsubq_f32 (y1, y), vf));
            }
            for (; i < m; ++i) out[i] = q[i] + f * (q[i + 1] - q[i]);
            return;
        }
#endif
        for (; i < m; ++i)
        {
            const float pos = (float) (w + i) - d, fl = floorOf (pos); const int i0 = (int) fl & mask, i1 = (i0 + 1) & mask; const float f = pos - fl;
            out[i] = b[i0] + f * (b[i1] - b[i0]);
        }
    }
    // the same with the delay moving: d += step before each read; d ends as the loop leaves it
    void readGlide (float d, float step, int m, float* l, float* r) const
    {
        if (step == 0.0f) { readRun (bufL, d + step, m, l); readRun (bufR, d + step, m, r); return; }
        for (int i = 0; i < m; ++i)
        {
            d += step;
            const float pos = (float) (w + i) - d, fl = floorOf (pos); const int i0 = (int) fl & mask, i1 = (i0 + 1) & mask; const float f = pos - fl;
            l[i] = bufL[i0] + f * (bufL[i1] - bufL[i0]); r[i] = bufR[i0] + f * (bufR[i1] - bufR[i0]);
        }
    }
    void moved (int m) { w = (w + m) & mask; }
    // Hermite (4 point) read: better than stock for modulated delays (less HF loss / zipper)
    inline float readHermite (const float* b, float d) const
    {
        const float pos = (float) w - d;
        const float fl = floorOf (pos);
        const int i1 = (int) fl & mask, i0 = (i1 - 1) & mask, i2 = (i1 + 1) & mask, i3 = (i1 + 2) & mask;
        const float f = pos - fl, y0 = b[i0], y1 = b[i1], y2 = b[i2], y3 = b[i3];
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
};

// ---- base with the integer -> norm bookkeeping every stock Unit shares --------------------------------------------
class StockUnit : public Unit
{
public:
    explicit StockUnit (const TypeInfo& t) : info (t)
    {
        for (int i = 0; i < kMaxParams; ++i) { raw[i] = info.params[i].defaultValue; norm[i] = normOf (info.params[i], raw[i]); }
    }
    void setParam (int index, int value) override
    {
        if (index < 0 || index >= info.numParams) return;
        const auto& p = info.params[index];
        value = clampValue (p, value);                                   // [echotimes] an added TIME code passes
        if (raw[index] == value) return;
        raw[index] = value; norm[index] = normOf (p, value); dirty = true;
    }
    void setTempo (double b) override { if (b > 1.0 && std::fabs (b - bpm) > 1.0e-6) { bpm = b; dirty = true; } }
protected:
    const TypeInfo& info;
    int raw[kMaxParams] {};
    float norm[kMaxParams] {};
    double sr = 44100.0, bpm = 120.0;
    int maxBlock = 256;
    bool dirty = true;
};
}
