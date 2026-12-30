// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [generate] TRACK MENU > SEQUENCE > GENERATE (ours; PageId::Generate). Opened by a tap on the step frame of the
// SEQUENCE full page (the same place DriftOS puts its generator: after the SEQUENCE page). src/tmseq.c gen_walk draws
// it: every generated track as a ring (outer = lowest track), turning with its own loop under a fixed strike line;
// the selected track's settings on the right. The sequencer does the work (Sequencer.h [generate], SeqCore.h).
// Knobs: 1 HITS, 2 STEPS, 3 ROTATE, 4 ACCENT, 5 GHOST, 6 ROLL; SHIFT: 4 RESET (the pattern's), 5 MUTATE (kept, not
// played yet), 6 SEED.
// Buttons: EUCLID / RHYTHM (+ the rhythm drop-down), REPLACE / ADD / MASK (LIVE only), LIVE, WRITE STEPS (confirm).
// [userrhythm] RHYTHM opens the list: SAVE ... AS A RHYTHM (what the track plays now, named on the keyboard), BUILT IN,
// YOUR RHYTHMS (UserRhythms.h); SHIFT + push on one of yours deletes it (confirm).
// A tap on a ring selects its track. ACCENT / GHOST switch the sample track's AMP ENVELOPE VELOCITY on (stock
// setting; steps without a velocity of their own still play full), else they would not be heard.
// [eucsq] SQUEEZE (docs/EUCLID_SQUEEZE.md): the button switches the squeeze on (3 IN 7, TALK) and puts its settings on
// the knobs (1 HITS, 2 STEPS, 3 ROTATE, 4 WALK, 5 AMOUNT, 6 TO); again = back to the hits' settings, it keeps playing.
// HITS 0 = off. The TO box opens the list of destinations.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../Sequencer.h"
#include "../FxAnim.h"
#include "TrackShared.h"
#include "SongPages.h"                       // songui::List (the rhythm drop-down)
#include "SamplingPages.h"                   // smpui::NameKeys (naming a rhythm)
#include "ModPages.h"                        // [eucsq] modpg: a track's destinations and their names
#include "../UserRhythms.h"                 // [userrhythm]
extern "C" {
#include "../../../src/tmseq.h"
#include "../../../src/project.h"
}
#include <numeric>

