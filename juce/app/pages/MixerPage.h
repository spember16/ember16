// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// MIXER (header mixer icon): 16 strips (S send / P pan dials, fader marker, level meter), ANALOG FILTER SETTING,
// FX SETTING MODE / TYPE (values only: the FX are wave 2), OUTPUT SETTING (logs only), SEND and MASTER meters.
// Knobs 1-6: VOLUME PAN SEND AMOUNT of the selected track | HEADPHONES SEND MASTER. Pads and touch select the strip
// (pads still play). Values are read and written in the project tree (lossless save) and the engine snapshot.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "TrackShared.h"
#include "../mix/MixTree.h"                                // [mixout] buses
#include "../mix/TrackMix.h"                               // [mixtile] one track's values + locks (shared with the tile)
#include "../mix/StripDrag.h"                              // [uitweaks] strip touch zones + drag law (shared with OUTPUT)
#include "../mix/MixMeter.h"                               // [midimixer] MIDI strips: VELOCITY + NOTES HELD
#include "../FxAnim.h"                                     // [midimixer] the animation rules (load freeze)
#include "../motion/MotionStrips.h"                        // [mixermotion] strip + dock marks, values follow the lanes
// [midimixer] a MIDI / AS-1 strip is its MIDI MIXER (mix/MidiMix.h, as the TRACK MENU MIXER tile): fader = VOLUME (CC 7),
// P dial = PAN (CC 10), S dial = SEND (CC 91); knobs 1-3 with it selected the same, SHIFT + knob 1-3 its CC numbers
// (no PRE/POST); its meter = VELOCITY (left) + NOTES HELD (right) at <= 20 fps, frozen with the FX icons (CPU load >=
// 70 %), dark with UTILITY > SCREEN > ANIMATED FX ICONS = OFF.
extern "C" {
#include "../../../src/mixer.h"
#include "../../../src/fxpage.h"                           // [mixout] list popup (ANALOG FILTER SETTING)
}

class MixerPage final : public Page
{
public:
    bool popupOpen() const override { return pop.pop_open != 0; }  // [uitweaks] a popup: no header BPM box (Shell)
    using Page::Page;

    const char* title() const override { return "MIXER"; }

