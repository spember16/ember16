// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midifx] TRACK MENU > MIDI FX1 / FX2 / FX3 (MIDI / AS-1 tracks; user 2026-11-30): PageId::TmMfx1..3 = the hub with the
// row focused + the slot's six knobs in the dock, PageId::MfxFull1..3 = the full page (the FX page's look: icon + name,
// six knobs, SELECT FX) with the MIDI FX picker as a popup on it. Drawing: src/fxpage.c (fxpage_walk / fxpicker_walk,
// own_tab "MIDI FXn"), tree: mfx/Tree.h, engine: mfx/Core.h via Engine::midiFx(). Design: docs/MIDI_FX.md.
//   - hub: a tap on a row = its dock; a tap on the focused row = the full page; BYPASS mode: a tap toggles the slot's
//     bypass (row dimmed, the slot passes notes through).
//   - knobs 1-6 = params 0..5; SHIFT held = params 6..11 (NOTE ECHO: SYNC / TIME MS); SHIFT on a page without a SHIFT
//     layer = fine steps. A knob the effect does not use in its current mode is blank (e.g. GATE FIXED in SCALE mode).
//   - no step locks / modulation destinations yet (docs/MIDI_FX.md "Not yet").
#pragma once
#include "PushListKit.h"           // [push2flow] the Push list browser
#include "../Page.h"
#include "../Log.h"
#include "TrackShared.h"
extern "C" {
#include "../../../src/fxpage.h"
}
#include "../fx/FxIcon.h"
#include "../mfx/FreezeOps.h"                       // [freeze]
extern "C" {
#include "../../../src/project.h"                   // [freeze] stock popups (confirm / report)
}

