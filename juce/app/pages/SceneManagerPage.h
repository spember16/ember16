// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [scenes] SCENE MANAGER (HOME's SCENE / PATTERN box): PATTERN, SEQ. and TRACK views, COPY / PASTE / DELETE in each,
// Controller, SceneManagerTrackViewController; behaviour + data from the emulator (stock 1.60, 2026-11-26, captures
// private/ref/stock_pages/scenes_*.png, the saved .prj / .scn decoded: docs/TOUCH_AUDIT.md [scenes]).
//  PATTERN  scene tile = focus; pattern tile = focus + that pattern plays (also in an empty scene). COPY = the focused
//           scene / pattern (dotted cursor); PASTE onto the same kind, not onto itself: into a used scene / a
//           pattern with steps after WARNING "Overwrite?", else at once; DELETE after DELETE "Are you sure?".
//           FILE: not with a pattern focused, nor on the current scene while playing, nor while the arrangement plays
//  SEQ.     the current pattern's grid; frame = BAR LENGTH (1 Bar / 4 Bars) x TRACK (CURRENT: TRACK No. / ALL); the
//           selector moves it by bar (press: by track); knobs 1-2 switch the current scene / pattern. COPY = the
//           frame; PASTE (same TRACK kind and BAR LENGTH) and DELETE act at once, no popup.
//  TRACK    scene tile = focus + current scene; track tile = focus (TRACK CURRENT) or all 16 (ALL); COPY / PASTE
//           (no popup) / DELETE (WARNING "Are you sure?"); INCLUDE SEQUENCE (on) takes the track's steps along.
#pragma once
#include "../Page.h"
#include "../SceneOps.h"
#include "../Sequencer.h"
#include "../SongPlayer.h"
#include "SamplingPages.h"                  // smpui::NameKeys (name entry keys)
extern "C" {
#include "../../../src/songpages.h"
#include "../../../src/project.h"
}

