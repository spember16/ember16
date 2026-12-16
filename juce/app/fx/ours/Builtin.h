// [fxapps] Our effects from before the one-file scheme, registered with the numbers 1.62 / 1.63 gave them (picker
// position, stock picker code / Track Menu picture index, LFO offset base in 100 * (slot + 1) + off). These numbers
// are in saved projects: never change them. The Units stay where they are (Reverb.h, TapeEcho.h, stock/Extras.h).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../FxDef.h"
#include "../IconShapes.h"
#include "Reverb.h"
#include "TapeEcho.h"
#include "../stock/StockFx.h"

namespace fx { namespace ours { namespace builtin {
// [fxvis] value text with units for our effects (mirrors the DSP mappings in stock/Extras.h and Reverb.h; percent-like
// 0..100 knobs stay bare numbers like stock's MIX RATIO / FEEDBACK). out >= 16 bytes.
inline void hzText (char* o, double f)
{
    if (f >= 1000.0) std::snprintf (o, 16, "%.1fkHz", f / 1000.0);
    else if (f >= 100.0) std::snprintf (o, 16, "%.0fHz", f);
    else if (f >= 10.0) std::snprintf (o, 16, "%.1fHz", f);
    else std::snprintf (o, 16, "%.2fHz", f);
}
// LFO RATE knob (stock::lfoHz): FREE = Hz, SYNC = the cycle length as a note value
inline void rateText (char* o, int v, bool sync)
{
    const float n = v / 100.0f;
    if (! sync) { hzText (o, 0.05 * std::pow (400.0, (double) n)); return; }
    static const char* const names[8] = { "1/16", "1/8", "1/4", "1/2", "1BAR", "2BAR", "4BAR", "8BAR" };   // kLfoSync beats
    std::snprintf (o, 16, "%s", names[std::clamp ((int) std::floor (n * 7.0f + 0.5f), 0, 7)]);
}
inline void reverbFormat (char* o, int k, int v, const int*, double)
{
    if (k == 0) std::snprintf (o, 16, "%dms", (int) std::lround (v * 0.8));   // plate_core rv_tune: 0..80 ms
    else std::snprintf (o, 16, "%d", v);
}
inline void ringModFormat (char* o, int k, int v, const int* all, double)
{
    if (k == 0) hzText (o, 20.0 * std::pow (250.0, v / 100.0));             // carrier 20 Hz .. 5 kHz
    else if (k == 2) rateText (o, v, all != nullptr && all[6] != 0);       // wobble LFO
    else if (k == 6) std::snprintf (o, 16, "%s", v ? "ON" : "OFF");
    else std::snprintf (o, 16, "%d", v);
}
inline void lfoGainFormat (char* o, int k, int v, const int* all, double)  // TREMOLO, AUTO PAN
{
    if (k == 0) rateText (o, v, all != nullptr && all[6] != 0);
    else if (k == 6) std::snprintf (o, 16, "%s", v ? "ON" : "OFF");
    else std::snprintf (o, 16, "%d", v);
}
inline void autoWahFormat (char* o, int k, int v, const int*, double)
{
    switch (k)
    {
        case 0: std::snprintf (o, 16, "%.0fdB", v * 0.36); break;           // SENS 0..36 dB ([uipolish] unipolar: no "+")
        case 1: hzText (o, 100.0 * std::pow (10.0, v / 100.0)); break;      // 100 Hz .. 1 kHz
        case 2: std::snprintf (o, 16, "%.1foct", v * 0.05); break;          // RANGE 0..5 octaves
        case 3: std::snprintf (o, 16, "%.1f", 0.7 + 9.3 * v / 100.0); break;   // RESONANCE = Q
        default: std::snprintf (o, 16, "%d", v); break;
    }
}
inline void limiterFormat (char* o, int k, int v, const int*, double)
{
    if (k == 0) std::snprintf (o, 16, "%ddB", v);                           // [uipolish] GAIN 0..24 dB: unipolar, no "+"
    else if (k == 1) std::snprintf (o, 16, v ? "%.1fdB" : "0.0dB", v * 0.1);
    else std::snprintf (o, 16, "%dms", v);
}

// [uipolish] code-drawn icons that replace stock's spare art on the page, the picker and the TRACK MENU row (the stock
// codes / Track Menu indices below stay: they are in saved projects). AUTO WAH's spare picture was AUTO PAN's circles
// again; TREMOLO's (a note, 48 px tall) overran stock's 42 x 37 icon box.
inline int autoWahIcon (float x, float y)          // a resonant band-pass peak (light) over a sweep arrow (dark)
{
    using namespace fx::icon;
    if (box (x, y, 8.0f, 34.0f, 49.0f, 37.0f)) return 1;                                   // the filter's floor
    if (x >= 10.0f && x <= 47.0f && y < 34.0f && y >= 37.0f - 26.0f * std::exp (-(x - 28.5f) * (x - 28.5f) / 22.0f)) return 1;
    if (box (x, y, 13.0f, 42.0f, 44.0f, 44.0f)) return 2;                                  // the sweep: <-->
    if (tri (x, y, 7.5f, 43.0f, 14.0f, 39.0f, 14.0f, 47.0f) || tri (x, y, 49.5f, 43.0f, 43.0f, 39.0f, 43.0f, 47.0f)) return 2;
    return 0;
}
inline int tremoloIcon (float x, float y)          // bars whose height follows one LFO cycle (the gain going up and down)
{
    using namespace fx::icon;
    for (int i = 0; i < 8; ++i)
    {
        const float x0 = 8.0f + i * 5.4f, hh = 4.0f + 14.5f * (0.5f + 0.5f * std::cos (6.2831853f * (i + 0.5f) / 8.0f - 3.1415927f));
        if (box (x, y, x0, 28.5f - hh, x0 + 3.5f, 28.5f + hh)) return 1;
    }
    return 0;
}

inline Def make (const TypeInfo& t, int order, int code, int tm, int lfo, const char* iconFile = nullptr, FormatFn f = nullptr)
{
    Def d;
    d.type = &t; d.pickerOrder = order; d.pickerCode = code; d.tmIndex = tm; d.lfoOffBase = lfo; d.iconFile = iconFile; d.format = f;
    return d;
}
inline const Def& reverb()   { static const Def d = make (reverbType(), 11, 0xb, 11, 56, nullptr, reverbFormat); return d; }
inline const Def& tapeEcho() { static const Def d = make (tapeEchoType(), 12, -1, -1, 62, "fx_tapeecho", tapeEchoFormat); return d; }
inline const Def& ringMod()  { static const Def d = make (fx::stock::kRingModType, 13, 4, 4, 68, nullptr, ringModFormat); return d; }
inline const Def& tremolo()  { static const Def d = [] { Def x = make (fx::stock::kTremoloType, 14, 5, 5, 74, nullptr, lfoGainFormat); x.icon = tremoloIcon; return x; }(); return d; }
inline const Def& autoPan()  { static const Def d = make (fx::stock::kAutoPanType, 15, 6, 6, 80, nullptr, lfoGainFormat); return d; }
inline const Def& autoWah()  { static const Def d = [] { Def x = make (fx::stock::kAutoWahType, 16, 7, 7, 86, nullptr, autoWahFormat); x.icon = autoWahIcon; return x; }(); return d; }
inline const Def& limiter()  { static const Def d = make (fx::stock::kLimiterType, 17, 0xf, 15, 92, nullptr, limiterFormat); return d; }
}}}

SP16_REGISTER_FX (BuiltinReverb, fx::ours::builtin::reverb());
SP16_REGISTER_FX (BuiltinTapeEcho, fx::ours::builtin::tapeEcho());
SP16_REGISTER_FX (BuiltinRingMod, fx::ours::builtin::ringMod());
SP16_REGISTER_FX (BuiltinTremolo, fx::ours::builtin::tremolo());
SP16_REGISTER_FX (BuiltinAutoPan, fx::ours::builtin::autoPan());
SP16_REGISTER_FX (BuiltinAutoWah, fx::ours::builtin::autoWah());
SP16_REGISTER_FX (BuiltinLimiter, fx::ours::builtin::limiter());
