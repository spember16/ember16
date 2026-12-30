// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [song] ARRANGER (header song icon, PageId::Arranger; stock ArrangerView / ArrangerViewController, LS_L_270_1,
// private/ref/stock_pages/icon_song.png). The list = the project's arrangement (SongPlayer / Arrangement.h).
//                      ModelInterface::insertSectionSequence(index, scene, pattern); refused while the arrangement plays)
//   knobs 1-4          SCENE / PATTERN / REPEAT / BPM of the cursor section (stock ParameterSceneOfSectionWidget,
//                      ParameterPatternOfSectionWidget, ParameteRepeatCountOfSectionWidget, ParameterBpmOfSectionWidget;
//                      BPM 60.0 .. 220.0, below 60 = "--" = no fixed BPM, stock setFixedBpmOfSection(0) clears it)
//   knobs 5-6          HEADPHONES / MASTER (ProjectData headphoneVolume / masterVolume, as the MIXER)
//   ARRANGEMENT        on / off (ProjectData bPlayArrangement; indicator); COPY / PASTE / DELETE the cursor section
//   BACK / HOME        HOME. The list itself is not touchable (stock: no handler, docs/TOUCH_AUDIT.md B12).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../SongPlayer.h"
#include "TrackShared.h"
extern "C" {
#include "../../../src/arranger.h"
}

class ArrangerPage final : public Page
{
public:
    ArrangerPage (AppContext& c, SongPlayer& s) : Page (c), song (s) {}

    const char* title() const override { return "ARRANGER"; }

