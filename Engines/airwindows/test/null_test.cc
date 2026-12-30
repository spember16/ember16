// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// Null test: aw_dsp.h against the UNMODIFIED upstream sources (upstream/, compiled by upstream_one.cc with the test shim).
//   double port - upstream (64-bit path): a porting mistake shows here; must be at rounding level
//   shipped port (float; BassKit double) - upstream (its 32-bit path): what single precision costs. Residual RMS relative to the
//   output's RMS, dB, the worst of all settings, over 8 s of drums + chords + noise bursts + silence, stereo.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <random>
#include <vector>
#include "audioeffectx.h"
#include "../aw_dsp.h"
#include "../../../lib/dsp/e16_denormal.h"
#define UP(n) AudioEffect* createUpstream##n (audioMasterCallback); void seedUpstream##n (AudioEffect*, uint32_t, uint32_t);
UP (Air4) UP (DeBess) UP (Acceleration2) UP (BassKit) UP (Gatelope) UP (Galactic)
static int fails = 0;
static const int N = 8 * 44100;
struct St { std::vector<double> L, R; };
// gap: a second of digital silence (upstream puts noise there, the port does not) instead of a -96 dBFS noise floor
static double level = 1;                          // of the source
static St source (bool gap)
{
    St s { std::vector<double> (N), std::vector<double> (N) }; std::mt19937 rg (11); std::normal_distribution<double> nd;
    for (int i = 0; i < N; ++i)
    {
        const double t = i / 44100.0, b = std::fmod (t, 0.5), h = std::fmod (t, 0.125);
        double kick = .6 * std::sin (2 * M_PI * (50 * b + 6 * (1 - std::exp (-b * 30)))) * std::exp (-b * 9);
        double hat = .12 * nd (rg) * std::exp (-h * 60), sn = std::fmod (t + .25, 1.0) < .2 ? .15 * nd (rg) * std::exp (-std::fmod (t + .25, 1.0) * 20) : 0;
        double ch = 0; for (double f : { 110., 220., 277.2, 329.6, 1318.5 }) ch += .05 * std::sin (2 * M_PI * f * t);
        if (t > 5.5 && t < 6.5) kick = hat = sn = ch = 0;
        if (! gap) ch += 1.6e-5 * nd (rg);
        s.L[i] = (float) (level * (kick + hat + sn + ch)); s.R[i] = (float) (level * (kick + .6 * hat + sn + ch * .7));
    }
    return s;
}
static double rmsOf (const St& a) { double e = 0; for (int i = 0; i < N; ++i) e += a.L[i] * a.L[i] + a.R[i] * a.R[i]; return std::sqrt (e / (2.0 * N)); }
static double resid (const St& a, const St& b, double& peak)
{
    double e = 0; peak = 0;
    for (int i = 0; i < N; ++i) { const double x = a.L[i] - b.L[i], y = a.R[i] - b.R[i]; e += x * x + y * y; peak = std::max (peak, std::max (std::fabs (x), std::fabs (y))); }
    return std::sqrt (e / (2.0 * N));
}
static double dB (double x) { return 20 * std::log10 (std::max (x, 1e-20)); }
static St upstream (AudioEffect* e, const std::vector<float>& p, const St& in, bool dbl)
{
    for (size_t k = 0; k < p.size(); ++k) e->setParameter ((int) k, p[k]);
    St o = in;
    for (int i = 0; i < N; i += 64)
    {
        const int n = std::min (64, N - i);
        if (dbl) { double* io[2] = { &o.L[i], &o.R[i] }; e->processDoubleReplacing (io, io, n); }
        else { float l[64], r[64]; for (int j = 0; j < n; ++j) { l[j] = (float) o.L[i + j]; r[j] = (float) o.R[i + j]; } float* io[2] = { l, r }; e->processReplacing (io, io, n); for (int j = 0; j < n; ++j) { o.L[i + j] = l[j]; o.R[i + j] = r[j]; } }
    }
    delete e;
    return o;
}
template <class E> static St port (const std::function<void (E&)>& set, const St& in, uint32_t seed)
{
    std::unique_ptr<E> e (new E); e->init (44100); set (*e); e->reset(); (void) seed;
    St o = in;
    for (int i = 0; i < N; i += 64)
    {
        const int n = std::min (64, N - i); float l[64], r[64];
        for (int j = 0; j < n; ++j) { l[j] = (float) o.L[i + j]; r[j] = (float) o.R[i + j]; }
        e->process (l, r, n);
        for (int j = 0; j < n; ++j) { o.L[i + j] = l[j]; o.R[i + j] = r[j]; }
    }
    return o;
}
// FREEZE VERB's fixed makeup gain is part of the port: the reference is upstream run fully wet, times that gain, mixed with the
// dry sound by upstream's own law. (Its ceiling starts at -3 dBFS wet; the source is 20 dB lower here to stay under that.)
static double wetGain = 0;                        // 0 = compare as is
static St reference (AudioEffect* e, std::vector<float> p, const St& in, bool dbl)
{
    if (wetGain == 0) return upstream (e, p, in, dbl);
    const double w = 1.0 - std::pow (1.0 - (double) p[4], 3); p[4] = 1;
    St o = upstream (e, p, in, dbl);
    for (int i = 0; i < N; ++i) { o.L[i] = o.L[i] * wetGain * w + in.L[i] * (1 - w); o.R[i] = o.R[i] * wetGain * w + in.R[i] * (1 - w); }
    return o;
}
using Params = std::vector<std::vector<float>>;
// limD / limF: the most residual allowed for the double / float port, dB relative to the output
template <template <class> class E, class Ship = float, class Set>
static void test (const char* name, AudioEffect* (*mk) (audioMasterCallback), void (*seed) (AudioEffect*, uint32_t, uint32_t), uint32_t sd, const Params& ps, Set set, double limD, double limF)
{
    const St in = source (false), inGap = source (true);
    double worstD = -400, worstF = -400, pkF = -400; int at = 0, k = 0;
    for (auto& p : ps)
    {
        auto ref = [&] (bool dbl) { AudioEffect* e = mk (nullptr); seed (e, sd, sd ^ 0x55555u); return reference (e, p, in, dbl); };
        const St u64 = ref (true), u32 = ref (false);
        double pg; AudioEffect* eg = mk (nullptr); seed (eg, sd, sd ^ 0x55555u);
        const St ug = reference (eg, p, inGap, false), fg = port<E<Ship>> ([&] (E<Ship>& e) { set (e, p); }, inGap, sd);
        const double rg = dB (resid (fg, ug, pg) / rmsOf (ug));
        const St d = port<E<double>> ([&] (E<double>& e) { set (e, p); }, in, sd), f = port<E<Ship>> ([&] (E<Ship>& e) { set (e, p); }, in, sd);
        if (std::getenv ("AW_WHERE")) { int c = 0; for (int i = 0; i < N && c < 12; ++i) if (std::fabs (d.L[i] - u64.L[i]) > 1e-5) { std::printf ("      %d (%.4f s) in %.7f ours %.7f upstream %.7f\n", i, i / 44100.0, in.L[i], d.L[i], u64.L[i]); ++c; } }
        double pk; const double lv = rmsOf (u32);
        const double rd = dB (resid (d, u64, pk) / lv), rf = dB (resid (f, u32, pk) / lv);
        std::printf ("    %-14s", name); for (float v : p) std::printf (" %.2f", v); std::printf ("%*s out %6.1f dBFS   double %7.1f   shipped %7.1f dB   peak %7.1f dBFS   with digital silence in it %7.1f dB\n", (int) (6 - p.size()) * 5, "", dB (lv), rd, rf, dB (pk), rg);
        worstD = std::max (worstD, rd); if (rf > worstF) { worstF = rf; at = k; } pkF = std::max (pkF, dB (pk)); ++k;
    }
    const bool ok = worstD <= limD && worstF <= limF;
    if (! ok) ++fails;
    std::printf ("%s %-14s worst residual: double port %.1f dB, shipped port %.1f dB (setting %d), peak %.1f dBFS\n", ok ? "ok  " : "FAIL", name, worstD, worstF, at + 1, pkF);
}
int main()
{
    e16_set_ftz();
    test<aw::Air> ("Air4", createUpstreamAir4, seedUpstreamAir4, 0x12345, { { .7f, .5f, .52f, 1 }, { .6f, .45f, .7f, .5f }, { .3f, .6f, .3f, 1 }, { 1, .5f, .52f, 0 } },
        [] (auto& e, auto& p) { e.set (p[0], p[1], p[2], p[3], true); }, -135, -120);
    test<aw::DeEss> ("DeBess", createUpstreamDeBess, seedUpstreamDeBess, 0x12345, { { .5f, .2f, .25f, .25f, 0 }, { .7f, .5f, .1f, .4f, 0 }, { .9f, .03f, .1f, .1f, 0 }, { .6f, 1, .2f, .3f, 0 }, { .5f, .07f, .3f, .3f, 1 }, { .6f, .1f, .2f, .2f, 1 } },
        [] (auto& e, auto& p) { e.set (p[0], p[1], p[2], p[3], p[4] > .5f); }, -110, -100);
    test<aw::Accel> ("Acceleration2", createUpstreamAcceleration2, seedUpstreamAcceleration2, 0x12345, { { .32f, 1 }, { .6f, 1 }, { 1, .5f } },
        [] (auto& e, auto& p) { e.set (p[0], p[1], true); }, -135, -110);
    test<aw::Bass, double> ("BassKit", createUpstreamBassKit, seedUpstreamBassKit, 0x5EED1234u, { { .5f, .5f, .75f, .5f }, { .5f, .5f, .5f, .75f }, { 1, 1, .8f, .8f }, { .3f, 0, .9f, .9f } },
        [] (auto& e, auto& p) { e.set (p[0], p[1], p[2], p[3]); }, -120, -80);
    test<aw::Gate> ("Gatelope", createUpstreamGatelope, seedUpstreamGatelope, 0x12345, { { .3f, .5f, .5f, .2f, 1 }, { .4f, 0, 1, 0, 1 }, { .5f, .9f, .2f, .5f, 1 }, { .3f, .3f, .3f, .1f, .5f } },
        [] (auto& e, auto& p) { e.set (p[0], p[1], p[2], p[3], p[4]); }, -135, -110);
    wetGain = aw::Space<double>::makeup(); level = .1;
    test<aw::Space> ("Galactic", createUpstreamGalactic, seedUpstreamGalactic, 0x1F2E3D4Cu, { { .5f, .5f, .5f, 1, 1 }, { .1f, .8f, .3f, .7f, 1 }, { 1, 1, 1, .2f, .4f }, { .5f, .5f, 0, .5f, .5f } },
        [] (auto& e, auto& p) { e.set (p[0], p[1], p[2], p[3], p[4]); }, -120, -100);
    wetGain = 0; level = 1;
    std::printf (fails ? "%d FAILED\n" : "null test ok\n", fails);
    return fails != 0;
}
