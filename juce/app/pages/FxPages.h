// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxframe] TRACK MENU > FX1 / FX2 / FX3 (PageId::TmFx1/TmFx2/TmFx3) and the full FX pages (FxFull1..3) with the
// SELECT FX picker as a popup on the full page. Drawing: src/fxpage.c; tree + engine: fx/FxTree.h.
//
// Stock workflow (TrackMenuViewController, our 1.62/1.63 notes; screens: private/ref/stock_pages/tm_fx1.png):
//   - TRACK MENU: a tap on an FX tile focuses it and shows its parameters in the dock (NONE: an empty dock);
//     a tap on the focused tile opens the full FX page (NONE: the page with only SELECT FX).
//   - Full page: SELECT FX opens the picker (stock FxSelectPopup, 20-slot grid); a tile commits that type to the slot
//     and closes the popup (1.63: picking the committed type just closes it). A tap outside closes it (UNVERIFIED).
//   - Knobs 1-6 = params 0..5 (COMPRESSOR: stock's order, fxvis::knobSlot); SHIFT held = params 6..11 on the same knobs (user rule, docs/FX_DESIGN.md).
//   - Hold a step key + turn a knob = that step's lock for FX1/FX2 params 0..5 (stock InsertFx lock lanes); the label
//     gets stock's record frame while the held step shows its lock. Not for FX3 / the SHIFT layer (no lanes: 1.63's
//     FX3 lock write corrupted the next step) and not on a step without a trigger (stock drops that write).
//   - BACK (button or back icon): the TRACK MENU hub with the tile still focused.
#pragma once
#include "../motion/MotionUi.h"                 // [motionrec]
#include "../Page.h"
#include "../Log.h"
#include "../fx/FxTree.h"
#include "TrackShared.h"
extern "C" {
#include "../../../src/fxpage.h"
}
#include "../fx/FxIcon.h"       // [fxapps] effect pictures (PNG or code-drawn)
#include "PushListKit.h"           // [push2flow] the Push list browser
#include "PushFx.h"                // [pushlook2] its picture on Push
#include "../fx/FxPageModel.h"  // [fxvis] page / picker models (shared with tools/render_fxpicker.cpp)
#include "../fx/EqDrag.h"       // [eqtouch] draggable band handles on 2 BAND EQ, PARAMETRIC EQ, and CHANNEL EQ
#include "../FxAnim.h"          // [modvis] the animation rules (frame cap, load freeze) the live values share
#include "../mix/MixTree.h"     // [airwindows] lookForEffects
#include "../fx/FxPageAnim.h"   // [fxpageanim] the full page's moving picture
#include "../fx/SpecView.h"     // [fxpic]
#include "../fx/DynView.h"      // [fxpic]
#include "PicScreen.h"          // [rings-fx] a loaded effect's own picture

class FxPage final : public Page
{
public:
    bool popupOpen() const override { return vm.pop_open != 0 || picking; }  // [uitweaks] a popup: no header BPM box (Shell)
    FxPage (AppContext& c, int slot_, bool full_) : Page (c), slot (slot_), full (full_)
    {
        std::vector<fx::IconFn> fns;                                          // [tidy4] SELECT FX opens at once
        for (const char* tn : fx::insertPickerOrder()) if (const auto* ex = fx::extra (tn); ex != nullptr && ex->icon != nullptr && fxicon_find (tn) < 0) fns.push_back (ex->icon);
        fx::warmIcons (std::move (fns));
    }

