// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [motionrec] the recording side of MOTION RECORD (UI thread): every place that moves a parameter's own value (knob
// pages, MIDI IN control) calls touch() with the track, the destination id (mod::Dest / LFO destination ids) and the
// new value in the lane's units (motion/Motion.h); Sequencer::motionTouch writes it while REC + PLAY.
#pragma once
#include "../Features.h"   // [package]
#include "../AppContext.h"
#include "../Sequencer.h"
#include "../fx/Mod.h"
#include "Motion.h"
#include <cstring>

namespace motionrec
{
inline bool active (AppContext& app) { return feat::on (feat::Motion) && app.seq != nullptr && app.seq->motionArmed(); }   // [package] off: nothing recorded, lanes still play   // REC: record; else take-over
inline void touch (AppContext& app, int t, int dest, float v) { if (active (app)) app.seq->motionTouch (t, dest, v); }

// the LFO destination id of FX slot `slot` (0..2) parameter k (stored index) of effect treeName; 0 = none (the
// parameter has no destination, e.g. a type / SYNC switch)
inline int fxDest (int slot, const char* treeName, int k)
{
    if (treeName == nullptr || slot < 0 || slot > 2) return 0;
    fx::DestRef d;
    for (int off = 0; off < 100; ++off)
    {
        const int id = fx::encodeDest (slot, off);
        if (fx::decodeDest (id, d) && d.slot == slot && d.k == k && d.treeName != nullptr && ! std::strcmp (d.treeName, treeName)) return id;
    }
    if (const fx::Def* x = fx::loaded().byTree (treeName))      // [airwindows] loaded effects: ids 3000..
        return x->modulates (k) ? fx::extDest (x->uid, slot, k) : 0;
    for (int id = 400; id < 1000; ++id)                         // [fxapps] one-file effects
        if (fx::decodeDest (id, d) && d.slot == slot && d.k == k && d.treeName != nullptr && ! std::strcmp (d.treeName, treeName)) return id;
    return 0;
}
inline void touchFx (AppContext& app, int t, int slot, const char* treeName, int k, int32_t v)
{
    if (! active (app)) return;
    if (const int d = fxDest (slot, treeName, k)) app.seq->motionTouch (t, d, (float) v);
}
}
