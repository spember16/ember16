// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [motionrec] TRACK MENU > MOTION (ours, user-approved 2026-12-01; docs/STEP_LOCKS.md 8.9): the selected track's motion
// lanes in the shown pattern, one row each: the parameter, a picture of the lane over the track's loop (cyan, playhead
// while playing), ON / OFF and CLEAR. Open: SHIFT + tap the SEQUENCE tile. Big encoder = the row, its push or knob 1 =
// ON / OFF, knob 6 or a tap on CLEAR = clear the lane (asks first), SHIFT + CLEAR = every lane of the track (asks).
// [motionswitch] title row: MOTION REC of the track (also knob 2) and CLEAR ALL.
// BACK = TRACK MENU. Our own drawing (no stock page to copy).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "TrackShared.h"
#include "../motion/MotionUi.h"
#include "../motion/MotionGraph.h"                     // [mixermotion] the smooth lane picture
extern "C" {
#include "../../../src/project.h"
#include "../../../src/miditrack.h"
}

class MotionPage final : public Page
{
public:
    explicit MotionPage (AppContext& c) : Page (c) {}
    const char* title() const override { return "MOTION"; }
    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        app.tm.title_pic = nullptr;
        tracks::refreshTrackMenu (app);
        pop = {}; sel = 0; top = 0;
        if (! want) backTo = PageId::TrackMenu;                                 // [mixermotion] SHIFT + tap SEQUENCE
        reload();
        if (want)                                                               // [mixermotion] opened from an M: that lane
        {
            for (int i = 0; i < (int) rows.size(); ++i) if (rows[(size_t) i].dest == wantDest) sel = i;
            top = juce::jlimit (0, juce::jmax (0, (int) rows.size() - kRows), sel - kRows + 1);
            want = false;
        }
        repaintAll();
    }
    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            fill (e, c, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
            trackmenu_walk_header (&app.tm, e, c);
            crumb_tail ("p0062_titletrackmenu", 74, "MOTION", e, c);           // [uipolish] HOME > TRACK MENU > MOTION
            // [uipolish] the page as a panel (stock content area 18..782 x 108..382) with a title row: name left, the
            // lane set it shows right, a hairline under it; no help prose (it is in the manual)
            fill (e, c, 18, 108, 764, 276, 0xff1c282au);
            fill (e, c, 19, 109, 762, 274, 0xff0b1011u);
            text (e, c, "MOTION", 32, 133, 200, 19, 0xffced3deu);
            juce::String cap = "TRACK " + juce::String (track + 1);
            if (app.seq != nullptr) cap << "     SCENE " << (app.seq->currentScene() + 1) << "     PATTERN " << (app.seq->currentPattern() + 1);
            text (e, c, cap, 112, 132, 360, 13, 0xff8a949cu);
            const bool rec = recOn();                                       // [motionswitch]
            box (e, c, kRecX, kRecW, rec ? 0xffb53839u : 0xff3a4248u, rec ? 0xff3a1416u : 0xff1c2226u);
            text (e, c, "MOTION REC", kRecX + 10, 131, 90, 13, 0xffcfd3deu);
            text (e, c, rec ? "ON" : "OFF", kRecX + 96, 131, kRecW - 106, 13, rec ? 0xffff5a50u : 0xffcfd3deu, 2);
            box (e, c, kAllX, kAllW, 0xff3a4248u, 0xff1c2226u);
            text (e, c, "CLEAR ALL", kAllX, 131, kAllW, 13, rows.empty() ? 0xff6b7378u : 0xffcfd3deu, 1);
            fill (e, c, 19, 144, 762, 1, 0xff1c282au);
            if (rows.empty()) text (e, c, "NO MOTION RECORDED", 19, 268, 762, 15, 0xff6b7378u, 1);
            for (int i = 0; i < kRows && top + i < (int) rows.size(); ++i) walkRow (e, c, i, rows[(size_t) (top + i)], top + i == sel);
            if ((int) rows.size() > kRows)                                   // scroll bar
            {
                const int h = kRows * kRowH, bh = juce::jmax (12, h * kRows / (int) rows.size());
                fill (e, c, 775, kY0, 3, h, 0xff2a3036u);   // [uipolish] inside the panel
                fill (e, c, 775, kY0 + (h - bh) * top / juce::jmax (1, (int) rows.size() - kRows), 3, bh, 0xff9aa6b2u);
            }
            const char* lb[6] = { "ON/OFF", "MOTION REC", "", "", "", "CLEAR" };
            int red[6] {};
            knob_view_t kv[6] {};
            std::snprintf (kv[1].value, sizeof kv[1].value, "%s", recOn() ? "ON" : "OFF");   // [motionswitch]
            if (! rows.empty())
            {
                std::snprintf (kv[0].value, sizeof kv[0].value, "%s", rows[(size_t) sel].off ? "OFF" : "ON");
                std::snprintf (kv[5].value, sizeof kv[5].value, "%s", app.held ("shift") ? "ALL" : "LANE");
            }
            midi_walk_dock (lb, red, kv, nullptr, e, c);
        });
        // [mixermotion] the lane pictures: cached anti-aliased images (built on a change), the playhead on top
        for (int i = 0; i < kRows && top + i < (int) rows.size(); ++i)
        {
            const auto& im = graphs[(size_t) (top + i)];
            if (! im.isValid()) continue;
            // [uipolish] through the renderer's picture layer: on the unit the GPU path draws only the shared ops, so a
            // plain g.drawImageAt never reached the screen (user 2026-12-07: "motion record lines dont show"). The
            // key = graph generation + row: re-uploaded only when the lanes were rebuilt or the list scrolled.
            const juce::Rectangle<int> area (kGx, kY0 + i * kRowH + 8, im.getWidth(), im.getHeight());
            r.layer (g, 40 + i, area, [&im, area] (juce::Graphics& lg) { lg.drawImageAt (im, area.getX(), area.getY()); },
                     ((uint64_t) graphGen << 16) | (uint64_t) (top + i + 1));
        }
        if (const int px = playheadX(); px >= 0)
            for (int i = 0; i < kRows && top + i < (int) rows.size(); ++i) r.fill (g, juce::Rectangle<int> (kGx + px, kY0 + i * kRowH + 8, 1, kRowH - 16), juce::Colours::white);
        if (pop.kind != POP_NONE) r.run (g, [this] (emit_fn e, void* c) { popup_walk (&pop, e, c); });
    }
    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (pop.kind != POP_NONE)
        {
            if (! std::strcmp (n, "back")) { pop.kind = POP_NONE; repaintAll(); }
            else if (! std::strcmp (n, "selector")) popOk();
            return true;
        }
        if (! std::strcmp (n, "back")) { app.go (backTo); return true; }        // [mixermotion] where it was opened
        if (! std::strcmp (n, "selector")) { toggle(); return true; }
        return false;
    }
    void encoders (const panel_state_t& ps) override
    {
        if (pop.kind != POP_NONE) return;
        if (const int d = ps.enc_delta[6]; d != 0 && ! rows.empty())
        {
            sel = juce::jlimit (0, (int) rows.size() - 1, sel + (d > 0 ? 1 : -1));
            if (sel < top) top = sel;
            if (sel >= top + kRows) top = sel - kRows + 1;
            repaintAll();
        }
        if (ps.enc_delta[0] != 0) toggle();
        if (const int d = ps.enc_delta[1]; d != 0) setRec (d > 0);              // [motionswitch]
        if (ps.enc_delta[5] != 0) askClear (app.held ("shift"));
    }
    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE)
        {
            char key[64] = {};
            if (popup_hit (&pop, x, y, key, sizeof key))
            {
                if (juce::String (key) == "bt_2_p0001_genbtn") popOk();
                else if (juce::String (key) == "bt_1_p0001_genbtn") { pop.kind = POP_NONE; repaintAll(); }
            }
            return true;
        }
        if (trackmenu_hit_back (x, y)) { app.go (backTo); return true; }
        if (y >= 104 && y < kY0)                                                 // [motionswitch] the title row's buttons
        {
            if (x >= kRecX - 6 && x < kRecX + kRecW + 4) setRec (! recOn());
            else if (x >= kAllX - 4 && x < kAllX + kAllW + 14) askClear (true);
            return true;
        }
        if (y >= kY0 && y < kY0 + kRows * kRowH)
        {
            const int r = top + (y - kY0) / kRowH;
            if (r < 0 || r >= (int) rows.size()) return true;
            sel = r;
            if (x >= kOnX && x < kOnX + 48) toggle();
            else if (x >= kClrX && x < kClrX + 70) askClear (app.held ("shift"));
            repaintAll();
            return true;
        }
        return false;
    }
    void tick() override
    {
        if (const bool sh = app.held ("shift"); sh != lastShift) { lastShift = sh; repaint ({ 0, 391, SCREEN_W, 89 }); }   // CLEAR LANE / ALL
        if (app.model.selected != track || ++ticks % 10 == 0)               // a track change; lanes / playhead (50 ms)
        {
            const uint64_t s = signature();
            if (app.model.selected != track || s != sig) { reload(); repaintAll(); }
            else if (const int px = playheadX(); px != lastPx)               // [mixermotion] only the playhead's columns
            {
                if (lastPx >= 0) repaint ({ kGx + lastPx, kY0, 1, kRows * kRowH });
                if (px >= 0) repaint ({ kGx + px, kY0, 1, kRows * kRowH });
                lastPx = px;
            }
        }
    }
    bool modal() const override { return pop.kind != POP_NONE; }
    int rowCount() const { return (int) rows.size(); }                      // tests
    // [mixermotion] the next enter() selects lane `dest` (0 = the first) and BACK goes to `back` (the page with the M)
    void openAt (int dest, PageId back) { want = true; wantDest = dest; backTo = back; }
    PageId backTo = PageId::TrackMenu;
    bool want = false;
    int wantDest = 0;
    int selected() const { return sel; }

