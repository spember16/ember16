// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Time stretch with independent pitch (stock "M.TMP"): WSOLA over a stereo region, pitch by resampling inside each grain.
//   timeRate  = source samples consumed per output sample (tempo ratio)
//   pitch     = playback-rate factor inside a grain (2^(cents/1200))
// Grains are 2H long with a Hann window at 50 % overlap; each grain's start is searched within +-S of its nominal
// position for the best match with the natural continuation of the previous grain (decimated search on a lattice,
// spread over the hop: [unitfix2] the per-block cost is flat - tools/stretch_burst_test). The first grain is not faded
// in, so the sample's attack is kept.
#pragma once
#include <algorithm>
#include <climits>
#include <cmath>
#include <iterator>
#include <memory>
#include <vector>
#include "Pcm.h"                        // [pcm] the high band read as sample - low band (native sample formats)
#ifndef STRETCH_SEQ_SUMS
#define STRETCH_SEQ_SUMS 0
#endif
#if (defined (__ARM_NEON) || defined (__ARM_NEON__)) && ! STRETCH_SEQ_SUMS && ! defined (STRETCH_NO_NEON)
#include <arm_neon.h>
#define STRETCH_NEON 1                  // [unitfix2] the unit (armv7 -mfpu=neon) and Apple silicon run the same path
#else
#define STRETCH_NEON 0
#endif

class WsolaVoice
{
public:
    static constexpr int HMAX = 2048, NMAX = 2 * HMAX;
    int H = 1024, N = 2048, S = 384;            // hop / grain / search radius, chosen per band in start()

    // [pcm] one source channel: a float band b, or (diff) the sample x (native format fmt) minus the band b = the high
    // band, computed where it is read (the same float subtraction splitBands made: bit for bit; saves the stored high
    // band = 1/3 of an M.TMP sample's memory)
    struct Chan { const float* b = nullptr; const void* x = nullptr; uint8_t fmt = 0; bool diff = false; };
    struct Src
    {
        Chan l, r;
        static Src band (const float* l, const float* r) { Src s; s.l.b = l; s.r.b = r; return s; }
        static Src high (const float* lowL, const float* lowR, const pcm::View& x)
        {
            Src s; s.l = { lowL, x.raw (0), x.fmt, true }; s.r = { lowR, x.raw (1), x.fmt, true }; return s;
        }
        int mode() const { return l.diff ? 1 + l.fmt : 0; }         // 0 = band, 1 + fmt = sample - band
    };

    // h = hop (1024 = 23 ms: tight drum hits; 2048 = 46 ms: in-tune bass), s = search radius
    // [unitfix2] flat per-block cost (the unit: M.TMP pads cost ~6 ms in the one block where both bands searched and
    // synthesised a whole grain = 4 x the 1451 us budget). Same output, bit for bit (tools/stretch_exact_test):
    //  * no grain is pre-rendered: each output sample is the overlap-add of the previous grain's tail and the current
    //    grain's head, read straight from the source (the same two terms in the same order as the old accumulator);
    //  * the similarity search for the next grain only needs this grain's start and the next nominal position, both
    //    known when this hop begins, so it runs spread over this hop's output samples (ceil (C x done / H)
    //    candidates by sample `done` of the hop) and is complete when the next hop begins.
    void start (const float* l, const float* r, double begin, double end, double timeRate_, double pitch_, int h = 1024, int s = 384)
    {
        start (Src::band (l, r), begin, end, timeRate_, pitch_, h, s);
    }
    void start (const Src& src_, double begin, double end, double timeRate_, double pitch_, int h = 1024, int s = 384)   // [pcm]
    {
        H = h; N = 2 * h; S = s;
        left = LONG_MAX;
        L = src_.l; R = src_.r; mode = src_.mode(); srcBegin = begin; srcEnd = end; timeRate = timeRate_; pitch = pitch_;
        window = hann (N);                                      // [opt] shared table (was N cos() per start)
        ds = H >= 2048 ? 8 : 4; js = H >= 2048 ? 16 : 8;
        nCand = 2 * S / ds + 1;
        if (pitch != forPitch || H != forH || S != forS) { setupLattice(); forPitch = pitch; forH = H; forS = S; }   // [optdsp] same note, next hit: the same lattice
        nominal = begin; hop = 0; curOk = false; curStart = begin; finished = false;
        beginHop();
    }

    bool isFinished() const { return finished && inHop >= H; }
    // [optdsp] at most n more samples will be asked for (a piece between two hits, its fade): the next grain is not looked
    // for in a hop that outlasts them - it would never be heard
    void only (long n) { left = n; }

