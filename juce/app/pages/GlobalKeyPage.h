// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [globalkey] HOME > GLOBAL KEY (ours; PageId::GlobalKey; docs/GLOBAL_KEY.md). Opened by: the KEY button on the PLUGIN
// page (header, left of NOTES), a second tap on the focused KEY box of BPM/QUANTIZE, SHIFT + knob 4 on SET SCALE shows the
// track's MODE (the page holds the rest). BACK returns to the page it was opened from (app.keyFrom).
// Three columns of buttons; every choice is a button that opens a drop-down (sp16-ui-pick-lists-as-buttons):
//   PROJECT  GLOBAL KEY ON / OFF, KEY (the project KEY = BPM/QUANTIZE's; 24 keys + OFF), WRITTEN IN, DEFAULT MODE
//   SCENE    SCENE nn KEY (PROJECT KEY or one of 24 keys), PATTERN nn KEY (SCENE KEY or one of 24), FILL SCENES / FILL
//            PATTERNS from a CHORDS progression (ChordCore kProgs: one chord = one scene / pattern key, from the current
//            one on; a minor progression under a major KEY plays in the relative minor, as CHORDS)
//   TRACK    TRACK nn FOLLOW KEY ON / OFF, MODE (DEFAULT / FIT TO SCALE / TRANSPOSE), and the 16 tracks' FOLLOW at a
//            glance (a tap toggles one; lit = follows, "T" = TRANSPOSE)
// One status line: the key that plays now (the engine's) and its numeral in the project KEY.
// Knobs: 1 KEY (Camelot steps; SHIFT semitones), 2 SCENE KEY, 3 PATTERN KEY, 4 FOLLOW KEY, 5 MODE, 6 WRITTEN IN.
// Scene / pattern keys are stored relative to the project KEY (a KEY change moves them along); the lists show them as
// they play under the KEY now, with their numeral.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../GlobalKeyTree.h"
#include "../Sequencer.h"
#include "../chords/ChordCore.h"
#include "SongPages.h"
#include "TrackShared.h"
#include "../GlobalKeyPlug.h"
extern "C" {
#include "../../../src/project.h"
#include "../../../src/miditrack.h"
#include "../../../src/sp16.h"
}

namespace gkui
{
inline bool& dirty() { static bool d = true; return d; }             // Shell publishes the tables on its next tick
inline void publish (AppContext& app) { if (app.project != nullptr) gkey::publish (app.project->tree, app.engine.globalKey()); dirty() = false; }
inline juce::String keyText (gkey::Key k)
{
    if (! k.on()) return "OFF";
    char code[8]; mkey::camelotCode (k, code, sizeof code);
    juce::String n = mkey::standardName (k);
    return juce::String (code) + "  " + (k.minor ? n.dropLastCharacters (1) + " MINOR" : n + " MAJOR");
}
inline juce::String numeral (gkey::Key k, gkey::Key project)
{
    if (! k.on() || ! project.on()) return {};
    chords::Chord c; c.root = (int8_t) k.root; c.q = k.minor ? chords::Min : chords::Maj;
    char r[16]; chords::roman (c, chords::Key { project.root, project.minor }, r, sizeof r);
    return juce::String (r).trim();
}
// open the page, BACK returning to `from`
inline void open (AppContext& app, PageId from) { app.keyFrom = from; app.go (PageId::GlobalKey); }
}

class GlobalKeyPage final : public Page
{
public:
    explicit GlobalKeyPage (AppContext& c) : Page (c) {}
    const char* title() const override { return "GLOBAL KEY"; }
    bool popupOpen() const override { return list.open; }
    void enter() override { list.open = false; toastUntil = 0; logLine ("GLOBAL KEY page"); repaintAll(); }
    void leave() override { list.open = false; }

