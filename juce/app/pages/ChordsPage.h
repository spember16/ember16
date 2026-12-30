// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [chords] TRACK MENU > SET SCALE > CHORDS (ours; PageId::Chords, MIDI / AS-1 tracks; user 2026-12-14: a chord library
// "kinda like the scaler device" + importing progressions made elsewhere as MIDI files). Layout = the approved mockup
// (~/Desktop/EMBER16-chords-mockup):
//   - left: LIBRARY (a drop-down: IN KEY / FLAVOURS sets, PROGRESSIONS, MY PROGRESSIONS = .mid files on the stick in
//     EMBER16/CHORDS or MIDI), the key the chords play in (MASTER KEY; relative key for a set in the other mode), WRITE TO
//     PATTERN (a progression or a file: its chords onto the track's steps, 4 notes a step; SHIFT + REC undoes), the role
//     colours;
//   - right: 16 chord tiles laid out as the pads (pad 1 bottom left), the left edge in the chord's role colour; with a
//     progression, its chords in a strip above;
//   - knobs: 1 INVERSION, 2 SPREAD (CLOSE / OPEN / DROP 2), 3 OCTAVE, 4 VOICE LEAD (each chord moves least from the last
//     one played), 5 VELOCITY (PAD = how hard the pad is hit).
// Pads (PLAY / TRACK pad modes here; SCALE pad mode everywhere when SET SCALE > PADS = CHORDS, PadModes) and a finger on a
// tile play the chord on the track through its MIDI FX (STRUM, HUMANIZE, ARP... apply), one chord at a time, MUTE gate
// as SCALE pads. The chords live in chords::Bank (ChordBank.h). A chord read from a file plays its own voicing (OCTAVE applies; INVERSION / SPREAD / VOICE LEAD
// shape library chords). The choice and the knobs are kept per track (TrackData sp16appChords; stock never reads it).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../MasterKey.h"
#include "../Project.h"
#include "../Sequencer.h"
#include "../chords/ChordBank.h"
#include "SongPages.h"
#include "TrackShared.h"
extern "C" {
#include "../../../src/project.h"
#include "../../../src/miditrack.h"
#include "../../../src/home.h"
#include "../../../src/songpages.h"
#include "../../../src/pbdetail.h"
#include "../../../src/sp16.h"
}

class ChordsPage final : public Page
{
public:
    explicit ChordsPage (AppContext& c) : Page (c) {}
    const char* title() const override { return "TRACK MENU > SET SCALE > CHORDS"; }
    bool wantsPads() const override { return true; }
    bool popupOpen() const override { return list.open; }
    void enter() override { list.open = false; toastUntil = 0; B(); repaintAll(); }
    void leave() override { releaseAll(); list.open = false; }

