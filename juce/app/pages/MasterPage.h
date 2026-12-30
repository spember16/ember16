// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [masterpage] HOME > MIXER > MASTER (ours; PageId::Master; user-approved design 2026-12-20, mock-ups in
// build/master_page/). One tap from: the HOME master meter, the MIXER's MASTER strip, Push's Master button (the SHIFT +
// MIXER header icon entry was removed, user 2026-12-20: stock's use of it unverified). BACK = the page that opened it.
//   - button row: ON / OFF (the whole chain), CLEAN (flat + limiter at -1 dBTP, one tap), MAIN | PERFORM tabs, RESET
//     (the loudness measurement);
//   - MAIN: one big loudness bar (SHORT TERM filled, INTEGRATED as the marker under it, the TARGET line with its +-1 LU
//     zone: blue under, green on target, amber over), the TARGET box (tap = drop-down OFF / QUIET / STREAM / CLUB),
//     a TRUE PEAK light (red when the output crosses the ceiling), a MONO light (amber when correlation < 0 or the mono
//     sum loses more than 3 dB), the gain reduction as a small number, CHAIN in the bottom right corner;
//   - CHAIN: the fixed chain GLUE > TAPE > TILT > IMAGER > MAXIMIZER (> CLIPPER, later) with each stage's value and GR;
//     tap the TAPE card = its DRIVE on knob 1 and a CHARACTER drop-down button (tap again / BACK = the six knobs);
//   - PERFORM: placeholder tab for the later master performance FX (nothing built yet: see performView()).
//   - knobs: GLUE, TONE (tilt), LOW END (mono below), WIDTH (above it), LOUDNESS (target LUFS), CEILING (dBTP). Grey
//     labels: no step locks / modulation on the master. Turning a knob while MASTER is OFF switches it ON.
//   - the chain runs BEFORE the master volume; while ON the master volume stops at 0 dB (tracks::pushMaster).
// The chain DSP and its macro laws: mix/MasterChain.h. Storage: mix/MasterTree.h (sp16appMaster; stock's MasterFx /
// SendFx untouched). Meters run only while this page is shown (MasterChain::keepAlive, 10 Hz): zero cost otherwise.
#pragma once
#include "PushListKit.h"                                // [pushctl]
#include "../Page.h"
#include "../Log.h"
#include "../mix/MasterTree.h"
#include "SongPages.h"
#include "TrackShared.h"
extern "C" {
#include "../../../src/project.h"
#include "../../../src/miditrack.h"
#include "../../../src/home.h"
#include "../../../src/songpages.h"
#include "../../../src/trackmenu.h"
#include "../../../src/sp16.h"
}

class MasterPage final : public Page
{
public:
    explicit MasterPage (AppContext& c) : Page (c) {}
    const char* title() const override { return "MIXER > MASTER"; }
    bool popupOpen() const override { return list.open; }
    void enter() override
    {
        list.open = false; view = Main; tapeEdit = false; haveReadout = false; last = 0.0;
        st = app.project != nullptr ? mastertree::read (app.project->tree) : mix::MasterSettings {};
        chain().keepAlive();
        repaintAll();
    }
    void leave() override { list.open = false; }
    void treeEdited() override { if (app.project != nullptr) st = mastertree::read (app.project->tree); repaintAll(); }   // [pushpage]

