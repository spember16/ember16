// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [integrate] AUDIO INPUT BPM (stock BPM/QUANTIZE popup, LS_L_250_2 f_1_p0322_audioinputbpm): the tempo of LINE IN.
// result 70..<181 BPM in 0.1 steps, invalid ("- - -") after ~550 analysis frames without beats; nothing is saved.
// Ours: our own estimator, and only while the popup is open:
//   * audio thread: Detector::feed copies the block's (L+R)/2 into a lock-free ring (64 floats; nothing else);
//   * a low-priority worker thread (nice 10 on Linux, never an audio core's job) turns it into an onset envelope (3
//     bands, positive log-energy flux, hop 128 = 344.5 Hz), autocorrelates the last ~8 s every 250 ms, picks the beat
//     lag 70..181 BPM by a comb score (1 / 2 / 3 beats; near-ties go to the faster tempo), refines it on the 4- or 8-beat
//     lag (parabolic peak), rounds to 0.1 and publishes an atomic float (-1 = no tempo: silence or no clear beat for 3 s).
// CPU vs stock: stock analyses every block for the whole session on the audio core; ours costs the audio thread one
// 64-float copy per block, and only while BPM/QUANTIZE is open; the analysis is off the audio cores.
#pragma once
#include <JuceHeader.h>
#include "../../src/threads.h"   // [pretest] thread_role
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>
#if JUCE_LINUX
 #include <sys/resource.h>
 #include <sys/syscall.h>
 #include <unistd.h>
#endif

namespace abpm
{
constexpr double kRate = 44100.0;
constexpr int kHop = 128;
constexpr double kEnvRate = kRate / kHop;                 // 344.53 envelope frames per second
constexpr int kEnvLen = 4096;                             // ring of envelope frames (11.9 s)
constexpr int kWindow = 2756;                             // analysed: the last 8 s
constexpr double kMinBpm = 70.0, kMaxBpm = 181.0;

// Pure estimator (any one thread): feed mono samples, ask for the tempo.
class Estimator
{
public:
    void reset() { *this = Estimator(); }

    void push (const float* x, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float s = x[i];
            lp1 += 0.0213f * (s - lp1);                    // ~150 Hz one-pole: kick band
            lp2 += 0.2480f * (s - lp2);                    // ~2 kHz one-pole
            const float lo = lp1, mid = lp2 - lp1, hi = s - lp2;
            acc[0] += lo * lo; acc[1] += mid * mid; acc[2] += hi * hi;
            if (++inHop == kHop)
            {
                static const float w[3] = { 1.0f, 0.6f, 0.4f };
                float flux = 0.0f, lvl = 0.0f;
                for (int b = 0; b < 3; ++b)
                {
                    const float e = std::log (1e-7f + acc[b] / kHop);
                    const float d = e - prev[b];
                    if (d > 0.0f) flux += w[b] * d;
                    prev[b] = e; lvl += acc[b] / kHop; acc[b] = 0.0f;
                }
                env[(size_t) (frames % kEnvLen)] = flux;
                level[(size_t) (frames % kEnvLen)] = lvl;
                ++frames; inHop = 0;
            }
        }
    }

    // tempo of the last ~8 s, -1 when there is none (too little audio, silence, no clear periodicity)
    double estimate()
    {
        if (frames < (long) (kEnvRate * 4.0)) return -1.0;
        const int n = (int) std::min<long> (frames, kWindow);
        e.assign ((size_t) n, 0.0f);
        double mean = 0.0, lv = 0.0;
        for (int i = 0; i < n; ++i) { e[(size_t) i] = env[(size_t) ((frames - n + i) % kEnvLen)]; mean += e[(size_t) i]; lv += level[(size_t) ((frames - n + i) % kEnvLen)]; }
        mean /= n; lv /= n;
        if (lv < 1e-6) return -1.0;                                    // ~ -60 dBFS: silence
        for (auto& v : e) v = (float) (v - mean);
        acf.assign ((size_t) (n / 2), std::nan (""));
        const double a0 = ac (0);
        if (a0 <= 1e-12) return -1.0;
        const int lmin = (int) std::floor (60.0 * kEnvRate / kMaxBpm), lmax = (int) std::ceil (60.0 * kEnvRate / kMinBpm);
        double best = -1e9; int bl = -1;
        std::vector<double> sc ((size_t) (lmax + 2), -1e9);
        for (int l = lmin; l <= lmax; ++l)
        {
            if (3 * l + 1 >= n / 2) break;
            sc[(size_t) l] = (peakNear (l) + 0.5 * peakNear (2 * l) + 0.25 * peakNear (3 * l)) / a0;
            if (sc[(size_t) l] > best) { best = sc[(size_t) l]; bl = l; }
        }
        if (bl < 0 || best < 0.15) return -1.0;                        // no clear beat
        for (int l = lmin; l < bl; ++l)                                // a near-tie at a faster tempo wins (x2 ambiguity)
            if (sc[(size_t) l] > 0.9 * best && std::abs (2.0 * l - bl) <= 2.0 && isPeak (l)) { bl = l; break; }
        // refine on the k-beat lag (more lag samples per BPM)
        int k = 8;
        while (k > 1 && k * bl + 3 >= n / 2) k /= 2;
        double lag = bl;
        {
            const int c = k * bl, r = std::max (2, k * 2);
            int pk = c; double pv = -1e30;
            for (int l = c - r; l <= c + r; ++l) if (l > 0 && l + 1 < n / 2 && ac (l) > pv) { pv = ac (l); pk = l; }
            const double y0 = ac (pk - 1), y1 = ac (pk), y2 = ac (pk + 1), den = y0 - 2.0 * y1 + y2;
            const double off = den < 0.0 ? 0.5 * (y0 - y2) / den : 0.0;
            lag = (pk + juce::jlimit (-0.5, 0.5, off)) / k;
        }
        const double bpm = std::round (600.0 * kEnvRate / lag) / 10.0;
        return bpm >= kMinBpm && bpm < kMaxBpm ? bpm : -1.0;
    }

private:
    float lp1 = 0.0f, lp2 = 0.0f, acc[3] {}, prev[3] {};
    int inHop = 0;
    long frames = 0;
    float env[kEnvLen] {}, level[kEnvLen] {};
    std::vector<float> e;
    std::vector<double> acf;

