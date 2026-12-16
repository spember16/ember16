// HOME: 16 track tiles, the parameter dock (knobs 1-3 VOLUME / PAN / PITCH of the selected track), master meter,
// [bigknob] big encoder = the track walk (stock; BPM: the BPM/QUANTIZE popup). Touch a tile to select its track.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../Sequencer.h"                   // [touch2] a held step's PITCH lock in the dock
#include "../midi/MidiHub.h"             // [tracktypes] MIDI tiles: MIDI CH.n
#include "../MasterKey.h"                 // [masterkey] status-bar key readout
#include "../motion/MotionRec.h"          // [motionrec]
#include "../motion/MotionUi.h"           // [motionrec]
#include "TrackShared.h"                  // [uipolish] A4: tracks::refreshTile for PLUGIN tiles

class HomePage final : public Page
{
public:
    explicit HomePage (AppContext& c) : Page (c) { reload(); }

    // [trackmenu] (re)read the tiles and dock values from the project: MIXER / TRACK SETTING / TRACK MENU edit them
    void reload()
    {
        auto& m = app.model;
        for (int t = 0; t < 16; ++t) { vol[t] = 0; pan[t] = 0; pitch[t] = 0; }
        if (auto* p = app.project)
        {
            for (int t = 0; t < 16; ++t)
            {
                auto& tr = p->tracks[t];
                vol[t] = tr.volume; pan[t] = tr.pan; pitch[t] = tr.pitchCent;
                if (tr.colour >= 0 && tr.colour < 16) m.track[t].color = skin_color (51 + tr.colour);
                auto& tv = m.track[t];                                       // tile: name, badges, trigger icon
                std::snprintf (tv.name, sizeof tv.name, "%s", tr.url.isEmpty() ? "" : tr.file.getFileNameWithoutExtension().toRawUTF8());
                tv.type = tr.mode == "Thru" ? 1 : tr.mode == "Midi" ? 2 : 0;
                if (tv.type == 1) tv.name[0] = 0;                            // [miditracks] stock THRU tile: SOURCE : LINE IN
                if (tv.type == 2 && app.midi != nullptr)                     // [tracktypes] stock tile: "MIDI CH.n"
                {
                    const int ch = app.midi->trackChannel (t);
                    if (ch >= 0) std::snprintf (tv.name, sizeof tv.name, "MIDI CH.%d", ch + 1);
                    else std::snprintf (tv.name, sizeof tv.name, "MIDI CH.OFF");
                }
                tv.ts = vtree::isWave (*p, t) ? 4 : vtree::isGrain (*p, t) ? 3 : tr.stretch == "Resample" ? 1 : tr.stretch == "MT" ? 2 : 0;   // [grain] 3 = GRN, [wave] 4 = WAV
                tv.loop = tr.loop ? 1 : 0;
                tv.gate = tr.trigger == "Gate" ? 1 : 0;
                tv.plugin = 0; tv.name_dim = 0;
                if (ttype::of (tracks::track (app, t)) == ttype::Plugin) tracks::refreshTile (app, t);   // [uipolish] A4: the plug-in's name
            }
        }
        updateDock();
    }