    void enter() override
    {
        volEdit = false;                                                     // [bigknob]
        seenScene = app.project != nullptr ? app.project->scene : -1;        // [bugfix] tick() follows scene changes
        mixer_model_default (&mm, &app.model);
        if (auto* p = app.project)
        {
            auto& root = p->tree;
            for (int t = 0; t < 16; ++t)
            {
                auto td = tracks::track (app, t);
                mm.vol[t] = trackmix::volume (app, t);                         // [midimixer] MIDI: its MIDI MIXER values
                mm.pan[t] = trackmix::pan (app, t);
                mm.send[t] = trackmix::send (app, t);
                mm.midi[t] = trackmix::isMidi (app, t) ? 1 : 0;
                mm.send_pre[t] = mixtree::sendPost (app, t) ? 0 : 1;                // [mixout]
                mm.mute[t] = (bool) td.getProperty ("muteSetting", false);
                mm.solo[t] = (bool) td.getProperty ("soloSetting", false);
            }
            mm.master = tracks::masterVolume (app); mm.master_max = tracks::masterVolumeMax (app);   // [masterpage] in effect
            mm.headphones = (int) root.getProperty ("headphoneVolume", 127);
            mm.sendvol = (int) root.getProperty ("sendTrackVolume", 100);
            auto rd = tracks::routing (app);                       // newer projects keep these in RoutingData
            auto pick = [&] (const char* k, const juce::var& d) { return rd.hasProperty (k) ? rd.getProperty (k) : root.getProperty (k, d); };
            mm.filter = pick ("daveSmithRouteMode", "DaveSmithRouteMode_Master").toString() == "DaveSmithRouteMode_Master"
                          ? -1 : juce::jlimit (0, 15, (int) pick ("daveSmithSendTrack", 0));   // track mode name UNVERIFIED
            mm.fx_mode = rd.getProperty ("effectMode").toString() == "EffectModeMaster" ? 1 : 0;
            auto fx = tracks::scene (app).getChildWithName (mm.fx_mode ? "MasterFx" : "SendFx");
            const auto eff = bustree::eff (fx);                                          // [busfx] ours: Sp16BusFx
            fxName = fxtree::typeName (eff);
            mm.fx_type = mixer_fx_index (fxName.toRawUTF8());
            const auto* ety = bustree::type (eff);                                       // [busfx] no stock TYPE picture:
            fxText = mm.fx_type == 0 && ety != nullptr ? juce::String (ety->displayName) : juce::String();   // the name
            if (const auto mn = bustree::missingName (fx); mn.isNotEmpty()) fxText = mn + " MISSING";   // [airwindows]
            mm.fx_text = fxText.isNotEmpty() ? fxText.toRawUTF8() : nullptr;
            mm.fx_both = mixtree::both (app) ? 1 : 0;                                    // [busboth] badge + both names
            for (int m = 0; m < 2; ++m)
                bothName[m] = mix::busChoices()[(size_t) bustree::choice (mixtree::fxNode (app, m == 1))].caption;
            mm.fx_send_name = bothName[0].toRawUTF8(); mm.fx_master_name = bothName[1].toRawUTF8();
        }
        strips.reset(); strips.poll (app, mm, 3);                                // [mixermotion] marks before the first paint
        updateDock();
        lastMeter = 0.0;
        for (int t = 0; t < 16; ++t) { midimix::meters()[t].clear(); mm.mvel[t] = 0.0f; mm.mheld[t] = mm.mstuck[t] = 0; }   // [midimixer] no stale flash
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        const uint32_t mu = app.engine.muteBits(), so = app.engine.soloBits();   // MUTE pad mode edits (Shell)
        for (int t = 0; t < 16; ++t) { mm.mute[t] = (int) (mu >> t & 1u); mm.solo[t] = (int) (so >> t & 1u); }
        // [opt A5] remember what each strip's meter band shows after this paint. Every repaint that reaches a band
        // covers all of it (full screen, all strips, one band), so "intersects" = "repainted".
        int keys[16];
        mixer_strip_keys (&mm, keys);
        for (int t = 0; t < 16; ++t) if (g.clipRegionIntersects (band (t))) shown[t] = keys[t];
        r.run (g, [this] (emit_fn e, void* c)
        {
            mixer_walk (&mm, e, c);
            md.walk (e, c);                                                  // [mixermotion] dock marks (cells 1-3)
            for (int k = 0; k < 3; ++k) if (midiLabel[k].isNotEmpty()) trackmenu_dock_label (k, midiLabel[k].toRawUTF8(), 0xffb53839u, e, c);   // [midimixer]
            if (pop.pop_open) fxpage_pop_walk (&pop, e, c);                  // [mixout]
            static const int CX[3] = { 11, 150, 288 };                   // [touch2] a held step's locks (stock frame)
            for (int i = 0; i < 3; ++i) if (framed[i]) skin_sliced ("p0631_recordframe", nullptr, CX[i] + 3, 405 + 7, 81, 15, e, c);
        });
        if (volEdit && ! pop.pop_open)                                      // [bigknob] stock: the edited strip greyed
            r.fill (g, juce::Rectangle<int> (MIX_STRIP_X0 + MIX_STRIP_W * (app.model.selected & 15), MIX_STRIP_Y, MIX_STRIP_W, MIX_STRIP_H),
                    juce::Colours::white.withAlpha (0.3f));
    }

    bool button (const char* n, bool down) override
    {
        if (pop.pop_open)                                                   // [mixout] modal popup
        {
            if (! std::strcmp (n, "home")) { if (down) pop.pop_open = 0; return false; }   // [tidy4] stock: HOME goes HOME
            if (down && ! std::strcmp (n, "back")) { pop.pop_open = 0; repaintAll(); }
            else if (down && ! std::strcmp (n, "selector")) popCommit();
            return true;
        }
        if (down && volEdit && ! std::strcmp (n, "selector")) { volEdit = false; repaintAll(); return true; }   // [bigknob] push again: walk
        if (down && ! std::strcmp (n, "back")) { app.go (backTo); return true; }   // [uitweaks] origin (stock: HOME)
        return false;
    }

