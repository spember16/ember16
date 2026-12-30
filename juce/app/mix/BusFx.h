// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixout] The MIXER's bus effect (FX SETTING: one effect, on the SEND bus or on the MASTER bus) - stock's bank.
//
// so they reuse our insert Units (fx/stock/*). The delay and the reverb are send-only classes: SendDelayUnit and
// SendReverbUnit below. Tree: SceneDataN > SendFx / MasterFx {effectType, bSync, bBypass, bType1, bType2, params = six
// [name, double]}; stock names the send delay / reverb params (DelayTime .. DelayMixRatio, ReverbPreDelay ..
// ReverbMixRatio), "None" where it never wrote one; we read by position (UNVERIFIED for "None" slots with values).
//
// Plain C++ (no JUCE): tools/mixbus_test.cpp runs it on the Mac.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include "../fx/stock/StockFx.h"

namespace mix
{
using fx::TypeInfo;
using fx::Unit;
using namespace fx::stock;

// ---------------------------------------------------------------------------------------------------------------------
//          clamped 10 .. 4000 (below 10 -> 10).
//   FEEDBACK = norm (0..1, not stepped)
//   LO CUT  high-pass index int((1 - (1 - norm)^4) * 999) + 1 of 1000 log steps 1 Hz .. 1 kHz (type 0)
//   SPREAD  read by the process code we did not decode: ours = L/R cross-feedback (0 = straight, 100 = ping-pong),
//           UNVERIFIED
//   MIX     norm < 0.75: dry 1, wet norm * 4/3; else wet 1, dry 1 - (norm - 0.75) * 4 (same law as the insert delay)
inline const float kSendDelaySync[8] = { 0.125f, 0.25f, 0.5f, 0.75f, 1.0f, 2.0f, 4.0f, 8.0f };   // beats: stock (emulator) 1/8 1/4 1/2 3/4 1/1 2/1 4/1 8/1

class SendDelayUnit : public StockUnit
{
public:
    explicit SendDelayUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; line.allocate ((int) (sr * 4.02) + 8); reset(); }
    bool resetStep (int step) override                                     // [stopkill] the 2 MB line in 32 steps
    {
        if (! line.clearStep (step)) return false;
        hiL = hiR = 0; loL = loR = 0; first = true; dirty = true; quiet = false; sinceLoud = 0; snap = true;
        return true;
    }
    void reset() override
    {
        line.clear(); hiL = hiR = 0; loL = loR = 0; first = true; dirty = true; quiet = false; sinceLoud = 0; snap = true;
    }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        const bool z = allZero (l, r, n);
        if (quiet && z) { FX_OPT_IDLE(); idle (n); return; }
        quiet = false;
        float loud = 0.0f;
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            const float from = cur;
            glide (m);
            const float dstep = (cur - from) / (float) m;
            float d = from;
            fbR.set (fb); fbR.begin (m); dry.set (dryT); dry.begin (m); wet.set (wetT); wet.begin (m);
#if SP16_SIMD
            if (line.runFits (m) && std::min (from, cur) > (float) (m + 2))
            {   // [optdsp] as the insert DELAY: read, filter, write, mix
                float yl[kCtl], yr[kCtl], f[kCtl], gd[kCtl], gw[kCtl];
                line.readGlide (from, dstep, m, yl, yr);
                {
                    float32x2_t h = simd::pair (hiL, hiR), o = simd::pair (loL, loR); const float32x2_t A = vdup_n_f32 (hiA), B = vdup_n_f32 (loA), K = vdup_n_f32 (kAntiDenormal);
                    simd::pairs (yl, yr, m, [&] (float32x2_t x)
                    {
                        h = vadd_f32 (h, vadd_f32 (vmul_f32 (A, vsub_f32 (x, h)), K)); o = vadd_f32 (o, vadd_f32 (vmul_f32 (B, vsub_f32 (h, o)), K));
                        return vsub_f32 (h, o);
                    });
                    simd::unpair (h, hiL, hiR); simd::unpair (o, loL, loR);
                }
                if (z) loud = std::max (loud, simd::peak (yl, yr, m));
                fbR.run (f, m); dry.run (gd, m); wet.run (gw, m);
                float* wl = line.bufL + line.w; float* wr = line.bufR + line.w; const float* xl = l + s; const float* xr = r + s;
                const float a = 1.0f - spread, b = spread;
                int i = 0;
                for (; i + 4 <= m; i += 4)
                {
                    const float32x4_t g = vld1q_f32 (f + i), p = vld1q_f32 (yl + i), q = vld1q_f32 (yr + i);
                    vst1q_f32 (wl + i, simd::mla (vld1q_f32 (xl + i), g, vaddq_f32 (vmulq_n_f32 (p, a), vmulq_n_f32 (q, b))));
                    vst1q_f32 (wr + i, simd::mla (vld1q_f32 (xr + i), g, vaddq_f32 (vmulq_n_f32 (q, a), vmulq_n_f32 (p, b))));
                }
                for (; i < m; ++i) { wl[i] = xl[i] + f[i] * (a * yl[i] + b * yr[i]); wr[i] = xr[i] + f[i] * (a * yr[i] + b * yl[i]); }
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
                float yl = line.readL (d), yr = line.readR (d);
                hiL += hiA * (yl - hiL) + kAntiDenormal; hiR += hiA * (yr - hiR) + kAntiDenormal;       // HI CUT
                // LO CUT: one-pole high-pass (y = x - lowpass(x))
                loL += loA * (hiL - loL) + kAntiDenormal; loR += loA * (hiR - loR) + kAntiDenormal;
                yl = hiL - loL; yr = hiR - loR;
                if (z) loud = std::max (loud, absMax (yl, yr));
                const float xl = l[s + i], xr = r[s + i];
                const float bl = (1.0f - spread) * yl + spread * yr, br = (1.0f - spread) * yr + spread * yl;
                line.push (xl + f * bl, xr + f * br);
                l[s + i] = gd * xl + gw * yl; r[s + i] = gd * xr + gw * yr;
            }
            fbR.end(); dry.end(); wet.end();
        }
        if (z && loud < kQuiet) { sinceLoud += n; quiet = sinceLoud > line.mask; } else sinceLoud = 0;
    }
    float delayMs() const { return target / (float) sr * 1000.0f; }    // tests
