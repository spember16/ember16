// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [modmatrix] HOME > XY (ours; PageId::Xy, the header's XY icon between ARRANGER and UTILITY). The ONE global XY pad:
//   - left, the pad (18,106 420x280): a field of dots that light up round the finger, the finger ring + glow and a
//     fading trail; X right, Y up, the centre = 0 (mod::mx::Pad: X / Y -100..+100 from the centre, DIST, CIRCLE);
//   - right, WHO'S LISTENING: the 16 tracks as the 4x4 pads; a lit tile = the track has MOD rows with an XY source (or
//     an XY VIA), its first one written out ("X> 1FltCut", the 7-letter destination names of the LFO pages) and a live
//     bar = how hard that row pushes now; a tap opens that track's TRACK MENU > MOD page;
//   - knobs: 1 X, 2 Y (move the pad and keep it there: HOLD goes on), 3 RELEASE (the glide home when the finger lifts),
//     4 HOLD (OFF / ON: the pad stays where the finger left it), 5 GROUP (ALL / A / B: the tracks the pad moves),
//     6 EDIT (OFF / A / B: tile taps put tracks in that group).
//   - [xyroute] tiles (user 2026-12-14): tap = that track listens / not (its MOD rows stay), SHIFT + tap = SOLO (only
//     that track; again = off), the arrow at the top right = its TRACK MENU > MOD page; with EDIT A / B a tap puts the
//     track in / out of that group. Kept in the project (mod/XyRoute.h).
//   - [xyout] XY OUT (user 2026-12-21): the button under the tiles (lamp = on; "CH.1 CC 85 / 86") opens the XY OUT view
//     in the tiles' place, crumb HOME > XY > XY OUT, the pad stays live on the left: rows OUT (OFF / ON), CHANNEL, X CC,
//     Y CC, TOUCH CC, each a button with a drop-down (UI rule: choices = a button + drop-down), the value going out
//     under X CC / Y CC. Knobs there: 1 X, 2 Y (as before), 3 CHANNEL, 4 X CC, 5 Y CC, 6 TOUCH CC. BACK / the button
//     again = the tiles. Kept in the project (midi/XyOut.h); the engine sends (midi/XyOutCore.h).
// Released, the pad glides back to the centre over RELEASE (engine side, mx::Pad::advance). The pad position is not saved
// (a performance surface); RELEASE / HOLD live for the session (MachineSettings: later).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../VoiceTree.h"
#include "../mod/ModMatrix.h"
#include "../mod/XyRoute.h"                                // [xyroute]
#include "../midi/XyOut.h"                                 // [xyout]
#include "../midi/CcNames.h"                               // [xyout] CC names in the drop-downs
#include "TrackTypePages.h"                                // [xyout] tt::BigList (the drop-down), pushlist
#include "ModPages.h"                                      // [modmidi] modpg::destShort (MIDI CC names)
#include "TrackShared.h"
extern "C" {
#include "../../../src/project.h"
#include "../../../src/miditrack.h"
}

class XyPage final : public Page
{
public:
    explicit XyPage (AppContext& c) : Page (c) {}
    const char* title() const override { return "XY"; }
    void enter() override { readRows(); lastRows = app.nowSec(); loadRoute(); loadOut(); outView = false; outList.m.pop_open = 0; editGroup = 0; repaintAll(); }
    void leave() override { auto& p = app.engine.xy(); if (p.touch.load() && ! sp16_offscreen) p.touch.store (false); app.xyFrom = PageId::Home; outView = false; outList.m.pop_open = 0; }   // [modmatrix] BACK target is one visit only
    bool popupOpen() const override { return outList.m.pop_open != 0; }   // [xyout] the drop-down dims the page

