// [midifx] SHIFT: moves notes in time by up to one step either way, in ticks (24 a step = 96 PPQ, follows the tempo)
// or ms (capped at one step at the current tempo). uid 3.
//   later (+): every note (sequencer, pads, MIDI in) waits in the slot's queue; its release moves with it.
//   earlier (-): the sequencer's look-ahead - the clock plays this track's steps early (SeqCore Clock::trackShift, the
//     same mechanism as a negative step OFFSET, step locks and CC locks included). Pads / MIDI in cannot be played
//     before they happen: they pass unshifted. A step at the very start of PLAY that would sound before the start is
//     dropped (as a negative OFFSET on step 1: the next pass plays it).
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace shiftfx {
constexpr int kUid = 3;
enum { Mode, Ticks, Ms, kParams };
static const char* const kModes[] = { "TICK", "MS" };

inline double steps (const int32_t* p, double sps)           // signed steps, clamped to +/- 1 step
{
    double s = p[Mode] == 1 ? p[Ms] * 44.1 / (sps > 1.0 ? sps : 1.0) : p[Ticks] / 24.0;
    return s < -1.0 ? -1.0 : s > 1.0 ? 1.0 : s;
}
inline double earlySteps (const int32_t* p, double sps) { const double s = steps (p, sps); return s < 0.0 ? s : 0.0; }

inline void process (void*, const int32_t* p, const Ctx& c, Rng&, const Ev* in, int nin, Emit& em)
{
    const double s = steps (p, c.sps);
    for (int i = 0; i < nin; ++i)
    {
        if (s <= 0.0) { em.now (in[i]); continue; }         // earlier: done by the clock (sequencer) / not possible (live)
        if (p[Mode] == 0) em.atSteps (in[i], in[i].off / c.sps + s);
        else em.at (in[i], in[i].off + s * c.sps);
    }
}
inline bool shown (int k, const int32_t* all) { return k == Mode || (k == Ticks ? all[Mode] == 0 : all[Mode] == 1); }
inline void format (char* o, int k, int v, const int32_t*)
{
    if (k == Mode) std::snprintf (o, 16, "%s", kModes[v ? 1 : 0]);
    else if (k == Ticks) std::snprintf (o, 16, "%+d", v);
    else std::snprintf (o, 16, "%+dms", v);
}
inline int icon (float x, float y)
{   // [uipolish] a note bar and an arrow both ways; filled, inside stock's 42 x 37 icon box (x 7.5 .. 49.5, y 10 .. 47)
    using namespace fx::icon;
    if (rbox (x, y, 17.0f, 11.0f, 40.0f, 27.0f, 3.0f)) return 1;
    if (box (x, y, 13.0f, 36.0f, 44.0f, 39.0f)) return 2;
    if (tri (x, y, 7.5f, 37.5f, 15.0f, 30.5f, 15.0f, 44.5f) || tri (x, y, 49.5f, 37.5f, 42.0f, 30.5f, 42.0f, 44.5f)) return 2;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = kUid; x.treeName = "Shift"; x.name = "SHIFT"; x.rowName = "SHIFT";
        x.numParams = kParams;
        x.params[Mode] = { "MODE", 0, 1, 0, kModes };
        x.params[Ticks] = { "TICKS", -24, 24, 0, nullptr };
        x.params[Ms] = { "TIME", -250, 250, 0, nullptr };
        x.process = process; x.format = format; x.icon = icon; x.shown = shown;
        x.summary = [] (char* o, const int32_t* v) { if (v[Mode]) std::snprintf (o, 16, "%+dms", (int) v[Ms]); else std::snprintf (o, 16, "%+d", (int) v[Ticks]); };
        return x;
    }();
    return d;
}
static const Registrar reg (&def());
}}
