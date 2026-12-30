// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] Our effects from before the one-file scheme, registered with the numbers 1.62 / 1.63 gave them (picker
// position, stock picker code / Track Menu picture index, LFO offset base in 100 * (slot + 1) + off). These numbers
// are in saved projects: never change them. The Units stay where they are (Reverb.h, TapeEcho.h, stock/Extras.h).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../FxDef.h"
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
// LFO RATE knob (stock::lfoHz): FREE = Hz, SYNC = the cycle length in beats (stock's text)
inline void rateText (char* o, int v, bool sync)
{
    const float n = v / 100.0f;
    if (! sync) { hzText (o, 0.05 * std::pow (400.0, (double) n)); return; }
    // [stockdiv] stock's PHASER RATE list and text (stock::syncText): 64/1 .. 1/1, 3/4, 1/2 .. 1/16 beats per cycle
    const float b = stock::kPhaserSync[std::clamp ((int) std::floor (n * (stock::kLfoSyncN - 1) + 0.5f), 0, stock::kLfoSyncN - 1)];
    if (b >= 1.0f) std::snprintf (o, 16, "%d/1", (int) b);
    else if (b == 0.75f) std::snprintf (o, 16, "3/4");
    else std::snprintf (o, 16, "1/%d", (int) std::lround (1.0f / b));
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

inline Def make (const TypeInfo& t, int order, int code, int tm, int lfo, const char* iconFile = nullptr, FormatFn f = nullptr)
{
    Def d;
    d.type = &t; d.pickerOrder = order; d.pickerCode = code; d.tmIndex = tm; d.lfoOffBase = lfo; d.iconFile = iconFile; d.format = f;
    return d;
}
inline const Def& reverb()   { static const Def d = make (reverbType(), 11, 0xb, 11, 56, nullptr, reverbFormat); return d; }
inline const Def& tapeEcho() { static const Def d = make (tapeEchoType(), 12, -1, -1, 62, "fx_tapeecho", tapeEchoFormat); return d; }
inline const Def& ringMod()  { static const Def d = make (fx::stock::kRingModType, 13, 4, 4, 68, nullptr, ringModFormat); return d; }
inline const Def& tremolo()  { static const Def d = make (fx::stock::kTremoloType, 14, 5, 5, 74, nullptr, lfoGainFormat); return d; }
inline const Def& autoPan()  { static const Def d = make (fx::stock::kAutoPanType, 15, 6, 6, 80, nullptr, lfoGainFormat); return d; }
inline const Def& autoWah()  { static const Def d = make (fx::stock::kAutoWahType, 16, 7, 7, 86, nullptr, autoWahFormat); return d; }
inline const Def& limiter()  { static const Def d = make (fx::stock::kLimiterType, 17, 0xf, 15, 92, nullptr, limiterFormat); return d; }
}}}

SP16_REGISTER_FX (BuiltinReverb, fx::ours::builtin::reverb());
SP16_REGISTER_FX (BuiltinTapeEcho, fx::ours::builtin::tapeEcho());
SP16_REGISTER_FX (BuiltinRingMod, fx::ours::builtin::ringMod());
SP16_REGISTER_FX (BuiltinTremolo, fx::ours::builtin::tremolo());
SP16_REGISTER_FX (BuiltinAutoPan, fx::ours::builtin::autoPan());
SP16_REGISTER_FX (BuiltinAutoWah, fx::ours::builtin::autoWah());
SP16_REGISTER_FX (BuiltinLimiter, fx::ours::builtin::limiter());
