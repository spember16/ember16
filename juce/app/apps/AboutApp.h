// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] UTILITY > SYSTEM > APPS > ABOUT: a read-only page in the UTILITY look (src/utility.c). [protect] 2026-12-19: who
// makes EMBER16, the licence and where the source is, the disclaimer, the credits and how to check a build, then the
// build facts (version, package, app size, uptime, effects, apps). Prose rows are `wide` rows wrapped to the list
// width; the big encoder and a finger drag scroll the page (nothing is selectable). Drawn with our own skin through the
// renderer, so THEME DAY recolours it like every list. The example of a one-file app (docs/ADDING_APPS.md).
// The ABOUT feature is `required` in docs/package/features.json: a package cannot switch it off.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../fx/Registry.h"
#include "../Features.h"   // [package]
#include "AppRegistry.h"
extern "C" {
#include "../../../src/utility.h"
}

#ifndef E16_VERSION                 // [protect] juce/build_app.sh passes "1.1.1+<commit>" (Mac test builds: "dev")
#define E16_VERSION "dev"
#endif

namespace about
{
// [protect] the texts the ABOUT page shows, in one place. Plain ASCII: the list text paths (C text.c on the unit, the
// GPU display list) draw byte by byte, so "(C)" stands for the copyright sign (a UTF-8 sign showed as "A(c)").
inline const char* copyrightLine() { return "Copyright (C) 2026 the EMBER16 authors"; }
inline const char* licenceLine()   { return "Licensed under AGPLv3; source: github.com/spember16/ember16"; }
inline const char* officialLine()  { return "Official builds: ember16.com"; }
inline const char* const* disclaimer()
{
    static const char* t[] = {
        "EMBER16 is an independent project, not affiliated with, endorsed or supported by Pioneer DJ / AlphaTheta. "
        "TORAIZ and SP-16 are trademarks of their owners, used only to describe compatibility.",
        "Provided as is, without warranty; use at your own risk (GNU AGPL v3, sections 15 and 16).",
        nullptr };
    return t;
}
inline const char* const* credits()
{
    static const char* t[] = {
        "JUCE 9 (AGPLv3), the app framework.",
        "Ableton Link (GPLv2 or later), tempo sync over the network.",
        "FreeType (FreeType Licence), font rendering.",
        "Ember16 Sans font: a modified Jost, by The Jost Project Authors (SIL OFL 1.1).",
        "EMBER16 UI artwork: the EMBER16 project (CC BY-SA 4.0).",
        "CLAP headers (MIT); freesp16 plug-in SDK and Melodee screen extensions (MIT).",
        "The MIDI Guide library on the stick: pencilresearch/midi and contributors (CC BY-SA 4.0).",
        "Thanks: hdslave (PLUGIN tracks), labestiaroot (testing, 1.0), cubiq4 (bug report), "
        "DriftOS (ideas and project compatibility).",
        nullptr };
    return t;
}
inline juce::String verifyLine()
{
#ifdef E16_FINGERPRINT                  // [protect] the release signing plan's build fingerprint, when a build has one
    return juce::String ("Build fingerprint ") + E16_FINGERPRINT + ". Check a download: VERIFY.md in the source.";
#else
    return "Official releases are signed. Check a download: VERIFY.md in the source (github.com/spember16/ember16).";
#endif
}
}

class AboutApp final : public Page
{
public:
    using Page::Page;
    const char* title() const override { return "UTILITY > SYSTEM > APPS > ABOUT"; }