    // [pushctl] the page's buttons and its two drop-downs on Push
    bool pushControls (PushControl (&c)[kPushControls], const char**) override
    {
        if (app.project == nullptr) return false;
        pushctl::put (c[0], 1, st.on ? "ON" : "OFF", st.on != 0);
        pushctl::put (c[1], 2, "CLEAN");
        pushctl::put (c[2], 3, "MAIN", view == Main);
        pushctl::put (c[3], 4, "CHAIN", view == Chain);
        pushctl::put (c[4], 5, "PERFORM", view == Perform);
        pushctl::put (c[5], 6, "RESET");
        if (view == Main) pushctl::box (c[6], 7, "TARGET", targetText().toRawUTF8());
        if (view == Chain) pushctl::put (c[6], 8, "TAPE", tapeEdit);
        if (view == Chain && tapeEdit) pushctl::box (c[7], 9, "CHARACTER", charName (st.tapeChar));
        return true;
    }
    void pushControl (int id) override
    {
        const juce::Rectangle<int> r[10] = { {}, onRect(), cleanRect(), mainRect(), chainRect(), performRect(), resetRect(), targetRect(), tapeCardRect(), charRect() };
        if (app.project == nullptr || list.open || id < 1 || id > 9) return;
        if (id == 4 && view == Chain) return;                                 // shown already (a touch on CHAIN there goes back: MAIN here)
        touch (r[id].getCentreX(), r[id].getCentreY());
    }
    bool pushList (PushList& l) override { return pushlist::fromSong (list, l); }
    void pushListRow (int i, char* out, int n, bool& ok) override { pushlist::songRow (list, i, out, n, ok); }
    void pushListMove (int i) override { pushlist::songMove (list, i); repaintAll(); }

    enum View { Main, Chain, Perform };
    View view = Main;