    const char* title() const override
    {
        static const char* t[2][3] = { { "TRACK MENU > FX1", "TRACK MENU > FX2", "TRACK MENU > FX3" },
                                       { "FX1 PAGE", "FX2 PAGE", "FX3 PAGE" } };
        return t[full ? 1 : 0][slot];
    }

    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        app.tm.title_pic = nullptr;
        tracks::refreshTrackMenu (app);
        app.tm.focus = trackmenu_fx_focus (slot);
        lastTrack = app.model.selected;
        lastScene = curScene();                                                 // [eqtouch]
        shift = app.held ("shift");                                             // [eqtouch] sync live held state on re-entry
        held = curHeld();
        picking = false;
        endEqDrag (false);                                                      // [eqtouch]
        live = {};                                                              // [modvis]
        resetMeters();                                                          // [fxstock2]
        refresh();
    }

    void tick() override
    {
        const bool sh = app.held ("shift");
        const int hs = app.seq != nullptr ? app.seq->heldStep() : -1;
        const int sc = curScene();
        if (app.model.selected != lastTrack || sc != lastScene)
        { lastTrack = app.model.selected; lastScene = sc; endEqDrag (false); live = {}; /* [modvis] */ resetMeters(); tracks::refreshTrackMenu (app); refresh(); repaintAll(); return; }
        if (sh != shift || hs != held) { if (hs != held) endEqDrag (false); shift = sh; held = hs; refresh(); repaintBody(); }
        if (fxvis::echoMax (curTy, curV, app.engine.getTempo()) != maxShown) { refresh(); repaintBody(); }   // [echotimes]
        if (sp16_offscreen) ownPic.close(); else ownPicTick();                   // [rings-fx]
        if (sp16_offscreen) { if (md.update (app)) { refresh(); repaintBody(); } pushSpecTick(); return; }   // [pushpage] no picture, meters or watches
        if (full && ! picking) liveTick();                                      // [fxstock2] meters, source lamp
        pageAnimTick();                                                         // [fxpageanim]
        liveValuesTick();                                                       // [modvis] full page + dock
        specTick();                                                             // [fxpic]
        if (md.update (app)) { refresh(); repaintBody(); }                      // [motionrec]
    }
    void leave() override { ownPic.close(); pushSpecOff(); vm.pop_open = 0; picking = false; endEqDrag (false); spec.off (vm); dyn.off (vm); }
    // [push2flow] the Push list browser: a drop-down of the full page, else the SELECT FX grid; Add Device = SELECT FX
    bool pushList (PushList& l) override
    {
        if (pushlist::fromPop (vm, l)) return true;
        if (! picking) return false;
        pushlist::fromGrid (pm, "SELECT FX", l);
        return true;
    }
    void pushListRow (int i, char* out, int n, bool& ok) override { if (vm.pop_open) pushlist::popRow (vm, i, out, n, ok); else pushlist::gridRow (pm, i, out, n, ok); }
    void pushListMove (int i) override { if (vm.pop_open) pushlist::popMove (vm, i); else if (picking) pushlist::gridMove (pm, i); repaintAll(); }
    void pushListChoose() override { if (vm.pop_open) commitPopup(); else if (picking) pickTile (pushlist::gridCursor (pm)); }
    bool pushOpenPicker() override { if (! full || app.project == nullptr) return false; if (! picking) openPicker(); return true; }
    // [pushlook2] its picture and name on Push's screen, on the dock page too
    pushfx::Memo pushMemo;
    bool pushPicture (push::FxPic& p) override
    {
        if (app.project == nullptr || picking || vm.pop_open || ! pushfx::picture (p, pushMemo, curTy, curV, app.engine.getTempo())) return false;
        if (p.kind == push::FxPic::Curve && pushSpec.any)
            for (int i = 0; i < push::FxPic::kSpec; ++i) p.spec[i] = (uint8_t) juce::jlimit (0, 255, (int) (255.0f * juce::jmax (pushSpec.col[2 * i], pushSpec.col[2 * i + 1])));
        return true;
    }
    // the sound behind an EQ / FILTER on Push's screen: 10 times a second, not from 60 % load, not while the SP-16 looks at another slot
    fx::Spectrum pushSpec; double pushSpecAt = 0.0; bool pushSpecOn = false;
    void pushSpecOff() { if (pushSpecOn) { pushSpecOn = false; fxvis::specWant (1, fx::SpecTap::kNone); } pushSpec.clear(); }
    void pushSpecTick()
    {
        const double now = app.nowSec();
        if (now - pushSpecAt < 0.1) return;
        const float dt = (float) juce::jmin (0.2, now - pushSpecAt); pushSpecAt = now;
        const bool want = curTy != nullptr && fxvis::bigPage (*curTy) && fxvis::picOf (*curTy) == PIC_NONE && ! picking && ! vm.pop_open && fxanim::driver().lastLoad < 60;
        const int key = track() * 4 + slot;
        if (! want || ! fxvis::specWant (1, key))
        {
            if (want) fxvis::specWant (1, fx::SpecTap::kNone);
            if (pushSpecOn || pushSpec.any) pushSpecOff();
            return;
        }
        if (! pushSpecOn || key != pushSpecKey) { pushSpec.clear(); pushSpecOn = true; pushSpecKey = key; }
        pushSpec.step (fx::gSpecTap, dt);
    }
    int pushSpecKey = -1;
    const char* pushName() override { return curTy != nullptr ? curTy->displayName : vm.name != nullptr ? vm.name : ""; }
    // [pushctl] the full page's buttons on Push's upper row
    bool pushControls (PushControl (&c)[kPushControls], const char**) override { return full && app.project != nullptr && pushctl::fromFx (vm, c); }
    void pushControl (int id) override
    {
        if (! full || app.project == nullptr || vm.pop_open || picking) return;
        if (id == pushctl::kSelectFx) openPicker();
        else if (id == pushctl::kSync && vm.has_sync) toggleSync();
        else if (id > pushctl::kBox) control (id - pushctl::kBox);
    }
    void midiEdited() override { endEqDrag (false); tracks::refreshTrackMenu (app); refresh(); repaintAll(); }   // [midiincc] MIDI IN CC

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        if (eqDirty) { eqDirty = false; refresh(); }                            // [eqtouch] coalesced drag refresh
        if (ownPic.isOpen() && ! vm.pop_open && ! picking && ownPic.box().contains (g.getClipBounds())) { ownPic.paint (r, g); ownHandles (r, g); return; }   // [rings-fx] only the picture changed
        if (ownPic.isOpen())
        {
            r.run (g, [this] (emit_fn e, void* c) { fxpage_walk (&vm, e, c); });
            ownPic.paint (r, g); ownHandles (r, g);
            r.run (g, [this] (emit_fn e, void* c) { if (vm.pop_open) fxpage_pop_walk (&vm, e, c); if (picking) fxpicker_walk (&pm, e, c); });
            return;
        }
        r.run (g, [this] (emit_fn e, void* c)
        {
            fxpage_walk (&vm, e, c);
            if (vm.pop_open) fxpage_pop_walk (&vm, e, c);                       // [fxstock2]
            if (picking) fxpicker_walk (&pm, e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (vm.pop_open)                                                        // [fxstock2] list popup (modal)
        {
            if (! std::strcmp (n, "back")) { closePopup(); return true; }
            if (! std::strcmp (n, "selector")) { commitPopup(); return true; }
            return true;
        }
        if (! std::strcmp (n, "back"))
        {
            if (picking) { picking = false; repaintAll(); return true; }
            app.go (full ? dockPage() : PageId::TrackMenu);        // full page -> its TRACK MENU tile (UNVERIFIED vs stock)
            return true;
        }
        return false;
    }

    // [locks] hold a step + tap a locked parameter's dock cell = its lock end mode STEP -> LATCH (-> RING) -> STEP
    // (the same gesture on every page with lock modes: FX1 / FX2 pages and docks, TRACK MENU > MIXER)
    bool lockModeTap (int x, int y)
    {
        if (y < 391 || held < 0 || app.seq == nullptr || slot >= 2) return false;
        const auto* ty = fxtree::type (node());
        if (ty == nullptr || shiftLayer (ty)) return false;
        const int pos = tracks::dockCellAt (x);
        if (pos < 0) return false;
        const int i = fxvis::knobSlot (*ty, pos);
        if (! lockable (i) || ! fxvis::knobParam (*ty, i)) return false;
        const int m = app.seq->cycleLockMode (track(), held, 26 + slot * 6 + i, 1);
        if (m < 0) { logLine (juce::String (title()) + ": no lock on this step for " + ty->params[i].name); return true; }
        app.seq->stepKnobTurned();                                    // the held step stays on when released
        logLine (juce::String (title()) + " track " + juce::String (track() + 1) + " step " + juce::String (held + 1) + " "
                 + ty->params[i].name + " lock: " + seq::lockModeName (m));
        refresh(); repaintBody();
        return true;
    }
    bool touch (int x, int y) override
    {
        if (picking) return pickerTouch (x, y);
        if (full && vm.pop_open) { popupTouch (x, y); return true; }          // [fxstock2]
        if (lockModeTap (x, y)) return true;                                    // [locks]
        if (full)
        {
            if (fxpage_hit_back (x, y)) { app.go (dockPage()); return true; }
            if (fxpage_hit_selectfx_m (&vm, x, y)) { openPicker(); return true; }
            if (vm.has_sync && fxpage_hit_sync_m (&vm, x, y)) { toggleSync(); return true; }
            if (const int h = fxpage_ctl_hit (&vm, x, y)) { control (h); return true; }   // [fxstock2]
            if (eqGrab (x, y)) return true;                                     // [eqtouch]
            if (ownTap (x, y)) return true;                                     // [clouds-fx]
            return y < 391;
        }
        if (y >= 391) return false;
        const int f = trackmenu_hit (&app.tm, x, y);
        if (f == trackmenu_fx_focus (slot) && ! app.tm.bypass_mode)            // the focused tile again: full page
        {
            app.go (slot == 0 ? PageId::FxFull1 : slot == 1 ? PageId::FxFull2 : PageId::FxFull3);
            return true;
        }
        const bool r = tracks::trackMenuTouch (app, x, y, PageId::TrackMenu);
        refresh(); repaintAll();
        return r;
    }

    // [eqtouch] drag a grabbed EQ band handle (frequency on X, gain on Y; writes step locks when a step is held)
    bool touchFluid (int x, int y) override { return full && ! picking && ! vm.pop_open && vm.eq_nbands > 0 && fxpage_eq_hit (&vm, x, y) >= 0; }
    bool touchDrag (int x, int y) override
    {
        if (! full || ! eqDrag.active() || picking || vm.pop_open || app.project == nullptr) return false;
        auto n = node();
        const auto* ty = fxtree::type (n);
        const int ch = curHeld();
        if (! eqDrag.matches (ty, curScene(), track(), false, ch)) { endEqDrag (true); return false; }
        if (eqDrag.resting (x, y)) return true;                                 // a tap
        const int kf = fxvis::EqDrag::freqParam (*ty, eqDrag.band), kg = fxvis::EqDrag::gainParam (*ty, eqDrag.band);
        const int t = track();
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        if (eqDrag.hasGain != fxvis::EqDrag::bandHasGain (*ty, eqDrag.band, v)) { endEqDrag (true); return false; }
        auto lockVal = [&] (int k)
        {
            const int32_t raw = app.seq->stepLane (t, ch, slot * 6 + k);
            return raw != seq::kNoLock ? fx::laneToValue (ty->params[k], raw) : v[k];
        };
        int32_t ov[fx::kMaxParams]; std::memcpy (ov, v, sizeof ov);             // [fxpic] the level under the handles as the step has it
        if (const int ok = fxvis::eqOutParam (*ty); ok >= 0 && ch >= 0 && app.seq != nullptr && lockable (ok)) ov[ok] = lockVal (ok);
        const float outDb = fxvis::eqOutDb (*ty, ov);
        int32_t nf = v[kf], ng = (eqDrag.hasGain && kg >= 0) ? v[kg] : 0;
        eqDrag.valuesAt (vm, *ty, x, y, nf, ng, outDb);
        bool fMoved = false, gMoved = false;
        if (ch >= 0 && app.seq != nullptr)
        {
            const bool fLock = lockable (kf);
            const bool gLock = eqDrag.hasGain && kg >= 0 && lockable (kg);
            if ((! fLock && ! gLock) || ! app.seq->stepIsOn (t, ch)) return true;
            const auto* ex = fx::extra (ty->treeName);
            const int idBase = ex != nullptr ? ex->lockIdBase : 0x17;
            if (fLock && nf != lockVal (kf)) { app.seq->setStepLane (t, ch, slot * 6 + kf, fx::valueToLane (ty->params[kf], nf), idBase + kf); fMoved = true; }
            if (gLock && ng != lockVal (kg)) { app.seq->setStepLane (t, ch, slot * 6 + kg, fx::valueToLane (ty->params[kg], ng), idBase + kg); gMoved = true; }
            if (fMoved || gMoved) { app.seq->stepKnobTurned(); eqDrag.changed = true; }
        }
        else
        {
            if (nf != v[kf]) { fxtree::setValue (app, t, slot, kf, nf); fMoved = true; }
            if (eqDrag.hasGain && kg >= 0 && ng != v[kg]) { fxtree::setValue (app, t, slot, kg, ng); gMoved = true; }
            if (fMoved || gMoved) eqDrag.changed = true;
        }
        if (fMoved || gMoved) { eqDirty = true; repaintEqDrag (*ty, eqDrag.band, fMoved, gMoved); }
        return true;
    }

    void touchUp() override
    {
        if (! eqDrag.active()) return;
        if (eqDirty) { eqDirty = false; refresh(); }
        if (eqDrag.changed && vm.eq_drag_text[0])
            logLine (juce::String (title()) + " track " + juce::String (track() + 1)
                     + (held >= 0 ? " step " + juce::String (held + 1) + " lock " : " ") + juce::String (vm.eq_drag_text));
        endEqDrag (true);
    }

    // [touch2] stock buttons (release): picker tiles, back icon, SELECT FX, SYNC, the TRACK MENU header / tiles. The
    // picker's page arrows and a touch outside it act on the down (ours).
    TouchTarget touchTarget (int x, int y) override
    {
        if (picking)
            return fxpicker_hit (&pm, x, y) >= 0 ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
        if (full && vm.pop_open)                                // [fxstock2] rows = a list (ours: tap = cursor, again = set)
            return fxpage_pop_row_at (&vm, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};
        if (full)
        {
            if (fxpage_hit_back (x, y) || fxpage_hit_selectfx_m (&vm, x, y) || (vm.has_sync && fxpage_hit_sync_m (&vm, x, y))
                || fxpage_ctl_hit (&vm, x, y) != FXHIT_NONE)                    // [fxstock2] boxes / mode buttons
                return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
            return {};
        }
        if (y >= 391) return {};
        return buttonIf ([&] (juce::Rectangle<int>& r, float& a, juce::Rectangle<int>& h) { return tracks::trackMenuButton (app, x, y, r, a, h); });
    }

    void listScroll (int dy) override                           // [fxstock2] the SOURCE TRACK list (16 rows, 14 shown)
    {
        if (! vm.pop_open) return;
        int top = vm.pop_top;
        if (dragRows (listAcc, dy, top, vm.pop_n, 14)) { vm.pop_top = top; repaintAll(); }
    }

    void focusMoved (int id) override { tracks::hubFocusMoved (app, id); }
    // in reading order (back, SELECT FX, SYNC, boxes / mode buttons), push = a tap; the SELECT FX picker keeps its page
    // flip and the list popups their cursor
    bool focusList (focus::List& l) override
    {
        if (vm.pop_open || picking) return false;
        if (! full) return tracks::hubFocusList (app, l);
        int b[8][5];
        const int n = fxpage_focus_boxes (&vm, b, 8);
        for (int i = 0; i < n; ++i) l.add (b[i][0], b[i][1], b[i][2], b[i][3], b[i][4]);
        return true;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (vm.pop_open)                                                        // [fxstock2] knobs wait (modal)
        {
            if (const int d = ps.enc_delta[6])
            {
                vm.pop_cursor = listwin_step (vm.pop_cursor, d > 0 ? 1 : -1, &vm.pop_top, vm.pop_n, 14);   // [ui]
                repaintAll();
            }
            return;
        }
        if (picking && ps.enc_delta[6] != 0) { flipPage (ps.enc_delta[6] > 0 ? 1 : -1); return; }   // [fxapps] picker pages
        if (picking || app.project == nullptr) return;
        bool changed = false;
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;     // [unitfix3] speed -> fine / coarse
        for (int k = 0; k < 6; ++k)
        {
            const float sp = speed[k].update (ps.enc_delta[k], now);
            if (ps.enc_delta[k] != 0 || ps.enc_fast[k] != 0) changed |= turn (k, ps.enc_delta[k], ps.enc_fast[k], sp);
        }
        if (changed) { refresh(); repaintBody(); }
    }

private:
    int slot;
    bool full;
    bool picking = false, shift = false;
    int held = -1, lastTrack = -1, lastScene = -1;
    fxpage_model_t vm {};
    fxpicker_model_t pm {};
    std::vector<juce::String> pickTypes;                      // tree names of the picker tiles
    juce::String nameBuf;

    int track() const { return app.model.selected; }
    int curScene() const { return app.project != nullptr ? app.project->scene : -1; }
    int curHeld() const { return app.seq != nullptr ? app.seq->heldStep() : -1; }
    PageId dockPage() const { return slot == 0 ? PageId::TmFx1 : slot == 1 ? PageId::TmFx2 : PageId::TmFx3; }
    juce::ValueTree node() { return fxtree::node (app, track(), slot); }

    bool lockable (int idx) const { return slot < 2 && idx >= 0 && idx < 6; }
    // SHIFT shows params 6..11 only for a type that has a knob param there (bSync etc. on the page do not count)
    // [fxpic] PARAM EQ: a touched handle 3 / 4 turns the knobs to its layer without SHIFT (1 / 2 turns them back); SHIFT then shows the other
    bool flip = false;
    bool upper() const { return shift != flip; }
    bool shiftLayer (const fx::TypeInfo* ty) const { return upper() && ty != nullptr && fxvis::hasShiftLayer (*ty); }

    // [fxvis] knobs + dock, and on the full page the middle area (response picture, SHIFT marker) as well
    void repaintBody() { repaint (full ? juce::Rectangle<int> { 0, 108, SCREEN_W, SCREEN_H - 108 } : juce::Rectangle<int> { 0, 278, SCREEN_W, SCREEN_H - 278 }); }   // [uipolish] from 108: the SHIFT marker sits in the header row

    void refresh()
    {
        eqDirty = false;
        vm.home = &app.model;
        vm.tm = &app.tm;
        vm.slot = slot;
        vm.full = full ? 1 : 0;
        auto n = node();
        const auto tname = fxtree::typeName (n);
        const auto* ty = fxtree::type (n);
        const int idx = trackmenu_fx_index (tname.toRawUTF8());
        const auto* ex = fx::extra (tname.toRawUTF8());
        const bool own = ex != nullptr && (ex->tmIndex < 0 || ex->icon != nullptr);      // [uipolish] Def::icon wins over stock art
        vm.fx_index = own ? -1 : ex != nullptr ? ex->tmIndex : idx;
        vm.own_icon = own ? fx::iconImage (ex) : nullptr;     // [fxapps]
        nameBuf = ty != nullptr ? juce::String (full ? fxvis::pageName (*ty) : ty->displayName) : juce::String (trackmenu_fx_name (idx));   // [fxstock2] G8
        if (const auto mn = fxtree::missingName (n); mn.isNotEmpty()) nameBuf = mn + " MISSING";    // [airwindows]
        vm.name = nameBuf.toRawUTF8();
        int32_t v[fx::kMaxParams] {};
        int32_t lk[fx::kMaxParams];
        for (auto& x : lk) x = fxvis::kNoLock;
        if (ty != nullptr)
        {
            fxtree::readValues (n, *ty, v);
            if (held >= 0 && app.seq != nullptr)                 // the held step's locks (FX1/FX2 knobs 1-6 only)
                for (int i = 0; i < 6 && i < ty->numParams; ++i)
                    if (lockable (i))
                        if (const int32_t raw = app.seq->stepLane (track(), held, slot * 6 + i); raw != seq::kNoLock)
                            lk[i] = fx::laneToValue (ty->params[i], raw);
        }
        if (held >= 0 || ty == nullptr || ty != curTy) live = {};              // [modvis] a held step shows its locks; new type
        if (ty != curTy) flip = false;                                         // [fxpic]
        std::memcpy (curV, v, sizeof curV); curTy = ty; maxShown = fxvis::echoMax (ty, v, app.engine.getTempo());                          // [modvis] the live frames' set values
        const bool dragOn = full && eqDrag.matches (ty, curScene(), track(), false, curHeld());
        if (eqDrag.active() && ! dragOn) eqDrag.end();
        fxvis::fillPage (vm, ty, v, held >= 0 ? lk : nullptr, upper(), slot, app.engine.getTempo(),
                         dragOn ? nullptr : live.values(), dragOn ? 0u : live.mask());   // [fxvis] [modvis] [eqtouch]
        if (dragOn && eqDrag.band < vm.eq_nbands)
        {
            int32_t shown[fx::kMaxParams] {};
            for (int i = 0; i < ty->numParams && i < fx::kMaxParams; ++i)
                shown[i] = held >= 0 && lk[i] != fxvis::kNoLock ? lk[i] : v[i];
            vm.eq_drag = eqDrag.band + 1;
            fxvis::EqDrag::formatReadout (vm.eq_drag_text, (int) sizeof vm.eq_drag_text, *ty, eqDrag.band, shown, eqDrag.hasGain, app.engine.getTempo());
        }
        else { vm.eq_drag = 0; vm.eq_drag_text[0] = 0; }
        for (int pos = 0; pos < 6; ++pos)                                       // [locks] the held step's lock end modes
        {
            vm.knob[pos].lock_mode = 0;
            if (ty == nullptr || held < 0 || app.seq == nullptr || shiftLayer (ty)) continue;
            const int i = fxvis::knobSlot (*ty, pos);
            if (lockable (i) && lk[i] != fxvis::kNoLock) vm.knob[pos].lock_mode = app.seq->lockMode (track(), held, 26 + slot * 6 + i);
        }
        if (vm.lfo_on) vm.lfo_dot = lfoUi;                                      // [unitfix3] keep the dot where it is
        md.t = track(); md.clear();                                             // [motionrec] marks + the lane's value
        if (ty != nullptr)
        {
            const bool layer = shiftLayer (ty);
            if (ty != mdDestTy || layer != mdDestLayer)
            {
                mdDestTy = ty; mdDestLayer = layer;
                for (int pos = 0; pos < 6; ++pos)
                {
                    const int i = fxvis::pageSlot (*ty, pos, layer);
                    mdDestCache[pos] = fxvis::knobParam (*ty, i) ? motionrec::fxDest (slot, ty->treeName, i) : 0;
                }
            }
            for (int pos = 0; pos < 6; ++pos)
            {
                const int i = fxvis::pageSlot (*ty, pos, layer);
                if (! vm.knob[pos].used || ! fxvis::knobParam (*ty, i)) continue;
                md.dest[pos] = mdDestCache[pos];
                vm.knob[pos].motion = md.st[pos];
                if (held >= 0 || ! md.has[pos]) continue;
                int32_t all[fx::kMaxParams]; std::memcpy (all, v, sizeof all);
                all[i] = fx::clampValue (ty->params[i], (int32_t) std::lround (md.val[pos]));   // [echotimes]
                if (! fxvis::syncOn (*ty, all)) all[i] = fx::echoStored (ty->params[i], all[i]);
                fxvis::valueText (vm.knob[pos].value, (int) sizeof vm.knob[pos].value, *ty, i, all[i], all, app.engine.getTempo());
                vm.knob[pos].pos = (float) fx::toNorm (ty->params[i], all[i]);
                vm.knob[pos].vcolor = motionui::kCyan; vm.knob[pos].live_on = 0;
            }
        }
    }
    motionui::Dock md;                                                          // [motionrec]
    const fx::TypeInfo* mdDestTy = nullptr;                                     // [eqtouch] cache fxDest per (ty, layer)
    bool mdDestLayer = false;
    int mdDestCache[6] {};
    bool motionCell (int cell, int& t, int& d) const override { t = md.t; d = cell >= 0 && cell < 6 ? md.dest[cell] : 0; return d != 0; }

    fxvis::KnobSpeed speed[6];                                      // [unitfix3]
    // d = raw detents (SYNC tables, grid knobs: one entry / point per detent), units = the accelerated detents (stock
    // acceleration) for the speed-stepped knobs, sp = the knob's speed 0 slow .. 1 quick
    bool turn (int k, int d, int units, float sp)
    {
        auto n = node();
        const auto* ty = fxtree::type (n);
        if (ty == nullptr) return false;
        const int i = fxvis::pageSlot (*ty, k, shiftLayer (ty));   // [fixes] COMPRESSOR: stock's knob order
        if (! fxvis::knobParam (*ty, i)) return false;
        const auto& p = ty->params[i];
        if (! fxvis::hasShiftLayer (*ty) && shift) sp = 0.0f;                    // [unitfix3] SHIFT (no SHIFT layer) = fine
        const int t = track();
        int32_t all[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, all);
        // [fxstock2] SYNC on: RATE / TIME (DUCKER ATTACK / RELEASE) step one note per detent (stock)
        const bool synced = fxvis::syncStepped (*ty, i, all);
        const int grid = fx::stock::gridSteps (ty, i);                // [fixes] DUCKER CURVE 5s, DISTORTION DRIVE 1.0s
        if ((grid > 0 || synced ? d : units) == 0) return false;      // [unitfix3] raw for tables / grids, accelerated else
        auto next = [&] (int32_t cur) -> int32_t
        {
            if (grid > 0)
            {
                int g = fx::stock::gridIndex (ty, i, cur);              // an off-grid (older) value: first detent = next point
                if (d > 0 && fx::stock::gridValue (ty, i, g) > cur) --g;
                if (d < 0 && fx::stock::gridValue (ty, i, g) < cur) ++g;
                return fx::stock::gridValue (ty, i, g + d * fxvis::gridPoints (sp));   // [unitfix3] 1 point slow, 2 quick
            }
            if (! synced) return fxvis::stepValue (*ty, i, cur, units, sp);
            return fx::stock::syncValue (ty, i, fx::stock::syncIndex (ty, i, cur) + (d > 0 ? 1 : -1));
        };
        if (held >= 0 && app.seq != nullptr)                          // step lock edit
        {
            app.seq->stepKnobTurned();
            if (! lockable (i)) { logLine (juce::String (title()) + ": no step lock for this parameter (FX3 / SHIFT layer)"); return false; }
            if (! app.seq->stepIsOn (t, held)) return false;           // stock drops a lock on a step without a trigger
            int32_t v[fx::kMaxParams] {};
            fxtree::readValues (n, *ty, v);
            const int32_t raw = app.seq->stepLane (t, held, slot * 6 + i);
            int32_t cur = raw != seq::kNoLock ? fx::laneToValue (p, raw) : v[i];
            if (! synced) cur = fx::echoStored (p, cur);                  // [echotimes]
            const int32_t nv = next (cur);
            const auto* ex = fx::extra (ty->treeName);
            app.seq->setStepLane (t, held, slot * 6 + i, fx::valueToLane (p, nv), (ex != nullptr ? ex->lockIdBase : 0x17) + i);
            if (eqDrag.active() && eqDrag.conflictsWithParam (*ty, i)) endEqDrag (false);   // [eqtouch]
            logLine (juce::String (title()) + " track " + juce::String (t + 1) + " step " + juce::String (held + 1) + " lock "
                     + p.name + " " + fxtree::logValue (p, nv));
            return true;
        }
        const int32_t* v = all;
        const int32_t nv = next (v[i]);
        if (nv == v[i]) return false;
        fxtree::setValue (app, t, slot, i, nv);
        if (eqDrag.active() && eqDrag.conflictsWithParam (*ty, i)) endEqDrag (false);       // [eqtouch]
        logLine (juce::String (title()) + " track " + juce::String (t + 1) + " " + p.name + " " + fxtree::logValue (p, nv));
        return true;
    }

    void toggleSync()
    {
        auto n = node();
        const auto* ty = fxtree::type (n);
        if (ty == nullptr) return;
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        for (int i = 0; i < ty->numParams; ++i)
            if (ty->params[i].treeKey != nullptr && ! std::strcmp (ty->params[i].treeKey, "bSync"))
            {
                // [fxstock2] stock converts the RATE / TIME value at the tempo both ways (9.5 Hz -> 1/4 -> 8.0 Hz)
                const double bpm = app.engine.getTempo();
                for (int k = 0; k < 6 && k < ty->numParams; ++k)
                {
                    fx::stock::SyncSpec sp;
                    if (! fx::stock::syncSpec (ty, k, sp)) continue;
                    const int nv = v[i] ? fx::stock::fromSync (ty, k, v[k], bpm) : fx::stock::toSync (ty, k, v[k], bpm);
                    if (nv != v[k]) fxtree::setValue (app, track(), slot, k, nv);
                }
                fxtree::setValue (app, track(), slot, i, v[i] ? 0 : 1);
                logLine (juce::String (title()) + " track " + juce::String (track() + 1) + " " + (v[i] ? "FREE" : "SYNC"));
            }
        refresh(); repaintAll();
    }

    // ---- [fxstock2] stock's page controls ---------------------------------------------------------------------------
    // Popup rows in stock's order (emulator: BAND1 TYPE HPF / LPF / PEAK / HI-SHELF / LO-SHELF; TYPE HPF / LPF / BPF
    // (LO-FI + OFF); SOURCE TRACK Track 1..16) mapped to the stored values by name, not by our enum order.
    int popParam = -1;
    static constexpr int kTexturePop = 100;                      // [lofidust] popParam of LO-FI's TEXTURE list (not one param)
    int popValues[FXPOP_MAX] {};
    static constexpr int kListRows = 32;                         // [uipolish] FXCTL_LIST rows' texts
    char listRows[kListRows][24] {};
    juce::String popTitle;
    void openPopup (int param, const char* ttl, std::initializer_list<std::pair<const char*, int>> rows)
    {
        endEqDrag (false);                                                      // [eqtouch]
        auto n = node();
        const auto* ty = fxtree::type (n);
        if (ty == nullptr) return;
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        popParam = param;
        popTitle = ttl;
        vm.pop_title = popTitle.toRawUTF8();
        vm.pop_n = 0; vm.pop_value = -1;
        for (const auto& r : rows)
        {
            if (vm.pop_n >= FXPOP_MAX) break;
            if (r.second == v[param]) vm.pop_value = vm.pop_n;
            vm.pop_items[vm.pop_n] = r.first;
            popValues[vm.pop_n++] = r.second;
        }
        vm.pop_cursor = juce::jmax (0, vm.pop_value);
        vm.pop_top = listwin_open (vm.pop_cursor, vm.pop_n, 14);   // [ui]
        vm.pop_open = 1;
        listAcc = 0;
        logLine (juce::String (title()) + ": " + ttl + " list");
        repaintAll();
    }
    void closePopup() { vm.pop_open = 0; repaintAll(); }
    void resetMeters()
    {
        for (int c = 0; c < 2; ++c) vm.m_in[c] = vm.m_out[c] = vm.m_hold_in[c] = vm.m_hold_out[c] = -240.0f;
        vm.m_gr = 0.0f; vm.src_lit = 0; vm.pop_open = 0;
        if (sp16_offscreen) return;                             // [pushpage]
        float i[2], o[2], g;                                    // peaks gathered while the page was closed: drop them
        app.engine.fxHost().takeMeters (track(), slot, i, g, o);
        lastTrig = app.engine.fxHost().duckTriggers (track(), slot);
    }
    void commitPopup()
    {
        if (popParam == kTexturePop)                            // [lofidust]
        {
            fxtree::setTexture (app, track(), slot, vm.pop_cursor);
            logLine (juce::String (title()) + " track " + juce::String (track() + 1) + " TEXTURE " + fxvis::kTextureNames[vm.pop_cursor & 3]);
            refresh();
        }
        else if (vm.pop_cursor >= 0 && vm.pop_cursor < vm.pop_n && popParam >= 0) setParam (popParam, popValues[vm.pop_cursor]);
        closePopup();
    }
    void popupTouch (int x, int y)
    {
        const int r = fxpage_pop_row_at (&vm, x, y);
        if (r < 0) return;                                      // modal: nothing else (stock: rows only by the selector)
        if (r == vm.pop_cursor) commitPopup();
        else { vm.pop_cursor = r; repaintAll(); }
    }
    void setParam (int k, int32_t value)
    {
        auto n = node();
        const auto* ty = fxtree::type (n);
        if (ty == nullptr || k >= ty->numParams) return;
        fxtree::setValue (app, track(), slot, k, value);
        char b[24] {};
        fxvis::valueText (b, (int) sizeof b, *ty, k, value, nullptr, app.engine.getTempo());
        logLine (juce::String (title()) + " track " + juce::String (track() + 1) + " " + ty->params[k].name + " " + juce::String (b));
        refresh(); repaintAll();
    }
    void control (int h)
    {
        static const char* kTracks[16] = { "Track 1", "Track 2", "Track 3", "Track 4", "Track 5", "Track 6", "Track 7", "Track 8",
                                           "Track 9", "Track 10", "Track 11", "Track 12", "Track 13", "Track 14", "Track 15", "Track 16" };
        auto n = node();
        const auto* ty = fxtree::type (n);
        if (ty == nullptr) return;
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        switch (vm.ctl)
        {
            case FXCTL_EQ:
                openPopup (h == FXHIT_BOX1 ? 6 : 7, h == FXHIT_BOX1 ? "BAND1 TYPE" : "BAND2 TYPE",
                           { { "HPF", 4 }, { "LPF", 3 }, { "PEAK", 2 }, { "HI-SHELF", 1 }, { "LO-SHELF", 0 } });
                break;
            case FXCTL_MMF:
                if (h == FXHIT_BOX1) openPopup (6, "TYPE", { { "HPF", 1 }, { "LPF", 0 }, { "BPF", 2 } });
                else if (h == FXHIT_A && v[7] != 1) setParam (7, 1);              // 12dB/Oct = FilterOrder2
                else if (h == FXHIT_B && v[7] != 2) setParam (7, 2);              // 24dB/Oct = FilterOrder4
                break;
            case FXCTL_LOFI:
                if (h == FXHIT_BOX1) openPopup (6, "TYPE", { { "HPF", 1 }, { "LPF", 0 }, { "BPF", 2 }, { "OFF", 3 } });
                else if (h == FXHIT_BOX2)                                         // [lofidust] rows = fxtree::textureOf
                {
                    openPopup (6, "TEXTURE", {});
                    popParam = kTexturePop;
                    vm.pop_n = 4;
                    for (int i = 0; i < 4; ++i) vm.pop_items[i] = fxvis::kTextureNames[i];
                    vm.pop_value = vm.pop_cursor = fxtree::textureOf (v);
                    vm.pop_top = listwin_open (vm.pop_cursor, vm.pop_n, 14);
                }
                else if (h == FXHIT_A && v[7] != 0) setParam (7, 0);              // PRE
                else if (h == FXHIT_B && v[7] != 1) setParam (7, 1);              // POST
                break;
            case FXCTL_COMP:
                if (h == FXHIT_A && v[7] != 0) setParam (7, 0);                   // PEAK
                else if (h == FXHIT_B && v[7] != 1) setParam (7, 1);              // RMS
                else if (h == FXHIT_C) setParam (6, v[6] ? 0 : 1);                // SOFT KNEE toggles
                break;
            case FXCTL_LIST:                                                      // [uipolish] C3: the param's values
                if (h >= FXHIT_L0 && h - FXHIT_L0 < vm.n_list)
                {
                    const int k = vm.list[h - FXHIT_L0].param;
                    const auto& p = ty->params[k];
                    openPopup (k, p.name, {});
                    vm.pop_n = 0; vm.pop_value = -1;
                    for (int x = p.minValue; x <= p.maxValue && vm.pop_n < FXPOP_MAX && vm.pop_n < kListRows; ++x)
                    {
                        fxvis::valueText (listRows[vm.pop_n], (int) sizeof listRows[0], *ty, k, x, v, app.engine.getTempo());
                        vm.pop_items[vm.pop_n] = listRows[vm.pop_n];
                        popValues[vm.pop_n] = x;
                        if (v[k] == x) vm.pop_value = vm.pop_n;
                        ++vm.pop_n;
                    }
                    vm.pop_cursor = juce::jmax (0, vm.pop_value);
                    vm.pop_top = listwin_open (vm.pop_cursor, vm.pop_n, 14);
                }
                break;
            case FXCTL_DUCK:
                if (h == FXHIT_BOX1)
                {
                    openPopup (7, "SOURCE TRACK", {});
                    vm.pop_n = 0; vm.pop_value = -1;
                    for (int i = 0; i < 16; ++i) { vm.pop_items[i] = kTracks[i]; popValues[i] = i + 1; if (v[7] == i + 1) vm.pop_value = i; }
                    vm.pop_n = 16;
                    vm.pop_cursor = juce::jmax (0, vm.pop_value);
                    vm.pop_top = listwin_open (vm.pop_cursor, vm.pop_n, 14);   // [ui]
                }
                break;
            default: break;
        }
    }

    fxvis::EqDrag eqDrag;                                                       // [eqtouch]
    bool eqDirty = false;
    void endEqDrag (bool repaintCurve)
    {
        const bool was = eqDrag.active() || vm.eq_drag != 0;
        const bool dirty = eqDirty;
        eqDrag.end();
        eqDirty = false;
        vm.eq_drag = 0;
        vm.eq_drag_text[0] = 0;
        if (dirty) refresh();
        if (was && repaintCurve && vm.curve_on)
        {
            int r[4]; fxpage_curve_box (&vm, r);
            repaint ({ r[0], r[1], r[2], r[3] });
        }
    }
    void repaintEqDrag (const fx::TypeInfo& ty, int band, bool freqMoved, bool gainMoved)
    {
        int r[4];
        fxpage_curve_box (&vm, r);
        repaint ({ r[0], r[1], r[2], r[3] });
        const bool sh = shiftLayer (&ty);
        auto mark = [&] (int k)
        {
            if (k < 0 || k > 5) return;
            if (! (vm.knob_hidden >> k & 1)) { fxpage_knob_full_box (k, r); repaint ({ r[0], r[1], r[2], r[3] }); }
            fxpage_dock_cell_box (k, r); repaint ({ r[0], r[1], r[2], r[3] });
        };
        if (freqMoved) mark (fxvis::eqParamKnob (ty, fxvis::EqDrag::freqParam (ty, band), sh));
        if (gainMoved) mark (fxvis::eqParamKnob (ty, fxvis::EqDrag::gainParam (ty, band), sh));
    }
    bool eqGrab (int x, int y)
    {
        if (eqDrag.active() || vm.eq_drag != 0) endEqDrag (true);               // [eqtouch] clear any stale drag before new hit
        if (app.project == nullptr) return false;
        const int ch = curHeld();
        if (curScene() != lastScene || track() != lastTrack || ch != held)
        {
            const bool scTr = curScene() != lastScene || track() != lastTrack;
            lastScene = curScene(); lastTrack = track(); held = ch; shift = app.held ("shift");
            live = {};
            if (scTr) { resetMeters(); tracks::refreshTrackMenu (app); }
            refresh(); repaintAll();
            return false;
        }
        auto n = node();
        const auto* ty = fxtree::type (n);
        if (! fxvis::EqDrag::supports (ty)) return false;
        if (ty != curTy) { live = {}; refresh(); repaintAll(); return false; }
        int32_t shown[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, shown);
        if (held >= 0 && app.seq != nullptr)
            for (int i = 0; i < 6 && i < ty->numParams; ++i)
                if (lockable (i))
                    if (const int32_t raw = app.seq->stepLane (track(), held, slot * 6 + i); raw != seq::kNoLock)
                        shown[i] = fx::laneToValue (ty->params[i], raw);
        if (! eqDrag.begin (vm, *ty, shown, x, y, curScene(), track(), false, held)) return false;
        if (vm.big && fxvis::eqIsParamEq (*ty) && (eqDrag.band >= 2) != upper()) { flip = ! flip; repaint ({ 0, 108, SCREEN_W, SCREEN_H - 108 }); }   // [fxpic]
        if (held >= 0 && app.seq != nullptr)
        {
            const int kf = fxvis::EqDrag::freqParam (*ty, eqDrag.band);
            const int kg = fxvis::EqDrag::gainParam (*ty, eqDrag.band);
            const bool fLock = kf >= 0 && lockable (kf);
            const bool gLock = eqDrag.hasGain && kg >= 0 && lockable (kg);
            if (! fLock && ! gLock)
            {
                app.seq->stepKnobTurned();
                logLine (juce::String (title()) + ": no step lock for this parameter (FX3 / SHIFT layer)");
                endEqDrag (false);
                return true;
            }
            if (! app.seq->stepIsOn (track(), held)) { app.seq->stepKnobTurned(); endEqDrag (false); return true; }
        }
        unsigned liveKnobs = 0;                                                 // [eqtouch] clear any active live knob ticks cleanly
        if (live.on)
        {
            for (int k = 0; k < 6; ++k) if (vm.knob[k].live_on && ! (vm.knob_hidden >> k & 1)) liveKnobs |= 1u << k;
            live = {};
        }
        refresh();
        int r[4]; fxpage_curve_box (&vm, r);
        repaint ({ r[0], r[1], r[2], r[3] });
        for (int k = 0; k < 6; ++k)
            if (liveKnobs >> k & 1u) { fxpage_knob_box (&vm, k, r); repaint ({ r[0], r[1], r[2], r[3] }); }
        return true;
    }

    // [modvis] the values the DSP uses (LFO / ENV / AT / strip / locks, fx::Host::liveValues) on the knobs / dock bars
    // and the pictures. The animated FX icons' rules: ANIMATED FX ICONS on, at most fxanim's frame rate (20 a second),
    // frozen (last frame kept) while the audio load >= its freeze level; only this shown page reads; not while a step is
    // held (its locks are shown), a popup or the picker is open. Repaints only the boxes that changed.
    fxvis::LiveState live;
    int32_t curV[fx::kMaxParams] {};
    const fx::TypeInfo* curTy = nullptr;
    bool maxShown = false;                                                     // [echotimes]
    double liveAt = 0.0;
    void liveValuesTick()
    {
        auto& d = fxanim::driver();
        const bool allowed = app.settings.animFxIcons && ! picking && vm.pop_open == 0 && held < 0 && ! eqDrag.active() && curTy != nullptr;
        fx::LiveValues::Snap snap;
        uint32_t ran = live.ran;
        bool got = false;
        if (allowed)
        {
            const double now = app.nowSec();
            if (now - liveAt < 1.0 / d.hz) return;
            liveAt = now;
            if (d.lastLoad >= d.loadFreeze) { ++d.liveFrozen; return; }
            got = app.engine.fxHost().liveValues (track(), slot, snap, ran);
        }
        else if (! live.on) return;
        int r[fxvis::kLiveRects][4];
        const int n = fxvis::liveUpdate (vm, live, curTy, curV, upper(), slot, app.engine.getTempo(),
                                         got, snap, ran, app.nowSec(), r);
        for (int i = 0; i < n; ++i) repaint ({ r[i][0], r[i][1], r[i][2], r[i][3] });
        if (n > 0) ++d.liveFrames;
    }

    // [fxpageanim] the full page's moving picture (fx/FxPageAnim.h): the icons' rules (setting, <= 20 fps, frozen on load)
    fxpageanim::State pageAnim;
    double animLastSound = -10.0;
    // [rings-fx] a loaded effect's own picture in the big box
    PicScreen ownPic;
    void ownHandles (JuceRenderer& r, juce::Graphics& g) { if (vm.eq_nbands > 0) r.run (g, [this] (emit_fn e, void* c) { fxpage_own_handles (&vm, e, c); }); }   // [clouds-fx]
    // [clouds-fx] a tap on that picture beside its handles: the effect's switch (CLOUDS: FREEZE), on a held step its lock
    bool ownTap (int x, int y)
    {
        const auto* ty = fxtree::type (node()); const auto* d = ty != nullptr ? fx::loaded().byTree (ty->treeName) : nullptr;
        if (d == nullptr || d->tap < 0 || ! ownPic.isOpen() || ! ownPic.box().contains (x, y)) return false;
        const int k = d->tap; int32_t v[fx::kMaxParams] {}; fxtree::readValues (node(), *ty, v);
        const auto& p = ty->params[k]; const auto other = [&] (int32_t a) { return a == p.minValue ? p.maxValue : p.minValue; };
        if (held < 0 || app.seq == nullptr) { setParam (k, other (v[k])); return true; }
        app.seq->stepKnobTurned();
        if (! lockable (k)) { logLine (juce::String (title()) + ": no step lock for this parameter (FX3 / SHIFT layer)"); return true; }
        if (! app.seq->stepIsOn (track(), held)) return true;
        const int32_t raw = app.seq->stepLane (track(), held, slot * 6 + k), nv = other (raw != seq::kNoLock ? fx::laneToValue (p, raw) : v[k]);
        const auto* ex = fx::extra (ty->treeName);
        app.seq->setStepLane (track(), held, slot * 6 + k, fx::valueToLane (p, nv), (ex != nullptr ? ex->lockIdBase : 0x17) + k);
        logLine (juce::String (title()) + " track " + juce::String (track() + 1) + " step " + juce::String (held + 1) + " lock " + p.name + " " + fxtree::logValue (p, nv));
        refresh(); repaintAll(); return true;
    }
    void ownPicTick()
    {
        const auto* want = full && vm.big && vm.pic == PIC_OWN ? PicScreen::of (curTy) : nullptr;
        if (want == nullptr && ! ownPic.isOpen()) return;
        const bool still = ! app.settings.animFxIcons || picking || vm.pop_open != 0;
        int32_t v[fx::kMaxParams] {};
        for (int k = 0; curTy != nullptr && k < curTy->numParams; ++k) v[k] = curV[k];
        if (want != nullptr && ! ownPic.isOpen()) repaint ({ FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H });
        ownPic.tick (want, track() * 4 + slot, v, curTy != nullptr ? curTy->numParams : 0, still, app.nowSec(), app.loadPct, app.haveAudio ? (long) audio_xruns() : 0,
                     [this] (juce::Rectangle<int> r) { repaint (r); });
    }
    void pageAnimTick()
    {
        if (vm.pic == PIC_OWN) return;                                          // [rings-fx]
        if (! full || curTy == nullptr) { if (vm.anim_kind != 0) { vm.anim_kind = 0; pageAnim.reset(); } return; }
        auto& d = fxanim::driver();
        const double now = app.nowSec();
        if (now - pageAnim.at < 1.0 / d.hz && pageAnim.memoTy == curTy) return;   // a new effect: its picture at once
        if (vm.pic != PIC_NONE && pageAnim.memoTy == curTy && ! picGate.due (now, d.hz, d.lastLoad, app.engine.isPlaying() ? app.engine.positionSteps() : -1.0, app.engine.getTempo())) return;   // [fxpic]
        auto& host = app.engine.fxHost();
        const int t = track();
        int v[fx::kMaxParams] {};
        for (int k = 0; k < curTy->numParams; ++k)
        {
            const int32_t x = host.sent (t, slot, k);                           // as the DSP got it (knob + lock + mod)
            v[k] = x != fx::kNoValue ? (int) x : curV[k];
        }
        float pk[2] {};
        app.engine.takeTrackPeaks (t, pk[0], pk[1]);
        const float peak = juce::jmax (pk[0], pk[1]);
        if (peak > 1.0e-4f) animLastSound = now;
        const bool allowed = app.settings.animFxIcons && ! picking && vm.pop_open == 0 && held < 0;
        // TAPE ECHO: the transport only (user 2026-12-08: the reels kept turning after STOP, on the echo tail /
        // the tape's hiss); the others also while the track still sounds
        const bool soundOk = vm.anim_kind != FXA_TAPE && now - animLastSound < 0.5;
        const bool playing = allowed && (app.engine.isPlaying() || soundOk);
        if (playing && d.lastLoad >= d.loadFreeze) { pageAnim.at = now; return; }   // frozen: the last frame stays
        dyn.tick (vm, vm.pic >= PIC_COMP && vm.pic <= PIC_MAXI && playing ? t * 4 + slot : vm.pic >= PIC_COMP && vm.pic <= PIC_MAXI ? dyn.key : fx::DynTap::kNone, now);   // [fxpic]
        const int before = vm.anim_kind;
        const bool wasLit = vm.pic != PIC_NONE && fxpage_pic_lit (&vm) != 0, wasPlay = vm.anim_play != 0;   // [fxpic]
        if (fxpageanim::frame (vm, pageAnim, *curTy, v, app.engine.getTempo(), now, peak,
                               host.lfoPhase (t, slot), host.duckTriggers (t, slot), playing) || before != vm.anim_kind)
        {
            if (vm.pic != PIC_NONE && vm.anim_play && wasPlay && before == vm.anim_kind && ! wasLit && ! fxpage_pic_lit (&vm)) return;   // [fxpic] nothing moves: no frame
            int r[4] { FXCURVE_X, FXCURVE_Y, FXCURVE_W, FXCURVE_H };
            if (vm.big) fxpage_curve_box (&vm, r);
            repaint ({ r[0], r[1], r[2], r[3] });
        }
    }
    fxvis::PicGate picGate;
    fx::DynView dyn;

    // [fxpic] the slot's input behind the curve
    fxvis::SpecView spec;
    void specTick()
    {
        auto& d = fxanim::driver();
        int r[fxvis::SpecView::kRects][4];
        const int n = spec.tick (vm, track() * 4 + slot, full && vm.big != 0 && vm.curve_on != 0 && vm.pic == PIC_NONE, app.settings.animFxIcons && ! picking && vm.pop_open == 0,
                       app.nowSec(), d.hz, d.lastLoad, d.loadFreeze, r,
                       app.engine.isPlaying() ? app.engine.positionSteps() : -1.0, app.engine.getTempo());
        for (int i = 0; i < n; ++i) repaint ({ r[i][0], r[i][1], r[i][2], r[i][3] });
    }

    // meters (COMPRESSOR) and the source lamp (DUCKER): read lock-free from the FX host, ballistics here (UI thread)
    double lastLive = 0.0, lampUntil = 0.0;
    uint32_t lastTrig = 0;
    float holdT[4] {};
    void liveTick()
    {
        if (vm.lfo_on) { lfoTick(); return; }                                // [unitfix3] TREMOLO / AUTO PAN
        if (vm.big) return;                                                 // [fxpic] the picture has its own
        if (vm.ctl != FXCTL_COMP && vm.ctl != FXCTL_DUCK && vm.ctl != FXCTL_LIM) return;   // [unitfix3] + LIMITER
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (now - lastLive < 0.016) return;                                   // ~60 frames a second
        const float dt = (float) juce::jmin (0.1, now - lastLive);
        lastLive = now;
        auto& host = app.engine.fxHost();
        if (vm.ctl == FXCTL_DUCK)
        {
            const uint32_t tr = host.duckTriggers (track(), slot);
            const bool was = vm.src_lit != 0;
            if (tr != lastTrig) { lastTrig = tr; lampUntil = now + 0.1; }
            vm.src_lit = now < lampUntil ? 1 : 0;
            if (was != (vm.src_lit != 0)) repaint ({ 35, 296, 38, 38 });
            return;
        }
        float in[2] {}, out[2] {}, gr = 0.0f;
        const bool got = host.takeMeters (track(), slot, in, gr, out);
        auto db = [] (float x) { return x > 1.0e-6f ? 20.0f * std::log10 (x) : -240.0f; };
        float* shown[4] = { &vm.m_in[0], &vm.m_in[1], &vm.m_out[0], &vm.m_out[1] };
        float* hold[4] = { &vm.m_hold_in[0], &vm.m_hold_in[1], &vm.m_hold_out[0], &vm.m_hold_out[1] };
        const float now4[4] = { got ? db (in[0]) : -240.0f, got ? db (in[1]) : -240.0f, got ? db (out[0]) : -240.0f, got ? db (out[1]) : -240.0f };
        bool changed = false;
        for (int c = 0; c < 4; ++c)
        {   // instant rise, fall 26 dB a second; a 2-dot peak hold kept 1 s (UNVERIFIED: stock's ballistics not measured)
            const float old = *shown[c], oh = *hold[c];
            *shown[c] = juce::jmax (now4[c], juce::jmax (-240.0f, old - 26.0f * dt));
            if (now4[c] >= *hold[c]) { *hold[c] = now4[c]; holdT[c] = 1.0f; }
            else if ((holdT[c] -= dt) <= 0.0f) *hold[c] = juce::jmax (-240.0f, *hold[c] - 26.0f * dt);
            changed |= (int) std::lround (old * 1.25f) != (int) std::lround (*shown[c] * 1.25f) || (int) std::lround (oh * 1.25f) != (int) std::lround (*hold[c] * 1.25f);
        }
        const float og = vm.m_gr;
        vm.m_gr = juce::jmin (got ? gr : 0.0f, juce::jmin (0.0f, og + 26.0f * dt));
        changed |= (int) std::lround (og * 1.25f) != (int) std::lround (vm.m_gr * 1.25f);
        if (changed) repaint ({ 440, 276, 190, 96 });
    }

    // [unitfix3] the LFO's phase dot: the DSP's phase when it published a new one (the slot runs), else advanced here at
    // the LFO's rate (a sleeping slot keeps the picture moving); repainted when the dot moves a column
    float lfoUi = 0.0f, lfoLastDsp = -2.0f;
    double lfoAt = 0.0;
    void lfoTick()
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (now - lfoAt < 0.016) return;
        const float dt = (float) juce::jmin (0.1, now - lfoAt);
        lfoAt = now;
        auto n = node();
        const auto* ty = fxtree::type (n);
        if (ty == nullptr || ! fxvis::lfoType (*ty)) return;
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        const float hz = fx::stock::lfoHz (v[6] != 0, fx::stock::normOf (ty->params[0], v[0]), app.engine.getTempo());
        const float dsp = app.engine.fxHost().lfoPhase (track(), slot);
        if (dsp >= 0.0f && dsp != lfoLastDsp) { lfoLastDsp = dsp; lfoUi = dsp; }
        else { lfoUi += hz * dt; lfoUi -= std::floor (lfoUi); }
        const int col = (int) (lfoUi * (FXCURVE_N - 1));
        if (col != (int) (vm.lfo_dot * (FXCURVE_N - 1)) || vm.lfo_dot < 0.0f)
        {
            vm.lfo_dot = lfoUi;
            repaint ({ FXCURVE_X - 16, FXCURVE_Y, FXCURVE_W + 20, FXCURVE_H });
        }
    }

    void openPicker()
    {
        endEqDrag (false);                                                      // [eqtouch]
        mixtree::lookForEffects (app);                              // [airwindows] a folder added since the start
        const auto cur = fxtree::typeName (node());
        const char* tiles[FXPICK_MAX] {};
        fxvis::fillPicker (pm, cur.toRawUTF8(), tiles, feat::on (feat::ExtraFx));   // [package] [fxvis] page 1 = stock's 11, ours on page 2+
        pickTypes.clear();
        for (int i = 0; i < pm.n; ++i) pickTypes.push_back (tiles[i]);
        picking = true;
        logLine (juce::String (title()) + ": SELECT FX (page " + juce::String (pm.page + 1) + "/" + juce::String (fxpicker_pages (&pm)) + ")");
        repaintAll();
    }

    void flipPage (int d)                                           // [fxapps]
    {
        const int p = juce::jlimit (0, fxpicker_pages (&pm) - 1, pm.page + d);
        if (p == pm.page) return;
        pm.page = p;
        logLine (juce::String (title()) + ": SELECT FX page " + juce::String (p + 1) + "/" + juce::String (fxpicker_pages (&pm)));
        repaintAll();
    }

    bool pickerTouch (int x, int y)
    {
        const int i = fxpicker_hit (&pm, x, y);
        if (i == FXPICK_PREV || i == FXPICK_NEXT) { flipPage (i == FXPICK_NEXT ? 1 : -1); return true; }   // [fxapps]
        if (i == -1) return true;                                   // inside the popup, not on a tile
        return pickTile (i);
    }
    bool pickTile (int i)                                           // [push2flow] a tap on tile i (also Push's pick)
    {
        picking = false;
        if (i >= 0 && i < (int) pickTypes.size())
        {
            fxtree::setType (app, track(), slot, pickTypes[(size_t) i].toRawUTF8());
            tracks::refreshTrackMenu (app);
            resetMeters();
        }
        refresh(); repaintAll();
        return true;
    }
};
