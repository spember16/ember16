// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mod] UTILITY > PROJECT > AFTERTOUCH SETTING (our 1.63, SP16_1.63_GUIDE.md 16): 8 PARAMETER slots
// for the project, each {parameter, BOTTOM VALUE, TOP VALUE}. Sample tracks with Track Setting AT DEST ON follow pad
// pressure: light pressure = BOTTOM, full = TOP; FX / PITCH / VOLUME / PAN / SEND / GRAIN go TO the value (absolute),
// AMP ENVELOPE VELOCITY / ATTACK / HOLD / RELEASE move BY (TOP - BOTTOM). TOP below BOTTOM inverts.
// [units] The page looks and works like TOUCH STRIP SETTING (as 1.63's did): the selector picks a slot, its push opens
// SELECT PARAMETER (the strip's grouped list: ParamPicker, + GRAIN / WAVE and the selected INSTRUMENT track's parameters),
// DELETE (button, or SHIFT + push) empties the slot, knob 2 = BOTTOM VALUE, knob 4 = TOP VALUE, knob 6 = the slot's RELEASE.
// Values in the parameter's own units (mod/ModUnits.h; SHIFT = single steps): PITCH in 0.1 semitone, an effect as on its page;
// AMP ENVELOPE 0..127 (relative). Slots saved before 2.0 (coarse steps) and a 1.63 project's page: mod/AtUi.h readSlot.
// [atfeel] below the 8 slots (the list scrolls: press = edit in place, turn = choose, press = set, BACK = cancel):
//   AT RELEASE (this project, RibbonData modAtRelease ms; missing = 60 ms) = how slowly the effect lets go; knob 6 on
//   a PARAMETER row = that slot's own RELEASE (PAGE = follow AT RELEASE; modAtRelease0..7, shown after the range).
//   MACHINE SETTING (AFTERTOUCH FEEL), every project, our settings file: AT SENSITIVITY 1..10, AT CURVE SOFT / LINEAR /
//   HARD, AT THRESHOLD (dead zone), AT ATTACK. Separate from UTILITY PAD CURVE / THRESHOLD / SENSITIVITY (those shape
//   the pad value for velocity AND pressure; these only pressure). Rules: mod/ModCore.h atfeel.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../mod/AtUi.h"
#include "../mod/ModUi.h"
#include "TrackTypePages.h"                 // [units] ParamPicker
extern "C" {
#include "../../../src/utility.h"
#include "../../../src/listwin.h"
#include "../../../src/miditrack.h"
}

class AtSettingPage final : public Page
{
public:
    using Page::Page;
    const char* title() const override { return "UTILITY > PROJECT > AFTERTOUCH SETTING"; }

    bool popupOpen() const override { return picker.open(); }

    void enter() override { cursor = top = 0; choosing = false; picker.close(); repaintAll(); }
    void treeEdited() override { if (! picker.open() && ! choosing) repaintAll(); }   // [pushlook2] changed on Push

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            utility_model_t u {};
            u.home = &app.model; u.n = 0;
            utility_walk (&u, e, c);                                        // black, status bar, header (gear lit)
            fillRect (e, c, 18, 108, 764, 344, 0xff000000u);
            utility_walk_crumb ("PROJECT > AFTERTOUCH SETTING", e, c);   // [uipolish] HOME > UTILITY > PROJECT > AFTERTOUCH SETTING
            const auto rib = mod::ribbon (app.project);
            const bool ours = mod::pageIsOurs (rib);
            const auto sel = slot() >= 0 ? mod::readSlot (rib, slot(), ours) : mod::SlotData {};
            skin_sliced ("p0001_genbtn", "1nrm", 18, 108, 112, 64, e, c);
            text (e, c, "DELETE", 18, 144, 112, 12, sel.dest != mod::None ? 0xffffffffu : 0xff5a6973u, 1, 132);
            skin_sliced ("p0401_listtitle", nullptr, 146, 108, 636, 28, e, c);
            text (e, c, "PARAMETER", 167, 108 + UTIL_TEXT_BASE, 300, UTIL_TEXT_SIZE, 0xffffffffu, 0);
            fillRect (e, c, 146, 143, 636, 225, 0xff313031u);
            fillRect (e, c, 147, 144, 634, 223, 0xff000000u);
            for (int k = 0; k < kShown && top + k < kRows; ++k) row (e, c, top + k, 143 + 28 * k, rib, ours);
            int ty, th;
            if (listwin_thumb (kRows, kShown, top, 28 * kShown - 8, 0, &ty, &th)) skin_sliced ("p0405_scrollbar", nullptr, 773, 147 + ty, 3, th, e, c);
            dock (e, c, sel);
            if (picker.open()) picker.list.walk (e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (! std::strcmp (n, "selector")) { if (picker.open()) pick (picker.list.m.pop_cursor); else press(); return true; }
        if (! std::strcmp (n, "back"))
        {
            if (picker.open() || choosing) { picker.close(); choosing = false; repaintAll(); } else app.go (PageId::Utility);
            return true;
        }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (const int d = ps.enc_delta[6])
        {
            if (picker.open()) picker.list.turn (d);
            else if (choosing) choice = juce::jlimit (0, choices (cursor) - 1, choice + d);
            else moveCursor (d);
            repaintAll();
        }
        if (picker.open()) return;
        for (int k : { 1, 3 })                                        // knob 2 BOTTOM VALUE, knob 4 TOP VALUE
            if (const int d = ps.enc_delta[k]) edgeTurn (k == 1, d);
        if (const int d = ps.enc_delta[5]) slotRelease (d);           // [atfeel] knob 6: the slot's own RELEASE
    }

