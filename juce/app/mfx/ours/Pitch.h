// [midifx] PITCH: transpose every note that reaches it (echoes / arp notes included) by -24..+24 semitones, or by
// scale degrees of the MASTER KEY with SCALE ON (major / natural minor; chromatic when no key is set), plus RANDOM: a
// random offset of 0..RANDOM steps (same unit) up or down per note, seeded per track and slot (reproducible from PLAY).
// A note pushed outside 0..127 is dropped (with its release). A held note's release follows its note by id. uid 8.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace pitchfx {
enum { Transpose, Scale, Random, kParams };
static const char* const kOnOff[] = { "OFF", "ON" };

inline void process (void*, const int32_t* p, const Ctx& c, Rng& rng, const Ev* in, int nin, Emit& em)
{
    for (int i = 0; i < nin; ++i)
    {
        Ev e = in[i];
        if (e.kind == On)
        {
            int st = p[Transpose];
            if (p[Random] > 0) st += (int) (rng.next() % (uint32_t) (2 * p[Random] + 1)) - p[Random];
            const int k = p[Scale] ? stepPitch (e.key, st, c.keyRoot, c.keyMinor) : stepPitch (e.key, st, -1, false);
            if (k < 0) continue;                              // outside 0..127: dropped (its Off finds no note: harmless)
            e.key = (uint8_t) k;
        }
        em.now (e);
    }
}
inline void format (char* o, int k, int v, const int32_t*)
{
    if (k == Transpose) std::snprintf (o, 16, "%+d", v);
    else if (k == Scale) std::snprintf (o, 16, "%s", kOnOff[v ? 1 : 0]);
    else std::snprintf (o, 16, "%d", v);
}
inline int icon (float x, float y)
{   // [uipolish] a note moved up; filled, inside stock's 42 x 37 icon box (x 7.5 .. 49.5, y 10 .. 47)
    using namespace fx::icon;
    if (disc (x, y, 17.5f, 38.0f, 7.5f)) return 2;
    if (disc (x, y, 39.5f, 19.0f, 7.5f)) return 1;
    if (segDist (x, y, 17.5f, 38.0f, 39.5f, 19.0f) < 2.5f) return 1;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 8; x.treeName = "Pitch"; x.name = "PITCH"; x.rowName = "PITCH";
        x.numParams = kParams;
        x.params[Transpose] = { "TRANSPOSE", -24, 24, 0, nullptr };
        x.params[Scale] = { "SCALE", 0, 1, 0, kOnOff };
        x.params[Random] = { "RANDOM", 0, 12, 0, nullptr };
        x.process = process; x.format = format; x.icon = icon;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "%+d%s", (int) v[Transpose], v[Random] ? "~" : ""); };
        return x;
    }();
    return d;
}
static const Registrar reg (&def());
}}