class GeneratePage final : public Page
{
public:
    explicit GeneratePage (AppContext& c) : Page (c) {}
    const char* title() const override { return "TRACK MENU > SEQUENCE > GENERATE"; }
    bool popupOpen() const override { return list.open || pop.kind != POP_NONE; }
    void enter() override { sqOpen = false; list.open = false; pop.kind = POP_NONE; refresh(); }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        fill();
        r.run (g, [this] (emit_fn e, void* c)
        {
            gen_walk (&m, e, c);
            if (pop.kind != POP_NAME)                                          // the keyboard covers the dock
            {
                trackmenu_walk_dock (knob, "p0527_headsequence", e, c);
                for (int i = 0; i < 6; ++i) if (labels[i]) dock_text_label (e, c, labels[i], i, 0, dimKnob[i]);
            }
            if (list.open) song_popup_walk (&list.pop, e, c);
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (kbd_shift (&pop, n, down)) repaintAll();                          // capitals while SHIFT is held
        if (list.open || pop.kind != POP_NONE)
        {
            if (! down) return ! std::strcmp (n, "selector") || ! std::strcmp (n, "back");
            if (! std::strcmp (n, "back")) { list.open = false; pop.kind = POP_NONE; repaintAll(); return true; }
            if (! std::strcmp (n, "selector"))
            {
                if (list.open) { if (listTo) chooseTo(); else if (app.held ("shift")) askDelete(); else chooseRhythm(); }
                else if (pop.kind == POP_NAME && popup_button_enabled (&pop, 2)) popOk();
                return true;
            }
            return false;
        }
        if (down && ! std::strcmp (n, "back")) { app.go (PageId::SeqFull); return true; }
        return false;
    }

    bool touch (int x, int y) override
    {
        if (list.open) return true;                                     // stock lists: rows are not touchable
        if (pop.kind != POP_NONE)
        {
            char key[64] = {};
            if (popup_hit (&pop, x, y, key, sizeof key))
            {
                const juce::String k (key);
                if (k == "bt_2_p0001_genbtn") popOk();
                else if (k == "bt_1_p0001_genbtn") { pop.kind = POP_NONE; repaintAll(); }
                else if (pop.kind == POP_NAME && smpui::NameKeys::key (pop, k)) repaintAll();
            }
            return true;
        }
        const int b = gen_hit (&m, x, y);
        act (b);
        return b != 0 || y < 391;
    }

    TouchTarget touchTarget (int x, int y) override
    {
        if (list.open) return {};
        if (pop.kind != POP_NONE)
            return buttonIf ([&] (juce::Rectangle<int>& r, float&, juce::Rectangle<int>&)
            { char key[64] = {}; if (! popup_hit (&pop, x, y, key, sizeof key) || ! juce::String (key).endsWith ("p0001_genbtn")) return false;
              r = { sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }; return true; });
        const int b = gen_hit (&m, x, y);
        if (b == 0 || b >= 20) return {};
        return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
    }

    bool focusList (focus::List& l) override
    {
        if (list.open || pop.kind != POP_NONE) return false;
        int b[12][5];
        const int n = gen_boxes (&m, b, 12);
        for (int i = 0; i < n; ++i) l.add (b[i][0], b[i][1], b[i][2], b[i][3], b[i][4]);
        return true;
    }
    bool focusPush (int id) override { act (id); return true; }

    void encoders (const panel_state_t& ps) override
    {
        if (pop.kind == POP_NAME) { if (const int d = ps.enc_delta[6]; d != 0) { pop.caret = juce::jlimit (0, (int) std::strlen (pop.text), pop.caret + d); repaintAll(); } return; }
        if (pop.kind != POP_NONE) return;
        if (list.open) { if (const int d = ps.enc_delta[6]; d != 0) { list.move (d); repaintAll(); } return; }
        auto* sq = app.seq;
        if (sq == nullptr || ! sq->euclidOn (t())) return;
        const bool shift = app.held ("shift");
        bool any = false;
        if (sqOpen)                                                         // [eucsq]
        {
            for (int k = 0; k < 6; ++k)
            {
                const int d = k == 1 || k == 4 ? ps.enc_fast[k] : ps.enc_delta[k];
                if (d == 0) continue;
                if (k == 5) stepTo (d); else sq->moveKnob (t(), k, k == 1 || k == 4 ? d : (d > 0 ? 1 : -1));
                any = true;
            }
            if (any) refresh();
            return;
        }
        for (int k = 0; k < 6; ++k)
        {
            const int d = k == 1 ? ps.enc_fast[k] : ps.enc_delta[k];
            if (d == 0) continue;
            if (shift && k == 3)                                              // RESET (the pattern's, as SHIFT + knob 4 on SEQUENCE)
            {
                sq->setPatternReset (sq->patternReset() + (d > 0 ? 1 : -1));
                any = true;
                continue;
            }
            int which = k;
            if (shift && k == 4) which = 6;                                   // MUTATE
            if (shift && k == 5) which = 7;                                   // SEED
            const int step = which == 7 ? ps.enc_fast[k] : which == 1 ? d : (d > 0 ? 1 : -1);
            if ((which == 3 || which == 4) && step > 0) velocityOn (t());
            sq->euclidKnob (t(), which, step);
            any = true;
        }
        if (any) refresh();
    }

    void tick() override
    {
        auto* sq = app.seq;
        if (sq == nullptr) return;
        if (app.model.selected != lastTrack) { refresh(); return; }
        if (app.held ("shift") != lastShift) { refresh(); return; }
        if (const double t0 = app.nowSec(); t0 - lastSync > 0.25)
        {   // [push2xy] Push (EUCLID) edited this track: show it
            lastSync = t0;
            uint64_t key = (uint64_t) sq->patternReset();                   // all 16 tracks (Push edits any of them)
            for (int k = 0; k < 16; ++k)
            {
                const auto e = sq->euclidOf (k);
                const uint64_t w = (uint64_t) e.pack() ^ (uint64_t) e.packGen() << 31 ^ (uint64_t) e.seed << 13 ^ (uint64_t) sq->trackLength (k) << 50 ^ sq->moveWord (k) * 0x9e3779b97f4a7c15ull;
                key = (key ^ w) * 0x100000001b3ull;
            }
            if (key != syncKey) { const bool first = syncKey == ~0ull; syncKey = key; if (! first) { refresh(); return; } }
        }
        // the rings turn while playing: the icons' frame cap and load freeze (FxAnim.h)
        if (sp16_offscreen) return;                                        // [pushpage] no rings
        auto& d = fxanim::driver();
        const double now = app.nowSec();
        if (! app.engine.isPlaying() && ! wasPlaying) return;
        if (now - lastFrame < 1.0 / d.hz || d.lastLoad >= d.loadFreeze) return;
        lastFrame = now;
        wasPlaying = app.engine.isPlaying();
        for (int i = 0; i < m.nrings; ++i) m.ring[i].pos = (float) sq->trackPosition (m.ring[i].track);
        if (m.sel >= 0 && m.sq_on) sq->moveLevels (t(), m.sq, m.ring[m.sel].n);   // [eucsq] (it turns against the cycle)
        repaint ({ GEN_RING_X, GEN_RING_Y, GEN_RING_W, GEN_RING_H });
        if (m.sel >= 0) repaint ({ 440, 236, 342, 42 });                       // the flat cycle's current step
    }

private:
    gen_model_t m {};
    knob_view_t knob[6] {};
    const char* labels[6] {};
    int dimKnob[6] {};
    songui::List list;
    popup_t pop {};
    int lastTrack = -1;
    bool lastShift = false, wasPlaying = false;
    double lastFrame = 0.0, lastSync = 0.0;
    uint64_t syncKey = ~0ull;                                          // [push2xy]
    char trackLine[64] {}, note[64] {}, rhythmName[40] {};
    bool sqOpen = false, listTo = false;                                // [eucsq]

    // ---- [eucsq] where the squeeze goes: AUTO, an INSTRUMENT's own parameters, then the MOD list of the track without
    // PROBABILITY / MUTE (a hit cannot decide about itself). -1 = AUTO
    int toIds (int* ids, int cap)
    {
        int all[mod::kMaxDests], n = 0;
        const int na = modpg::destIds (app, t(), all, mod::kMaxDests);
        const bool midiT = modpg::midiTrack (app, t());
        const bool plug = (app.engine.pluginTracks() >> t() & 1u) != 0, inst = plug && mod::instHook().count != nullptr && mod::instHook().count (mod::instHook().ctx) > 0;
        auto add = [&] (int id) { if (n < cap) ids[n++] = id; };
        add (-1);
        if (inst) for (int i = 0; i < na; ++i) if (mod::kindOf (all[i]) == mod::KInst) add (all[i]);
        for (int i = 0; i < na; ++i)
        {
            const auto k = mod::kindOf (all[i]);
            if (all[i] == mod::None || k == mod::KInst || k == mod::KTrig) continue;
            if (plug && (k == mod::KNote || k == mod::KDecay || k == mod::KGrain || k == mod::KWave || (k == mod::KPitch && ! inst))) continue;   // (a sample's)
            add (all[i]);
        }
        if (midiT) { add (mod::Volume); add (mod::Pan); add (mod::Send); }
        return n;
    }
    juce::String toName (int id, bool longForm)
    {
        if (id < 0)
        {
            const int a = app.engine.squeezeAuto (t(), app.midi != nullptr ? &app.midi->link : nullptr);
            if (a == mod::None) return longForm ? "AUTO (NOTHING TO MOVE)" : "AUTO";
            return longForm ? "AUTO: " + toName (a, false) : toName (a, false);
        }
        if (longForm && mod::midiSlotOf (id) < 0) { char l[96], sh[32]; mod::destNames (id, l, sizeof l, sh, sizeof sh); return l; }
        return longForm ? modpg::destLong (app, t(), id) : modpg::destShort (app, t(), id);
    }
    juce::String toWord (int id)                                        // for the line: the parameter's whole name
    {
        if (id < 0) id = app.engine.squeezeAuto (t(), app.midi != nullptr ? &app.midi->link : nullptr);
        const auto s = toName (id < 0 ? 0 : id, true).fromLastOccurrenceOf (" > ", false, false);
        return s.length() <= 16 ? s : toName (id, false);
    }
    void setTo (int id) { auto mv = app.seq->moveKnown (t()) ? app.seq->moveOf (t()) : seq::Move::first(); mv.dest = (int16_t) id; app.seq->setMove (t(), mv); }
    void stepTo (int d)
    {
        int ids[mod::kMaxDests + 1]; const int n = toIds (ids, mod::kMaxDests + 1);
        const int now = app.seq->moveOf (t()).dest;
        int i = 0; while (i < n && ids[i] != now) ++i;
        if (i >= n) i = 0;
        setTo (ids[juce::jlimit (0, n - 1, i + (std::abs (d) >= 3 ? d * 4 : d))]);
    }
    void openTo()
    {
        int ids[mod::kMaxDests + 1]; const int n = toIds (ids, mod::kMaxDests + 1);
        list.clear();
        for (int i = 0; i < n; ++i) list.add (toName (ids[i], true), false, ids[i]);
        list.show ("SQUEEZE TO", 24, 11, app.seq->moveOf (t()).dest);
        listTo = true;
        repaintAll();
    }
    void chooseTo() { list.open = false; listTo = false; setTo (list.selected()); refresh(); }

    int t() const { return app.model.selected & 15; }

    void act (int b)
    {
        auto* sq = app.seq;
        if (sq == nullptr || b == 0) return;
        if (b == 10) { app.go (PageId::SeqFull); return; }
        if (b >= 20)
        {
            const int i = b - 20;
            if (i < m.nrings) { app.model.selected = m.ring[i].track; refresh(); }
            return;
        }
        const int tr = t();
        switch (b)
        {
            case 1: sq->setGenSource (tr, 0); break;
            case 2: openRhythms(); return;                                    // [userrhythm] the list (SAVE, BUILT IN, YOURS)
            case 3: openRhythms(); return;
            case 4: case 5: case 6:
                if (! sq->euclidOn (tr)) return;
                sq->setGenCombine (tr, b - 4);
                break;
            case 9:                                                         // [eucsq] first tap: on, its settings on the knobs
                if (! sq->euclidOn (tr)) return;
                if (! sqOpen && ! sq->moveKnown (tr)) sq->setMove (tr, seq::Move::first());
                sqOpen = ! sqOpen;
                break;
            case 11: if (sq->euclidOn (tr)) openTo(); return;
            case 7: if (sq->euclidOn (tr)) sq->setGenLive (tr, ! sq->euclidOf (tr).live); break;
            case 8:
                if (! sq->euclidOn (tr) || ! sq->euclidOf (tr).live) return;
                pend = Pend::Write;
                pop = {}; pop.kind = POP_CONFIRM; pop.title = "WRITE STEPS";
                pop.lines[0] = "The generated steps replace";
                pop.lines[1] = "this track's steps. Are you sure?";
                pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
                repaintAll();
                return;
            default: return;
        }
        refresh();
    }

    enum class Pend { None, Write, Save, Overwrite, Delete } pend = Pend::None;
    std::vector<seq::UserRhythm> mine;
    juce::String popTitle, popLine, pendName;
    int pendIndex = -1;
    static constexpr int kSaveRow = -1, kMine = 1000;
    void openRhythms()
    {
        auto* sq = app.seq;
        if (sq == nullptr) return;
        mine = rhythms::load();
        const auto e = sq->euclidOf (t());
        int cur = e.on && e.source == 1 ? (e.custom ? -2 : e.rhythm) : -3;
        list.clear(); listTo = false;
        list.add (sq->euclidOn (t()) ? "SAVE WHAT PLAYS AS A RHYTHM" : "SAVE THIS TRACK'S STEPS AS A RHYTHM", false, kSaveRow);
        list.add ("BUILT IN", true, -9);
        for (int i = 0; i < seq::kNumRhythms; ++i) list.add (seq::kRhythms[i].name, false, i);
        list.add ("YOUR RHYTHMS", true, -9);
        if (mine.empty()) list.add ("(none saved yet)", true, -9);
        for (int i = 0; i < (int) mine.size(); ++i)
        {
            list.add (juce::String (mine[(size_t) i].name), false, kMine + i);
            if (e.custom && juce::String (mine[(size_t) i].name) == sq->userRhythmName (t())) cur = kMine + i;
        }
        list.show ("SELECT RHYTHM", 24, 11, cur);
        repaintAll();
    }
    void chooseRhythm()
    {
        list.open = false;
        auto* sq = app.seq;
        if (sq == nullptr) return;
        const int v = list.selected();
        if (v == kSaveRow) { askName(); return; }
        if (v >= kMine && v - kMine < (int) mine.size()) sq->setGenUserRhythm (t(), mine[(size_t) (v - kMine)]);
        else if (v >= 0 && v < seq::kNumRhythms) sq->setGenSource (t(), 1, v);
        refresh();
    }
    void askName()
    {
        pend = Pend::Save;
        popTitle = "SAVE RHYTHM"; popLine = "Save as:";
        pop = {}; pop.measure = &smpui::NameKeys::measure;
        pop.kind = POP_NAME; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLine.toRawUTF8();
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "SAVE";
        const auto def = "RHYTHM " + juce::String ((int) mine.size() + 1);
        std::snprintf (pop.text, sizeof pop.text, "%s", def.toRawUTF8());
        pop.caret = (int) std::strlen (pop.text);
        pop.layer = 0; pop.caps = app.held ("shift") ? 1 : 0;
        repaintAll();
    }
    void askDelete()
    {
        const int v = list.selected();
        if (v < kMine || v - kMine >= (int) mine.size()) return;
        list.open = false;
        pend = Pend::Delete; pendIndex = v - kMine;
        popTitle = "DELETE RHYTHM"; popLine = juce::String (mine[(size_t) pendIndex].name) + "?";
        pop = {}; pop.kind = POP_CONFIRM; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLine.toRawUTF8();
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
        repaintAll();
    }
    void message (const juce::String& title, const juce::String& line)
    {
        pend = Pend::None;
        popTitle = title; popLine = line;
        pop = {}; pop.kind = POP_MESSAGE; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLine.toRawUTF8(); pop.buttons[0] = "OK";
        repaintAll();
    }
    void popOk()
    {
        auto* sq = app.seq;
        const auto was = pend;
        pend = Pend::None;
        if (pop.kind == POP_MESSAGE || sq == nullptr) { pop.kind = POP_NONE; refresh(); return; }
        if (was == Pend::Write) { pop.kind = POP_NONE; sq->writeGenerated (t()); refresh(); return; }
        if (was == Pend::Delete)
        {
            pop.kind = POP_NONE;
            if (pendIndex >= 0 && pendIndex < (int) mine.size()) { mine.erase (mine.begin() + pendIndex); rhythms::save (mine); }
            openRhythms();
            return;
        }
        if (was == Pend::Save || was == Pend::Overwrite)
        {
            const auto name = was == Pend::Save ? rhythms::cleanName (juce::String (pop.text)) : pendName;
            if (name.isEmpty()) return;
            int same = -1;
            for (int i = 0; i < (int) mine.size(); ++i) if (juce::String (mine[(size_t) i].name).equalsIgnoreCase (name)) same = i;
            if (was == Pend::Save && same >= 0)
            {
                pend = Pend::Overwrite; pendName = name;
                popTitle = "SAVE RHYTHM"; popLine = name + " exists. Replace it?";
                pop = {}; pop.kind = POP_CONFIRM; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLine.toRawUTF8();
                pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
                repaintAll();
                return;
            }
            auto r = sq->captureRhythm (t());
            r.name = name.toStdString();
            if (r.hits == 0) { message ("SAVE RHYTHM", "The track plays no steps to save."); return; }
            if (same >= 0) mine[(size_t) same] = r;
            else if ((int) mine.size() >= rhythms::kMax) { message ("SAVE RHYTHM", "64 rhythms is the most. Delete one first."); return; }
            else mine.push_back (r);
            if (! rhythms::save (mine)) { message ("SAVE RHYTHM", "Could not write the rhythm file."); return; }
            message ("SAVE RHYTHM", "Saved " + name + " (" + juce::String (r.steps) + " steps).");
            return;
        }
        pop.kind = POP_NONE; repaintAll();
    }

    // ACCENT / GHOST are velocity: a sample track only hears it with AMP ENVELOPE VELOCITY on (TRACK SETTING)
    void velocityOn (int tr)
    {
        auto* p = app.project;
        if (p == nullptr || tr < 0 || tr >= 16) return;
        auto td = tracks::track (app, tr);
        if (! td.isValid() || td.getProperty ("trackMode", "Sample").toString() != "Sample") return;
        auto amp = td.getChildWithName ("AmpEnvelopeData");
        if ((bool) amp.getProperty ("bVelocityEffective", true)) return;
        amp.setProperty ("bVelocityEffective", true, nullptr);
        p->tracks[tr].velocityEffective = true;
        app.engine.trackChanged (tr);
        logLine ("generate: track " + juce::String (tr + 1) + " AMP ENVELOPE VELOCITY on (ACCENT / GHOST are velocity)");
    }

    // the model from the sequencer
    void fill()
    {
        auto* sq = app.seq;
        m.home = &app.model;
        m.nrings = 0; m.sel = -1;
        m.quiet = list.open || pop.kind != POP_NONE;
        if (sq == nullptr) return;
        long durTicks[GEN_RINGS] {};
        for (int tr = 0; tr < 16 && m.nrings < GEN_RINGS; ++tr)
        {
            if (! sq->euclidOn (tr)) continue;
            auto& rg = m.ring[m.nrings];
            rg.track = tr;
            rg.color = app.model.track[tr].color | 0xff000000u;
            bool rolls[GEN_MAXN] {};
            rg.n = sq->genCycleOf (tr, rg.cyc, rolls, GEN_MAXN);
            for (int i = 0; i < rg.n; ++i) rg.roll[i] = rolls[i] ? 1 : 0;
            rg.pos = (float) sq->trackPosition (tr);
            durTicks[m.nrings] = (long) sq->trackLength (tr) * seq::kRates[sq->trackRate (tr)].ticks;
            if (tr == t()) m.sel = m.nrings;
            ++m.nrings;
        }
        const int tr = t();
        lastTrack = app.model.selected;
        lastShift = app.held ("shift");
        if (m.sel < 0)
        {
            std::snprintf (trackLine, sizeof trackLine, "Track %d plays its own steps", tr + 1);
            m.track_line = trackLine;
            std::snprintf (note, sizeof note, "%s", "Choose EUCLID or RHYTHM to generate");
            m.note = note;
            for (int i = 0; i < 6; ++i) { knob[i] = {}; labels[i] = nullptr; }
            m.sq_on = m.sq_open = 0; sqOpen = false;                           // [eucsq]
            return;
        }
        const auto e = sq->euclidOf (tr);
        const auto& rg = m.ring[m.sel];
        m.source = e.source; m.combine = e.live ? e.combine : 0; m.live = e.live ? 1 : 0;
        int k = 0; for (int i = 0; i < rg.n; ++i) k += rg.cyc[i] == seq::kGenHit || rg.cyc[i] == seq::kGenAccent;
        m.big_k = k; m.big_n = sq->trackLength (tr);
        std::snprintf (rhythmName, sizeof rhythmName, "%s", e.custom ? sq->userRhythmName (tr).toRawUTF8() : seq::kRhythms[e.rhythm % seq::kNumRhythms].name);
        m.rhythm = rhythmName;
        std::snprintf (trackLine, sizeof trackLine, "Track %d, ring %d", tr + 1, m.sel + 1);
        m.track_line = trackLine;
        // the one line: the rhythm's origin, MASK's rule, or when the rings line up again
        if (e.source == 1 && e.custom) std::snprintf (note, sizeof note, "%s", "One of your rhythms");
        else if (e.source == 1)
        {
            const auto& rh = seq::kRhythms[e.rhythm % seq::kNumRhythms];
            const int ek = seq::rhythmEuclid (rh);
            if (ek > 0) std::snprintf (note, sizeof note, "%s. Euclidean %d in %d", rh.from, ek, rh.steps);
            else std::snprintf (note, sizeof note, "%s", rh.from);
        }
        else if (e.live && e.combine == seq::Euclid::Mask) std::snprintf (note, sizeof note, "%s", "Your steps, on hits only");
        else if (m.nrings > 1 && sq->patternReset() != 0)                     // RESET: every ring restarts together
        {
            const int r = sq->patternReset();
            if (seq::kResets[r].bars < 0) std::snprintf (note, sizeof note, "%s", "Rings restart with the pattern (RESET)");
            else std::snprintf (note, sizeof note, "Rings restart every %d bar%s (RESET)", seq::kResets[r].bars, seq::kResets[r].bars == 1 ? "" : "s");
        }
        else if (m.nrings > 1)
        {
            long l = 1;
            for (int i = 0; i < m.nrings && l > 0; ++i) { l = std::lcm (l, juce::jmax (1L, durTicks[i])); if (l > 1000000000L) l = -1; }
            const long bar = 4L * seq::kPpq;
            if (l > 0 && l % bar == 0 && l / bar <= 9999) std::snprintf (note, sizeof note, "In sync again in %ld bars", l / bar);
            else if (l > 0 && l / bar <= 9999) std::snprintf (note, sizeof note, "In sync again after %.1f bars", (double) l / (double) bar);
            else std::snprintf (note, sizeof note, "%s", "Never quite in sync again");
        }
        else note[0] = 0;
        m.note = note;
        const bool shift = app.held ("shift");
        m.val_label[0] = "ROTATE"; std::snprintf (m.val[0], sizeof m.val[0], "%d", e.rotate);
        m.val_label[1] = "ACCENT";
        if (e.accent > 0) std::snprintf (m.val[1], sizeof m.val[1], "%d OF %d", e.accent, k); else std::snprintf (m.val[1], sizeof m.val[1], "0");
        m.val_label[2] = shift ? "MUTATE" : "GHOST";
        if (shift) std::snprintf (m.val[2], sizeof m.val[2], "%d%%", e.mutate); else std::snprintf (m.val[2], sizeof m.val[2], "%d", e.ghost);
        m.val_label[3] = shift ? "SEED" : "ROLL";
        if (shift) std::snprintf (m.val[3], sizeof m.val[3], "%04d", e.seed); else std::snprintf (m.val[3], sizeof m.val[3], "%s", seq::kRollNames[e.roll]);
        // the own steps (outlines in ADD / MASK)
        const int a = sq->trackStart (tr);
        for (int i = 0; i < rg.n; ++i) m.own[i] = sq->stepIsOn (tr, a + i) ? 1 : 0;
        // the dock
        static const char* names[6] = { "HITS", "STEPS", "ROTATE", "ACCENT", "GHOST", "ROLL" };
        for (int i = 0; i < 6; ++i) { knob[i] = {}; labels[i] = names[i]; dimKnob[i] = 0; }
        if (shift) { labels[3] = "RESET"; labels[4] = "MUTATE"; labels[5] = "SEED"; }
        std::snprintf (knob[0].value, sizeof knob[0].value, "%d", k);
        dimKnob[0] = e.source == 1;                                           // the rhythm sets the hits
        std::snprintf (knob[1].value, sizeof knob[1].value, "%d", sq->trackLength (tr));
        std::snprintf (knob[2].value, sizeof knob[2].value, "%d", e.rotate);
        if (shift) std::snprintf (knob[3].value, sizeof knob[3].value, "%s", seq::kResets[sq->patternReset()].name);
        else std::snprintf (knob[3].value, sizeof knob[3].value, "%d", e.accent);
        if (shift)
        {
            std::snprintf (knob[4].value, sizeof knob[4].value, "%d%%", e.mutate);
            std::snprintf (knob[5].value, sizeof knob[5].value, "%04d", e.seed);
        }
        else
        {
            std::snprintf (knob[4].value, sizeof knob[4].value, "%d", e.ghost);
            std::snprintf (knob[5].value, sizeof knob[5].value, "%s", seq::kRollNames[e.roll]);
        }
        const auto mv = sq->moveOf (tr);                                       // [eucsq]
        m.sq_on = mv.on() ? 1 : 0; m.sq_open = sqOpen ? 1 : 0;
        if (m.sq_on) sq->moveLevels (tr, m.sq, rg.n);
        if (! sqOpen) return;
        const auto to = toName (mv.dest, false);
        const juce::String amt = (mv.amount > 0 ? "+" : "") + juce::String ((int) mv.amount) + "%";
        if (mv.hits > 0) std::snprintf (note, sizeof note, "Each strong hit moves %s. Ghosts keep it", toWord (mv.dest).toRawUTF8());
        else std::snprintf (note, sizeof note, "%s", "SQUEEZE is off. Turn up HITS");
        if (mv.hits > 0 && mv.dest < 0 && app.engine.squeezeAuto (tr, app.midi != nullptr ? &app.midi->link : nullptr) == mod::None) std::snprintf (note, sizeof note, "%s", "Nothing to move yet. Choose TO");
        static const char* sl[6] = { "HITS", "STEPS", "ROTATE", "WALK", "AMOUNT", "TO" };
        for (int i = 0; i < 6; ++i) { knob[i] = {}; labels[i] = sl[i]; dimKnob[i] = 0; }
        if (mv.hits > 0) std::snprintf (knob[0].value, sizeof knob[0].value, "%d", mv.hits); else std::snprintf (knob[0].value, sizeof knob[0].value, "OFF");
        std::snprintf (knob[1].value, sizeof knob[1].value, "%d", mv.steps);
        std::snprintf (knob[2].value, sizeof knob[2].value, "%d", mv.rotate);
        std::snprintf (knob[3].value, sizeof knob[3].value, "%s", seq::kWalkNames[mv.walk]);
        std::snprintf (knob[4].value, sizeof knob[4].value, "%s", amt.toRawUTF8());
        modui::text (knob[5], nullptr, to);
        m.val_label[0] = "SQUEEZE"; if (mv.hits > 0) std::snprintf (m.val[0], sizeof m.val[0], "%d IN %d", mv.hits, mv.steps); else std::snprintf (m.val[0], sizeof m.val[0], "OFF");
        m.val_label[1] = "WALK"; std::snprintf (m.val[1], sizeof m.val[1], "%s", seq::kWalkNames[mv.walk]);
        m.val_label[2] = "AMOUNT"; std::snprintf (m.val[2], sizeof m.val[2], "%s", amt.toRawUTF8());
        m.val_label[3] = "TO"; std::snprintf (m.val[3], sizeof m.val[3], "%s", to.toRawUTF8());
    }
    void refresh() { fill(); repaintAll(); }
};