    // Adds n stereo samples (scaled by gL/gR) into outL/outR. [pcm] the source read is chosen once per call
    void render (float* outL, float* outR, int n, float gL, float gR)
    {
        switch (mode)
        {
            case 1 + pcm::S16:  renderT<1 + pcm::S16> (outL, outR, n, gL, gR); break;
            case 1 + pcm::S24:  renderT<1 + pcm::S24> (outL, outR, n, gL, gR); break;
            case 1 + pcm::S24W: renderT<1 + pcm::S24W> (outL, outR, n, gL, gR); break;
            case 1 + pcm::F32:  renderT<1 + pcm::F32> (outL, outR, n, gL, gR); break;
            default:            renderT<0> (outL, outR, n, gL, gR); break;
        }
    }

private:
    // [pcm] sample k of a channel: the band, or sample - band (the multiply of a native read stays inside pcm::at)
    template <int M> static inline float rd (const Chan& c, int k)
    {
        if constexpr (M == 0) return c.b[k];
        else return pcm::at<M - 1> (c.x, k) - c.b[k];
    }
    template <int M> void renderT (float* outL, float* outR, int n, float gL, float gR)
    {
        int done = 0;
        while (done < n)
        {
            if (inHop >= H)
            {
                if (finished) return;
                ++hop; beginHopT<M>();
            }
            const int take = std::min (n - done, H - inHop);
            if (H - inHop < left) searchUpToT<M> (inHop + take);
            left -= take;
#if STRETCH_NEON
            if (pitch > 0.0 && pitch <= kMaxPitch && (! prevOk || prevStart >= srcBegin) && (! curOk || curStart >= srcBegin))
            {
                for (int i = 0; i < take; i += kChunk) chunk<M> (outL + done + i, outR + done + i, inHop + i, std::min (kChunk, take - i), gL, gR);
                inHop += take; done += take;
                continue;
            }
#endif
            // [unitfix2] the usual chunk: both grains' reads lie inside the region -> no per-read range checks (same
            // positions, same arithmetic as src())
            const double pf = prevStart + (H + inHop) * pitch, pl = prevStart + (H + inHop + take - 1) * pitch;
            const double cf = curStart + inHop * pitch, cl = curStart + (inHop + take - 1) * pitch;
            if (prevOk && curOk && hop > 0 && inside (pf) && inside (pl) && inside (cf) && inside (cl))
            {
                for (int i = 0; i < take; ++i)
                {
                    const int j = inHop + i;
                    const double p = prevStart + (H + j) * pitch, c = curStart + j * pitch;
                    const float w = window[H + j], v = window[j];
                    const int kp = (int) p, kc = (int) c;
                    const float fp = (float) (p - kp), fc = (float) (c - kc);
                    float aL = 0.0f, aR = 0.0f;
                    const float lp0 = rd<M> (L, kp), lp1 = rd<M> (L, kp + 1), rp0 = rd<M> (R, kp), rp1 = rd<M> (R, kp + 1);   // [pcm]
                    const float lc0 = rd<M> (L, kc), lc1 = rd<M> (L, kc + 1), rc0 = rd<M> (R, kc), rc1 = rd<M> (R, kc + 1);
                    aL += (lp0 + (lp1 - lp0) * fp) * w; aR += (rp0 + (rp1 - rp0) * fp) * w;
                    aL += (lc0 + (lc1 - lc0) * fc) * v; aR += (rc0 + (rc1 - rc0) * fc) * v;
                    outL[done + i] += aL * gL;
                    outR[done + i] += aR * gR;
                }
                inHop += take; done += take;
                continue;
            }
            for (int i = 0; i < take; ++i)
            {
                const int j = inHop + i;
                float aL = 0.0f, aR = 0.0f;
                if (prevOk)                                     // the previous grain's second half
                {
                    const double p = prevStart + (H + j) * pitch;
                    const float w = window[H + j];
                    aL += src<M> (L, p) * w; aR += src<M> (R, p) * w;
                }
                if (curOk)                                      // this grain's first half
                {
                    const double p = curStart + j * pitch;
                    const float w = hop == 0 ? 1.0f : window[j];   // keep the attack of the very first grain
                    aL += src<M> (L, p) * w; aR += src<M> (R, p) * w;
                }
                outL[done + i] += aL * gL;
                outR[done + i] += aR * gR;
            }
            inHop += take; done += take;
        }
    }

#if STRETCH_NEON
    // [optdsp] ---- the same reads and sums in blocks (bit for bit: tools/dsphash_test.sh) ----
    static constexpr int kChunk = 64; static constexpr double kMaxPitch = 4.0;
    // 8 samples of the native format as floats: pcm::at<F> of each
    template <int F> static inline float32x4x2_t eight (const void* p, int i)
    {
        float32x4x2_t o;
        if constexpr (F == pcm::S16)
        {
            const int16x8_t v = vld1q_s16 (static_cast<const int16_t*> (p) + i);
            o.val[0] = vmulq_n_f32 (vcvtq_f32_s32 (vmovl_s16 (vget_low_s16 (v))), 1.0f / 32768.0f); o.val[1] = vmulq_n_f32 (vcvtq_f32_s32 (vmovl_s16 (vget_high_s16 (v))), 1.0f / 32768.0f);
        }
        else if constexpr (F == pcm::S24)
        {
            const uint8x8x3_t v = vld3_u8 (static_cast<const uint8_t*> (p) + 3 * i);
            const int16x8_t hi = vreinterpretq_s16_u16 (vorrq_u16 (vshll_n_u8 (v.val[2], 8), vmovl_u8 (v.val[1]))); const uint16x8_t lo = vmovl_u8 (v.val[0]);
            // (the top 16 bits, signed) * 256 + the low byte
            o.val[0] = vmulq_n_f32 (vcvtq_f32_s32 (vorrq_s32 (vshll_n_s16 (vget_low_s16 (hi), 8), vreinterpretq_s32_u32 (vmovl_u16 (vget_low_u16 (lo))))), 1.0f / 8388608.0f);
            o.val[1] = vmulq_n_f32 (vcvtq_f32_s32 (vorrq_s32 (vshll_n_s16 (vget_high_s16 (hi), 8), vreinterpretq_s32_u32 (vmovl_u16 (vget_high_u16 (lo))))), 1.0f / 8388608.0f);
        }
        else if constexpr (F == pcm::S24W)
        {
            const int32_t* q = static_cast<const int32_t*> (p) + i;
            o.val[0] = vmulq_n_f32 (vcvtq_f32_s32 (vld1q_s32 (q)), 1.0f / 8388608.0f); o.val[1] = vmulq_n_f32 (vcvtq_f32_s32 (vld1q_s32 (q + 4)), 1.0f / 8388608.0f);
        }
        else { const float* q = static_cast<const float*> (p) + i; o.val[0] = vld1q_f32 (q); o.val[1] = vld1q_f32 (q + 4); }
        return o;
    }
    // rd<M> of frames [k, k + n): the band itself, or computed into tmp (whole eights while the region has them)
    template <int M> const float* span (const Chan& c, int k, int n, float* tmp) const
    {
        if constexpr (M == 0) return c.b + k;
        else
        {
            const int end = (int) srcEnd;
            int i = 0;
            for (; i < n && k + i + 8 <= end; i += 8)
            {
                __builtin_prefetch (static_cast<const uint8_t*> (c.x) + pcm_bytes (M - 1) * (k + i) + 128); __builtin_prefetch (c.b + k + i + 40);
                const float32x4x2_t x = eight<M - 1> (c.x, k + i);
                vst1q_f32 (tmp + i, vsubq_f32 (x.val[0], vld1q_f32 (c.b + k + i))); vst1q_f32 (tmp + i + 4, vsubq_f32 (x.val[1], vld1q_f32 (c.b + k + i + 4)));
            }
            for (; i < n; ++i) tmp[i] = rd<M> (c, k + i);
            return tmp;
        }
    }
    // start + j for j in [j0, j1] has one fraction (no rounding on the way): then f and the first index
    static bool even (double start, int j0, int j1, float& f, int& k)
    {
        const double a = start + j0, b = start + j1, fr = start - (double) (int) start;
        k = (int) a; f = (float) (a - k);
        return a - k == fr && b - (int) b == fr;
    }
    // one grain of the overlap-add: frames j .. j + n of it (all inside the region) times w (nullptr = 1), summed into acc
    template <int M> void grain (double start, int j, int n, const float* w, float* accL, float* accR) const       // pitch 1
    {
        float f; int k; even (start, j, j + n - 1, f, k);
        const float32x4_t vf = vdupq_n_f32 (f);
        for (int c = 0; c < 2; ++c)
        {
            float tmp[kChunk + 16]; const float* x = span<M> (c ? R : L, k, n + 1, tmp); float* o = c ? accR : accL;
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const float32x4_t a = vld1q_f32 (x + i), y = simd::mla (a, vsubq_f32 (vld1q_f32 (x + i + 1), a), vf);
                vst1q_f32 (o + i, w ? simd::mla (vld1q_f32 (o + i), y, vld1q_f32 (w + i)) : vaddq_f32 (vld1q_f32 (o + i), y));
            }
            for (; i < n; ++i) { const float y = x[i] + (x[i + 1] - x[i]) * f; o[i] += w ? y * w[i] : y; }
        }
    }
    // frame and fraction of start + (j + i * step) * pitch, i < n (up to 3 more are written). Four at a time: each value is
    // a chain of double operations the A9 waits for, side by side they overlap
    void places (double start, int j, int step, int n, int* kk, float* ff) const
    {
        const double pt = pitch, four = 4 * step;
        double j0 = j, j1 = j + step, j2 = j + 2 * step, j3 = j + 3 * step;
        for (int i = 0; i < n; i += 4)
        {
            double p0 = j0 * pt, p1 = j1 * pt, p2 = j2 * pt, p3 = j3 * pt;
            p0 = start + p0; p1 = start + p1; p2 = start + p2; p3 = start + p3;
            const int k0 = (int) p0, k1 = (int) p1, k2 = (int) p2, k3 = (int) p3;
            const double d0 = k0, d1 = k1, d2 = k2, d3 = k3;
            p0 -= d0; p1 -= d1; p2 -= d2; p3 -= d3;
            kk[i] = k0; kk[i + 1] = k1; kk[i + 2] = k2; kk[i + 3] = k3;
            ff[i] = (float) p0; ff[i + 1] = (float) p1; ff[i + 2] = (float) p2; ff[i + 3] = (float) p3;
            j0 += four; j1 += four; j2 += four; j3 += four;
        }
    }
    static constexpr int kWide = (int) (kChunk * kMaxPitch) + 16;
    // the frames a stretch of places reads, l r l r ...; returns the pointer frame 0 of the source would have
    template <int M> const float* spread (int k0, int cnt, float* x) const
    {
        float tl[kWide], tr[kWide];
        const float* l = span<M> (L, k0, cnt, tl); const float* r = span<M> (R, k0, cnt, tr);
        int i = 0;
        for (; i + 8 <= cnt; i += 8)
        {
            const float32x4x2_t z { { vld1q_f32 (l + i), vld1q_f32 (r + i) } }, y { { vld1q_f32 (l + i + 4), vld1q_f32 (r + i + 4) } };
            vst2q_f32 (x + 2 * i, z); vst2q_f32 (x + 2 * i + 8, y);
        }
        for (; i < cnt; ++i) { x[2 * i] = l[i]; x[2 * i + 1] = r[i]; }
        return x - 2 * k0;
    }
    // the usual chunk: both grains inside the region over all of it, n = a multiple of 4
    template <int M> void bothAt (double p, double c, int j, int n, float* outL, float* outR, float gL, float gR) const
    {
        int kp[kChunk], kc[kChunk]; float fp[kChunk], fc[kChunk], xp[2 * kWide], xc[2 * kWide];
        places (p, H + j, 1, n, kp, fp); places (c, j, 1, n, kc, fc);
        const float* bp = spread<M> (kp[0], kp[n - 1] - kp[0] + 2, xp); const float* bc = spread<M> (kc[0], kc[n - 1] - kc[0] + 2, xc);
        const float* w = window + H + j; const float* v = window + j;
        const float32x2_t g = simd::pair (gL, gR), zero = vdup_n_f32 (0.0f);
        for (int i = 0; i < n; i += 4)
        {
            const float32x4_t F = vld1q_f32 (fp + i), G = vld1q_f32 (fc + i), W = vld1q_f32 (w + i), V = vld1q_f32 (v + i);
            const float32x2_t F0 = vget_low_f32 (F), F1 = vget_high_f32 (F), G0 = vget_low_f32 (G), G1 = vget_high_f32 (G), W0 = vget_low_f32 (W), W1 = vget_high_f32 (W), V0 = vget_low_f32 (V), V1 = vget_high_f32 (V);
            const float32x4_t a0 = vld1q_f32 (bp + 2 * kp[i]), a1 = vld1q_f32 (bp + 2 * kp[i + 1]), a2 = vld1q_f32 (bp + 2 * kp[i + 2]), a3 = vld1q_f32 (bp + 2 * kp[i + 3]);
            const float32x4_t b0 = vld1q_f32 (bc + 2 * kc[i]), b1 = vld1q_f32 (bc + 2 * kc[i + 1]), b2 = vld1q_f32 (bc + 2 * kc[i + 2]), b3 = vld1q_f32 (bc + 2 * kc[i + 3]);
            float32x2_t x0 = vget_low_f32 (a0), x1 = vget_low_f32 (a1), x2 = vget_low_f32 (a2), x3 = vget_low_f32 (a3), y0 = vget_low_f32 (b0), y1 = vget_low_f32 (b1), y2 = vget_low_f32 (b2), y3 = vget_low_f32 (b3);
            const float32x2_t c0 = vsub_f32 (vget_high_f32 (a0), x0), c1 = vsub_f32 (vget_high_f32 (a1), x1), c2 = vsub_f32 (vget_high_f32 (a2), x2), c3 = vsub_f32 (vget_high_f32 (a3), x3);
            const float32x2_t d0 = vsub_f32 (vget_high_f32 (b0), y0), d1 = vsub_f32 (vget_high_f32 (b1), y1), d2 = vsub_f32 (vget_high_f32 (b2), y2), d3 = vsub_f32 (vget_high_f32 (b3), y3);
            x0 = simd::mlaL<0> (x0, c0, F0); x1 = simd::mlaL<1> (x1, c1, F0); x2 = simd::mlaL<0> (x2, c2, F1); x3 = simd::mlaL<1> (x3, c3, F1);
            y0 = simd::mlaL<0> (y0, d0, G0); y1 = simd::mlaL<1> (y1, d1, G0); y2 = simd::mlaL<0> (y2, d2, G1); y3 = simd::mlaL<1> (y3, d3, G1);
            x0 = simd::mlaL<0> (zero, x0, W0); x1 = simd::mlaL<1> (zero, x1, W0); x2 = simd::mlaL<0> (zero, x2, W1); x3 = simd::mlaL<1> (zero, x3, W1);
            x0 = simd::mlaL<0> (x0, y0, V0); x1 = simd::mlaL<1> (x1, y1, V0); x2 = simd::mlaL<0> (x2, y2, V1); x3 = simd::mlaL<1> (x3, y3, V1);
            const float32x2x2_t s = vtrn_f32 (x0, x1), t = vtrn_f32 (x2, x3);                  // l l, r r
            vst1_f32 (outL + i, simd::mlaL<0> (vld1_f32 (outL + i), s.val[0], g)); vst1_f32 (outL + i + 2, simd::mlaL<0> (vld1_f32 (outL + i + 2), t.val[0], g));
            vst1_f32 (outR + i, simd::mlaL<1> (vld1_f32 (outR + i), s.val[1], g)); vst1_f32 (outR + i + 2, simd::mlaL<1> (vld1_f32 (outR + i + 2), t.val[1], g));
        }
    }
    // the same at pitch 1 (one fraction per grain)
    template <int M> void bothOne (double p, double c, int j, int n, float* outL, float* outR, float gL, float gR) const
    {
        float fp, fc; int kp, kc; even (p, H + j, H + j + n - 1, fp, kp); even (c, j, j + n - 1, fc, kc);
        const float32x4_t F = vdupq_n_f32 (fp), G = vdupq_n_f32 (fc), zero = vdupq_n_f32 (0.0f); const float* w = window + H + j; const float* v = window + j;
        float tp[2][kChunk + 16], tc[2][kChunk + 16];
        for (int ch = 0; ch < 2; ++ch)
        {
            const Chan& C = ch ? R : L; float* o = ch ? outR : outL; const float32x4_t g = vdupq_n_f32 (ch ? gR : gL);
            const float* a = span<M> (C, kp, n + 1, tp[ch]); const float* b = span<M> (C, kc, n + 1, tc[ch]);
            for (int i = 0; i < n; i += 4)
            {
                const float32x4_t x = vld1q_f32 (a + i), y = vld1q_f32 (b + i), dx = vsubq_f32 (vld1q_f32 (a + i + 1), x), dy = vsubq_f32 (vld1q_f32 (b + i + 1), y);
                const float32x4_t s = simd::mla (simd::mla (zero, simd::mla (x, dx, F), vld1q_f32 (w + i)), simd::mla (y, dy, G), vld1q_f32 (v + i));
                vst1q_f32 (o + i, simd::mla (vld1q_f32 (o + i), s, g));
            }
        }
    }
    // the continuation points a[na ..], n of them
    template <int M> void ahead (int n)
    {
        int kk[20]; float ff[20];
        n = std::min (n, 16);
        places (natural, na * js, js, n, kk, ff);
        float e = e1;
        for (int i = 0; i < n; ++i)
        {
            const int k = kk[i]; const float f = ff[i];
            const float l0 = rd<M> (L, k), l1 = rd<M> (L, k + 1), r0 = rd<M> (R, k), r1 = rd<M> (R, k + 1), x = (l0 + (l1 - l0) * f) + (r0 + (r1 - r0) * f);
            a[na + i] = x; e += x * x;
        }
        e1 = e; na += n; units += kPtU * n;
    }
    template <int M> void grainAt (double start, int j, int n, const float* w, float* acc) const                    // any pitch; acc = l, r, l, r ...
    {
        int kk[kChunk + 4]; float ff[kChunk + 4];
        places (start, j, 1, n, kk, ff);
        float x[2 * kWide]; const float* b = spread<M> (kk[0], kk[n - 1] - kk[0] + 2, x);
        int i = 0;
        auto two = [&] (int q) { return vld1q_f32 (b + 2 * kk[q]); };                       // l, r of a frame and of the next
        auto mid = [] (float32x4_t v, float32x2_t f, auto lane) { const float32x2_t a = vget_low_f32 (v); return simd::mlaL<decltype (lane)::value> (a, vsub_f32 (vget_high_f32 (v), a), f); };
        const std::integral_constant<int, 0> L0; const std::integral_constant<int, 1> L1;
        for (i = 0; i + 4 <= n; i += 4)
        {
            const float32x4_t v0 = two (i), v1 = two (i + 1), v2 = two (i + 2), v3 = two (i + 3); const float32x4_t f = vld1q_f32 (ff + i);
            const float32x4_t p = vcombine_f32 (mid (v0, vget_low_f32 (f), L0), mid (v1, vget_low_f32 (f), L1)), q = vcombine_f32 (mid (v2, vget_high_f32 (f), L0), mid (v3, vget_high_f32 (f), L1));
            float* o = acc + 2 * i;
            if (w)
            {
                const float32x4_t g = vld1q_f32 (w + i); const float32x4x2_t gg = vzipq_f32 (g, g);
                vst1q_f32 (o, simd::mla (vld1q_f32 (o), p, gg.val[0])); vst1q_f32 (o + 4, simd::mla (vld1q_f32 (o + 4), q, gg.val[1]));
            }
            else { vst1q_f32 (o, vaddq_f32 (vld1q_f32 (o), p)); vst1q_f32 (o + 4, vaddq_f32 (vld1q_f32 (o + 4), q)); }
        }
        for (; i < n; ++i)
        {
            const float* v = b + 2 * kk[i]; const float yl = v[0] + (v[2] - v[0]) * ff[i], yr = v[1] + (v[3] - v[1]) * ff[i];
            acc[2 * i] += w ? yl * w[i] : yl; acc[2 * i + 1] += w ? yr * w[i] : yr;
        }
    }
    // frames of [j, j + n) of a grain that lie inside the region (it is only ever left at its end)
    int within (double start, int j, int n) const
    {
        while (n > 0 && ! inside (start + (j + n - 1) * pitch)) --n;
        return n;
    }
    template <int M> void chunk (float* outL, float* outR, int j, int n, float gL, float gR) const
    {
        const int np = prevOk ? within (prevStart, H + j, n) : 0, nc = curOk ? within (curStart, j, n) : 0;
        const float* wp = window + H + j; const float* wc = hop == 0 ? nullptr : window + j;      // keep the attack of the very first grain
        float f; int k, i = 0;
        const bool one = pitch == 1.0 && (np == 0 || even (prevStart, H + j, H + j + np - 1, f, k)) && (nc == 0 || even (curStart, j, j + nc - 1, f, k));
        if (np == n && nc == n && hop > 0 && (n & 3) == 0)
        {
            if (one) bothOne<M> (prevStart, curStart, j, n, outL, outR, gL, gR); else bothAt<M> (prevStart, curStart, j, n, outL, outR, gL, gR);
            return;
        }
        float acc[2 * kChunk + 8] = {};
        const float32x4_t vl = vdupq_n_f32 (gL), vr = vdupq_n_f32 (gR);
        if (one)
        {
            float* a = acc; float* b = acc + kChunk + 4;
            if (np > 0) grain<M> (prevStart, H + j, np, wp, a, b);
            if (nc > 0) grain<M> (curStart, j, nc, wc, a, b);
            for (; i + 4 <= n; i += 4) { vst1q_f32 (outL + i, simd::mla (vld1q_f32 (outL + i), vld1q_f32 (a + i), vl)); vst1q_f32 (outR + i, simd::mla (vld1q_f32 (outR + i), vld1q_f32 (b + i), vr)); }
            for (; i < n; ++i) { outL[i] += a[i] * gL; outR[i] += b[i] * gR; }
            return;
        }
        if (np > 0) grainAt<M> (prevStart, H + j, np, wp, acc);
        if (nc > 0) grainAt<M> (curStart, j, nc, wc, acc);
        for (; i + 4 <= n; i += 4)
        {
            const float32x4x2_t z = vld2q_f32 (acc + 2 * i);
            vst1q_f32 (outL + i, simd::mla (vld1q_f32 (outL + i), z.val[0], vl)); vst1q_f32 (outR + i, simd::mla (vld1q_f32 (outR + i), z.val[1], vr));
        }
        for (; i < n; ++i) { outL[i] += acc[2 * i] * gL; outR[i] += acc[2 * i + 1] * gR; }
    }

    // lattice points [from, to) (from = a multiple of 16) into the rows
    template <int M> void lattice (int from, int to)
    {
        while (from < to)
        {
            const int n = std::min (to - from, 64);
            alignas (16) float t[64 + 16] = {};
            const int a = std::max (from, latLo), b = std::min (from + n, latHi);               // outside the region: 0
            if (a < b) points<M> (a, b, t + (a - from));
            if (latStep == 1) for (int i = 0; i < n; i += 4) vst1q_f32 (lat + from + i, vld1q_f32 (t + i));
            else if (latStep == 2)
                for (int i = 0; i < n; i += 8) { const float32x4x2_t z = vld2q_f32 (t + i); float* o = lat + (from + i) / 2; vst1q_f32 (o, z.val[0]); vst1q_f32 (o + LAT / 2, z.val[1]); }
            else
                for (int i = 0; i < n; i += 16)
                {
                    const float32x4x4_t z = vld4q_f32 (t + i); float* o = lat + (from + i) / 4;
                    vst1q_f32 (o, z.val[0]); vst1q_f32 (o + LAT / 4, z.val[1]); vst1q_f32 (o + LAT / 2, z.val[2]); vst1q_f32 (o + 3 * (LAT / 4), z.val[3]);
                }
            from += n;
        }
    }
    double latAt (int i) const { return nominal + (double) (i * latQ - S); }
    template <int M> void points (int a, int b, float* o) const                                 // all inside the region
    {
        const double p0 = latAt (a), p1 = latAt (b - 1), fr = nominal - (double) (int) nominal;
        const int k = (int) p0, n = b - a, q = latQ;
        int i = 0;
        if (p0 - k == fr && p1 - (int) p1 == fr && k >= 0)                                      // one fraction for all of them
        {
            const float32x4_t f = vdupq_n_f32 ((float) fr);
            const int whole = std::min (n, ((int) srcEnd - k - 1) / q) & ~3, frames = whole * q;    // points whose vectors stay below the region's end
            float tl[4 * 64 + 16], tr[4 * 64 + 16];
            if (whole > 0 && (M == 0 || q <= 4))
            {
                const float* l = span<M> (L, k, frames + (q == 1), tl); const float* r = span<M> (R, k, frames + (q == 1), tr);
                auto mid = [&] (float32x4_t x, float32x4_t y) { return simd::mla (x, vsubq_f32 (y, x), f); };
                if (q == 1)
                    for (; i < whole; i += 4) vst1q_f32 (o + i, vaddq_f32 (mid (vld1q_f32 (l + i), vld1q_f32 (l + i + 1)), mid (vld1q_f32 (r + i), vld1q_f32 (r + i + 1))));
                else if (q == 2)
                    for (; i < whole; i += 4) { const float32x4x2_t x = vld2q_f32 (l + 2 * i), y = vld2q_f32 (r + 2 * i); vst1q_f32 (o + i, vaddq_f32 (mid (x.val[0], x.val[1]), mid (y.val[0], y.val[1]))); }
                else if (q == 4)
                    for (; i < whole; i += 4) { const float32x4x4_t x = vld4q_f32 (l + 4 * i), y = vld4q_f32 (r + 4 * i); vst1q_f32 (o + i, vaddq_f32 (mid (x.val[0], x.val[1]), mid (y.val[0], y.val[1]))); }
                else if (q == 8)
                    for (; i < whole; i += 4)
                    {   // two frames of every eight
                        auto four = [] (const float* z) { return vtrnq_f32 (vcombine_f32 (vld1_f32 (z), vld1_f32 (z + 16)), vcombine_f32 (vld1_f32 (z + 8), vld1_f32 (z + 24))); };
                        const float32x4x2_t x = four (l + 8 * i), y = four (r + 8 * i);
                        vst1q_f32 (o + i, vaddq_f32 (mid (x.val[0], x.val[1]), mid (y.val[0], y.val[1])));
                    }
            }
        }
        for (; i < n; ++i) { const double p = latAt (a + i); o[i] = lerp<M> (L, p) + lerp<M> (R, p); }
    }
    // Four candidates side by side: each as the one-candidate loop (its four partial sums = one lane of vs / vq).
    // The four around `natural` come first: the grain's own continuation usually wins, so its score is known early. The
    // others are dropped after an eighth / quarter / half of the points when even a perfect rest could not reach it
    // (Cauchy-Schwarz: score^2 <= (s^2 / e + rest energy of a) / energy of a, with room for the rounding), so the
    // chosen start is the same as with every candidate worked out.
    void beginCandidates()
    {
        float t = 0.0f; int k = na;
        for (int stage = 4; stage > 0; stage /= 2)
        {
            for (; k > stage * (na / 8 & ~3); --k) t += a[k - 1] * a[k - 1];
            tail[stage] = t;
        }
        firstFour = std::clamp ((int) ((natural - nominal + S) / ds + 0.5), 0, nCand - 1) / 4;
        bestCi = nCand;
    }
    void four()
    {
        const int K = na, nb = (nCand + 3) >> 2, at = firstFour + (ci >> 2), c0 = 4 * (at < nb ? at : at - nb), Q = K / 8 & ~3;
        const float* m = lat + c0;
        float32x4_t s0 = vdupq_n_f32 (0.0f), s1 = s0, s2 = s0, s3 = s0, q0 = s0, q1 = s0, q2 = s0, q3 = s0;
        const int* ra = rowA; const int* rb = rowB; const float* fk = latFr; const float* ak = a;
        const bool frac = latFrac, seek = bestScore > 0.05f;    // seek: something to beat
        const float need = (bestScore * bestScore - 1.0e-4f) * e1;
        const int n = std::min (4, nCand - c0);
        ci += 4; units += n * candUnits;
        if (ci >= 4 * nb) searching = false;
        int k = 0;
        for (int stage = seek ? 1 : 8; stage <= 8; stage *= 2)  // an eighth, a quarter, half, all of the points
        {
            const int to = stage == 8 ? K : stage * Q;
            if (frac)
                for (; k + 4 <= to; k += 4)
                {
                    const float32x4_t fr = vld1q_f32 (fk + k), av = vld1q_f32 (ak + k); const float32x2_t fl = vget_low_f32 (fr), fh = vget_high_f32 (fr), al = vget_low_f32 (av), ah = vget_high_f32 (av);
                    float32x4_t b = vld1q_f32 (m + ra[k]);     b = simd::mlaL<0> (b, vsubq_f32 (vld1q_f32 (m + rb[k]), b), fl);     s0 = vmlaq_lane_f32 (s0, b, al, 0); q0 = vmlaq_f32 (q0, b, b);
                    float32x4_t c = vld1q_f32 (m + ra[k + 1]); c = simd::mlaL<1> (c, vsubq_f32 (vld1q_f32 (m + rb[k + 1]), c), fl); s1 = vmlaq_lane_f32 (s1, c, al, 1); q1 = vmlaq_f32 (q1, c, c);
                    float32x4_t d = vld1q_f32 (m + ra[k + 2]); d = simd::mlaL<0> (d, vsubq_f32 (vld1q_f32 (m + rb[k + 2]), d), fh); s2 = vmlaq_lane_f32 (s2, d, ah, 0); q2 = vmlaq_f32 (q2, d, d);
                    float32x4_t e = vld1q_f32 (m + ra[k + 3]); e = simd::mlaL<1> (e, vsubq_f32 (vld1q_f32 (m + rb[k + 3]), e), fh); s3 = vmlaq_lane_f32 (s3, e, ah, 1); q3 = vmlaq_f32 (q3, e, e);
                }
            else
                for (; k + 4 <= to; k += 4)
                {
                    const float32x4_t av = vld1q_f32 (ak + k); const float32x2_t al = vget_low_f32 (av), ah = vget_high_f32 (av);
                    const float32x4_t b = vld1q_f32 (m + ra[k]), c = vld1q_f32 (m + ra[k + 1]), d = vld1q_f32 (m + ra[k + 2]), e = vld1q_f32 (m + ra[k + 3]);
                    s0 = vmlaq_lane_f32 (s0, b, al, 0); q0 = vmlaq_f32 (q0, b, b); s1 = vmlaq_lane_f32 (s1, c, al, 1); q1 = vmlaq_f32 (q1, c, c);
                    s2 = vmlaq_lane_f32 (s2, d, ah, 0); q2 = vmlaq_f32 (q2, d, d); s3 = vmlaq_lane_f32 (s3, e, ah, 1); q3 = vmlaq_f32 (q3, e, e);
                }
            if (stage == 8) break;
            const float room = need - tail[stage];
            if (room <= 0.0f) continue;
            const float32x4_t s = vmaxq_f32 (vaddq_f32 (vaddq_f32 (s0, s1), vaddq_f32 (s2, s3)), vdupq_n_f32 (0.0f)), e = vaddq_f32 (vaddq_f32 (q0, q1), vaddq_f32 (q2, q3));
            const uint32x4_t d = vreinterpretq_u32_f32 (vsubq_f32 (vmulq_f32 (s, s), vmulq_n_f32 (e, room)));   // the sign bit in all four lanes: none can win
            const uint32x2_t h = vand_u32 (vget_low_u32 (d), vget_high_u32 (d));
            if (vget_lane_u32 (vpmin_u32 (h, h), 0) & 0x80000000u) return;
        }
        for (; k < K; ++k)
        {
            float32x4_t b = vld1q_f32 (m + ra[k]);
            if (frac) b = vmlaq_n_f32 (b, vsubq_f32 (vld1q_f32 (m + rb[k]), b), fk[k]);
            s0 = vmlaq_n_f32 (s0, b, ak[k]); q0 = vmlaq_f32 (q0, b, b);
        }
        float sc[4], en[4];
        vst1q_f32 (sc, vaddq_f32 (vaddq_f32 (s0, s1), vaddq_f32 (s2, s3)));
        vst1q_f32 (en, vaddq_f32 (vdupq_n_f32 (1.0e-9f), vaddq_f32 (vaddq_f32 (q0, q1), vaddq_f32 (q2, q3))));
        for (int c = 0; c < n; ++c)
        {
            const double cand = nominal + (-S + (c0 + c) * ds);
            if (cand < srcBegin) continue;
            // cannot win (score / sqrt (e1 * e2) < best, with room for the rounding): no square root / division
            const float e = e1 * en[c];
            if (bestScore > 0.0f && (sc[c] <= 0.0f || sc[c] * sc[c] < bestScore * bestScore * e * 0.9999f)) continue;
            const float score = sc[c] / std::sqrt (e);
            if (score > bestScore || (score == bestScore && c0 + c < bestCi)) { bestScore = score; best = cand; bestCi = c0 + c; }   // the first of equals, as in rising order
        }
    }