    // [uitweaks] where BACK goes (user 2026-11-29): opened from the TRACK MENU MIXER tile (2nd tap) = back to that tile's
    // dock (TRACK MENU > MIXER, the selected track); opened any other way = HOME (stock). Its own sub-pages (OUTPUT
    // SETTING, MASTER/SEND FX) and the popups over it (MASTER KEY, BPM/QUANTIZE) come back here keeping the origin.
    // The Shell calls this on every entry with the page shown before.
    PageId backTo = PageId::Home;
    static PageId originAfter (PageId from, PageId was)
    {
        if (from == PageId::TmMixer) return PageId::TmMixer;
        if (from == PageId::OutputSetting || from == PageId::MixFx || from == PageId::MasterKey || from == PageId::BpmQuantize
            || from == PageId::Mixer || from == PageId::Motion) return was;                  // [mixermotion] MOTION's BACK
        return PageId::Home;
    }
    void enteredFrom (PageId from) { backTo = originAfter (from, backTo); }
    void midiEdited() override                                         // [midiincc] MIDI IN CC: strips + dock re-read
    {
        if (app.project == nullptr) return;
        for (int t = 0; t < 16; ++t)
        {
            auto td = tracks::track (app, t);
            mm.vol[t] = trackmix::volume (app, t); mm.pan[t] = trackmix::pan (app, t); mm.send[t] = trackmix::send (app, t);
            mm.mute[t] = (bool) td.getProperty ("muteSetting", false);
        }
        updateDock(); repaintAll();
    }

    // [bigknob] stock (emulator 2026-11-29 sel_MIXER + probe; MixerViewController has no turn handler of its own): the
    // mode: the strip is greyed and the selector steps that track's VOLUME (1 per detent, as knob 1); push again = walk
    bool volEdit = false;
    int seenScene = -1;                                                      // [bugfix] the scene the strips were read from
    juce::String fxName, fxText;                                                 // [busfx] FX SETTING TYPE text
    juce::String bothName[2];                                                    // [busboth] SEND / MASTER captions (BOTH look)
    bool focusList (focus::List& l) override
    {
        if (pop.pop_open || volEdit) return false;
        l.pageDraws = true; l.wrap = true; l.shiftWalks = true;
        l.cur = app.model.selected;
        for (int i = 0; i < 16; ++i) l.add (0, 0, 0, 0, i);
        return true;
    }
    void focusMoved (int id) override { select (id); }
    bool focusPush (int) override { volEdit = true; logLine ("MIXER: selector edits VOLUME"); repaintAll(); return true; }

    void encoders (const panel_state_t& ps) override
    {
        const int t = app.model.selected;
        auto* p = app.project;
        if (p == nullptr) return;
        auto& root = p->tree;
        if (pop.pop_open)                                                   // [mixout] the selector moves the cursor
        {
            if (const int d = ps.enc_delta[6]) { pop.pop_cursor = listwin_step (pop.pop_cursor, d > 0 ? 1 : -1, &pop.pop_top, pop.pop_n, 14); repaintAll(); }   // [ui] window follows
            return;
        }
        if (mm.midi[t])                                                     // [midimixer] SHIFT + knob 1-3: the CC numbers
        {
            if (app.held ("shift"))
            {
                bool ch = false;
                for (int k = 0; k < 3; ++k) if (ps.enc_delta[k] != 0) ch |= trackmix::stepMidiCc (app, t, k, ps.enc_delta[k]);
                if (ch) changed (false);
            }
        }
        else
        if (app.held ("shift") && ps.enc_delta[2] != 0)                     // [mixout] SHIFT + knob 3: FX SEND PRE / POST
        {
            const bool post = ps.enc_delta[2] > 0;                          // right = POST, left = PRE
            if (post != (mm.send_pre[t] == 0)) { mm.send_pre[t] = post ? 0 : 1; mixtree::setSendPost (app, t, post); changed (true); }
        }
        for (int k = 0; k < 3; ++k)
            if (int d = ((k == 2 || mm.midi[t]) && app.held ("shift")) ? 0 : ps.enc_fast[k] + (k == 0 && volEdit ? ps.enc_delta[6] : 0))   // [bigknob]
            {
                const int cur = k == 0 ? mm.vol[t] : k == 1 ? mm.pan[t] : mm.send[t];
                if (lockStep() >= 0 && app.model.track[t].type == 2)            // [midiguides] MIDI: words 0xd..0xf = CC1 PARAMETER3..5
                { if (trackmix::writeMidiLock (app, t, lockStep(), k, d, "MIXER")) { updateDock(); repaint ({ 0, 391, SCREEN_W, 89 }); } }   // [midimixer] our own lock
                else if (lockStep() >= 0) writeLock (k, cur, d);                // [touch2] a step held: its lock
                else setStrip (k, t, cur + d);
            }
        if (int d = ps.enc_fast[3])
        {
            mm.headphones = juce::jlimit (0, 127, mm.headphones + d);  // [mixout] PHONES level
            mixtree::setHeadphones (app, mm.headphones);
            changed (false);
        }
        if (int d = ps.enc_fast[4])
        {
            mm.sendvol = juce::jlimit (0, 127, mm.sendvol + d);         // [mixout] SEND return level
            mixtree::setSendVolume (app, mm.sendvol);
            changed (false);
        }
        if (int d = ps.enc_fast[5])
        {
            tracks::nudgeMasterVolume (app, d);                         // [masterpage] stops at 0 dB while MASTER is ON
            mm.master = tracks::masterVolume (app); mm.master_max = tracks::masterVolumeMax (app);
            changed (false);
        }
    }

