// SPDX-License-Identifier: MIT
// ELEMENTS on the Mac: el_dsp.h against the unmodified original voice (elements::Voice), tuning, ring times, speed.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
#include "elements/dsp/part.h"
#include "stmlib/dsp/units.h"
static bool gTable = false;
#define RG_RATIO(x) (gTable ? stmlib::SemitonesToRatio (x) : exp2f ((x) * (1.0f / 12.0f)))
#include "../el_dsp.h"
using Clock = std::chrono::steady_clock;
static int bad = 0;
static void say (bool ok, const char* w) { std::printf ("%s %s\n", ok ? "ok  " : "FAIL", w); if (! ok) ++bad; }
static const char* const kN[3] = { "MODAL", "STRING", "STRINGS" };
struct Ref { elements::Voice v; };
struct Out { std::vector<float> c, s; double secs = 0; };
static float freq (float note) { return 440.0f / 32000.0f * exp2f ((note - 69.0f) / 12.0f); }
static bool gateAt (int t) { return t % 16000 >= 160 && t % 16000 < 9600; }
// (the exciters are silent for the first ten blocks: the module glides from its power-on settings meanwhile)
static Out runRef (const el::Patch& q, float note, int n)
{
    std::unique_ptr<Ref> r (new Ref); std::memset ((void*) r.get(), 0, sizeof (Ref)); r->v.Init(); stmlib::Random::Seed (0x21);
    elements::Patch p; std::memset (&p, 0, sizeof p);
    p.exciter_envelope_shape = q.contour; p.exciter_bow_level = q.bow; p.exciter_bow_timbre = q.bowTimbre; p.exciter_blow_level = q.blow; p.exciter_blow_meta = q.flow; p.exciter_blow_timbre = q.blowTimbre;
    p.exciter_strike_level = q.strike; p.exciter_strike_meta = q.mallet; p.exciter_strike_timbre = q.strikeTimbre; p.resonator_geometry = q.geometry; p.resonator_brightness = q.brightness; p.resonator_damping = q.damping; p.resonator_position = q.position;
    p.resonator_modulation_frequency = 0.5f / 32000.0f; p.resonator_modulation_offset = 0.1f;
    r->v.set_resonator_model ((elements::ResonatorModel) q.model);
    Out o; o.c.resize ((size_t) n); o.s.resize ((size_t) n); float z[16] = {}, raw[16]; const auto t0 = Clock::now();
    const elements::Patch full = p; for (int t = 0; t + 16 <= n; t += 16) { p = full; if (t < 160) p.exciter_strike_level = p.exciter_bow_level = p.exciter_blow_level = 0; r->v.Process (p, freq (note), t < 16000 ? 0.7f : 0.45f, gateAt (t), z, z, raw, &o.c[(size_t) t], &o.s[(size_t) t], 16); }
    o.secs = std::chrono::duration<double> (Clock::now() - t0).count(); return o;
}
static Out runOurs (const el::Patch& q, float note, int n, bool asModule, bool allModes = false)
{
    std::unique_ptr<el::Voice> v (new el::Voice); std::memset ((void*) v.get(), 0, sizeof (el::Voice)); gTable = asModule; v->init(); v->modal.allModes = allModes; uint32_t rng = 0x21; stmlib::Random::state_ptr() = &rng;
    Out o; o.c.resize ((size_t) n); o.s.resize ((size_t) n); float raw[16]; const auto t0 = Clock::now();
    for (int t = 0; t + 16 <= n; t += 16) { el::Patch p = q; if (t < 160) p.strike = p.bow = p.blow = 0; v->process (p, freq (note), t < 16000 ? 0.7f : 0.45f, gateAt (t), nullptr, raw, &o.c[(size_t) t], &o.s[(size_t) t], 16, asModule); }
    o.secs = std::chrono::duration<double> (Clock::now() - t0).count(); stmlib::Random::state_ptr() = nullptr; return o;
}
static double rms (const std::vector<float>& x) { double s = 0; for (float v : x) s += (double) v * v; return std::sqrt (s / (double) x.size() + 1e-30); }
static int gOnly = 0;                                         // 1 = the first pick-up alone, 2 = the second
static double diff (const Out& a, const Out& b)
{
    double e = 0, l = 0; for (size_t i = 0; i < a.c.size(); ++i) { if (gOnly == 1) { const double x = a.c[i] - b.c[i]; e += x * x; l += (double) a.c[i] * a.c[i]; continue; } const double x = a.c[i] - b.c[i], y = a.s[i] - b.s[i]; e += x * x + y * y; l += (double) a.c[i] * a.c[i] + (double) a.s[i] * a.s[i]; }
    return 10 * std::log10 ((e + 1e-30) / (l + 1e-20));
}
static double pitchNear (const std::vector<float>& x, double rate, double f)
{
    const int N = 16384, hop = 128; const size_t at = (size_t) (rate * 0.12); double best = f;
    for (int round = 0; round < 4; ++round)
    {
        double ph[2];
        for (int q = 0; q < 2; ++q)
        {
            double re = 0, im = 0;
            for (int i = 0; i < N; ++i) { const double w = 0.5 - 0.5 * std::cos (2 * M_PI * i / N), t = 2 * M_PI * best * i / rate, v = x[at + (size_t) (q * hop + i)] * w; re += v * std::cos (t); im -= v * std::sin (t); }
            ph[q] = std::atan2 (im, re);
        }
        double d = ph[1] - ph[0] - 2 * M_PI * best * hop / rate; d -= 2 * M_PI * std::floor (d / (2 * M_PI) + 0.5); best += d * rate / (2 * M_PI * hop);
    }
    return best;
}
int main (int argc, char** argv)
{
    char w[300]; const bool loud = argc > 1; const int n = 32000 * 3 / 16 * 16;
    //                      contour bow  bowT blow flow blowT strike mallet hard  geom  bright damp  pos
    const el::Patch strikes[] = { { 1, 0, .5f, 0, .5f, .5f, .8f, .25f, .35f, .38f, .32f, .45f, .35f, 0, true }, { 1, 0, .5f, 0, .5f, .5f, .8f, .5f, .45f, .30f, .45f, .55f, .22f, 0, true },
        { 1, 0, .5f, 0, .5f, .5f, .8f, .1f, .75f, .62f, .75f, .72f, .4f, 0, true }, { 1, 0, .5f, 0, .5f, .5f, 1.0f, .7f, .6f, .70f, .55f, .42f, .5f, 0, true }, { 1, 0, .5f, 0, .5f, .5f, .8f, .55f, .5f, .05f, .9f, .3f, .8f, 0, true } };
    const el::Patch others[] = { { .9f, .7f, .5f, 0, .5f, .5f, 0, .5f, .5f, .3f, .5f, .6f, .3f, 0, true }, { .5f, 0, .5f, .6f, .5f, .5f, 0, .5f, .5f, .4f, .5f, .5f, .3f, 0, true },
        { .8f, 0, .5f, 1.0f, .3f, .7f, 0, .5f, .5f, .25f, .6f, .4f, .2f, 0, true }, { .2f, .4f, .8f, .4f, .8f, .3f, .8f, .92f, .7f, .55f, .6f, .6f, .6f, 0, true } };
    for (int m = 0; m < 3; ++m)
    {
        double worst = -300;
        const auto one = [&] (el::Patch p, const char* what) { p.model = m; for (float note : { 33.0f, 48.0f, 60.0f, 79.0f }) { const double db = diff (runRef (p, note, n), runOurs (p, note, n, true)); if (loud) { gOnly = 1; const double first = diff (runRef (p, note, n), runOurs (p, note, n, true)); gOnly = 0; std::printf ("   %s %s note %.0f g%.2f: %.1f dB (first pick-up %.1f)\n", kN[m], what, note, p.geometry, db, first); } worst = std::fmax (worst, db); } };
        for (const auto& p : strikes) one (p, "strike");
        std::snprintf (w, sizeof w, "%s, struck: equals the original, error at most %.1f dB (20 settings)", kN[m], worst); say (worst < (m == 0 ? -40 : -55), w);
        if (m == 0) { worst = -300; for (const auto& p : others) one (p, "bow/blow"); std::snprintf (w, sizeof w, "%s, bowed and blown: error at most %.1f dB (16 settings)", kN[m], worst); say (worst < -50, w); }
        // as it is played here: what leaving silent things out and gliding costs
        worst = -300; for (auto p : strikes) { p.model = m; for (float note : { 33.0f, 48.0f, 60.0f, 79.0f }) { const auto a = runOurs (p, note, n, false, true), b = runOurs (p, note, n, false); worst = std::fmax (worst, diff (a, b)); } }
        if (m == 0) { std::snprintf (w, sizeof w, "MODAL as played here (dead modes left out): at most %.1f dB from running all of them", worst); say (worst < -60, w); }
    }
    for (int m = 0; m < 3; ++m) for (int kind = 0; kind < (m == 0 ? 3 : 2); ++kind)
    {
        el::Patch p = kind == 2 ? others[3] : strikes[1]; p.model = m; p.wide = kind != 0 || m != 0; const int N = 32000 * 10; double a = 1e9, b = 1e9;
        for (int q = 0; q < 3; ++q) { a = std::fmin (a, runRef (p, 57, N).secs); b = std::fmin (b, runOurs (p, 57, N, false).secs); }
        std::printf ("speed %-8s %s: original %.3f %%, here %.3f %% of a Mac core (%.2f x)\n", kN[m], kind == 2 ? "bow + blow + strike" : kind == 1 ? "struck, wide" : "struck, mono", a * 10, b * 10, a / b);
    }
    for (int m = 0; m < 2; ++m)
    {
        double worst = 0, worstM = 0; char at[80] = "";
        for (float g : { .25f, .3f, .45f, .6f, .74f }) for (float br : { .2f, .5f, .8f }) for (float note : { 31.0f, 45.0f, 57.0f, 69.0f, 81.0f, 93.0f })
        {
            el::Patch p = strikes[1]; p.model = m; p.geometry = g; p.brightness = br; p.damping = .7f; const double f = 440 * std::pow (2, (note - 69) / 12.0);
            const auto a = runOurs (p, note, 30000 / 16 * 16, false), b = runOurs (p, note, 30000 / 16 * 16, true);
            const double c = 1200 * std::log2 (pitchNear (a.c, 32000, f) / f), cm = 1200 * std::log2 (pitchNear (b.c, 32000, f) / f);
            if (loud) std::printf ("   %s note %.0f g%.2f b%.2f: %+.2f cents (module %+.2f)\n", kN[m], note, g, br, c, cm);
            if (std::fabs (c) > std::fabs (worst)) { worst = c; std::snprintf (at, sizeof at, "note %.0f geometry %.2f brightness %.2f", note, g, br); } if (std::fabs (cm) > std::fabs (worstM)) worstM = cm;
        }
        std::snprintf (w, sizeof w, "%s in tune: worst %+.2f cents (%s); the module's own way %+.2f", kN[m], worst, at, worstM); say (std::fabs (worst) < 6, w);
    }
    std::printf (bad ? "RESULT: FAIL\n" : "RESULT: PASS\n"); return bad != 0;
}
