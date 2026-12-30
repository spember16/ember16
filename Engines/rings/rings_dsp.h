// SPDX-License-Identifier: MIT
// Copyright 2015 Emilie Gillet (the original: rings/dsp/part.cc, resonator.cc, string.cc and stmlib/dsp; the full notice
// is in LICENSE and at the top of every file in upstream/).
// Copyright (C) 2026 the EMBER16 authors (this port).
//
// Mutable Instruments RINGS' resonators as an insert effect: the modal bank, the sympathetic strings, the plain string.
// The arithmetic is the original's; the arrangement is new. What differs from the module (docs/RINGS.md has the numbers):
//   * every sounding note hears the input (the module feeds one voice at a time and lets the others ring out);
//   * 44.1 kHz: pitches, decay times and the exciter filter are converted from the module's 48 kHz;
//   * four modes / four strings at a time (NEON), and nothing is recomputed while no knob moves;
//   * the internal exciter, FM voice, string synth, reverb and the module's jack logic are left out;
//   * STRING: the stretched string's allpass is measured at the played pitch and taken off the main delay, so STRUCTURE
//     bends the partials and not the note; SYMPATHETIC: the fifth BELOW the note became the fifth above it an octave down
//     (F under C is not in a C chord). Both can be switched back (`asModule`) for the comparison test.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
 #include <arm_neon.h>
 #define RG_NEON 1
#endif
#include "rings_tab.inc"

namespace rg
{
constexpr int kChunk = 32, kModes = 64, kNotes = 4, kStrings = 8, kLine = 2048, kStretch = 1024;
enum Model { MODAL = 0, SYMPATHETIC = 1, STRING = 2 };

// ---- four floats ------------------------------------------------------------------------------------------------------
#ifdef RG_NEON
typedef float32x4_t f4;
inline f4 ld (const float* p) { return vld1q_f32 (p); }
inline void st (float* p, f4 a) { vst1q_f32 (p, a); }
inline f4 all (float a) { return vdupq_n_f32 (a); }
inline f4 add (f4 a, f4 b) { return vaddq_f32 (a, b); }
inline f4 sub (f4 a, f4 b) { return vsubq_f32 (a, b); }
inline f4 mul (f4 a, f4 b) { return vmulq_f32 (a, b); }
inline f4 mla (f4 a, f4 b, f4 c) { return vmlaq_f32 (a, b, c); }      // a + b c
inline f4 mls (f4 a, f4 b, f4 c) { return vmlsq_f32 (a, b, c); }      // a - b c
inline f4 fabs4 (f4 a) { return vabsq_f32 (a); }
inline f4 pick (f4 cond, f4 a, f4 b) { return vbslq_f32 (vcgtq_f32 (cond, vdupq_n_f32 (0.0f)), a, b); }   // cond > 0 ? a : b
#else
struct f4 { float v[4]; };
inline f4 ld (const float* p) { f4 r; std::memcpy (r.v, p, 16); return r; }
inline void st (float* p, f4 a) { std::memcpy (p, a.v, 16); }
#define RG_OP(name, args, expr) inline f4 name args { f4 r; for (int i = 0; i < 4; ++i) r.v[i] = expr; return r; }
RG_OP (all, (float a), a) RG_OP (add, (f4 a, f4 b), a.v[i] + b.v[i]) RG_OP (sub, (f4 a, f4 b), a.v[i] - b.v[i]) RG_OP (mul, (f4 a, f4 b), a.v[i] * b.v[i])
RG_OP (mla, (f4 a, f4 b, f4 c), a.v[i] + b.v[i] * c.v[i]) RG_OP (mls, (f4 a, f4 b, f4 c), a.v[i] - b.v[i] * c.v[i])
RG_OP (fabs4, (f4 a), std::fabs (a.v[i])) RG_OP (pick, (f4 c, f4 a, f4 b), c.v[i] > 0 ? a.v[i] : b.v[i])
#undef RG_OP
#endif

inline float mn (float a, float b) { return a < b ? a : b; }
inline float mx (float a, float b) { return a > b ? a : b; }
#ifndef RG_RATIO                                                         // (the comparison test puts the original's table here)
 #define RG_RATIO(x) exp2f ((x) * (1.0f / 12.0f))
#endif
inline float ratio (float semitones) { return RG_RATIO (semitones); }
inline float lut (const float* t, float x, float size) { x *= size; const int i = (int) x; return t[i] + (t[i + 1] - t[i]) * (x - (float) i); }
constexpr float PI = 3.14159265358979f;
inline float tanDirty (float f) { return f * (PI + 3.736e-01f * PI * PI * PI * f * f); }
inline float tanFast (float f) { const float a = 3.260e-01f * PI * PI * PI, b = 1.823e-01f * PI * PI * PI * PI * PI, q = f * f; return f * (PI + q * (a + b * q)); }

struct Knobs { float structure, brightness, damping, position; };       // the module's 0..1 values
inline bool same (const Knobs& a, const Knobs& b) { return a.structure == b.structure && a.brightness == b.brightness && a.damping == b.damping && a.position == b.position; }

// what a bank adds up: the first pick-up, and the second one of the notes / strings that lean left (P) and right (M)
struct Sum { alignas (16) float a[kChunk], p[kChunk], m[kChunk]; };

// ---- the modal bank: up to 64 band-pass modes, shared out between the notes (resonator.cc) -----------------------------
struct Modal
{
    alignas (16) float g[kModes], rg[kModes], h[kModes], s1[kModes], s2[kModes], amp[kModes], want[kModes];
    int perNote = 0, notes = 0, count = 0; bool fresh = true;