    // [touch2] ours (stock strips are not touchable): touch a strip = select it (on the down, as before); then a vertical
    // drag on its S dial = SEND AMOUNT, on its P dial = PAN, on its fader / meter = VOLUME (same writes as knobs 1-3),
    // relative to where the finger went down (a few px dead zone); SHIFT = fine (1/4). [uitweaks] the whole column down
    // to the dock line (number box too) + the outer margins, the law in mix/StripDrag.h
    bool touch (int x, int y) override
    {
        drag.end();
        if (pop.pop_open)                                                   // [mixout]
        {
            const int r = fxpage_pop_row_at (&pop, x, y);
            if (r == -2) { pop.pop_open = 0; repaintAll(); }
            else if (r >= 0) { if (r == pop.pop_cursor) popCommit(); else { pop.pop_cursor = r; repaintAll(); } }
            return true;
        }
        if (const int s = stripdrag::stripAt (x, y); s >= 0)                // [uitweaks]
        {
            select (s);
            const int k = stripdrag::zoneAt (y, true);                       // S dial, P dial, meter + fader + number
            drag.begin (k, s, y, stripValue (k, s), app.held ("shift"));
            shiftTap = app.held ("shift"); downY = y;                        // [mixermotion]
            return true;
        }
        if (mixer_hit_filter (x, y)) { openFilterPopup(); return true; }      // [mixout]
        if (masterStripRect().contains (x, y)) { app.go (PageId::Master); return true; }   // [masterpage] the MASTER strip
        if (mixer_hit_fx (x, y) && app.held ("shift"))                         // [busboth] SHIFT + FX SETTING: BUS FX STOCK <-> BOTH
        {
            mixtree::setBoth (app, ! mixtree::both (app));
            enter(); repaintAll();
            return true;
        }
        if (mixer_hit_fx (x, y)) { app.go (PageId::MixFx); return true; }       // [mixout] stock: MASTER/SEND FX page
        if (mixer_hit_output (x, y)) { app.go (PageId::OutputSetting); return true; }   // [mixout]
        return false;
    }

    // [touch2] ANALOG FILTER / FX / OUTPUT SETTING = stock buttons (release); strips act on the down (ours)
    TouchTarget touchTarget (int x, int y) override
    {
        if (pop.pop_open) return fxpage_pop_row_at (&pop, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};   // [mixout]
        if (mixer_hit_filter (x, y) || mixer_hit_fx (x, y) || mixer_hit_output (x, y))
            return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        if (masterStripRect().contains (x, y)) return TouchTarget::button (masterStripRect(), 0.113f);   // [masterpage]
        return {};
    }
    // [masterpage] the MASTER meter column (scale + meter, right of SEND): one tap = the MASTER page
    static juce::Rectangle<int> masterStripRect() { return { 726, 104, 62, 284 }; }