private:
    void glide (int m)
    {
        if (first) { cur = target; first = false; }
        else cur += (target - cur) * (1.0f - std::exp (-(float) m / (0.04f * (float) sr)));
    }
    void idle (int n)
    {
        for (int s = 0; s < n; s += kCtl)
        {
            glide (std::min (kCtl, n - s));
            fbR.set (fb); fbR.end(); dry.set (dryT); dry.end(); wet.set (wetT); wet.end();
        }
        line.w = (line.w + n) & line.mask;
    }
    void update()
    {
        dirty = false;
        float ms;
        if (raw[6] != 0)
        {
            ms = echoBeats (info.params[0], raw[0]) * 60000.0f / (float) bpm;      // [echotimes] stock's 8 + ours
            ms = ms < 10.0f ? 10.0f : std::min (ms, 4000.0f);
        }
        else ms = (float) stepIndex (norm[0], 10, 4001);
        target = std::max (1.0f, ms * 0.001f * (float) sr);
        fb = std::min (norm[1], 0.995f);
        const int hiIdx = (int) (norm[2] * 999.0f) + 1;                        // 1..1000
        const float hiHz = 2000.0f * std::pow (10.0f, (float) (hiIdx - 1) / 999.0f);
        hiA = hiIdx >= 1000 ? 1.0f : 1.0f - std::exp (-kTwoPi * std::min (hiHz, (float) sr * 0.45f) / (float) sr);
        const float x = 1.0f - norm[3];
        const int loIdx = (int) ((1.0f - x * x * x * x) * 999.0f) + 1;         // 1..1000
        const float loHz = std::pow (1000.0f, (float) (loIdx - 1) / 999.0f);   // 1 Hz .. 1 kHz
        loA = 1.0f - std::exp (-kTwoPi * loHz / (float) sr);
        spread = 0.5f * norm[4];
        const float mx = norm[5];
        if (mx < 0.75f) { dryT = 1.0f; wetT = mx * (4.0f / 3.0f); } else { wetT = 1.0f; dryT = 1.0f - (mx - 0.75f) * 4.0f; }
        if (snap) { snap = false; fbR.snap (fb); dry.snap (dryT); wet.snap (wetT); }    // fresh unit: no fade-in
    }
    DelayLine line;
    Ramp fbR, dry, wet;
    float target = 1, cur = 1, fb = 0, hiA = 1, loA = 0, spread = 0, hiL = 0, hiR = 0, loL = 0, loR = 0;
    float dryT = 1, wetT = 0;
    bool first = true, quiet = false, snap = true;
    int sinceLoud = 0;
};