    const char* title() const override { return "HOME"; }
    void enter() override { reload(); lastMeter = 0.0; }
    void midiEdited() override { reload(); repaintAll(); }                 // [midiincc] MIDI IN CC   // [trackmenu] reload; [pads] pad lamps: PadModes

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        mkey::show (app.model, app.project != nullptr ? mkey::read (app.project->tree) : mkey::Key {});   // [masterkey]
        ++plugui::paints();                                              // [plugintype] LOADING was shown
        r.run (g, [this] (emit_fn e, void* c)
        {
            if (pluginTrack())                                           // [plugintype] the dock = the plug-in's knob page
            {
                knob_view_t keep[6];
                std::memcpy (keep, app.model.knob, sizeof keep);
                const auto& k = tracks::hubKnobs();
                const bool ok = k.matches (app, app.model.selected, false) && k.bound != nullptr;
                for (int i = 0; i < 6; ++i) { app.model.knob[i] = ok ? k.knob[i] : knob_view_t {}; app.model.knob[i].label = nullptr; }
                home_walk (&app.model, e, c);
                std::memcpy (app.model.knob, keep, sizeof keep);
                for (int i = 0; i < 6; ++i) if (ok && k.labels[i].isNotEmpty()) dock_text_label (e, c, k.labels[i].toRawUTF8(), i, 0, k.knob[i].dim);
                const auto tab = ok ? k.tab (true)                // none up: the plug-in the track names (what to bring)
                               : tracks::track (app, app.model.selected).getProperty ("sp16xPluginName", "PLUGIN").toString().toUpperCase();
                midi_walk_dock_tab (tab.toRawUTF8(), e, c);
                return;
            }
            home_walk (&app.model, e, c);
            // [touch2] stock: a held step's lock is boxed in the record frame (LS_L_121 3,7), PITCH = knob 3
            static const int CX[3] = { 11, 150, 288 };
            for (int i = 0; i < 3; ++i) if (framed[i]) skin_sliced ("p0631_recordframe", nullptr, CX[i] + 3, 405 + 7, 81, 15, e, c);
            md.walk (e, c);                                              // [motionrec]
        });
    }
    bool motionCell (int cell, int& t, int& d) const override { t = md.t; d = cell >= 0 && cell < 6 ? md.dest[cell] : 0; return d != 0; }   // [motionrec]
    // [mixermotion] a tile's M badge: 30 x 24 around it (right of the name, above the selected corner) = MOTION, first lane
    bool motionMarkAt (int x, int y, int& t, int& d) const override
    {
        for (int i = 0; i < 16; ++i)
        {
            const auto b = tileBounds (i);
            if (app.model.track[i].motion && juce::Rectangle<int> (b.getX() + HOME_TILE_BADGE_X - 9, b.getY() + HOME_TILE_BADGE_Y - 6, 30, 24).contains (x, y))
            { t = i; d = 0; return true; }
        }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (pluginTrack())                                               // [plugintype] the six knobs turn the plug-in's page,
        {                                                                // SHIFT + selector = the next / previous page
            auto& k = tracks::hubKnobs();
            if (! k.matches (app, app.model.selected, false) || k.bound == nullptr) return;
            const bool sh = app.held ("shift");
            bool ch = k.turn (ps, sh);
            if (const int d = ps.enc_delta[6]; d != 0 && sh) { k.setPage (k.page + (d > 0 ? 1 : -1), sh); ch = true; }
            if (ch) { k.read (sh); repaint ({ 0, 391, SCREEN_W, 89 }); }
            return;
        }
        const int t = app.model.selected;
        const bool md = midiTrack();          // [integrate] stock (mt_home_thru_midi.png): a MIDI track's HOME dock is greyed,
                                              // its six knobs edit nothing (the words 0xd / 0xe are CC1 locks there)
        if (int d = md ? 0 : ps.enc_fast[0])
        {
            if (lockStep() >= 0) writeLock (kVolId, juce::jlimit (0, 127, shown (kVolId, vol[t]) + d), "VOLUME");   // [touch2]
            else { vol[t] = juce::jlimit (0, 127, vol[t] + d); knobChanged (0); motionrec::touch (app, t, mod::Volume, (float) vol[t]); }   // [motionrec]
        }
        if (int d = md ? 0 : ps.enc_fast[1])
        {
            if (lockStep() >= 0) writeLock (kPanId, juce::jlimit (-64, 64, shown (kPanId, pan[t]) + d), "PAN");      // [touch2]
            else { pan[t] = juce::jlimit (-64, 64, pan[t] + d); knobChanged (1); motionrec::touch (app, t, mod::Pan, (float) pan[t]); }   // [motionrec]
        }
        if (int d = md ? 0 : ps.enc_delta[2])
        {
            if (lockStep() >= 0) writeLock (0, juce::jlimit (-2400, 2400, (shown (0, pitch[t]) / 100 + d) * 100), "PITCH");   // [touch2]
            else { pitch[t] = juce::jlimit (-2400, 2400, (pitch[t] / 100 + d) * 100); knobChanged (2); motionrec::touch (app, t, mod::Pitch, (float) pitch[t]); }   // [motionrec]
        }
        if (const int d = md ? 0 : ps.enc_delta[3]) timeStretch (t, d);                     // [grain] TIME STRETCH incl. GRAIN
        if (const int d = md ? 0 : ps.enc_delta[4]) setLoopOrTrigger (t, 4, d);              // [fxstock2] stock: LOOP / TRIGGER MODE
        if (const int d = md ? 0 : ps.enc_delta[5]) setLoopOrTrigger (t, 5, d);              // turn on HOME too (emulator)
        // [bigknob] the selector is no BPM knob on HOME (stock, emulator 2026-11-29: BPM stays, the track focus moves);
        // it walks the track tiles (focusList below); BPM: the BPM/QUANTIZE popup
    }

    // walks the 16 tracks in number order 1 -> 16 -> 1 (selectNext wrap), the selected track follows (the tile frame +
    // the dock), SHIFT + turn too; push = that track's TRACK MENU
    bool focusList (focus::List& l) override
    {
        l.pageDraws = true; l.wrap = true; l.shiftWalks = ! pluginTrack();   // [plugintype] SHIFT turns: the plug-in's page
        l.cur = app.model.selected;
        for (int i = 0; i < 16; ++i) { const auto r = tileBounds (i); l.add (r.getX(), r.getY(), r.getWidth(), r.getHeight(), i); }
        return true;
    }
    void focusMoved (int id) override { selectTrack (id); }
    bool focusPush (int) override { app.go (PageId::TrackMenu); return true; }

    bool touch (int x, int y) override
    {
        for (int i = 0; i < 16; ++i)
            if (tileBounds (i).contains (x, y))
            {
                if (i == app.model.selected) { app.go (PageId::TrackMenu); return true; }   // [trackmenu] stock: 2nd tap
                selectTrack (i);
                return true;
            }
        return false;
    }

    void tick() override
    {
        updateMeter();
        plugTick();                                                          // [plugintype]
        if (const int st = lockStep(); st != lastHeld) { lastHeld = st; updateDock(); repaint ({ 0, 391, SCREEN_W, 89 }); }   // [touch2]
        if (md.update (app)) { updateDock(); repaint ({ 0, 391, SCREEN_W, 89 }); }   // [motionrec] marks + values follow
        if (++motionTiles % 20 == 0 && app.seq != nullptr)                   // [motionrec] tile badges (every 0.1 s)
            for (int t = 0; t < 16; ++t)
                if (const int m = app.seq->motionTrackHasLanes (t) ? 1 : 0; m != app.model.track[t].motion)
                { app.model.track[t].motion = m; repaint (tileBounds (t).expanded (2)); }
    }
    motionui::Dock md;                                                   // [motionrec]
    int motionTiles = 0;
    // [plugintype] the selected PLUGIN track's knobs (tracks::hubKnobs, shared with the hub) and the PLUGIN tiles' states
    bool pluginTrack() const { return app.model.track[app.model.selected & 15].plugin != 0; }
    double plugLast = 0.0;
    void plugTick()
    {
        const double now = app.nowSec();
        if (now - plugLast < 0.1) return;
        plugLast = now;
        for (int t = 0; t < 16; ++t)                                         // a scan / pick finishing: the tile's name
            if (app.model.track[t].plugin)
            {
                track_view_t tv = app.model.track[t];
                plugui::tileFill (app, tv, t);
                if (std::strcmp (tv.name, app.model.track[t].name) != 0 || tv.name_dim != app.model.track[t].name_dim)
                { tracks::refreshTile (app, t); repaint (tileBounds (t).expanded (2)); }
            }
        if (! pluginTrack()) return;
        auto& k = tracks::hubKnobs();
        const bool sh = app.held ("shift");
        if (! k.matches (app, app.model.selected, false))
        {
            k.attach (app, app.model.selected, false, sh);
            repaint ({ 0, 391, SCREEN_W, 89 });
            return;
        }
        if (k.poll (sh) | k.read (sh)) repaint ({ 0, 391, SCREEN_W, 89 });
    }