    void listScroll (int dy) override { if (pop.pop_open && dragRows (listAcc, dy, pop.pop_top, pop.pop_n, 14)) repaintAll(); }   // [bugfix] INSERT TRACK (17 rows)
    bool touchDrag (int, int y) override
    {
        if (! drag.active() || app.project == nullptr) return false;   // the strip that took the down (pads may select)
        if (int v; drag.move (y, app.held ("shift"), stripValue (drag.k, drag.strip), v)) setStrip (drag.k, drag.strip, v);   // [uitweaks]
        return true;
    }
    // [mixermotion] SHIFT + tap (no drag) on a strip's S dial / P dial / fader column = CLEAR MOTION of that lane (the
    // Shell's confirm); a SHIFT drag stays the fine drag, a strip without that lane: nothing (select only, as before)
    void touchUp() override
    {
        if (drag.active() && ! drag.moved)
        {
            if (shiftTap) motionTap (app, drag.strip, drag.k);
            else if (const int k = motionui::stripMarkAt (downY, 3); k >= 0 && mm.mtag[drag.strip][k] != 0 && app.motionOpen)
                app.motionOpen (drag.strip, motionui::mixDest (k));          // tap the strip's M (no drag) = MOTION there
        }
        drag.end();
    }
    int downY = 0;
    bool shiftTap = false;
    static bool motionTap (AppContext& app, int t, int k)
    {
        const int d = motionui::mixDest (k);
        if (app.seq == nullptr || app.seq->motionState (t, d) == 0 || ! app.motionClear) return false;
        app.motionClear (t, d);
        return true;
    }

    bool wantsPads() const override { return true; }
    void pad (int i, float v) override { app.engine.triggerPad (i, v); select (i); }   // UNVERIFIED: stock pad selects here

    void tick() override
    {
        if (app.project != nullptr && app.project->scene != seenScene)       // [bugfix] a scene change while on MIXER: the
        {                                                                    // strips held the old scene's values (a knob
            pop.pop_open = 0; popLevel = 0; drag.end();                      // edit wrote old + d into the new scene)
            enter();
            repaintAll();
            return;
        }
        if (const int st = lockStep(); st != lastHeld) { lastHeld = st; updateDock(); repaint ({ 0, 391, SCREEN_W, 89 }); }   // [touch2]
        if (const int sh = app.held ("shift") ? 1 : 0; sh != mm.shift_send) { mm.shift_send = sh; updateDock(); repaint ({ 0, 391, SCREEN_W, 89 }); }   // [mixout]
        if (sp16_offscreen) { if (md.update (app)) { updateDock(); repaint ({ 0, 391, SCREEN_W, 89 }); } return; }   // [pushpage] no meters
        midiMeters();                                                                         // [midimixer]
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - lastMeter < tracks::kMeterMs) return;                   // [optui] 30 a second, as HOME (was 50)
        if (const uint32_t ch = strips.poll (app, mm, 3))                     // [mixermotion] only the strips that changed
            for (int t = 0; t < 16; ++t) if (ch >> t & 1u) repaint ({ MIX_STRIP_X0 + t * MIX_STRIP_W, MIX_STRIP_Y, MIX_STRIP_W, MIX_STRIP_H });
        if (md.update (app)) { updateDock(); repaint ({ 0, 391, SCREEN_W, 89 }); }
        const float dt = (float) juce::jmin (0.1, (now - lastMeter) / 1000.0);
        bool moved = false;
        if (const auto mr = tracks::stepMasterMeter (app, lastMeter); ! mr.isEmpty()) repaint (mr);
        {   // [mixout] SEND bus meter (the send return after the SEND knob)
            float sp[2];
            app.engine.bus().takeSendPeaks (sp[0], sp[1]);
            tracks::MeterRows rows;
            for (int c = 0; c < 2; ++c)
            {
                const float b0 = mm.send_meter[c], p0 = mm.send_peak[c];
                const float px = sp[c] > 1.0e-6f ? meter_px (2000.0f * std::log10 (sp[c]) * 10.0f) : 0.0f;
                meter_step (&mm.send_meter[c], &mm.send_peak[c], px, dt);
                rows.add (b0, p0, mm.send_meter[c], mm.send_peak[c], 238);
            }
            if (const auto sr = rows.rect (701, 15, 378); ! sr.isEmpty()) repaint (sr);     // the SEND bars (src/mixer.c)
        }
        for (int t = 0; t < 16; ++t)
        {
            float pk[2];
            app.engine.takeTrackPeaks (t, pk[0], pk[1]);
            if (mm.midi[t]) continue;                                    // [midimixer] midiMeters()
            for (int c = 0; c < 2; ++c)
            {
                meter_step (&mm.meter[t][c], &mm.peak[t][c], mixer_meter_px (pk[c]), dt);
                moved = true;
            }
        }
        if (moved)
        {   // [opt A5] was: all 16 bands; now only the bands whose bars / peaks would draw differently from what they
            // show (the others would repaint identical pixels)
            int keys[16];
            mixer_strip_keys (&mm, keys);
            for (int t = 0; t < 16; ++t) if (keys[t] != shown[t]) { repaint (band (t)); bandPixels += MIX_STRIP_W * MIX_BAND_H; }
        }
    }