    bool touch (int x, int y) override
    {
        if (picker.open())
        {
            const int r = picker.list.rowAt (x, y);
            if (r >= 0) pick (r); else if (r == -2) { picker.close(); repaintAll(); }
            return true;
        }
        if (x >= 18 && x < 130 && y >= 108 && y < 172) { remove(); return true; }
        if (! inList (x, y)) return false;
        const int r = top + (y - 143) / 28;
        if (r >= kRows || r == kFeelHeader) return false;
        if (r == cursor) press(); else { choosing = false; cursor = r; repaintAll(); }
        return true;
    }

    // [touch2] rows: tap on the lift, drag scrolls
    TouchTarget touchTarget (int x, int y) override { return picker.open() || inList (x, y) ? TouchTarget::list() : TouchTarget {}; }
    void listScroll (int dy) override
    {
        if (picker.open() ? dragRows (listAcc, dy, picker.list.m.pop_top, picker.list.m.pop_n, 14) : dragRows (listAcc, dy, top, kRows, kShown)) repaintAll();
    }
    bool pushList (PushList& l) override { return picker.open() && pushlist::fromPop (picker.list.m, l); }
    void pushListRow (int i, char* out, int n, bool& ok) override { if (picker.open()) pushlist::popRow (picker.list.m, i, out, n, ok); else { ok = false; if (n > 0) out[0] = 0; } }
    void pushListMove (int i) override { if (picker.open()) { picker.move (i); repaintAll(); } }

    // rows: 0..7 PARAMETER 1..8, 8 AT RELEASE, 9 header, 10..13 the feel
    enum Row { kRelease = mod::kAtSlots, kFeelHeader, kSens, kCurve, kThr, kAtk, kRows };
    static constexpr int kShown = 8;

private:
    ParamPicker picker;
    int cursor = 0, top = 0;
    bool choosing = false;                                           // a choice row edited in place
    int choice = 0;

