// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// TRACK SETTING (header grid icon): tiles show VELOCITY on/off, CHOKE group, pad COLOR #01..#16; knobs 1-3 edit the
// selected track's VELOCITY / CHOKE / COLOR in the tree (AmpEnvelopeData bVelocityEffective, chokeGroup, colourIndex)
// and the engine snapshot; COLOR recolours the HOME tiles and pad lamps. Touch a tile to select its track.
// Dock cells 4..6 are free for our 1.63 extras: [mod] knob 5 AT DEST OFF / ON (sample tracks follow the AFTERTOUCH
// SETTING page), knob 6 AT MODE CHANNEL / POLY (MIDI tracks: pad pressure out as channel / poly pressure); both in
// LfoData (1.63 atDestination != 0 = ON, atDepth 1 = POLY). [mixout] knob 4 = SEND PRE / POST (SendData sp16SendMode, absent = PRE).
// another tile marks it "SWAP TO" (any tile again moves it); a tap on SWAP TO swaps, a tap on SWAP FROM cancels. The
// selector press does the same on the selected tile (SWAP TO set: swap; none: cancel). No confirm popup. The swap =
// SceneEditor swap of the two tracks in the current scene WITH their sequence (TrackData + steps in every pattern) and
// their MIDI OUT channels (setting 0x11000104 = MidiSettingData > Output channelNo); a scene change cancels it.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "TrackShared.h"
#include "../mod/ModUi.h"                    // [mod]
#include "../mix/MixTree.h"                  // [mixout] knob 4 = FX SEND PRE / POST
#include "../SceneOps.h"                     // [tidy4] track SWAP
#include "../Sequencer.h"
#include "../midi/MidiHub.h"
extern "C" {
#include "../../../src/tracksetting.h"
}

class TrackSettingPage final : public Page
{
public:
    using Page::Page;

    const char* title() const override { return "TRACK SETTING"; }

    void treeEdited() override { if (ts.swap_from < 0) enter(); repaintAll(); }   // [pushpage]
    void enter() override
    {
        tracksetting_model_default (&ts, &app.model);
        for (int t = 0; t < 16; ++t)
        {
            auto td = tracks::track (app, t);
            if (! td.isValid()) continue;
            ts.velocity[t] = (bool) td.getChildWithName ("AmpEnvelopeData").getProperty ("bVelocityEffective", true);
            ts.choke[t] = juce::jlimit (-1, TS_CHOKE_MAX - 1, (int) td.getProperty ("chokeGroup", -1));
            ts.colour[t] = juce::jlimit (0, 15, (int) td.getProperty ("colourIndex", t));
            tracks::refreshTile (app, t);
        }
        tracksetting_update_dock (&ts);
        lastMeter = 0.0;
        ts.swap_from = ts.swap_to = -1;                                  // [tidy4]
        swapScene = app.seq != nullptr ? app.seq->currentScene() : 0;
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        modDock();                                                                   // [mod]
        r.run (g, [this] (emit_fn e, void* c) { tracksetting_walk (&ts, e, c); modui::walkLabels (lab, e, c); });
    }

    bool button (const char* n, bool down) override
    {
        if (down && ! std::strcmp (n, "back")) { app.go (PageId::Home); return true; }
        if (down && ! std::strcmp (n, "selector") && ts.swap_from >= 0)
        {
            if (ts.swap_to == ts.swap_from) cancelSwap(); else commitSwap();
            return true;
        }
        if (down && ! std::strcmp (n, "selector")) { startSwap (app.model.selected); return true; }
        return false;
    }

    bool focusList (focus::List& l) override
    {
        if (ts.swap_from >= 0) return false;
        l.pageDraws = true; l.wrap = true; l.shiftWalks = true;
        l.cur = app.model.selected;
        for (int i = 0; i < 16; ++i) l.add (0, 0, 0, 0, i);           // drawn by the page; push is focusPush
        return true;
    }
    void focusMoved (int id) override { app.model.selected = id; tracksetting_update_dock (&ts); repaintAll(); }
    bool focusPush (int id) override { startSwap (id); return true; }

