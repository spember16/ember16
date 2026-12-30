// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [modmatrix] TRACK MENU > MOD (ours): the track's 8-row MOD MATRIX (mod/ModMatrix.h). Two pages, as the LFO tile:
//   - PageId::TmMod: the TRACK MENU hub with the MOD half of the LFO cell focused and the selected row in the dock;
//   - PageId::ModFull (a second tap on the MOD half): the table. A row = SOURCE -> DESTINATION x AMOUNT (-100..+100 of
//     the destination's full range), VIA (an optional second source that scales the amount) and NOW (what an XY-pad row
//     does this moment). SOURCE / DESTINATION / VIA are buttons that open a drop-down (selector turns, push picks,
//     BACK closes); a tap or drag on the AMOUNT bar sets it; NONE as a SOURCE clears the row.
// [modmidi] MIDI / TORAIZ AS-1 tracks have the table too (the hub's LFO cell splits as on a sample track); their
// DESTINATION list is the track's assigned CC slots (mod/ModMidi.h, named by CC or MIDI guide), docs/MOD_MATRIX.md.
// Knobs (both pages): 1 ROW, 2 SOURCE, 3 DESTINATION, 4 AMOUNT (1 per click, faster turns more), 5 VIA, 6 VIA DEPTH.
// Saved as the track's LfoData property sp16appMod (mx::toText; removed when the table is empty); every edit re-posts the
// track (Engine::trackChanged) and refreshes the hub's MOD picture. Rows load through mx::fromText (bad rows: empty).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../VoiceTree.h"
#include "../mod/ModMatrix.h"
#include "../mod/ModMidi.h"                  // [modmidi] MIDI / AS-1 tracks: their CC slots as destinations
#include "TrackShared.h"
#include "SongPages.h"                       // songui::List (the drop-downs)
extern "C" {
#include "../../../src/project.h"
#include "../../../src/miditrack.h"
}

namespace modpg
{
namespace mx = mod::mx;
inline mx::Table load (AppContext& app, int t)
{
    if (app.project == nullptr) return {};
    return mx::fromText (vtree::node (*app.project, t, "LfoData").getProperty ("sp16appMod").toString().toRawUTF8());
}
// [push2xy] two tables hold the same rows (by their saved text: Row has padding, never memcmp it)
inline bool same (const mx::Table& a, const mx::Table& b) { char x[512], y[512]; mx::toText (a, x, sizeof x); mx::toText (b, y, sizeof y); return std::strcmp (x, y) == 0; }
// [push2xy] bumped by every save(): the pages / Push showing a table re-read it when another surface changed it
inline unsigned& gen() { static unsigned g = 0; return g; }
inline void save (AppContext& app, int t, const mx::Table& tb)
{
    if (app.project == nullptr) return;
    ++gen();
    auto n = vtree::node (*app.project, t, "LfoData");
    if (! n.isValid()) return;
    if (mx::emptyTable (tb)) n.removeProperty ("sp16appMod", nullptr);
    else { char b[512]; mx::toText (tb, b, sizeof b); n.setProperty ("sp16appMod", juce::String (b), nullptr); }
    app.engine.trackChanged (t);
    tracks::refreshTrackMenu (app);
}
// [modcopy] COPY / PASTE between tracks (user 2026-12-14): all 8 rows of one track; the clipboard lives until the app
// quits (not saved); PASTE replaces the whole table of the track shown and can be undone for 5 s
struct Clip { mx::Table tb {}; int from = -1; mx::Table undo {}; int undoTrack = -1; double undoUntil = 0.0; };
inline Clip& clip() { static Clip c; return c; }
inline juce::String srcText (int s) { return s < 0 ? juce::String ("-") : juce::String (mx::srcName (s)); }
inline juce::String destShort (int d)
{
    if (d == mod::None) return "-";
    char l[48], sh[16]; mod::destNames (d, l, sizeof l, sh, sizeof sh);
    return juce::String (sh).toUpperCase();                 // [uxsweep] dock values in CAPS (UI_STYLE 3): "Volume" -> "VOLUME"
}
inline juce::String destLong (int d)
{
    if (d == mod::None) return "CHOOSE...";
    char l[64], sh[16]; mod::destNames (d, l, sizeof l, sh, sizeof sh);
    juce::String s (l);
    return s.contains (" > ") ? s.fromFirstOccurrenceOf (" > ", false, false) : s;
}
// [modmidi] the destinations of track t: a MIDI / AS-1 track's assigned CC slots (mod/ModMidi.h), else the sample list
inline bool midiTrack (AppContext& app, int t) { return app.project != nullptr && ttype::isMidiFamily (ttype::of (tracks::track (app, t & 15))); }
inline uint32_t slotWord (AppContext& app, int t, int j) { return app.midi != nullptr && j >= 0 && j < midi::kSlots ? app.midi->link.tracks[t & 15].slot[j].load() : 0u; }
inline int destIds (AppContext& app, int t, int* ids, int cap)
{
    if (! midiTrack (app, t)) return mod::destList (0, ids, cap);
    uint32_t w[midi::kSlots]; for (int j = 0; j < midi::kSlots; ++j) w[j] = slotWord (app, t, j);
    return modmidi::dests (w, ids, cap);
}
// a MIDI slot destination's name on track t (another track type: the slot's stock name + OFF, the row kept inactive)
inline juce::String destShort (AppContext& app, int t, int d)
{
    const int j = mod::midiSlotOf (d);
    if (j < 0) return destShort (d);
    if (! midiTrack (app, t)) { char l[64], sh[16]; mod::midiSlotNames (d, l, sizeof l, sh, sizeof sh); return juce::String (sh) + " OFF"; }
    return modmidi::name (tracks::track (app, t & 15), slotWord (app, t, j), d, false);
}
inline juce::String destLong (AppContext& app, int t, int d)
{
    const int j = mod::midiSlotOf (d);
    if (j < 0) return destLong (d);
    if (! midiTrack (app, t)) { char l[64], sh[16]; mod::midiSlotNames (d, l, sizeof l, sh, sizeof sh); return juce::String (sh) + " (MIDI TRACKS ONLY)"; }
    return modmidi::name (tracks::track (app, t & 15), slotWord (app, t, j), d, true).fromFirstOccurrenceOf (" > ", false, false);
}
inline juce::String amountText (float a) { const int v = (int) std::lround (a * 100.0f); return v > 0 ? "+" + juce::String (v) : juce::String (v); }

// the shared editing state: which row, the knobs
struct Edit
{
    int row = 0;
    void knobs (AppContext& app, const panel_state_t& ps, mx::Table& tb, bool& changed, bool& moved)
    {
        if (const int d = ps.enc_delta[0]; d != 0) { row = juce::jlimit (0, mx::kRows - 1, row + (d > 0 ? 1 : -1)); moved = true; }
        auto& r = tb.r[row];
        if (const int d = ps.enc_delta[1]; d != 0)
        {
            const int s = juce::jlimit (-1, mx::kSrcCount - 1, (int) r.src + (d > 0 ? 1 : -1));
            if (s < 0) r = mx::Row {};
            else { if (r.src == mx::SNone && r.dest == mod::None) r.amount = 0.5f; r.src = (int8_t) s; }
            changed = true;
        }
        if (const int d = ps.enc_delta[2]; d != 0)
        {
            static int ids[mod::kMaxDests];
            const int n = destIds (app, app.model.selected, ids, mod::kMaxDests);   // [modmidi]
            int at = 0;
            for (int i = 0; i < n; ++i) if (ids[i] == r.dest) at = i;
            at = juce::jlimit (0, n - 1, at + (std::abs (d) > 1 ? d : (d > 0 ? 1 : -1)));
            r.dest = (int16_t) ids[at];
            if (r.src == mx::SNone && r.dest != mod::None) { r.src = mx::PadX; r.amount = 0.5f; }
            changed = true;
        }
        if (const int d = ps.enc_fast[3]; d != 0 && r.src != mx::SNone)
        { r.amount = juce::jlimit (-1.0f, 1.0f, (std::lround (r.amount * 100.0f) + d) / 100.0f); changed = true; }
        if (const int d = ps.enc_delta[4]; d != 0 && r.src != mx::SNone)
        { r.via = (int8_t) juce::jlimit (-1, mx::kSrcCount - 1, (int) r.via + (d > 0 ? 1 : -1)); changed = true; }
        if (const int d = ps.enc_fast[5]; d != 0 && r.via != mx::SNone)
        { r.viaDepth = juce::jlimit (0.0f, 1.0f, (std::lround (r.viaDepth * 100.0f) + d) / 100.0f); changed = true; }
    }
    void dock (AppContext& app, const mx::Table& tb, emit_fn e, void* c) const
    {
        const auto& r = tb.r[row];
        knob_view_t kv[6] {};
        auto v = [] (knob_view_t& k, const juce::String& s, int g = 0, float pos = 0)
        { k.label = nullptr; std::snprintf (k.value, sizeof k.value, "%s", s.toRawUTF8()); k.gauge = g; k.pos = pos; };
        v (kv[0], juce::String (row + 1) + " OF 8");
        v (kv[1], srcText (r.src));
        v (kv[2], destShort (app, app.model.selected, r.dest));             // [modmidi]
        v (kv[3], r.src == mx::SNone ? juce::String ("-") : amountText (r.amount), r.src == mx::SNone ? 0 : 2, 0.5f + 0.5f * r.amount);
        v (kv[4], srcText (r.via));
        v (kv[5], r.via == mx::SNone ? juce::String ("-") : juce::String ((int) std::lround (r.viaDepth * 100.0f)) + " %",
           r.via == mx::SNone ? 0 : 1, r.viaDepth);
        kv[3].dim = kv[4].dim = r.src == mx::SNone; kv[5].dim = r.via == mx::SNone;
        trackmenu_walk_dock (kv, nullptr, e, c);
        midi_walk_dock_tab ("MOD", e, c);
        static const char* lb[6] = { "ROW", "SOURCE", "DESTINATION", "AMOUNT", "VIA", "VIA DEPTH" };
        for (int i = 0; i < 6; ++i) dock_text_label (e, c, lb[i], i, 0, i >= 3 && kv[i].dim);
    }
};
inline Edit& edit() { static Edit e[2]; return e[sp16_offscreen ? 1 : 0]; }                   // shared by the dock and the full page
}