    // ---- layout (UI_STYLE: margins 18, content 100..390, spacing steps)
    static constexpr int RowY = 108, RowH = 40;
    static juce::Rectangle<int> onRect() { return { 18, RowY, 96, RowH }; }
    static juce::Rectangle<int> cleanRect() { return { 122, RowY, 96, RowH }; }
    static juce::Rectangle<int> mainRect() { return { 478, RowY, 96, RowH }; }
    static juce::Rectangle<int> performRect() { return { 582, RowY, 96, RowH }; }
    static juce::Rectangle<int> resetRect() { return { 686, RowY, 96, RowH }; }
    static juce::Rectangle<int> targetRect() { return { 602, 156, 180, 54 }; }
    static juce::Rectangle<int> chainRect() { return { 682, 286, 100, 48 }; }
    // CHAIN view: six cards (GLUE TAPE TILT IMAGER MAXIMIZER, CLIPPER later)
    static constexpr int CardW = 118, CardGap = 11, CardY = 156, CardH = 120;
    static juce::Rectangle<int> cardRect (int i) { return { 18 + i * (CardW + CardGap), CardY, CardW, CardH }; }
    static juce::Rectangle<int> tapeCardRect() { return cardRect (1); }
    static juce::Rectangle<int> charRect() { return { 18, 290, 236, 40 }; }   // TAPE selected: CHARACTER drop-down
    static constexpr int BarX = 18, BarY = 218, BarW = 764, BarH = 40;
    static constexpr float BarLo = -36.0f, BarHi = 0.0f;

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            fill (e, c, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
            header_walk_mixer_page2 (&app.model, "MIXER", "MASTER", e, c);
            walkRow (e, c);
            if (view == Chain) walkChain (e, c);
            else if (view == Perform) performView (e, c);
            else walkMain (e, c);
            walkDock (e, c);
            if (list.open) song_popup_walk (&list.pop, e, c);
        });
    }

    // ---- input
    bool button (const char* n, bool down) override
    {
        if (! std::strcmp (n, "selector")) { if (down && list.open) choose(); return list.open || ! down; }
        if (! std::strcmp (n, "back"))
        {
            if (! down) return true;
            if (list.open) { list.open = false; repaintAll(); return true; }
            if (tapeEdit) { tapeEdit = false; repaintAll(); return true; }      // the TAPE knobs: back to the six
            if (view != Main) { view = Main; repaintAll(); return true; }
            app.go (app.masterFrom == PageId::Master ? PageId::Mixer : app.masterFrom);
            return true;
        }
        return false;
    }
    void encoders (const panel_state_t& ps) override
    {
        if (const int d = ps.enc_delta[6]; d != 0 && list.open) { list.move (d); repaintAll(); return; }
        if (list.open) return;
        auto s = st;
        auto acc = [] (int d) { return tracks::accel (d); };                       // [knobaccel]
        if (tapeEdit)
        {   // the TAPE card selected: knob 1 = DRIVE (CHARACTER = the drop-down button)
            if (const int d = ps.enc_delta[0]) s.tapeDrive += acc (d);
            s = mastertree::clampSettings (s);
            if (! same (s, st)) { if (! st.on) s.on = 1; apply (s); }
            return;
        }
        if (const int d = ps.enc_delta[0]) s.glue += acc (d);
        if (const int d = ps.enc_delta[1]) s.tone += acc (d);
        if (const int d = ps.enc_delta[2])
        {   // OFF, 40 .. 300 Hz in 10 Hz steps
            int v = s.lowHz <= 0 ? 30 : s.lowHz;
            v += 10 * (d > 0 ? 1 : -1) * (std::abs (d) >= 3 ? 3 : 1);
            s.lowHz = v < 40 ? 0 : std::min (300, v);
        }
        if (const int d = ps.enc_delta[3]) s.width += acc (d);
        if (const int d = ps.enc_delta[4])
        {   // OFF, -30 .. -5 LUFS
            int v = s.target == 0 ? -31 : s.target;
            v += d > 0 ? 1 : -1;
            s.target = v < -30 ? 0 : std::min (-5, v);
        }
        if (const int d = ps.enc_delta[5]) s.ceiling += acc (d);
        s = mastertree::clampSettings (s);
        if (! same (s, st)) { if (! st.on) s.on = 1; apply (s); }
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (list.open) return TouchTarget::list();
        for (const auto& rc : { onRect(), cleanRect(), mainRect(), performRect(), resetRect(), chainRect() })
            if (rc.contains (x, y)) return TouchTarget::button (rc);
        if (view == Main && targetRect().contains (x, y)) return TouchTarget::button (targetRect());
        if (view == Chain && tapeCardRect().contains (x, y)) return TouchTarget::button (tapeCardRect());
        if (view == Chain && tapeEdit && charRect().contains (x, y)) return TouchTarget::button (charRect());
        return {};
    }
    bool touch (int x, int y) override
    {
        if (list.open)
        {
            if (! song_popup_inside (&list.pop, x, y)) { list.open = false; repaintAll(); return true; }
            const int r = list.pop.top + (y - (list.pop.y0 + 39)) / 28;
            if (r >= 0 && r < list.pop.n && ! list.header[(size_t) r]) { list.pop.cursor = r; choose(); }
            return true;
        }
        if (onRect().contains (x, y)) { auto s = st; s.on = st.on ? 0 : 1; apply (s); return true; }
        if (cleanRect().contains (x, y)) { apply (mix::cleanPreset()); chain().resetMeter(); return true; }
        if (mainRect().contains (x, y)) { view = Main; tapeEdit = false; repaintAll(); return true; }
        if (performRect().contains (x, y)) { view = Perform; tapeEdit = false; repaintAll(); return true; }
        if (resetRect().contains (x, y)) { chain().resetMeter(); haveReadout = false; repaintAll(); return true; }
        if (chainRect().contains (x, y)) { view = view == Chain ? Main : Chain; tapeEdit = false; repaintAll(); return true; }
        if (view == Chain && tapeCardRect().contains (x, y)) { tapeEdit = ! tapeEdit; repaintAll(); return true; }
        if (view == Chain && tapeEdit && charRect().contains (x, y)) { openCharacters(); return true; }
        if (view == Main && targetRect().contains (x, y)) { openTargets(); return true; }
        return y > 100 && y < 391;
    }
    void listScroll (int dy) override { if (list.open && dragRows (dragAcc, dy, list.pop.top, list.pop.n, list.pop.visible)) repaintAll(); }
    void tick() override
    {
        const double now = app.nowSec();
        if (now - last < 0.1) return;                                  // 10 Hz: numbers and the bar
        last = now;
        chain().keepAlive();
        mix::MasterChain::Readout rd {};
        const bool ok = chain().read (rd);
        if (ok != haveReadout || (ok && differs (rd, ro))) { ro = rd; haveReadout = ok; repaint ({ 0, 150, SCREEN_W, 240 }); }
    }

    // ---- shared with tests / the uisweep
    const mix::MasterSettings& settings() const { return st; }
    bool tapeEditing() const { return tapeEdit; }

