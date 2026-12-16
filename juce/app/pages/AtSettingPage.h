// [mod] UTILITY > PROJECT SETTING (PADS) > AFTERTOUCH SETTING (our 1.63, SP16_1.63_GUIDE.md 16): 8 PARAMETER slots
// for the project, each {parameter, BOTTOM VALUE, TOP VALUE}. Sample tracks with Track Setting AT DEST ON follow pad
// pressure: light pressure = BOTTOM, full = TOP; FX / PITCH / VOLUME / PAN / SEND / GRAIN go TO the value (absolute),
// AMP ENVELOPE VELOCITY / ATTACK / HOLD / RELEASE move BY (TOP - BOTTOM). TOP below BOTTOM inverts.
// 1.63 reused the stock TOUCH STRIP SETTING page; our app has no touch-strip page yet, so this page uses the UTILITY
// list look (src/utility.c) with the same workflow: the big encoder picks a slot, press it to choose the parameter in
// place (SELECT PARAMETER: turn, press to set, BACK cancels; NONE = DELETE), knob 2 = BOTTOM VALUE, knob 4 = TOP VALUE
// of the selected slot (stock touch-strip knobs). SHIFT + press = DELETE the slot. Values: PITCH in semitones -24..24,
// VOLUME / SEND 0..127, PAN -64..63, AMP ENVELOPE 0..127 (relative), FX / GRAIN 0..99 (1.63's phase-2 rows: the knob's
// whole range; stock rows showed each effect's own units: UNVERIFIED difference).
// Stored on RibbonData (see mod/AtUi.h); the engine re-reads it within 50 ms.
// [atfeel] below the 8 slots (UTILITY rows: press = edit in place, turn = choose, press = set, BACK = cancel):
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
extern "C" {
#include "../../../src/utility.h"
}

class AtSettingPage final : public Page
{
public:
    using Page::Page;
    const char* title() const override { return "UTILITY > AFTERTOUCH SETTING"; }

    void enter() override { u = {}; u.home = &app.model; u.cursor = 1; editing = false; choosing = false; fill(); }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            utility_walk (&u, e, c);
            skin_sliced ("p0401_listtitle", nullptr, 18, 108, 764, 28, e, c);         // our title over "UTILITY"
            draw_op_t o;
            std::memset (&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = "AFTERTOUCH SETTING"; o.x = 39; o.y = 108 + UTIL_TEXT_BASE; o.w = 400; o.h = 28;
            o.size = UTIL_TEXT_SIZE; o.xscale = UTIL_TEXT_XSCALE; o.argb = 0xffffffff;      // as utility.c's "UTILITY"
            e (c, &o);
            crumb_tail ("p0061_titleutility", 74, "AFTERTOUCH SETTING", e, c);   // [uipolish] HOME > UTILITY > AFTERTOUCH SETTING
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (! std::strcmp (n, "selector")) { press(); return true; }
        if (! std::strcmp (n, "back")) { if (editing || choosing) { editing = choosing = false; fill(); } else app.go (PageId::Utility); return true; }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (const int d = ps.enc_delta[6])
        {
            if (editing) { pick = modui::stepDest (2, pick, d); fill(); }
            else if (choosing) { choice = juce::jlimit (0, choices (u.cursor) - 1, choice + d); fill(); }
            else moveCursor (d);
        }
        for (int k : { 1, 3 })                                        // knob 2 BOTTOM VALUE, knob 4 TOP VALUE
            if (const int d = ps.enc_delta[k]) edgeTurn (k == 1, d);
        if (const int d = ps.enc_delta[5]) slotRelease (d);           // [atfeel] knob 6: the slot's own RELEASE
    }

    bool touch (int x, int y) override
    {
        const int r = utility_row_at (&u, y);
        if (r < 0 || r >= u.n || u.rows[r].header || x < 18 || x >= 768) return false;
        if ((editing || choosing) && r == u.cursor) press();
        else { editing = choosing = false; u.cursor = r; fill(); }
        return true;
    }