#endif

    bool inside (double pos) const { return ! (pos < srcBegin || pos >= srcEnd - 1); }
    template <int M> float lerp (const Chan& ch, double pos) const
    {
        const int k = (int) pos; const float f = (float) (pos - k);
        const float x0 = rd<M> (ch, k), x1 = rd<M> (ch, k + 1);
        return x0 + (x1 - x0) * f;
    }
    template <int M> float src (const Chan& ch, double pos) const
    {
        if (pos < srcBegin || pos >= srcEnd - 1) return 0.0f;
        const int k = (int) pos; const float f = (float) (pos - k);
        const float x0 = rd<M> (ch, k), x1 = rd<M> (ch, k + 1);
        return x0 + (x1 - x0) * f;
    }
    void beginHop()
    {
        switch (mode)
        {
            case 1 + pcm::S16:  beginHopT<1 + pcm::S16>(); break;
            case 1 + pcm::S24:  beginHopT<1 + pcm::S24>(); break;
            case 1 + pcm::S24W: beginHopT<1 + pcm::S24W>(); break;
            case 1 + pcm::F32:  beginHopT<1 + pcm::F32>(); break;
            default:            beginHopT<0>(); break;
        }
    }

    // [unitfix2] the search lattice for this note's pitch: step q (dividing ds), each candidate starts latStep points
    // after the previous one, its k-th point at latOff[k] (+ latFr[k] of the way to the next point)
    void setupLattice()
    {
        const int K = (H + js - 1) / js;
        nPts = K;
        useLat = false;
        candUnits = 2 * K;                                      // without the lattice: 2 src() per point
        unitsTotal = kPtU * nPts + (long) nCand * candUnits;
        for (int q : { pitch == 1.0 ? ds : (H >= 2048 ? 4 : 1), 2, 4 })
        {
            if (q > ds || ds % q != 0) continue;
            const double r = js * pitch / q;
            const int reach = (int) std::floor ((K - 1) * r) + 1;
            const int n = (nCand - 1) * (ds / q) + reach + 1;
            if (n > LAT || K > HMAX / 4) continue;
            candUnits = STRETCH_NEON ? K * 3 / 32 : K / 8;                                  // ~ K lattice reads + 2 sums ~ 8 src() pairs (Mac-tuned: flattest)
            latQ = q; latStep = ds / q; latReach = reach; nLat = n; latFrac = false; latStride = 0;
            unitsTotal = kPtU * nPts + kLatU * nLat + (long) nCand * candUnits;
            for (int k = 0; k < K; ++k)
            {
                const double x = k * r;
                latOff[k] = (int) x;                            // (x >= 0: the floor)
                latFr[k] = (float) (x - latOff[k]);
                latFrac = latFrac || latFr[k] != 0.0f;
            }
#if STRETCH_NEON
            for (int k = 0; k < K; ++k)                         // [optdsp] point i lives in row i % latStep: the four next candidates side by side
            {
                const int sh = latStep >> 1, row = LAT >> sh, o = latOff[k];    // latStep 1, 2, 4 (the A9 has no integer division)
                rowA[k] = (o & (latStep - 1)) * row + (o >> sh); rowB[k] = ((o + 1) & (latStep - 1)) * row + ((o + 1) >> sh);
            }
#endif
            if (! latFrac && K >= 2 && latOff[1] == 2) latStride = 2;
            for (int k = 0; k < K && latStride; ++k) if (latOff[k] != 2 * k) latStride = 0;
            if (latFrac) { candUnits = STRETCH_NEON ? K / 8 : K * 3 / 16; unitsTotal = kPtU * nPts + kLatU * nLat + (long) nCand * candUnits; }
            useLat = true;
            return;
        }
    }
    // hop k begins: grain k-1 becomes the tail, grain k starts at its searched position (grain 0: the nominal start),
    // and the search for grain k+1 is set up (it runs during this hop)
    template <int M> void beginHopT()
    {
        prevOk = curOk; prevStart = curStart;
        inHop = 0;
        if (nominal >= srcEnd) { curOk = false; finished = true; searching = false; return; }   // drain the tail
        if (hop > 0) { searchUpToT<M> (H); curStart = best; }
        else curStart = nominal;
        curOk = true;
        nominal += H * timeRate;
        searching = nominal < srcEnd;
        natural = curStart + H * pitch;                         // where this grain would have continued
        best = nominal; bestScore = -1.0e30f; ci = 0; na = 0; e1 = 1.0e-9f; latDone = 0; units = 0;
        // [unitfix2] whole read spans inside the region: no per-read range check (same values)
        spanIn = inside (natural) && inside (natural + (nPts - 1) * js * pitch);
        latIn = useLat && inside (nominal - S) && inside (nominal + (double) ((nLat - 1) * latQ - S));
#if STRETCH_NEON
        latLo = 0; latHi = nLat;
        if (useLat && ! latIn)                                  // [optdsp] the lattice points inside the region: [latLo, latHi)
        {
            latLo = std::clamp ((int) std::ceil ((srcBegin - nominal + S) / latQ) - 2, 0, nLat);
            while (latLo < nLat && latAt (latLo) < srcBegin) ++latLo;
            latHi = std::clamp ((int) std::floor ((srcEnd - 1 - nominal + S) / latQ) + 3, latLo, nLat);
            while (latHi > latLo && latAt (latHi - 1) >= srcEnd - 1) --latHi;
        }
#endif
    }

    // Best start near `nominal` whose first half resembles the continuation of this grain. [unitfix2] The work is a
    // queue - the continuation points (a), the lattice points each next candidate needs, the candidates - done in
    // order, as many work units by sample `pos` of this hop as ceil (total x pos / H): flat over the hop.
    template <int M> void searchUpToT (int pos)
    {
        if (! searching) return;
        const unsigned all = (unsigned) unitsTotal * (unsigned) pos + (unsigned) H - 1;       // (< 2^32: ~10 000 units x 2048)
        const long goal = (long) (H == 1024 ? all >> 10 : H == 2048 ? all >> 11 : all / (unsigned) H);
#if STRETCH_NEON
        if (useLat)
        {
            while (searching && units < goal)
            {
                if (na < nPts)
                {
                    if (spanIn) ahead<M> ((int) std::min<long> (nPts - na, (goal - units + kPtU - 1) / kPtU)); else step<M>();
                    continue;
                }
                if (latDone < nLat)
                {
                    const int to = std::min (nLat, latDone + 64);
                    if (pos < H && units + kLatU * (to - latDone) > goal) return;      // whole pieces: when their last point is due
                    if (latDone == 0) beginCandidates();
                    lattice<M> (latDone, to); units += kLatU * (to - latDone); latDone = to;
                    continue;
                }
                if (pos < H && units + 4 * candUnits > goal) return;
                four();
            }
            return;
        }
#endif
        while (searching && units < goal) step<M>();
    }
    template <int M> void step()
    {
        if (na < nPts)
        {
            // [opt] the continuation (a, e1) does not depend on the candidate: read it once (same values, same sums)
            const int j = na * js;
            const double p = natural + j * pitch;
            a[na] = spanIn ? lerp<M> (L, p) + lerp<M> (R, p) : src<M> (L, p) + src<M> (R, p);
            e1 += a[na] * a[na];
            ++na; units += kPtU;
            return;
        }
        const double target = nominal;
        if (useLat)
        {
            const int need = std::min (nLat, ci * latStep + latReach + 1);
            if (latDone < need)
            {
                const double p = target + (double) (latDone * latQ - S);
                lat[latDone] = latIn ? lerp<M> (L, p) + lerp<M> (R, p) : src<M> (L, p) + src<M> (R, p);
                ++latDone; units += kLatU;
                return;
            }
        }
        const int d = -S + ci * ds;
        const double cand = target + d;
        units += candUnits;
        if (++ci >= nCand) searching = false;
        if (cand < srcBegin) return;
        float score = 0.0f, e2 = 1.0e-9f;
        if (! useLat)                                           // (a pitch too high for the lattice) read every point
        {
            int k = 0;
            for (int j = 0; j < H; j += js, ++k)
            {
                const float b = src<M> (L, cand + j * pitch) + src<M> (R, cand + j * pitch);
                score += a[k] * b; e2 += b * b;
            }
        }
        else
        {
            // [unitfix2] every candidate reads the source on one lattice (step q) around the target: the mono sum
            // L + R is read once per lattice point (~600 for the low band at pitch 1) instead of once per candidate
            // and point (~45 000); pitch 1: the candidates' points are lattice points; other pitches: linear between
            // neighbours (q = 1 high band, 4 low band).
            const int ci0 = ci - 1;
            const float* m = lat + ci0 * latStep;
#if STRETCH_SEQ_SUMS     // tools/stretch_exact_test: the old summation order (pitch 1 = the old search, bit for bit)
            if (latFrac)
                for (int k = 0; k < na; ++k)
                {
                    const float* q = m + latOff[k];
                    const float b = q[0] + (q[1] - q[0]) * latFr[k];
                    score += a[k] * b; e2 += b * b;
                }
            else
                for (int k = 0; k < na; ++k)
                {
                    const float b = m[latOff[k]];
                    score += a[k] * b; e2 += b * b;
                }
#else
            // four partial sums: the sums are latency bound (a Cortex-A9 VMLA waits ~8 cycles for the previous)
            float s0 = 0, s1 = 0, s2 = 0, s3 = 0, q0 = 0, q1 = 0, q2 = 0, q3 = 0;
            int k = 0;
            if (latFrac)
            {
                auto at = [&] (int i) { const float* q = m + latOff[i]; return q[0] + (q[1] - q[0]) * latFr[i]; };
#if STRETCH_NEON
                {   // [optaudio] the same four partial sums as lanes
                    float32x4_t vs = vdupq_n_f32 (0.0f), vq = vdupq_n_f32 (0.0f);
                    for (; k + 4 <= na; k += 4)
                    {
                        const float32x2x2_t x = vtrn_f32 (vld1_f32 (m + latOff[k]), vld1_f32 (m + latOff[k + 1])), y = vtrn_f32 (vld1_f32 (m + latOff[k + 2]), vld1_f32 (m + latOff[k + 3]));
                        const float32x4_t p = vcombine_f32 (x.val[0], y.val[0]), q = vcombine_f32 (x.val[1], y.val[1]), av = vld1q_f32 (a + k);
                        const float32x4_t b = vaddq_f32 (p, vmulq_f32 (vsubq_f32 (q, p), vld1q_f32 (latFr + k)));
                        vs = vaddq_f32 (vs, vmulq_f32 (av, b)); vq = vaddq_f32 (vq, vmulq_f32 (b, b));
                    }
                    s0 = vgetq_lane_f32 (vs, 0); s1 = vgetq_lane_f32 (vs, 1); s2 = vgetq_lane_f32 (vs, 2); s3 = vgetq_lane_f32 (vs, 3);
                    q0 = vgetq_lane_f32 (vq, 0); q1 = vgetq_lane_f32 (vq, 1); q2 = vgetq_lane_f32 (vq, 2); q3 = vgetq_lane_f32 (vq, 3);
                }
#endif
                for (; k + 4 <= na; k += 4)
                {
                    const float b0 = at (k), b1 = at (k + 1), b2 = at (k + 2), b3 = at (k + 3);
                    s0 += a[k] * b0; s1 += a[k + 1] * b1; s2 += a[k + 2] * b2; s3 += a[k + 3] * b3;
                    q0 += b0 * b0; q1 += b1 * b1; q2 += b2 * b2; q3 += b3 * b3;
                }
                for (; k < na; ++k) { const float b = at (k); s0 += a[k] * b; q0 += b * b; }
            }
            else
            {
#if STRETCH_NEON
                if (latStride == 2)                             // pitch 1 (both bands): every other lattice point
                {
                    float32x4_t vs = vdupq_n_f32 (0.0f), vq = vdupq_n_f32 (0.0f);
                    for (; k + 4 <= na; k += 4)
                    {
                        const float32x4_t b = vld2q_f32 (m + 2 * k).val[0], av = vld1q_f32 (a + k);
                        vs = vmlaq_f32 (vs, av, b); vq = vmlaq_f32 (vq, b, b);
                    }
                    s0 = vgetq_lane_f32 (vs, 0); s1 = vgetq_lane_f32 (vs, 1); s2 = vgetq_lane_f32 (vs, 2); s3 = vgetq_lane_f32 (vs, 3);
                    q0 = vgetq_lane_f32 (vq, 0); q1 = vgetq_lane_f32 (vq, 1); q2 = vgetq_lane_f32 (vq, 2); q3 = vgetq_lane_f32 (vq, 3);
                }
#endif
                for (; k + 4 <= na; k += 4)
                {
                    const float b0 = m[latOff[k]], b1 = m[latOff[k + 1]], b2 = m[latOff[k + 2]], b3 = m[latOff[k + 3]];
                    s0 += a[k] * b0; s1 += a[k + 1] * b1; s2 += a[k + 2] * b2; s3 += a[k + 3] * b3;
                    q0 += b0 * b0; q1 += b1 * b1; q2 += b2 * b2; q3 += b3 * b3;
                }
                for (; k < na; ++k) { const float b = m[latOff[k]]; s0 += a[k] * b; q0 += b * b; }
            }
            score = (s0 + s1) + (s2 + s3); e2 += (q0 + q1) + (q2 + q3);
#endif
        }
        score /= std::sqrt (e1 * e2);
        if (score > bestScore) { bestScore = score; best = cand; }
    }

    // [opt] Hann window of length n = 2h: shared tables for the app's two hops (1024 / 2048), filled at program start;
    // any other hop (Mac tests) gets its own copy in `own`
    const float* hann (int n)
    {
        if (n == 2 * 1024) return hannTables().w1;
        if (n == 2 * 2048) return hannTables().w2;
        if (! own) own.reset (new float[NMAX]);                 // never in the app (its hops are 1024 / 2048)
        fillHann (own.get(), n);
        return own.get();
    }
    static void fillHann (float* w, int n) { for (int i = 0; i < n; ++i) w[i] = 0.5f - 0.5f * std::cos (6.283185307f * (float) i / (float) n); }
    struct HannTables { float w1[2 * 1024], w2[2 * 2048]; HannTables() { fillHann (w1, 2 * 1024); fillHann (w2, 2 * 2048); } };
    static const HannTables& hannTables() { return kHann; }
    static const HannTables kHann;
    std::unique_ptr<float[]> own;

    Chan L, R;                                                  // [pcm] (was two float pointers)
    int mode = 0;                                               // [pcm] Src::mode()
    double srcBegin = 0, srcEnd = 0, timeRate = 1, pitch = 1;
    double nominal = 0;                                         // nominal source position of the next grain
    double prevStart = 0, curStart = 0;                         // grain k-1 / grain k start (source samples)
    bool prevOk = false, curOk = false, finished = true;
    int hop = 0, inHop = 0;                                     // hop k, samples of it output
    // the running search for grain k+1
    double natural = 0, best = 0;
    float bestScore = 0, e1 = 0;
    float a[HMAX / 4] {};
    bool searching = false;
    int ci = 0, na = 0, nCand = 0, ds = 4, js = 8;
    static constexpr int LAT = 6144;                            // [unitfix2] search lattice (see setupLattice)
    float lat[LAT + 16] {};                                     // [optdsp] NEON: in latStep rows of LAT / latStep
