// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [uitweaks] The header / status-bar items the Shell owns (gear, grid, mixer, song icons, project icon, BPM + QUANTIZE
// box, SCENE / PATTERN box, our MASTER KEY status item): their drawn (lit) rects and their TOUCH zones. User 2026-11-29
// on the unit: "the master tempo button is hard to click". The look stays as it was (the lit veil = the drawn rect); the
// touch zone of each item is grown into the empty space round it (status bar above, the 86..104 band below, the gaps
// between the boxes split half and half) so a tap that lands just outside still counts where nothing else is. Plain C++
// (no JUCE): tools/uitweaks_test.cpp sweeps every pixel of every item set for overlaps.
//
// Stock (skin LS_L_110, header origin 18,36): project bt_1 18,36 71x50; BPM + QUANTIZE bt_2 95,36 148x50; SCENE +
// PATTERN bt_3 249,36 148x50; grid / mixer / song / gear radio buttons 504 / 574 / 644 / 714, 36, 68x50. Each zone below
// contains stock's button rect (at least as generous as stock) and stays above y 105 (page content: MIXER strips 105,
// HOME tiles / TRACK MENU block / FX pages from 108).
#pragma once

namespace hdrhit
{
struct R
{
    int x = 0, y = 0, w = 0, h = 0;
    bool has (int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    bool meets (const R& o) const { return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h; }
};

// item ids = the Shell's header actions (runHeader): 1 gear, 2 grid, 3 mixer, 4 project, 5 BPM + QUANTIZE, 6 song,
// 7 SCENE / PATTERN, 8 KEY status item, 9 [lenpop] the BAR:BEAT:STEP readout (PATTERN LENGTH popup; stock: no target)
// 10 [modmatrix] the XY icon (skin_header_xy: five 52 px icon buttons every 56 px from 504: grid, mixer, song, XY, gear)
enum { None = 0, Gear, Grid, Mixer, Project, BpmQ, Song, Scene, Key, Pos, Xy, kCount };
inline bool& fiveIcons() { static bool on = false; return on; }   // set with skin_header_xy (Main / tests)

// what is drawn / lit while pressed (unchanged from before this change)
inline R five (int i)                                  // [modmatrix] the five-icon button rects (lit = stock = drawn)
{
    const int slot = i == Grid ? 0 : i == Mixer ? 1 : i == Song ? 2 : i == Xy ? 3 : i == Gear ? 4 : -1;
    return slot < 0 ? R {} : R { 504 + slot * 56, 36, 52, 50 };
}
inline R lit (int i)
{
    static const R r[kCount] = { {}, { 717, 36, 65, 50 }, { 504, 36, 65, 50 }, { 575, 36, 65, 50 }, { 18, 36, 71, 50 },
                                 { 96, 38, 146, 46 }, { 646, 36, 65, 50 }, { 249, 36, 148, 50 }, { 399, 0, 96, 30 },
                                 { 409, 38, 93, 46 }, {} };
    if (fiveIcons() && five (i).w > 0) return five (i);
    return i > 0 && i < kCount ? r[i] : R {};
}
// stock's button rect (skin), the minimum a zone must cover
inline R stock (int i)
{
    static const R r[kCount] = { {}, { 714, 36, 68, 50 }, { 504, 36, 68, 50 }, { 574, 36, 68, 50 }, { 18, 36, 71, 50 },
                                 { 95, 36, 148, 50 }, { 644, 36, 68, 50 }, { 249, 36, 148, 50 }, { 399, 0, 96, 30 },
                                 { 409, 38, 93, 46 }, {} };
    if (fiveIcons() && five (i).w > 0) return five (i);
    return i > 0 && i < kCount ? r[i] : R {};
}
// the touch zone. Gaps split between neighbours: project | BPM at 92, BPM | SCENE at 246, the icons at 572 / 643 /
// 713; the BAR:BEAT:STEP readout (397..504, no target) is shared: SCENE to 409, grid from 502 (the KEY item owns the
// status bar above 34 between them). Down to y 101 (page content from 105). Up into the status bar (only text there)
// for the project icon and the BPM box: to y 14 (the breadcrumb's text line stays mostly clear).
inline R zone (int i)
{
    static const R r[kCount] = { {}, { 713, 26, 87, 76 }, { 502, 26, 70, 76 }, { 572, 26, 71, 76 }, { 0, 14, 92, 88 },
                                 { 92, 14, 154, 88 }, { 643, 26, 70, 76 }, { 246, 34, 163, 68 }, { 392, 0, 110, 34 },
                                 { 409, 34, 93, 68 }, {} };
    if (fiveIcons())                                   // [modmatrix] gaps split: 558 / 614 / 670 / 726; grid from 502, gear to 800
    {
        const R f = five (i);
        if (f.w > 0) { const int a = i == Grid ? 502 : f.x - 2, b = i == Gear ? 800 : f.x + f.w + 2; return { a, 26, b - a, 76 }; }
    }
    return i > 0 && i < kCount ? r[i] : R {};
}

// the item under x,y: first an exact (stock / lit) hit, else the zone. on = which items this screen shows (bit i).
// exact = true: only the drawn / stock rects (the Shell asks the page in between).
inline int hit (unsigned on, int x, int y, bool exact)
{
    for (int i = 1; i < kCount; ++i)
        if ((on >> i & 1u) && (lit (i).has (x, y) || stock (i).has (x, y))) return i;
    if (exact) return None;
    for (int i = 1; i < kCount; ++i)
        if ((on >> i & 1u) && zone (i).has (x, y)) return i;
    return None;
}
}
