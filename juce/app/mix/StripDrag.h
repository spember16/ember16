// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [uitweaks] MIXER / OUTPUT SETTING strip touch (ours: stock's strips ignore touch, docs/TOUCH_AUDIT.md B7). User
// 2026-11-29: "increase the size of the mixer meters for easier volume touch control". The look stays stock (16 strips
// of 33 px fill x 136..664: no room for wider meters); the touch zone is the whole column:
//   x: strip n = 136 + 33 n .. +33, the outer strips reach into the empty margins (131..135 left of strip 1, after the
//      ANALOG FILTER / ASSIGN MODE boxes end at 130; 664..689 right of strip 16, before the SEND / HEADPHONES meter)
//   y: 105 .. 390 (the strip top to the dock line). The top 56 px keep their dials: MIXER S (SEND AMOUNT) / P (PAN),
//      OUTPUT SETTING OUT ASSIGN (select only) / P (PAN); everything below (meter, fader marker, number box) = VOLUME.
// Drag law: relative to the touch-down point (the down only selects the strip, no jump); a 4 px dead zone, and the
// drag starts from where it leaves it (no 3-value jump on leaving it); VOLUME 189 px (the meter scale) = 0..127, PAN /
// SEND 150 px = the whole range; SHIFT = a quarter as fast, re-anchored when SHIFT changes mid-drag (no jump).
// Plain C++ (no JUCE): tools/uitweaks_test.cpp.
#pragma once
#include <cmath>
#include <cstdlib>

namespace stripdrag
{
constexpr int kX0 = 136, kW = 33, kY0 = 105, kY1 = 391, kLeft = 131, kRight = 690, kDead = 4;
enum { None = -1, Volume = 0, Pan = 1, Send = 2, Top = 3 };       // Top = OUTPUT SETTING's OUT ASSIGN row (no drag)

// strip 0..15 under x,y, -1 = none
inline int stripAt (int x, int y)
{
    if (y < kY0 || y >= kY1 || x < kLeft || x >= kRight) return -1;
    const int s = (x - kX0) / kW;
    return x < kX0 ? 0 : s > 15 ? 15 : s;
}
// which value a down at y grabs: top row (MIXER: SEND, OUTPUT: none), P dial = PAN, the rest = VOLUME
inline int zoneAt (int y, bool sendDial)
{
    const int ry = y - kY0;
    return ry < 28 ? (sendDial ? Send : Top) : ry < 56 ? Pan : Volume;
}
inline float perPx (int k) { return k == Volume ? 127.0f / 189.0f : k == Pan ? 128.0f / 150.0f : 127.0f / 150.0f; }

struct Drag
{
    int k = None, strip = 0, y0 = 0, v0 = 0;
    bool moved = false, fine = false;
    void begin (int kind, int s, int y, int value, bool fineNow) { k = kind; strip = s; y0 = y; v0 = value; moved = false; fine = fineNow; }
    void end() { k = None; }
    bool active() const { return k == Volume || k == Pan || k == Send; }
    // the finger at y, the value now cur: true + out = the value to set
    bool move (int y, bool fineNow, int cur, int& out)
    {
        if (! active()) return false;
        if (! moved)
        {
            if (std::abs (y0 - y) < kDead) return false;
            moved = true; y0 = y; v0 = cur; fine = fineNow;         // start from here: no jump
            return false;
        }
        if (fineNow != fine) { fine = fineNow; y0 = y; v0 = cur; return false; }
        out = v0 + (int) std::lround ((float) (y0 - y) * perPx (k) * (fine ? 0.25f : 1.0f));
        return out != cur;
    }
};
}