class MidiFxPage final : public Page
{
public:
    MidiFxPage (AppContext& c, int slot_, bool full_) : Page (c), slot (slot_), full (full_)
    {
        std::vector<fx::IconFn> fns;
        for (int i = 0; i < mfx::Registry::get().n; ++i) if (const auto* d = mfx::Registry::get().defs[i]; d->icon != nullptr && fxicon_mfx (d->uid) < 0) fns.push_back (d->icon);
        fx::warmIcons (std::move (fns));
    }
    const char* title() const override
    {
        static const char* t[2][3] = { { "TRACK MENU > MIDI FX1", "TRACK MENU > MIDI FX2", "TRACK MENU > MIDI FX3" },
                                       { "MIDI FX1 PAGE", "MIDI FX2 PAGE", "MIDI FX3 PAGE" } };
        return t[full ? 1 : 0][slot];
    }
    bool popupOpen() const override { return picking || pop.kind != POP_NONE || popParam >= 0; }   // [freeze] + its popups; [uipolish] list
    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        app.tm.title_pic = nullptr;
        tracks::refreshTrackMenu (app);
        if ((app.tm.kind < 2 && ! plugT()) || ! feat::on (feat::MidiFx)) { app.go (PageId::TrackMenu); return; }   // MIDI / AS-1 only (user scope), as MidiPage; [package]
        if (plugT() && ! full) { app.go (fullPage()); return; }             // [plugnotes] a PLUGIN track: the full page (PLUGIN > NOTES)
        app.tm.focus = trackmenu_mfx_focus (slot);
        lastTrack = app.model.selected;
        picking = false;
        mfxui::push (app, track());                                         // MASTER KEY may have changed meanwhile
        refresh();
    }
    void leave() override { picking = false; pop.kind = POP_NONE; popParam = -1; }
    // [push2flow] the Push list browser: a box's drop-down, else the MIDI FX picker; Add Device = SELECT FX
    bool pushList (PushList& l) override
    {
        if (pop.kind != POP_NONE) return false;
        if (popParam >= 0) return pushlist::fromPop (vm, l);
        if (! picking) return false;
        pushlist::fromGrid (pm, "SELECT MIDI FX", l);
        return true;
    }
    void pushListRow (int i, char* out, int n, bool& ok) override { if (popParam >= 0) pushlist::popRow (vm, i, out, n, ok); else pushlist::gridRow (pm, i, out, n, ok); }
    void pushListMove (int i) override { if (popParam >= 0) pushlist::popMove (vm, i); else if (picking) pushlist::gridMove (pm, i); repaintAll(); }
    void pushListChoose() override { if (popParam >= 0) commitList(); else if (picking) pickTile (pushlist::gridCursor (pm)); }
    bool pushOpenPicker() override { if (! full) return false; if (! picking) openPicker(); return true; }
    const char* pushName() override { return vm.name != nullptr ? vm.name : ""; }   // [pushlook2]
    // [pushctl] the full page's buttons on Push's upper row; the FREEZE popup's two buttons while it is up
    bool pushControls (PushControl (&c)[kPushControls], const char** notice) override
    {
        if (! full || app.project == nullptr) return false;
        if (pop.kind != POP_NONE)
        {
            for (int i = 0; i < 2; ++i) if (pop.buttons[i] != nullptr) pushctl::put (c[i], 100 + i, pop.buttons[i]);
            if (notice != nullptr) *notice = pop.lines[0] != nullptr ? pop.lines[0] : pop.title;
            return true;
        }
        pushctl::fromFx (vm, c);
        if (feat::on (feat::Freeze)) { pushctl::put (c[6], pushctl::kFreeze, "FREEZE"); c[6].dim = vm.freeze_dim != 0; }
        return true;
    }
    void pushControl (int id) override
    {
        if (! full || app.project == nullptr || picking || popParam >= 0) return;
        if (pop.kind != POP_NONE) { if (id == 100 || id == 101) popButton (id - 100); return; }
        if (id == pushctl::kSelectFx) openPicker();
        else if (id == pushctl::kFreeze) freeze (app.held ("shift"));
        else if (const int h = id - pushctl::kBox - FXHIT_L0; h >= 0 && h < vm.n_list) openList (vm.list[h].param);
    }
    void treeEdited() override { if (picking || vm.pop_open || pop.kind != POP_NONE) return; tracks::refreshTrackMenu (app); refresh(); repaintAll(); }   // [pushpage]
    void tick() override
    {
        const bool sh = app.held ("shift");
        if (app.model.selected != lastTrack || (app.tm.kind < 2 && ! plugT()))
        {
            lastTrack = app.model.selected; tracks::refreshTrackMenu (app);
            popParam = -1;                                                  // [uipolish] a drop-down never commits into another track
            if (app.tm.kind < 2 && ! plugT()) { picking = false; app.go (PageId::TrackMenu); return; }   // not a MIDI / AS-1 / PLUGIN track (any more)
            refresh(); repaintAll(); return;
        }
        if (sh != shift) { shift = sh; refresh(); repaintBody(); }
        if (app.seq != nullptr)                                             // [freeze] another pattern plays: its flag
            if (const int key = app.seq->currentScene() * 64 + app.seq->currentPattern(); key != lastPatKey)
            { lastPatKey = key; refresh(); repaintAll(); }
    }
    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            fxpage_walk (&vm, e, c);
            if (vm.pop_open) fxpage_pop_walk (&vm, e, c);                     // [uipolish] a box's drop-down
            if (picking) fxpicker_walk (&pm, e, c);
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);           // [freeze]
        });
    }
    bool button (const char* n, bool down) override
    {
        if (pop.kind != POP_NONE && (! std::strcmp (n, "play") || ! std::strcmp (n, "stop"))) return false;   // [freeze] listen before UNDO
        if (down && pop.kind != POP_NONE)                                   // [freeze] BACK = the left button, selector = OK / the right
        {
            if (! std::strcmp (n, "back")) { popButton (0); return true; }
            if (! std::strcmp (n, "selector")) { popButton (pop.kind == POP_MESSAGE ? 0 : 1); return true; }
            return true;
        }
        if (down && popParam >= 0)                                          // [uipolish] the drop-down (modal)
        {
            if (! std::strcmp (n, "back")) { closeList(); return true; }
            if (! std::strcmp (n, "selector")) { commitList(); return true; }
            return true;
        }
        if (down && ! picking && ! std::strcmp (n, "selector") && app.held ("shift") && feat::on (feat::Freeze)) { freeze (false); return true; }   // [freeze] SHIFT + push
        if (! down || std::strcmp (n, "back")) return false;
        if (picking) { picking = false; repaintAll(); return true; }
        app.go (full ? dockPage() : PageId::TrackMenu);
        return true;
    }
    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE)                                            // [freeze]
        {
            char key[64] {};
            if (popup_hit (&pop, x, y, key, sizeof key))
            {
                const juce::String k (key);
                if (k.startsWith ("bt_1_")) popButton (0);
                else if (k.startsWith ("bt_2_")) popButton (1);
            }
            return true;
        }
        if (picking) return pickerTouch (x, y);
        if (popParam >= 0)                                                   // [uipolish] rows only (modal)
        {
            const int r = fxpage_pop_row_at (&vm, x, y);
            if (r >= 0) { if (r == vm.pop_cursor) commitList(); else { vm.pop_cursor = listCursor = r; repaintAll(); } }
            return true;
        }
        if (full && feat::on (feat::Freeze) && fxpage_hit_freeze (x, y)) { freeze (app.held ("shift")); return true; }   // [freeze] SHIFT: replace this pattern
        if (full) if (const int h = fxpage_ctl_hit (&vm, x, y); h >= FXHIT_L0) { openList (vm.list[h - FXHIT_L0].param); return true; }   // [uipolish]
        if (y < 391 && app.held ("shift") && feat::on (feat::Freeze) && trackmenu_mfx_slot (trackmenu_hit (&app.tm, x, y)) >= 0 && ! full)   // [freeze] SHIFT + row
        {
            mfxui::togglePatternOff (app); refresh(); repaintAll(); return true;
        }
        if (full)
        {
            if (fxpage_hit_back (x, y)) { app.go (dockPage()); return true; }
            if (fxpage_hit_selectfx (x, y)) { openPicker(); return true; }
            return y < 391;
        }
        if (y >= 391) return false;
        const int f = trackmenu_hit (&app.tm, x, y);
        if (f == trackmenu_mfx_focus (slot) && ! app.tm.bypass_mode) { app.go (fullPage()); return true; }
        const bool r = tracks::trackMenuTouch (app, x, y, PageId::TrackMenu);
        refresh(); repaintAll();
        return r;
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (pop.kind != POP_NONE) return {};                                 // [freeze]
        if (picking)
            return fxpicker_hit (&pm, x, y) >= 0 ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
        if (popParam >= 0) return fxpage_pop_row_at (&vm, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};   // [uipolish]
        if (full)
            return fxpage_hit_back (x, y) || fxpage_hit_selectfx (x, y) || (! vm.freeze_dim && feat::on (feat::Freeze) && fxpage_hit_freeze (x, y))
                   || fxpage_ctl_hit (&vm, x, y) != FXHIT_NONE ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
        if (y >= 391) return {};
        return buttonIf ([&] (juce::Rectangle<int>& r, float& a, juce::Rectangle<int>& h) { return tracks::trackMenuButton (app, x, y, r, a, h); });
    }
    void focusMoved (int id) override { tracks::hubFocusMoved (app, id); }
    // [freeze] SHIFT + push on a MIDI FX row (the hub's selector walk takes SHIFT pushes too): FREEZE TO PATTERN
    bool focusPush (int id) override
    {
        if (picking || pop.kind != POP_NONE || popParam >= 0 || ! app.held ("shift") || trackmenu_mfx_slot (id) < 0 || ! feat::on (feat::Freeze)) return false;
        freeze (false);
        return true;
    }
    bool focusList (focus::List& l) override
    {
        if (picking || pop.kind != POP_NONE || popParam >= 0) return false;  // [freeze] [uipolish]
        if (! full) return tracks::hubFocusList (app, l);
        int b[8][5];
        const int n = fxpage_focus_boxes (&vm, b, 8);
        for (int i = 0; i < n; ++i) l.add (b[i][0], b[i][1], b[i][2], b[i][3], b[i][4]);
        return true;
    }
    void listScroll (int dy) override                                       // [uipolish] the drop-down's rows
    {
        if (popParam < 0) return;
        int top = vm.pop_top;
        if (dragRows (listAcc, dy, top, vm.pop_n, 14)) { vm.pop_top = listTop = top; repaintAll(); }
    }
    void encoders (const panel_state_t& ps) override
    {
        if (popParam >= 0)                                                   // [uipolish] knobs wait (modal)
        {
            if (const int d = ps.enc_delta[6])
            {
                vm.pop_cursor = listCursor = listwin_step (vm.pop_cursor, d > 0 ? 1 : -1, &vm.pop_top, vm.pop_n, 14);
                listTop = vm.pop_top;
                repaintAll();
            }
            return;
        }
        if (picking)
        {
            if (const int d = ps.enc_delta[6]) { const int p = juce::jlimit (0, fxpicker_pages (&pm) - 1, pm.page + (d > 0 ? 1 : -1)); if (p != pm.page) { pm.page = p; repaintAll(); } }
            return;
        }
        if (app.project == nullptr) return;
        bool changed = false;
        for (int k = 0; k < 6; ++k)
            if (ps.enc_delta[k] != 0) changed |= turn (k, ps.enc_delta[k], ps.enc_fast[k]);
        if (changed) { refresh(); repaintAll(); }
    }