    void encoders (const panel_state_t& ps) override
    {
        if (const int d = ps.enc_delta[6])                           // [tidy4] selector (stock, emulator): moves SWAP TO
        {                                                            // while swapping ([bigknob] else: the Shell's walk)
            if (ts.swap_from >= 0) { ts.swap_to = ((ts.swap_to + d) % 16 + 16) % 16; repaintAll(); }
            else { app.model.selected = ((app.model.selected + d) % 16 + 16) % 16; tracksetting_update_dock (&ts); repaintAll(); }
            return;
        }
        const int t = app.model.selected;
        auto* p = app.project;
        if (p == nullptr) return;
        auto td = tracks::track (app, t);
        if (! td.isValid()) return;
        if (const int d = ps.enc_delta[0])                           // VELOCITY: right = ON, left = OFF
        {
            const bool on = d > 0;
            if (on != (ts.velocity[t] != 0))
            {
                ts.velocity[t] = on;
                td.getChildWithName ("AmpEnvelopeData").setProperty ("bVelocityEffective", on, nullptr);
                p->tracks[t].velocityEffective = on;
                changed (t, "VELOCITY", on ? "ON" : "OFF");
            }
        }
        if (const int d = ps.enc_delta[1])                           // CHOKE: -- , 1 .. 8 (skin pictures p1201..p1208, p1209 "--")
        {
            const int c = juce::jlimit (-1, TS_CHOKE_MAX - 1, ts.choke[t] + (d > 0 ? 1 : -1));
            if (c != ts.choke[t])
            {
                ts.choke[t] = c;
                td.setProperty ("chokeGroup", c, nullptr);
                p->tracks[t].choke = c;
                changed (t, "CHOKE", c < 0 ? juce::String ("--") : juce::String (c + 1));
            }
        }
        if (const int d = ps.enc_delta[3])                           // [mixout] SEND PRE / POST (1.61-1.63): right = POST
        {
            const bool post = d > 0;
            if (post != mixtree::sendPost (app, t)) { mixtree::setSendPost (app, t, post); changed (t, "SEND", post ? "POST" : "PRE"); }
        }
        for (int k = 4; k < 6; ++k)                                  // [mod] AT DEST OFF/ON, AT MODE CHANNEL/POLY
            if (const int d = ps.enc_delta[k])
            {
                auto lfo = td.getChildWithName ("LfoData");
                const char* prop = k == 4 ? "atDestination" : "atDepth";
                const bool on = d > 0;
                const bool was = k == 4 ? (int) lfo.getProperty (prop, 0) != 0 : (int) lfo.getProperty (prop, 0) == 1;
                if (on != was && lfo.isValid())
                {
                    lfo.setProperty (prop, on ? 1 : 0, nullptr);
                    app.engine.trackChanged (t);
                    changed (t, k == 4 ? "AT DEST" : "AT MODE", k == 4 ? (on ? "ON" : "OFF") : (on ? "POLY" : "CHANNEL"));
                }
            }
        if (const int d = ps.enc_delta[2])                           // COLOR #01 .. #16
        {
            const int c = juce::jlimit (0, 15, ts.colour[t] + (d > 0 ? 1 : -1));
            if (c != ts.colour[t])
            {
                ts.colour[t] = c;
                td.setProperty ("colourIndex", c, nullptr);
                p->tracks[t].colour = c;
                tracks::refreshTile (app, t);
                changed (t, "COLOR", juce::String::formatted ("#%02d", c + 1));
            }
        }
    }

    bool touch (int x, int y) override
    {
        const int t = tracksetting_tile_at (x, y);
        if (t < 0) return false;
        if (ts.swap_from >= 0)
        {
            if (t == ts.swap_from) cancelSwap();
            else if (t == ts.swap_to) commitSwap();
            else { ts.swap_to = t; repaintAll(); logLine ("TRACK SETTING: SWAP TO track " + juce::String (t + 1)); }
            return true;
        }
        if (t == app.model.selected) { startSwap (t); return true; }
        app.model.selected = t;
        tracksetting_update_dock (&ts);
        repaintAll();
        logLine ("track " + juce::String (t + 1) + " selected");
        return true;
    }

