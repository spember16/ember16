// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [units] UI thread: what the AFTERTOUCH SETTING and TOUCH STRIP SETTING pages show of a destination (mod/ModDest.h ids):
// its range and value text in the parameter's own units, the name of the parameter the engine really moves, and the ids
// of the 1.63 mod / stock (packed RibbonData item targets) as ours.
//
// Own units: an effect parameter = its stored whole numbers (TypeInfo minValue..maxValue, the numbers its page's knob turns
// through), shown with the effect page's text ("250 ms", "1.0 kHz"); PITCH = tenths of a semitone; GRAIN / WAVE = their
// knobs; the rest as mod::atRange.
#pragma once
#include "../AppContext.h"
#include "../Grain.h"
#include "../Wave.h"
#include "../fx/FxTree.h"
#include "../fx/FxPageModel.h"
#include "../strip/StripTargets.h"
#include "ModCore.h"

namespace munits
{
// the effect type and parameter an FX destination moves; nullptr = not an FX parameter / the effect is not here
inline const fx::TypeInfo* fxParam (int dest, fx::DestRef& d)
{
    if (dest == mod::Send || mod::kindOf (dest) != mod::KFx || ! fx::decodeDest (dest, d)) return nullptr;
    const auto* ty = fx::find (d.treeName, fx::Kind::Insert);
    return ty != nullptr && d.k >= 0 && d.k < ty->numParams ? ty : nullptr;
}
inline void ownRange (int dest, int& lo, int& hi)
{
    switch (mod::kindOf (dest))
    {
        case mod::KPitch: lo = -240; hi = 240; return;
        case mod::KGrain: lo = grn::knobMin (dest - mod::GrainFirst); hi = grn::knobMax (dest - mod::GrainFirst); return;
        case mod::KWave: lo = wav::knobMin (dest - mod::WaveFirst); hi = wav::knobMax (dest - mod::WaveFirst); return;
        default: break;
    }
    fx::DestRef d;
    if (const auto* ty = fxParam (dest, d)) { lo = ty->params[d.k].minValue; hi = ty->params[d.k].maxValue; if (hi > lo) return; }
    mod::atRange (dest, lo, hi);
}
inline float toNorm (int v, int lo, int hi) { return juce::jlimit (0.0f, 1.0f, (float) (v - lo) / (float) juce::jmax (1, hi - lo)); }
inline int fromNorm (double x, int lo, int hi) { return juce::jlimit (lo, hi, (int) std::lround (lo + x * (hi - lo))); }

// a value (own units) as text. The selected track's effect gives the context (SYNC on = note lengths) when it is loaded
// in that slot, else the effect's defaults.
inline juce::String text (AppContext& app, int dest, int v)
{
    if (mod::kindOf (dest) == mod::KPitch) return (v > 0 ? "+" : "") + juce::String (v / 10.0, 1);
    fx::DestRef d;
    if (const auto* ty = fxParam (dest, d))
    {
        int32_t all[fx::kMaxParams] {};
        for (int k = 0; k < ty->numParams && k < fx::kMaxParams; ++k) all[k] = ty->params[k].defaultValue;
        if (app.project != nullptr)
            if (const auto n = fxtree::node (app, app.model.selected, d.slot); fxtree::type (n) == ty) fxtree::readValues (n, *ty, all);
        all[d.k] = v;
        char b[24] {};
        fxvis::valueText (b, (int) sizeof b, *ty, d.k, v, all, juce::jmax (20.0, app.engine.getTempo()));
        if (b[0] != 0) return b;
    }
    return juce::String (v);
}

// before FREQUENCY). decodeDest counts them in order, so a stock id becomes the id whose parameter is the one stock means
// (the id itself should decodeDest ever follow stock's table).
inline int fromStock (int dest)
{
    if (dest < 100 || dest > 399 || dest % 100 < 11 || dest % 100 > 16) return dest;
    static const int want[6] = { 2, 0, 1, 5, 3, 4 };
    fx::DestRef d;
    for (int o = 11; o <= 16; ++o)
        if (const int id = dest / 100 * 100 + o; fx::decodeDest (id, d) && d.k == want[dest % 100 - 11]) return id;
    return dest;
}
// "FX1 > COMPRESSOR THRESHOLD": stock's effects as stock's strip list names them (all three slots), by the parameter the
// engine moves (the names in mod::fxEffects are in another order for 2BAND EQ, COMPRESSOR and DISTORTION); the rest as mod::destNames
inline juce::String name (int dest)
{
    if (dest >= 100 && dest < 400 && dest % 100 < 56)
    {
        int n = 0;
        const auto* k = strip::pickRows (n);
        for (int i = 0; i < n; ++i)
            if (! k[i].header && k[i].dest >= 100 && k[i].dest < 200 && fromStock (k[i].dest) == 100 + dest % 100)
                return "FX" + juce::String (dest / 100) + juce::String (k[i].label).substring (3);
    }
    char l[96] {}, s[32] {};
    if (! mod::midiSlotNames (dest, l, sizeof l, s, sizeof s)) mod::destNames (dest, l, sizeof l, s, sizeof s);
    return l;
}

// RELEASE, LFO SPEED), the others - LO-FI BIT DEPTH (id 0x19) too - as whole numbers in display units
inline bool stockNorm (int target) { return target >= 0x10000 ? (target & 0xff) != 0x19 : (target >= 5 && target <= 8); }

// [mod163] a packed item target of the 1.63 mod's AFTERTOUCH SETTING page (UserSetting2; 1.63.3's REVERB / TAPE ECHO rows also
// FX3 (ids 0..0x47 as FX1's), slot 4 id 0..5 = GRAIN (atvel/make_phase2.py, atvel_p2.py). dest = our id (0 = no such row /
// not a pad destination), norm = its values are 0..1 doubles, else whole numbers over lo..hi.
struct Mod163 { int dest = 0; bool norm = false; int lo = 0, hi = 99; bool added = false; };
inline Mod163 from163 (int target)
{
    Mod163 r;
    int n = 0;
    const auto* k = strip::pickRows (n);
    auto stock = [&] (int t) -> const strip::PickRow* { for (int i = 0; i < n; ++i) if (! k[i].header && k[i].target == t) return &k[i]; return nullptr; };
    if (target < 0 || target == 255) return r;
    if (target < 0x10000 || (target >> 8) == 0x101 || (target >> 8) == 0x102)
        if (const auto* p = stock (target)) { r.dest = fromStock (p->dest); r.norm = stockNorm (target); r.lo = p->lo; r.hi = p->hi; return r; }
    if ((target >> 16) != 1) return r;
    const int slot = target >> 8 & 0xff, id = target & 0xff;
    r.added = true;                                                        // the mod's own rows: whole numbers 0..99
    if (slot >= 1 && slot <= 3 && id >= 0x48 && id < 0x54) r.dest = 100 * slot + 56 + (id - 0x48);
    else if (slot == 3 && id < 0x48) { if (const auto* p = stock (0x10100 | id)) r.dest = fromStock (p->dest + 200); }
    else if (slot == 4 && id < 6) r.dest = mod::GrainFirst + id;
    return r;
}
}
