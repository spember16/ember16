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
#include "../Page.h"
#include "../Log.h"
#include "../mix/MixTree.h"
#include "../mix/BusPickerModel.h"                     // [busfx]
#include "../fx/FxPageModel.h"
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

    void enter() override { picking = false; vm.pop_open = 0; resetLive(); refresh(); }
    void leave() override { picking = false; vm.pop_open = 0; }
    void tick() override                                                          // [busfx] SHIFT layer, meters / lamp / LFO
    {
        const bool sh = app.held ("shift");
        if (sh != shift) { shift = sh; if (! picking) { refresh(); repaint ({ 0, 108, SCREEN_W, SCREEN_H - 108 }); } }   // [uipolish] + the header's SHIFT marker
        if (! picking && ! vm.pop_open) liveTick();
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
        r.run (g, [this] (emit_fn e, void* c)
        {
            fxpage_walk (&vm, e, c);
            if (vm.pop_open) fxpage_pop_walk (&vm, e, c);
            if (both && ! picking) mixer_both_badge (440, 136, otherText.toRawUTF8(), e, c);   // [busboth]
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
        if (const int m = fxpage_hit_busmode (x, y))
        {
            if (app.held ("shift")) { mixtree::setBoth (app, ! mixtree::both (app)); resetLive(); refresh(); repaintAll(); return true; }   // [busboth]
            if ((m == 1) != mixtree::masterMode (app)) { mixtree::setMode (app, m == 1); resetLive(); refresh(); repaintAll(); }
            return true;
        }
        if (fxpage_hit_selectfx (x, y)) { openPicker(); return true; }
        if (vm.has_sync && fxpage_hit_sync_m (&vm, x, y)) { toggleSync(); return true; }
        if (const int h = fxpage_ctl_hit (&vm, x, y)) { control (h); return true; }
        return y < 391;
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (picking) return fxpicker_hit (&pm, x, y) >= 0 ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
        if (vm.pop_open) return fxpage_pop_row_at (&vm, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};
        if (fxpage_hit_back (x, y) || fxpage_hit_busmode (x, y) || fxpage_hit_selectfx (x, y)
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
    bool both = false;                                                         // [busboth] BUS FX = BOTH (badge)
    juce::String otherText;                                                    // [busboth] "+ MASTER: FILTER" (the other effect)
    int listAcc = 0;
    juce::String nameBuf;
    int popParam = -1, popValues[FXPOP_MAX] {};
    juce::String popTitle;

    static bool sendDelay (const fx::TypeInfo* ty) { return ty == &mix::kSendDelayType; }
    static bool own (const fx::TypeInfo* ty) { return ty == &mix::kSendDelayType || ty == &mix::kSendReverbType; }
    static int syncIdx (int v) { return juce::jlimit (0, 7, (int) std::lround ((v - 10) / 3990.0 * 7.0)); }
    static int syncVal (int i) { return 10 + (int) std::lround (juce::jlimit (0, 7, i) / 7.0 * 3990.0); }
    static void syncText (int v, char* out, int n)
    {
        static const char* t[8] = { "1/8", "1/4", "1/2", "3/4", "1/1", "2/1", "4/1", "8/1" };
        std::snprintf (out, (size_t) n, "%s", t[syncIdx (v)]);
    }

    bool shiftLayer (const fx::TypeInfo* ty) const { return shift && ty != nullptr && fxvis::hasShiftLayer (*ty); }   // [busfx]
    void refresh()
    {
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
        vm.name = nameBuf.toRawUTF8();
        int32_t v[fx::kMaxParams] {};
        if (ty != nullptr) fxtree::readValues (n, *ty, v);
        fxvis::fillPage (vm, ty, v, nullptr, shift, 2, app.engine.getTempo());   // slot 2: grey labels (no locks); [busfx] SHIFT
        if (vm.lfo_on) vm.lfo_dot = lfoUi;                                      // [busfx] keep the dot where it is
        if (own (ty))                                                              // stock shows plain integers
            for (int k = 0; k < 6; ++k)
            {
                if (sendDelay (ty) && k == 0 && v[6] != 0) syncText (v[0], vm.knob[0].value, (int) sizeof vm.knob[0].value);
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
        k = (layer ? 6 : 0) + fxvis::knobSlot (*ty, k);                 // [integrate] COMPRESSOR: stock's knob order (fixes)
        if (! fxvis::knobParam (*ty, k)) return false;
        int32_t v[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, v);
        const auto& p = ty->params[k];
        int32_t nv;
        const bool table = (sendDelay (ty) && k == 0 && v[6] != 0) || (! own (ty) && fxvis::syncStepped (*ty, k, v));
        const int grid = own (ty) ? 0 : fx::stock::gridSteps (ty, k);  // [busfx] DUCKER CURVE, DISTORTION DRIVE (as FxPage)
        if ((table || grid > 0 ? d : units) == 0) return false;         // [unitfix3]
        if (shift && ! layer) sp = 0.0f;                                // no SHIFT layer: SHIFT = fine
        if (sendDelay (ty) && k == 0 && v[6] != 0) nv = syncVal (syncIdx (v[0]) + (d > 0 ? 1 : -1));
        else if (! own (ty) && fxvis::syncStepped (*ty, k, v)) nv = fx::stock::syncValue (ty, k, fx::stock::syncIndex (ty, k, v[k]) + (d > 0 ? 1 : -1));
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
        logLine (juce::String ("MASTER/SEND FX ") + p.name + " " + juce::String (nv));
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
        if (sendDelay (ty))
        {   // stock: 509 ms -> SYNC shows 1/1 at 120 (the nearest note); back: that note's length at the tempo
            static const float beats[8] = { 0.125f, 0.25f, 0.5f, 0.75f, 1.0f, 2.0f, 4.0f, 8.0f };
            if (v[sp] == 0)
            {
                const double b = v[0] * bpm / 60000.0;
                int best = 0; double bd = 1e30;
                for (int i = 0; i < 8; ++i) { const double e = std::fabs (std::log (beats[i] / b)); if (e < bd) { bd = e; best = i; } }
                mixtree::setValue (app, 0, syncVal (best));
            }
            else mixtree::setValue (app, 0, juce::jlimit (10, 4000, (int) std::lround (beats[syncIdx (v[0])] * 60000.0 / bpm)));
        }
        else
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
        if (vm.pop_cursor >= 0 && vm.pop_cursor < vm.pop_n && popParam >= 0) mixtree::setValue (app, popParam, popValues[vm.pop_cursor]);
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

    // [busfx] the picker: page 1 = stock's 11 bus tiles (NONE + the bank), page 2 = the track insert effects
    void openPicker()
    {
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
        float i[2], o[2], g;
        app.engine.bus().takeMeters (mixtree::editSlot (app), i, g, o);      // [busboth] the edited slot
        lastTrig = app.engine.bus().duckTriggers (mixtree::editSlot (app));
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
