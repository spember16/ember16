// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxframe] REVERB insert effect (ours, 1.62/1.63): a stereo plate (Dattorro), FX1/FX2/FX3, own FX page, step locks,
// LFO destinations 100*(slot+1)+56..61. Behaviour as shipped in 1.62/1.63 (SP16_1.63_GUIDE.md section 2): six knobs, all
// 0..100: PRE DELAY, ROOM SIZE (glides), DECAY, DAMPING, TONE, MIX RATIO (0 = dry, identical to no effect; 100 = wet).
// Tree: InsertFxN effectType "Reverb" + six [name, double 0..1] pairs (1.63 saved the knob value /100). A stock 1.60
// app opens such a project with the slot set to NONE (1.63 test, guide section 2).
// NOTE on "10 types + Ducker" (wave-2 brief): our reading is that it describes what the picker keeps (all ten stock
// insert tiles incl. DUCKER, plus REVERB), not ten reverb algorithms: the shipped 1.62/1.63 reverb (guide section 2) has
// six knobs and no TYPE. One plate is built here.
#pragma once
#include "../FxUnit.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include "../../Simd.h"                                                     // [optaudio] arm_neon.h, outside the namespaces

namespace fx { namespace ours { namespace plate {
#include "plate_core.inc"
}}}
#undef RV_NEON
#undef RV_B
#undef INAP_SZ
#undef MAP_SZ
#undef AP2_SZ
#undef DLY_SZ
#undef PRE_SZ
#undef DENORM
#undef SIL_IN
#undef SIL_TAIL
#undef LOW_BLOCKS
#undef STALE_BLOCKS
#undef SIZE_GLIDE
#undef B_MAPL
#undef B_MAPR
#undef B_D1L
#undef B_D1R
#undef B_AP2L
#undef B_AP2R
#undef B_D2L
#undef B_D2R

namespace fx { namespace ours {

class ReverbUnit final : public Unit
{
public:
    ReverbUnit() : r (new plate::Reverb()) {}
    void prepare (double sampleRate, int) override { plate::rv_init (r.get(), (float) sampleRate); apply(); }
    void reset() override { const float fs = r->fs; plate::rv_init (r.get(), fs); apply(); }
    bool resetStep (int step) override                                     // [stopkill] the ~250 KB struct in 64 KB steps
    {
        constexpr size_t kStep = 65536, kN = sizeof (*r);
        const float fs = r->fs;
        if ((size_t) step * kStep < kN) { std::memset (reinterpret_cast<char*> (r.get()) + (size_t) step * kStep, 0, std::min (kStep, kN - (size_t) step * kStep)); if ((size_t) (step + 1) * kStep < kN) return false; }
        plate::rv_init_n (r.get(), fs, 0); apply(); return true;
    }
    void setParam (int k, int v) override
    {
        if (k < 0 || k >= 6) return;
        const float x = (float) (v < 0 ? 0 : v > 100 ? 100 : v) / 100.0f;
        if (x != p[k]) { p[k] = x; dirty = true; }
    }
    void process (float* L, float* R, int n) override
    {
        if (dirty) { apply(); dirty = false; }
        plate::rv_process (r.get(), L, R, L, R, n);
    }
    bool asleep() const { return r->asleep != 0; }

private:
    std::unique_ptr<plate::Reverb> r;            // ~250 KB of delay lines (loader thread)
    float p[6] { 0.0f, 0.5f, 0.5f, 0.3f, 0.8f, 0.0f };
    bool dirty = true;
    void apply() { plate::rv_params (r.get(), p[0], p[1], p[2], p[3], p[4], p[5]); }
};

inline Unit* createReverb() { return new ReverbUnit(); }

// 1.63 defaults = the DSP's init values (rv_init: size 0.5, decay 0.5, damping 0.3, tone 0.8, predelay 0) with MIX 0 so
// a fresh REVERB is dry until turned up. [fix163] 1.63's was dry too: its build set no values of its own, so the host
inline const TypeInfo& reverbType()
{
    static const TypeInfo t { "Reverb", "REVERB", 6, {
        { "PRE DELAY", 0, 100, 0, "" }, { "ROOM SIZE", 0, 100, 50, "" }, { "DECAY", 0, 100, 50, "" },
        { "DAMPING", 0, 100, 30, "" }, { "TONE", 0, 100, 80, "" }, { "MIX RATIO", 0, 100, 0, "" } }, createReverb };
    return t;
}
}}