private:
    uint32_t graphGen = 0;                                                   // [uipolish]
    static constexpr int kRows = 5, kRowH = 46, kY0 = 148,   // [uipolish] inside the panel, under its title row
                          kGx = 268, kGw = 360, kOnX = 640, kClrX = 700,
                          kRecX = 516, kRecW = 138, kAllX = 664, kAllW = 106;   // [motionswitch]
    struct Row { int dest; bool off; juce::String name; };
    std::vector<Row> rows;
    int track = 0, sel = 0, top = 0, ticks = 0;
    bool lastShift = false;
    int lastPx = -1;
    std::vector<juce::Image> graphs;                                        // [mixermotion] per row, kGw x (kRowH - 16)
    uint64_t sig = 0;
    popup_t pop {};
    std::function<void()> onOk;
    juce::String popLine;

    bool recOn() const { return app.seq != nullptr && app.seq->motionTrack (app.model.selected); }   // [motionswitch]
    void setRec (bool on) { if (app.seq != nullptr && on != recOn()) { app.seq->setMotionTrack (app.model.selected, on); repaintAll(); } }
    static void box (emit_fn e, void* c, int x, int w, uint32_t line, uint32_t ground)
    { fill (e, c, x, 113, w, 27, line); fill (e, c, x + 1, 114, w - 2, 25, ground); }
    static void fill (emit_fn e, void* c, int x, int y, int w, int h, uint32_t argb)
    {
        draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; e (c, &o);
    }
    static void text (emit_fn e, void* c, const juce::String& s, int x, int base, int w, int size, uint32_t argb, int align = 0)
    {
        draw_op_t o {}; o.kind = OP_TEXT; o.text = s.toRawUTF8(); o.x = x; o.y = base; o.w = w; o.h = size + 4; o.size = size; o.xscale = 90;
        o.argb = argb; o.align = align; o.ellipsis = 1; o.clip_y = base - size; e (c, &o);
    }
    uint64_t signature() const
    {
        uint64_t h = 1469598103934665603ull;
        if (app.seq == nullptr) return h;
        for (const auto& l : app.seq->motionLanes().lanes)
        {
            if (l.track != app.model.selected) continue;
            h = (h ^ (uint64_t) l.dest) * 1099511628211ull;
            h = (h ^ (uint64_t) (l.off ? 1 : 2)) * 1099511628211ull;
            h = (h ^ (uint64_t) (app.seq->trackStart (l.track) * 4096 + app.seq->trackLength (l.track))) * 1099511628211ull;   // the loop
            for (size_t i = 0; i < l.pt.size(); i += 7) h = (h ^ (uint64_t) (int64_t) (motion::isNone (l.pt[i]) ? -99999 : std::lround (l.pt[i] * 8.0f))) * 1099511628211ull;
        }
        return h;
    }
    void reload()
    {
        track = app.model.selected & 15;
        rows.clear();
        if (app.seq != nullptr)
            for (const auto& l : app.seq->motionLanes().lanes)
                if (l.track == track)
                {
                    char ln[64] = "", sn[16] = "";
                    mod::destNames (l.dest, ln, sizeof ln, sn, sizeof sn);
                    rows.push_back ({ l.dest, l.off, ln[0] ? juce::String (ln) : "PARAMETER " + juce::String (l.dest) });
                }
        sel = juce::jlimit (0, juce::jmax (0, (int) rows.size() - 1), sel);
        top = juce::jlimit (0, juce::jmax (0, (int) rows.size() - kRows), top);
        sig = signature();
        graphs.clear();                                                      // [mixermotion] rebuilt only here
        ++graphGen;                                                          // [uipolish] the GPU layers' key
        for (const auto& r : rows) graphs.push_back (buildGraph (r));
    }
    void walkRow (emit_fn e, void* c, int i, const Row& r, bool selected) const
    {
        const int y = kY0 + i * kRowH;
        fill (e, c, 22, y + 2, 748, kRowH - 4, selected ? 0xff26323au : 0xff12171bu);   // [uipolish] inside the panel
        if (selected) fill (e, c, 22, y + 2, 3, kRowH - 4, motionui::kCyan);
        text (e, c, r.name, 28, y + 28, 232, 13, r.off ? 0xff6b7378u : 0xffcfd3deu);
        fill (e, c, kGx, y + 8, kGw, kRowH - 16, 0xff0a0d10u);                // [mixermotion] the picture: paint()
        text (e, c, r.off ? "OFF" : "ON", kOnX, y + 28, 48, 14, r.off ? 0xff6b7378u : motionui::kCyan, 1);
        fill (e, c, kClrX, y + 9, 70, kRowH - 18, 0xff3a4248u);
        fill (e, c, kClrX + 1, y + 10, 68, kRowH - 20, 0xff1c2226u);
        text (e, c, "CLEAR", kClrX, y + 27, 70, 12, 0xffcfd3deu, 1);
    }
    // [mixermotion] the lane as the engine plays it (user 2026-12-01: smooth like the playback): the same table the
    // player reads (motion::build: a line between points up to 2 steps apart, a hold across longer gaps with the jump
    // spread over the slot before the next point, the loop wrapping back to the start), read linearly inside a slot =
    // one polyline vertex per slot edge, stroked anti-aliased. Points the player plays are not marked separately.
    // Built once per change (reload), drawn as a cached image; the playhead is a separate 1 px column.
    juce::Image buildGraph (const Row& r) const
    {
        const motion::Lane* l = app.seq != nullptr ? app.seq->motionLanes().find (track, r.dest) : nullptr;
        return motionui::laneImage (l, app.seq != nullptr ? app.seq->trackStart (track) : 0, app.seq != nullptr ? app.seq->trackLength (track) : 16,
                                    r.off, kGw, kRowH - 16, [] (int d) { return Sequencer::motionStepped (d); });
    }
    int playheadX() const
    {
        if (app.seq == nullptr || ! app.engine.isPlaying() || rows.empty()) return -1;
        const int n = juce::jmax (1, app.seq->trackLength (track) * motion::kRes);
        const int ps = app.seq->trackPlayStep (track) - app.seq->trackStart (track);
        return ps >= 0 ? juce::jlimit (0, kGw - 1, (ps * motion::kRes) * kGw / n) : -1;
    }
    void toggle()
    {
        if (rows.empty() || app.seq == nullptr) return;
        auto& r = rows[(size_t) sel];
        if (app.seq->setMotionLaneOff (track, r.dest, ! r.off)) r.off = ! r.off;
        sig = signature();
        if ((size_t) sel < graphs.size()) graphs[(size_t) sel] = buildGraph (r);   // [mixermotion] grey / cyan
        repaintAll();
    }
    void askClear (bool all)
    {
        if (rows.empty() || app.seq == nullptr) return;
        const int dest = rows[(size_t) sel].dest, t = track;
        popLine = all ? "ALL OF TRACK " + juce::String (t + 1) : rows[(size_t) sel].name;
        pop = {}; pop.kind = POP_CONFIRM; pop.title = "CLEAR MOTION"; pop.lines[0] = popLine.toRawUTF8(); pop.lines[1] = "Are you sure?";
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
        onOk = [this, all, dest, t]
        {
            if (all) app.seq->clearMotionTrack (t); else app.seq->clearMotionLane (t, dest);
            reload();
        };
        repaintAll();
    }
    void popOk() { pop.kind = POP_NONE; auto f = std::move (onOk); onOk = nullptr; if (f) f(); repaintAll(); }
};