    void enter() override
    {
        am.home = &app.model;
        am.cursor = juce::jlimit (0, song.arrangement.size(), song.uiCursor);   // [push2nav] the cursor Push moves too
        refresh();
        lastMeter = 0.0;
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c) { arranger_walk (&am, e, c); });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (! std::strcmp (n, "back")) { app.go (PageId::Home); return true; }
        if (! std::strcmp (n, "selector")) { insertHere(); return true; }    // the big encoder's press
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        auto& a = song.arrangement;
        if (const int d = ps.enc_delta[6])
        {
            const int c = juce::jlimit (0, a.size(), am.cursor + (d > 0 ? 1 : -1) * std::abs (d));
            if (c != am.cursor) { am.cursor = c; refresh(); repaintAll(); }
        }
        const int i = am.cursor;
        bool edited = false;
        const bool turned = ps.enc_delta[0] || ps.enc_delta[1] || ps.enc_delta[2] || ps.enc_delta[3];
        if (turned && i == a.size() && ! locked())
        {   // stock (emulator): a section knob turned on the END row appends a section with the current scene /
            // pattern (REPEAT 1, BPM --); that turn changes nothing else, the cursor stays on the new row
            insertHere();
            return;
        }
        if (a.valid (i) && ! locked())
        {
            const auto& s = a.s[(size_t) i];
            if (const int d = ps.enc_delta[0])
            {
                const int maxScene = app.project != nullptr ? juce::jmax (1, app.project->numScenes) - 1 : 15;
                a.setScene (i, juce::jlimit (0, maxScene, s.scene + sign (d))); edited = true;
            }
            if (const int d = ps.enc_delta[1]) { a.setPattern (i, juce::jlimit (0, 63, s.pattern + sign (d))); edited = true; }   // [songx] banks A-D: 1..64
            if (const int d = ps.enc_delta[2]) { a.setRepeat (i, s.repeat + tracks::accel (d)); edited = true; }
            if (const int d = ps.enc_delta[3])
            {   // stock (emulator): "--" + one detent = 60.0, 1.0 per detent, below 60 = "--", top 220.0. SHIFT = 0.1
                // steps is ours (UNVERIFIED whether stock has a fine step here)
                double b = s.bpm;
                const double stepv = app.held ("shift") ? 0.1 : 1.0;
                if (b <= 0.0) b = d > 0 ? arr::kMinBpm : 0.0;
                else b = std::round ((b + tracks::accel (d) * stepv) * 10.0) / 10.0;
                if (b > 0.0 && b < arr::kMinBpm - 1e-6) b = 0.0;
                a.setBpm (i, (float) juce::jlimit (0.0, arr::kMaxBpm, b)); edited = true;
            }
        }
        if (app.project != nullptr)
        {
            auto root = app.project->tree;
            if (const int d = ps.enc_delta[4]) { root.setProperty ("headphoneVolume", juce::jlimit (0, 127, (int) root.getProperty ("headphoneVolume", 127) + tracks::accel (d)), nullptr); edited = true; }
            if (const int d = ps.enc_delta[5]) { tracks::nudgeMasterVolume (app, tracks::accel (d)); edited = true; }   // [masterpage] capped while MASTER is ON
        }
        if (edited) { refresh(); repaintAll(); }
    }

    TouchTarget touchTarget (int x, int y) override
    {
        return buttonIf ([&] (juce::Rectangle<int>& r, float&, juce::Rectangle<int>&)
        {
            if (arranger_button_at (x, y) == 0) return false;
            r = { sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] };
            return true;
        });
    }

    bool touch (int x, int y) override
    {
        auto& a = song.arrangement;
        switch (arranger_button_at (x, y))
        {
            case 1:
                // [check2] stock 1.60 (emulator): ARRANGEMENT does nothing while the arrangement is empty (three taps, then a
                if (a.size() == 0 && ! song.isOn()) { logLine ("song: ARRANGEMENT ignored (empty arrangement)"); break; }
                song.setOn (! song.isOn()); break;
            case 2: if (a.valid (am.cursor) && ! locked()) { clip = a.s[(size_t) am.cursor]; haveClip = true; logLine ("song: copy section " + juce::String (am.cursor + 1)); } break;
            case 3:
                if (haveClip && ! locked() && a.insertCopy (am.cursor, clip)) logLine ("song: paste at " + juce::String (am.cursor + 1));
                break;
            case 4:
                if (! locked() && a.remove (am.cursor)) logLine ("song: delete section " + juce::String (am.cursor + 1));
                break;
            default: return false;
        }
        refresh();
        repaintAll();
        return true;
    }

    void treeEdited() override { refresh(); repaintAll(); }                     // [pushpage]
    void tick() override
    {
        if (const auto mr = tracks::stepMasterMeter (app, lastMeter); ! mr.isEmpty()) repaint (mr);
        if ((app.engine.isPlaying() ? song.playingSection() : -1) != am.playing || (int) locked() != am.locked) { refresh(); repaintAll(); }
        if (song.uiCursor != am.cursor) { am.cursor = song.uiCursor; refresh(); repaintAll(); }   // [push2nav] Push moved it
    }

