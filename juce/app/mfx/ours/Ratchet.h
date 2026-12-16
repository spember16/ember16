// [midifx] RATCHET: a note becomes REPEATS (2..8) hits inside its own length (SPAN NOTE) or inside one step (SPAN STEP;
// a held note always uses one step), velocity RAMP DOWN / FLAT / UP, PROBABILITY per note (a note that does not
// ratchet plays as it is), GATE = each hit's share of its slot. A ratcheted held note's release is swallowed (its hits
// have their own lengths). uid 6.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace ratchetfx {
enum { Repeats, Span, Ramp, Prob, Gate, kParams };
static const char* const kSpan[] = { "NOTE", "STEP" };
static const char* const kRamp[] = { "DOWN", "FLAT", "UP" };

struct State { uint32_t swallow[16] {}; int n = 0; };
inline void init (void* st) { new (st) State(); }
inline void process (void* sv, const int32_t* p, const Ctx& c, Rng& rng, const Ev* in, int nin, Emit& em)
{
    auto& s = *static_cast<State*> (sv);
    const int reps = p[Repeats] < 2 ? 2 : p[Repeats] > 8 ? 8 : p[Repeats];
    for (int i = 0; i < nin; ++i)
    {
        const Ev& e = in[i];
        if (e.kind == Off)
        {
            bool sw = false;
            for (int j = 0; j < s.n; ++j) if (s.swallow[j] == e.id) { s.swallow[j] = s.swallow[--s.n]; sw = true; break; }
            if (! sw) em.now (e);
            continue;
        }
        if (p[Prob] < 100 && (int) (rng.next() % 100u) >= p[Prob]) { em.now (e); continue; }
        const double span = p[Span] == 1 || e.len <= 0 ? c.sps : (double) e.len;
        const double sub = span / reps;
        const int32_t len = (int32_t) std::max (16.0, sub * (p[Gate] < 10 ? 10 : p[Gate] > 100 ? 100 : p[Gate]) / 100.0);
        if (e.len < 0) { if (s.n < 16) s.swallow[s.n++] = e.id; else s.swallow[0] = e.id; }
        for (int r = 0; r < reps; ++r)
        {
            Ev x = e;
            const double f = reps > 1 ? (double) r / (reps - 1) : 0.0;
            const double g = p[Ramp] == 0 ? 1.0 - 0.75 * f : p[Ramp] == 2 ? 0.25 + 0.75 * f : 1.0;
            const int v = (int) std::lround (e.vel * g);
            x.vel = (uint8_t) (v < 1 ? 1 : v > 127 ? 127 : v);
            x.len = len; x.id = r == 0 ? e.id : c.newId();
            em.at (x, e.off + r * sub);
        }
    }
}
inline void stop (void* sv) { static_cast<State*> (sv)->n = 0; }
inline void format (char* o, int k, int v, const int32_t*)
{
    switch (k)
    {
        case Span: std::snprintf (o, 16, "%s", kSpan[v ? 1 : 0]); break;
        case Ramp: std::snprintf (o, 16, "%s", kRamp[v < 0 ? 0 : v > 2 ? 2 : v]); break;
        case Prob: case Gate: std::snprintf (o, 16, "%d%%", v); break;
        default: std::snprintf (o, 16, "%d", v); break;
    }
}
inline int icon (float x, float y)
{   // [uipolish] a step (dark) split into quick repeats (light); filled, inside stock's 42 x 37 icon box (x 7.5 .. 49.5, y 10 .. 47)
    using namespace fx::icon;
    if (rbox (x, y, 8.0f, 12.0f, 49.0f, 21.0f, 2.0f)) return 2;          // the step
    for (int i = 0; i < 4; ++i)                                           // split into quick repeats
        if (rbox (x, y, 8.0f + i * 10.5f, 28.0f, 17.0f + i * 10.5f, 45.0f, 2.0f)) return 1;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 6; x.treeName = "Ratchet"; x.name = "RATCHET"; x.rowName = "RATCHET";
        x.numParams = kParams;
        x.params[Repeats] = { "REPEATS", 2, 8, 3, nullptr };
        x.params[Span] = { "SPAN", 0, 1, 0, kSpan };
        x.params[Ramp] = { "RAMP", 0, 2, 1, kRamp };
        x.params[Prob] = { "PROBABILITY", 0, 100, 100, nullptr };
        x.params[Gate] = { "GATE", 10, 100, 50, nullptr };
        x.stateBytes = (int) sizeof (State);
        x.init = init; x.process = process; x.stop = stop; x.format = format; x.icon = icon;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "x%d", (int) v[Repeats]); };
        return x;
    }();
    return d;
}
static const Registrar reg (&def());
}}
