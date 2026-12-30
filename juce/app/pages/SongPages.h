// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [song] TRACK MENU full pages that were missing (docs/TOUCH_AUDIT.md B5 / B4.8 / B12), stock look (src/songpages.c):
//   LfoFullPage   the LFO tile tapped again (stock LfoView, L_620; captures song_lfo_*.png): DESTINATION / SHAPE list
//                 popups, SETTING popup (Mode Trigger / Free = LfoData triggerMode, Trigger On Full / Full & Half =
//                 The dock (SPEED DEPTH PHASE OFFSET + our 1.63 DEST 2 / DEPTH 2 ...) and knobs are the LFO page's own
//                 (the TRACK MENU > LFO VoicePage, painted underneath and handed the knobs), so locks and extras stay one code.
//   SetScalePage  PLAYBACK full page > SET SCALE (L_502; song_setscale*.png): SCALE list popup (stock names, stock ids),
//                 the 52-cell map + 4 x 4 window, pads with semitone labels; knobs AREA (window by 4 cells) /
//                 TIME STRETCH (OFF RESMPL M.TMP + our GRAIN WAVE) / KEY SHIFT; selector moves the selected note (white).
//   SetSlicePage  PLAYBACK full page > SET SLICE (L_501; song_setslice*.png): slice waveform of the whole file, ADD /
//                 DELETE / GRID SLICE (count popup), playhead, pad-selected slice, zoom (selector), overview touch pans
//                 the zoom box; knobs SLICE No. / POSITION / START / END / AREA (docs/SET_SLICE.md).
// BACK (button or the back icon): LFO -> TRACK MENU > LFO; SET SLICE / SET SCALE -> the PLAYBACK full page (stock).
// Popups: selector turns the cursor, press sets and closes, BACK closes (stock: rows not touchable).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../VoiceTree.h"
#include "../SliceGrid.h"
#include "../SampleEdit.h"               // [zeroall] ZERO SNAP on SET SLICE
#include "SampleTools.h"
#include "../PadCore.h"
#include "../mod/ModDest.h"
#include "../mod/ModUi.h"                 // [midiguides] MIDI slot names
#include "TrackShared.h"
#include "PbDetail.h"                      // [setslice] the zoom view (pbd::View)
#include "../TrackType.h"                 // [miditracks]
#include "../midi/GuideLib.h"             // [drumguides] drum maps for the DRUM MAP page
#include "../midi/MidiTrack.h"            // [miditracks] note names
#include "../FxAnim.h"                    // [lfoanim] the TRACK MENU animation's rate / load freeze
#include "../chords/ChordBank.h"          // [chords] SET SCALE > PADS = CHORDS
#include "../PadOctave.h"                 // [padoct] the pads are named as they play
#include "../MasterKey.h"                 // [masterkey] SET SCALE knob 4 = MASTER KEY FOLLOW / OFF
#include "../GlobalKeyTree.h"             // [globalkey] knob 4 = FOLLOW KEY, SHIFT: its MODE (GLOBAL KEY on)
extern "C" {
#include "../../../src/songpages.h"
#include "../../../src/pbdetail.h"
#include "../../../src/utility.h"
}

namespace songui
{
// a list popup's rows (owned strings + section flags)
struct List
{
    juce::StringArray rows;
    std::vector<unsigned char> header;
    std::vector<int> value;                      // what each selectable row stands for
    std::vector<const char*> ptrs;
    song_popup_t pop {};
    bool open = false;
    void clear() { rows.clear(); header.clear(); value.clear(); }
    void add (const juce::String& s, bool hdr, int v) { rows.add (s); header.push_back (hdr ? 1 : 0); value.push_back (v); }
    void show (const char* title, int y0, int visible, int currentValue)
    {
        ptrs.clear();
        for (auto& r : rows) ptrs.push_back (r.toRawUTF8());
        pop = {};
        pop.title = title; pop.n = rows.size(); pop.rows = ptrs.data(); pop.header = header.data();
        pop.y0 = y0; pop.visible = juce::jmin (visible, rows.size());
        pop.cursor = 0;
        for (int i = 0; i < rows.size(); ++i) if (! header[(size_t) i] && value[(size_t) i] == currentValue) { pop.cursor = i; pop.value1 = i + 1; break; }   // [ui] value1
        scroll();
        open = true;
    }
    void scroll()
    {
        if (pop.cursor < pop.top) pop.top = pop.cursor;
        if (pop.cursor >= pop.top + pop.visible) pop.top = pop.cursor - pop.visible + 1;
        if (pop.cursor > 0 && header[(size_t) pop.cursor - 1] && pop.top == pop.cursor) --pop.top;   // keep its section in view
        pop.top = juce::jlimit (0, juce::jmax (0, pop.n - pop.visible), pop.top);
    }
    void move (int d)                            // over selectable rows only
    {
        int c = pop.cursor;
        for (int k = 0; k < std::abs (d); ++k)
        {
            int n = c;
            do n += d > 0 ? 1 : -1; while (n >= 0 && n < pop.n && header[(size_t) n]);
            if (n < 0 || n >= pop.n) break;
            c = n;
        }
        pop.cursor = c;
        scroll();
    }
    int selected() const { return value[(size_t) pop.cursor]; }
};
inline const char* shapeShown (int i) { static const char* n[7] = { "SINE", "TRIANGLE", "SAW", "SQUARE", "PULSE25", "PULSE12", "RANDOM" }; return n[juce::jlimit (0, 6, i)]; }
inline const char* shapePic (int i) { static const char* n[7] = { "p5571_sine", "p5572_triangle", "p5573_saw", "p5574_square", "p5575_pulse25", "p5576_pulse12", "p5577_random" }; return n[juce::jlimit (0, 6, i)]; }
}

// ======================================================================================================== LFO full page
class LfoFullPage final : public Page
{
public:
    bool popupOpen() const override { return list.open || setOpen; }  // [uitweaks] a popup: no header BPM box (Shell)
    LfoFullPage (AppContext& c, Page& lfoDock) : Page (c), dock (lfoDock) {}
    const char* title() const override { return "TRACK MENU > LFO full page"; }

