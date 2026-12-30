// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// The AIRWINDOWS effect set for EMBER16 (juce/app/engines/e16_effect.h): six effects by Chris Johnson, the DSP in
// aw_dsp.h. Here: EMBER16's parameters -> upstream's 0..1 controls, names, value texts, icons, and one wrapper that
// snaps the parameters at the start and tells the host when a tail is over.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include "../../juce/app/engines/e16_effect.h"
#include "aw_dsp.h"
#include "aw_cost.inc"

namespace
{
constexpr float kQuiet = 1.0e-6f;                 // -120 dBFS
inline double pc (int v) { return (double) ((float) v / 100.0f); }           // as a plug-in host would store the control
inline double bi (int v) { return (double) ((float) (v + 100) / 200.0f); }   // -100..100 around upstream's middle

struct Plain { float inside() const { return 0.0f; } };       // nothing rings that the output does not show

// ---- EMBER16 values -> the DSP --------------------------------------------------------------------------------------
struct AirFx : aw::Air<float>, Plain
{   // AIR, BODY, LIMIT (how little slew may pass), LIMIT MIX. AIR 0 + BODY 0 = untouched
    void apply (const int* v) { set (bi (v[0]), bi (v[1]), 1.0 - pc (v[2]), pc (v[3]), v[0] != 0 || v[1] != 0); }
    int hold() const { return 512; }
    void idle() { reset(); }
};
struct DeEssFx : aw::DeEss<float>, Plain
{   // INTENSITY, DEPTH (upstream's control is a floor: turned round), SHARPNESS, FILTER, LISTEN
    void apply (const int* v) { set (pc (v[0]), pc (v[2]), 1.0 - pc (v[1]), pc (v[3]), v[4] != 0); }
    int hold() const { return 512; }
    void idle() { reset(); }
};
struct AccelFx : aw::Accel<float>, Plain
{   // LIMIT, MIX RATIO. LIMIT 0 = untouched
    void apply (const int* v) { set (pc (v[0]), pc (v[1]), v[0] != 0); }
    int hold() const { return 512; }
    void idle() { reset(); }
};
struct BassFx : aw::Bass<double>, Plain                    // double: 22 filters in a row near 3 .. 19 Hz; float leaves a -77 dB error
{   // BASS, SUB (0 = none, minus = turned over), DRIVE, VOICING
    void apply (const int* v) { set (pc (v[2]), pc (v[3]), bi (v[0]), bi (v[1])); }
    int hold() const { return 8192; }
    void idle() { reset(); }
};
struct GateFx : aw::Gate<float>, Plain
{   // THRESHOLD, HI SUSTAIN, LO SUSTAIN, OPEN SPEED, MIX RATIO
    void apply (const int* v) { set (pc (v[0]), pc (v[1]), pc (v[2]), pc (v[3]), pc (v[4])); }
    int hold() const { return 512; }
    void idle() {}                                 // stays as shut as it was
};
struct SpaceFx : aw::Space<float>
{   // HOLD (100 = nothing in, nothing lost), BRIGHTNESS, DETUNE, SIZE, MIX RATIO: dry x (1 - m) + wet x m as EMBER16's REVERB (upstream's
    // Dry/Wet is a cube curve that is mostly wet by the middle: undone here)
    void apply (const int* v) { set (1.0 - pc (v[0]), pc (v[1]), pc (v[2]), pc (v[3]), 1.0 - std::cbrt (1.0 - v[4] / 100.0)); }
    float inside() const { return aw::Space<float>::inside; }
    int hold() const { return 32000; }             // longer than one trip through the three rows
    void idle() { reset(); }
};

// ---- the wrapper ----------------------------------------------------------------------------------------------------
template <class E> struct Inst
{
    E e;
    int v[E16_EFFECT_MAX_PARAMS];
    int quiet;
    bool started, dirty;

    static Inst& of (void* p) { return *static_cast<Inst*> (p); }
    static int init (void* p, float sr, uint32_t)
    {   // the memory is zeroed: default-initialise (`new Inst`, not `new Inst()`) so big buffers are not cleared twice
        auto* s = new (p) Inst;
        std::memset (s->v, 0, sizeof s->v); s->quiet = 0; s->started = false; s->dirty = true;
        s->e.init (sr);
        return 0;
    }
    static void reset (void* p) { auto& s = of (p); if (s.started) { s.e.apply (s.v); s.e.reset(); s.dirty = false; } s.quiet = 0; }
    static void setParam (void* p, uint32_t k, int32_t x) { auto& s = of (p); if (k < E16_EFFECT_MAX_PARAMS && s.v[k] != x) { s.v[k] = x; s.dirty = true; } }
    static int process (void* p, float* L, float* R, uint32_t frames)
    {
        auto& s = of (p);
        const int n = (int) frames;
        if (! s.started) { s.e.apply (s.v); s.e.reset(); s.started = true; s.dirty = false; }   // no glide from nowhere
        else if (s.dirty) { s.e.apply (s.v); s.dirty = false; }
        bool silent = true;
        for (int i = 0; i < n && silent; ++i) silent = L[i] == 0.0f && R[i] == 0.0f;
        s.e.process (L, R, n);
        if (! silent) { s.quiet = 0; return 1; }
        float pk = s.e.inside();
        for (int i = 0; i < n; ++i) pk = aw::maxT (pk, aw::maxT (aw::absT (L[i]), aw::absT (R[i])));
        if (pk >= kQuiet) { s.quiet = 0; return 1; }
        s.quiet += n;
        if (s.quiet < s.e.hold()) return 1;
        s.quiet = 0;
        s.e.idle();
        return 0;
    }
};

// ---- parameters -----------------------------------------------------------------------------------------------------
const char* const kListen[] = { "OFF", "ESS" };
constexpr uint32_t NM = E16_FX_PARAM_NO_MOD;
const e16_fx_param kAirP[] = {
    { "air", "AIR", "AIR", -100, 100, 0, 0, nullptr }, { "body", "BODY", "BODY", -100, 100, 0, 0, nullptr },
    { "limit", "LIMIT", "LIM", 0, 100, 35, 0, nullptr }, { "limit_mix", "LIMIT MIX", "LMIX", 0, 100, 100, 0, nullptr } };
const e16_fx_param kDeEssP[] = {
    { "intensity", "INTENSITY", "INT", 0, 100, 0, 0, nullptr }, { "depth", "DEPTH", "DPTH", 0, 100, 75, 0, nullptr },
    { "sharpness", "SHARPNESS", "SHRP", 0, 100, 20, NM, nullptr }, { "filter", "FILTER", "FILT", 0, 100, 25, 0, nullptr },
    { "listen", "LISTEN", "LSTN", 0, 1, 0, NM, kListen } };
const e16_fx_param kAccelP[] = {
    { "limit", "LIMIT", "LIM", 0, 100, 0, 0, nullptr }, { "mix", "MIX RATIO", "MIX", 0, 100, 100, 0, nullptr } };
const e16_fx_param kBassP[] = {
    { "bass", "BASS", "BASS", -100, 100, 0, 0, nullptr }, { "sub", "SUB", "SUB", -100, 100, 0, 0, nullptr },
    { "drive", "DRIVE", "DRV", 0, 100, 50, 0, nullptr }, { "voicing", "VOICING", "VOIC", 0, 100, 50, 0, nullptr } };
const e16_fx_param kGateP[] = {
    { "threshold", "THRESHOLD", "THR", 0, 100, 0, 0, nullptr }, { "hi_sustain", "HI SUSTAIN", "HSUS", 0, 100, 50, 0, nullptr },
    { "lo_sustain", "LO SUSTAIN", "LSUS", 0, 100, 50, 0, nullptr }, { "open", "OPEN SPEED", "OPEN", 0, 100, 20, 0, nullptr },
    { "mix", "MIX RATIO", "MIX", 0, 100, 100, 0, nullptr } };
const e16_fx_param kSpaceP[] = {
    { "hold", "HOLD", "HOLD", 0, 100, 50, 0, nullptr }, { "brightness", "BRIGHTNESS", "BRT", 0, 100, 50, 0, nullptr },
    { "detune", "DETUNE", "DTUN", 0, 100, 50, 0, nullptr }, { "size", "SIZE", "SIZE", 0, 100, 100, NM, nullptr },
    { "mix", "MIX RATIO", "MIX", 0, 100, 0, 0, nullptr } };

// ---- value texts (0 = the plain number) -----------------------------------------------------------------------------
int fmtSigned (int v, const char* unit, char* o) { std::snprintf (o, 16, v > 0 ? "+%d%s" : "%d%s", v, unit); return 1; }
int fmtAir (uint32_t k, int32_t v, char* o) { return k < 2 ? fmtSigned (v, "", o) : k == 2 && v == 0 ? (std::strcpy (o, "OFF"), 1) : 0; }
int fmtOff0 (uint32_t k, int32_t v, char* o) { if (k == 0 && v == 0) { std::strcpy (o, "OFF"); return 1; } return 0; }
int fmtBass (uint32_t k, int32_t v, char* o) { return k < 2 ? fmtSigned (v, "", o) : 0; }
int fmtGate (uint32_t k, int32_t v, char* o)
{
    if (k != 0) return 0;
    if (v == 0) std::strcpy (o, "OFF"); else std::snprintf (o, 16, "%.1f dB", 40.0 * std::log10 (v / 100.0));
    return 1;
}
int fmtSpace (uint32_t k, int32_t v, char* o) { if (k == 0 && v == 100) { std::strcpy (o, "FREEZE"); return 1; } return 0; }

// ---- icons (57 x 57). Since 2026-12-21 the app shows its own for these six (src/fxicons.h, by id); these are for older apps ---------------------------------------------------
bool box (float x, float y, float a, float b, float c, float d) { return x >= a && x <= c && y >= b && y <= d; }
bool diamond (float x, float y, float cx, float cy, float rx, float ry)    // a four-point sparkle (concave)
{
    const float u = std::fabs (x - cx) / rx, v = std::fabs (y - cy) / ry;
    return u < 1 && v < 1 && std::sqrt (u) + std::sqrt (v) <= 1.0f;
}
bool wave (float x, float y, float x0, float x1, float mid, float amp, float cycles, float w)
{
    if (x < x0 || x > x1) return false;
    const float t = (x - x0) / (x1 - x0) * cycles * 6.2832f, slope = amp * std::cos (t) * cycles * 6.2832f / (x1 - x0);
    return std::fabs (y - (mid - amp * std::sin (t))) <= w * 0.5f * std::sqrt (1 + slope * slope);
}
int iconAir (float x, float y) { return diamond (x, y, 23, 31, 15.5f, 16) || diamond (x, y, 41, 18.5f, 8.5f, 8.5f) ? 1 : diamond (x, y, 42, 40, 6, 6) ? 2 : 0; }
int iconDeEss (float x, float y)
{   // bars of a sound; the tall "ess" in the middle is cut at the top
    static const float h[7] = { 8, 13, 9, 37, 37, 11, 7 };
    for (int i = 0; i < 7; ++i)
    {
        const float a = 7.5f + i * 6.2f;
        if (x < a || x > a + 4.6f || y > 47 || y < 47 - h[i]) continue;
        return (i == 3 || i == 4) && y < 28 ? (y > 25.5f ? 0 : 2) : 1;
    }
    return 0;
}
int iconAccel (float x, float y)
{   // a corner (dark) under a rounded curve (light)
    const float dx = (x - 28.5f) / 21.0f, r = 1.0f - std::fabs (dx);
    if (x < 7.5f || x > 49.5f || y > 47) return 0;
    const float tip = 47 - 37 * r, round = 47 - 24 * (1 - dx * dx);
    return y >= round ? 1 : y >= tip && y < round - 2 ? 2 : 0;
}
int iconBass (float x, float y) { return wave (x, y, 7.5f, 49.5f, 19, 6, 3, 4) ? 2 : wave (x, y, 7.5f, 49.5f, 36, 8, 1.5f, 5.5f) ? 1 : 0; }
int iconGate (float x, float y)
{   // two leaves closing on a decaying sound
    if (box (x, y, 7.5f, 10, 12.5f, 47) || box (x, y, 44.5f, 10, 49.5f, 47)) return 2;
    if (x < 15 || x > 42) return 0;
    const float h = 16.5f * std::exp (-(x - 15) * 0.085f) + 1.5f;
    return std::fabs (y - 28.5f) <= h ? 1 : 0;
}
int iconSpace (float x, float y)
{   // a lying eight
    auto ring = [&] (float cx) { const float d = std::sqrt ((x - cx) * (x - cx) + (y - 28.5f) * (y - 28.5f)); return d <= 11.2f && d >= 6.2f; };
    return ring (18.7f) ? 1 : ring (38.3f) ? (x < 28.5f ? 1 : 2) : 0;
}

// ---- the descriptions -------------------------------------------------------------------------------------------------
#define FX(var, T, uid, id, name, abbr, desc, org, P, fl, cost, fmt, icon) \
    const e16_effect var = { sizeof (e16_effect), uid, "org.ember16.aw." id, name, abbr, desc, org, P, sizeof (P) / sizeof (P[0]), \
        (fl) | E16_EFFECT_COST_ESTIMATE, sizeof (Inst<T>), 16, cost, Inst<T>::init, Inst<T>::reset, Inst<T>::setParam, Inst<T>::process, nullptr, fmt, icon }
FX (kAir,   AirFx,   1, "air4",          "AIR",            "AIR", "BRIGHT TOP WITHOUT THE HARSH PEAKS", "Air4",          kAirP,   0, AW_COST_AIR,   fmtAir,   iconAir);
FX (kDeEss, DeEssFx, 2, "debess",        "DE-ESSER",       "DES", "TURNS DOWN ESSES AND SPITTY HATS",   "DeBess",        kDeEssP, 0, AW_COST_DEESS, fmtOff0,  iconDeEss);
FX (kAccel, AccelFx, 3, "acceleration2", "SOFT HIGHS",     "SFH", "ROUNDS OFF HARD, EDGY HIGHS",        "Acceleration2", kAccelP, 0, AW_COST_ACCEL, fmtOff0,  iconAccel);
FX (kBass,  BassFx,  4, "basskit",       "SUB BASS",       "SUB", "ADDS BASS AND A SUB AN OCTAVE DOWN", "BassKit",       kBassP,  E16_EFFECT_TAIL, AW_COST_BASS, fmtBass, iconBass);
FX (kGate,  GateFx,  5, "gatelope",      "FILTER GATE",    "FGT", "A GATE THAT CLOSES HIGHS AND LOWS",  "Gatelope",      kGateP,  0, AW_COST_GATE,  fmtGate,  iconGate);
FX (kSpace, SpaceFx, 6, "galactic",      "FREEZE VERB",    "FRZ", "HUGE DRIFTING SPACE, CAN FREEZE",     "Galactic",      kSpaceP, E16_EFFECT_TAIL, AW_COST_SPACE, fmtSpace, iconSpace);
#undef FX
const e16_effect* const kAll[] = { &kAir, &kDeEss, &kAccel, &kBass, &kGate, &kSpace };
const e16_effect_set kSet = { E16_EFFECT_API, sizeof (e16_effect_set), "org.ember16.airwindows", "AIRWINDOWS", "1.0.0", "EMBER16", "MIT",
    "Chris Johnson (Airwindows)", "https://www.airwindows.com", kAll, sizeof (kAll) / sizeof (kAll[0]) };
}

extern "C" __attribute__ ((visibility ("default"))) const e16_effect_set* e16_get_effect_set (uint32_t api)
{
    return api == E16_EFFECT_API ? &kSet : nullptr;
}
