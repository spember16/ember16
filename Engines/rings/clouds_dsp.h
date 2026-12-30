// SPDX-License-Identifier: MIT
// Copyright 2014 Emilie Gillet (the original: clouds/dsp/granular_processor.cc, granular_sample_player.h, grain.h, audio_buffer.h,
// fx/diffuser.h, fx/reverb.h and stmlib/dsp; the full notice is in LICENSE and at the top of every file in upstream/).
// Copyright (C) 2026 the EMBER16 authors (this port).
//
// Mutable Instruments CLOUDS' granular mode as an insert effect: the last seconds of the sound, cut into up to 32 grains.
// The arithmetic is the original's; the arrangement is new. What differs from the module (docs/CLOUDS.md has the numbers):
//   * 44.1 kHz instead of 32: grain lengths, reverb and diffuser delays and every one-pole are converted (`scale`);
//   * a longer memory (2 s for 1), kept at half level so that a loud track does not clip in it; 20 ms (for 8) between held and new;
//   * every grain fades with the round window (the module gives it to the first eight only: `asModule` for the comparison);
//   * reverb and diffuser keep their delay lines as floats (the module's reverb: 12 bits);
//   * nothing is cleared at once: what was recorded before a reset is known to be old and is never read (`filled`), the
//     delay lines are emptied a piece at a time;
//   * FEEDBACK is divided by how much the grains add up, so that it never takes off by itself;
//   * four samples at a time (NEON), a grain at the original pitch is a plain copy, and what is not heard does not run.
#pragma once
#include "rings_dsp.h"

namespace cl
{
using namespace rg;
constexpr int kGrains = 32, kFine = 8, kFrames = 88200, kPad = 160, kFade = 900;
constexpr float kStore = 16384.0f, kLoad = 1.0f / kStore;               // the memory: 16 bit, full scale = +6 dBFS
#ifndef CL_GRAIN                                                        // (the comparison test puts the original's tables here)
 #define CL_GRAIN(x) std::floor (1024.0f * exp2f (4.0f * (x)))          // SIZE 0..1: 32 .. 512 ms (samples at 32 kHz)
 #define CL_PITCH(x) exp2f ((x) * (1.0f / 12.0f))
#endif
inline float softLimit (float x) { return x * (27.0f + x * x) / (27.0f + 9.0f * x * x); }
inline float rsqrtFast (float x) { union { float f; int32_t i; } u; u.f = x; u.i = 0x5f3759df - (u.i >> 1); return u.f * (1.5f - 0.5f * x * u.f * u.f); }   // the original's
inline float peakOf (const float* a, const float* b, int n)
{
    int i = 0; float p = 0.0f;
#ifdef RG_NEON
    f4 m = all (0.0f); for (; i + 4 <= n; i += 4) m = vmaxq_f32 (m, vmaxq_f32 (fabs4 (ld (a + i)), fabs4 (ld (b + i))));
    float32x2_t q = vpmax_f32 (vget_low_f32 (m), vget_high_f32 (m)); p = vget_lane_f32 (vpmax_f32 (q, q), 0);
#endif
    for (; i < n; ++i) p = mx (p, mx (std::fabs (a[i]), std::fabs (b[i])));
    return p;
}

// ---- the memory: a ring of stereo 16-bit frames; the first kPad ones are repeated after the end, so a grain's 32 samples (two octaves
// up: 128 frames) are always in one piece --------------------------------------------------------------------------------------
struct Memory
{
    int size, head, filled, silent;                                      // filled: frames since the reset; silent: how many of the newest are 0
    int tailN; float tail[2][kFade + 4]; int fade;                       // what came just after a freeze, to cross-fade with when it ends
    int16_t s[(kFrames + kPad) * 2];

