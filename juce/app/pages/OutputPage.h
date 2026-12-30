// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixout] MIXER > OUTPUT SETTING (PageId::OutputSetting). Stock 1.60 (emulator, private/ref/stock_pages/mixout/
// u_output.png, o_assign.png, o_cue.png, o_a7.png): LS_L_264 = 16 strips with the OUT ASSIGN on top ("--" = the master),
// P dial, fader, meter; ASSIGN MODE box (list M+6ch / 8ch) and HP CUE box (list Master 3-4 5-6 7-8 3 4 5 6 7 8 in
// M+6ch); HEADPHONES and MASTER meters; dock VOLUME PAN OUT ASSIGN | HEADPHONES (empty) MASTER. OUT ASSIGN steps
// (M+6ch, one per detent): -- 3-4 5-6 7-8 3 4 5 6 7 8.
// Stored: [testerfix] RoutingData assignMode ("Master" = M+6ch, "4Assign" = 8ch), headphoneOutCh (CueMaster, Cue12,
// Cue34, Cue3 .. stock strings), RoutingData > TrackRoutingDataN assignableOutCh (AssignToNull .. AssignTo8): see
// mix/TrackMix.h (was SendData sendChannel: stock projects' assignments never loaded - tester report 2026-11-30).
// Engine: [testerfix] OUT 3..8 + HP CUE are routed (Engine::setOutRoute / setCue, audio.c slots 0..11; jack order on a
// unit UNVERIFIED, docs/MIXOUT.md). M+6ch: an assigned track stays on the master too (stock); 8ch: only 1-2 reach MAIN.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../mix/MixTree.h"
#include "../mix/TrackMix.h"                       // [mixtile] OUT ASSIGN shared with the TRACK MENU MIXER tile
#include "../mix/StripDrag.h"                      // [uitweaks] strip drags (as MIXER)
#include "TrackShared.h"
#include "../motion/MotionStrips.h"                // [mixermotion] strip + dock marks, values follow the lanes
extern "C" {
#include "../../../src/mixer.h"
#include "../../../src/fxpage.h"
}

class OutputPage final : public Page
{
public:
    bool popupOpen() const override { return pop.pop_open != 0; }  // [uitweaks] a popup: no header BPM box (Shell)
    using Page::Page;
    const char* title() const override { return "OUTPUT SETTING"; }

    void treeEdited() override { if (pop.pop_open == 0) { const bool v = volEdit; enter(); volEdit = v; } repaintAll(); }   // [pushpage]
    void enter() override
    {
        mixer_model_default (&mm, &app.model);
        pop.pop_open = 0;
        if (auto* p = app.project)
            for (int t = 0; t < 16; ++t)
            {
                mm.vol[t] = trackmix::volume (app, t); mm.pan[t] = trackmix::pan (app, t);   // [midimixer] MIDI: its CC values
                mm.assign[t] = trackmix::isMidi (app, t) ? 13 : pic (stored (t));                // [midimixer] MIDI: no OUT ASSIGN ("--")
                mm.midi[t] = trackmix::isMidi (app, t) ? 1 : 0;                                  // [mixermotion] lane PAN = wire
            }
        mm.headphones = (int) mixtree::root (app).getProperty ("headphoneVolume", 127);
        mm.master = tracks::masterVolume (app); mm.master_max = tracks::masterVolumeMax (app);   // [masterpage] in effect
        mm.assign_8ch = eight() ? 1 : 0;
        cueText = cueName (tracks::routing (app).getProperty ("headphoneOutCh", "CueMaster").toString());
        mm.hp_cue = cueText.toRawUTF8();
        strips.reset(); strips.poll (app, mm, 2);                        // [mixermotion]
        updateDock();
        lastMeter = 0.0;
        volEdit = false;                                                 // [bigknob]
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        const uint32_t mu = app.engine.muteBits();
        for (int t = 0; t < 16; ++t) mm.mute[t] = (int) (mu >> t & 1u);
        r.run (g, [this] (emit_fn e, void* c) { mixer_out_walk (&mm, e, c); md.walk (e, c); if (pop.pop_open) fxpage_pop_walk (&pop, e, c); });   // [mixermotion] md
        if (volEdit && ! pop.pop_open)                                   // [bigknob] stock: the edited strip greyed
            r.fill (g, juce::Rectangle<int> (MIX_STRIP_X0 + MIX_STRIP_W * (app.model.selected & 15), MIX_STRIP_Y, MIX_STRIP_W, MIX_STRIP_H),
                    juce::Colours::white.withAlpha (0.3f));
    }