    static bool inList (int x, int y) { return x >= 146 && x < 782 && y >= 143 && y < 143 + kShown * 28; }
    static void fillRect (emit_fn e, void* c, int x, int y, int w, int h, uint32_t argb)
    { draw_op_t o; std::memset (&o, 0, sizeof o); o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; e (c, &o); }
    static void text (emit_fn e, void* c, const char* s, int x, int base, int w, int size, uint32_t argb, int align, int xscale = 0)
    {
        draw_op_t o; std::memset (&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = s; o.x = x; o.y = base; o.w = w; o.h = size + 6; o.size = size; o.xscale = xscale ? xscale : UTIL_TEXT_XSCALE;
        o.argb = argb; o.align = align; e (c, &o);
    }
    void row (emit_fn e, void* c, int i, int y, const juce::ValueTree& rib, bool ours)
    {
        const bool on = i == cursor, title = i == kFeelHeader;
        fillRect (e, c, 147, i == top ? y + 1 : y, 621, i == top ? 27 : 28, on ? 0xffdedfe7u : title ? 0xff4a4d52u : (i & 1) ? 0xff313031u : 0xff212021u);
        const uint32_t ink = on ? 0xff000000u : title ? 0xffffffffu : 0xffced3deu;
        static const char* const names[kRows - kRelease] = { "AT RELEASE", "MACHINE SETTING (AFTERTOUCH FEEL)", "AT SENSITIVITY", "AT CURVE", "AT THRESHOLD", "AT ATTACK" };
        juce::String l;
        char v[40] {};
        if (i < mod::kAtSlots) { const auto s = mod::readSlot (rib, i, ours); l = s.dest != mod::None ? munits::name (s.dest) : juce::String ("-"); }
        else { l = names[i - kRelease]; if (! title) choiceText (i, choosing && on ? choice : current (i), v, (int) sizeof v); }
        text (e, c, l.toRawUTF8(), 162, y + 24, 590, UTIL_TEXT_SIZE, ink, 0);
        if (v[0] == 0) return;
        if (choosing && on) { fillRect (e, c, 520, y + 2, 244, 24, 0xff313031u); text (e, c, v, 526, y + 24, 230, UTIL_TEXT_SIZE, 0xffffffffu, 2); }
        else text (e, c, v, 526, y + 24, 230, UTIL_TEXT_SIZE, ink, 2);
    }
    void dock (emit_fn e, void* c, const mod::SlotData& s)
    {
        knob_view_t k[6] {};
        const char* lb[6] { "", "BOTTOM VALUE", "", "TOP VALUE", "", "RELEASE" };
        int red[6] {};
        k[1].gauge = k[3].gauge = 1;
        if (s.dest == mod::None)
        {
            red[1] = red[3] = red[5] = 3;                             // greyed, as the strip page without a parameter
            for (int i : { 1, 3 }) { std::snprintf (k[i].value, sizeof k[i].value, "0"); k[i].dim = 1; }
        }
        else
        {
            std::snprintf (k[1].value, sizeof k[1].value, "%s", munits::text (app, s.dest, s.b).toRawUTF8());
            std::snprintf (k[3].value, sizeof k[3].value, "%s", munits::text (app, s.dest, s.t).toRawUTF8());
            k[1].pos = s.nb; k[3].pos = s.nt;
            const int own = mod::slotReleaseMs (mod::ribbon (app.project), slot());
            if (own > 0) mod::atfeel::timeText (k[5].value, (int) sizeof k[5].value, own); else std::snprintf (k[5].value, sizeof k[5].value, "PAGE");
        }
        midi_walk_dock (lb, red, k, nullptr, e, c);
    }

    juce::ValueTree node()
    {
        if (app.project == nullptr) return {};
        return app.project->tree.getOrCreateChildWithName ("RibbonData", nullptr);
    }
    static juce::String key (const char* what, int i) { return juce::String ("modAt") + what + juce::String (i); }
    int slot() const { return cursor < mod::kAtSlots ? cursor : -1; }

    void moveCursor (int d)
    {
        cursor = listwin_step (cursor, d, &top, kRows, kShown);
        if (cursor == kFeelHeader) cursor = listwin_step (cursor, d > 0 ? 1 : -1, &top, kRows, kShown);
    }

    // ---- [atfeel] the choice rows ----
    static int choices (int row)
    {
        switch (row)
        {
            case kRelease: return mod::atfeel::kRelN;
            case kSens: return mod::atfeel::kSensN;
            case kCurve: return 3;
            case kThr: return mod::atfeel::kThrN;
            case kAtk: return mod::atfeel::kAtkN;
            default: return 0;
        }
    }
    int current (int row)
    {
        const auto& s = app.settings;
        switch (row)
        {
            case kRelease: return mod::atfeel::relIndexOf (mod::pageReleaseMs (node()));
            case kSens: return s.atSens - 1;
            case kCurve: return s.atCurve + 1;
            case kThr: return s.atThreshold;
            case kAtk: return s.atAttack;
            default: return 0;
        }
    }
    static void choiceText (int row, int v, char* out, int n)
    {
        using namespace mod::atfeel;
        switch (row)
        {
            case kRelease: { char t[16]; timeText (t, 16, relMsOf (v)); std::snprintf (out, (size_t) n, "%s%s", t, relMsOf (v) == kRelDefaultMs ? " (DEFAULT)" : ""); return; }
            case kSens: std::snprintf (out, (size_t) n, "%d%s", v + 1, v == 0 ? " (DEFAULT)" : v == kSensN - 1 ? " (LIGHT)" : ""); return;
            case kCurve: std::snprintf (out, (size_t) n, "%s", v == 0 ? "SOFT" : v == 2 ? "HARD" : "LINEAR (DEFAULT)"); return;
            case kThr: std::snprintf (out, (size_t) n, "%d%s", thrOf (v), v == 0 ? " (VERY LIGHT)" : v == kThrDefault ? " (DEFAULT)" : v == kThrN - 1 ? " (FIRM)" : ""); return;
            case kAtk:
                if (v == 0) { std::snprintf (out, (size_t) n, "INSTANT"); return; }
                { char t[16]; timeText (t, 16, atkMsOf (v)); std::snprintf (out, (size_t) n, "%s%s", t, v == kAtkDefault ? " (DEFAULT)" : ""); }
                return;
            default: out[0] = 0;
        }
    }
    void setChoice (int row, int v)
    {
        auto& s = app.settings;
        if (row == kRelease)
        {
            auto r = node();
            if (! r.isValid()) return;
            const int ms = mod::atfeel::relMsOf (v);
            if (ms == mod::atfeel::kRelDefaultMs) r.removeProperty ("modAtRelease", nullptr);   // default: no extra saved
            else r.setProperty ("modAtRelease", ms, nullptr);
            logLine ("AFTERTOUCH SETTING AT RELEASE " + juce::String (ms) + " ms");
            return;
        }
        if (row == kSens) s.atSens = v + 1;
        else if (row == kCurve) s.atCurve = v - 1;
        else if (row == kThr) s.atThreshold = v;
        else if (row == kAtk) s.atAttack = v;
        else return;
        if (! s.saveOurs()) logLine ("settings not saved");
        logLine ("AT feel: sensitivity " + juce::String (s.atSens) + " curve " + MachineSettings::atCurveName (s.atCurve)
                 + " threshold " + juce::String (mod::atfeel::thrOf (s.atThreshold)) + " attack " + juce::String (mod::atfeel::atkMsOf (s.atAttack)) + " ms");
    }

    void press()
    {
        if (choices (cursor) > 0)                                     // [atfeel] a choice row
        {
            if (! choosing) { choosing = true; choice = current (cursor); repaintAll(); return; }
            choosing = false;
            if (choice != current (cursor)) setChoice (cursor, choice);
            repaintAll();
            return;
        }
        if (app.project == nullptr || slot() < 0) return;
        if (app.held ("shift")) { remove(); return; }
        const auto rib = mod::ribbon (app.project);
        const int cur = mod::readSlot (rib, slot(), mod::pageIsOurs (rib)).dest;
        picker.show (true, [] (const strip::PickRow& r) { return munits::name (r.dest); }, [cur] (const strip::PickRow& r) { return cur != mod::None && r.dest == cur; });
        repaintAll();
    }

    void pick (int row)
    {
        const int tag = row >= 0 && row < (int) picker.list.tag.size() ? picker.list.tag[(size_t) row] : -1;
        const int dest = ParamPicker::destOf (tag);
        picker.close();
        if (dest != 0) setDest (dest);
        repaintAll();
    }
    void remove() { if (app.project != nullptr && slot() >= 0) setDest (mod::None); repaintAll(); }

    void setDest (int dest)
    {
        auto r = node();
        const int i = slot();
        if (! r.isValid() || i < 0) return;
        mod::adoptPage (r);                                           // [mod163] the other 7 slots stay
        int lo, hi; munits::ownRange (dest, lo, hi);
        mod::writeSlot (r, i, dest, lo, hi);                          // new parameter: full range
        logLine (juce::String ("AFTERTOUCH SETTING slot ") + juce::String (i + 1) + " = " + (dest ? munits::name (dest) : juce::String ("DELETE")));
    }

    void edgeTurn (bool bottom, int d)
    {
        const int i = slot();
        if (i < 0 || choosing || app.project == nullptr) return;
        auto r = node();
        const auto s = mod::readSlot (r, i, mod::pageIsOurs (r));
        if (s.dest == mod::None) return;
        int lo, hi; munits::ownRange (s.dest, lo, hi);
        const int step = app.held ("shift") ? 1 : juce::jmax (1, (hi - lo) / 500);       // (a wide range: ~500 slow detents end to end)
        const int was = bottom ? s.b : s.t, x = juce::jlimit (lo, hi, was + tracks::accel (d) * step);
        if (x == was) return;
        mod::adoptPage (r);
        mod::writeSlot (r, i, s.dest, bottom ? x : s.b, bottom ? s.t : x);
        logLine (juce::String ("AFTERTOUCH SETTING slot ") + juce::String (i + 1) + (bottom ? " BOTTOM " : " TOP ") + munits::text (app, s.dest, x));
        repaintAll();
    }

    // [atfeel] knob 6 on a PARAMETER row: PAGE (follow AT RELEASE), then the RELEASE choices
    void slotRelease (int d)
    {
        auto r = node();
        const int i = slot();
        if (i < 0 || choosing || ! r.isValid() || mod::readSlot (r, i, mod::pageIsOurs (r)).dest == mod::None) return;
        const int own = mod::slotReleaseMs (r, i);
        const int k = juce::jlimit (0, mod::atfeel::kRelN, (own > 0 ? 1 + mod::atfeel::relIndexOf (own) : 0) + (d > 0 ? 1 : -1));
        if (k == 0) r.removeProperty (key ("Release", i), nullptr);
        else r.setProperty (key ("Release", i), mod::atfeel::relMsOf (k - 1), nullptr);
        logLine (juce::String ("AFTERTOUCH SETTING slot ") + juce::String (i + 1) + " RELEASE " + (k == 0 ? juce::String ("PAGE") : juce::String (mod::atfeel::relMsOf (k - 1)) + " ms"));
        repaintAll();
    }
};