inline Unit* createSendDelay();
inline const TypeInfo kSendDelayType {
    "Delay", "DELAY", 7,
    // defaults: stock's fresh pick (emulator, MASTER/SEND FX page): 500, 70, 100, 0, 0, MIX 50
    { { "TIME", 10, 4000, 500, "", &fx::kSendDelayTimes },   // ms (SYNC: stock's 8 note values + ours)
      { "FEEDBACK", 0, 100, 70, "" },
      { "HI CUT", 0, 100, 100, "" },
      { "LO CUT", 0, 100, 0, "" },
      { "SPREAD", 0, 100, 0, "" },
      { "MIX RATIO", 0, 100, 50, "" },
      { "SYNC", 0, 1, 0, "bSync" } },
    createSendDelay };
inline Unit* createSendDelay() { return new SendDelayUnit (kSendDelayType); }

// ---------------------------------------------------------------------------------------------------------------------
// on stock's structure and numbers:
//   ROOM SIZE  index 0..99 (saved norms are k/99): comb length scale s = 0.2 + 0.171 * (1.01 + 0.02306 * idx)^2;
//              five stereo comb pairs, base lengths (ms) L/R 22.094/38.667, 39.917/23.229, 23.854/40.865,
//   REV TIME   x = norm: y = 1 + 99x, RT(s) = 2.8728e-6 y^4 - 3.3391e-4 y^3 + 0.016808 y^2 - 0.22553 y + 1.74086
//              norm 1 = brightest UNVERIFIED (direction)
//   SPREAD     ("LR SWAP SPREAD") 0..1 in five 0.2 segments: comb outputs cross-fade from straight to L/R-swapped one
//   input gain 0.2 for REV TIME <= 0.5137, falling linearly to 0.1 at 1.0 (+0x238)
//   then two all-pass stages (max 128.6 ms; lengths / gains not decoded: ours 5.0 / 1.7 ms, g 0.5, UNVERIFIED)
class SendReverbUnit : public StockUnit
{
public:
    explicit SendReverbUnit (const TypeInfo& t) : StockUnit (t) {}
    static constexpr int kCombs = 5;
    void prepare (double sampleRate, int mb) override
    {
        sr = sampleRate; maxBlock = mb;
        pre.allocate ((int) (sr * 0.11) + 8);
        for (auto& c : comb) c.allocate ((int) (sr * 0.0870) + 8);   // 41.5 ms * 2.054 max scale
        for (auto& a : ap) a.allocate ((int) (sr * 0.006) + 8);
        reset();
    }
    void reset() override
    {
        pre.clear();
        for (auto& c : comb) c.clear();
        for (auto& a : ap) a.clear();
        for (auto& z : dampL) z = 0;
        for (auto& z : dampR) z = 0;
        dirty = true; quiet = false; sinceLoud = 0; snap = true;
    }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        const bool z = allZero (l, r, n);
        if (quiet && z) { FX_OPT_IDLE(); return; }
        quiet = false;
        float loud = 0.0f;
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            dry.set (dryT); dry.begin (m); wet.set (wetT); wet.begin (m);
#if SP16_SIMD
            const int whole = m >= 4 && blockFits() ? m & ~3 : 0;         // [optaudio] a piece cut at a step: its fours too, then the rest
            if (whole != 0) block (l + s, r + s, whole, z, loud);
#else
            const int whole = 0;
#endif
            for (int i = whole; i < m; ++i)
            {
                const float xl = l[s + i], xr = r[s + i];
                const float pl = pre.readL (preD), pr = pre.readR (preD);
                pre.push (xl, xr);
                const float il = pl * inGain, ir = pr * inGain;
                float ol = 0.0f, orr = 0.0f;
                for (int c = 0; c < kCombs; ++c)
                {
                    const float cl = comb[c].readL (dL[c]), cr = comb[c].readR (dR[c]);
                    dampL[c] += dampA * (cl - dampL[c]) + kAntiDenormal;
                    dampR[c] += dampA * (cr - dampR[c]) + kAntiDenormal;
                    comb[c].push (il + gL[c] * dampL[c], ir + gR[c] * dampR[c]);
                    ol += wS[c] * cl + wX[c] * cr;
                    orr += wS[c] * cr + wX[c] * cl;
                }
                for (int a = 0; a < 2; ++a)
                {
                    const float vl = ap[a].readL (apD[a]), vr = ap[a].readR (apD[a]);
                    const float ul = ol + 0.5f * vl, ur = orr + 0.5f * vr;
                    ap[a].push (ul, ur);
                    ol = vl - 0.5f * ul; orr = vr - 0.5f * ur;
                }
                ol *= kOutScale; orr *= kOutScale;
                if (z) loud = std::max (loud, absMax (ol, orr));
                const float gd = dry.next(), gw = wet.next();
                l[s + i] = gd * xl + gw * ol; r[s + i] = gd * xr + gw * orr;
            }
            dry.end(); wet.end();
        }
        // silent input: done once the output stayed under -120 dBFS for the longest decay we allow (RT capped 100 s
        // would be too long to wait for: the comb energy, not time, decides)
        if (z && loud < kQuiet) { sinceLoud += n; if (sinceLoud > (int) sr / 2) { reset(); quiet = true; } } // [bugfix] reset() first (it clears quiet), then sleep
        else sinceLoud = 0;
    }
    float rtSeconds() const { return rt; }        // tests
    float combMs (int c) const { return dL[c] / (float) sr * 1000.0f; }