    // ---- layout: three columns, label above each button
    static constexpr int C0 = 18, C1 = 280, C2 = 542, CW = 240, BH = 38;
    static juce::Rectangle<int> btn (int col, int row) { return { col == 0 ? C0 : col == 1 ? C1 : C2, 124 + row * 64, CW, BH }; }
    static juce::Rectangle<int> cell (int t) { return { C2 + (t % 8) * 30, 252 + (t / 8) * 40, 28, 34 }; }
    enum Btn { BOn, BKey, BWritten, BMode, BScene, BPattern, BFillS, BFillP, BFollow, BTMode, kBtns };
    static juce::Rectangle<int> rectOf (int b)
    {
        switch (b)
        {
            case BOn: return btn (0, 0); case BKey: return btn (0, 1); case BWritten: return btn (0, 2); case BMode: return btn (0, 3);
            case BScene: return btn (1, 0); case BPattern: return btn (1, 1);
            case BFillS: return { C1, 124 + 2 * 64, CW / 2 - 3, BH }; case BFillP: return { C1 + CW / 2 + 3, 124 + 2 * 64, CW / 2 - 3, BH };
            case BFollow: return { C2, 124, CW / 2 - 3, BH }; case BTMode: return { C2 + CW / 2 + 3, 124, CW / 2 - 3, BH };
            default: return {};
        }
    }
    int btnAt (int x, int y) const { for (int b = 0; b < kBtns; ++b) if (rectOf (b).contains (x, y)) return b; return -1; }
    int cellAt (int x, int y) const { for (int t = 0; t < 16; ++t) if (cell (t).contains (x, y)) return t; return -1; }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            fill (e, c, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
            header_walk_icon_page (&app.model, "GLOBAL KEY", e, c);
            walkBody (e, c);
            knob_view_t kv[6] {};
            val (kv[0], keyShort (project()));
            val (kv[1], sceneCode() ? keyShort (gkey::resolve (project(), sceneCode())) : juce::String ("PROJECT"));
            val (kv[2], patternCode() ? keyShort (gkey::resolve (project(), patternCode())) : juce::String ("SCENE"));
            val (kv[3], gkey::follows (trackNode()) ? "ON" : "OFF");
            val (kv[4], modeShort (gkey::trackModeRaw (trackNode())));
            val (kv[5], keyShort (written()));
            trackmenu_walk_dock (kv, nullptr, e, c);
            midi_walk_dock_tab ("GLOBAL KEY", e, c);
            static const char* lb[6] = { "KEY", "SCENE KEY", "PATTERN KEY", "FOLLOW KEY", "MODE", "WRITTEN IN" };
            for (int i = 0; i < 6; ++i) dock_text_label (e, c, lb[i], i, 0, 0);
            if (list.open) song_popup_walk (&list.pop, e, c);
            walkToast (e, c);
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
            app.go (app.keyFrom == PageId::GlobalKey ? PageId::Home : app.keyFrom);
            return true;
        }
        return false;
    }
    void encoders (const panel_state_t& ps) override
    {
        if (const int d = ps.enc_delta[6]; d != 0 && list.open) { list.move (d); repaintAll(); return; }
        if (list.open || app.project == nullptr) return;
        bool any = false;
        if (const int d = ps.enc_delta[0]; d != 0)
        {
            const auto k = project();
            setProjectKey (! k.on() ? mkey::stepCamelot (k, 1) : app.held ("shift") ? mkey::stepChromatic (k, d) : mkey::stepCamelot (k, d));
            any = true;
        }
        if (const int d = ps.enc_delta[1]; d != 0) { gkey::setSceneCode (tree(), scene(), stepCode (sceneCode(), d)); any = true; }
        if (const int d = ps.enc_delta[2]; d != 0) { gkey::setPatternCode (tree(), scene(), pattern(), stepCode (patternCode(), d)); any = true; }
        if (const int d = ps.enc_delta[3]; d != 0) { gkey::setFollow (trackNode(), d > 0); any = true; }
        if (const int d = ps.enc_delta[4]; d != 0) { gkey::setTrackMode (trackNode(), juce::jlimit (-1, 1, gkey::trackModeRaw (trackNode()) + (d > 0 ? 1 : -1))); any = true; }
        if (const int d = ps.enc_delta[5]; d != 0 && gkey::isOn (tree()))
        {
            const auto w = written();
            gkey::setWritten (tree(), app.held ("shift") ? mkey::stepChromatic (w, d) : mkey::stepCamelot (w, d));
            any = true;
        }
        if (any) changed();
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (list.open) return TouchTarget::list();
        if (const int b = btnAt (x, y); b >= 0 && enabled (b)) return TouchTarget::button (rectOf (b));
        if (const int t = cellAt (x, y); t >= 0) return TouchTarget::button (cell (t));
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
        if (app.project == nullptr) return true;
        if (const int t = cellAt (x, y); t >= 0)
        {
            auto td = tracks::track (app, t);
            gkey::setFollow (td, ! gkey::follows (td));
            logLine ("GLOBAL KEY: track " + juce::String (t + 1) + " FOLLOW KEY " + (gkey::follows (td) ? "ON" : "OFF"));
            changed(); return true;
        }
        const int b = btnAt (x, y);
        if (b < 0 || ! enabled (b)) return y > 100 && y < 391;
        switch (b)
        {
            case BOn: setOn (! gkey::isOn (tree())); break;
            case BFollow: gkey::setFollow (trackNode(), ! gkey::follows (trackNode())); changed(); break;
            default: openList (b); break;
        }
        return true;
    }
    void listScroll (int dy) override { if (list.open && dragRows (dragAcc, dy, list.pop.top, list.pop.n, list.pop.visible)) repaintAll(); }
    void tick() override
    {
        if (toastUntil > 0.0 && app.nowSec() > toastUntil) { toastUntil = 0.0; repaintAll(); }
        if (const uint32_t n = app.engine.globalKey().now.load(); n != nowSeen) { nowSeen = n; repaintAll(); }   // the key that plays
    }

    // ---- what the page edits (also used by tests)
    void setOn (bool on)
    {
        gkey::setOn (tree(), on);
        logLine (juce::String ("GLOBAL KEY ") + (on ? "ON, WRITTEN IN " + gkui::keyText (written()) : juce::String ("OFF")));
        if (! on) app.engine.midiFx().setKey (project().root, project().minor);   // the chains' key = the KEY again
        mkey::show (app.model, project());
        changed();
    }
    void setProjectKey (gkey::Key k)
    {
        if (app.settings.keyLink) { app.settings.keyLink = false; if (! app.settings.saveOurs()) logLine ("settings not saved"); }   // set by hand: MANUAL (as BPM/QUANTIZE)
        mkey::set (tree(), k);
        app.engine.midiFx().setKey (k.root, k.minor);
        mkey::show (app.model, k);
        logLine ("GLOBAL KEY: KEY " + gkui::keyText (k));
        changed();
    }

