// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Portions: DriftOS (hdslave), src/dsp/Loudness.{h,cpp} and src/engine/mix/StereoImage.{h,cpp}, AGPL-3.0-only (the
// DriftOS files carry no copyright line of their own; DriftOS LICENSING.md: "The application source ... is licensed
// under the GNU Affero General Public License, version 3 only").
// Ported from DriftOS (hdslave), commit dbbe6107, AGPL-3.0-only; changes: C++20 -> C++17 (no std::numbers / std::bit /
// std::countr_zero: portable loops), base::simd::F32x4 true-peak and correlation kernels rewritten as scalar code, the
// histogram's std::vector bins became fixed arrays (no allocation at all, the Meter owns ~100 KB), header-only,
// namespace fx::loud; the 100 ms / 400 ms / 3 s windows, the Meter class and its true-peak "now" decay are ours
// (DriftOS keeps those in MasterMeter.cpp, which was not ported); StereoImage's four band splits and its points queue
// were left out (only the whole-signal 300 ms correlation and the mono loss are kept).
//
// [master] Loudness, true peak and stereo correlation of the MASTER page (mix/MasterChain.h) and of the MAXIMIZER's
// TARGET (fx/ours/Maximizer.h). Plain C++17, no JUCE.
//   kWeighting(fs)     ITU-R BS.1770-5 Annex 1 K-weighting (shelf 1681.97 Hz +4.0 dB, RLB high-pass 38.14 Hz) from the
//                      analogue prototype, any rate (Annex 1's 48 kHz tables to 1e-9)
//   KFilter            one channel of it, double state; sumSquares() = sum of y^2 of a block
//   TruePeak           Annex 2's 48-tap 4-phase interpolator (4x oversampled |y| max); processAbove() skips a block
//                      that cannot exceed a floor (bound: 2.03 x the sample peak)
//   Histogram          gated loudness on 0.01 LU bins (-70 .. +10 LUFS): integrated loudness with the relative gate
//                      -10 LU (BS.1770), from the exact running energy; fixed arrays
//   Windows            100 ms steps of K-weighted energy (L + R, channel weights 1): momentary = last 4 steps (400 ms),
//                      short-term = last 30 steps (3 s; fewer while it fills), integrated = every 400 ms block (75 %
//                      overlap, one per step) into the Histogram (optional)
//   Meter              Windows + true peak (max since reset, and a "now" value falling 20 dB/s) + correlation and mono
//                      loss over a 300 ms exponential average (StereoImage's whole-signal part)
// Audio thread: process() / reset() never allocate, lock or log.
#pragma once
#include "../Simd.h"                          // [optaudio]
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fx { namespace loud {

constexpr double kOffsetLu = -0.691;            // BS.1770 Annex 1, eq. (2)
constexpr double kAbsoluteGateLufs = -70.0;
constexpr double kIntegratedGateLu = -10.0;     // BS.1770 relative gate
constexpr float kSilenceLufs = -200.0f;         // "no value" (nothing measured, or digital silence)

// mean square (sum of the channels' mean squares) -> LUFS; kSilenceLufs for <= 0
inline double lufs (double energy) { return energy > 0.0 ? kOffsetLu + 10.0 * std::log10 (energy) : (double) kSilenceLufs; }
inline double energyOf (double l) { return std::pow (10.0, (l - kOffsetLu) / 10.0); }

struct Biquad { double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0; };   // a0 = 1
struct KWeighting { Biquad shelf, highpass; };

inline KWeighting kWeighting (double sampleRate)
{
    constexpr double kPi = 3.14159265358979323846;
    const double fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    KWeighting k;
    {
        const double f0 = 1681.974450955533, gainDb = 3.999843853973347, q = 0.7071752369554196;
        const double kk = std::tan (kPi * f0 / fs);
        const double vh = std::pow (10.0, gainDb / 20.0);
        const double vb = std::pow (vh, 0.4996667741545416);
        const double a0 = 1.0 + kk / q + kk * kk;
        k.shelf.b0 = (vh + vb * kk / q + kk * kk) / a0;
        k.shelf.b1 = 2.0 * (kk * kk - vh) / a0;
        k.shelf.b2 = (vh - vb * kk / q + kk * kk) / a0;
        k.shelf.a1 = 2.0 * (kk * kk - 1.0) / a0;
        k.shelf.a2 = (1.0 - kk / q + kk * kk) / a0;
    }
    {
        const double f0 = 38.13547087602444, q = 0.5003270373238773;
        const double kk = std::tan (kPi * f0 / fs);
        const double a0 = 1.0 + kk / q + kk * kk;
        k.highpass.b0 = 1.0; k.highpass.b1 = -2.0; k.highpass.b2 = 1.0;
        k.highpass.a1 = 2.0 * (kk * kk - 1.0) / a0;
        k.highpass.a2 = (1.0 - kk / q + kk * kk) / a0;
    }
    return k;
}

class KFilter
{
public:
    void setup (const KWeighting& k) { k_ = k; reset(); }
    void reset() { s1_ = s2_ = h1_ = h2_ = 0.0; }
    // K-weights x[0, n) (x itself is unchanged) and returns the sum of y^2
    double sumSquares (const float* x, int n)
    {
        if (n > 0 && s1_ == 0.0 && s2_ == 0.0 && h1_ == 0.0 && h2_ == 0.0)
        {   // settled digital silence costs a scan
            int i = 0;
            while (i < n && x[i] == 0.0f) ++i;
            if (i == n) return 0.0;
        }
        const Biquad& a = k_.shelf; const Biquad& b = k_.highpass;
        double s1 = s1_, s2 = s2_, h1 = h1_, h2 = h2_, sum = 0.0;
        for (int i = 0; i < n; ++i)                          // the high-pass has b0 = b2 = 1, b1 = -2 (every rate)
        {
            const double in = (double) x[i];
            const double y1 = a.b0 * in + s1;
            s1 = a.b1 * in - a.a1 * y1 + s2;
            s2 = a.b2 * in - a.a2 * y1;
            const double y2 = y1 + h1;
            h1 = -2.0 * y1 - b.a1 * y2 + h2;
            h2 = y1 - b.a2 * y2;
            sum += y2 * y2;
        }
        const double kTiny = 1e-20;                          // below -400 dB the state is silence
        s1_ = std::fabs (s1) < kTiny ? 0.0 : s1; s2_ = std::fabs (s2) < kTiny ? 0.0 : s2;
        h1_ = std::fabs (h1) < kTiny ? 0.0 : h1; h2_ = std::fabs (h2) < kTiny ? 0.0 : h2;
        return sum;
    }

    // [optdsp] l.sumSquares (x, n) + r.sumSquares (y, n), the two channels' sums in turns: each waits less for its own last
    static double sumPair (KFilter& l, KFilter& r, const float* x, const float* y, int n)
    {
        auto silent = [] (const KFilter& f) { return f.s1_ == 0.0 && f.s2_ == 0.0 && f.h1_ == 0.0 && f.h2_ == 0.0; };
        if (n <= 0 || silent (l) || silent (r)) { const double a = l.sumSquares (x, n); return a + r.sumSquares (y, n); }
        const Biquad& a = l.k_.shelf; const Biquad& b = l.k_.highpass;            // (both set up alike: Windows::prepare)
        const double b0 = a.b0, b1 = a.b1, b2 = a.b2, a1 = a.a1, a2 = a.a2, c1 = b.a1, c2 = b.a2;
        double s1 = l.s1_, s2 = l.s2_, h1 = l.h1_, h2 = l.h2_, sum = 0.0, t1 = r.s1_, t2 = r.s2_, g1 = r.h1_, g2 = r.h2_, tum = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double in = (double) x[i], jn = (double) y[i];
            const double y1 = b0 * in + s1, z1 = b0 * jn + t1;
            s1 = b1 * in - a1 * y1 + s2; t1 = b1 * jn - a1 * z1 + t2;
            s2 = b2 * in - a2 * y1; t2 = b2 * jn - a2 * z1;
            const double y2 = y1 + h1, z2 = z1 + g1;
            h1 = -2.0 * y1 - c1 * y2 + h2; g1 = -2.0 * z1 - c1 * z2 + g2;
            h2 = y1 - c2 * y2; g2 = z1 - c2 * z2;
            sum += y2 * y2; tum += z2 * z2;
        }
        auto keep = [] (double v) { return std::fabs (v) < 1e-20 ? 0.0 : v; };
        l.s1_ = keep (s1); l.s2_ = keep (s2); l.h1_ = keep (h1); l.h2_ = keep (h2);
        r.s1_ = keep (t1); r.s2_ = keep (t2); r.h1_ = keep (g1); r.h2_ = keep (g2);
        return sum + tum;
    }

private:
    KWeighting k_ {};
    double s1_ = 0.0, s2_ = 0.0, h1_ = 0.0, h2_ = 0.0;      // transposed direct form II state of the two stages
};

// ITU-R BS.1770-5 Annex 2, "order 48, 4-phase, FIR interpolating", [phase][tap] (tap k multiplies x[n - k]).
// Each phase interpolates between x[n - 6] and x[n - 5] (group delay ~ 5.5 input samples).
inline const float (&truePeakFir())[4][12]
{
    static const float c[4][12] = {
        { 0.0017089843750f, 0.0109863281250f, -0.0196533203125f, 0.0332031250000f, -0.0594482421875f, 0.1373291015625f,
          0.9721679687500f, -0.1022949218750f, 0.0476074218750f, -0.0266113281250f, 0.0148925781250f, -0.0083007812500f },
        { -0.0291748046875f, 0.0292968750000f, -0.0517578125000f, 0.0891113281250f, -0.1665039062500f, 0.4650878906250f,
          0.7797851562500f, -0.2003173828125f, 0.1015625000000f, -0.0582275390625f, 0.0330810546875f, -0.0189208984375f },
        { -0.0189208984375f, 0.0330810546875f, -0.0582275390625f, 0.1015625000000f, -0.2003173828125f, 0.7797851562500f,
          0.4650878906250f, -0.1665039062500f, 0.0891113281250f, -0.0517578125000f, 0.0292968750000f, -0.0291748046875f },
        { -0.0083007812500f, 0.0148925781250f, -0.0266113281250f, 0.0476074218750f, -0.1022949218750f, 0.9721679687500f,
          0.1373291015625f, -0.0594482421875f, 0.0332031250000f, -0.0196533203125f, 0.0109863281250f, 0.0017089843750f } };
    return c;
}

#if SP16_SIMD
// [optaudio] the FIR above with its four phases as the lanes of 12 registers: one input -> max |y| of the four, the sums in
// the order of the scalar loops. newest[-k] = x[n - k]
struct TruePeak4
{
    float32x4_t c[12];
    TruePeak4() { const auto& f = truePeakFir(); for (int k = 0; k < 12; ++k) { const float v[4] = { f[0][k], f[1][k], f[2][k], f[3][k] }; c[k] = vld1q_f32 (v); } }
    inline float32x4_t absAt (const float* newest) const
    {
        float32x4_t y = vdupq_n_f32 (0.0f);
        for (int k = 0; k < 12; ++k) y = vaddq_f32 (y, vmulq_n_f32 (c[k], newest[-k]));
        return vabsq_f32 (y);
    }
    // [optdsp] max |y| over the four phases for the four samples x[0..3]: the same sums, the samples side by side
    inline float32x4_t absFour (const float* x) const
    {
        float32x4_t y0 = vdupq_n_f32 (0.0f), y1 = y0, y2 = y0, y3 = y0;
        for (int k = 0; k < 12; ++k)
        {
            const float32x4_t s = vld1q_f32 (x - k); const float32x2_t a = vget_low_f32 (c[k]), b = vget_high_f32 (c[k]);
            y0 = vmlaq_lane_f32 (y0, s, a, 0); y1 = vmlaq_lane_f32 (y1, s, a, 1); y2 = vmlaq_lane_f32 (y2, s, b, 0); y3 = vmlaq_lane_f32 (y3, s, b, 1);
        }
        return vmaxq_f32 (vmaxq_f32 (vabsq_f32 (y0), vabsq_f32 (y1)), vmaxq_f32 (vabsq_f32 (y2), vabsq_f32 (y3)));
    }
    static inline float most (float32x4_t a) { const float32x2_t h = vpmax_f32 (vget_low_f32 (a), vget_high_f32 (a)); return vget_lane_f32 (vpmax_f32 (h, h), 0); }
};
inline const TruePeak4 kTruePeak4;                          // built at program start (read by the audio threads)
#endif

class TruePeak
{
public:
    static constexpr int kTaps = 12, kPhases = 4, kPast = kTaps - 1;
    static constexpr float kMostGain = 2.03f;               // no phase's |coefficients| add up to more (largest 2.0229)
    void reset() { std::memset (past_, 0, sizeof (past_)); before_ = 0.0f; }
    // max |y| over the 4n oversampled values of x[0, n) (linear, 1.0 = 0 dBTP)
    float process (const float* x, int n)
    {
        const auto& c = truePeakFir();
        float w[kPast + 64];
        float peak = 0.0f;
        for (int at = 0; at < n; at += 64)
        {
            const int m = n - at < 64 ? n - at : 64;
            std::memcpy (w, past_, sizeof (past_));
            std::memcpy (w + kPast, x + at, sizeof (float) * (size_t) m);
            std::memcpy (past_, w + m, sizeof (past_));
#if SP16_SIMD
            {
                float32x4_t p = vdupq_n_f32 (peak);
                int i = 0;
                for (; i + 4 <= m; i += 4) p = vmaxq_f32 (p, kTruePeak4.absFour (w + kPast + i));
                for (; i < m; ++i) p = vmaxq_f32 (p, kTruePeak4.absAt (w + kPast + i));
                peak = TruePeak4::most (p);
                continue;
            }
#endif
            for (int i = 0; i < m; ++i)
            {
                const float* s = w + kPast + i;             // s[-k] = x[n - k]
                float y0 = 0, y1 = 0, y2 = 0, y3 = 0;
                for (int k = 0; k < kTaps; ++k)
                {
                    const float v = s[-k];
                    y0 += c[0][k] * v; y1 += c[1][k] * v; y2 += c[2][k] * v; y3 += c[3][k] * v;
                }
                const float a = std::fmax (std::fmax (std::fabs (y0), std::fabs (y1)), std::fmax (std::fabs (y2), std::fabs (y3)));
                peak = a > peak ? a : peak;
            }
        }
        return peak;
    }
    // the same where it can exceed `floor`, else 0 without filtering: `samplePeak` = max |x[0, n)|; with the samples the
    // filter still holds (before_) it bounds what the filter can give, so a quiet block costs a copy
    float processAbove (const float* x, int n, float samplePeak, float floor)
    {
        const float most = kMostGain * (samplePeak > before_ ? samplePeak : before_);
        before_ = n >= kPast ? samplePeak : (samplePeak > before_ ? samplePeak : before_);
        if (most > floor || n < kTaps) return process (x, n);
        std::memcpy (past_, x + n - kPast, sizeof (past_));
        return 0.0f;
    }

private:
    float before_ = 0.0f;                                   // highest |x| of the samples the filter still holds (at least)
    float past_[kPast] {};                                  // the last 11 inputs, the newest last
};

class Histogram
{
public:
    static constexpr double kLowLufs = kAbsoluteGateLufs, kHighLufs = 10.0, kStepLu = 0.01;
    static constexpr int kBins = 8000, kGroup = 32;

    void clear() { std::memset (occupied_, 0, sizeof (occupied_)); first_ = kBins; end_ = 0; energySum_ = 0.0; count_ = 0; }
    // one block's energy (mean square); at or below the absolute gate (-70 LUFS) it is left out (BS.1770)
    void add (double energy)
    {
        const double l = lufs (energy);
        if (! (l > kAbsoluteGateLufs)) return;
        const int bin = binOf (l);
        const int g = bin / kGroup;
        uint32_t& bits = occupied_[g];
        const uint32_t bit = 1u << (bin % kGroup);
        if (bits == 0) { groupEnergy_[g] = 0.0; groupCount_[g] = 0; }
        if ((bits & bit) == 0)
        {
            bits |= bit;
            first_ = bin < first_ ? bin : first_;
            end_ = bin + 1 > end_ ? bin + 1 : end_;
            counts_[bin] = 0; energy_[bin] = 0.0;
        }
        ++counts_[bin]; energy_[bin] += energy; energySum_ += energy; ++count_;
        ++groupCount_[g]; groupEnergy_[g] += energy;
    }
    uint64_t count() const { return count_; }
    // loudness of the blocks above the relative gate; kSilenceLufs when there are none
    double gated (double relativeLu) const
    {
        double gate = 0.0;
        const int first = gateBin (relativeLu, gate);
        if (first < 0) return (double) kSilenceLufs;
        double e = 0.0; uint64_t n = 0;
        // [smooth] the bins up to the next group, then whole groups: every bin of the walk was a cache miss once the page had been
        // open for some minutes, in one audio block of each 100 ms
        int b = first;
        for (; b < end_ && b % kGroup != 0; ++b)
            if (occupied_[b / kGroup] >> (b % kGroup) & 1u) { e += energy_[b]; n += counts_[b]; }
        for (int g = b / kGroup; g * kGroup < end_; ++g)
            if (occupied_[g] != 0) { e += groupEnergy_[g]; n += groupCount_[g]; }
        return n != 0 ? lufs (e / (double) n) : (double) kSilenceLufs;
    }

private:
    int binOf (double l) const
    {
        const double b = std::floor ((l - kLowLufs) / kStepLu);
        return b < 0.0 ? 0 : (b >= kBins ? kBins - 1 : (int) b);
    }
    int gateBin (double relativeLu, double& gate) const     // first bin above the gate (-1 = none)
    {
        if (count_ == 0) return -1;
        gate = lufs (energySum_ / (double) count_) + relativeLu;
        if (gate < kLowLufs) return first_;
        int b = binOf (gate);
        if ((occupied_[b / kGroup] >> (b % kGroup) & 1u) && counts_[b] != 0 && ! (lufs (energy_[b] / counts_[b]) > gate)) ++b;
        return b < end_ ? (b > first_ ? b : first_) : -1;
    }
    uint32_t occupied_[kBins / kGroup] {};                  // one bit per occupied bin (clearing = these bits only)
    int first_ = kBins, end_ = 0;
    uint32_t counts_[kBins] {};
    double energy_[kBins] {};
    uint32_t groupCount_[kBins / kGroup] {};                // the sums of each group's bins
    double groupEnergy_[kBins / kGroup] {};
    double energySum_ = 0.0;                                // energy of the blocks above the absolute gate
    uint64_t count_ = 0;
};

// 100 ms steps of K-weighted stereo energy: momentary (400 ms), short-term (3 s), optionally integrated (gated)
class Windows
{
public:
    static constexpr int kRing = 30, kMomentarySteps = 4;
    // integrate: the gated histogram to fill (owned by the caller, e.g. Meter; nullptr = momentary / short-term only)
    void prepare (double fs, Histogram* integrate)
    {
        const KWeighting k = kWeighting (fs);
        kl_.setup (k); kr_.setup (k);
        step_ = (int) std::lround (fs * 0.1); if (step_ < 1) step_ = 1;
        hist_ = integrate;
        reset();
    }
    void reset() { restart(); if (hist_ != nullptr) hist_->clear(); integrated_ = kSilenceLufs; }
    // the windows from silence (the integrated value since reset() stays)
    void restart()
    {
        kl_.reset(); kr_.reset();
        std::memset (ring_, 0, sizeof (ring_)); at_ = 0; filled_ = 0; acc_ = 0.0; inStep_ = 0;
        momentary_ = shortTerm_ = kSilenceLufs;
    }
    void process (const float* L, const float* R, int n)
    {
        int i = 0;
        while (i < n)
        {
            const int m = step_ - inStep_ < n - i ? step_ - inStep_ : n - i;   // split at the 100 ms boundary
            acc_ += KFilter::sumPair (kl_, kr_, L + i, R + i, m);
            inStep_ += m; i += m;
            if (inStep_ == step_) endStep();
        }
    }
    float momentary() const { return momentary_; }
    float shortTerm() const { return shortTerm_; }
    float integrated() const { return integrated_; }      // updated every 100 ms step (the histogram walk is not per block)
    bool shortTermFull() const { return filled_ >= kRing; }

private:
    void endStep()
    {
        ring_[at_] = acc_ / (double) step_; at_ = (at_ + 1) % kRing; if (filled_ < kRing) ++filled_;
        acc_ = 0.0; inStep_ = 0;
        double m = 0.0, s = 0.0;
        for (int j = 1; j <= filled_; ++j)
        {
            const double e = ring_[(at_ - j + kRing) % kRing];
            if (j <= kMomentarySteps) m += e;
            s += e;
        }
        const int mn = filled_ < kMomentarySteps ? filled_ : kMomentarySteps;
        momentary_ = (float) lufs (m / mn);
        shortTerm_ = (float) lufs (s / filled_);
        if (hist_ != nullptr && filled_ >= kMomentarySteps)
        {   // one 400 ms block per step
            hist_->add (m / kMomentarySteps);
            integrated_ = (float) hist_->gated (kIntegratedGateLu);
        }
    }
    KFilter kl_, kr_;
    int step_ = 4410, inStep_ = 0, at_ = 0, filled_ = 0;
    double acc_ = 0.0, ring_[kRing] {};
    float momentary_ = kSilenceLufs, shortTerm_ = kSilenceLufs, integrated_ = kSilenceLufs;
    Histogram* hist_ = nullptr;
};

// What the level loses when left and right are summed to mono (dB, <= 0; -100 = all of it). (StereoImage)
inline float monoChangeDb (float mid, float side)
{
    const float all = mid * mid + side * side;
    if (all <= 0.0f) return 0.0f;
    const float r = mid * mid / all;
    return 10.0f * std::log10 (r > 1e-10f ? r : 1e-10f);
}

class Meter
{
public:
    static constexpr double kCorrSeconds = 0.3;
    static constexpr float kCorrFloor = 1e-6f;              // mean square: -60 dBFS RMS in both channels
    void prepare (double fs)
    {
        fs_ = fs > 0.0 ? fs : 44100.0;
        win_.prepare (fs_, &hist_);
        reset();
    }
    void reset() { win_.reset(); tpl_.reset(); tpr_.reset(); tpMax_ = tpNow_ = 0.0f; ll_ = rr_ = lr_ = 0.0f; }
    void restart() { win_.restart(); tpl_.reset(); tpr_.reset(); tpNow_ = 0.0f; ll_ = rr_ = lr_ = 0.0f; }   // keeps integrated + TP max
    void process (const float* L, const float* R, int n)
    {
        if (n <= 0) return;
        win_.process (L, R, n);
        float pl = 0.0f, pr = 0.0f, sll = 0.0f, srr = 0.0f, slr = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float l = L[i], r = R[i];
            const float al = std::fabs (l), ar = std::fabs (r);
            pl = al > pl ? al : pl; pr = ar > pr ? ar : pr;
            sll += l * l; srr += r * r; slr += l * r;
        }
        tpNow_ *= (float) std::pow (10.0, -1.0 * n / fs_); // 20 dB / s
        if (tpNow_ < 1e-10f) tpNow_ = 0.0f;
        const float tl = tpl_.processAbove (L, n, pl, tpNow_), tr = tpr_.processAbove (R, n, pr, tpNow_);
        const float t = tl > tr ? tl : tr;
        if (t > tpNow_) tpNow_ = t;
        if (tpNow_ > tpMax_) tpMax_ = tpNow_;
        const float a = 1.0f - (float) std::exp (-n / (kCorrSeconds * fs_)), sc = 1.0f / (float) n;
        ll_ += a * (sll * sc - ll_); rr_ += a * (srr * sc - rr_); lr_ += a * (slr * sc - lr_);
        if (std::fabs (ll_) < 1e-30f) ll_ = 0.0f;
        if (std::fabs (rr_) < 1e-30f) rr_ = 0.0f;
        if (std::fabs (lr_) < 1e-30f) lr_ = 0.0f;
    }
    float momentary() const { return win_.momentary(); }
    float shortTerm() const { return win_.shortTerm(); }
    float integrated() const { return win_.integrated(); }
    float truePeakDb() const { return tpMax_ > 0.0f ? 20.0f * std::log10 (tpMax_) : kSilenceLufs; }      // max since reset
    float truePeakNowDb() const { return tpNow_ > 0.0f ? 20.0f * std::log10 (tpNow_) : kSilenceLufs; }  // falls 20 dB/s
    // +1 mono .. 0 unrelated .. -1 opposite; 0 below -60 dBFS RMS in either channel
    float correlation() const
    {
        if (! (ll_ > kCorrFloor && rr_ > kCorrFloor)) return 0.0f;
        const float c = lr_ / std::sqrt (ll_ * rr_);
        return c > 1.0f ? 1.0f : c < -1.0f ? -1.0f : c;
    }
    float monoLossDb() const
    {
        const float mid = std::sqrt (std::fmax (0.5f * (ll_ + rr_) + lr_, 0.0f)), side = std::sqrt (std::fmax (0.5f * (ll_ + rr_) - lr_, 0.0f));
        return monoChangeDb (mid, side);
    }

private:
    double fs_ = 44100.0;
    Histogram hist_;                                        // ~100 KB, inside the Meter (no allocation)
    Windows win_;
    TruePeak tpl_, tpr_;
    float tpMax_ = 0.0f, tpNow_ = 0.0f;
    float ll_ = 0.0f, rr_ = 0.0f, lr_ = 0.0f;               // 300 ms exponential means of LL, RR, LR
};
}}