private:
#if SP16_SIMD
    // [optdsp] ---- up to 32 samples at once, the same products and sums as the sample loop ----
    // every delay is longer than the 32 samples (combs >= 7 ms, all-passes 5 / 1.7 ms), PRE DELAY 0 = one sample
    bool blockFits() const
    {
        if (! (preD == 1.0f || preD > kCtl + 2.0f) || ! pre.runFits (kCtl) || ! ap[0].runFits (kCtl) || ! ap[1].runFits (kCtl) || ! comb[0].runFits (kCtl)) return false;
        for (int c = 0; c < kCombs; ++c) if (comb[c].w != comb[0].w || dL[c] <= kCtl + 2.0f || dR[c] <= kCtl + 2.0f) return false;
        return apD[0] > kCtl + 2.0f && apD[1] > kCtl + 2.0f;
    }
    void preRead (const float* b, const float* x, int m, float* o) const
    {
        if (preD != 1.0f) { pre.readRun (b, preD, m, o); return; }
        float t[kCtl + 1]; t[0] = b[(pre.w - 1) & pre.mask]; std::memcpy (t + 1, x, sizeof (float) * (size_t) m);        // the sample before each
        const float32x4_t f = vdupq_n_f32 (0.0f);
        for (int i = 0; i < m; i += 4) { const float32x4_t a = vld1q_f32 (t + i); vst1q_f32 (o + i, simd::mla (a, vsubq_f32 (vld1q_f32 (b + pre.w + i), a), f)); }
    }
    void block (float* l, float* r, const int m, bool z, float& loud)       // m = a multiple of 4, at most kCtl
    {
        alignas (16) float in[2][kCtl], c[2 * kCombs][kCtl], t[kCtl][2 * kCombs + 2], ol[2][kCtl], v[kCtl];
        preRead (pre.bufL, l, m, in[0]); preRead (pre.bufR, r, m, in[1]);
        std::memcpy (pre.bufL + pre.w, l, sizeof (float) * (size_t) m); std::memcpy (pre.bufR + pre.w, r, sizeof (float) * (size_t) m); pre.moved (m);
        simd::scale (in[0], inGain, m); simd::scale (in[1], inGain, m);
        for (int k = 0; k < kCombs; ++k) { comb[k].readRun (comb[k].bufL, dL[k], m, c[2 * k]); comb[k].readRun (comb[k].bufR, dR[k], m, c[2 * k + 1]); }
        // out: ol = 0 + (wS cl + wX cr), comb after comb; a comb without a weight adds nothing
        std::memset (ol, 0, sizeof ol);
        for (int k = 0; k < kCombs; ++k)
            for (int ch = 0; ch < 2; ++ch)
            {
                const float* a = c[2 * k + ch]; const float* x = c[2 * k + 1 - ch]; float* o = ol[ch];
                if (wX[k] == 0.0f) { if (wS[k] == 1.0f) simd::add (o, a, m); else if (wS[k] != 0.0f) simd::addScaled (o, a, wS[k], m); }
                else for (int i = 0; i < m; i += 4) vst1q_f32 (o + i, vaddq_f32 (vld1q_f32 (o + i), vaddq_f32 (vmulq_n_f32 (vld1q_f32 (a + i), wS[k]), vmulq_n_f32 (vld1q_f32 (x + i), wX[k]))));
            }
        // damping: ten one-pole filters side by side
        for (int i = 0; i < m; i += 4)
        {
            for (int g = 0; g < 8; g += 4)
            {
                float32x4_t a = vld1q_f32 (c[g] + i), b = vld1q_f32 (c[g + 1] + i), d = vld1q_f32 (c[g + 2] + i), e = vld1q_f32 (c[g + 3] + i);
                simd::turn (a, b, d, e); vst1q_f32 (t[i] + g, a); vst1q_f32 (t[i + 1] + g, b); vst1q_f32 (t[i + 2] + g, d); vst1q_f32 (t[i + 3] + g, e);
            }
            const float32x4x2_t p = vzipq_f32 (vld1q_f32 (c[8] + i), vld1q_f32 (c[9] + i));
            vst1_f32 (t[i] + 8, vget_low_f32 (p.val[0])); vst1_f32 (t[i + 1] + 8, vget_high_f32 (p.val[0])); vst1_f32 (t[i + 2] + 8, vget_low_f32 (p.val[1])); vst1_f32 (t[i + 3] + 8, vget_high_f32 (p.val[1]));
        }
        {
            float32x4_t z0 = vcombine_f32 (simd::pair (dampL[0], dampR[0]), simd::pair (dampL[1], dampR[1])), z1 = vcombine_f32 (simd::pair (dampL[2], dampR[2]), simd::pair (dampL[3], dampR[3]));
            float32x2_t z2 = simd::pair (dampL[4], dampR[4]);
            const float32x2_t A = vdup_n_f32 (dampA); const float32x4_t K = vdupq_n_f32 (kAntiDenormal);
            for (int i = 0; i < m; ++i)
            {
                float* q = t[i];
                const float32x4_t e0 = vsubq_f32 (vld1q_f32 (q), z0), e1 = vsubq_f32 (vld1q_f32 (q + 4), z1); const float32x2_t e2 = vsub_f32 (vld1_f32 (q + 8), z2);
                z0 = vaddq_f32 (z0, simd::mlaL<0> (K, e0, A)); z1 = vaddq_f32 (z1, simd::mlaL<0> (K, e1, A)); z2 = vadd_f32 (z2, simd::mlaL<0> (vget_low_f32 (K), e2, A));
                vst1q_f32 (q, z0); vst1q_f32 (q + 4, z1); vst1_f32 (q + 8, z2);
            }
            simd::unpair (vget_low_f32 (z0), dampL[0], dampR[0]); simd::unpair (vget_high_f32 (z0), dampL[1], dampR[1]);
            simd::unpair (vget_low_f32 (z1), dampL[2], dampR[2]); simd::unpair (vget_high_f32 (z1), dampL[3], dampR[3]); simd::unpair (z2, dampL[4], dampR[4]);
        }
        const int w = comb[0].w;
        for (int i = 0; i < m; i += 4)
        {
            const float32x4_t il = vld1q_f32 (in[0] + i), ir = vld1q_f32 (in[1] + i);
            for (int k = 0; k < 4; k += 2)
            {
                const int g = 2 * k;
                float32x4_t a = vld1q_f32 (t[i] + g), b = vld1q_f32 (t[i + 1] + g), d = vld1q_f32 (t[i + 2] + g), e = vld1q_f32 (t[i + 3] + g);
                simd::turn (a, b, d, e);
                vst1q_f32 (comb[k].bufL + w + i, vaddq_f32 (il, vmulq_n_f32 (a, gL[k]))); vst1q_f32 (comb[k].bufR + w + i, vaddq_f32 (ir, vmulq_n_f32 (b, gR[k])));
                vst1q_f32 (comb[k + 1].bufL + w + i, vaddq_f32 (il, vmulq_n_f32 (d, gL[k + 1]))); vst1q_f32 (comb[k + 1].bufR + w + i, vaddq_f32 (ir, vmulq_n_f32 (e, gR[k + 1])));
            }
            const float32x4x2_t p = vuzpq_f32 (vcombine_f32 (vld1_f32 (t[i] + 8), vld1_f32 (t[i + 1] + 8)), vcombine_f32 (vld1_f32 (t[i + 2] + 8), vld1_f32 (t[i + 3] + 8)));
            vst1q_f32 (comb[4].bufL + w + i, vaddq_f32 (il, vmulq_n_f32 (p.val[0], gL[4]))); vst1q_f32 (comb[4].bufR + w + i, vaddq_f32 (ir, vmulq_n_f32 (p.val[1], gR[4])));
        }
        for (auto& k : comb) k.moved (m);
        const float32x2_t H = vdup_n_f32 (0.5f);
        for (int a = 0; a < 2; ++a)
        {
            for (int ch = 0; ch < 2; ++ch)
            {
                float* b = ch ? ap[a].bufR : ap[a].bufL; float* o = ol[ch];
                ap[a].readRun (b, apD[a], m, v); b += ap[a].w;
                for (int i = 0; i < m; i += 4)
                {
                    const float32x4_t x = vld1q_f32 (v + i), u = simd::mlaL<0> (vld1q_f32 (o + i), x, H);
                    vst1q_f32 (b + i, u); vst1q_f32 (o + i, vsubq_f32 (x, vmulq_lane_f32 (u, H, 0)));
                }
            }
            ap[a].moved (m);
        }
        simd::scale (ol[0], kOutScale, m); simd::scale (ol[1], kOutScale, m);
        if (z) loud = std::max (loud, simd::peak (ol[0], ol[1], m));
        float gd[kCtl], gw[kCtl]; dry.run (gd, m); wet.run (gw, m);
        for (int i = 0; i < m; i += 4)
        {
            const float32x4_t d = vld1q_f32 (gd + i), w4 = vld1q_f32 (gw + i);
            vst1q_f32 (l + i, simd::mla (vmulq_f32 (d, vld1q_f32 (l + i)), w4, vld1q_f32 (ol[0] + i)));
            vst1q_f32 (r + i, simd::mla (vmulq_f32 (d, vld1q_f32 (r + i)), w4, vld1q_f32 (ol[1] + i)));
        }
    }
