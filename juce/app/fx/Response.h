// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxvis] Frequency-response pictures for the FX page (UI thread only; nothing here runs on the audio thread).
// Each function designs the same sections the effect's DSP designs from the stored integers (same helpers: stock
// Biquad::design / freqOf / stepIndex, our dsp::Svf::design) and evaluates them exactly at the given frequencies
// (digital transfer function, complex sums where the effect mixes dry and filtered signal). Glides are not shown:
// the picture is the settled response of the current values.
#pragma once
#include <cmath>
#include <complex>
#include "FxDsp.h"
#include "stock/StockFx.h"

namespace fx { namespace resp {
using C = std::complex<double>;
constexpr double kFs = 44100.0;                  // the unit's rate (the DSP clamps to 0.49 / 0.45 fs the same way)

inline C biquad (const stock::Biquad& b, double hz, double fs = kFs)
{
    const double w = 2.0 * 3.14159265358979323846 * hz / fs;
    const C z1 = std::polar (1.0, -w), z2 = z1 * z1;
    return ((double) b.b0 + (double) b.b1 * z1 + (double) b.b2 * z2) / (1.0 + (double) b.a1 * z1 + (double) b.a2 * z2);
}

// Simper SVF (fx/FxDsp.h): out = m0 x + m1 band + m2 low, band = S / (S^2 + k S + 1), low = 1 / (..), S = j tan(pi f / fs) / g
// (the trapezoidal SVF is the bilinear image of that prototype, so this is its exact digital response)
inline C svf (const dsp::Svf& f, double hz, double fs = kFs)
{
    if (! f.on) return 1.0;
    const double a1 = f.a1, a2 = f.a2, g = a2 / a1, k = (1.0 / a1 - 1.0 - g * g) / g;
    const C S (0.0, std::tan (3.14159265358979323846 * std::fmin (hz, 0.499 * fs) / fs) / g);
    const C D = S * S + k * S + 1.0;
    return (double) f.m0 + ((double) f.m1 * S + (double) f.m2) / D;
}

inline float db (C h) { return (float) (20.0 * std::log10 (std::fmax (std::abs (h), 1.0e-6))); }

// ---- stock 2BAND EQ (stock/Filters.h Eq2BandUnit::step, settled) ----
inline bool eq2Band (const int* v, const float* hz, float* out, int n)
{
    const auto& ty = stock::kEq2BandType;
    static const stock::Biquad::Type T[5] = { stock::Biquad::LowShelf, stock::Biquad::HighShelf, stock::Biquad::Peak, stock::Biquad::LowPass, stock::Biquad::HighPass };
    stock::Biquad s[2][2];
    bool two[2];
    for (int b = 0; b < 2; ++b)
    {
        const int o = b * 3;
        const float f = stock::freqOf (stock::normOf (ty.params[o], v[o]));
        const float g = (float) stock::stepIndex (stock::normOf (ty.params[o + 1], v[o + 1]), -30, 16);
        const float q = 0.1f * stock::stepIndex (stock::normOf (ty.params[o + 2], v[o + 2]), 1, 101);
        const auto t = T[std::clamp (v[6 + b], 0, 4)];
        two[b] = t == stock::Biquad::LowPass || t == stock::Biquad::HighPass;
        s[b][0].design (t, f, q, g, (float) kFs);
        if (two[b]) s[b][1].design (t, f, 0.7071f, 0, (float) kFs);
    }
    for (int i = 0; i < n; ++i)
    {
        C h = 1.0;
        for (int b = 0; b < 2; ++b) { h *= biquad (s[b][0], hz[i]); if (two[b]) h *= biquad (s[b][1], hz[i]); }
        out[i] = db (h);
    }
    return true;
}

// ---- stock FILTER (MultiModeFilterUnit::control + the GAIN / MIX crossfade, settled) ----
inline bool multiModeFilter (const int* v, const float* hz, float* out, int n)
{
    const auto& ty = stock::kMultiModeFilterType;
    auto nrm = [&] (int k) { return stock::normOf (ty.params[k], v[k]); };
    const int type = v[6], mode = type >= 0 && type <= 2 ? type : -1, stages = v[7] == 1 ? 1 : 2;
    const float f = stock::freqOf (stock::stepIndex (nrm (0), 0, 1001) / 1000.0f), q = 0.1f * stock::stepIndex (nrm (2), 2, 101);
    const double gain = std::pow (10.0, stock::stepIndex (nrm (1), -30, 16) / 20.0), w = nrm (5);
    static const stock::Biquad::Type T[3] = { stock::Biquad::LowPass, stock::Biquad::HighPass, stock::Biquad::BandPass };
    stock::Biquad a, b;
    if (mode >= 0)
    {
        if (stages == 1) a.design (T[mode], f, q, 0, (float) kFs);
        else { a.design (T[mode], f, mode == 2 ? q : 0.5412f, 0, (float) kFs); b.design (T[mode], f, mode == 2 ? q : q * 1.8478f, 0, (float) kFs); }
    }
    for (int i = 0; i < n; ++i)
    {
        C h = 1.0;
        if (mode >= 0) { h = biquad (a, hz[i]); if (stages == 2) h *= biquad (b, hz[i]); }
        out[i] = db ((1.0 - w) + w * gain * h);
    }
    return true;
}

// ---- stock LO-FI: its filter with the preamp stage's small-signal level and the MIX crossfade (the crusher, clip and
// sample-and-hold are not linear: not shown); FILTER TYPE OFF = no picture ----
inline bool loFiFilter (const int* v, const float* hz, float* out, int n)
{
    const auto& ty = stock::kLoFiType;
    const int type = v[6];
    if (type < 0 || type > 2) return false;
    static const stock::Biquad::Type T[3] = { stock::Biquad::LowPass, stock::Biquad::HighPass, stock::Biquad::BandPass };
    stock::Biquad f;
    f.design (T[type], stock::freqOf (stock::stepIndex (stock::normOf (ty.params[3], v[3]), 0, 1001) / 1000.0f),
              0.1f * stock::stepIndex (stock::normOf (ty.params[4], v[4]), 2, 101), 0, (float) kFs);
    const double g = std::pow (10.0, stock::stepIndex (stock::normOf (ty.params[0], v[0]), 0, 43) / 20.0);
    const double lvl = (0.2 * g + 1.0) * (2.0 / 3.0), w = stock::normOf (ty.params[5], v[5]);   // LoFiUnit::process
    for (int i = 0; i < n; ++i) out[i] = db ((1.0 - w) + w * lvl * biquad (f, hz[i]));
    return true;
}
}}
