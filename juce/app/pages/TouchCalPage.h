// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [system] UTILITY > SCREEN > TOUCH PANEL CALIBRATION (stock TouchPanelCalibrationView, emulator 2026-11-26): the four targets in
// order top-left, top-right, bottom-left, bottom-right; each takes the raw touch panel reading (RX 0x2c / 0x2e; stock
// of settled frames, then waits for the lift (tcal::Capture; the old take-on-lift rule took the idle ~4,3 reading as
// a point at every pen-down, 2026-11-29 unit log); after the fourth, UTILITY comes back with the cursor on the row. Ours saves the set to /root/data/sp16app_touchcal.xml (stock's userTouchCalibration.xml is never
// written) and applies it at once - only when it passes stock's corner check; otherwise the targets start over
// (UNVERIFIED: stock's reaction to a bad set). BACK leaves without saving (UNVERIFIED).
#pragma once
#include "../../../src/plat/plat_storage.h"     // [plat] the data / internal / stick paths
#include "../Page.h"
#include "../Log.h"
#include "../TouchCal.h"
extern "C" {
#include "../../../src/touchcal.h"
}

class TouchCalPage final : public Page
{
public:
    using Page::Page;
    // [bootmenu] opened by itself at start (no calibration found, bootmenu::autoCalibration): done or BACK -> HOME
    static bool& fromStart() { static bool f = false; return f; }
    void leave() override { fromStart() = false; }
    const char* title() const override { return "TOUCH PANEL CALIBRATION"; }
    void enter() override { target = 0; retry = false; cap.reset(); }
    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c) { touchcal_walk (target, retry, e, c); });
    }
    bool button (const char* n, bool down) override
    {
        if (down && (! std::strcmp (n, "back") || ! std::strcmp (n, "home"))) { app.go (fromStart() ? PageId::Home : PageId::Utility); return true; }
        return true;                                                // nothing else acts on this screen
    }
    bool touch (int, int) override { return true; }                 // pointer touches are not used here
    bool wantsPads() const override { return true; }                // pads do nothing either
    // raw samples arrive with every panel poll
    void encoders (const panel_state_t& ps) override
    {
        for (int i = 0; i < ps.n_touch; ++i) sample (ps.touch[i].x, ps.touch[i].y);
    }

private:
    int target = 0;
    bool retry = false;                                             // [calcheck] last set rejected: say so
    tcal::Point got[4];
    tcal::Capture cap;                                              // [touchcal]

    void sample (int x, int y) { if (target < 4 && cap.feed (target, x, y)) take (cap.got.x, cap.got.y); }
    void take (int x, int y)
    {
        got[target] = { x, y };
        logLine ("touch calibration: target " + juce::String (target) + " raw " + juce::String (x) + "," + juce::String (y));
        if (++target < 4) { repaintAll(); return; }
        tcal::Calibration c = app.touchCal;
        for (int i = 0; i < 4; ++i) c.raw[i] = got[i];
        if (! tcal::Calibration::usable (c.raw))                               // [calcheck] corners + lines up
        {
            logLine ("touch calibration: the four points do not line up, again");
            target = 0; retry = true; cap.reset(); repaintAll();
            return;
        }
        c.valid = true;
        c.from = "ours (just calibrated)";                                     // [touchcal]
        app.touchCal = c;
        logLine (c.save (juce::File (PLAT_DATA_DIR "/sp16app_touchcal.xml")) ? "touch calibration: saved" : "touch calibration: not saved");
        app.go (fromStart() ? PageId::Home : PageId::Utility);                  // [bootmenu]
    }
};