#endif
    static constexpr float kOutScale = 0.6f;      // ours: keeps a full-scale burst under full scale at max size / time
    void update()
    {
        dirty = false;
        preD = std::max (1.0f, (float) stepIndex (norm[0], 0, 101) * 0.001f * (float) sr);
        static const float base[kCombs][2] = { { 22.09375f, 38.66667f }, { 39.91667f, 23.22917f }, { 23.85417f, 40.86458f },
                                               { 41.5f, 24.80208f }, { 21.5f, 23.88542f } };
        const int room = stepIndex (norm[1], 0, 100);                       // 0..99
        const float q = 1.01f + 0.02306f * (float) room;
        const float scale = 0.2f + 0.171f * q * q;
        const float x = norm[2];
        const float y = 1.0f + 99.0f * x;
        float poly = (((2.8728030e-6f * y - 3.3391331e-4f) * y + 0.016808311f) * y - 0.22553140f) * y + 1.7408630f;
        rt = x <= 0.09f ? 0.1f + 10.0f * x * poly : poly;
        rt = std::max (rt, 0.05f);
        for (int c = 0; c < kCombs; ++c)
        {
            const float msL = base[c][0] * scale, msR = base[c][1] * scale;
            dL[c] = msL * 0.001f * (float) sr; dR[c] = msR * 0.001f * (float) sr;
            gL[c] = std::pow (10.0f, -3.0f * msL * 0.001f / rt);
            gR[c] = std::pow (10.0f, -3.0f * msR * 0.001f / rt);
        }
        const int di = (int) (norm[3] * 99.0f) + 1;                          // 1..100
        const float hz = 2000.0f * std::pow (9.0f, (float) (di - 1) / 99.0f);
        dampA = 1.0f - std::exp (-kTwoPi * std::min (hz, (float) sr * 0.45f) / (float) sr);
        // comb k < 4: straight 1 until 0.2k, fading out over [0.2k, 0.2k+0.2); swapped fading in over the next 0.2;
        // comb 4: never straight, swapped fading in over [0, 0.2). Four combs sound at any SPREAD.
        const float sp = norm[4];
        auto ramp = [] (float v) { return v <= 0.0f ? 0.0f : v >= 1.0f ? 1.0f : v; };
        for (int c = 0; c < 4; ++c)
        {
            wS[c] = 1.0f - ramp ((sp - 0.2f * (float) c) * 5.0f);
            wX[c] = ramp ((sp - 0.2f * (float) (c + 1)) * 5.0f);
        }
        wS[4] = 0.0f; wX[4] = ramp (sp * 5.0f);
        inGain = x <= 0.513726f ? 0.2f : 0.2f - (x - 0.513726f) * 2.056452f * 0.1f;
        static const float apMs[2] = { 5.0f, 1.7f };
        for (int a = 0; a < 2; ++a) apD[a] = apMs[a] * 0.001f * (float) sr;
        const float mx = norm[5];
        if (mx < 0.75f) { dryT = 1.0f; wetT = mx * (4.0f / 3.0f); } else { wetT = 1.0f; dryT = 1.0f - (mx - 0.75f) * 4.0f; }
        if (snap) { snap = false; dry.snap (dryT); wet.snap (wetT); }
    }
    DelayLine pre, comb[kCombs], ap[2];
    float dL[kCombs] {}, dR[kCombs] {}, gL[kCombs] {}, gR[kCombs] {}, wS[kCombs] {}, wX[kCombs] {};
    float dampL[kCombs] {}, dampR[kCombs] {}, dampA = 1.0f, apD[2] {}, preD = 1.0f, inGain = 0.2f, rt = 1.0f;
    Ramp dry, wet;
    float dryT = 1, wetT = 0;
    bool quiet = false, snap = true;
    int sinceLoud = 0;
};

