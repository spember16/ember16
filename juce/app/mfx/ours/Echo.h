// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midifx] NOTE ECHO (MIDI delay): the note plays, then REPEATS more times, each TIME later (synced: the 16 lengths of
// fx/EchoTimes.h, 1/8 .. 8/1 of a beat with triplets and dotted [echotimes]: rows 0..12 are 1.1.x's 1/32 .. 1/2, the same
// stored numbers; or ms on the SHIFT layer with SYNC OFF), FEEDBACK = velocity lost per repeat (%), PITCH = steps
// per repeat (semitones, or MASTER KEY scale degrees with SCALE ON), GATE = repeat length (% of the note's length; a
// held note: % of the echo time). A repeat that would fall under velocity 1 or outside 0..127 ends the echo. uid 4.
#pragma once
#include "../Core.h"
#include "../../fx/EchoTimes.h"

namespace mfx { namespace echofx {
enum { Repeats, Time, Feedback, Pitch, Gate, Scale, Sync, Ms, kParams };
static const char* const kOnOff[] = { "OFF", "ON" };

inline const fx::EchoTime& entry (int i) { return fx::kEchoTimes[i < 0 ? 0 : i >= fx::kEchoRows ? fx::kEchoRows - 1 : i]; }
inline double timeSteps (int i) { return entry (i).beats * 4.0; }        // steps = 16ths

inline void process (void*, const int32_t* p, const Ctx& c, Rng&, const Ev* in, int nin, Emit& em)
{
    const bool sync = p[Sync] != 0;
    const double tSteps = sync ? timeSteps (p[Time]) : p[Ms] * 44.1 / c.sps;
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
        case Time: std::snprintf (o, 16, "%s", entry (v).text); break;
        case Feedback: case Gate: std::snprintf (o, 16, "%d%%", v); break;
        case Pitch: std::snprintf (o, 16, "%+d", v); break;
        case Scale: case Sync: std::snprintf (o, 16, "%s", kOnOff[v ? 1 : 0]); break;
        case Ms: std::snprintf (o, 16, "%dms", v); break;
        default: std::snprintf (o, 16, "%d", v); break;
    }
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 4; x.treeName = "NoteEcho"; x.name = "NOTE ECHO"; x.rowName = "ECHO";
        x.numParams = kParams;
        x.params[Repeats] = { "REPEATS", 1, 16, 3, nullptr };
        x.params[Time] = { "TIME", 0, fx::kEchoRows - 1, 6, nullptr };   // default 1/2 beat (an 1/8 note)
        x.params[Feedback] = { "FEEDBACK", 0, 100, 25, nullptr };
        x.params[Pitch] = { "PITCH", -12, 12, 0, nullptr };
        x.params[Gate] = { "GATE", 10, 200, 100, nullptr };
        x.params[Scale] = { "SCALE", 0, 1, 0, kOnOff };
        x.params[Sync] = { "SYNC", 0, 1, 1, kOnOff };
        x.params[Ms] = { "TIME MS", 10, 2000, 250, nullptr };
        x.process = process; x.format = format; x.shown = shown;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "x%d", (int) v[Repeats]); };
        return x;
    }();
    return d;
}
static const Registrar reg (&def());
}}
