// [fxapps] UTILITY > APPS > ABOUT: a read-only information list in the UTILITY look (src/utility.c): version, build,
// app size, uptime, the effects and apps this build has. The example of a one-file app (docs/ADDING_APPS.md).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../fx/Registry.h"
#include "../Features.h"   // [package]
#include "AppRegistry.h"
extern "C" {
#include "../../../src/utility.h"
}

class AboutApp final : public Page
{
public:
    using Page::Page;
    const char* title() const override { return "UTILITY > APPS > ABOUT"; }

    void enter() override
    {
        u = {}; u.home = &app.model;
        rows.clear();
        add ("ABOUT", "", true);
        add ("Version No.", juce::String ("sp16-app (JUCE ") + juce::String (JUCE_MAJOR_VERSION) + "." + juce::String (JUCE_MINOR_VERSION)
                            + "." + juce::String (JUCE_BUILDNUMBER) + ")");
        add ("Build", juce::String (__DATE__) + " " + __TIME__);
        {   // [package] which package this stick was built as (bug reports), and how many features it hides
            const auto& pk = feat::package();
            int off = 0; for (int i = 0; i < feat::kCount; ++i) off += pk.on[(size_t) i] ? 0 : 1;
            add ("Package", ! pk.present ? juce::String ("STANDARD") : (pk.name.isNotEmpty() ? pk.name.toUpperCase() : juce::String ("CUSTOM"))
                                + (off > 0 ? "  (" + juce::String (off) + " OFF)" : juce::String()));
        }
        const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        add ("App size", juce::String (exe.getSize() / 1024) + " KB");
        lastUp = -1;
        add ("Uptime", "");
        int ours = 0;
        for (const auto* d : fx::defs()) if (d->uid > 0) ++ours;
        add ("Insert effects", juce::String ((int) fx::types().size()) + " (" + juce::String (ours) + " one-file)");
        for (const auto* d : fx::defs()) if (d->uid > 0) add (juce::String ("  ") + d->type->displayName, "FX uid " + juce::String (d->uid));
        add ("Apps", juce::String (apps::list().n));
        u.cursor = 1;
        show();
    }

    void tick() override                                   // uptime, once a second
    {
        const auto s = (juce::int64) (juce::Time::getMillisecondCounter() / 1000);
        if (s == lastUp) return;
        lastUp = s;
        rows[(size_t) upRow].value = juce::String (s / 3600) + "h " + juce::String (s / 60 % 60).paddedLeft ('0', 2) + "m "
                                     + juce::String (s % 60).paddedLeft ('0', 2) + "s";
        show();
        repaint ({ 18, 143, 764, 309 });
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            utility_walk (&u, e, c);
            skin_sliced ("p0401_listtitle", nullptr, 18, 108, 764, 28, e, c);         // our title over "UTILITY"
            draw_op_t o {};
            o.kind = OP_TEXT; o.text = "APPS > ABOUT"; o.x = 39; o.y = 108 + UTIL_TEXT_BASE; o.w = 400; o.h = 28;
            o.size = UTIL_TEXT_SIZE; o.xscale = UTIL_TEXT_XSCALE; o.argb = 0xffffffff;
            e (c, &o);
        });
    }

    void encoders (const panel_state_t& ps) override       // big encoder scrolls the list
    {
        if (const int d = ps.enc_delta[6])
        {
            u.cursor = juce::jlimit (1, u.n - 1, u.cursor + (d > 0 ? 1 : -1));
            if (u.rows[u.cursor].header) u.cursor += d > 0 ? 1 : -1;
            utility_scroll_to_cursor (&u);
            repaint ({ 18, 143, 764, 309 });
        }
    }

private:
    struct Row { juce::String label, value; bool header; };
    std::vector<Row> rows;
    utility_model_t u {};
    int upRow = 0;
    juce::int64 lastUp = -1;

    void add (const juce::String& l, const juce::String& v, bool header = false)
    {
        if (l == "Uptime") upRow = (int) rows.size();
        rows.push_back ({ l, v, header });
    }
    void show()
    {
        u.n = juce::jmin ((int) rows.size(), UTIL_MAX_ROWS);
        for (int i = 0; i < u.n; ++i)
        {
            u.rows[i].label = rows[(size_t) i].label.toRawUTF8();
            u.rows[i].header = rows[(size_t) i].header ? 1 : 0;
            std::snprintf (u.rows[i].value, sizeof u.rows[i].value, "%s", rows[(size_t) i].value.toRawUTF8());
        }
    }
};

SP16_REGISTER_APP (About, "ABOUT", 0, [] (AppContext& c) -> Page* { return new AboutApp (c); });