    void enter() override { dock.enter(); list.open = false; setOpen = false; sig = 0; lm.head = 0; watched = -1; lastPh = -1.0f;
                            fromDock = app.openLfoDest != 0; if (fromDock) { openDest (app.openLfoDest); app.openLfoDest = 0; } }   // [fix163]
    void treeEdited() override { dock.treeEdited(); repaintAll(); }                  // [pushpage]
    void leave() override { dock.leave(); if (! sp16_offscreen) app.engine.releaseLfo (Engine::kLfoOwnerPage); watched = -1; lm.head = 0; }   // [lfoanim] only our own watch
    unsigned animFrames = 0;                                 // [lfoanim] graph repaints (log / tests)
    int animHead() const { return lm.head; }                 // [lfoanim] tests: the playhead column + 1, 0 = still
    const lfofull_model_t& model() const { return lm; }      // [lfoanim] tests
    unsigned graphPaints = 0, fullPaints = 0;                // [lfoanim] which paint path ran (tests / log)

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        // [lfoanim] what this frame must draw, from the clip REGION (the GPU path hands the union of the frame's damage
        // rects; its bounding box spans the gaps): nothing dirty outside the graph box = the graph alone (the animation's
        // frames, ~0.03 ms on the Mac vs 1.85 ms for the page); the dock page under us only when its strip (y 391..479) is
        // dirty - everything else of it is covered by lfofull_walk (y 0..390), and it was over half of every full walk
        // (unit log 2026-12-21: ~8 ms a frame on the LFO page while header / other repaints joined the graph's).
        const juce::Rectangle<int> box (LFOG_BOX_X, LFOG_BOX_Y, LFOG_BOX_W, LFOG_BOX_H);
        const bool outside = g.clipRegionIntersects ({ 0, 0, SCREEN_W, LFOG_BOX_Y }) || g.clipRegionIntersects ({ 0, box.getBottom(), SCREEN_W, SCREEN_H - box.getBottom() })
                          || g.clipRegionIntersects ({ 0, LFOG_BOX_Y, LFOG_BOX_X, LFOG_BOX_H }) || g.clipRegionIntersects ({ box.getRight(), LFOG_BOX_Y, SCREEN_W - box.getRight(), LFOG_BOX_H });
        if (lm.home != nullptr && ! outside && ! list.open && ! setOpen)
        { ++graphPaints; r.run (g, [this] (emit_fn e, void* c) { lfofull_walk_graph (&lm, e, c); }); return; }
        ++fullPaints;
        build();
        if (g.clipRegionIntersects ({ 0, 391, SCREEN_W, SCREEN_H - 391 })) dock.paint (r, g);   // the LFO dock (y 391..479)
        r.run (g, [this] (emit_fn e, void* c)
        {
            lfofull_walk (&lm, e, c);
            if (list.open) song_popup_walk (&list.pop, e, c);
            if (setOpen)
            {
                const char* lab[2] = { "Mode", "Trigger On" };
                juce::String v0 = setValue (0), v1 = setValue (1);
                const char* val[2] = { v0.toRawUTF8(), v1.toRawUTF8() };
                utility_popup_walk ("SETTING", lab, val, 2, setCursor, setEditing ? 1 : 0, e, c);
            }
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return ! std::strcmp (n, "selector") || ! std::strcmp (n, "back");
        if (! std::strcmp (n, "back"))
        {
            if (list.open || setOpen) { list.open = false; setOpen = false; if (dockDone()) return true; repaintAll(); return true; }
            app.go (PageId::TmLfo);
            return true;
        }
        if (! std::strcmp (n, "selector"))
        {
            if (list.open) { choose(); return true; }
            if (setOpen)
            {
                if (setEditing) commitSetting();
                else editVal = setCursor == 0 ? (lfo().getProperty ("triggerMode", "Trigger").toString() == "Free")
                                              : (lfo().getProperty ("triggerOn", "Full").toString() == "FullAndHalf");
                setEditing = ! setEditing; repaintAll(); return true;
            }
            return true;
        }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (const int d = ps.enc_delta[6])
        {
            if (list.open) { list.move (d); repaintAll(); }
            else if (setOpen)
            {
                if (setEditing) editVal = d > 0 ? 1 : 0;                                // two choices each
                else setCursor = juce::jlimit (0, 1, setCursor + (d > 0 ? 1 : -1));
                repaintAll();
            }
        }
        if (list.open || setOpen) return;                    // stock: the popup has the controls
        panel_state_t k = ps;
        k.enc_delta[6] = 0;
        dock.encoders (k);
    }

    // ours walks back, DESTINATION, SHAPE, SETTING, SYNC (songpages.c lfofull_button_at boxes), push = a tap; the
    // DESTINATION / SHAPE lists and the SETTING popup keep the selector
    bool focusList (focus::List& l) override
    {
        if (list.open || setOpen) return false;
        l.shiftWalks = true;                                 // [fix163] SHIFT + push on DESTINATION = SHIFT + tap (DEST 2)
        l.add (18, 36, 71, 50, 0);
        for (int i = 0; i < 4; ++i) l.add (18, 108 + 70 * i, 112, 64, i + 1);
        return true;
    }

    TouchTarget touchTarget (int x, int y) override
    {
        if (list.open) return {};
        if (setOpen) return buttonIf ([&] (juce::Rectangle<int>& r, float&, juce::Rectangle<int>&)
                            { if (! utility_popup_close_at (x, y)) return false; r = hitRect(); return true; });
        return buttonIf ([&] (juce::Rectangle<int>& r, float&, juce::Rectangle<int>&)
        {
            if (lfofull_button_at (x, y) == 0 && ! pbdetail_hit_back (x, y)) return false;
            r = hitRect(); return true;
        });
    }

    bool touch (int x, int y) override
    {
        if (list.open) return true;                          // stock: list rows are not touchable
        if (setOpen) { if (utility_popup_close_at (x, y)) { setOpen = false; setEditing = false; repaintAll(); } return true; }
        if (pbdetail_hit_back (x, y)) { app.go (PageId::TmLfo); return true; }
        auto* p = app.project;
        if (p == nullptr) return false;
        const int t = app.model.selected;
        const auto v = vtree::build (*p, t);
        if (const int w = tracks::lfoDestTap (app, x, y)) { openDest (w); return true; }   // [fix163] the dock's cells
        switch (lfofull_button_at (x, y))
        {
            case 1: openDest (app.held ("shift") ? 2 : 1); return true;       // [fix163] SHIFT + tap = DEST 2 (1.63)
            case 2:
                list.clear();
                for (int i = 0; i < 7; ++i) list.add (songui::shapeShown (i), false, i);
                list.show ("SHAPE", 122, 7, v.lfoShape);
                listKind = 2; repaintAll(); return true;
            case 3: setOpen = true; setEditing = false; setCursor = 0; repaintAll(); return true;
            case 4:
                vtree::set (*p, t, "LfoData", "sync", ! v.lfoSync);
                app.engine.trackChanged (t);
                logLine (juce::String ("LFO SYNC ") + (! v.lfoSync ? "ON" : "OFF"));
                dock.enter();                                // the dock shows SPEED as a note value now
                repaintAll(); return true;
            default: return false;
        }
    }

    void tick() override
    {
        dock.tick();
        if (const auto s = signature(); s != sig) { sig = s; repaintAll(); }
        animTick();
    }

private:
    // [lfoanim] the big LFO picture follows the track's LFO, as the TRACK MENU's LFO tile does (FxAnim.h rules): ANIMATED
    // FX ICONS on, the transport runs or the track sounded within 0.5 s, at most fxanim's 20 frames a second, frozen
    // (last frame kept) while the CPU meter >= its 70 %; else stock's still picture. Source = the engine's own phase of
    // the track's LFO (Voice Lfo, published for the watched track with the tile's value): SYNC / FREE / TRIGGER, retrigger
    // and PHASE are in it. The picture shows 4 cycles: the head walks them, one per LFO cycle, at
    // x = (cycle + phase - the picture's PHASE) / 4, so it sits on the drawn curve where the wave is now. A bypassed LFO
    // stays still (the tile shows no trace then). UI thread only; each frame repaints the graph box alone.
    void animTick()
    {
        if (sp16_offscreen) return;                                      // [pushpage]
        const auto& d = fxanim::driver();
        const bool on = app.settings.animFxIcons && ! lfoBypass && ! list.open && ! setOpen && app.project != nullptr;
        if (! on) { animStop(); return; }
        const double now = app.nowSec();
        if (now - lastFrame < 1.0 / d.hz) return;
        lastFrame = now;
        if (d.lastLoad >= d.loadFreeze) return;                          // frozen: the last frame stays
        const int t = app.model.selected & 15;
        // [lfoanim] the LFO watch, owner-aware (Engine::watchLfo / releaseLfo): the TRACK MENU tile's driver ticks after us and
        // released the watch on its way out (we entered from the tile while playing); our track then stayed "watched" here,
        // the phase never moved again (unit 2026-12-21). Now each frame checks the engine really watches our track.
        if (t != watched || app.engine.lfoWatched() != t) { app.engine.watchLfo (t, Engine::kLfoOwnerPage); watched = t; lastPh = -1.0f; cyc = 0; return; }   // the next frame has its phase
        float pk[2]; app.engine.takeTrackPeaks (t, pk[0], pk[1]);
        if (juce::jmax (pk[0], pk[1]) > 1.0e-4f) lastSound = now;
        if (! (app.engine.isPlaying() || now - lastSound < 0.5)) { animStop(); return; }   // still while stopped (user 2026-12-21)
        const float ph = app.engine.lfoShownPhase();
        if (ph < 0.0f) return;
        // a new cycle - or a TRIGGER restart (the phase fell back to PHASE OFFSET) - walks on to the next of the 4 drawn
        // cycles: with restarts faster than a cycle (PULSE25 SPEED 22, a step every 16th) the head used to shuttle in the
        // first few pixels of one cycle and looked frozen; now each restart starts a fresh pass, the trail shows the last
        if (lastPh >= 0.0f && ph < lastPh - 1.0e-4f) cyc = (cyc + 1) & 3;
        lastPh = ph;
        double f = ph - lmPhase; f -= std::floor (f);
        const int x = juce::jlimit (0, LFOG_W - 1, (int) ((cyc + f) * LFOG_W / 4.0));
        if (x + 1 == lm.head) return;
        lm.head = x + 1;
        repaint ({ LFOG_BOX_X, LFOG_BOX_Y, LFOG_BOX_W, LFOG_BOX_H });
        ++animFrames;
    }
    void animStop() { if (lm.head != 0) { lm.head = 0; repaint ({ LFOG_BOX_X, LFOG_BOX_Y, LFOG_BOX_W, LFOG_BOX_H }); } }
    int watched = -1, cyc = 0;
    float lastPh = -1.0f;
    double lastFrame = 0.0, lastSound = -10.0, lmPhase = 0.0;
    bool lfoBypass = false;

    Page& dock;
    lfofull_model_t lm {};
    songui::List list;
    int listKind = 0;                                       // 1 DESTINATION, 2 SHAPE, [fix163] 3 DEST 2
    bool fromDock = false;                                  // [fix163] opened by a tap on the TRACK MENU's LFO dock: back there after
    bool dockDone() { if (! fromDock) return false; fromDock = false; app.go (PageId::TmLfo); return true; }
    bool setOpen = false, setEditing = false;
    int setCursor = 0, editVal = 0;
    juce::int64 sig = 0;

    static juce::Rectangle<int> hitRect() { return { sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }; }
    juce::ValueTree lfo() { return tracks::track (app, app.model.selected).getChildWithName ("LfoData"); }

    // what the graph and the boxes show: repaint when any of it changes (knobs, other pages, project load)
    juce::int64 signature()
    {
        auto n = lfo();
        if (! n.isValid()) return 1;
        juce::int64 h = app.model.selected;
        for (auto* prop : { "depth", "phaseOffset", "destination", "randStartNum" }) h = h * 131 + (int) n.getProperty (prop, 0);
        h = h * 131 + juce::String (n.getProperty ("type").toString()).hashCode();
        h = h * 131 + ((bool) n.getProperty ("sync", false) ? 1 : 0);
        return h;
    }

    juce::String setValue (int row)
    {
        auto n = lfo();
        if (setEditing && row == setCursor) return row == 0 ? (editVal ? "Free" : "Trigger") : (editVal ? "Full & Half" : "Full");
        if (row == 0) return n.getProperty ("triggerMode", "Trigger").toString() == "Free" ? "Free" : "Trigger";
        return n.getProperty ("triggerOn", "Full").toString() == "FullAndHalf" ? "Full & Half" : "Full";
    }
    void commitSetting()
    {
        auto n = lfo();
        if (! n.isValid()) return;
        if (setCursor == 0) n.setProperty ("triggerMode", editVal ? "Free" : "Trigger", nullptr);
        else n.setProperty ("triggerOn", editVal ? "FullAndHalf" : "Full", nullptr);   // stored; our engine has no half-step retrigger (UNVERIFIED meaning)
        app.engine.trackChanged (app.model.selected);
        logLine ("LFO SETTING " + juce::String (setCursor == 0 ? "Mode " : "Trigger On ") + setValue (setCursor));
    }

    void openDest (int which)                                // 1 DESTINATION, 2 = DEST 2 ([fix163], the title says which)
    {
        if (app.project == nullptr) return;
        const auto v = vtree::build (*app.project, app.model.selected);
        list.clear();
        int ids[mod::kMaxDests];
        const int n = mod::destList (app.project != nullptr ? modui::listFor (*app.project, app.model.selected, 0) : 0, ids, mod::kMaxDests);   // [midiguides]
        juce::String section = "-";
        list.add ("", true, -1);                             // stock: an empty section row above NONE
        for (int i = 0; i < n; ++i)
        {
            juce::String name (modui::midiName (app.project, app.model.selected, ids[i], true)), sec;   // [midiguides] guide names
            if (name.contains (" > ")) { sec = name.upToFirstOccurrenceOf (" > ", false, false); name = name.fromFirstOccurrenceOf (" > ", false, false); }
            if (sec.isNotEmpty() && sec != section) { list.add (sec, true, -1); section = sec; }
            list.add (name, false, ids[i]);
        }
        list.show (which == 2 ? "DEST 2" : "DESTINATION", 24, 14, which == 2 ? v.mod.dest2 : v.lfoDest);
        listKind = which == 2 ? 3 : 1;
        repaintAll();
    }

    void choose()
    {
        auto* p = app.project;
        list.open = false;
        if (p != nullptr && list.pop.cursor >= 0 && ! list.header[(size_t) list.pop.cursor])
        {
            const int t = app.model.selected, v = list.selected();
            if (listKind == 1) { vtree::set (*p, t, "LfoData", "destination", v); logLine ("LFO DESTINATION " + juce::String (v)); }
            else if (listKind == 3) { modui::setLfo (*p, t, "destination2", v); logLine ("LFO DEST 2 " + juce::String (v)); }   // [fix163]
            else { vtree::set (*p, t, "LfoData", "type", juce::String (vtree::lfoShapeName (v))); logLine (juce::String ("LFO SHAPE ") + songui::shapeShown (v)); }
            app.engine.trackChanged (t);
            dock.enter();
        }
        if (dockDone()) return;                              // [fix163]
        repaintAll();
    }

    // the boxes and the graph: 4 cycles of the shape, depth / 63 (-64 = full, inverted), shifted by PHASE OFFSET
    // (stock emulator: 87 and 70 match offset / 100 of a cycle; UNVERIFIED for other values)
    void build()
    {
        lm.home = &app.model;
        auto* p = app.project;
        if (p == nullptr) return;
        const int t = app.model.selected;
        const auto v = vtree::build (*p, t);
        static const struct { int id; const char* pic; } dp[] = {
            { 10, "p5543_pitch" }, { 11, "p5549_start" }, { 12, "p5536_loopstart" }, { 13, "p5535_length" },
            { 20, "p5550_velocity" }, { 21, "p5531_attack" }, { 22, "p5534_hold" }, { 23, "p5544_release" },
            { 30, "p5551_volume" }, { 31, "p5542_pan" }, { 32, "p5547_sendamount" } };
        lm.dest_pic = nullptr;
        for (auto& d : dp) if (d.id == v.lfoDest) lm.dest_pic = d.pic;
        {
            juce::String nm (modui::midiName (p, t, v.lfoDest, true));     // [midiguides]
            if (nm.contains (" > ")) nm = nm.fromFirstOccurrenceOf (" > ", false, false);
            std::snprintf (lm.dest_text, sizeof lm.dest_text, "%s", nm.toRawUTF8());
        }
        lm.shape_pic = songui::shapePic (v.lfoShape);
        lm.sync = v.lfoSync ? 1 : 0;
        const float amp = v.lfoDepth >= 0 ? juce::jmin (1.0f, v.lfoDepth / 63.0f) : -juce::jmin (1.0f, -v.lfoDepth / 64.0f);
        const double ph = v.lfoPhase / 100.0;
        lmPhase = ph; lfoBypass = v.lfoBypass;                          // [lfoanim]
        juce::Random rnd ((juce::int64) v.lfoSeed + 1);
        float randVal[64];
        for (auto& r : randVal) r = rnd.nextFloat() * 2.0f - 1.0f;
        for (int x = 0; x < LFOG_W; ++x)
        {
            const double c = 4.0 * x / LFOG_W + ph, f = c - std::floor (c);
            float y = 0.0f;
            switch (v.lfoShape)
            {
                case 0: y = (float) std::sin (2.0 * juce::MathConstants<double>::pi * f); break;
                case 1: y = (float) (f < 0.25 ? 4 * f : f < 0.75 ? 2 - 4 * f : 4 * f - 4); break;
                case 2: y = (float) (2 * f - 1); break;                                   // UNVERIFIED: rising vs falling saw
                case 3: y = f < 0.5 ? 1.0f : -1.0f; break;
                case 4: y = f < 0.25 ? 1.0f : -1.0f; break;
                case 5: y = f < 0.125 ? 1.0f : -1.0f; break;
                default: y = randVal[((int) std::floor (c * 16.0)) & 63]; break;           // 16 steps a cycle (stock look)
            }
            lm.wave[x] = juce::jlimit (-1.0f, 1.0f, y * amp);
        }
    }
};

// ======================================================================================================== SET SCALE
class SetScalePage final : public Page
{
public:
    bool popupOpen() const override { return list.open; }  // [uitweaks] a popup: no header BPM box (Shell)
    using Page::Page;
    const char* title() const override { return midi ? "TRACK MENU > SET SCALE" : "PLAYBACK > SET SCALE"; }
    void treeEdited() override { if (! list.open) refresh(); repaintAll(); }   // [pushpage]
    void enter() override { list.open = false; padsList = false; selCell = 24; midi = isMidi(); refresh(); }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        refresh();
        r.run (g, [this] (emit_fn e, void* c)
        {
            e (c, &blackDock);
            setscale_walk (&sm, e, c);
            trackmenu_walk_dock (knob, nullptr, e, c);   // [tidy2] stock: no dock tab on SET SCALE (song_setscale.png, mt_setscale.png)
            if (! sm.drum && ! sm.chords_mode) arrows (e, c);   // [chords]
            else if (sm.drum) drumLabels (e, c);
            if (sm.chords_mode) walkChordPanel (e, c);                   // [chords] the panel + dock labels                                     // [midiimport] DRUM MAP dock labels
            if (knob[3].value[0] && gkOn())                              // [globalkey] knob 4 label: FOLLOW KEY / SHIFT: MODE
            {
                draw_op_t o {}; o.kind = OP_TEXT; o.text = app.held ("shift") ? "KEY MODE" : "FOLLOW KEY"; o.x = 426; o.y = 425; o.w = 87; o.h = 14;
                o.align = 1; o.size = 13; o.xscale = 90; o.argb = 0xff5a6973u; e (c, &o);
            }
            else if (knob[3].value[0]) setscale_walk_follow (e, c);      // [masterkey] knob 4 label
            if (list.open) song_popup_walk (&list.pop, e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return ! std::strcmp (n, "selector") || ! std::strcmp (n, "back");
        if (! std::strcmp (n, "back")) { if (list.open) { list.open = false; repaintAll(); return true; } back(); return true; }
        if (! std::strcmp (n, "selector")) { if (list.open) choose(); return true; }
        return false;                                         // [tidy4] stock (emulator 2026-11-27): HOME leaves SET SCALE
    }

    void encoders (const panel_state_t& ps) override
    {
        auto ss = node ("ScaleSetting");
        if (const int d = ps.enc_delta[6]; d != 0 && ! list.open && drum())   // [midiimport] DRUM MAP: the selected pad
        {
            drumSel = juce::jlimit (0, 15, drumSel + (d > 0 ? 1 : -1)); repaintAll(); return;
        }
        if (const int d = ps.enc_delta[6])
        {
            if (list.open) list.move (d);
            else selCell = juce::jlimit (0, 51, selCell + (d > 0 ? 1 : -1) * std::abs (d));   // stock: the white note
            repaintAll();
        }
        if (list.open || ! ss.isValid()) return;
        if (midi && drum()) { drumKnobs (ps, ss); return; }  // [midiimport]
        if (const int d = ps.enc_delta[3]; d != 0 && gkOn())              // [globalkey] knob 4: FOLLOW KEY; SHIFT: DEFAULT / FIT / TRANSPOSE
        {
            auto td = tracks::track (app, app.model.selected);
            if (app.held ("shift")) gkey::setTrackMode (td, juce::jlimit (-1, 1, gkey::trackModeRaw (td) + (d > 0 ? 1 : -1)));
            else gkey::setFollow (td, d > 0);
            gkey::publish (app.project->tree, app.engine.globalKey());
            logLine (juce::String ("SET SCALE GLOBAL KEY: FOLLOW ") + (gkey::follows (td) ? "ON" : "OFF") + ", MODE " + juce::String (gkey::trackModeRaw (td)));
            followKnob(); repaintAll();
        }
        else if (const int d = ps.enc_delta[3]; d != 0 && feat::on (feat::FollowKey) && masterKey().on())   // [masterkey] knob 4: follow the master key [package]
        {
            auto td = tracks::track (app, app.model.selected);
            const bool on = d > 0;
            if (on != follows() || ! td.getChildWithName ("ScaleSetting").hasProperty ("keyFollow"))
            {
                td.getChildWithName ("ScaleSetting").setProperty ("keyFollow", on ? 1 : 0, nullptr);
                if (on && ! gkey::isOn (app.project->tree)) mkey::applyTrack (td, masterKey(), false);   // [globalkey] on: WRITTEN stays
                logLine (juce::String ("SET SCALE MASTER KEY ") + (on ? "FOLLOW" : "OFF")); repaintAll();
            }
        }
        if (midi && chordMode()) { chordKnobs (ps, ss); return; }   // [chords]
        if (midi) { midiKnobs (ps, ss); return; }             // [miditracks]
        if (const int d = ps.enc_delta[0])                    // AREA: the window by one row of 4 (emulator: -2 = 8 down)
        {
            const int w = juce::jlimit (-24, 12, (int) ss.getProperty ("windowOffset", 0) + 4 * (d > 0 ? 1 : -1));
            ss.setProperty ("windowOffset", w, nullptr);
            logLine ("SET SCALE AREA " + juce::String (w)); repaintAll();
        }
        if (const int d = ps.enc_delta[1]) timeStretch (d);
        if (const int d = ps.enc_delta[2])                    // KEY SHIFT: stock -24 .. +24 ([masterkey] emulator 2026-11-26)
        {
            const int k = juce::jlimit (-24, 24, (int) ss.getProperty ("keyShift", 0) + (d > 0 ? 1 : -1));
            ss.setProperty ("keyShift", k, nullptr);
            logLine ("SET SCALE KEY SHIFT " + juce::String (k)); repaintAll();
        }
    }

    TouchTarget touchTarget (int x, int y) override
    {
        if (list.open) return {};
        return buttonIf ([&] (juce::Rectangle<int>& r, float&, juce::Rectangle<int>&)
        {
            const int b = setscale_button_at (x, y);
            if (! (b == 1 || (b == 2 && drum()) || (padsSel() && b == padsBtn())) && ! pbdetail_hit_back (x, y)) return false;   // [chords]
            r = { sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }; return true;
        });
    }
    bool touch (int x, int y) override
    {
        if (list.open) return true;
        if (pbdetail_hit_back (x, y)) { back(); return true; }
        if (padsSel() && setscale_button_at (x, y) == padsBtn()) { openPadsList(); return true; }   // [chords] PADS
        if (setscale_button_at (x, y) == 1 && chordMode()) { app.go (PageId::Chords); return true; }  // [chords] CHORDS box
        if (chordMode() && setscale_pad_at (x, y) >= 0) return true;                                  // [chords] pads: names only
        if (setscale_button_at (x, y) == 2 && drum()) { openMapList(); return true; }   // [drumguides]
        if (setscale_button_at (x, y) == 1)
        {
            mapList = false; padsList = false;
            list.clear();
            for (int i = 0; i < 22; ++i) list.add (pads::scaleShown (i), false, i);
            if (midi) list.add ("DRUM MAP", false, kDrumRow);           // [midiimport] ours: pads = fixed drum notes
            listTrack = app.model.selected; list.show ("SELECT SCALE", 24, 14, drum() ? kDrumRow : scaleIdx());
            repaintAll();
            return true;
        }
        if (const int pd = setscale_pad_at (x, y); pd >= 0 && drum())   // [midiimport] DRUM MAP: edit that pad
        {
            drumSel = pd; repaintAll(); return true;
        }
        if (const int pd = setscale_pad_at (x, y); pd >= 0)    // ours: select that note (stock: UNVERIFIED)
        {
            selCell = juce::jlimit (0, 51, 24 + window() + pd);
            repaintAll(); return true;
        }
        return false;
    }

private:
    // [chords] PADS = NOTES / CHORDS (user 2026-12-14: "one or the other"): a drop-down in the slot under SCALE (under
    // DRUM MAP's MAP: slot 2); CHORDS turns the first box into CHORDS (opens the CHORDS page), hides the scale map and
    // names the pads by chord. The SCALE pads play the chords (PadModes, chords::Bank).
    bool padsSel() { return midi && feat::on (feat::Chords); }
    bool chordMode() { return padsSel() && chords::Bank::padChords (tracks::track (app, app.model.selected)); }
    int padsBtn() { return ! chordMode() && midi && (int) node ("ScaleSetting").getProperty ("sp16DrumOn", 0) == 1 ? 3 : 2; }
    bool padsList = false;
    int listTrack = -1;                                       // [bugfix] the track the open list was made for
    bool listStale()                                          // [bugfix] TRACK + pad with a list open: close it (its rows
    {                                                         // belong to the old track, e.g. DRUM MAP = row 22 on MIDI only)
        if (! list.open) { listTrack = app.model.selected; return false; }
        if (listTrack == app.model.selected) return false;
        list.open = false; padsList = false; mapList = false; listTrack = app.model.selected;
        return true;
    }
    juce::String chordsValue;
    void openPadsList()
    {
        list.clear();
        list.add ("NOTES (THE SCALE)", false, 0);
        list.add ("CHORDS", false, 1);
        padsList = true; mapList = false;
        listTrack = app.model.selected; list.show ("PADS", (SCREEN_H - (43 + 2 * 28)) / 2, 2, chordMode() ? 1 : 0);   // two rows: centred on the screen
        repaintAll();
    }
    // [chords] CHORDS dock: 1 SET (the sets, then the progressions), 2 INVERSION, 3 ROOT NOTE (the key without a MASTER
    // KEY), 4 MASTER KEY follow (as NOTES), 5 SPREAD, 6 OCTAVE
    void chordKnobs (const panel_state_t& ps, juce::ValueTree ss)
    {
        auto td = tracks::track (app, app.model.selected);
        auto& b = chords::bank (app.model.selected);
        b.refresh (td, masterKey());
        bool any = false;
        if (const int d = ps.enc_delta[0])
        {   // one list: sets 0..kNumSets-1, then progressions; a file counts as the first set
            const int n = chords::kNumSets + chords::kNumProgs;
            int cur = b.st.kind == chords::Bank::ProgK ? chords::kNumSets + b.st.index : b.st.kind == chords::Bank::SetK ? b.st.index : 0;
            cur = juce::jlimit (0, n - 1, cur + (d > 0 ? 1 : -1));
            if (cur < chords::kNumSets) { b.st.kind = chords::Bank::SetK; b.st.index = cur; }
            else { b.st.kind = chords::Bank::ProgK; b.st.index = cur - chords::kNumSets; }
            any = true;
        }
        if (const int d = ps.enc_delta[1]) { b.st.inv = juce::jlimit (0, 7, b.st.inv + (d > 0 ? 1 : -1)); any = true; }
        if (const int d = ps.enc_delta[4]) { b.st.spread = juce::jlimit (0, 2, b.st.spread + (d > 0 ? 1 : -1)); any = true; }
        if (const int d = ps.enc_delta[5]) { b.st.oct = juce::jlimit (-2, 2, b.st.oct + (d > 0 ? 1 : -1)); any = true; }
        if (any) { b.prev = chords::Notes(); b.playing = -1; b.save (td); repaintAll(); }
        panel_state_t only = {};                              // ROOT NOTE: as NOTES
        only.enc_delta[2] = ps.enc_delta[2];
        if (only.enc_delta[2] != 0) midiKnobs (only, ss);
    }
    // the panel where the scale map sits in NOTES: the key, the last chord played (name, numeral, its notes on two octaves)
    void walkChordPanel (emit_fn e, void* c)
    {
        auto fillr = [&] (int x, int y, int w, int h, uint32_t a) { draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = a; e (c, &o); };
        auto txt = [&] (const juce::String& s, int x, int base, int w, int size, uint32_t a, int align)
        {
            draw_op_t o {}; o.kind = OP_TEXT; o.text = s.toRawUTF8(); o.x = x; o.y = base; o.w = w; o.h = size + 4; o.size = size; o.xscale = 90;
            o.argb = a; o.align = align; o.ellipsis = 1; o.clip_y = base - size; e (c, &o);
        };
        auto& b = chords::bank (app.model.selected);
        const int X = 144, Y = 108, W = 182, H = 278;
        fillr (X, Y, W, H, 0xff2a2f33u); fillr (X + 1, Y + 1, W - 2, H - 2, 0xff0b0c0du);
        const auto m = masterKey();
        mkey::Key shown { b.key.root, b.key.minor };
        char cam[8]; mkey::camelotCode (shown, cam, sizeof cam);
        txt (m.on() ? (b.key.minor != m.minor ? "KEY (RELATIVE)" : "KEY (MASTER KEY)") : "KEY (ROOT NOTE)", X, Y + 20, W, 11, 0xff5a6973u, 1);
        txt (juce::String (cam) + "  " + chords::noteName (b.key.root, chords::flatKey (b.key.root, b.key.minor)) + (b.key.minor ? " MINOR" : " MAJOR"),
             X, Y + 42, W, 15, 0xffd8dde2u, 1);
        fillr (X + 14, Y + 56, W - 28, 1, 0xff2a2f33u);
        const bool have = b.playing >= 0 && b.playing < 16 && ! b.pads[b.playing].empty() && b.prev.n > 0;
        if (have)
        {
            char nm[24], ro[16];
            chords::nameIn (b.pads[b.playing], b.key, nm, 24); chords::roman (b.pads[b.playing], b.key, ro, 16);
            txt (nm, X, Y + 118, W, 34, 0xffffffffu, 1);
            txt (ro, X, Y + 146, W, 15, 0xff8b9aa6u, 1);
            juce::String ns;
            for (int q = 0; q < b.prev.n && q < 7; ++q) ns << (q ? " " : "") << chords::noteName (b.prev.k[q], chords::flatKey (b.key.root, b.key.minor));
            txt (ns, X, Y + 170, W, 12, 0xffffb070u, 1);
        }
        else
        {
            txt ("PLAY A PAD", X, Y + 112, W, 18, 0xff4a535au, 1);
            txt ("SCALE pad mode", X, Y + 134, W, 11, 0xff3a4248u, 1);
        }
        // two octaves from the lowest note's C (or C3), the chord's notes lit in the track colour
        const int lowC = have ? (b.prev.k[0] / 12) * 12 : 48;
        const int kx = X + 10, ky = Y + 196, kw = (W - 20) / 14, kh = 66;
        auto on = [&] (int note) { if (! have) return false; for (int q = 0; q < b.prev.n; ++q) if (b.prev.k[q] == note) return true; return false; };
        static const int whiteSemis[7] = { 0, 2, 4, 5, 7, 9, 11 };
        const uint32_t lit = 0xffe0453au;
        for (int w = 0; w < 14; ++w)
        {
            const int note = lowC + 12 * (w / 7) + whiteSemis[w % 7];
            fillr (kx + w * kw, ky, kw - 1, kh, on (note) ? lit : 0xffd5d8dcu);
        }
        static const int blackAfter[5] = { 0, 1, 3, 4, 5 }, blackSemis[5] = { 1, 3, 6, 8, 10 };
        for (int o = 0; o < 2; ++o)
            for (int k = 0; k < 5; ++k)
            {
                const int note = lowC + 12 * o + blackSemis[k];
                const int x = kx + (o * 7 + blackAfter[k] + 1) * kw - kw / 3;
                fillr (x, ky, kw * 2 / 3, kh * 6 / 10, on (note) ? lit : 0xff15181au);
            }
        txt ("C" + juce::String (lowC / 12 - 1 + octave()), kx, ky + kh + 14, 30, 10, 0xff5a6973u, 0);
        // dock labels (knob 3 ROOT NOTE and 4 MASTER KEY keep theirs)
        static const char* lb[6] = { "SET", "INVERSION", nullptr, nullptr, "SPREAD", "OCTAVE" };
        for (int i = 0; i < 6; ++i) if (lb[i] != nullptr) dock_text_label (e, c, lb[i], i, 0, 0);
    }
    void refreshChords()
    {
        auto td = tracks::track (app, app.model.selected);
        auto& b = chords::bank (app.model.selected);
        b.refresh (td, masterKey());
        chordsValue = chords::Bank::shortName (td);
        sm.chords_text = chordsValue.toRawUTF8();
        for (int k = 0; k < 16; ++k)
        {
            const auto& ch = b.pads[k];
            sm.pad_root_mark[k] = 0;
            if (ch.empty()) { sm.pad[k] = SC_DARK; sm.label[k][0] = 0; continue; }
            chords::nameIn (ch, b.key, sm.label[k], (int) sizeof sm.label[k]);
            sm.pad[k] = k == b.playing ? (unsigned char) SC_SEL : chords::role (ch, b.key) == chords::Home ? (unsigned char) SC_ROOT : (unsigned char) SC_PLAY;
        }
        for (int k = 0; k < 6; ++k) knob[k] = {};
        {
            static const char* inv[] = { "ROOT", "1ST", "2ND", "3RD", "4TH", "5TH", "6TH", "7TH" };
            static const char* spr[] = { "CLOSE", "OPEN", "DROP 2" };
            std::snprintf (knob[0].value, sizeof knob[0].value, "%s", chordsValue.substring (0, 15).toRawUTF8());
            std::snprintf (knob[1].value, sizeof knob[1].value, "%s", inv[juce::jlimit (0, 7, b.st.inv)]);
            std::snprintf (knob[4].value, sizeof knob[4].value, "%s", spr[juce::jlimit (0, 2, b.st.spread)]);
            std::snprintf (knob[5].value, sizeof knob[5].value, "%s", b.st.oct == 0 ? "0" : (b.st.oct > 0 ? juce::String ("+") + juce::String (b.st.oct) : juce::String (b.st.oct)).toRawUTF8());
        }
        knob[2].label = "p0811_parametername";                // ROOT NOTE: the chords' key without a MASTER KEY
        std::snprintf (knob[2].value, sizeof knob[2].value, "%s", miditrack::noteName (rootNote()).toRawUTF8());
        followKnob();
    }
    setscale_model_t sm {};
    knob_view_t knob[6] {};
    songui::List list;
    int selCell = 24;
    draw_op_t blackDock {};

    bool midi = false;                                        // [miditracks] a MIDI / AS-1 track: stock SetScaleMidiView
    juce::ValueTree node (const char* n)
    {
        if (midi && ! std::strcmp (n, "ScaleSetting")) n = "ScaleSettingMidi";
        return tracks::track (app, app.model.selected).getChildWithName (n);
    }
    bool isMidi() { const auto ty = ttype::of (tracks::track (app, app.model.selected)); return ttype::isMidiFamily (ty) || ttype::isPluginLike (ty); }   // [plugnotes] PLUGIN: the MIDI SET SCALE (notes, chords)

    // [miditracks] MIDI SET SCALE (stock emulator 2026-11-26, private/ref/stock_pages/mt_setscale*.png): ScaleSettingMidi
    // scaleTypeMidi / scalePosition (60 = pad 1 on the root; the window moves by a row of 4: AREA) / rootNote (ROOT NOTE
    // knob 3, C0..C9 = 0..108, one note a detent); pads are named by note, notes outside 0..119 are dark; picking a scale
    // puts the window and the white note back on the root. UNVERIFIED: the AREA limit near the ends (stock moved the
    // window up to -12 at ROOT NOTE C0; here the window keeps at least one playable note).
    int rootNote() { return (int) node ("ScaleSetting").getProperty ("rootNote", 60); }
    int octave() { return padoct::get (app, app.model.selected); }            // [padoct] the pads' OCTAVE: what they play now is what is named
    int noteAt (int sc, int off) { return rootNote() + pads::scaleSemitone (sc, off, 0, 0); }
    int clampWindow (int w)
    {
        const int sc = scaleIdx();
        auto playable = [&] (int win) { for (int k = 0; k < 16; ++k) { const int n = noteAt (sc, win + k); if (n >= 0 && n <= 119) return true; } return false; };
        w = juce::jlimit (-24, 12, w);
        while (w < 12 && ! playable (w) && noteAt (sc, w + 15) < 0) w += 4;
        while (w > -24 && ! playable (w) && noteAt (sc, w) > 119) w -= 4;
        return w;
    }
    void midiKnobs (const panel_state_t& ps, juce::ValueTree ss)
    {
        if (const int d = ps.enc_delta[0])
        {
            const int w = clampWindow (window() + 4 * (d > 0 ? 1 : -1));
            ss.setProperty ("scalePosition", 60 + w, nullptr);
            logLine ("SET SCALE (MIDI) AREA " + juce::String (w)); repaintAll();
        }
        if (const int d = ps.enc_delta[2])
        {
            const int r = juce::jlimit (0, 108, rootNote() + tracks::accel (d));
            ss.setProperty ("rootNote", r, nullptr);
            ss.setProperty ("scalePosition", 60 + clampWindow (window()), nullptr);
            logLine ("SET SCALE (MIDI) ROOT NOTE " + juce::String (r)); repaintAll();
        }
    }
    // AREA's value: stock draws an up and a down arrow (song_setscale.png / mt_setscale.png: thin arrows, 1 px shafts at
    // x 48 / 63, y 432..447, open V heads 4 px each side). [uipolish] ours were filled bold heads + 2 px shafts; now drawn
    // as stock's line arrows, crisp, both in the label grey (stock's down arrow sits on a half pixel and reads dimmer)
    static void arrows (emit_fn e, void* c)
    {
        auto px = [e, c] (int x, int y, int h) { draw_op_t o {}; o.kind = OP_FILL; o.argb = 0xffb5bec6u; o.x = x; o.y = y; o.w = 1; o.h = h; e (c, &o); };
        px (48, 432, 16);                                            // up: shaft, head at the top
        px (63, 432, 16);                                            // down: shaft, head at the bottom
        for (int r = 1; r <= 4; ++r)
        {
            px (48 - r, 432 + r, 2); px (48 + r, 432 + r, 2);
            px (63 - r, 446 - r, 2); px (63 + r, 446 - r, 2);
        }
    }
    int scaleIdx() { return pads::scaleIndex (node ("ScaleSetting").getProperty (midi ? "scaleTypeMidi" : "scaleType", "Chromatic").toString().toRawUTF8()); }
    int window()
    {
        if (midi) return juce::jlimit (-24, 12, (int) node ("ScaleSetting").getProperty ("scalePosition", 60) - 60);
        return (int) node ("ScaleSetting").getProperty ("windowOffset", 0);
    }
    void back()
    {
        if (ttype::isPluginLike (ttype::of (tracks::track (app, app.model.selected)))) { app.go (PageId::Plugin); return; }   // [padoct] opened from its NOTES panel
        if (midi) { app.go (PageId::TrackMenu); return; }        // [miditracks] stock: BACK = the MIDI hub
        app.reopenPlaybackDetail = true; app.go (PageId::TmPlayback);
    }

    void choose()
    {
        if (listStale()) { repaintAll(); return; }
        list.open = false;
        auto ss = node ("ScaleSetting");
        if (padsList)                                         // [chords] PADS: NOTES / CHORDS
        {
            padsList = false;
            chords::Bank::setPadChords (tracks::track (app, app.model.selected), list.selected() == 1);
            logLine (juce::String ("SET SCALE PADS ") + (list.selected() == 1 ? "CHORDS" : "NOTES"));
            repaintAll(); return;
        }
        if (mapList)                                          // [drumguides] the drum map list
        {
            mapList = false;
            if (ss.isValid() && drum()) loadDrumFile (ss, list.selected());
            repaintAll(); return;
        }
        if (ss.isValid() && midi && list.selected() == kDrumRow)  // [midiimport] DRUM MAP on (scaleTypeMidi untouched)
        {
            ss.setProperty ("sp16DrumOn", 1, nullptr);
            if (! ss.hasProperty ("sp16DrumMap")) { int m[16]; pads::drumDefault (m); putMap (ss, m); }
            logLine ("SET SCALE DRUM MAP on");
            repaintAll(); return;
        }
        if (ss.isValid() && midi) ss.removeProperty ("sp16DrumOn", nullptr);   // [midiimport] a scale: the map stays stored
        if (ss.isValid() && (list.selected() < 0 || list.selected() >= 22)) { logLine ("SET SCALE: row " + juce::String (list.selected()) + " is no scale"); repaintAll(); return; }   // [bugfix] kScales has 22
        if (ss.isValid())
        {
            ss.setProperty (midi ? "scaleTypeMidi" : "scaleType", juce::String (pads::kScales[list.selected()].id), nullptr);
            if (midi) { ss.setProperty ("scalePosition", 60, nullptr); selCell = 24; }   // [miditracks] stock: back on the root
            if (! gkey::isOn (app.project->tree)) mkey::applyTrack (tracks::track (app, app.model.selected), masterKey(), false);   // [masterkey] a scale now follows ([globalkey] not while on)
            gkey::publish (app.project->tree, app.engine.globalKey());                // [globalkey] a SAMPLE track's FOLLOW default
            logLine (juce::String ("SET SCALE ") + pads::kScales[list.selected()].id);
        }
        repaintAll();
    }

    void timeStretch (int d)                                  // [fix163] HOME's five choices (GRAIN as 1.63, WAVE)
    {
        const int t = app.model.selected;
        if (! tracks::stepStretch (app, t, d)) return;
        logLine (juce::String ("SET SCALE TIME STRETCH ") + tracks::stretchShown (tracks::stretchOf (*app.project, t)));
        repaintAll();
    }

    void refresh()
    {
        blackDock = {};
        blackDock.kind = OP_FILL; blackDock.w = SCREEN_W; blackDock.h = SCREEN_H; blackDock.argb = 0xff000000u;
        sm.home = &app.model;
        listStale();                                          // [bugfix] a track change closes the open list
        midi = isMidi();
        sm.midi = midi ? 1 : 0;
        sm.drum = 0; sm.scale_text = nullptr; sm.map_text = nullptr; sm.chords_text = nullptr; sm.chords_mode = 0; sm.pads_text = nullptr;   // [midiimport] [drumguides] [chords]
        if (midi) { refreshMidi(); return; }
        auto* p = app.project;
        const int t = app.model.selected;
        const int sc = scaleIdx(), w = window();
        const int key = (int) node ("ScaleSetting").getProperty ("keyShift", 0), up = 12 * octave();   // [padoct]
        static const char* pics[22] = { "p4201_cromatic", "p4202_ionian", "p4203_dorian", "p4204_phrygian", "p4205_lydian",
            "p4206_mixolydn", "p4207_aeroian", "p4208_locrian", "p4209_mpenta", "p4210_mpenta2", "p4211_wholetn",
            "p4212_diminish", "p4213_combod", "p4214_altered", "p4215_mblues", "p4216_mblues2", "p4217_ragab",
            "p4218_ragag", "p4219_ragat", "p4220_hawaiian", "p4221_ryukyu", "p4222_jpmiyako" };
        sm.scale_pic = pics[sc];
        int stretch = 0, cents = 0;
        if (p != nullptr) { stretch = tracks::stretchOf (*p, t);          // [fix163] (GRAIN / WAVE: the pads' range is OFF's)
                            cents = (int) node ("PlaybackData").getProperty ("pitchCent", 0); }
        const int n = pads::kScales[sc].n;
        auto stateOf = [&] (int cell)
        {
            const int semis = pads::scaleSemitone (sc, cell - 24, 0, key) + up;
            if (cell == selCell) return (unsigned char) SC_SEL;
            if (! pads::scaleInRange (stretch, semis, cents)) return (unsigned char) SC_DARK;
            return (unsigned char) ((((cell - 24) % n) + n) % n == 0 ? SC_ROOT : SC_PLAY);
        };
        for (int i = 0; i < 52; ++i) { sm.cell[i] = stateOf (i); sm.cell_root_mark[i] = i == 24; }
        sm.window_row = juce::jlimit (0, 9, (24 + w) / 4);
        for (int k = 0; k < 16; ++k)
        {
            const int cell = 24 + w + k;
            sm.pad[k] = cell >= 0 && cell < 52 ? stateOf (cell) : (unsigned char) SC_DARK;
            sm.pad_root_mark[k] = cell == 24;
            const int semis = pads::scaleSemitone (sc, w + k, 0, key) + up;
            std::snprintf (sm.label[k], sizeof sm.label[k], semis > 0 ? "+%d" : "%d", semis);
        }
        static const char* lab[3] = { "p0688_parametername", "p0656_parametername", "p0723_parametername" };
        for (int k = 0; k < 6; ++k) knob[k] = {};
        for (int k = 0; k < 3; ++k) knob[k].label = lab[k];
        knob[0].value[0] = 0;                                 // the up / down arrows are drawn by arrows() (no glyph in decker)
        std::snprintf (knob[1].value, sizeof knob[1].value, "%s", tracks::stretchShown (stretch));
        std::snprintf (knob[2].value, sizeof knob[2].value, key > 0 ? "+%d" : "%d", key);
        followKnob();
    }

    // [masterkey] knob 4 MASTER KEY: FOLLOW / OFF (shown only while the project has a master key: stock look otherwise)
    mkey::Key masterKey() { return app.project != nullptr ? mkey::read (app.project->tree) : mkey::Key {}; }
    bool gkOn() const { return app.project != nullptr && feat::on (feat::GlobalKey) && gkey::isOn (app.project->tree) && mkey::read (app.project->tree).on(); }
    void followKnob()
    {
        knob[3] = {};
        if (gkOn())                                                         // [globalkey] FOLLOW KEY ON / OFF; SHIFT: MODE
        {
            const auto td = tracks::track (app, app.model.selected);
            const int m = gkey::trackModeRaw (td);
            std::snprintf (knob[3].value, sizeof knob[3].value, "%s", app.held ("shift") ? (m < 0 ? "DEFAULT" : m == gkey::Transpose ? "TRANSP" : "FIT")
                                                                                        : (gkey::follows (td) ? "ON" : "OFF"));
        }
        else if (feat::on (feat::FollowKey) && masterKey().on())           // [package]
            std::snprintf (knob[3].value, sizeof knob[3].value, "%s", follows() ? "FOLLOW" : "OFF");
    }
    bool follows()                                            // this page's node (sample: ScaleSetting, MIDI: ScaleSettingMidi)
    {
        auto td = tracks::track (app, app.model.selected);
        return mkey::follows (td.getChildWithName ("ScaleSetting"), node ("ScaleSetting"), midi ? "scaleTypeMidi" : "scaleType");
    }

    // [midiimport] pad DRUM MAP (PadCore drum*): pads named by their drum (GM) or note, the selected pad white; dock
    // PAD (knob 1, or the selector, or a pad touch) / NOTE (knob 3: OFF, 0..127); labels drawn in code (no stock picture)
    static constexpr int kDrumRow = 22;
    int drumSel = 0;
    bool drum() { return midi && ! chordMode() && (int) node ("ScaleSetting").getProperty ("sp16DrumOn", 0) == 1; }   // [chords] not while the pads play chords
    void drumMap (int m[16]) { pads::drumParse (node ("ScaleSetting").getProperty ("sp16DrumMap").toString().toRawUTF8(), m); }
    static void putMap (juce::ValueTree ss, const int m[16]) { char b[96]; pads::drumFormat (m, b, (int) sizeof b); ss.setProperty ("sp16DrumMap", juce::String (b), nullptr); }
    // [drumguides] MAP button (under SCALE, DRUM MAP only) -> a drop-down list: GM (our default layout) or a drum machine's
    // map file (MIDI/Guides/<Man>/<Dev>.triggers.csv: the pencilresearch/midi "triggers" format). Choosing one loads it
    // onto the pads (pad k = the k-th sound, the rest OFF) and names the pads after the machine's sounds; NOTE edits
    // afterwards keep the names (looked up by note).
    // Stored as ScaleSetting property sp16DrumGuide (relative path; stock ignores it).
    std::vector<guide::Entry> drumFiles;
    juce::String mapText;
    bool mapList = false;                                     // the open list is the drum map list (else SELECT SCALE)
    void openMapList()
    {
        drumFiles = guide::Library::instance().drumMaps();
        list.clear();
        list.add ("GM (STANDARD)", false, 0);
        for (size_t i = 0; i < drumFiles.size(); ++i) list.add (drumFiles[i].manufacturer + " " + drumFiles[i].device, false, (int) i + 1);
        mapList = true; padsList = false;
        listTrack = app.model.selected; list.show ("SELECT DRUM MAP", 24, 14, drumFileIndex());
        repaintAll();
    }
    juce::String drumGuide() { return node ("ScaleSetting").getProperty ("sp16DrumGuide").toString(); }
    int drumFileIndex()                                       // 0 = GM, 1.. = drumFiles
    {
        const auto g = drumGuide();
        for (size_t i = 0; i < drumFiles.size(); ++i) if (drumFiles[i].rel == g) return (int) i + 1;
        return 0;
    }
    void loadDrumFile (juce::ValueTree ss, int idx)
    {
        int m[16];
        if (idx <= 0) { pads::drumDefault (m); ss.removeProperty ("sp16DrumGuide", nullptr); logLine ("SET SCALE DRUM MAP: GM"); }
        else
        {
            const auto& e = drumFiles[(size_t) idx - 1];
            const auto* dm = guide::Library::instance().drum (e.rel);
            for (int k = 0; k < 16; ++k) m[k] = dm != nullptr && k < (int) dm->sounds.size() ? dm->sounds[(size_t) k].note : pads::kDrumOff;
            ss.setProperty ("sp16DrumGuide", e.rel, nullptr);
            logLine ("SET SCALE DRUM MAP: " + e.rel + (dm != nullptr ? " (" + juce::String ((int) dm->sounds.size()) + " sounds)" : juce::String (" (unreadable)")));
        }
        putMap (ss, m);
    }
    void drumKnobs (const panel_state_t& ps, juce::ValueTree ss)
    {
        if (const int d = ps.enc_delta[0]) { drumSel = juce::jlimit (0, 15, drumSel + (d > 0 ? 1 : -1)); repaintAll(); }
        if (const int d = ps.enc_delta[2])
        {
            int m[16]; drumMap (m);
            m[drumSel] = juce::jlimit (-1, 127, m[drumSel] + tracks::accel (d));
            putMap (ss, m);
            logLine ("SET SCALE DRUM MAP pad " + juce::String (drumSel + 1) + " = " + juce::String (m[drumSel])); repaintAll();
        }
    }
    static void drumLabels (emit_fn e, void* c)
    {
        static const char* l[2] = { "PAD", "NOTE" };
        for (int k = 0; k < 2; ++k)
        {   // the stock dock-label grey and size, as setscale_walk_follow (knob 1 / knob 3 columns)
            draw_op_t o {}; o.kind = OP_TEXT; o.text = l[k]; o.x = k == 0 ? 6 : 286; o.y = 425; o.w = 87; o.h = 14;
            o.align = 1; o.size = 13; o.xscale = 90; o.argb = 0xff5a6973u; e (c, &o);
        }
    }
    void refreshDrum()
    {
        int m[16]; drumMap (m);
        const auto gRel = drumGuide();                                     // [drumguides]
        const auto* dm = gRel.isNotEmpty() ? guide::Library::instance().drum (gRel) : nullptr;
        sm.drum = 1; sm.scale_pic = nullptr; sm.scale_text = "DRUM MAP";
        for (int k = 0; k < 16; ++k)
        {
            sm.pad[k] = k == drumSel ? (unsigned char) SC_SEL : m[k] < 0 ? (unsigned char) SC_DARK : (unsigned char) SC_PLAY;
            sm.pad_root_mark[k] = 0;
            const auto* ds = dm != nullptr && m[k] >= 0 ? dm->byNote (m[k]) : nullptr;   // [drumguides] the machine's name
            const char* nm = m[k] >= 0 && dm == nullptr ? pads::drumName (m[k]) : nullptr;
            if (ds != nullptr) std::snprintf (sm.label[k], sizeof sm.label[k], "%s", guide::drumShort (ds->name).c_str());
            else std::snprintf (sm.label[k], sizeof sm.label[k], "%s", m[k] < 0 ? "OFF" : nm != nullptr ? nm : miditrack::noteName (m[k]).toRawUTF8());
        }
        for (int k = 0; k < 6; ++k) knob[k] = {};
        std::snprintf (knob[0].value, sizeof knob[0].value, "%d", drumSel + 1);
        mapText = dm != nullptr ? juce::String (dm->device).toUpperCase().substring (0, 11) : gRel.isNotEmpty() ? juce::String ("MISSING") : juce::String ("GM");
        sm.map_text = mapText.toRawUTF8();                                 // [drumguides] the MAP button
        std::snprintf (knob[2].value, sizeof knob[2].value, "%s", m[drumSel] < 0 ? "OFF" : (miditrack::noteName (m[drumSel]) + " " + juce::String (m[drumSel])).toRawUTF8());
    }

    void refreshMidi()                                        // [miditracks]
    {
        sm.drum = 0; sm.scale_text = nullptr; sm.map_text = nullptr;   // [midiimport] [drumguides]
        sm.chords_mode = chordMode() ? 1 : 0;                                // [chords]
        sm.pads_text = padsSel() ? (chordMode() ? "CHORDS" : "NOTES") : nullptr;
        sm.pads_slot = padsBtn() - 1;
        if (chordMode()) { refreshChords(); return; }
        if (drum()) { refreshDrum(); return; }
        const int sc = scaleIdx(), w = window(), n = pads::kScales[sc].n, oct = octave();   // [padoct]
        static const char* pics[22] = { "p4201_cromatic", "p4202_ionian", "p4203_dorian", "p4204_phrygian", "p4205_lydian",
            "p4206_mixolydn", "p4207_aeroian", "p4208_locrian", "p4209_mpenta", "p4210_mpenta2", "p4211_wholetn",
            "p4212_diminish", "p4213_combod", "p4214_altered", "p4215_mblues", "p4216_mblues2", "p4217_ragab",
            "p4218_ragag", "p4219_ragat", "p4220_hawaiian", "p4221_ryukyu", "p4222_jpmiyako" };
        sm.scale_pic = pics[sc];
        auto stateOf = [&] (int cell)
        {
            const int note = noteAt (sc, cell - 24) + 12 * oct;
            if (cell == selCell) return (unsigned char) SC_SEL;
            if (note < 0 || note > 119) return (unsigned char) SC_DARK;
            return (unsigned char) ((((cell - 24) % n) + n) % n == 0 ? SC_ROOT : SC_PLAY);
        };
        for (int i = 0; i < 52; ++i) { sm.cell[i] = stateOf (i); sm.cell_root_mark[i] = i == 24; }
        sm.window_row = juce::jlimit (0, 9, (24 + w) / 4);
        for (int k = 0; k < 16; ++k)
        {
            const int cell = 24 + w + k, note = noteAt (sc, w + k) + 12 * oct;
            sm.pad[k] = cell >= 0 && cell < 52 ? stateOf (cell) : (unsigned char) SC_DARK;
            sm.pad_root_mark[k] = cell == 24;
            std::snprintf (sm.label[k], sizeof sm.label[k], "%s", note >= 0 && note <= 119 ? miditrack::noteName (note).toRawUTF8() : "");
        }
        for (int k = 0; k < 6; ++k) knob[k] = {};
        knob[0].label = "p0688_parametername";                // AREA (arrows drawn by arrows())
        knob[2].label = "p0811_parametername";                // ROOT NOTE (stock picture, matched on the emulator screen)
        std::snprintf (knob[2].value, sizeof knob[2].value, "%s", miditrack::noteName (rootNote()).toRawUTF8());
        followKnob();
    }
};

// ======================================================================================================== SET SLICE
// emulator 2026-11-29 (private/ref/stock_pages/setslice_*.png):
//  - the selected slice = the pad controller's last slice (+0x50, ours app.sliceSel[track]): a SLICE pad selects the
//    slice it plays (transport running or not; sequencer steps do not), the SLICE No. knob / a tap select it back;
//  - the track playhead (PlayInfo: the track player's position while it plays; black 4 px + white 2 px, detail rows
//    110..309, overview 330..379), whatever plays the track (slice pad, TRACK pad, sequencer);
//  - every slice line c094, POSITION (black 4 px + c094 2 px, = the selected slice's start until the knob moves it),
//    the 16-pad window bar c082;
//  - the selector zooms x2 a detent about the selected slice's start (the zoom does not follow later selections); the
//    overview frame is the zoom window box.
class SetSlicePage final : public Page
{
public:
    bool popupOpen() const override { return gridOpen; }  // [uitweaks] a popup: no header BPM box (Shell)
    using Page::Page;
    const char* title() const override { return "PLAYBACK > SET SLICE"; }
    // [setslice] stock (emulator setslice_s2_reenter*.png): SET SLICE opens on slice 1 (a pad-selected slice 10, BACK,
    // SET SLICE again = SLICE No. 1) and keeps its zoom level; ours resets the shared value (UNVERIFIED whether stock's
    // page and pad controller share one variable or the page starts its own at 0). A new track = whole file.
    void enter() override
    {
        drag = -1; gridOpen = false; posCursor = -1; scanned = -1;
        if (app.model.selected != shownTrack || view.frames != juce::jmax<juce::int64> (1, frames())) { view = {}; view.minSpan = SLV_W / 2.0; view.reset (juce::jmax<juce::int64> (1, frames())); }   // stock: 661500 frames stop at zoom 11 (323 frames; 12 = 161 < 290)
        shownTrack = app.model.selected;
        selOf() = 0; playFrame = -1; shownDx = shownOx = PH_NONE;
        refresh(); shownSel = sel;
    }
    const setslice_model_t& model() const { return sl; }    // [setslice] Mac tests
    int zoom() const { return view.zoom; }
    int playX() const { return shownDx; }                   // [setslice] the shown playhead (PH_NONE = none)
    int ovPlayX() const { return shownOx; }
    double viewStart() const { return view.v0; }
    int lineX (int i) { refresh(); return sl.line_x[i]; }   // [setslice] Mac tests (the model as the next paint)
    int posX() { refresh(); return sl.pos_x; }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        refresh();
        r.run (g, [this] (emit_fn e, void* c)
        {
            draw_op_t o {}; o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u; e (c, &o);
            setslice_walk (&sl, e, c);
            if (app.settings.zeroSnap && frames() > 0) setools::zeroSnapMark (e, c, SLV_X + SLV_W);   // [zeroall]
            trackmenu_walk_dock (knob, nullptr, e, c);   // [tidy2] stock: no dock tab on SET SLICE (song_setslice*.png)
            if (gridOpen) gridslice_walk (gridCount, e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return ! std::strcmp (n, "selector") || ! std::strcmp (n, "back");
        if (! std::strcmp (n, "back")) { if (gridOpen) { gridOpen = false; repaintAll(); return true; } back(); return true; }
        if (! std::strcmp (n, "selector")) { if (gridOpen) applyGrid(); return true; }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        const int d6 = ps.enc_delta[6];
        if (gridOpen) { if (d6) { gridCount = juce::jlimit (1, slices::kMax, gridCount + (d6 > 0 ? 1 : -1)); repaintAll(); } return; }
        auto b = bounds();
        const int n = (int) b.size() - 1;
        if (n < 1) return;
        if (d6 != 0 && ! app.held ("shift"))                  // [setslice] stock: x2 a detent about the selected start
        {                                                     // (SHIFT + turn = stock's amplitude zoom: not built)
            const int z = view.zoom;
            view.setZoom (z + (d6 > 0 ? 1 : -1), (double) b[(size_t) sel]);
            if (view.zoom != z) repaintAll();
        }
        if (const int d = ps.enc_delta[0]) setSel (sel + (d > 0 ? 1 : -1));                     // SLICE No.
        // = 1 frame; [setslice] shown frames = the zoom range
        const juce::int64 step = tracks::posKnobStep (view.span(), 580.0, app.held ("shift"));
        if (const int d = ps.enc_fast[1])                     // POSITION: where ADD SLICE cuts
        {
            const juce::int64 a = b[(size_t) sel] + slices::kMinLen, z = b[(size_t) sel + 1] - slices::kMinLen;
            const juce::int64 from = posCursor >= 0 ? posCursor : b[(size_t) sel] + slices::kMinLen;
            if (z >= a) { posCursor = juce::jlimit (a, z, snapKnob (from, juce::jlimit (a, z, from + (juce::int64) d * step))); posExact = app.held ("shift"); repaintAll(); }
        }
        // [slice1] START moves slice 1's start too (stock: fixed at 0): 0 .. slice 2's start - 128
        if (const int d = ps.enc_fast[2]) moveLine (sel, snapKnob (b[(size_t) sel], b[(size_t) sel] + (juce::int64) d * step));   // START
        if (const int d = ps.enc_fast[3]; d != 0 && sel + 1 < n) moveLine (sel + 1, snapKnob (b[(size_t) sel + 1], b[(size_t) sel + 1] + (juce::int64) d * step));   // END
        if (const int d = ps.enc_delta[4])                    // AREA: the 16-pad window over the slices
        {
            auto sd = node();
            // [setslice] stock (emulator setslice m_26area): AREA +1 on 16 slices = pad 1 on slice 2 (pads 1..15 shown):
            // the window runs 0 .. n - 1, not n - 16
            const int w = juce::jlimit (0, juce::jmax (0, n - 1), (int) sd.getProperty ("windowOffset", 0) + (d > 0 ? 1 : -1));
            sd.setProperty ("windowOffset", w, nullptr); repaintAll();
        }
    }

    TouchTarget touchTarget (int x, int y) override
    {
        if (gridOpen) return buttonIf ([&] (juce::Rectangle<int>& r, float&, juce::Rectangle<int>&)
                             { const int h = gridslice_hit (x, y); if (h != 1 && h != 2) return false; r = hitRect(); return true; });
        return buttonIf ([&] (juce::Rectangle<int>& r, float&, juce::Rectangle<int>&)
        {
            if (! setslice_button_at (x, y) && ! pbdetail_hit_back (x, y)) return false;
            r = hitRect(); return true;
        });
    }

    bool touch (int x, int y) override
    {
        if (gridOpen)
        {
            const int h = gridslice_hit (x, y);
            if (h == 1) { gridOpen = false; repaintAll(); }
            if (h == 2) applyGrid();
            return true;
        }
        if (pbdetail_hit_back (x, y)) { back(); return true; }
        auto b = bounds();
        const int n = (int) b.size() - 1;
        switch (setslice_button_at (x, y))
        {
            case 1: addSlice (b); return true;
            case 2: deleteSlice (b); return true;
            case 3: if (n < 1) return true;
                if (app.held ("shift"))                       // [zeroall] SHIFT + GRID SLICE = ZERO SNAP, as SHIFT + GRID SNAP on PLAYBACK
                {
                    app.settings.zeroSnap = ! app.settings.zeroSnap;
                    if (! app.settings.saveOurs()) logLine ("settings not saved");
                    logLine (juce::String ("SET SLICE ZERO SNAP ") + (app.settings.zeroSnap ? "ON" : "OFF")); repaintAll(); return true;
                }
                gridOpen = true; gridCount = n; repaintAll(); return true;   // [scenes] greyed without a sample
            default: break;
        }
        // the box centres on the finger; dragging pans. The detail (lines, slices, flags) does not react to touch
        // (emulator: taps, long taps and line drags changed nothing; was ours: tap = select, drag = move a line).
        if (n > 0 && y >= 327 && y < 383 && x >= SLV_X && x < SLV_X + SLV_W)
        {
            const double f = view.ot ((float) x);
            ovGrab = f >= view.v0 && f < view.v1 ? view.centre() - f : 0.0;
            ovDrag = true;
            panTo (f + ovGrab);
            return true;
        }
        return false;
    }
    bool touchDrag (int x, int) override
    {
        if (! ovDrag) return false;
        panTo (view.ot ((float) juce::jlimit (SLV_X, SLV_X + SLV_W - 1, x)) + ovGrab);
        return true;
    }
    void touchUp() override { ovDrag = false; }
    void tick() override
    {
        if (app.model.selected != shownTrack) { enter(); repaintAll(); return; }
        if (wlGen != wavelook::gen()) repaint ({ 145, 105, 600, 280 });       // [wavelook] scan() follows in the paint
        // [setslice] a SLICE pad (PadModes) changed the selection: the old / new slice spans + the dock + the buttons
        if (selOf() != shownSel) selChanged (shownSel, selOf());
        tickPlayhead();
        // [scenes] a track without a sample: stock stays on SET SLICE with ADD / DELETE / GRID SLICE and the dock greyed
        // (emulator, scenes_setslice_nosample.png; was: leave)
    }

private:
    setslice_model_t sl {};
    knob_view_t knob[6] {};
    int sel = 0, drag = -1, grabDx = 0, gridCount = 16, scanned = -1, shownTrack = -1, shownSel = -1;
    int wlGen = 0;                                                        // [wavelook]
    juce::int64 posCursor = -1;
    bool posExact = false;                                                // [zeroall] POSITION last moved with SHIFT: ADD cuts exactly there
    bool gridOpen = false;
    pbd::View view;                                                       // [setslice] zoom (same 162 / 580 geometry)
    double scV0 = -1, scV1 = -1;                                          // the detail columns' range
    int playFrame = -1, shownDx = PH_NONE, shownOx = PH_NONE;             // [setslice] playhead
    double lastPh = 0;
    bool ovDrag = false; double ovGrab = 0;                               // [setslice] overview pan
    // [setslice] stock keeps the shown range in whole frames (GridInfo ints): a part shows when v0 <= f <= v1 with the
    // bounds rounded (emulator: zoom 3 about slice 10, v0 330750.25 -> slice 9's line + flags at x 162; zoom 2, v0
    // 289406.5 -> 289407 hides slice 8's start and its POSITION)
    double shownV0() const { return (double) std::llround (view.v0); }
    double shownV1() const { return (double) std::llround (view.v1); }
    bool inView (double f) const { return f >= shownV0() && f <= shownV1(); }
    void panTo (double c) { const double a = view.v0; view.centreAt (c); if (view.v0 != a) repaintAll(); }

    static juce::Rectangle<int> hitRect() { return { sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }; }
    juce::ValueTree node() { return tracks::track (app, app.model.selected).getChildWithName ("SliceData"); }
    juce::int64 frames() const { return app.project != nullptr ? (juce::int64) app.project->tracks[app.model.selected].audio.getNumSamples() : 0; }
    std::vector<juce::int64> bounds() { return frames() > 0 ? slices::read (node(), frames()) : std::vector<juce::int64> {}; }
    int& selOf() { return app.sliceSel[app.model.selected & 15]; }
    void back() { app.reopenPlaybackDetail = true; app.go (PageId::TmPlayback); }
    void changed() { app.engine.trackChanged (app.model.selected); repaintAll(); }

    // [setslice] select slice s (knob / tap): the shared value, POSITION back to the slice start, repaint the change
    void setSel (int s)
    {
        const int n = (int) bounds().size() - 1;
        s = juce::jlimit (0, juce::jmax (0, n - 1), s);
        posCursor = -1;
        if (s == selOf() && s == shownSel) return;
        const int old = shownSel;
        selOf() = s;
        selChanged (old, s);
    }
    void selChanged (int from, int to)
    {
        refresh();
        auto b = bounds();
        const int n = (int) b.size() - 1;
        shownSel = selOf();
        auto span = [&] (int k)
        {
            if (k < 0 || k >= n) return;
            const int a = pbd::px (view.x ((double) b[(size_t) k])), z = pbd::px (view.x ((double) b[(size_t) k + 1]));
            const int oa = pbd::px (view.ox ((double) b[(size_t) k])), oz = pbd::px (view.ox ((double) b[(size_t) k + 1]));
            const int l = juce::jlimit (145, 745, a - 2), r = juce::jlimit (145, 745, z + 23);
            if (r > l) repaint ({ l, 105, r - l, 210 });
            repaint ({ oa - 2, 326, oz - oa + 6, 58 });
        };
        span (from); span (to);
        repaint ({ 0, 100, 145, 230 });                       // ADD / DELETE enable
        repaint ({ 0, 391, SCREEN_W, 89 });                   // the dock values
    }

    // [setslice] stock's playhead: the track player's position while it plays, read like the PLAYBACK page's (66 ms;
    // stock's controller paints every other timer call, UNVERIFIED interval); only the old / new 4 px columns repaint
    void playXs (int& dx, int& ox) const
    {
        dx = ox = PH_NONE;
        if (playFrame < 0 || view.frames <= 1) return;
        const double f = juce::jmin ((double) playFrame, (double) view.frames);
        dx = inView (f) ? pbd::px (view.x (f)) : PH_NONE; ox = pbd::px (view.ox (f));
    }
    void tickPlayhead()
    {
        if (app.project == nullptr || frames() <= 0 || gridOpen) { if (shownDx != PH_NONE || shownOx != PH_NONE) repaintAll(); playFrame = -1; shownDx = shownOx = PH_NONE; return; }
        const double now = app.nowSec();
        if (now - lastPh < 0.066) return;
        lastPh = now;
        playFrame = app.engine.trackPlayFrame (app.model.selected);
        int dx, ox;
        playXs (dx, ox);
        if (dx != shownDx)
        {
            if (shownDx != PH_NONE) repaint ({ PH_X0 (shownDx), SL_DET_Y, PH_W, SL_DET_H });
            if (dx != PH_NONE) repaint ({ PH_X0 (dx), SL_DET_Y, PH_W, SL_DET_H });
            shownDx = dx;
        }
        if (ox != shownOx)
        {
            if (shownOx != PH_NONE) repaint ({ PH_X0 (shownOx), SL_OV_Y, PH_W, SL_OV_H });
            if (ox != PH_NONE) repaint ({ PH_X0 (ox), SL_OV_Y, PH_W, SL_OV_H });
            shownOx = ox;
        }
    }

    // [zeroall] ZERO SNAP (the one machine setting of PLAYBACK, SAMPLING/EDIT, SET SLICE and CHOP): what a knob moves lands on a
    // zero crossing, SHIFT = exactly one frame. GRID SLICE stays equal (it is the beat); nothing moves by switching it on.
    juce::int64 snapKnob (juce::int64 cur, juce::int64 target) const
    {
        const auto& tr = app.project->tracks[app.model.selected];
        return sedit::knobTarget (tr.audio, tr.sampleRate, cur, target, app.settings.zeroSnap, app.held ("shift"));
    }
    void moveLine (int i, juce::int64 f)
    {
        auto b = bounds();
        if (i < 0 || i >= (int) b.size() - 1) return;
        const juce::int64 lo = i == 0 ? 0 : b[(size_t) i - 1] + slices::kMinLen;          // [slice1] slice 1: from the file start
        const auto was = b[(size_t) i];
        b[(size_t) i] = juce::jlimit (lo, b[(size_t) i + 1] - slices::kMinLen, f);
        if (b[(size_t) i] == was) return;
        slices::writeManual (node(), b);
        // [slice1] POSITION left outside the selected slice by the move: back on its start (ADD would cut out of order)
        if (posCursor >= 0 && (posCursor < b[(size_t) sel] + slices::kMinLen || posCursor > b[(size_t) sel + 1] - slices::kMinLen)) posCursor = -1;
        changed();
    }
    // stock (emulator): ADD SLICE cuts the selected slice at POSITION (start + 128 untouched) and selects the new one;
    // greyed when the slice is too short to cut. DELETE SLICE joins the selected slice to the previous one (greyed on
    // slice 1).
    void addSlice (std::vector<juce::int64> b)
    {
        if (b.size() < 2) return;                             // no sample
        const int n = (int) b.size() - 1;
        if (n >= slices::kMax || b[(size_t) sel + 1] - b[(size_t) sel] < 2 * slices::kMinLen) return;
        const juce::int64 lo = b[(size_t) sel] + slices::kMinLen, hi = b[(size_t) sel + 1] - slices::kMinLen;
        juce::int64 at = posCursor >= 0 ? posCursor : lo;
        if (app.settings.zeroSnap && ! (posCursor >= 0 && posExact))                       // [zeroall]
        {
            const auto& tr = app.project->tracks[app.model.selected];
            at = sedit::snapCutIn (sedit::viewReader (tr.audio), frames(), tr.sampleRate, at, lo, hi);
        }
        b.insert (b.begin() + sel + 1, at);
        slices::writeManual (node(), b);
        selOf() = sel + 1; posCursor = -1;
        logLine ("SET SLICE add: " + juce::String (n + 1) + " slices");
        changed();
    }
    void deleteSlice (std::vector<juce::int64> b)
    {
        if (b.size() < 2 || sel <= 0 || (int) b.size() <= 2) return;
        b.erase (b.begin() + sel);
        slices::writeManual (node(), b);
        selOf() = sel - 1; posCursor = -1;
        logLine ("SET SLICE delete: " + juce::String ((int) b.size() - 1) + " slices");
        changed();
    }
    void applyGrid()
    {
        // [slice1] a moved slice 1 start stays: the equal parts run from it (a hand grid then); else stock's equal grid
        if (const auto s0 = slices::firstStart (node(), frames()); s0 > 0)
        {
            const auto fr = frames();
            const int n = (int) juce::jmin<juce::int64> (gridCount, juce::jmax<juce::int64> (1, (fr - s0) / slices::kMinLen));
            slices::writeManual (node(), slices::equalFrom (s0, fr, n));
            node().setProperty ("windowOffset", 0, nullptr);
        }
        else slices::writeEqual (node(), gridCount);
        gridOpen = false; selOf() = 0; posCursor = -1;
        logLine ("SET SLICE GRID SLICE " + juce::String (gridCount));
        changed();
    }

    void refresh()
    {
        sl.home = &app.model;
        const auto fr = frames();
        auto b = bounds();
        const int n = (int) b.size() - 1;
        if (fr > 0 && view.frames != juce::jmax<juce::int64> (1, fr)) view.reset (fr);
        sl.nslice = juce::jmax (0, n);
        sel = selOf() = juce::jlimit (0, juce::jmax (0, n - 1), selOf());
        shownSel = shownSel < 0 ? sel : shownSel;
        sl.sel = sel; sl.drag = drag;
        sl.window = (int) node().getProperty ("windowOffset", 0);
        for (int i = 0; i <= n && i <= SL_MAX; ++i)
        {
            // stock: a part shows when its frame lies inside the shown range [v0, v1] (k1m2 capture: slice 8's start half
            // a frame left of v0 has no flag); outside = off the lane (the veil / bar clamp to its edge)
            const double f = (double) b[(size_t) i];
            sl.line_x[i] = f < shownV0() ? -100000 : f > shownV1() ? 100000 : pbd::px (view.x (f));
            sl.ov_line_x[i] = pbd::px (view.ox ((double) b[(size_t) i]));
        }
        sl.can_add = n > 0 && n < slices::kMax && b[(size_t) sel + 1] - b[(size_t) sel] >= 2 * slices::kMinLen;
        sl.can_delete = sel > 0;
        const double pf = n > 0 ? (double) (posCursor >= 0 ? posCursor : b[(size_t) sel]) : -1.0;
        sl.pos_x = n > 0 && inView (pf) ? pbd::px (view.x (pf)) : PH_NONE;
        sl.ov_pos_x = n > 0 ? pbd::px (view.ox (pf)) : PH_NONE;
        sl.play_x = shownDx; sl.ov_play_x = shownOx;
        if (view.zoom > 0) { sl.win_x0 = pbd::px (view.ox (view.v0)) - 2; sl.win_x1 = pbd::px (view.ox (view.v1)) + 1; }
        else { sl.win_x0 = 160; sl.win_x1 = 743; }
        if (app.model.selected != scanned || wlGen != wavelook::gen() || view.v0 != scV0 || view.v1 != scV1) scan();   // [wavelook] + a pyramid came / [setslice] zoom
        static const char* lab[5] = { "p0684_parametername", "p0685_parametername", "p0686_parametername", "p0687_parametername", "p0688_parametername" };
        for (int k = 0; k < 6; ++k) knob[k] = {};
        for (int k = 0; k < 5; ++k) knob[k].label = lab[k];
        if (n > 0)
        {
            std::snprintf (knob[0].value, sizeof knob[0].value, "%d", sel + 1);
            std::snprintf (knob[1].value, sizeof knob[1].value, "< >");
            std::snprintf (knob[2].value, sizeof knob[2].value, "%lld", (long long) b[(size_t) sel]);
            std::snprintf (knob[3].value, sizeof knob[3].value, "%lld", (long long) b[(size_t) sel + 1]);
            std::snprintf (knob[4].value, sizeof knob[4].value, "< >");
        }
        else                                                  // [scenes] stock without a sample: 1 / < > / 0 / 0 / < >, greyed
        {
            static const char* v[5] = { "1", "< >", "0", "0", "< >" };
            for (int k = 0; k < 5; ++k) { std::snprintf (knob[k].value, sizeof knob[k].value, "%s", v[k]); knob[k].dim = 1; }
        }
    }
    // waveform columns: the detail over the zoom range, the overview over the whole file (once per track shown / zoom)
    void scan()
    {
        const bool trackChanged = app.model.selected != scanned || wlGen != wavelook::gen();
        scanned = app.model.selected;
        scV0 = view.v0; scV1 = view.v1;
        if (sp16_offscreen) return;                                              // [pushpage] nobody sees the wave
        sl.wl = nullptr; wlGen = wavelook::gen();                                // [wavelook]
        std::memset (sl.dmin, 0, sizeof sl.dmin); std::memset (sl.dmax, 0, sizeof sl.dmax);
        if (trackChanged) std::memset (sl.opk, 0, sizeof sl.opk);
        if (app.project == nullptr) return;
        const auto& au = app.project->tracks[scanned].audio;
        const int fr = au.getNumSamples(), ch = juce::jmin (2, au.getNumChannels());
        sl.stereo = ch > 1;        // [pcm] as before (mono used to be stored twice, so this was always stereo: kept)
        if (fr <= 0) return;
        if (wavelook::on())                                               // [wavelook] TWO TONE columns
        {
            const auto& tr = app.project->tracks[scanned];
            sl.wl = wavelook::emitter();
            wavelook::columns (tr.sample, au, fr, view.v0, view.v1, SLV_W, ! sl.stereo, 0.012f, sl.tdet[0], sl.tdet[1]);
            if (trackChanged) wavelook::columns (tr.sample, au, fr, 0.0, (double) fr, SLV_W, true, 0.03f, sl.tov, nullptr);
        }
        for (int x = 0; x < SLV_W; ++x)
        {
            const double f0 = view.v0 + view.span() * x / SLV_W, f1 = view.v0 + view.span() * (x + 1) / SLV_W;
            const int a = juce::jlimit (0, fr - 1, (int) f0), z = juce::jlimit (a + 1, fr, juce::jmax (a + 1, (int) std::ceil (f1)));
            const int step = juce::jmax (1, (z - a) / 64);                // sampled: cheap on long files
            for (int c = 0; c < ch; ++c)
            {
                float lo = 0.0f, hi = 0.0f;
                for (int i = a; i < z; i += step) { const float v = au.getSample (c, i); lo = juce::jmin (lo, v); hi = juce::jmax (hi, v); }   // [pcm]
                sl.dmin[c][x] = lo; sl.dmax[c][x] = hi;
            }
            if (trackChanged)
            {
                const int oa = (int) ((juce::int64) fr * x / SLV_W), oz = juce::jmax (oa + 1, (int) ((juce::int64) fr * (x + 1) / SLV_W));
                const int os = juce::jmax (1, (oz - oa) / 64);
                float pk = 0.0f;
                for (int c = 0; c < ch; ++c) for (int i = oa; i < oz && i < fr; i += os) pk = juce::jmax (pk, std::abs (au.getSample (c, i)));
                sl.opk[x] = juce::jmin (1.0f, pk);
            }
        }
    }
};

// [scenes] SCENE MANAGER: pages/SceneManagerPage.h