private:
    songui::List list;
    int listKind = -1, dragAcc = 0;
    uint32_t nowSeen = 0xffffffffu;
    juce::String toastText;
    double toastUntil = 0.0;

    juce::ValueTree tree() { return app.project->tree; }
    gkey::Key project() const { return app.project != nullptr ? gkey::project (app.project->tree) : gkey::Key {}; }
    gkey::Key written() const { return app.project != nullptr ? gkey::written (app.project->tree) : gkey::Key {}; }
    int scene() const { return app.seq != nullptr ? app.seq->currentScene() : 0; }
    int pattern() const { return app.seq != nullptr ? app.seq->currentPattern() : 0; }
    int sceneCode() const { return app.project != nullptr ? gkey::sceneCode (app.project->tree, scene()) : 0; }
    int patternCode() const { return app.project != nullptr ? gkey::patternCode (app.project->tree, scene(), pattern()) : 0; }
    int track() const { return app.model.selected & 15; }
    juce::ValueTree trackNode() { return tracks::track (app, track()); }
    bool enabled (int b) const
    {
        if (b == BOn || b == BKey) return true;
        return app.project != nullptr && gkey::isOn (app.project->tree) && project().on();
    }
    void changed() { gkui::publish (app); repaintAll(); }
    // a relative code one step on: 0 (PROJECT / SCENE) then the 24 keys by semitone above the KEY, major before minor
    static int stepCode (int code, int d) { return juce::jlimit (0, 24, code + (d > 0 ? 1 : -1)); }
    static juce::String keyShort (gkey::Key k) { return k.on() ? juce::String (mkey::standardName (k)) : juce::String ("OFF"); }
    static juce::String modeShort (int m) { return m < 0 ? "DEFAULT" : m == gkey::Transpose ? "TRANSP" : "FIT"; }

    // ---- lists
    void addKeys (gkey::Key proj, bool relative)
    {
        for (int code = 1; code <= 24; ++code)
        {
            const auto k = relative ? gkey::resolve (proj, code) : gkey::unpack (code);
            const auto nm = gkui::numeral (k, proj);
            list.add (gkui::keyText (k) + (nm.isNotEmpty() ? "   " + nm : juce::String()), false, code);
        }
    }
    void openList (int b)
    {
        list.clear(); listKind = b;
        const auto proj = project();
        const char* title = "";
        int cur = 0;
        switch (b)
        {
            case BKey: title = "KEY"; list.add ("OFF", false, 0); addKeys ({}, false); cur = gkey::pack (proj); break;
            case BWritten: title = "WRITTEN IN"; addKeys ({}, false); cur = gkey::pack (written()); break;
            case BMode: title = "DEFAULT MODE"; list.add ("FIT TO SCALE", false, gkey::Fit); list.add ("TRANSPOSE", false, gkey::Transpose); cur = gkey::projectMode (tree()); break;
            case BScene: title = "SCENE KEY"; list.add ("PROJECT KEY", false, 0); addKeys (proj, true); cur = sceneCode(); break;
            case BPattern: title = "PATTERN KEY"; list.add ("SCENE KEY", false, 0); addKeys (proj, true); cur = patternCode(); break;
            case BTMode: title = "MODE"; list.add (juce::String ("DEFAULT (") + gkey::modeName (gkey::projectMode (tree())) + ")", false, -1);
                         list.add ("FIT TO SCALE", false, gkey::Fit); list.add ("TRANSPOSE", false, gkey::Transpose); cur = gkey::trackModeRaw (trackNode()); break;
            case BFillS: case BFillP:
                title = b == BFillS ? "FILL SCENES FROM A PROGRESSION" : "FILL PATTERNS FROM A PROGRESSION";
                for (int i = 0; i < chords::kNumProgs; ++i) list.add (chords::kProgs[i].name, false, i);
                cur = -1; break;
            default: return;
        }
        list.show (title, 24, 14, cur);
        dragAcc = 0;
        repaintAll();
    }
    void choose()
    {
        const int v = list.selected();
        list.open = false;
        if (app.project == nullptr) { repaintAll(); return; }
        switch (listKind)
        {
            case BKey: setProjectKey (gkey::unpack (v)); break;
            case BWritten: gkey::setWritten (tree(), gkey::unpack (v)); logLine ("GLOBAL KEY: WRITTEN IN " + gkui::keyText (gkey::unpack (v))); break;
            case BMode: gkey::setProjectMode (tree(), v); logLine (juce::String ("GLOBAL KEY: DEFAULT MODE ") + gkey::modeName (v)); break;
            case BScene: gkey::setSceneCode (tree(), scene(), v); logLine ("GLOBAL KEY: scene " + juce::String (scene() + 1) + " key " + (v ? gkui::keyText (gkey::resolve (project(), v)) : juce::String ("PROJECT"))); break;
            case BPattern: gkey::setPatternCode (tree(), scene(), pattern(), v); logLine ("GLOBAL KEY: pattern " + juce::String (pattern() + 1) + " key " + (v ? gkui::keyText (gkey::resolve (project(), v)) : juce::String ("SCENE"))); break;
            case BTMode: gkey::setTrackMode (trackNode(), v); break;
            case BFillS: case BFillP: fillProgression (v, listKind == BFillS); break;
            default: break;
        }
        changed();
    }
