// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixtile] TRACK MENU > MIXER (PageId::TmMixer): ours. Stock's MIXER picture in the Track Menu block is dead
// (f_1_p2520_mixer: no button, no handler, not in the hub's knob walk, on every track type; research scratchpad
// mixertile). Ours makes it a tile like the others (user 2026-11-27, OPTIMIZATION_NOTES item 14):
//   tap        = this page: the Track Menu with MIXER focused + this track's mixer dock (stock dock look, head TRACK n
//                as stock's MIXER dock): 1 VOLUME  2 PAN  3 SEND AMOUNT | 4 PRE/POST  5 OUT ASSIGN  6 MUTE/SOLO
//                (the MIXER page's values: mix/TrackMix.h writes the same tree properties / engine, so a change shows
//                on the MIXER / OUTPUT SETTING pages and back; no undo, as the MIXER page)
//   held step  + knob 1-3 = that step's VOLUME / PAN / SEND AMOUNT lock (stock ids 0xd / 0xe / 0xf, as stock's MIXER
//                page dock writes them; stock plays them: Voice.h applyStepLocks); the dock shows the lock in stock's
//                record frame and the tile is drawn selected (blue) while the held step has one. MIDI / AS-1: no locks
//                (those words are CC1 locks there): knobs 1-3 do nothing while a step is held (as the MIXER page).
//   tile again = the MIXER page with this track selected (the selected track is the MIXER's selected strip).
// The tile's level meter: FxAnim.h. Title starts with "TRACK MENU" (the FX animation / strip refresh gates).
// [midimixer] MIDI / AS-1 track = the MIDI MIXER (mix/MidiMix.h): 1 VOLUME (CC 7)  2 PAN (CC 10)  3 SEND (CC 91) |
//   4 -  5 -  6 MUTE/SOLO (no PRE/POST, no OUT ASSIGN: no audio). SHIFT + knob 1-3 = that knob's CC number (OFF,
//   0..127; the dock shows "CC 7" / "OFF"). A value never set reads "--" (nothing sent). The label is the track's
//   INSTRUMENT guide name of the CC when it has one, "CC n" for a CC other than the default, else stock's picture.
//   The tile meter shows VELOCITY + NOTES HELD (FxAnim.h midiMeter).
#pragma once
#include "../motion/MotionUi.h"                 // [motionrec]
#include "../Page.h"
#include "../Log.h"
#include "TrackShared.h"
#include "../mix/TrackMix.h"
#include "../mix/MixMeter.h"                               // [midimixer]

