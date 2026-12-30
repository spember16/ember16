// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pads] The pad modes and everything the pads show, UI thread. Shell hands it the pad-mode buttons (TRACK, MUTE,
// SLICE, SCALE, MODE, HOLD) and every pad hit / release; it owns the pad lamps, the pad-mode button lamps and the
// mute display (HOME tile header dimmed). Rules and sources: PadCore.h.
//
//  PLAY  (default) a pad plays its track (MIDI track: its note out); muted pads dark, the selected one bright.
//  TRACK same, and the pad also selects its track (stock Trigger strategy with the select flag).
//  MUTE  a pad toggles its track's mute; SHIFT + pad = solo by muting all others (again = unmute all). Muted = dark.
//  SLICE pad k plays slice (SliceData windowOffset + k) of the selected track; a held step gets START / LOOP START /
//        LENGTH locks of that slice (stock ids 1/2/3).
//  SCALE pad k plays the selected track pitched (ScaleSetting scaleType / windowOffset / keyShift); a held step or
//        REC gets the pitch lock (id 0). MIDI track: pad k sends note (ScaleSettingMidi scalePosition + scale step);
//        several held pads = a chord (1.62): a held step or REC stores root + 3 intervals; every held pad stays lit.
//        SCALE held + selector = the pads' OCTAVE ([padoct], PadOctave.h).
//  MODE  cycles the touch-strip mode lamps PITCH / REPEAT / USER1 / USER2 (state only: AppContext::stripMode, the
//        strip itself is the modulation agent's). HOLD toggles AppContext::stripHold.
#pragma once
#include "AppContext.h"
#include "PadCore.h"
#include "Sequencer.h"
#include "Log.h"
#include "pages/TrackShared.h"
#include "midi/MidiHub.h"
#include "LiveQuant.h"                               // [quantfx3] live quantize
#include "SliceGrid.h"                               // [slice1] hand grids for the step locks
#include "Features.h"
#include "MasterKey.h"
#include "chords/ChordBank.h"                       // [chords] SCALE pads play chords (SET SCALE > PADS = CHORDS)
#include "PadOctave.h"                              // [padoct] SCALE held + selector = the pads' octave

class PadModes : private juce::ValueTree::Listener
{
public:
    PadModes (AppContext& c, Sequencer& s) : app (c), seq (s) { seq.onNewStep = [this] (int t, int st) { newStep (t, st); }; }
    ~PadModes() override { watched.removeListener (this); }

    std::function<void (int)> selectTrack;            // Shell: select a track (HOME dock follows)
    std::function<void()> repaintTiles;               // Shell: the HOME tiles changed (mute display)
    std::function<void()> liveSampling;               // [sampling] SHIFT + TRACK: open LIVE SAMPLING
    std::function<void()> pickEnd;                    // [restracks] the shown page's padsPickEnd()
    std::function<bool()> leaveLiveSampling;          // [sampling] TRACK on LIVE SAMPLING: HOME (true = handled)

    std::function<void (const juce::String&)> message;   // [padoct] Shell: a short centre message

    pads::Mode mode() const { return mode_; }

    // [padoct] the selector turned while SCALE is held (Shell, before the focus walk and the page): the octave of what the
    // SCALE pads play. True = ours. The press that began the hold may have switched SCALE off (or OVER 1sec. is about to):
    // used this way it does not, SCALE mode is on after it (as TRACK held + pad does). OVER 1sec. from another mode:
    // nothing until the hold has switched to SCALE, but the page does not get the turn either.
    bool scaleTurn (int d)
    {
        if (! scaleDown || d == 0) return false;
        if (mode_ != pads::Scale && modeBeforeScale != pads::Scale) return true;
        if (holdBtn == pads::BtnScale) holdBtn = -1;
        const int t = app.model.selected & 15;
        if (mode_ != pads::Scale)
        {
            mode_ = pads::Scale;
            if (idxTrack == t) lastScaleIdx[t] = idxBeforeScale;       // (applyModeButton put it on the root)
            modeChanged();
        }
        if (padoct::blocked (app, t).isEmpty())
            if (const int was = padoct::get (app, t), now = juce::jlimit (-padoct::kMax, padoct::kMax, was + d); now != was) padoct::set (app, t, now);
        lampsDirty = true;
        if (message) message (padoct::message (app, t));
        return true;
    }

    // TRACK / MUTE / SLICE / SCALE / MODE / HOLD. Returns true when handled.
    bool button (const char* n, bool down, bool shift)
    {
        int b = -1;
        if (! std::strcmp (n, "track")) b = pads::BtnTrack;
        else if (! std::strcmp (n, "mute")) b = pads::BtnMute;
        else if (! std::strcmp (n, "slice")) b = pads::BtnSlice;
        else if (! std::strcmp (n, "scale")) b = pads::BtnScale;
        if (b >= 0)
        {
            if (down && pickEnd) pickEnd();                               // [restracks] a pad-mode button ends a pad picker
            if (shift && b == pads::BtnTrack) { if (down && liveSampling) liveSampling(); return true; }   // [sampling]
            if (b == pads::BtnTrack && down && leaveLiveSampling && leaveLiveSampling()) return true;      // [sampling] TRACK leaves it
            if (b == pads::BtnTrack)
            {   // [silenttrack] TRACK held + pad = select that track silently, from any mode; a TRACK press used that way
                // leaves the pad mode as it was (the press still switches at once, as stock, and is undone on release)
                if (down) { trackDown = true; trackPadUsed = false; modeBeforeTrack = mode_; }
                else
                {
                    trackDown = false;
                    if (trackPadUsed)
                    {
                        if (holdBtn == b) holdBtn = -1;
                        if (mode_ != modeBeforeTrack) { mode_ = modeBeforeTrack; modeChanged(); }
                        return true;
                    }
                }
            }
            if (b == pads::BtnScale && down)                             // [padoct]
            {
                scaleDown = true; modeBeforeScale = mode_;
                idxTrack = app.model.selected & 15; idxBeforeScale = lastScaleIdx[idxTrack];
            }
            else if (b == pads::BtnScale || down) scaleDown = false;     // let go, or another mode button in between
            if (app.settings.padModeOver1s)
            {   // [pads audit] PAD MODE SELECT RESPONSE = OVER 1sec.: stock starts a 500 ms timer on press and stops it on
                if (down) { holdBtn = b; holdSince = app.nowSec(); }
                else if (holdBtn == b) holdBtn = -1;
                return true;
            }
            if (! down) return true;                     // stock (IMMEDIATELY): release does nothing
            applyModeButton (b);
            return true;
        }
        if (! std::strcmp (n, "mode"))
        {
            if (down) { app.stripMode = (app.stripMode + 1) % 4; lampsDirty = true;
                        app.stripHold = false;
                        static const char* nm[4] = { "PITCH", "REPEAT", "USER1", "USER2" };
                        logLine (juce::String ("pads: strip mode ") + nm[app.stripMode]); }
            return true;
        }
        if (! std::strcmp (n, "hold"))
        {
            if (down) { app.stripHold = ! app.stripHold; lampsDirty = true; logLine (app.stripHold ? "strip: HOLD on" : "strip: HOLD off"); }
            return true;
        }
        return false;
    }

