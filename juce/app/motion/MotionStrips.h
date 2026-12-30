// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixermotion] MOTION RECORD on the MIXER / OUTPUT SETTING strips (docs/STEP_LOCKS.md 8.9): per strip the lane marks of
// VOLUME / PAN / SEND (mixer_model_t mtag: cyan "M", red dot while recording, grey OFF, dim taken over) and, while a lane
// plays, the fader / dial at the lane's value in cyan (mfollow / lane). poll() runs at the page's meter cadence and
// returns the strips whose drawing changed (bit t): the page repaints only those columns. The dock (knobs 1-3) uses
// motionui::Dock as the TRACK MENU MIXER tile; dockFollow() is its value text (MIDI MIXER: wire values, PAN 64 = C).
#pragma once
#include "../Features.h"   // [package]
#include "MotionUi.h"
extern "C" {
#include "../../../src/mixer.h"
}

namespace motionui
{
inline int mixDest (int k) { return k == 0 ? mod::Volume : k == 1 ? mod::Pan : mod::Send; }
// a lane value (lane units) -> the strip / dock value: VOLUME / SEND 0..127, PAN -64..64 (MIDI wire PAN 64 = C)
inline int mixValue (int k, bool midi, float v)
{
    const int x = (int) std::lround (v) - (midi && k == 1 ? 64 : 0);
    return k == 1 ? juce::jlimit (-64, 64, x) : juce::jlimit (0, 127, x);
}

// the strip mark (k) a tap at screen y lands on, -1 = none: full strip width x 24 px around each badge (SEND under the
// S dial, PAN under the P dial, VOLUME left of the meter's foot). The dial centres (y+15 / y+42) stay outside: a plain
// tap there only selects, as before. A tap = no drag (a drag from inside a zone still moves the value).
inline int stripMarkAt (int y, int kinds)
{
    const int ry = y - MIX_STRIP_Y;
    if (kinds > 2 && ry >= 17 && ry < 40) return 2;
    if (ry >= 44 && ry < 68) return 1;
    if (ry >= 228 && ry < 252) return 0;
    return -1;
}

struct Strips
{
    uint64_t sig[16] {};
    // kinds = 3 (MIXER: VOLUME PAN SEND) or 2 (OUTPUT SETTING: VOLUME PAN); returns the changed strips
    uint32_t poll (AppContext& app, mixer_model_t& mm, int kinds)
    {
        uint32_t changed = 0;
        for (int t = 0; t < 16; ++t)
        {
            uint64_t h = 1469598103934665603ull;
            int fl = 0;
            for (int k = 0; k < 3; ++k)
            {
                int st = 0;
                if (k < kinds && app.seq != nullptr) st = app.seq->motionState (t, mixDest (k));
                float v = 0.0f;
                if (st == 1 && app.engine.motionPlayer().shown (t, mixDest (k), v))
                {
                    fl |= 1 << k;
                    mm.lane[t][k] = mixValue (k, mm.midi[t] != 0, v);
                }
                mm.mtag[t][k] = st;
                h = (h ^ (uint64_t) (st * 2 + (fl >> k & 1))) * 1099511628211ull;
                if (fl >> k & 1) h = (h ^ (uint64_t) (int64_t) mm.lane[t][k]) * 1099511628211ull;
            }
            mm.mfollow[t] = fl;
            if (h != sig[t]) { sig[t] = h; changed |= 1u << t; }
        }
        return changed;
    }
    void reset() { for (auto& s : sig) s = 0; }
};

// the dock cell k (0..2) of track t follows its lane (value text + gauge, cyan); knob k's vcolor is reset first
inline void dockFollow (const Dock& md, knob_view_t& kv, int k, bool midi)
{
    md.follow (kv, k, [k, midi] (float v, knob_view_t& o)
    {
        const int x = mixValue (k, midi, v);
        if (k == 1 && x == 0) std::snprintf (o.value, sizeof o.value, "C");
        else if (k == 1) std::snprintf (o.value, sizeof o.value, "%c%d", x < 0 ? 'L' : 'R', std::abs (x));
        else std::snprintf (o.value, sizeof o.value, "%d", x);
        o.pos = k == 1 ? 0.5f + x / 128.0f : x / 127.0f;
    });
}
}
