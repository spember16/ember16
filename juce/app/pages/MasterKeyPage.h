// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [integrate] MASTER KEY popup (user 2026-11-26): opened by tapping the KEY status-bar item (Shell, any page with the
// stock status bar; stock has no touch action there - stockcheck cap1 hw-tap_statusline*.png). Drawn over the page it
// was opened from (src/songpages.c keypop_walk). Big encoder = Camelot steps (fifths), SHIFT + encoder = semitones
// (from OFF the first detent sets 8B C), selector press / A/B = the relative major / minor, OFF = no key; X, BACK or a
// tap outside close it. The key writes stock's SCALE fields (MasterKey.h); SET SCALE knob 4 keeps the per-track
// FOLLOW / OFF.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../MasterKey.h"
extern "C" {
#include "../../../src/songpages.h"
}

class MasterKeyPage final : public Page
{
public:
    using Page::Page;
    Page* under = nullptr;                                   // the page it was opened over (drawn underneath)
    std::function<void()> close;                             // back to that page (Shell)

    const char* title() const override { return "MASTER KEY"; }
    bool modal() const override { return true; }
    void enter() override { logLine ("master key popup"); }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        if (under != nullptr) under->paint (r, g);
        const auto k = key();
        char code[8]; mkey::camelotCode (k, code, sizeof code);
        juce::String name = k.on() ? juce::String (mkey::standardName (k)) : juce::String();
        if (k.on()) name = (k.minor ? name.dropLastCharacters (1) + " minor" : name + " major");
        const std::string nm = name.toStdString();
        r.run (g, [&] (emit_fn e, void* c) { keypop_walk (k.on() ? code : nullptr, nm.c_str(), 1, e, c); });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return ! std::strcmp (n, "selector") || ! std::strcmp (n, "back");
        if (! std::strcmp (n, "back")) { if (close) close(); return true; }
        if (! std::strcmp (n, "selector")) { if (key().on()) setKey (mkey::relative (key())); return true; }
        return false;
    }

    TouchTarget touchTarget (int x, int y) override
    {
        const int h = keypop_hit (x, y);
        return h == 2 || h == 3 || h == 20 ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
    }
    bool touch (int x, int y) override
    {
        const int h = keypop_hit (x, y);
        if (h == 20 || h < 0) { if (close) close(); return true; }
        if (h == 2 && key().on()) setKey (mkey::relative (key()));
        if (h == 3) setKey ({});
        return true;
    }

    void encoders (const panel_state_t& ps) override
    {
        const int d = ps.enc_delta[6];
        if (d == 0) return;
        const auto k = key();
        if (! k.on()) setKey (mkey::stepCamelot (k, 1));                    // OFF: the first detent sets 8B C
        else setKey (app.held ("shift") ? mkey::stepChromatic (k, d) : mkey::stepCamelot (k, d));
    }

private:
    mkey::Key key() const { return app.project != nullptr ? mkey::read (app.project->tree) : mkey::Key {}; }
    void setKey (mkey::Key k)
    {
        if (app.project == nullptr) return;
        const int n = mkey::set (app.project->tree, k);
        char code[8]; mkey::camelotCode (k, code, sizeof code);
        logLine (juce::String ("master key ") + (k.on() ? juce::String (code) + " " + mkey::standardName (k) : juce::String ("OFF"))
                 + " (" + juce::String (n) + " track values)");
        mkey::show (app.model, k);
        app.engine.midiFx().setKey (k.root, k.minor);                      // [midifx] NOTE ECHO SCALE
        repaintAll();
    }
};