private:
    mix::MasterSettings st;
    mix::MasterChain::Readout ro {};
    bool haveReadout = false;
    double last = 0.0;
    songui::List list;
    int listKind = 0;                                                  // 0 LOUDNESS TARGET, 1 TAPE CHARACTER
    bool tapeEdit = false;                                             // CHAIN: the TAPE card selected (its knobs on the dock)
    int dragAcc = 0;

    mix::MasterChain& chain() { return app.engine.bus().master; }
    static bool same (const mix::MasterSettings& a, const mix::MasterSettings& b)
    {
        return a.on == b.on && a.glue == b.glue && a.tone == b.tone && a.lowHz == b.lowHz && a.width == b.width
            && a.target == b.target && a.ceiling == b.ceiling && a.tapeDrive == b.tapeDrive && a.tapeChar == b.tapeChar;
    }
    static bool differs (const mix::MasterChain::Readout& a, const mix::MasterChain::Readout& b)
    {
        auto d = [] (float x, float y) { return std::fabs (x - y) >= 0.05f || std::isfinite (x) != std::isfinite (y); };
        return d (a.shortTerm, b.shortTerm) || d (a.integrated, b.integrated) || d (a.truePeakMax, b.truePeakMax)
            || d (a.truePeakNow, b.truePeakNow) || d (a.correlation, b.correlation) || d (a.monoLossDb, b.monoLossDb)
            || d (a.glueGrDb, b.glueGrDb) || d (a.maxGrDb, b.maxGrDb) || d (a.autoGainDb, b.autoGainDb);
    }
    void apply (const mix::MasterSettings& s)
    {
        st = mastertree::clampSettings (s);
        if (app.project != nullptr) mastertree::write (app.project->tree, st);
        chain().set (st);
        tracks::pushMaster (app);                                      // ON: the master volume stops at 0 dB; OFF: as before
        logLine ("MASTER: " + mastertree::text (st));
        repaintAll();
    }

    // ---- LOUDNESS target drop-down (pickers are buttons + drop-downs; the knob gives any LUFS)
    void openTargets()
    {
        list.clear();
        list.add ("OFF", false, 0);
        list.add ("QUIET  -18 LUFS", false, -18);
        list.add ("STREAM  -14 LUFS", false, -14);
        list.add ("CLUB  -9 LUFS", false, -9);
        list.show ("LOUDNESS TARGET", 120, 6, st.target);
        listKind = 0; dragAcc = 0;
        repaintAll();
    }
    static const char* charName (int c) { return c == 1 ? "TUBE" : c == 2 ? "CONSOLE" : "TAPE"; }
    void openCharacters()
    {
        list.clear();
        for (int k = 0; k < 3; ++k) list.add (charName (k), false, k);
        list.show ("TAPE CHARACTER", 120, 4, st.tapeChar);
        listKind = 1; dragAcc = 0;
        repaintAll();
    }
    void choose()
    {
        const int v = list.selected();
        list.open = false;
        auto s = st;
        if (listKind == 1) { s.tapeChar = v; if (! s.on) s.on = 1; }   // a TAPE edit while OFF switches MASTER ON too
        else { s.target = v; if (! s.on && v != 0) s.on = 1; }       // (no header rows: every row is a value)
        apply (s);
    }

    // ---- text of the values
    static juce::String lufs (float v) { return std::isfinite (v) && v > -70.0f ? juce::String (v, 1) : juce::String ("--"); }
    static juce::String db1 (float v) { return std::fabs (v) < 0.05f ? juce::String ("0.0 dB") : juce::String (v, 1) + " dB"; }
    juce::String targetText() const
    {
        if (st.target == 0) return "OFF";
        if (const char* n = mix::targetName (st.target)) return n;
        return juce::String (st.target) + " LUFS";
    }
    static uint32_t zone (float v, int target)
    {
        if (target == 0 || ! std::isfinite (v)) return kGauge;
        return v > target + 1.0f ? kAmber : v >= target - 1.0f ? kGreen : kBlue;
    }

    // ---- palette (assets/palette.json tokens)
    static constexpr uint32_t kLabel = 0xffbec5cau, kBright = 0xffd6dce0u, kSeq = 0xff7e8d9au, kScale = 0xff5a6772u,
        kTile = 0xff1b1f22u, kWell = 0xff090a0bu, kPanel = 0xff293642u, kLineTile = 0xff3f4850u, kButton = 0xff0f1113u,
        kLineButton = 0xff282e33u, kGauge = 0xff63717eu, kGaugeBase = 0xff161a1du, kMeterBase = 0xff2d3339u,
        kGreen = 0xff2cc970u, kAmber = 0xffffa50au, kRed = 0xfff12727u, kBlue = 0xff4f88bau, kSelect = 0xff3dc4f5u,
        kSelFill = 0xff2e5476u, kSelLine = 0xff4f88bau, kFx = 0xffce631cu;

    // ---- drawing
    void walkRow (emit_fn e, void* c)
    {
        btn (e, c, onRect(), st.on ? "ON" : "OFF", st.on != 0);
        btn (e, c, cleanRect(), "CLEAN", false);
        btn (e, c, mainRect(), "MAIN", view != Perform);
        btn (e, c, performRect(), "PERFORM", view == Perform);
        btn (e, c, resetRect(), "RESET", false);
    }
    void walkMain (emit_fn e, void* c)
    {
        const bool m = haveReadout;
        text (e, c, "SHORT TERM", 18, 168, 160, 11, kSeq);
        text (e, c, m ? lufs (ro.shortTerm) : juce::String ("--"), 18, 204, 120, 30, kBright);
        text (e, c, "LUFS", 128, 204, 50, 13, kSeq);
        text (e, c, "INTEGRATED", 206, 168, 160, 11, kSeq);
        text (e, c, m ? lufs (ro.integrated) : juce::String ("--"), 206, 204, 120, 30, kLabel);
        text (e, c, "LUFS", 316, 204, 50, 13, kSeq);
        // TARGET box (tap = drop-down)
        const auto tr = targetRect();
        box (e, c, tr.getX(), tr.getY(), tr.getWidth(), tr.getHeight(), kLineButton, kButton);
        text (e, c, "TARGET", tr.getX() + 8, tr.getY() + 16, tr.getWidth() - 16, 11, kSeq);
        text (e, c, "v", tr.getRight() - 18, tr.getY() + 16, 10, 11, kSeq);
        text (e, c, st.target == 0 ? targetText() : targetText() + (mix::targetName (st.target) ? "  " + juce::String (st.target) : juce::String()),
              tr.getX() + 8, tr.getY() + 44, tr.getWidth() - 16, 21, st.target != 0 ? kGreen : kLabel);
        // the bar
        auto X = [] (float v) { return BarX + (int) std::lround ((juce::jlimit (BarLo, BarHi, v) - BarLo) / (BarHi - BarLo) * BarW); };
        box (e, c, BarX, BarY, BarW, BarH, kPanel, kWell);
        if (st.target != 0)
            fill (e, c, X (st.target - 1.0f), BarY + 1, X (st.target + 1.0f) - X (st.target - 1.0f), BarH - 2, 0x2e2cc970u);
        if (m && std::isfinite (ro.shortTerm) && ro.shortTerm > BarLo)
            fill (e, c, BarX + 2, BarY + 6, X (ro.shortTerm) - BarX - 2, BarH - 12, zone (ro.shortTerm, st.target));
        if (st.target != 0) fill (e, c, X ((float) st.target) - 1, BarY - 4, 2, BarH + 8, kGreen);
        if (m && std::isfinite (ro.integrated) && ro.integrated > BarLo)
        {   // the integrated marker: a small triangle under the bar
            const int ix = X (ro.integrated);
            for (int k = 0; k < 6; ++k) fill (e, c, ix - k, BarY + BarH + 2 + k, 2 * k + 1, 1, kLabel);
        }
        for (int v = (int) BarLo; v <= (int) BarHi; v += 6)
        {
            const int x = X ((float) v);
            fill (e, c, x, BarY + BarH, 1, 4, kScale);
            text (e, c, juce::String (v), juce::jlimit (BarX, BarX + BarW - 30, x - 15), BarY + BarH + 22, 30, 11, kScale, 1);
        }
        // lamps
        const float ceil = st.ceiling * 0.1f;
        const bool tpHot = m && std::isfinite (ro.truePeakNow) && ro.truePeakNow > ceil + 0.05f;
        lamp (e, c, 18, 286, 180, "TRUE PEAK", m && std::isfinite (ro.truePeakMax) && ro.truePeakMax > -70.0f ? juce::String (ro.truePeakMax, 1) + " dBTP" : juce::String ("--"), tpHot ? kRed : 0);
        const bool monoBad = m && (ro.correlation < 0.0f || ro.monoLossDb < -3.0f);
        lamp (e, c, 206, 286, 180, "MONO", m ? juce::String (monoBad ? "CHECK  " : "OK  ") + juce::String (ro.correlation, 2) : juce::String ("--"), monoBad ? kAmber : 0);
        box (e, c, 394, 286, 120, 48, kTile, kTile);
        text (e, c, "GR", 406, 304, 100, 11, kSeq);
        text (e, c, m ? db1 (ro.glueGrDb + ro.maxGrDb) : juce::String ("--"), 406, 326, 104, 17, kBright);
        btn (e, c, chainRect(), "CHAIN", false);
        text (e, c, st.on ? "GLUE > TAPE > TILT > IMAGER > MAXIMIZER" : "MASTER OFF", 18, 366, 400, 13, kScale);
    }
    void lamp (emit_fn e, void* c, int x, int y, int w, const char* label, const juce::String& v, uint32_t lit)
    {
        box (e, c, x, y, w, 48, kTile, kTile);
        disc (e, c, x + 20, y + 24, 8, lit != 0 ? lit : kMeterBase);
        text (e, c, label, x + 38, y + 18, w - 44, 11, kSeq);
        text (e, c, v, x + 38, y + 40, w - 44, 17, kBright);
    }
    void walkChain (emit_fn e, void* c)
    {
        struct Stage { const char* name; juce::String value; bool on; bool gr; float grDb; };
        const bool on = st.on != 0;
        auto toneText = [this] { return st.tone == 0 ? juce::String ("FLAT") : juce::String (st.tone * 0.06f, 1) + " dB"; };
        const Stage s[6] = {
            { "GLUE", st.glue == 0 ? juce::String ("OFF") : "AMOUNT " + juce::String (st.glue), on && st.glue > 0, true, ro.glueGrDb },
            { "TAPE", st.tapeDrive == 0 ? juce::String ("OFF") : juce::String (charName (st.tapeChar)) + " " + juce::String (st.tapeDrive), on && st.tapeDrive > 0, false, 0.0f },
            { "TILT", toneText(), on && st.tone != 0, false, 0.0f },
            { "IMAGER", (st.lowHz > 0 ? juce::String (st.width) + " % > " + juce::String (st.lowHz) + " Hz" : juce::String (st.width) + " %"), on && (st.lowHz > 0 || st.width != 100), false, 0.0f },
            { "MAXIMIZER", st.target != 0 ? juce::String (st.target) + " LUFS" : juce::String (st.ceiling * 0.1f, 1) + " dBTP", on, true, ro.maxGrDb },
            { "CLIPPER", "LATER", false, false, 0.0f } };
        for (int i = 0; i < 6; ++i)
        {
            const auto r = cardRect (i);
            const int x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
            const bool later = i == 5, sel = i == 1 && tapeEdit;
            box (e, c, x, y, w, h, sel ? kSelLine : later ? kLineButton : kLineTile, sel ? kSelFill : later ? kButton : kTile);
            text (e, c, juce::String (i + 1), x + 8, y + 22, 14, 11, kScale);
            text (e, c, s[i].name, x + 22, y + 22, w - 40, 13, later ? kScale : kBright);
            disc (e, c, x + w - 12, y + 17, 4, s[i].on ? kSelect : kMeterBase);
            text (e, c, s[i].value, x + 8, y + 62, w - 16, 13, s[i].on ? kLabel : kScale);
            if (i == 1) text (e, c, tapeEdit ? "KNOB 1 = DRIVE" : "TAP = EDIT", x + 8, y + 100, w - 16, 11, kSeq);
            if (s[i].gr && haveReadout)
            {
                const float g = juce::jlimit (-12.0f, 0.0f, s[i].grDb);
                text (e, c, "GR", x + 8, y + 92, 30, 11, kSeq);
                text (e, c, db1 (g), x + 34, y + 92, w - 42, 11, kLabel, 2);
                fill (e, c, x + 8, y + 100, w - 16, 6, kGaugeBase);
                const int gw = (int) std::lround (-g / 12.0f * (w - 16));
                if (gw > 0) fill (e, c, x + w - 8 - gw, y + 100, gw, 6, kFx);
            }
            if (i < 5)
                for (int k = 0; k < 5; ++k)                          // the arrow to the next stage
                { fill (e, c, x + w + 3 + k, y + h / 2 - 5 + k, 2, 1, i < 4 ? kLabel : kScale); fill (e, c, x + w + 3 + k, y + h / 2 + 5 - k, 2, 1, i < 4 ? kLabel : kScale); }
        }
        const float lat = chain().latencySamples() * 1000.0f / 44100.0f;
        if (tapeEdit)
        {
            const auto cr = charRect();
            skin_sliced ("p0016_trsptbtn", "1nrm", cr.getX(), cr.getY(), cr.getWidth(), cr.getHeight(), e, c);
            text (e, c, "CHARACTER", cr.getX() + 10, cr.getY() + 26, 90, 11, kSeq);
            text (e, c, charName (st.tapeChar), cr.getX() + 100, cr.getY() + 27, cr.getWidth() - 126, 14, kLabel);
            text (e, c, "v", cr.getRight() - 18, cr.getY() + 26, 10, 11, kSeq);
            text (e, c, "LATENCY " + juce::String (lat, 1) + " ms  QUALITY 2X", 270, 316, 400, 12, kSeq);
        }
        else text (e, c, "FIXED CHAIN  LATENCY " + juce::String (lat, 1) + " ms  BEFORE THE MASTER VOLUME (0 dB MAX WHILE ON)", 18, 304, 650, 12, kSeq);
        btn (e, c, chainRect(), "CHAIN", true);
    }
    // PERFORM: the place for the later master performance FX (user 2026-12-20: "leave a clear stub, don't build them").
    // When they come: their own view here, knobs on the dock while this tab is shown, DSP before GLUE in MasterChain.
    void performView (emit_fn e, void* c)
    {
        box (e, c, 18, 156, 764, 120, kPanel, kWell);
        text (e, c, "PERFORM", 18, 214, 764, 21, kScale, 1);
        text (e, c, "MASTER PERFORMANCE FX: LATER", 18, 240, 764, 13, kScale, 1);
        btn (e, c, chainRect(), "CHAIN", false);
    }
    void walkDock (emit_fn e, void* c)
    {
        knob_view_t kv[6] {};
        auto set = [&] (int i, const juce::String& v, int gauge, float pos)
        { kv[i].label = nullptr; std::snprintf (kv[i].value, sizeof kv[i].value, "%s", v.toRawUTF8()); kv[i].gauge = gauge; kv[i].pos = pos; kv[i].dim = st.on ? 0 : 1; };
        if (tapeEdit)
        {   // the TAPE stage: DRIVE (CHARACTER on its drop-down button)
            set (0, st.tapeDrive == 0 ? juce::String ("OFF") : juce::String (st.tapeDrive), 1, st.tapeDrive / 100.0f);
            trackmenu_walk_dock (kv, nullptr, e, c);
            midi_walk_dock_tab ("TAPE", e, c);
            dock_text_label (e, c, "DRIVE", 0, 0, 0);
            return;
        }
        set (0, juce::String (st.glue), 1, st.glue / 100.0f);
        set (1, st.tone == 0 ? juce::String ("0") : (st.tone > 0 ? "+" : "") + juce::String (st.tone), 2, (st.tone + 100) / 200.0f);
        set (2, st.lowHz > 0 ? juce::String (st.lowHz) + " Hz" : juce::String ("OFF"), 1, st.lowHz > 0 ? (st.lowHz - 30) / 270.0f : 0.0f);
        set (3, juce::String (st.width) + " %", 1, st.width / 200.0f);
        set (4, st.target == 0 ? juce::String ("OFF") : (mix::targetName (st.target) ? juce::String (mix::targetName (st.target)) : juce::String (st.target)), 1, st.target == 0 ? 0.0f : (st.target + 31) / 26.0f);
        set (5, juce::String (st.ceiling * 0.1f, 1) + " dB", 1, (st.ceiling + 60) / 60.0f);
        trackmenu_walk_dock (kv, nullptr, e, c);
        midi_walk_dock_tab ("MASTER", e, c);
        static const char* lb[6] = { "GLUE", "TONE", "LOW END", "WIDTH", "LOUDNESS", "CEILING" };
        for (int i = 0; i < 6; ++i) dock_text_label (e, c, lb[i], i, 0, 0);
    }
    static void btn (emit_fn e, void* c, juce::Rectangle<int> r, const char* t, bool lit)
    {
        skin_sliced ("p0016_trsptbtn", lit ? "2slc" : "1nrm", r.getX(), r.getY(), r.getWidth(), r.getHeight(), e, c);
        text (e, c, t, r.getX() + 4, r.getY() + r.getHeight() / 2 + 6, r.getWidth() - 8, 14, lit ? 0xffffffffu : kLabel, 1);
    }
    static void disc (emit_fn e, void* c, int cx, int cy, int rad, uint32_t argb)
    {
        for (int dy = -rad; dy <= rad; ++dy)
        {
            const int hw = (int) std::floor (std::sqrt ((float) (rad * rad - dy * dy)) + 0.35f);
            fill (e, c, cx - hw, cy + dy, 2 * hw + 1, 1, argb);
        }
    }
    static void fill (emit_fn e, void* c, int x, int y, int w, int h, uint32_t argb)
    {
        if (w <= 0 || h <= 0) return;
        draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; e (c, &o);
    }
    static void box (emit_fn e, void* c, int x, int y, int w, int h, uint32_t edge, uint32_t body)
    {
        fill (e, c, x, y, w, h, edge); fill (e, c, x + 1, y + 1, w - 2, h - 2, body);
    }
    static void text (emit_fn e, void* c, const juce::String& s, int x, int base, int w, int size, uint32_t argb, int align = 0)
    {
        draw_op_t o {}; o.kind = OP_TEXT; o.text = s.toRawUTF8(); o.x = x; o.y = base; o.w = w; o.h = size + 4; o.size = size; o.xscale = 100;
        o.argb = argb; o.align = align; o.ellipsis = 1; o.clip_y = base - size; e (c, &o);
    }
};