    static int resolution (int notes) { return 64 / notes - 4; }                 // 60 / 28 / 16 / 12, as Part
    void start (int n)
    {
        notes = n; perNote = resolution (n) & ~3; count = perNote * n; fresh = true;
        std::memset (s1, 0, sizeof s1); std::memset (s2, 0, sizeof s2);
    }
    // f = each note's frequency / sample rate; qScale = the decay times' conversion (rate / 48000)
    void set (const float* f, const Knobs& k, float qScale)
    {
        for (int n = 0; n < notes; ++n)
        {
            float stiffness = lut (lut_stiffness, k.structure, 256.0f), harmonic = f[n], stretch = 1.0f;
            float q = 500.0f * lut (lut_4_decades, k.damping, 256.0f) * qScale;
            float att = 1.0f - k.structure; att *= att; att *= att; att *= att;
            const float br = k.brightness * k.brightness * (1.0f - 0.2f * att);
            float loss = br * (2.0f - br) * 0.85f + 0.15f;
            const float lossRate = k.structure * (2.0f - k.structure) * 0.1f;
            int used = 0;
            float* const G = g + n * perNote; float* const RG = rg + n * perNote; float* const HH = h + n * perNote;
            for (int i = 0; i < perNote; ++i)
            {
                float pf = harmonic * stretch;
                if (pf >= 0.49f) pf = 0.49f; else used = i + 1;
                const float gg = tanFast (pf), r = 1.0f / (1.0f + pf * q);
                G[i] = gg; RG[i] = r + gg; HH[i] = 1.0f / (1.0f + r * gg + gg * gg);
                stretch += stiffness;
                stiffness *= stiffness < 0.0f ? 0.93f : 0.98f;
                loss += lossRate * (1.0f - loss);
                harmonic += f[n];
                q *= loss;
            }
            used = (used + 1) & ~1;                                       // the original runs them in pairs
            // the pick-up position: each mode's level (stmlib CosineOscillator, approximate)
            float fr = k.position - 0.25f, sign = 16.0f;
            if (fr < 0.0f) fr = -fr; else if (fr > 0.5f) fr -= 0.5f; else sign = -16.0f;
            const float c = sign * fr * (1.0f - 2.0f * fr);
            float y1 = c * 0.25f, y0 = 0.5f;
            for (int i = 0; i < perNote; ++i)
            {
                const float t = y0; y0 = c * y0 - y1; y1 = t;
                want[n * perNote + i] = i < used ? t + 0.5f : 0.0f;
            }
        }
        if (fresh) { std::memcpy (amp, want, sizeof amp); fresh = false; }
    }
    // two times four modes at once: each waits for its own last sample, so the other one fills the gap
    struct Four
    {
        f4 a, b, am, G, RG, H, da;
        Four (Modal& m, int i, f4 step) : a (ld (m.s1 + i)), b (ld (m.s2 + i)), am (ld (m.amp + i)), G (ld (m.g + i)), RG (ld (m.rg + i)), H (ld (m.h + i)), da (mul (sub (ld (m.want + i), am), step)) {}
        void done (Modal& m, int i) const { st (m.s1 + i, a); st (m.s2 + i, b); }
    };
    template <bool ramp> static inline __attribute__ ((always_inline)) f4 tick (Four& s, f4 x)
    {
        const f4 hp = mul (sub (mls (x, s.RG, s.a), s.b), s.H);
        const f4 t = mul (s.G, hp), bp = add (t, s.a); s.a = add (t, bp);
        const f4 u = mul (s.G, bp), lp = add (u, s.b); s.b = add (u, lp);
        if (ramp) s.am = add (s.am, s.da);
        return mul (s.am, bp);
    }
    template <bool ramp> void run (const float* in, float* accP, float* accM, int n)
    {
        const f4 step = all (1.0f / (float) n);
        int i = 0;
        for (; i + 8 <= count; i += 8)
        {
            Four A (*this, i, step), B (*this, i + 4, step);
            float* o = (i / perNote) & 1 ? accM : accP; float* q = ((i + 4) / perNote) & 1 ? accM : accP;
            if (o == q) for (int k = 0; k < n; ++k, o += 4) { const f4 x = all (in[k]), y = tick<ramp> (A, x), z = tick<ramp> (B, x); st (o, add (ld (o), add (y, z))); }
            else for (int k = 0; k < n; ++k, o += 4, q += 4) { const f4 x = all (in[k]), y = tick<ramp> (A, x), z = tick<ramp> (B, x); st (o, add (ld (o), y)); st (q, add (ld (q), z)); }
            A.done (*this, i); B.done (*this, i + 4);
        }
        for (; i < count; i += 4)
        {
            Four A (*this, i, step); float* o = (i / perNote) & 1 ? accM : accP;
            for (int k = 0; k < n; ++k, o += 4) st (o, add (ld (o), tick<ramp> (A, all (in[k]))));
            A.done (*this, i);
        }
        if (ramp) std::memcpy (amp, want, sizeof amp);
    }
    void process (const float* in, Sum& o, int n)
    {
        alignas (16) float x[kChunk], P[kChunk * 4], M[kChunk * 4];
        for (int k = 0; k < n; ++k) x[k] = in[k] * 0.125f;
        std::memset (P, 0, (size_t) n * 16); std::memset (M, 0, (size_t) n * 16);
        bool move = false;
        for (int i = 0; i < count && ! move; ++i) move = amp[i] != want[i];
        if (move) run<true> (x, P, M, n); else run<false> (x, P, M, n);
        for (int k = 0; k < n; ++k)
        {
            const float* p = P + k * 4; const float* m = M + k * 4;
            o.a[k] = p[0] + p[2] + m[0] + m[2]; o.p[k] = p[1] + p[3]; o.m[k] = m[1] + m[3];
        }
    }
    void quiet() { std::memset (s1, 0, sizeof s1); std::memset (s2, 0, sizeof s2); }
};

// ---- four strings side by side (string.cc) ------------------------------------------------------------------------------
struct Glide { alignas (16) float v[4], to[4]; };                       // stmlib ParameterInterpolator, four of them
struct Strings4
{
    Glide delay, comb, disp, comp, bright, damp, apLen;
    alignas (16) float x1[4], x2[4], g[4], rg[4], h[4], s1[4], s2[4], dcx[4], dcy[4], curved[4], noise[4];
    alignas (16) float gainP[4], gainM[4], gainA[4];                    // which sums each string goes to (0 / 1)
    float noiseF = 0; uint32_t seed = 1;
    int w = 0, ws = 0; bool fresh = true;
    alignas (16) float line[kLine][4], stretch[kStretch][4];

