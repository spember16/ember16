/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026 the EMBER16 authors
 *
 * lib/dsp/e16_resample.h: a streaming 48 kHz -> 44.1 kHz stereo resampler (exact ratio 147 / 160) for engines designed
 * at 48 kHz (Plaits, Rings, Elements). Header only, C++11, no allocation, real-time safe after init.
 *
 * Polyphase windowed sinc: 147 phases x 32 taps (Kaiser beta 8.0, cutoff 20.5 kHz), every phase normalised to unity
 * DC gain. Passband flat to ~18 kHz (-0.1 dB), -6 dB at 20.5 kHz; what lies between 22.05 and 24 kHz in the 48 kHz
 * signal is attenuated and can only fold to 20.1 .. 22.05 kHz. Latency 15.5 input samples (0.32 ms).
 * Cost per output frame: 2 x 32 multiply-adds (one 64-frame block ~ 4.1 k MACs; A9 estimate 6..9 us per instrument).
 *
 * Use (pull model, one per instrument, NOT per voice):
 *   E16Resampler48to441 r;  r.init();                        // UI thread: builds the table (static, shared)
 *   per piece of n output frames:
 *     const int k = r.inputNeeded (n);                       // 0 .. ceil(n * 160 / 147) + 1 engine-rate frames
 *     render k frames at 48 kHz into inL / inR
 *     r.push (inL, inR, k);  r.pull (outL, outR, n);
 *   r.reset() clears the history (a new note on a silent instrument needs nothing: zeros are history too).
 */
#ifndef E16_RESAMPLE_H
#define E16_RESAMPLE_H

#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

// L / M = output rate / input rate; CUT = the cutoff, INRATE = the input rate (Hz)
template <int L_, int M_, int CUT, int INRATE> class E16ResamplerT
{
public:
    static const int kTaps = 32, kL = L_, kM = M_;     // output / input = kL / kM
    static const int kMaxIn = 160;                       // most input frames one push may add (128 out -> 140 in)

    void init() { table(); reset(); }
    void reset()
    {
        std::memset (buf, 0, sizeof buf);
        fill = kTaps / 2;                                // kTaps / 2 zeros of history
        frac = 0;
        base = kTaps / 2 - 1;                            // the first tap reads index 0
    }
    // input frames to push before pull (n) can produce n frames
    int inputNeeded (int n) const
    {
        if (n <= 0) return 0;
        // output j (0..n-1) sits at input position P_j = base + (frac + j * kM) / kL; it reads up to floor(P_j) + kTaps/2
        const int64_t last = (int64_t) base + ((int64_t) frac + (int64_t) (n - 1) * kM) / kL + kTaps / 2;
        const int64_t need = last + 1 - fill;
        return need > 0 ? (int) need : 0;
    }
    void push (const float* L, const float* R, int k)
    {
        if (k <= 0) return;
        if (fill + k > kBuf) compact();
        std::memcpy (buf[0] + fill, L, sizeof (float) * (size_t) k);
        std::memcpy (buf[1] + fill, R, sizeof (float) * (size_t) k);
        fill += k;
    }
    void pull (float* L, float* R, int n)
    {
        const float (*h)[kTaps] = table();
        for (int j = 0; j < n; ++j)
        {
            const int i0 = base - kTaps / 2 + 1;         // first tap's input index (>= 0: base starts at kTaps / 2)
            const float* c = h[frac];
            const float* a = buf[0] + i0;
            const float* b = buf[1] + i0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            // the scalar loop's four partial sums are the four lanes: the same products and sums, bit for bit
            float32x4_t sl = vdupq_n_f32 (0.0f), sr = sl;
            for (int t = 0; t < kTaps; t += 4)
            {
                const float32x4_t cc = vld1q_f32 (c + t);
                sl = vaddq_f32 (sl, vmulq_f32 (vld1q_f32 (a + t), cc));
                sr = vaddq_f32 (sr, vmulq_f32 (vld1q_f32 (b + t), cc));
            }
            const float32x2_t pl = vpadd_f32 (vget_low_f32 (sl), vget_high_f32 (sl)), pr = vpadd_f32 (vget_low_f32 (sr), vget_high_f32 (sr));
            const float32x2_t o = vpadd_f32 (pl, pr);    // (l0 + l1) + (l2 + l3), (r0 + r1) + (r2 + r3)
            vst1_lane_f32 (L + j, o, 0); vst1_lane_f32 (R + j, o, 1);
#else
            float l0 = 0, l1 = 0, l2 = 0, l3 = 0, r0 = 0, r1 = 0, r2 = 0, r3 = 0;
            for (int t = 0; t < kTaps; t += 4)
            {
                l0 += a[t] * c[t]; l1 += a[t + 1] * c[t + 1]; l2 += a[t + 2] * c[t + 2]; l3 += a[t + 3] * c[t + 3];
                r0 += b[t] * c[t]; r1 += b[t + 1] * c[t + 1]; r2 += b[t + 2] * c[t + 2]; r3 += b[t + 3] * c[t + 3];
            }
            L[j] = (l0 + l1) + (l2 + l3);
            R[j] = (r0 + r1) + (r2 + r3);
#endif
            frac += kM;
            while (frac >= kL) { frac -= kL; ++base; }
        }
    }

private:
    static const int kBuf = 2 * kTaps + 2 * kMaxIn + 64;
    float buf[2][kBuf];
    int fill = kTaps / 2, base = kTaps / 2 - 1;            // base: integer input position of the next output
    int frac = 0;                                        // its fraction in 1 / kL input samples

    void compact()
    {   // keep what the next outputs can still read: from base - kTaps / 2 + 1 on
        const int from = base - kTaps / 2 + 1;
        if (from <= 0) return;
        std::memmove (buf[0], buf[0] + from, sizeof (float) * (size_t) (fill - from));
        std::memmove (buf[1], buf[1] + from, sizeof (float) * (size_t) (fill - from));
        fill -= from; base -= from;
    }
    static double bessel0 (double x)
    {
        double s = 1.0, t = 1.0;
        for (int k = 1; k < 40; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; }
        return s;
    }
    // the shared table: built on first use (call init() on the UI thread before the audio thread uses it)
    static const float (*table())[kTaps]
    {
        static float h[kL][kTaps];
        static bool built = false;
        if (! built)
        {
            const double fc = (double) CUT / (double) INRATE, beta = 8.0, i0b = bessel0 (beta);
            for (int p = 0; p < kL; ++p)
            {
                double sum = 0.0, v[kTaps];
                for (int k = 0; k < kTaps; ++k)
                {
                    const double d = (double) k - (kTaps / 2 - 1) - (double) p / kL;   // tap distance from the output point
                    const double x = 2.0 * fc * d;
                    const double sinc = std::fabs (x) < 1e-12 ? 1.0 : std::sin (M_PI * x) / (M_PI * x);
                    const double r = d / (kTaps / 2.0);
                    const double w = std::fabs (r) >= 1.0 ? 0.0 : bessel0 (beta * std::sqrt (1.0 - r * r)) / i0b;
                    v[k] = sinc * w; sum += v[k];
                }
                for (int k = 0; k < kTaps; ++k) h[p][k] = (float) (v[k] / sum);
            }
            built = true;
        }
        return h;
    }
};
typedef E16ResamplerT<147, 160, 20500, 48000> E16Resampler48to441;
// 32 kHz engines (Elements): 441 phases; flat to ~12.5 kHz, -6 dB at 15.4 kHz, images of what lies below 13 kHz under -70 dB
typedef E16ResamplerT<441, 320, 15400, 32000> E16Resampler32to441;

#endif /* E16_RESAMPLE_H */