#if STRETCH_NEON
    int rowA[HMAX / 4] {}, rowB[HMAX / 4] {}, latLo = 0, latHi = 0, firstFour = 0, bestCi = 0;
    float tail[5] {};
    static constexpr int kPtU = 7, kLatU = 2;                   // work units (~25 cycles of the A9): a continuation point, a lattice point
#else
    static constexpr int kPtU = 2, kLatU = 2;
#endif
    long left = LONG_MAX;                                       // samples still wanted (only())
    double forPitch = -1.0; int forH = 0, forS = 0;             // what setupLattice was last run for
    float latFr[HMAX / 4] {};
    int latOff[HMAX / 4] {};
    int latStride = 0;                                          // 2: candidate points = every other lattice point
    int latDone = 0, nLat = 0, latQ = 1, latStep = 1, latReach = 1, nPts = 0, candUnits = 1;
    long units = 0, unitsTotal = 0;
    bool useLat = false, latFrac = false, spanIn = false, latIn = false;
    const float* window = nullptr;
};

inline const WsolaVoice::HannTables WsolaVoice::kHann;

// Two-band stretch: the region is split once (zero-phase, low + high == original) at ~150 Hz; the low band is stretched
// with long grains (bass stays in tune), the high band with short grains (drum hits stay tight), then summed.
class TwoBandStretch
{
public:
    void start (const float* lowL, const float* lowR, const float* highL, const float* highR,
                double begin, double end, double timeRate, double pitch)
    {
        low.start (lowL, lowR, begin, end, timeRate, pitch, 2048, 1400);
        high.start (highL, highR, begin, end, timeRate, pitch, 1024, 384);
    }
    void render (float* L, float* R, int n, float gL, float gR) { low.render (L, R, n, gL, gR); high.render (L, R, n, gL, gR); }
    bool isFinished() const { return low.isFinished() && high.isFinished(); }
private:
    WsolaVoice low, high;
};

