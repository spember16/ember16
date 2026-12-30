// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] TEMPLATE for a new insert effect = this ONE file. Copy it to fx/ours/<Name>.h (no leading '_'), rename the
// namespace, pick the next free uid (docs/ADDING_FX.md lists the used ones), write the DSP, build. Files starting with
// '_' are not registered, so this template never shows in the app (tools/fxnew_test.cpp compiles it as a check).
//
// What the framework does for you once the file exists (tools/gen_registry.sh adds it to fx/ours/_All.h):
//   picker tile (after the existing ones, by uid) with your code-drawn icon, FX page with your six knobs (+ six more
//   on SHIFT), dock labels (stock "parametername" picture when the name exists, else text in the same colours),
//   save / reopen under your tree name, FX1 / FX2 step locks for knobs 1-6, LFO / ENV / aftertouch destinations
//   (ids 400 + 36 * (uid - 1) + 12 * slot + k), bypass, value texts, Track Menu row "FXn : NAME".
#pragma once
#include <cstdio>
#include "../FxDef.h"
#include "../FxDsp.h"
#include "../IconShapes.h"

namespace fx { namespace ours { namespace templ {            // rename

enum { Amount, Mix, kParams };                                // your parameters (<= 12: 0..5 knobs, 6..11 SHIFT)

class Unit final : public fx::Unit
{
public:
    // loader thread: may allocate (delay lines: allocate here, never in process)
    void prepare (double sampleRate, int /*maxBlock*/) override { fs = sampleRate; reset(); }
    // audio thread from here on: no allocation, no locks, no logging, no ValueTree
    void reset() override { mix.snap (v[Mix] * 0.01f); }
    void setParam (int k, int value) override                // stored integer (TypeInfo range), base + lock + modulation
    {
        if (k < 0 || k >= kParams || v[k] == value) return;
        v[k] = value;
        if (k == Mix) mix.target = value * 0.01f;
    }
    void process (float* L, float* R, int n) override         // in place, n <= 256
    {
        // idle early-out: silent input and no tail left -> return (output stays exact zeros). Flush your state here.
        if (dsp::silent (L, R, n)) { mix.snap (mix.target); return; }
        const float a = 1.0f + v[Amount] * 0.01f;              // (example: a gain; smooth anything that would zipper)
        for (int i = 0; i < n; ++i) { L[i] *= a; R[i] *= a; }
        // ... use mix.cur / mix.target to crossfade with the dry signal ...
    }

private:
    double fs = 44100.0;
    int v[kParams] { 0, 100 };                                // = the defaults below (neutral)
    dsp::GainRamp mix;
};

// value text on the FX page (out >= 16 bytes); leave Def::format nullptr for plain integers
inline void format (char* o, int k, int val, const int*, double) { std::snprintf (o, 16, k == Amount ? "%+d" : "%d", val); }

// a stand-in icon while you work: 1 front (light) / 2 middle / 3 back / 0 nothing at the point (x, y) of the 57x57 tile
// (fx/IconShapes.h). A shipped effect gets a drawing in tools/fx_icons_draw.js instead (docs/ADDING_FX.md, Icon).
inline int icon (float x, float y) { return fx::icon::disc (x, y, 28.5f, 28.5f, 14.0f) ? 1 : 0; }

inline const TypeInfo& type()
{
    // tree name: your own, prefix Sp16 (stock opening the project shows NONE and passes audio through);
    // param names: use stock's when one fits (fx/Registry.h labelPicture list) - they get stock's label picture
    static const TypeInfo t { "Sp16Template", "TEMPLATE", kParams, {
        { "DEPTH", -100, 100, 0, "" }, { "MIX RATIO", 0, 100, 100, "" } },
        [] () -> fx::Unit* { return new Unit(); } };
    return t;
}

inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.type = &type();
        x.uid = 16;                                           // YOUR uid: next free one, 1..16, never changed later
        x.abbr = "TPL";                                       // <= 3 letters: MOD short name "TPL1 DPTH"
        x.pabbr[Amount] = "DPTH"; x.pabbr[Mix] = "MIX";
        x.icon = icon;
        x.format = format;
        return x;
    }();
    return d;
}
}}}

SP16_REGISTER_FX (Template, fx::ours::templ::def());
