// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [normalize] SAMPLING/EDIT NORMALIZE + AUTO NORMALIZE (ours; stock 1.60 has neither). Plain C++ (no JUCE), so
// tools/normalize_test.cpp runs it on the Mac; the pages (juce/app/pages/SamplingPages.h) and SAMPLE TOOLS use it.
//  - Peak based: ONE gain for every channel (the stereo balance stays), from the largest |x| of the part, computed in
//    double; the scaled values are clamped to +-target so float rounding can never overshoot it. No dither: the WAV
//    writer (JUCE writeFromFloatArrays) only rounds and clamps at +-1.0, and every target is <= 0 dBFS.
//  - A part [a, b) only: the gain applies inside it, nothing outside changes. No edge ramp: SAVE CHANGES keeps the
//    selection only, so a ramp would fade the head / tail of what is kept.
//  - Pure silence (peak 0) is left untouched ("SILENT"); a peak below kQuietDb is left untouched too ("TOO QUIET": the
//    gain would only raise noise; the floor is the recorder's own level floor, smp::blockLevelDb's 1e-4).
//  - Targets 0 / -0.3 / -1 / -3 dBFS, default -1 (headroom for inter-sample peaks and the track FX).
//  - AUTO NORMALIZE (new takes): OFF / RESAMPLE ONLY (default) / ALL TAKES, applied right after a take ends.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace norm
{
constexpr int kTargets = 4;
constexpr double kTargetDb[kTargets] = { 0.0, -0.3, -1.0, -3.0 };
constexpr int kDefaultTarget = 2;                       // -1 dBFS
constexpr double kQuietDb = -80.0;                      // below: TOO QUIET (smp::blockLevelDb's floor, 1e-4)
enum AutoMode { AutoOff = 0, AutoResample = 1, AutoAll = 2 };
constexpr int kDefaultAuto = AutoResample;

inline int clampTarget (int i) { return i < 0 || i >= kTargets ? kDefaultTarget : i; }
inline double targetDb (int i) { return kTargetDb[clampTarget (i)]; }
inline double targetGain (int i) { return std::pow (10.0, targetDb (i) / 20.0); }
inline const char* targetName (int i)
{
    static const char* const n[kTargets] = { "0 dBFS", "-0.3 dBFS", "-1 dBFS", "-3 dBFS" };
    return n[clampTarget (i)];
}
inline int targetFromName (const char* s)               // settings file; unknown / missing = the default
{
    for (int i = 0; i < kTargets; ++i) if (s != nullptr && ! std::strcmp (s, targetName (i))) return i;
    return kDefaultTarget;
}
inline const char* autoName (int m) { return m == AutoOff ? "OFF" : m == AutoAll ? "ALL TAKES" : "RESAMPLE ONLY"; }
inline int autoFromName (const char* s)                 // unknown / missing = RESAMPLE ONLY
{
    if (s != nullptr && ! std::strcmp (s, "OFF")) return AutoOff;
    if (s != nullptr && ! std::strcmp (s, "ALL TAKES")) return AutoAll;
    return AutoResample;
}
// does AUTO NORMALIZE act on a new take? resample = the take was recorded from RSMPL (the main mix)
inline bool autoApplies (int mode, bool resample) { return mode == AutoAll || (mode == AutoResample && resample); }

// "+29.4 dB", "-0.6 dB", "0.0 dB" (a sign only on non-zero values, never "+0.0")
inline std::string dbText (double db)
{
    char b[32];
    const double r = std::round (db * 10.0) / 10.0;
    if (r == 0.0) return "0.0 dB";
    std::snprintf (b, sizeof b, "%+.1f dB", r);
    return b;
}
inline std::string peakText (double peak)               // "-30.4 dBFS", "-INF dBFS"
{
    if (peak <= 0.0) return "-INF dBFS";
    char b[32];
    std::snprintf (b, sizeof b, "%.1f dBFS", 20.0 * std::log10 (peak));
    return b;
}

// largest |x| over channels [0, nch) and frames [a, b)
inline double peakOf (const float* const* ch, int nch, int64_t a, int64_t b)
{
    double pk = 0.0;
    for (int c = 0; c < nch; ++c)
    {
        if (ch[c] == nullptr || (c > 0 && ch[c] == ch[c - 1])) continue;   // mono seen as stereo: one pass
        const float* d = ch[c];
        float m = 0.0f;
        for (int64_t i = a; i < b; ++i) { const float v = std::fabs (d[i]); if (v > m) m = v; }
        pk = std::max (pk, (double) m);
    }
    return pk;
}

enum Kind { Done = 0, Silent = 1, TooQuiet = 2 };
struct Plan
{
    Kind kind = Silent;
    double peak = 0.0, gain = 1.0, gainDb = 0.0, target = 1.0;
    bool ok() const { return kind == Done; }
    const char* why() const { return kind == Silent ? "SILENT" : kind == TooQuiet ? "TOO QUIET" : ""; }
};
// the gain that takes `peak` to target index `t`
inline Plan plan (double peak, int t)
{
    Plan p;
    p.peak = peak; p.target = targetGain (t);
    if (! (peak > 0.0)) { p.kind = Silent; return p; }
    if (20.0 * std::log10 (peak) < kQuietDb) { p.kind = TooQuiet; return p; }
    p.kind = Done;
    p.gain = p.target / peak;
    p.gainDb = 20.0 * std::log10 (p.gain);
    return p;
}

// x * gain for frames [a, b) of every channel (in place), clamped to +-lim
inline void apply (float* const* ch, int nch, int64_t a, int64_t b, double gain, double lim)
{
    const float hi = (float) lim;
    for (int c = 0; c < nch; ++c)
    {
        if (ch[c] == nullptr || (c > 0 && ch[c] == ch[c - 1])) continue;   // mono seen as stereo: once
        float* d = ch[c];
        for (int64_t i = a; i < b; ++i)
        {
            float v = (float) ((double) d[i] * gain);
            if (v > hi) v = hi; else if (v < -hi) v = -hi;
            d[i] = v;
        }
    }
}

// one step: plan from the part's peak, then apply when it is Done. The result says what happened.
inline Plan normalize (float* const* ch, int nch, int64_t a, int64_t b, int t)
{
    a = std::max<int64_t> (0, a);
    Plan p = plan (b > a ? peakOf (ch, nch, a, b) : 0.0, t);
    if (p.ok()) apply (ch, nch, a, b, p.gain, p.target);
    return p;
}
}
