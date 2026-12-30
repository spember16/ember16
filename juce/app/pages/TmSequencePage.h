// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// TRACK MENU > SEQUENCE (src/tmseq.c draws it). Dock knobs 1-5: OFFSET, RETRIGGER CNT, RETRIGGER SPD, SHIFT, SHIFT AREA
// of the selected track (SequencerData). Holding a step key edits that step's own OFFSET / RETRIGGER CNT / SPD instead
// (the red names are the step-lockable ones; stock step ids 10 / 0xb / 0xc). SHIFT rotates the track's steps one step
// per detent inside SHIFT AREA. BACK / the back button: TRACK MENU (HOME while the hub page is not built).
// [tidy3] the focused SEQUENCE strip tapped again = stock's SEQUENCE full page (PageId::SeqFull, this class with
// full = true; LS_L_630, check2_sequence_full.png): HOME > TRACK MENU > SEQUENCE, step pads + marks of the shown bar,
// FULL / HALF / PARAM (step input type), BAR1..BAR4, CLEAR TRIGGERS (confirm), QUANTIZE; the same dock and knobs.
// BACK / the back icon: the SEQUENCE dock. (MIDI FILE IMPORT moved to UTILITY > SYSTEM > APPS > FILES, user option C.)
#pragma once
#include "../../../src/plat/plat_storage.h"     // [plat] the data / internal / stick paths
#include "../Page.h"
#include "../Log.h"
#include "../Sequencer.h"
#include "TrackShared.h"                     // [merge] the shared TRACK MENU block + touch
#include "SongPages.h"                       // [euclid] songui::List, the MODE drop-down
extern "C" {
#include "../../../src/tmseq.h"
#include "../../../src/pbdetail.h"           // [tidy3] the full page's header
#include "../../../src/project.h"            // [tidy3] popup_t
}

class TmSequencePage final : public Page
{
public:
    TmSequencePage (AppContext& c, bool fullPage = false) : Page (c), full (fullPage) {}