private:
    mixer_model_t mm {};
    // [mixout] ANALOG FILTER SETTING. Stock (emulator, private/ref/stock_pages/mixout/u_filter.png): a popup with two
    // rows, Insert Track (Master / Track 1..16) and Insert Order (Pre FX / Post FX, greyed with Master), values in a
    // second column. Ours: the same frame as a list; picking a row opens its values as a list. Stock edits in place
    // (emulator 2026-11-28, scratchpad ui/cap/st_afs*): press = the value column takes the cursor, turn = Master ..
    // Track 16 (clamped, not wrapping, nothing written yet), press = set (header box follows), BACK = cancel the edit
    // (popup stays). The in-place form is commit 6367b5b (on hold: user's choice). [ui] the value list opens with the
    // current value in view and its window follows the big knob both ways (listwin.h); before, it opened at
    // cursor - 13 and never scrolled, so with Track 14..16 set, Master sat above the window and could not be reached.
    // Writes daveSmithRouteMode / daveSmithSendTrack / daveSmithSendMode (RoutingData + ProjectData).
    fxpage_model_t pop {};
    int popLevel = 0;                                    // 0 = the two rows, 1 = Insert Track values, 2 = Insert Order values
    juce::String popRows[2];
    void openFilterPopup()
    {
        const bool track = mixtree::dsfProp (app, "daveSmithRouteMode", "DaveSmithRouteMode_Master").toString() == "DaveSmithRouteMode_Track";
        const int t = (int) mixtree::dsfProp (app, "daveSmithSendTrack", 0);
        const bool post = mixtree::dsfProp (app, "daveSmithSendMode", "DaveSmithSendMode_PreFx").toString() == "DaveSmithSendMode_PostFx";
        popRows[0] = "Insert Track          " + (track ? "Track " + juce::String (t + 1) : juce::String ("Master"));
        popRows[1] = "Insert Order          " + juce::String (post ? "Post FX" : "Pre FX");
        pop.pop_title = "ANALOG FILTER SETTING";
        pop.pop_items[0] = popRows[0].toRawUTF8(); pop.pop_items[1] = popRows[1].toRawUTF8();
        pop.pop_n = 2; pop.pop_value = -1; pop.pop_cursor = 0; pop.pop_top = 0; pop.pop_open = 1; popLevel = 0;
        repaintAll();
    }
    void popCommit()
    {
        static const char* kTr[17] = { "Master", "Track 1", "Track 2", "Track 3", "Track 4", "Track 5", "Track 6", "Track 7", "Track 8",
                                       "Track 9", "Track 10", "Track 11", "Track 12", "Track 13", "Track 14", "Track 15", "Track 16" };
        static const char* kOrd[2] = { "Pre FX", "Post FX" };
        const bool track = mixtree::dsfProp (app, "daveSmithRouteMode", "DaveSmithRouteMode_Master").toString() == "DaveSmithRouteMode_Track";
        if (popLevel == 0)
        {
            if (pop.pop_cursor == 1 && ! track) return;                       // greyed with Master
            popLevel = pop.pop_cursor + 1;
            pop.pop_title = popLevel == 1 ? "INSERT TRACK" : "INSERT ORDER";
            pop.pop_n = popLevel == 1 ? 17 : 2;
            for (int i = 0; i < pop.pop_n; ++i) pop.pop_items[i] = popLevel == 1 ? kTr[i] : kOrd[i];
            pop.pop_value = popLevel == 1 ? (track ? 1 + (int) mixtree::dsfProp (app, "daveSmithSendTrack", 0) : 0)
                                          : (mixtree::dsfProp (app, "daveSmithSendMode", "").toString() == "DaveSmithSendMode_PostFx" ? 1 : 0);
            pop.pop_cursor = pop.pop_value; pop.pop_top = listwin_open (pop.pop_cursor, pop.pop_n, 14);   // [ui] value in view
            repaintAll();
            return;
        }
        if (popLevel == 1)
        {
            mixtree::setDsfProp (app, "daveSmithRouteMode", pop.pop_cursor == 0 ? "DaveSmithRouteMode_Master" : "DaveSmithRouteMode_Track");
            if (pop.pop_cursor > 0) mixtree::setDsfProp (app, "daveSmithSendTrack", pop.pop_cursor - 1);
            mm.filter = pop.pop_cursor - 1;
        }
        else mixtree::setDsfProp (app, "daveSmithSendMode", pop.pop_cursor == 1 ? "DaveSmithSendMode_PostFx" : "DaveSmithSendMode_PreFx");
        mixtree::pushDsf (app);
        logLine ("MIXER: ANALOG FILTER SETTING " + juce::String (popLevel == 1 ? "Insert Track " : "Insert Order ") + pop.pop_items[pop.pop_cursor]);
        openFilterPopup();                                                    // back to the two rows (stock keeps it open)
    }
    double lastMeter = 0.0;
    double lastMidi = 0.0;                               // [midimixer] MIDI strip frames (20 fps cap)
    juce::String midiLabel[3];                           // [midimixer] guide / "CC n" labels of knobs 1-3 (MIDI strip)
    // [midimixer] MIDI strips' meters (mix/MixMeter.h) under the FX animation rules
    void midiMeters()
    {
        uint32_t any = 0;
        for (int t = 0; t < 16; ++t) any |= (uint32_t) mm.midi[t] << t;
        if (any == 0) return;
        const double now = app.nowSec();
        if (now - lastMidi < 1.0 / fxanim::driver().hz) return;
        lastMidi = now;
        if (fxanim::driver().lastLoad >= fxanim::driver().loadFreeze) return;          // frozen: the last frame stays
        auto* ml = app.engine.midiLinkNow();
        int keys[16];
        mixer_strip_keys (&mm, keys);
        for (int t = 0; t < 16; ++t)
        {
            if (! mm.midi[t]) continue;
            auto& mt = midimix::meters()[t];
            if (app.settings.animFxIcons) mt.step (ml == nullptr ? 0u : ml->tracks[t].routed() ? app.engine.partMeterWord (t) : ml->out.meterWord (t), now, app.engine.isPlaying());   // [multitrack]
            else mt.clear();
            mm.mvel[t] = mt.level; mm.mheld[t] = mt.held; mm.mstuck[t] = mt.stuck ? 1 : 0;
        }
        int nk[16];
        mixer_strip_keys (&mm, nk);
        for (int t = 0; t < 16; ++t) if (mm.midi[t] && nk[t] != shown[t]) { repaint (band (t)); bandPixels += MIX_STRIP_W * MIX_BAND_H; }
        (void) keys;
    }
    int shown[16] {};                                    // [opt A5] meter band keys on screen
    static juce::Rectangle<int> band (int t) { return { MIX_STRIP_X0 + t * MIX_STRIP_W, MIX_BAND_Y, MIX_STRIP_W, MIX_BAND_H }; }
