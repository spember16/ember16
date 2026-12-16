// [midifx] SWING / GROOVE: every note that reaches it (echoes and arp notes included, at the moment they fire) is moved
// later by the swing of its place in the bar. SWING 50..75 % on a GRID of 1/32, 1/16 or 1/8: each pair of grid units
// is stretched so the second unit starts at SWING % of the pair (piecewise-linear in time: a note between the grid
// points moves proportionally, so nothing is ever moved earlier or past the next pair). GROOVE adds a template on top:
// LAID BACK (beats 2 and 4 + 4 ticks), SHUFFLE (the 1/32 off-beats + 2 ticks),
// DRUNK (a random delay of 0..AMOUNT ticks, seeded). Releases of held notes move with their note. uid 7.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace swingfx {
enum { Amount, Grid, Groove, Drunk, kParams };
static const char* const kGrids[] = { "1/32", "1/16", "1/8" };
static const char* const kGrooves[] = { "SWING", "LAID BACK", "SHUFFLE", "DRUNK" };

struct State { struct D { uint32_t id; double d; } held[32]; int n = 0; };
inline void init (void* st) { new (st) State(); }

// delay in steps of a note at step position `p` (monotonic steps)
inline double delaySteps (double p, const int32_t* v, Rng& rng)
{
    const double g = v[Grid] == 0 ? 0.5 : v[Grid] == 2 ? 2.0 : 1.0;      // grid unit in steps
    const double a = (v[Amount] < 50 ? 50 : v[Amount] > 75 ? 75 : v[Amount]) / 100.0;
    const double pair = 2.0 * g;
    double ph = std::fmod (p, pair); if (ph < 0) ph += pair;
    const double x = ph / pair;                                          // 0..1 in the pair
    const double y = x <= 0.5 ? x * 2.0 * a : a + (x - 0.5) * 2.0 * (1.0 - a);
    double d = (y - x) * pair;
    const double inBar = std::fmod (std::fmod (p, 16.0) + 16.0, 16.0);
    switch (v[Groove])
    {
        case 1: if (std::fabs (inBar - 4.0) < 0.25 || std::fabs (inBar - 12.0) < 0.25) d += 4.0 / 24.0; break;   // LAID BACK: 2 and 4
        case 2: { const double s = std::fmod (inBar, 1.0); if (s > 0.4 && s < 0.6) d += 2.0 / 24.0; break; }    // SHUFFLE: 1/32 off-beats
        case 3: if (v[Drunk] > 0) d += (double) (rng.next() % (uint32_t) (v[Drunk] + 1)) / 24.0; break;          // DRUNK
        default: break;
    }
    return d < 0.0 ? 0.0 : d;
}
inline void process (void* sv, const int32_t* v, const Ctx& c, Rng& rng, const Ev* in, int nin, Emit& em)
{
    auto& s = *static_cast<State*> (sv);
    for (int i = 0; i < nin; ++i)
    {
        const Ev& e = in[i];
        double d = 0.0;
        if (e.kind == On)
        {
            d = delaySteps (c.pass + e.off / c.sps, v, rng);   // the pattern's own phase, as the sequencer's swing
            if (e.len < 0) { if (s.n < 32) s.held[s.n++] = { e.id, d }; else s.held[0] = { e.id, d }; }
        }
        else
            for (int j = 0; j < s.n; ++j) if (s.held[j].id == e.id) { d = s.held[j].d; s.held[j] = s.held[--s.n]; break; }
        if (d <= 0.0) em.now (e);
        else em.atSteps (e, e.off / c.sps + d);
    }
}
inline void stop (void* sv) { static_cast<State*> (sv)->n = 0; }
inline bool shown (int k, const int32_t* all) { return k != Drunk || all[Groove] == 3; }
inline void format (char* o, int k, int v, const int32_t*)
{
    switch (k)
    {
        case Amount: std::snprintf (o, 16, "%d%%", v); break;
        case Grid: std::snprintf (o, 16, "%s", kGrids[v < 0 ? 0 : v > 2 ? 2 : v]); break;
        case Groove: std::snprintf (o, 16, "%s", kGrooves[v < 0 ? 0 : v > 3 ? 3 : v]); break;
        default: std::snprintf (o, 16, "%d", v); break;
    }
}
inline int icon (float x, float y)
{   // [uipolish] even notes (dark) over a long-short pair (light); filled, inside stock's 42 x 37 icon box (x 7.5 .. 49.5, y 10 .. 47)
    using namespace fx::icon;
    if (rbox (x, y, 8.0f, 12.0f, 27.0f, 22.0f, 2.0f) || rbox (x, y, 30.5f, 12.0f, 49.0f, 22.0f, 2.0f)) return 2;
    if (rbox (x, y, 8.0f, 33.0f, 34.0f, 43.0f, 2.0f) || rbox (x, y, 37.5f, 33.0f, 49.0f, 43.0f, 2.0f)) return 1;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 7; x.treeName = "Swing"; x.name = "SWING"; x.rowName = "SWING";
        x.numParams = kParams;
        x.params[Amount] = { "SWING", 50, 75, 58, nullptr };
        x.params[Grid] = { "GRID", 0, 2, 1, kGrids };
        x.params[Groove] = { "GROOVE", 0, 3, 0, kGrooves };
        x.params[Drunk] = { "DRUNK", 0, 12, 4, nullptr };
        x.stateBytes = (int) sizeof (State);
        x.init = init; x.process = process; x.stop = stop; x.format = format; x.icon = icon; x.shown = shown;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "%d%%", (int) v[Amount]); };
        return x;
    }();
    return d;
}
static const Registrar reg (&def());
}}
