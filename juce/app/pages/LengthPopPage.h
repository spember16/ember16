// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [lenpop] PATTERN LENGTH popup (user 2026-12-09): an easy, visible way to set the current pattern's length, opened by
// tapping the header's BAR:BEAT:STEP readout (Shell; stock has no touch action there). Drawn over the page it was
// opened from (src/songpages.c lenpop_walk). Tap a bar box = that many whole bars; knob 1 = BARS (whole bars, one
// detent = one bar), knob 2 = LAST BAR (steps of the last bar, stock's LENGTH step keys); the knobs belong to the popup
// while it is open (the page behind is dimmed, so HOME's VOLUME cannot be turned by mistake). OK, X, BACK or a tap
// outside close it. Stock's LENGTH mode (SHIFT + PATTERN) is unchanged.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../Sequencer.h"
extern "C" {
#include "../../../src/songpages.h"
}

class LengthPopPage final : public Page
{
public:
    using Page::Page;
    Page* under = nullptr;                                   // the page it was opened over (drawn underneath)
    std::function<void()> close;                             // back to that page (Shell)

    const char* title() const override { return "PATTERN LENGTH"; }
    bool modal() const override { return true; }
    void enter() override { logLine ("pattern length popup"); }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        if (under != nullptr) under->paint (r, g);
        const int len = app.seq != nullptr ? app.seq->patternLength() : 16;
        const uint32_t c = app.model.track[app.model.selected & 15].color;
        r.run (g, [&] (emit_fn e, void* ctx) { lenpop_walk (len, c != 0 ? c : 0xffb53839u, e, ctx); });
    }

    bool button (const char* n, bool down) override
    {
        if (! std::strcmp (n, "back")) { if (down && close) close(); return true; }
        return false;
    }

    TouchTarget touchTarget (int x, int y) override
    {
        const int h = lenpop_hit (x, y);
        return (h >= 1 && h <= 16) || h == 20 || h == 40 ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
    }
    bool touch (int x, int y) override
    {
        const int h = lenpop_hit (x, y);
        if (h == 20 || h == 40 || h < 0) { if (close) close(); return true; }
        if (h >= 1 && h <= 16 && app.seq != nullptr) { app.seq->setPatternLength (h * 16); repaintAll(); }
        return true;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (app.seq == nullptr) return;
        bool any = false;
        if (const int d = ps.enc_delta[0]; d != 0) { app.seq->lengthKnob (d); any = true; }
        if (const int d = ps.enc_delta[1]; d != 0) { app.seq->lastBarKnob (d); any = true; }
        if (any) repaintAll();
    }
};