    void tick() override
    {
        if (const auto mr = tracks::stepMasterMeter (app, lastMeter); ! mr.isEmpty()) repaint (mr);
        if (app.seq != nullptr && app.seq->currentScene() != swapScene)
        {
            swapScene = app.seq->currentScene();
            if (ts.swap_from >= 0) cancelSwap();
        }
    }

private:
    tracksetting_model_t ts {};
    int swapScene = 0;                                               // [tidy4]
    void startSwap (int t)
    {
        ts.swap_from = ts.swap_to = t;
        repaintAll();
        logLine ("TRACK SETTING: SWAP FROM track " + juce::String (t + 1));
    }
    void cancelSwap()
    {
        ts.swap_from = ts.swap_to = -1;
        repaintAll();
        logLine ("TRACK SETTING: swap cancelled");
    }
    void commitSwap()
    {
        const int a = ts.swap_from, b = ts.swap_to;
        ts.swap_from = ts.swap_to = -1;
        if (app.project == nullptr || app.seq == nullptr || a < 0 || b < 0 || a == b) { repaintAll(); return; }
        const int s = app.seq->currentScene();
        auto root = app.project->tree;
        app.seq->flushToTree();
        sceneops::ensureScene (root, s);
        auto sd = sceneops::scene (root, s);
        auto ta = sd.getChildWithName ("TrackData" + juce::String (a)), tb = sd.getChildWithName ("TrackData" + juce::String (b));
        if (ta.isValid() && tb.isValid())
        {
            const auto ca = ta.createCopy();
            sceneops::copyNode (tb.createCopy(), ta);
            sceneops::copyNode (ca, tb);
            plugnotes::swapRoutes (sd, a, b);                               // [multitrack] NOTES TO / NOTE THRU follow their tracks
        }
        auto out = root.getOrCreateChildWithName ("MidiSettingData", nullptr).getOrCreateChildWithName ("Output", nullptr);
        juce::Array<juce::var> ch;                                           // MIDI OUT channel per track (default n)
        if (auto* arr = out.getProperty ("channelNo").getArray()) ch = *arr;
        while (ch.size() < 16) ch.add (ch.size());
        ch.swap (a, b);
        out.setProperty ("channelNo", juce::var (ch), nullptr);
        app.seq->reloadScene (s);
        app.seq->swapTrackSteps (s, a, b);
        if (app.projects != nullptr) app.projects->reloadScene (s);
        if (app.midi != nullptr) app.midi->loadProject (app.project);
        plugnotes::push (app);                                              // [multitrack] routes + the loop check
        enter();
        repaintAll();
        logLine ("TRACK SETTING: tracks " + juce::String (a + 1) + " and " + juce::String (b + 1) + " swapped (scene "
                 + juce::String (s + 1) + ", with the sequence and MIDI OUT channels)");
    }
    modui::Labels lab;                                               // [mod]
    void modDock()
    {
        lab = {};
        auto lfo = tracks::track (app, app.model.selected).getChildWithName ("LfoData");
        modui::text (ts.knob[4], nullptr, (int) lfo.getProperty ("atDestination", 0) != 0 ? "ON" : "OFF");
        modui::text (ts.knob[5], nullptr, (int) lfo.getProperty ("atDepth", 0) == 1 ? "POLY" : "CHANNEL");
        modui::text (ts.knob[3], nullptr, mixtree::sendPost (app, app.model.selected) ? "POST" : "PRE");   // [mixout]
        lab.set (3, "SEND", modui::kGrey);
        lab.set (4, "AT DEST", modui::kGrey);
        lab.set (5, "AT MODE", modui::kGrey);
    }
    double lastMeter = 0.0;

    void changed (int t, const char* what, const juce::String& v)
    {
        tracksetting_update_dock (&ts);
        repaintAll();
        logLine ("track " + juce::String (t + 1) + " " + what + " " + v);
    }
};
