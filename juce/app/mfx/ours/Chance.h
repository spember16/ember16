// [midifx] CHANCE (user 2026-12-14): each note plays with CHANCE % (seeded per track and slot: the same from every
// PLAY), and EVERY n lets only every nth note through (1 = all; counted before the chance). A left-out note's release
// passes and finds no note (harmless). uid 13.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace chancefx {
enum { Chance, Every, kParams };

struct State { int count = 0; };

inline void init (void* st) { new (st) State(); }
inline void process (void* stp, const int32_t* p, const Ctx&, Rng& rng, const Ev* in, int nin, Emit& em)
{
    auto& s = *static_cast<State*> (stp);
    const int every = p[Every] < 1 ? 1 : p[Every];
    for (int i = 0; i < nin; ++i)
    {
        const Ev& e = in[i];
        if (e.kind == On)
        {
            const bool turn = s.count++ % every == 0;
            const bool lucky = p[Chance] >= 100 || (int) (rng.next() % 100u) < p[Chance];   // always one draw: stable
            if (! turn || ! lucky) continue;
        }
        em.now (e);
    }
}
inline void stop (void* st) { static_cast<State*> (st)->count = 0; }
inline void format (char* o, int k, int v, const int32_t*)
{
    if (k == Chance) std::snprintf (o, 16, "%d%%", v);
    else if (v <= 1) std::snprintf (o, 16, "ALL");
    else std::snprintf (o, 16, "1 IN %d", v);
}
inline int icon (float x, float y)
{   // a die face (five pips); filled, inside stock's 42 x 37 icon box
    using namespace fx::icon;
    const bool pip = disc (x, y, 19.0f, 18.5f, 3.6f) || disc (x, y, 38.0f, 18.5f, 3.6f) || disc (x, y, 28.5f, 28.5f, 3.6f)
                  || disc (x, y, 19.0f, 38.5f, 3.6f) || disc (x, y, 38.0f, 38.5f, 3.6f);
    if (pip) return 2;
    if (rbox (x, y, 11.0f, 10.5f, 46.0f, 46.5f, 5.0f)) return 1;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 13; x.treeName = "Chance"; x.name = "CHANCE"; x.rowName = "CHANCE";
        x.numParams = kParams;
        x.params[Chance] = { "CHANCE", 0, 100, 75, nullptr };
        x.params[Every] = { "EVERY", 1, 8, 1, nullptr };
        x.stateBytes = (int) sizeof (State); x.init = init; x.stop = stop;
        x.process = process; x.format = format; x.icon = icon;
        x.summary = [] (char* o, const int32_t* v) { if (v[Every] > 1) std::snprintf (o, 16, "%d%% 1/%d", (int) v[Chance], (int) v[Every]); else std::snprintf (o, 16, "%d%%", (int) v[Chance]); };
        return x;
    }();
    return d;
}
static const Registrar reg (&def());
}}