// Zero-phase split of one channel into low/high (high = x - low): 1-pole low-pass run forward and backward, twice.
inline void splitBands (const float* x, float* low, float* high, int n, double sampleRate, double fc = 150.0)
{
    const float a = (float) std::exp (-2.0 * 3.14159265358979 * fc / sampleRate);
    for (int i = 0; i < n; ++i) low[i] = x[i];
    for (int pass = 0; pass < 2; ++pass)
    {
        float z = 0.0f;
        for (int i = 0; i < n; ++i) { z = low[i] + a * (z - low[i]); low[i] = z; }
        z = 0.0f;
        for (int i = n - 1; i >= 0; --i) { z = low[i] + a * (z - low[i]); low[i] = z; }
    }
    for (int i = 0; i < n; ++i) high[i] = x[i] - low[i];
}

// [pcm] the low band of channel c of a (native) sample: splitBands' low, bit for bit (the high band = x - low is read
// where it is needed: WsolaVoice::Src::high)
inline void splitLow (const pcm::View& x, int c, float* low, int n, double sampleRate, double fc = 150.0)
{
    const float a = (float) std::exp (-2.0 * 3.14159265358979 * fc / sampleRate);
    x.read (c, 0, n, low);
    for (int pass = 0; pass < 2; ++pass)
    {
        float z = 0.0f;
        for (int i = 0; i < n; ++i) { z = low[i] + a * (z - low[i]); low[i] = z; }
        z = 0.0f;
        for (int i = n - 1; i >= 0; --i) { z = low[i] + a * (z - low[i]); low[i] = z; }
    }
}

