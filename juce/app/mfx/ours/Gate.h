// [midifx] GATE: note length scale (10 % .. 400 %) or a fixed length (note values). uid 1.
// A held note (pad / MIDI in, length unknown until its release): SCALE above 100 % delays the release by the extra
// share of the time it was held; below 100 % a held note is left as played (its end is not known in advance).
// FIXED gives a held note the fixed length and swallows its release.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace gatefx {
enum { Length, Mode, Fixed, kParams };
static const char* const kModes[] = { "SCALE", "FIXED" };
static const char* const kFixed[] = { "1/64", "1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4T", "1/4", "1/2", "1 BAR" };
inline double fixedSteps (int i) { static const double s[10] = { 0.25, 0.5, 2.0 / 3.0, 1.0, 4.0 / 3.0, 2.0, 8.0 / 3.0, 4.0, 8.0, 16.0 }; return s[i < 0 ? 0 : i > 9 ? 9 : i]; }

struct State
{
    struct H { uint32_t id; int64_t at; bool swallow; } held[32];
    int n = 0;
    void add (uint32_t id, int64_t at, bool sw) { if (n < 32) held[n++] = { id, at, sw }; else { held[0] = { id, at, sw }; } }
    int find (uint32_t id) const { for (int i = 0; i < n; ++i) if (held[i].id == id) return i; return -1; }
    void drop (int i) { held[i] = held[--n]; }
};

inline void init (void* st) { new (st) State(); }
inline void process (void* sv, const int32_t* p, const Ctx& c, Rng&, const Ev* in, int nin, Emit& em)
{
    auto& s = *static_cast<State*> (sv);
    const bool fixed = p[Mode] == 1;
    const double pct = (p[Length] < 10 ? 10 : p[Length] > 400 ? 400 : p[Length]) / 100.0;
    for (int i = 0; i < nin; ++i)
    {
        Ev e = in[i];
        if (e.kind == On)
        {
            if (fixed)
            {
                const bool held = e.len < 0;
                e.len = (int32_t) std::lround (fixedSteps (p[Fixed]) * c.sps);
                if (held) s.add (e.id, 0, true);
            }
            else if (e.len > 0) { const double l = e.len * pct; e.len = (int32_t) (l < 32.0 ? 32.0 : l); }
            else if (pct > 1.0) s.add (e.id, c.t0 + e.off, false);
            if (e.len == 0) e.len = 32;
            em.now (e);
            continue;
        }
        const int h = s.find (e.id);                          // an Off
        if (h < 0) { em.now (e); continue; }
        const auto hh = s.held[h];
        s.drop (h);
        if (hh.swallow) continue;
        const double heldFor = (double) (c.t0 + e.off - hh.at);
        em.at (e, e.off + (heldFor > 0.0 ? heldFor * (pct - 1.0) : 0.0));
    }
}
inline void stop (void* sv) { static_cast<State*> (sv)->n = 0; }
inline bool shown (int k, const int32_t* all) { return k == Mode || (k == Length ? all[Mode] == 0 : all[Mode] == 1); }
inline void format (char* o, int k, int v, const int32_t*)
{
    if (k == Length) std::snprintf (o, 16, "%d%%", v);
    else if (k == Mode) std::snprintf (o, 16, "%s", kModes[v ? 1 : 0]);
    else std::snprintf (o, 16, "%s", kFixed[v < 0 ? 0 : v > 9 ? 9 : v]);
}
inline int icon (float x, float y)
{   // [uipolish] a note bar and the arrow it is stretched by; filled, inside stock's 42 x 37 icon box (x 7.5 .. 49.5, y 10 .. 47)
    using namespace fx::icon;
    if (rbox (x, y, 8.0f, 17.0f, 33.0f, 40.0f, 3.0f)) return 1;
    if (box (x, y, 35.0f, 27.0f, 43.0f, 30.0f)) return 2;
    if (tri (x, y, 42.0f, 20.0f, 49.5f, 28.5f, 42.0f, 37.0f)) return 2;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 1; x.treeName = "Gate"; x.name = "GATE"; x.rowName = "GATE";
        x.numParams = kParams;
        x.params[Length] = { "LENGTH", 10, 400, 100, nullptr };
        x.params[Mode] = { "MODE", 0, 1, 0, kModes };
        x.params[Fixed] = { "FIXED", 0, 9, 3, kFixed };
        x.stateBytes = (int) sizeof (State);
        x.init = init; x.process = process; x.stop = stop; x.format = format; x.icon = icon; x.shown = shown;
        x.summary = [] (char* o, const int32_t* v) { if (v[Mode]) std::snprintf (o, 16, "%s", kFixed[v[Fixed] < 0 ? 0 : v[Fixed] > 9 ? 9 : v[Fixed]]); else std::snprintf (o, 16, "%d%%", (int) v[Length]); };
        return x;
    }();
    return d;
}
static_assert (sizeof (State) <= kStateBytes, "GATE state");
static const Registrar reg (&def());
}}
