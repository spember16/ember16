// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxanim] Driver of the TRACK MENU's animated FX icons + live LFO trace (our 1.63 line's gfxd layer, the user's
// "animated per-effect FX icons driven by the effect's settings"; drawing: src/fxanim.c). UI thread only; ticked by the
// Shell every 5 ms. Rules (1.63, the user's choices of 2026-11-22):
//   * animate only while playing: the transport runs, or the selected track sounded within the last 0.5 s;
//   * freeze (keep the last frame, the clock stops) while the audio load >= 70 % (the header CPU meter's value);
//   * at most 20 frames a second; each frame repaints only the 22x22 icon boxes and the LFO thumbnail box;
//   * zero cost when no TRACK MENU page shows the block (a page-title test + one counter compare per tick) and with
//     UTILITY > SCREEN > ANIMATED FX ICONS = OFF; a bypassed slot keeps its still, dimmed icon.
// Inputs per frame, no ValueTree: the committed type and the values the audio thread last sent to each slot
// (fx::Host::sent: knob + step lock + LFO / ENV / aftertouch), the slot's live LFO phase (TREMOLO / AUTO PAN), its
// gain reduction (COMPRESSOR / LIMITER, own accumulator), DUCKER triggers, the selected track's peak level
// (Engine::takeTrackPeaks: its only other readers are MIXER / OUTPUT, never shown together with the block) and the
// track's LFO output (Engine::watchLfo, sampled every tick: 1.63 found that sampling at frame rate "all looks like saw").
// [mixtile] the MIXER tile's level meter rides on the same frames (same 20 fps cap, load freeze, setting, block-shown
// gate) and the same take of the selected track's peaks (post volume / pan / mute x master, as the MIXER strips): the
// MIXER strip's law (meter_px scaled to 189 px + meter_step), repainting only the meter box and only when its pixels
// change. It keeps falling after the sound stops (it does not wait for "playing"); off / not shown / another track = 0.
#pragma once
#include <cmath>
#include <cstring>
#include <functional>
#include "AppContext.h"
#include "fx/Registry.h"
#include "fx/FxAnimState.h"
#include "mix/MixMeter.h"                               // [midimixer]

namespace fxanim
{
class Driver
{
public:
    double hz = 20.0;                                   // frame cap
    int loadFreeze = 70;                                // %
    unsigned frames = 0, frozenTicks = 0;               // log / tests
    unsigned meterFrames = 0;                           // [mixtile] MIXER tile meter repaints (log / tests)
    int lastLoad = 0;                                   // [modvis] the CPU meter's percent at the last tick (FX page live values)
    unsigned liveFrames = 0, liveFrozen = 0;            // [modvis] FX page / dock live-value frames drawn / skipped (load)

    void pageShown() { seen = false; missed = 0; }

    // tm = the shown page is a TRACK MENU page; load = the CPU meter's percent
    void tick (AppContext& app, bool tm, int load, const std::function<void (juce::Rectangle<int>)>& repaint)
    {
        lastLoad = load;                                                // [modvis] the FX pages' live values freeze with us
        if (! app.settings.animFxIcons || ! tm || app.tm.home == nullptr)
        { if (active) stop (app, repaint, tm); mixClear (app, tm ? repaint : nullptr); return; }   // [mixtile]
        if (trackmenu_block_draws != lastDraws) { lastDraws = trackmenu_block_draws; seen = true; missed = 0; }
        if (! seen) { if (active) stop (app, nullptr, false); mixClear (app, nullptr); return; }
        const double now = app.nowSec();
        const int t = app.model.selected & 15;
        if (t != track) { track = t; for (auto& l : live) l = {}; nLfo = 0; if (active) app.engine.watchLfo (t, Engine::kLfoOwnerTile); mixClear (app, repaint); }
        if (active && lfoOn) sampleLfo (app, now);
        if (now - lastFrame < 1.0 / hz) return;
        const float dt = (float) juce::jmin (0.1, now - lastFrame);
        lastFrame = now;
        if (load >= loadFreeze) { ++frozenTicks; return; }              // frozen: the last frame stays
        float pk[2];
        app.engine.takeTrackPeaks (t, pk[0], pk[1]);
        level = juce::jmax (pk[0], pk[1]);
        if (app.model.track[t].type == 2) midiMeter (app, t, now, repaint);   // [midimixer] MIDI / AS-1: notes, not audio
        else mixMeter (app, pk, dt, repaint);                           // [mixtile]
        if (level > 1.0e-4f) lastSound = now;
        const bool playing = app.engine.isPlaying() || now - lastSound < 0.5;
        if (! playing) { if (active) stop (app, repaint, true); return; }
        if (! active) { active = true; app.engine.watchLfo (t, Engine::kLfoOwnerTile); lfoOn = false; nLfo = 0; }
        if (missed > 4) { seen = false; stop (app, nullptr, false); mixClear (app, nullptr); return; }  // our repaints drew no block: not shown
        ++missed;
        clock += dt;
        frame (app, t, dt, repaint);
        ++frames;
    }

private:
    Live live[TM_MAX_FX];
    fxa_state_t st[TM_MAX_FX] {};
    bool active = false, seen = false, lfoOn = false;
    unsigned lastDraws = 0;
    int missed = 0, track = -1;
    double lastFrame = 0, lastSound = -10;
    float clock = 0, level = 0, prevLevel = 0;
    static constexpr int kRing = 512;                   // 2.56 s at one sample a tick
    float ring[kRing] {}; double ringT[kRing] {}; int head = 0, nLfo = 0;
    float trace[FXA_LFO_N] {};