    void start (int frames, float scale) { size = frames; fade = (int) (640.0f * scale + 0.5f); if (fade > kFade) fade = kFade; clear(); }
    void clear() { head = 0; filled = 0; silent = 1 << 28; tailN = 0; }
    static int16_t toInt (float x) { const float v = x * kStore; return v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (int16_t) v; }
    void write (const float* L, const float* R, int n, bool hold)
    {
        if (hold)
        {
            for (int i = 0; i < n && tailN < fade; ++i, ++tailN) { tail[0][tailN] = L[i]; tail[1][tailN] = R[i]; }
            return;
        }
        float a[kChunk], b[kChunk];
        if (tailN > 0)
        {
            for (int i = 0; i < n; ++i)
            {
                a[i] = L[i]; b[i] = R[i];
                if (tailN > 0) { --tailN; const int k = fade - tailN < fade ? fade - tailN : fade - 1; const float g = (float) tailN / (float) fade; a[i] += (tail[0][k] - a[i]) * g; b[i] += (tail[1][k] - b[i]) * g; }
            }
            L = a; R = b;
        }
        int32_t any = 0;
        for (int i = 0; i < n;)
        {
            int m = n - i; if (m > size - head) m = size - head;
            int16_t* d = s + head * 2; int j = 0;
#ifdef RG_NEON
            int32x4_t o = vdupq_n_s32 (0);
            for (; j + 4 <= m; j += 4)
            {
                const int32x4_t l = vcvtq_n_s32_f32 (ld (L + i + j), 14), r = vcvtq_n_s32_f32 (ld (R + i + j), 14); o = vorrq_s32 (o, vorrq_s32 (l, r));
                int16x4x2_t p; p.val[0] = vqmovn_s32 (l); p.val[1] = vqmovn_s32 (r); vst2_s16 (d + j * 2, p);
            }
            const int32x2_t q = vorr_s32 (vget_low_s32 (o), vget_high_s32 (o)); any |= vget_lane_s32 (q, 0) | vget_lane_s32 (q, 1);
#endif
            for (; j < m; ++j) { d[j * 2] = toInt (L[i + j]); d[j * 2 + 1] = toInt (R[i + j]); any |= d[j * 2] | d[j * 2 + 1]; }
            if (head < kPad) std::memcpy (s + (size + head) * 2, d, (size_t) (head + m > kPad ? kPad - head : m) * 4);
            head += m; if (head == size) head = 0;
            i += m;
        }
        filled = filled + n > size ? size : filled + n;
        silent = any != 0 ? 0 : silent > size ? silent : silent + n;
    }
    bool empty() const { return silent >= filled; }                      // nothing in it but zeros
};

// ---- the grains ---------------------------------------------------------------------------------------------------------------
struct Shape { float position, size, density, shape, spread; bool even; float ratio; };   // position, size, density, spread 0..1
struct Grain { int first, wait, mute; uint32_t phase, step; float env, inc, smooth, slope, gl, gr; bool on, fine; };
struct Player
{
    Grain g[kGrains];
    float num, norm, hint, phasor; uint32_t rng; bool asModule; int live;

    void start (float scale, uint32_t seed) { hint = 1024.0f * scale; rng = seed; asModule = false; clear(); }
    void clear() { for (auto& x : g) x.on = false; num = 0; norm = 1; phasor = -1000.0f; live = 0; }
    float rnd() { rng = rng * 1664525u + 1013904223u; return (float) rng / 4294967296.0f; }

