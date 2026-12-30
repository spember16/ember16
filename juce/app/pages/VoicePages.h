// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [voice] TRACK MENU > PLAYBACK / AMP ENVELOPE / LFO (PageId::TmPlayback / TmAmpEnv / TmLfo). Stock look: the Track Menu
// with that block focused and its parameters on knobs 1-6 (src/voicepage.c). Knob edits write the project tree
// (stock value types) and the typed TrackInfo snapshot, then hand the track's new VoiceParams to the engine.
//   PLAYBACK      PITCH START LOOP START LENGTH LOOP TRIGGER MODE        (tm_playback_sample.png)
//   AMP ENVELOPE  VELOCITY ATTACK HOLD RELEASE TRIGGER MODE              (tm_ampenv.png)
//   LFO           SPEED DEPTH PHASE OFFSET (stock, tm_lfo.png) + [mod] 1.63: knob 4 DEST 2, knob 5 DEPTH 2; until
//                 stock's LfoView (L_620) is built: knob 6 DESTINATION, SHIFT + knob 6 SHAPE (mod/ModUi.h)
//   [mod] AMP ENVELOPE knob 6 ENV DEST; SHIFT: knob 3 DECAY, 4 SUSTAIN, 5 ENV DECAY, 6 ENV DEPTH; step + SHIFT + 3/4 =
//                 DECAY / SUSTAIN step locks; the AMP block's thumbnail shows A-H-D-S-R and its D/S node drags.
// [grain] PLAYBACK on a GRAIN track: hold SHIFT = the grain layer (1.63): knobs 1-6 JITTER (was SCATTER) SPEED (was SCAN) SIZE DENSITY SPRAY
// SPREAD (labels drawn in code, stock grey; red = the held step's lock); hold a step + SHIFT + turn = that step's lock
// (StepData ids 0x13..0x15, 1.63 layout). The live grains are drawn over the PLAYBACK thumbnail (amber grains, cyan
// cloud position), 25 frames a second while the cloud plays (on all three pages: the thumbnail is on each).
// [wave] PLAYBACK on a WAVE track: the same SHIFT layer with POSITION SCAN FRAME SIZE MORPH DETUNE TONE (Wave.h); step
// + SHIFT + turn = that step's lock (ids 0x13..0x15 tagged WAVE; FRAME SIZE has none); the thumbnail shows the table's
// current frame (amber band) and position (cyan line) while the note plays.
// Touches above the dock = the TRACK MENU block (tracks::trackMenuTouch: any tile opens its page, TRACK TYPE, BYPASS);
// BACK (button or the back icon) returns to the TRACK MENU hub.
// [touch] (docs/TOUCH_AUDIT.md) the PLAYBACK tile tapped again = the full PLAYBACK page (stock L_500): drag the S / E / L
// handles (stock's region rules, pbd::), GRID SNAP, overview tap / drag, arrows, selector = zoom (around the S / E / L anchor), SHIFT + selector = amplitude zoom [vzoom]. The AMP graph's A / H /
// R nodes drag like stock's L_600 handles (x only, the grab offset kept). With a step held, touch AND knobs 2-4 write
// that step's lock (stock ids 1-3 PLAYBACK, 5-7 AMP) and the dock shows it in stock's record frame (p0631).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../VoiceTree.h"
#include "TrackShared.h"                     // [merge] the shared TRACK MENU block + touch
#include "../mod/ModUi.h"                    // [mod]
#include "GrainMarks.h"                      // [grain] waveform animation
#include "PbDetail.h"                        // [touch] the PLAYBACK full page (stock L_500)
#include "../motion/MotionRec.h"             // [motionrec]
#include "../motion/MotionUi.h"              // [motionrec]
#include "../SampleEdit.h"                   // [sampleedit] ZERO SNAP
#include "SampleTools.h"                     // [sampleedit]
extern "C" {
#include "../../../src/voicepage.h"
#include "../../../src/utility.h"               // [touch2] the AMP SETTING popup (stock list-row look)
}

struct TouchTapTest;                                 // [touchtap] tools/touchtap_test.cpp reads the view / anchor
class VoicePage final : public Page
{
    friend struct TouchTapTest;
public:
    bool popupOpen() const override { return setOpen; }  // [uitweaks] a popup: no header BPM box (Shell)
    VoicePage (AppContext& c, int focus_) : Page (c), focus (focus_)
    {
        graph.area = { 164.0f, 140.0f, 596.0f, 220.0f };   // [touch2] stock's SETTING / SYNC column on the left (L_600)
    }