    // ---- layout
    static constexpr int PX = 18, PY = 106, PW = 420, PH = 280;            // the pad
    static constexpr int TX = 452, TY = 118, TW = 78, TH = 56, TG = 6, TGY = 4;   // the 4x4 tiles ([xyout] 124 / 62 before:
                                                                                  // room for the XY OUT button under them)
    static constexpr int RW = 4 * TW + 3 * TG;                                     // [xyout] the right column's width (330)
    static constexpr int kCols = 22, kRowsD = 14;                           // the dot field

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            fill (e, c, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
            if (outView) header_walk_icon_page2 (&app.model, "XY", "XY OUT", e, c);   // [xyout] HOME > XY > XY OUT
            else header_walk_icon_page (&app.model, "XY", e, c);
            walkPad (e, c);
            if (outView) walkOut (e, c); else walkTiles (e, c);
            walkOutButton (e, c);                                          // [xyout]
            knob_view_t kv[6] {};
            auto& p = app.engine.xy();
            const float sx = p.shownX.load(), sy = p.shownY.load();
            if (padValue (sx) * 1000 + padValue (sy) != shownXY) shownXY = -1000000;   // [smooth] (as walkTiles' levels)
            if (outNow() != shownOut) shownOut = -1;
            val (kv[0], juce::String ((int) std::lround ((2.0f * sx - 1.0f) * 100.0f)));
            val (kv[1], juce::String ((int) std::lround ((2.0f * sy - 1.0f) * 100.0f)));
            val (kv[2], juce::String ((int) std::lround (p.releaseMs.load())) + " ms");
            val (kv[3], p.hold.load() ? "ON" : "OFF");
            static const char* gn[3] = { "ALL", "A", "B" };
            static const char* en[3] = { "OFF", "A", "B" };
            val (kv[4], route.solo >= 0 ? juce::String ("SOLO ") + juce::String (route.solo + 1) : juce::String (gn[route.sel]));
            val (kv[5], en[editGroup]);
            if (outView)                                                   // [xyout] 3 CHANNEL, 4 X CC, 5 Y CC, 6 TOUCH CC
            { val (kv[2], chText (outS.ch)); val (kv[3], juce::String (outS.ccX)); val (kv[4], juce::String (outS.ccY)); val (kv[5], touchText (outS.ccTouch)); }
            trackmenu_walk_dock (kv, nullptr, e, c);
            midi_walk_dock_tab (outView ? "XY OUT" : "XY", e, c);
            static const char* lb[6] = { "X", "Y", "RELEASE", "HOLD", "GROUP", "EDIT" };
            static const char* lo[6] = { "X", "Y", "CHANNEL", "X CC", "Y CC", "TOUCH CC" };   // [xyout]
            for (int i = 0; i < 6; ++i) dock_text_label (e, c, outView ? lo[i] : lb[i], i, 0, 0);
            if (outList.m.pop_open) outList.walk (e, c);                  // [xyout] the drop-down, over everything
        });
    }

    // [modmatrix] BACK: to the MOD table when it opened XY (its XY PAD button), else HOME as before
    bool button (const char* n, bool down) override
    {
        if (down && outList.m.pop_open)                                    // [xyout] the drop-down
        {
            if (! std::strcmp (n, "selector")) { pickOut (outList.m.pop_cursor); return true; }
            if (! std::strcmp (n, "back")) { outList.m.pop_open = 0; repaintAll(); return true; }
            return false;
        }
        if (down && outView && ! std::strcmp (n, "back")) { outView = false; repaintAll(); return true; }   // [xyout] back to the tiles
        if (! down || std::strcmp (n, "back") != 0 || app.xyFrom != PageId::ModFull) return false;
        app.xyFrom = PageId::Home;
        app.go (PageId::ModFull);
        return true;
    }
    bool touch (int x, int y) override
    {
        if (outList.m.pop_open)                                            // [xyout] the drop-down takes every touch
        {
            const int r = outList.rowAt (x, y);
            if (r >= 0) pickOut (r); else if (r == -2) { outList.m.pop_open = 0; repaintAll(); }
            return true;
        }
        if (inPad (x, y)) { padTo (x, y, true); return true; }
        if (outBox().contains (x, y)) { outView = ! outView; logLine (juce::String ("XY OUT view ") + (outView ? "open" : "closed")); repaintAll(); return true; }   // [xyout]
        if (outView)
        {
            for (int r = 0; r < kOutRows; ++r) if (outRow (r).contains (x, y)) { openOut (r); return true; }
            return y > 100 && y < 391;
        }
        if (const int t = tileAt (x, y); t >= 0)
        {
            if (arrowRect (t).contains (x, y))
            {   // the arrow: this track's MOD page
                app.model.selected = t;
                app.modFrom = PageId::Xy;                  // BACK from the table = here
                app.xyFrom = PageId::Home;
                app.go (PageId::ModFull);
                return true;
            }
            if (app.held ("shift")) route.solo = route.solo == t ? -1 : t;          // [xyroute] SOLO
            else if (editGroup > 0) route.grp[t] = route.grp[t] == editGroup ? 0 : (uint8_t) editGroup;
            else { route.on ^= (uint16_t) (1u << t); if (route.solo == t) route.solo = -1; }
            saveRoute();
            logLine ("XY: track " + juce::String (t + 1) + " " + (route.listens (t) ? "listens" : "does not listen") + " (" + xyroute::text (route) + ")");
            repaint ({ TX, TY - 20, 4 * TW + 3 * TG, 4 * TH + 3 * TGY + 20 }); repaint ({ 0, 391, SCREEN_W, 89 });
            return true;
        }
        return y > 100 && y < 391;
    }
    bool touchFluid (int x, int y) override { return inPad (x, y); }      // [touchtap] the pad follows from the first pixel
    bool touchDrag (int x, int y) override
    {
        if (! dragging) return false;
        padTo (juce::jlimit (PX, PX + PW - 1, x), juce::jlimit (PY, PY + PH - 1, y), true);
        return true;
    }
    void touchUp() override
    {
        if (! dragging) return;
        dragging = false;
        app.engine.xy().touch.store (false);
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (outList.m.pop_open) return TouchTarget::list();               // [xyout]
        if (outBox().contains (x, y)) return TouchTarget::button (outBox());
        if (outView) { for (int r = 0; r < kOutRows; ++r) if (outRow (r).contains (x, y)) return TouchTarget::button (outRow (r)); return {}; }
        if (const int t = tileAt (x, y); t >= 0) return TouchTarget::button (tileRect (t), 0.113f);
        return {};                                                     // the pad: on the down (Down)
    }

    void encoders (const panel_state_t& ps) override
    {
        if (outList.m.pop_open) { if (const int d = ps.enc_delta[6]) { outList.turn (d); repaintAll(); } return; }   // [xyout]
        auto& p = app.engine.xy();
        bool any = false;
        if (outView)                                                       // [xyout] knobs 3..6 = the XY OUT values
        {
            auto s = outS;
            if (const int d = ps.enc_delta[2]) s.ch = juce::jlimit (0, 15, s.ch + (d > 0 ? 1 : -1));
            if (const int d = ps.enc_delta[3]) s.ccX = stepCc (s.ccX, d, false);
            if (const int d = ps.enc_delta[4]) s.ccY = stepCc (s.ccY, d, false);
            if (const int d = ps.enc_delta[5]) s.ccTouch = stepCc (s.ccTouch, d, true);
            if (s != outS) { saveOut (s); any = true; }
            panel_state_t q = ps;                                          // knobs 1 / 2 stay X / Y (below)
            for (int k = 2; k < 6; ++k) q.enc_delta[k] = 0;
            for (int k = 0; k < 2; ++k)
                if (const int d = q.enc_delta[k]; d != 0)
                {
                    auto& a = k == 0 ? p.x : p.y;
                    a.store (juce::jlimit (0.0f, 1.0f, (float) (std::lround ((a.load() * 2.0f - 1.0f) * 100.0f) + d) / 200.0f + 0.5f));
                    p.hold.store (true); p.depth.store (1.0f); any = true;
                }
            if (any) repaintAll();
            return;
        }
        for (int k = 0; k < 2; ++k)
            if (const int d = ps.enc_delta[k]; d != 0)
            {
                auto& a = k == 0 ? p.x : p.y;
                a.store (juce::jlimit (0.0f, 1.0f, (float) (std::lround ((a.load() * 2.0f - 1.0f) * 100.0f) + d) / 200.0f + 0.5f));
                p.hold.store (true);                                     // a knob places the pad and keeps it there
                p.depth.store (1.0f);                                    // [push2xy] no Push pressure left on it
                any = true;
            }
        if (const int d = ps.enc_delta[2]; d != 0)
        {
            static const int ms[] = { 0, 20, 50, 100, 200, 300, 500, 750, 1000, 1500, 2000, 3000, 4000 };
            int i = 0; const int now = (int) std::lround (p.releaseMs.load());
            for (int j = 0; j < (int) std::size (ms); ++j) if (std::abs (ms[j] - now) < std::abs (ms[i] - now)) i = j;
            p.releaseMs.store ((float) ms[juce::jlimit (0, (int) std::size (ms) - 1, i + (d > 0 ? 1 : -1))]);
            any = true;
        }
        if (const int d = ps.enc_delta[3]; d != 0) { p.hold.store (d > 0); any = true; }
        if (const int d = ps.enc_delta[4]; d != 0)                       // [xyroute] GROUP: ALL / A / B (clears a SOLO)
        { route.sel = juce::jlimit (0, 2, route.sel + (d > 0 ? 1 : -1)); route.solo = -1; saveRoute(); any = true; }
        if (const int d = ps.enc_delta[5]; d != 0) { editGroup = juce::jlimit (0, 2, editGroup + (d > 0 ? 1 : -1)); any = true; }
        if (any) repaintAll();
    }

    void tick() override
    {
        const double now = app.nowSec();
        if (now - lastRows > 0.5)
        {
            lastRows = now;
            bool redo = readRows();
            if (app.project != nullptr)                                    // [push2xy] Push changed WHO'S LISTENING
                if (const auto r = xyroute::read (app.project->tree); xyroute::text (r) != xyroute::text (route)) { route = r; redo = true; repaintAll(); }
            if (redo) repaint ({ TX, TY - 20, 4 * TW + 3 * TG, 4 * TH + 3 * TGY + 20 });
        }
        if (now - lastFrame < 1.0 / 40.0) return;                        // the pad redraws at 40 Hz while it moves
        auto& p = app.engine.xy();
        const float sx = p.shownX.load(), sy = p.shownY.load();
        const bool moved = std::fabs (sx - lastX) > 1.0e-4f || std::fabs (sy - lastY) > 1.0e-4f;
        if (! moved && ! trailLive()) return;
        lastFrame = now;
        pushTrail (sx, sy, moved);
        lastX = sx; lastY = sy;
        // [smooth] only what moves: the lit field round the finger with its trail (where it was drawn, where it is now), the
        // live bars that changed and the two values. All of it before = 285000 px 40 times a second, the GPU's limit
        const auto dot = padPainted.getUnion (movingBox()).getIntersection ({ PX, PY, PW, PH });
        padPainted = {};
        if (! dot.isEmpty()) repaint (dot);
        if (outView)
        { if (const int v = outNow(); v != shownOut) { shownOut = v; repaint ({ TX, outRow (2).getY(), 120, outRow (4).getBottom() - outRow (2).getY() }); } }
        else
            for (int row = 0; row < 4; ++row)
            {
                bool bar = false, hot = false;
                for (int t = row * 4; t < row * 4 + 4; ++t)
                {
                    const float l = tileLevel (t);
                    if (l == shownLevel[t]) continue;
                    bar = true; hot |= (l > kHot) != (shownLevel[t] > kHot);
                    shownLevel[t] = l;
                }
                const auto r = tileRect (row * 4);
                if (hot) repaint ({ TX, r.getY(), RW, TH });               // a tile's frame lights up / goes out
                else if (bar) repaint ({ TX, r.getY() + 47, RW, 3 });
            }
        if (const int v = padValue (sx) * 1000 + padValue (sy); v != shownXY) { shownXY = v; repaint ({ 8, 391, 236, 89 }); }   // X / Y values
    }

    static juce::Rectangle<int> tileBox (int t) { return tileRect (t); }   // [uisweep]
    static juce::Rectangle<int> outButtonBox() { return outBox(); }        // [xyout] uisweep
    static juce::Rectangle<int> outRowBox (int r) { return outRow (r); }
    bool outViewShown() const { return outView; }
    // [xyout] the Push list browser: the XY OUT drop-down
    bool pushList (PushList& l) override { return outList.m.pop_open && pushlist::fromPop (outList.m, l); }
    void pushListRow (int i, char* out, int n, bool& ok) override { if (outList.m.pop_open) pushlist::popRow (outList.m, i, out, n, ok); else { ok = false; if (n > 0) out[0] = 0; } }
    void pushListMove (int i) override { if (outList.m.pop_open) { outList.m.pop_cursor = juce::jlimit (0, juce::jmax (0, outList.m.pop_n - 1), i); outList.scroll(); repaintAll(); } }