    struct Cut { float len, play, avail; };
    static Cut cut (const Memory& m, const Shape& p, float scale)
    {
        Cut c; c.len = CL_GRAIN (p.size) * scale;
        if (p.ratio > 1.0f) c.len = mn (c.len, (float) m.size * 0.25f / p.ratio);
        c.play = c.len * p.ratio;
        const float have = mx ((float) m.filled, c.play + c.len);        // POSITION goes over what there is
        c.avail = have - c.play - c.len; return c;
    }
    // at: the frame of this chunk it starts on, head: the memory's head at that frame; gone: how far into the grain it already is (0..1)
    void schedule (Grain& x, const Memory& m, const Shape& p, float scale, int at, int behind, bool fine, float gone)
    {
        const Cut c = cut (m, p, scale); const float pan = 0.5f + p.spread * (rnd() - 0.5f);
        const int size = (int) c.len & ~1, back = (int) (p.position * c.avail + c.play);
        int f = m.head - behind - back; while (f < 0) f += m.size; while (f >= m.size) f -= m.size;
        x.first = f; x.wait = at; x.step = (uint32_t) (p.ratio * 65536.0f); x.inc = 2.0f / (float) size;
        x.gl = pan < 0.5f ? 1.0f : 2.0f * (1.0f - pan); x.gr = pan < 0.5f ? 2.0f * pan : 1.0f;
        if (p.shape >= 0.5f) { x.smooth = (p.shape - 0.5f) * 2.0f; x.slope = 0.0f; } else { x.smooth = 0.0f; x.slope = 0.5f / (p.shape + 0.01f); }
        const int old = back + behind - m.filled; x.mute = old > 0 ? (int) ((float) old / p.ratio) + 1 : 0;       // its start is older than the last reset
        const int done = (int) (gone * (float) size); x.phase = (uint32_t) ((float) done * p.ratio) << 16; x.env = (float) done * x.inc; x.mute = x.mute > done ? x.mute - done : 0;
        x.fine = fine; x.on = true;
        hint += 0.1f * (c.len - hint);
    }
    float target (float density) const { return (float) kGrains * density * density * density; }
    // the cloud as if it had been there for a while (a freeze that starts from nothing)
    void warm (const Memory& m, const Shape& p, float scale)
    {
        clear(); int n = (int) (target (p.density) + 0.5f); if (n < 1) n = 1; if (n > kGrains) n = kGrains;
        for (int i = 0; i < n; ++i) schedule (g[i], m, p, scale, 0, 0, i < kFine, p.even ? (float) i / (float) n : rnd());
        num = (float) n; phasor = 0; norm = want (p); live = n;
    }
    float want (const Shape& p) const
    {
        const float k = num > 2.0f ? rsqrtFast (num - 1.0f) : 1.0f, w = mn (2.0f, mx (1.0f, 1.0f + 2.0f * p.shape));
        return k * (1.0f + (w - 1.0f) * p.density);
    }
    void play (const Memory& m, const Shape& p, float scale, float* L, float* R, int n, bool held)
    {
        const float to = target (p.density), prob = p.even ? -1.0f : to / hint, space = hint / to;
        if (! p.even) phasor = -1000.0f;
        int freeList[kGrains], nf = 0; for (int i = 0; i < kGrains; ++i) if (! g[i].on) freeList[nf++] = i;
        for (int t = 0; t < n; ++t)
        {
            phasor += 1.0f; const bool a = rnd() < prob && to > num;
            if (nf > 0 && (a || phasor >= space))
            {
                --nf; schedule (g[freeList[nf]], m, p, scale, t, (held && ! asModule) ? 0 : n - t, nf >= kGrains * 3 / 4, 0.0f); phasor = 0;
            }
        }
        std::memset (L, 0, sizeof (float) * (size_t) n); std::memset (R, 0, sizeof (float) * (size_t) n);
        for (auto& x : g) if (x.on) one (x, m, L, R, n);
        live = kGrains - nf;
        const float d = (float) live - num, k = (float) n / (32.0f * scale); num += d * (d > 0 ? 0.9f : 0.2f) * (k < 1.0f ? k : 1.0f);
        const float w = want (p), c = 0.01f / scale; float q = norm;
        for (int t = 0; t < n; ++t) { q += c * (w - q); L[t] *= q; R[t] *= q; }
        norm = q;
    }
    void one (Grain& x, const Memory& m, float* L, float* R, int n)
    {
        if (x.wait > 0) { const int w = x.wait < n ? x.wait : n; x.wait -= w; L += w; R += w; n -= w; if (n == 0) return; }
        int left = (int) ((2.0f - x.env) / x.inc); float after = x.env + (float) (left < n ? left : n) * x.inc;
        if (asModule) { after = x.env; for (left = 0; left < n; ++left) { after += x.inc; if (after >= 2.0f) break; } if (left == n) left = n + 1; }      // its rounding, sample by sample
        const bool ends = left < n; if (ends) n = left < 0 ? 0 : left;
        alignas (16) float e[kChunk + 4];
        // ---- the window: a triangle, its slope steeper (hard edges) or rounded to half a cosine
        {
            const bool round = x.smooth > 0.0f && (x.fine || ! asModule), flat = x.smooth == 0.0f;
            const float i4[4] = { x.env, x.env + x.inc, x.env + 2 * x.inc, x.env + 3 * x.inc };
            f4 p = ld (i4); const f4 st4 = all (4.0f * x.inc), two = all (2.0f), one1 = all (1.0f), sl = all (x.slope), sm = all (x.smooth);
            const f4 c1 = all (1.57079631847f), c3 = all (-0.64596371106f), c5 = all (0.07968967928f), c7 = all (-0.00467376557f), c9 = all (0.00015148419f);
            for (int i = 0; i < n; i += 4)
            {
                const f4 q = sub (two, p); f4 v = pick (sub (p, one1), q, p);
                if (flat) { v = mul (v, sl); v = pick (sub (v, one1), one1, v); }
                else if (round) { const f4 z = mul (v, v); f4 w = mul (v, mla (c1, z, mla (c3, z, mla (c5, z, mla (c7, z, c9))))); w = mul (w, w); v = mla (v, sm, sub (w, v)); }
                st (e + i, v); p = add (p, st4);
            }
        }
        if (x.mute > 0) { const int k = x.mute < n ? x.mute : n; std::memset (e, 0, sizeof (float) * (size_t) k); x.mute -= k; }
        // ---- its piece of the memory
        const float a = kLoad * x.gl, b = kLoad * (1.0f - x.gr), c = kLoad * x.gr, d = kLoad * (1.0f - x.gl);      // L = a l + b r, R = c r + d l
        int f = x.first + (int) (x.phase >> 16); if (f >= m.size) f -= m.size;
        const int16_t* s = m.s + f * 2; uint32_t ph = x.phase & 65535u; const uint32_t sp = x.step;
        int i = 0;
#ifdef RG_NEON
        const f4 A = all (a), B = all (b), C = all (c), D = all (d);
        const auto put = [&] (f4 l, f4 r) { const f4 v = ld (e + i); l = mul (l, v); r = mul (r, v); st (L + i, mla (mla (ld (L + i), l, A), r, B)); st (R + i, mla (mla (ld (R + i), r, C), l, D)); };
        const auto fl = [] (int16x4_t v) { return vcvtq_f32_s32 (vmovl_s16 (v)); };
        if (sp == 65536u && ph == 0)
        {
            if (x.fine) s += 2;                                          // the original's finer reading is one frame ahead
            for (; i + 4 <= n; i += 4) { const int16x4x2_t v = vld2_s16 (s + i * 2); put (fl (v.val[0]), fl (v.val[1])); }
            for (; i < n; ++i) { const float l = (float) s[i * 2] * e[i], r = (float) s[i * 2 + 1] * e[i]; L[i] += l * a + r * b; R[i] += r * c + l * d; }
        }
        else if (! x.fine)
        {
            for (; i + 4 <= n; i += 4)
            {
                int32x2_t v[4]; float t[4];
                for (int k = 0; k < 4; ++k) { v[k] = vreinterpret_s32_s16 (vld1_s16 (s + (ph >> 16) * 2)); t[k] = (float) (ph & 65535u) * (1.0f / 65536.0f); ph += sp; }
                const int32x2x2_t p = vtrn_s32 (v[0], v[1]), q = vtrn_s32 (v[2], v[3]);
                const int16x4x2_t h = vuzp_s16 (vreinterpret_s16_s32 (p.val[0]), vreinterpret_s16_s32 (q.val[0])), k = vuzp_s16 (vreinterpret_s16_s32 (p.val[1]), vreinterpret_s16_s32 (q.val[1]));
                const f4 T = ld (t), l0 = fl (h.val[0]), r0 = fl (h.val[1]);
                put (mla (l0, sub (fl (k.val[0]), l0), T), mla (r0, sub (fl (k.val[1]), r0), T));
            }
        }
        else
        {
            for (; i + 4 <= n; i += 4)
            {
                int32x4_t v[4]; float t[4];
                for (int k = 0; k < 4; ++k) { v[k] = vreinterpretq_s32_s16 (vld1q_s16 (s + (ph >> 16) * 2)); t[k] = (float) (ph & 65535u) * (1.0f / 65536.0f); ph += sp; }
                const int32x4x2_t p = vtrnq_s32 (v[0], v[1]), q = vtrnq_s32 (v[2], v[3]);
                const int32x4_t w[4] = { vcombine_s32 (vget_low_s32 (p.val[0]), vget_low_s32 (q.val[0])), vcombine_s32 (vget_low_s32 (p.val[1]), vget_low_s32 (q.val[1])),
                                         vcombine_s32 (vget_high_s32 (p.val[0]), vget_high_s32 (q.val[0])), vcombine_s32 (vget_high_s32 (p.val[1]), vget_high_s32 (q.val[1])) };
                const f4 T = ld (t); f4 y[4][2];
                for (int k = 0; k < 4; ++k) { const int16x4x2_t h = vuzp_s16 (vget_low_s16 (vreinterpretq_s16_s32 (w[k])), vget_high_s16 (vreinterpretq_s16_s32 (w[k]))); y[k][0] = fl (h.val[0]); y[k][1] = fl (h.val[1]); }
                f4 o[2]; for (int z = 0; z < 2; ++z) o[z] = hermite4 (y[0][z], y[1][z], y[2][z], y[3][z], T);
                put (o[0], o[1]);
            }
        }
#endif
        for (; i < n; ++i, ph += sp)
        {
            const int16_t* q = s + (ph >> 16) * 2; const float t = (float) (ph & 65535u) * (1.0f / 65536.0f); float o[2];
            for (int z = 0; z < 2; ++z) o[z] = x.fine ? hermite (q[z], q[z + 2], q[z + 4], q[z + 6], t) : (float) q[z] + ((float) q[z + 2] - (float) q[z]) * t;
            const float l = o[0] * e[i], r = o[1] * e[i]; L[i] += l * a + r * b; R[i] += r * c + l * d;
        }
        x.phase += (uint32_t) n * sp; x.env = after;
        if (ends) x.on = false;
    }
    static float hermite (float xm, float x0, float x1, float x2, float t) { const float c = (x1 - xm) * 0.5f, v = x0 - x1, w = c + v, a = w + v + (x2 - x0) * 0.5f, b = w + a; return ((a * t - b) * t + c) * t + x0; }
#ifdef RG_NEON
    static f4 hermite4 (f4 xm, f4 x0, f4 x1, f4 x2, f4 t)
    {
        const f4 h = all (0.5f), c = mul (sub (x1, xm), h), v = sub (x0, x1), w = add (c, v), a = mla (add (w, v), sub (x2, x0), h), b = add (w, a);
        return mla (x0, t, mla (c, t, sub (mul (a, t), b)));
    }
#endif
};

// ---- delay lines ----------------------------------------------------------------------------------------------------------------
struct Line                                                              // a ring exactly as long as its delay: read, then write in the same place
{
    float* b; int len, pos;
    void pass (float* x, int n, float k)                                 // all-pass: v = x + k d, out = d - k v
    {
        while (n > 0)
        {
            int m = len - pos < n ? len - pos : n; float* p = b + pos; int i = 0; const f4 K = all (k);
            for (; i + 4 <= m; i += 4) { const f4 d = ld (p + i), v = mla (ld (x + i), d, K); st (p + i, v); st (x + i, mls (d, v, K)); }
            for (; i < m; ++i) { const float d = p[i], v = x[i] + k * d; p[i] = v; x[i] = d - k * v; }
            pos += m; if (pos == len) pos = 0;
            x += m; n -= m;
        }
    }
    void get (float* o, int back, int n) const                           // the values written `back` samples before the next n writes
    {
        int q = pos - back; while (q < 0) q += len; if (q >= len) q -= len;
        for (int i = 0; i < n;) { const int m = len - q < n - i ? len - q : n - i; std::memcpy (o + i, b + q, sizeof (float) * (size_t) m); i += m; q = 0; }
    }
    void put (const float* x, int n) { for (int i = 0; i < n;) { const int m = len - pos < n - i ? len - pos : n - i; std::memcpy (b + pos, x + i, sizeof (float) * (size_t) m); i += m; pos += m; if (pos == len) pos = 0; } }
};
inline int scaled (int n, float s) { return (int) ((float) n * s + 0.5f); }

struct Diffuser                                                          // fx/diffuser.h: four all-passes a side
{
    static constexpr int kSize = 3072;
    Line l[8]; float mem[kSize];
    void start (float s) { static const int k[8] = { 126, 180, 269, 444, 151, 205, 245, 405 }; int at = 0; for (int i = 0; i < 8; ++i) { l[i].len = scaled (k[i] - 1, s); l[i].b = mem + at; l[i].pos = 0; at += l[i].len; } }
    void process (float* L, float* R, int n, float a0, float a1)
    {
        float w[2][kChunk]; std::memcpy (w[0], L, sizeof (float) * (size_t) n); std::memcpy (w[1], R, sizeof (float) * (size_t) n);
        for (int i = 0; i < 8; ++i) l[i].pass (w[i >> 2], n, 0.625f);
        mixTo (L, w[0], n, a0, a1); mixTo (R, w[1], n, a0, a1);
    }
    static void mixTo (float* x, const float* w, int n, float a0, float a1) { const float d = (a1 - a0) / (float) n; for (int i = 0; i < n; ++i) { a0 += d; x[i] += a0 * (w[i] - x[i]); } }
};

struct Reverb                                                            // fx/reverb.h (Griesinger's loop as Dattorro describes it)
{
    static constexpr int kSize = 23200, kSmear = 256;
    Line ap[3], d1a, d1b, d2a, d2b, del1, del2; float mem[kSize], smear[kSmear];
    uint32_t at; int apLen, wrAt; float scale, lp1, lp2, ph[2], w[2];
    static float omega (float f) { f -= 0.25f; f = -f; const float c = 16.0f * f * (1.0f - 2.0f * f); return std::acos (0.5f * c); }     // what the original's oscillator really runs at, a block
    void start (float s)
    {
        scale = s; int p = 0; const auto mk = [&] (Line& l, int n) { l.len = scaled (n, s); l.b = mem + p; l.pos = 0; p += l.len; };
        mk (ap[0], 161); mk (ap[1], 240); mk (ap[2], 398); mk (d1a, 1652); mk (d1b, 2037); mk (del1, 3410); mk (d2a, 1912); mk (d2b, 1662); mk (del2, 4781);
        apLen = scaled (112, s); wrAt = scaled (100, s); at = 0; lp1 = lp2 = 0; 
        w[0] = omega (0.5f / 32000.0f * 32.0f) / (32.0f * s); w[1] = omega (0.3f / 32000.0f * 32.0f) / (32.0f * s); for (int i = 0; i < 2; ++i) ph[i] = -w[i] * 32.0f * s;
    }
    static float cosHalf (float p) { p -= 3.14159265f; const float q = p * p; return 0.5f - 0.5f * (1.0f + q * (-0.4999999f + q * (0.04166642f + q * (-0.0013888397f + q * (2.47609e-5f - 2.6051e-7f * q))))); }     // 0.5 + 0.5 cos
    static void lp (float* x, int n, float& s, float k) { float z = s; for (int i = 0; i < n; ++i) { z += k * (x[i] - z); x[i] = z; } s = z; }
    // amount: linear over the chunk
    void process (float* L, float* R, int n, float a0, float a1, float time, float damp)
    {
        const float k = 0.7f, kd = scale == 1.0f ? damp : 1.0f - exp2f (std::log2 (1.0f - damp) / scale);
        const float v0 = cosHalf (ph[0]), v1 = cosHalf (ph[1]);
        for (int i = 0; i < 2; ++i) { ph[i] += w[i] * (float) n; if (ph[i] > 6.2831853f) ph[i] -= 6.2831853f; }
        const float e0 = cosHalf (ph[0]), e1 = cosHalf (ph[1]);
        float x[kChunk], y[kChunk], z[kChunk + 1];
        // the first all-pass, smeared inside its own loop, a sample at a time
        for (int i = 0; i < n; ++i)
        {
            const float off = (10.0f + 60.0f * (i < n - 1 ? v0 : e0)) * scale; const int o = (int) off; const float f = off - (float) o;
            const auto S = [&] (int b) -> float& { return smear[(at - (uint32_t) b) & (kSmear - 1)]; };
            const float p = S (o), q = S (o + 1); S (wrAt) = p + (q - p) * f;
            const float d = S (apLen), in = (L[i] + R[i]) * 0.2f + k * d; S (0) = in; x[i] = d - k * in; ++at;
        }
        for (auto& l : ap) l.pass (x, n, k);
        // the two halves of the loop
        const auto tap = [&] (float lf, float* o, int from, int m) { const float off = (4680.0f + 100.0f * lf) * scale; const int b = (int) off; const float f = off - (float) b; del2.get (z, b + 1 - from, m + 1); for (int i = 0; i < m; ++i) o[from + i] = z[i + 1] + (z[i] - z[i + 1]) * f; };
        tap (v1, y, 0, n - 1); tap (e1, y, n - 1, 1);
        for (int i = 0; i < n; ++i) y[i] = x[i] + y[i] * time;
        lp (y, n, lp1, kd); d1a.pass (y, n, -k); d1b.pass (y, n, k);
        del1.get (z, del1.len, n); del1.put (y, n); Diffuser::mixTo (L, twice (y, n), n, a0, a1);
        for (int i = 0; i < n; ++i) x[i] += z[i] * time;
        lp (x, n, lp2, kd); d2a.pass (x, n, k); d2b.pass (x, n, -k);
        del2.put (x, n); Diffuser::mixTo (R, twice (x, n), n, a0, a1);
    }
    static const float* twice (float* x, int n) { for (int i = 0; i < n; ++i) x[i] *= 2.0f; return x; }
};

struct HighPass                                                          // stmlib::Svf, high-pass, Q 1
{
    float s1, s2;
    void run (float* x, int n, float f) { const float g = tanFast (f), h = 1.0f / (1.0f + g + g * g); float a = s1, b = s2; for (int i = 0; i < n; ++i) { const float hp = (x[i] - a - g * a - b) * h, bp = g * hp + a; a = g * hp + bp; const float lp = g * bp + b; b = g * bp + lp; x[i] = hp; } s1 = a; s2 = b; }
};

// ---- all of it, wet only ---------------------------------------------------------------------------------------------------------
struct Set { Shape s; float feedback, reverb, diffusion; };
struct Cloud
{
    Memory mem; Player player; Diffuser dif; Reverb rev;
    float scale, rate, frozenLp, fb, amtD, amtR, gate; int fbLen, fbPos, wipeD, wipeR, warmD, revQuiet; bool frozen; HighPass hp[2]; float fbRing[2][64];     // wipeD / R: how far the delay lines are emptied

