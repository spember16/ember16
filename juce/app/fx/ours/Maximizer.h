// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [master] MAXIMIZER (ours, one-file effect, uid 6): a true-peak aware look-ahead brickwall limiter with an optional
// loudness TARGET. Also the last stage of the MASTER page's chain (mix/MasterChain.h: LOUDNESS -> TARGET, CEILING).
//   knobs 1-4: GAIN (0 .. +24.0 dB drive) | CEILING (-6.0 .. 0.0 dBTP, default -1.0) | RELEASE (AUTO, 5 .. 1000 ms log) |
//              TARGET (OFF, -30 .. -5 LUFS).
// Limiter (per sample, stereo-linked):
//   x_g = x * gain (GAIN + auto gain, ramped per block). The requirement of sample j: q = max(|x_g L/R[j]|, the 4x
//   oversampled |y| of BS.1770-5 Annex 2 (fx/Loudness.h's interpolator) on both sides of j); r = min(1, ceiling / q).
//   A sliding minimum of r over W = 1.5 ms, then the release (instant down; AUTO = min of a 50 ms and a slow
//   150 ms-down / 1.5 s-up follower: short peaks recover fast, dense passages do not pump), then a W-sample moving
//   average (the attack: a ~1.5 ms raised ramp). The audio is delayed so the averaged gain reaches r exactly at its
//   sample: every sample and its interpolated neighbours stay <= the ceiling (gain smooth). A final sample clamp at the
//   ceiling is a safety net only.
//   Blocks whose 2.03 x sample peak (the interpolator's largest gain) stays below the ceiling skip the interpolator.
// Latency: W + 5 samples (1.5 ms + the interpolator's 6-sample group delay: 71 samples = 1.61 ms at 44.1 kHz). At GAIN 0,
// TARGET OFF and a signal under the ceiling the output IS the input delayed by latency() samples (gain exactly 1).
// TARGET (LUFS): auto gain 0 .. +18 dB on top of GAIN, computed from the K-weighted short-term (3 s) loudness of the
// INPUT (feed-forward: target - input - GAIN) plus a slow trim from the OUTPUT's short-term loudness (closes the loop
// over what the limiting takes away, 6 s integrator, 0 .. +12 dB, frozen while the applied gain is still more than
// 0.5 dB away from where it is heading: no wind-up); the applied auto gain follows with a 2 s time
// constant. Gated: input short-term below -50 LUFS (or silence) holds the auto gain. Runs inside this unit (no meter).
// Idle early-out: silent input and the delay line drained -> exact zeros (limiter state back at rest, auto gain held).
// Tree: "Sp16Maximizer"; stock 1.60 shows NONE and passes audio through.
#pragma once
#include <cstdio>
#include "../FxDef.h"
#include "../FxDsp.h"
#include "../Loudness.h"