    const char* title() const override { return focus == VP_PLAYBACK ? "TRACK MENU > PLAYBACK" : focus == VP_AMP ? "TRACK MENU > AMP ENVELOPE" : "TRACK MENU > LFO"; }
    int navDepth() const override { return (focus == VP_PLAYBACK && detailOn) || (focus == VP_AMP && graphOn) ? 1 : 0; }   // [push2nav]

    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        app.tm.title_pic = nullptr;
        tracks::refreshTrackMenu (app);                       // [merge] thumbnails, FX slots, steps of this track
        lastTrack = app.model.selected;
        if (app.tm.plugin_track && focus != VP_LFO) { app.go (PageId::TrackMenu); return; }   // [plugintype] no PLAYBACK / AMP
        refresh();
        if (focus == VP_PLAYBACK && app.reopenPlaybackDetail) { app.reopenPlaybackDetail = false; openDetail(); }   // [song]
    }
    void midiEdited() override { tracks::refreshTrackMenu (app); refresh(); repaintAll(); changedSinceGraph = true; }   // [midiincc]
    void leave() override
    {
        marks.stop (app);                                                                  // [grain]
        detailOn = false; dragWhat = 0;                                                    // [touch] stock: back in via
        graph.active = modui::EnvGraph::NodeNone;                                          // the TRACK MENU tiles
        setOpen = false; setEditing = false;                                               // [touch2]
        graphOn = false;                                         // [fxstock2] the big AMP graph closes like PLAYBACK's page
    }

    void tick() override
    {
        if (app.model.selected != lastTrack)
        {
            lastTrack = app.model.selected; tracks::refreshTrackMenu (app);
            if (app.tm.plugin_track && focus != VP_LFO) { app.go (PageId::TrackMenu); return; }   // [plugintype] its own hub
            refresh(); repaintAll();
            // [integrate] a track without a sample keeps the page with the empty frame (stock scenes_pb_nosample.png)
            dragWhat = 0;                                  // [vzoom] each track keeps its zoom anchor + amplitude zoom (stock)
        }
        if (graphOn && focus == VP_AMP && changedSinceGraph) { changedSinceGraph = false; repaintAll(); }   // [mod]
        const bool sh = app.held ("shift");                                    // [mod] SHIFT layer / held step locks
        const int hs = modui::heldStep (app.seq);
        if (detailOn && sh != guideShift) { guideShift = sh; repaint ({ 750, 130, 50, 140 }); }   // [vzoom] the zoom guide
        if (focus != VP_PLAYBACK && (sh != lastShift || hs != lastHeld))
        { lastShift = sh; lastHeld = hs; refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); changedSinceGraph = true; }   // [touch] graph: locks
        if (focus == VP_PLAYBACK && grainLayerWanted() != grainLayer)                         // [grain] SHIFT layer
        { refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); }
        else if (focus == VP_PLAYBACK && ! grainLayer && hs != lastHeld)                     // [touch] held step: locks
        { lastHeld = hs; refresh(); if (detailOn) repaintAll(); else repaint ({ 0, 391, SCREEN_W, 89 }); }
        else if (grainLayer && app.seq != nullptr && app.seq->heldStep() != grainHeld)
        { refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); }
        tickMarks();                                                                        // [grain]
        if (wlGen != wavelook::gen())                                                       // [wavelook] a pyramid came
        {
            wlGen = wavelook::gen(); tracks::refreshTrackMenu (app);
            if (detailOn) repaint ({ 145, 105, 600, 280 }); else repaint ({ 40, 225, 102, 45 });
        }
        tickPlayhead();                                                                     // [pbplay]
        if (md.update (app)) { refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); }              // [motionrec]
    }
    int wlGen = 0;                                                                          // [wavelook]

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        if (detailOn && focus == VP_PLAYBACK && app.project != nullptr && ! sp16_offscreen)   // [pushpage] [touch] full PLAYBACK page
        {
            fillDetail();
            r.run (g, [this] (emit_fn e, void* c)
            {
                pbdetail_walk (dm.get(), e, c);
                if (app.settings.zeroSnap && hasSample()) setools::zeroSnapMark (e, c, PBD_X + PBD_W);   // [sampleedit]
                trackmenu_walk_dock (vm.knob, vm.dock_head, e, c);
                modui::walkLabels (lab, e, c);
                walkGrain (e, c);
                walkLockFrames (e, c);
                md.walk (e, c);                                                     // [motionrec]
            });
            return;
        }
        r.run (g, [this] (emit_fn e, void* c)
        {
            voicepage_walk (&vm, e, c);
            walkLockFrames (e, c);                                                            // [touch] held-step locks
            modui::walkLabels (lab, e, c);                                                    // [mod] labels
            walkGrain (e, c);                                                                 // [grain]
            md.walk (e, c);                                                                   // [motionrec]
        });
        if (graphOn && focus == VP_AMP && app.project != nullptr)                 // [mod] the A-H-D-S-R graph
        {
            const auto sv = shownVoice();
            r.fill (g, juce::Rectangle<int> (0, 100, SCREEN_W, 291), juce::Colours::black);   // [touch2] hides the block (stock L_600); [gpu] via r
            r.layer (g, 1, juce::Rectangle<int> (0, 100, SCREEN_W, 291), [&] (juce::Graphics& lg) { graph.paint (lg, sv, juce::Colour (0xffd8413b)); },
                     graph.key (sv, juce::Colour (0xffd8413b)));   // [gpu] JUCE paths; [audiopass] re-used while the key holds
            r.run (g, [this, &sv] (emit_fn e, void* c)                                                         // [touch2]
            {
                pbdetail_walk_header (&app.model, "p0068_titleampenvelope", e, c);   // stock L_600's header (L_113)
                walkAmpButtons (sv.ampSync, e, c);
            });
            if (setOpen) r.run (g, [this, &sv] (emit_fn e, void* c) { walkAmpSetting (sv, e, c); });
        }
    }
    // [mod] AMP ENVELOPE: tap the AMP block = the big A-H-D-S-R graph (stock's graph page); drag its D/S node
    // [touch] + its A / H / R nodes; the PLAYBACK full page's handles / overview
    bool touchDrag (int x, int y) override
    {
        if (focus == VP_AMP) return ahrDrag (x) || dsDrag (x, y, false);
        if (detailOn) return detailDrag (x, y);
        return false;
    }
    void touchUp() override
    {
        dragging = false;
        if (graph.active != modui::EnvGraph::NodeNone) { graph.active = modui::EnvGraph::NodeNone; repaintAll(); }
        if (detailOn) detailUp();
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (setOpen && graphOn)                                                                     // [touch2]
        {
            if (! std::strcmp (n, "back")) { setOpen = false; setEditing = false; repaintAll(); return true; }
            if (! std::strcmp (n, "selector")) { setPress(); return true; }
        }
        if (! std::strcmp (n, "back") && graphOn) { graphOn = false; repaintAll(); return true; }   // [mod]
        if (! std::strcmp (n, "back") && detailOn) { closeDetail(); return true; }                  // [touch]
        if (! std::strcmp (n, "back")) { leavePage(); return true; }
        return false;
    }

    bool touch (int x, int y) override
    {
        if (app.project == nullptr)                                                 // [bugfix] no project: no full pages
        {
            if (graphOn || detailOn) { graphOn = false; detailOn = false; setOpen = false; repaintAll(); }
            return y < 391 && tracks::trackMenuTouch (app, x, y, PageId::TrackMenu);
        }
        if (focus == VP_AMP && y < 391)                                             // [mod] graph on / off / grab
        {
            if (graphOn)                                       // [touch] a miss on the graph does nothing (stock);
            {                                                  // [tidy4] so does a touch outside it (stock, tapcheck item 8)
                if (setOpen) { setTouch (x, y); return true; }                   // [touch2] the SETTING popup (modal)
                if (pbdetail_hit_back (x, y)) { graphOn = false; repaintAll(); return true; }   // [touch2] header back icon
                if (ampButtonAt (x, y) == 1) { setOpen = true; setCursor = 0; setEditing = false; repaintAll(); logLine ("AMP ENVELOPE SETTING"); return true; }
                if (ampButtonAt (x, y) == 2) { toggleAmpSync(); return true; }
                if (! ahrGrab (x, y)) dsDrag (x, y, true);
                return true;
            }
            if (x >= 169 && x < 294 && y >= 188 && y < 286) { graphOn = true; repaintAll(); logLine ("AMP ENVELOPE graph"); return true; }
        }
        if (detailOn) return detailTouch (x, y);                                    // [touch]
        if (focus == VP_PLAYBACK && y < 391 && ! app.tm.bypass_mode && trackmenu_hit (&app.tm, x, y) == TM_PLAYBACK)
        { openDetail(); return true; }                                              // [touch] the focused tile again
        if (focus == VP_LFO && y < 391 && ! app.tm.bypass_mode && trackmenu_hit (&app.tm, x, y) == TM_LFO)
        { app.go (PageId::LfoFull); return true; }                                  // [song] stock LfoView (L_620)
        if (focus == VP_LFO)                                                        // [fix163] tap DESTINATION / DEST 2 on the dock = its list
            if (const int w = tracks::lfoDestTap (app, x, y)) { app.openLfoDest = w; app.go (PageId::LfoFull); return true; }
        return y < 391 && tracks::trackMenuTouch (app, x, y, PageId::TrackMenu);
    }

    // [touch2] stock buttons (release): the TRACK MENU header / tiles, the full PLAYBACK page's back icon, left buttons
    // and arrows. The AMP graph (nodes, miss, outside) and the PLAYBACK handles / overview act on the down.
    TouchTarget touchTarget (int x, int y) override
    {
        if (focus == VP_AMP && y < 391 && graphOn)
        {
            if (setOpen)                                                   // close X = button; rows = a list (ours)
            {
                if (utility_popup_close_at (x, y)) return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
                return utility_popup_row_at (2, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};
            }
            if (ampButtonAt (x, y) != 0 || pbdetail_hit_back (x, y)) return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
            return {};
        }
        if (detailOn)
        {
            if (pbdetail_hit_back (x, y) || (y < 391 && (pbdetail_button_at (x, y) != 0 || (hasSample() && pbdetail_arrow_at (x, y) != 0))))
                return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
            return {};
        }
        if (y >= 391) return {};
        return buttonIf ([&] (juce::Rectangle<int>& r, float& a, juce::Rectangle<int>& h) { return tracks::trackMenuButton (app, x, y, r, a, h); });
    }

    void focusMoved (int id) override { tracks::hubFocusMoved (app, id); }
    // the dock walks the TRACK MENU tiles; [bigknob] the AMP ENVELOPE full graph (stock AmpEnvelopeViewController: no
    // turn handler) walks ours: back icon, SETTING, SYNC (push = a tap); the PLAYBACK detail keeps its zoom (stock)
    bool focusList (focus::List& l) override
    {
        if (setOpen) return false;
        if (detailOn)
        {   // [bugfix] no sample (no zoom): the knob walks the back icon, SET SLICE, SET SCALE, REVERSE, GRID SNAP (push = a tap)
            if (hasSample() || focus != VP_PLAYBACK) return false;
            l.add (18, 36, 71, 50, 0);                                       // pbdetail_hit_back
            for (int i = 0; i < 4; ++i) l.add (18, 108 + 70 * i, 112, 64, i + 1);   // pbdetail_button_at
            return true;
        }
        if (graphOn) { if (focus != VP_AMP) return false; l.add (18, 36, 71, 50, 0); l.add (18, 178, 112, 64, 1); l.add (18, 248, 112, 64, 2); return true; }
        return tracks::hubFocusList (app, l);
    }

    void encoders (const panel_state_t& ps) override
    {
        auto* p = app.project;
        if (p == nullptr) return;
        bool changed = false;
        if (setOpen && graphOn && focus == VP_AMP)                                           // [touch2] SETTING popup
        {
            if (const int d = ps.enc_delta[6])
            {
                if (setEditing) setValue = d > 0 ? 1 : 0;                                    // Linear / Curve
                else setCursor = juce::jlimit (0, 1, setCursor + (d > 0 ? 1 : -1));
                repaintAll();
            }
            return;                                                                          // knobs wait (modal)
        }
        if (detailOn && hasSample() && ps.enc_delta[6] != 0 && app.held ("shift"))           // [vzoom] SHIFT: amplitude zoom
        {   // stock (PLAYBACK selector turn: the SHIFT test, then a per-track index 0..4, one step a detent, as SAMPLING/EDIT)
            auto& vz = pbVZoom[track() & 15];
            vz = juce::jlimit (0, 4, vz + ps.enc_delta[6]);
            logLine ("PLAYBACK amplitude zoom " + juce::String (vz));
            repaintAll();
        }
        else if (detailOn && hasSample() && ps.enc_delta[6] != 0)                             // [touch] zoom (stock: x2 per detent)
        {
            // [touchtap] around the anchored handle (a tap on S / E / L, stock), else the window centre. SHIFT + turn is
            // the amplitude zoom above (the GRAIN / WAVE SHIFT layer is knobs 1-6 only)
            const double c = anchorTime();
            view.setZoom (view.zoom + (ps.enc_delta[6] > 0 ? 1 : -1) * std::abs (ps.enc_delta[6]), c >= 0 ? c : view.centre());
            logLine ("PLAYBACK zoom " + juce::String (view.zoom) + (c >= 0 ? juce::String (" around ") + (anc() == 1 ? "S" : anc() == 2 ? "E" : "L") : juce::String()));
            repaintAll();
        }
        if (focus == VP_PLAYBACK && grainLayerWanted())                                        // [grain] SHIFT layer
        {
            for (int k = 0; k < 6; ++k) if (const int d = ps.enc_delta[k]) changed |= turnGrain (*p, k, d);
            if (changed) { app.engine.trackChanged (track()); refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); }
            return;
        }
        for (int k = 0; k < 6; ++k)                       // [knobfiles] START / LOOP START / LENGTH: stock's accelerated value
        {
            const bool pos = focus == VP_PLAYBACK && k >= 1 && k <= 3;
            fastEvents = pos ? ps.enc_fast_n[k] : 1;
            if (const int d = pos ? ps.enc_fast[k] : ps.enc_delta[k]) changed |= turn (*p, k, d);
        }
        if (changed)
        {
            app.engine.trackChanged (track());
            tracks::refreshTrackMenu (app);                   // [merge] thumbnails follow the edit
            refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); repaint ({ 18, 108, 764, 274 });
            if (detailOn) repaint ({ 145, 107, 600, 280 });                       // [touch]
            changedSinceGraph = true;                                             // [mod] the graph follows knobs
        }
    }