    void clear()
    {
        std::memset (line, 0, sizeof line); std::memset (stretch, 0, sizeof stretch); w = ws = 0;
        for (float* p : { x1, x2, s1, s2, dcx, dcy, curved, noise }) std::memset (p, 0, 16);
        fresh = true;
    }
    // one string's settings. f = frequency / sample rate; dispersion -1..1 (0 = the plain string)
    void set (int i, float f, float dispersion, const Knobs& k, float dampingKnob, float rate, bool asModule)
    {
        const float delayTo = 1.0f / f, position = 0.5f - 0.98f * std::fabs (k.position - 0.5f);
        const float lf = dampingKnob * (2.0f - dampingKnob);
        const float rt60 = 0.07f * ratio (lf * 96.0f) * rate;
        const float coef = ratio (mx (-120.0f * delayTo / rt60, -127.0f));
        const float cutoff = mn (24.0f + dampingKnob * dampingKnob * 48.0f + k.brightness * k.brightness * 24.0f, 84.0f);
        const float df = mn (f * ratio (cutoff), 0.499f);
        // stmlib tan, "accurate"
        const float q = df * df, p2 = PI * PI, G = df * PI * (1 + q * p2 * (3.333314036e-01f + q * p2 * (1.333923995e-01f + q * p2 * (5.33740603e-02f + q * p2 * (2.900525e-03f + q * p2 * 9.5168091e-03f)))));
        g[i] = G; rg[i] = 2.0f + G; h[i] = 1.0f / (1.0f + 2.0f * G + G * G);
        delay.to[i] = delayTo; comb.to[i] = position; disp.to[i] = dispersion; damp.to[i] = coef; bright.to[i] = k.brightness * k.brightness;
        comp.to[i] = 1.0f - lut (lut_svf_shift, cutoff, 1.0f);
        if (! asModule) comp.to[i] = tuned (i, f, delayTo, dispersion);
        noiseF = ratio ((k.brightness - 1.0f) * 48.0f);
    }
    // the exact share of the period that the loop's filters (and the stretched string's allpass) take at the played pitch,
    // as the main delay's `comp`: main = period x comp - 1. The allpass' length is a whole number and glides to a new one
    float tuned (int i, float f, float period, float dispersion)
    {
        const float w0 = 2.0f * PI * f, tw = std::tan (0.5f * w0);
        // the two-pole low-pass, Q = 0.5: phase of 1 / (1 + s/g)^2 at s = j tan (w/2)
        const float base = period - 2.0f * std::atan (tw / g[i]) / w0 - 1.0f;       // what is left for the string itself
        float ap = 0.0f, late = 0.0f;
        if (dispersion > 0.0f)
        {
            const float c = -0.618f * dispersion / (0.15f + dispersion);
            ap = mx (1.0f, std::floor (base * dispersion * (2.0f - dispersion) * 0.475f));
            for (;; ap -= 1.0f)
            {   // H = (z^-D - c) / (1 - c z^-D): its delay at w0 in samples; the main delay keeps 4
                const float wd = w0 * ap; late = (wd + 2.0f * std::atan2 (c * std::sin (wd), 1.0f - c * std::cos (wd))) / w0;
                if (ap <= 1.0f || base - late >= 4.0f) break;
            }
        }
        apLen.to[i] = ap;
        return (base - late + 1.0f) / period;
    }
    void settle() { for (Glide* q : { &delay, &comb, &disp, &comp, &bright, &damp, &apLen }) std::memcpy (q->v, q->to, 16); fresh = false; }

