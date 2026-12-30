// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// CLOUDS for EMBER16 (juce/app/engines/e16_effect.h): the track's last two seconds as a cloud of grains, and FREEZE, which holds
// them. The grains, the diffuser and the reverb are Mutable Instruments' (Emilie Gillet, MIT; clouds_dsp.h). Here: what FREEZE,
// PLAY and KEY mean, the dry / wet mix, when it may sleep, what the picture sees, names and icon. docs/CLOUDS.md
#include <cstdio>
#include <new>
#include "../../juce/app/engines/e16_effect.h"
#include "clouds_dsp.h"
#include "clouds_cost.inc"
#include "screen/sky.h"

extern const e16_effect kCloudsFx __attribute__ ((visibility ("hidden")));
namespace
{
using namespace cl;
enum { P_POSITION, P_SIZE, P_PITCH, P_DENSITY, P_FREEZE, P_MIX, P_TEXTURE, P_FEEDBACK, P_SPREAD, P_REVERB, P_PLAY, P_KEY, P_COUNT };
const char* const kOffOn[] = { "OFF", "ON" };
const char* const kPlay[] = { "ALWAYS", "FROZEN" };                       // the cloud all the time / only while FREEZE is on
const char* const kKey[] = { "OFF", "FOLLOW" };

inline bool inKey (int step, bool minor) { return ((minor ? 0x5ad : 0xab5) >> (((step % 12) + 12) % 12) & 1) != 0; }

struct Inst
{
    Cloud c; Limiter lim; int v[P_COUNT];
    e16_fx_key key; int heldShift; bool wasFrozen, started;
    float rate, dry, wet; int quiet;
    uint32_t hits; float hitLevel, slowIn, level, held; int since;       // for the picture

    static Inst& of (void* p) { return *static_cast<Inst*> (p); }
    static int init (void* p, float sr, uint32_t)
    {   // the memory is zeroed: default-initialise, so it is not cleared twice
        auto* s = new (p) Inst;
        s->rate = sr; std::memset (&s->key, 0, sizeof s->key); std::memset (s->v, 0, sizeof s->v); s->hits = 0;
        s->c.start (sr, 0x21u); s->small(); return 0;
    }
    void small() { heldShift = 0; wasFrozen = started = false; quiet = 0; hitLevel = slowIn = level = held = 0; since = 1 << 20; lim.peak = 0.5f; }
    static void reset (void* p) { auto& s = of (p); s.c.reset(); s.small(); }
    static void setParam (void* p, uint32_t i, int32_t x) { if (i < P_COUNT) of (p).v[i] = x; }
    static void setKey (void* p, const e16_fx_key* k) { of (p).key = *k; }