private:
    SongPlayer& song;
    arranger_model_t am {};
    arr::Section clip;
    bool haveClip = false;
    double lastMeter = 0.0;

    static int sign (int d) { return d > 0 ? 1 : -1; }
    bool locked() const { return song.isOn() && song.arrangement.size() > 0 && app.engine.isPlaying(); }   // [check2] empty: stock greys nothing

    void insertHere()
    {
        if (locked()) { logLine ("song: insert refused (arrangement playing)"); return; }
        const int sc = app.seq != nullptr ? app.seq->currentScene() : 0, pt = app.seq != nullptr ? app.seq->currentPattern() : 0;
        if (song.arrangement.insert (am.cursor, sc, pt))
        {
            logLine ("song: insert at " + juce::String (am.cursor + 1) + " scene " + juce::String (sc + 1) + " pattern " + juce::String (pt + 1));
            // stock (emulator): the cursor stays on that index = the new section
            refresh(); repaintAll();
        }
    }

    // the visible rows, the dock and the flags from the arrangement
    void refresh()
    {
        const auto& a = song.arrangement;
        am.n = a.size();
        am.cursor = juce::jlimit (0, am.n, am.cursor);
        song.uiCursor = am.cursor;                                       // [push2nav] shared with Push
        if (am.cursor < am.top) am.top = am.cursor;
        if (am.cursor >= am.top + ARR_ROWS) am.top = am.cursor - ARR_ROWS + 1;
        am.top = juce::jlimit (0, juce::jmax (0, am.n + 1 - ARR_ROWS), am.top);
        am.playing = app.engine.isPlaying() ? song.playingSection() : -1;   // (a stop from outside: no stale mark)
        am.arrangement_on = song.isOn();
        am.can_paste = haveClip;
        am.locked = locked();
        auto len = [this] (int s, int p) { return app.seq != nullptr ? app.seq->patternLengthOf (s, p) : 16; };
        int at = a.startStep (am.top, len);
        for (int r = 0; r < ARR_ROWS; ++r)
        {
            auto& row = am.row[r];
            row = {};
            const int i = am.top + r;
            if (i == am.n) { row.end = 1; continue; }
            if (i > am.n) continue;
            const auto& s = a.s[(size_t) i];
            const int ln = a.lengthSteps (i, len);
            row.used = 1;
            std::snprintf (row.no, sizeof row.no, "%d", i + 1);
            std::snprintf (row.pos, sizeof row.pos, "%s", arr::barStep (at, true).toRawUTF8());
            std::snprintf (row.len, sizeof row.len, "%s", arr::barStep (ln, false).toRawUTF8());
            std::snprintf (row.scene, sizeof row.scene, "%d", s.scene + 1);          // stock: "1", not "01"
            std::snprintf (row.pattern, sizeof row.pattern, "%d", s.pattern + 1);
            std::snprintf (row.repeat, sizeof row.repeat, "%d", s.repeat);
            if (s.bpm > 0.0f) std::snprintf (row.bpm, sizeof row.bpm, "%.1f", (double) s.bpm);
            else std::snprintf (row.bpm, sizeof row.bpm, "--");
            at += ln;
        }
        // dock: the cursor section's values (empty on the END row), HEADPHONES / MASTER
        static const char* lab[6] = { "p0734_parametername", "p0735_parametername", "p0736_parametername", "p0737_parametername",
                                      "p0665_parametername", "p0667_parametername" };
        for (int k = 0; k < 6; ++k) { am.knob[k] = {}; am.knob[k].label = lab[k]; }
        if (a.valid (am.cursor))
        {
            const auto& row = a.s[(size_t) am.cursor];
            std::snprintf (am.knob[0].value, sizeof am.knob[0].value, "%d", row.scene + 1);
            std::snprintf (am.knob[1].value, sizeof am.knob[1].value, "%d", row.pattern + 1);
            std::snprintf (am.knob[2].value, sizeof am.knob[2].value, "%d", row.repeat);
            if (row.bpm > 0.0f) std::snprintf (am.knob[3].value, sizeof am.knob[3].value, "%.1f", (double) row.bpm);
            else std::snprintf (am.knob[3].value, sizeof am.knob[3].value, "--");
        }
        for (int k = 0; k < 4; ++k) am.knob[k].dim = am.locked;        // stock: greyed while the arrangement plays
        if (app.project != nullptr)
        {
            const int hp = (int) app.project->tree.getProperty ("headphoneVolume", 127), mv = tracks::masterVolume (app), mx = tracks::masterVolumeMax (app);   // [masterpage]
            std::snprintf (am.knob[4].value, sizeof am.knob[4].value, "%d", hp);
            std::snprintf (am.knob[5].value, sizeof am.knob[5].value, mx < 127 && mv >= mx ? "%d MAX" : "%d", mv);
            am.knob[4].gauge = am.knob[5].gauge = 1;
            am.knob[4].pos = hp / 127.0f; am.knob[5].pos = mv / 127.0f;
        }
    }
};