    double ac (int l)
    {
        if (l < 0 || l >= (int) acf.size()) return 0.0;
        double& v = acf[(size_t) l];
        if (! std::isnan (v)) return v;
        double s = 0.0;
        const int n = (int) e.size();
        for (int i = l; i < n; ++i) s += (double) e[(size_t) i] * e[(size_t) (i - l)];
        return v = s * n / (n - l);                                    // unbiased: long lags not penalised
    }
    double peakNear (int l) { double m = ac (l); for (int d = -1; d <= 1; d += 2) m = std::max (m, ac (l + d)); return m; }
    bool isPeak (int l) { const double v = peakNear (l); return v >= peakNear (l - 2) && v >= peakNear (l + 2); }
};

// The feed (audio thread) + the worker. One per app (instance()); active only while the popup shows it.
class Detector : private juce::Thread
{
public:
    static Detector& instance() { static Detector d; return d; }

    // audio thread: this block of LINE IN (no allocation / lock; drops samples when the worker lags behind)
    void feed (const float* l, const float* r, int n)
    {
        if (! active.load (std::memory_order_relaxed)) return;
        uint32_t h = head.load (std::memory_order_relaxed);
        const uint32_t t = tail.load (std::memory_order_acquire);
        for (int i = 0; i < n && h - t < (uint32_t) kRing; ++i, ++h) ring[h & (kRing - 1)] = 0.5f * (l[i] + r[i]);
        head.store (h, std::memory_order_release);
    }

    // UI thread: the popup opened / closed
    void setActive (bool on)
    {
        if (on == active.load()) return;
        if (on) { resetReq.store (true); bpm.store (-1.0f); if (! isThreadRunning()) startThread (juce::Thread::Priority::low); }
        active.store (on);
        if (on) notify();
    }
    float detected() const { return bpm.load(); }                      // -1 = "- - -"

private:
    static constexpr int kRing = 1 << 15;
    float ring[kRing] {};
    std::atomic<uint32_t> head { 0 }, tail { 0 };
    std::atomic<bool> active { false }, resetReq { false };
    std::atomic<float> bpm { -1.0f };
    Estimator est;
    float chunk[1024] {};

    Detector() : juce::Thread ("sp16 audio bpm") {}
    ~Detector() override { stopThread (500); }

    void run() override
    {
        thread_role ("worker");   // [pretest] role map (default nice 10, cores 0,3); was: setpriority nice 10
        double nextEst = 0.0, lastValid = -1e9;
        while (! threadShouldExit())
        {
            if (! active.load()) { wait (200); continue; }
            if (resetReq.exchange (false)) { est.reset(); tail.store (head.load()); nextEst = 0.0; lastValid = -1e9; }
            uint32_t t = tail.load (std::memory_order_relaxed);
            const uint32_t h = head.load (std::memory_order_acquire);
            while (t != h)
            {
                int k = 0;
                for (; k < 1024 && t != h; ++k, ++t) chunk[k] = ring[t & (kRing - 1)];
                est.push (chunk, k);
            }
            tail.store (t, std::memory_order_release);
            const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
            if (now >= nextEst)
            {
                nextEst = now + 0.25;
                const double b = est.estimate();
                if (b > 0.0) { bpm.store ((float) b); lastValid = now; }
                else if (now - lastValid > 3.0) bpm.store (-1.0f);           // ~ stock's invalid after ~550 frames
            }
            wait (20);
        }
    }
};
} // namespace abpm
