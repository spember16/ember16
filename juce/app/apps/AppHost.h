// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] PageId::App: shows the app picked under UTILITY > SYSTEM > APPS. Builds it on enter, forwards every Page call to it,
// destroys it on leave (so apps start fresh; keep what must survive in your own settings). BACK returns to UTILITY unless the app handles it; the gear also returns to UTILITY.
#pragma once
#include <memory>
#include "../Page.h"
#include "../Log.h"
#include "AppRegistry.h"
#include "_All.h"                  // generated (tools/gen_registry.sh): every apps/*App.h, each registers itself

class AppHostPage final : public Page
{
public:
    using Page::Page;
    Page* shown() const { return inner.get(); }              // [zeroall] Mac tests
    const char* title() const override { return inner ? inner->title() : "APPS"; }
    void enter() override
    {
        const int i = apps::pending();
        const auto& l = apps::list();
        if (i < 0 || i >= l.n || apps::hidden (i)) { def = nullptr; return; }   // nothing picked / [package] hidden: empty page, BACK returns
        def = l.a[i];
        inner.reset (def->make (app));
        logLine (juce::String ("APPS > ") + def->name + " open");
        if (inner) inner->enter();
    }
    void leave() override
    {
        if (inner) { inner->leave(); logLine (juce::String ("APPS > ") + def->name + " closed"); }
        inner.reset();
    }
    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        if (inner) inner->paint (r, g);
        else r.run (g, [] (emit_fn e, void* c) { draw_op_t o {}; o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u; e (c, &o); });
    }
    bool button (const char* n, bool down) override
    {
        if (inner && inner->button (n, down)) return true;
        if (down && ! std::strcmp (n, "back")) { toUtility(); return true; }
        return false;
    }
    void encoders (const panel_state_t& ps) override { if (inner) inner->encoders (ps); }
    bool touch (int x, int y) override
    {
        if (inner && inner->touch (x, y)) return true;
        if (juce::Rectangle<int> (717, 36, 65, 50).contains (x, y)) { toUtility(); return true; }   // the gear
        return false;
    }
    bool touchDrag (int x, int y) override { return inner && inner->touchDrag (x, y); }
    void touchUp() override { if (inner) inner->touchUp(); }
    void tick() override { if (inner) inner->tick(); }
    bool wantsPads() const override { return inner && inner->wantsPads(); }
    bool modal() const override { return inner && inner->modal(); }                // [uipolish] the app's popups
    bool popupOpen() const override { return inner && inner->popupOpen(); }        // dim the status bar too
    void pad (int index, float velocity) override { if (inner) inner->pad (index, velocity); }
    void syncIconChanged() override { if (inner) inner->syncIconChanged(); }

private:
    void toUtility() { if (def != nullptr) app.utilityRow = juce::String ("APPS|") + def->name; app.go (PageId::Utility); }   // [utilmenu] on the app's row
    const apps::AppDef* def = nullptr;
    std::unique_ptr<Page> inner;
};
