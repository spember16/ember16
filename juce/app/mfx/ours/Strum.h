// [midifx] STRUM (user 2026-12-14): notes that start together (a chord step, a harmonized note, a chord played within
// 25 ms) are spread out TIME ms apart: UP (low to high), DOWN, ALTERNATE (up, then down on the next chord) or RANDOM.
// RAMP changes the velocity from string to string (% per note, + = louder). Chords started in one block are sorted
// by DIRECTION; a played chord's later notes join in arrival order. A held note's release moves with it, so a quick
// release never ends a note before it starts. uid 11.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace strumfx {
enum { Time, Direction, Ramp, kParams };
static const char* const kDirs[] = { "UP", "DOWN", "ALTERNATE", "RANDOM" };
constexpr int kWindow = 1102;                                 // 25 ms at 44.1 kHz: notes this close form one chord

struct Moved { uint32_t id = 0; int32_t delay = 0; };
struct State
{
    int64_t groupAt = -1000000;                               // absolute sample of the chord's first note
    int idx = 0;                                              // notes so far in this chord
    bool down = false;                                        // ALTERNATE: this chord goes down
    Moved m[64];
};

inline void init (void* st) { new (st) State(); }
inline void process (void* stp, const int32_t* p, const Ctx& c, Rng& rng, const Ev* in, int nin, Emit& em)
{
    if (nin <= 0) return;                                     // idle blocks: nothing to do (no note buffer)
    auto& s = *static_cast<State*> (stp);
    const double tSamples = (p[Time] < 0 ? 0 : p[Time]) * 44.1;
    // this block's note-ons (as indices into in) at one offset, sorted by the direction (stable for the rest)
    int ons[kBlockMax]; int no = 0;
    for (int i = 0; i < nin; ++i)
    {
        const Ev& e = in[i];
        if (e.kind == On) { if (no < kBlockMax) ons[no++] = i; continue; }
        int32_t d = 0;                                        // a release follows its note's delay
        for (auto& mv : s.m) if (mv.id == e.id && mv.id != 0) { d = mv.delay; mv = Moved(); break; }
        em.at (e, e.off + d);
    }
    for (int a = 0; a < no;)
    {
        int b = a + 1;
        while (b < no && in[ons[b]].off == in[ons[a]].off) ++b;      // [a, b) start on one sample
        const int64_t at = c.t0 + in[ons[a]].off;
        if (at - s.groupAt > kWindow)
        {   // a new chord
            s.groupAt = at; s.idx = 0;
            if (p[Direction] == 2) s.down = ! s.down;
        }
        const int dir = p[Direction] == 2 ? (s.down ? 1 : 0) : p[Direction];
        if (dir == 0) std::stable_sort (ons + a, ons + b, [in] (int x, int y) { return in[x].key < in[y].key; });
        else if (dir == 1) std::stable_sort (ons + a, ons + b, [in] (int x, int y) { return in[x].key > in[y].key; });
        else for (int k = b - 1; k > a; --k) { const int j = a + rng.below (k - a + 1); std::swap (ons[k], ons[j]); }
        for (int k = a; k < b; ++k)
        {
            Ev e = in[ons[k]];
            const double when = (double) (s.groupAt - c.t0) + s.idx * tSamples;   // from this block's start
            const int32_t delay = (int32_t) std::max (0.0, when - e.off);
            const int v = (int) std::lround (e.vel * (1.0 + p[Ramp] * s.idx / 100.0));
            e.vel = (uint8_t) std::max (1, std::min (127, v));
            if (e.len < 0 && delay > 0)
                for (auto& mv : s.m) if (mv.id == 0) { mv.id = e.id; mv.delay = delay; break; }
            em.at (e, e.off + delay);
            ++s.idx;
        }
        a = b;
    }
}
inline void stop (void* st) { auto& s = *static_cast<State*> (st); for (auto& mv : s.m) mv = Moved(); s.groupAt = -1000000; s.idx = 0; }
inline void format (char* o, int k, int v, const int32_t*)
{
    if (k == Time) std::snprintf (o, 16, "%dms", v);
    else if (k == Ramp) std::snprintf (o, 16, "%+d%%", v);
    else std::snprintf (o, 16, "%s", kDirs[v < 0 || v > 3 ? 0 : v]);
}
inline int icon (float x, float y)
{   // four strings and a stroke across them; filled, inside stock's 42 x 37 icon box
    using namespace fx::icon;
    for (int k = 0; k < 4; ++k) if (box (x, y, 11.0f + k * 10.0f, 11.0f, 13.0f + k * 10.0f, 46.0f)) return 2;
    if (segDist (x, y, 8.0f, 40.0f, 48.0f, 16.0f) < 2.6f) return 1;
    if (tri (x, y, 50.0f, 14.5f, 41.0f, 14.0f, 45.5f, 22.0f)) return 1;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 11; x.treeName = "Strum"; x.name = "STRUM"; x.rowName = "STRUM";
        x.numParams = kParams;
        x.params[Time] = { "TIME", 0, 250, 30, nullptr };
        x.params[Direction] = { "DIRECTION", 0, 3, 0, kDirs };
        x.params[Ramp] = { "RAMP", -40, 40, 0, nullptr };
        x.stateBytes = (int) sizeof (State); x.init = init; x.stop = stop;
        x.process = process; x.format = format; x.icon = icon;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "%dms", (int) v[Time]); };
        return x;
    }();
    return d;
}
static_assert (sizeof (State) <= kStateBytes, "STRUM state");
static const Registrar reg (&def());
}}