inline Unit* createSendReverb();
inline const TypeInfo kSendReverbType {
    "Reverb", "REVERB", 6,
    // defaults: stock's fresh pick (emulator): 0, 50, 50, 0, 0, MIX 100
    { { "PRE DELAY", 0, 100, 0, "" },         // ms (range UNVERIFIED)
      { "ROOM SIZE", 0, 99, 50, "" },
      { "REV TIME", 0, 99, 50, "" },
      { "DAMPING", 0, 99, 0, "" },
      { "SPREAD", 0, 100, 0, "" },
      { "MIX RATIO", 0, 100, 100, "" } },
    createSendReverb };
inline Unit* createSendReverb() { return new SendReverbUnit (kSendReverbType); }

// ---------------------------------------------------------------------------------------------------------------------
// The bank in stock's order (index = stock bank index; the FX SETTING TYPE list is NONE + these). The stored
// param names stock writes for the named types (others: "None").
struct BusType { const TypeInfo* type; const char* label; const char* names[6]; };
inline const BusType* busTypes()
{
    static const BusType t[10] = {
        { &kSendDelayType, "DELAY", { "DelayTime", "DelayFeedback", "DelayHiCut", "DelayLoCut", "DelaySpread", "DelayMixRatio" } },
        { &kSendReverbType, "REVERB", { "ReverbPreDelay", "ReverbRoomSize", "ReverbRevTime", "ReverbDamping", "ReverbSpread", "ReverbMixRatio" } },
        { &kChorusType, "CHORUS", {} }, { &kFlangerType, "FLANGER", {} }, { &kEq2BandType, "2BAND EQ", {} },
        { &kMultiModeFilterType, "FILTER", {} }, { &kLoFiType, "LO-FI", {} }, { &kCompressorType, "COMPRESSOR", {} },
        { &kDistortionType, "DISTORTION", {} }, { &kPhaserType, "PHASER", {} } };
    return t;
}
constexpr int kBusTypes = 10;
// bank index of a stored effectType, -1 = Off / unknown (pass-through)
inline int busIndex (const char* treeName)
{
    if (treeName == nullptr) return -1;
    for (int i = 0; i < kBusTypes; ++i) if (! std::strcmp (busTypes()[i].type->treeName, treeName)) return i;
    return -1;
}
inline const TypeInfo* busType (const char* treeName) { const int i = busIndex (treeName); return i >= 0 ? busTypes()[i].type : nullptr; }
}
