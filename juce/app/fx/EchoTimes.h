// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [echotimes] The tempo-sync TIMEs of our four echoes: TAPE ECHO, NOTE ECHO (MIDI FX), DELAY (insert) and SEND DELAY
// (docs/ECHO_TIMES.md). One list, in length order, written as Pioneer writes its effects' beat lists: a fraction of one
// beat (1/1 = a quarter note), so an 1/8 triplet is 1/3 and a dotted 1/8 is 3/4. Plain C++, no JUCE, no allocation.
//
// Storage:
//  - TAPE ECHO: 0..100, entry = floor (value * 14 / 100): exactly 1.1.x's zones (its 14 lengths are these 14).
//  - NOTE ECHO: the row number in kEchoTimes; rows 0..12 are 1.1.x's 13 entries, the longer ones follow.
//    alone can not mean one of ours. An ADDED entry is therefore stored as stock's nearest entry (what stock plays)
//    + side data naming ours (fx/FxTreeCore.h sp16xSyncTime, Sequencer.h sp16xTimeLocks). In memory it is a code
//    outside the parameter's range: kEchoAdded + the entry's place in the effect's list.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "FxUnit.h"

namespace fx
{
struct EchoTime { double beats; const char* text; };
constexpr int kEchoRows = 16;
inline constexpr EchoTime kEchoTimes[kEchoRows] = {
    { 1.0 / 8, "1/8" }, { 1.0 / 6, "1/6" }, { 3.0 / 16, "3/16" }, { 1.0 / 4, "1/4" }, { 1.0 / 3, "1/3" }, { 3.0 / 8, "3/8" },
    { 1.0 / 2, "1/2" }, { 2.0 / 3, "2/3" }, { 3.0 / 4, "3/4" }, { 1.0, "1/1" }, { 4.0 / 3, "4/3" }, { 3.0 / 2, "3/2" },
    { 2.0, "2/1" }, { 3.0, "3/1" }, { 4.0, "4/1" }, { 8.0, "8/1" } };

// one effect's list: rows of kEchoTimes; stock = the list places of stock's own entries (the two stock effects only)
struct EchoList { int n; const int8_t* row; int nStock; const int8_t* stock; double maxMs; };
namespace echodetail
{
    // 3/16 (NOTE ECHO's old 1/32 dotted) is NOTE ECHO's only: TAPE ECHO's stored zones have no room for it
    inline constexpr int8_t kTapeRows[14] = { 0, 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14 };
    inline constexpr int8_t kSendRows[15] = { 0, 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };   // DELAY = the first 12
    inline constexpr int8_t kStock[8] = { 0, 2, 5, 7, 8, 11, 13, 14 };                             // 1/8 1/4 1/2 3/4 1/1 2/1 4/1 8/1
}
inline constexpr EchoList kTapeTimes { 14, echodetail::kTapeRows, 0, nullptr, 2958.0 };              // the 2.95 s tape
inline constexpr EchoList kDelayTimes { 12, echodetail::kSendRows, 6, echodetail::kStock, 1000.0 };
inline constexpr EchoList kSendDelayTimes { 15, echodetail::kSendRows, 8, echodetail::kStock, 4000.0 };
inline const EchoTime& echoEntry (const EchoList& l, int i) { return kEchoTimes[l.row[std::clamp (i, 0, l.n - 1)]]; }
// the entry does not fit the delay line at this tempo (the effect then plays its longest time); 0.1 %
// of slack: 2/1 on DELAY is exactly 1000 ms at 120 BPM, and an external clock wavers around that
inline bool echoTooLong (const EchoList& l, int i, double bpm) { return bpm > 0.0 && echoEntry (l, i).beats * 60000.0 / bpm > l.maxMs * 1.001; }

// ---- DELAY / SEND DELAY TIME (ParamInfo::times set) ----
constexpr int32_t kEchoAdded = 0x100000;                      // value code of an added entry (above any stored range)
constexpr int32_t kEchoAddedLane = -0x200000;                 // the same in a step-lock word (22 bits; locks are 0 .. 2^21 - 1)
inline bool echoIsAdded (const ParamInfo& p, int32_t v) { return p.times != nullptr && v >= kEchoAdded && v < kEchoAdded + p.times->n; }
inline int32_t echoStockValue (const ParamInfo& p, int s)      // stored integer of stock's entry s
{
    const int n = p.times->nStock;
    return p.minValue + (int32_t) std::lround ((double) std::clamp (s, 0, n - 1) / (n - 1) * (p.maxValue - p.minValue));
}
inline int echoStockIndex (const ParamInfo& p, int32_t v)      // stock's rounding of a stored value: a tie goes to the even entry
{
    const float norm = std::clamp ((float) (v - p.minValue) / (float) (p.maxValue - p.minValue), 0.0f, 1.0f);
    return std::clamp ((int) std::nearbyint (norm * (float) (p.times->nStock - 1)), 0, p.times->nStock - 1);
}
inline int echoNearestStock (const EchoList& l, int i)         // stock's entry closest in length (ratio) to list entry i
{
    const double b = echoEntry (l, i).beats;
    int best = 0; double bd = 1.0e30;
    for (int s = 0; s < l.nStock; ++s) if (const double d = std::fabs (std::log (echoEntry (l, l.stock[s]).beats / b)); d < bd - 1.0e-9) { bd = d; best = s; }
    return best;
}
inline int echoIndex (const ParamInfo& p, int32_t v)           // list place a value plays
{
    return echoIsAdded (p, v) ? (int) (v - kEchoAdded) : p.times->stock[echoStockIndex (p, v)];
}
inline int32_t echoValue (const ParamInfo& p, int i)           // value of a list place
{
    i = std::clamp (i, 0, p.times->n - 1);
    for (int s = 0; s < p.times->nStock; ++s) if (p.times->stock[s] == i) return echoStockValue (p, s);
    return kEchoAdded + i;
}
// what the project stores in stock's own field (and what SYNC off uses): v itself, or stock's nearest entry
inline int32_t echoStored (const ParamInfo& p, int32_t v) { return echoIsAdded (p, v) ? echoStockValue (p, echoNearestStock (*p.times, (int) (v - kEchoAdded))) : v; }
// where a value sits in the parameter's range (knob drawing, modulation): added entries evenly between their stock neighbours
inline double echoPos (const ParamInfo& p, int32_t v)
{
    if (! echoIsAdded (p, v)) return v;
    const auto& l = *p.times;
    const int i = (int) (v - kEchoAdded);
    int s = 0;
    while (s + 1 < l.nStock && l.stock[s + 1] < i) ++s;
    const double a = echoStockValue (p, s), b = echoStockValue (p, s + 1);
    return a + (b - a) * (i - l.stock[s]) / (l.stock[s + 1] - l.stock[s]);
}
// modulation around an added entry steps through the whole list: the entry nearest to place x (a knob / lock on one of
// stock's entries never comes here: its modulated value keeps stock's rounding, so old projects sound the same)
inline int32_t echoNear (const ParamInfo& p, double x)
{
    int best = 0; double bd = 1.0e30;
    for (int i = 0; i < p.times->n; ++i) if (const double d = std::fabs (echoPos (p, echoValue (p, i)) - x); d < bd) { bd = d; best = i; }
    return echoValue (p, best);
}
inline int32_t clampValue (const ParamInfo& p, int32_t v) { return echoIsAdded (p, v) ? v : std::clamp (v, (int32_t) p.minValue, (int32_t) p.maxValue); }
inline int32_t echoFromText (const ParamInfo& p, const char* text)      // "1/3" -> its added code; -1 = not an added entry here
{
    for (int i = 0; p.times != nullptr && text != nullptr && i < p.times->n; ++i)
        if (! std::strcmp (echoEntry (*p.times, i).text, text)) { const int32_t v = echoValue (p, i); return echoIsAdded (p, v) ? v : -1; }
    return -1;
}
// LFO / motion destination ids of DELAY's TIME (fx/Mod.h: offset 22 of FX1 / FX2 / FX3)
constexpr bool echoTimeDest (int dest) { return dest >= 100 && dest < 400 && dest % 100 == 22; }
}