    // [mixtile] the MIXER tile meter (trackmenu_model_t mix_meter / mix_peak, MIXER strip pixels 0..189)
    static juce::Rectangle<int> meterRect() { int x, y, w, h; trackmenu_mixer_meter_box (&x, &y, &w, &h); return { x, y, w, h }; }
    void mixMeter (AppContext& app, const float pk[2], float dt, const std::function<void (juce::Rectangle<int>)>& repaint)
    {
        auto& m = app.tm;
        const int k0 = trackmenu_mixer_meter_key (&m);
        m.mix_midi = 0;                                                 // [midimixer]
        for (int c = 0; c < 2; ++c)
            meter_step (&m.mix_meter[c], &m.mix_peak[c], pk[c] > 1.0e-6f ? meter_px (20000.0f * std::log10 (pk[c])) * 189.0f / 238.0f : 0.0f, dt);
        if (trackmenu_mixer_meter_key (&m) != k0 && repaint) { repaint (meterRect()); ++meterFrames; }
    }
    // [midimixer] a MIDI / AS-1 track's tile: VELOCITY + NOTES HELD from the MIDI out path (mix/MixMeter.h)
    void midiMeter (AppContext& app, int t, double now, const std::function<void (juce::Rectangle<int>)>& repaint)
    {
        auto& m = app.tm;
        const int k0 = trackmenu_mixer_meter_key (&m);
        auto* ml = app.engine.midiLinkNow();
        auto& mt = midimix::meters()[t & 15];
        mt.step (ml == nullptr ? 0u : ml->tracks[t & 15].routed() ? app.engine.partMeterWord (t) : ml->out.meterWord (t), now, app.engine.isPlaying());   // [multitrack] a part: the engine's
        m.mix_midi = 1; m.mix_vel = mt.level; m.mix_held = mt.held; m.mix_stuck = mt.stuck ? 1 : 0;
        m.mix_meter[0] = m.mix_meter[1] = m.mix_peak[0] = m.mix_peak[1] = 0.0f;
        if (trackmenu_mixer_meter_key (&m) != k0 && repaint) { repaint (meterRect()); ++meterFrames; }
    }
    void mixClear (AppContext& app, const std::function<void (juce::Rectangle<int>)>& repaint)
    {
        auto& m = app.tm;
        if (m.mix_midi && (m.mix_vel != 0.0f || m.mix_held != 0 || m.mix_stuck != 0))   // [midimixer]
        {
            const int k0 = trackmenu_mixer_meter_key (&m);
            m.mix_vel = 0.0f; m.mix_held = 0; m.mix_stuck = 0;
            if (k0 != trackmenu_mixer_meter_key (&m) && repaint) repaint (meterRect());
        }
        if (m.mix_meter[0] == 0.0f && m.mix_meter[1] == 0.0f && m.mix_peak[0] == 0.0f && m.mix_peak[1] == 0.0f) return;
        const int k0 = trackmenu_mixer_meter_key (&m);
        m.mix_meter[0] = m.mix_meter[1] = m.mix_peak[0] = m.mix_peak[1] = 0.0f;
        if (k0 != 0 && repaint) repaint (meterRect());
    }

    static juce::Rectangle<int> iconRect (int s) { int x, y, w, h; trackmenu_fx_icon_bounds (s, &x, &y, &w, &h); return { x, y, w, h }; }
    static juce::Rectangle<int> lfoRect() { int x, y, w, h; trackmenu_lfo_box (&x, &y, &w, &h); return { x, y, w, h }; }