// Hit positions (source samples) for transient locking: energy jumps in 256-sample blocks, at least 40 ms apart.
// [pcm] L / R = anything with float operator[] (float pointers, or a native sample's reader below)
template <class Ch>
inline std::vector<double> findOnsetsT (const Ch& l, const Ch& r, int n, double sampleRate)
{
    const int B = 256;
    std::vector<float> e;
    for (int i = 0; i + B <= n; i += B)
    {
        float s = 0.0f;
        for (int j = i; j < i + B; ++j) s += l[j] * l[j] + r[j] * r[j];
        e.push_back (s);
    }
    float peak = 1.0e-12f;
    for (float v : e) peak = std::max (peak, v);
    std::vector<double> out;
    const double minGap = 0.040 * sampleRate;
    for (size_t k = 3; k < e.size(); ++k)
    {
        const float before = (e[k - 1] + e[k - 2] + e[k - 3]) / 3.0f;
        if (e[k] > 0.01f * peak && e[k] > 4.0f * before + 1.0e-9f)
        {
            // refine inside the block: first sample above 30 % of the block's peak
            const int b0 = (int) k * B;
            float bp = 0.0f;
            for (int j = b0; j < b0 + B; ++j) bp = std::max (bp, std::abs (l[j]) + std::abs (r[j]));
            int at = b0;
            while (at < b0 + B && std::abs (l[at]) + std::abs (r[at]) < 0.3f * bp) ++at;
            const double pos = std::max (0, at - 32);
            if (out.empty() || pos - out.back() > minGap) out.push_back (pos);
        }
    }
    return out;
}
inline std::vector<double> findOnsets (const float* l, const float* r, int n, double sampleRate) { return findOnsetsT (l, r, n, sampleRate); }
struct PcmChan { const void* p; int fmt; float operator[] (int64_t i) const { return pcm_at (p, fmt, i); } };   // [pcm]
inline std::vector<double> findOnsets (const pcm::View& x, int n, double sampleRate)
{
    if (x.fmt == pcm::F32) return findOnsetsT (x.floats (0), x.floats (1), n, sampleRate);
    return findOnsetsT (PcmChan { x.raw (0), x.fmt }, PcmChan { x.raw (1), x.fmt }, n, sampleRate);
}