namespace fx { namespace ours { namespace maximizer {

enum { Gain, Ceiling, Release, Target, kParams };
constexpr int kMaxW = 160;                                   // window up to 96 kHz (1.5 ms = 144)
constexpr int kDelay = 512;                                  // delay line (power of two) >= W + 6
constexpr int kTpDelay = 6;                                  // the interpolator's x[n - 6] .. x[n - 5]

inline float releaseMs (int v) { return v <= 0 ? 0.0f : 5.0f * std::pow (200.0f, (float) (v - 1) / 99.0f); }   // 1..100 -> 5..1000 ms
inline int targetLufs (int v) { return v <= 0 ? 0 : -31 + v; }                                                 // 1..26 -> -30..-5

class Unit final : public fx::Unit
{
public:
    void prepare (double sampleRate, int) override
    {
        fs = sampleRate;
        W = (int) std::lround (0.0015 * fs); W = W < 16 ? 16 : W > kMaxW ? kMaxW : W;
        winIn.prepare (fs, nullptr); winOut.prepare (fs, nullptr);
        times();
        reset();
        autoDb = 0.0f; trimDb = 0.0f;
    }
    void reset() override
    {
        std::memset (dl, 0, sizeof (dl)); std::memset (dr, 0, sizeof (dr)); wpos = 0; live = 0;
        std::memset (pastL, 0, sizeof (pastL)); std::memset (pastR, 0, sizeof (pastR)); tpPrev = 0.0f; before = 0.0f;
        restLimiter();
        gCur = gainTarget();
    }
    void setParam (int k, int value) override
    {
        if (k < 0 || k >= kParams || v[k] == value) return;
        v[k] = value;
        if (k == Ceiling) setCeilingDb (value * 0.1f);
        else if (k == Release) times();
        else if (k == Target) setTargetLufs ((float) targetLufs (value));
    }
    // [master] continuous values for mix/MasterChain.h (audio thread, like setParam)
    void setCeilingDb (float db) { ceil = dsp::dbToGain (db > 0.0f ? 0.0f : db); }
    void setGainDb (float db) { gainDb = db; }
    void setTargetLufs (float lufs)                           // 0 = OFF
    {
        const bool was = target != 0.0f;
        target = lufs;
        if (target != 0.0f && ! was) { winIn.restart(); winOut.restart(); }
    }
    int latency() const { return W + kTpDelay - 1; }
    float grDb() const { return grLast; }                     // gain reduction of the last block, dB <= 0
    float autoGainDb() const { return target != 0.0f ? autoDb : 0.0f; }

    bool resting() const { return inPk == 0.0f && live <= 0 && atRest && before == 0.0f && gCur == gainTarget(); }   // [optaudio] silence in changes nothing