    // A pad went down. pageWantsPads: the shown page takes pads in PLAY mode (e.g. MIXER). noQuant: a touch strip
    // REPEAT hit (already on its own grid: no live quantize on top)
    void padDown (int i, float v, Page* page, bool noQuant = false)
    {
        auto& st = started[i];
        st = {};
        const int sel = app.model.selected;
        if (page != nullptr && app.pickLamps.on) { if (! noQuant) page->pad (i, v); return; }   // [restracks] any pad mode; a REPEAT tap is no toggle
        // [silenttrack] TRACK held + pad (any mode, any page), or TRACK mode with UTILITY > PLAYING > TRACK PAD = SILENT on a page
        // that does not take the pads itself (MIXER / CHORDS keep theirs): select, no sound
        if (trackDown || (mode_ == pads::Track && app.settings.trackPadSilent && ! (page != nullptr && page->wantsPads())))
        {
            if (trackDown) { trackPadUsed = true; if (holdBtn == pads::BtnTrack) holdBtn = -1; }
            if (selectTrack) { if (i != app.model.selected) app.sliceSel[i] = 0; selectTrack (i); }
            lampsDirty = true;
            logLine ("pads: track " + juce::String (i + 1) + " selected (silent)");
            return;
        }
        switch (mode_)
        {
            case pads::Mute:
            {
                const uint32_t m = pads::mutePad (muteMask(), i, app.held ("shift"));
                setMutes (m);
                logLine ("pads: mute pad " + juce::String (i + 1) + " -> mutes 0x" + juce::String::toHexString ((int) m));
                return;
            }
            case pads::Slice: case pads::Scale: case pads::Play: case pads::Track: break;
        }
        if (app.held ("pattern"))
        {   // [pads audit] stock: PATTERN held + pad clears the track's steps (PLAY / TRACK: the pad's track, SLICE /
            // SCALE: the selected track), no sound. MUTE mode is handled above (stock's mute handler ignores it).
            seq.clearTrackSteps (mode_ == pads::Play || mode_ == pads::Track ? i : sel);
            return;
        }
        if (mode_ == pads::Play && page != nullptr && page->wantsPads()) { page->pad (i, v); return; }
        if (app.held ("shift"))
        {
            const int t = mode_ == pads::Play || mode_ == pads::Track ? i : sel;
            app.engine.releasePad (t);
            app.engine.cutPad (t);
            if (app.midi != nullptr && isMidi (t)) app.midi->pad (t, 0.0f, false);     // a MIDI track: its note off
            logLine ("pads: SHIFT+pad " + juce::String (i + 1) + ": no hit, track " + juce::String (t + 1) + " sound stopped");
            return;
        }
        if (mode_ != pads::Slice && mode_ != pads::Scale && page != nullptr && page->wantsPads()) { page->pad (i, v); return; }
        // [quantfx3] LIVE QUANTIZE (stock, LiveQuant.h): while playing the hit goes on the QUANTIZE grid. Sample tracks:
        // the engine holds it to its point (sample-exact); MIDI / AS-1 tracks: held here until the engine passes it.
        if (waits.find (i) >= 0) fireWaiting (waits.find (i), false);                 // the same pad again: the old one now
        lq::Decision d; double pos = 0.0, mono = 0.0;
        const int qt = mode_ == pads::Slice || mode_ == pads::Scale ? sel : i;
        const bool q = ! noQuant && liveDecide (d, pos, mono);
        if (q && d.wait && isMidi (qt))
            if (const int k = waits.add (i, mono + (d.at - pos)); k >= 0) { waitHit[k] = { i, qt, v, d.point, {}, false }; return; }
        if (q) { app.engine.setNextDue (d.wait ? mono + (d.at - pos) : -1.0); seq.setRecPoint (d.point, pos); }
        protectRec (qt, q ? mono + (d.point - pos) : -1.0);
        padPlay (i, v, sel);
        app.engine.setNextDue (-1.0);
        seq.setRecPoint (-1.0, -1.0);
    }

    // [quantfx3] the sounding part of a pad hit (now, or when its live-quantize point comes)
    void padPlay (int i, float v, int sel)
    {
        auto& st = started[i];
        if (mode_ == pads::Slice) { slicePad (i, v, sel); return; }
        if (mode_ == pads::Scale) { scalePad (i, v, sel); return; }
        if (app.midi != nullptr && app.midi->pad (i, v, true))                             // [midi] note (+ chord) out
        {
            st.kind = MidiTrack;
            if (! (lastMutes >> i & 1u)) flash (i, 74, false);       // [pads audit] stock (emu): a MIDI track's pad flashes
        }
        else { app.engine.triggerPad (i, v); st.kind = SampleTrack; }
        st.track = i;
        seq.padHit (i, v);                                                                  // REC
        if (mode_ == pads::Track && selectTrack) { if (i != app.model.selected) app.sliceSel[i] = 0; selectTrack (i); }   // stock: +0x50 = 0
    }

    // [merge] the track pad i plays in the current mode (aftertouch target): PLAY / TRACK = track i (none while the
    // page takes the pads), SLICE / SCALE = the selected track (the strongest held pad drives it), MUTE = none.
    int padTrack (int i, const Page* page) const
    {
        if (page != nullptr && app.pickLamps.on) return -1;               // [restracks]
        switch (mode_)
        {
            case pads::Play: return trackDown ? -1 : page != nullptr && page->wantsPads() ? -1 : i;   // [silenttrack]
            case pads::Track: return trackDown || (app.settings.trackPadSilent && ! (page != nullptr && page->wantsPads())) ? -1 : i;
            case pads::Slice: case pads::Scale: return app.model.selected;
            case pads::Mute: return -1;
        }
        return -1;
    }

    // [atpoly] the MIDI keys the pads hold now, for AT MODE = POLY (mod/AtUi.h): template = mod::PadKeys (no include here)
    template <typename Keys> void padKeys (Keys& o) const
    {
        for (int i = 0; i < 16; ++i)
        {
            const auto& st = started[i];
            o.track[i] = st.track; o.n[i] = 0;
            if (st.kind == MidiNote) { o.k[i][0] = (uint8_t) st.note; o.n[i] = 1; }
            else if (st.kind == MidiChord) for (int j = 0; j < chordNotes[i].n && o.n[i] < 12; ++j) o.k[i][o.n[i]++] = (uint8_t) chordNotes[i].k[j];
        }
    }

    // A pad went up: release what that pad started, whatever the mode is now.
    void padUp (int i)
    {
        if (waits.release (i)) return;                   // [quantfx3] still waiting for its point: sounds there, released at once
        auto& st = started[i];
        if (st.kind == SampleTrack && st.lastOnly)
        {
            if (lastScalePad == i) { app.engine.releasePad (st.track); seq.padRelease (st.track); lastScalePad = -1; }
        }
        else if (st.kind == SampleTrack) { app.engine.releasePad (st.track); seq.padRelease (st.track); }   // [gatehold] REC: HOLD
        else if (st.kind == MidiTrack) { if (app.midi != nullptr) app.midi->pad (st.track, 0.0f, false); }
        else if (st.kind == MidiNote) { sendNote (st.track, st.note, 0); removeHeld (st.track, st.note); }
        else if (st.kind == MidiChord) { endChord (i); lampsDirty = true; }   // [chords]
        st = {};
        padHeldFlash[i] = false;
    }