public:
    long bandPixels = 0;                                 // [opt A5] strip band pixels requested (measurement)
private:

    // [touch2] stock (emulator): with a step held, knobs 1-3 show / write that step's VOLUME / PAN / SEND AMOUNT locks
    // the same values). Plain ints, played by Voice.h applyStepLocks ([fxstock2], stock audio). Strip drags stay track
    // edits (ours). [mixtile] reads / writes via mix/TrackMix.h (shared with the TRACK MENU MIXER tile's dock).
    bool framed[3] {};
    int lastHeld = -1;
    int lockStep() const { return trackmix::lockStep (app); }                    // [mixtile]
    // [mixermotion] the dock's marks + lane values (knobs 1-3 of the selected track), after every dock refresh
    motionui::Strips strips;
    motionui::Dock md;
    bool motionCell (int cell, int& t, int& d) const override { t = md.t; d = cell >= 0 && cell < 6 ? md.dest[cell] : 0; return d != 0; }
    void updateDock() { updateDockBase(); motionApply(); }
    void motionApply()
    {
        const int t = app.model.selected & 15;
        md.t = t; md.clear();
        for (int k = 0; k < 3; ++k) md.dest[k] = motionui::mixDest (k);
        md.update (app);
        for (int k = 0; k < 3; ++k)
        {
            mm.knob[k].vcolor = 0;
            if (framed[k] || (mm.shift_send && (mm.midi[t] || k == 2))) continue;   // a held step's lock / the SHIFT layer
            motionui::dockFollow (md, mm.knob[k], k, mm.midi[t] != 0);
        }
    }
    void updateDockBase()
    {
        mixer_update_dock (&mm);
        for (auto& l : midiLabel) l = {};
        if (const int ts = app.model.selected & 15; mm.midi[ts] && app.project != nullptr)   // [midimixer] the MIDI MIXER
        {
            const auto td = tracks::track (app, ts);
            for (int k = 0; k < 3; ++k)
            {
                if (mm.shift_send) midimix::ccText (td, k, mm.knob[k].value, (int) sizeof mm.knob[k].value);
                else midimix::valueText (td, k, mm.knob[k].value, (int) sizeof mm.knob[k].value);
                mm.knob[k].pos = midimix::gaugePos (td, k);
                mm.knob[k].dim = midimix::cc (td, k) < 0 ? 1 : 0;
                midiLabel[k] = midimix::label (td, k);
                if (midiLabel[k].isNotEmpty()) mm.knob[k].label = nullptr;
            }
        }
        for (auto& f : framed) f = false;
        if (const int st = lockStep(), ts = app.model.selected & 15; st >= 0 && mm.midi[ts] && ! mm.shift_send)   // [midimixer]
        {
            for (int k = 0; k < 3; ++k)
                if (const int v = trackmix::midiLock (app, ts, st, k); v != INT_MIN)
                {
                    framed[k] = true;
                    if (k == 1 && v == 0) std::snprintf (mm.knob[1].value, sizeof mm.knob[1].value, "C");
                    else if (k == 1) std::snprintf (mm.knob[1].value, sizeof mm.knob[1].value, "%c%d", v < 0 ? 'L' : 'R', std::abs (v));
                    else std::snprintf (mm.knob[k].value, sizeof mm.knob[k].value, "%d", v);
                    mm.knob[k].pos = k == 1 ? 0.5f + v / 128.0f : v / 127.0f;
                }
            return;
        }
        const int st = lockStep(), t = app.model.selected;
        if (st < 0) return;
        for (int k = 0; k < 3; ++k)
            if (const int32_t l = trackmix::lock (app, t, st, k); l != seq::kNoLock)   // [mixtile]
            {
                framed[k] = true;
                const int v = k == 1 ? juce::jlimit (-64, 64, (int) l) : juce::jlimit (0, 127, (int) l);
                if (k == 1 && v == 0) std::snprintf (mm.knob[1].value, sizeof mm.knob[1].value, "C");
                else if (k == 1) std::snprintf (mm.knob[1].value, sizeof mm.knob[1].value, "%c%d", v < 0 ? 'L' : 'R', std::abs (v));
                else std::snprintf (mm.knob[k].value, sizeof mm.knob[k].value, "%d", v);
                mm.knob[k].pos = k == 1 ? 0.5f + v / 128.0f : v / 127.0f;
            }
    }
    void writeLock (int k, int trackValue, int d)
    {
        (void) trackValue;                                                   // [mixtile] = trackmix::value
        trackmix::writeLock (app, app.model.selected, lockStep(), k, d, "MIXER");
        updateDock();
        repaint ({ 0, 391, SCREEN_W, 89 });
    }