class SceneManagerPage final : public Page
{
public:
    explicit SceneManagerPage (AppContext& c) : Page (c)
    {
        std::memset (&sm, 0, sizeof sm);
        sm.focus_pattern = sm.copy_scene = sm.copy_pattern = sm.trk_focus = sm.trk_copy = -1;
        sm.sel_bars = 1; sm.include_seq = 1;
    }
    const char* title() const override { return "SCENE MANAGER"; }
    void enter() override
    {
        sm.mode = 0;                                   // [tidy4] stock reopens on the PATTERN tab (tapcheck item 7)
        sm.focus_scene = app.seq != nullptr ? app.seq->currentScene() : 0; sm.focus_pattern = -1;
        sceneBank = sm.focus_scene / 16; patBank = app.seq != nullptr ? app.seq->currentPattern() / 16 : 0;   // [songx]
        sm.trk_focus = trkAll ? 16 : -1;
        pop = {}; pop.measure = &smpui::NameKeys::measure; list.open = false; bpmPop = false;   // [tidy2]
        refresh();
    }
    bool modal() const override { return pop.kind != POP_NONE || list.open || bpmPop; }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        refresh();
        r.run (g, [this] (emit_fn e, void* c)
        {
            scenemgr_walk (&sm, e, c);
            if (list.open) song_popup_walk (&list.pop, e, c);
            if (bpmPop) scenebpm_walk (bpm10, e, c);                     // [tidy2]
            popup_walk (&pop, e, c);     // [integrate] one-line confirm = stock's sized LS_L_152 (scenes_delpop.png)
        });
    }

    bool button (const char* n, bool down) override
    {
        if (kbd_shift (&pop, n, down)) repaint ({ 0, 312, SCREEN_W, 168 });   // [ui] stock: capitals while SHIFT is held
        const bool sel = ! std::strcmp (n, "selector"), back = ! std::strcmp (n, "back");
        if (! down) return sel || back;
        if (! sel && std::strcmp (n, "shift")) trackViewSnap();          // [bigknob] (SHIFT is a modifier of the walk)
        if (bpmPop) { if (back) { bpmPop = false; repaintAll(); } else if (sel) bpmButton (3); return sel || back; }   // [tidy2]
        if (pop.kind != POP_NONE)
        {
            if (back) closePop();
            else if (sel && pop.kind == POP_NAME && popup_button_enabled (&pop, 2)) popOk (1);   // [integrate] greyed while empty (scenes_export.png)
            else if (sel && pop.kind == POP_MESSAGE) closePop();
            return sel || back;
        }
        if (list.open)
        {
            if (back) { list.open = false; repaintAll(); }
            else if (sel) listChoose();
            return sel || back;
        }
        if (back) { app.go (PageId::Home); return true; }
        if (sel && sm.mode == 1 && ! selAll) { sm.sel_vertical = ! sm.sel_vertical; repaintAll(); return true; }
        return sel;
    }

    // sel_SCENE_MGR / sel_SCENE_TRACK): PATTERN + TRACK views - the selector moves the white focus frame over the SCENE
    // tiles of the shown bank, clamped at the ends, SHIFT too, the scene does not change. Push, PATTERN: the focus goes to
    // the PATTERN row (its first tile, nothing plays); the row walks then (nothing plays) and push there = that pattern
    // plays (as a tap; emulator shots_stock3: scene 2 pattern 3). Push, TRACK: switches to the focused scene (as a tap).
    // SEQ. keeps its own cursor (seqEncoders).
    bool focusList (focus::List& l) override
    {
        if (bpmPop || pop.kind != POP_NONE || list.open || sm.mode == 1) return false;
        l.pageDraws = true; l.wrap = false; l.shiftWalks = true;
        const bool pat = sm.mode == 0 && sm.focus_pattern >= 0;
        const int base = pat ? patBank * 16 : sceneBank * 16;
        l.cur = pat ? sm.focus_pattern : sm.focus_scene;
        for (int k = 0; k < 16; ++k) l.add (0, 0, 0, 0, base + k);
        return true;
    }
    void focusMoved (int id) override
    {
        if (sm.mode == 0 && sm.focus_pattern >= 0) sm.focus_pattern = id;
        else sm.focus_scene = id;
        repaintAll();
    }
    bool focusPush (int id) override
    {
        if (sm.mode == 2) { tapScene (id); return true; }
        if (sm.focus_pattern >= 0) { tapPattern (id); return true; }
        sm.focus_pattern = patBank * 16;
        repaintAll();
        return true;
    }

    void encoders (const panel_state_t& ps) override
    {
        for (int k = 0; k < 6; ++k) if (ps.enc_delta[k] != 0) { trackViewSnap(); break; }   // [bigknob]
        const int d = ps.enc_delta[6];
        if (pop.kind == POP_NAME && d != 0) { pop.caret = juce::jlimit (0, (int) std::strlen (pop.text), pop.caret + d); repaintAll(); return; }
        if (pop.kind != POP_NONE) return;
        if (bpmPop) { if (d != 0) bpmTurn (d); return; }        // [tidy2]
        if (list.open)
        {
            if (d != 0) { list.pop.cursor = juce::jlimit (0, juce::jmax (0, list.pop.n - 1), list.pop.cursor + d); scrollList(); repaintAll(); }
            return;
        }
        if (sm.mode == 1) seqEncoders (ps);
        else if (sm.mode == 2 && ps.enc_delta[0] != 0) setTrkAll (ps.enc_delta[0] > 0);
        if (sm.mode != 1) followEncoders (ps);                    // [songx] banks + follow actions
    }

    TouchTarget touchTarget (int x, int y) override
    {
        if (bpmPop) return scenebpm_hit (x, y) >= 0 ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
        if (pop.kind != POP_NONE)
        {
            char key[96];
            if (pop.kind == POP_PROGRESS || ! popup_hit (&pop, x, y, key, sizeof key)) return {};   // [integrate] sized / greyed
            return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        }
        if (list.open) return {};
        int i = 0;
        const int h = scenemgr_hit (&sm, x, y, &i);
        if (h == 0 || h == 2 || h == 3 || h == 9) return {};       // tiles act on the down
        return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
    }

    // [bigknob] TRACK view: the selector frame may stand on another scene than the current one (stock: push switches);
    // any other input first puts the frame back on the current scene, so COPY / PASTE / DELETE / the track tiles act on
    // the scene shown, as before the walk (what stock's buttons do with a moved frame is UNVERIFIED)
    void trackViewSnap()
    {
        if (sm.mode == 2 && app.seq != nullptr && sm.focus_scene != app.seq->currentScene()) { sm.focus_scene = app.seq->currentScene(); repaintAll(); }
    }

    bool touch (int x, int y) override
    {
        trackViewSnap();
        if (pop.kind != POP_NONE) { touchPopup (x, y); return true; }
        if (bpmPop) { if (const int b = scenebpm_hit (x, y); b >= 0) bpmButton (b); return true; }   // [tidy2]
        if (list.open) return true;                                // stock list popups: rows not touchable (BACK)
        int i = 0;
        switch (scenemgr_hit (&sm, x, y, &i))
        {
            case 1: setMode (i); return true;
            case 2: tapScene (sceneBank * 16 + i); return true;             // [songx] the shown bank
            case 3: tapPattern (patBank * 16 + i); return true;
            case 4: if (sm.en_copy) doCopy(); return true;
            case 5: if (sm.en_paste) doPaste(); return true;
            case 6: if (sm.en_delete) doDelete(); return true;
            case 7: openBpm(); return true;
            case 8: if (sm.en_file) openFileMenu(); return true;
            case 9: if (! trkAll) { sm.trk_focus = i; logLine ("SCENE MANAGER track " + juce::String (i + 1)); repaintAll(); } return true;
            case 10: sm.include_seq = ! sm.include_seq; logLine (juce::String ("SCENE MANAGER INCLUDE SEQUENCE ") + (sm.include_seq ? "on" : "off")); repaintAll(); return true;
            default: return false;
        }
    }

    void tick() override
    {
        if (app.seq == nullptr) return;
        const bool playing = app.engine.isPlaying();
        if (app.seq->currentScene() != sm.cur_scene || app.seq->currentPattern() != sm.cur_pattern || playing != wasPlaying)
        { wasPlaying = playing; repaintAll(); }
    }