    // ---- layout
    static constexpr int GX = 184, TW = 146, TG = 6;
    static constexpr int LX = 18, LW = 150;
    int gridY() { return B().items.empty() ? 112 : 182; }
    int tileH() { return B().items.empty() ? 66 : 47; }
    juce::Rectangle<int> tileRect (int i)
    {
        const int col = i % 4, row = 3 - i / 4, th = tileH();
        return { GX + col * (TW + TG), gridY() + row * (th + TG), TW, th };
    }
    int tileAt (int x, int y) { for (int i = 0; i < 16; ++i) if (tileRect (i).contains (x, y)) return i; return -1; }
    static juce::Rectangle<int> libRect() { return { LX, 126, LW, 32 }; }
    static juce::Rectangle<int> keyRect() { return { LX, 186, LW, 32 }; }
    static juce::Rectangle<int> writeRect() { return { LX, 232, LW, 40 }; }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            fill (e, c, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
            walkHeader (e, c);
            walkLeft (e, c);
            if (! B().items.empty()) walkStrip (e, c);
            walkTiles (e, c);
            knob_view_t kv[6] {};
            static const char* inv[] = { "ROOT", "1ST", "2ND", "3RD", "4TH", "5TH", "6TH", "7TH" };
            static const char* spr[] = { "CLOSE", "OPEN", "DROP 2" };
            val (kv[0], inv[juce::jlimit (0, 7, B().st.inv)]);
            val (kv[1], spr[juce::jlimit (0, 2, B().st.spread)]);
            val (kv[2], B().st.oct == 0 ? juce::String ("0") : (B().st.oct > 0 ? "+" : "") + juce::String (B().st.oct));
            val (kv[3], B().st.lead ? "ON" : "OFF");
            val (kv[4], B().st.vel == 0 ? juce::String ("PAD") : juce::String (B().st.vel));
            trackmenu_walk_dock (kv, nullptr, e, c);
            midi_walk_dock_tab ("CHORDS", e, c);
            static const char* lb[5] = { "INVERSION", "SPREAD", "OCTAVE", "VOICE LEAD", "VELOCITY" };
            for (int i = 0; i < 5; ++i) dock_text_label (e, c, lb[i], i, 0, 0);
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
            app.go (PageId::SetScale);
            return true;
        }
        return false;
    }
    void encoders (const panel_state_t& ps) override
    {
        if (const int d = ps.enc_delta[6]; d != 0 && list.open) { list.move (d); repaintAll(); return; }
        if (list.open) return;
        bool any = false;
        auto step = [&] (int k, int& v, int lo, int hi) { if (const int d = ps.enc_delta[k]; d != 0) { v = juce::jlimit (lo, hi, v + (d > 0 ? 1 : -1)); any = true; } };
        step (0, B().st.inv, 0, 7);
        step (1, B().st.spread, 0, 2);
        step (2, B().st.oct, -2, 2);
        if (const int d = ps.enc_delta[3]; d != 0) { B().st.lead = d > 0; any = true; }
        if (const int d = ps.enc_delta[4]; d != 0) { B().st.vel = juce::jlimit (0, 127, B().st.vel + tracks::accel (d)); any = true; }
        if (any) { B().prev = chords::Notes(); save(); repaintAll(); }
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (list.open) return TouchTarget::list();
        if (libRect().contains (x, y)) return TouchTarget::button (libRect());
        if (canWrite() && writeRect().contains (x, y)) return TouchTarget::button (writeRect());
        return {};                                                     // tiles: on the down (they play)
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
        if (libRect().contains (x, y)) { openLibrary(); return true; }
        if (canWrite() && writeRect().contains (x, y)) { write(); return true; }
        if (const int t = tileAt (x, y); t >= 0) { touchPad = t; play (t, 0.8f); return true; }
        return y > 100 && y < 391;
    }
    void touchUp() override { if (touchPad >= 0) { stopPad (touchPad); touchPad = -1; } }
    void listScroll (int dy) override { if (list.open && dragRows (dragAcc, dy, list.pop.top, list.pop.n, list.pop.visible)) repaintAll(); }
    void pad (int i, float v) override { if (! list.open) play (i, v); }
    void padUp (int i) override { stopPad (i); }
    void tick() override { if (toastUntil > 0.0 && app.nowSec() > toastUntil) { toastUntil = 0.0; repaintAll(); } }

