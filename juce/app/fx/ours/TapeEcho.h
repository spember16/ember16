// [fxframe] TAPE ECHO insert effect (ours, 1.62/1.63): one tape loop, SYNC (note values of the tempo) or FREE
// (10..2950 ms) time, FX1/FX2/FX3, LFO destinations 100*(slot+1)+62..67. As shipped (SP16_1.63_GUIDE.md section 11):
//   knob 1 TIME (SYNC: 1/32 .. 1 BAR incl. triplets/dotted; FREE: 10..2950 ms; glides like tape), 2 FEEDBACK (0..110),
//   3 TONE, 4 DRIVE, 5 FLUTTER, 6 MIX RATIO (0 = dry, 100 = echoes only); SYNC / FREE = the node's bSync (stock's
//   own sync flag, saved per slot). Here SYNC/FREE is param 6 (treeKey "bSync"): the FX page shows stock's SYNC
//   button for it and SHIFT + knob 1 turns it too.
// Tree: effectType "TapeEcho" + six [name, double 0..1] pairs + bSync. Stock 1.60 opens it as NONE (guide).
#pragma once
#include "../FxUnit.h"
#include <cstdio>
#include <memory>

namespace fx { namespace ours { namespace tape {
#include "tape_core.inc"
}}}
#undef TAPE_SZ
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

inline Unit* createTapeEcho() { return new TapeEchoUnit(); }

// value text (FX page): TIME as a note value / ms, FEEDBACK 0..110, others 0..100 (te_fmt, 1.63)
inline void tapeEchoFormat (char* out, int k, int v, const int* all, double bpm)
{
    tape::te_fmt (out, k, (float) v / 100.0f, all != nullptr && all[6] != 0, (float) bpm);
    if (k == 6) { out[0] = 0; std::snprintf (out, 8, "%s", v ? "SYNC" : "FREE"); }
}

inline const TypeInfo& tapeEchoType()
{
    // defaults: te_init (TIME 50 = 1/8D in SYNC; FEEDBACK 40, TONE 60, DRIVE 30, FLUTTER 30),
    // MIX 0 (UNVERIFIED: 1.63's host param defaults were not recorded)
    static const TypeInfo t { "TapeEcho", "TAPE ECHO", 7, {
        { "TIME", 0, 100, 50, "" }, { "FEEDBACK", 0, 100, 40, "" }, { "TONE", 0, 100, 60, "" },
        { "DRIVE", 0, 100, 30, "" }, { "FLUTTER", 0, 100, 30, "" }, { "MIX RATIO", 0, 100, 0, "" },
        { "SYNC", 0, 1, 1, "bSync" } }, createTapeEcho };
    return t;
}
}}
