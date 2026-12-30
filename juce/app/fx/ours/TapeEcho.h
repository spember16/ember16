// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxframe] TAPE ECHO insert effect (ours, 1.62/1.63): one tape loop, SYNC (note values of the tempo) or FREE
// (10..2950 ms) time, FX1/FX2/FX3, LFO destinations 100*(slot+1)+62..67. As shipped (SP16_1.63_GUIDE.md section 11):
//   knob 1 TIME (SYNC: 14 lengths 1/8 .. 4/1 of a beat with triplets and dotted, fx/EchoTimes.h - the lengths of 1.1.x's
//   1/32 .. 1 BAR, same stored values; FREE: 10..2950 ms; glides like tape), 2 FEEDBACK (0..110),
//   3 TONE, 4 DRIVE, 5 FLUTTER, 6 MIX RATIO (0 = dry, 100 = echoes only); SYNC / FREE = the node's bSync (stock's
//   own sync flag, saved per slot). Here SYNC/FREE is param 6 (treeKey "bSync"): the FX page shows stock's SYNC
//   button for it and SHIFT + knob 1 turns it too.
// Tree: effectType "TapeEcho" + six [name, double 0..1] pairs + bSync. Stock 1.60 opens it as NONE (guide).
#pragma once
#include "../../Simd.h"                                                     // [optaudio]
#include "../FxUnit.h"
#include "../stock/StockFx.h"        // [echotimes] syncTextAt
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <memory>

namespace fx { namespace ours { namespace tape {
#include "tape_core.inc"
}}}
#undef TAPE_SZ
#undef TE_CHUNK
#undef TAPE_MASK
#undef MAX_D
#undef TE_NDIV
#undef DENORM
#undef SIL_IN
#undef SIL_TAIL
#undef LOW_BLOCKS
#undef STALE_BLOCKS

namespace fx { namespace ours {

class TapeEchoUnit final : public Unit
{
public:
    TapeEchoUnit() : t (new tape::TapeEcho()) {}
    void prepare (double sampleRate, int) override { tape::te_init (t.get(), (float) sampleRate); apply(); }
    void reset() override { const float fs = t->fs; tape::te_init (t.get(), fs); apply(); }
    bool resetStep (int step) override                                     // [stopkill] the 512 KB tape in 8 steps
    {
        constexpr int kStep = 16384, kN = (int) (sizeof (t->tape) / sizeof (float));
        if (step * kStep < kN) { std::memset (t->tape + step * kStep, 0, sizeof (float) * (size_t) std::min (kStep, kN - step * kStep)); if ((step + 1) * kStep < kN) return false; }
        const float fs = t->fs; tape::te_init_n (t.get(), fs, 0); apply(); return true;
    }
    void setParam (int k, int v) override
    {
        if (k < 0 || k > 6) return;
        const float x = k == 6 ? (v != 0 ? 1.0f : 0.0f) : (float) (v < 0 ? 0 : v > 100 ? 100 : v) / 100.0f;
        if (x != p[k]) { p[k] = x; dirty = true; }
    }
    void setTempo (double bpm) override { if ((float) bpm != p[7]) { p[7] = (float) bpm; if (p[6] >= 0.5f) dirty = true; } }
    void process (float* L, float* R, int n) override
    {
        if (dirty) { apply(); dirty = false; }
        tape::te_process (t.get(), L, R, n);
    }
    float timeMs() const { return t->time_ms; }

private:
    std::unique_ptr<tape::TapeEcho> t;           // 512 KB tape (loader thread)
    float p[8] { 0.5f, 0.4f, 0.6f, 0.3f, 0.3f, 0.0f, 1.0f, 120.0f };   // te_init's values, MIX 0
    bool dirty = true;
    void apply() { tape::te_params (t.get(), p); }
};

inline const TypeInfo& tapeEchoType();
inline Unit* createTapeEcho() { return new TapeEchoUnit(); }

// value text (FX page): TIME as a note value / ms, FEEDBACK 0..110, others 0..100 (te_fmt, 1.63)
inline void tapeEchoFormat (char* out, int k, int v, const int* all, double bpm)
{
    if (k == 0 && all != nullptr && all[6] != 0) { stock::syncTextAt (&tapeEchoType(), 0, v, bpm, out, 16); return; }   // [echotimes]
    tape::te_fmt (out, k, (float) v / 100.0f, all != nullptr && all[6] != 0, (float) bpm);
    if (k == 6) { out[0] = 0; std::snprintf (out, 8, "%s", v ? "SYNC" : "FREE"); }
}

inline const TypeInfo& tapeEchoType()
{
    // defaults: te_init (TIME 50 = 3/4 beat in SYNC; FEEDBACK 40, TONE 60, DRIVE 30, FLUTTER 30), MIX 0. They are what
    // a value missing in a project reads as and never change. [fix163] The last number = a freshly picked TAPE ECHO, as
    // in 1.63 (feat_tapeecho.py te_build): TIME 1/4 (one beat, shown 1/1), FEEDBACK 45, FLUTTER 25, MIX 35: heard at once.
    static const TypeInfo t { "TapeEcho", "TAPE ECHO", 7, {
        { "TIME", 0, 100, 50, "", nullptr, 61 }, { "FEEDBACK", 0, 100, 40, "", nullptr, 45 }, { "TONE", 0, 100, 60, "" },
        { "DRIVE", 0, 100, 30, "" }, { "FLUTTER", 0, 100, 30, "", nullptr, 25 }, { "MIX RATIO", 0, 100, 0, "", nullptr, 35 },
        { "SYNC", 0, 1, 1, "bSync" } }, createTapeEcho };
    return t;
}
}}