    // the selector selects the strips 1 -> 16 -> 1 (wraps; SHIFT too); push toggles an edit mode where the selector steps
    // the selected track's VOLUME (1 per detent, as knob 1; emulator 106 -> 107) and the strip is greyed (alpha UNVERIFIED)
    bool focusList (focus::List& l) override
    {
        if (pop.pop_open || volEdit) return false;
        l.pageDraws = true; l.wrap = true; l.shiftWalks = true;
        l.cur = app.model.selected;
        for (int i = 0; i < 16; ++i) l.add (0, 0, 0, 0, i);
        return true;
    }
    void focusMoved (int id) override { app.model.selected = id; updateDock(); repaintAll(); }
    bool focusPush (int) override { volEdit = true; logLine ("OUTPUT SETTING: selector edits VOLUME"); repaintAll(); return true; }
    bool volEdit = false;

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (pop.pop_open)
        {
            if (! std::strcmp (n, "home")) { pop.pop_open = 0; return false; }   // [tidy4] stock: HOME leaves the popup too
            if (! std::strcmp (n, "back")) { pop.pop_open = 0; repaintAll(); }
            else if (! std::strcmp (n, "selector")) commit();
            return true;
        }
        if (volEdit && ! std::strcmp (n, "selector")) { volEdit = false; repaintAll(); return true; }   // [bigknob] push again: track walk
        if (! std::strcmp (n, "back")) { app.go (PageId::Mixer); return true; }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (pop.pop_open)
        {
            if (const int d = ps.enc_delta[6]) { pop.pop_cursor = listwin_step (pop.pop_cursor, d > 0 ? 1 : -1, &pop.pop_top, pop.pop_n, 14); repaintAll(); }   // [ui]
            return;
        }
        auto* p = app.project;
        if (p == nullptr) return;
        const int t = app.model.selected;
        bool ch = false;
        if (const int d = ps.enc_fast[0] + (volEdit ? ps.enc_delta[6] : 0))   // [bigknob] + the selector in edit mode
        {
            if (trackmix::set (app, t, 0, mm.vol[t] + d)) { mm.vol[t] = trackmix::volume (app, t); ch = true; }   // [mixtile]
        }
        if (const int d = ps.enc_fast[1])
        {
            if (trackmix::set (app, t, 1, mm.pan[t] + d)) { mm.pan[t] = trackmix::pan (app, t); ch = true; }      // [mixtile]
        }
        if (const int d = ps.enc_delta[2])                                  // OUT ASSIGN: one entry per detent (stock)
        {
            if (const int nv = trackmix::stepAssign (app, t, d); nv >= 0)     // [mixtile] shared
            {
                mm.assign[t] = pic (nv);
                logLine ("OUTPUT SETTING: track " + juce::String (t + 1) + " OUT ASSIGN " + juce::String (kNames[nv]));   // [testerfix]
                ch = true;
            }
        }
        if (const int d = ps.enc_fast[3]) { mm.headphones = juce::jlimit (0, 127, mm.headphones + d); mixtree::setHeadphones (app, mm.headphones); ch = true; }
        if (const int d = ps.enc_fast[5])
        {
            tracks::nudgeMasterVolume (app, d);                          // [masterpage] stops at 0 dB while MASTER is ON
            mm.master = tracks::masterVolume (app); mm.master_max = tracks::masterVolumeMax (app);
            ch = true;
        }
        if (ch) { updateDock(); repaintAll(); }
    }

    bool touch (int x, int y) override
    {
        if (pop.pop_open)
        {
            const int r = fxpage_pop_row_at (&pop, x, y);
            if (r == -2) { pop.pop_open = 0; repaintAll(); }
            else if (r >= 0) { if (r == pop.pop_cursor) commit(); else { pop.pop_cursor = r; repaintAll(); } }
            return true;
        }
        if (mixer_out_hit_mode (x, y)) { openList (0); return true; }
        if (mixer_out_hit_cue (x, y)) { openList (1); return true; }
        drag.end();
        if (const int s = stripdrag::stripAt (x, y); s >= 0)                 // ours (as MIXER); [uitweaks] + drags
        {
            app.model.selected = s; updateDock(); repaintAll();
            const int k = stripdrag::zoneAt (y, false);                      // OUT ASSIGN (select only), P = PAN, rest = VOLUME
            drag.begin (k, s, y, k == stripdrag::Pan ? mm.pan[s] : mm.vol[s], app.held ("shift"));
            shiftTap = app.held ("shift"); downY = y;                        // [mixermotion]
            return true;
        }
        return false;
    }
    // [uitweaks] the MIXER's strip drag here too (mix/StripDrag.h): VOLUME on the meter column, PAN on the P dial
    stripdrag::Drag drag;
    bool touchDrag (int, int y) override
    {
        if (! drag.active() || app.project == nullptr) return false;
        const int t = drag.strip, k = drag.k;
        int v;
        if (! drag.move (y, app.held ("shift"), k == stripdrag::Pan ? mm.pan[t] : mm.vol[t], v)) return true;
        if (! trackmix::set (app, t, k, v)) return true;
        (k == stripdrag::Pan ? mm.pan : mm.vol)[t] = trackmix::value (app, t, k);
        updateDock();
        repaint ({ 0, 391, SCREEN_W, 89 }); repaint ({ 136, 105, 528, 283 });   // the dock + the strips
        return true;
    }
    // [mixermotion] SHIFT + tap (no drag) on a strip's P dial / fader column = CLEAR MOTION of that lane (as MIXER)
    void touchUp() override
    {
        if (drag.active() && shiftTap && ! drag.moved && app.seq != nullptr && app.motionClear)
        {
            if (const int d = motionui::mixDest (drag.k); app.seq->motionState (drag.strip, d) != 0) app.motionClear (drag.strip, d);
        }
        else if (drag.active() && ! drag.moved && app.motionOpen)              // tap the strip's M = MOTION there
            if (const int k = motionui::stripMarkAt (downY, 2); k >= 0 && mm.mtag[drag.strip][k] != 0) app.motionOpen (drag.strip, motionui::mixDest (k));
        drag.end();
    }
    int downY = 0;
    bool shiftTap = false;
    TouchTarget touchTarget (int x, int y) override
    {
        if (pop.pop_open) return fxpage_pop_row_at (&pop, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};
        if (mixer_out_hit_mode (x, y) || mixer_out_hit_cue (x, y)) return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        return {};
    }

    bool wantsPads() const override { return true; }
    void pad (int i, float v) override { app.engine.triggerPad (i, v); }

    void tick() override
    {
        if (sp16_offscreen) { if (md.update (app)) { updateDock(); repaint ({ 0, 391, SCREEN_W, 89 }); } return; }   // [pushpage]
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - lastMeter < tracks::kMeterMs) return;                   // [optui] 30 a second, as HOME (was 50)
        if (const uint32_t ch = strips.poll (app, mm, 2))                     // [mixermotion] only the strips that changed
            for (int t = 0; t < 16; ++t) if (ch >> t & 1u) repaint ({ MIX_STRIP_X0 + t * MIX_STRIP_W, MIX_STRIP_Y, MIX_STRIP_W, MIX_STRIP_H });
        if (md.update (app)) { updateDock(); repaint ({ 0, 391, SCREEN_W, 89 }); }
        const float dt = (float) juce::jmin (0.1, (now - lastMeter) / 1000.0);
        // [optui] each meter repaints the rows that changed (it was: all of 136,105 650x285 when anything moved half a pixel)
        if (const auto mr = tracks::stepMasterMeter (app, lastMeter); ! mr.isEmpty()) repaint (mr);
        tracks::MeterRows hr;
        float hp[2];
        app.engine.bus().takePhonesPeaks (hp[0], hp[1]);
        for (int c = 0; c < 2; ++c)
        {
            const float b0 = mm.hp_meter[c], p0 = mm.hp_peak[c];
            meter_step (&mm.hp_meter[c], &mm.hp_peak[c], hp[c] > 1.0e-6f ? meter_px (20000.0f * std::log10 (hp[c])) : 0.0f, dt);
            hr.add (b0, p0, mm.hp_meter[c], mm.hp_peak[c], 238);
        }
        if (const auto r = hr.rect (701, 15, 378); ! r.isEmpty()) repaint (r);
        for (int t = 0; t < 16; ++t)
        {
            float pk[2];
            app.engine.takeTrackPeaks (t, pk[0], pk[1]);
            tracks::MeterRows rows;
            for (int c = 0; c < 2; ++c)
            {
                const float b0 = mm.meter[t][c], p0 = mm.peak[t][c];
                meter_step (&mm.meter[t][c], &mm.peak[t][c], mixer_meter_px (pk[c]), dt);
                rows.add (b0, p0, mm.meter[t][c], mm.peak[t][c], MIX_METER_H);
            }
            if (const auto r = rows.rect (MIX_STRIP_X0 + t * MIX_STRIP_W + 10, 13, MIX_STRIP_Y + 250); ! r.isEmpty()) repaint (r);
        }
    }

