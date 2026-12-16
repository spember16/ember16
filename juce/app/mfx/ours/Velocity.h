// [midifx] VELOCITY: curve, rate (0..200 %), offset (-127..+127), random (+/- amount). uid 2.
// v' = clamp (1, 127, 127 * (v / 127) ^ (2 ^ (-CURVE / 50)) * RATE / 100 + OFFSET + random(-RANDOM .. +RANDOM)).
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace velfx {
enum { Rate, Offset, Random, Curve, kParams };

inline int apply (int v, const int32_t* p, Rng& rng)
{
    double x = v / 127.0;
    if (p[Curve] != 0) x = std::pow (x, std::pow (2.0, -p[Curve] / 50.0));
    double y = x * 127.0 * p[Rate] / 100.0 + p[Offset];
    if (p[Random] > 0) y += (int) (rng.next() % (uint32_t) (2 * p[Random] + 1)) - p[Random];
    const int r = (int) std::lround (y);
    return r < 1 ? 1 : r > 127 ? 127 : r;
}
inline void process (void*, const int32_t* p, const Ctx&, Rng& rng, const Ev* in, int nin, Emit& em)
{
    for (int i = 0; i < nin; ++i)
    {
        Ev e = in[i];
        if (e.kind == On) e.vel = (uint8_t) apply (e.vel, p, rng);
        em.now (e);
    }
}
inline void format (char* o, int k, int v, const int32_t*)
{
    if (k == Rate) std::snprintf (o, 16, "%d%%", v);
    else if (k == Offset || k == Curve) std::snprintf (o, 16, "%+d", v);
    else std::snprintf (o, 16, "%d", v);
}
inline int icon (float x, float y)
{   // [uipolish] three bars of rising height; filled, inside stock's 42 x 37 icon box (x 7.5 .. 49.5, y 10 .. 47)
    using namespace fx::icon;
    if (box (x, y, 9.0f, 34.0f, 19.0f, 47.0f) || box (x, y, 23.5f, 22.0f, 33.5f, 47.0f) || box (x, y, 38.0f, 10.0f, 48.0f, 47.0f)) return 1;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 2; x.treeName = "Velocity"; x.name = "VELOCITY"; x.rowName = "VELOCITY";
        x.numParams = kParams;
        x.params[Rate] = { "RATE", 0, 200, 100, nullptr };
        x.params[Offset] = { "OFFSET", -127, 127, 0, nullptr };
        x.params[Random] = { "RANDOM", 0, 127, 0, nullptr };
        x.params[Curve] = { "CURVE", -100, 100, 0, nullptr };
        x.process = process; x.format = format; x.icon = icon;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "%d%%", (int) v[Rate]); };
        return x;
    }();
    return d;
}
static const Registrar reg (&def());
}}