// ======================================================================================================== the hub dock
class ModDockPage final : public Page
{
public:
    explicit ModDockPage (AppContext& c) : Page (c) {}
    const char* title() const override { return "TRACK MENU > MOD"; }
    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        app.tm.title_pic = nullptr;
        app.tm.focus = TM_MOD;
        tracks::refreshTrackMenu (app);
        if (! app.tm.mod_split) { app.go (PageId::TrackMenu); return; }
        tb = modpg::load (app, app.model.selected); lastTrack = app.model.selected;
    }
    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            trackmenu_walk_frame (&app.tm, e, c);
            modpg::edit().dock (app, tb, e, c);
        });
    }
    bool touch (int x, int y) override
    {
        if (y < 391 && ! app.tm.bypass_mode && trackmenu_hit (&app.tm, x, y) == TM_MOD) { app.modFrom = PageId::TmMod; app.go (PageId::ModFull); return true; }
        return y < 391 && tracks::trackMenuTouch (app, x, y, PageId::TrackMenu);
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (y >= 391) return {};
        return buttonIf ([&] (juce::Rectangle<int>& r, float& a, juce::Rectangle<int>& h) { return tracks::trackMenuButton (app, x, y, r, a, h); });
    }
    void focusMoved (int id) override { tracks::hubFocusMoved (app, id); }
    bool focusList (focus::List& l) override { return tracks::hubFocusList (app, l); }
    void encoders (const panel_state_t& ps) override
    {
        bool changed = false, moved = false;
        modpg::edit().knobs (app, ps, tb, changed, moved);
        if (changed) modpg::save (app, app.model.selected, tb);
        if (changed || moved) repaintAll();
    }
    void tick() override
    {
        if (app.model.selected != lastTrack)
        {
            lastTrack = app.model.selected; tracks::refreshTrackMenu (app);
            if (! app.tm.mod_split) { app.go (PageId::TrackMenu); return; }
            tb = modpg::load (app, lastTrack); repaintAll();
        }
        if (seenGen != modpg::gen()) { seenGen = modpg::gen(); const auto n = modpg::load (app, app.model.selected); if (! modpg::same (n, tb)) { tb = n; repaintAll(); } }   // [push2xy] Push edited it
    }
