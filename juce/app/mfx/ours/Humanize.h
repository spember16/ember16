// [midifx] HUMANIZE (user 2026-12-14): a little looseness per note: TIMING = up to that many ms late (a note cannot
// play early, so the whole part moves late by about half of it), VELOCITY = up to that much up or down, LENGTH = up
// to that % longer or shorter (notes with a length). Seeded per track and slot: the same from every PLAY. A held
// note's release moves with it. uid 12.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace humanfx {
enum { Timing, Velocity, Length, kParams };

struct Moved { uint32_t id = 0; int32_t delay = 0; };
struct State { Moved m[64]; };

inline void init (void* st) { new (st) State(); }
inline void process (void* stp, const int32_t* p, const Ctx&, Rng& rng, const Ev* in, int nin, Emit& em)
{
    auto& s = *static_cast<State*> (stp);
    const int tMax = (int) std::lround ((p[Timing] < 0 ? 0 : p[Timing]) * 44.1);
    for (int i = 0; i < nin; ++i)
    {
        Ev e = in[i];
        if (e.kind == Off)
        {
            int32_t d = 0;
            for (auto& mv : s.m) if (mv.id == e.id && mv.id != 0) { d = mv.delay; mv = Moved(); break; }
            em.at (e, e.off + d);
            continue;
        }
        const int32_t delay = tMax > 0 ? rng.below (tMax + 1) : 0;
        if (p[Velocity] > 0)
        {
            const int v = e.vel + rng.below (2 * p[Velocity] + 1) - p[Velocity];
            e.vel = (uint8_t) std::max (1, std::min (127, v));
        }
        if (e.len > 0 && p[Length] > 0)
        {
            const double f = 1.0 + (rng.below (2 * p[Length] + 1) - p[Length]) / 100.0;
            e.len = (int32_t) std::max (32.0, e.len * f);
        }
        if (e.len < 0 && delay > 0)
            for (auto& mv : s.m) if (mv.id == 0) { mv.id = e.id; mv.delay = delay; break; }
        em.at (e, e.off + delay);
    }
}
inline void stop (void* st) { new (st) State(); }
inline void format (char* o, int k, int v, const int32_t*)
{
    if (v == 0) std::snprintf (o, 16, "OFF");
    else if (k == Timing) std::snprintf (o, 16, "%dms", v);
    else if (k == Velocity) std::snprintf (o, 16, "+/-%d", v);
    else std::snprintf (o, 16, "+/-%d%%", v);
}
inline int icon (float x, float y)
{   // a hand-drawn wobble over a straight grid line; filled, inside stock's 42 x 37 icon box
    using namespace fx::icon;
    if (box (x, y, 9.0f, 39.0f, 48.0f, 41.0f)) return 2;
    for (int k = 0; k < 4; ++k)
    {
        const float cx = 13.0f + k * 10.5f + (k % 2 ? 1.5f : -1.0f), cy = 28.0f + (k % 2 ? -5.0f : 3.0f);
        if (disc (x, y, cx, cy, 4.5f - (k == 2 ? 1.0f : 0.0f))) return 1;
    }
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 12; x.treeName = "Humanize"; x.name = "HUMANIZE"; x.rowName = "HUMAN";
        x.numParams = kParams;
        x.params[Timing] = { "TIMING", 0, 30, 8, nullptr };
        x.params[Velocity] = { "VELOCITY", 0, 40, 10, nullptr };
        x.params[Length] = { "LENGTH", 0, 50, 0, nullptr };
        x.stateBytes = (int) sizeof (State); x.init = init; x.stop = stop;
        x.process = process; x.format = format; x.icon = icon;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "%dms", (int) v[Timing]); };
        return x;
    }();
    return d;
}
static_assert (sizeof (State) <= kStateBytes, "HUMANIZE state");
static const Registrar reg (&def());
}}
