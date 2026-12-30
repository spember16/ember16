// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// BPM/QUANTIZE popup (src/tmseq.c draws it over HOME): opened by touching the BPM box. TAP = tap tempo (average of
// the last taps, a 2 s pause starts over), touch BPM or SWING to choose what the big encoder edits ([bigknob] BPM 1.0, SHIFT 0.1 as stock; was 0.1, SHIFT
// 0.01, locked while an outside source leads; SWING 0..100 %), NUDGE < / > held = the tempo bends -/+ 5 BPM (60..220)
// until released, like stock's Nudger ([pads], PadCore.h), QUANTIZE OFF..1/8 = the recording grid (ProjectData
// padQuantizeUnit). X / BACK close it.
// [integrate] AUDIO INPUT BPM as stock (BpmDetect.h): the LINE IN tempo (refreshed every 50 ms), "- - -" without one;
// SET takes it as the tempo (60..220) while INTERNAL; dimmed, SET off, under an outside tempo source. The detector runs
// only while this popup is open.
// [bpmkey] MASTER KEY (user 2026-12-14, back from the status-bar KEY item): the KEY box right of SWING; touch it to
// focus, big encoder = Camelot steps, SHIFT + encoder = semitones (from OFF the first detent sets 8B C), selector press
// or A/B = the relative major / minor, OFF = no key. Not under PRO DJ LINK (stock's left column needs the room).
// UNVERIFIED / not built: stock's PRO DJ LINK layout of the left column (MASTER PLAYER SELECT 1-4 + AUTO) - ours keeps
// TAP / AUDIO INPUT BPM there, dimmed; a possible 2 Hz blink of a detected value.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../Sequencer.h"
#include "../BpmDetect.h"                                           // [integrate] AUDIO INPUT BPM
#include "../MasterKey.h"                                           // [bpmkey]
#include "../sync/DjLinkKeyFinder.h"                                // [djkey]
#include "../Features.h"
#include "GlobalKeyPage.h"                                         // [globalkey]
extern "C" {
#include "../../../src/tmseq.h"
}

class BpmQuantizePage final : public Page
{
public:
    using Page::Page;
    bool overlay = false;                                            // [tidy2] Shell: shown over LIVE SAMPLING