private:
    mod::mx::Table tb {};
    int lastTrack = -1; unsigned seenGen = 0;
};

// ======================================================================================================== the table
class ModFullPage final : public Page
{
   #ifdef SP16_UI_PROBE
    friend struct UiSweepAccess;                                            // [uisweep] the open list (modfx checks)
   #endif
public:
    explicit ModFullPage (AppContext& c) : Page (c) {}
    const char* title() const override { return fromXy() ? "XY > MOD full page" : "TRACK MENU > MOD full page"; }
    bool popupOpen() const override { return list.open; }
    bool fromXy() const { return app.modFrom == PageId::Xy; }
    void back() { app.go (fromXy() ? PageId::Xy : PageId::TmMod); }   // BACK = the page we came from
    void enter() override
    {
        tracks::refreshTrackMenu (app);
        if (! app.tm.mod_split) { app.go (fromXy() ? PageId::Xy : PageId::TrackMenu); return; }
        list.open = false; dragRow = -1; toastUntil = 0.0;               // [modcopy] no old message on a new visit
        hdrFocus = -1;                                                     // [bugfix] the focus starts on the rows
        tb = modpg::load (app, app.model.selected); lastTrack = app.model.selected;
    }
    void leave() override { list.open = false; searching = false; }

    // layout
    static constexpr int Y0 = 148, RH = 26, PITCH = 29;
    static constexpr int SX = 18, SW = 148, DX = 176, DW = 226, AX = 420, AW = 160, VX = 644, VW = 70, NX = 726, NW = 56;

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            fill (e, c, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
            if (fromXy()) header_walk_icon_page2 (&app.model, "XY", "MOD", e, c);   // HOME > XY > MOD
            else { trackmenu_walk_header (&app.tm, e, c); crumb_tail ("p0062_titletrackmenu", 74, "MOD", e, c); }
            int used = 0; for (auto& rw : tb.r) used += rw.src != mod::mx::SNone;
            const auto& tv = app.model.track[app.model.selected & 15];
            text (e, c, "MOD MATRIX", 18, 120, 200, 11, 0xff8b8079u);
            text (e, c, "TRACK " + juce::String ((app.model.selected & 15) + 1) + "  " + juce::String (tv.name).toUpperCase()
                        + "   " + juce::String (used) + " OF 8 ROWS", 230, 120, 308, 11, 0xff8b8079u, 2);
            walkClipButtons (e, c);
            static const struct { int x; const char* t; } hd[5] = { { SX, "SOURCE" }, { DX, "DESTINATION" }, { AX, "AMOUNT" }, { VX, "VIA" }, { NX, "NOW" } };
            for (auto& h : hd) text (e, c, h.t, h.x, 141, 120, 10, 0xff4a423du);
            for (int i = 0; i < mod::mx::kRows; ++i) walkRow (e, c, i);
            modpg::edit().dock (app, tb, e, c);
            walkToast (e, c);                                                    // [modcopy]
            walkHdrFocus (e, c);                                                 // [bugfix] back / XY PAD / COPY / PASTE focus
            if (list.open) { song_popup_walk (&list.pop, e, c); walkPicker (e, c); }   // [modpick]
        });
    }

    // [bugfix] the selector walk (P1-4): back (not from XY: its HOME header has no back icon there), XY PAD, COPY,
    // PASTE, then rows 1-8. The page draws the focus (the row cursor = modpg::edit().row, so the dock knobs follow it;
    // a header item = a white frame), clamped at the ends as the rows were.
    enum { FBack = 100, FXy, FCopy, FPaste };
    bool focusList (focus::List& l) override
    {
        if (list.open) return false;                                       // the drop-down keeps the selector
        if (! fromXy()) l.add (18, 36, 71, 50, FBack);
        l.add (CBXY, CBY, CBW, CBH, FXy);
        l.add (CBX0, CBY, CBW, CBH, FCopy);
        l.add (CBX1, CBY, CBW, CBH, FPaste);
        for (int i = 0; i < mod::mx::kRows; ++i) l.add (SX, Y0 + i * PITCH, NX + NW - SX, RH, i);
        l.pageDraws = true; l.wrap = false; l.shiftWalks = true;
        l.cur = hdrFocus >= 0 && (hdrFocus != FBack || ! fromXy()) ? hdrFocus : modpg::edit().row;
        return true;
    }
    void focusMoved (int id) override
    {
        if (id >= 0 && id < mod::mx::kRows) { hdrFocus = -1; modpg::edit().row = id; }
        else hdrFocus = id;
        repaintAll();
    }
    bool focusPush (int id) override
    {
        switch (id)
        {
            case FBack:  back(); return true;
            case FXy:    openXy(); return true;
            case FCopy:  clipTap (0); return true;
            case FPaste: clipTap (1); return true;
            default:     if (id >= 0 && id < mod::mx::kRows) { modpg::edit().row = id; openDest (id); repaintAll(); } return true;   // [modenc] push = DESTINATION
        }
    }

    // [push2flow] the Push list browser: the SOURCE / VIA / DESTINATION lists (choose / cancel = this page's own push / BACK)
    bool pushList (PushList& l) override
    {
        if (! list.open) return false;
        l.title = list.pop.title != nullptr ? list.pop.title : "MOD"; l.n = list.pop.n; l.cursor = list.pop.cursor;
        return true;
    }
    void pushListRow (int i, char* out, int n, bool& ok) override
    {
        ok = list.open && i >= 0 && i < list.rows.size() && ! list.header[(size_t) i];
        std::snprintf (out, (size_t) n, "%s", list.open && i >= 0 && i < list.rows.size() ? list.rows[i].toRawUTF8() : "");
    }
    void pushListMove (int i) override { if (! list.open) return; list.pop.cursor = juce::jlimit (0, juce::jmax (0, list.pop.n - 1), i); list.scroll(); repaintAll(); }
    // [push2mod] Push: row i's drop-down (1 SOURCE, 2 VIA, 3 DESTINATION); quick = a QUICK ASSIGN row: BACK on its
    // SOURCE list takes the row away again
    void pushOpenList (int i, int kind, bool quick)
    {
        if (i < 0 || i >= mod::mx::kRows) return;
        tb = modpg::load (app, app.model.selected); seenGen = modpg::gen();
        modpg::edit().row = i; hdrFocus = -1;
        if (kind == 3) openDest (i); else openSource (i, kind == 2);
        quickRow = quick ? i : -1;
        repaintAll();
    }
    void pushListCancel() override
    {
        const bool wasOpen = list.open;
        button ("back", true); button ("back", false);
        if (wasOpen && ! list.open && quickRow >= 0)
        {
            tb.r[quickRow] = mod::mx::Row {};
            modpg::save (app, app.model.selected, tb);
            logLine ("MOD row " + juce::String (quickRow + 1) + ": QUICK ASSIGN cancelled");
            repaintAll();
        }
        quickRow = -1;
    }
    bool button (const char* n, bool down) override
    {
        if (list.open)
        {
            if (! down) return ! std::strcmp (n, "selector") || ! std::strcmp (n, "back");
            if (! std::strcmp (n, "back")) { if (searching) { searching = false; rebuild(); } else list.open = false; repaintAll(); return true; }
            if (! std::strcmp (n, "selector")) { choose(); repaintAll(); return true; }
            return false;
        }
        if (down && ! std::strcmp (n, "back")) { back(); return true; }
        if (! std::strcmp (n, "selector")) { if (down) openDest (modpg::edit().row); return true; }   // [modenc] push = its DESTINATION
        return false;
    }
    bool touch (int x, int y) override
    {
        if (list.open) return pickerTouch (x, y);                         // [modpick]
        if (! fromXy() && y < 100)                                         // TRACK MENU header: back icon = BACK, TRACK TYPE, BYPASS
        {
            if (trackmenu_hit_back (x, y)) { back(); return true; }
            return tracks::trackMenuTouch (app, x, y, PageId::TmMod);
        }
        if (y >= CBY && y < CBY + CBH && x >= CBXY && x < CBXY + CBW) { openXy(); return true; }   // [modmatrix] XY PAD
        if (y >= CBY && y < CBY + CBH && x >= CBX0 && x < CBX1 + CBW) { clipTap (x < CBX1 ? 0 : 1); return true; }   // [modcopy]
        const int i = rowAt (y);
        if (i < 0) return y > 100 && y < 391;
        modpg::edit().row = i; hdrFocus = -1;
        if (x >= SX && x < SX + SW) openSource (i, false);
        else if (x >= DX && x < DX + DW) openDest (i);
        else if (x >= AX - 8 && x < AX + AW + 8 && tb.r[i].src != mod::mx::SNone) { dragRow = i; amountAt (x); }
        else if (x >= VX && x < VX + VW && tb.r[i].src != mod::mx::SNone) openSource (i, true);
        repaintAll();
        return true;
    }
    bool touchDrag (int x, int y) override
    {
        if (list.open && pickDrag) { pickerDrag (y); return true; }      // [modpick]
        if (dragRow < 0) return false; amountAt (x); return true;
    }
    void touchUp() override
    {
        if (list.open && pickDrag) { pickerUp(); repaintAll(); return; } // [modpick]
        if (dragRow >= 0) { dragRow = -1; modpg::save (app, app.model.selected, tb); }
    }

    void encoders (const panel_state_t& ps) override
    {
        if (list.open) { if (const int d = ps.enc_delta[6]; d != 0) { list.move (d); repaintAll(); } return; }
        if (const int d = ps.enc_delta[6]; d != 0)                         // [modenc] user 2026-12-14: the big encoder
        {                                                                  // did nothing on the table: it picks the row
            auto& ed = modpg::edit();
            ed.row = juce::jlimit (0, mod::mx::kRows - 1, ed.row + (d > 0 ? 1 : -1));
            repaintAll();
        }
        bool changed = false, moved = false;
        modpg::edit().knobs (app, ps, tb, changed, moved);
        if (changed) modpg::save (app, app.model.selected, tb);
        if (changed || moved) repaintAll();
    }
    void tick() override
    {
        if (app.model.selected != lastTrack)
        {
            lastTrack = app.model.selected; list.open = false;
            tracks::refreshTrackMenu (app);                                // [bugfix] 11.3: a MIDI / THRU / PLUGIN track has
            if (! app.tm.mod_split) { back(); return; }                    // no MOD table (enter() bounces the same way)
            tb = modpg::load (app, lastTrack); repaintAll(); return;
        }
        if (seenGen != modpg::gen()) { seenGen = modpg::gen(); const auto n = modpg::load (app, app.model.selected); if (! modpg::same (n, tb)) { tb = n; repaintAll(); } }   // [push2xy] Push edited it
        if (toastUntil > 0.0 && app.nowSec() > toastUntil) { toastUntil = 0.0; repaintAll(); }   // [modcopy] message gone
        if (auto& k = modpg::clip(); k.undoTrack >= 0 && app.nowSec() > k.undoUntil) { k.undoTrack = -1; repaint ({ CBX0, CBY, CBX1 + CBW - CBX0, CBH }); }   // [modcopy] UNDO over
        const double now = app.nowSec();                                   // NOW follows the pad
        if (now - lastNow < 1.0 / 30.0) return;
        lastNow = now;
        auto& p = app.engine.xy();
        const float sx = p.shownX.load(), sy = p.shownY.load();
        if (sx == nowX && sy == nowY) return;
        nowX = sx; nowY = sy;
        repaint ({ NX, Y0, NW, mod::mx::kRows * PITCH });
    }

