// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [songx] FOLLOW ACTIONS and BANKS: the rules, plain C++ (no JUCE), shared by the sequencer (UI thread) and the Mac
// tests (tools/follow_test.cpp). Not in stock 1.60: our own feature (OPTIMIZATION_NOTES.md "Next after Wave 3").
//
// BANKS: scenes A-D x 16 = 64, patterns A-D x 16 = 64 per scene. Index i (0..63): bank = i / 16, slot = i % 16. Bank A
// (0..15) is stock's data; the header shows the absolute number 01..64.
//
// FOLLOW ACTIONS (all decided at a pass start and handed over at that pass's end, PATTERN QUANTIZE aside):
//  - PATTERN: after COUNT plays of the pattern -> the action, with CHANCE % (a failed roll plays COUNT more passes and
//    rolls again). NEXT / PREV = the next / previous pattern WITH STEPS in the same bank (wrapping), FIRST / LAST = the
//    first / last pattern with steps in the bank (FIRST falls back to slot 1 of the bank), RANDOM = any pattern with
//    steps in the bank (the current one included), OTHER = RANDOM without the current one, GOTO = one pattern 1..64
//    (any bank), STOP = stop the transport at the end of the pass. Nothing to go to = the pattern keeps playing.
//  - A CHAIN counts as one: the rule of the chain's first pattern applies, counted in whole chain cycles; it fires at
//    the end of the chain's last pattern (NEXT after the chain's last, PREV before its first, OTHER outside the chain)
//    and ends the chain.
//  - TRACK: per pattern and track: after COUNT plays that track plays another pattern's steps for that track (same
//    actions except STOP; "with steps" = that track has steps there). Any pattern change puts every track back on
//    the playing pattern.
//  - SCENE: per scene: after COUNT plays (passes of any pattern) or COUNT bars -> NEXT / PREV / FIRST / LAST / RANDOM /
//    OTHER / GOTO scene (same rules over used scenes of the bank) / STOP; the new scene starts on the same pattern
//    number (as stock's SCENE key). A scene rule that fires wins over the pattern / track rules of that pass.
//  - The ARRANGER overrides: while an arrangement plays, follow actions are ignored (the song is the plan).
#pragma once
#include <cstdint>

namespace follow
{
constexpr int kBankSize = 16, kBanks = 4, kSlots = kBankSize * kBanks;     // 64 scenes, 64 patterns per scene

enum Act : uint8_t { Off = 0, Next, Prev, First, Last, Random, Other, Goto, Stop, kActs };
inline const char* actName (int a)
{
    static const char* n[kActs] = { "OFF", "NEXT", "PREV", "FIRST", "LAST", "RANDOM", "OTHER", "GOTO", "STOP" };
    return a >= 0 && a < kActs ? n[a] : "OFF";
}
constexpr int kMaxCount = 64;

struct Rule
{
    uint8_t act = Off, count = 1, chance = 100, target = 0;   // target: GOTO slot 0..63
    bool bars = false;                                         // SCENE only: COUNT is in bars (else plays)
    bool on() const { return act != Off; }
    // packed into one int for our own project property: act | bars << 7 | count << 8 | chance << 16 | target << 24
    int32_t pack() const { return (int32_t) ((uint32_t) (act & 0x7f) | (bars ? 0x80u : 0u) | (uint32_t) count << 8 | (uint32_t) chance << 16 | (uint32_t) target << 24); }
    static Rule unpack (int32_t v)
    {
        Rule r; const uint32_t u = (uint32_t) v;
        r.act = (uint8_t) (u & 0x7f); if (r.act >= kActs) r.act = Off;
        r.bars = (u & 0x80) != 0;
        r.count = (uint8_t) (u >> 8); if (r.count < 1) r.count = 1; if (r.count > kMaxCount) r.count = kMaxCount;
        r.chance = (uint8_t) (u >> 16); if (r.chance < 1 || r.chance > 100) r.chance = 100;
        r.target = (uint8_t) ((u >> 24) & 63);
        return r;
    }
    bool operator== (const Rule& o) const { return pack() == o.pack(); }
};

// small seeded generator (tests repeat exactly)
struct Rng
{
    uint32_t s = 0x9e3779b9u;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
};

// The pass that starts now is play number `plays` (1 = first) of the pattern / chain / scene: does the rule fire at
// its end? Every COUNT-th play rolls CHANCE.
inline bool firesOnPlay (const Rule& r, long plays, Rng& rng)
{
    if (! r.on() || plays < 1 || plays % r.count != 0) return false;
    return r.chance >= 100 || (int) (rng.next() % 100u) < r.chance;
}
// SCENE in bars: the pass starting now spans [barsBefore, barsBefore + passBars) bars of the scene; fires when it
// ends on or past the next multiple of COUNT.
inline bool firesOnBars (const Rule& r, double barsBefore, double passBars, Rng& rng)
{
    if (! r.on()) return false;
    const double n = r.count;
    const long a = (long) (barsBefore / n + 1e-9), b = (long) ((barsBefore + passBars) / n + 1e-9);
    if (b <= a) return false;
    return r.chance >= 100 || (int) (rng.next() % 100u) < r.chance;
}

// Where the rule goes from the current slot range [lo, hi] (a single slot: lo == hi; a chain: its range), given
// `used` (bit i = slot i has content). Returns the target slot, -1 = keep playing (nothing to go to / OFF / STOP).
inline int pick (const Rule& r, int lo, int hi, uint64_t used, Rng& rng)
{
    const int b0 = (lo / kBankSize) * kBankSize;
    auto has = [used] (int i) { return (used >> i & 1u) != 0; };
    auto inCur = [lo, hi] (int i) { return i >= lo && i <= hi; };
    switch (r.act)
    {
        case Next:
            for (int d = 1; d <= kBankSize; ++d) { const int i = b0 + (hi - b0 + d) % kBankSize; if (has (i) && ! (inCur (i) && lo != hi)) return i; }
            return -1;
        case Prev:
            for (int d = 1; d <= kBankSize; ++d) { const int i = b0 + (lo - b0 - d + 2 * kBankSize) % kBankSize; if (has (i) && ! (inCur (i) && lo != hi)) return i; }
            return -1;
        case First: for (int i = b0; i < b0 + kBankSize; ++i) if (has (i)) return i; return b0;
        case Last:  for (int i = b0 + kBankSize - 1; i >= b0; --i) if (has (i)) return i; return -1;
        case Random: case Other:
        {
            int c[kBankSize], n = 0;
            for (int i = b0; i < b0 + kBankSize; ++i) if (has (i) && ! (r.act == Other && inCur (i))) c[n++] = i;
            if (n == 0) return -1;
            return c[rng.next() % (uint32_t) n];
        }
        case Goto: return r.target & 63;
        default: return -1;
    }
}
} // namespace follow