private:
    int vol[16], pan[16], pitch[16];
    // [touch2] a step held on the step keys (not with SHIFT), stock (emulator): VOLUME, PAN and PITCH show that step's
    // locks boxed in the record frame and the knobs write them (track values kept). Ids: PITCH 0 (cents); VOLUME 0xd /
    // SEND AMOUNT with the same values, emulator) - plain ints, played by Voice.h applyStepLocks ([mixtile] note).
    static constexpr int kVolId = 0xd, kPanId = 0xe;
    int lastHeld = -1;
    bool framed[3] {};
    int lockStep() const { return app.seq != nullptr && ! app.held ("shift") ? app.seq->heldStep() : -1; }
    // [midiguides] a MIDI / AS-1 track's words 0xd / 0xe are its CC1 PARAMETER3 / 4 locks: VOLUME / PAN write none there
    bool midiTrack() const { return app.model.track[app.model.selected].type == 2; }
    int shown (int id, int dflt, bool* fr = nullptr) const
    {
        const int st = lockStep();
        if (fr != nullptr) *fr = false;
        if (st >= 0)
            if (const int32_t l = app.seq->stepParam (app.model.selected, st, id); l != seq::kNoLock)
            {
                if (fr != nullptr) *fr = true;
                return (int) l;
            }
        return dflt;
    }
    void writeLock (int id, int v, const char* what)
    {
        const int t = app.model.selected, st = lockStep();
        app.seq->setStepParam (t, st, id, v);
        app.seq->stepKnobTurned();
        logLine ("HOME track " + juce::String (t + 1) + " step " + juce::String (st + 1) + " lock " + what + " " + juce::String (v));
        updateDock();
        repaint ({ 0, 391, SCREEN_W, 89 });
    }
    double lastMeter = 0.0;

    static juce::Rectangle<int> tileBounds (int i) { return { 18 + (i % 4) * 176, 318 - (i / 4) * 70, 170, 64 }; }

    void knobChanged (int k)
    {
        updateDock();
        updateTone();
        repaint (juce::Rectangle<int> (11 + (k == 0 ? 0 : k == 1 ? 139 : 277), 391, 87, 89));
    }

    void selectTrack (int t)
    {
        auto& m = app.model;
        if (t == m.selected) return;
        const int old = m.selected;
        m.selected = t;
        if (pluginTrack()) { tracks::hubKnobs().attach (app, t, false, app.held ("shift")); }   // [plugintype]
        updateDock();
        repaint (tileBounds (old).expanded (2));
        repaint (tileBounds (t).expanded (2));
        repaint ({ 0, 391, SCREEN_W, 89 });                              // dock: header + values
        logLine ("track " + juce::String (t + 1) + " selected");
    }

    void updateDock()
    {
        auto& m = app.model;
        const int t = m.selected;
        const int vo = juce::jlimit (0, 127, shown (kVolId, vol[t], &framed[0]));       // [touch2] the held step's locks
        const int pn = juce::jlimit (-64, 64, shown (kPanId, pan[t], &framed[1]));
        std::snprintf (m.knob[0].value, sizeof m.knob[0].value, "%d", vo);
        m.knob[0].pos = (float) vo / 127.0f;
        if (pn == 0) std::snprintf (m.knob[1].value, sizeof m.knob[1].value, "C");
        else std::snprintf (m.knob[1].value, sizeof m.knob[1].value, "%c%d", pn < 0 ? 'L' : 'R', std::abs (pn));
        m.knob[1].pos = 0.5f + (float) pn / 128.0f;
        const int pc = juce::jlimit (-2400, 2400, shown (0, pitch[t], &framed[2]));
        if (pc == 0) std::snprintf (m.knob[2].value, sizeof m.knob[2].value, "0.0");      // [touch2] stock: "+6.0"
        else std::snprintf (m.knob[2].value, sizeof m.knob[2].value, "%+.1f", pc / 100.0);
        m.knob[2].pos = 0.5f + (float) pc / 4800.0f;
        {   // [motionrec] a playing lane: the value follows it (cyan); the marks (cyan M / red dot) in paint
            md.t = t;
            md.dest[0] = midiTrack() ? 0 : (int) mod::Volume; md.dest[1] = midiTrack() ? 0 : (int) mod::Pan; md.dest[2] = midiTrack() ? 0 : (int) mod::Pitch;
            if (lockStep() >= 0) for (int i = 0; i < 3; ++i) m.knob[i].vcolor = 0;
            else
            {
                md.follow (m.knob[0], 0, [] (float v, knob_view_t& k) { const int x = juce::jlimit (0, 127, (int) std::lround (v)); std::snprintf (k.value, sizeof k.value, "%d", x); k.pos = x / 127.0f; });
                md.follow (m.knob[1], 1, [] (float v, knob_view_t& k) { const int x = juce::jlimit (-64, 64, (int) std::lround (v)); if (x == 0) std::snprintf (k.value, sizeof k.value, "C"); else std::snprintf (k.value, sizeof k.value, "%c%d", x < 0 ? 'L' : 'R', std::abs (x)); k.pos = 0.5f + x / 128.0f; });
                md.follow (m.knob[2], 2, [] (float v, knob_view_t& k) { const int x = juce::jlimit (-2400, 2400, (int) std::lround (v)); if (x == 0) std::snprintf (k.value, sizeof k.value, "0.0"); else std::snprintf (k.value, sizeof k.value, "%+.1f", x / 100.0); k.pos = 0.5f + x / 4800.0f; });
            }
        }
        if (auto* p = app.project)                                       // TIME STRETCH / LOOP / TRIGGER MODE
        {
            const auto& tr = p->tracks[t];
            std::snprintf (m.knob[3].value, sizeof m.knob[3].value, "%s", vtree::isWave (*p, t) ? "WAVE"   // [wave]
                           : vtree::isGrain (*p, t) ? "GRAIN"   // [grain]
                           : tr.stretch == "Resample" ? "RESMPL" : tr.stretch == "MT" ? "M.TMP" : "OFF");   // stock's wording
            m.knob[2].dim = tr.stretch == "Resample";                     // stock greys PITCH in RESMPL
            std::snprintf (m.knob[4].value, sizeof m.knob[4].value, "%s", tr.loop ? "ON" : "OFF");
            std::snprintf (m.knob[5].value, sizeof m.knob[5].value, "%s", tr.trigger == "Gate" ? "GATE" : "OneShot");   // stock's words
        }
        if (pluginTrack())                                               // [plugintype] no VOLUME / PAN / PITCH locks or lanes here
        {
            for (int k = 0; k < 3; ++k) framed[k] = false;
            for (int k = 0; k < 6; ++k) md.dest[k] = 0;
        }
        if (midiTrack())                                                 // [integrate] stock: all six greyed, no lock boxes
            for (int k = 0; k < 6; ++k) { m.knob[k].dim = 1; if (k < 3) framed[k] = false; }
        else for (int k = 0; k < 6; ++k) if (k != 2) m.knob[k].dim = 0;
    }

    void updateTone()                                                    // knob edits go to the project's track
    {
        if (app.project == nullptr) return;
        const int t = app.model.selected;
        auto& tr = app.project->tracks[t];
        tr.volume = vol[t]; tr.pan = pan[t]; tr.pitchCent = pitch[t];
        // [merge] and into the tree (stock int32 values), so SAVE and a later re-read (BROWSE assign, scene) keep them
        vtree::setTrack (*app.project, t, "volume", vol[t]);
        vtree::setTrack (*app.project, t, "pan", pan[t]);
        vtree::set (*app.project, t, "PlaybackData", "pitchCent", pitch[t]);
        app.engine.trackChanged (t);                                     // [voice] the voice snapshot follows the edit
    }

    // [grain] HOME knob 4 TIME STRETCH: OFF -> RESMPL -> M.TMP -> GRAIN (our 1.63 order) -> [wave] WAVE, one step per turn
    // event like 1.63's knob. GRAIN / WAVE park stock's stretchMode at Off (stock opens the project with TIME STRETCH
    // OFF); see vtree::setGrain / setWave. UNVERIFIED: stock's own step rate for this knob.
    void timeStretch (int t, int d)
    {
        auto* p = app.project;
        if (p == nullptr) return;
        auto& tr = p->tracks[t];
        const bool grain = vtree::isGrain (*p, t), wave = vtree::isWave (*p, t);
        const int cur = wave ? 4 : grain ? 3 : tr.stretch == "Resample" ? 1 : tr.stretch == "MT" ? 2 : 0;
        const int top = feat::on (feat::Grain) ? 4 : 2;                   // [package] GRAIN / WAVE hidden: stock's three
        if (cur > top && d > 0) return;                                   // a GRAIN track stays until turned down
        const int nxt = cur > top ? top : juce::jlimit (0, top, cur + (d > 0 ? 1 : -1));
        if (nxt == cur) return;
        static const char* mode[3] = { "Off", "Resample", "MT" };
        if (nxt == 4) vtree::setWave (*p, t, true);                  // (switches GRAIN off)
        else if (nxt == 3) { if (wave) vtree::setWave (*p, t, false); vtree::setGrain (*p, t, true); }
        else
        {
            if (grain) vtree::setGrain (*p, t, false);
            if (wave) vtree::setWave (*p, t, false);
            tr.stretch = mode[nxt];
            vtree::set (*p, t, "PlaybackData", "stretchMode", tr.stretch);
        }
        app.model.track[t].ts = nxt;
        app.engine.trackChanged (t);
        // [merge] M.TMP needs the sample's band split (made at load only for M.TMP tracks): split it in the background
        if (nxt == 2 && app.projects != nullptr) app.projects->splitTrack (t);
        updateDock();
        static const char* shown[5] = { "OFF", "RESMPL", "M.TMP", "GRAIN", "WAVE" };
        logLine ("HOME track " + juce::String (t + 1) + " TIME STRETCH " + shown[nxt]);
        repaint (tileBounds (t).expanded (2));
        repaint (juce::Rectangle<int> (288, 391, 87, 89));                           // PITCH (greyed in RESMPL)
        repaint (juce::Rectangle<int> (426, 391, 87, 89));
    }

    // [fxstock2] HOME knobs 5 / 6 (stock, emulator 2026-11-26): LOOP + = ON, - = OFF; TRIGGER MODE is a two-entry list
    // GATE, OneShot: - = GATE, + = OneShot, every detent (no threshold); a turn past the end does nothing.
    void setLoopOrTrigger (int t, int k, int d)
    {
        auto* p = app.project;
        if (p == nullptr) return;
        auto& tr = p->tracks[t];
        if (k == 4)
        {
            if (tr.loop == (d > 0)) return;
            tr.loop = d > 0;
            vtree::set (*p, t, "PlaybackData", "bLoop", tr.loop);
            app.model.track[t].loop = tr.loop ? 1 : 0;
            logLine ("HOME track " + juce::String (t + 1) + " LOOP " + (tr.loop ? "ON" : "OFF"));
        }
        else
        {
            const juce::String want = d > 0 ? "OneShot" : "Gate";
            if (tr.trigger == want || (want == "OneShot" && tr.trigger.isEmpty())) return;
            tr.trigger = want;
            vtree::setTrack (*p, t, "triggerMode", tr.trigger);
            app.model.track[t].gate = want == "Gate" ? 1 : 0;
            logLine ("HOME track " + juce::String (t + 1) + " TRIGGER MODE " + (want == "Gate" ? "GATE" : "OneShot"));
        }
        app.engine.trackChanged (t);
        updateDock();
        repaint (tileBounds (t).expanded (2));
        repaint ({ 0, 391, SCREEN_W, 89 });
    }

    // Master meter at ~60 frames a second: stock scale, our colour ramp and movement (src/home.c). Only the meter
    // area is repainted, and only when a bar or peak moved by at least half a pixel.
    void updateMeter()
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - lastMeter < 33.0) return;                                        // [unitfix] 30 Hz (was 60: each meter frame repainted HOME)
        const float dt = (float) juce::jmin (0.1, (now - lastMeter) / 1000.0);
        lastMeter = now;
        float pk[2];
        app.engine.takeMeterPeaks (pk[0], pk[1]);
        bool moved = false;
        for (int c = 0; c < 2; ++c)
        {
            const float mdb = pk[c] > 1.0e-6f ? 20000.0f * std::log10 (pk[c]) : -100000.0f;
            const float b0 = app.model.meter[c], p0 = app.model.peak[c];
            meter_step (&app.model.meter[c], &app.model.peak[c], meter_px (mdb), dt);
            if (std::abs (app.model.meter[c] - b0) >= 0.5f || std::abs (app.model.peak[c] - p0) >= 0.5f) moved = true;
        }
        if (moved) repaint (juce::Rectangle<int> (METER_X0, METER_BOTTOM - METER_H - 2, METER_X1 + METER_W - METER_X0, METER_H + 4));
    }
};