    void start (float sampleRate, uint32_t seed)
    {
        rate = sampleRate; scale = sampleRate / 32000.0f; fbLen = scaled (32, scale);
        const int want = (int) (2.0f * sampleRate); mem.start (want > kFrames ? kFrames : want, scale);
        player.start (scale, seed); dif.start (scale); rev.start (scale); wipeD = Diffuser::kSize; wipeR = Reverb::kSize; small();
    }
    void small() { frozenLp = fb = amtD = amtR = 0; gate = 0; fbPos = 0; frozen = false; warmD = 0; revQuiet = 1 << 20; std::memset (hp, 0, sizeof hp); std::memset (fbRing, 0, sizeof fbRing); }
    void reset() { mem.clear(); player.clear(); small(); wipeD = wipeR = 0; }
    // the delay lines after a reset: 4 KB a chunk
    void clean()
    {
        const auto some = [] (float* m, int& at, int end) { const int k = end - at < 1024 ? end - at : 1024; std::memset (m + at, 0, sizeof (float) * (size_t) k); at += k; };
        if (wipeD < Diffuser::kSize) some (dif.mem, wipeD, Diffuser::kSize);
        else if (wipeR < Reverb::kSize) { some (rev.mem, wipeR, Reverb::kSize); if (wipeR == Reverb::kSize) { std::memset (rev.smear, 0, sizeof rev.smear); rev.lp1 = rev.lp2 = 0; } }
    }
    static constexpr float kBack = 0.86f;
    float slow (float a, int n) const { const float k = a * (float) n / (32.0f * scale); return k < 1.0f ? k : 1.0f; }
    // a freeze waits until something is there to hold
    bool canHold (const Shape& s) const { return (float) mem.filled >= Player::cut (mem, s, scale).play + 0.05f * rate; }

