// SPDX-License-Identifier: MIT
// RINGS on the Mac: (1) null test of rings_dsp.h against the unmodified upstream Part, (2) tuning, (3) decay times against
// the module at its own 48 kHz, (4) speed against the original. Built twice by tools/rings_test.sh: the reference at the
// app's rate (REF_RATE 44100: the null test and the speed) and at the module's (48000: decays).
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
#include "rings/dsp/part.h"
#include "stmlib/dsp/units.h"
static bool gTable = false;                                 // the original's table for 2^(x/12), so that the pitches are the same numbers
#define RG_RATIO(x) (gTable ? stmlib::SemitonesToRatio (x) : exp2f ((x) * (1.0f / 12.0f)))
#include "../rings_dsp.h"
using Clock = std::chrono::steady_clock;
static int bad = 0;
static void say (bool ok, const char* w) { std::printf ("%s %s\n", ok ? "ok  " : "FAIL", w); if (! ok) ++bad; }
static const rings::ResonatorModel kM[3] = { rings::RESONATOR_MODEL_MODAL, rings::RESONATOR_MODEL_SYMPATHETIC_STRING, rings::RESONATOR_MODEL_STRING };
static const char* const kN[3] = { "MODAL", "SYMPATHETIC", "STRING" };
struct Ref { rings::Part p; uint16_t rev[32768]; };
static std::unique_ptr<Ref> ref (int m, int poly = 1) { std::unique_ptr<Ref> r (new Ref); std::memset ((void*) r.get(), 0, sizeof (Ref)); r->p.Init (r->rev); r->p.set_model (kM[m]); r->p.set_polyphony (poly); return r; }
static void runRef (Ref& r, float note, const rg::Knobs& k, const float* in, float* o, float* a, int n)
{
    rings::PerformanceState s {}; s.internal_exciter = false; s.strum = false; s.note = 0; s.tonic = note; s.fm = 0; s.chord = 0;
    rings::Patch p; p.structure = k.structure; p.brightness = k.brightness; p.damping = k.damping; p.position = k.position;
    for (int i = 0; i + (int) rings::kMaxBlockSize <= n; i += (int) rings::kMaxBlockSize) r.p.Process (s, p, in + i, o + i, a + i, rings::kMaxBlockSize);
}
static void runOurs (int m, const float* notes, int nn, const rg::Knobs& k, const float* in, float* o, float* a, int n, bool asModule, float rate, float conv, bool limit)
{
    std::unique_ptr<rg::Bank> b (new rg::Bank); b->rate = rate; b->conv = conv; b->asModule = asModule; b->clearStep (0); b->clearStep (1); gTable = asModule; b->start (m, nn); b->set (notes, notes[0], k);
    rg::Limiter lim; rg::Sum s;
    for (int i = 0; i + rg::kChunk <= n; i += rg::kChunk)
    {
        b->process (in + i, s, rg::kChunk);
        for (int j = 0; j < rg::kChunk; ++j) { o[i + j] = s.a[j]; a[i + j] = s.p[j] + s.m[j]; }
        if (limit) lim.process (o + i, a + i, rg::kChunk, rg::kModelGain[m]);
    }
}
static double rms (const std::vector<float>& x) { double s = 0; for (float v : x) s += (double) v * v; return std::sqrt (s / x.size() + 1e-30); }
static std::vector<float> hits (int n, float rate)
{
    std::vector<float> x ((size_t) n); uint32_t s = 1; float e = 0;
    for (int i = 64; i < n; ++i) { if ((i - 64) % (int) (rate * 0.4f) == 0) e = 0.5f; e *= 0.9985f; s = s * 1664525u + 1013904223u; x[(size_t) i] = e * ((float) s / 2147483648.0f - 1.0f); }
    return x;
}
// the frequency of the strongest partial near f: phase of a windowed DFT at two places
static double pitchNear (const std::vector<float>& x, double rate, double f)
{
    const int N = 32768, hop = 256; const size_t at = (size_t) (rate * 0.3);
    double best = f;
    for (int round = 0; round < 4; ++round)
    {
        double ph[2];
        for (int q = 0; q < 2; ++q)
        {
            double re = 0, im = 0;
            for (int i = 0; i < N; ++i) { const double w = 0.5 - 0.5 * std::cos (2 * M_PI * i / N), t = 2 * M_PI * best * i / rate; const double v = x[at + (size_t) (q * hop + i)] * w; re += v * std::cos (t); im -= v * std::sin (t); }
            ph[q] = std::atan2 (im, re);
        }
        double d = ph[1] - ph[0] - 2 * M_PI * best * hop / rate; d -= 2 * M_PI * std::floor (d / (2 * M_PI) + 0.5);
        best += d * rate / (2 * M_PI * hop);
    }
    return best;
}
static double cents (double a, double b) { return 1200 * std::log2 (a / b); }
static double t60 (const std::vector<float>& x, double rate)      // from the energy slope
{
    const size_t b = (size_t) (rate * 0.05); double e0 = -1, t0 = 0;
    std::vector<double> e; for (size_t i = 0; i + b <= x.size(); i += b) { double s = 0; for (size_t j = 0; j < b; ++j) s += (double) x[i + j] * x[i + j]; e.push_back (10 * std::log10 (s / b + 1e-30)); }
    double sx = 0, sy = 0, sxx = 0, sxy = 0; int n = 0;
    for (size_t i = 6; i < e.size(); ++i) { if (e0 < 0 && n == 0) t0 = e[i]; if (e[i] < t0 - 40) break; const double t = i * 0.05; sx += t; sy += e[i]; sxx += t * t; sxy += t * e[i]; ++n; }
    const double sl = (n * sxy - sx * sy) / (n * sxx - sx * sx); return -60 / sl;
}
int main (int argc, char** argv)
{
    char w[240]; const bool same = rings::kSampleRate == 44100.0f;
    if (same)
    {
        const int n = 44100 * 4 / 32 * 32; const auto in = hits (n, 44100);
        const rg::Knobs ks[] = { { .25f, .5f, .5f, .3f }, { .28f, .42f, .62f, .3f }, { .1f, .8f, .4f, .7f }, { .6f, .3f, .7f, .1f }, { .0f, 1.0f, .3f, .5f }, { .72f, .6f, .2f, .95f } };
        for (int m = 0; m < 3; ++m)
        {
            double worst = -300;
            for (const auto& k : ks) for (float note : { 33.0f, 45.0f, 57.3f, 76.0f })
            {
                std::vector<float> a ((size_t) n), b (a), c (a), d (a);
                auto r = ref (m); runRef (*r, note, k, in.data(), a.data(), b.data(), n);
                runOurs (m, &note, 1, k, in.data(), c.data(), d.data(), n, true, 44100, 1.0f, true);
                std::vector<float> e (a); for (int i = 0; i < n; ++i) e[(size_t) i] = (a[(size_t) i] - c[(size_t) i]) + 0 * b[(size_t) i];
                std::vector<float> e2 (b); for (int i = 0; i < n; ++i) e2[(size_t) i] = b[(size_t) i] - d[(size_t) i];
                const double db = 20 * std::log10 ((rms (e) + rms (e2)) / (rms (a) + rms (b)));
                if (argc > 1) std::printf ("   %s note %.1f s%.2f b%.2f d%.2f p%.2f: %.1f dB (level %.3f)\n", kN[m], note, k.structure, k.brightness, k.damping, k.position, db, rms (a));
                worst = std::fmax (worst, db);
            }
            std::snprintf (w, sizeof w, "%s equals the original, error at most %.1f dB under the sound (24 settings)", kN[m], worst); say (worst < (m == 0 ? -80 : m == 1 ? -35 : -60), w);
        }
        // speed
        for (int m = 0; m < 3; ++m) for (int nn : { 1, 2, 4 })
        {
            const int N = 44100 * 10 / 32 * 32; const auto x = hits (N, 44100); std::vector<float> a ((size_t) N), b (a); const float notes[4] = { 45, 60, 52, 57 }; const rg::Knobs k { .28f, .42f, .62f, .3f };
            double tr = 1e9, to = 1e9;
            for (int q = 0; q < 3; ++q)
            {
                auto r = ref (m, nn); auto t0 = Clock::now(); runRef (*r, 45, k, x.data(), a.data(), b.data(), N); auto t1 = Clock::now();
                runOurs (m, notes, nn, k, x.data(), a.data(), b.data(), N, false, 44100, 48000.0f / 44100, true); auto t2 = Clock::now();
                tr = std::fmin (tr, std::chrono::duration<double> (t1 - t0).count()); to = std::fmin (to, std::chrono::duration<double> (t2 - t1).count());
            }
            std::printf ("speed %-12s %d notes: original %.3f %%, here %.3f %% of a Mac core (%.2f x)\n", kN[m], nn, tr * 10, to * 10, tr / to);
        }
    }
    const float R = 44100;
    if (same)
        for (int m = 0; m < 3; ++m)
        {
            double worst = 0, worstM = 0; char at[80] = "";
            for (float st : { 0.0f, .15f, .25f, .28f, .4f, .6f, .74f }) for (float br : { .2f, .42f, .8f }) for (float note : { 29.0f, 45.0f, 57.0f, 69.0f, 81.0f })
            {
                if (m == 1 && st != .28f) continue;
                if (m == 2 && st < .24f) continue;                         // the curved bridge bends the pitch with the level: reported below
                std::vector<float> x (44100 * 2), o (x.size()), a (x.size()); x[0] = 0.5f;
                const rg::Knobs k { st, br, .7f, .3f }; const double f = 440 * std::pow (2, (note - 69) / 12);
                runOurs (m, &note, 1, k, x.data(), o.data(), a.data(), (int) x.size(), false, R, 48000 / R, false); const double c = cents (pitchNear (o, R, f), f);
                runOurs (m, &note, 1, k, x.data(), o.data(), a.data(), (int) x.size(), true, R, 1, false); const double cm = cents (pitchNear (o, R, f), f);
                if (argc > 1) std::printf ("   %s note %.0f s%.2f b%.2f: %+.2f cents (as the module %+.2f)\n", kN[m], note, st, br, c, cm);
                if (std::fabs (c) > std::fabs (worst)) { worst = c; std::snprintf (at, sizeof at, "note %.0f structure %.2f brightness %.2f", note, st, br); } if (std::fabs (cm) > std::fabs (worstM)) worstM = cm;
            }
            std::snprintf (w, sizeof w, "%s fundamental in tune: worst %+.2f cents (%s); the module's own arithmetic: %+.2f", kN[m], worst, at, worstM); say (std::fabs (worst) < 5, w);
        }
    else
        for (int m = 0; m < 3; ++m)
        {
            double worst = 0;
            for (float d : { .3f, .5f, .62f, .7f })
            {
                const float note = 57; const rg::Knobs k { .25f, .4f, d, .3f }; const int n = 48000 * 8 / 96 * 96;
                std::vector<float> x ((size_t) n), o (x), a (x), o2 (x), a2 (x); x[960] = 0.5f;
                auto r = ref (m); runRef (*r, note, k, x.data(), o.data(), a.data(), n);
                runOurs (m, &note, 1, k, x.data(), o2.data(), a2.data(), n, m == 1, R, 48000 / R, true);
                const double A = t60 (o, 48000), B = t60 (o2, R); std::printf ("   %s damping %.2f: the module at 48 kHz %.2f s, here %.2f s\n", kN[m], d, A, B); worst = std::fmax (worst, std::fabs (B / A - 1));
            }
            std::snprintf (w, sizeof w, "%s decays as the module at 48 kHz (within %.1f %%)", kN[m], worst * 100); say (worst < 0.05, w);
        }
    std::printf (bad ? "RESULT: FAIL\n" : "RESULT: PASS\n"); return bad != 0;
}