class TmMixerPage final : public Page
{
public:
    using Page::Page;
    const char* title() const override { return "TRACK MENU > MIXER"; }

    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        app.tm.title_pic = nullptr;
        app.tm.focus = TM_MIXER;
        tracks::refreshTrackMenu (app);
        lastTrack = app.model.selected;
        midimix::meters()[app.model.selected & 15].clear();                    // [midimixer] no stale flash on entry
        refresh();
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        const auto clip = g.getClipBounds();                       // the meter / tile repaints: the block alone (FxAnim)
        if (juce::Rectangle<int> (18, 108, 764, 274).contains (clip))
        {
            r.run (g, [clip, this] (emit_fn e, void* c) {
                draw_op_t o {}; o.kind = OP_FILL; o.x = clip.getX(); o.y = clip.getY(); o.w = clip.getWidth(); o.h = clip.getHeight(); o.argb = 0xff000000u;
                e (c, &o);
                trackmenu_walk_block (&app.tm, e, c); });
            return;
        }
        r.run (g, [this] (emit_fn e, void* c)
        {
            trackmenu_walk_frame (&app.tm, e, c);
            walkDock (e, c);
        });
    }
    void walkDock (emit_fn e, void* c)                                          // [homemix] HOME draws it too
    {
        trackmenu_mixer_dock_walk (knob, app.model.selected, locked | (midi ? TM_MIXDOCK_MIDI : 0), e, c);
        for (int k = 0; k < 3; ++k) if (midiLabel[k].isNotEmpty()) trackmenu_dock_label (k, midiLabel[k].toRawUTF8(), 0xffb53839u, e, c);   // [midimixer]
        trackmenu_lock_tags (lockModes, e, c);                                  // [locks]
        md.walk (e, c);                                                         // [motionrec]
    }

    bool button (const char* n, bool down) override
    {
        if (down && ! std::strcmp (n, "back")) { app.go (PageId::TrackMenu); return true; }
        return false;
    }

    void focusMoved (int id) override { tracks::hubFocusMoved (app, id); }
    bool focusList (focus::List& l) override { return tracks::hubFocusList (app, l); }

    void encoders (const panel_state_t& ps) override
    {
        if (app.project == nullptr) return;
        const int t = app.model.selected & 15, st = trackmix::lockStep (app);
        bool ch = false;
        if (trackmix::isMidi (app, t))                                          // [midimixer] the MIDI MIXER
        {
            for (int k = 0; k < 3; ++k)
            {
                const int d = app.held ("shift") ? ps.enc_delta[k] : ps.enc_fast[k];
                if (d == 0) continue;
                if (app.held ("shift")) ch |= trackmix::stepMidiCc (app, t, k, d);
                else if (st >= 0) ch |= trackmix::writeMidiLock (app, t, st, k, d, "TRACK MENU MIXER");   // a held step: its lock
                else ch |= trackmix::set (app, t, k, trackmix::value (app, t, k) + d);
            }
            if (const int d = ps.enc_delta[5]; d != 0 && trackmix::stepMuteSolo (app, t, d))
            {
                logLine ("TRACK MENU MIXER: track " + juce::String (t + 1) + (trackmix::muted (app, t) ? " MUTE" : trackmix::soloed (app, t) ? " SOLO" : " MUTE/SOLO off"));
                ch = true;
            }
            if (ch) { refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); }
            return;
        }
        for (int k = 0; k < 3; ++k)
        {
            const int d = ps.enc_fast[k];
            if (d == 0) continue;
            if (st >= 0)                                        // a held step: its lock (MIDI / AS-1: nothing)
            {
                if (trackmix::lockable (app, t)) { trackmix::writeLock (app, t, st, k, d, "TRACK MENU MIXER"); ch = true; }
            }
            else ch |= trackmix::set (app, t, k, trackmix::value (app, t, k) + d);
        }
        if (const int d = ps.enc_delta[3]; d != 0 && (d > 0) != mixtree::sendPost (app, t))   // right = POST, left = PRE
        { mixtree::setSendPost (app, t, d > 0); ch = true; }
        if (const int d = ps.enc_delta[4]; d != 0)
            if (const int nv = trackmix::stepAssign (app, t, d); nv >= 0)
            {
                logLine ("TRACK MENU MIXER: track " + juce::String (t + 1) + " OUT ASSIGN " + trackmix::assignNames()[nv]);
                ch = true;
            }
        if (const int d = ps.enc_delta[5]; d != 0 && trackmix::stepMuteSolo (app, t, d))
        {
            logLine ("TRACK MENU MIXER: track " + juce::String (t + 1) + (trackmix::muted (app, t) ? " MUTE" : trackmix::soloed (app, t) ? " SOLO" : " MUTE/SOLO off"));
            ch = true;
        }
        if (ch) { refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); }
    }

    bool touch (int x, int y) override
    {
        {   // [locks] hold a step + tap the VOLUME / PAN cell = that lock's end mode STEP <-> LATCH (as the FX pages)
            const int t = app.model.selected & 15, st = trackmix::lockStep (app), pos = y >= 391 ? tracks::dockCellAt (x) : -1;
            if (pos >= 0 && pos < 3 && st >= 0 && trackmix::midiLockable (app, t))        // [midimixer] MIDI MIXER lock: STEP <-> LATCH
            {
                if (const int m = trackmix::toggleMidiLatch (app, t, st, pos); m >= 0)
                    logLine ("TRACK MENU MIXER track " + juce::String (t + 1) + " step " + juce::String (st + 1) + " MIDI MIXER lock " + juce::String (pos + 1) + ": " + seq::lockModeName (m));
                refresh(); repaint ({ 0, 391, SCREEN_W, 89 });
                return true;
            }
            if (pos >= 0 && pos < 2 && st >= 0 && trackmix::lockable (app, t))
            {
                const int m = app.seq->cycleLockMode (t, st, 16 + pos, 1);
                if (m >= 0) { app.seq->stepKnobTurned(); logLine ("TRACK MENU MIXER track " + juce::String (t + 1) + " step " + juce::String (st + 1)
                                                                   + (pos == 0 ? " VOLUME" : " PAN") + " lock: " + seq::lockModeName (m)); }
                refresh(); repaint ({ 0, 391, SCREEN_W, 89 });
                return true;
            }
        }
        // the focused MIXER tile tapped again (also the hub's re-sent second tap): the MIXER page, this track selected
        if (y < 391 && ! app.tm.bypass_mode && trackmenu_hit (&app.tm, x, y) == TM_MIXER)
        {
            logLine ("TRACK MENU MIXER -> MIXER (track " + juce::String (app.model.selected + 1) + ")");
            app.go (PageId::Mixer);
            return true;
        }
        return y < 391 && tracks::trackMenuTouch (app, x, y, PageId::TrackMenu);
    }
    TouchTarget touchTarget (int x, int y) override
    { return buttonIf ([&] (juce::Rectangle<int>& r, float& a, juce::Rectangle<int>& h) { return y < 391 && tracks::trackMenuButton (app, x, y, r, a, h); }); }

    void tick() override
    {
        if (app.model.selected != lastTrack) { lastTrack = app.model.selected; tracks::refreshTrackMenu (app); refresh(); repaintAll(); return; }
        if (follow()) repaint ({ 0, 391, SCREEN_W, 89 });
    }
    // the dock follows the held step, SHIFT (no locks with SHIFT) and edits made elsewhere (MUTE pad mode, MIXER). true = it
    // changed ([homemix] HOME shows this dock on PLUGIN / INSTRUMENT tracks)
    bool follow()
    {
        bool ch = false;
        const int t = app.model.selected & 15;
        const int key = trackmix::lockStep (app) * 8 + trackmix::lockBits (app, t, trackmix::lockStep (app)) + trackmix::midiLockBits (app, t, trackmix::lockStep (app)) * 4096 * 8   // [midimixer]
                      + (int) ((app.engine.muteBits() >> t & 1u) << 12) + (int) ((app.engine.soloBits() >> t & 1u) << 13)
                      + (app.held ("shift") ? 1 << 14 : 0);                                // [midimixer] the CC layer
        if (key != lastKey) { lastKey = key; refresh(); ch = true; }
        if (md.update (app)) { refresh(); ch = true; }                       // [motionrec]
        return ch;
    }

    // [mixtile] the dock from the tree (+ the held step's locks), as shown; tests read it
    knob_view_t knob[6] {};
    int locked = 0;
    int lockModes[6] {};                                                        // [locks] tags under the cells
    bool midi = false;                                                          // [midimixer]
    juce::String midiLabel[3];
    void midiEdited() override { tracks::refreshTrackMenu (app); refresh(); repaintAll(); }   // [midiincc] MIDI IN CC
    void refresh() { refreshBase(); motionApply(); }                           // [motionrec] + the lane marks / values
    motionui::Dock md;                                                          // [motionrec]
    bool motionCell (int cell, int& t, int& d) const override { t = md.t; d = cell >= 0 && cell < 6 ? md.dest[cell] : 0; return d != 0; }
    void motionApply()
    {
        md.t = app.model.selected & 15; md.clear();
        md.dest[0] = mod::Volume; md.dest[1] = mod::Pan; md.dest[2] = mod::Send;
        const bool shCc = midi && app.held ("shift");
        for (int k = 0; k < 3; ++k)
        {
            knob[k].vcolor = 0;
            if ((locked >> k & 1) || shCc) continue;
            md.follow (knob[k], k, [this, k] (float v, knob_view_t& kv)
            {
                int x = (int) std::lround (v) - (midi && k == 1 ? 64 : 0);
                x = k == 1 ? juce::jlimit (-64, 64, x) : juce::jlimit (0, 127, x);
                if (k == 1 && x == 0) std::snprintf (kv.value, sizeof kv.value, "C");
                else if (k == 1) std::snprintf (kv.value, sizeof kv.value, "%c%d", x < 0 ? 'L' : 'R', std::abs (x));
                else std::snprintf (kv.value, sizeof kv.value, "%d", x);
                kv.pos = k == 1 ? 0.5f + x / 128.0f : x / 127.0f;
            });
        }
    }
    void refreshBase()
    {
        const int t = app.model.selected & 15;
        midi = trackmix::isMidi (app, t);
        for (auto& l : midiLabel) l = {};
        if (midi)                                                               // [midimixer]
        {
            const auto td = tracks::track (app, t);
            trackmenu_mixer_dock (knob, 0, 0, 0, 0, "", trackmix::muted (app, t) ? 1 : 0, trackmix::soloed (app, t) ? 1 : 0);
            const bool sh = app.held ("shift");
            for (int k = 0; k < 3; ++k)
            {
                if (sh) midimix::ccText (td, k, knob[k].value, (int) sizeof knob[k].value);
                else midimix::valueText (td, k, knob[k].value, (int) sizeof knob[k].value);
                knob[k].pos = midimix::gaugePos (td, k);
                knob[k].dim = midimix::cc (td, k) < 0 ? 1 : 0;
                midiLabel[k] = midimix::label (td, k);
                if (midiLabel[k].isNotEmpty()) knob[k].label = nullptr;
            }
            knob[3] = {}; knob[4] = {};
            locked = 0;
            for (auto& m : lockModes) m = 0;
            if (const int st = trackmix::lockStep (app); st >= 0 && ! sh)          // a held step: its MIXER locks
                for (int k = 0; k < 3; ++k)
                {
                    bool la = false;
                    const int v = trackmix::midiLock (app, t, st, k, &la);
                    if (v == INT_MIN) continue;
                    locked |= 1 << k;
                    lockModes[k] = la ? 1 : 0;
                    if (k == 1 && v == 0) std::snprintf (knob[1].value, sizeof knob[1].value, "C");
                    else if (k == 1) std::snprintf (knob[1].value, sizeof knob[1].value, "%c%d", v < 0 ? 'L' : 'R', std::abs (v));
                    else std::snprintf (knob[k].value, sizeof knob[k].value, "%d", v);
                    knob[k].pos = k == 1 ? 0.5f + v / 128.0f : v / 127.0f;
                }
            return;
        }
        trackmenu_mixer_dock (knob, trackmix::volume (app, t), trackmix::pan (app, t), trackmix::send (app, t), mixtree::sendPost (app, t) ? 1 : 0,
                              trackmix::assignNames()[trackmix::assign (app, t)], trackmix::muted (app, t) ? 1 : 0, trackmix::soloed (app, t) ? 1 : 0);
        locked = 0;
        for (auto& m : lockModes) m = 0;                                        // [locks]
        const int st = trackmix::lockStep (app);
        if (st < 0 || ! trackmix::lockable (app, t)) return;
        for (int k = 0; k < 2; ++k) if (trackmix::lock (app, t, st, k) != seq::kNoLock) lockModes[k] = app.seq->lockMode (t, st, 16 + k);
        for (int k = 0; k < 3; ++k)
            if (const int32_t l = trackmix::lock (app, t, st, k); l != seq::kNoLock)
            {
                const int v = trackmix::clampValue (k, (int) l);
                locked |= 1 << k;
                if (k == 1 && v == 0) std::snprintf (knob[1].value, sizeof knob[1].value, "C");
                else if (k == 1) std::snprintf (knob[1].value, sizeof knob[1].value, "%c%d", v < 0 ? 'L' : 'R', std::abs (v));
                else std::snprintf (knob[k].value, sizeof knob[k].value, "%d", v);
                knob[k].pos = k == 1 ? 0.5f + v / 128.0f : v / 127.0f;
            }
    }

private:
    int lastTrack = -1, lastKey = -1;
};
