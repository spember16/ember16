// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixout] MIXER > MASTER/SEND FX (PageId::MixFx): the bus effect page. Stock 1.60 (emulator captures in
// private/ref/stock_pages/mixout/): a touch on the MIXER's FX SETTING (MODE or TYPE box) opens it; LS_L_610 with the
// MASTER | SEND radio (lit = the mode in RoutingData effectMode; switching shows the other node's effect), SELECT FX =
// an 11-tile picker (NONE DELAY REVERB CHORUS FLANGER / 2 BAND EQ FILTER LO-FI COMPRESSOR DISTORTION / PHASER, the
// bus bank order), SYNC on the DELAY page, six knobs with GREY labels (no step locks on the bus), plain numbers
// (TIME 509, FEEDBACK 0 .. 100, PRE DELAY 0, ROOM SIZE 50 ...), SYNC TIME 1/8 1/4 1/2 3/4 1/1 2/1 4/1 8/1.
// A fresh pick takes stock's start values (DELAY 500 / 70 / 100 / 0 / 0 / MIX 50, REVERB 0 / 50 / 50 / 0 / 0 / 100);
// picking a type used before in this scene + mode brings its values back (stock: DELAY re-picked kept 509 .. 100).
// BACK: the MIXER.
// [busfx] + every track insert effect on picker page 2 (mix/BusPick.h, user 2026-11-27): their FX page as on a track
// (SHIFT layer, value text, response picture, COMPRESSOR / LIMITER meters, TREMOLO / AUTO PAN LFO dot, DUCKER SOURCE
// TRACK list + trigger lamp); no step locks and no LFO / ENV / AT destinations (those are per track slot). Storage:
// mix/BusTree.h. The selector (stock's bus page: no meaning found, UNVERIFIED) walks the page's controls as on the FX
// pages (bigknob); in the picker it flips pages.
// [busboth] BUS FX = BOTH (mix/MixTree.h both()): both effects play; MASTER | SEND picks which one this page edits (its
// own type / values / picker / meters, engine slot mixtree::editSlot); an amber BOTH badge left of the radio. SHIFT +
// tap MASTER | SEND toggles BUS FX STOCK <-> BOTH (as SHIFT + FX SETTING on the MIXER and the UTILITY row).
#pragma once
#include "PushListKit.h"           // [push2flow] the Push list browser
#include "PushFx.h"                // [pushlook2] its picture on Push
#include "../Page.h"
#include "../Log.h"
#include "../mix/MixTree.h"
#include "../mix/BusPickerModel.h"                     // [busfx]
#include "../fx/FxPageModel.h"
#include "../fx/EqDrag.h"                              // [eqtouch]
#include "../fx/SpecView.h"                            // [fxpic]
#include "../FxAnim.h"
#include "TrackShared.h"
extern "C" {
#include "../../../src/fxpage.h"
#include "../../../src/mixer.h"                        // [busboth] mixer_both_badge
}

class MixFxPage final : public Page
{
public:
    bool popupOpen() const override { return vm.pop_open != 0 || picking; }  // [uitweaks] a popup: no header BPM box (Shell)
    using Page::Page;
    const char* title() const override { return "MASTER/SEND FX"; }