    const char* title() const override { return "BPM/QUANTIZE"; }
    void enter() override
    {
        taps = 0; sync();
        if (view.focus == 2 && ! view.key_show) view.focus = 0;           // [bpmkey]
        if (view.ext != 0 && view.focus != 2) view.focus = 1;                               // [integrate] outside tempo source: SWING (stock)
        // [tidy4] else the box focused last time (stock, crawl: SWING tapped, popup closed + reopened = SWING still focused)
        auto& d = abpm::Detector::instance();                                // [integrate] UI thread: built here
        d.setActive (true);
        app.engine.setInputBpm (&d);
    }
    void leave() override { endNudge(); abpm::Detector::instance().setActive (false); }                                   // [pads] never leave a bend behind
    void touchUp() override { endNudge(); }                                          // [pads] Shell: the touch was released

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        sync();
        r.run (g, [this] (emit_fn e, void* c) { bpmq_walk (&view, e, c); });
    }

    bool button (const char* n, bool down) override
    {
        if (down && ! std::strcmp (n, "back")) { app.go (PageId::Home); return true; }
        if (view.focus == 2 && view.key_show && ! std::strcmp (n, "selector"))   // [bpmkey] the relative key
        {
            if (down && key().on()) setKey (mkey::relative (key()));
            return true;
        }
        return false;
    }

    bool touch (int x, int y) override
    {
        auto* sq = app.seq;
        const int h = bpmq_hit (x, y);
        if (h == 20) { app.go (PageId::Home); return true; }
        if (view.ext == 2 && app.feed != nullptr && x >= 97 && x < 293 && y >= 127 && y < 318)
        {
            const int n = y >= 254 ? 0 : 1 + (x >= 196 ? 1 : 0) + (y >= 187 ? 2 : 0);
            if (n == 0 && view.auto_on) { const int d = app.feed->device.load(); if (d >= 1 && d <= 4) app.feed->masterPick.store (d); }   // AUTO off: keep the master
            else if (n == 0 || view.pl_present[n - 1]) app.feed->masterPick.store (n);
            app.settings.masterPlayer = app.feed->masterPick.load();
            if (app.djKey != nullptr) app.djKey->masterPick.store (app.settings.masterPlayer);   // [djkey]
            if (! app.settings.saveOurs()) logLine ("settings not saved");
            logLine ("PRO DJ LINK: MASTER PLAYER " + (app.settings.masterPlayer ? juce::String (app.settings.masterPlayer) : juce::String ("AUTO")));
            repaintAll(); return true;
        }
        if ((h == 1 || h == 2 || (view.ext == 1 && (h == 4 || h == 5 || h == 6)) || (view.ext == 2 && h == 9)) && view.ext != 0) {}   // [integrate] dimmed / absent under an outside source
        else if (h == 1) tap();
        else if (h == 2 || h == 3) { view.focus = h - 2; logLine (h == 2 ? "seq: popup focus BPM" : "seq: popup focus SWING"); }
        else if (h == 16 && view.focus == 2 && feat::on (feat::GlobalKey)) { gkui::open (app, PageId::BpmQuantize); return true; }   // [globalkey] 2nd tap
        else if (h == 16) { view.focus = 2; logLine ("seq: popup focus KEY"); }   // [bpmkey]
        else if (h == 17) { if (key().on()) setKey (mkey::relative (key())); }
        else if (h == 18) setKey ({});
        else if (h == 19 && view.key_link_ok) setLink (! app.settings.keyLink);   // [djkey] KEY SOURCE ([switches])
        else if (h == 4 || h == 6)                                          // [pads] held bend (stock Nudger)
        {
            view.nudge = h == 4 ? -1 : 1;
            app.engine.nudge (view.nudge);
            nudgeFrom = app.nowSec(); nudgeBend = app.engine.runTempo() - app.engine.getTempo();
            logLine (juce::String ("seq: nudge ") + (h == 4 ? "slower" : "faster") + " (tempo " + juce::String (app.engine.runTempo(), 2) + ")");
        }
        else if (h == 7)                                                    // [system] stock Sequencer::setMetronomeMode
        {
            auto& m = app.engine.metronome();
            m.on.store (! m.on.load());
            logLine (m.on.load() ? "metronome on" : "metronome off");
        }
        else if (h >= 10 && h <= 15 && sq != nullptr) sq->setQuantize (h - 10);
        else if (h == 9 && setAvailable())                                  // [integrate] AUDIO INPUT BPM SET
        {
            const double b = view.ain_bpm;
            if (b >= 60.0 && b <= 220.0) { setBpm (b); logLine ("seq: AUDIO INPUT BPM SET " + juce::String (b, 1)); }
        }
        repaintAll();
        return h >= 0;
    }

    // [touch2] TAP (1) and NUDGE (4 / 6) act on the down (stock); BPM / SWING / QUANTIZE / close X are stock buttons
    TouchTarget touchTarget (int x, int y) override
    {
        const int h = bpmq_hit (x, y);
        if (h == 2 || h == 3 || h == 5 || h == 7 || (h == 9 && setAvailable()) || (h >= 10 && h <= 19) || h == 20)
            return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        return {};
    }

    void encoders (const panel_state_t& ps) override
    {
        const int d = ps.enc_delta[6];
        if (d == 0) return;
        if (view.focus == 2 && view.key_show)                              // [bpmkey] MASTER KEY
        {
            const auto k = key();
            if (! k.on()) setKey (mkey::stepCamelot (k, 1));               // OFF: the first detent sets 8B C
            else setKey (app.held ("shift") ? mkey::stepChromatic (k, d) : mkey::stepCamelot (k, d));
            return;
        }
        if (view.focus == 1)
        {
            if (app.seq != nullptr) app.seq->setSwingPercent (app.seq->swingPercent() + d);
        }
        else if (app.model.link_sync != 0) app.flashUntil = app.nowSec() + 0.9;   // tempo from outside: SYNC flashes
        else
        {
            const bool fine = app.held ("shift");
            // [bigknob] stock (emulator sel_BPM_POPUP + probe shots_stock3): SHIFT = 0.1 per detent; plain = whole BPM, a
            // fractional tempo snaps first (120.1 + 1 = 121.0, 121.0 - 1 = 120.0)
            const double b = app.manualBpm;
            setBpm (fine ? b + d * 0.1 : d > 0 ? std::floor (b + 1.0e-6) + d : std::ceil (b - 1.0e-6) + d);
        }
        repaintAll();
    }

    void tick() override
    {
        if (view.tap_lit && app.nowSec() > tapLitUntil) { view.tap_lit = 0; repaintAll(); }
        if (std::round (app.model.bpm * 10) != std::round (view.bpm * 10)) repaintAll();   // tempo moved (sync)
        if (view.ext == 2 && app.nowSec() >= plNext) { plNext = app.nowSec() + 0.25; repaintAll(); }   // [tidy2] players come / go
        if (const double now = app.nowSec(); now >= ainNext)                // [integrate] AUDIO INPUT BPM, 50 ms
        {
            ainNext = now + 0.05;
            const double b = abpm::Detector::instance().detected();
            const int dim = ext() != 0 ? 1 : 0;
            if (std::round (b * 10) != std::round (view.ain_bpm * 10) || dim != view.ain_dim) { view.ain_bpm = b; view.ain_dim = dim; repaintAll(); }
        }
    }