private:
    scenemgr_model_t sm;
    // ---------------------------------------------------------------- [songx] banks + follow actions (dock)
    // PATTERN view dock (stock: empty): SCENE BANK, PATTERN BANK, then the focused scene's / pattern's FOLLOW, COUNT
    // (scenes: 1..64 PLAYS, then 1..64 BARS), CHANCE, GOTO. TRACK view: TRACK (stock), SCENE BANK, then the focused
    // track's follow action in the current pattern. FollowCore.h has the rules.
    int sceneBank = 0, patBank = 0;
    void makeScene (int s)
    {
        if (app.project != nullptr && app.seq != nullptr && s >= app.project->numScenes && app.seq->ensureScene) app.seq->ensureScene (s);
    }
    enum class FTarget { None, Scene, Pattern, Track };
    FTarget followTarget() const
    {
        if (sm.mode == 0) return sm.focus_pattern >= 0 ? FTarget::Pattern : FTarget::Scene;
        if (sm.mode == 2 && sm.trk_focus >= 0 && sm.trk_focus < 16) return FTarget::Track;
        return FTarget::None;
    }
    follow::Rule followRule() const
    {
        auto* q = app.seq;
        if (q == nullptr) return {};
        switch (followTarget())
        {
            case FTarget::Scene: return q->sceneRule (sm.focus_scene);
            case FTarget::Pattern: return q->patternRule (sm.focus_scene, sm.focus_pattern);
            case FTarget::Track: return q->trackRule (q->currentScene(), q->currentPattern(), sm.trk_focus);
            default: return {};
        }
    }
    void setFollowRule (const follow::Rule& r)
    {
        auto* q = app.seq;
        if (q == nullptr) return;
        switch (followTarget())
        {
            case FTarget::Scene: q->setSceneRule (sm.focus_scene, r); break;
            case FTarget::Pattern: q->setPatternRule (sm.focus_scene, sm.focus_pattern, r); break;
            case FTarget::Track: q->setTrackRule (q->currentScene(), q->currentPattern(), sm.trk_focus, r); break;
            default: break;
        }
    }
    void followDock()
    {
        for (auto& l : sm.dock_label) l = nullptr;
        for (auto& r : sm.dock_red) r = 0;
        sm.dock_on = sm.mode == 0;
        if (sm.mode == 1) return;
        const int k0 = sm.mode == 0 ? 0 : 1;                    // first knob of ours
        if (sm.mode == 0) for (auto& k : sm.knob) k = {};
        else for (int k = 1; k < 6; ++k) sm.knob[k] = {};
        sm.dock_label[k0] = "SCENE BANK";
        std::snprintf (sm.knob[k0].value, sizeof sm.knob[k0].value, "%c", 'A' + sceneBank);
        if (sm.mode == 0) { sm.dock_label[1] = "PATTERN BANK"; std::snprintf (sm.knob[1].value, sizeof sm.knob[1].value, "%c", 'A' + patBank); }
        if (! feat::on (feat::Follow)) return;                  // [package] follow actions hidden: banks only (rules saved still play)
        const auto tg = followTarget();
        const auto r = followRule();
        sm.dock_label[2] = tg == FTarget::Scene ? "SCENE FOLLOW" : tg == FTarget::Track ? "TRACK FOLLOW" : "FOLLOW";
        sm.dock_label[3] = tg == FTarget::Scene ? "AFTER" : "PLAYS";
        sm.dock_label[4] = "CHANCE";
        sm.dock_label[5] = "GOTO";
        if (tg == FTarget::None) { for (int k = 2; k < 6; ++k) { std::snprintf (sm.knob[k].value, sizeof sm.knob[k].value, "--"); sm.knob[k].dim = 1; } return; }
        std::snprintf (sm.knob[2].value, sizeof sm.knob[2].value, "%s", follow::actName (r.act));
        if (tg == FTarget::Scene) std::snprintf (sm.knob[3].value, sizeof sm.knob[3].value, "%d %s", r.count, r.bars ? (r.count == 1 ? "BAR" : "BARS") : (r.count == 1 ? "PLAY" : "PLAYS"));
        else std::snprintf (sm.knob[3].value, sizeof sm.knob[3].value, "x%d", r.count);
        std::snprintf (sm.knob[4].value, sizeof sm.knob[4].value, "%d%%", r.chance);
        std::snprintf (sm.knob[5].value, sizeof sm.knob[5].value, "%d", r.target + 1);
        sm.knob[4].gauge = 1; sm.knob[4].pos = r.chance / 100.0f;
        for (int k = 3; k < 6; ++k) sm.knob[k].dim = ! r.on() || (r.act == follow::Stop && k == 5);
        sm.knob[5].dim = r.act != follow::Goto;
    }
    void followEncoders (const panel_state_t& ps)
    {
        auto sgn = [] (int d) { return d > 0 ? 1 : d < 0 ? -1 : 0; };
        bool ch = false;
        const int k0 = sm.mode == 0 ? 0 : 1;
        if (const int d = ps.enc_delta[k0]; d != 0) { sceneBank = juce::jlimit (0, 3, sceneBank + sgn (d)); ch = true; logLine (juce::String ("SCENE MANAGER scene bank ") + (char) ('A' + sceneBank)); }
        if (sm.mode == 0) if (const int d = ps.enc_delta[1]; d != 0) { patBank = juce::jlimit (0, 3, patBank + sgn (d)); ch = true; logLine (juce::String ("SCENE MANAGER pattern bank ") + (char) ('A' + patBank)); }
        const auto tg = feat::on (feat::Follow) ? followTarget() : FTarget::None;   // [package]
        if (tg != FTarget::None)
        {
            auto r = followRule();
            const auto before = r;
            if (const int d = ps.enc_delta[2]; d != 0)
            {
                const int top = tg == FTarget::Track ? follow::Goto : follow::Stop;     // tracks: no STOP
                r.act = (uint8_t) juce::jlimit (0, top, (int) r.act + sgn (d));
            }
            if (r.on())
            {
                if (const int d = ps.enc_delta[3]; d != 0)
                {
                    if (tg == FTarget::Scene)
                    {   // one knob: 1..64 PLAYS, then 1..64 BARS
                        int v = (r.bars ? 64 : 0) + r.count - 1 + tracks::accel (d);
                        v = juce::jlimit (0, 127, v);
                        r.bars = v >= 64; r.count = (uint8_t) (v % 64 + 1);
                    }
                    else r.count = (uint8_t) juce::jlimit (1, follow::kMaxCount, (int) r.count + tracks::accel (d));
                }
                if (const int d = ps.enc_delta[4]; d != 0) r.chance = (uint8_t) juce::jlimit (1, 100, (int) r.chance + tracks::accel (d));
                if (const int d = ps.enc_delta[5]; d != 0 && r.act == follow::Goto)
                {
                    const int top = tg == FTarget::Scene ? 63 : 63;
                    r.target = (uint8_t) juce::jlimit (0, top, (int) r.target + sgn (d));
                }
            }
            if (! (r == before)) { setFollowRule (r); ch = true; }
        }
        if (ch) repaintAll();
    }
    // clipboards (stock: scene / pattern +0x1ba8 / +0x1bac, the SEQ. and TRACK ones apart)
    int clipScene = -1, clipPattern = -1;                       // pattern clip: clipPattern >= 0
    struct SeqClip { bool valid = false; int scene = 0, pattern = 0, track = 0, bar = 0, bars = 1; } seqClip;
    struct TrkClip { bool valid = false; int scene = 0, track = 0; } trkClip;   // track 16 = ALL
    bool selAll = false, trkAll = false, wasPlaying = false;
    // popups
    enum class Pend { None, ScenePaste, PatternPaste, SceneDelete, PatternDelete, TrackDelete, ExportName, ExportOverwrite, FileDelete };
    Pend pend = Pend::None;
    popup_t pop {};
    juce::String popTitle, popLines[2], exportName;
    bool exportUsb = false;
    juce::File fileTarget;
    struct { bool open = false; int kind = 0; song_popup_t pop {}; } list;    // kind 0 SCENE FILE, 1 IMPORT, 2 DELETE
    std::vector<sceneops::SceneFileEntry> files;
    std::vector<std::string> rowText;
    std::vector<const char*> rowPtr;
    int fileMenuCursor = 0;

    bool arrangementPlaying() const { return app.song != nullptr && app.song->isOn() && app.engine.isPlaying(); }
    mutable std::array<int8_t, 256> usedTracks {}; mutable uint32_t usedGen = 0;
    bool usedScene (int s) const
    {
        if (app.project == nullptr || app.seq == nullptr) return false;
        {   // [optui] asked for 16 scenes in every paint: the tree is looked through again only when it changed
            const auto g = app.treeGen();
            if (g == 0 || g != usedGen) { for (auto& v : usedTracks) v = -1; usedGen = g; }
            auto& v = usedTracks[(size_t) s % usedTracks.size()];
            if (v < 0 || g == 0) v = sceneops::tracksEmpty (app.project->tree, s) ? 0 : 1;
            if (v == 1) return true;
        }
        for (int k = 0; k < 64; ++k) if (! app.seq->patternEmpty (s, k)) return true;   // [songx] banks A-D
        return false;
    }

    void refresh()
    {
        sm.home = &app.model;
        auto* seq = app.seq;
        const int cs = seq != nullptr ? seq->currentScene() : 0, cp = seq != nullptr ? seq->currentPattern() : 0;
        sm.cur_scene = cs; sm.cur_pattern = cp;
        sm.scene_base = sceneBank * 16; sm.pattern_base = patBank * 16;     // [songx] the shown banks
        auto colourOf = [this] (int s)
        {
            int c = -1;
            if (app.project != nullptr) c = (int) sceneops::scene (app.project->tree, s).getProperty ("colourIndex", -1);
            return c >= 0 ? (c & 15) : (((12 - 4 * (s & 15)) % 16) + 16) % 16;
        };
        for (int i = 0; i < 16; ++i)
        {
            const int s = sm.scene_base + i;
            sm.used[i] = (app.project == nullptr || s < app.project->numScenes) && usedScene (s);
            sm.colour[i] = colourOf (s);
        }
        sm.focus_colour = colourOf (sm.focus_scene);
        for (int k = 0; k < 16; ++k) sm.pat_lit[k] = seq != nullptr && ! seq->patternEmpty (sm.focus_scene, sm.pattern_base + k);
        for (int k = 0; k < 16; ++k) sm.pat_bars[k] = seq != nullptr ? (seq->patternLengthOf (sm.focus_scene, sm.pattern_base + k) + 15) / 16 : 1;   // [polylong]
        {   // [polylong] the focused (else the current) pattern's length
            const int fp = sm.focus_pattern >= 0 ? sm.focus_pattern : (seq != nullptr && sm.focus_scene == seq->currentScene() ? seq->currentPattern() : -1);
            sm.pat_len[0] = 0;
            if (seq != nullptr && fp >= 0)
            {
                const int l = seq->patternLengthOf (sm.focus_scene, fp);
                if (l % 16 == 0) std::snprintf (sm.pat_len, sizeof sm.pat_len, "PATTERN %02d  %d BAR%s", fp + 1, l / 16, l == 16 ? "" : "S");
                else std::snprintf (sm.pat_len, sizeof sm.pat_len, "PATTERN %02d  %d STEPS", fp + 1, l);
            }
        }
        juce::String nm;
        if (app.project != nullptr) nm = sceneops::scene (app.project->tree, sm.focus_scene).getProperty ("name").toString();
        std::snprintf (sm.name, sizeof sm.name, "%s", nm.toUpperCase().toRawUTF8());
        double b = 0.0;
        if (app.project != nullptr) b = (double) sceneops::scene (app.project->tree, sm.focus_scene).getProperty ("bpm", 0.0);
        if (b > 0.0) std::snprintf (sm.bpm, sizeof sm.bpm, "%.1f", b); else std::snprintf (sm.bpm, sizeof sm.bpm, "- - -");
        const bool arr = arrangementPlaying(), playing = app.engine.isPlaying();
        sm.copy_scene = clipScene >= 0 && clipPattern < 0 ? clipScene : -1;
        sm.copy_pattern = clipPattern >= 0 && clipScene == sm.focus_scene ? clipPattern : -1;
        if (sm.mode == 0)
        {
            sm.en_copy = sm.en_delete = ! arr;
            const bool patFocus = sm.focus_pattern >= 0;
            sm.en_paste = ! arr && clipScene >= 0 && (patFocus ? clipPattern >= 0 && ! (clipScene == sm.focus_scene && clipPattern == sm.focus_pattern)
                                                              : clipPattern < 0 && clipScene != sm.focus_scene);
            sm.en_file = ! arr && ! patFocus && ! (sm.focus_scene == cs && playing);
        }
        else if (sm.mode == 1)
        {
            sm.seq_scene = cs; sm.seq_pattern = cp;
            sm.seq_len = seq != nullptr ? seq->patternLengthOf (cs, cp) : 16;
            for (int t = 0; t < 16; ++t)
            {
                sm.steps[t] = seq != nullptr ? seq->trackStepMask (cs, cp, t) : 0;
                sm.tcol[t] = app.model.track[t].color;
            }
            sm.sel_track = selAll ? -1 : sm.sel_track < 0 ? 0 : sm.sel_track;
            if (selAll) sm.sel_vertical = 0;
            sm.clip_shown = seqClip.valid && seqClip.scene == cs && seqClip.pattern == cp;
            sm.clip_bar = seqClip.bar; sm.clip_bars = seqClip.bars; sm.clip_track = seqClip.track;
            sm.en_copy = sm.en_delete = ! arr;
            sm.en_paste = ! arr && seqClip.valid && (seqClip.track < 0) == selAll && seqClip.bars == sm.sel_bars;
            static const char* lab[6] = { "p0836_parametername", "p0837_parametername", "p0839_parametername", "p0838_parametername",
                                          "p0840_parametername", nullptr };
            for (int k = 0; k < 6; ++k) { sm.knob[k] = {}; sm.knob[k].label = lab[k]; }
            std::snprintf (sm.knob[0].value, sizeof sm.knob[0].value, "%d", cs + 1);
            std::snprintf (sm.knob[1].value, sizeof sm.knob[1].value, "%d", cp + 1);
            std::snprintf (sm.knob[2].value, sizeof sm.knob[2].value, "%s", selAll ? "ALL" : "CURRENT");
            std::snprintf (sm.knob[3].value, sizeof sm.knob[3].value, "%d", (sm.sel_track < 0 ? 0 : sm.sel_track) + 1);
            sm.knob[3].dim = selAll;
            std::snprintf (sm.knob[4].value, sizeof sm.knob[4].value, "%s", sm.sel_bars > 1 ? "4 Bars" : "1 Bar");
        }
        else
        {
            sm.trk_copy = trkClip.valid && trkClip.scene == sm.focus_scene ? trkClip.track : -1;
            const bool focus = sm.trk_focus >= 0;
            sm.en_copy = sm.en_delete = ! arr && focus;
            sm.en_paste = ! arr && focus && trkClip.valid && (trkClip.track == 16) == (sm.trk_focus == 16)
                          && ! (trkClip.scene == sm.focus_scene && trkClip.track == sm.trk_focus);
            for (int k = 0; k < 6; ++k) sm.knob[k] = {};
            sm.knob[0].label = "p0839_parametername";
            std::snprintf (sm.knob[0].value, sizeof sm.knob[0].value, "%s", trkAll ? "ALL" : "CURRENT");
        }
        followDock();                                                         // [songx]
    }

    // ---------------------------------------------------------------- views
    void setMode (int m)
    {
        if (m == sm.mode) return;
        sm.mode = m;
        if (m == 2) { sm.focus_scene = app.seq != nullptr ? app.seq->currentScene() : 0; sm.trk_focus = trkAll ? 16 : -1; }
        logLine (juce::String ("SCENE MANAGER ") + (m == 0 ? "PATTERN" : m == 1 ? "SEQ." : "TRACK") + " view");
        repaintAll();
    }
    void tapScene (int i)
    {
        sm.focus_scene = i; sm.focus_pattern = -1;
        if (sm.mode == 2 && app.seq != nullptr && i != app.seq->currentScene())   // stock: TRACK view switches the scene
        {
            makeScene (i);                                                     // [songx] a new bank B-D scene
            app.seq->queueSection (i, app.seq->currentPattern());
        }
        logLine ("SCENE MANAGER focus scene " + juce::String (i + 1));
        repaintAll();
    }
    void tapPattern (int i)                                      // stock (emulator): focus + that pattern plays
    {
        if (app.seq == nullptr) return;
        sm.focus_pattern = i;
        makeScene (sm.focus_scene);                                            // [songx]
        app.seq->queueSection (sm.focus_scene, i);
        logLine ("SCENE MANAGER pattern " + juce::String (i + 1));
        repaintAll();
    }
    void setTrkAll (bool all)
    {
        if (all == trkAll) return;
        trkAll = all; sm.trk_focus = all ? 16 : -1;
        logLine (juce::String ("SCENE MANAGER TRACK ") + (all ? "ALL" : "CURRENT"));
        repaintAll();
    }
    void seqEncoders (const panel_state_t& ps)
    {
        bool ch = false;
        auto* seq = app.seq;
        if (seq == nullptr) return;
        const int maxScene = app.project != nullptr ? juce::jmax (1, app.project->numScenes) - 1 : 15;   // [songx] banks
        if (const int d = ps.enc_delta[0]; d != 0)               // SCENE No. / PATTERN No.: the current pattern
        { seq->queueSection (juce::jlimit (0, maxScene, seq->currentScene() + d), seq->currentPattern()); ch = true; }
        if (const int d = ps.enc_delta[1]; d != 0)
        { seq->queueSection (seq->currentScene(), juce::jlimit (0, 63, seq->currentPattern() + d)); ch = true; }
        if (const int d = ps.enc_delta[2]; d != 0) { selAll = d > 0; ch = true; }
        if (const int d = ps.enc_delta[3]; d != 0 && ! selAll) { sm.sel_track = juce::jlimit (0, 15, sm.sel_track + d); ch = true; }
        if (const int d = ps.enc_delta[4]; d != 0) { sm.sel_bars = d > 0 ? 4 : 1; if (sm.sel_bars == 4) sm.sel_bar = 0; ch = true; }
        if (const int d = ps.enc_delta[6]; d != 0)
        {
            if (sm.sel_vertical && ! selAll) sm.sel_track = juce::jlimit (0, 15, sm.sel_track + d);
            else sm.sel_bar = juce::jlimit (0, 4 - sm.sel_bars, sm.sel_bar + d);
            ch = true;
        }
        if (ch) repaintAll();
    }

    // ---------------------------------------------------------------- COPY / PASTE / DELETE
    void doCopy()
    {
        if (sm.mode == 0)
        {
            clipScene = sm.focus_scene; clipPattern = sm.focus_pattern;
            logLine (clipPattern >= 0 ? "SCENE MANAGER copy pattern " + juce::String (clipPattern + 1) : "SCENE MANAGER copy scene " + juce::String (clipScene + 1));
        }
        else if (sm.mode == 1 && app.seq != nullptr)
        {
            seqClip = { true, app.seq->currentScene(), app.seq->currentPattern(), selAll ? -1 : sm.sel_track, sm.sel_bar, sm.sel_bars };
            logLine ("SCENE MANAGER SEQ. copy bar " + juce::String (sm.sel_bar + 1) + " x" + juce::String (sm.sel_bars));
        }
        else if (sm.mode == 2)
        {
            trkClip = { true, sm.focus_scene, sm.trk_focus };
            logLine ("SCENE MANAGER copy track " + (sm.trk_focus == 16 ? juce::String ("ALL") : juce::String (sm.trk_focus + 1)) + " of scene " + juce::String (sm.focus_scene + 1));
        }
        repaintAll();
    }
    void doPaste()
    {
        if (app.seq == nullptr || app.project == nullptr) return;
        if (sm.mode == 0)
        {
            if (sm.focus_pattern < 0)
            {
                if (usedScene (sm.focus_scene)) confirm (Pend::ScenePaste, "WARNING", "Overwrite?");
                else scenePaste();
            }
            else if (! app.seq->patternEmpty (sm.focus_scene, sm.focus_pattern)) confirm (Pend::PatternPaste, "WARNING", "Overwrite?");
            else patternPaste();
        }
        else if (sm.mode == 1)
        {
            const int cs = app.seq->currentScene(), cp = app.seq->currentPattern();
            app.seq->copySteps (seqClip.scene, seqClip.pattern, seqClip.track, seqClip.bar, seqClip.bars, cs, cp,
                                selAll ? -1 : sm.sel_track, sm.sel_bar);
            logLine ("SCENE MANAGER SEQ. paste at bar " + juce::String (sm.sel_bar + 1));
            repaintAll();
        }
        else trackPaste();
    }
    void doDelete()
    {
        if (app.seq == nullptr || app.project == nullptr) return;
        if (sm.mode == 0) confirm (sm.focus_pattern < 0 ? Pend::SceneDelete : Pend::PatternDelete, "DELETE", "Are you sure?");
        else if (sm.mode == 1)
        {
            app.seq->clearSteps (app.seq->currentScene(), app.seq->currentPattern(), selAll ? -1 : sm.sel_track, sm.sel_bar, sm.sel_bars);
            logLine ("SCENE MANAGER SEQ. delete bar " + juce::String (sm.sel_bar + 1));
            repaintAll();
        }
        else confirm (Pend::TrackDelete, "WARNING", "Are you sure?");
    }

    // tree edit of scene s: the sequencer's edits in the tree first, then re-read both sides
    template <typename Fn> void treeEdit (int s, Fn&& f)
    {
        makeScene (s);                                           // [songx] a bank B-D scene: every scene before it exists
        app.seq->flushToTree();
        f (app.project->tree);
        app.seq->reloadScene (s);
        if (app.projects != nullptr) app.projects->reloadScene (s);
    }
    void scenePaste()
    {
        const int ss = clipScene, ds = sm.focus_scene;
        treeEdit (ds, [&] (juce::ValueTree root) { sceneops::copyScene (root, ss, ds); });
        for (int t = 0; t < 16; ++t) app.seq->copyTrackProbs (ss, t, ds, t);
        logLine ("SCENE MANAGER scene " + juce::String (ss + 1) + " pasted to " + juce::String (ds + 1));
        repaintAll();
    }
    void patternPaste()
    {
        makeScene (sm.focus_scene);                              // [bugfix] an unused bank B-D scene (selector-push route:
                                                                 // no tapPattern made it): the lanes had no node to land in
        app.seq->copyPattern (clipScene, clipPattern, sm.focus_scene, sm.focus_pattern);
        sceneops::copyPatternLanes (app.project->tree, clipScene, clipPattern, sm.focus_scene, sm.focus_pattern);
        repaintAll();
    }
    void sceneDelete()
    {
        const int s = sm.focus_scene;
        treeEdit (s, [&] (juce::ValueTree root) { sceneops::resetScene (root, s); });
        for (int t = 0; t < 16; ++t) app.seq->clearTrackProb (s, t);
        if (clipScene == s && clipPattern < 0) clipScene = -1;
        logLine ("SCENE MANAGER scene " + juce::String (s + 1) + " deleted");
    }
    void trackPaste()
    {
        const int ss = trkClip.scene, ds = sm.focus_scene, st = trkClip.track, dt = sm.trk_focus;
        const bool withSeq = sm.include_seq != 0;
        treeEdit (ds, [&] (juce::ValueTree root)
        {
            for (int i = 0; i < (st == 16 ? 16 : 1); ++i) sceneops::copyTrack (root, ss, st == 16 ? i : st, ds, dt == 16 ? i : dt);
        });
        for (int i = 0; i < (st == 16 ? 16 : 1); ++i)
        {
            const int a = st == 16 ? i : st, b = dt == 16 ? i : dt;
            app.seq->copyTrackProbs (ss, a, ds, b);
            if (withSeq) app.seq->copyTrackSteps (ss, a, ds, b);
        }
        logLine ("SCENE MANAGER track " + (st == 16 ? juce::String ("ALL") : juce::String (st + 1)) + " of scene " + juce::String (ss + 1) + " pasted to track "
                 + (dt == 16 ? juce::String ("ALL") : juce::String (dt + 1)) + " of scene " + juce::String (ds + 1) + (withSeq ? " with its sequence" : ""));
        repaintAll();
    }
    void trackDelete()
    {
        const int s = sm.focus_scene, t = sm.trk_focus;
        treeEdit (s, [&] (juce::ValueTree root) { for (int i = 0; i < (t == 16 ? 16 : 1); ++i) sceneops::resetTrack (root, s, t == 16 ? i : t); });
        for (int i = 0; i < (t == 16 ? 16 : 1); ++i)
        {
            app.seq->clearTrackProb (s, t == 16 ? i : t);
            if (sm.include_seq) app.seq->clearTrackSteps (s, t == 16 ? i : t);
        }
        logLine ("SCENE MANAGER track " + juce::String (t + 1) + " of scene " + juce::String (s + 1) + " deleted");
    }

    // ---------------------------------------------------------------- SCENE FILE
    void openFileMenu()
    {
        static const char* rows[3] = { "IMPORT", "EXPORT", "DELETE" };
        list.kind = 0; list.open = true;
        list.pop = {}; list.pop.title = "SCENE FILE"; list.pop.n = 3; list.pop.rows = rows;
        list.pop.cursor = fileMenuCursor; list.pop.y0 = 178; list.pop.visible = 3;     // stock keeps the row
        repaintAll();
    }
    void openFileList (int kind)
    {
        files = sceneops::listSceneFiles();
        rowText.clear(); rowPtr.clear();
        for (auto& f : files) rowText.push_back (f.file.getFileName().toStdString());   // stock: "zsc.scn" (scenes_importlist.png)
        for (auto& t : rowText) rowPtr.push_back (t.c_str());
        list.kind = kind; list.open = true;
        list.pop = {}; list.pop.title = kind == 1 ? "IMPORT SCENE" : "DELETE SCENE";   // stock (IMPORT seen; DELETE from the strings)
        list.pop.n = (int) rowPtr.size(); list.pop.rows = rowPtr.data();
        list.pop.cursor = 0; list.pop.top = 0; list.pop.visible = 14; list.pop.y0 = 12;   // stock: full-height list
        if (list.pop.n == 0) { list.open = false; message ("SCENE FILE", "No SCENE FILE."); return; }   // UNVERIFIED wording
        repaintAll();
    }
    void scrollList()
    {
        auto& p = list.pop;
        if (p.cursor < p.top) p.top = p.cursor;
        if (p.cursor >= p.top + p.visible) p.top = p.cursor - p.visible + 1;
    }
    void listChoose()
    {
        const int c = list.pop.cursor;
        list.open = false;
        if (list.kind == 0)
        {
            fileMenuCursor = c;
            if (c == 0) openFileList (1);
            else if (c == 2) openFileList (2);
            else nameEntry();
            repaintAll();
            return;
        }
        if (c < 0 || c >= (int) files.size()) { repaintAll(); return; }
        fileTarget = files[(size_t) c].file;
        if (list.kind == 1) importScene (fileTarget);
        else confirm (Pend::FileDelete, "DELETE", "Are you sure?");
        repaintAll();
    }
    void nameEntry()
    {
        pend = Pend::ExportName;
        popTitle = "EXPORT"; popLines[0] = "Save Current SCENE as:";
        pop = {}; pop.measure = &smpui::NameKeys::measure;
        pop.kind = POP_NAME; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLines[0].toRawUTF8();
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "SAVE"; pop.button3 = "SAVE TO USB";
        pop.layer = 0; pop.caps = app.held ("shift") ? 1 : 0;    // [ui] stock: lowercase keys
        repaintAll();
    }
    void exportScene (bool usb, bool overwrite)
    {
        const auto name = prj::cleanName (exportName);
        if (name.isEmpty()) return;
        const auto dir = sceneops::scenesDir (usb);
        const auto f = dir.getChildFile (name + ".scn");
        if (f.existsAsFile() && ! overwrite) { exportUsb = usb; confirm (Pend::ExportOverwrite, "EXPORT", "File already exists.Overwrite ?"); return; }
        app.seq->flushToTree();
        const auto bytes = sceneops::exportScene (app.project->tree, sm.focus_scene, name);
        const bool ok = (dir.isDirectory() || dir.createDirectory().wasOk()) && f.replaceWithData (bytes.getData(), bytes.getSize());
        if (! ok) { message ("WARNING", "CANNOT EXPORT SCENE FILE"); return; }
        sceneops::scene (app.project->tree, sm.focus_scene).setProperty ("name", name, nullptr);   // stock: the scene takes the name
        logLine ("SCENE MANAGER exported scene " + juce::String (sm.focus_scene + 1) + " to " + f.getFullPathName());
        repaintAll();
    }
    void importScene (const juce::File& f)
    {
        double bpm = 0.0;
        auto sc = sceneops::readSceneFile (f, bpm);
        if (! sc.isValid()) { message ("WARNING", "CANNOT IMPORT SCENE"); return; }
        const int ds = sm.focus_scene;
        treeEdit (ds, [&] (juce::ValueTree root)
        {
            sceneops::ensureScene (root, ds);
            sceneops::copyNode (sc, sceneops::scene (root, ds));
            sceneops::scene (root, ds).setProperty ("name", f.getFileNameWithoutExtension(), nullptr);   // UNVERIFIED
        });
        for (int t = 0; t < 16; ++t) app.seq->clearTrackProb (ds, t);
        repaintAll();
        logLine ("SCENE MANAGER imported " + f.getFileName() + " into scene " + juce::String (ds + 1) + " (file BPM " + juce::String (bpm, 1) + ")");
    }

    // ---------------------------------------------------------------- popups
    void confirm (Pend p, const juce::String& title, const juce::String& line)
    {
        pend = p; popTitle = title; popLines[0] = line;
        pop = {}; pop.measure = &smpui::NameKeys::measure;
        pop.kind = POP_CONFIRM; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLines[0].toRawUTF8();
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
        repaintAll();
    }
    void message (const juce::String& title, const juce::String& line)
    {
        pend = Pend::None; popTitle = title; popLines[0] = line;
        pop = {}; pop.kind = POP_MESSAGE; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLines[0].toRawUTF8();
        pop.buttons[0] = "OK";
        logLine (title + ": " + line);
        repaintAll();
    }
    // the first turn up = 60.0, down does nothing; a detent = 1 BPM (to whole numbers), SHIFT = 0.1; clamped like the
    // section BPM 60..220 (UNVERIFIED ends); OK writes SceneData bpm (stock files: 0.0 = none), CLEAR = none,
    // PROJECT BPM = the project's BPM (UNVERIFIED meaning)
    bool bpmPop = false;
    int bpm10 = -1;
    void openBpm()
    {
        double b = 0.0;
        if (app.project != nullptr) b = (double) sceneops::scene (app.project->tree, sm.focus_scene).getProperty ("bpm", 0.0);
        bpm10 = b > 0.0 ? (int) std::lround (b * 10.0) : -1;
        bpmPop = true; repaintAll();
    }
    void bpmTurn (int d)
    {
        if (bpm10 < 0) { if (d > 0) bpm10 = 600; }
        else if (app.held ("shift")) bpm10 += d;
        else bpm10 = d > 0 ? (bpm10 / 10 + d) * 10 : ((bpm10 + 9) / 10 + d) * 10;
        if (bpm10 >= 0) bpm10 = juce::jlimit (600, 2200, bpm10);
        repaintAll();
    }
    void bpmButton (int b)
    {
        if (b == 0) bpm10 = -1;
        else if (b == 1 && app.project != nullptr) bpm10 = juce::jlimit (600, 2200, (int) std::lround ((double) app.project->tree.getProperty ("projectBpm", 120.0) * 10.0));
        else if (b == 3 && app.project != nullptr)
        {
            const double v = bpm10 < 0 ? 0.0 : bpm10 / 10.0;
            const int s = sm.focus_scene;
            makeScene (s);                                       // [bugfix] an unused bank B-D scene had no SceneData node
            sceneops::scene (app.project->tree, s).setProperty ("bpm", v, nullptr);
            app.project->scenes[s].bpm = v;
            logLine ("SCENE MANAGER scene " + juce::String (s + 1) + " BPM " + (v > 0.0 ? juce::String (v, 1) : juce::String ("none")));
            if (app.seq != nullptr && s == app.seq->currentScene() && ! arrangementPlaying() && app.projects != nullptr && app.projects->onSceneTempo)
                app.projects->onSceneTempo (v > 0.0 ? v : (double) app.project->tree.getProperty ("projectBpm", 120.0));
        }
        if (b >= 2) bpmPop = false;
        repaintAll();
    }
    void closePop() { pop.kind = POP_NONE; pend = Pend::None; repaintAll(); }
    void popOk (int button)                                      // 1 = OK / SAVE, 2 = SAVE TO USB
    {
        const auto p = pend;
        if (p == Pend::ExportName)
        {
            exportName = juce::String::fromUTF8 (pop.text).trim();
            if (exportName.isEmpty()) return;                    // stock: SAVE greyed while the name is empty
            closePop();
            exportScene (button == 2, false);
            return;
        }
        closePop();
        switch (p)
        {
            case Pend::ScenePaste: scenePaste(); break;
            case Pend::PatternPaste: patternPaste(); break;
            case Pend::SceneDelete: sceneDelete(); break;
            case Pend::PatternDelete:
                app.seq->clearPattern (sm.focus_scene, sm.focus_pattern);
                if (clipScene == sm.focus_scene && clipPattern == sm.focus_pattern) clipScene = clipPattern = -1;
                break;
            case Pend::TrackDelete: trackDelete(); break;
            case Pend::ExportOverwrite: exportScene (exportUsb, true); break;
            case Pend::FileDelete:
                if (fileTarget.existsAsFile() && ! fileTarget.deleteFile()) message ("WARNING", "CANNOT DELETE SCENE FILE");
                else logLine ("SCENE MANAGER deleted " + fileTarget.getFullPathName());
                break;
            default: break;
        }
        repaintAll();
    }
    void touchPopup (int x, int y)
    {
        if (pop.kind == POP_PROGRESS) return;
        char key[96];
        if (! popup_hit (&pop, x, y, key, sizeof key)) return;          // [integrate] (tidy/sys)
        const juce::String k (key);
        if (k == "bt_1_p0001_genbtn") { if (pop.kind == POP_MESSAGE) closePop(); else closePop(); return; }
        if (k == "bt_2_p0001_genbtn") { popOk (1); return; }
        if (k == "bt_3_p0001_genbtn") { popOk (2); return; }
        if (pop.kind == POP_NAME && smpui::NameKeys::key (pop, k)) repaintAll();
    }
};