    // [touch2] rows: tap on the lift, drag scrolls ([atfeel] 15 rows: the list scrolls)
    TouchTarget touchTarget (int x, int y) override
    {
        return utility_row_at (&u, y) >= 0 && x >= 18 && x < 768 ? TouchTarget::list() : TouchTarget {};
    }
    void listScroll (int dy) override { if (dragRows (listAcc, dy, u.top, u.n, UTIL_VISIBLE)) fill(); }

    // rows (tests / emulator notes): 0 header, 1..8 PARAMETER 1..8, 9 AT RELEASE, 10 header, 11..14 the feel
    enum Row { kRelease = 1 + mod::kAtSlots, kFeelHeader, kSens, kCurve, kThr, kAtk, kRows };

private:
    utility_model_t u {};
    bool editing = false, choosing = false;                          // PARAMETER pick / a choice row in place
    int pick = 0, choice = 0;

    juce::ValueTree node()
    {
        if (app.project == nullptr) return {};
        return app.project->tree.getOrCreateChildWithName ("RibbonData", nullptr);
    }
    static juce::String key (const char* what, int i) { return juce::String ("modAt") + what + juce::String (i); }
    int slot() const { return u.cursor >= 1 && u.cursor <= mod::kAtSlots ? u.cursor - 1 : -1; }

