// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] TEMPLATE for a new app = this ONE file. Copy to apps/<Name>App.h (the name must end in "App.h" and must not
// start with '_'), rename the class and the registration, build. It appears under UTILITY > SYSTEM > APPS (row text = the
// registered name, rows ordered by `order`); pressing the row opens it, BACK returns to UTILITY.
// Rules: stock look (draw with the skin: src/utility.c list, skin_sliced / skin_picture, stock text colours), nothing
// animated or gaudy, UI thread only (talk to audio through the Engine's existing lock-free calls). The page is built
// when opened and destroyed when left.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "AppRegistry.h"

class TemplateApp final : public Page
{
public:
    using Page::Page;
    const char* title() const override { return "UTILITY > SYSTEM > APPS > TEMPLATE"; }      // logged when shown
    void enter() override { value = 0; }
    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            draw_op_t o {};
            o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u; e (c, &o);
            char b[32];
            std::snprintf (b, sizeof b, "VALUE %d", value);
            draw_op_t t {};
            t.kind = OP_TEXT; t.text = b; t.x = 0; t.y = 250; t.w = SCREEN_W; t.h = 30; t.size = 24; t.xscale = 90;
            t.align = 1; t.argb = 0xffced3deu;                                        // stock grey-white text
            e (c, &t);
        });
    }
    void encoders (const panel_state_t& ps) override
    {
        if (const int d = ps.enc_delta[6]) { value += d; logLine ("TEMPLATE value " + juce::String (value)); repaintAll(); }
    }
    // button (name, down): return true for what you handle; "back" falls through to the host (-> UTILITY)

private:
    int value = 0;
};

SP16_REGISTER_APP (Template, "TEMPLATE", 1000, [] (AppContext& c) -> Page* { return new TemplateApp (c); });