    void process (float* L, float* R, int n) override
    {
        if (n <= 0) return;
        const float pk = simd::peak (L, R, n);
        inPk = pk;
        if (pk == 0.0f && live <= 0)
        {   // idle: delay drained; the limiter back at rest, the auto gain held
            if (! atRest) restLimiter();
            std::memset (pastL, 0, sizeof (pastL)); std::memset (pastR, 0, sizeof (pastR)); tpPrev = 0.0f; before = 0.0f;
            gCur = gainTarget(); grLast = 0.0f; outPk = 0.0f;
            return;
        }
        live = pk > 0.0f ? latency() + n : live - n;
        if (target != 0.0f) loudness (L, R, n, true);
        const float g1 = gainTarget(), g0 = gCur, dg = (g1 - g0) / (float) n;
        gCur = g1;
        const float gpk = pk * dsp::maxf (g0, g1);
        const float ct = ceil;
        const bool needTp = TruePeak::kMostGain * dsp::maxf (gpk, before) > ct;
        before = gpk;
        const auto& c = loud::truePeakFir();
        const int mask = kDelay - 1, lat = latency();
        float minS = 1.0f;
        int from = 0;
#if SP16_SIMD
        if (n + lat < kDelay) { minS = passes (L, R, n, g0, g1, dg, ct, needTp); from = n; }
#endif
        for (int i = from; i < n; ++i)
        {
            const float g = g0 == g1 ? g1 : g0 + dg * (float) (i + 1);
            const float xl = L[i] * g, xr = R[i] * g;
            dl[wpos] = xl; dr[wpos] = xr;
            // requirement of sample j = now - 6
            float q = 0.0f;
            if (needTp)
            {
                std::memmove (pastL, pastL + 1, sizeof (float) * 11); pastL[11] = xl;
                std::memmove (pastR, pastR + 1, sizeof (float) * 11); pastR[11] = xr;
                float t = 0.0f;
                for (int ph = 0; ph < 4; ++ph)
                {
                    float yl = 0.0f, yr = 0.0f;
                    for (int k = 0; k < 12; ++k) { yl += c[ph][k] * pastL[11 - k]; yr += c[ph][k] * pastR[11 - k]; }
                    t = dsp::maxf (t, dsp::maxf (std::fabs (yl), std::fabs (yr)));
                }
                const int j = (wpos - kTpDelay) & mask;
                q = dsp::maxf (dsp::maxf (t, tpPrev), dsp::maxf (std::fabs (dl[j]), std::fabs (dr[j])));
                tpPrev = t;
            }
            else
            {
                std::memmove (pastL, pastL + 1, sizeof (float) * 11); pastL[11] = xl;
                std::memmove (pastR, pastR + 1, sizeof (float) * 11); pastR[11] = xr;
                tpPrev = 0.0f;
            }
            const float r = q > ct ? ct / q : 1.0f;
            const float s = gainOf (r);
            minS = s < minS ? s : minS;
            const int o = (wpos - lat) & mask;
            float yl = dl[o], yr = dr[o];
            if (s != 1.0f)
            {
                yl *= s; yr *= s;
                yl = yl > ct ? ct : yl < -ct ? -ct : yl;               // safety net (sample peak)
                yr = yr > ct ? ct : yr < -ct ? -ct : yr;
            }
            L[i] = yl; R[i] = yr;
            wpos = (wpos + 1) & mask;
        }
        grLast = minS < 1.0f ? 20.0f * std::log10 (minS) : 0.0f;
        if (target != 0.0f) loudness (L, R, n, false);
        outPk = simd::peak (L, R, n);
        if (target != 0.0f) updateAuto (n);
    }
    bool meters (float* inLR, float& grDb, float* outLR) override
    {
        inLR[0] = inLR[1] = inPk; outLR[0] = outLR[1] = outPk; grDb = grLast;
        return true;
    }

private:
    using TruePeak = loud::TruePeak;
    double fs = 44100.0;
    int v[kParams] { 0, -10, 0, 0 };
    int W = 66;
    float ceil = 0.891250938f, gainDb = 0.0f, target = 0.0f;
    float dl[kDelay] {}, dr[kDelay] {};
    int wpos = 0, live = 0;
    float pastL[12] {}, pastR[12] {}, tpPrev = 0.0f, before = 0.0f;
    // sliding minimum (monotonic deque in a ring), release, moving average
    float dqV[256] {}; int dqI[256] {}; int dqHead = 0, dqTail = 0, idx = 0;
    float envF = 1.0f, envS = 1.0f, rcF = 0.0f, rcS = 0.0f, acS = 0.0f;
    float box[kMaxW] {}; int boxAt = 0, below = 0; double boxSum = 0.0;
    bool atRest = true;
    float gCur = 1.0f, grLast = 0.0f, inPk = 0.0f, outPk = 0.0f;
    // TARGET
    loud::Windows winIn, winOut;
    float autoDb = 0.0f, trimDb = 0.0f;

#if SP16_SIMD
    // [optdsp] the block in passes: gain, true peak (four samples side by side), the limiter's gain, the delayed output.
    // Returns the lowest gain
    float passes (float* L, float* R, int n, float g0, float g1, float dg, float ct, bool needTp)
    {
        const int mask = kDelay - 1, lat = latency();
        float runL[11 + kDelay + 4], runR[11 + kDelay + 4], q[kDelay + 4];                                 // the last 11 inputs, then this block
        std::memcpy (runL, pastL + 1, sizeof (float) * 11); std::memcpy (runR, pastR + 1, sizeof (float) * 11);
        float* xl = runL + 11; float* xr = runR + 11;
        if (g0 == g1) { int i = 0; const float32x4_t g = vdupq_n_f32 (g1); for (; i < (n & ~3); i += 4) { vst1q_f32 (xl + i, vmulq_f32 (vld1q_f32 (L + i), g)); vst1q_f32 (xr + i, vmulq_f32 (vld1q_f32 (R + i), g)); } for (; i < n; ++i) { xl[i] = L[i] * g1; xr[i] = R[i] * g1; } }
        else for (int i = 0; i < n; ++i) { const float g = g0 + dg * (float) (i + 1); xl[i] = L[i] * g; xr[i] = R[i] * g; }
        for (int i = n; i < ((n + 3) & ~3); ++i) xl[i] = xr[i] = 0.0f;
        const int first = kDelay - wpos < n ? kDelay - wpos : n;
        std::memcpy (dl + wpos, xl, sizeof (float) * (size_t) first); std::memcpy (dl, xl + first, sizeof (float) * (size_t) (n - first));
        std::memcpy (dr + wpos, xr, sizeof (float) * (size_t) first); std::memcpy (dr, xr + first, sizeof (float) * (size_t) (n - first));
        bool calm = true;                                                                                    // no requirement below 1 in this block
        if (needTp)
        {
            float32x4_t last = vdupq_n_f32 (tpPrev), top = vdupq_n_f32 (0.0f);
            float t[4];
            for (int i = 0; i < n; i += 4)
            {
                const float32x4_t v = vmaxq_f32 (loud::kTruePeak4.absFour (xl + i), loud::kTruePeak4.absFour (xr + i));
                const float32x4_t o = vmaxq_f32 (vmaxq_f32 (v, vextq_f32 (last, v, 3)), vmaxq_f32 (vabsq_f32 (vld1q_f32 (xl + i - kTpDelay)), vabsq_f32 (vld1q_f32 (xr + i - kTpDelay))));
                vst1q_f32 (q + i, o); last = v;
                if (i + 4 <= n) top = vmaxq_f32 (top, o);
            }
            vst1q_f32 (t, last); tpPrev = t[(n - 1) & 3];
            float hi = loud::TruePeak4::most (top);
            for (int i = n & ~3; i < n; ++i) hi = dsp::maxf (hi, q[i]);
            calm = ! (hi > ct);
        }
        else tpPrev = 0.0f;
        const int from = wpos - lat;
        wpos = (wpos + n) & mask;
        float low = 1.0f;
        if (calm && atRest)
        {
            idx += n;
            for (int i = 0; i < n; ++i) { const int o = (from + i) & mask; L[i] = dl[o]; R[i] = dr[o]; }
        }
        else
        {
            if (calm) for (int i = 0; i < n; ++i) q[i] = 1.0f;
            else for (int i = 0; i < n; ++i) q[i] = q[i] > ct ? ct / q[i] : 1.0f;
            low = gains (q, n);
            float a[kDelay], b[kDelay];
            const float* y = dl + (from & mask); const float* z = dr + (from & mask);
            if ((from & mask) + n > kDelay) { for (int i = 0; i < n; ++i) { const int o = (from + i) & mask; a[i] = dl[o]; b[i] = dr[o]; } y = a; z = b; }
            int i = 0;
            const float32x4_t top = vdupq_n_f32 (ct), bot = vdupq_n_f32 (-ct); const uint32x4_t one = vreinterpretq_u32_f32 (vdupq_n_f32 (1.0f));
            for (; i + 4 <= n; i += 4)
            {   // times the gain, held at the ceiling (safety net, sample peak); gain 1 = as it is
                const float32x4_t s = vld1q_f32 (q + i), u = vld1q_f32 (y + i), v = vld1q_f32 (z + i); const uint32x4_t same = vceqq_u32 (vreinterpretq_u32_f32 (s), one);
                vst1q_f32 (L + i, vbslq_f32 (same, u, vmaxq_f32 (vminq_f32 (vmulq_f32 (u, s), top), bot))); vst1q_f32 (R + i, vbslq_f32 (same, v, vmaxq_f32 (vminq_f32 (vmulq_f32 (v, s), top), bot)));
            }
            for (; i < n; ++i)
            {
                float yl = y[i], yr = z[i];
                if (q[i] != 1.0f) { yl *= q[i]; yr *= q[i]; yl = yl > ct ? ct : yl < -ct ? -ct : yl; yr = yr > ct ? ct : yr < -ct ? -ct : yr; }
                L[i] = yl; R[i] = yr;
            }
        }
        std::memcpy (pastL, runL + n - 1, sizeof (pastL)); std::memcpy (pastR, runR + n - 1, sizeof (pastR));
        return low;
    }
#endif
    float gainTarget() const
    {
        const float db = v[Gain] * 0.1f + gainDb + (target != 0.0f ? autoDb : 0.0f);
        return db == 0.0f ? 1.0f : dsp::dbToGain (db);
    }
    void times()
    {
        const float ms = releaseMs (v[Release]);
        rcF = 1.0f - std::exp (-1.0f / (float) ((ms > 0.0f ? ms : 50.0f) * 0.001 * fs));
        rcS = 1.0f - std::exp (-1.0f / (float) (1.5 * fs));
        acS = 1.0f - std::exp (-1.0f / (float) (0.15 * fs));
    }
    void restLimiter()
    {
        dqHead = dqTail = 0; idx = 0;
        envF = envS = 1.0f;
        for (int i = 0; i < W; ++i) box[i] = 1.0f;
        boxAt = 0; below = 0; boxSum = W; atRest = true;
    }
    // one requirement in -> the gain for the sample leaving the delay
    inline float gainOf (float r)
    {
        if (r == 1.0f && atRest) { ++idx; return 1.0f; }
        atRest = false;
        // sliding minimum over W
        while (dqTail != dqHead && dqV[(dqTail - 1) & 255] >= r) --dqTail;
        dqV[dqTail & 255] = r; dqI[dqTail & 255] = idx; ++dqTail;
        while (dqI[dqHead & 255] <= idx - W) ++dqHead;
        const float m = dqV[dqHead & 255];
        ++idx;
        // release (instant down)
        float e;
        if (v[Release] <= 0)
        {
            envF = m < envF ? m : envF + rcF * (m - envF);
            envS = m < envS ? envS + acS * (m - envS) : envS + rcS * (m - envS);
            e = envF < envS ? envF : envS;
            if (e > m) e = m;                                          // never above the requirement
        }
        else { envF = m < envF ? m : envF + rcF * (m - envF); e = envF; }
        if (m == 1.0f)
        {   // land exactly on unity (an exponential release never does)
            if (envF > 0.99999f) envF = 1.0f;
            if (envS > 0.99999f) envS = 1.0f;
            if (e > 0.99999f) e = 1.0f;
        }
        // moving average over W
        const float old = box[boxAt];
        if (old < 1.0f) --below;
        if (e < 1.0f) ++below;
        box[boxAt] = e; boxAt = boxAt + 1 == W ? 0 : boxAt + 1;
        boxSum += (double) e - (double) old;
        if (below == 0)
        {
            boxSum = W;
            if (envF == 1.0f && (v[Release] > 0 || envS == 1.0f) && m == 1.0f) { envS = 1.0f; atRest = true; dqHead = dqTail = 0; }
            return 1.0f;
        }
        return (float) (boxSum / W);
    }
    // [optdsp] gainOf for n requirements in place (its state in locals: the A9 waits for every value that goes through
    // memory); returns the lowest gain
    float gains (float* q, int n)
    {
        float low = 1.0f, eF = envF, eS = envS; int id = idx, head = dqHead, tail = dqTail, at = boxAt, bel = below; double sum = boxSum; bool rest = atRest;
        const bool autoRel = v[Release] <= 0; const float rF = rcF, rS = rcS, aS = acS; const int w = W; const double dw = w;
        float top = tail != head ? dqV[(tail - 1) & 255] : 0.0f;                // the newest of the deque
        for (int i = 0; i < n; ++i)
        {
            const float r = q[i];
            if (rest && r == 1.0f) { ++id; continue; }
            rest = false;
            while (tail != head && top >= r) { --tail; top = tail != head ? dqV[(tail - 1) & 255] : 0.0f; }
            dqV[tail & 255] = r; dqI[tail & 255] = id; ++tail; top = r;
            while (dqI[head & 255] <= id - w) ++head;
            const float m = dqV[head & 255];
            ++id;
            float e;
            eF = m < eF ? m : eF + rF * (m - eF);
            if (autoRel)
            {
                eS = m < eS ? eS + aS * (m - eS) : eS + rS * (m - eS);
                e = eF < eS ? eF : eS;
                if (e > m) e = m;
            }
            else e = eF;
            if (m == 1.0f)
            {
                if (eF > 0.99999f) eF = 1.0f;
                if (eS > 0.99999f) eS = 1.0f;
                if (e > 0.99999f) e = 1.0f;
            }
            const float old = box[at];
            if (old < 1.0f) --bel;
            if (e < 1.0f) ++bel;
            box[at] = e; at = at + 1 == w ? 0 : at + 1;
            sum += (double) e - (double) old;
            if (bel == 0)
            {
                sum = dw;
                if (eF == 1.0f && (! autoRel || eS == 1.0f) && m == 1.0f) { eS = 1.0f; rest = true; head = tail = 0; }
                q[i] = 1.0f;
                continue;
            }
            const float s = (float) (sum / dw);
            q[i] = s; low = s < low ? s : low;
        }
        envF = eF; envS = eS; idx = id; dqHead = head; dqTail = tail; boxAt = at; below = bel; boxSum = sum; atRest = rest;
        return low;
    }
    void loudness (const float* L, const float* R, int n, bool in) { (in ? winIn : winOut).process (L, R, n); }
    void updateAuto (int n)
    {
        const float sIn = winIn.shortTerm(), sOut = winOut.shortTerm();
        if (! (sIn > -50.0f)) return;                                  // gate: hold in silence / very quiet input
        const float dt = (float) (n / fs);
        const float ff = target - sIn - v[Gain] * 0.1f - gainDb;
        if (winOut.shortTermFull() && autoDb > 0.0f && autoDb < 18.0f && std::fabs (ff + trimDb - autoDb) < 0.5f)
        {   // the slow trim: what the limiting takes away (only once the applied gain has caught up: no wind-up)
            trimDb += (target - sOut) * dt / 6.0f;
            trimDb = trimDb < 0.0f ? 0.0f : trimDb > 12.0f ? 12.0f : trimDb;
        }
        float want = ff + trimDb;
        want = want < 0.0f ? 0.0f : want > 18.0f ? 18.0f : want;
        autoDb += (want - autoDb) * (1.0f - std::exp (-dt / 2.0f));
    }
};

inline void format (char* o, int k, int val, const int*, double)
{
    switch (k)
    {
        case Gain:    std::snprintf (o, 16, val == 0 ? "0.0dB" : "+%.1fdB", val * 0.1); break;
        case Ceiling: std::snprintf (o, 16, "%.1fdB", val * 0.1); break;
        case Release: if (val <= 0) std::snprintf (o, 16, "AUTO"); else std::snprintf (o, 16, "%dms", (int) std::lround (releaseMs (val))); break;
        case Target:  if (val <= 0) std::snprintf (o, 16, "OFF"); else std::snprintf (o, 16, "%dLUFS", targetLufs (val)); break;
        default:      std::snprintf (o, 16, "%d", val); break;
    }
}

inline const TypeInfo& type()
{
    static const TypeInfo t { "Sp16Maximizer", "MAXIMIZER", kParams, {
        { "GAIN", 0, 240, 0, "" }, { "CEILING", -60, 0, -10, "" }, { "RELEASE", 0, 100, 0, "" }, { "TARGET", 0, 26, 0, "" } },
        [] () -> fx::Unit* { return new Unit(); } };
    return t;
}

inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.type = &type();
        x.uid = 6;                                      // NEVER change: LFO ids 580..615 (fx/FxDef.h)
        x.abbr = "MAX";
        const char* pa[kParams] = { "DRV", "CEIL", "REL", "TGT" };   // "MAX2 GAIN" is 88 px > the 87 px dock box
        for (int k = 0; k < kParams; ++k) x.pabbr[k] = pa[k];
        x.lfoMask = (1u << Gain) | (1u << Ceiling);     // RELEASE (AUTO step) / TARGET (OFF step) are no destinations
        x.format = format;
        return x;
    }();
    return d;
}
}}}

SP16_REGISTER_FX (Maximizer, fx::ours::maximizer::def());
