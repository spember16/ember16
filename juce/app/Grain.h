// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [grain] GRAIN playback engine (our 1.63 feature, re-made for the new app): a track's sample played as a cloud of
// short windowed grains instead of start to end. Port of our grain2.c (1.63 "second engine", GRAIN_SPEC.md sections
// 10-13) as plain C++: no JUCE, no allocation, no locks, so it runs on the audio thread and builds in the Mac harness
// (tools/grain_test.cpp).
//
// Sound model (unchanged from 1.63 / grain2.c -DGR_MOD):
//   * up to NG = 8 grains per voice, Welch window 4a(1-a), linear interpolation when the grain's rate is not 1;
//   * the cloud starts at the region's START; SCAN moves it (32 = real time, 0 = frozen, negative = backwards),
//     wrapping inside START..END; every grain reads from the cloud's position +- SPRAY (random, up to 3 s);
//   * SIZE = grain length 10 ms .. 1 s (x^2), DENSITY = overlap 2^(10.4 (d - 0.5)): ~0.03 .. 1 (at 64) .. ~37;
//     past NG grains of overlap the voices stay 1/NG of a grain apart with +-35 % random spacing (no pumping);
//   * SCATTER = random spacing between grains (up to +-90 %); every grain starts 0..64 frames late at random (GR_JIT:
//     keeps 1.63's timbre for pitched clouds without a tone at the block rate);
//   * SPREAD = random pitch (up to +-1 octave, x^2) and pan per grain; the voice's rate (PITCH + LFO pitch, and the
//     file's sample rate) sets every grain's speed when it starts;
//   * level: coherent clouds 1 / overlap^0.75, scattered ones 0.82 / overlap^0.25, blended by SPRAY, SPREAD detune
//     and SCAN-vs-rate drift (the "scattered-cloud level rule"); ramped (no zipper on DENSITY / SIZE moves);
//   * a OneShot cloud fades over its last 256 frames before the voice stops at the region's edge.
// What is different from the 1.63 binary patch (better, not a sound change):
//   * samples are already float in RAM here: grains read the track's own planar buffers directly (no PCM convert,
//     no stock read fallback); a grain at rate 1 reads them in place with no copy at all;
//   * there is no stock voice read under a GRAIN voice: Voice only advances its play position (for OneShot end,
//     LOOP, Gate), so a GRAIN track costs the grains and nothing else;
//   * a retrigger is a fresh voice (TrackVoices' second slot fades the old one out in 2 ms): the note-start frame /
//     block-count tricks 1.63 needed inside one PlayerUnit are not needed.
// Knob values (ints): SCATTER 0..127, SCAN -64..63, SIZE 0..127, DENSITY 0..127, SPRAY 0..127, SPREAD 0..127.
#pragma once
#include "Pcm.h"                        // [optdsp]
#include "BlockLen.h"   // [lowlat]
#include <atomic>
#include <cstdint>
#include <cstring>
#include "../../src/pcmfmt.h"   // [pcm] native sample reads
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && ! defined(GRN_NO_NEON)   // (tests build the scalar path too)
#include <arm_neon.h>
#define GRN_NEON 1
#endif

