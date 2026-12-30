// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxpageanim] The full FX page's moving picture (docs/FX_PAGE_ANIM.md, user 2026-12-08 "start on the animations"):
// the same per-effect inputs as the TRACK MENU icons (FxAnimState.h: rates, phases, echo times, live level from the
// values the DSP got) drawn big in the curve box by src/fxpage.c walk_anim. Types that already have a page picture
// (EQ / filter curves, TREMOLO / AUTO PAN LFO, COMPRESSOR / LIMITER meters, DUCKER graph, LO-FI) keep it.
// Rules as the icons: <= 20 frames a second, frozen while the audio load >= the freeze level, ANIMATED FX ICONS off =
// still; stopped = the still frame (phase 0, nothing lit), redrawn only when a value changes. Plain C++, UI thread.
#pragma once
#include <cmath>
#include <cstring>
#include "FxAnimState.h"
extern "C" {
#include "../../../src/fxpage.h"
}

namespace fxpageanim
{
inline bool pageKind (int k)
{
    return k == FXA_MOD || k == FXA_DELAY || k == FXA_TAPE || k == FXA_REVERB || k == FXA_RINGMOD || k == FXA_DIST
        || k == FXA_AUTOWAH || k == FXA_TRANSIENT;
}
inline int subOf (const char* tree)
{
    return ! std::strcmp (tree, "Flanger") ? 1 : ! std::strcmp (tree, "FxType_Phaser") ? 2 : 0;
}

struct State
{
    fxanim::Live live;
    double at = 0.0, onsetAt = -10.0;
    static constexpr int kHits = PIC_HITS;
    double hitAt[kHits] { -100.0, -100.0, -100.0, -100.0, -100.0, -100.0, -100.0, -100.0 }; float hitLv[kHits] {};   // the last hits (newest first; the small pictures show 3)
    uint32_t trig = 0; bool trigInit = false; double trigAt = -1.0;       // [fxpic] DUCKER
    float clock = 0.0f, prevLevel = 0.0f, level = 0.0f;
    bool playing = false;
    float holdT[4] {};
    int memo[16] {}; const fx::TypeInfo* memoTy = nullptr;
    void reset() { *this = State {}; }
};

// one frame into the model. playing: the transport runs or the track sounded in the last 0.5 s; peak = the track's
// peak (linear) since the last frame. Returns true when the box needs a repaint.
inline bool frame (fxpage_model_t& vm, State& st, const fx::TypeInfo& ty, const int* v, double bpm, double now,
                   float peak, float dspPhase, uint32_t duckTrig, bool playing)
{
    const float dt = (float) std::min (0.1, std::max (0.0, now - st.at));
    st.at = now;
    fxanim::Inputs in;
    in.bpm = bpm; in.dt = dt; in.level = peak; in.dspPhase = dspPhase; in.duckTrig = duckTrig;
    in.onset = peak > 0.01f && peak > st.prevLevel * 2.0f;
    st.prevLevel = peak;
    fxa_state_t S {};
    const bool known = fxanim::state (ty, v, st.live, in, S);
    if (! known) S.kind = FXA_CURVE;                                        // [fxpic] (an effect without an animated icon)
    if (! (known && pageKind (S.kind)) && vm.pic == PIC_NONE) { const bool was = vm.anim_kind != 0; vm.anim_kind = 0; return was; }
    const bool kindChanged = vm.anim_kind != S.kind || st.memoTy != &ty;
    vm.anim_kind = S.kind;
    vm.anim_sub = subOf (ty.treeName);
    vm.anim_beat = (float) (60.0 / std::max (20.0, bpm));
    if (S.kind == FXA_AUTOWAH) S.a[4] = v[1] / 100.0f;                    // FREQUENCY: the still frame's peak
    if (S.kind == FXA_TRANSIENT) { S.a[0] = v[0] / 100.0f; S.a[1] = v[1] / 100.0f; }   // ATTACK / SUSTAIN (-100..100)
    if (S.kind == FXA_REVERB) { S.a[2] = v[0] / 100.0f; S.a[3] = v[3] / 100.0f; S.a[4] = v[4] / 100.0f; }   // PRE DELAY, DAMPING, TONE
    if (S.kind == FXA_DELAY) S.a[2] = v[2] / 100.0f;                    // HI CUT (100 = open)
    if (S.kind == FXA_TAPE) S.a[4] = v[2] / 100.0f;                     // TONE (TIME, FEEDBACK, FLUTTER, DRIVE: the icon's)
    // the level light: instant rise, ~0.3 s fall
    st.level = peak > st.level ? peak : st.level * std::exp (-dt / 0.3f);
    S.a[5] = std::min (1.0f, st.level * 1.5f);
    std::memcpy (vm.anim_a, S.a, sizeof vm.anim_a);
    bool valuesChanged = kindChanged;
    for (int k = 0; k < 16 && k < ty.numParams; ++k) if (st.memo[k] != v[k]) { st.memo[k] = v[k]; valuesChanged = true; }
    st.memoTy = &ty;
    if (! playing)
    {   // the still frame: phase 0, nothing lit; redraw only when it changes
        const bool was = st.playing || vm.anim_play;
        st.playing = false; vm.anim_play = 0;
        vm.anim_ph = 0.0f; vm.anim_live = 0.0f; vm.anim_t = 0.0f;
        for (auto& x : vm.anim_tap) x = 0.0f;
        for (auto& x : vm.pic_hit_lv) x = 0.0f;                              // [fxpic]
        if (S.kind == FXA_TRANSIENT)
        {
            vm.anim_hn = 0;
            for (int c = 0; c < 2; ++c) vm.anim_in_db[c] = vm.anim_out_db[c] = vm.anim_in_hold[c] = vm.anim_out_hold[c] = -240.0f;
        }
        return was || valuesChanged;
    }
    st.playing = true; vm.anim_play = 1;
    vm.pic_env = std::min (1.0f, st.live.env);                              // [fxpic] AUTO WAH
    if (! st.trigInit || duckTrig != st.trig) { if (st.trigInit) st.trigAt = now; st.trigInit = true; st.trig = duckTrig; }
    vm.pic_trig = st.trigAt > 0.0 ? (float) (now - st.trigAt) : -1.0f;
    { const float p = st.live.ph - std::floor (vm.pic_ph) - (vm.pic_ph - std::floor (vm.pic_ph)); vm.pic_ph += p - std::floor (p); if (vm.pic_ph > 4096.0f) vm.pic_ph -= 4096.0f; }   // [fxpic] the LFO's phase, whole cycles counted
    st.clock += dt;
    vm.anim_t = st.clock; vm.anim_ph = S.ph; vm.anim_live = S.live;
    if (in.onset)
    {
        st.onsetAt = now;
        for (int k = State::kHits - 1; k > 0; --k) { st.hitAt[k] = st.hitAt[k - 1]; st.hitLv[k] = st.hitLv[k - 1]; }
        st.hitAt[0] = now; st.hitLv[0] = std::min (1.0f, 0.35f + peak * 1.5f);
    }
    if (S.kind == FXA_TRANSIENT)
    {   // the trace (scrolls one frame), the shaper's gain, IN / OUT meters (instant rise, 26 dB/s fall, 1 s hold)
        std::memmove (vm.anim_hl, vm.anim_hl + 1, sizeof (float) * (FXANIM_HN - 1));
        std::memmove (vm.anim_hg, vm.anim_hg + 1, sizeof (float) * (FXANIM_HN - 1));
        vm.anim_hl[FXANIM_HN - 1] = std::min (1.0f, st.level * 1.5f);
        vm.anim_hg[FXANIM_HN - 1] = S.live;
        vm.anim_hn = std::min (FXANIM_HN, vm.anim_hn + 1);
        const float outDb = peak > 1.0e-6f ? 20.0f * std::log10 (peak) : -240.0f;
        const float inDb = outDb > -200.0f ? outDb - S.live * 9.0f : -240.0f;      // the shaper's gain taken back out
        float* sh[4] = { &vm.anim_in_db[0], &vm.anim_in_db[1], &vm.anim_out_db[0], &vm.anim_out_db[1] };
        float* ho[4] = { &vm.anim_in_hold[0], &vm.anim_in_hold[1], &vm.anim_out_hold[0], &vm.anim_out_hold[1] };
        const float now4[4] = { inDb, inDb, outDb, outDb };
        for (int c = 0; c < 4; ++c)
        {
            *sh[c] = std::max (now4[c], std::max (-240.0f, *sh[c] - 26.0f * dt));
            if (now4[c] >= *ho[c]) { *ho[c] = now4[c]; st.holdT[c] = 1.0f; }
            else if ((st.holdT[c] -= dt) <= 0.0f) *ho[c] = std::max (-240.0f, *ho[c] - 26.0f * dt);
        }
    }
    if (S.kind == FXA_REVERB || S.kind == FXA_DELAY || S.kind == FXA_TAPE)
        for (int k = 0; k < 3; ++k) { vm.anim_tap[k] = st.hitAt[k] > -50.0 ? (float) (now - st.hitAt[k]) : -1.0f; vm.anim_tap[3 + k] = st.hitLv[k]; }
    for (int k = 0; k < State::kHits; ++k)                                   // [fxpic]
    {
        const bool on = st.hitAt[k] > -50.0 && now - st.hitAt[k] < 12.0;
        vm.pic_hit_t[k] = on ? (float) (now - st.hitAt[k]) : -1.0f; vm.pic_hit_lv[k] = on ? st.hitLv[k] : 0.0f;
    }
    return true;
}
}