private:
    bpmq_model_t view {};
    double tapTimes[8] {};
    int taps = 0;
    double plNext = 0.0;
    double tapLitUntil = 0.0;
    double nudgeFrom = 0.0, nudgeBend = 0.0;                 // [pads]
    double ainNext = 0.0;                                    // [integrate]
    bool setAvailable() const { return view.ain_bpm > 0.0 && ext() == 0; }
    // [integrate] stock dims by the SYNC SOURCE setting (not only while beats arrive): 1 DIN / USB MIDI (+ ours: Ableton
    // Link), 2 PRO DJ LINK (MASTER PLAYER SELECT column)
    int ext() const
    {
        const auto s = app.settings.sync;
        return s == SyncSource::Internal ? 0 : s == SyncSource::ProDjLink ? 2 : 1;
    }

    void endNudge()
    {
        if (view.nudge == 0) return;
        view.nudge = 0;
        app.engine.nudge (0);
        const double held = app.nowSec() - nudgeFrom;
        // expected phase change against the unbent tempo: bend (BPM) / 60 * seconds beats = * 4 16ths
        logLine ("seq: nudge released after " + juce::String (held, 3) + " s, bend " + juce::String (nudgeBend, 2)
                 + " BPM, expected " + juce::String (nudgeBend / 60.0 * held * 4.0, 3) + " 16ths gained");
        repaintAll();
    }

    void sync()
    {
        view.home = &app.model; view.overlay = overlay ? 1 : 0;
        if (auto* f = app.feed)                                          // [tidy2] MASTER PLAYER SELECT state
        {
            const double now = app.nowSec();
            const int pick = f->masterPick.load(), dev = f->device.load();
            const bool live = now - f->lastBeatSec.load() < f->timeoutSec;
            view.auto_on = pick == 0;
            for (int i = 0; i < 4; ++i)
            {
                view.pl_present[i] = now - f->playerSeen[i].load() < 2.0 ? 1 : 0;
                view.pl_lit[i] = view.pl_present[i] && (pick ? pick == i + 1 : live && dev == i + 1);
            }
        }
        view.ext = ext(); view.ain_dim = view.ext != 0 ? 1 : 0;          // [integrate]
        view.bpm = app.model.bpm;
        view.swing = app.seq != nullptr ? app.seq->swingPercent() : 0;
        view.quantize = app.seq != nullptr ? app.seq->quantize() : 3;
        view.metronome = app.engine.metronome().on.load() ? 1 : 0;           // [system]
        view.key_show = feat::on (feat::MasterKey) ? 1 : 0;                  // [bpmkey]
        view.key_link_ok = feat::on (feat::DjKey) ? 1 : 0;                   // [switches]
        view.key_link = app.settings.keyLink && view.ext == 2 && view.key_link_ok ? 1 : 0;       // [djkey]
        const auto k = key();
        mkey::camelotCode (k, keyCode, sizeof keyCode);
        juce::String name = k.on() ? juce::String (mkey::standardName (k)) : juce::String();
        if (k.on()) name = k.minor ? name.dropLastCharacters (1) + " minor" : name + " major";
        keyName = name.toStdString();
        view.key_code = k.on() ? keyCode : nullptr; view.key_name = keyName.c_str();
    }

    // [bpmkey] MASTER KEY (as MasterKeyPage: stock's SCALE fields, the model's readout, NOTE ECHO SCALE)
    char keyCode[8] {};
    std::string keyName;
    mkey::Key key() const { return app.project != nullptr ? mkey::read (app.project->tree) : mkey::Key {}; }
    // [djkey] KEY SOURCE: PRO DJ LINK follows the master player (DjLinkKeyFinder, applied by the Shell); a key set by
    // hand here switches back to MANUAL
    void setLink (bool on)
    {
        app.settings.keyLink = on;
        if (! app.settings.saveOurs()) logLine ("settings not saved");
        logLine (juce::String ("KEY SOURCE ") + (on ? "PRO DJ LINK" : "MANUAL"));
        if (app.syncChanged) app.syncChanged();
        repaintAll();
    }
    void setKey (mkey::Key k)
    {
        if (app.project == nullptr) return;
        if (app.settings.keyLink && view.ext == 2) setLink (false);
        const int n = mkey::set (app.project->tree, k);
        char code[8]; mkey::camelotCode (k, code, sizeof code);
        logLine (juce::String ("master key ") + (k.on() ? juce::String (code) + " " + mkey::standardName (k) : juce::String ("OFF"))
                 + " (" + juce::String (n) + " track values)");
        mkey::show (app.model, k);
        app.engine.midiFx().setKey (k.root, k.minor);
        repaintAll();
    }

    void setBpm (double b)
    {
        app.editBpm (b);                                                  // [merge] engine + project tree
    }

    void tap()
    {
        const double now = app.nowSec();
        view.tap_lit = 1; tapLitUntil = now + 0.12;
        if (taps > 0 && now - tapTimes[(taps - 1) % 8] > 2.0) taps = 0;
        tapTimes[taps % 8] = now; ++taps;
        if (app.model.link_sync != 0 || taps < 2) return;
        const int n = juce::jmin (taps, 8);
        const double span = tapTimes[(taps - 1) % 8] - tapTimes[(taps - n) % 8];
        if (span <= 0.0) return;
        setBpm (60.0 * (n - 1) / span);
        logLine ("seq: tap tempo " + juce::String (app.manualBpm, 2));
    }
};
