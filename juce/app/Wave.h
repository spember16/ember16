// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [wave] WAVETABLE playback (TIME STRETCH = WAVE, our feature beside GRAIN): the track's sample region START..LENGTH is
// read as a table of N equal frames, each frame is ONE CYCLE of an oscillator played at the note's pitch. Plain C++
// (no JUCE): the table builder runs on the UI / loader thread (allocates), the renderer on the audio thread (no
// allocation, no locks, no libm in the per-sample loop). Built natively in the Mac harness (tools/wave_test.cpp).
//
// Design (user idea 2026-11-25: "we already have single cycle waveforms on the device from the sample"):
//   * Frames: FRAME SIZE AUTO / 256 / 512 / 1024 / 2048 / 4096 samples. AUTO = the whole region when it is at most
//     4096 samples (one single cycle file, e.g. the library's single-cycle waveforms), else 2048 (the common
//     multi-cycle wavetable file layout). N = region / frame size (a region shorter than one frame = one frame of the
//     region's length); at most kMaxFrames (128) frames, picked evenly across the region when there are more.
//   * Stereo samples are summed to mono (L + R) / 2; DC is removed (an oscillator must not carry an offset).
//   * Anti-aliasing: per frame a mip-map of 10 octave levels made by FFT (level j holds harmonics 1 .. 512 >> j in a
//     table of max (4096 >> j, 256) samples: >= 8 samples per cycle of its top harmonic, 16+ from level 4 on), read
//     with 4-point Hermite interpolation. The level is picked per block so the top harmonic stays at or below half the
//     sample rate (no harmonic aliasing; what is left is interpolation images: a 2048-sample saw measures -64 to -68 dB
//     at 440 Hz .. 1 kHz and below -80 dB from 2.5 kHz up, tools/wave_test.cpp; a linear read of 2x smaller tables
//     was -25..-42 dB). Cost: the top octave of the spectrum lies between fs/4 and fs/2 depending on the note; a level
//     change (pitch across an octave boundary) crossfades the two levels over one block. Memory 35 KB per frame
//     (4.5 MB at 128 frames).
//   * Pitch: PITCH 0 (no pad / SCALE / MIDI offset) = a 256-sample cycle at its natural pitch, i.e. the file's rate /
//     256 Hz (172.27 Hz at 44.1 kHz, F3 - 23 cents), for EVERY frame size: FRAME SIZE never transposes, and a
//     256-sample single cycle plays exactly as recorded. (A frame-size "natural" rule would put a 2048-sample table at
//     21.5 Hz, below what PITCH +-24 can lift.) Track PITCH, step / pad / MIDI pitch and LFO / ENV / AT pitch add.
//   * Knobs (PLAYBACK, SHIFT layer, as GRAIN's): POSITION 0..127 = first..last frame (interpolated between neighbours
//     as MORPH says), SCAN -64..63 = auto-scan speed (0 off; +-1 = one sweep in ~33 s .. +-64 = ~3.8 sweeps a second;
//     negative = backwards; wraps round, last frame morphs into the first), FRAME SIZE (above), MORPH 0..127 (0 =
//     stepped: the nearest frame; 127 = a full crossfade between neighbours), DETUNE 0..127 (0 = one oscillator;
//     above = two, +-0 .. +-25 cents (x^2), spread left / right), TONE 0..127 (127 = open; lower = 12 dB/oct low-pass
//     from ~20 kHz down to ~20 Hz).
//   * LOOP / reverse / START-LENGTH step locks / slices do not apply (the table is the track's region); the AMP
//     envelope shapes the note; Gate releases on note off; OneShot runs ATTACK - HOLD - RELEASE (HOLD INF = until the
//     next hit, a choke or stop - or until DECAY with SUSTAIN 0 has faded it out).
//   * Every knob but FRAME SIZE is a step-lock and LFO / ENV / aftertouch target (FRAME SIZE rebuilds the table,
//     which is never done on the audio thread).
#pragma once
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>
#include "../../src/pcmfmt.h"   // [pcm]