    // in: the track, out: the cloud. open = the cloud is wanted (gate); returns whether anything came out
    bool process (const float* inL, const float* inR, float* L, float* R, int n, const Set& q, bool freeze, bool open)
    {
        clean();
        frozen = freeze && (frozen || canHold (q.s));
        frozenLp += slow (0.0005f, n) * ((frozen ? 1.0f : 0.0f) - frozenLp);
        const float a = (float) n / ((float) n + 200.0f * scale);
        fb = near (fb, q.feedback, a);
        // ---- what goes into the memory
        float x[2][kChunk]; const float gain = fb * (1.0f - frozenLp);
        if (gain > 1e-4f && gate > 0.0f)
        {
            const float f = (20.0f + 100.0f * fb * fb) / rate;
            // Many grains read nearly the same place and add up, so the module takes off by itself from FEEDBACK 45 (at 100 %
            // DENSITY 35) on. Here what comes back is divided by that, and 100 rings for long but dies
            const float together = mx (1.0f, 0.5f * player.num * player.norm);
            const float back = player.asModule ? gain * 1.4f : gain * kBack / together, mixIn = player.asModule ? gain : mn (1.0f, gain * 4.0f);
            for (int c = 0; c < 2; ++c)
            {
                const float* in = c ? inR : inL; float y[kChunk]; for (int i = 0, p = fbPos; i < n; ++i) { y[i] = fbRing[c][p]; if (++p == fbLen) p = 0; }
                hp[c].run (y, n, f); for (int i = 0; i < n; ++i) x[c][i] = in[i] + mixIn * (softLimit (back * y[i] + in[i]) - in[i]);
            }
            inL = x[0]; inR = x[1];
        }
        else hp[0] = hp[1] = HighPass { 0, 0 };
        if (mem.filled > 0 || peakOf (inL, inR, n) > 0.5f * kLoad) mem.write (inL, inR, n, frozen);
        // ---- the grains
        const float g0 = gate, g1 = open && mem.filled > 0 ? mn (1.0f, gate + (float) n / (0.003f * rate)) : mx (0.0f, gate - (float) n / (0.012f * rate));
        if (g0 == 0.0f && g1 > 0.0f) player.warm (mem, q.s, scale);
        gate = g1; bool sound = false;
        if (g1 > 0.0f || g0 > 0.0f)
        {
            player.play (mem, q.s, scale, L, R, n, frozen); sound = ! mem.empty();
            if (g0 != 1.0f || g1 != 1.0f) { const float d = (g1 - g0) / (float) n; float g = g0; for (int i = 0; i < n; ++i) { g += d; L[i] *= g; R[i] *= g; } }
            if (g1 == 0.0f) player.clear();
        }
        else { std::memset (L, 0, sizeof (float) * (size_t) n); std::memset (R, 0, sizeof (float) * (size_t) n); }
        // ---- smoothed
        const bool wantD = wipeD == Diffuser::kSize && (q.diffusion > 0.0f || amtD > 0.0f);
        warmD = wantD ? (warmD < 1 << 20 ? warmD + n : warmD) : 0;         // its lines start empty: a tenth of a second unheard first
        const float d1 = ! wantD || (amtD == 0.0f && (float) warmD < 0.1f * rate) ? 0.0f : near (amtD, q.diffusion, (float) n / ((float) n + 700.0f * scale));
        if (wantD) { dif.process (L, R, n, amtD, d1); if (d1 == 0.0f && q.diffusion == 0.0f) wipeD = 0; }       // off: empty it for the next time
        amtD = d1;
        for (int i = 0; i < n; ++i) { fbRing[0][fbPos] = L[i]; fbRing[1][fbPos] = R[i]; if (++fbPos == fbLen) fbPos = 0; }
        // ---- the room; not fed back
        float want = q.reverb * 0.95f + q.feedback * (2.0f - q.feedback) * frozenLp; want = mn (1.0f, want);
        const float r1 = wipeR < Reverb::kSize ? 0.0f : near (amtR, want, a);
        const float pk = sound ? 1.0f : peakOf (L, R, n);
        if (player.asModule || ((r1 > 0.0f || amtR > 0.0f) && (pk > 0.0f || revQuiet < 8192)))     // (the module's room runs even when nobody hears it)
        {
            rev.process (L, R, n, amtR * 0.54f, r1 * 0.54f, 0.35f + 0.63f * r1, 0.6f + 0.37f * fb);
            if (pk > 0.0f || peakOf (L, R, n) > 1.0e-5f) { revQuiet = 0; sound = true; } else revQuiet += n;
        }
        amtR = r1;
        return sound;
    }
    static float near (float x, float to, float a) { x += (to - x) * a; return std::fabs (to - x) < 1.0e-4f ? to : x; }
};
}