private:
    int focus;
    voicepage_model_t vm {};
    int lastTrack = -1;
    modui::Labels lab;                                   // [mod]
    bool lastShift = false, dragging = false, changedSinceGraph = false, guideShift = false;
    int lastHeld = -1;

    // [mod] the D/S node on the A-H-D-S-R graph: down near it grabs it, drag sets DECAY / SUSTAIN (1.63 dc_mouse)
    modui::EnvGraph graph;
    bool graphOn = false;
    bool dsDrag (int x, int y, bool down)
    {
        auto* p = app.project;
        if (p == nullptr || ! graphOn || (! down && ! dragging)) return false;
        const int t = track();
        const auto v = vtree::build (*p, t);
        if (down) { dragging = graph.grab (v, x, y); return dragging; }
        int nd = 0, ns = 0;
        graph.dragTo (x, y, nd, ns);
        if (nd != v.mod.decay || ns != v.mod.sustain)
        {
            modui::setLfo (*p, t, "ampDecay", nd); modui::setLfo (*p, t, "ampSustain", ns);
            logLine (juce::String (title()) + " track " + juce::String (t + 1) + " D/S drag DECAY " + juce::String (nd) + " SUSTAIN " + juce::String (ns));
            app.engine.trackChanged (t);
            tracks::refreshTrackMenu (app);
            refresh(); repaintAll();
        }
        return true;
    }

    // ---- [touch] held-step locks (stock: a knob or a drag with a step held writes that step's lock) ---------------
    bool framed[6] {};                                                        // dock: the held step's lock is shown
    int heldLockStep() const { return (! app.held ("shift")) ? modui::heldStep (app.seq) : -1; }
    // PLAYBACK region as shown: the track's, or the held step's START / LOOP START / LENGTH locks (ids 1 / 2 / 3)
    pbd::Region shownRegion (bool* fr = nullptr) const
    {
        pbd::Region r;
        if (app.project == nullptr) return r;
        const auto& tr = app.project->tracks[track()];
        r.start = tr.start; r.loopStart = tr.loopStart; r.length = tr.length;
        const int st = heldLockStep();
        if (st >= 0 && app.seq != nullptr)
            for (int id = 1; id <= 3; ++id)
                if (const int32_t l = app.seq->stepParam (track(), st, id); l != seq::kNoLock && l >= 0)
                {
                    (id == 1 ? r.start : id == 2 ? r.loopStart : r.length) = l;
                    if (fr != nullptr) fr[id] = true;
                }
        return r;
    }
    // write the region: track (tree + TrackInfo) or, with a step held, the lock of the changed parameter k (1 / 2 / 3)
    bool writeRegion (const pbd::Region& r, int k)
    {
        auto& p = *app.project;
        const int t = track();
        auto& tr = p.tracks[t];
        const int st = heldLockStep();
        if (st >= 0 && app.seq != nullptr)
        {
            const juce::int64 v = k == 1 ? r.start : k == 2 ? r.loopStart : r.length;
            if (v > 2097151) { logLine ("PLAYBACK lock beyond the 22-bit range: skipped"); return false; }
            app.seq->setStepParam (t, st, k, (int32_t) v);
            app.seq->stepKnobTurned();
            logLine (juce::String (title()) + " track " + juce::String (t + 1) + " step " + juce::String (st + 1) + " lock "
                     + (k == 1 ? "START " : k == 2 ? "LOOP START " : "LENGTH ") + juce::String (v));
            return true;
        }
        if (r.start == tr.start && r.loopStart == tr.loopStart && r.length == tr.length) return false;
        tr.start = r.start; tr.loopStart = r.loopStart; tr.length = r.length;
        vtree::set (p, t, "PlaybackData", "startSample", (int) tr.start);
        vtree::set (p, t, "PlaybackData", "loopStartSample", (int) tr.loopStart);
        vtree::set (p, t, "PlaybackData", "lengthSample", (int) tr.length);
        logLine (juce::String (title()) + " track " + juce::String (t + 1) + " START/LOOP START/LENGTH " + juce::String (tr.start)
                 + " " + juce::String (tr.loopStart) + " " + juce::String (tr.length));
        return true;
    }
    // AMP voice as shown: ATTACK / HOLD / RELEASE from the held step's locks (ids 5 / 6 / 7) when it has them
    vc::VoiceParams shownVoice (bool* fr = nullptr) const
    {
        auto v = vtree::build (*app.project, track());
        const int st = heldLockStep();
        if (st >= 0 && app.seq != nullptr)
            for (int id = 5; id <= 7; ++id)
                if (const int32_t l = app.seq->stepParam (track(), st, id); l != seq::kNoLock)
                {
                    (id == 5 ? v.attack : id == 6 ? v.hold : v.release) = vc::lockIndex (l);
                    if (fr != nullptr) fr[id - 4] = true;
                }
        return v;
    }
    // ATTACK (1) / HOLD (2) / RELEASE (3) = index: the track's norm, or the held step's lock (stock's 21-bit norm)
    bool setAmpStage (int k, int x)
    {
        auto& p = *app.project;
        const int t = track();
        static const char* nm[4] = { "", "ATTACK", "HOLD", "RELEASE" };
        const int st = heldLockStep();
        if (st >= 0 && app.seq != nullptr)
        {
            app.seq->setStepParam (t, st, 4 + k, (int32_t) std::lround (x / 127.0 * vc::kLockNorm));
            app.seq->stepKnobTurned();
            logLine (juce::String (title()) + " track " + juce::String (t + 1) + " step " + juce::String (st + 1) + " lock " + nm[k] + " " + juce::String (x));
            return true;
        }
        static const char* prop[4] = { "", "attackNorm", "holdNorm", "releaseNorm" };
        vtree::set (p, t, "AmpEnvelopeData", prop[k], vtree::indexNorm (x));
        logLine (juce::String (title()) + " track " + juce::String (t + 1) + " " + nm[k] + " " + juce::String (x));
        return true;
    }
    // [touch2] the held step's lock for StepData id (stock: PLAYBACK PITCH 0, AMP VELOCITY 4, LFO SPEED 8 / DEPTH 9 are
    // boxed while a step is held, emulator), else dflt; fr = shown as a lock
    int heldLockOr (int id, int dflt, bool& fr) const
    {
        fr = false;
        const int st = heldLockStep();
        if (st < 0 || app.seq == nullptr) return dflt;
        const int32_t l = app.seq->stepParam (track(), st, id);
        if (l == seq::kNoLock) return dflt;
        fr = true;
        return (int) l;
    }
    bool writeLock (int id, int32_t v, const char* what)
    {
        const int st = heldLockStep();
        if (st < 0 || app.seq == nullptr) return false;
        app.seq->setStepParam (track(), st, id, v);
        app.seq->stepKnobTurned();
        logLine (juce::String (title()) + " track " + juce::String (track() + 1) + " step " + juce::String (st + 1) + " lock " + what + " " + juce::String (v));
        return true;
    }
    void walkLockFrames (emit_fn e, void* c) const                            // stock's record frame (LS_L_121 3,7)
    {
        static const int CX[6] = { 11, 150, 288, 426, 564, 702 };
        for (int i = 0; i < 6; ++i) if (framed[i]) skin_sliced ("p0631_recordframe", nullptr, CX[i] + 3, 405 + 7, 81, 15, e, c);
    }

    // ---- [touch] AMP graph: A / H / R node drags (stock L_600 gestures on our graph) --------------------------------
    bool ahrGrab (int x, int y)
    {
        if (app.project == nullptr || ! graphOn) return false;
        const auto v = shownVoice();
        const int n = graph.grabNode (v, x, y);
        // DECAY on: the D/S node wins when it is in reach; DECAY OFF: its node sits on A, A wins (stock first)
        if (n == modui::EnvGraph::NodeNone || (v.mod.decay != 0 && graph.grab (v, x, y))) return false;
        graph.active = n;
        logLine (juce::String (title()) + " graph grab " + (n == 0 ? "A" : n == 1 ? "H" : "R"));
        repaintAll();
        return true;
    }
    bool ahrDrag (int x)
    {
        if (graph.active == modui::EnvGraph::NodeNone || app.project == nullptr) return false;
        const auto v = shownVoice();
        const int k = graph.active + 1;
        const int cur = k == 1 ? v.attack : k == 2 ? v.hold : v.release;
        const int nx = graph.dragNode (v, graph.active, x);
        if (nx != cur && setAmpStage (k, nx))
        {
            app.engine.trackChanged (track());
            tracks::refreshTrackMenu (app);
            refresh(); repaintAll();
        }
        return true;
    }

    // ---- [touch2] AMP ENVELOPE page items stock has (L_600): SETTING (Attack Curve / Release Curve popup) and SYNC ----
    // SETTING (bt_2 18,178) opens the popup: selector turn = row, press = edit, turn = Linear / Curve, press = set; close X
    // or BACK closes (stock, emulator). Ours also: tap a row = cursor, tap it again = press. SYNC (bt_3 18,248, indicator
    // ot_1 26,253) toggles AmpEnvelopeData bSync: stage values count 16th notes, the dock shows them (stock: 10 / 2.2 / 7.8).
    bool setOpen = false, setEditing = false;
    int setCursor = 0, setValue = 0;
    int ampButtonAt (int x, int y) const
    {
        if (sp16_in (x, y, 18, 178, 112, 64)) return 1;
        if (sp16_in (x, y, 18, 248, 112, 64)) return 2;
        return 0;
    }
    bool curveOf (int row) const
    {
        const auto v = vtree::build (*app.project, track());
        return row == 0 ? v.attackCurve : v.releaseCurve;
    }
    void setPress()
    {
        if (app.project == nullptr) return;
        if (! setEditing) { setEditing = true; setValue = curveOf (setCursor) ? 1 : 0; repaintAll(); return; }
        setEditing = false;
        static const char* key[2] = { "attackCurveType", "releaseCurveType" };
        vtree::set (*app.project, track(), "AmpEnvelopeData", key[setCursor], juce::String (setValue ? "Curve" : "Linear"));
        app.engine.trackChanged (track());
        changedSinceGraph = true;
        logLine (juce::String ("AMP ENVELOPE track ") + juce::String (track() + 1) + (setCursor ? " Release Curve " : " Attack Curve ")
                 + (setValue ? "Curve" : "Linear"));
        repaintAll();
    }
    void setTouch (int x, int y)
    {
        if (utility_popup_close_at (x, y)) { setOpen = false; setEditing = false; repaintAll(); return; }
        const int r = utility_popup_row_at (2, x, y);
        if (r < 0) return;                                                  // the popup is modal: nothing else
        if (r == setCursor) setPress();
        else { setEditing = false; setCursor = r; repaintAll(); }
    }
    void toggleAmpSync()
    {
        if (app.project == nullptr) return;
        const bool on = ! vtree::build (*app.project, track()).ampSync;
        vtree::set (*app.project, track(), "AmpEnvelopeData", "bSync", on);
        app.engine.trackChanged (track());
        logLine (juce::String ("AMP ENVELOPE track ") + juce::String (track() + 1) + " SYNC " + (on ? "ON" : "OFF"));
        refresh(); repaintAll();
    }
    static void decide600 (void* ctx, const char*, const part_t* p, choice_t* ch)
    {
        const char* k = p->key;
        if (p->kind == P_REF) { ch->show = 0; return; }
        if (! std::strcmp (k, "bt_2_p0001_genbtn") || ! std::strcmp (k, "bt_3_p0001_genbtn")) return;
        if (std::strstr (k, "p5072_setup") || std::strstr (k, "p5073_sync")) return;
        if (std::strstr (k, "p0021_indicator")) { ch->state = *static_cast<bool*> (ctx) ? "on" : "off"; return; }
        ch->show = 0;
    }
    void walkAmpButtons (bool sync, emit_fn e, void* c) const { skin_walk ("600", 0, 0, decide600, &sync, e, c); }
    void walkAmpSetting (const vc::VoiceParams& v, emit_fn e, void* c) const
    {
        static const char* const labels[2] = { "Attack Curve", "Release Curve" };
        const char* vals[2] = { v.attackCurve ? "Curve" : "Linear", v.releaseCurve ? "Curve" : "Linear" };
        if (setEditing) vals[setCursor] = setValue ? "Curve" : "Linear";
        utility_popup_walk ("SETTING", labels, vals, 2, setCursor, setEditing ? 1 : 0, e, c);
    }

    // ---- [touch] the full PLAYBACK page ------------------------------------------------------------------------------
    bool detailOn = false, gridSnap = false;
    int fastEvents = 1;                          // [knobfiles] accelerated events in this poll (GRID SNAP: a point each)
    std::unique_ptr<pbdetail_model_t> dm { new pbdetail_model_t() };
    pbd::View view;
    int dragWhat = 0;                       // 1 S, 2 E, 3 L, 4 the overview window, 0 none
    // [touchtap] the zoom anchor (1 S, 2 E, 3 L, 0 none), stock (PLAYBACK view state per track, +0x48 in the
    // when the track changes; cleared for the shown track when the page opens, when its sample changes, and L when
    // LOOP goes off. [vzoom] the amplitude zoom index 0..4 per track (stock +0x8), reset when the sample changes.
    int pbAnchorT[16] {}, pbVZoom[16] {};
    const void* pbSample[16] {};
    int& anc() { return pbAnchorT[track() & 15]; }
    int ancOf() const { return pbAnchorT[track() & 15]; }
    int pbAnchor() const { return ancOf(); }
    // the anchored handle's time where it is drawn (REVERSE: S at the region end, E at its start), -1 = none
    double anchorTime() const
    {
        const int pbAnchor = ancOf();
        if (pbAnchor == 0 || app.project == nullptr || ! hasSample()) return -1;
        const auto& tr = app.project->tracks[track()];
        const juce::int64 frames = framesOf();
        const auto rg = shownRegion();
        const juce::int64 end = pbd::endOf (rg, frames);
        if (pbAnchor == 1) return (double) (tr.reverse ? end : rg.start);
        if (pbAnchor == 2) return (double) (tr.reverse ? rg.start : end);
        if (! tr.loop) return -1;
        return (double) (tr.reverse ? pbd::shownLoop (rg, frames) : rg.loopStart);
    }
    float dragOff = 0;                      // finger x - handle x (handles) / window centre x (overview)
    juce::int64 gridF[PBD_MAX_GRID] {};
    int nGridF = 0;

    // [pbplay] stock's playhead on the full page (detail + overview; none on the TRACK MENU thumbnail): the controller's
    // voice's frame at the same rate and repaints only the old / new 4 px columns when x moved (no waveform redraw).
    int playFrame = -1, shownDx = PBD_NO_PLAY, shownOx = PBD_NO_PLAY;
    double lastPh = 0;
    void playXs (int& dx, int& ox) const
    {
        dx = ox = PBD_NO_PLAY;
        if (playFrame < 0 || view.frames <= 1) return;
        const double f = juce::jmin ((double) playFrame, (double) view.frames);
        dx = pbd::px (view.x (f)); ox = pbd::px (view.ox (f));
        if (dx < PBD_X - 2 || dx > PBD_X + PBD_W + 1) dx = PBD_NO_PLAY;
    }
    void tickPlayhead()
    {
        if (! detailOn || focus != VP_PLAYBACK || app.project == nullptr || ! hasSample())
        { playFrame = -1; shownDx = shownOx = PBD_NO_PLAY; return; }
        const double now = app.nowSec();
        if (now - lastPh < 0.066) return;
        lastPh = now;
        playFrame = app.engine.trackPlayFrame (track());
        int dx, ox;
        playXs (dx, ox);
        if (dx != shownDx)
        {
            if (shownDx != PBD_NO_PLAY) repaint ({ PH_X0 (shownDx), PBD_LANE_Y0, PH_W, 201 });
            if (dx != PBD_NO_PLAY) repaint ({ PH_X0 (dx), PBD_LANE_Y0, PH_W, 201 });
            shownDx = dx;
        }
        if (ox != shownOx)
        {
            if (shownOx != PBD_NO_PLAY) repaint ({ PH_X0 (shownOx), PBD_OV_Y, PH_W, PBD_OV_H });
            if (ox != PBD_NO_PLAY) repaint ({ PH_X0 (ox), PBD_OV_Y, PH_W, PBD_OV_H });
            shownOx = ox;
        }
    }

    juce::int64 framesOf() const { return app.project != nullptr ? (juce::int64) app.project->tracks[track()].audio.getNumSamples() : 0; }
    void openDetail()
    {
        if (app.project == nullptr) return;                                 // [bugfix] no project: nothing to show
        // [integrate] stock opens the page without a sample too, with an empty waveform frame (emulator,
        // private/ref/stock_pages/scenes_pb_nosample.png); SET SLICE is reachable from it (scenes_setslice_nosample.png)
        if (hasSample()) view.reset (framesOf());
        detailOn = true; dragWhat = 0; anc() = 0; marks.clear();                                       // [grainpower]
        logLine ("TRACK MENU > PLAYBACK full page");
        repaintAll();
    }
    void closeDetail() { detailOn = false; dragWhat = 0; marks.clear(); repaintAll(); }
    // [grainpower] the grain / WAVE marks through the views the waveform is drawn in: on the full PLAYBACK page the
    // detail (the zoom range) + the overview, else the Track Menu thumbnail (START .. END)
    void tickMarks()
    {
        if (app.project == nullptr) return;
        const auto& tr = app.project->tracks[track()];
        wm_view_t vs[GrainMarks::kMaxViews];
        int nv = 0;
        if (detailOn && focus == VP_PLAYBACK)
        {
            if (hasSample()) { vs[nv++] = GrainMarks::detailView (view.v0, view.v1); vs[nv++] = GrainMarks::overviewView ((double) view.frames); }
        }
        else vs[nv++] = GrainMarks::thumbView (tr);
        marks.tick (app, [this] (juce::Rectangle<int> r) { repaint (r); }, vs, nv);
    }
    bool hasSample() const { return framesOf() >= pbd::kMinLength * 2; }   // [integrate]
    void fillDetail()
    {
        if (app.project == nullptr) return;                                 // [bugfix]
        auto& m = *dm;
        const auto& tr = app.project->tracks[track()];
        m.home = &app.model;
        m.nosample = hasSample() ? 0 : 1;                     // [integrate] the empty frame only
        if (m.nosample) { m.grid_snap = gridSnap ? 1 : 0; m.reverse = tr.reverse ? 1 : 0; m.drag = 0; m.pressed = 0; m.play_x = m.ov_play_x = PBD_NO_PLAY; return; }
        const juce::int64 frames = framesOf();
        if (frames != view.frames) view.reset (frames);
        m.home = &app.model;
        pbd::columns (tr, view, m);
        const auto rg = shownRegion();
        const juce::int64 end = pbd::endOf (rg, frames);
        m.start_x = pbd::px (view.x ((double) rg.start)); m.end_x = pbd::px (view.x ((double) end));
        const juce::int64 lp = tr.reverse ? pbd::shownLoop (rg, frames) : rg.loopStart;   // [tidy4]
        m.loop_x = pbd::px (view.x ((double) lp));
        m.ov_start_x = pbd::px (view.ox ((double) rg.start)); m.ov_end_x = pbd::px (view.ox ((double) end));
        m.ov_loop_x = pbd::px (view.ox ((double) lp));
        m.loop_on = tr.loop ? 1 : 0;
        if (view.zoom > 0) { m.win_x0 = pbd::px (view.ox (view.v0)); m.win_x1 = pbd::px (view.ox (view.v1)); }
        else m.win_x0 = m.win_x1 = 0;
        nGridF = pbd::gridFrames (frames, (int) tracks::track (app, track()).getChildWithName ("SliceData").getProperty ("nGrids", 16), gridF, PBD_MAX_GRID);
        m.ngrid = nGridF;
        for (int i = 0; i < nGridF; ++i) m.grid_x[i] = pbd::px (view.x ((double) gridF[i]));
        m.grid_snap = gridSnap ? 1 : 0; m.reverse = tr.reverse ? 1 : 0;
        {   // [vzoom] a new sample: no anchor, amplitude x1 (stock resets both); LOOP off drops an L anchor (stock)
            const int t = track() & 15;
            const void* smp = tr.audio.raw (0);
            if (pbSample[t] != smp) { pbSample[t] = smp; pbVZoom[t] = 0; pbAnchorT[t] = 0; }
            if (pbAnchorT[t] == 3 && ! tr.loop) pbAnchorT[t] = 0;
            m.vzoom = pbVZoom[t]; m.guide_v = app.held ("shift") ? 1 : 0;
        }
        m.drag = dragWhat >= 1 && dragWhat <= 3 ? dragWhat : anc();   // [touchtap] the anchor stays lit
        m.pressed = 0;                      // [touch2] the Shell draws stock's pressed look
        playXs (m.play_x, m.ov_play_x);                                                      // [pbplay]
    }
    bool detailTouch (int x, int y)
    {
        if (pbdetail_hit_back (x, y) || app.project == nullptr) { closeDetail(); return true; }   // [bugfix] + no project       // back icon: the PLAYBACK page
        if (y >= 391) return false;
        fillDetail();
        if (const int b = pbdetail_button_at (x, y))                         // [touch2] the Shell lights it / waits for the lift
        {
            if (b == 4 && app.held ("shift")) zeroSnapToggle();                       // [sampleedit] SHIFT + GRID SNAP = ZERO SNAP
            else if (b == 4) { gridSnap = ! gridSnap; logLine (juce::String ("PLAYBACK GRID SNAP ") + (gridSnap ? "ON" : "OFF")); }
            else if (b == 1) app.go (PageId::SetSlice);                                // [song]
            else if (b == 2) app.go (PageId::SetScale);                                // [song]
            else                                                                       // [tidy4] stock: toggles REVERSE
            {
                auto& tr = app.project->tracks[track()];
                tr.reverse = ! tr.reverse;
                vtree::set (*app.project, track(), "PlaybackData", "bReverse", tr.reverse);
                app.engine.trackChanged (track());
                refresh();
                logLine (juce::String ("PLAYBACK REVERSE ") + (tr.reverse ? "ON" : "OFF"));
            }
            repaintAll();
            return true;
        }
        if (! hasSample()) return true;                                        // [integrate] nothing else to touch
        if (const int a = pbdetail_arrow_at (x, y))
        {
            view.centreAt (a < 0 ? 0.0 : (double) view.frames);
            logLine (juce::String ("PLAYBACK view ") + (a < 0 ? "start" : "end"));
            repaintAll(); return true;
        }
        if (const int h = pbdetail_handle_at (dm.get(), x, y))
        {
            dragWhat = h;
            anc() = anc() == h ? 0 : h;
            // reference = the line under the handle (S / E); L: its button edge, 1 px right of the line (stock: L
            // 344 -> 207574 vs ours 206434 with the line, emulator)
            const bool rv = app.project->tracks[track()].reverse;               // [tidy4] REVERSE: S right, E left
            dragOff = (float) x - (float) (h == 1 ? (rv ? dm->end_x : dm->start_x) : h == 2 ? (rv ? dm->start_x : dm->end_x)
                                                  : dm->loop_x + (rv ? 0 : 1));
            logLine (juce::String ("PLAYBACK grab ") + (h == 1 ? "S" : h == 2 ? "E" : "L"));
            repaintAll(); return true;
        }
        if (pbdetail_overview_at (x, y))
        {
            const float wx0 = view.ox (view.v0), wx1 = view.ox (view.v1);
            if (view.zoom > 0 && x >= wx0 && x <= wx1) dragOff = (float) x - 0.5f * (wx0 + wx1);   // grab the window
            else { dragOff = 0; view.centreAt (view.ot ((float) x)); }                                // jump there
            dragWhat = 4;
            repaintAll(); return true;
        }
        return true;                                                          // the waveform: nothing (stock)
    }
    bool detailDrag (int x, int y)
    {
        if (dragWhat == 4) { view.centreAt (view.ot ((float) x - dragOff)); repaintAll(); return true; }
        if (dragWhat < 1 || dragWhat > 3 || app.project == nullptr) return false;
        const juce::int64 frames = framesOf();
        juce::int64 t = (juce::int64) std::llround (view.t ((float) x - dragOff));
        t = juce::jlimit<juce::int64> (0, frames, t);
        if (gridSnap) t = pbd::snap (t, frames, gridF, nGridF);
        else if (app.settings.zeroSnap) t = sedit::snapNearest (app.project->tracks[track()].audio, app.project->tracks[track()].sampleRate, t);   // [sampleedit]
        auto rg = shownRegion();
        const bool rv = app.project->tracks[track()].reverse;                // [tidy4] REVERSE: the flipped region
        if (rv) { rg = pbd::flip (rg, frames); t = frames - t; }
        if (dragWhat == 1) pbd::setStart (rg, frames, t);
        else if (dragWhat == 2) pbd::setEnd (rg, frames, t);
        else pbd::setLoop (rg, frames, t);
        if (rv) rg = pbd::flip (rg, frames);
        if (writeRegion (rg, dragWhat == 1 ? 1 : dragWhat == 2 ? 3 : 2))
        {
            app.engine.trackChanged (track());
            tracks::refreshTrackMenu (app);
            refresh(); repaintAll();
        }
        return true;
    }
    // [sampleedit] ZERO SNAP (SampleEdit.h): SHIFT + GRID SNAP toggles the machine setting; GRID SNAP ON wins over it.
    // A knob's new START / LOOP START / END on the nearest zero crossing (or the next one past it that way); in REVERSE
    // the values are in the flipped region (x -> frames - x), so the crossing is looked up at the file position.
    void zeroSnapToggle()
    {
        app.settings.zeroSnap = ! app.settings.zeroSnap;
        if (! app.settings.saveOurs()) logLine ("settings not saved");
        logLine (juce::String ("PLAYBACK ZERO SNAP ") + (app.settings.zeroSnap ? "ON" : "OFF"));
    }
    juce::int64 zeroSnapMove (const TrackInfo& tr, bool rv, juce::int64 cur, juce::int64 target) const
    {
        const bool on = app.settings.zeroSnap, sh = app.held ("shift");    // SHIFT + knob: exactly one sample (no snap)
        const juce::int64 n = tr.audio.getNumSamples();
        if (! rv) return sedit::knobTarget (tr.audio, tr.sampleRate, cur, target, on, sh);
        return n - sedit::knobTarget (tr.audio, tr.sampleRate, n - cur, n - target, on, sh);
    }
    void detailUp()
    {
        if (dragWhat != 0) { dragWhat = 0; repaintAll(); }
    }

    int track() const { return app.model.selected; }
    static int accel (int d) { return tracks::accel (d); }                  // fast turns move further [knobaccel]
    void leavePage() { app.go (PageId::TrackMenu); }                     // [merge] the hub

    static void setText (knob_view_t& k, const char* label, const juce::String& v, int gauge = 0, float pos = 0, bool dim = false)
    {
        k.label = label;
        std::snprintf (k.value, sizeof k.value, "%s", v.toRawUTF8());
        k.gauge = gauge; k.pos = pos; k.dim = dim ? 1 : 0;
        k.vcolor = 0;                                                     // [motionrec]
    }
    motionui::Dock md;                                                    // [motionrec] PLAYBACK: PITCH (knob 1)
    bool motionCell (int cell, int& t, int& d) const override { t = md.t; d = cell >= 0 && cell < 6 ? md.dest[cell] : 0; return d != 0; }

    static juce::String syncText (double u)                       // [touch2] 10, 2.2, 0.05 (stock: no trailing zeros)
    {
        if (u == std::floor (u)) return juce::String ((int) u);
        auto t = juce::String (u, 2);
        while (t.endsWithChar ('0')) t = t.dropLastCharacters (1);
        return t;
    }
    static juce::String pitchText (int c)
    {
        if (c == 0) return "0.0";
        return (c > 0 ? "+" : "") + juce::String (c / 100.0, 1);      // [touch2] stock: "+6.0" (emulator), not "+6"
    }
    // ---- the model shown: dock values + thumbnails, from the project ----
    void refresh()
    {
        vm.home = &app.model;
        vm.tm = &app.tm;
        vm.focus = focus;
        vm.dock_head = focus == VP_PLAYBACK ? "p0518_headplayback" : focus == VP_AMP ? "p0519_headampenvelope" : "p0522_headlfo";
        for (auto& k : vm.knob) k = {};
        md.clear();                                                      // [motionrec] PLAYBACK sets PITCH below
        lab = {};                                                               // [mod]
        for (auto& f : framed) f = false;                                       // [touch]
        auto* p = app.project;
        if (p == nullptr) return;
        const int t = track();
        const auto& tr = p->tracks[t];
        const auto v = vtree::build (*p, t);
        auto& tv = app.model.track[t];
        tv.loop = tr.loop ? 1 : 0; tv.gate = tr.trigger == "Gate" ? 1 : 0;
        const char* trig = tr.trigger == "Gate" ? "GATE" : "OneShot";
        const float frames = (float) juce::jmax (1, tr.audio.getNumSamples());
        grainLayer = false;
        if (focus == VP_PLAYBACK && grainLayerWanted())                                        // [grain] SHIFT layer
        {
            grainLayer = true;
            const int step = app.seq != nullptr ? app.seq->heldStep() : -1;
            grainHeld = step;
            if (isWaveTrack())                                                                 // [wave]
                for (int k = 0; k < wav::NumKnobs; ++k)
                {
                    int v = vtree::waveKnob (*p, t, k);
                    grainLocked[k] = false;
                    if (step >= 0)
                    {
                        const int32_t raw = app.seq->stepParam (t, step, wav::kLockId0 + (k >> 1));
                        int lv;
                        if (raw != seq::kNoLock && wav::decodeLock (raw, k, lv)) { v = lv; grainLocked[k] = true; }
                    }
                    const bool bip = k == wav::Scan;
                    if (k == wav::FrameSize) setText (vm.knob[k], nullptr, wav::frameSizeName (v), 1, (float) v / 5.0f);
                    else setText (vm.knob[k], nullptr, juce::String (v), bip ? 2 : 1, bip ? 0.5f + (float) v / 128.0f : (float) v / 127.0f);
                }
            else
            for (int k = 0; k < grn::NumKnobs; ++k)
            {
                int v = vtree::grainKnob (*p, t, k);
                grainLocked[k] = false;
                if (step >= 0)
                {
                    const int32_t raw = app.seq->stepParam (t, step, grn::kLockId0 + (k >> 1));
                    int lv;
                    if (raw != seq::kNoLock && grn::decodeLock (raw, k, lv)) { v = lv; grainLocked[k] = true; }
                }
                const bool bip = k == grn::Scan;
                setText (vm.knob[k], nullptr, juce::String (v), bip ? 2 : 1,
                         bip ? 0.5f + (float) v / 128.0f : (float) v / 127.0f);
            }
        }
        else if (focus == VP_PLAYBACK)
        {
            const int pc = heldLockOr (0, tr.pitchCent, framed[0]);             // [touch2] a held step's PITCH lock
            setText (vm.knob[0], "p0653_parametername", pitchText (pc), 2, 0.5f + pc / 4800.0f,
                     tr.stretch == "Resample" && tr.audio.getNumSamples() > 0);   // [tidy2] no sample: PITCH red (scenes_pb_nosample.png)
            md.t = t; md.dest[0] = mod::Pitch;                                   // [motionrec] the lane's value in cyan
            if (! framed[0]) md.follow (vm.knob[0], 0, [this] (float v, knob_view_t& k) { const int x = juce::jlimit (-2400, 2400, (int) std::lround (v)); std::snprintf (k.value, sizeof k.value, "%s", pitchText (x).toRawUTF8()); k.pos = 0.5f + x / 4800.0f; });
            const auto rg = shownRegion (framed);                                // [touch] a held step's locks
            const bool rv = tr.reverse;                                          // [tidy4] stock: REVERSE shows the
            setText (vm.knob[1], "p0657_parametername", juce::String (rv ? rg.start + rg.length : rg.start));   // play start
            setText (vm.knob[2], "p0658_parametername", juce::String (rv ? rg.start + rg.length - (rg.loopStart - rg.start) : rg.loopStart));   // end - (loop - start)
            setText (vm.knob[3], "p0728_parametername", juce::String (rg.length));
            setText (vm.knob[4], "p0655_parametername", tr.loop ? "ON" : "OFF");
            setText (vm.knob[5], "p0654_parametername", trig);
            (void) frames;
        }
        else if (focus == VP_AMP)
        {
            // [touch2] a held step: stock boxes VELOCITY and shows / writes StepData id 4 = that step's own velocity (the
            // value the sequencer already plays as the hit velocity, SeqCore.h), not the track's AMP VELOCITY
            const int vel = heldLockOr (4, v.velocity, framed[0]);
            setText (vm.knob[0], "p0727_parametername", juce::String (vel), 1, vel / 127.0f);
            const auto sv = shownVoice (framed);                                 // [touch] a held step's locks
            // [touch2] SYNC: the stage's table value = 16th notes (stock: ATTACK 68 -> 10, HOLD 31 -> 2.2, RELEASE 59 -> 7.8)
            const juce::String holdText = sv.hold >= 127 ? juce::String ("INF")
                                        : v.ampSync ? syncText (vc::holdReleaseUnits (sv.hold)) : juce::String (sv.hold);
            setText (vm.knob[1], "p0709_parametername", v.ampSync ? syncText (vc::attackUnits (sv.attack)) : juce::String (sv.attack), 1, sv.attack / 127.0f);
            setText (vm.knob[2], "p0732_parametername", holdText, 1, sv.hold / 127.0f);
            const juce::String relText = sv.release >= 127 ? juce::String ("INF")      // [unitfix2] stock: RELEASE 127 = INF
                                       : v.ampSync ? syncText (vc::holdReleaseUnits (sv.release)) : juce::String (sv.release);
            setText (vm.knob[3], "p0719_parametername", relText, 1, sv.release / 127.0f);
            setText (vm.knob[4], "p0654_parametername", trig);
            modui::ampDock (v, app.held ("shift"), app.seq, t, vm.knob, lab);   // [mod] ENV DEST / SHIFT layer
        }
        else
        {
            bool fs = false;                                                    // [touch2] held step: SPEED / DEPTH locks
            const int32_t sl = heldLockOr (8, seq::kNoLock, fs);
            const int spd = sl == seq::kNoLock ? v.lfoSpeed : v.lfoSync ? vc::lfoSpeedLockOf (sl) >> 8 : vc::lockIndex (sl);
            framed[0] = fs;
            const int dep = heldLockOr (9, v.lfoDepth, framed[1]);
            setText (vm.knob[0], "p0677_parametername", v.lfoSync ? juce::String (vc::lfoSyncName (spd)) : juce::String (spd)   /* [stockrates] stock: 16th steps */);
            setText (vm.knob[1], "p0711_parametername", juce::String (dep));
            setText (vm.knob[2], "p0679_parametername", juce::String (v.lfoPhase));
            modui::lfoDock (v, app.held ("shift"), vm.knob, lab, app.project, t);   // [mod] DEST 2 / DEPTH 2 / DESTINATION ([midiguides] names)
        }
    }

    // ---- knob edits ----
    bool turn (ProjectInfo& p, int k, int d)
    {
        const int t = track();
        auto& tr = p.tracks[t];
        const bool fine = app.held ("shift");
        auto log = [&] (const char* what, const juce::String& v) { logLine (juce::String (title()) + " track " + juce::String (t + 1) + " " + what + " " + v); };
        if (focus == VP_PLAYBACK)
        {
            const juce::int64 frames = tr.audio.getNumSamples();
            // [knobfiles] stock (emulator, mastress track 1, 661500 frames): d = the accelerated value x 5 pixels of the
            // shown waveform: TRACK MENU 5693 a detent, the full page at zoom 2 1423 (the zoom kept when it reopens);
            // SHIFT = 1 frame
            const juce::int64 step = tracks::posKnobStep (detailOn && view.frames == frames ? view.span() : (double) frames, 581.0, fine);
            switch (k)
            {
                case 0:
                    if (heldLockStep() >= 0)                                // [touch2] a step held: its PITCH lock
                    {
                        bool f;
                        const int cur = heldLockOr (0, tr.pitchCent, f);
                        return writeLock (0, juce::jlimit (-2400, 2400, fine ? cur + d * 10 : (cur / 100 + d) * 100), "PITCH");
                    }
                    tr.pitchCent = juce::jlimit (-2400, 2400, fine ? tr.pitchCent + d * 10 : (tr.pitchCent / 100 + d) * 100);
                    vtree::set (p, t, "PlaybackData", "pitchCent", tr.pitchCent); log ("PITCH", juce::String (tr.pitchCent));
                    motionrec::touch (app, t, mod::Pitch, (float) tr.pitchCent);   // [motionrec]
                    return true;
                case 1: case 2: case 3:                    // [touch] stock's region rules (pbd::), locks with a held step
                {
                    if (frames < pbd::kMinLength * 2) return false;
                    auto rg = shownRegion();
                    const bool rv = tr.reverse;                      // [tidy4] REVERSE: the shown (flipped) region
                    if (rv) rg = pbd::flip (rg, frames);
                    const juce::int64 dd = (rv && k != 3 ? -1 : 1) * (juce::int64) d * step;   // [knobfiles] no accel(): d is
                    if (gridSnap)                                                               // stock-accelerated already
                    {                                                // [knobfiles] GRID SNAP: one grid point per event (stock)
                        juce::int64 g[PBD_MAX_GRID + 2];
                        const int ng = pbd::gridPoints (frames, (int) tracks::track (app, t).getChildWithName ("SliceData").getProperty ("nGrids", 16),
                                                        rv, g, PBD_MAX_GRID + 2);
                        for (int e = 0; e < juce::jmax (1, fastEvents); ++e) pbd::snapKnob (rg, frames, k, dd > 0 ? 1 : -1, g, ng);
                    }
                    else if (k == 1) pbd::setStart (rg, frames, zeroSnapMove (tr, rv, rg.start, rg.start + dd));   // [sampleedit] zeroSnapMove
                    else if (k == 2) pbd::setLoop (rg, frames, zeroSnapMove (tr, rv, rg.loopStart, rg.loopStart + dd));
                    else pbd::setLength (rg, frames, juce::jmin (zeroSnapMove (tr, rv, rg.start + rg.length, rg.start + rg.length + dd) - rg.start, frames - rg.start));
                    if (rv) rg = pbd::flip (rg, frames);
                    return writeRegion (rg, k);
                }
                case 4:
                    tr.loop = d > 0;
                    vtree::set (p, t, "PlaybackData", "bLoop", tr.loop); log ("LOOP", tr.loop ? "ON" : "OFF"); return true;
                case 5: return setTrigger (p, tr, d);
                default: return false;
            }
        }
        if (focus == VP_AMP)
        {
            const auto v = vtree::build (p, t);
            if (modui::ampTurn (p, t, v, fine, app.seq, k, d, log)) return true;   // [mod]
            switch (k)
            {
                case 0:
                    if (heldLockStep() >= 0) { bool f; return writeLock (4, juce::jlimit (0, 127, heldLockOr (4, v.velocity, f) + accel (d)), "VELOCITY"); }   // [touch2]
                    { const int x = juce::jlimit (0, 127, v.velocity + accel (d)); vtree::set (p, t, "AmpEnvelopeData", "volumeIndex", x); log ("VELOCITY", juce::String (x)); return true; }
                case 1: case 2: case 3:                    // [touch] the same setter as the graph's A / H / R (locks)
                {
                    const auto sv = shownVoice();
                    const int cur = k == 1 ? sv.attack : k == 2 ? sv.hold : sv.release;
                    return setAmpStage (k, juce::jlimit (0, 127, cur + accel (d)));
                }
                case 4: return setTrigger (p, tr, d);
                default: return false;
            }
        }
        const auto v = vtree::build (p, t);                                   // LFO
        if (modui::lfoTurn (p, t, v, fine, k, d, log)) return true;            // [mod] knobs 4-6
        switch (k)
        {
            case 0:
                if (v.lfoSync && heldLockStep() >= 0)
                {
                    bool f;
                    const int32_t l = heldLockOr (8, seq::kNoLock, f);
                    const int x = vc::lfoSyncTurn (l != seq::kNoLock ? vc::lfoSpeedLockOf (l) >> 8 : v.lfoSpeed, d);
                    return writeLock (8, (int32_t) std::lround (x / 11.0f * vc::kLockNorm), "SPEED");
                }
                if (! v.lfoSync && heldLockStep() >= 0)                     // [touch2] SPEED lock (stock's 21-bit norm)
                {
                    bool f;
                    const int32_t l = heldLockOr (8, seq::kNoLock, f);
                    const int x = juce::jlimit (0, 127, (l != seq::kNoLock ? vc::lockIndex (l) : v.lfoSpeed) + accel (d));
                    return writeLock (8, (int32_t) std::lround (x / 127.0 * vc::kLockNorm), "SPEED");
                }
                if (v.lfoSync) { const int x = vc::lfoSyncTurn (v.lfoSpeed, d); vtree::setLfoSyncOf (vtree::node (p, t, "LfoData"), x); log ("SPEED", vc::lfoSyncName (x)); }
                else { const int x = juce::jlimit (0, 127, v.lfoSpeed + accel (d)); vtree::set (p, t, "LfoData", "speed", vtree::indexNorm (x)); log ("SPEED", juce::String (x)); }
                return true;
            case 1:
                if (heldLockStep() >= 0) { bool f; return writeLock (9, juce::jlimit (-64, 63, heldLockOr (9, v.lfoDepth, f) + accel (d)), "DEPTH"); }   // [touch2]
                { const int x = juce::jlimit (-64, 63, v.lfoDepth + accel (d)); vtree::set (p, t, "LfoData", "depth", x); log ("DEPTH", juce::String (x)); return true; }
            case 2:
            {
                // round (99 -> 0 turning right, 0 -> 99 turning left; phase is circular), every value stays in stock's range
                const int x = ((v.lfoPhase + accel (d)) % 100 + 100) % 100;
                vtree::set (p, t, "LfoData", "phaseOffset", x); log ("PHASE OFFSET", juce::String (x)); return true;
            }
            default: return false;
        }
    }

    // ---- [grain] GRAIN: SHIFT layer, step locks, waveform animation -------------------------------------------------
    bool grainLayer = false, grainLocked[grn::NumKnobs] {};
    int grainHeld = -2;
    GrainMarks marks;

    bool isGrainTrack() const { return app.project != nullptr && vtree::isGrain (*app.project, track()); }
    bool isWaveTrack() const { return app.project != nullptr && vtree::isWave (*app.project, track()); }   // [wave]
    bool grainLayerWanted() const { return app.held ("shift") && (isGrainTrack() || isWaveTrack()); }

    bool turnGrain (ProjectInfo& p, int k, int d)
    {
        const int t = track();
        if (vtree::isWave (p, t)) return turnWave (p, k, d);                                  // [wave]
        const int dd = k == grn::Scan ? d : accel (d);
        auto* sq = app.seq;
        const int step = sq != nullptr ? sq->heldStep() : -1;
        if (step >= 0)
        {   // the held step's lock, starting from the shown value (its lock, else the track's)
            const int id = grn::kLockId0 + (k >> 1);
            const int32_t raw = sq->stepParam (t, step, id);
            int v;
            if (raw == seq::kNoLock || ! grn::decodeLock (raw, k, v)) v = vtree::grainKnob (p, t, k);
            v = grn::clampKnob (k, v + dd);
            sq->setStepParam (t, step, id, grn::encodeLock (raw, k, v));
            sq->stepKnobTurned();
            logLine ("PLAYBACK track " + juce::String (t + 1) + " step " + juce::String (step + 1) + " lock " + grn::knobName (k) + " " + juce::String (v));
            return true;
        }
        const int v = grn::clampKnob (k, vtree::grainKnob (p, t, k) + dd);
        vtree::setGrainKnob (p, t, k, v);
        logLine ("PLAYBACK track " + juce::String (t + 1) + " GRAIN " + grn::knobName (k) + " " + juce::String (v));
        return true;
    }

    // [wave] WAVE layer turn: track value, or the held step's lock (FRAME SIZE: track only, it rebuilds the table)
    bool turnWave (ProjectInfo& p, int k, int d)
    {
        const int t = track();
        const int dd = k == wav::Scan ? d : k == wav::FrameSize ? (d > 0 ? 1 : -1) : accel (d);
        auto* sq = app.seq;
        const int step = sq != nullptr ? sq->heldStep() : -1;
        if (step >= 0)
        {
            if (k == wav::FrameSize) { logLine ("PLAYBACK track " + juce::String (t + 1) + " WAVE FRAME SIZE has no step lock"); return false; }
            const int id = wav::kLockId0 + (k >> 1);
            const int32_t raw = sq->stepParam (t, step, id);
            int v;
            if (raw == seq::kNoLock || ! wav::decodeLock (raw, k, v)) v = vtree::waveKnob (p, t, k);
            v = wav::clampKnob (k, v + dd);
            sq->setStepParam (t, step, id, wav::encodeLock (raw == seq::kNoLock ? -1 : raw, k, v));
            sq->stepKnobTurned();
            logLine ("PLAYBACK track " + juce::String (t + 1) + " step " + juce::String (step + 1) + " lock WAVE " + wav::knobName (k) + " " + juce::String (v));
            return true;
        }
        const int old = vtree::waveKnob (p, t, k), v = wav::clampKnob (k, old + dd);
        if (v == old) return false;
        vtree::setWaveKnob (p, t, k, v);
        logLine ("PLAYBACK track " + juce::String (t + 1) + " WAVE " + wav::knobName (k) + " "
                 + (k == wav::FrameSize ? juce::String (wav::frameSizeName (v)) : juce::String (v)));
        return true;
    }

    // code-drawn grain labels (our 1.63 pictures p07d1..6 / p07f1..6: 75x9, decker 9 px caps, grey 5a6973, red b53839
    // for a lock) where the stock label pictures sit (cell x + 6, y 415); then the thumbnail markers (GrainMarks.h)
    void walkGrain (emit_fn e, void* c)
    {
        static const int CX[6] = { 11, 150, 288, 426, 564, 702 };
        if (grainLayer)
            for (int k = 0; k < grn::NumKnobs; ++k)
            {
                draw_op_t o {};
                o.kind = OP_TEXT; o.text = isWaveTrack() ? wav::knobName (k) : grn::knobName (k); o.x = CX[k] + 6; o.y = 415 + 9; o.w = 75; o.h = 9; o.clip_y = 415;
                o.align = 1; o.size = 12; o.xscale = 100; o.argb = grainLocked[k] ? 0xffb53839u : 0xff5a6973u;
                e (c, &o);
            }
        marks.walk (e, c);
    }

    bool setTrigger (ProjectInfo& p, TrackInfo& tr, int d)
    {
        // [fxstock2] stock (emulator): a two-entry list GATE, OneShot: - = GATE, + = OneShot, one detent is enough
        const juce::String want = d > 0 ? "OneShot" : "Gate";
        if (tr.trigger == want || (want == "OneShot" && tr.trigger.isEmpty())) return false;
        tr.trigger = want;
        vtree::setTrack (p, track(), "triggerMode", tr.trigger);
        logLine (juce::String (title()) + " track " + juce::String (track() + 1) + " TRIGGER MODE " + (want == "Gate" ? "GATE" : "OneShot"));
        return true;
    }
};