// Transient-locked stretch of one band: the region is cut at the hits; each piece is stretched on its own (WSOLA,
// attack unfaded) and placed exactly where the stretched timeline puts its hit; pieces join with a 5 ms crossfade.
// A piece never reads past the next hit, so pitched-up drums cannot double their attacks.
class LockedStretch
{
public:
    void start (const float* l, const float* r, const std::vector<double>* hits, double begin, double end,
                double timeRate_, double pitch_, int h, int s, bool audible_ = true)
    {
        start (WsolaVoice::Src::band (l, r), hits, begin, end, timeRate_, pitch_, h, s, audible_);
    }
    void start (const WsolaVoice::Src& src_, const std::vector<double>* hits, double begin, double end,          // [pcm]
                double timeRate_, double pitch_, int h, int s, bool audible_ = true)
    {
        src = src_; timeRate = timeRate_; pitch = pitch_; H = h; S = s; regionEnd = end; audible = audible_;
        // [opt] the cuts = begin, the hits inside (begin + 1, end - 1), end; read in place from `hits` (no copy: this
        // runs on the audio thread). findOnsets returns rising positions, so the hits inside are one run.
        hitv = hits; cutBegin = begin; cutEnd = end; hit0 = 0; nCuts = 2;
        if (hits)
        {
            const int nh = (int) hits->size();
            while (hit0 < nh && ! ((*hits)[(size_t) hit0] > begin + 1)) ++hit0;
            for (int k = hit0; k < nh && (*hits)[(size_t) k] < end - 1; ++k) ++nCuts;
        }
        seg = -1; cur = 0; done = false; xf = 0;
        nextSegment();
    }
    bool isFinished() const { return done; }