private:
    // ---- the track's chords (chords::Bank, shared with the SCALE pads)
    using Bank = chords::Bank;
    chords::Notes held[16] {};
    int touchPad = -1, dragAcc = 0;
    songui::List list;
    juce::Array<juce::File> files;
    juce::String toastText;
    double toastUntil = 0.0;

    int track() const { return app.model.selected & 15; }
    juce::ValueTree trackNode() { return tracks::track (app, track()); }
    mkey::Key master() { return app.project != nullptr ? mkey::noteKey (app.project->tree) : mkey::Key {}; }   // [globalkey] WRITTEN IN while on
    // [optui] called some forty times a paint: the track's chords are read again only after a change of the tree
    uint32_t bGen = 0; int bTrack = -1;
    Bank& B()
    {
        auto& b = chords::bank (track());
        if (const auto g = app.treeGen(); g == 0 || g != bGen || track() != bTrack) { b.refresh (trackNode(), master()); bGen = app.treeGen(); bTrack = track(); }
        return b;
    }
    chords::Key key() { return B().key; }
    bool flats() { const auto k = key(); return chords::flatKey (k.root, k.minor); }
    bool canWrite() { return ! B().items.empty(); }
    void save() { B().save (trackNode()); }

    // ---- playing: one chord at a time (a new pad ends the last one; user 2026-12-14)
    void play (int i, float v)
    {
        auto& b = B();
        if (i < 0 || i > 15 || b.pads[i].empty() || app.midi == nullptr) return;
        for (int k = 0; k < 16; ++k) stopPad (k);
        const auto n = b.notesFor (i);
        const int vel = b.velocity (v);
        for (int k = 0; k < n.n; ++k) app.midi->liveNote (track(), n.k[k], vel);
        held[i] = n; b.playing = i;
        repaint ({ GX, 100, SCREEN_W - GX, 291 });
    }
    void stopPad (int i)
    {
        if (i < 0 || i > 15 || held[i].n == 0) return;
        if (app.midi != nullptr) for (int k = 0; k < held[i].n; ++k) app.midi->liveNote (track(), held[i].k[k], 0);
        held[i] = chords::Notes();
    }
    void releaseAll() { for (int i = 0; i < 16; ++i) stopPad (i); touchPad = -1; }

    // ---- LIBRARY
    void openLibrary()
    {
        list.clear();
        const char* group = "";
        for (int i = 0; i < chords::kNumSets; ++i)
        {
            if (std::strcmp (group, chords::kSets[i].group) != 0) { group = chords::kSets[i].group; list.add (group, true, -1); }
            list.add (chords::kSets[i].name, false, i);
        }
        list.add ("PROGRESSIONS", true, -1);
        for (int i = 0; i < chords::kNumProgs; ++i) list.add (chords::kProgs[i].name, false, 1000 + i);
        files = chords::listFiles (prj::usbRoot());
        list.add ("MY PROGRESSIONS (USB: EMBER16/CHORDS)", true, -1);
        if (files.isEmpty()) list.add ("NO .MID FILES ON THE STICK", true, -1);
        for (int i = 0; i < files.size(); ++i) list.add (files[i].getFileNameWithoutExtension().toUpperCase(), false, 2000 + i);
        int cur = B().st.kind == Bank::SetK ? B().st.index : B().st.kind == Bank::ProgK ? 1000 + B().st.index : -1;
        if (B().st.kind == Bank::FileK) for (int i = 0; i < files.size(); ++i) if (files[i].getFileName() == B().st.file) cur = 2000 + i;
        list.show ("LIBRARY", 24, 14, cur);
        dragAcc = 0;
        repaintAll();
    }
    void choose()
    {
        const int v = list.selected();
        list.open = false;
        if (v < 0) { repaintAll(); return; }
        releaseAll();
        if (v >= 2000) { B().st.kind = Bank::FileK; B().st.file = files[v - 2000].getFileName(); }
        else if (v >= 1000) { B().st.kind = Bank::ProgK; B().st.index = v - 1000; }
        else { B().st.kind = Bank::SetK; B().st.index = v; }
        B().prev = chords::Notes();
        save();
        B().rebuild (trackNode(), master());
        if (B().st.kind == Bank::FileK && ! B().items.empty())
            toast ("IMPORTED " + juce::String ((int) B().items.size()) + " CHORDS");
        else if (B().note.isNotEmpty()) toast (B().note);
        logLine ("CHORDS: track " + juce::String (track() + 1) + " " + B().srcName);
        repaintAll();
    }

    // ---- WRITE TO PATTERN: the progression onto the track's steps of this pattern (others untouched)
    void write()
    {
        if (app.seq == nullptr || B().items.empty()) return;
        auto& sq = *app.seq;
        chords::Voicing vc; vc.inversion = B().st.inv; vc.spread = B().st.spread; vc.octave = B().st.oct; vc.lead = B().st.lead;
        std::vector<chords::Item> its = B().items;
        for (auto& it : its) if (it.notes.n > 0) for (int k = 0; k < it.notes.n; ++k) it.notes.k[k] = (uint8_t) juce::jlimit (0, 127, it.notes.k[k] + 12 * B().st.oct);
        std::vector<chords::StepChord> sc (its.size());
        const int n = chords::toSteps (its.data(), (int) its.size(), vc, seq::kMaxSteps, sc.data(), (int) sc.size());
        if (n == 0) { toast ("NOTHING TO WRITE"); repaintAll(); return; }
        double end = 0; for (auto& it : its) end = std::max (end, it.start16 + it.len16);
        const int len = juce::jlimit (16, seq::kMaxSteps, (int) std::ceil (end / 16.0 - 1e-9) * 16);
        const bool as1 = ttype::of (trackNode()) == ttype::As1;
        midiimp::Target tg; if (! midiimp::targetOf (trackNode(), tg)) return;
        if (tg.kind == midiimp::Sample) tg.kind = midiimp::Midi;       // (CHORDS is not on sample tracks)
        std::vector<midiimp::Step> steps ((size_t) seq::kMaxSteps);
        for (int i = 0; i < n; ++i)
        {
            auto& s = steps[(size_t) sc[(size_t) i].step];
            s.on = true; s.n = std::min (4, sc[(size_t) i].notes.n);
            for (int k = 0; k < s.n; ++k) s.notes[k] = sc[(size_t) i].notes.k[k];
            if (as1) { s.notes[0] = s.notes[s.n - 1]; s.n = 1; }       // mono: the top note (the melody voice)
            s.vel = B().st.vel > 0 ? B().st.vel : 100;
            s.lenQ = sc[(size_t) i].lenQ;
        }
        const int t = track(), scn = sq.currentScene(), pat = sq.currentPattern();
        sq.armUndo();
        sq.importTrackSteps (scn, pat, t, len, [&] (int j, int32_t* w) { if (j < (int) steps.size()) midiimp::writeStep (steps[(size_t) j], tg, t, j, w); });
        sq.importDone (scn);
        toast ("WROTE " + juce::String (n) + " CHORDS  (SHIFT + REC: UNDO)");
        logLine ("CHORDS: wrote " + juce::String (n) + " chords to track " + juce::String (t + 1) + ", " + juce::String (len) + " steps");
        repaintAll();
    }

    // ---- drawing
    static uint32_t roleColour (int r)
    {
        static const uint32_t c[4] = { 0xffff7a1au, 0xff33b6a6u, 0xffe8c14au, 0xff9b7be6u };
        return c[juce::jlimit (0, 3, r)];
    }
    void walkLeft (emit_fn e, void* c)
    {
        const auto lr = libRect();
        text (e, c, "LIBRARY", LX, lr.getY() - 6, LW, 11, 0xff8b8079u);
        box (e, c, lr.getX(), lr.getY(), lr.getWidth(), lr.getHeight(), 0xff5e544du, 0xff121110u);
        text (e, c, B().st.kind == Bank::SetK ? juce::String (chords::kSets[B().st.index].name) : B().srcName, lr.getX() + 8, lr.getY() + 21, LW - 26, 13, 0xfff3ede7u);
        text (e, c, "v", lr.getRight() - 16, lr.getY() + 20, 10, 11, 0xffaaaaaau);
        const auto kr = keyRect();
        const auto m = master();
        const auto k = key();
        // [globalkey] GLOBAL KEY on: the chords are built in WRITTEN IN (the KEY / scene key moves them as they play)
        const bool gkw = app.project != nullptr && (int) app.project->tree.getProperty ("sp16xGkOn", 0) != 0 && mkey::read (app.project->tree).on();
        text (e, c, m.on() ? (k.minor != m.minor ? (gkw ? "WRITTEN IN (RELATIVE)" : "KEY (RELATIVE)") : (gkw ? "KEY (WRITTEN IN)" : "KEY (MASTER KEY)")) : "KEY (NO MASTER KEY)", LX, kr.getY() - 6, LW, 11, 0xff8b8079u);
        box (e, c, kr.getX(), kr.getY(), kr.getWidth(), kr.getHeight(), 0xffff7a1au, 0xff2a1a10u);
        mkey::Key shown { k.root, k.minor };
        char cam[8]; mkey::camelotCode (shown, cam, sizeof cam);
        text (e, c, juce::String (cam) + "   " + chords::noteName (k.root, flats()) + (k.minor ? " MINOR" : " MAJOR"), kr.getX() + 8, kr.getY() + 22, LW - 16, 14, 0xfff3ede7u);
        const auto wr = writeRect();
        const bool w = canWrite();
        box (e, c, wr.getX(), wr.getY(), wr.getWidth(), wr.getHeight(), w ? 0xff3b4046u : 0xff1c1e20u, w ? 0xff16191bu : 0xff0c0d0eu);
        text (e, c, "WRITE TO PATTERN", wr.getX(), wr.getY() + 25, wr.getWidth(), 13, w ? 0xfff3ede7u : 0xff4a4f55u, 1);
        if (! w) text (e, c, "PICK A PROGRESSION", LX, wr.getBottom() + 16, LW, 10, 0xff5e6670u);
        static const char* rn[4] = { "HOME", "AWAY", "PULL", "BORROWED" };
        for (int i = 0; i < 4; ++i)
        {
            const int x = LX + (i % 2) * 76, y = 352 + (i / 2) * 16;
            fill (e, c, x, y, 8, 8, roleColour (i));
            text (e, c, rn[i], x + 12, y + 8, 64, 10, 0xff8b8079u);
        }
    }
    void walkStrip (emit_fn e, void* c)
    {
        const int n = (int) B().items.size(), shown = std::min (n, 8);
        double end = 0; for (auto& it : B().items) end = std::max (end, it.start16 + it.len16);
        const int bars = (int) std::ceil (end / 16.0 - 1e-9);
        text (e, c, B().srcName + "   " + juce::String (n) + " CHORDS, " + juce::String (bars) + (bars == 1 ? " BAR" : " BARS"), GX, 118, 600, 11, 0xff8b8079u);
        const int w = (4 * TW + 3 * TG - (shown - 1) * 4) / std::max (1, shown);
        const auto k = key();
        for (int i = 0; i < shown; ++i)
        {
            const auto& it = B().items[(size_t) i];
            const int x = GX + i * (w + 4), y = 126;
            box (e, c, x, y, w, 46, 0xff2c2f34u, 0xff111315u);
            fill (e, c, x + 1, y + 1, 4, 44, roleColour (chords::role (it.chord, k)));
            char nm[24]; chords::nameIn (it.chord, key(), nm, 24);
            text (e, c, nm, x + 10, y + 30, w - 14, w < 80 ? 13 : 17, 0xffeceff1u);
            const int bar = (int) (it.start16 / 16.0) + 1;
            text (e, c, "BAR " + juce::String (bar), x + 10, y + 42, w - 14, 9, 0xff5e6670u);
        }
        if (n > shown) text (e, c, "+" + juce::String (n - shown) + " MORE", GX + 4 * TW + 3 * TG - 90, 118, 90, 11, 0xff8b8079u, 2);
    }
    void walkTiles (emit_fn e, void* c)
    {
        const auto k = key();
        const bool big = B().items.empty();
        for (int i = 0; i < 16; ++i)
        {
            const auto rc = tileRect (i);
            const auto& ch = B().pads[i];
            const bool on = held[i].n > 0 || i == B().playing;
            box (e, c, rc.getX(), rc.getY(), rc.getWidth(), rc.getHeight(), held[i].n > 0 ? 0xffffffffu : 0xff2c2f34u, held[i].n > 0 ? 0xff2a1a10u : 0xff111315u);
            text (e, c, juce::String (i + 1), rc.getX() + 12, rc.getY() + (big ? 16 : 13), 24, 10, 0xff5e6670u);
            if (ch.empty()) continue;
            const int role = chords::role (ch, k);
            fill (e, c, rc.getX() + 1, rc.getY() + 1, 5, rc.getHeight() - 2, roleColour (role));
            char nm[24], ro[16]; chords::nameIn (ch, k, nm, 24); chords::roman (ch, k, ro, 16);
            text (e, c, nm, rc.getX() + 12, rc.getY() + (big ? 44 : 38), rc.getWidth() - 20, big ? 21 : 17, held[i].n > 0 ? 0xffffffffu : 0xffeceff1u);
            text (e, c, ro, rc.getRight() - 70, rc.getY() + (big ? 16 : 13), 60, 10, on ? roleColour (role) : 0xff8b8079u, 2);
            if (big && i == B().playing && B().prev.n > 0)
            {
                juce::String ns;
                for (int q = 0; q < B().prev.n && q < 6; ++q) ns << (q ? " " : "") << chords::noteName (B().prev.k[q], flats()) << (B().prev.k[q] / 12 - 1);
                text (e, c, ns, rc.getX() + 12, rc.getBottom() - 8, rc.getWidth() - 20, 9, 0xffffb070u, 2);
            }
        }
    }
    // HOME > TRACK MENU > SET SCALE > CHORDS, with the track box (as the MIDI pages)
    void walkHeader (emit_fn e, void* c)
    {
        pbdetail_walk_header (&app.model, "p0066_titlesetscale", e, c);
        const image_t* sc = skin_picture ("p0066_titlesetscale_on");
        const image_t* j = skin_picture ("p0051_titlejoint");
        const int x = 184 + (sc != nullptr ? sc->w : 90);
        if (j != nullptr) img (e, c, j, x, 13, 0, 100);
        text (e, c, "CHORDS", x + 14, 21, 120, 14, 0xffb9bec5u);
    }
    static void img (emit_fn e, void* c, const image_t* im, int x, int y, uint32_t tint, int opacity)
    {
        draw_op_t o {}; o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.tint = tint; o.opacity = opacity; e (c, &o);
    }
    void toast (const juce::String& s) { toastText = s; toastUntil = app.nowSec() + 1.8; }
    void walkToast (emit_fn e, void* c)
    {
        if (toastUntil <= 0.0 || app.nowSec() > toastUntil) return;
        const int w = 460, h = 52, x = (SCREEN_W - w) / 2, y = 236;
        box (e, c, x, y, w, h, 0xffff7a1au, 0xf0140d08u);
        text (e, c, toastText, x + 12, y + 33, w - 24, 18, 0xfff3ede7u, 1);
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