    // every 5 ms: lamps (only what changed reaches the panel), mute display
    void tick (double now, bool havePanel)
    {
        quantTick();                                     // [quantfx3] waiting live hits (MIDI tracks), MIDI IN routing
        if (holdBtn >= 0 && now - holdSince >= pads::kModeSelectHold) { applyModeButton (holdBtn); holdBtn = -1; }
        const uint32_t hits = app.engine.takeHits();
        for (int t = 0; t < 16; ++t)
            if (hits >> t & 1u) hitTrack (t, now);
        refreshMuteDisplay();
        if (havePanel) lamps (now);
    }

    // the project / scene changed: mutes and the selected track's pad data are re-read on the next tick
    // [optui] counts every change of the open project's tree (and another project): what only reads the tree looks again when it moved
    uint32_t treeChanges() { watchTree(); return treeGen.load(); }
    void projectChanged() { lastMutes = 0xffffffffu; lampsDirty = true; watchTree(); waits.clear(); }

    // [quantfx3] MIDI IN notes routed through the UI thread (MidiHub: while playing with QUANTIZE on, or REC armed): the
    // same live quantize as the pads, then played (sample tracks by the engine at the point, MIDI / AS-1 tracks from
    // Notes 0-15 = a hit on track note+1; 24-72 = a pitched hit (PITCH lock by the track's TIME STRETCH, as the sound);
    // a MIDI / AS-1 track records the note it plays as the step's NOTE (keys landing on one step = a chord, PadCore
    // buildChord). An echo of our own MIDI OUT (InEvent::kOwnEcho) plays but is never recorded.
    void midiIn (const midi::InEvent& e)
    {
        if (e.track > 15) return;
        const int t = e.track, key = 1000 + t * 128 + (e.note & 127);
        if (e.type == midi::InAllOff) { for (auto& w : waits.w) if (w.on && w.key >= 1000 && (w.key - 1000) / 128 == t) w.released = true; return; }
        if (e.type == midi::InNoteOff) { if (! waits.release (key)) midiInOff (e); return; }
        if (e.type != midi::InNoteOn) return;
        if (const int k = waits.find (key); k >= 0) fireWaiting (k, false);
        lq::Decision d; double pos = 0.0, mono = 0.0;
        const bool q = liveDecide (d, pos, mono);
        if (q && d.wait && isMidi (t))
            if (const int k = waits.add (key, mono + (d.at - pos)); k >= 0) { waitHit[k] = { -1, t, 0.0f, d.point, e, true }; return; }
        if (q) { app.engine.setNextDue (d.wait ? mono + (d.at - pos) : -1.0); seq.setRecPoint (d.point, pos); }
        if (! (e.flags & midi::InEvent::kOwnEcho)) protectRec (t, q ? mono + (d.point - pos) : -1.0);
        midiInPlay (e);
        app.engine.setNextDue (-1.0);
        seq.setRecPoint (-1.0, -1.0);
    }

#ifdef SP16_LAMP_VERIFY
    // [opt A5] Mac check (tools/lamps_test.cpp): the pad lamp frame the original code computes now, with no gate and
    // no cache (every value re-read from the tree)
    void referenceFrame (double now, uint32_t want[16]) { computeFrame (now, want, false); }
#endif
    int recomputes = 0;                                  // [opt A5] lamp frames computed (log line)

private:
    // ---- [quantfx3] live quantize ----
    struct WaitHit { int pad = -1, track = -1; float v = 0.0f; double point = -1.0; midi::InEvent e {}; bool midiIn = false; };
    lq::WaitList<48> waits;
    WaitHit waitHit[48];
    struct RecChord { int step = -1; uint8_t notes[16] {}; int n = 0; } recChord[16];   // MIDI IN keys REC'd on one step
    bool liveDecide (lq::Decision& d, double& pos, double& mono) const
    {
        if (! app.engine.isPlaying()) return false;
        const int per = seq.quantPerBeat();
        if (per <= 0) return false;                                          // OFF: at once (REC: exact position)
        app.engine.positions (pos, mono);
        d = lq::decide (pos, per, seq.swingPercent(), seq.patternLength());
        return true;
    }
    // fires waiting entry k; its release (let go before the point) is applied at once unless `releases` collects it
    // (quantTick: every hit due in this tick sounds first, so a chord tapped and let go keeps all its notes)
    void fireWaiting (int k, bool released, std::vector<WaitHit>* releases = nullptr)
    {
        const auto wh = waitHit[k];
        waits.w[k].on = false;
        released = released || waits.w[k].released;
        if (released && releases != nullptr) { releases->push_back (wh); released = false; }
        seq.setRecPoint (wh.point, -1.0);
        if (! wh.midiIn || ! (wh.e.flags & midi::InEvent::kOwnEcho)) protectRec (wh.track, waits.w[k].due);
        if (wh.midiIn) { midiInPlay (wh.e); if (released) { auto off = wh.e; off.type = midi::InNoteOff; midiInOff (off); } }
        else { padPlay (wh.pad, wh.v, app.model.selected); if (released) padUp (wh.pad); }
        seq.setRecPoint (-1.0, -1.0);
    }
    // REC is about to write track t's live hit: that step must not sound again in this pass (the hit is its sound;
    // a track OFFSET or swing could put the new step's time just after it). pointMono < 0 = the position now.
    void protectRec (int t, double pointMono)
    {
        if (! seq.isRecording() || ! app.engine.isPlaying() || t < 0) return;
        if (pointMono < 0.0) { double pos, mono; app.engine.positions (pos, mono); pointMono = mono; }
        if (const int rs = seq.recordStepOf (t); rs >= 0) app.engine.skipStepOnce (t, rs, pointMono);
    }
    void quantTick()
    {
        if (app.midi != nullptr)
        {   // MIDI IN notes come through here while live quantize or REC can act on them ([plugnotes] PLUGIN tracks too:
            // they record note steps as MIDI tracks do)
            auto& cfg = app.midi->link.cfg;
            cfg.uiNoteMask.store (0xffffu);
            cfg.liveRoute.store (app.engine.isPlaying() && (seq.quantPerBeat() > 0 || seq.isRecording()));
        }
        double pos = 0.0, mono = 0.0;
        app.engine.positions (pos, mono);
        const bool playing = app.engine.isPlaying();
        std::vector<WaitHit> rel;
        for (int k = 0; k < 48; ++k)
        {
            if (! waits.w[k].on) continue;
            if (! playing) { waits.w[k].on = false; continue; }                // stock: STOP drops a waiting hit
            if (mono + 1e-9 >= waits.w[k].due || waits.w[k].due > mono + 8.0) fireWaiting (k, false, &rel);   // passed its point (or a jump)
        }
        for (const auto& wh : rel)                                            // then the ones let go before their point end
        {
            if (wh.midiIn) { auto off = wh.e; off.type = midi::InNoteOff; midiInOff (off); }
            else padUp (wh.pad);
        }
    }
    void midiInPlay (const midi::InEvent& e)
    {
        const int t = e.track & 15;
        const float v = juce::jlimit (1, 127, (int) e.velocity) / 127.0f;
        const bool rec = seq.isRecording() && ! (e.flags & midi::InEvent::kOwnEcho);
        if (isMidi (t))
        {   // the note the MIDI-in thread path plays (MidiHub::event): NOTE 1 (+ note - 48 for keys 24..72)
            const int n = inNote (t, e.note);
            if (n < 0 || n > 127) return;
            sendNote (t, (uint8_t) n, (int) e.velocity, true);
            const int rs = rec ? seq.recordStepOf (t) : -1;
            if (rs < 0) return;
            seq.padHit (t, v);                                                // step on (+ OFFSET when QUANTIZE OFF)
            auto& rc = recChord[t];
            if (rc.step != rs) { rc.step = rs; rc.n = 0; }
            if (rc.n < 16) rc.notes[rc.n++] = (uint8_t) n;
            uint8_t all[20]; int na = 0;
            for (int k = 0; k < rc.n; ++k) all[na++] = rc.notes[k];
            if (drumOn (t) && rc.n == 1)                                       // DRUM MAP: keep the drums already there
                if (const int32_t r = seq.noteParam (t, rs, 0); r != seq::kNoLock && r >= 0 && r <= 127 && r != n)
                {
                    all[na++] = (uint8_t) r;
                    for (int k = 1; k <= 3; ++k)
                        if (const int32_t dd = seq.noteParam (t, rs, k); dd != seq::kNoLock && dd != 0 && r + dd >= 0 && r + dd <= 127) all[na++] = (uint8_t) (r + dd);
                }
            uint8_t root; int8_t iv[3];
            if (pads::buildChord (all, na, root, iv) > 0) seq.setStepChord (t, rs, root, iv, (int) e.velocity);
            return;
        }
        int c = 0;
        if (e.note >= 24) c = midi::inPitchCents ((e.note - 48) * 100, scaleOf (t).stretch);
        if (e.note < 16) app.engine.triggerPad (t, v);
        else app.engine.triggerPitched (t, c, v);
        if (! rec) return;
        const int rs = seq.recordStepOf (t);
        if (rs < 0) return;
        seq.padHit (t, v);
        if (c != 0 && seq.stepIsOn (t, rs)) seq.setStepParam (t, rs, 0, scaleOf (t).cents + c);   // as a SCALE pad's REC
    }
    void midiInOff (const midi::InEvent& e)
    {
        const int t = e.track & 15;
        if (isMidi (t))
        {
            const int n = inNote (t, e.note);
            if (n >= 0 && n <= 127) sendNote (t, (uint8_t) n, 0, true);
            return;
        }
        app.engine.releasePad (t);                                            // Gate tracks
        seq.padRelease (t);                                                   // [gatehold] REC: the time held = HOLD
    }