    // KEY = FOLLOW and GLOBAL KEY on: PITCH takes only steps of the scale (counted from its root), and a frozen cloud moves on with the key
    int pitch() const
    {
        int n = v[P_PITCH];
        if (v[P_KEY] == 0 || ! key.follow) return n;
        if (key.mode == 0 && ! inKey (n, key.minor != 0)) --n;             // (every step outside has one just below)
        if (wasFrozen) { int d = (((key.shift - heldShift) % 12) + 12) % 12; if (d > 6) d -= 12; n += d; }
        return n;
    }
    float dryTo() const { return v[P_MIX] <= 50 ? 1.0f : (float) (100 - v[P_MIX]) * 0.02f; }      // the dry sound stays whole up to the middle
    float wetTo() const { return v[P_MIX] >= 50 ? 1.0f : (float) v[P_MIX] * 0.02f; }
    Set settings() const
    {
        const float t = (float) v[P_TEXTURE] * 0.01f; const int d = v[P_DENSITY]; Set q;
        q.s = { (float) v[P_POSITION] * 0.01f, (float) v[P_SIZE] * 0.01f, 0.16f + 0.0084f * (float) (d < 0 ? -d : d), t < 0.75f ? t * 1.333f : 1.0f, (float) v[P_SPREAD] * 0.01f, d < 0, CL_PITCH ((float) pitch()) };
        q.feedback = (float) v[P_FEEDBACK] * 0.01f; q.reverb = (float) v[P_REVERB] * 0.01f; q.diffusion = t > 0.75f ? (t - 0.75f) * 4.0f : 0.0f;
        return q;
    }
    static int process (void* p, float* L, float* R, uint32_t frames)
    {
        auto& s = of (p); int n = (int) frames; int alive = 0;
        for (int at = 0; at < n; at += kChunk) alive = s.chunk (L + at, R + at, n - at < kChunk ? n - at : kChunk);
        return alive;
    }
    int chunk (float* L, float* R, int n)
    {
        const float pk = peakOf (L, R, n); listen (pk, n);
        const bool only = v[P_PLAY] != 0, freeze = v[P_FREEZE] != 0;
        // the cloud is heard when MIX lets it, with PLAY = FROZEN only while something is held
        const bool can = freeze && (c.frozen || c.canHold (settings().s)), open = v[P_MIX] > 0 && (! only || can);
        const float dt = only && ! can ? 1.0f : dryTo(), wt = wetTo();
        if (! started) { started = true; dry = dt; wet = wt; }
        if (can && ! wasFrozen) heldShift = key.follow ? key.shift : 0;
        wasFrozen = can;
        float a[kChunk], b[kChunk];
        const bool sound = c.process (L, R, a, b, n, settings(), freeze, open);
        held += ((c.frozen ? 1.0f : 0.0f) - held) * (float) n / ((float) n + 0.04f * rate);
        const bool on = c.gate > 0.0f || c.revQuiet < 8192;
        const float k = (float) n / ((float) n + 130.0f), d1 = Cloud::near (dry, dt, k), w1 = Cloud::near (wet, wt, k);
        float loud = 0.0f;
        if (on || dry != 1.0f || d1 != 1.0f)
        {
            lim.process (a, b, n, kLevel);
            const float dd = (d1 - dry) / (float) n, dw = (w1 - wet) / (float) n; float x = dry, y = wet;
            for (int j = 0; j < n; ++j) { x += dd; y += dw; a[j] *= y; b[j] *= y; L[j] = L[j] * x + a[j]; R[j] = R[j] * x + b[j]; }
            loud = peakOf (a, b, n);
        }
        dry = d1; wet = w1; level = mx (loud, level * (1.0f - (float) n / (0.08f * rate)));
        if (pk > 0.0f || loud >= 1.0e-5f) { quiet = 0; return 1; }
        // nothing to hear: it may sleep once nothing of the sound is left in the memory (a held one stays awake: MIX may come back)
        if (sound && c.gate > 0.0f) return 1;
        if (! c.mem.empty()) return 1;
        if ((quiet += n) < 4096) return 1;
        quiet = 4096; level = 0; return 0;
    }
    void listen (float hot, int n)
    {
        since = since > 1 << 20 ? since : since + n;
        if (hot > 0.02f && hot > 1.8f * slowIn && since > (int) (0.05f * rate)) { ++hits; hitLevel = mn (1.0f, 0.15f + hot * 1.2f); since = 0; }
        slowIn = mx (hot, slowIn * (1.0f - (float) n / (0.12f * rate)));
    }
    static void monitor (const void* p, e16_fx_monitor* m)
    {
        const auto& s = *static_cast<const Inst*> (p);
        m->hits = s.hits; m->hit_level = s.hitLevel; m->level = s.wet > 0.0f ? mn (1.0f, s.level) : 0.0f; m->note_count = 0; m->held = s.held;
    }
    static constexpr float kLevel = 1.6f;                                // into the limiter
};
constexpr float Inst::kLevel;

constexpr uint32_t NM = E16_FX_PARAM_NO_MOD;
const e16_fx_param kP[P_COUNT] = {
    { "position", "POSITION", "POS", 0, 100, 8, 0, nullptr }, { "size", "SIZE", "SIZE", 0, 100, 60, 0, nullptr },
    { "pitch", "PITCH", "PTCH", -24, 24, 0, 0, nullptr }, { "density", "DENSITY", "DENS", -100, 100, 70, 0, nullptr },
    { "freeze", "FREEZE", "FRZ", 0, 1, 0, E16_FX_PARAM_KNOB, kOffOn }, { "mix", "MIX RATIO", "MIX", 0, 100, 45, 0, nullptr },
    { "texture", "TEXTURE", "TEXT", 0, 100, 74, 0, nullptr }, { "feedback", "FEEDBACK", "FDBK", 0, 100, 0, 0, nullptr },
    { "spread", "SPREAD", "SPRD", 0, 100, 70, 0, nullptr }, { "reverb", "REVERB", "RVB", 0, 100, 25, 0, nullptr },
    { "play", "PLAY", "PLAY", 0, 1, 0, NM, kPlay }, { "key", "KEY", "KEY", 0, 1, 0, NM, kKey } };                // boxes with a list on the page
int fmt (uint32_t i, int32_t x, char* o)
{
    if (i == P_PITCH) { std::snprintf (o, 16, x > 0 ? "+%d" : "%d", (int) x); return 1; }
    if (i == P_DENSITY && x < 0) { std::snprintf (o, 16, "EVEN %d", (int) -x); return 1; }                      // left of the middle: grains in even steps
    return 0;
}
// the icon: a cloud, three grains falling out of it
int icon (float x, float y)
{
    static const float c[4][3] = { { 19, 26, 6.5f }, { 28, 21, 8.5f }, { 38, 25, 6.8f }, { 28.5f, 27, 6 } };
    for (const auto& q : c) if ((x - q[0]) * (x - q[0]) + (y - q[1]) * (y - q[1]) <= q[2] * q[2]) return y > 28.5f ? 2 : 1;
    if (y >= 24 && y <= 32.5f && x >= 17 && x <= 40) return y > 28.5f ? 2 : 1;
    static const float g[5][2] = { { 19, 37 }, { 28, 40 }, { 37, 36.5f }, { 23.5f, 44 }, { 33, 44.5f } };
    for (const auto& q : g) if (std::fabs (x - q[0]) <= 1.9f && std::fabs (y - q[1]) <= 1.9f) return 2;
    return 0;
}
const e16_fx_handles kHandles = { sizeof (e16_fx_handles), 2, { { P_POSITION, P_SIZE }, { P_DENSITY, P_PITCH } }, P_FREEZE };
}

const e16_effect kCloudsFx = { sizeof (e16_effect), 9, "org.ember16.clouds", "CLOUDS", "CLD", "FREEZE YOUR SOUND INTO A CLOUD", "Mutable Instruments Clouds",
    kP, P_COUNT, E16_EFFECT_TAIL | E16_EFFECT_COST_ESTIMATE, sizeof (Inst), 16, CLOUDS_COST, Inst::init, Inst::reset, Inst::setParam, Inst::process,
    nullptr, fmt, icon, Inst::setKey, Inst::monitor, &sky::kScreen, &kHandles };