    void stop (AppContext& app, const std::function<void (juce::Rectangle<int>)>& repaint, bool shown)
    {
        active = false; lfoOn = false;
        app.engine.releaseLfo (Engine::kLfoOwnerTile);                 // [lfoanim] only the tile's own watch (the LFO page may hold it)
        for (int s = 0; s < TM_MAX_FX; ++s)
            if (app.tm.fx_pic[s] != nullptr) { app.tm.fx_pic[s] = nullptr; if (shown && repaint) repaint (iconRect (s)); }
        if (app.tm.lfo_trace != nullptr) { app.tm.lfo_trace = nullptr; if (shown && repaint) repaint (lfoRect()); }
    }

    void sampleLfo (AppContext& app, double now)
    {
        ring[head] = app.engine.lfoShownValue(); ringT[head] = now;
        head = (head + 1) % kRing; nLfo = juce::jmin (nLfo + 1, kRing);
    }

    unsigned tileFrame = 0;                                              // [fxtiles] half-rate 57 px frames
    void frame (AppContext& app, int t, float dt, const std::function<void (juce::Rectangle<int>)>& repaint)
    {
        auto& m = app.tm;
        auto& host = app.engine.fxHost();
        const double bpm = app.engine.getTempo();
        const bool rows = m.nfx >= 3 && m.kind < 2 && ! m.plugin_track;   // [plugintype] PLUGIN rows: still 16 px icons
        // TRANSIENT / AUTO WAH: an onset = the level jumped > 6 dB since the last frame
        const bool onset = level > 0.01f && level > prevLevel * 2.0f;
        prevLevel = level;
        ++tileFrame;                                                     // [fxtiles]
        for (int s = 0; s < TM_MAX_FX; ++s)
        {
            const fx::TypeInfo* ty = rows ? host.committed (t, s) : nullptr;
            if (ty == nullptr || m.bypass_fx[s])
            {
                if (m.fx_pic[s] != nullptr) { m.fx_pic[s] = nullptr; repaint (iconRect (s)); }
                continue;
            }
            int v[fx::kMaxParams] {};
            for (int k = 0; k < ty->numParams; ++k)
            {
                const int32_t x = host.sent (t, s, k);                  // knob + lock + modulation as the DSP got it
                v[k] = x != fx::kNoValue ? (int) x : (int) host.base (t, s, k);   // not sent yet: the slot's own value
            }
            fxa_state_t& S = st[s];
            Inputs in;
            in.bpm = bpm; in.dt = dt; in.level = level; in.onset = onset;
            in.dspPhase = host.lfoPhase (t, s); in.duckTrig = host.duckTriggers (t, s);
            in.grDb = needsGr (*ty) ? host.takeIconGr (t, s) : 0.0f;
            if (! state (*ty, v, live[s], in, S)) { if (m.fx_pic[s] != nullptr) { m.fx_pic[s] = nullptr; repaint (iconRect (s)); } continue; }
            S.t = clock;
            if (trackmenu_fx_tiles())                                    // [fxtiles] the tall tiles: 57 px frames
            {                                                            // (6x the pixels: every other frame, ~10 fps)
                if ((tileFrame & 1) != 0 && m.fx_pic[s] != nullptr) continue;
                const image_t* rest57 = m.fx_src[s] != nullptr || m.fx_fn[s] != nullptr
                                        ? fxanim_rest57 (m.fx_src[s], m.fx_fn[s], S.kind) : fxanim_stock_pic (m.fx_type[s]);
                m.fx_pic[s] = fxanim_prepare_big (s, rest57, &S);
                repaint (iconRect (s));
                continue;
            }
            const image_t* rest = m.fx_src[s] != nullptr || m.fx_fn[s] != nullptr ? fxanim_rest (m.fx_src[s], m.fx_fn[s], FXA_STILL)
                                : fxanim_rest (fxanim_stock_pic (m.fx_type[s]), nullptr, FXA_STILL);
            m.fx_pic[s] = fxanim_prepare (s, rest, &S);                 // drawn by the walker inside paint (GPU sink)
            repaint (iconRect (s));
        }
        // the LFO tile: the last 2 s of the track's LFO output, column k = the newest sample at or before its time
        if (! m.bypass_lfo && nLfo > 1)
        {
            const double tn = app.nowSec();
            int idx = (head + kRing - 1) % kRing, left = nLfo;
            for (int k = FXA_LFO_N - 1; k >= 0; --k)
            {
                const double tk = tn - 2.0 + (k + 1) * (2.0 / FXA_LFO_N);
                while (left > 1 && ringT[idx] > tk) { idx = (idx + kRing - 1) % kRing; --left; }
                trace[k] = ring[idx];
            }
            m.lfo_trace = trace;
            repaint (lfoRect());
        }
        lfoOn = ! m.bypass_lfo;
    }

};

inline Driver& driver() { static Driver d; return d; }
}