    void render (float* outL, float* outR, int n, float gL, float gR)
    {
        int i = 0;
        while (i < n && ! done)
        {
            if (posInSeg >= segLenOut && ! nextSegment()) break;
            const int take = (int) std::min<long> ((long) (n - i), segLenOut - posInSeg);
            const int m = std::min (take, 64);
            if (xf == 0) { v[cur].render (outL + i, outR + i, m, gL, gR); i += m; posInSeg += m; continue; }   // [optdsp] no crossfade: the same sums, straight out
            float aL[64] = {}, aR[64] = {}, bL[64] = {}, bR[64] = {};
            v[cur].render (aL, aR, m, 1.0f, 1.0f);
            if (xf > 0) v[1 - cur].render (bL, bR, m, 1.0f, 1.0f);
            int k = 0;
#if STRETCH_NEON
            for (; k + 4 <= m && xf >= 4; k += 4, xf -= 4)      // [optdsp]
            {
                const float32x4_t b = vld1q_f32 (kFade.down + XF - xf), f = vsubq_f32 (vdupq_n_f32 (1.0f), b);
                vst1q_f32 (outL + i + k, vaddq_f32 (vld1q_f32 (outL + i + k), vmulq_n_f32 (vaddq_f32 (vmulq_f32 (vld1q_f32 (aL + k), f), vmulq_f32 (vld1q_f32 (bL + k), b)), gL)));
                vst1q_f32 (outR + i + k, vaddq_f32 (vld1q_f32 (outR + i + k), vmulq_n_f32 (vaddq_f32 (vmulq_f32 (vld1q_f32 (aR + k), f), vmulq_f32 (vld1q_f32 (bR + k), b)), gR)));
            }
#endif
            for (; k < m; ++k)
            {
                float fa = 1.0f, fb = 0.0f;
                if (xf > 0) { fa = 1.0f - (float) xf / XF; fb = (float) xf / XF; --xf; }
                outL[i + k] += (aL[k] * fa + bL[k] * fb) * gL;
                outR[i + k] += (aR[k] * fa + bR[k] * fb) * gR;
            }
            i += m; posInSeg += m;
        }
    }
    // [opt] a note that can never be heard (started with audible = false): the same piece / crossfade timing as
    // render(), so isFinished() turns true in the same block, without any WSOLA work
    void skip (int n)
    {
        int i = 0;
        while (i < n && ! done)
        {
            if (posInSeg >= segLenOut && ! nextSegment()) break;
            const int m = (int) std::min<long> ((long) std::min (n - i, 64), segLenOut - posInSeg);
            xf = std::max (0, xf - m);
            i += m; posInSeg += m;
        }
    }

private:
    static constexpr int XF = 220;                          // 5 ms crossfade between pieces
    struct Fade { float down[XF + 1]; Fade() { for (int k = 0; k <= XF; ++k) down[k] = (float) (XF - k) / XF; } };
    static const Fade kFade;                                // filled at program start

    bool nextSegment()
    {
        ++seg;
        if (seg + 1 >= nCuts) { done = true; return false; }
        const double a = cut (seg), b = cut (seg + 1);
        // output length of this piece = where the stretched timeline puts the next hit
        const long startOut = (long) std::llround ((a - cutBegin) / timeRate);
        const long endOut = (long) std::llround ((b - cutBegin) / timeRate);
        segLenOut = std::max (1L, endOut - startOut);
        posInSeg = 0;
        if (seg > 0) { cur = 1 - cur; xf = XF; }            // previous piece fades out over 5 ms
        // the piece may run on a little past its end so the crossfade has material; it never reads the next hit
        if (audible) v[cur].start (src, a, std::min (regionEnd, b + XF * pitch), timeRate, pitch, H, S);
        if (audible) v[cur].only (segLenOut + XF);
        return true;
    }

    double cut (int k) const { return k == 0 ? cutBegin : k == nCuts - 1 ? cutEnd : (*hitv)[(size_t) (hit0 + k - 1)]; }

    WsolaVoice::Src src;                                    // [pcm]
    const std::vector<double>* hitv = nullptr;
    double cutBegin = 0, cutEnd = 0;
    int hit0 = 0, nCuts = 2;
    double timeRate = 1, pitch = 1, regionEnd = 0;
    int H = 1024, S = 384, seg = -1, cur = 0, xf = 0;
    long segLenOut = 0, posInSeg = 0;
    bool done = true, audible = true;
    WsolaVoice v[2];
};

inline const LockedStretch::Fade LockedStretch::kFade;

// Both bands transient-locked on the same hits.
class LockedTwoBand
{
public:
    void start (const float* lowL, const float* lowR, const float* highL, const float* highR, const std::vector<double>* hits,
                double begin, double end, double timeRate, double pitch, bool audible = true)
    {
        low.start (lowL, lowR, hits, begin, end, timeRate, pitch, 2048, 1400, audible);
        high.start (highL, highR, hits, begin, end, timeRate, pitch, 1024, 384, audible);
    }
    // [pcm] the app's form: only the low band is stored; the high band = the sample x - low, read on the fly
    void start (const float* lowL, const float* lowR, const pcm::View& x, const std::vector<double>* hits,
                double begin, double end, double timeRate, double pitch, bool audible = true)
    {
        low.start (WsolaVoice::Src::band (lowL, lowR), hits, begin, end, timeRate, pitch, 2048, 1400, audible);
        high.start (WsolaVoice::Src::high (lowL, lowR, x), hits, begin, end, timeRate, pitch, 1024, 384, audible);
    }
    void render (float* L, float* R, int n, float gL, float gR) { low.render (L, R, n, gL, gR); high.render (L, R, n, gL, gR); }
    void skip (int n) { low.skip (n); high.skip (n); }                    // [opt] see LockedStretch::skip
    bool isFinished() const { return low.isFinished() && high.isFinished(); }
private:
    LockedStretch low, high;
};
