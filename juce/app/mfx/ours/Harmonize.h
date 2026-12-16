// [midifx] HARMONIZER (user 2026-12-14): every note gets up to three more voices, VOICE 1..3 steps away (MASTER KEY
// scale degrees with SCALE ON: +2 = a third, +4 = a fifth, +7 = an octave; semitones with SCALE OFF or no key set; 0 =
// that voice off), at LEVEL % of the note's velocity. DRY OFF plays only the voices. A voice outside 0..127 is left out.
// Held notes (pads, MIDI in): the voices end with the note (their ids are kept until its Off). uid 9.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace harmfx {
enum { Voice1, Voice2, Voice3, Scale, Level, Dry, kParams };
static const char* const kOnOff[] = { "OFF", "ON" };

struct Held { uint32_t id = 0; uint32_t gen[3] {}; uint8_t key[3] {}; };
struct State { Held h[48]; };

inline void init (void* st) { new (st) State(); }
inline void process (void* stp, const int32_t* p, const Ctx& c, Rng&, const Ev* in, int nin, Emit& em)
{
    auto& s = *static_cast<State*> (stp);
    for (int i = 0; i < nin; ++i)
    {
        const Ev& e = in[i];
        if (e.kind == Off)
        {
            if (p[Dry]) em.now (e);
            for (auto& h : s.h)
                if (h.id == e.id && h.id != 0)
                {
                    for (int v = 0; v < 3; ++v) if (h.gen[v]) { Ev x = e; x.id = h.gen[v]; x.key = h.key[v]; em.now (x); }
                    h = Held();
                }
            continue;
        }
        if (p[Dry]) em.now (e);
        Held* slot = nullptr;
        if (e.len < 0) for (auto& h : s.h) if (h.id == 0) { slot = &h; slot->id = e.id; break; }
        const int vel = std::max (1, std::min (127, (int) std::lround (e.vel * (p[Level] < 1 ? 1 : p[Level]) / 100.0)));
        for (int v = 0; v < 3; ++v)
        {
            const int st = p[Voice1 + v];
            if (st == 0) continue;
            const int k = p[Scale] ? stepPitch (e.key, st, c.keyRoot, c.keyMinor) : stepPitch (e.key, st, -1, false);
            if (k < 0) continue;
            Ev x = e;
            x.key = (uint8_t) k; x.vel = (uint8_t) vel; x.id = c.newId();
            em.now (x);
            if (slot != nullptr) { slot->gen[v] = x.id; slot->key[v] = x.key; }
        }
    }
}
inline void stop (void* st) { new (st) State(); }
inline void format (char* o, int k, int v, const int32_t* all)
{
    if (k <= Voice3) { if (v == 0) std::snprintf (o, 16, "OFF"); else std::snprintf (o, 16, all[Scale] ? "%+d STEP" : "%+d ST", v); }
    else if (k == Level) std::snprintf (o, 16, "%d%%", v);
    else std::snprintf (o, 16, "%s", kOnOff[v ? 1 : 0]);
}
inline int icon (float x, float y)
{   // three stacked notes (a chord); filled, inside stock's 42 x 37 icon box
    using namespace fx::icon;
    if (disc (x, y, 22.0f, 40.0f, 6.5f)) return 1;
    if (disc (x, y, 30.0f, 29.0f, 6.5f)) return 1;
    if (disc (x, y, 38.0f, 18.0f, 6.5f)) return 2;
    if (box (x, y, 43.0f, 12.0f, 45.5f, 18.0f) || box (x, y, 35.0f, 23.0f, 37.5f, 29.0f) || box (x, y, 27.0f, 34.0f, 29.5f, 40.0f)) return 1;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 9; x.treeName = "Harmonize"; x.name = "HARMONIZER"; x.rowName = "HARM";
        x.numParams = kParams;
        x.params[Voice1] = { "VOICE 1", -14, 14, 2, nullptr };
        x.params[Voice2] = { "VOICE 2", -14, 14, 4, nullptr };
        x.params[Voice3] = { "VOICE 3", -14, 14, 0, nullptr };
        x.params[Scale] = { "SCALE", 0, 1, 1, kOnOff };
        x.params[Level] = { "LEVEL", 10, 100, 80, nullptr };
        x.params[Dry] = { "DRY", 0, 1, 1, kOnOff };
        x.stateBytes = (int) sizeof (State); x.init = init; x.stop = stop;
        x.process = process; x.format = format; x.icon = icon;
        x.summary = [] (char* o, const int32_t* v)
        {
            int n = 0; for (int k = Voice1; k <= Voice3; ++k) n += v[k] != 0;
            std::snprintf (o, 16, "+%d", n);
        };
        return x;
    }();
    return d;
}
static_assert (sizeof (State) <= kStateBytes, "HARMONIZER state");
static const Registrar reg (&def());
}}