public:
    // FILL: progression i's chords as keys of the scenes (from the current one on, scenes the project has) or of the
    // current scene's patterns (from the current one on). Returns how many were set.
    int fillProgression (int i, bool scenes)
    {
        if (i < 0 || i >= chords::kNumProgs || app.project == nullptr) return 0;
        const auto& p = chords::kProgs[i];
        const auto proj = project();
        const auto pk = chords::playKey (proj.root, proj.minor, p.minor);
        int n = 0; juce::String names;
        for (int j = 0; j < p.n; ++j)
        {
            const gkey::Key k { chords::pc (pk.root + p.d[j].off), chords::kQ[p.d[j].q].minor };
            const int code = gkey::relCode (proj, k);
            if (scenes)
            {
                const int s = scene() + j;
                if (s >= gkey::kScenes || ! gkey::sceneNode (tree(), s).isValid()) break;
                gkey::setSceneCode (tree(), s, code);
            }
            else
            {
                const int pt = pattern() + j;
                if (pt >= gkey::kPatterns) break;
                gkey::setPatternCode (tree(), scene(), pt, code);
            }
            names << (n ? " " : "") << mkey::standardName (k);
            ++n;
        }
        toast (juce::String (n) + (scenes ? " SCENES: " : " PATTERNS: ") + names);
        logLine ("GLOBAL KEY: " + juce::String (p.name) + " -> " + juce::String (n) + (scenes ? " scenes from " + juce::String (scene() + 1) : " patterns from " + juce::String (pattern() + 1)) + ": " + names);
        changed();
        return n;
    }
