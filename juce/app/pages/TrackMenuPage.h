// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// TRACK MENU hub (stock: tap the already-selected tile on HOME). Header: back icon, TRACK TYPE, BYPASS; the block:
// the track's tile strip, BROWSE, SAMPLING/EDIT, PLAYBACK - AMP ENVELOPE - FX1 - FX2 - (MIXER) - LFO, SEQUENCE.
// A tile tap gives it the focus and opens its page (PLAYBACK / AMP ENVELOPE / FX1 / FX2 / LFO / SEQUENCE / BROWSE /
// SAMPLING-EDIT: other subsystems; a page not built yet leaves the hub with the tile focused). BACK / back icon = HOME.
// Drawing: src/trackmenu.c; touch + tree edits: pages/TrackShared.h (sub-pages reuse both).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "TrackShared.h"
#include "GrainMarks.h"                      // [merge] GRAIN animation over the PLAYBACK thumbnail

class TrackMenuPage final : public Page
{
public:
    using Page::Page;

    const char* title() const override { return "TRACK MENU"; }

    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        app.tm.title_pic = nullptr;
        tracks::refreshTrackMenu (app);
        lastTrack = app.model.selected;
    }
    void leave() override { marks.stop (app); }
    void midiEdited() override { tracks::refreshTrackMenu (app); repaintAll(); }           // [midiincc] MIDI IN CC                                            // [merge] grain marks

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        // [fxanim] a repaint inside the track block (the animated FX icons / LFO trace, 20 a second while playing): the block
        // alone - the header and dock walks are skipped (they draw nothing in there; ~half of the page walk)
        const auto clip = g.getClipBounds();
        if (juce::Rectangle<int> (18, 108, 764, 274).contains (clip))
        {
            r.run (g, [this, clip] (emit_fn e, void* c) {
                draw_op_t o {}; o.kind = OP_FILL; o.x = clip.getX(); o.y = clip.getY(); o.w = clip.getWidth(); o.h = clip.getHeight(); o.argb = 0xff000000u;
                e (c, &o);
                trackmenu_walk_block (&app.tm, e, c); marks.walk (e, c); });
            return;
        }
        ++plugui::paints();                                                                 // [plugintype] LOADING was shown
        r.run (g, [this] (emit_fn e, void* c)
        {
            trackmenu_walk (&app.tm, e, c); marks.walk (e, c);
            if (tracks::plugDock (app.tm)) { auto& k = tracks::hubKnobs(); k.walkDock (e, c, k.tab (true)); }   // [plugintype]
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (! std::strcmp (n, "back")) { app.go (PageId::Home); return true; }
        // [plugintype] SHIFT + selector push on a PLUGIN hub (the walk leaves SHIFT to the page while the plug-in's knobs
        // are in the dock): SELECT PLUGIN, as on the PLUGIN page
        if (! std::strcmp (n, "selector") && app.tm.plugin_track && app.held ("shift"))
        { tracks::popRequest() = { tracks::PopRequest::PluginSelect, PageId::TrackMenu }; app.go (PageId::TrackPop); return true; }
        return false;
    }
    // [plugintype] the plug-in's knobs in the hub's dock (SCREEN / KNOBS focused): the six knobs turn its page, SHIFT +
    // selector = the next / previous page (PluginUi.h Knobs, shared with HOME and the PLUGIN page)
    void encoders (const panel_state_t& ps) override
    {
        if (! tracks::plugDock (app.tm)) return;
        auto& k = tracks::hubKnobs();
        if (! k.matches (app, app.model.selected, false) || k.bound == nullptr) return;
        const bool sh = app.held ("shift");
        bool ch = k.turn (ps, sh);
        if (const int d = ps.enc_delta[6]; d != 0 && sh) { k.setPage (k.page + (d > 0 ? 1 : -1), sh); ch = true; }
        if (ch) plugDirty = true;
    }

    void focusMoved (int id) override { tracks::hubFocusMoved (app, id); if (app.tm.plugin_track) plugDirty = true; }
    bool focusList (focus::List& l) override { return tracks::hubFocusList (app, l); }
    bool touch (int x, int y) override { return tracks::trackMenuTouch (app, x, y); }
    TouchTarget touchTarget (int x, int y) override                                  // [touch2]
    { return buttonIf ([&] (juce::Rectangle<int>& r, float& a, juce::Rectangle<int>& h) { return tracks::trackMenuButton (app, x, y, r, a, h); }); }

    int wlGen = 0;                                                                          // [wavelook]
    void tick() override
    {
        if (app.model.selected != lastTrack) { lastTrack = app.model.selected; tracks::refreshTrackMenu (app); repaintAll(); }
        if (app.project != nullptr)                                                         // [merge] grain marks
        {
            const wm_view_t tv = GrainMarks::thumbView (app.project->tracks[app.model.selected & 15]);   // [grainpower]
            marks.tick (app, [this] (juce::Rectangle<int> r) { repaint (r); }, &tv, 1);
        }
        if (wlGen != wavelook::gen()) { wlGen = wavelook::gen(); tracks::refreshTrackMenu (app); repaint ({ 40, 225, 102, 45 }); }   // [wavelook]
        if (app.tm.kind == 1) thruMeter();                                                  // [integrate]
        if (app.tm.plugin_track) plugTick();                                                // [plugintype]
        if (app.tm.kind >= 2 && app.seq != nullptr)                                         // [freeze] another pattern: its
            if (const bool off = app.seq->patternMfxOff (app.model.selected); off != shownMfxOff)   // MIDI FX OFF rows
            { shownMfxOff = off; mfxui::refreshRows (app); repaint ({ 448, 188, 126, 96 }); }
    }
    bool shownMfxOff = false;                                                               // [freeze]
    // [plugintype] PLUGIN hub: the state (a scan / pick finishing), the LOADING bar, the dock values every 0.1 s
    bool plugDirty = false;
    double plugLast = 0.0;
    int plugAnimTick = 0;
    void plugTick()
    {
        auto& m = app.tm;
        const int t = app.model.selected;
        if (m.plug_state == TM_PLUG_LOADING && ++plugAnimTick % 6 == 0) { m.plug_anim = (m.plug_anim + 1) & 63; repaint ({ 35, 219, 112, 57 }); }
        const double now = app.nowSec();
        if (! plugDirty && now - plugLast < 0.1) return;
        plugLast = now;
        auto& k = tracks::hubKnobs();
        const bool sh = app.held ("shift");
        bool redo = plugui::hubState (app, t, false) != m.plug_state || ! k.matches (app, t, false);
        if (redo) { tracks::refreshTrackMenu (app); repaintAll(); plugDirty = false; return; }
        const bool pg = k.poll (sh);
        if (k.read (sh) || pg || plugDirty)
        {
            plugui::hubFill (app, m, t, &k);
            repaint ({ 175, 219, 112, 57 });                                                // KNOBS picture
            if (tracks::plugDock (m)) repaint ({ 0, 391, SCREEN_W, 89 });
        }
        plugDirty = false;
    }
    // [integrate] THRU input meter: LINE IN peaks (the engine's one pull per block), -60..0 dBFS across the bar, falls
    // ~20 dB/s (stock's scale + fall UNVERIFIED: the emulator has no input)
    void thruMeter()
    {
        if (sp16_offscreen) return;                              // [pushpage]
        float pk[2];
        app.engine.takeInputPeaks (pk[0], pk[1]);
        bool moved = false;
        for (int c = 0; c < 2; ++c)
        {
            const float db = pk[c] > 1.0e-3f ? 20.0f * std::log10 (pk[c]) : -60.0f;
            const float target = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            const float now = juce::jmax (target, app.tm.in_level[c] - 0.011f);
            moved |= std::abs (now - app.tm.in_level[c]) * 238.0f >= 0.5f;
            app.tm.in_level[c] = now;
        }
        if (moved) repaint ({ 100, 119, 242, 16 });
    }

private:
    int lastTrack = -1;
    GrainMarks marks;
};
