// SPDX-License-Identifier: MIT
// CLOUDS on the Mac: (1) clouds_dsp.h against the unmodified upstream GranularProcessor, at the module's 32 kHz, block, buffer size and
// random numbers, so grain for grain; (2) at 44.1 kHz against it as statistics: level, spectrum, grain count, stereo, how long the room
// rings; (3) speed. Built twice by tools/clouds_test.sh: upstream as it is, and with float reverb lines (a one-word change made in the
// build folder) to tell the 12-bit rounding from real differences.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <vector>
#define private public
#include "clouds/dsp/granular_processor.h"
#undef private
#include "clouds/resources.h"
static float grainSize (float x) { return stmlib::Interpolate (clouds::lut_grain_size, x, 256.0f); }
#define CL_GRAIN(x) grainSize (x)
#define CL_PITCH(x) stmlib::SemitonesToRatio (x)
#include "../clouds_dsp.h"
using V = std::vector<float>;
static void source (V& L, V& R, double fs, int kind)
{
    std::mt19937 rg (3); std::normal_distribution<float> nd;
    for (size_t i = 0; i < L.size(); ++i)
    {
        const double t = i / fs; float l, r;
        if (kind == 0) { const double b = std::fmod (t, .5), s = std::fmod (t + .25, .5); const float k = (float) (.5 * std::sin (2 * M_PI * 55 * b) * std::exp (-b * 9)), sn = (float) (.12 * nd (rg) * std::exp (-s * 18)); l = k + sn; r = k + .7f * sn; }
        else { static const double f[4] = { 220, 277.18, 329.63, 440 }; const int q = (int) (t * 2) % 4; const double b = std::fmod (t, .5); l = r = 0; for (int h = 1; h < 6; ++h) { const float a = (float) (.3 / h * std::exp (-b * 4)); l += a * (float) std::sin (2 * M_PI * f[q] * h * t); r += a * (float) std::sin (2 * M_PI * f[q] * h * t + h); } }
        L[i] = std::round (l * 32768) / 32768; R[i] = std::round (r * 32768) / 32768;
    }
}
struct Case { const char* n; float pos, size, pitch, dens, tex, spread, fb, rev; int freeze; int kind; };       // freeze: 0 never, 1 from 2 s to 4 s
static clouds::GranularProcessor G; static uint8_t big[260000], sm[65536 - 128];
static void refStart() { std::memset ((void*) &G, 0, sizeof G); G.Init (big, sizeof big, sm, sizeof sm); G.set_quality (0); G.set_playback_mode (clouds::PLAYBACK_MODE_GRANULAR); std::memset ((void*) G.mutable_parameters(), 0, sizeof (clouds::Parameters)); G.Prepare(); }
static void ref (const Case& c, const V& L, const V& R, V& oL, V& oR, double fs)
{
    refStart(); auto* p = G.mutable_parameters(); p->position = c.pos; p->size = c.size; p->pitch = c.pitch; p->density = c.dens; p->texture = c.tex; p->stereo_spread = c.spread; p->feedback = c.fb; p->reverb = c.rev; p->dry_wet = 1;
    for (size_t i = 0; i + 32 <= L.size(); i += 32)
    {
        clouds::ShortFrame in[32], out[32]; for (int k = 0; k < 32; ++k) { in[k].l = (short) std::lround (L[i + k] * 32768); in[k].r = (short) std::lround (R[i + k] * 32768); }
        p->freeze = c.freeze && i / fs >= 2 && i / fs < 4; G.Process (in, out, 32); G.Prepare(); for (int k = 0; k < 32; ++k) { oL[i + k] = G.out_[k].l; oR[i + k] = G.out_[k].r; }
    }
}
static cl::Set setOf (const Case& c)
{
    cl::Set q; const bool even = c.dens < 0.5f; const float ov = c.dens >= 0.53f ? (c.dens - 0.53f) * 2.12f : c.dens <= 0.47f ? (0.47f - c.dens) * 2.12f : 0;
    q.s = { c.pos, c.size, ov, c.tex < 0.75f ? c.tex * 1.333f : 1.0f, c.spread, even, CL_PITCH (c.pitch) }; q.feedback = c.fb; q.reverb = c.rev; q.diffusion = c.tex > 0.75f ? (c.tex - 0.75f) * 4 : 0; return q;
}
static void ours (const Case& c, const V& L, const V& R, V& oL, V& oR, double fs, bool module, double* grains = nullptr)
{
    static std::unique_ptr<cl::Cloud> P (new cl::Cloud); std::memset ((void*) P.get(), 0, sizeof (cl::Cloud)); auto& C = *P; C.start ((float) fs, 0x21);
    const cl::Set q = setOf (c); C.gate = 1; C.fb = q.feedback; C.amtD = q.diffusion; C.amtR = std::min (1.0f, q.reverb * 0.95f);
    if (module) { C.mem.size = C.mem.filled = G.buffer_16_[0].size(); C.mem.silent = 0; C.player.asModule = true; C.player.phasor = 0; C.mem.fade = 256; }
    double ng = 0; size_t nb = 0; for (size_t i = 0; i + 32 <= L.size(); i += 32) { C.process (&L[i], &R[i], &oL[i], &oR[i], 32, q, c.freeze && i / fs >= 2 && i / fs < 4, true); ng += C.player.live; ++nb; } if (grains) *grains = ng / (double) nb;
}
static double rms (const V& a, size_t f, size_t t) { double s = 0; for (size_t i = f; i < t; ++i) s += a[i] * a[i]; return std::sqrt (s / (double) (t - f) + 1e-30); }
static double db (double x) { return 20 * std::log10 (x + 1e-15); }
static std::vector<double> bands (const V& x, double fs)                 // octave bands, dB
{
    std::vector<double> o; for (double f = 62.5; f < 12000; f *= 2) { double a1, b0, b2, a2, y1 = 0, y2 = 0, x1 = 0, x2 = 0, s = 0; const double w = 2 * M_PI * f / fs, al = std::sin (w) / (2 * 1.414), a0 = 1 + al; b0 = al / a0; b2 = -b0; a1 = -2 * std::cos (w) / a0; a2 = (1 - al) / a0; for (float v : x) { const double y = b0 * v + b2 * x2 - a1 * y1 - a2 * y2; x2 = x1; x1 = v; y2 = y1; y1 = y; s += y * y; } o.push_back (10 * std::log10 (s / (double) x.size() + 1e-20)); } return o;
}
int main (int argc, char** argv)
{
    const bool plain = argc > 1; int bad = 0; const double fs = 32000;
    static const Case cs[] = {
        { "sketch: frozen break", .12f, .55f, 0, .80f, .72f, .7f, .25f, .15f, 1, 0 }, { "sketch: octave clouds", .35f, .7f, 12, .78f, .80f, .9f, .45f, .60f, 0, 1 },
        { "even grains", .2f, .4f, 0, .2f, .6f, 0, 0, 0, 0, 1 }, { "even, a fifth up", .2f, .4f, 7, .1f, .6f, .5f, 0, 0, 0, 1 }, { "two octaves down", .5f, .8f, -24, .9f, .5f, .3f, 0, 0, 0, 1 },
        { "two octaves up", .5f, .9f, 24, .9f, .7f, .3f, 0, 0, 0, 1 }, { "hard edges", .1f, .1f, 0, .85f, .0f, .5f, 0, 0, 0, 0 }, { "full, everything on", .3f, .5f, 5, 1.0f, 1.0f, 1.0f, .6f, .7f, 1, 1 },
        { "room only", .0f, .3f, 0, .7f, .6f, 0, 0, 1.0f, 0, 0 }, { "diffuser only", .1f, .5f, 0, .75f, 1.0f, .5f, 0, 0, 0, 1 }, { "as measured on the A9", .2f, .6f, 0, 1.0f, .75f, .7f, .3f, .5f, 0, 1 }, { "feedback", .3f, .5f, 0, .7f, .7f, .5f, .8f, 0, 1, 1 } };
    std::printf ("1. against %s, 32 kHz, the same random numbers, 6 s each: the difference below the cloud\n", plain ? "the original with float reverb lines" : "the unmodified original (12-bit reverb lines)");
    for (const auto& c : cs)
    {
        V L ((size_t) (6 * fs)), R (L.size()), a (L), b (L), x (L), y (L); source (L, R, fs, c.kind); stmlib::Random::Seed (0x21); ref (c, L, R, a, b, fs); ours (c, L, R, x, y, fs, true);
        V d (L.size() * 2); for (size_t i = 0; i < L.size(); ++i) { d[2 * i] = a[i] - x[i]; d[2 * i + 1] = b[i] - y[i]; } const double lv = db (rms (a, 0, a.size())), e = db (rms (d, 0, d.size())) - lv; std::printf ("   %-24s %7.1f dB   (cloud at %.1f dBFS)\n", c.n, e, lv); if (e > (plain ? -40 : -30)) { ++bad; std::printf ("   ^ too much\n"); }
    }
    if (plain) { std::printf (bad ? "%d too far off\n" : "ok\n", bad); return bad != 0; }
    std::printf ("2. as it runs in EMBER16 (44.1 kHz, 2 s of memory, round windows) against the original, 40 s, other random numbers\n");
    for (const auto& c : cs)
    {
        Case k = c; k.freeze = 0; V L ((size_t) (40 * fs)), R (L.size()), a (L), b (L); source (L, R, fs, c.kind); stmlib::Random::Seed (77); ref (k, L, R, a, b, fs);
        V La ((size_t) (40 * 44100.0)), Ra (La.size()), x (La), y (La); source (La, Ra, 44100, c.kind); double g = 0; ours (k, La, Ra, x, y, 44100, false, &g);
        const auto p = bands (a, fs), q = bands (x, 44100); double w = 0; for (size_t i = 0; i < p.size(); ++i) if (p[i] > db (rms (a, 0, a.size())) - 35) w = std::fmax (w, std::fabs (p[i] - q[i]));
        const auto side = [] (const V& l, const V& r) { double s = 0, m = 0; for (size_t i = 0; i < l.size(); ++i) { s += (l[i] - r[i]) * (l[i] - r[i]); m += (l[i] + r[i]) * (l[i] + r[i]); } return 10 * std::log10 (s / m + 1e-9); };
        std::printf ("   %-24s level %+.1f dB, octave bands within %.1f dB, side/mid %.1f against %.1f dB, %.1f grains\n", c.n, db (rms (x, 0, x.size())) - db (rms (a, 0, a.size())), w, side (x, y), side (a, b), g);
    }
    std::printf ("3. speed, percent of this Mac's core (best of 5): the original at 32 kHz, here at 44.1 kHz\n");
    for (const auto& c : cs)
    {
        double t[2] = { 1e9, 1e9 }; for (int z = 0; z < 5; ++z) for (int o = 0; o < 2; ++o) { const double f = o ? 44100 : 32000; V L ((size_t) (6 * f)), R (L.size()), x (L), y (L); source (L, R, f, c.kind); const auto t0 = std::chrono::steady_clock::now(); if (o) ours (c, L, R, x, y, f, false); else ref (c, L, R, x, y, f); t[o] = std::min (t[o], std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / 6 * 100); }
        std::printf ("   %-24s %.3f, %.3f  (%.1f x)\n", c.n, t[0], t[1], t[0] / t[1]);
    }
    std::printf (bad ? "%d too far off\n" : "ok\n", bad); return bad != 0;
}