    void moveCursor (int d)
    {
        int r = u.cursor;
        for (int steps = std::abs (d); steps > 0; --steps)
        {
            int k = r + (d > 0 ? 1 : -1);
            while (k >= 0 && k < u.n && u.rows[k].header) k += d > 0 ? 1 : -1;     // headers are not selectable
            if (k < 0 || k >= u.n) break;
            r = k;
        }
        u.cursor = r;
        utility_scroll_to_cursor (&u);
        fill();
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

    void fill()
    {
        auto r = node();
        u.n = kRows;
        u.rows[0] = {}; u.rows[0].label = "PROJECT SETTING (PADS)"; u.rows[0].header = 1;
        static const char* names[mod::kAtSlots] = { "PARAMETER 1", "PARAMETER 2", "PARAMETER 3", "PARAMETER 4",
                                                    "PARAMETER 5", "PARAMETER 6", "PARAMETER 7", "PARAMETER 8" };
        for (int i = 0; i < mod::kAtSlots; ++i)
        {
            auto& row = u.rows[i + 1];
            row = {}; row.label = names[i];
            const bool ed = editing && i == slot();
            const int dest = ed ? pick : (int) r.getProperty (key ("Dest", i), 0);
            juce::String v = modui::longName (dest);
            if (dest == mod::None) v = "-";                                    // [uipolish] stock utility lists: "-"
            else if (! ed)
            {
                int lo, hi; mod::atRange (dest, lo, hi);
                juce::String range = juce::String ((int) r.getProperty (key ("Bottom", i), lo)) + ".." + juce::String ((int) r.getProperty (key ("Top", i), hi));
                int fit = (int) sizeof row.value - 1;                              // fits 39
                if (const int own = mod::slotReleaseMs (r, i); own > 0)            // [atfeel] the slot's own RELEASE
                {
                    char t[16]; mod::atfeel::timeText (t, 16, own);
                    range << "  REL " << t;
                    fit = 33;                                                     // emulator: 36 wide letters clip
                }
                if (v.length() + 2 + range.length() > fit) v = modui::shortName (dest);
                v << "  " << range;
            }
            std::snprintf (row.value, sizeof row.value, "%s", v.toRawUTF8());
        }
        auto& rel = u.rows[kRelease];
        rel = {}; rel.label = "AT RELEASE";
        auto& fh = u.rows[kFeelHeader];
        fh = {}; fh.label = "MACHINE SETTING (AFTERTOUCH FEEL)"; fh.header = 1;
        static const char* feel[4] = { "AT SENSITIVITY", "AT CURVE", "AT THRESHOLD", "AT ATTACK" };
        for (int k = 0; k < 4; ++k) { u.rows[kSens + k] = {}; u.rows[kSens + k].label = feel[k]; }
        for (int row : { (int) kRelease, (int) kSens, (int) kCurve, (int) kThr, (int) kAtk })
            choiceText (row, choosing && row == u.cursor ? choice : current (row), u.rows[row].value, (int) sizeof u.rows[row].value);
        u.editing = editing || choosing ? 1 : 0;
        repaintAll();
    }

    void press()
    {
        auto r = node();
        if (choices (u.cursor) > 0)                                   // [atfeel] a choice row
        {
            if (! choosing) { choosing = true; choice = current (u.cursor); fill(); return; }
            choosing = false;
            if (choice != current (u.cursor)) setChoice (u.cursor, choice);
            fill();
            return;
        }
        const int i = slot();
        if (! r.isValid() || i < 0) return;
        if (app.held ("shift") && ! editing) { setDest (r, i, mod::None); return; }   // DELETE
        if (! editing) { editing = true; pick = (int) r.getProperty (key ("Dest", i), 0); fill(); return; }
        editing = false;
        setDest (r, i, pick);
    }

    void setDest (juce::ValueTree r, int i, int dest)
    {
        r.setProperty (key ("Dest", i), dest, nullptr);
        int lo, hi; mod::atRange (dest, lo, hi);
        r.setProperty (key ("Bottom", i), lo, nullptr);            // new parameter: full range
        r.setProperty (key ("Top", i), hi, nullptr);
        if (dest == mod::None) r.removeProperty (key ("Release", i), nullptr);   // [atfeel] DELETE clears its RELEASE
        logLine (juce::String ("AFTERTOUCH SETTING slot ") + juce::String (i + 1) + " = " + (dest ? modui::longName (dest) : juce::String ("DELETE")));
        fill();
    }

    void edgeTurn (bool bottom, int d)
    {
        auto r = node();
        const int i = slot();
        if (i < 0 || editing || choosing) return;
        const int dest = (int) r.getProperty (key ("Dest", i), 0);
        if (dest == mod::None) return;
        int lo, hi; mod::atRange (dest, lo, hi);
        const char* what = bottom ? "Bottom" : "Top";
        const int x = juce::jlimit (lo, hi, (int) r.getProperty (key (what, i), bottom ? lo : hi) + (std::abs (d) >= 3 ? d * 4 : d));
        r.setProperty (key (what, i), x, nullptr);
        logLine (juce::String ("AFTERTOUCH SETTING slot ") + juce::String (i + 1) + (bottom ? " BOTTOM " : " TOP ") + juce::String (x));
        fill();
    }

    // [atfeel] knob 6 on a PARAMETER row: PAGE (follow AT RELEASE), then the RELEASE choices
    void slotRelease (int d)
    {
        auto r = node();
        const int i = slot();
        if (i < 0 || editing || choosing || ! r.isValid() || (int) r.getProperty (key ("Dest", i), 0) == mod::None) return;
        const int own = mod::slotReleaseMs (r, i);
        const int k = juce::jlimit (0, mod::atfeel::kRelN, (own > 0 ? 1 + mod::atfeel::relIndexOf (own) : 0) + (d > 0 ? 1 : -1));
        if (k == 0) r.removeProperty (key ("Release", i), nullptr);
        else r.setProperty (key ("Release", i), mod::atfeel::relMsOf (k - 1), nullptr);
        logLine (juce::String ("AFTERTOUCH SETTING slot ") + juce::String (i + 1) + " RELEASE " + (k == 0 ? juce::String ("PAGE") : juce::String (mod::atfeel::relMsOf (k - 1)) + " ms"));
        fill();
    }
};