public:
    stripdrag::Drag drag;                                  // [touch2] [uitweaks] the strip drag (tests read it)
    int stripValue (int k, int t) const { return k == 0 ? mm.vol[t] : k == 1 ? mm.pan[t] : mm.send[t]; }
    const char* dockText (int k) const { return mm.knob[k].value; }
private:

    // knobs 1-3 and the strip drags: VOLUME / PAN / SEND AMOUNT of track t into the project (tree + TrackInfo)
    void setStrip (int k, int t, int v)
    {
        if (! trackmix::set (app, t, k, v)) return;                          // [mixtile] tree + snapshot + engine (shared)
        (k == 0 ? mm.vol : k == 1 ? mm.pan : mm.send)[t] = trackmix::value (app, t, k);
        changed (true);
    }

    void select (int s)
    {
        if (s == app.model.selected) return;
        app.model.selected = s;
        updateDock();
        repaintAll();
        logLine ("track " + juce::String (s + 1) + " selected");
    }

    void changed (bool strip)
    {
        updateDock();
        repaint ({ 0, 391, SCREEN_W, 89 });
        if (strip) repaint ({ MIX_STRIP_X0, MIX_STRIP_Y, 16 * MIX_STRIP_W, MIX_STRIP_H });
        else repaint ({ 695, 136, 90, 248 });
    }
};