private:

    // ---- drawing
    static constexpr uint32_t kLabel = 0xffcbd0dbu, kValue = 0xffffffffu, kDim = 0xff5e6670u;
    void walkButton (emit_fn e, void* c, int b, const juce::String& v, bool lit = false)
    {
        const auto r = rectOf (b);
        const bool en = enabled (b);
        skin_sliced ("p0001_genbtn", "1nrm", r.getX(), r.getY(), r.getWidth(), r.getHeight(), e, c);
        if (lit) skin_sliced ("p0021_indicator", "on", r.getX() + 6, r.getY() + 5, r.getWidth() - 12, 4, e, c);
        text (e, c, v, r.getX() + 6, r.getY() + 27, r.getWidth() - 12, 14, en ? kValue : kDim, 1);
    }
    void label (emit_fn e, void* c, int b, const juce::String& s)
    {
        const auto r = rectOf (b);
        text (e, c, s, r.getX(), r.getY() - 6, r.getWidth(), 12, enabled (b) ? kLabel : kDim);
    }
    void walkBody (emit_fn e, void* c)
    {
        if (app.project == nullptr) return;
        const bool on = gkey::isOn (tree());
        const auto proj = project();
        label (e, c, BOn, "GLOBAL KEY");       walkButton (e, c, BOn, on ? "ON" : "OFF", on);
        label (e, c, BKey, "KEY");             walkButton (e, c, BKey, gkui::keyText (proj));
        label (e, c, BWritten, "WRITTEN IN");  walkButton (e, c, BWritten, gkui::keyText (written()));
        label (e, c, BMode, "DEFAULT MODE");   walkButton (e, c, BMode, gkey::modeName (gkey::projectMode (tree())));
        const juce::String sn = juce::String (scene() + 1).paddedLeft ('0', 2), pn = juce::String (pattern() + 1).paddedLeft ('0', 2);
        auto relText = [&] (int code, const char* none)
        {
            if (code == 0) return juce::String (none);
            const auto k = gkey::resolve (proj, code);
            const auto nm = gkui::numeral (k, proj);
            return gkui::keyText (k) + (nm.isNotEmpty() ? "  " + nm : juce::String());
        };
        label (e, c, BScene, "SCENE " + sn + " KEY");      walkButton (e, c, BScene, relText (sceneCode(), "PROJECT KEY"));
        label (e, c, BPattern, "PATTERN " + pn + " KEY");  walkButton (e, c, BPattern, relText (patternCode(), "SCENE KEY"));
        label (e, c, BFillS, "PROGRESSION");
        walkButton (e, c, BFillS, "FILL SCENES"); walkButton (e, c, BFillP, "FILL PATTERNS");
        // the key that plays now (the engine's)
        const uint32_t now = app.engine.globalKey().now.load();
        const auto nk = (now >> 8 & 1u) ? gkey::unpack ((int) (now & 0xff)) : gkey::patternKey (tree(), scene(), pattern());   // (the engine's, else the tables')
        juce::String st = on && proj.on() ? "PLAYING  " + gkui::keyText (nk) : juce::String ("GLOBAL KEY OFF: NOTES PLAY AS WRITTEN");
        if (on && proj.on()) if (const auto nm = gkui::numeral (nk, proj); nm.isNotEmpty()) st << "  " << nm;
        text (e, c, st, C1, 124 + 3 * 64 + 26, CW, 13, on ? 0xffff7a1au : kDim);
        // TRACK column
        const juce::String tn = juce::String (track() + 1).paddedLeft ('0', 2);
        label (e, c, BFollow, "TRACK " + tn + " FOLLOW KEY");
        const bool f = gkey::follows (trackNode());
        walkButton (e, c, BFollow, f ? "ON" : "OFF", f && on);
        walkButton (e, c, BTMode, modeShort (gkey::trackModeRaw (trackNode())));
        text (e, c, "TRACKS", C2, 246, CW, 12, enabled (BFollow) ? kLabel : kDim);
        {   // [globalkey] the track's own generator (DREAMS, a plug-in's KEY / SCALE params): follows, or keeps its own key
            const int g = gkplug::ownFollows (track());
            if (on && f && gkplug::listening (track())) text (e, c, "LISTENING TO THE PLUG-IN", C2, 182 + 12, CW, 11, 0xffff7a1au);
            if (g >= 0) text (e, c, g ? "ITS GENERATOR FOLLOWS" : "ITS GENERATOR: OWN KEY", C2, 182 + 12, CW, 11, g ? kLabel : 0xffff7a1au);
        }
        const int pm = gkey::projectMode (tree());
        for (int t = 0; t < 16; ++t)
        {
            const auto r = cell (t);
            const auto td = tracks::track (app, t);
            const bool ft = gkey::follows (td);
            const bool sel = t == track();
            box (e, c, r.getX(), r.getY(), r.getWidth(), r.getHeight(), sel ? 0xffffffffu : 0xff3b4046u, ft && on ? 0xff2a1a10u : 0xff111315u);
            text (e, c, juce::String (t + 1), r.getX(), r.getY() + 15, r.getWidth(), 11, ft ? kValue : kDim, 1);
            if (ft) text (e, c, gkey::trackMode (td, pm) == gkey::Transpose ? "T" : "F", r.getX(), r.getY() + 29, r.getWidth(), 10, on ? 0xffff7a1au : kDim, 1);
        }
    }
    void toast (const juce::String& s) { toastText = s; toastUntil = app.nowSec() + 1.8; }
    void walkToast (emit_fn e, void* c)
    {
        if (toastUntil <= 0.0 || app.nowSec() > toastUntil) return;
        const int w = 460, h = 52, x = (SCREEN_W - w) / 2, y = 236;
        box (e, c, x, y, w, h, 0xffff7a1au, 0xf0140d08u);
        text (e, c, toastText, x + 12, y + 33, w - 24, 16, 0xfff3ede7u, 1);
    }
    static void fill (emit_fn e, void* c, int x, int y, int w, int h, uint32_t argb)
    {
        draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; e (c, &o);
    }
    static void box (emit_fn e, void* c, int x, int y, int w, int h, uint32_t edge, uint32_t body)
    {
        fill (e, c, x, y, w, h, edge); fill (e, c, x + 1, y + 1, w - 2, h - 2, body);
    }
    static void text (emit_fn e, void* c, const juce::String& s, int x, int base, int w, int size, uint32_t argb, int align = 0)
    {
        draw_op_t o {}; o.kind = OP_TEXT; o.text = s.toRawUTF8(); o.x = x; o.y = base; o.w = w; o.h = size + 4; o.size = size; o.xscale = 90;
        o.argb = argb; o.align = align; o.ellipsis = 1; o.clip_y = base - size; e (c, &o);
    }
    static void val (knob_view_t& k, const juce::String& v) { k.label = nullptr; std::snprintf (k.value, sizeof k.value, "%s", v.toRawUTF8()); }
};
