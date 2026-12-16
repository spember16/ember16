// [midifx] NOTE ECHO (MIDI delay): the note plays, then REPEATS more times, each TIME later (synced 1/32 .. 1/2 with
// triplets / dotted, or ms on the SHIFT layer with SYNC OFF), FEEDBACK = velocity lost per repeat (%), PITCH = steps
// per repeat (semitones, or MASTER KEY scale degrees with SCALE ON), GATE = repeat length (% of the note's length; a
// held note: % of the echo time). A repeat that would fall under velocity 1 or outside 0..127 ends the echo. uid 4.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace echofx {
enum { Repeats, Time, Feedback, Pitch, Gate, Scale, Sync, Ms, kParams };
static const char* const kOnOff[] = { "OFF", "ON" };

inline void process (void*, const int32_t* p, const Ctx& c, Rng&, const Ev* in, int nin, Emit& em)
{
    const bool sync = p[Sync] != 0;
    const double tSteps = sync ? syncSteps (p[Time]) : p[Ms] * 44.1 / c.sps;
    const double tSamples = tSteps * c.sps;
    const int reps = p[Repeats] < 1 ? 1 : p[Repeats] > 16 ? 16 : p[Repeats];
    const double keep = 1.0 - (p[Feedback] < 0 ? 0 : p[Feedback] > 100 ? 100 : p[Feedback]) / 100.0;
    for (int i = 0; i < nin; ++i)
    {
        const Ev& e = in[i];
        em.now (e);                                           // the note itself (and its release) as played
        if (e.kind != On) continue;
        const double base = e.len > 0 ? (double) e.len : tSamples;
        const int32_t len = (int32_t) std::max (32.0, base * (p[Gate] < 10 ? 10 : p[Gate]) / 100.0);
        double vel = e.vel;
        for (int r = 1; r <= reps; ++r)
        {
            vel *= keep;
            const int v = (int) std::lround (vel);
            if (v < 1) break;
            const int k = p[Scale] ? stepPitch (e.key, p[Pitch] * r, c.keyRoot, c.keyMinor) : stepPitch (e.key, p[Pitch] * r, -1, false);
            if (k < 0) break;
            Ev x = e;
            x.kind = On; x.key = (uint8_t) k; x.vel = (uint8_t) (v > 127 ? 127 : v); x.len = len; x.id = c.newId();
            if (sync) em.atSteps (x, e.off / c.sps + r * tSteps);
            else em.at (x, e.off + r * tSamples);
        }
    }
}
inline bool shown (int k, const int32_t* all) { return k == Time ? all[Sync] != 0 : k == Ms ? all[Sync] == 0 : true; }
inline void format (char* o, int k, int v, const int32_t*)
{
    switch (k)
    {
        case Time: std::snprintf (o, 16, "%s", syncName (v)); break;
        case Feedback: case Gate: std::snprintf (o, 16, "%d%%", v); break;
        case Pitch: std::snprintf (o, 16, "%+d", v); break;
        case Scale: case Sync: std::snprintf (o, 16, "%s", kOnOff[v ? 1 : 0]); break;
        case Ms: std::snprintf (o, 16, "%dms", v); break;
        default: std::snprintf (o, 16, "%d", v); break;
    }
}
inline int icon (float x, float y)
{   // [uipolish] a note and three fading copies; filled, inside stock's 42 x 37 icon box (x 7.5 .. 49.5, y 10 .. 47)
    using namespace fx::icon;
    if (disc (x, y, 16.5f, 34.0f, 8.5f)) return 1;
    if (disc (x, y, 30.0f, 27.5f, 6.5f)) return 1;
    if (disc (x, y, 40.5f, 22.5f, 5.0f)) return 2;
    if (disc (x, y, 46.5f, 19.0f, 3.0f)) return 2;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 4; x.treeName = "NoteEcho"; x.name = "NOTE ECHO"; x.rowName = "ECHO";
        x.numParams = kParams;
        x.params[Repeats] = { "REPEATS", 1, 16, 3, nullptr };
        x.params[Time] = { "TIME", 0, kSyncN - 1, 6, nullptr };
        x.params[Feedback] = { "FEEDBACK", 0, 100, 25, nullptr };
        x.params[Pitch] = { "PITCH", -12, 12, 0, nullptr };
        x.params[Gate] = { "GATE", 10, 200, 100, nullptr };
        x.params[Scale] = { "SCALE", 0, 1, 0, kOnOff };
        x.params[Sync] = { "SYNC", 0, 1, 1, kOnOff };
        x.params[Ms] = { "TIME MS", 10, 2000, 250, nullptr };
        x.process = process; x.format = format; x.icon = icon; x.shown = shown;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "x%d", (int) v[Repeats]); };
        return x;
    }();
    return d;
}
static const Registrar reg (&def());
}}