namespace wav
{
enum Knob { Position = 0, Scan, FrameSize, Morph, Detune, Tone, NumKnobs };
inline int knobMin (int k) { return k == Scan ? -64 : 0; }
inline int knobMax (int k) { return k == Scan ? 63 : k == FrameSize ? 5 : 127; }
inline int clampKnob (int k, int v) { const int lo = knobMin (k), hi = knobMax (k); return v < lo ? lo : v > hi ? hi : v; }
constexpr int kDefault[NumKnobs] = { 0, 0, 0, 127, 0, 127 };       // when WAVE is first chosen
inline bool modulatable (int k) { return k != FrameSize; }
inline const char* knobName (int k)
{
    static const char* n[NumKnobs] = { "POSITION", "SCAN", "FRAME SIZE", "MORPH", "DETUNE", "TONE" };
    return n[k >= 0 && k < NumKnobs ? k : 0];
}
inline const char* frameSizeName (int v)
{
    static const char* n[6] = { "AUTO", "256", "512", "1024", "2048", "4096" };
    return n[v < 0 ? 0 : v > 5 ? 5 : v];
}
// the frame length in samples for FRAME SIZE v and a region of len samples
inline int64_t frameLen (int v, int64_t len)
{
    if (v <= 0) return len <= 4096 ? len : 2048;
    const int64_t f = (int64_t) 128 << (v > 5 ? 5 : v);
    return f < len ? f : len;
}

// ---- step locks: the GRAIN ids 0x13 / 0x14 / 0x15 (a track is GRAIN or WAVE, never both), two knobs per id as GRAIN
// packs them (knob 2i low byte, 2i + 1 next byte, byte = value + 1, SCAN + 65, 0 = not locked) + bit 20 of the 22-bit
// value = "these are WAVE locks" (GRAIN's 1.63 locks never set it; grn::decodeLock ignores tagged values and a WAVE
// decode ignores untagged ones, so a step that changes mode never plays the other mode's numbers). FRAME SIZE is never
// locked (its byte stays 0).
constexpr int kLockId0 = 0x13;
constexpr int32_t kTag = 0x100000;
inline int lockByte (int k, int v) { return clampKnob (k, v) + 1 + (k == Scan ? 64 : 0); }
inline bool decodeLock (int32_t raw, int k, int& v)
{
    if (raw < 0 || ! (raw & kTag) || k == FrameSize) return false;
    const int b = (int) ((uint32_t) raw >> (8 * (k & 1)) & 0xffu);
    if (b == 0) return false;
    v = clampKnob (k, b - 1 - (k == Scan ? 64 : 0));
    return true;
}
inline int32_t encodeLock (int32_t raw, int k, int v)
{
    uint32_t w = (raw < 0 || ! (raw & kTag)) ? 0u : (uint32_t) raw & 0xffffu;
    if (k == FrameSize) return (int32_t) (w | (uint32_t) kTag);
    const int sh = 8 * (k & 1);
    w = (w & ~(0xffu << sh)) | ((uint32_t) lockByte (k, v) << sh);
    return (int32_t) (w | (uint32_t) kTag);
}

// knob values a note plays with (GRAIN's rule): aftertouch (0..1 between the knob's ends, < 0 = not driven) replaces
// the step lock, which replaces the track value; LFO / ENV add (-1..1 of the knob's range x 127). FRAME SIZE = track.
inline void effective (const int track[NumKnobs], const int lock[NumKnobs], unsigned lockSet, const float* at,
                       const float* mod, int out[NumKnobs])
{
    for (int k = 0; k < NumKnobs; ++k)
    {
        int v = track[k];
        if (modulatable (k))
        {
            if (lockSet >> k & 1u) v = lock[k];
            if (at != nullptr && at[k] >= 0.0f) v = knobMin (k) + (int) (at[k] * 127.0f + 0.5f);
            if (mod != nullptr) v += (int) (mod[k] * 127.0f);
        }
        out[k] = clampKnob (k, v);
    }
}

// ---- the table -----------------------------------------------------------------------------------------------------
constexpr int kLevels = 10;              // level j: 2048 >> j samples, harmonics 1 .. 512 >> j
#ifndef WAV_OVER
#define WAV_OVER 8                       // table samples per cycle of a level's top harmonic (levels 0..)
#endif
#ifndef WAV_MIN
#define WAV_MIN 256                      // smallest level table (the top levels: more samples per cycle, ~free)
#endif
#ifndef WAV_HERMITE
#define WAV_HERMITE 1                    // 1 = 4-point Hermite read, 0 = linear
#endif
constexpr int kOver = WAV_OVER, kH0 = 512, kMinSize = WAV_MIN;
constexpr int kSize0 = kH0 * kOver, kMaxFrames = 128;
constexpr double kRefCycle = 256.0;      // PITCH 0 = file rate / 256 Hz
constexpr int levelSize (int j) { return (kSize0 >> j) > kMinSize ? (kSize0 >> j) : kMinSize; }
constexpr int levelHarm (int j) { return kH0 >> j; }     // harmonics 1 .. this in level j
// each level: 1 guard sample before, the cycle, 3 after (interpolation never wraps); level() points at sample 0
inline int levelOffset (int j) { int o = 1; for (int i = 0; i < j; ++i) o += levelSize (i) + 4; return o; }
constexpr int strideOf() { int o = 0; for (int i = 0; i < kLevels; ++i) o += levelSize (i) + 4; return o; }
constexpr int kStride = strideOf();

struct Table
{
    // what it was built from (Engine compares this to decide a rebuild)
    const void* srcL = nullptr;          // [pcm] (any sample format)
    int64_t start = 0, len = 0, frameLen = 0;
    int sizeKnob = 0;
    int frames = 0;
    std::vector<float> data;             // frames x kStride
    const float* level (int f, int j) const { return data.data() + (size_t) f * kStride + levelOffset (j); }
    size_t bytes() const { return data.size() * sizeof (float); }
};

// in-place radix-2 FFT (n a power of two); inverse = conjugate twiddles, no scaling
inline void fft (std::complex<double>* a, int n, bool inverse)
{
    for (int i = 1, j = 0; i < n; ++i)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (int len = 2; len <= n; len <<= 1)
    {
        const double ang = 2.0 * 3.14159265358979323846 / len * (inverse ? 1 : -1);
        const std::complex<double> wl (std::cos (ang), std::sin (ang));
        for (int i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0);
            for (int k = 0; k < len / 2; ++k)
            {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v; a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

// Build the table of a region (UI / loader thread: allocates; ~1 ms per 4 frames of 2048 on the Mac). L / R = the
// sample (planar), total = its frames. nullptr when there is nothing to build.
inline std::unique_ptr<Table> build (const void* L, const void* R, int fmt, int64_t total, int64_t start, int64_t len, int sizeKnob);
inline std::unique_ptr<Table> build (const float* L, const float* R, int64_t total, int64_t start, int64_t len, int sizeKnob)
{
    return build (L, R, 0, total, start, len, sizeKnob);
}
// [pcm] L / R in the sample's native format fmt (src/pcmfmt.h)
inline std::unique_ptr<Table> build (const void* L, const void* R, int fmt, int64_t total, int64_t start, int64_t len, int sizeKnob)
{
    if (L == nullptr || total < 2) return nullptr;
    if (R == nullptr) R = L;
    start = start < 0 ? 0 : start > total - 2 ? total - 2 : start;
    if (len < 2 || start + len > total) len = total - start;
    if (len < 2) return nullptr;
    const int64_t fl = frameLen (sizeKnob, len);
    if (fl < 2) return nullptr;
    const int64_t all = len / fl > 0 ? len / fl : 1;
    const int n = (int) (all > kMaxFrames ? kMaxFrames : all);
    auto t = std::make_unique<Table>();
    t->srcL = L; t->start = start; t->len = len; t->frameLen = fl; t->sizeKnob = sizeKnob; t->frames = n;
    t->data.assign ((size_t) n * kStride, 0.0f);
    int P = 1;
    while (P < fl) P <<= 1;
    std::vector<double> x ((size_t) fl);
    std::vector<std::complex<double>> X ((size_t) P), Y ((size_t) kSize0);
    const int maxK = std::min (P / 2 - 1, kH0);
    for (int f = 0; f < n; ++f)
    {
        const int64_t s = start + (int64_t) ((all * (int64_t) f) / n) * fl;   // frames picked evenly when there are more
        for (int64_t i = 0; i < fl; ++i) { const int64_t k = s + i < total ? s + i : total - 1; x[(size_t) i] = 0.5 * ((double) pcm_at (L, fmt, k) + (double) pcm_at (R, fmt, k)); }
        if (P == fl) for (int i = 0; i < P; ++i) X[(size_t) i] = x[(size_t) i];
        else                                                        // periodic Catmull-Rom up to the power of two
            for (int i = 0; i < P; ++i)
            {
                const double pos = (double) i * (double) fl / (double) P;
                const int64_t k = (int64_t) pos;
                const double u = pos - (double) k;
                auto at = [&] (int64_t q) { q %= fl; if (q < 0) q += fl; return x[(size_t) q]; };
                const double xm = at (k - 1), x0 = at (k), x1 = at (k + 1), x2 = at (k + 2);
                X[(size_t) i] = x0 + 0.5 * u * (x1 - xm + u * (2.0 * xm - 5.0 * x0 + 4.0 * x1 - x2 + u * (3.0 * (x0 - x1) + x2 - xm)));
            }
        fft (X.data(), P, false);
        for (int j = 0; j < kLevels; ++j)
        {
            const int S = levelSize (j), H = std::min (levelHarm (j), maxK);
            std::fill (Y.begin(), Y.begin() + S, std::complex<double> (0.0));
            for (int k = 1; k <= H; ++k) { const auto c = X[(size_t) k] / (double) P; Y[(size_t) k] = c; Y[(size_t) (S - k)] = std::conj (c); }
            fft (Y.data(), S, true);
            float* out = t->data.data() + (size_t) f * kStride + levelOffset (j);
            for (int i = 0; i < S; ++i) out[i] = (float) Y[(size_t) i].real();
            out[-1] = out[S - 1]; out[S] = out[0]; out[S + 1] = out[1]; out[S + 2] = out[2 % S];   // guards
        }
    }
    return t;
}

// ---- the oscillator (audio thread) ----------------------------------------------------------------------------------
struct State
{
    uint32_t ph[2] {};
    float scanOff = 0;                   // frames
    float pos = -1;                      // last block's position (frames; < 0 = a new note)
    float lp[2][2] {};                   // TONE: two one-pole stages, L / R
    int key = -1; float cut = 1.0f;      // TONE coefficient cache
    int lev = -1;                        // last block's mip level (a change crossfades over one block)
    float headpos = 0;                   // for the display: position at the last block, 0..1
    void reset() { ph[0] = 0; ph[1] = 0x40000000u; scanOff = 0; pos = -1; std::memset (lp, 0, sizeof lp); key = -1; lev = -1; }
};

inline float frac01 (float x) { return x - (float) (int) x; }
inline float shape (float x, float w)    // MORPH: x 0..1 between two frames -> blend (w 1 = linear, 0 = step)
{
    x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
    if (w >= 0.999f) return x;
    if (w <= 0.001f) return x < 0.5f ? 0.0f : 1.0f;
    const float b = (x - 0.5f) / w + 0.5f;
    return b < 0.0f ? 0.0f : b > 1.0f ? 1.0f : b;
}
inline int pickLevel (float cyclesPerSample)
{
    int j = 0;                                       // the first level whose top harmonic stays <= fs / 2
    while ((float) levelHarm (j) * cyclesPerSample > 0.5f && j < kLevels - 1) ++j;
    return j;
}

inline float rd (const float* x, uint32_t k, float f)
{
#if WAV_HERMITE
    const float xm = x[(int) k - 1], x0 = x[k], x1 = x[k + 1], x2 = x[k + 2];
    const float c1 = 0.5f * (x1 - xm), c2 = xm - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
#else
    return x[k] + (x[k + 1] - x[k]) * f;
#endif
}
// one oscillator, one frame pair: out[i] += w * lerp (A, B, b) at phase ph (not advanced: the caller does)
inline void tap (const float* A, const float* B, int sh, uint32_t ph, uint32_t inc, float b, float db, float w, float dw,
                 float* out, int n)
{
    const int fs = sh - 16;
    if (A == B || (b == 0.0f && db == 0.0f))
    {
        for (int i = 0; i < n; ++i)
        {
            const uint32_t k = ph >> sh;
            const float f = (float) ((ph >> fs) & 0xffffu) * (1.0f / 65536.0f);
            out[i] += w * rd (A, k, f);
            ph += inc; w += dw;
        }
        return;
    }
    for (int i = 0; i < n; ++i)
    {
        const uint32_t k = ph >> sh;
        const float f = (float) ((ph >> fs) & 0xffffu) * (1.0f / 65536.0f);
        const float a = rd (A, k, f), c = rd (B, k, f);
        out[i] += w * (a + (c - a) * b);
        ph += inc; b += db; w += dw;
    }
}

// One block into outL / outR (overwritten). cps = the note's oscillator frequency / 44100 (cycles per output sample)
// with pitch modulation in; prm = effective knob values; fresh = the note's first block (position set, no glide).
inline void render (State& s, const Table& t, const int* prm, float cps, float* outL, float* outR, int n, float fs = 44100.0f)
{
    std::memset (outL, 0, sizeof (float) * (size_t) n);
    std::memset (outR, 0, sizeof (float) * (size_t) n);
    const int N = t.frames;
    if (N <= 0 || n <= 0) return;
    // position: POSITION + the scan offset, frames; scanning wraps round (last -> first), else clamped
    const float base = (float) prm[Position] * (1.0f / 127.0f) * (float) (N - 1);
    const int sc = prm[Scan];
    if (sc != 0)
    {
        const float sweeps = 0.03f * std::exp2 ((float) ((sc < 0 ? -sc : sc) - 1) * (7.0f / 63.0f)) * (sc < 0 ? -1.0f : 1.0f);
        s.scanOff += sweeps * (float) N * (float) n / fs;
        while (s.scanOff >= (float) N) s.scanOff -= (float) N;
        while (s.scanOff < 0.0f) s.scanOff += (float) N;
    }
    const bool wrap = s.scanOff != 0.0f;
    float p1 = base + s.scanOff;
    if (wrap) { while (p1 >= (float) N) p1 -= (float) N; }
    else if (p1 > (float) (N - 1)) p1 = (float) (N - 1);
    float p0 = s.pos < 0.0f ? p1 : s.pos;
    // the scan's own movement inside one block stays continuous: unwrap p1 next to p0 when it wrapped round
    if (wrap && N > 1) { if (p1 - p0 > (float) N * 0.5f) p1 -= (float) N; else if (p0 - p1 > (float) N * 0.5f) p1 += (float) N; }
    s.pos = p1 < 0.0f ? p1 + (float) N : p1 >= (float) N ? p1 - (float) N : p1;
    s.headpos = N > 1 ? s.pos / (float) (N - 1 > 0 ? N - 1 : 1) : 0.0f;
    if (s.headpos > 1.0f) s.headpos = 1.0f;
    const float mw = (float) prm[Morph] * (1.0f / 127.0f);
    auto frameOf = [&] (float p, int& fa, int& fb, float& x)
    {
        while (p < 0.0f) p += (float) N;
        int a = (int) p; x = p - (float) a;
        a %= N; fa = a; fb = (a + 1) % N;
        if (! wrap && a == N - 1) { fb = a; x = 0.0f; }
    };
    // oscillators: DETUNE 0 = one; else two at -+d/2 cents (x^2 curve, up to +-25 cents)
    const int dt = prm[Detune];
    const int nosc = dt > 0 ? 2 : 1;
    float c[2] = { cps, cps };
    if (dt > 0)
    {
        const float cents = 25.0f * (float) dt * (float) dt / (127.0f * 127.0f);
        const float r = std::exp2 (cents / 1200.0f);
        c[0] = cps / r; c[1] = cps * r;
    }
    // mip level: a change (pitch moved across an octave boundary) crossfades old -> new over this block, so the
    // harmonics leaving / entering do not step the waveform
    const int j = pickLevel (c[nosc - 1]);
    const int jl[2] = { s.lev < 0 ? j : s.lev, j };
    const int nl = jl[0] != jl[1] ? 2 : 1;
    s.lev = j;
    auto shiftOf = [] (int lv) { int sh = 32; for (int q = levelSize (lv); q > 1; q >>= 1) --sh; return sh; };   // phase >> sh = index
    float bufA[256], bufB[256];
    float* ob[2] = { bufA, bufB };
    int fa0, fb0, fa1, fb1; float x0, x1;
    frameOf (p0, fa0, fb0, x0);
    frameOf (p1, fa1, fb1, x1);
    const bool same = fa0 == fa1;
    const float inv = 1.0f / (float) n;
    for (int o = 0; o < nosc; ++o)
    {
        float* out = ob[o];
        std::memset (out, 0, sizeof (float) * (size_t) n);
        const uint32_t inc = (uint32_t) ((double) c[o] * 4294967296.0);
        for (int li = 0; li < nl; ++li)
        {
            const int lv = jl[nl == 1 ? 1 : li], sh = shiftOf (lv);
            const float lw0 = nl == 1 ? 1.0f : (li == 0 ? 1.0f : 0.0f), ldw = nl == 1 ? 0.0f : (li == 0 ? -inv : inv);
            if (same)
            {
                const float b0 = shape (x0, mw), b1 = shape (x1, mw);
                tap (t.level (fa0, lv), t.level (fb0, lv), sh, s.ph[o], inc, b0, (b1 - b0) * inv, lw0, ldw, out, n);
            }
            else if (nl == 1)                                    // moved to another frame pair: crossfade the two
            {
                tap (t.level (fa0, lv), t.level (fb0, lv), sh, s.ph[o], inc, shape (x0, mw), 0.0f, 1.0f, -inv, out, n);
                tap (t.level (fa1, lv), t.level (fb1, lv), sh, s.ph[o], inc, shape (x1, mw), 0.0f, 0.0f, inv, out, n);
            }
            else                                                 // both at once (rare): old pair on the old level -> new on new
                tap (li == 0 ? t.level (fa0, lv) : t.level (fa1, lv), li == 0 ? t.level (fb0, lv) : t.level (fb1, lv), sh, s.ph[o], inc,
                     shape (li == 0 ? x0 : x1, mw), 0.0f, lw0, ldw, out, n);
        }
        s.ph[o] += inc * (uint32_t) n;
    }
    if (nosc == 1) { std::memcpy (outL, bufA, sizeof (float) * (size_t) n); std::memcpy (outR, bufA, sizeof (float) * (size_t) n); }
    else
    {
        const float sp = 0.5f * (float) dt / 127.0f, g = 0.7071f;    // spread: osc 1 left, osc 2 right
        const float gn = g, gf = g * (1.0f - sp);
        for (int i = 0; i < n; ++i) { outL[i] = gn * bufA[i] + gf * bufB[i]; outR[i] = gf * bufA[i] + gn * bufB[i]; }
    }
    // TONE: two one-pole low-pass stages (12 dB / oct), 127 = off
    const int tn = prm[Tone];
    if (tn < 127)
    {
        if (s.key < 0) { s.lp[0][0] = s.lp[0][1] = outL[0]; s.lp[1][0] = s.lp[1][1] = outR[0]; }   // switched on: no jump
        if (tn != s.key)
        {
            const float fc = 20.0f * std::exp2 ((float) tn * (10.0f / 127.0f));
            s.cut = 1.0f - std::exp (-6.2831853f * fc / fs);
            s.key = tn;
        }
        const float a = s.cut;
        float l0 = s.lp[0][0], l1 = s.lp[0][1], r0 = s.lp[1][0], r1 = s.lp[1][1];
        for (int i = 0; i < n; ++i)
        {
            l0 += a * (outL[i] - l0); l1 += a * (l0 - l1); outL[i] = l1;
            r0 += a * (outR[i] - r0); r1 += a * (r0 - r1); outR[i] = r1;
        }
        s.lp[0][0] = l0; s.lp[0][1] = l1; s.lp[1][0] = r0; s.lp[1][1] = r1;
    }
    else { s.key = -1; std::memset (s.lp, 0, sizeof s.lp); }
}

// ---- the thumbnail animation: the current frame position of the shown track (one at a time) -------------------------
struct View
{
    int active = 0;
    uint32_t block = 0;
    int frames = 0;
    float pos = 0;                       // 0..1 across the frames
};
class ViewBox                            // single writer (audio thread), single reader (UI), seqlock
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
}