private:
    int slot;
    bool full;
    bool picking = false, shift = false;
    int lastTrack = -1;
    int lastPatKey = -1;                                                    // [freeze]
    popup_t pop {};                                                         // [freeze] REPLACE confirm / report (+ UNDO)
    enum class Pop { None, Replace, Report, Error } popWhat = Pop::None;
    juce::String popTitle, popLines[8];
    fxpage_model_t vm {};
    fxpicker_model_t pm {};
    juce::String nameBuf, tabBuf;
    char cap[mfx::kMaxUid + 1][24] {};

    int track() const { return app.model.selected; }
    bool plugT() const { return app.tm.plugin_track != 0; }               // [plugnotes] PLUGIN tracks: full page only, back = PLUGIN
    PageId dockPage() const { return plugT() ? PageId::Plugin : slot == 0 ? PageId::TmMfx1 : slot == 1 ? PageId::TmMfx2 : PageId::TmMfx3; }
    PageId fullPage() const { return slot == 0 ? PageId::MfxFull1 : slot == 1 ? PageId::MfxFull2 : PageId::MfxFull3; }
    void repaintBody() { repaint (full ? juce::Rectangle<int> { 0, 108, SCREEN_W, SCREEN_H - 108 } : juce::Rectangle<int> { 0, 108, SCREEN_W, SCREEN_H - 108 }); }   // [uipolish] + the header's SHIFT marker
    // [uipolish] C3: a param picked from a list of words (GATE / SHIFT / ARP MODE, LATCH, RATCHET SPAN / RAMP, SWING
    // GROOVE, PITCH / NOTE ECHO SCALE, NOTE ECHO SYNC) = a page box with a drop-down (user rule), not a knob; lists of
    // note values (GATE FIXED, SWING GRID) step like numbers and keep their knobs. The boxes are not on the TRACK MENU
    // dock (as stock's 2 BAND EQ TYPE boxes: page only).
    static bool listParam (const mfx::Def* d, int i)
    {
        if (d == nullptr || i < 0 || i >= d->numParams || d->params[i].name == nullptr || d->params[i].names == nullptr) return false;
        const char* f = d->params[i].names[0];
        return f != nullptr && ! (f[0] >= '0' && f[0] <= '9');
    }
    static bool hasLayer (const mfx::Def* d)                                 // knob params on the SHIFT layer
    {
        if (d == nullptr) return false;
        for (int i = 6; i < d->numParams; ++i) if (d->params[i].name != nullptr && ! listParam (d, i)) return true;
        return false;
    }
    bool layer (const mfx::Def* d) const { return shift && hasLayer (d); }
    // [uipolish] A18: lit from the centre only where the shown 0 is the true centre of the range
    static bool zeroCentred (const mfx::Def* d, int i, const int32_t* v)
    {
        const auto& p = d->params[i];
        if (p.lo >= 0 || p.hi - p.lo < 2) return false;
        char b[24] {};
        mfx::valueText (b, (int) sizeof b, d, i, p.lo + (p.hi - p.lo) / 2, v);
        char* e = nullptr;
        const double m = std::strtod (b, &e);
        return e != b && m == 0.0;
    }
    // [uipolish] the drop-down of a list box: rows = the param's names, rebuilt by refresh() (it resets vm)
    int popParam = -1, listCursor = 0, listTop = 0;
    void fillList (const mfx::Def* d, const int32_t* v)
    {
        vm.pop_open = 0;
        if (popParam < 0 || ! listParam (d, popParam)) { popParam = -1; return; }
        const auto& p = d->params[popParam];
        vm.pop_title = p.name;
        vm.pop_n = 0; vm.pop_value = -1;
        for (int x = p.lo; x <= p.hi && vm.pop_n < FXPOP_MAX; ++x)
        {
            if (x == v[popParam]) vm.pop_value = vm.pop_n;
            vm.pop_items[vm.pop_n++] = p.names[x - p.lo];
        }
        vm.pop_cursor = juce::jlimit (0, vm.pop_n - 1, listCursor);
        vm.pop_top = listTop;
        vm.pop_open = 1;
    }
    void openList (int param)
    {
        const auto td = mfxui::track (app, track());
        const auto* d = mfxtree::type (td, slot);
        if (! listParam (d, param)) return;
        int32_t v[mfx::kParams];
        mfxtree::values (td, slot, v);
        popParam = param;
        listCursor = juce::jlimit (0, d->params[param].hi - d->params[param].lo, (int) v[param] - d->params[param].lo);
        listTop = listwin_open (listCursor, d->params[param].hi - d->params[param].lo + 1, 14);
        listAcc = 0;
        logLine (juce::String (title()) + ": " + d->params[param].name + " list");
        refresh(); repaintAll();
    }
    void closeList() { popParam = -1; refresh(); repaintAll(); }
    void commitList()
    {
        auto td = mfxui::track (app, track());
        const auto* d = mfxtree::type (td, slot);
        if (listParam (d, popParam))
        {
            const int nv = d->params[popParam].lo + vm.pop_cursor;
            int32_t v[mfx::kParams];
            mfxtree::values (td, slot, v);
            if (nv != v[popParam])
            {
                mfxtree::setValue (td, slot, popParam, nv);
                mfxui::push (app, track());
                logLine (juce::String (title()) + " track " + juce::String (track() + 1) + " " + d->params[popParam].name + " "
                         + juce::String (d->params[popParam].names[nv - d->params[popParam].lo]));
            }
        }
        closeList();
    }
    // FREEZE TO PATTERN has something to freeze: a MIDI FX on the track that is not bypassed (mfreeze::input's test)
    bool anyFx()
    {
        const auto td = mfxui::track (app, track());
        for (int sl = 0; sl < mfx::kSlots; ++sl)
        {
            const auto n = mfxtree::slotNode (td, sl);
            if (mfxtree::type (td, sl) != nullptr && ! (n.isValid() && (bool) n.getProperty ("bBypass", false))) return true;
        }
        return false;
    }

    void refresh()
    {
        mfxui::refreshRows (app);
        const auto td = mfxui::track (app, track());
        const auto* d = mfxtree::type (td, slot);
        int32_t v[mfx::kParams];
        mfxtree::values (td, slot, v);
        vm = {};
        vm.home = &app.model; vm.tm = &app.tm;
        vm.slot = 2; vm.full = full ? 1 : 0;
        tabBuf = "MIDI FX" + juce::String (slot + 1);
        vm.own_tab = tabBuf.toRawUTF8();
        vm.tm_focus = trackmenu_mfx_focus (slot);
        // [uipolish] C1: no help prose (UI_STYLE); the series order lives in docs/MIDI_FX.md. One short caps status line
        // only while this pattern plays dry (frozen); SHIFT + the hub row turns it on again (manual)
        if (app.seq != nullptr && app.seq->patternMfxOff (track())) vm.info[0] = "MIDI FX OFF FOR THIS PATTERN";   // [freeze]
        vm.freeze_btn = full && feat::on (feat::Freeze) ? "FREEZE TO PATTERN" : nullptr;   // [package]                 // [freeze]
        vm.freeze_dim = anyFx() && app.tm.kind >= 2 ? 0 : 1;                                      // [uipolish] A16: nothing to freeze
        vm.fx_index = d != nullptr ? -1 : 0;                                  // [uipolish] A16: NONE = stock's NONE icon
        vm.own_icon = picture (d, false);
        nameBuf = d != nullptr ? d->name : "NONE";
        vm.name = nameBuf.toRawUTF8();
        vm.shift_layer = hasLayer (d) ? (layer (d) ? 2 : 1) : 0;
        if (d != nullptr)                                                     // [uipolish] C3: the list boxes
            for (int i = 0; i < d->numParams && vm.n_list < FXLIST_MAX; ++i)
                if (listParam (d, i) && (d->shown == nullptr || d->shown (i, v)))
                {
                    auto& b = vm.list[vm.n_list++];
                    b.caption = d->params[i].name; b.param = i;
                    mfx::valueText (b.value, (int) sizeof b.value, d, i, v[i], v);
                }
        vm.ctl = vm.n_list > 0 ? FXCTL_LIST : FXCTL_NONE;
        if (full) fillList (d, v);
        const int base = layer (d) ? 6 : 0;
        for (int pos = 0; pos < 6; ++pos)
        {
            auto& k = vm.knob[pos];
            const int i = base + pos;
            if (d == nullptr || i >= d->numParams || d->params[i].name == nullptr || listParam (d, i) || (d->shown != nullptr && ! d->shown (i, v))) continue;
            const auto& p = d->params[i];
            k.used = 1;
            std::snprintf (k.label, sizeof k.label, "%s", p.name);
            k.lockable = 0;
            mfx::valueText (k.value, (int) sizeof k.value, d, i, v[i], v);
            k.pos = p.hi > p.lo ? (float) (v[i] - p.lo) / (float) (p.hi - p.lo) : 0.0f;
            k.bipolar = zeroCentred (d, i, v) ? 1 : 0;                      // [uipolish] A18
        }
        for (int pos = 0; pos < 6 && d != nullptr && base == 0 && hasLayer (d); ++pos)   // a SHIFT-layer knob param here: the dot
        {
            const int j = 6 + pos;
            vm.knob[pos].shift_dot = j < d->numParams && d->params[j].name != nullptr && ! listParam (d, j) ? 1 : 0;
        }
    }
    bool turn (int k, int d, int fast)
    {
        auto td = mfxui::track (app, track());
        const auto* def = mfxtree::type (td, slot);
        if (def == nullptr) return false;
        int32_t v[mfx::kParams];
        mfxtree::values (td, slot, v);
        const int i = (layer (def) ? 6 : 0) + k;
        if (i >= def->numParams || def->params[i].name == nullptr || listParam (def, i) || (def->shown != nullptr && ! def->shown (i, v))) return false;   // [uipolish]
        const auto& p = def->params[i];
        const bool fine = shift && ! hasLayer (def);
        const int units = p.hi - p.lo > 40 && ! fine && fast != 0 ? fast : d;  // wide ranges: accelerated detents
        const int nv = juce::jlimit (p.lo, p.hi, (int) v[i] + units);
        if (nv == v[i]) return false;
        mfxtree::setValue (td, slot, i, nv);
        mfxui::push (app, track());
        char b[24]; mfx::valueText (b, (int) sizeof b, def, i, nv, v);
        logLine (juce::String (title()) + " track " + juce::String (track() + 1) + " " + p.name + " " + juce::String (b));
        return true;
    }
    // [fxicons3] an effect's 57 px icon: src/fxicons.h by uid, else its code-drawn one; lit = the current tile
    static const image_t* picture (const mfx::Def* d, bool lit)
    {
        if (d == nullptr) return nullptr;
        if (const int ic = fxicon_mfx (d->uid); ic >= 0) return fxicon_picture (ic, 57, lit ? 1 : 0);
        return d->icon != nullptr ? fx::rasterIcon (d->icon, lit) : nullptr;
    }
    void openPicker()
    {
        const auto* cur = mfxtree::type (mfxui::track (app, track()), slot);
        auto& reg = mfx::Registry::get();
        pm = {};
        pm.n = 0;
        pm.caption[pm.n] = "NONE"; pm.code[pm.n] = 0; pm.own_icon[pm.n] = nullptr; ++pm.n;   // stock's NONE tile picture
        for (int i = 0; i < reg.n && pm.n < FXPICK_MAX; ++i)
        {
            std::snprintf (cap[i], sizeof cap[i], "%s", reg.defs[i]->name);
            pm.caption[pm.n] = cap[i]; pm.code[pm.n] = -1;
            pm.own_icon[pm.n] = picture (reg.defs[i], reg.defs[i] == cur);
            pm.ours[pm.n] = 0;
            if (reg.defs[i] == cur) pm.current = pm.n;
            ++pm.n;
        }
        if (cur == nullptr) pm.current = 0;
        pm.page1 = 0;
        pm.page = fxpicker_page_of (&pm, pm.current);
        picking = true;
        logLine (juce::String (title()) + ": SELECT FX");
        repaintAll();
    }
    bool pickerTouch (int x, int y)
    {
        const int i = fxpicker_hit (&pm, x, y);
        if (i == FXPICK_PREV || i == FXPICK_NEXT) { pm.page = juce::jlimit (0, fxpicker_pages (&pm) - 1, pm.page + (i == FXPICK_NEXT ? 1 : -1)); repaintAll(); return true; }
        if (i == -1) return true;
        return pickTile (i);
    }
    bool pickTile (int i)                                           // [push2flow] a tap on tile i (also Push's pick)
    {
        picking = false;
        if (i >= 0 && i < pm.n && mfxui::notesTrack (app))              // [testerfix] PLUGIN tracks too (was kind >= 2 only)
        {
            const mfx::Def* d = i == 0 ? nullptr : mfx::Registry::get().defs[i - 1];
            auto td = mfxui::track (app, track());
            if (d != mfxtree::type (td, slot))
            {
                mfxtree::setType (td, slot, d);
                mfxui::push (app, track());
                logLine (juce::String (title()) + " track " + juce::String (track() + 1) + ": " + (d != nullptr ? d->name : "NONE"));
            }
        }
        refresh(); repaintAll();
        return true;
    }
    // ---- [freeze] FREEZE TO PATTERN (mfx/FreezeOps.h): into the next empty pattern; SHIFT (or no empty one left) = this
    // pattern, after a confirm. The report popup offers UNDO.
    void setPop (int kind, const juce::String& title, const juce::StringArray& ls, const char* b0, const char* b1)
    {
        pop = {}; pop.kind = kind; popTitle = title; pop.title = popTitle.toRawUTF8();
        for (int i = 0; i < 8; ++i) { popLines[i] = i < ls.size() ? ls[i] : juce::String(); pop.lines[i] = i < ls.size() ? popLines[i].toRawUTF8() : nullptr; }
        pop.buttons[0] = b0; pop.buttons[1] = b1; pop.focus = kind == POP_CONFIRM ? 1 : 0;
        repaintAll();
    }
    void freeze (bool replace)
    {
        if (app.project == nullptr || app.seq == nullptr || app.tm.kind < 2) return;
        if (! anyFx()) { logLine (juce::String (title()) + ": FREEZE TO PATTERN: no MIDI FX on this track"); return; }   // [uipolish] A16: disabled
        if (replace)
        {
            popWhat = Pop::Replace;
            setPop (POP_CONFIRM, "FREEZE TO PATTERN", { "REPLACE PATTERN " + juce::String (app.seq->currentPattern() + 1) + " WITH THE",
                                                        "MIDI FX OUTPUT OF TRACK " + juce::String (track() + 1) + "?", "(UNDO IN THE REPORT)" }, "CANCEL", "OK");
            return;
        }
        doFreeze (false);
    }
    void doFreeze (bool replace)
    {
        const auto r = mfreeze::run (app, track(), replace);
        if (! r.ok && r.noEmpty) { freeze (true); return; }               // no empty pattern: offer this one
        popWhat = r.ok ? Pop::Report : Pop::Error;
        if (r.ok) setPop (POP_CONFIRM, "FREEZE TO PATTERN", mfreeze::lines (r), "UNDO", "OK");
        else setPop (POP_MESSAGE, "FREEZE TO PATTERN", mfreeze::lines (r), "OK", nullptr);
        tracks::refreshTrackMenu (app);
        refresh();
    }
    void popButton (int b)
    {
        const auto what = popWhat;
        pop.kind = POP_NONE; popWhat = Pop::None;
        if (what == Pop::Replace && b == 1) { doFreeze (true); return; }
        if (what == Pop::Report && b == 0 && app.seq != nullptr) { app.seq->undoFrozen(); logLine ("MIDI FX freeze: UNDO"); }
        tracks::refreshTrackMenu (app);
        refresh(); repaintAll();
    }
};
