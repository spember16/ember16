// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxpic] The sound behind the EQ / FILTER curve (docs/FX_PICTURES_PLAN.md). Audio thread: the ONE slot whose picture is on the screen copies
// its input (mono) into a ring; every other slot pays one compare, and nothing at all is copied while no picture asks. No lock,
// no allocation. UI thread: a 2048-point spectrum of the newest samples, 128 columns 20 Hz .. 20 kHz.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fx
{
struct SpecTap
{
    static constexpr int kRing = 8192;                                  // 0.19 s: a reader has the newest 2048 long before they are overwritten
    static constexpr int kNone = -1, kBus = 1000;                       // insert slots: track * 4 + slot; the bus' effect slots: kBus + 0 / 1
    std::atomic<int> want { kNone };                                    // UI -> audio
    std::atomic<uint32_t> written { 0 };                                // audio -> UI: samples so far
    std::atomic<float> ring[kRing] {};

    void push (int key, const float* L, const float* R, int n)          // audio thread
    {
        if (want.load (std::memory_order_relaxed) != key) return;
        uint32_t w = written.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i, ++w) ring[w & (kRing - 1)].store (0.5f * (L[i] + R[i]), std::memory_order_relaxed);
        written.store (w, std::memory_order_release);
    }
};
inline SpecTap gSpecTap;

// UI thread
class Spectrum
{
public:
    static constexpr int kN = 2048, kH = kN / 2, kCols = 128;
    float col[kCols] {};                                                // 0..1, as shown
    static inline bool noFft = false;                                   // measuring only (test-drive builds)
    bool any = false;                                                   // something is (still) to be seen

    void clear() { std::memset (col, 0, sizeof col); std::memset (drawn, 0, sizeof drawn); any = false; seen = 0; fresh = true; }
    // what changed by a pixel or more in the last step, in kParts equal parts of the width: first / last column (c1 < c0: nothing), highest value
    static constexpr int kParts = 4;
    int c0[kParts] {}, c1[kParts] {}; float tops[kParts] {};
    // one step of `dt` seconds; true = the picture changed.
    bool step (SpecTap& tap, float dt)
    {
        const uint32_t w = tap.written.load (std::memory_order_acquire);
        float now[kCols] {};
        const bool moved = w != seen && ! fresh;
        if (fresh) { fresh = false; start = w; }                         // the ring may hold another slot's sound: wait for new samples
        seen = w;
        if (moved && w - start >= (uint32_t) kN)
        {
            if (noFft) for (int i = 0; i < kCols; ++i) now[i] = ((w >> 11) & 3) == 0 ? 0.6f - 0.003f * (float) i : 0.1f; else
            analyse (tap, w, now);
        }
        else if (! any) return false;
        const float up = 1.0f - std::exp (-dt / 0.03f), down = 1.0f - std::exp (-dt / 0.28f);
        bool ch = false;
        any = false;
        for (int p = 0; p < kParts; ++p) { c0[p] = kCols; c1[p] = -1; tops[p] = 0; }
        for (int i = 0; i < kCols; ++i)
        {
            const float o = col[i];
            float v = o + (now[i] - o) * (now[i] > o ? up : down);
            if (v < 0.003f) v = 0;
            // against what is on the screen: a slow fall adds up to a pixel (1 / 165) before it is drawn
            if (std::fabs (v - drawn[i]) > 0.006f || (v == 0) != (drawn[i] == 0))
            { const int p = i * kParts / kCols; ch = true; if (i < c0[p]) c0[p] = i; c1[p] = i; tops[p] = std::fmax (tops[p], std::fmax (v, drawn[i])); }
            col[i] = v;
            any |= v > 0;
        }
        if (ch) std::memcpy (drawn, col, sizeof drawn);
        return ch;
    }

private:
    float drawn[kCols] {};
    uint32_t seen = 0, start = 0;
    bool fresh = true;
    float re[kH], im[kH], cs[kH], sn[kH], win[kN], pw[kH + 1];
    short rev[kH];
    float lo[kCols], hi[kCols], tilt[kCols];
    bool ready = false;

