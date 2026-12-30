// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxanim] The TRACK MENU FX icon animation's inputs per effect type (fxanim.c's table): from the values the audio
// thread last sent to the slot + live state the driver (FxAnim.h) collects. Plain C++, no JUCE: tools/fxanim_test.cpp
// runs it on the Mac. Rates / times follow the DSP (fx/stock/*.h, fx/ours/*); shown rates are clamped to
// 0.05..4 Hz (faster would alias at 20 frames a second). TAPE ECHO's SYNC divisions here are a display stand-in.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "Registry.h"
extern "C" {
#include "../../../src/fxanim.h"
}

namespace fxanim
{
struct Live { float ph = 0, gr = 0, env = 0, duck = 0, flash = 0, tail = 0, lastDsp = -2; uint32_t trig = 0; bool trigInit = false; };
struct Inputs
{
    double bpm = 120; float dt = 0.05f;
    float level = 0;            // the selected track's peak (linear) this frame
    bool onset = false;         // the level jumped > 6 dB since the last frame
    float dspPhase = -1;        // TREMOLO / AUTO PAN: the DSP's LFO phase, -1 none
    float grDb = 0;             // COMPRESSOR / LIMITER: GR peak since the last frame (dB <= 0)
    uint32_t duckTrig = 0;      // DUCKER: triggers taken so far
};
inline bool needsGr (const fx::TypeInfo& ty) { return ! std::strcmp (ty.treeName, "FxType_Compressor") || ! std::strcmp (ty.treeName, "Sp16Limiter"); }
// fx_own_picture (src/fxpage.c), set by the app (Shell): programs that only refresh the model need not link fxpage.c
using OwnPictureFn = const image_t* (*) (const char*);
inline OwnPictureFn& ownPicture() { static OwnPictureFn f = nullptr; return f; }
// [fxicons3] tree name -> its 57 px icon (src/fxicons.h), nullptr = none; set by the app too (skin.c need not be linked)
inline OwnPictureFn& iconPicture() { static OwnPictureFn f = nullptr; return f; }

// the still picture's source of a slot's type (TrackShared's refreshTrackMenu): our own picture / code-drawn icon,
// else (nullptr, nullptr, FXA_STILL) = stock's tile picture of the Track Menu index
inline void baseFor (const char* treeName, const image_t*& src, fxa_iconfn& fn, int& kind)
{
    src = nullptr; fn = nullptr; kind = FXA_STILL;
    if (treeName == nullptr || ! treeName[0]) return;
    const fx::Def* d = fx::defs().byTree (treeName);
    if (d == nullptr || (d->tmIndex >= 0 && d->icon == nullptr)) return;   // stock picture (stock types, REVERB, extras);
                                                                        // [uipolish] a Def::icon wins (AUTO WAH, TREMOLO)
    if (iconPicture() != nullptr && (src = iconPicture() (treeName)) != nullptr) return;                  // [fxicons3]
    if (d->iconFile != nullptr && ownPicture() != nullptr) src = ownPicture() (d->iconFile);
    if (src == nullptr || src->w != 57 || src->h != 57) { src = nullptr; fn = d->icon; }
}

template <typename T> inline T lim (T a, T b, T v) { return v < a ? a : v > b ? b : v; }

inline float nrm (const fx::TypeInfo& ty, const int* v, int k) { return fx::stock::normOf (ty.params[k], v[k]); }
inline float advance (float ph, float hz, float dt) { ph += std::clamp (hz, 0.05f, 4.0f) * dt; return ph - std::floor (ph); }

// one slot's frame inputs (fxanim.c's table); false = no animation for this type
inline bool state (const fx::TypeInfo& ty, const int* v, Live& L, const Inputs& in, fxa_state_t& S)
{
    using namespace fx::stock;
    const double bpm = in.bpm; const float dt = in.dt, level = in.level; const bool onset = in.onset;
    const char* n = ty.treeName;
    auto is = [n] (const char* x) { return ! std::strcmp (n, x); };
    std::memset (S.a, 0, sizeof S.a);
    S.live = 0;
    const float beat = (float) (60.0 / std::max (20.0, bpm));
    if (is ("FxType_InsertDelay"))
    {
        S.kind = FXA_DELAY;
        S.a[0] = (v[6] != 0 ? echoBeats (ty.params[0], v[0]) * beat : v[0] * 0.001f);
        S.a[1] = v[1] / 100.0f;
    }
    else if (is ("TapeEcho"))
    {
        S.kind = FXA_TAPE;
        const float tn = nrm (ty, v, 0);
        S.a[0] = v[6] != 0 ? (float) fx::echoEntry (fx::kTapeTimes, syncIndex (&ty, 0, v[0])).beats * beat : 0.01f * std::pow (295.0f, tn);   // [echotimes] as the DSP
        S.a[1] = v[1] / 100.0f; S.a[2] = v[4] / 100.0f; S.a[3] = v[3] / 100.0f;
    }
    else if (is ("Reverb")) { S.kind = FXA_REVERB; S.a[0] = v[1] / 100.0f; S.a[1] = v[2] / 100.0f; }
    else if (is ("Chorus") || is ("Flanger") || is ("FxType_Phaser"))
    {
        S.kind = FXA_MOD;
        const bool fl = is ("Flanger"), ph = is ("FxType_Phaser");
        const float r = nrm (ty, v, 0);
        float hz;
        if (v[6] != 0) hz = (float) (bpm / 60.0) / syncBeats (ph ? SyncTable { kPhaserSync, 12 } : fl ? SyncTable { kFlangerSync, 7 } : SyncTable { kChorusSync, 10 }, r);
        else hz = ph ? 0.01f * stepIndex (r, 1, 1001) : fl ? 0.01f * stepIndex (r, 1, 101) : 0.1f * stepIndex (r, 1, 101);
        L.ph = advance (L.ph, hz, dt); S.ph = L.ph;
        S.a[0] = v[1] / 100.0f;
        S.a[1] = v[2] > 0 ? v[2] / 360.0f : -1.0f;
        S.a[2] = fl || ph ? v[4] / 99.0f : 0.0f;
    }
    else if (is ("RingMod"))
    {
        S.kind = FXA_RINGMOD;
        L.ph = advance (L.ph, lfoHz (v[6] != 0, nrm (ty, v, 2), bpm), dt); S.ph = L.ph;
        S.a[0] = v[0] / 100.0f; S.a[1] = v[1] / 100.0f;
    }
    else if (is ("Tremolo") || is ("AutoPan"))
    {
        const bool pan = is ("AutoPan");
        S.kind = pan ? FXA_AUTOPAN : FXA_TREMOLO;
        const float dsp = in.dspPhase;
        // the DSP's phase when it published a new one, else advanced here (a sleeping slot keeps its last phase: FxPages lfoTick)
        if (dsp >= 0.0f && dsp != L.lastDsp) { L.lastDsp = dsp; L.ph = dsp; }
        else L.ph = advance (L.ph, lfoHz (v[6] != 0, nrm (ty, v, 0), bpm), dt);
        const float w = lfoWave (L.ph, v[2] / 100.0f), depth = v[1] / 100.0f;
        S.live = pan ? w * depth : 1.0f - depth * 0.5f * (1.0f + w);   // as LfoGainUnit: TREMOLO gain, PAN position (R +)
    }
    else if (is ("AutoWah"))
    {
        S.kind = FXA_AUTOWAH;
        const float target = lim (0.0f, 1.0f, level * (0.5f + 2.5f * v[0] / 100.0f));
        L.env = target > L.env ? target : L.env * std::exp (-dt / 0.15f);
        S.live = lim (0.0f, 1.0f, v[1] / 100.0f + v[2] / 100.0f * L.env * (1.0f - v[1] / 100.0f));
        S.a[0] = v[3] / 100.0f;
    }
    else if (is ("FxType_Distortion")) { S.kind = FXA_DIST; S.a[0] = v[0] / 100.0f; }
    else if (is ("FxType_LoFi")) { S.kind = FXA_LOFI; S.a[0] = (127 - v[1]) / 127.0f; S.a[1] = (17 - v[2]) / 17.0f; }
    else if (is ("FxType_Compressor") || is ("Sp16Limiter"))
    {
        const bool isLim = is ("Sp16Limiter");
        S.kind = isLim ? FXA_LIMIT : FXA_COMP;
        const float g = -in.grDb;                                   // dB >= 0
        L.gr = g > L.gr ? g : std::max (0.0f, L.gr - 26.0f * dt);                 // the FX page's meter fall
        S.live = L.gr / (isLim ? 12.0f : 24.0f);
        if (isLim) S.a[0] = 1.0f + v[1] / 120.0f;
    }
    else if (is ("FxType_Ducker"))
    {
        S.kind = FXA_DUCK;
        const uint32_t tr = in.duckTrig;
        if (! L.trigInit) { L.trigInit = true; L.trig = tr; }
        if (tr != L.trig) { L.trig = tr; L.env = 0.0f; L.duck = 1.0f; }             // duck = 1: attacking
        const float atk = std::max (0.001f, v[0] * 0.0001f), rel = std::max (0.01f, v[2] * 0.0001f);
        if (L.duck > 0.5f) { L.env += dt / atk; if (L.env >= 1.0f) { L.env = 1.0f; L.duck = 0.0f; } }
        else L.env = std::max (0.0f, L.env - dt / rel);
        S.live = L.env * v[5] / 100.0f;
    }
    else if (is ("Sp16Transient"))
    {
        S.kind = FXA_TRANSIENT;
        if (onset) { L.flash = 1.0f; L.tail = 1.0f; }
        L.flash *= std::exp (-dt / 0.06f);
        L.tail *= std::exp (-dt / (0.12f + 0.35f * (v[1] + 100) / 200.0f));
        S.live = lim (-1.0f, 1.0f, v[0] / 100.0f * L.flash + v[1] / 100.0f * 0.6f * L.tail);
    }
    else if (const fx::Def* d = fx::extra (n); d != nullptr && d->response != nullptr)
    {   // FILTER / 2BAND EQ / CHANNEL EQ / PARAMETRIC EQ: the live response (the FX page's own function)
        S.kind = FXA_CURVE;
        float hzs[FXA_S];
        for (int x = 0; x < FXA_S; ++x) hzs[x] = 20.0f * std::pow (1000.0f, (x + 0.5f) / FXA_S);
        if (! d->response (v, hzs, S.curve, FXA_S)) for (auto& c : S.curve) c = 0.0f;
        const float target = lim (0.0f, 1.0f, level * 2.0f);                   // the signal through it lights the line
        L.env = target > L.env ? target : L.env * std::exp (-dt / 0.2f);
        S.live = L.env;
        const bool mmf = is ("FxType_MultiModeFilter");
        S.a[0] = mmf ? nrm (ty, v, 0) : -1.0f;
        S.a[1] = mmf ? v[5] / 100.0f : 1.0f;
    }
    else return false;
    return true;
}
}