    void enter() override
    {
        u = {}; u.home = &app.model; u.title = "APPS > ABOUT";
        rows.clear();
        add ("EMBER16", "", true);
        add ("Version", E16_VERSION);
        prose (about::copyrightLine());
        prose (about::licenceLine());
        prose (about::officialLine());
        add ("DISCLAIMER", "", true);
        for (auto* const* p = about::disclaimer(); *p != nullptr; ++p) prose (*p);
        add ("CREDITS", "", true);
        for (auto* const* p = about::credits(); *p != nullptr; ++p) prose (*p);
        add ("VERIFY THIS BUILD", "", true);
        prose (about::verifyLine());
        add ("THIS BUILD", "", true);
        add ("Build", juce::String (__DATE__) + " " + __TIME__);
        add ("Framework", juce::String ("JUCE ") + juce::String (JUCE_MAJOR_VERSION) + "." + juce::String (JUCE_MINOR_VERSION)
                          + "." + juce::String (JUCE_BUILDNUMBER));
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
        for (const auto& st : fx::load::sets())                                   // [airwindows] loaded effect sets: credit + licence
        {
            if (! st.ok()) { add ("Effect set " + juce::File (st.folder).getFileName(), "NOT USABLE: " + juce::String (st.error)); continue; }
            add (juce::String (st.d->name) + " " + st.d->version, juce::String (st.d->credit) + ", " + st.d->licence);
            for (uint32_t i = 0; i < st.d->effect_count; ++i)
            { const auto* e = st.d->effects[i]; add (juce::String ("  ") + e->name, e->origin != nullptr ? juce::String (st.d->name) + " " + juce::String (e->origin) : juce::String (e->id)); }
        }
        add ("Apps", juce::String (apps::list().n));
        u.cursor = -1;                                     // a reading page: no row is selected
        u.top = 0;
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
        if (upRow >= u.top && upRow < u.top + utility_visible (&u)) repaint ({ 18, 143, 764, 309 });
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            utility_walk (&u, e, c);
            utility_walk_crumb ("SYSTEM > APPS > ABOUT", e, c);                                // as FILES / CHOP
        });
    }

    void encoders (const panel_state_t& ps) override       // big encoder scrolls the page, one row per detent
    {
        if (const int d = ps.enc_delta[6]) scrollBy (d > 0 ? 1 : -1);
    }

    bool touch (int x, int y) override                     // a finger drag in the list scrolls it
    {
        if (y < UTIL_Y0 || y >= UTIL_Y0 + utility_visible (&u) * UTIL_ROW_H || x < 18 || x >= 782) return false;
        dragY = y; listAcc = 0;
        return true;
    }
    bool touchDrag (int x, int y) override
    {
        (void) x;
        if (dragY < 0) return false;
        const int dy = y - dragY; dragY = y;
        if (dragRows (listAcc, dy, u.top, u.n, utility_visible (&u))) repaint ({ 18, 143, 764, 309 });
        return true;
    }
    void touchUp() override { dragY = -1; }

    void scrollBy (int rowsDown)                           // also used by tools/uisweep_test.cpp
    {
        const int nt = juce::jlimit (0, juce::jmax (0, u.n - utility_visible (&u)), u.top + rowsDown);
        if (nt == u.top) return;
        u.top = nt;
        repaint ({ 18, 143, 764, 309 });
    }
    int rowCount() const { return u.n; }

private:
    struct Row { juce::String label, value; bool header; bool wide; };
    std::vector<Row> rows;
    utility_model_t u {};
    int upRow = 0, dragY = -1;
    juce::int64 lastUp = -1;
    static constexpr int kProseW = 722;                    // the wide row's text box (730) less a margin

    void add (const juce::String& l, const juce::String& v, bool header = false)
    {
        if (l == "Uptime") upRow = (int) rows.size();
        rows.push_back ({ l, v, header, false });
    }
    // a paragraph as wide rows, wrapped at spaces to the measured text width
    void prose (const juce::String& text)
    {
        juce::StringArray words;
        words.addTokens (text, " ", "");
        juce::String line;
        for (const auto& w : words)
        {
            const juce::String t = line.isEmpty() ? w : line + " " + w;
            if (line.isNotEmpty() && width (t) > kProseW) { rows.push_back ({ line, {}, false, true }); line = w; }
            else line = t;
        }
        if (line.isNotEmpty()) rows.push_back ({ line, {}, false, true });
    }
    static int width (const juce::String& s)               // as JuceRenderer draws list text (ProjectPage::measureText)
    {
        static juce::Typeface::Ptr tf = [] {
            juce::MemoryBlock mb;
            return juce::File (skin_font_path()).loadFileAsData (mb)
                       ? juce::Typeface::createSystemTypefaceFor (mb.getData(), mb.getSize()) : juce::Typeface::Ptr();
        }();
        if (tf == nullptr) return s.length() * UTIL_TEXT_SIZE * 11 / 20;               // no font: a wide guess
        juce::Font f (juce::FontOptions (tf).withPointHeight ((float) UTIL_TEXT_SIZE)
                          .withHorizontalScale ((float) UTIL_TEXT_XSCALE / 100.0f).withFeatureDisabled ("kern"));
        return juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, s));
    }
    void show()
    {
        u.n = juce::jmin ((int) rows.size(), UTIL_MAX_ROWS);
        for (int i = 0; i < u.n; ++i)
        {
            const auto& r = rows[(size_t) i];
            u.rows[i].label = r.label.toRawUTF8();
            u.rows[i].header = r.header ? 1 : 0;
            u.rows[i].wide = r.wide ? 1 : 0;
            std::snprintf (u.rows[i].value, sizeof u.rows[i].value, "%s", r.value.toRawUTF8());
        }
    }
};

SP16_REGISTER_APP (About, "ABOUT", 0, [] (AppContext& c) -> Page* { return new AboutApp (c); });