    const char* title() const override { return full ? "TRACK MENU > SEQUENCE full page" : "TRACK MENU > SEQUENCE"; }
    bool popupOpen() const override { return pop.kind != POP_NONE || modeList.open; }
    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        app.tm.title_pic = nullptr;
        pop.kind = POP_NONE;                                  // no popup left over from a page change
        modeList.open = false;                                // [euclid]
        tracks::refreshTrackMenu (app);                       // [merge] thumbnails, FX slots, steps of this track
        lastTrack = app.model.selected;
        lastHeld = -2; refresh();
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        if (full)                                                              // [tidy3]
            r.run (g, [this] (emit_fn e, void* c)
            {
                draw_op_t o {}; o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u; e (c, &o);
                pbdetail_walk_header (&app.model, "p0080_titlesequence", e, c);
                seqfull_walk (&fullView, e, c);
                trackmenu_walk_dock (view.knob, "p0527_headsequence", e, c);
                if (view.step_held) tmseq_walk_locks (app.tm.seq_lock, e, c);
            });
        else r.run (g, [this] (emit_fn e, void* c) { tmseq_walk (&view, e, c); });
        if (eucShown && pop.kind == POP_NONE)                                     // [euclid] the EUCLID knobs
            r.run (g, [] (emit_fn emit, void* c)
            {
                static const char* lb[4] = { "HITS", "STEPS", "ROTATE", "ACCENT" };
                for (int i = 0; i < 4; ++i) dock_text_label (emit, c, lb[i], i, 0, 0);
            });
        if (pop.kind != POP_NONE) r.run (g, [this] (emit_fn e, void* c) { popup_walk (&pop, e, c); });   // [tidy3]
        if (modeList.open) r.run (g, [this] (emit_fn e, void* c) { song_popup_walk (&modeList.pop, e, c); });   // [euclid]
        if (shiftLayer && pop.kind == POP_NONE)                                    // [polylong] SHIFT layer labels
            r.run (g, [this] (emit_fn emit, void* c)
            {
                if (midiProbShown)                                             // [stockgaps] MIDI: knob 3 PROBABILITY (red: per step)
                {
                    dock_text_label (emit, c, "PROBABILITY", 2, 1, 0);             // [uipolish] as the label pictures
                }
                if (plugChShown) dock_text_label (emit, c, "CH", 2, 1, 0);       // [plugnotes] red: a step lock
                static const char* lb[3] = { "RESET", "RATE", "LENGTH" };
                static const int cx[3] = { 426, 564, 702 };
                for (int i = 0; i < 3; ++i) dock_text_label (emit, c, lb[i], cx[i] == 426 ? 3 : cx[i] == 564 ? 4 : 5, 0, 0);   // [uipolish]
            });
        else if (probShown && view.knob[5].label == nullptr && pop.kind == POP_NONE)  // [pads] knob 6 label drawn in code
            r.run (g, [] (emit_fn emit, void* c)
            {
                dock_text_label (emit, c, "PROBABILITY", 5, 1, 0);                 // [uipolish] red = step-lockable, as the pictures
            });
    }

    bool button (const char* n, bool down) override
    {
        if (pop.kind != POP_NONE)                                              // [tidy3] CLEAR TRIGGERS confirm
        {
            if (! down) return ! std::strcmp (n, "selector") || ! std::strcmp (n, "back");
            if (! std::strcmp (n, "back")) { pop.kind = POP_NONE; repaintAll(); return true; }
            if (! std::strcmp (n, "selector")) return true;                  // a destructive confirm takes OK by touch only (as PROJECT)
            return false;
        }
        if (modeList.open)                                                     // [euclid] the MODE drop-down
        {
            if (! down) return ! std::strcmp (n, "selector") || ! std::strcmp (n, "back");
            if (! std::strcmp (n, "back")) { modeList.open = false; repaintAll(); return true; }
            if (! std::strcmp (n, "selector")) { chooseMode(); return true; }
            return false;
        }
        if (down && ! std::strcmp (n, "back")) { if (full) app.go (PageId::TmSequence); else leavePage(); return true; }
        return false;
    }

    bool touch (int x, int y) override
    {
        if (modeList.open) return true;                                        // [euclid] stock lists: rows not touchable
        if (pop.kind != POP_NONE)                                              // [tidy3] CANCEL / OK
        {
            char key[64] = {};
            if (popup_hit (&pop, x, y, key, sizeof key))
            {
                if (juce::String (key) == "bt_2_p0001_genbtn") popOk();
                else if (juce::String (key) == "bt_1_p0001_genbtn") { pop.kind = POP_NONE; repaintAll(); }
            }
            return true;
        }
        if (full && seqfull_hit (x, y) == 0 && juce::Rectangle<int> (18, 108, 764, 193).contains (x, y)
            && (feat::on (feat::Euclid) || (app.seq != nullptr && app.seq->euclidOn (app.model.selected & 15)))) { app.go (PageId::Generate); return true; }   // [generate] the step frame ([switches])
        if (full) { fullTouch (seqfull_hit (x, y)); return true; }             // [tidy3]
        if (! app.tm.bypass_mode && app.tm.focus == TM_SEQUENCE && trackmenu_hit (&app.tm, x, y) == TM_SEQUENCE)
        { app.go (PageId::SeqFull); return true; }                             // [tidy3] stock: SEQUENCE tapped again = full page
        if (juce::Rectangle<int> (96, 38, 72, 46).contains (x, y)) { app.go (PageId::BpmQuantize); return true; }
        return y < 391 && tracks::trackMenuTouch (app, x, y, PageId::TrackMenu);   // [merge] back icon, tiles, TRACK TYPE, BYPASS
    }

    TouchTarget touchTarget (int x, int y) override                                  // [touch2]
    {
        if (modeList.open) return {};                                                // [euclid]
        if (pop.kind != POP_NONE)
            return buttonIf ([&] (juce::Rectangle<int>& r, float&, juce::Rectangle<int>&)
            { char key[64] = {}; if (! popup_hit (&pop, x, y, key, sizeof key) || ! juce::String (key).endsWith ("p0001_genbtn")) return false;
              r = { sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }; return true; });
        if (full)                                                                    // [tidy3] the full page's buttons
        {
            const int b = seqfull_hit (x, y);
            if (b == 0 || (b >= 4 && b <= 7 && b - 4 >= fullView.nbars)) return {};
            return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        }
        if (juce::Rectangle<int> (96, 38, 72, 46).contains (x, y)) return TouchTarget::button ({ 96, 38, 72, 46 });
        if (y >= 391) return {};
        return buttonIf ([&] (juce::Rectangle<int>& r, float& a, juce::Rectangle<int>& h) { return tracks::trackMenuButton (app, x, y, r, a, h); });
    }

    void focusMoved (int id) override { tracks::hubFocusMoved (app, id); }
    // ignored) walks ours: back icon, FULL HALF PARAM, BAR1..4, CLEAR TRIGGERS, QUANTIZE; push = a tap
    bool focusList (focus::List& l) override
    {
        if (pop.kind != POP_NONE || modeList.open) return false;
        if (! full) return tracks::hubFocusList (app, l);
        int b[12][5];                                                         // [euclid] + MODE
        const int n = seqfull_boxes (b, 12);
        for (int i = 0; i < n; ++i) l.add (b[i][0], b[i][1], b[i][2], b[i][3], b[i][4]);
        return true;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (pop.kind != POP_NONE) return;
        if (modeList.open) { if (const int d = ps.enc_delta[6]; d != 0) { modeList.move (d); repaintAll(); } return; }   // [euclid]
        auto* sq = app.seq;
        if (sq == nullptr) return;
        const int t = app.model.selected, step = sq->heldStep();
        bool any = false;
        const bool euc = sq->euclidOn (t) && step < 0 && ! app.held ("shift");   // [euclid] knobs 1-4 = HITS STEPS ROTATE ACCENT
        if (app.held ("shift"))
        {   // [polylong] SHIFT layer: knob 4 = the pattern's phase RESET, 5 = the track's RATE, 6 = its LENGTH (loop from
            // its start; 1 .. the pattern Length). Knobs 1-3 as without SHIFT.
            if (const int d = ps.enc_delta[3]; d != 0) { sq->setPatternReset (sq->patternReset() + (d > 0 ? 1 : -1)); any = true; }
            if (const int d = ps.enc_delta[4]; d != 0) { sq->setTrackRate (t, sq->trackRate (t) + (d > 0 ? 1 : -1)); any = true; }
            if (const int d = ps.enc_fast[5]; d != 0) { sq->setTrackLength (t, sq->trackLength (t) + d); any = true; }
            if (const int d = ps.enc_delta[2]; d != 0 && isPluginTrack (t))
            {   // [plugnotes] PLUGIN: SHIFT + knob 3 = CH. Held step = its CH lock (1..16; below 1 = none: the track's CHANNEL),
                // no step = the track's CHANNEL (as PLUGIN > NOTES > CHANNEL)
                any = true;
                if (step >= 0)
                {
                    const int32_t cur = sq->noteParam (t, step, Sequencer::kNoteCh);
                    const int base = cur == seq::kNoLock ? plugnotes::channelOf (tracks::track (app, t)) : (int) cur;
                    const int v = cur == seq::kNoLock && d < 0 ? base : base + (d > 0 ? 1 : -1);
                    sq->setNoteParam (t, step, Sequencer::kNoteCh, v < 1 ? seq::kNoLock : juce::jlimit (1, 16, v));
                    sq->stepKnobTurned();
                    logLine ("seq: step " + juce::String (step + 1) + " CH " + (v < 1 ? juce::String ("--") : juce::String (juce::jlimit (1, 16, v))));
                }
                else plugnotes::setChannel (app, t, juce::jlimit (1, 16, plugnotes::channelOf (tracks::track (app, t)) + (d > 0 ? 1 : -1)));
            }
            if (const int d = ps.enc_delta[2]; d != 0 && isMidiTrack (t))
            {   // [stockgaps] MIDI / AS-1: SHIFT + knob 3 = PROBABILITY (knob 6 is stock's TRANSPOSE; SHIFT + 6 is LENGTH).
                // Held step = that step, no step = the track default; the same values as on sample tracks (1.61).
                any = true;
                if (step >= 0)
                {
                    const int v = pads::probStepEdit (sq->stepProb (t, step), sq->trackProb (t), d);
                    sq->setStepProb (t, step, v);
                    sq->stepKnobTurned();
                    char b[8]; pads::probName (v, b, 8);
                    logLine ("seq: step " + juce::String (step + 1) + " probability " + juce::String (b) + " (" + juce::String (v) + ")");
                }
                else
                {
                    sq->setTrackProb (t, sq->trackProb (t) + d);
                    char b[8]; pads::probName (sq->trackProb (t), b, 8);
                    logLine ("seq: track " + juce::String (t + 1) + " probability " + juce::String (b));
                }
            }
        }
        for (int k = 0; k < 5; ++k)
        {
            if (k >= 3 && app.held ("shift")) continue;                         // [polylong] the SHIFT layer
            if (k == 2 && app.held ("shift") && (isMidiTrack (t) || isPluginTrack (t))) continue;   // [stockgaps] MIDI: SHIFT + 3 = PROBABILITY ([plugnotes] PLUGIN: CH)
            // [tidy3] OFFSET / RETRIGGER CNT through stock's acceleration (check2 S_k*: 5 quick detents = +9)
            const int d = k < 2 ? ps.enc_fast[k] : ps.enc_delta[k];
            if (d == 0) continue;
            any = true;
            if (euc && k < 4) { sq->euclidKnob (t, k, k == 1 ? d : (d > 0 ? 1 : -1)); continue; }   // [euclid] STEPS accelerates
            if (k == 3) { sq->shiftTrack (t, d > 0 ? 1 : -1); if (step >= 0) sq->stepKnobTurned(); continue; }
            if (k == 4) { sq->setTrackShiftArea (t, sq->trackShiftArea (t) + (d > 0 ? 1 : -1)); continue; }
            if (step >= 0)
            {   // step lock: starts from the shown (track) value
                const int id = k == 0 ? 10 : k == 1 ? 0xb : 0xc;
                int v = sq->stepParam (t, step, id);
                if (v == seq::kNoLock) v = trackValue (k);
                v = k == 2 ? seq::retrigStep (v, d) : clampValue (k, v + d);   // [stockrates]
                sq->setStepParam (t, step, id, v);
                sq->stepKnobTurned();
                logLine ("seq: step " + juce::String (step + 1) + " " + names[k] + " " + juce::String (v));
            }
            else
            {
                auto dd = sq->trackDefaults (t);
                if (k == 0) dd.offset = clampValue (0, dd.offset + d);
                if (k == 1) dd.retrigCount = clampValue (1, dd.retrigCount + d);
                if (k == 2)
                {
                    const int i = seq::retrigStep (speedIndex (dd.retrigSpeed), d);
                    dd.retrigSpeed = seq::makeFraction (seq::kRetrigSpeeds[i].perBeat, seq::kRetrigSpeeds[i].beats);
                }
                sq->setTrackDefaults (t, dd);
                logLine ("seq: track " + juce::String (t + 1) + " " + names[k] + " " + juce::String (trackValue (k)));
            }
        }
        if (const int d = app.held ("shift") ? 0 : ps.enc_delta[5]; d != 0 && isMidiTrack (t))   // [stockgaps] knob 6 on MIDI / AS-1:
        {                                                                    // stock TRANSPOSE (-24..+24, the track's; a held step
            any = true;                                                      // changes the track value too: no step lock in stock)
            auto q = tracks::track (app, t).getOrCreateChildWithName ("SequencerData", nullptr);
            const int v = juce::jlimit (-24, 24, (int) q.getProperty ("transpose", 0) + d);
            q.setProperty ("transpose", v, nullptr);
            if (app.midi != nullptr) app.midi->link.tracks[t].transpose.store ((int8_t) v);
            logLine ("seq: track " + juce::String (t + 1) + " TRANSPOSE " + juce::String (v));
        }
        else if (const int d = app.held ("shift") ? 0 : ps.enc_delta[5]; d != 0)   // [pads] knob 6: PROBABILITY ([polylong] not on the SHIFT layer)
        {   // 1.61/1.63: held step = that step (starts from the shown value; "--" over a track value = ALWAYS),
            // no step = the track default. Sample tracks only.
            if (isSampleTrack (t))
            {
                any = true;
                if (step >= 0)
                {
                    const int v = pads::probStepEdit (sq->stepProb (t, step), sq->trackProb (t), d);
                    sq->setStepProb (t, step, v);
                    sq->stepKnobTurned();
                    char b[8]; pads::probName (v, b, 8);
                    logLine ("seq: step " + juce::String (step + 1) + " probability " + juce::String (b) + " (" + juce::String (v) + ")");
                }
                else
                {
                    sq->setTrackProb (t, sq->trackProb (t) + d);
                    char b[8]; pads::probName (sq->trackProb (t), b, 8);
                    logLine ("seq: track " + juce::String (t + 1) + " probability " + juce::String (b));
                }
            }
        }
        if (any) { tracks::refreshTrackMenu (app); refresh(); }   // [merge] SHIFT moves the strip's steps
    }

    void tick() override
    {
        if (app.model.selected != lastTrack) { lastTrack = app.model.selected; tracks::refreshTrackMenu (app); refresh(); }
        else if (app.held ("shift") != shiftLayer) refresh();                              // [polylong] SHIFT layer on / off
        else if (app.seq != nullptr && app.seq->heldStep() != lastHeld) refresh();
        else if (full && app.seq != nullptr && ++fullTicks % 20 == 0 && fillFull()) repaint ({ 0, 100, 800, 291 });   // [tidy3] step keys / bar / blink, 100 ms
    }