    void enter() override { picking = false; vm.pop_open = 0; lastScene = curScene(); shift = app.held ("shift"); endEqDrag (false); resetLive(); refresh(); }
    void leave() override { picking = false; vm.pop_open = 0; endEqDrag (false); spec.off (vm); }
    // [push2flow] the Push list browser: a drop-down, else the SELECT FX grid; Add Device on MASTER / SEND FX = SELECT FX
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
    bool pushOpenPicker() override { if (! picking) openPicker(); return true; }
    // [pushlook2] its picture and name on Push's screen
    pushfx::Memo pushMemo;
    bool pushPicture (push::FxPic& p) override
    {
        if (app.project == nullptr || picking || vm.pop_open) return false;
        auto n = mixtree::effNode (app);
        const auto* ty = mixtree::fxType (n);
        int32_t v[fx::kMaxParams] {};
        if (ty != nullptr) fxtree::readValues (n, *ty, v);
        return pushfx::picture (p, pushMemo, ty, v, app.engine.getTempo());
    }
    const char* pushName() override { return vm.name != nullptr ? vm.name : ""; }
    // [pushctl] this page's buttons on Push's upper row (MASTER / SEND with SHIFT = BOTH, as a touch)
    bool pushControls (PushControl (&c)[kPushControls], const char**) override
    {
        if (app.project == nullptr || ! pushctl::fromFx (vm, c)) return false;
        if (both) c[5].lit = c[6].lit = true;
        return true;
    }
    void pushControl (int id) override
    {
        if (app.project == nullptr || vm.pop_open || picking) return;
        if (id == pushctl::kSelectFx) openPicker();
        else if (id == pushctl::kSync && vm.has_sync) toggleSync();
        else if (id == pushctl::kMaster || id == pushctl::kSend) busMode (id == pushctl::kMaster);
        else if (id > pushctl::kBox) control (id - pushctl::kBox);
    }
    void busMode (bool master)
    {
        endEqDrag (true);                                                       // [eqtouch]
        if (app.held ("shift")) { mixtree::setBoth (app, ! mixtree::both (app)); resetLive(); refresh(); repaintAll(); return; }   // [busboth]
        if (master != mixtree::masterMode (app)) { mixtree::setMode (app, master); resetLive(); refresh(); repaintAll(); }
    }
    void treeEdited() override { if (picking || vm.pop_open) return; refresh(); repaintAll(); }   // [pushpage]
    void tick() override                                                          // [busfx] SHIFT layer, meters / lamp / LFO
    {
        const int sc = curScene();
        if (sc != lastScene) { lastScene = sc; endEqDrag (false); resetLive(); refresh(); repaintAll(); return; }
        const bool sh = app.held ("shift");
        if (sh != shift) { shift = sh; if (! picking) { refresh(); repaint ({ 0, 108, SCREEN_W, SCREEN_H - 108 }); } }   // [uipolish] + the header's SHIFT marker
        if (! picking && ! vm.pop_open)
        {   // [echotimes] a tempo change that turns MAX on / off
            int32_t v[fx::kMaxParams] {};
            auto n = mixtree::effNode (app);
            const auto* ty = mixtree::fxType (n);
            if (ty != nullptr) fxtree::readValues (n, *ty, v);
            if (fxvis::echoMax (ty, v, app.engine.getTempo()) != maxShown) { refresh(); repaint ({ 0, 175, SCREEN_W, SCREEN_H - 175 }); }
        }
        if (sp16_offscreen) return;                                             // [pushpage]
        if (! picking && ! vm.pop_open) liveTick();
        specTick();                                                             // [fxpic]
    }
    // [busfx][bigknob] selector walk: back, MASTER, SEND, SELECT FX, SYNC, the control boxes (push = a tap)
    bool focusList (focus::List& l) override
    {
        if (vm.pop_open || picking) return false;
        int b[8][5];
        const int n = fxpage_focus_boxes (&vm, b, 8);
        for (int i = 0; i < n; ++i)
        {
            l.add (b[i][0], b[i][1], b[i][2], b[i][3], b[i][4]);
            if (b[i][4] == 1) { l.add (479, 115, 75, 57, 4); l.add (554, 115, 75, 57, 5); }      // MASTER | SEND
        }
        return true;
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        if (eqDirty) { eqDirty = false; refresh(); }                            // [eqtouch] coalesced drag refresh
        r.run (g, [this] (emit_fn e, void* c)
        {
            fxpage_walk (&vm, e, c);
            if (vm.pop_open) fxpage_pop_walk (&vm, e, c);
            if (both && ! picking) mixer_both_badge (vm.big ? 385 : 440, vm.big ? 150 : 136, otherText.toRawUTF8(), e, c);   // [busboth]
            if (picking) fxpicker_walk (&pm, e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (vm.pop_open)
        {
            if (! std::strcmp (n, "back")) { vm.pop_open = 0; resetLive(); repaintAll(); }
            else if (! std::strcmp (n, "selector")) commitPopup();
            return true;
        }
        if (! std::strcmp (n, "back"))
        {
            if (picking) { picking = false; repaintAll(); return true; }
            app.go (PageId::Mixer);
            return true;
        }
        return false;
    }

    bool touch (int x, int y) override
    {
        if (picking) return pickerTouch (x, y);
        if (vm.pop_open)
        {
            const int r = fxpage_pop_row_at (&vm, x, y);
            if (r >= 0) { if (r == vm.pop_cursor) commitPopup(); else { vm.pop_cursor = r; repaintAll(); } }
            return true;
        }
        if (fxpage_hit_back (x, y)) { app.go (PageId::Mixer); return true; }
        if (const int m = fxpage_hit_busmode_m (&vm, x, y))
        { busMode (m == 1); return true; }
        if (fxpage_hit_selectfx_m (&vm, x, y)) { openPicker(); return true; }
        if (vm.has_sync && fxpage_hit_sync_m (&vm, x, y)) { toggleSync(); return true; }
        if (const int h = fxpage_ctl_hit (&vm, x, y)) { control (h); return true; }
        if (eqGrab (x, y)) return true;                                         // [eqtouch]
        return y < 391;
    }

    // [eqtouch] drag a grabbed EQ band handle on the bus FX page (2 BAND EQ / PARAMETRIC EQ / CHANNEL EQ)
    bool touchFluid (int x, int y) override { return ! picking && ! vm.pop_open && vm.eq_nbands > 0 && fxpage_eq_hit (&vm, x, y) >= 0; }
    bool touchDrag (int x, int y) override
    {
        if (! eqDrag.active() || picking || vm.pop_open || app.project == nullptr) return false;
        auto n = mixtree::effNode (app);
        const auto* ty = mixtree::fxType (n);
        if (! eqDrag.matches (ty, curScene(), -1, mixtree::masterMode (app))) { endEqDrag (true); return false; }
        if (eqDrag.resting (x, y)) return true;                                 // a tap
        const int kf = fxvis::EqDrag::freqParam (*ty, eqDrag.band), kg = fxvis::EqDrag::gainParam (*ty, eqDrag.band);
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        if (eqDrag.hasGain != fxvis::EqDrag::bandHasGain (*ty, eqDrag.band, v)) { endEqDrag (true); return false; }
        int32_t nf = v[kf], ng = (eqDrag.hasGain && kg >= 0) ? v[kg] : 0;
        eqDrag.valuesAt (vm, *ty, x, y, nf, ng, fxvis::eqOutDb (*ty, v));
        bool fMoved = false, gMoved = false;
        if (nf != v[kf]) { mixtree::setValue (app, kf, nf); fMoved = true; }
        if (eqDrag.hasGain && kg >= 0 && ng != v[kg]) { mixtree::setValue (app, kg, ng); gMoved = true; }
        if (fMoved || gMoved) { eqDrag.changed = true; eqDirty = true; repaintEqDrag (*ty, eqDrag.band, fMoved, gMoved); }
        return true;
    }

    void touchUp() override
    {
        if (! eqDrag.active()) return;
        if (eqDirty) { eqDirty = false; refresh(); }
        if (eqDrag.changed && vm.eq_drag_text[0]) logLine (juce::String ("MASTER/SEND FX ") + juce::String (vm.eq_drag_text));
        endEqDrag (true);
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (picking) return fxpicker_hit (&pm, x, y) >= 0 ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
        if (vm.pop_open) return fxpage_pop_row_at (&vm, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};
        if (fxpage_hit_back (x, y) || fxpage_hit_busmode_m (&vm, x, y) || fxpage_hit_selectfx_m (&vm, x, y)
            || (vm.has_sync && fxpage_hit_sync_m (&vm, x, y)) || fxpage_ctl_hit (&vm, x, y) != FXHIT_NONE)
            return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        return {};
    }

    void listScroll (int dy) override                           // [busfx] DUCKER SOURCE TRACK list (16 rows, 14 shown)
    {
        if (! vm.pop_open) return;
        int top = vm.pop_top;
        if (dragRows (listAcc, dy, top, vm.pop_n, 14)) { vm.pop_top = top; repaintAll(); }
    }

    void encoders (const panel_state_t& ps) override
    {
        if (picking && ps.enc_delta[6] != 0) { flipPage (ps.enc_delta[6] > 0 ? 1 : -1); return; }   // [busfx] picker pages
        if (vm.pop_open)
        {
            if (const int d = ps.enc_delta[6]) { vm.pop_cursor = listwin_step (vm.pop_cursor, d > 0 ? 1 : -1, &vm.pop_top, vm.pop_n, 14); repaintAll(); }   // [ui]
            return;
        }
        if (picking || app.project == nullptr) return;
        bool changed = false;
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;     // [unitfix3] speed -> fine / coarse
        for (int k = 0; k < 6; ++k)
        {
            const float sp = speed[k].update (ps.enc_delta[k], now);
            if (ps.enc_delta[k] != 0 || ps.enc_fast[k] != 0) changed |= turn (k, ps.enc_delta[k], ps.enc_fast[k], sp);
        }
        if (changed) { refresh(); repaint ({ 0, 175, SCREEN_W, SCREEN_H - 175 }); }
    }

private:
    fxpage_model_t vm {};
    fxpicker_model_t pm {};
    bool picking = false, shift = false;                                       // [busfx] shift
    bool maxShown = false;                                                     // [echotimes]
    bool both = false;                                                         // [busboth] BUS FX = BOTH (badge)
    int lastScene = -1;                                                        // [eqtouch]
    const fx::TypeInfo* curBusTy = nullptr;
    int curScene() const { return app.project != nullptr ? app.project->scene : -1; }
    juce::String otherText;                                                    // [busboth] "+ MASTER: FILTER" (the other effect)
    int listAcc = 0;
    juce::String nameBuf;
    static constexpr int kTexturePop = 100;                                    // [lofidust] popParam of LO-FI's TEXTURE list
    int popParam = -1, popValues[FXPOP_MAX] {};
    juce::String popTitle;

    static bool sendDelay (const fx::TypeInfo* ty) { return ty == &mix::kSendDelayType; }
    static bool own (const fx::TypeInfo* ty) { return ty == &mix::kSendDelayType || ty == &mix::kSendReverbType; }

    // [fxpic] PARAM EQ: a touched handle 3 / 4 turns the knobs to its layer without SHIFT (1 / 2 turns them back); SHIFT then shows the other
    bool flip = false;
    bool upper() const { return shift != flip; }
    bool shiftLayer (const fx::TypeInfo* ty) const { return upper() && ty != nullptr && fxvis::hasShiftLayer (*ty); }   // [busfx]
    void refresh()
    {
        eqDirty = false;
        vm.home = &app.model;
        vm.tm = nullptr;
        vm.full = 1; vm.bus = 1; vm.slot = 2;
        vm.bus_master = mixtree::masterMode (app) ? 1 : 0;
        both = mixtree::both (app);                                            // [busboth]
        {
            const bool om = ! mixtree::masterMode (app);
            otherText = juce::String ("+ ") + (om ? "MASTER: " : "SEND: ") + mix::busChoices()[(size_t) bustree::choice (mixtree::fxNode (app, om))].caption;
        }
        auto n = mixtree::effNode (app);                                       // [busfx] stock's node or our Sp16BusFx
        const auto* ty = mixtree::fxType (n);
        const auto tname = fxtree::typeName (n);
        const auto* ex = bustree::isOurs (n) ? fx::extra (tname.toRawUTF8()) : nullptr;   // [busfx] as FxPage::refresh
        const bool ownIcon = ex != nullptr && (ex->tmIndex < 0 || ex->icon != nullptr);    // [uipolish] Def::icon wins (as FxPage)
        vm.fx_index = ty == nullptr ? 0 : ownIcon ? -1 : ex != nullptr ? ex->tmIndex : trackmenu_fx_index (tname.toRawUTF8());
        vm.own_icon = ownIcon ? fx::iconImage (ex) : nullptr;
        nameBuf = ty != nullptr ? juce::String (fxvis::pageName (*ty)) : juce::String ("NONE");
        if (const auto mn = bustree::missingName (mixtree::fxNode (app)); mn.isNotEmpty()) nameBuf = mn + " MISSING";    // [airwindows]
        vm.name = nameBuf.toRawUTF8();
        int32_t v[fx::kMaxParams] {};
        if (ty != nullptr) fxtree::readValues (n, *ty, v);
        maxShown = fxvis::echoMax (ty, v, app.engine.getTempo());               // [echotimes]
        curBusTy = ty;
        const bool dragOn = eqDrag.matches (ty, curScene(), -1, mixtree::masterMode (app));
        if (eqDrag.active() && ! dragOn) eqDrag.end();
        fxvis::fillPage (vm, ty, v, nullptr, upper(), 2, app.engine.getTempo());   // slot 2: grey labels (no locks); [busfx] SHIFT
        if (dragOn && eqDrag.band < vm.eq_nbands)
        {
            vm.eq_drag = eqDrag.band + 1;
            fxvis::EqDrag::formatReadout (vm.eq_drag_text, (int) sizeof vm.eq_drag_text, *ty, eqDrag.band, v, eqDrag.hasGain, app.engine.getTempo());
        }
        else { vm.eq_drag = 0; vm.eq_drag_text[0] = 0; }
        if (vm.lfo_on) vm.lfo_dot = lfoUi;                                      // [busfx] keep the dot where it is
        if (own (ty))                                                              // stock shows plain integers
            for (int k = 0; k < 6; ++k)
            {
                if (sendDelay (ty) && k == 0 && v[6] != 0) fx::stock::syncTextAt (ty, 0, v[0], app.engine.getTempo(), vm.knob[0].value, (int) sizeof vm.knob[0].value);   // [echotimes]
                else std::snprintf (vm.knob[k].value, sizeof vm.knob[k].value, "%d", (int) v[k]);
            }
    }

    fxvis::KnobSpeed speed[6];                                      // [unitfix3]
    bool turn (int k, int d, int units, float sp)
    {
        auto n = mixtree::effNode (app);                                // [busfx]
        const auto* ty = mixtree::fxType (n);
        if (ty == nullptr) return false;
        const bool layer = shiftLayer (ty);                             // [busfx] SHIFT = params 6..11 (our effects)
        k = fxvis::pageSlot (*ty, k, layer);                 // [integrate] COMPRESSOR: stock's knob order (fixes)
        if (! fxvis::knobParam (*ty, k)) return false;
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        const auto& p = ty->params[k];
        int32_t nv;
        const bool table = fxvis::syncStepped (*ty, k, v);              // [echotimes] SEND DELAY too
        const int grid = own (ty) ? 0 : fx::stock::gridSteps (ty, k);  // [busfx] DUCKER CURVE, DISTORTION DRIVE (as FxPage)
        if ((table || grid > 0 ? d : units) == 0) return false;         // [unitfix3]
        if (shift && ! fxvis::hasShiftLayer (*ty)) sp = 0.0f;                                // no SHIFT layer: SHIFT = fine
        if (table) nv = fx::stock::syncValue (ty, k, fx::stock::syncIndex (ty, k, v[k]) + (d > 0 ? 1 : -1));
        else if (grid > 0)
        {
            int g = fx::stock::gridIndex (ty, k, v[k]);
            if (d > 0 && fx::stock::gridValue (ty, k, g) > v[k]) --g;
            if (d < 0 && fx::stock::gridValue (ty, k, g) < v[k]) ++g;
            nv = fx::stock::gridValue (ty, k, g + d * fxvis::gridPoints (sp));
        }
        else nv = fxvis::stepValue (*ty, k, v[k], units, sp);          // [unitfix3] slow = fine, quick = coarse
        if (nv == v[k]) return false;
        mixtree::setValue (app, k, nv);
        if (eqDrag.active() && eqDrag.conflictsWithParam (*ty, k)) endEqDrag (false);       // [eqtouch]
        logLine (juce::String ("MASTER/SEND FX ") + p.name + " " + fxtree::logValue (p, nv));
        return true;
    }

    void toggleSync()
    {
        auto n = mixtree::effNode (app);                                // [busfx]
        const auto* ty = mixtree::fxType (n);
        const int sp = ty != nullptr ? fxvis::syncParam (*ty) : -1;
        if (sp < 0) return;
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        const double bpm = app.engine.getTempo();
        // SEND DELAY, stock: 509 ms -> SYNC shows 1/1 at 120 (the nearest note); back: that note's length at the tempo
        for (int k = 0; k < 6 && k < ty->numParams; ++k)
        {
            fx::stock::SyncSpec s;
            if (! fx::stock::syncSpec (ty, k, s)) continue;
            const int nv = v[sp] ? fx::stock::fromSync (ty, k, v[k], bpm) : fx::stock::toSync (ty, k, v[k], bpm);
            if (nv != v[k]) mixtree::setValue (app, k, nv);
        }
        mixtree::setValue (app, sp, v[sp] ? 0 : 1);
        refresh(); repaintAll();
    }

    // stock's page controls of the reused insert types (2 BAND EQ, FILTER, LO-FI, COMPRESSOR): same rows as FX pages
    static constexpr int kListRows = 32;                                // [uipolish] FXCTL_LIST rows' texts
    char listRows[kListRows][24] {};
    void openPopup (int param, const char* ttl, std::initializer_list<std::pair<const char*, int>> rows, int cur)
    {
        endEqDrag (false);                                                      // [eqtouch]
        popParam = param; popTitle = ttl; vm.pop_title = popTitle.toRawUTF8();
        vm.pop_n = 0; vm.pop_value = -1;
        for (const auto& r : rows)
        {
            if (r.second == cur) vm.pop_value = vm.pop_n;
            vm.pop_items[vm.pop_n] = r.first; popValues[vm.pop_n++] = r.second;
        }
        vm.pop_cursor = juce::jmax (0, vm.pop_value); vm.pop_top = listwin_open (vm.pop_cursor, vm.pop_n, 14); vm.pop_open = 1;   // [ui]
        repaintAll();
    }
    void commitPopup()
    {
        if (popParam == kTexturePop) mixtree::setTexture (app, vm.pop_cursor);     // [lofidust]
        else if (vm.pop_cursor >= 0 && vm.pop_cursor < vm.pop_n && popParam >= 0) mixtree::setValue (app, popParam, popValues[vm.pop_cursor]);
        vm.pop_open = 0; refresh(); repaintAll();
    }
    void control (int h)
    {
        auto n = mixtree::effNode (app);                                // [busfx]
        const auto* ty = mixtree::fxType (n);
        if (ty == nullptr) return;
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        auto set = [&] (int k, int x) { if (v[k] != x) { mixtree::setValue (app, k, x); refresh(); repaintAll(); } };
        switch (vm.ctl)
        {
            case FXCTL_EQ:
                openPopup (h == FXHIT_BOX1 ? 6 : 7, h == FXHIT_BOX1 ? "BAND1 TYPE" : "BAND2 TYPE",
                           { { "HPF", 4 }, { "LPF", 3 }, { "PEAK", 2 }, { "HI-SHELF", 1 }, { "LO-SHELF", 0 } }, v[h == FXHIT_BOX1 ? 6 : 7]);
                break;
            case FXCTL_MMF:
                if (h == FXHIT_BOX1) openPopup (6, "TYPE", { { "HPF", 1 }, { "LPF", 0 }, { "BPF", 2 } }, v[6]);
                else set (7, h == FXHIT_A ? 1 : 2);
                break;
            case FXCTL_LOFI:
                if (h == FXHIT_BOX1) openPopup (6, "TYPE", { { "HPF", 1 }, { "LPF", 0 }, { "BPF", 2 }, { "OFF", 3 } }, v[6]);
                else if (h == FXHIT_BOX2)                                  // [lofidust] rows = fxtree::textureOf
                {
                    openPopup (kTexturePop, "TEXTURE", {}, -1);
                    vm.pop_n = 4;
                    for (int i = 0; i < 4; ++i) vm.pop_items[i] = fxvis::kTextureNames[i];
                    vm.pop_value = vm.pop_cursor = fxtree::textureOf (v);
                }
                else set (7, h == FXHIT_A ? 0 : 1);
                break;
            case FXCTL_COMP:
                if (h == FXHIT_C) set (6, v[6] ? 0 : 1); else set (7, h == FXHIT_A ? 0 : 1);
                break;
            case FXCTL_LIST:                                            // [uipolish] C3 (TRANSIENT CLIP), as FxPage
                if (h >= FXHIT_L0 && h - FXHIT_L0 < vm.n_list)
                {
                    const int k = vm.list[h - FXHIT_L0].param;
                    const auto& p = ty->params[k];
                    openPopup (k, p.name, {}, -1);
                    vm.pop_n = 0; vm.pop_value = -1;
                    for (int x = p.minValue; x <= p.maxValue && vm.pop_n < kListRows; ++x)
                    {
                        fxvis::valueText (listRows[vm.pop_n], (int) sizeof listRows[0], *ty, k, x, v, app.engine.getTempo());
                        vm.pop_items[vm.pop_n] = listRows[vm.pop_n]; popValues[vm.pop_n] = x;
                        if (v[k] == x) vm.pop_value = vm.pop_n;
                        ++vm.pop_n;
                    }
                    vm.pop_cursor = juce::jmax (0, vm.pop_value);
                    vm.pop_top = listwin_open (vm.pop_cursor, vm.pop_n, 14);
                    listAcc = 0;
                }
                break;
            case FXCTL_DUCK:                                            // [busfx] SOURCE TRACK (as FxPage)
                if (h == FXHIT_BOX1)
                {
                    static const char* kTr[16] = { "Track 1", "Track 2", "Track 3", "Track 4", "Track 5", "Track 6", "Track 7", "Track 8",
                                                   "Track 9", "Track 10", "Track 11", "Track 12", "Track 13", "Track 14", "Track 15", "Track 16" };
                    openPopup (7, "SOURCE TRACK", {}, -1);
                    vm.pop_n = 16; vm.pop_value = -1;
                    for (int i = 0; i < 16; ++i) { vm.pop_items[i] = kTr[i]; popValues[i] = i + 1; if (v[7] == i + 1) vm.pop_value = i; }
                    vm.pop_cursor = juce::jmax (0, vm.pop_value);
                    vm.pop_top = listwin_open (vm.pop_cursor, vm.pop_n, 14);
                    listAcc = 0;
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
        if (curScene() != lastScene) { lastScene = curScene(); resetLive(); refresh(); repaintAll(); return false; }
        auto n = mixtree::effNode (app);
        const auto* ty = mixtree::fxType (n);
        if (! fxvis::EqDrag::supports (ty)) return false;
        if (ty != curBusTy) { resetLive(); refresh(); repaintAll(); return false; }
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        if (! eqDrag.begin (vm, *ty, v, x, y, curScene(), -1, mixtree::masterMode (app))) return false;
        if (vm.big && fxvis::eqIsParamEq (*ty) && (eqDrag.band >= 2) != upper()) { flip = ! flip; repaint ({ 0, 108, SCREEN_W, SCREEN_H - 108 }); }   // [fxpic]
        refresh();
        int r[4]; fxpage_curve_box (&vm, r);
        repaint ({ r[0], r[1], r[2], r[3] });
        return true;
    }

    // [busfx] the picker: page 1 = stock's 11 bus tiles (NONE + the bank), page 2 = the track insert effects
    void openPicker()
    {
        endEqDrag (false);                                                      // [eqtouch]
        mixtree::lookForEffects (app);                                           // [airwindows]
        mix::fillBusPicker (pm, mixtree::fxIndex (app), feat::on (feat::ExtraFx));   // [package]
        picking = true;
        logLine ("MASTER/SEND FX: SELECT FX (page " + juce::String (pm.page + 1) + "/" + juce::String (fxpicker_pages (&pm)) + ")");
        repaintAll();
    }
    void flipPage (int d)
    {
        const int p = juce::jlimit (0, fxpicker_pages (&pm) - 1, pm.page + d);
        if (p == pm.page) return;
        pm.page = p;
        logLine ("MASTER/SEND FX: SELECT FX page " + juce::String (p + 1) + "/" + juce::String (fxpicker_pages (&pm)));
        repaintAll();
    }
    bool pickerTouch (int x, int y)
    {
        const int i = fxpicker_hit (&pm, x, y);
        if (i == FXPICK_PREV || i == FXPICK_NEXT) { flipPage (i == FXPICK_NEXT ? 1 : -1); return true; }
        if (i == -1) return true;
        return pickTile (i);
    }
    bool pickTile (int i)                                           // [push2flow] a tap on tile i (also Push's pick)
    {
        picking = false;
        if (i >= 0 && i < pm.n && i != pm.current) { mixtree::setType (app, i); resetLive(); }
        refresh(); repaintAll();
        return true;
    }

    // [busfx] live parts of the page, read lock-free from the bus (mix/MixBus.h), ballistics as FxPage::liveTick
    double lastLive = 0.0, lampUntil = 0.0, lfoAt = 0.0;
    uint32_t lastTrig = 0;
    float holdT[4] {}, lfoUi = 0.0f, lfoLastDsp = -2.0f;
    void resetLive()
    {
        for (int c = 0; c < 2; ++c) vm.m_in[c] = vm.m_out[c] = vm.m_hold_in[c] = vm.m_hold_out[c] = -240.0f;
        vm.m_gr = 0.0f; vm.src_lit = 0;
        if (sp16_offscreen) return;                                          // [pushpage]
        float i[2], o[2], g;
        app.engine.bus().takeMeters (mixtree::editSlot (app), i, g, o);      // [busboth] the edited slot
        lastTrig = app.engine.bus().duckTriggers (mixtree::editSlot (app));
    }
    fxvis::SpecView spec;                                                       // [fxpic] the bus effect's input behind the curve
    void specTick()
    {
        auto& d = fxanim::driver();
        int r[fxvis::SpecView::kRects][4];
        const int n = spec.tick (vm, fx::SpecTap::kBus + mixtree::editSlot (app), vm.big != 0 && vm.curve_on != 0 && vm.pic == PIC_NONE,
                       app.settings.animFxIcons && ! picking && vm.pop_open == 0, app.nowSec(), d.hz, d.lastLoad, d.loadFreeze, r,
                       app.engine.isPlaying() ? app.engine.positionSteps() : -1.0, app.engine.getTempo());
        for (int i = 0; i < n; ++i) repaint ({ r[i][0], r[i][1], r[i][2], r[i][3] });
    }
    void liveTick()
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        auto& bus = app.engine.bus();
        if (vm.lfo_on)
        {
            if (now - lfoAt < 0.016) return;
            const float dt = (float) juce::jmin (0.1, now - lfoAt);
            lfoAt = now;
            auto n = mixtree::effNode (app);
            const auto* ty = mixtree::fxType (n);
            if (ty == nullptr || ! fxvis::lfoType (*ty)) return;
            int32_t v[fx::kMaxParams] {};
            fxtree::readValues (n, *ty, v);
            const float hz = fx::stock::lfoHz (v[6] != 0, fx::stock::normOf (ty->params[0], v[0]), app.engine.getTempo());
            const float dsp = bus.lfoPhase (mixtree::editSlot (app));          // [busboth]
            if (dsp >= 0.0f && dsp != lfoLastDsp) { lfoLastDsp = dsp; lfoUi = dsp; }
            else { lfoUi += hz * dt; lfoUi -= std::floor (lfoUi); }
            const int col = (int) (lfoUi * (FXCURVE_N - 1));
            if (col != (int) (vm.lfo_dot * (FXCURVE_N - 1)) || vm.lfo_dot < 0.0f)
            {
                vm.lfo_dot = lfoUi;
                repaint ({ FXCURVE_X - 16, FXCURVE_Y, FXCURVE_W + 20, FXCURVE_H });
            }
            return;
        }
        if (vm.ctl != FXCTL_COMP && vm.ctl != FXCTL_DUCK && vm.ctl != FXCTL_LIM) return;
        if (now - lastLive < 0.016) return;
        const float dt = (float) juce::jmin (0.1, now - lastLive);
        lastLive = now;
        if (vm.ctl == FXCTL_DUCK)
        {
            const uint32_t tr = bus.duckTriggers (mixtree::editSlot (app));    // [busboth]
            const bool was = vm.src_lit != 0;
            if (tr != lastTrig) { lastTrig = tr; lampUntil = now + 0.1; }
            vm.src_lit = now < lampUntil ? 1 : 0;
            if (was != (vm.src_lit != 0)) repaint ({ 35, 296, 38, 38 });
            return;
        }
        float in[2] {}, out[2] {}, gr = 0.0f;
        const bool got = bus.takeMeters (mixtree::editSlot (app), in, gr, out);   // [busboth]
        auto db = [] (float x) { return x > 1.0e-6f ? 20.0f * std::log10 (x) : -240.0f; };
        float* shown[4] = { &vm.m_in[0], &vm.m_in[1], &vm.m_out[0], &vm.m_out[1] };
        float* hold[4] = { &vm.m_hold_in[0], &vm.m_hold_in[1], &vm.m_hold_out[0], &vm.m_hold_out[1] };
        const float now4[4] = { got ? db (in[0]) : -240.0f, got ? db (in[1]) : -240.0f, got ? db (out[0]) : -240.0f, got ? db (out[1]) : -240.0f };
        bool changed = false;
        for (int c = 0; c < 4; ++c)
        {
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
};