private:
    // ---- [xyout] XY OUT: the button, the view, the drop-downs
    static constexpr int kOutRows = 5;                                 // OUT, CHANNEL, X CC, Y CC, TOUCH CC
    bool outView = false;
    xyout::Settings outS;
    tt::BigList outList;
    int outKind = 0;                                                   // the row whose drop-down is open
    static juce::Rectangle<int> outBox() { return { TX, 360, RW, 26 }; }
    static juce::Rectangle<int> outRow (int r) { return { TX + 120, 118 + r * 46, RW - 120, 38 }; }
    static juce::String chText (int ch) { return "CH." + juce::String (ch + 1); }
    static juce::String touchText (int cc) { return cc < 0 ? juce::String ("OFF") : juce::String (cc); }
    static int stepCc (int cc, int d, bool offOk)                      // the next offered CC (OFF = -1 below 1)
    {
        int v = cc;
        for (int guard = 0; guard < 130; ++guard)
        {
            v += d > 0 ? 1 : -1;
            if (offOk && v < 1) return -1;
            if (v < 1 || v > xyout::kMaxCc) return cc;
            if (xyout::ccOk (v)) return v;
        }
        return cc;
    }
    void loadOut() { outS = app.project != nullptr ? xyout::read (app.project->tree) : xyout::Settings {}; if (app.midi != nullptr) app.midi->link.xyOut.set (outS); }
    void saveOut (const xyout::Settings& s)
    {
        outS = s.clamped();
        if (app.project != nullptr) xyout::write (app.project->tree, outS);
        if (app.midi != nullptr) app.midi->link.xyOut.set (outS);
        char t[64]; outS.text (t, sizeof t);
        logLine ("XY OUT " + juce::String (t));
    }
    void openOut (int r)
    {
        outKind = r; outList.clear();
        int cur = 0;
        auto ccRows = [&] (int now, bool off)
        {
            if (off) { if (now < 0) cur = 0; outList.add ("OFF", -5); }
            for (int cc = 1; cc <= xyout::kMaxCc; ++cc)
            {
                if (! xyout::ccOk (cc)) continue;
                char nm[64]; midinames::label (false, cc, nm, sizeof nm);
                if (cc == now) cur = (int) outList.rows.size();
                outList.add (nm, cc);
            }
        };
        if (r == 0) { outList.add ("OFF", 0); outList.add ("ON", 1); cur = outS.on ? 1 : 0; }
        else if (r == 1) { for (int ch = 0; ch < 16; ++ch) outList.add (chText (ch).toStdString(), ch); cur = outS.ch; }
        else if (r == 2) ccRows (outS.ccX, false);
        else if (r == 3) ccRows (outS.ccY, false);
        else ccRows (outS.ccTouch, true);
        static const char* ttl[kOutRows] = { "XY OUT", "XY OUT CHANNEL", "X CC", "Y CC", "TOUCH CC" };
        outList.open (ttl[r], cur);
        repaintAll();
    }
    void pickOut (int row)
    {
        if (row < 0 || row >= outList.m.pop_n) return;
        const int tag = outList.tag[(size_t) row];
        if (tt::BigList::skips (tag)) return;
        outList.m.pop_open = 0;
        auto s = outS;
        if (outKind == 0) s.on = tag == 1;
        else if (outKind == 1) s.ch = tag;
        else if (outKind == 2) s.ccX = tag;
        else if (outKind == 3) s.ccY = tag;
        else s.ccTouch = tag == -5 ? -1 : tag;
        if (s != outS) saveOut (s);
        repaintAll();
    }
    void walkOutButton (emit_fn e, void* c)
    {
        const auto b = outBox();
        skin_sliced ("p0001_genbtn", "1nrm", b.getX(), b.getY(), b.getWidth(), b.getHeight(), e, c);
        if (outS.on && ! outView) skin_sliced ("p0021_indicator", "on", b.getX() + 6, b.getY() + 3, b.getWidth() - 12, 3, e, c);   // the lamp: on
        const juce::String v = outView ? juce::String ("WHO'S LISTENING")
                                       : outS.on ? "XY OUT  " + chText (outS.ch) + "  CC " + juce::String (outS.ccX) + " / " + juce::String (outS.ccY)
                                                 : juce::String ("XY OUT  OFF");
        text (e, c, v, b.getX() + 16, b.getY() + 20, b.getWidth() - 32, 13, outS.on || outView ? 0xffffffffu : 0xff84868cu, 1);
    }
    void walkOut (emit_fn e, void* c)
    {
        auto& p = app.engine.xy();
        const juce::String vals[kOutRows] = { outS.on ? "ON" : "OFF", chText (outS.ch), "CC " + juce::String (outS.ccX), "CC " + juce::String (outS.ccY),
                                              outS.ccTouch < 0 ? juce::String ("OFF") : "CC " + juce::String (outS.ccTouch) };
        static const char* lab[kOutRows] = { "OUT", "CHANNEL", "X CC", "Y CC", "TOUCH CC" };
        const juce::String now[kOutRows] = { {}, {}, "SENDS " + juce::String (xyout::toCc (p.shownX.load())), "SENDS " + juce::String (xyout::toCc (p.shownY.load())),
                                             outS.ccTouch >= 0 ? juce::String ("SENDS ") + (p.touch.load() ? "127" : "0") : juce::String() };
        for (int r = 0; r < kOutRows; ++r)
        {
            const auto b = outRow (r);
            const bool live = outS.on || r == 0;
            if (now[r].isNotEmpty() && outS.on)
            {
                text (e, c, lab[r], TX, b.getY() + 16, 112, 14, 0xffcbd0dbu);
                text (e, c, now[r], TX, b.getY() + 33, 112, 11, 0xffff7a1au);
            }
            else text (e, c, lab[r], TX, b.getY() + 24, 112, 14, live ? 0xffcbd0dbu : 0xff6a6f78u);
            skin_sliced ("p0001_genbtn", "1nrm", b.getX(), b.getY(), b.getWidth(), b.getHeight(), e, c);
            if (r == 0 && outS.on) skin_sliced ("p0021_indicator", "on", b.getX() + 6, b.getY() + 4, b.getWidth() - 12, 4, e, c);
            text (e, c, vals[r], b.getX() + 6, b.getY() + 25, b.getWidth() - 12, 15, live ? 0xffffffffu : 0xff6a6f78u, 1);
        }
        text (e, c, "XY OUT", TX, TY - 7, 200, 10, 0xff8b8079u);
        text (e, c, outS.on ? "DIN + USB" : "OFF", TX + RW - 120, TY - 7, 120, 10, 0xff8b8079u, 2);
    }

    xyroute::Route route;                                              // [xyroute]
    int editGroup = 0;                                                 // 0 OFF, 1 A, 2 B (page only)
    void loadRoute() { route = app.project != nullptr ? xyroute::read (app.project->tree) : xyroute::Route {}; app.engine.setXyMask (route.mask()); }
    void saveRoute() { if (app.project != nullptr) xyroute::write (app.project->tree, route); app.engine.setXyMask (route.mask()); }
    static juce::Rectangle<int> arrowRect (int t) { const auto r = tileRect (t); return { r.getRight() - 24, r.getY(), 24, 22 }; }
    bool dragging = false;
    double lastRows = 0, lastFrame = 0;
    float lastX = 0.5f, lastY = 0.5f;
    struct Tr { float x, y; float age; };
    Tr trail[18] {};
    int ntrail = 0;
    mod::mx::Table rows[16] {};

    // ---- the pad
    // [smooth] what tick() last asked to be drawn, and where the moving part of the pad was painted since then
    static constexpr float kHot = 0.6f;
    juce::Rectangle<int> padPainted;
    float shownLevel[16] {};
    int shownXY = -1000000, shownOut = -1;
    static int padValue (float v) { return (int) std::lround ((2.0f * v - 1.0f) * 100.0f); }
    int outNow() const { auto& p = app.engine.xy(); return (xyout::toCc (p.shownX.load()) * 256 + xyout::toCc (p.shownY.load())) * 2 + (p.touch.load() ? 1 : 0); }
    juce::Rectangle<int> movingBox() const                             // the dots within 110 px light up; ring, haze inside that
    {
        auto& p = app.engine.xy();
        const int fx = PX + (int) (p.shownX.load() * (PW - 1)), fy = PY + (int) ((1.0f - p.shownY.load()) * (PH - 1));
        juce::Rectangle<int> b (fx - 118, fy - 118, 237, 237);
        for (int i = 1; i < ntrail; ++i)
            if (trail[i].age < 1.0f)
                b = b.getUnion ({ PX + (int) (trail[i].x * (PW - 1)) - 6, PY + (int) ((1.0f - trail[i].y) * (PH - 1)) - 6, 13, 13 });
        return b;
    }
    static bool inPad (int x, int y) { return x >= PX && x < PX + PW && y >= PY && y < PY + PH; }
    void padTo (int x, int y, bool down)
    {
        auto& p = app.engine.xy();
        p.x.store ((float) (x - PX) / (float) (PW - 1));
        p.y.store (1.0f - (float) (y - PY) / (float) (PH - 1));
        p.touch.store (down);
        if (down) p.depth.store (1.0f);                                   // [push2xy] the finger has no pressure: full DEPTH
        dragging = down;
    }
    bool trailLive() const { for (int i = 0; i < ntrail; ++i) if (trail[i].age < 1.0f) return true; return false; }
    void pushTrail (float x, float y, bool moved)
    {
        for (int i = 0; i < ntrail; ++i) trail[i].age += 0.06f;
        if (! moved) return;
        if (ntrail < (int) std::size (trail)) ++ntrail;
        for (int i = ntrail - 1; i > 0; --i) trail[i] = trail[i - 1];
        trail[0] = { x, y, 0.0f };
    }
    static const image_t* dot (int i)                                  // anti-aliased white dots, radius 1.0 .. 5.0
    {
        static const float rad[] = { 0.9f, 1.3f, 1.8f, 2.4f, 3.1f, 4.5f };
        static image_t im[std::size (rad)];
        i = juce::jlimit (0, (int) std::size (rad) - 1, i);
        if (im[i].px == nullptr)
        {
            const float r = rad[i]; const int n = (int) std::ceil (r * 2.0f + 2.0f);
            im[i].w = im[i].h = n; im[i].px = (uint32_t*) std::calloc ((size_t) n * (size_t) n, sizeof (uint32_t));
            for (int y = 0; y < n && im[i].px; ++y) for (int x = 0; x < n; ++x)
            {
                const float dx = x + 0.5f - n * 0.5f, dy = y + 0.5f - n * 0.5f, a = juce::jlimit (0.0f, 1.0f, r + 0.5f - std::sqrt (dx * dx + dy * dy));
                if (a > 0.003f) im[i].px[y * n + x] = ((uint32_t) (a * 255.0f + 0.5f) << 24) | 0xffffffu;
            }
        }
        return &im[i];
    }
    static const image_t* ring()                                       // the finger ring, 38 px, 2 px line
    {
        static image_t im;
        if (im.px == nullptr)
        {
            const int n = 40; im.w = im.h = n; im.px = (uint32_t*) std::calloc ((size_t) n * n, sizeof (uint32_t));
            for (int y = 0; y < n && im.px; ++y) for (int x = 0; x < n; ++x)
            {
                const float d = std::sqrt ((x + 0.5f - 20.0f) * (x + 0.5f - 20.0f) + (y + 0.5f - 20.0f) * (y + 0.5f - 20.0f));
                const float a = juce::jlimit (0.0f, 1.0f, 1.25f - std::fabs (d - 17.0f));
                if (a > 0.003f) im.px[y * n + x] = ((uint32_t) (a * 255.0f + 0.5f) << 24) | 0xffffffu;
            }
        }
        return &im;
    }
    static const image_t* glow()                                       // the warm haze under the finger, 96 px
    {
        static image_t im;
        if (im.px == nullptr)
        {
            const int n = 96; im.w = im.h = n; im.px = (uint32_t*) std::calloc ((size_t) n * n, sizeof (uint32_t));
            for (int y = 0; y < n && im.px; ++y) for (int x = 0; x < n; ++x)
            {
                const float dx = (x + 0.5f - 48.0f) / 48.0f, dy = (y + 0.5f - 48.0f) / 48.0f, q = 1.0f - (dx * dx + dy * dy);
                if (q > 0) im.px[y * n + x] = ((uint32_t) (q * q * 0.55f * 255.0f) << 24) | 0xff7a1au;
            }
        }
        return &im;
    }
    void walkPad (emit_fn e, void* c)
    {
        padPainted = padPainted.isEmpty() ? movingBox() : padPainted.getUnion (movingBox());   // [smooth]
        fill (e, c, PX - 1, PY - 1, PW + 2, PH + 2, 0xff1d1a18u);
        fill (e, c, PX, PY, PW, PH, 0xff050505u);
        auto& p = app.engine.xy();
        const float fx = PX + p.shownX.load() * (PW - 1), fy = PY + (1.0f - p.shownY.load()) * (PH - 1);
        const bool live = p.touch.load() || p.hold.load() || std::fabs (p.shownX.load() - 0.5f) + std::fabs (p.shownY.load() - 0.5f) > 1.0e-3f;
        if (live) { const auto* gl = glow(); padImg (e, c, gl, (int) fx - 48, (int) fy - 48, 0, 100); }
        for (int i = 0; i < kCols; ++i)
            for (int j = 0; j < kRowsD; ++j)
            {
                const float dx = PX + PW * (i + 0.5f) / kCols, dy = PY + PH * (j + 0.5f) / kRowsD;
                const float k = live ? juce::jmax (0.0f, 1.0f - std::hypot (dx - fx, dy - fy) / 110.0f) : 0.0f;
                const auto* d = dot ((int) std::lround (k * k * 4.0f));
                padImg (e, c, d, (int) std::lround (dx - d->w * 0.5f), (int) std::lround (dy - d->h * 0.5f),
                     k > 0.05f ? 0xffff7a1au : 0xff3b3430u, (int) (35 + 65 * k));
            }
        for (int i = ntrail - 1; i >= 1; --i)                          // the trail: older = smaller, fainter
        {
            const float a = 1.0f - juce::jlimit (0.0f, 1.0f, trail[i].age);
            if (a <= 0.02f) continue;
            const auto* d = dot (1 + (int) (a * 2.0f));
            padImg (e, c, d, (int) (PX + trail[i].x * (PW - 1) - d->w * 0.5f), (int) (PY + (1.0f - trail[i].y) * (PH - 1) - d->h * 0.5f),
                 0xffffd6a3u, (int) (8 + 40 * a));
        }
        if (live)
        {
            const auto* rg = ring(); padImg (e, c, rg, (int) fx - 20, (int) fy - 20, 0xffff7a1au, 100);
            const auto* d = dot (5); padImg (e, c, d, (int) (fx - d->w * 0.5f), (int) (fy - d->h * 0.5f), 0xffffffffu, 100);
        }
        else
        {
            const auto* d = dot (2); padImg (e, c, d, (int) (fx - d->w * 0.5f), (int) (fy - d->h * 0.5f), 0xff8b8079u, 100);
        }
    }

    // ---- WHO'S LISTENING
    static juce::Rectangle<int> tileRect (int t)
    {
        const int i = t % 4, row = 3 - t / 4;                          // the pads: 13..16 on top, 1..4 at the bottom
        return { TX + i * (TW + TG), TY + row * (TH + TGY), TW, TH };
    }
    static int tileAt (int x, int y) { for (int t = 0; t < 16; ++t) if (tileRect (t).contains (x, y)) return t; return -1; }
    static bool padSrc (int s) { return s >= mod::mx::PadX && s <= mod::mx::PadCircle; }
    bool readRows()                                                    // the tracks' saved rows (true = something changed)
    {
        bool changed = false;
        for (int t = 0; t < 16; ++t)
        {
            mod::mx::Table tb;
            if (app.project != nullptr)
                tb = mod::mx::fromText (vtree::node (*app.project, t, "LfoData").getProperty ("sp16appMod").toString().toRawUTF8());
            if (std::memcmp (&tb, &rows[t], sizeof tb) != 0) { rows[t] = tb; changed = true; }
        }
        return changed;
    }
    int padRow (int t, int& n) const                                   // the track's first MOD row on the pad, how many
    {
        int first = -1; n = 0;
        for (int i = 0; i < mod::mx::kRows; ++i)
        {
            const auto& r = rows[t].r[i];
            if (r.dest == mod::None) continue;
            if (padSrc (r.src) || padSrc (r.via)) { ++n; if (first < 0) first = i; }
        }
        return first;
    }
    float tileLevel (int t) const                                      // how hard that row pushes now, 0 = not listening
    {
        int n = 0;
        const int first = padRow (t, n);
        if (first < 0 || ! route.listens (t)) return 0.0f;
        auto& p = app.engine.xy();
        const float X = 2.0f * p.shownX.load() - 1.0f, Y = 2.0f * p.shownY.load() - 1.0f, D = juce::jmin (1.0f, std::hypot (X, Y));
        const float C = D > 1.0e-6f ? (D >= 0.15f ? 1.0f : D / 0.15f) * 0.5f * (1.0f - X / std::hypot (X, Y)) : 0.0f;
        const float sv[4] = { X, Y, D, C };
        const auto& r = rows[t].r[first];
        return padSrc (r.src) ? std::fabs (sv[r.src] * r.amount) : std::fabs (r.amount) * 0.5f * (sv[r.via] + 1.0f);
    }
    void walkTiles (emit_fn e, void* c)
    {
        int listening = 0;
        for (int t = 0; t < 16; ++t)
        {
            const auto rc = tileRect (t);
            int n = 0;
            const int first = padRow (t, n);
            const bool has = n > 0;
            const bool on = has && route.listens (t);                   // [xyroute] rows AND routed
            listening += on;
            const float level = tileLevel (t);
            if (level != shownLevel[t]) shownLevel[t] = -1.0f;              // [smooth] drawn by another repaint: tick() looks again
            fill (e, c, rc.getX(), rc.getY(), rc.getWidth(), rc.getHeight(), on ? (level > kHot ? 0xffff7a1au : 0xff3a2a1fu) : 0xff1d1a18u);
            fill (e, c, rc.getX() + 1, rc.getY() + 1, rc.getWidth() - 2, rc.getHeight() - 2, on ? 0xff1c120bu : 0xff0b0b0bu);
            const uint32_t num = on ? 0xffffd6a3u : 0xff4a423du;
            text (e, c, juce::String (t + 1), rc.getX() + 7, rc.getY() + 16, 16, 10, num);
            const auto& tv = app.model.track[t];
            text (e, c, juce::String (tv.name[0] ? tv.name : "").toUpperCase(), rc.getX() + 22, rc.getY() + 16, rc.getWidth() - 56, 10,
                  on ? 0xfff3ede7u : 0xff4a423du);
            // [xyroute] the arrow (MOD page), group letter, SOLO / OFF marks
            text (e, c, ">", rc.getRight() - 16, rc.getY() + 16, 10, 10, 0xff8b8079u, 1);
            if (route.grp[t] > 0) text (e, c, route.grp[t] == 1 ? "A" : "B", rc.getRight() - 30, rc.getY() + 16, 12, 10,
                                        route.sel == route.grp[t] ? 0xffffb070u : 0xff8b8079u, 1);
            if (route.solo == t) { fill (e, c, rc.getX(), rc.getY(), rc.getWidth(), 2, 0xffffffffu); fill (e, c, rc.getX(), rc.getBottom() - 2, rc.getWidth(), 2, 0xffffffffu); }
            if (has && ! on)
            {
                const char* why = route.solo >= 0 ? "SOLO ELSEWHERE" : ! (route.on >> t & 1u) ? "OFF" : "OTHER GROUP";
                text (e, c, why, rc.getX() + 7, rc.getY() + 37, rc.getWidth() - 12, 10, 0xff8b8079u);
                continue;
            }
            if (! on) { text (e, c, ! (route.on >> t & 1u) ? "OFF" : "-", rc.getX() + 7, rc.getY() + 37, 30, 11, 0xff4a423du); continue; }
            const auto& r = rows[t].r[first];
            char ln[24], sn[16];
            mod::destNames (r.dest, ln, sizeof ln, sn, sizeof sn);
            if (mod::midiSlotOf (r.dest) >= 0) std::snprintf (sn, sizeof sn, "%s", modpg::destShort (app, t, r.dest).toRawUTF8());   // [modmidi] "CC 74"
            // [uxleft] the destination's short name alone on the line ("CHO1 RATE" needs the tile's width: "DIST> CHO1 RATE"
            // ran out of it); the pad source ("X", "DIST") moves in front of the level bar, small and dim
            const juce::String what = padSrc (r.src) ? juce::String (sn) : juce::String ("VIA ") + mod::mx::srcName (r.via);
            text (e, c, what, rc.getX() + 7, rc.getY() + 37, rc.getWidth() - (n > 1 ? 26 : 12), 11, 0xfff3ede7u);
            if (n > 1) text (e, c, "x" + juce::String (n), rc.getRight() - 22, rc.getY() + 37, 16, 9, 0xff8b8079u, 2);   // rows on the pad
            int bx = rc.getX() + 7;
            if (padSrc (r.src))
            {
                const char* sname = mod::mx::srcName (r.src);
                text_set_xscale (90);
                const int sw = text_width (sname, 9);
                text (e, c, sname, bx, rc.getY() + 51, sw + 2, 9, 0xff8b8079u);
                bx += sw + 4;
            }
            const int bw = rc.getRight() - 7 - bx;
            fill (e, c, bx, rc.getY() + 47, bw, 3, 0xff2a211bu);
            fill (e, c, bx, rc.getY() + 47, (int) std::lround (bw * juce::jlimit (0.0f, 1.0f, level)), 3, 0xffff7a1au);
        }
        text (e, c, "WHO'S LISTENING", TX, TY - 7, 200, 10, 0xff8b8079u);
        text (e, c, juce::String (listening) + " OF 16", TX + 4 * TW + 3 * TG - 80, TY - 7, 80, 10, 0xff8b8079u, 2);
    }

    // ---- drawing helpers (as MotionPage)
    static void fill (emit_fn e, void* c, int x, int y, int w, int h, uint32_t argb)
    {
        draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; e (c, &o);
    }
    static void text (emit_fn e, void* c, const juce::String& s, int x, int base, int w, int size, uint32_t argb, int align = 0)
    {
        draw_op_t o {}; o.kind = OP_TEXT; o.text = s.toRawUTF8(); o.x = x; o.y = base; o.w = w; o.h = size + 4; o.size = size; o.xscale = 90;
        o.argb = argb; o.align = align; o.ellipsis = 1; o.clip_y = base - size; e (c, &o);
    }
    static void img (emit_fn e, void* c, const image_t* im, int x, int y, uint32_t tint, int opacity)
    {
        if (im == nullptr || im->px == nullptr) return;
        draw_op_t o {}; o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.tint = tint; o.opacity = opacity; e (c, &o);
    }
    static void padImg (emit_fn e, void* c, const image_t* im, int x, int y, uint32_t tint, int opacity)   // [smooth] img, cut off at the pad's edge
    {
        if (im == nullptr || im->px == nullptr) return;
        const auto v = juce::Rectangle<int> (x, y, im->w, im->h).getIntersection ({ PX, PY, PW, PH });
        if (v.isEmpty()) return;
        draw_op_t o {}; o.kind = OP_IMAGE; o.im = im; o.x = v.getX(); o.y = v.getY(); o.w = v.getWidth(); o.h = v.getHeight(); o.sx = v.getX() - x; o.sy = v.getY() - y;
        o.tint = tint; o.opacity = opacity; e (c, &o);
    }
    static void val (knob_view_t& k, const juce::String& v) { k.label = nullptr; std::snprintf (k.value, sizeof k.value, "%s", v.toRawUTF8()); }
};