    enum Kind { None = 0, SampleTrack, MidiTrack, MidiNote, MidiChord };   // [chords] MidiChord: chordNotes[pad]
    struct Started { int kind = None, track = -1; uint8_t note = 0; bool lastOnly = false; };

    AppContext& app;
    Sequencer& seq;
    pads::Mode mode_ = pads::Play;
    friend struct UiSweepAccess;                            // [chords] tools/uisweep_test: SCALE pads on a chord track
    int holdBtn = -1; double holdSince = 0.0;               // [pads audit] OVER 1sec. hold in progress
    bool trackDown = false, trackPadUsed = false;           // [silenttrack] TRACK held, a pad used during the hold
    pads::Mode modeBeforeTrack = pads::Play;
    bool scaleDown = false;                                 // [padoct] SCALE held
    pads::Mode modeBeforeScale = pads::Play;
    int idxTrack = -1, idxBeforeScale = 0;
    int lastScalePad = -1;                                  // [pads audit] SCALE / SLICE: only the last pressed pad releases
    Started started[16];
    double flashStart[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    bool flashMutedRow[16] {};
    int flashFrom[16] {};
    bool padHeldFlash[16] {};                              // SLICE: no new flash while the pad stays held (stock)
    uint8_t held[16]; int nHeld = 0, heldTrack = -1;      // SCALE on a MIDI track: notes held now (chord)
    uint8_t padNote[16] {};                                 // SCALE on a MIDI track: note per pad (for lamps; 255 = DRUM MAP off)
    uint32_t lastRgb[16] {}; bool rgbValid = false;
    uint32_t lastMutes = 0xffffffffu;
    int lastModeLamps = -1;
    int lastLiveTrack = -1; bool liveWas = false;                            // [sampling2]
    bool lampsDirty = true;

    // [opt A5] lamp gate: the pad frame is recomputed only when an input changed (signature below), while a hit flash
    // fades (+ one tick after it ends), or when lampsDirty. Tree-derived values (TrackData trackMode, ScaleSetting,
    // ScaleSettingMidi, SliceData, PlaybackData) are covered by a generation bumped by a listener on the project root
    // (any property / child change anywhere in the tree), which also invalidates the selected track's cached reads.
    struct Sig                                        // compared with memcmp: memset before filling, no padding
    {
        const void* project;
        int mode, sel, nHeld, isMidiSel, scene, spare, slot, pick;   // [restracks] pick; [padoct] slot: a voice picked on a screen is no tree change
        uint32_t mutes, treeGen;
        uint32_t color[16];
        uint8_t held[16];
    };
    Sig lastSig {};
    bool sigValid = false, flashWasLive = false;
    juce::ValueTree watched;
    std::atomic<uint32_t> treeGen { 0 };
    void watchTree()
    {
        const auto t = app.project != nullptr ? app.project->tree : juce::ValueTree();
        if (t == watched) return;
        watched.removeListener (this);
        watched = t;
        watched.addListener (this);
        ++treeGen;
    }
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { ++treeGen; }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override { ++treeGen; }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override { ++treeGen; }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override { ++treeGen; }
    void valueTreeParentChanged (juce::ValueTree&) override { ++treeGen; }
    void valueTreeRedirected (juce::ValueTree&) override { ++treeGen; }

    // ---- mutes (TrackData muteSetting of the current scene, as stock / MIXER) ----
    uint32_t muteMask() const
    {
        seq.syncMutes();                                        // [patmute] a pattern hand-over first
        uint32_t m = 0;
        for (int t = 0; t < 16; ++t)
            if ((bool) tracks::track (app, t).getProperty ("muteSetting", false)) m |= 1u << t;
        return m;
    }
    void setMutes (uint32_t m)
    {
        for (int t = 0; t < 16; ++t)
        {
            auto td = tracks::track (app, t);
            if (td.isValid() && (bool) td.getProperty ("muteSetting", false) != (bool) (m >> t & 1u))
                td.setProperty ("muteSetting", (bool) (m >> t & 1u), tracks::undo());
        }
        tracks::pushMuteSolo (app);
        refreshMuteDisplay();
    }
    void refreshMuteDisplay()
    {
        const uint32_t m = app.engine.muteBits();               // what plays (tree -> engine on every change)
        if (m == lastMutes) return;
        lastMutes = m;
        for (int t = 0; t < 16; ++t) app.model.track[t].muted = (m >> t & 1u) ? 1 : 0;
        lampsDirty = true;
        if (repaintTiles) repaintTiles();
    }

    void applyModeButton (int b)
    {
        const auto old = mode_;
        mode_ = pads::pressModeButton (mode_, (pads::ModeButton) b);
        lastScaleIdx[app.model.selected] = 0;
        if (mode_ != old) modeChanged();           // track's scale position to the root (24 / 60 = index of the root)
    }

    // pad mode (mode index +0x4318): SCALE = pitch of the track's last played scale pad (MIDI: that note), SLICE = START /
    // LOOP START / LENGTH of the last played slice. PLAY / TRACK / MUTE: nothing (a plain trigger).
    int lastScaleIdx[16] {};   // [setslice] the last slice per track: app.sliceSel (shared with SET SLICE)
    void newStep (int t, int step)
    {
        if (mode_ == pads::Scale)
        {
            if (isMidi (t))
            {
                const int8_t iv[3] { 0, 0, 0 };
                const int note = midiPadNote (t, lastScaleIdx[t]);         // [midiimport] the DRUM MAP too
                if (note >= 0) seq.setStepChord (t, step, (uint8_t) note, iv, 0);
            }
            else if (isSample (t))
            {
                const auto s = scaleOf (t);
                const int semis = pads::scaleSemitone (s.scale, lastScaleIdx[t], 0, s.key) + 12 * s.oct;   // [padoct]
                if (s.oct == 0 || pads::scaleInRange (s.stretch, semis, s.cents))
                    seq.setStepParam (t, step, 0, s.cents + semis * 100);   // stock: (table + key) * 100 + PITCH
            }
            logLine ("pads: new step " + juce::String (step + 1) + " from the scale position " + juce::String (lastScaleIdx[t]));
        }
        else if (mode_ == pads::Slice && isSample (t))
        {
            const int k = app.sliceSel[t], n = sliceCount (t);
            if (k >= n) return;
            juce::int64 a, b;
            sliceSpan (t, k, n, a, b);                                     // [slice1]
            if (! pads::sliceLockFits (a, b - a)) return;
            seq.setStepParam (t, step, 1, (int32_t) a);
            seq.setStepParam (t, step, 2, (int32_t) a);
            seq.setStepParam (t, step, 3, (int32_t) (b - a));
            logLine ("pads: new step " + juce::String (step + 1) + " slice " + juce::String (k + 1));
        }
    }

    void modeChanged()
    {
        static const char* nm[5] = { "PLAY", "TRACK", "MUTE", "SLICE", "SCALE" };
        logLine (juce::String ("pad mode: ") + nm[mode_]);
        if (app.midi != nullptr) app.midi->link.cfg.scaleMode.store (mode_ == pads::Scale);   // MIDI-in notes pitched
        lampsDirty = true;
    }

    // ---- SLICE ----
    juce::ValueTree trackNode (int t, const char* child) const { return tracks::track (app, t).getChildWithName (child); }
    // slice k of n as the step locks take it: equal parts of the PLAYBACK region (stock); [slice1] a hand grid (SET SLICE
    // ADD / START moves, a moved slice 1): the slice's own frames, as the voice plays it (Voice.h sliceManual; stock
    // with hand slices UNVERIFIED)
    void sliceSpan (int t, int k, int n, juce::int64& a, juce::int64& b) const
    {
        auto pb = trackNode (t, "PlaybackData");
        const juce::int64 s0 = (juce::int64) pb.getProperty ("startSample", 0), len = (juce::int64) pb.getProperty ("lengthSample", 0);
        a = s0 + len * k / n; b = s0 + len * (k + 1) / n;
        if (const auto sd = trackNode (t, "SliceData"); slices::isManual (sd) && app.project != nullptr)
            if (const auto fr = (juce::int64) app.project->tracks[t].audio.getNumSamples(); fr > 0)
                if (const auto g = slices::read (sd, fr); k + 1 < (int) g.size()) { a = g[(size_t) k]; b = g[(size_t) k + 1]; }
    }
    bool isSample (int t) const { return tracks::track (app, t).getProperty ("trackMode", "Sample").toString() == "Sample"; }
    // [plugnotes] a track that plays notes: MIDI / AS-1, and PLUGIN tracks (the same pads / SCALE / chords / MIDI IN path;
    // their notes go to the plug-in)
    bool isMidi (int t) const { return app.midi != nullptr && app.midi->link.tracks[t].playsNotes(); }
    bool isPlug (int t) const { return app.midi != nullptr && app.midi->link.tracks[t].plug.load(); }
    // MIDI IN keys 24..72 on a note track: MIDI / AS-1 = NOTE 1 + key - 48 (stock's rule); [plugnotes] PLUGIN = NOTE 1 +
    // key - 60 (the key as it came at NOTE 1 = 60, what PLUGIN tracks always played)
    int inNote (int t, int key) const { return (int) app.midi->link.tracks[t].note1.load() + (key >= 24 ? key - (isPlug (t) ? 60 : 48) : 0); }
    bool drumOn (int t) const { return (int) trackNode (t, "ScaleSettingMidi").getProperty ("sp16DrumOn", 0) == 1; }   // [midiimport]
    int sliceCount (int t) const { return juce::jlimit (1, 64, (int) trackNode (t, "SliceData").getProperty ("nGrids", 1)); }
    int sliceWindow (int t) const { return juce::jmax (0, (int) trackNode (t, "SliceData").getProperty ("windowOffset", 0)); }

    void slicePad (int i, float v, int t)
    {
        if (! isSample (t) || ! (loadedMask() >> t & 1u)) return;      // stock: dark pads do not play
        const int k = sliceWindow (t) + i, n = sliceCount (t);
        if (k >= n) return;
        app.sliceSel[t] = k;                                               // [pads audit] stock +0x50 ([setslice] shared)
        app.engine.triggerSlice (t, k, v);
        started[i] = { SampleTrack, t, 0, true };
        lastScalePad = i;
        if (! padHeldFlash[i]) flash (i, (lastMutes >> t & 1u) ? 24 : 74, false);   // stock: the slice pad flashes on press
        padHeldFlash[i] = true;
        const int hs = seq.heldStep(), rec = hs >= 0 ? -1 : seq.recordStep();
        if (rec >= 0) seq.padHit (t, v);                                   // REC: the step goes on first
        if (const int step = hs >= 0 ? hs : rec; step >= 0 && (hs >= 0 || seq.stepIsOn (t, step)))
        {   // stock: the held step gets the slice's START / LOOP START / LENGTH (ids 1, 2, 3); ours also on REC
            juce::int64 a, b;
            sliceSpan (t, k, n, a, b);                                     // [slice1]
            if (pads::sliceLockFits (a, b - a))
            {
                seq.setStepParam (t, step, 1, (int32_t) a);
                seq.setStepParam (t, step, 2, (int32_t) a);
                seq.setStepParam (t, step, 3, (int32_t) (b - a));
                logLine ("pads: step " + juce::String (step + 1) + " slice " + juce::String (k + 1));
            }
            else logLine ("pads: slice " + juce::String (k + 1) + " beyond the lock range (8 x 32 s): step lock skipped");
            if (hs >= 0) seq.stepKnobTurned();
        }
    }

    // ---- SCALE ----
    struct ScaleSet { int scale = 0, window = 0, key = 0, stretch = 0, cents = 0, oct = 0; };   // [padoct] oct
    ScaleSet scaleOf (int t) const
    {
        ScaleSet s;
        auto ss = trackNode (t, "ScaleSetting");
        s.scale = pads::scaleIndex (ss.getProperty ("scaleType", "Chromatic").toString().toRawUTF8());
        s.window = (int) ss.getProperty ("windowOffset", 0);
        s.key = (int) ss.getProperty ("keyShift", 0);
        auto pb = trackNode (t, "PlaybackData");
        const auto m = pb.getProperty ("stretchMode", "Off").toString();
        s.stretch = m == "Resample" ? 1 : m == "MT" ? 2 : 0;
        s.cents = (int) pb.getProperty ("pitchCent", 0);
        s.oct = padoct::get (app, t);
        return s;
    }
    // the selected track's tree reads the lamps need, cached per (tree generation, track, project, scene)
    struct SelData
    {
        bool valid = false; uint32_t gen = 0; int track = -1, scene = -1; const void* project = nullptr;
        int slot = -1; bool isSample = false, drum = false; ScaleSet ss {}; int nSl = 0, win = 0; int midiNote[16] {}, midiRoot = 0;   // [midiimport] drum
    };
    SelData selData;

    int midiPadNote (int t, int i) const
    {   // [pads audit] stock: a note map centred on rootNote, scalePosition = scale steps (PadCore midiScaleNote)
        auto ss = trackNode (t, "ScaleSettingMidi");
        if ((int) ss.getProperty ("sp16DrumOn", 0) == 1)                 // [midiimport] DRUM MAP: the pad's own note (-1 off)
        {
            int m[16]; pads::drumParse (ss.getProperty ("sp16DrumMap").toString().toRawUTF8(), m);
            return m[i & 15];
        }
        const int sc = pads::scaleIndex (ss.getProperty ("scaleTypeMidi", "Chromatic").toString().toRawUTF8());
        return pads::midiPadNote (sc, i, (int) ss.getProperty ("scalePosition", 60), (int) ss.getProperty ("rootNote", 60), padoct::get (app, t));   // [padoct] -1 = out of range
    }

    // [padoct] pad i's note at octave 0 before the range check: only its place in the octave counts (root lamps)
    int midiPadRaw (int t, int i) const
    {
        const auto ss = trackNode (t, "ScaleSettingMidi");
        const int sc = pads::scaleIndex (ss.getProperty ("scaleTypeMidi", "Chromatic").toString().toRawUTF8());
        const int pos = (int) ss.getProperty ("scalePosition", 60), root = (int) ss.getProperty ("rootNote", 60);
        return padoct::get (app, t) == 0 ? pads::midiScaleNote (sc, i, pos, root) : pads::midiScaleRaw (sc, i, pos, root);
    }

    // [chords] SET SCALE > PADS = CHORDS (chords::Bank): a SCALE pad plays its chord; one chord at a time (a new pad ends
    // the last one, user 2026-12-14); REC / a held step writes the chord (4 notes: ChordCore reduce)
    chords::Notes chordNotes[16] {};
    int chordTrack[16] {};
    bool chordsOn (int t) { return isMidi (t) && feat::on (feat::Chords) && chords::Bank::padChords (tracks::track (app, t)); }
    chords::Bank& chordBank (int t)
    {
        auto& b = chords::bank (t);
        b.refresh (tracks::track (app, t), app.project != nullptr ? mkey::noteKey (app.project->tree) : mkey::Key {});   // [globalkey] WRITTEN IN
        return b;
    }
    void endChord (int i)
    {
        for (int k = 0; k < chordNotes[i].n; ++k) sendNote (chordTrack[i], chordNotes[i].k[k], 0);
        chordNotes[i] = chords::Notes();
        if (started[i].kind == MidiChord) started[i] = {};
    }
    void chordPad (int i, float v, int t)
    {
        auto& b = chordBank (t);
        if (b.pads[i].empty()) return;
        const int oct = padoct::get (app, t);                               // [padoct]
        if (oct != 0 && chords::Bank::shifted (b.peek (i), oct).n == 0) return;   // all of it out of range: a dark pad
        for (int k = 0; k < 16; ++k) if (chordNotes[k].n > 0) endChord (k);
        const auto n = chords::Bank::shifted (b.notesFor (i), oct);
        const int vel = b.velocity (v);
        for (int k = 0; k < n.n; ++k) sendNote (t, n.k[k], vel);
        chordNotes[i] = n; chordTrack[i] = t; b.playing = i;
        started[i] = { MidiChord, t, 0 };
        lampsDirty = true;
        if (app.repaint) app.repaint ({ 0, 100, SCREEN_W, 291 });           // the CHORDS page tile
        const int step = seq.heldStep() >= 0 ? seq.heldStep() : seq.recordStep();
        if (step < 0) return;
        const auto r = chords::reduce (n, b.pads[i], 4);
        uint8_t root; int8_t iv[3];
        if (pads::buildChord (r.k, r.n, root, iv) > 0)
        {
            seq.setStepChord (t, step, root, iv, seq.heldStep() >= 0 ? 0 : vel);
            if (seq.heldStep() >= 0) seq.stepKnobTurned();
        }
    }

    void scalePad (int i, float v, int t)
    {
        const int vel = juce::jlimit (1, 127, (int) std::lround (v * 127.0f));
        if (chordsOn (t)) { chordPad (i, v, t); return; }                  // [chords]
        if (isMidi (t))
        {
            const int pn = midiPadNote (t, i);
            if (pn < 0) return;                                            // [midiimport] a DRUM MAP pad set to OFF, [padoct] out of range
            const uint8_t note = (uint8_t) pn;
            lastScaleIdx[t] = i;                                           // [pads audit] stock +0x10b4 slot
            if (heldTrack != t) { nHeld = 0; heldTrack = t; }
            if (nHeld < 16) held[nHeld++] = note;
            sendNote (t, note, vel);
            started[i] = { MidiNote, t, note };
            uint8_t root; int8_t iv[3];
            int n = pads::buildChord (held, nHeld, root, iv);
            const int step = seq.heldStep() >= 0 ? seq.heldStep() : seq.recordStep();
            if (n > 0 && step >= 0 && seq.heldStep() < 0 && drumOn (t) && seq.stepIsOn (t, step))
            {   // [midiimport] DRUM MAP + REC overdubs: the step keeps the drums already on it (up to 4 notes, PadCore
                // buildChord: the lowest + the 3 highest); other SCALE maps replace the step's chord (1.62)
                uint8_t all[20]; int na = 0;
                for (int k = 0; k < nHeld && na < 16; ++k) all[na++] = held[k];
                if (const int32_t r = seq.noteParam (t, step, 0); r != seq::kNoLock && r >= 0 && r <= 127)
                {
                    all[na++] = (uint8_t) r;
                    for (int k = 1; k <= 3; ++k)
                        if (const int32_t d = seq.noteParam (t, step, k); d != seq::kNoLock && d != 0 && r + d >= 0 && r + d <= 127) all[na++] = (uint8_t) (r + d);
                }
                n = pads::buildChord (all, na, root, iv);
            }
            if (isPlug (t)) for (auto& x : iv) if (x > 63) x = 0;             // [padoct] keys held over an octave change: a PLUGIN step holds +-63
            if (n > 0 && step >= 0) { seq.setStepChord (t, step, root, iv, seq.heldStep() >= 0 ? 0 : vel); if (seq.heldStep() >= 0) seq.stepKnobTurned(); }
            lampsDirty = true;
            return;
        }
        if (! isSample (t)) return;
        const auto s = scaleOf (t);
        const int semis = pads::scaleSemitone (s.scale, i, s.window, s.key) + 12 * s.oct;   // [padoct]
        if (! pads::scaleInRange (s.stretch, semis, s.cents)) return;
        lastScaleIdx[t] = i + s.window;                                    // [pads audit] stock +0x1028 slot
        app.engine.triggerPitched (t, semis * 100, v);
        started[i] = { SampleTrack, t, 0, true };
        lastScalePad = i;
        flash (i, 74, false);                                             // stock (emu): the scale pad flashes on press
        const int step = seq.heldStep();
        if (step >= 0) { seq.setStepParam (t, step, 0, s.cents + semis * 100); seq.stepKnobTurned(); }
        else if (const int rs = seq.recordStep(); rs >= 0)
        {
            seq.padHit (t, v);
            if (seq.stepIsOn (t, rs)) seq.setStepParam (t, rs, 0, s.cents + semis * 100);
        }
    }

    void sendNote (int t, uint8_t note, int vel, bool fromMidiIn = false)
    {
        if (app.midi == nullptr) return;
        app.midi->liveNote (t, note, vel, fromMidiIn);                      // [midimixer] MIDI FX / MUTE gate / meter tag
    }
    void removeHeld (int t, uint8_t note)
    {
        if (t != heldTrack) return;
        for (int k = 0; k < nHeld; ++k) if (held[k] == note) { held[k] = held[--nHeld]; break; }
        lampsDirty = true;
    }

    // ---- lamps ----
    // [pads audit] stock hit flash: white 74 (or 24), fading one step per 15 ms lamp frame (PadCore flashLevel)
    // the flash starts at the next lamp frame (so its white frame is always sent, as stock's)
    void flash (int pad, int level, bool mutedRow) { flashStart[pad] = -2.0; flashMutedRow[pad] = mutedRow; flashFrom[pad] = level; lampsDirty = true; }
    bool flashing (int pad, double now) const
    {
        return flashStart[pad] == -2.0 || (flashStart[pad] >= 0 && pads::flashLevel (now - flashStart[pad], flashMutedRow[pad], flashFrom[pad]) >= 0);
    }
    void hitTrack (int t, double now)
    {
        (void) now;
        const int sel = app.model.selected;
        switch (mode_)
        {
            case pads::Play: case pads::Track:
                if (! (lastMutes >> t & 1u)) flash (t, 74, false);             // stock: muted tracks do not flash
                break;
            case pads::Mute: { const bool m = lastMutes >> t & 1u; flash (t, m ? 24 : 74, m); break; }
            case pads::Scale:
                if (t == sel && isMidi (t))
                {   // 1.62: a chord step flashes every pad of the chord
                    const uint32_t nn = app.engine.lastMidiNotes (t);
                    for (int i = 0; i < 16; ++i)
                        for (int j = 0; j < 4; ++j)
                            if (const uint8_t n = (uint8_t) (nn >> (8 * j)); n != 0 && n == padNote[i]) flash (i, 74, false);
                }
                break;
            case pads::Slice: break;
        }
    }

    uint32_t loadedMask() const
    {
        uint32_t m = 0;
        for (int t = 0; t < 16; ++t)
            if (app.model.track[t].name[0] != 0 || app.model.track[t].type != 0 || isMidi (t)) m |= 1u << t;
        return m;
    }
    // TrackData colourIndex (-1 = the track's own index), cached per tree generation
    int colIdx[16] {}; uint32_t colGen = 0; const void* colProject = nullptr; int colScene = -2;
    int colourIndex (int t, bool cached)
    {
        const uint32_t g = treeGen.load();
        const int sc = app.project != nullptr ? app.project->scene : -1;
        if (! cached || colGen != g || colProject != app.project || colScene != sc)
        {
            for (int k = 0; k < 16; ++k)
            {
                const int c = (int) tracks::track (app, k).getProperty ("colourIndex", -1);
                colIdx[k] = c >= 0 && c < 16 ? c : k;
            }
            if (cached) { colGen = g; colProject = app.project; colScene = sc; }
        }
        return colIdx[t];
    }

    void lamps (double now)
    {
        // [sampling2] LIVE SAMPLING: the TRACK lamp blinks (stock 240 ms full / off, full first, from the entry)
        const auto& lv = app.liveLamps;
        int liveTrack = -1;
        if (lv.on) { const double t = now - lv.enterAt; liveTrack = t >= 0 && std::fmod (t, 0.48) < 0.24 ? 2 : 0; }
        if (liveTrack != lastLiveTrack) { lastLiveTrack = liveTrack; lastModeLamps = -1; }
        // pad-mode buttons: active full, the others dim (stock dim flag; panel mute_mode_panel.png)
        const int ml = (int) mode_ | app.stripMode << 4 | (app.stripHold ? 1 << 8 : 0);
        if (ml != lastModeLamps)
        {
            lastModeLamps = ml;
            static const int ch[4] = { 0, 1, 2, 3 };                         // TRACK MUTE SLICE SCALE (profile lamp_roles)
            const int act = mode_ == pads::Track ? 0 : mode_ == pads::Mute ? 1 : mode_ == pads::Slice ? 2 : mode_ == pads::Scale ? 3 : -1;
            for (int k = 0; k < 4; ++k) panel_set_mono_level (ch[k], k == act ? 2 : 1);
            static const int strip[4] = { 12, 11, 13, 14 };                   // PITCH REPEAT USER1 USER2
            for (int k = 0; k < 4; ++k) panel_set_mono (strip[k], k == app.stripMode);
            panel_set_mono_level (10, app.stripHold ? 2 : 1);                 // HOLD (UNVERIFIED: stock lamp states)
            if (liveTrack >= 0) panel_set_mono_level (0, liveTrack);          // [sampling2]
        }
        // [opt A5] gate: skip the frame when nothing it depends on changed (the panel already shows it)
        watchTree();                                                          // a tree swapped without projectChanged
        Sig sg;
        std::memset (&sg, 0, sizeof sg);
        sg.mode = (int) mode_; sg.sel = app.model.selected; sg.nHeld = nHeld; sg.mutes = lastMutes;
        sg.isMidiSel = isMidi (sg.sel) ? 1 : 0; sg.treeGen = treeGen.load();
        sg.project = app.project; sg.scene = app.project != nullptr ? app.project->scene : -1;
        sg.slot = mode_ == pads::Scale ? app.engine.playSlot (sg.sel) : 0;     // [padoct] (the octaves themselves: treeGen)
        sg.pick = app.pickLamps.on ? 0x10000 | (int) (app.pickLamps.in & 0xffffu) : 0;   // [restracks]
        for (int i = 0; i < 16; ++i) sg.color[i] = app.model.track[i].color;
        for (int k = 0; k < nHeld && k < 16; ++k) sg.held[k] = held[k];
        bool flashLive = false;
        for (int i = 0; i < 16; ++i) if (flashStart[i] == -2.0) flashStart[i] = now;
        for (int i = 0; i < 16; ++i) flashLive |= flashing (i, now);
        sg.spare = (int) loadedMask();                                       // [pads audit] empty tracks are dark
        const bool same = sigValid && std::memcmp (&sg, &lastSig, sizeof sg) == 0;
        if (same && ! flashLive && ! flashWasLive && ! lampsDirty && rgbValid && ! lv.on && ! liveWas) return;   // [sampling2] live: time-driven
        std::memcpy (&lastSig, &sg, sizeof sg); sigValid = true; flashWasLive = flashLive; liveWas = lv.on;
        uint32_t want[16];
        computeFrame (now, want, true);
        ++recomputes;                            // [opt A5] frames really computed (log)
        for (int i = 0; i < 16; ++i)
            if (! rgbValid || want[i] != lastRgb[i] || lampsDirty)
            {
                lastRgb[i] = want[i];
                panel_set_rgb (16 + i, (int) (want[i] >> 16 & 255), (int) (want[i] >> 8 & 255), (int) (want[i] & 255));
            }
        rgbValid = true; lampsDirty = false;
    }

    // the pad lamp frame (the former lamps() body). cached = the selected track's tree reads come from selData.
    void computeFrame (double now, uint32_t want[16], bool cached)
    {
        const int sel = app.model.selected;
        int col[16];                                                          // [pads audit] colourIndex per track
        for (int i = 0; i < 16; ++i) col[i] = colourIndex (i, cached);
        const uint32_t loaded = loadedMask();
        const auto bright = [&] (int t) { return pads::lampRgb (pads::kLampBright, col[t]); };
        const auto normal = [&] (int t) { return pads::lampRgb (pads::kLampNormal, col[t]); };
        // per-mode base colours
        const bool midiScale = mode_ == pads::Scale && isMidi (sel);
        const bool chordLamps = midiScale && chordsOn (sel);                 // [chords]
        chords::Bank* chordBankLamps = chordLamps ? &chordBank (sel) : nullptr;
        const int chordOct = chordLamps ? padoct::get (app, sel) : 0;        // [padoct]
        ScaleSet ss; bool sampleSel = false; int nSl = 0, win = 0;
        const SelData* sd = cached && (mode_ == pads::Scale || mode_ == pads::Slice) ? &selReads (sel) : nullptr;
        const int midiRoot = midiScale && ! chordLamps ? (sd ? sd->midiRoot : midiPadRaw (sel, 0)) : 0;
        // [pads audit] stock (emu): a THRU track lights SCALE like a sample track and SLICE by its slice count; a MIDI
        // track's SLICE and an empty sample track's SLICE are dark
        const bool thruSel = app.model.track[sel].type == 1 && ! isMidi (sel);
        if (mode_ == pads::Scale && ! midiScale) { sampleSel = (sd ? sd->isSample : isSample (sel)) || thruSel; if (sampleSel) ss = sd ? sd->ss : scaleOf (sel); }
        if (mode_ == pads::Slice && ! isMidi (sel) && (thruSel || ((sd ? sd->isSample : isSample (sel)) && (loaded >> sel & 1u))))
            { nSl = sd ? sd->nSl : sliceCount (sel); win = sd ? sd->win : sliceWindow (sel); }
        for (int i = 0; i < 16; ++i)
        {
            uint32_t c = 0;
            const bool muted = lastMutes >> i & 1u;
            switch (mode_)
            {
                case pads::Play: case pads::Track:
                    c = i == sel ? bright (i) : muted || ! (loaded >> i & 1u) ? 0 : normal (i);   // empty sample track dark
                    break;
                case pads::Mute: c = muted ? 0 : normal (i); break;
                case pads::Slice: c = win + i < nSl ? normal (sel) : 0; break;
                case pads::Scale:
                    if (midiScale && chordLamps)
                    {   // [chords] pads holding a chord lit (the HOME chords bright), empty pads dark, the sounding one white
                        padNote[i] = 255;
                        const auto& ch = chordBankLamps->pads[i];
                        c = ch.empty() ? 0 : chords::role (ch, chordBankLamps->key) == chords::Home ? bright (sel) : normal (sel);
                        if (c != 0 && chordOct != 0 && chords::Bank::shifted (chordBankLamps->peek (i), chordOct).n == 0) c = 0;   // [padoct]
                        if (chordNotes[i].n > 0) c = 0x4a4a4a;
                    }
                    else if (midiScale)
                    {
                        const int pn = sd ? sd->midiNote[i] : midiPadNote (sel, i);
                        padNote[i] = (uint8_t) (pn < 0 ? 255 : pn);
                        if (sd ? sd->drum : drumOn (sel)) c = pn < 0 ? 0 : normal (sel);   // [midiimport] DRUM MAP: mapped pads lit, OFF dark
                        else
                        {
                            const int rel = pn - midiRoot;                  // [padoct] pad 1 may be out of range itself
                            c = pn < 0 ? 0 : rel % 12 == 0 ? bright (sel) : normal (sel);
                        }
                        // 1.62 (user, 2026-11-25): every held pad stays lit white while held, a single one too
                        // (stock instead flashes the pad once on press)
                        for (int k = 0; k < nHeld; ++k) if (held[k] == padNote[i]) c = 0x4a4a4a;
                        if (started[i].kind == MidiNote && started[i].track == sel) c = 0x4a4a4a;   // [padoct] its own note may be an octave away now
                    }
                    else if (sampleSel)
                    {
                        const int semis = pads::scaleSemitone (ss.scale, i, ss.window, ss.key) + 12 * ss.oct;   // [padoct]
                        c = ! pads::scaleInRange (ss.stretch, semis, ss.cents) ? 0 : (semis - ss.key) % 12 == 0 ? bright (sel) : normal (sel);
                    }
                    break;
            }
            if (const auto& lv = app.liveLamps; lv.on)                         // [sampling2] LIVE SAMPLING (stock, emulator)
            {
                const double te = now - lv.enterAt;
                if (te < 0.225) c = 0;                                        // dark, then red 225 / off 225 / red 225 ms
                else if (te < 0.9) c = (int) ((te - 0.225) / 0.225) == 1 ? 0 : pads::lampRgb (pads::kLampNormal, 0);
                else
                {
                    c = lastMutes >> i & 1u || ! (loaded >> i & 1u) ? 0 : normal (i);   // the selection is not bright
                    if (i == lv.rec) c = std::fmod (now - lv.recAt, 0.48) < 0.24 ? normal (i) : 0;
                }
            }
            if (app.pickLamps.on) { want[i] = app.pickLamps.in >> i & 1u ? bright (i) : 0; continue; }   // [restracks]
            if (flashStart[i] >= 0) c = pads::flashOver (c, pads::flashLevel (now - flashStart[i], flashMutedRow[i], flashFrom[i]));
            want[i] = c;
        }
    }
    const SelData& selReads (int t)
    {
        auto& d = selData;
        const uint32_t g = treeGen.load();
        const int sc = app.project != nullptr ? app.project->scene : -1;
        const int slot = app.engine.playSlot (t);                            // [padoct]
        if (d.valid && d.gen == g && d.track == t && d.scene == sc && d.project == app.project && d.slot == slot) return d;
        d.valid = true; d.slot = slot; d.gen = g; d.track = t; d.scene = sc; d.project = app.project;
        d.isSample = isSample (t);
        d.ss = scaleOf (t);
        d.nSl = sliceCount (t); d.win = sliceWindow (t);
        for (int i = 0; i < 16; ++i) d.midiNote[i] = midiPadNote (t, i);
        d.midiRoot = midiPadRaw (t, 0);
        d.drum = drumOn (t);                                             // [midiimport]
        return d;
    }
};
