// [midifx] QUANTIZER (user 2026-12-14): every note that is not in the SCALE moves onto it: to the NEAREST scale note
// (a tie goes down), always UP or always DOWN. SCALE KEY = the MASTER KEY's major / natural minor (no key set: notes
// pass unchanged); the others use ROOT (KEY = the MASTER KEY's root, else C..B). A note pushed outside 0..127 is
// dropped. Its release follows it by id (as PITCH). uid 10.
#pragma once
#include "../Core.h"
#include "../../fx/IconShapes.h"

namespace mfx { namespace quantfx {
enum { Scale, Root, Mode, kParams };
static const char* const kScales[] = { "KEY", "MAJOR", "MINOR", "DORIAN", "MIXOLYDIAN", "PENTA MAJ", "PENTA MIN", "BLUES", "HARM MINOR" };
static const char* const kRoots[] = { "KEY", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static const char* const kModes[] = { "NEAREST", "UP", "DOWN" };
constexpr int kNumScales = 9;

// pitch-class masks (bit 0 = the root)
inline uint16_t mask (int s, bool minor)
{
    auto m = [] (std::initializer_list<int> pcs) { uint16_t r = 0; for (int pc : pcs) r = (uint16_t) (r | (1u << pc)); return r; };
    switch (s)
    {
        case 0: return minor ? m ({ 0, 2, 3, 5, 7, 8, 10 }) : m ({ 0, 2, 4, 5, 7, 9, 11 });
        case 1: return m ({ 0, 2, 4, 5, 7, 9, 11 });
        case 2: return m ({ 0, 2, 3, 5, 7, 8, 10 });
        case 3: return m ({ 0, 2, 3, 5, 7, 9, 10 });
        case 4: return m ({ 0, 2, 4, 5, 7, 9, 10 });
        case 5: return m ({ 0, 2, 4, 7, 9 });
        case 6: return m ({ 0, 3, 5, 7, 10 });
        case 7: return m ({ 0, 3, 5, 6, 7, 10 });
        default: return m ({ 0, 2, 3, 5, 7, 8, 11 });
    }
}
// the key on the scale for `key` (-1 = none in 0..127); root -1 = no scale (unchanged)
inline int snap (int key, uint16_t m, int root, int mode)
{
    if (root < 0 || m == 0) return key;
    auto in = [&] (int k) { return k >= 0 && k <= 127 && (m >> (((k - root) % 12 + 12) % 12) & 1u); };
    if (in (key)) return key;
    for (int d = 1; d <= 11; ++d)
    {
        if (mode != 1 && in (key - d)) return key - d;     // NEAREST (tie: down) / DOWN
        if (mode != 2 && in (key + d)) return key + d;     // NEAREST / UP
    }
    return -1;
}

inline void process (void*, const int32_t* p, const Ctx& c, Rng&, const Ev* in, int nin, Emit& em)
{
    const int s = p[Scale] < 0 || p[Scale] >= kNumScales ? 0 : p[Scale];
    const int root = s == 0 ? c.keyRoot : p[Root] == 0 ? (c.keyRoot >= 0 ? c.keyRoot : 0) : p[Root] - 1;
    const uint16_t m = mask (s, s == 0 && c.keyMinor);
    for (int i = 0; i < nin; ++i)
    {
        Ev e = in[i];
        if (e.kind == On)
        {
            const int k = snap (e.key, m, root, p[Mode]);
            if (k < 0) continue;
            e.key = (uint8_t) k;
        }
        em.now (e);
    }
}
inline bool shown (int k, const int32_t* all) { return k != Root || all[Scale] != 0; }
inline int icon (float x, float y)
{   // a note dropping onto a line (snapped); filled, inside stock's 42 x 37 icon box
    using namespace fx::icon;
    if (box (x, y, 9.0f, 38.0f, 48.0f, 41.0f)) return 2;
    if (box (x, y, 9.0f, 26.0f, 48.0f, 28.0f)) return 2;
    if (disc (x, y, 28.5f, 32.5f, 6.0f)) return 1;
    if (tri (x, y, 28.5f, 22.0f, 23.0f, 14.0f, 34.0f, 14.0f)) return 1;
    return 0;
}
inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.uid = 10; x.treeName = "Quantize"; x.name = "QUANTIZER"; x.rowName = "QUANT";
        x.numParams = kParams;
        x.params[Scale] = { "SCALE", 0, kNumScales - 1, 0, kScales };
        x.params[Root] = { "ROOT", 0, 12, 0, kRoots };
        x.params[Mode] = { "MODE", 0, 2, 0, kModes };
        x.process = process; x.icon = icon; x.shown = shown;
        x.summary = [] (char* o, const int32_t* v) { std::snprintf (o, 16, "%s", kScales[v[Scale] < 0 || v[Scale] >= kNumScales ? 0 : v[Scale]]); };
        return x;
    }();
    return d;
}
static const Registrar reg (&def());
}}