private:
    // [modcopy] COPY / PASTE buttons on the MOD MATRIX line (right), 74 x 24
    static constexpr int CBY = 104, CBH = 24, CBW = 74, CBX0 = 628, CBX1 = 708, CBXY = 548;   // XY PAD left of COPY
    bool undoShown() const { const auto& k = modpg::clip(); return k.undoTrack == (app.model.selected & 15) && app.nowSec() <= k.undoUntil; }
    // [modmatrix] XY PAD: to the pad from the table (user 2026-12-14: no way to XY from the TRACK MENU's MOD table);
    // opened from XY it simply goes back there, else XY's BACK returns here
    void openXy()
    {
        if (fromXy()) { back(); return; }
        app.xyFrom = PageId::ModFull;
        app.go (PageId::Xy);
    }
    void walkClipButtons (emit_fn e, void* c)
    {
        box (e, c, CBXY, CBY, CBW, CBH, 0xffff7a1au, 0xff2a1a10u);
        text (e, c, "XY PAD", CBXY, CBY + 16, CBW, 11, 0xfff3ede7u, 1);
        const auto& k = modpg::clip();
        const bool canPaste = k.from >= 0 || undoShown();
        const bool any = ! mod::mx::emptyTable (tb);
        box (e, c, CBX0, CBY, CBW, CBH, any ? 0xff5e544du : 0xff2a3035u, 0xff121110u);
        text (e, c, "COPY", CBX0, CBY + 16, CBW, 11, any ? 0xfff3ede7u : 0xff4a423du, 1);
        const juce::String pl = undoShown() ? juce::String ("UNDO") : k.from >= 0 ? "PASTE T" + juce::String (k.from + 1) : juce::String ("PASTE");
        box (e, c, CBX1, CBY, CBW, CBH, undoShown() ? 0xffff7a1au : canPaste ? 0xff5e544du : 0xff2a3035u, undoShown() ? 0xff2a1a10u : 0xff121110u);
        text (e, c, pl, CBX1, CBY + 16, CBW, 11, canPaste ? 0xfff3ede7u : 0xff4a423du, 1);
    }
    // [modcopy] a short message over the table after COPY / PASTE / UNDO (user 2026-12-14), 1.5 s, taps pass through
    juce::String toastText;
    double toastUntil = 0.0;
    void toast (const juce::String& s) { toastText = s; toastUntil = app.nowSec() + 1.5; }
    void walkToast (emit_fn e, void* c)
    {
        if (toastUntil <= 0.0 || app.nowSec() > toastUntil) return;
        const int w = 420, h = 52, x = (SCREEN_W - w) / 2, y = 236;
        box (e, c, x, y, w, h, 0xffff7a1au, 0xf0140d08u);
        text (e, c, toastText, x + 12, y + 33, w - 24, 18, 0xfff3ede7u, 1);
    }
    void clipTap (int which)
    {
        auto& k = modpg::clip();
        const int t = app.model.selected & 15;
        if (which == 0)
        {
            if (mod::mx::emptyTable (tb)) return;
            k.tb = tb; k.from = t; k.undoTrack = -1;
            int n = 0; for (auto& r : tb.r) n += r.src != mod::mx::SNone;
            toast ("COPIED TRACK " + juce::String (t + 1) + " - " + juce::String (n) + (n == 1 ? " ROW" : " ROWS"));
            logLine ("mod: copied track " + juce::String (t + 1));
        }
        else if (undoShown())
        {
            tb = k.undo; k.undoTrack = -1;
            modpg::save (app, t, tb);
            toast ("PASTE UNDONE - TRACK " + juce::String (t + 1));
            logLine ("mod: paste undone on track " + juce::String (t + 1));
        }
        else if (k.from >= 0)
        {
            k.undo = tb; k.undoTrack = t; k.undoUntil = app.nowSec() + 5.0;
            tb = k.tb;
            for (auto& r : tb.r) r = mod::mx::sanitize (r);
            modpg::save (app, t, tb);
            toast ("PASTED TRACK " + juce::String (k.from + 1) + " > TRACK " + juce::String (t + 1));
            logLine ("mod: pasted track " + juce::String (k.from + 1) + " -> track " + juce::String (t + 1));
        }
        repaintAll();
    }
    mod::mx::Table tb {};
    int lastTrack = -1, dragRow = -1; unsigned seenGen = 0;
    int hdrFocus = -1;                                                    // [bugfix] FBack..FPaste focused, -1 = a row
    void walkHdrFocus (emit_fn e, void* c)
    {
        int x, y, w, h;
        switch (hdrFocus)
        {
            case FBack:  if (fromXy()) return; x = 18; y = 36; w = 71; h = 50; break;
            case FXy:    x = CBXY; y = CBY; w = CBW; h = CBH; break;
            case FCopy:  x = CBX0; y = CBY; w = CBW; h = CBH; break;
            case FPaste: x = CBX1; y = CBY; w = CBW; h = CBH; break;
            default:     return;
        }
        fill (e, c, x - 2, y - 2, w + 4, 2, 0xffffffffu); fill (e, c, x - 2, y + h, w + 4, 2, 0xffffffffu);
        fill (e, c, x - 2, y, 2, h, 0xffffffffu);         fill (e, c, x + w, y, 2, h, 0xffffffffu);
    }
    songui::List list;
    int listKind = 0, listRow = 0;                                        // 1 SOURCE, 2 VIA, 3 DESTINATION
    double lastNow = 0; float nowX = -1, nowY = -1;

    static int rowAt (int y) { if (y < Y0 || y >= Y0 + mod::mx::kRows * PITCH) return -1; const int i = (y - Y0) / PITCH; return (y - Y0) % PITCH < RH ? i : -1; }
    void amountAt (int x)
    {
        auto& r = tb.r[dragRow];
        r.amount = juce::jlimit (-1.0f, 1.0f, std::round (((float) (x - AX) / AW * 2.0f - 1.0f) * 100.0f) / 100.0f);
        repaint ({ AX - 8, Y0 + dragRow * PITCH, AW + 60, RH });
        repaint ({ 0, 391, SCREEN_W, 89 });
    }
    // [modpick] the lists: every entry kept (all), the drop-down shows the ones matching SEARCH (rebuild)
    struct Entry { juce::String label, section; bool hdr; int value; bool offFx = false; };   // [modfx] offFx: an FX param of an effect not in its slot
    std::vector<Entry> all;
    int curVal = 0;
    bool searching = false;
    popup_t kb {};
    void openSource (int i, bool via)
    {
        all.clear();
        all.push_back ({ "NONE", {}, false, -1 });
        all.push_back ({ "XY PAD", {}, true, -9 });
        for (int s = mod::mx::PadX; s <= mod::mx::PadCircle; ++s) all.push_back ({ mod::mx::srcName (s), "XY PAD", false, s });
        all.push_back ({ "THIS TRACK", {}, true, -9 });
        for (int s = mod::mx::Lfo; s < mod::mx::kSrcCount; ++s) all.push_back ({ mod::mx::srcName (s), "THIS TRACK", false, s });
        listKind = via ? 2 : 1; listRow = i; curVal = via ? tb.r[i].via : tb.r[i].src;
        searching = false; rebuild();
    }
    void openDest (int i)
    {
        all.clear();
        int ids[mod::kMaxDests];
        const int n = modpg::destIds (app, app.model.selected, ids, mod::kMaxDests);   // [modmidi] the track type's list
        juce::String section = "-";
        for (int k = 1; k < n; ++k)                                        // NONE is not a destination here (clear = SOURCE NONE)
        {
            char l[64], sh[16]; mod::destNames (ids[k], l, sizeof l, sh, sizeof sh);
            juce::String name (l), sec;
            if (mod::midiSlotOf (ids[k]) >= 0)                             // [modmidi] "MIDI CC1 > FILTER CUTOFF"
                name = modmidi::name (tracks::track (app, app.model.selected & 15), modpg::slotWord (app, app.model.selected, mod::midiSlotOf (ids[k])), ids[k], true);
            if (name.contains (" > ")) { sec = name.upToFirstOccurrenceOf (" > ", false, false); name = name.fromFirstOccurrenceOf (" > ", false, false); }
            if (sec.isNotEmpty() && sec != section) { all.push_back ({ sec, {}, true, -1 }); section = sec; }
            all.push_back ({ name, section == "-" ? juce::String() : section, false, ids[k] });
        }
        // [modfx] user 2026-12-14: an FX destination does nothing unless that effect is in the slot: list only the
        // effects in this track's FX1 / FX2 / FX3 (heads read "FX1 : DELAY", an empty slot "FX2 : NONE"); the row's own
        // destination always stays; SHOW ALL FX lists every effect (planning for another scene)
        const int t = app.model.selected & 15;
        curVal = tb.r[i].dest;                                            // (kept visible below)
        juce::String slotName[3];
        for (int s = 0; s < 3; ++s)
        {
            const auto tn = fxtree::typeName (fxtree::node (app, t, s));
            const auto* d = ::fx::extra (tn.toRawUTF8());
            slotName[s] = d != nullptr && d->type != nullptr ? juce::String (d->type->displayName) : juce::String ("NONE");
        }
        for (auto& en : all)
        {
            if (en.hdr)
            {
                if (en.label.length() == 3 && en.label.startsWith ("FX"))
                {
                    const int si = (int) (en.label.getLastCharacter() - '1');
                    if (si >= 0 && si < 3) en.label = en.label + " : " + slotName[si];
                }
                continue;
            }
            en.offFx = ! fxInSlot (t, en.value) && en.value != curVal;
        }
        listKind = 3; listRow = i; curVal = tb.r[i].dest;
        searching = false; rebuild();
    }
    bool showAllFx = false;
    // is FX destination id one of the effect now in its slot (current scene)? Non-FX ids: always
    bool fxInSlot (int t, int id)
    {
        int slot = -1, off = -1, uid = 0;
        if (id >= 100 && id < 400) { slot = id / 100 - 1; off = id % 100; }
        else if (id >= ::fx::kExtDestFirst && id < 1000) { const int r = id - ::fx::kExtDestFirst; uid = r / 36 + 1; slot = (r % 36) / 12; }
        else if (::fx::isExtDest (id)) { const int r = id - ::fx::kLoadDestFirst; uid = ::fx::kLoadedUid + r / 36 + 1; slot = (r % 36) / 12; }   // [airwindows]
        else return true;
        if (slot < 0 || slot > 2) return true;
        const auto tn = fxtree::typeName (fxtree::node (app, t, slot));
        const auto* d = ::fx::extra (tn.toRawUTF8());
        if (d == nullptr) return false;                                   // empty slot (Off)
        if (uid > 0) return d->uid == uid;
        if (d->uid != 0 || d->lfoOffBase < 0) return false;
        if (d->lfoOffBase == 26 && off >= 97) return true;                // [lofidust] LO-FI's texture (fx/Mod.h 97..99)
        int ne = 0; const auto* fe = mod::fxEffects (ne);
        for (int k = 0; k < ne; ++k) if (fe[k].first == d->lfoOffBase) return off >= fe[k].first && off < fe[k].first + fe[k].count;
        return false;
    }
    // [modpick] the drop-down from `all`: with SEARCH, only entries whose "section name" holds every typed word (and
    // their section heads); the list sits above the keyboard then
    static constexpr int PX = 110, PW = 580, PROW = 28, PY0 = 24;         // songpages.c POP_X / POP_W / POP_ROW
    static constexpr int kStripX = 696, kStripW = 92;                      // section shortcuts (DESTINATION, right)
    int visibleRows() const { return searching ? 8 : listKind == 3 ? 14 : 12; }
    juce::String titleText;
    void rebuild()
    {
        const auto words = juce::StringArray::fromTokens (juce::String (kb.text).toLowerCase(), " ", "");
        list.clear();
        for (size_t k = 0; k < all.size(); ++k)
        {
            const auto& en = all[k];
            if (en.hdr)
            {   // a head stays when one of its entries matches
                bool any = ! searching || words.isEmpty();
                for (size_t m = k + 1; ! any && m < all.size() && ! all[m].hdr; ++m) any = (! all[m].offFx || showAllFx) && matches (all[m], words);
                if (any) list.add (en.label, true, en.value);
                continue;
            }
            if (en.offFx && ! showAllFx) continue;                       // [modfx]
            if (! searching || words.isEmpty() || matches (en, words)) list.add (en.label, false, en.value);
        }
        if (list.rows.isEmpty()) list.add ("NO MATCH", true, -9);
        static const char* names[4] = { "", "SOURCE", "VIA", "DESTINATION" };
        titleText = searching ? juce::String (names[listKind]) + ":  " + juce::String (kb.text).toUpperCase() + "_" : juce::String (names[listKind]);
        list.show (titleText.toRawUTF8(), PY0, visibleRows(), curVal);
        if (list.header[(size_t) list.pop.cursor]) list.move (1);         // never rest on a head
    }
    static bool matches (const Entry& en, const juce::StringArray& words)
    {
        const auto hay = (en.section + " " + en.label).toLowerCase();
        for (auto& w : words) if (! hay.contains (w)) return false;
        return true;
    }
    // the section shortcuts: one per distinct head (first occurrence), as many rows as fit beside the list
    std::vector<std::pair<juce::String, int>> sections() const
    {
        std::vector<std::pair<juce::String, int>> s;
        if (listKind != 3 || searching) return s;
        for (size_t k = 0; k < all.size(); ++k)
            if (all[k].hdr)
            {
                bool dup = false; for (auto& q : s) dup |= q.first == all[k].label;
                if (! dup) s.push_back ({ all[k].label, (int) k });
            }
        return s;
    }
    int listH() const { return 43 + list.pop.visible * PROW; }
    juce::Rectangle<int> searchBtn() const { return { PX + PW - 116, PY0 + 5, 104, 28 }; }
    juce::Rectangle<int> allFxBtn() const { return { PX + PW - 252, PY0 + 5, 130, 28 }; }   // [modfx]
    juce::Rectangle<int> stripBtn (int k, int n) const { const int h = listH() / juce::jmax (1, n); return { kStripX, PY0 + k * h, kStripW, h - 4 }; }
    void walkPicker (emit_fn e, void* c)
    {
        if (listKind == 3)
        {
            const auto b = searchBtn();
            box (e, c, b.getX(), b.getY(), b.getWidth(), b.getHeight(), searching ? 0xffff7a1au : 0xff8b9aa6u, searching ? 0xff2a1a10u : 0xff1d2a33u);
            text (e, c, searching ? "DONE" : "SEARCH", b.getX(), b.getY() + 19, b.getWidth(), 13, 0xffffffffu, 1);
            if (! searching)
            {
                const auto a = allFxBtn();
                box (e, c, a.getX(), a.getY(), a.getWidth(), a.getHeight(), showAllFx ? 0xffff7a1au : 0xff8b9aa6u, showAllFx ? 0xff2a1a10u : 0xff1d2a33u);
                text (e, c, showAllFx ? "THIS TRACK'S FX" : "SHOW ALL FX", a.getX(), a.getY() + 19, a.getWidth(), 13, 0xffffffffu, 1);
            }
        }
        const auto s = sections();
        for (int k = 0; k < (int) s.size(); ++k)
        {
            const auto r = stripBtn (k, (int) s.size());
            box (e, c, r.getX(), r.getY(), r.getWidth(), r.getHeight(), 0xff31495au, 0xff0d1418u);
            text (e, c, s[(size_t) k].first.upToFirstOccurrenceOf (" :", false, false).replace ("ENVELOPE", "ENV"), r.getX() + 4, r.getCentreY() + 5, r.getWidth() - 8, 11, 0xffd6dde2u, 1);
        }
        if (searching) kbd_walk (&kb, 0, 312, e, c);
    }
    // touch on the open list: tap a row = choose it, drag = scroll, shortcuts jump, keys type, outside = close
    int pickDownY = 0, pickTop = 0, pickRow = -1;
    bool pickDrag = false, pickMoved = false;
    bool pickerTouch (int x, int y)
    {
        if (searching && y >= 312) { if (kbd_apply (&kb, kbd_key_at (&kb, 0, 312, x, y), 24)) rebuild(); repaintAll(); return true; }
        if (listKind == 3 && ! searching && allFxBtn().contains (x, y)) { showAllFx = ! showAllFx; rebuild(); repaintAll(); return true; }   // [modfx]
        if (listKind == 3 && searchBtn().contains (x, y))
        {
            searching = ! searching;
            std::memset (kb.text, 0, sizeof kb.text); kb.caret = 0; kb.layer = 0; kb.caps = 0; kb.kind = POP_NAME;
            rebuild(); repaintAll(); return true;
        }
        const auto s = sections();
        for (int k = 0; k < (int) s.size(); ++k)
            if (stripBtn (k, (int) s.size()).contains (x, y))
            {   // jump: the head at the top, the cursor on its first entry
                int at = -1;
                for (int r = 0; r < list.rows.size(); ++r) if (list.header[(size_t) r] && list.rows[r] == s[(size_t) k].first) { at = r; break; }
                if (at >= 0)
                {
                    list.pop.cursor = juce::jmin (at + 1, list.pop.n - 1);
                    list.pop.top = juce::jlimit (0, juce::jmax (0, list.pop.n - list.pop.visible), at);
                }
                repaintAll(); return true;
            }
        if (x >= PX && x < PX + PW && y >= PY0 + 39 && y < PY0 + listH())
        {
            pickDrag = true; pickMoved = false; pickDownY = y; pickTop = list.pop.top;
            const int r = list.pop.top + (y - PY0 - 39) / PROW;
            pickRow = r < list.pop.n ? r : -1;
            return true;
        }
        if (x >= PX && x < PX + PW && y >= PY0 && y < PY0 + listH()) return true;   // the title bar
        list.open = false; searching = false; repaintAll();                    // outside: close (as BACK)
        return true;
    }
    void pickerDrag (int y)
    {
        const int dy = y - pickDownY;
        if (std::abs (dy) > 10) pickMoved = true;
        if (! pickMoved) return;
        const int top = juce::jlimit (0, juce::jmax (0, list.pop.n - list.pop.visible), pickTop - (int) std::lround ((double) dy / PROW));
        if (top == list.pop.top) return;
        list.pop.top = top;
        if (list.pop.cursor < top) list.move (top - list.pop.cursor);
        if (list.pop.cursor >= top + list.pop.visible) list.move (top + list.pop.visible - 1 - list.pop.cursor);
        repaintAll();
    }
    void pickerUp()
    {
        if (! pickMoved && pickRow >= 0 && ! list.header[(size_t) pickRow]) { list.pop.cursor = pickRow; searching = false; choose(); }
        pickDrag = false; pickRow = -1;
    }
    int quickRow = -1;                                                     // [push2mod]
    void choose()
    {
        if (list.header[(size_t) list.pop.cursor]) return;                // [modpick] a head / NO MATCH
        searching = false; quickRow = -1;
        const int v = list.selected();
        auto& r = tb.r[listRow];
        list.open = false;
        if (listKind == 1)
        {
            if (v < 0) r = mod::mx::Row {};
            else { if (r.src == mod::mx::SNone && r.dest == mod::None) r.amount = 0.5f; r.src = (int8_t) v; }
            modpg::save (app, app.model.selected, tb);
            if (v >= 0 && r.dest == mod::None) { openDest (listRow); repaintAll(); return; }   // a new row: on to its DESTINATION
        }
        else if (listKind == 2) { r.via = (int8_t) v; modpg::save (app, app.model.selected, tb); }
        else if (listKind == 3)
        {
            r.dest = (int16_t) v;
            if (r.src == mod::mx::SNone) { r.src = mod::mx::PadX; r.amount = 0.5f; }
            modpg::save (app, app.model.selected, tb);
        }
        logLine ("MOD row " + juce::String (listRow + 1) + ": " + modpg::srcText (r.src) + " -> " + modpg::destLong (app, app.model.selected, r.dest) + " " + modpg::amountText (r.amount));
        repaintAll();
    }

    void walkRow (emit_fn e, void* c, int i)
    {
        const auto& r = tb.r[i];
        const int y = Y0 + i * PITCH;
        const bool sel = i == modpg::edit().row;
        const bool empty = r.src == mod::mx::SNone;
        if (sel) { fill (e, c, 12, y - 1, 776, RH + 2, 0xffff7a1au); fill (e, c, 13, y, 774, RH, 0xff1c120bu); }
        else if (i % 2 == 0) fill (e, c, 12, y, 776, RH, 0xff0a0909u);
        if (empty)
        {
            box (e, c, SX, y + 4, SW, 18, 0xff2a3035u, 0xff050505u);
            text (e, c, "+ ADD", SX + 10, y + 17, SW - 20, 11, 0xff5e544du);
            return;
        }
        const bool pad = r.src <= mod::mx::PadCircle;
        box (e, c, SX, y + 4, SW, 18, pad ? 0xffff7a1au : 0xff3a332eu, pad ? 0xff2a1a10u : 0xff121110u);
        if (pad) { text (e, c, "XY", SX + 9, y + 17, 20, 9, 0xffff7a1au); text (e, c, mod::mx::srcName (r.src), SX + 30, y + 17, SW - 46, 11, 0xfff3ede7u); }
        else text (e, c, mod::mx::srcName (r.src), SX + 10, y + 17, SW - 26, 11, 0xfff3ede7u);
        caret (e, c, SX + SW - 12, y + 11);
        box (e, c, DX, y + 4, DW, 18, r.dest == mod::None ? 0xffff7a1au : 0xff3a332eu, 0xff121110u);
        text (e, c, modpg::destLong (app, app.model.selected, r.dest), DX + 10, y + 17, DW - 26, 11, r.dest == mod::None ? 0xffff7a1au : 0xfff3ede7u);
        caret (e, c, DX + DW - 12, y + 11);
        // AMOUNT: a centre line, the bar from the centre (ember +, ice -), the number
        const int mid = AX + AW / 2;
        fill (e, c, AX, y + 12, AW, 2, 0xff2a2522u);
        fill (e, c, mid, y + 6, 1, 14, 0xff4a423du);
        const int end = mid + (int) std::lround (AW * 0.5f * r.amount);
        fill (e, c, juce::jmin (mid, end), y + 10, std::abs (end - mid), 6, r.amount < 0 ? 0xff9fc3d6u : 0xffff7a1au);
        text (e, c, modpg::amountText (r.amount), AX + AW + 4, y + 17, 40, 12, 0xffffffffu, 2);
        if (r.via == mod::mx::SNone) text (e, c, "-", VX + 10, y + 17, 20, 12, 0xff4a423du);
        else
        {
            const bool vp = r.via <= mod::mx::PadCircle;
            box (e, c, VX, y + 4, VW, 18, vp ? 0xffff7a1au : 0xff3a332eu, vp ? 0xff2a1a10u : 0xff121110u);
            text (e, c, mod::mx::srcName (r.via), VX + 8, y + 17, VW - 20, 10, 0xfff3ede7u);
        }
        // NOW: XY-pad rows follow the pad (other sources are per voice / per note)
        fill (e, c, NX, y + 11, NW, 4, 0xff1d1a18u);
        if (pad || (r.via != mod::mx::SNone && r.via <= mod::mx::PadCircle))
        {
            auto& p = app.engine.xy();
            const float X = 2.0f * p.shownX.load() - 1.0f, Y = 2.0f * p.shownY.load() - 1.0f, D = juce::jmin (1.0f, std::hypot (X, Y));
            const float C = D > 1.0e-6f ? (D >= 0.15f ? 1.0f : D / 0.15f) * 0.5f * (1.0f - X / std::hypot (X, Y)) : 0.0f;
            float s[mod::mx::kSrcCount] {}; s[0] = X; s[1] = Y; s[2] = D; s[3] = C;
            if (! pad) s[r.src] = 1.0f;                                       // a non-pad source shown at full, scaled by the pad VIA
            const float a = juce::jlimit (-1.0f, 1.0f, mod::mx::rowAmount (r, s));
            const int m2 = NX + NW / 2, e2 = m2 + (int) std::lround (NW * 0.5f * a);
            fill (e, c, juce::jmin (m2, e2), y + 11, juce::jmax (2, std::abs (e2 - m2)), 4, 0xffffd6a3u);
        }
    }

    static void caret (emit_fn e, void* c, int x, int y) { fill (e, c, x, y, 7, 1, 0xff8b8079u); fill (e, c, x + 1, y + 1, 5, 1, 0xff8b8079u); fill (e, c, x + 2, y + 2, 3, 1, 0xff8b8079u); fill (e, c, x + 3, y + 3, 1, 1, 0xff8b8079u); }
    static void box (emit_fn e, void* c, int x, int y, int w, int h, uint32_t edge, uint32_t in)
    { fill (e, c, x, y, w, h, edge); fill (e, c, x + 1, y + 1, w - 2, h - 2, in); }
    static void fill (emit_fn e, void* c, int x, int y, int w, int h, uint32_t argb)
    {
        draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; e (c, &o);
    }
    static void text (emit_fn e, void* c, const juce::String& s, int x, int base, int w, int size, uint32_t argb, int align = 0)
    {
        draw_op_t o {}; o.kind = OP_TEXT; o.text = s.toRawUTF8(); o.x = x; o.y = base; o.w = w; o.h = size + 4; o.size = size; o.xscale = 90;
        o.argb = argb; o.align = align; o.ellipsis = 1; o.clip_y = base - size; e (c, &o);
    }
};