namespace grn
{
constexpr int NG = 8;                 // grains per voice (1.63's CPU cap)
constexpr int CH = 64;                // output frames per chunk of one grain
constexpr int kNatSpan = 2048;        // [pcm] source frames one chunk may read from a native (non-float) sample
constexpr float kJit = 64.0f;         // random start delay per grain, frames (grain2.c GR_JIT)
constexpr float kEndFade = 256.0f;    // OneShot end fade, output frames (grain2.c ENDFADE)
constexpr float kSatScat = 0.35f;     // spacing jitter once every voice is in use (grain2.c GR_SATSCAT, GR_SATMODE 2)

enum Knob { Scatter = 0, Scan, Size, Density, Spray, Spread, NumKnobs };
inline int knobMin (int k) { return k == Scan ? -64 : 0; }
inline int knobMax (int k) { return k == Scan ? 63 : 127; }
inline int clampKnob (int k, int v) { const int lo = knobMin (k), hi = knobMax (k); return v < lo ? lo : v > hi ? hi : v; }
constexpr int kDefault[NumKnobs] = { 0, 32, 40, 80, 0, 0 };          // when GRAIN is first chosen (1.63)
inline const char* knobName (int k)
{
    static const char* n[NumKnobs] = { "JITTER", "SPEED", "SIZE", "DENSITY", "SPRAY", "SPREAD" };
    return n[k >= 0 && k < NumKnobs ? k : 0];
}

// Step locks, 1.63 layout: StepData ids 0x13 / 0x14 / 0x15 = SCATTER + SCAN, SIZE + DENSITY, SPRAY + SPREAD; one byte
// each in the id's value (knob 2i low byte, 2i + 1 next byte), byte = value + 1 (SCAN + 65), 0 = not locked.
constexpr int kLockId0 = 0x13;
inline int lockByte (int k, int v) { return clampKnob (k, v) + 1 + (k == Scan ? 64 : 0); }
inline int lockValue (int k, int byte) { return byte - 1 - (k == Scan ? 64 : 0); }
// the lock of knob k in the raw value of its id (value < 0 = empty step slot = none); returns false when not locked
constexpr int32_t kWaveTag = 0x100000;  // [wave] bit 20 = the id holds WAVE locks (Wave.h), never GRAIN's (1.63 never set it)
inline bool decodeLock (int32_t raw, int k, int& v)
{
    if (raw < 0 || (raw & kWaveTag)) return false;
    const int b = (int) ((uint32_t) raw >> (8 * (k & 1)) & 0xffu);
    if (b == 0) return false;
    v = clampKnob (k, lockValue (k, b));
    return true;
}
inline int32_t encodeLock (int32_t raw, int k, int v)
{
    uint32_t w = (raw < 0 || (raw & kWaveTag)) ? 0u : (uint32_t) raw & 0xffffu;   // [wave] a WAVE step's bytes: replaced
    const int sh = 8 * (k & 1);
    w = (w & ~(0xffu << sh)) | ((uint32_t) lockByte (k, v) << sh);
    return (int32_t) w;
}

// The knob values a note plays with (1.63 order): aftertouch while pressed (0..1 between the knob's ends; < 0 = not
// driven) replaces the step lock (lockSet bit k), which replaces the track's value; LFO / envelope add on top
// (-1..1 of the knob's whole range, x 127).
inline void effective (const int track[NumKnobs], const int lock[NumKnobs], unsigned lockSet, const float* at,
                       const float* mod, int out[NumKnobs])
{
    for (int k = 0; k < NumKnobs; ++k)
    {
        int v = (lockSet >> k & 1u) ? lock[k] : track[k];
        if (at != nullptr && at[k] >= 0.0f) v = knobMin (k) + (int) (at[k] * 127.0f + 0.5f);
        if (mod != nullptr) v += (int) (mod[k] * 127.0f);
        out[k] = clampKnob (k, v);
    }
}

struct Grain
{
    int pos = 0;            // source frame ...
    uint32_t frac = 0;      // ... and fraction / 2^32
    uint32_t incf = 0;      // source frames per output frame: fraction (whole part inci)
    int inci = 1;
    int age = 0, len = 0;   // output frames played / in all
    float inv = 0;          // 1 / unrounded length: window 4 a (1 - a), a = age * inv
    float gl = 1, gr = 1;   // pan gains
    int delay = 0;          // frames into the current block before it starts
    bool on = false;
};

struct State
{
    bool wasPlaying = false;
    uint32_t rng = 0x9e3779b9u;
    float scanOff = 0, countdown = 0, norm = 1, jit = 0, satscat = 0;
    int key = 0;                                  // SIZE / DENSITY the derived values were made for (0 = none)
    float glen = 0, interval = 0, normt = 1, nb = 1;
    float headpos = 0, headrate = 0;              // for the display
    Grain g[NG];
    void reset (uint32_t seed)
    {
        wasPlaying = false; key = 0; interval = 0; countdown = 0;
        rng = seed ? seed : 0x9e3779b9u;
        for (auto& x : g) x.on = false;
    }
};

struct Io
{
    const void* L = nullptr;      // the sample, planar, frames >= end (+ the loader's spare frame); [pcm] format fmt
    const void* R = nullptr;
    uint8_t fmt = 0;              // [pcm] pcm::Fmt (0 = float)
    int start = 0, end = 0;       // play region (frames)
    float ratio = 1;              // the voice's rate: source frames per output frame
    int n = 0;                    // frames this block
    float* outL = nullptr;        // written (not added): the cloud before the level ramp
    float* outR = nullptr;
    double oldpos = 0, newpos = 0;// the voice's play position before / after this block (OneShot end fade)
    bool noend = false;           // LOOP: the voice never stops at the region's edge
    bool reverse = false;
    float fs = 44100.0f;
};

// ---- small maths (no libm on the audio path) -------------------------------------------------------------------
inline float frand (State& s)                       // -1 .. 1 (xorshift)
{
    uint32_t x = s.rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s.rng = x;
    return (float) (int32_t) x * (1.0f / 2147483648.0f);
}
inline float exp2_1 (float y) { return 1.0f + y * (0.693147f + y * (0.240227f + y * (0.0555041f + y * 0.0096181f))); }   // |y| <= 1
inline float clampf (float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float wrapf (float p, float lo, float rlen)
{
    while (p >= lo + rlen) p -= rlen;
    while (p < lo) p += rlen;
    return p;
}
inline float fsqrt (float x) { return __builtin_sqrtf (x); }

// out += src * window * pan for m frames from the grain's frame `age`. Window w(x) = c1 x - c2 x^2 (= 4 a (1 - a)),
// exact for the first frames of the chunk, then stepped by its first and (constant) second difference.
inline void mixwin (float* oL, float* oR, const float* sL, const float* sR, int m, int age, float inv, float gl, float gr)
{
    const float c1 = 4.0f * inv, c2 = c1 * inv, a = (float) age;
    int i = 0;
#if GRN_NEON
    if (m >= 4)
    {
        float w0[4], d0[4];
        for (int j = 0; j < 4; ++j)
        {
            const float x = a + (float) j;
            w0[j] = x * (c1 - c2 * x);
            d0[j] = 4.0f * c1 - c2 * (8.0f * x + 16.0f);            // w(x + 4) - w(x)
        }
        float32x4_t w = vld1q_f32 (w0), d = vld1q_f32 (d0);
        const float32x4_t dd = vdupq_n_f32 (-32.0f * c2);
        for (; i + 4 <= m; i += 4)
        {
            const float32x4_t wl = vmulq_n_f32 (w, gl), wr = vmulq_n_f32 (w, gr);
            vst1q_f32 (oL + i, simd::mla (vld1q_f32 (oL + i), vld1q_f32 (sL + i), wl));
            vst1q_f32 (oR + i, simd::mla (vld1q_f32 (oR + i), vld1q_f32 (sR + i), wr));
            w = vaddq_f32 (w, d); d = vaddq_f32 (d, dd);
        }
    }
#else
    {
        float x = a, w = x * (c1 - c2 * x), d = c1 - c2 * (2.0f * x + 1.0f);
        const float dd = -2.0f * c2;
        for (; i < m; ++i) { oL[i] += sL[i] * w * gl; oR[i] += sR[i] * w * gr; w += d; d += dd; }
    }
#endif
    for (; i < m; ++i)
    {
        const float x = a + (float) i, w = x * (c1 - c2 * x);
        oL[i] += sL[i] * w * gl; oR[i] += sR[i] * w * gr;
    }
}

// [optdsp] pcm_read of cnt frames, several at once
inline void native (const void* p, int fmt, int pos, int cnt, float* out)
{
    const int last = pos + cnt - 1;
    if (fmt == pcm::S16) pcm::window<pcm::S16> (p, pos, cnt, last, out);
    else if (fmt == pcm::S24) pcm::window<pcm::S24> (p, pos, cnt, last, out);
    else pcm_read (p, fmt, pos, cnt, out);
}

// m output frames from src at inci + incf / 2^32 frames per frame (phase frac), linear interpolation, planar
inline void resample (const float* a, const float* b, float* dL, float* dR, int m, uint32_t frac, uint32_t incf, int inci)
{
    int j = 0, i = 0;
#if GRN_NEON
    // [opt] 4 frames at a time: the same 32.32 phase steps (integer, scalar), then the two taps of each frame loaded as
    // pairs (a[j], a[j+1]: nothing past what the scalar loop reads), de-interleaved, and the same x0 + (x1 - x0) * f
    // (ARMv7 VMLA is not fused, like the scalar VFP code; on the unit both paths give the same bits)
    const float32x4_t k32 = vdupq_n_f32 (1.0f / 4294967296.0f);
    for (; i + 4 <= m; i += 4)
    {
        uint32_t fr[4]; int jj[4];
        for (int q = 0; q < 4; ++q)
        {
            fr[q] = frac; jj[q] = j;
            const uint32_t nf = frac + incf;
            j += inci + (nf < frac);
            frac = nf;
        }
        const float32x4_t f = vmulq_f32 (vcvtq_f32_u32 (vld1q_u32 (fr)), k32);
        const float32x4x2_t pa = vuzpq_f32 (vcombine_f32 (vld1_f32 (a + jj[0]), vld1_f32 (a + jj[1])),
                                            vcombine_f32 (vld1_f32 (a + jj[2]), vld1_f32 (a + jj[3])));
        const float32x4x2_t pb = vuzpq_f32 (vcombine_f32 (vld1_f32 (b + jj[0]), vld1_f32 (b + jj[1])),
                                            vcombine_f32 (vld1_f32 (b + jj[2]), vld1_f32 (b + jj[3])));
        vst1q_f32 (dL + i, simd::mla (pa.val[0], vsubq_f32 (pa.val[1], pa.val[0]), f));
        vst1q_f32 (dR + i, simd::mla (pb.val[0], vsubq_f32 (pb.val[1], pb.val[0]), f));
    }
#endif
    for (; i < m; ++i)
    {
        const float f = (float) frac * (1.0f / 4294967296.0f);
        dL[i] = a[j] + (a[j + 1] - a[j]) * f;
        dR[i] = b[j] + (b[j + 1] - b[j]) * f;
        const uint32_t nf = frac + incf;
        j += inci + (nf < frac);
        frac = nf;
    }
}

inline void spawn (State& s, Grain& g, const int* prm, const Io& io, float head, float rlen, int off)
{
    float len = s.glen;
    float x = (float) prm[Spray] * (1.0f / 127.0f);
    const float spray = 3.0f * x * x * io.fs;
    x = (float) prm[Spread] * (1.0f / 127.0f);
    const float sp = x * x;
    const float pitch = exp2_1 (frand (s) * sp);     // up to +-1 octave
    const float pan = frand (s) * x;
    const float inc = clampf (io.ratio * pitch, 0.05f, 8.0f);
    float need = len * inc + 2.0f;                   // source frames this grain reads
    if (need > rlen)                                 // the region is shorter than the grain: fit the grain to it
    {
        len = (rlen - 2.0f) / inc;
        if (len < 8.0f) len = 8.0f;
        need = len * inc + 2.0f;
    }
    const float lo = (float) io.start;
    float hi = (float) io.end - need;
    if (hi < lo) hi = lo;
    float p = head + frand (s) * spray;
    if (rlen > 0.0f) p = wrapf (p, lo, rlen);
    p = clampf (p, lo, hi);
    const int ii = (int) inc, ip = (int) p;
    const bool unity = inc == 1.0f;                  // the sample's own rate: whole frames, no interpolation
    g.pos = ip;
    g.frac = unity ? 0u : (uint32_t) ((p - (float) ip) * 4294967296.0f);
    g.inci = ii;
    g.incf = (uint32_t) ((inc - (float) ii) * 4294967296.0f);
    g.age = 0;
    g.len = (int) len + (len > (float) (int) len);
    g.inv = 1.0f / len;
    g.gl = pan > 0.0f ? 1.0f - pan : 1.0f;
    g.gr = pan < 0.0f ? 1.0f + pan : 1.0f;
    g.delay = off;
    g.on = true;
}

// One block of the cloud into io.outL / io.outR (overwritten). g0 / g1 = the cloud's level at the block's first frame
// and after its last (ramp), for the caller to fold into its envelope x gain multiply. Returns false when nothing
// sounds (the outputs are then left untouched).
inline bool render (State& s, const int* prm, const Io& io, float& g0, float& g1)
{
    const int n = io.n;
    if (n <= 0) return false;
    const float rlen = (float) (io.end - io.start), lo = (float) io.start;
    if (rlen < 2.0f || io.L == nullptr) { s.wasPlaying = false; return false; }

    // SIZE / DENSITY -> grain length, spacing, level: only when they moved
    const int key = 1 + prm[Size] + (prm[Density] << 8);
    if (key != s.key)
    {
        float x = (float) prm[Size] * (1.0f / 127.0f);
        const float glen = (0.010f + 0.990f * x * x) * io.fs;
        const float d = (float) prm[Density] * (1.0f / 127.0f) - 0.5f;
        float overlap = exp2_1 (d * 2.0f);
        overlap = overlap * overlap * overlap * overlap;
        overlap = overlap * exp2_1 (d * 1.2f) * exp2_1 (d * 1.2f);           // 2^(10.4 d)
        float interval = glen / overlap;
        if (interval < 16.0f) interval = 16.0f;
        s.satscat = 0.0f;
        if (interval < glen * (1.0f / (float) NG)) { interval = glen * (1.0f / (float) NG); s.satscat = kSatScat; }
        const float ov = overlap > (float) NG ? (float) NG : overlap;
        const float rs = fsqrt (ov);
        if (s.interval > 0.0f && s.countdown > 0.0f) s.countdown *= interval / s.interval;   // keep the next grain's place
        s.glen = glen;
        s.interval = interval;
        s.normt = ov > 1.0f ? 1.0f / (rs * fsqrt (rs)) : 1.0f;              // 1 / overlap^0.75
        s.nb = ov > 1.0f ? 0.82f / fsqrt (rs) : 1.0f - 0.18f * ov;           // 0.82 / overlap^0.25
        s.key = key;
    }
    // level rule: coherent (1 / ov^0.75) .. scattered (0.82 / ov^0.25), coh falls with SPRAY, SPREAD detune over a
    // grain, and SCAN drifting from the grains' own speed over one grain interval
    float normt;
    {
        float coh = 1.0f - (float) prm[Spray] * (1.0f / 8.0f);
        const float xs = (float) prm[Spread] * (1.0f / 127.0f);
        const float c2 = 1.0f - xs * xs * s.glen * (693.0f / io.fs);
        const float dl = (float) prm[Scan] * (1.0f / 32.0f) - io.ratio;
        const float c3 = 1.0f - (dl < 0.0f ? -dl : dl) * s.interval * (1.0f / 64.0f);
        coh = clampf (coh, 0.0f, 1.0f) * clampf (c2, 0.0f, 1.0f) * clampf (c3, 0.0f, 1.0f);
        normt = s.nb + (s.normt - s.nb) * coh;
    }

    if (! s.wasPlaying)                               // a new note: the cloud starts at START on the note's frame
    {
        for (auto& x : s.g) x.on = false;
        s.norm = normt;
        s.scanOff = 0.0f;
        s.countdown = 0.0f;
        s.jit = 0.0f;
    }
    s.wasPlaying = true;

    const float head = wrapf (lo + s.scanOff, lo, rlen);
    const float headrate = (float) prm[Scan] * (1.0f / 32.0f);
    s.headrate = headrate;
    s.scanOff += headrate * (float) n;
    while (s.scanOff >= rlen) s.scanOff -= rlen;
    while (s.scanOff <= -rlen) s.scanOff += rlen;

    float scat = (float) prm[Scatter] * (1.0f / 127.0f) * 0.9f;
    if (scat < s.satscat) scat = s.satscat;

    std::memset (io.outL, 0, sizeof (float) * (size_t) n);
    std::memset (io.outR, 0, sizeof (float) * (size_t) n);

    // the grains: first the ones already playing (freeat = the frame each voice is free from), then new ones, each on
    // its own frame: when due, or with every voice busy, the frame one comes free
    float tL[CH], tR[CH];
    float nL[kNatSpan], nR[kNatSpan];        // [pcm] a native sample's frames of one chunk, as float
    int freeat[NG];
    int k = 0;
    bool any = false;
    for (;;)
    {
        Grain* g;
        int idx;
        if (k < NG)
        {
            idx = k++;
            g = &s.g[idx];
            if (! g->on) { freeat[idx] = 0; continue; }
        }
        else
        {
            if (! (s.countdown + s.jit < (float) n)) break;
            int due = (int) (s.countdown + s.jit), bf = n;
            if (due < 0) due = 0;
            idx = -1;
            for (int i = 0; i < NG; ++i)
                if (freeat[i] < bf) { bf = freeat[i]; idx = i; }
            if (idx < 0) { s.countdown = (float) n; s.jit = 0.0f; break; }     // every voice busy to the block's end
            g = &s.g[idx];
            if (bf > due) { due = bf; s.countdown = (float) due; }            // late: the next grain is timed from here
            spawn (s, *g, prm, io, due ? wrapf (head + headrate * (float) due, lo, rlen) : head, rlen, due);
            s.countdown += s.interval * (1.0f + scat * frand (s));            // SCATTER: uneven spacing
            s.jit = (frand (s) + 1.0f) * (0.5f * kJit);
        }
        any = true;
        int o = g->delay;
        g->delay = 0;
        const uint64_t inc = ((uint64_t) (uint32_t) g->inci << 32) | g->incf;
        const bool unity = g->inci == 1 && g->incf == 0 && g->frac == 0;
        while (o < n && g->age < g->len)
        {
            int m = n - o;
            if (m > CH) m = CH;
            if (m > g->len - g->age) m = g->len - g->age;
            uint64_t last = g->frac + inc * (uint32_t) (m - 1);             // the last frame's phase
            int cnt = unity ? m : (int) (last >> 32) + 2;
            // [pcm] a native sample: the frames this chunk reads, converted to float first (exact); a span beyond the
            // scratch (a rate > ~30: never with the app's ranges) takes smaller chunks
            while (io.fmt != 0 && cnt > kNatSpan && m > 1) { m >>= 1; last = g->frac + inc * (uint32_t) (m - 1); cnt = unity ? m : (int) (last >> 32) + 2; }
            if (g->pos < 0 || g->pos + cnt > io.end + 1) { g->age = g->len; break; }   // never read outside the region
            const float* sL;
            const float* sR;
            if (io.fmt == 0) { sL = static_cast<const float*> (io.L) + g->pos; sR = static_cast<const float*> (io.R) + g->pos; }
            else
            {
                native (io.L, io.fmt, g->pos, cnt, nL);
                if (io.R != io.L) native (io.R, io.fmt, g->pos, cnt, nR);
                sL = nL; sR = io.R != io.L ? nR : nL;
            }
            if (! unity) { resample (sL, sR, tL, tR, m, g->frac, g->incf, g->inci); sL = tL; sR = tR; }
            last += inc;
            g->pos += (int) (last >> 32);
            g->frac = (uint32_t) last;
            mixwin (io.outL + o, io.outR + o, sL, sR, m, g->age, g->inv, g->gl, g->gr);
            g->age += m;
            o += m;
        }
        if (g->age >= g->len) { g->on = false; freeat[idx] = o < n ? o : n; }
        else freeat[idx] = n;
    }
    s.countdown -= (float) n;

    // level ramp: a quarter of the way per 64 frames towards this overlap's level; OneShot: down to 0 over the last
    // kEndFade frames before the voice stops at the region's edge
    g0 = s.norm; g1 = normt;
    {
        const float d = g1 - g0;
        if (d > 1e-4f || d < -1e-4f) { const float c = blk::len() == 64 ? (float) n * (1.0f / 256.0f) : 1.0f - blk::pow75 (n); g1 = g0 + d * (c < 1.0f ? c : 1.0f); }   // [lowlat]
    }
    s.norm = g1;
    if (! io.noend)
    {
        double adv = io.newpos - io.oldpos;
        if (io.reverse) adv = -adv;
        if (adv > 0.0 && adv < (double) (1 << 20))
        {
            const float span = (float) adv * (kEndFade / (float) n);
            const float d0 = io.reverse ? (float) (io.oldpos - io.start) : (float) (io.end - io.oldpos);
            const float d1 = d0 - (float) adv;
            if (d1 < span) { const float is = 1.0f / span; g0 *= clampf (d0 * is, 0.0f, 1.0f); g1 *= clampf (d1 * is, 0.0f, 1.0f); }
        }
    }
    s.headpos = wrapf (lo + s.scanOff, lo, rlen);
    return any;
}

// ---- the waveform animation: what the UI draws (one track at a time, the one shown) ------------------------------
struct View
{
    int active = 0;           // a GRAIN voice rendered in the last block
    uint32_t block = 0;       // + 1 per publish (the UI hides markers that stop moving)
    int start = 0, len = 0;   // play region, frames
    float head = 0;           // the cloud's position, frames
    int ng = 0;
    float pos[NG] {};         // live grains: position (frames) ...
    float alpha[NG] {};       // ... and window 0..1
};
// single writer (audio thread), single reader (UI), seqlock
class ViewBox
{
public:
    void post (const View& v)
    {
        seq.fetch_add (1, std::memory_order_acq_rel);
        std::memcpy (static_cast<void*> (&box), &v, sizeof v);
        seq.fetch_add (1, std::memory_order_release);
    }
    bool read (View& out) const
    {
        for (int tries = 0; tries < 4; ++tries)
        {
            const uint32_t s1 = seq.load (std::memory_order_acquire);
            if (s1 & 1u) continue;
            std::memcpy (static_cast<void*> (&out), &box, sizeof out);
            std::atomic_thread_fence (std::memory_order_acquire);
            if (seq.load (std::memory_order_relaxed) == s1) return true;
        }
        return false;
    }
private:
    std::atomic<uint32_t> seq { 0 };
    View box;
};
inline void fillView (const State& s, int start, int len, View& v)
{
    v.start = start; v.len = len; v.head = s.headpos; v.ng = 0;
    for (const auto& g : s.g)
    {
        if (! g.on || g.len <= 0) continue;
        const float a = (float) g.age * g.inv;
        v.pos[v.ng] = (float) g.pos;
        v.alpha[v.ng] = 4.0f * a * (1.0f - a);
        ++v.ng;
    }
}
}