    void init()
    {
        ready = true;
        for (int i = 0; i < kN; ++i) win[i] = 0.5f - 0.5f * std::cos (6.2831853f * (float) i / (float) kN);
        for (int i = 0; i < kH; ++i) { cs[i] = std::cos (6.2831853f * (float) i / (float) kN); sn[i] = -std::sin (6.2831853f * (float) i / (float) kN); }
        for (int i = 0, j = 0; i < kH; ++i) { rev[i] = (short) j; int k = kH >> 1; while (k > 0 && (j & k)) { j ^= k; k >>= 1; } j |= k; }
        for (int c = 0; c < kCols; ++c)                                    // the bins of each column (as numbers with fractions)
        {
            const float f0 = 20.0f * std::pow (1000.0f, ((float) c - 0.5f) / (kCols - 1)), f1 = 20.0f * std::pow (1000.0f, ((float) c + 0.5f) / (kCols - 1));
            lo[c] = f0 * kN / 44100.0f; hi[c] = std::fmin (f1 * kN / 44100.0f, (float) kH - 1.0f);
            tilt[c] = 3.0f * std::log2 (20.0f * std::pow (1000.0f, (float) c / (kCols - 1)) / 1000.0f);   // +3 dB per octave: music looks level
        }
    }
    void analyse (const SpecTap& tap, uint32_t w, float* out)
    {
        if (! ready) init();
        const uint32_t b = w - (uint32_t) kN;
        for (int i = 0; i < kH; ++i)                                       // two real samples as one complex: half the length
        {
            const int r = rev[i];
            re[r] = tap.ring[(b + 2 * (uint32_t) i) & (SpecTap::kRing - 1)].load (std::memory_order_relaxed) * win[2 * i];
            im[r] = tap.ring[(b + 2 * (uint32_t) i + 1) & (SpecTap::kRing - 1)].load (std::memory_order_relaxed) * win[2 * i + 1];
        }
        for (int len = 2, st = kH / 2; len <= kH; len <<= 1, st >>= 1)
        {
            const int h = len / 2;
            for (int i = 0; i < kH; i += len)
                for (int j = 0; j < h; ++j)
                {
                    const float c = cs[2 * j * st], s = sn[2 * j * st], xr = re[i + j + h] * c - im[i + j + h] * s, xi = re[i + j + h] * s + im[i + j + h] * c;
                    re[i + j + h] = re[i + j] - xr; im[i + j + h] = im[i + j] - xi; re[i + j] += xr; im[i + j] += xi;
                }
        }
        for (int k = 0; k <= kH; ++k)                                      // the real spectrum out of the half-length one: power
        {
            const int a = k & (kH - 1), c = (kH - k) & (kH - 1);
            const float er = 0.5f * (re[a] + re[c]), ei = 0.5f * (im[a] - im[c]), dr = 0.5f * (im[a] + im[c]), di = -0.5f * (re[a] - re[c]);
            const float wc = k == kH ? -1.0f : cs[k], ws = k == kH ? 0.0f : sn[k];
            const float x = er + dr * wc - di * ws, y = ei + dr * ws + di * wc;
            pw[k] = x * x + y * y;
        }
        float raw[kCols];
        const float ref = 16.0f / ((float) kN * (float) kN);                // a full-scale sine = 1 (Hann: half the amplitude)
        for (int c = 0; c < kCols; ++c)
        {
            float p = 0;
            const int i0 = (int) std::ceil (lo[c]), i1 = (int) std::floor (hi[c]);
            if (i1 < i0) { const float m = 0.5f * (lo[c] + hi[c]); const int k = (int) m; const float f = m - (float) k; p = pw[k] + (pw[k + 1] - pw[k]) * f; }   // low notes: between two bins
            else for (int k = i0; k <= i1; ++k) p = std::fmax (p, pw[k]);
            const float db = 10.0f * std::log10 (p * ref + 1.0e-12f) + tilt[c];
            raw[c] = std::fmin (1.0f, std::fmax (0.0f, (db + 72.0f) / 72.0f /* FXSPEC_DB */));
        }
        for (int c = 0; c < kCols; ++c) out[c] = std::fmax (0.94f * raw[c], 0.25f * raw[c > 0 ? c - 1 : 0] + 0.5f * raw[c] + 0.25f * raw[c < kCols - 1 ? c + 1 : c]);   // smooth, a lone tone keeps its height
    }
};
}