    // ST: some string is stretched (allpass, noise); CU: some string has the curved bridge
    // LANES: 4, or 1 = only the first string is there (Engines/elements)
    template <bool ST, bool CU, int LANES> void run (const float* in, const float* pan, Sum& o, int n, bool asModule)
    {
        const f4 step = all (1.0f / (float) n), one = all (1.0f), half = all (0.5f);
        f4 dl = ld (delay.v), cb = ld (comb.v), di = ld (disp.v), cp = ld (comp.v), br = ld (bright.v), da = ld (damp.v);
        const f4 ddl = mul (sub (ld (delay.to), dl), step), dcb = mul (sub (ld (comb.to), cb), step), ddi = mul (sub (ld (disp.to), di), step),
                 dcp = mul (sub (ld (comp.to), cp), step), dbr = mul (sub (ld (bright.to), br), step), dda = mul (sub (ld (damp.to), da), step);
        f4 X1 = ld (x1), X2 = ld (x2), S1 = ld (s1), S2 = ld (s2), DX = ld (dcx), DY = ld (dcy), CV = ld (curved), NO = ld (noise);
        const f4 G = ld (g), RG = ld (rg), H = ld (h), GA = ld (gainA), GP = ld (gainP), GM = ld (gainM), PAN = ld (pan);
        const f4 pole = all (dcPole), dap = mul (sub (ld (apLen.to), ld (apLen.v)), step); f4 apv = ld (apLen.v);
        int W = w, WS = ws;
        alignas (16) float D[4] {}, AP[4] {}, AG[4] {}, xm[4] {}, x0[4] {}, xa[4] {}, xb[4] {}, fr[4] {}, apR[4] {}, apOn[4] {}, sa[4] {}, c0[4] {}, c1[4] {}, cf[4] {};
        for (int k = 0; k < n; ++k)
        {
            dl = add (dl, ddl); cb = add (cb, dcb); cp = add (cp, dcp);
            const f4 cmb = mul (dl, cb);
            f4 d = sub (mul (dl, cp), one);
            if (ST || CU)
            {
                di = add (di, ddi);
                f4 fm = one;
                if (ST)
                {
                    float nz[4] {}; bool noisy = false;
                    st (AP, di);
                    for (int j = 0; j < LANES; ++j) { const float a = AP[j] > 0.75f ? 4.0f * (AP[j] - 0.75f) : 0.0f; nz[j] = a * a * 0.025f; noisy |= a > 0.0f; }
                    if (noisy)
                    {
                        float r[4] {};
                        for (int j = 0; j < LANES; ++j) { seed = seed * 1664525u + 1013904223u; r[j] = ((float) seed * (2.0f / 4294967296.0f) - 1.0f) / (0.2f + noiseF); }
                        NO = mla (NO, all (noiseF), sub (ld (r), NO));
                        fm = mla (fm, NO, ld (nz));
                    }
                }
                if (CU) { const f4 b = pick (di, all (0.0f), sub (all (0.0f), di)); fm = mls (fm, CV, mul (mul (b, b), all (0.01f))); }
                d = mul (d, fm);
            }
            st (D, d);
            if (ST)
            {
                alignas (16) float dd[4]; st (dd, di); apv = add (apv, dap); st (AP, apv);
                for (int j = 0; j < LANES; ++j)
                {
                    const float e = dd[j] > 0.0f ? dd[j] : 0.0f; AG[j] = -0.618f * e / (0.15f + e); apOn[j] = 1.0f;
                    if (asModule)
                    {
                        const float ap = D[j] * e * (2.0f - e) * 0.475f;
                        if (ap < 4.0f || D[j] - ap < 4.0f) { apOn[j] = AG[j] = apR[j] = 0.0f; continue; }
                        D[j] -= ap; apR[j] = stretch[(WS + (int) ap) & (kStretch - 1)][j];
                        continue;
                    }
                    if (AP[j] < 1.0f) { apR[j] = 0.0f; continue; }          // less than a sample: below
                    const int ai = (int) AP[j]; const float af = AP[j] - (float) ai, r0 = stretch[(WS + ai) & (kStretch - 1)][j];
                    apR[j] = af > 0.0f ? r0 + (stretch[(WS + ai + 1) & (kStretch - 1)][j] - r0) * af : r0;
                }
            }
            for (int j = 0; j < LANES; ++j)
            {
                const int di0 = (int) D[j], t = W + di0; fr[j] = D[j] - (float) di0;
                xm[j] = line[(t - 1) & (kLine - 1)][j]; x0[j] = line[t & (kLine - 1)][j];
                xa[j] = line[(t + 1) & (kLine - 1)][j]; xb[j] = line[(t + 2) & (kLine - 1)][j];
            }
            const f4 XM = ld (xm), X0 = ld (x0), XA = ld (xa), F = ld (fr);
            const f4 c = mul (sub (XA, XM), half), v = sub (X0, XA), wv = add (c, v), a = add (add (wv, v), mul (sub (ld (xb), X0), half)), bn = add (wv, a);
            f4 s = mla (X0, mla (c, sub (mul (a, F), bn), F), F);
            if (ST)
            {
                if (! asModule)
                    for (int j = 0; j < LANES; ++j)
                        if (AP[j] < 1.0f) { alignas (16) float now[4]; st (now, s); apR[j] = now[j] + (stretch[(WS + 1) & (kStretch - 1)][j] - now[j]) * AP[j]; AG[j] = 0.0f; }
                const f4 rd = ld (apR), gn = ld (AG), wr = mla (s, gn, rd), on = ld (apOn);
                st (stretch[WS], pick (on, wr, all (0.0f))); WS = (WS - 1) & (kStretch - 1);
                s = pick (on, mls (rd, wr, gn), s);
            }
            else if (keep) { st (stretch[WS], s); WS = (WS - 1) & (kStretch - 1); }   // so that STRUCTURE can come in without a click
            if (CU)
            {
                DY = add (mul (DY, pole), sub (s, DX)); DX = s;
                const f4 b = pick (di, all (0.0f), sub (all (0.0f), di));
                s = mla (s, b, sub (DY, s));
                const f4 val = sub (fabs4 (s), all (0.025f));
                CV = mul (add (fabs4 (val), val), pick (s, one, all (-1.5f)));
            }
            s = mla (s, all (in[k]), PAN);
            // the damping filter: three taps, then two poles
            const f4 h0 = mul (add (one, br), half), h1 = mul (sub (one, br), all (0.25f));
            f4 y = mul (da, mla (mul (h0, X1), h1, add (s, X2)));
            X2 = X1; X1 = s; br = add (br, dbr); da = add (da, dda);
            const f4 hp = mul (sub (mls (y, RG, S1), S2), H), t1 = mul (G, hp), bp = add (t1, S1); S1 = add (t1, bp);
            const f4 t2 = mul (G, bp); y = add (t2, S2); S2 = add (t2, y);
            st (line[W], y); W = (W - 1) & (kLine - 1);
            // the pick-up part of the way along the string
            st (D, cmb); st (sa, y);
            for (int j = 0; j < LANES; ++j) { const int di0 = (int) D[j]; cf[j] = D[j] - (float) di0; c0[j] = line[(W + di0) & (kLine - 1)][j]; c1[j] = line[(W + di0 + 1) & (kLine - 1)][j]; }
            const f4 C0 = ld (c0), pu = mla (C0, sub (ld (c1), C0), ld (cf));
            float A[4], P[4], M[4]; st (A, mul (y, GA)); st (P, mul (pu, GP)); st (M, mul (pu, GM));
            o.a[k] += A[0] + A[1] + A[2] + A[3]; o.p[k] += P[0] + P[1] + P[2] + P[3]; o.m[k] += M[0] + M[1] + M[2] + M[3];
        }
        w = W; ws = WS;
        st (x1, X1); st (x2, X2); st (s1, S1); st (s2, S2); st (dcx, DX); st (dcy, DY); st (curved, CV); st (noise, NO);
        for (Glide* q : { &delay, &comb, &disp, &comp, &bright, &damp, &apLen }) std::memcpy (q->v, q->to, 16);
    }
    float dcPole = 0.9995f; bool keep = false;
    void process (const float* in, const float* pan, Sum& o, int n, bool asModule, bool one = false)
    {
        if (fresh) settle();
        bool ST = false, CU = false;
        for (int j = 0; j < (one ? 1 : 4); ++j) { ST |= disp.v[j] > 0.0f || disp.to[j] > 0.0f; CU |= disp.v[j] < 0.0f || disp.to[j] < 0.0f; }
        if (one) go<1> (ST, CU, in, pan, o, n, asModule); else go<4> (ST, CU, in, pan, o, n, asModule);
    }
    template <int LANES> void go (bool ST, bool CU, const float* in, const float* pan, Sum& o, int n, bool asModule)
    {
        if (ST) { if (CU) run<true, true, LANES> (in, pan, o, n, asModule); else run<true, false, LANES> (in, pan, o, n, asModule); }
        else if (CU) run<false, true, LANES> (in, pan, o, n, asModule);
        else run<false, false, LANES> (in, pan, o, n, asModule);
    }
};

// ---- one set of sounding notes: a model, 1..4 notes, the exciter filter in front ------------------------------------------
struct Bank
{
    int model = -1, notes = 0;
    float rate = 44100.0f, conv = 1.0f; bool asModule = false;           // conv = 48000 / rate (1 in the comparison test)
    float e1, e2, eg, erg, eh, dcx, dcy;                                 // exciter filter, DC blocker
    alignas (16) float pan[2][4];                                        // 1 = this lane hears the input
    int nStrings = 0;
    Modal modal;
    Strings4 str[2];