private:
    mixer_model_t mm {};
    // [mixermotion] marks + lane values: strips (VOLUME / PAN) and the dock's knobs 1-2 (OUT ASSIGN has none)
    motionui::Strips strips;
    motionui::Dock md;
    void updateDock()
    {
        mixer_out_update_dock (&mm);
        const int t = app.model.selected & 15;
        md.t = t; md.clear(); md.dest[0] = mod::Volume; md.dest[1] = mod::Pan;
        md.update (app);
        for (int k = 0; k < 2; ++k) { mm.knob[k].vcolor = 0; motionui::dockFollow (md, mm.knob[k], k, mm.midi[t] != 0); }
    }
public:
    bool motionCell (int cell, int& t, int& d) const override { t = md.t; d = cell >= 0 && cell < 6 ? md.dest[cell] : 0; return d != 0; }
private:
    fxpage_model_t pop {};
    int popKind = 0;
    double lastMeter = 0.0;
    juce::String cueText;
    static constexpr const char* kNames[13] = { "--", "1-2", "3-4", "5-6", "7-8", "1", "2", "3", "4", "5", "6", "7", "8" };
    bool eight() { return trackmix::eightCh (app); }                        // [mixtile]
    int stored (int t) { return trackmix::assign (app, t); }
    static int pic (int e) { static const int m[13] = { 13, 3, 6, 9, 12, 1, 2, 4, 5, 7, 8, 10, 11 }; return m[juce::jlimit (0, 12, e)]; }
    const std::vector<int>& list()
    {
        static const std::vector<int> m6 { 0, 2, 3, 4, 7, 8, 9, 10, 11, 12 }, c8 { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
        return eight() ? c8 : m6;
    }
    static juce::String cueName (const juce::String& s)
    {
        if (s == "CueMaster" || s.isEmpty()) return "MASTER";
        auto d = s.fromFirstOccurrenceOf ("Cue", false, false);
        return d.length() == 2 ? d.substring (0, 1) + "-" + d.substring (1) : d;
    }
    void openList (int kind)
    {
        static const char* modes[2] = { "M+6ch", "8ch" };
        static const char* m6[10] = { "Master", "3-4", "5-6", "7-8", "3", "4", "5", "6", "7", "8" };
        static const char* c8[12] = { "1-2", "3-4", "5-6", "7-8", "1", "2", "3", "4", "5", "6", "7", "8" };   // UNVERIFIED (8ch)
        popKind = kind;
        pop.pop_title = kind == 0 ? "ASSIGN MODE" : "HP CUE";
        if (kind == 0) { pop.pop_n = 2; for (int i = 0; i < 2; ++i) pop.pop_items[i] = modes[i]; pop.pop_value = eight() ? 1 : 0; }
        else
        {
            const bool e = eight();
            pop.pop_n = e ? 12 : 10;
            for (int i = 0; i < pop.pop_n; ++i) pop.pop_items[i] = e ? c8[i] : m6[i];
            pop.pop_value = 0;
            for (int i = 0; i < pop.pop_n; ++i) if (cueName (cueStr (i, e)) == cueText) pop.pop_value = i;
        }
        pop.pop_cursor = pop.pop_value; pop.pop_top = listwin_open (pop.pop_cursor, pop.pop_n, 14); pop.pop_open = 1;   // [ui]
        repaintAll();
    }
    static juce::String cueStr (int i, bool e)
    {
        static const char* m6[10] = { "CueMaster", "Cue34", "Cue56", "Cue78", "Cue3", "Cue4", "Cue5", "Cue6", "Cue7", "Cue8" };
        static const char* c8[12] = { "Cue12", "Cue34", "Cue56", "Cue78", "Cue1", "Cue2", "Cue3", "Cue4", "Cue5", "Cue6", "Cue7", "Cue8" };
        return e ? c8[i] : m6[i];
    }
    void commit()
    {
        auto rd = tracks::routing (app);
        if (popKind == 0)
        {
            trackmix::setEightCh (app, pop.pop_cursor == 1);                // [testerfix] "4Assign" + stock's conversions
            mm.assign_8ch = pop.pop_cursor;
            for (int t = 0; t < 16; ++t) mm.assign[t] = pic (stored (t));
            cueText = cueName (rd.getProperty ("headphoneOutCh", "CueMaster").toString()); mm.hp_cue = cueText.toRawUTF8();
            logLine (juce::String ("OUTPUT SETTING: ASSIGN MODE ") + pop.pop_items[pop.pop_cursor]);
        }
        else
        {
            const auto v = cueStr (pop.pop_cursor, eight());
            rd.setProperty ("headphoneOutCh", v, nullptr);
            trackmix::pushOutputs (app);                                     // [testerfix]
            cueText = cueName (v); mm.hp_cue = cueText.toRawUTF8();
            logLine ("OUTPUT SETTING: HP CUE " + cueText);
        }
        pop.pop_open = 0;
        repaintAll();
    }
};