private:
    // ---- [euclid] MODE drop-down and the EUCLID dock ----
    songui::List modeList;
    bool eucShown = false;
    void chooseMode()
    {
        modeList.open = false;
        if (auto* sq = app.seq)
        {
            const int t = app.model.selected & 15, v = modeList.selected();
            if (v == 0) sq->setEuclidOn (t, false);
            else if (! sq->euclidOn (t)) { sq->setEuclidOn (t, true); if (v == 2) sq->setGenSource (t, 1, 0); }
            else sq->setGenSource (t, v - 1, v == 2 ? sq->euclidOf (t).rhythm : -1);
        }
        tracks::refreshTrackMenu (app);
        refresh();
    }
    // ---- [tidy3] the full page ----
    const bool full;
    seqfull_model_t fullView {};
    int fullTicks = 0;
    popup_t pop {};
    std::function<void()> onOk;
    void popOk() { pop.kind = POP_NONE; auto f = std::move (onOk); onOk = nullptr; if (f) f(); repaintAll(); }
    void confirm (const char* title, std::function<void()> ok)
    {
        pop = {}; pop.kind = POP_CONFIRM; pop.title = title; pop.lines[0] = "Are you sure?";
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK"; onOk = std::move (ok);
        repaintAll();
    }
    void fullTouch (int b)
    {
        auto* sq = app.seq;
        if (b == 10) { app.go (PageId::TmSequence); return; }
        if (sq == nullptr || b == 0) return;
        const int t = app.model.selected & 15;
        if (b == 11)                                                           // [euclid] MODE: STANDARD / EUCLID
        {
            modeList.clear();
            modeList.add ("STANDARD", false, 0);
            modeList.add ("EUCLID", false, 1);
            modeList.add ("RHYTHM", false, 2);                               // [generate]
            modeList.show ("SEQUENCER MODE", 176, 3, ! sq->euclidOn (t) ? 0 : 1 + sq->euclidOf (t).source);   // centred on the screen
            repaintAll();
            return;
        }
        if (b >= 1 && b <= 3) sq->setEntryType (t, b - 1);
        else if (b >= 4 && b <= 7) { if (b - 4 < fullView.nbars) sq->showBar (b - 4); else return; }   // [polylong] of the shown group
        else if (b == 8) { confirm ("CLEAR TRIGGERS", [this, t] { if (app.seq) { app.seq->clearTriggers (t); tracks::refreshTrackMenu (app); refresh(); } }); return; }
        else if (b == 9) sq->quantizeTrack (t);
        tracks::refreshTrackMenu (app);
        refresh();
    }
    bool fillFull()
    {
        auto* sq = app.seq;
        if (sq == nullptr) return false;
        const seqfull_model_t was = fullView;
        bool roChanged = false;
        auto& m = fullView;
        const int t = app.model.selected & 15;
        const auto& d = sq->trackDefaults (t);
        m.home = &app.model;
        m.mode = sq->entryTypeOf (t);
        m.euclid = sq->euclidOn (t) ? 1 + sq->euclidOf (t).source : 0;       // [euclid] MODE button ([generate] 2 = RHYTHM)
        m.no_mode = ! feat::on (feat::Euclid) && ! sq->euclidOn (t) ? 1 : 0;   // [switches] off unless this track uses it
        // [polylong] BAR1..4 = the bars of the shown group (SHIFT + BAR key pages the groups)
        const int grp = sq->shownGroup();
        m.nbars = juce::jlimit (1, 4, (sq->patternLength() + 15) / 16 - grp * 4);
        m.bar = juce::jlimit (0, m.nbars - 1, sq->shownBar() - grp * 4);
        const bool own = sq->trackHasLength (t);
        const int la = sq->trackStart (t), le = la + sq->trackLength (t);
        {
            juce::String ro;
            if (sq->patternLength() > 64) ro << "BARS " << (grp * 4 + 1) << "-" << (grp * 4 + m.nbars) << " OF " << (sq->patternLength() + 15) / 16 << "   ";
            if (own || sq->trackRate (t) != seq::kRateDefault) ro << "LOOP " << (la + 1) << "-" << le << " (" << (le - la) << ")  " << seq::kRates[sq->trackRate (t)].name;
            if (sq->patternReset() != 0) ro << "  RESET " << seq::kResets[sq->patternReset()].name;
            roChanged = ro != juce::String (readoutBuf);   // [lengthfix] the model holds a pointer to readoutBuf: a new LOOP
                                                            // text alone (TRACK LENGTH on this page) did not repaint
            std::snprintf (readoutBuf, sizeof readoutBuf, "%s", ro.toRawUTF8());
            m.readout = readoutBuf;
        }
        for (int i = 0; i < 16; ++i)
        {
            const int s = (grp * 4 + m.bar) * 16 + i;
            m.on[i] = sq->stepIsOn (t, s) ? 1 : 0;
            m.out[i] = own && m.on[i] && (s < la || s >= le) ? 1 : 0;
            const int32_t o = sq->stepParam (t, s, 10), c = sq->stepParam (t, s, 0xb), f = sq->stepFlags (t, s);
            m.off[i] = (short) (m.on[i] ? juce::jlimit (-999, 999, o == seq::kNoLock ? d.offset : (int) o) : 0);
            m.retrig[i] = m.on[i] && (c == seq::kNoLock ? d.retrigCount : (int) c) >= 2 ? 1 : 0;
            m.shade[i] = m.on[i] ? (f == 0xb ? 1 : f == 8 ? 2 : 0) : 0;
        }
        const int hs = sq->heldStep();
        m.blink_hide = hs >= 0 && hs / 16 == grp * 4 + m.bar && (juce::Time::getMillisecondCounter() / 300) % 2 == 0 ? hs % 16 : -1;
        return std::memcmp (&was, &m, sizeof m) != 0 || roChanged;
    }

    tmseq_model_t view {};
    bool probShown = false;                                                     // [pads]
    bool midiProbShown = false;                                                 // [stockgaps] SHIFT layer, knob 3
    bool shiftLayer = false;                                                    // [polylong] SHIFT: RESET / RATE / LENGTH
    char readoutBuf[96] {};
    bool isSampleTrack (int t) { return tracks::track (app, t).getProperty ("trackMode", "Sample").toString() == "Sample"; }
    bool isMidiTrack (int t) { return ttype::isMidiFamily (ttype::of (tracks::track (app, t))); }   // [stockgaps] MIDI / AS-1
    bool isPluginTrack (int t) { return ttype::isPluginLike (ttype::of (tracks::track (app, t))); }      // [plugnotes]
    bool plugChShown = false;                                                   // [plugnotes] SHIFT layer, knob 3 = CH
    int lastHeld = -2, lastTrack = -1;
    static constexpr const char* names[5] = { "OFFSET", "RETRIGGER CNT", "RETRIGGER SPD", "SHIFT", "SHIFT AREA" };

    bool left = false;
    void leave() override { left = true; }
    void midiEdited() override { refresh(); repaintAll(); }                                   // [midiincc] MIDI IN CC
    void leavePage() { left = false; app.go (PageId::TrackMenu); if (! left) app.go (PageId::Home); }   // hub, else HOME

    static int clampValue (int k, int v)
    {
        if (k == 0) return juce::jlimit (-seq::kOffsetMax, seq::kOffsetMax, v);
        if (k == 1) return juce::jlimit (1, 8, v);                              // UNVERIFIED: stock range (demos use 1..8)
        return juce::jlimit (0, 8, v);                                          // RETRIGGER SPD table index
    }
    static int speedIndex (int32_t fraction)
    {
        for (int i = 0; i < seq::kRetrigAll; ++i)
            if (seq::makeFraction (seq::kRetrigSpeeds[i].perBeat, seq::kRetrigSpeeds[i].beats) == fraction) return i;
        return 2;
    }
    int trackValue (int k) const
    {
        const auto& d = app.seq->trackDefaults (app.model.selected);
        return k == 0 ? d.offset : k == 1 ? d.retrigCount : speedIndex (d.retrigSpeed);
    }

    void refresh()
    {
        view.home = &app.model;
        view.tm = &app.tm;
        tracks::refreshStrip (app);                                            // [tidy3] the held step's lock marks
        if (full) fillFull();
        static const char* labels[6] = { "p0672_parametername", "p0673_parametername", "p0674_parametername",
                                         "p0675_parametername", "p0676_parametername", nullptr };
        for (int i = 0; i < 6; ++i) { view.knob[i] = {}; view.knob[i].label = labels[i]; }
        midiProbShown = false;                                                 // [stockgaps]
        plugChShown = false;                                                   // [plugnotes]
        auto* sq = app.seq;
        if (sq == nullptr) { repaintAll(); return; }
        const int t = app.model.selected, step = sq->heldStep();
        lastHeld = step;
        view.step_held = step >= 0 ? step + 1 : 0;
        int v[3];
        for (int k = 0; k < 3; ++k)
        {
            v[k] = trackValue (k);
            if (step >= 0)
            {
                const int id = k == 0 ? 10 : k == 1 ? 0xb : 0xc;
                if (const int s = sq->stepParam (t, step, id); s != seq::kNoLock) v[k] = s;
            }
        }
        std::snprintf (view.knob[0].value, sizeof view.knob[0].value, "%d", v[0]);
        view.knob[0].gauge = 2; view.knob[0].pos = 0.5f + (float) v[0] / (2.0f * seq::kOffsetMax);
        std::snprintf (view.knob[1].value, sizeof view.knob[1].value, "%d", v[1]);
        std::snprintf (view.knob[2].value, sizeof view.knob[2].value, "%s", seq::kRetrigSpeeds[juce::jlimit (0, seq::kRetrigAll - 1, v[2])].name);
        std::snprintf (view.knob[3].value, sizeof view.knob[3].value, "< >");
        const int area = sq->trackShiftArea (t);
        if (area < 0) std::snprintf (view.knob[4].value, sizeof view.knob[4].value, "ALL");
        else std::snprintf (view.knob[4].value, sizeof view.knob[4].value, "BAR%d", area + 1);   // UNVERIFIED wording
        view.knob[3].dim = view.knob[4].dim = 0;
        shiftLayer = app.held ("shift");
        eucShown = ! shiftLayer && step < 0 && sq->euclidOn (t);                // [euclid] HITS STEPS ROTATE ACCENT (labels in paint)
        if (eucShown)
        {
            const auto e = sq->euclidOf (t);
            const int vals[4] = { e.hits, sq->trackLength (t), e.rotate, e.accent };
            for (int i = 0; i < 4; ++i)
            {
                view.knob[i].label = nullptr; view.knob[i].gauge = 0; view.knob[i].dim = 0;
                std::snprintf (view.knob[i].value, sizeof view.knob[i].value, "%d", vals[i]);
            }
        }
        if (shiftLayer)
        {   // [polylong] SHIFT layer values (labels drawn in paint)
            for (int i = 3; i < 6; ++i) { view.knob[i].label = nullptr; view.knob[i].gauge = 0; view.knob[i].dim = 0; }
            std::snprintf (view.knob[3].value, sizeof view.knob[3].value, "%s", seq::kResets[sq->patternReset()].name);
            std::snprintf (view.knob[4].value, sizeof view.knob[4].value, "%s", seq::kRates[sq->trackRate (t)].name);
            std::snprintf (view.knob[5].value, sizeof view.knob[5].value, "%d", sq->trackLength (t));
            probShown = false;
            midiProbShown = isMidiTrack (t);                                   // [stockgaps] SHIFT + knob 3 PROBABILITY
            plugChShown = isPluginTrack (t);                                   // [plugnotes] SHIFT + knob 3 CH
            if (plugChShown)
            {
                view.knob[2].label = nullptr; view.knob[2].gauge = 0; view.knob[2].dim = 0;
                const int32_t l = step >= 0 ? sq->noteParam (t, step, Sequencer::kNoteCh) : seq::kNoLock;
                const int ch = l != seq::kNoLock ? (int) l : plugnotes::channelOf (tracks::track (app, t));
                std::snprintf (view.knob[2].value, sizeof view.knob[2].value, "%d", ch);
            }
            if (midiProbShown)
            {
                view.knob[2].label = nullptr; view.knob[2].gauge = 0; view.knob[2].dim = 0;
                const int pv = step >= 0 && sq->stepProb (t, step) != 0 ? sq->stepProb (t, step) : sq->trackProb (t);
                pads::probName (pv, view.knob[2].value, (int) sizeof view.knob[2].value);
            }
            repaintAll();
            return;
        }
        if (isMidiTrack (t))                                                   // [stockgaps] knob 6 TRANSPOSE (stock)
        {
            view.knob[5].label = "p0806_parametername";
            const int v = (int) tracks::track (app, t).getChildWithName ("SequencerData").getProperty ("transpose", 0);
            // stock (emulator 2026-12-01): "+5" / "-6", no gauge, grey label; one detent = 1 (0 shown "0": UNVERIFIED)
            if (v == 0) std::snprintf (view.knob[5].value, sizeof view.knob[5].value, "0");
            else std::snprintf (view.knob[5].value, sizeof view.knob[5].value, "%+d", v);
        }
        probShown = isSampleTrack (t);                                         // [pads] knob 6 PROBABILITY
        if (probShown)
        {   // label: our optional picture /root/data/sp16app_skin/p0835_probtrans.png (1.61's PROB/TRANS label, an
            // edited Pioneer picture, not in the repo), else drawn in code (paint)
            static const bool pic = juce::File (PLAT_DATA_DIR "/sp16app_skin/p0835_probtrans.png").existsAsFile();
            view.knob[5].label = pic ? "../../../../data/sp16app_skin/p0835_probtrans" : nullptr;
            const int pv = step >= 0 && sq->stepProb (t, step) != 0 ? sq->stepProb (t, step) : sq->trackProb (t);
            pads::probName (pv, view.knob[5].value, (int) sizeof view.knob[5].value);
        }
        repaintAll();
    }
};