    int perNote() const { return model == SYMPATHETIC ? 8 / notes : 1; }
    // strings must be clear already (a new bank, or cleared since: clearStep)
    void start (int m, int n)
    {
        model = m; notes = n; e1 = e2 = dcx = dcy = 0;
        if (model == MODAL) { modal.start (n); nStrings = 0; return; }
        nStrings = perNote() * notes;
        for (int i = 0; i < 8; ++i)
        {
            Strings4& s = str[i >> 2]; const int j = i & 3; const bool on = i < nStrings;
            const bool left = (((i % notes) + (i / notes)) & 1) == 0;
            pan[i >> 2][j] = on ? 1.0f : 0.0f; s.gainA[j] = on ? 1.0f : 0.0f; s.gainP[j] = on && left ? 1.0f : 0.0f; s.gainM[j] = on && ! left ? 1.0f : 0.0f;
            s.dcPole = 1.0f - 20.0f / rate; s.keep = model == STRING; s.fresh = true;
        }
    }
    bool clearStep (int k) { if (k < 2) str[k].clear(); return k >= 1; }
    static float squash (float x)
    {
        if (x < 0.5f) { x *= 2.0f; x *= x; x *= x; x *= x; x *= x; return x * 0.5f; }
        x = 2.0f - 2.0f * x; x *= x; x *= x; x *= x; x *= x; return 1.0f - 0.5f * x;
    }
    // midi = the notes' pitches (MIDI, fractional)
    void set (const float* midi, float tonic, const Knobs& k)
    {
        const float cutoff = k.brightness * (2.0f - k.brightness), f = mn (0.4f * conv * ratio ((cutoff - 1.0f) * 108.0f), 0.499f);
        eg = tanDirty (f); const float r = 1.0f / 0.8f; erg = r + eg; eh = 1.0f / (1.0f + r * eg + eg * eg);
        float fq[kNotes];
        for (int n = 0; n < notes; ++n) fq[n] = 440.0f / rate * ratio (midi[n] - 69.0f);
        if (model == MODAL) { modal.set (fq, k, 1.0f / conv); return; }
        const int per = perNote();
        if (model == STRING)
        {
            const float s = k.structure, d = s < 0.24f ? (s - 0.24f) * 4.166f : s > 0.26f ? (s - 0.26f) * 1.35135f : 0.0f;
            for (int i = 0; i < 4; ++i) str[0].set (i, fq[i < notes ? i : 0], d, k, k.damping, rate, asModule);
            return;
        }
        for (int v = 0; v < notes; ++v)
        {
            float at[kStrings]; sympathetic (tonic, midi[v], k.structure, at, per);
            for (int i = 0; i < per; ++i)
            {
                const int s = v + i * notes; const float share = (float) i / (float) per;
                float hz = 440.0f / rate * ratio (at[i] - 69.0f);
                while (hz * (float) (kLine - 4) < 1.0f) hz *= 2.0f;       // the line's lowest note is 21.6 Hz
                str[s >> 2].set (s & 3, hz, 0.0f, k, k.damping + share * (0.95f - k.damping), rate, asModule);
            }
        }
        for (int s = nStrings; s < 8; ++s) str[s >> 2].set (s & 3, fq[0], 0.0f, k, k.damping, rate, asModule);
    }
    void sympathetic (float tonic, float note, float par, float* to, int n) const
    {
        const float fifthLow = asModule ? -7.01955f : -4.98045f;
        const float at[9] = { tonic, note - 12.0f, note + fifthLow, note, note + 7.01955f, note + 12.0f, note + 19.01955f, note + 24.0f, note + 24.0f };
        static const float detune[4] = { 0.013f, 0.011f, 0.007f, 0.017f };
        const int det = (n - 1) >> 1, first = n - det;
        for (int i = 0; i < first; ++i)
        {
            float x = 3.0f;
            if (i != 0) { x = par * 7.0f; par += (1.0f - par) * 0.2f; }
            const int w = (int) x; const float fr = squash (x - (float) w);
            to[i] = at[w] + (at[w + 1] - at[w]) * fr;
            if (i + first < n) to[i + first] = to[i] + detune[i & 3];
        }
    }
    void process (const float* in, Sum& o, int n)
    {
        float x[kChunk];
        const float gain = model == MODAL ? 1.0f : 1.0f / std::sqrt ((float) perNote() * 2.0f);
        for (int k = 0; k < n; ++k)
        {
            const float hp = (in[k] * gain - erg * e1 - e2) * eh, bp = eg * hp + e1; e1 = eg * hp + bp;
            const float lp = eg * bp + e2; e2 = eg * bp + lp; x[k] = lp;
        }
        if (model == MODAL) { modal.process (x, o, n); return; }
        const float pole = 1.0f - 10.0f / rate;
        for (int k = 0; k < n; ++k) { const float old = dcx; dcx = x[k]; x[k] = dcy = dcy * pole + dcx - old; }
        std::memset (o.a, 0, sizeof o.a); std::memset (o.p, 0, sizeof o.p); std::memset (o.m, 0, sizeof o.m);
        for (int i = 0; i * 4 < nStrings; ++i) str[i].process (x, pan[i], o, n, asModule);
    }
};

// ---- the module's output limiter (limiter.h, stmlib SoftLimit) ------------------------------------------------------------
struct Limiter
{
    float peak = 0.5f;
    static float soft (float x) { return x * (27.0f + x * x) / (27.0f + 9.0f * x * x); }
    void process (float* l, float* r, int n, float pre)
    {
        for (int i = 0; i < n; ++i)
        {
            const float a = l[i] * pre, b = r[i] * pre, p = mx (mx (std::fabs (a), std::fabs (b)), std::fabs (b - a)), e = p - peak;
            peak += (e > 0.0f ? 0.05f : 0.00002f) * e;
            const float g = peak <= 1.0f ? 0.8f : 0.8f / peak;
            l[i] = soft (a * g); r[i] = soft (b * g);
        }
    }
};
constexpr float kModelGain[3] = { 1.4f, 1.0f, 1.4f };                   // Part::model_gains_
}
