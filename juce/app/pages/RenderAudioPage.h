// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// RENDERED TARGET = MIX (OUT1-2 MASTER, OUT3-4, OUT5-6, OUT7-8) and INDIVIDUAL TRACKS (1..16, toggles), RENDER MODE
// PATTERN / ARRANGEMENT, REMAINDER CUT / WRAP / LEAVE, DESTINATION INTERNAL / EXTERNAL, RENDER (bottom right).
// Ours renders in real time (RenderTap.h): PLAY from the start, the master and the chosen tracks recorded, the sequencer
// stops exactly at the end (PATTERN: the current pattern once; ARRANGEMENT: until the arrangement ends), then the tail
// (voices + FX ring on) until it is silent (-80 dB for 0.3 s, at most 10 s): CUT drops it, LEAVE keeps it, WRAP adds it
// onto the start. Files as stock (emulator): PIONEER DJ SAMPLER/RenderedAudio/<project>/Pattern/S01P01_Out1_2_Master.wav
// / S01P01_TrackNN.wav, 24-bit 44.1 kHz stereo (ARRANGEMENT folder / names UNVERIFIED); [renderdir] ours puts each
// render in its own take folder there (Pattern/2026-12-19_1432/..., Render_0007/ while the time is estimated). [tidy3] OUT3-4 / 5-6 / 7-8
// selectable as stock: the tracks whose OUT ASSIGN is that pair (or one of its mono outputs) summed post volume / pan
// (S01P01_Out3_4.wav ... UNVERIFIED names); our live engine still plays them on the master too. Breadcrumb
// HOME > PROJECT > RENDER AUDIO; RENDERING popup with the percentage and CANCEL; CANCEL keeps the partial WAVs and
// shows no message (stock S_r16 / S_r17).
// [jamrec] REC JAM (ours, left of RENDER, the free place of LS_L_273): records the master to the USB drive until it is
// tapped again, whatever page is open; it never touches the transport (JamRec.h). The shell shows the running time.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../RenderTap.h"
#include "../FileOps.h"
#include "../MoveToUsb.h"                       // [knobfiles] m2u::wouldFill
#include "../SongPlayer.h"
#include "TrackShared.h"                     // [tidy3] tracks::track (OUT ASSIGN)
#include "../mix/TrackMix.h"                  // [testerfix] trackmix::assign
extern "C" {
#include "../../../src/project.h"
}

class RenderAudioPage final : public Page
{
public:
    using Page::Page;
    const char* title() const override { return "PROJECT > RENDER AUDIO"; }
    void enter() override { repaintAll(); }
    bool saysSomething() const { return pop.kind != POP_NONE; }             // (tests)
    void leave() override { if (tap != nullptr) finishRender (true); }   // HOME etc. during a render = cancel

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            draw_op_t o {};
            o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u; e (c, &o);
            header_walk2 (&app.model, "p0058_titleproject", "p0060_titleexportaudio", e, c);   // [tidy3] > RENDER AUDIO
            skin_walk ("273", 0, 0, &RenderAudioPage::decide, this, e, c);
            jamButton (e, c);                                              // [jamrec]
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (! std::strcmp (n, "back"))
        {
            if (tap != nullptr) { cancel = true; return true; }
            if (pop.kind != POP_NONE) { closePop(); return true; }
            app.go (PageId::Project); return true;
        }
        if (! std::strcmp (n, "selector") && pop.kind == POP_MESSAGE) { closePop(); return true; }
        return pop.kind != POP_NONE;
    }

    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE)
        {
            char key[96];
            if (pop.kind == POP_MESSAGE && popup_hit (&pop, x, y, key, sizeof key) && juce::String (key) == "bt_1_p0001_genbtn") closePop();
            if (pop.kind == POP_PROGRESS && tap != nullptr && popup_hit (&pop, x, y, key, sizeof key)) cancel = true;
            return true;
        }
        if (juce::Rectangle<int> (18, 36, 71, 50).contains (x, y)) { app.go (PageId::Project); return true; }   // back icon
        if (jamRect().contains (x, y)) { tapJam(); return true; }            // [jamrec]
        char key[96];
        if (! skin_hit ("273", 0, 0, x, y, key, sizeof key)) return false;
        const juce::String k (key);
        const int i = k.fromFirstOccurrenceOf ("bt_", false, false).getIntValue();
        if (k.contains ("p0001_genbtn"))
        {
            const int t = trackOf (i);
            if (i <= 4) { if (i == 1) master = ! master; else outs ^= 1u << (i - 2); }   // [tidy3] OUT3-4 / 5-6 / 7-8
            else if (t >= 0) tracks ^= 1u << t;
        }
        else if (k.contains ("radiobtn"))
        {
            const int side = k.contains ("radiobtnl") ? 0 : k.contains ("radiobtnc") ? 1 : 2;
            if (side == 1) remainder = 1;            // [tidy4] WRAP is bt_1 of the centre radios (L_273), not row 1 (crawl)
            else if (i == 1) mode = side == 0 || ! hasArrangement() ? 0 : 1;
            else if (i == 2) remainder = side;
            else if (i == 3) dest = side == 0 ? 0 : 1;
        }
        else if (k.contains ("keyboardbtn")) startRender();
        repaintAll();
        return true;
    }
    TouchTarget touchTarget (int x, int y) override { if (pop.kind == POP_NONE && jamRect().contains (x, y)) return TouchTarget::button (jamRect()); return TouchTarget::button ({ 0, 0, SCREEN_W, SCREEN_H }); }

    // every LS_L_273 button below the header in reading order (28: the MIX / TRACK / mode / RENDER buttons), push = a tap
    // (the popups keep the selector)
    bool focusList (focus::List& l) override
    {
        if (pop.kind != POP_NONE) return false;
        int b[40][4];
        const int n = skin_buttons ("273", 0, 0, b, 40);
        l.add (18, 36, 71, 50, 0);
        for (int i = 0; i < n; ++i) if (b[i][1] >= 100) l.add (b[i][0], b[i][1], b[i][2], b[i][3], i + 1);   // header parts: ours above
        l.add (jamRect().getX(), jamRect().getY(), jamRect().getWidth(), jamRect().getHeight(), n + 1);   // [jamrec]
        l.sortReading();
        return true;
    }

    void tick() override
    {
        if (const int s = jamState(); s != jamShown) { jamShown = s; repaint (jamRect()); }   // [jamrec] once a second
        if (tap == nullptr) return;
        const auto f = tap->frames.load();
        float l = 0, r = 0;
        app.engine.takeMeterPeaks (l, r);
        const bool playing = app.engine.isPlaying();
        if (phase == 0 && playing && length == 0 && expected > 0 && f > expected + expected / 20 + 88200)   // [uipolish] safety stop
        {
            logLine ("render: arrangement ran past its length (" + juce::String (expected) + " frames): stopping");
            app.setPlaying (false);
        }
        if (phase == 0 && ! playing && f > 0) { phase = 1; tailFrom = f; quietSince = f; }   // the sequencer stopped (end)
        if (phase == 1)
        {
            if (juce::jmax (l, r) > 1.0e-4f) quietSince = f;              // -80 dB
            if (remainder == 0 || f - quietSince > 13230 || f - tailFrom > 441000) finishRender (false);
        }
        if (cancel) finishRender (true);
        const int pct = expected > 0 ? (int) juce::jlimit<juce::int64> (0, 99, f * 100 / juce::jmax<juce::int64> (1, expected)) : 99;   // [uipolish] never wraps
        if (pop.kind == POP_PROGRESS && pop.progress != pct)
        {   // [tidy3] stock: the percentage as the popup's text line
            pop.progress = pct; popLine = juce::String (pct) + "%"; pop.lines[0] = popLine.toRawUTF8(); repaintAll();
        }
    }

private:
    bool master = true;                   // UNVERIFIED stock defaults
    uint32_t tracks = 0, outs = 0;        // [tidy3] outs: bit 0 OUT3-4, 1 OUT5-6, 2 OUT7-8
    int mode = 0, remainder = 0, dest = 0;
    popup_t pop {};
    juce::String popTitle, popLine, popLine2;
    std::unique_ptr<rnd::Tap> tap;
    juce::File names[rnd::kStems];
    juce::int64 length = 0, expected = 0, tailFrom = 0, quietSince = 0;   // [uipolish] expected: progress / safety stop
    int phase = 0;
    bool cancel = false, songWasOn = false;

    void repaintAll() { repaint ({ 0, 0, SCREEN_W, SCREEN_H }); }
    // buttons 5..20: rows from the top 13-16, 9-12, 5-8, 1-4 (LS_L_273)
    static int trackOf (int b) { return b < 5 || b > 20 ? -1 : (3 - (b - 5) / 4) * 4 + (b - 5) % 4; }
    bool hasArrangement() const { return app.song != nullptr && app.song->arrangement.size() > 0; }
    bool usbThere() const { return juce::File (prj::usbRoot()).getParentDirectory().isDirectory(); }

    static void decide (void* ctx, const char* path, const part_t* p, choice_t* ch)
    {
        auto* s = static_cast<RenderAudioPage*> (ctx);
        const juce::String k (p->key);
        if (p->kind == P_REF) { ch->show = 0; return; }
        if (k.contains ("text_002")) { ch->text = "RENDER"; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE; ch->text_base = 18; ch->text_align = 1; ch->text_color = 0xffced3de; return; }
        // which button a part sits on (indicators and labels by position)
        auto inBtn = [p] (int bx, int by, int bw, int bh) { return p->x >= bx && p->x < bx + bw && p->y >= by && p->y < by + bh; };
        static const int col[4] = { 29, 143, 257, 371 }, row[5] = { 150, 227, 283, 339, 395 };
        for (int r = 0; r < 5; ++r)
            for (int c = 0; c < 4; ++c)
                if (inBtn (col[c], row[r], 108, 50) && (k.contains ("p0021_indicator") || k.contains ("p0001_genbtn") || k.contains ("p12")))
                {
                    const int b = r * 4 + c + 1;
                    const bool on = b == 1 ? s->master : b <= 4 ? (s->outs >> (b - 2) & 1u) != 0 : (s->tracks >> trackOf (b) & 1u) != 0;
                    if (k.contains ("indicator")) ch->state = on ? "on" : "off";
                    return;
                }
        const bool il = k.contains ("indicatorl"), ic = k.contains ("indicatorc"), ir = k.contains ("indicatorr");
        if (il || ic || ir)                                               // radio rows: y 155 MODE, 232 REMAINDER, 309 DESTINATION
        {
            const int side = il ? 0 : ic ? 1 : 2;
            const bool on = p->y < 200 ? side == (s->mode ? 2 : 0) : p->y < 280 ? side == s->remainder : side == (s->dest ? 2 : 0);
            ch->state = on ? "on" : "off";
            return;
        }
        if (k.contains ("p1285_externalmem") && ! s->usbThere()) ch->opacity = 35;
        if ((k.contains ("p1272_arrangement") || (k.contains ("radiobtnr") && p->y == 150) || (k.contains ("indicatorr") && p->y < 200)) && ! s->hasArrangement())
            ch->opacity = 35;                                             // stock: greyed without an arrangement
        juce::ignoreUnused (path);
    }

    // ---------------------------------------------------------------- [jamrec] REC JAM
    static juce::Rectangle<int> jamRect() { return { 504, 392, 131, 64 }; }
    int jamShown = -2;
    char jamText[16] {};
    int jamState() const                                                    // -1 idle, -2 no drive, -3 closing, else seconds
    {
        if (app.jam != nullptr && app.jam->running()) return (int) (app.jam->length() / jam::kRate);
        return app.jam != nullptr && app.jam->busy() ? -3 : usbThere() ? -1 : -2;
    }
    void jamButton (emit_fn e, void* c)
    {
        const auto b = jamRect();
        const int st = jamState();
        const bool on = st >= 0;
        skin_sliced ("p0001_genbtn", "1nrm", b.getX(), b.getY(), b.getWidth(), b.getHeight(), e, c);
        draw_op_t o {};
        o.kind = OP_TEXT; o.x = b.getX(); o.w = b.getWidth(); o.align = 1; o.xscale = PJ_TEXT_XSCALE;
        if (on)
        {
            draw_op_t f {};
            f.kind = OP_FILL; f.x = b.getX() + 8; f.y = b.getY() + 5; f.w = b.getWidth() - 16; f.h = 4; f.argb = 0xffe0322bu; e (c, &f);
            std::snprintf (jamText, sizeof jamText, "%s", jam::timeText (app.jam->length()).toRawUTF8());
            o.text = "STOP JAM"; o.y = b.getY() + 31; o.h = 20; o.size = PJ_TEXT_SIZE; o.argb = 0xffced3deu; e (c, &o);
            o.text = jamText; o.y = b.getY() + 52; o.argb = 0xffff5a50u; e (c, &o);
        }
        else
        {
            skin_sliced ("p0021_indicator", "off", b.getX() + 8, b.getY() + 5, b.getWidth() - 16, 4, e, c);
            o.text = st == -3 ? "SAVING" : "REC JAM"; o.y = b.getY() + 31; o.h = 20; o.size = PJ_TEXT_SIZE; o.argb = st == -1 ? 0xffced3deu : 0xff4a5057u; e (c, &o);
            o.text = "TO USB"; o.y = b.getY() + 50; o.size = 13; o.argb = st == -1 ? 0xff8a949cu : 0xff3a4047u; e (c, &o);
        }
    }
    void tapJam()
    {
        if (app.jam == nullptr) return;
        if (app.jam->running()) { app.jam->stop(); repaintAll(); return; }     // the shell says where the file is
        if (app.jam->busy()) return;
        if (! usbThere()) { popup ("REC JAM", "USB storage is not connected."); return; }
        const auto name = fops::fatName (app.project == nullptr || app.project->file == juce::File() ? juce::String ("UNTITLED") : app.project->file.getFileNameWithoutExtension());
        const auto dir = juce::File (prj::usbRoot()).getChildFile ("RenderedAudio").getChildFile (name).getChildFile ("Jam");
        if (const auto err = app.jam->start (dir); err.isNotEmpty()) { popup ("REC JAM", err); return; }
        logLine ("jam: recording to " + dir.getFullPathName());
        repaintAll();
    }

    // ---------------------------------------------------------------- render
    void startRender()
    {
        if (app.project == nullptr || app.seq == nullptr) { message ("No project is loaded."); return; }
        if (app.jam != nullptr && app.jam->busy()) { message ("Stop the jam recording first."); return; }   // [jamrec] RENDER stops the song
        if (! master && tracks == 0 && outs == 0) { message ("Select what to render."); return; }
        if (dest == 1 && ! usbThere()) { message ("USB storage is not connected."); return; }
        if (app.engine.isPlaying()) app.setPlaying (false);
        const bool arr = mode == 1;
        auto* song = app.song;
        if (arr && (song == nullptr || song->arrangement.size() == 0)) { message ("The arrangement is empty."); return; }
        songWasOn = song != nullptr && song->isOn();
        if (song != nullptr && song->isOn() != arr) song->setOn (arr);
        // length: PATTERN = the current pattern once at the current tempo; ARRANGEMENT = until it stops by itself
        const double sps = 44100.0 * 60.0 / juce::jmax (20.0, app.model.bpm) / 4.0;
        length = arr ? 0 : (juce::int64) std::llround (app.seq->patternLengthOf (app.seq->currentScene(), app.seq->currentPattern()) * sps);
        // [uipolish] ARRANGEMENT: its computed length drives the progress (it used to show seconds mod 100: 0..99 % again
        // and again, "it seems to be a loop") and a safety stop 5 % + 2 s after it, in case the transport never stops
        expected = arr ? (juce::int64) std::llround (song->totalSeconds (app.model.bpm) * 44100.0) : length;
        const auto root = juce::File (dest ? prj::usbRoot() : prj::internalRoot());
        // stock (emulator): RenderedAudio/<project>/Pattern/S01P01_Out1_2_Master.wav, S01P01_Track01.wav (same name
        // again = overwritten); ARRANGEMENT folder / names UNVERIFIED (stock greys it without an arrangement)
        // [renderdir] ours keeps every render: one folder per take inside Pattern / Arrangement (file names as stock),
        // "2026-12-19_1432" (+ _2, _3 in the same minute) with network time, "Render_0007" while the time is estimated.
        // Not created here: toWav makes it, so a refused render leaves no empty folder and uses no take number.
        const auto base = fops::fatName (app.project->file == juce::File() ? juce::String ("UNTITLED") : app.project->file.getFileNameWithoutExtension());
        const auto modeDir = root.getChildFile ("RenderedAudio").getChildFile (base).getChildFile (arr ? "Arrangement" : "Pattern");
        std::vector<std::string> taken;
        for (const auto& e : juce::RangedDirectoryIterator (modeDir, false, "*", juce::File::findFilesAndDirectories))
            taken.push_back (e.getFile().getFileName().toStdString());
        auto& clk = nettime::Clock::get();
        const auto dir = modeDir.getChildFile (juce::String (timecore::renderFolder (clk.synced(), clk.localNow(), taken)));
        const auto stamp = arr ? juce::String ("Arrangement")
                               : "S" + juce::String (app.seq->currentScene() + 1).paddedLeft ('0', 2) + "P" + juce::String (app.seq->currentPattern() + 1).paddedLeft ('0', 2);
        uint32_t stems = master ? 1u : 0u;
        for (int t = 0; t < 16; ++t) if (tracks >> t & 1u) stems |= 1u << (1 + t);
        for (int o = 0; o < 3; ++o) if (outs >> o & 1u) stems |= 1u << (17 + o);                 // [tidy3]
        if (dest == 0)                                   // [knobfiles] internal storage is small: refuse what would fill it
        {                                                // (raw float temp 8 B + 24-bit WAV 6 B per frame and stem)
            int n = 0; for (int s = 0; s < rnd::kStems; ++s) n += (stems >> s) & 1u;
            const juce::int64 frames = arr ? expected : length;   // [uipolish] ARRANGEMENT: its computed length now
            if (m2u::wouldFill (root, frames * n * 14))
            {
                if (song != nullptr && song->isOn() != songWasOn) song->setOn (songWasOn);
                message ("Not enough internal storage: " + fops::sizeText (root.getParentDirectory().getBytesFreeOnVolume()) + " free. Render to USB.");
                return;
            }
        }
        static const char* outName[3] = { "Out3_4", "Out5_6", "Out7_8" };
        for (int s = 0; s < rnd::kStems; ++s)
            names[s] = dir.getChildFile (stamp + "_" + (s == 0 ? juce::String ("Out1_2_Master") : s >= 17 ? juce::String (outName[s - 17])
                                                        : "Track" + juce::String (s).paddedLeft ('0', 2)) + ".wav");
        tap = std::make_unique<rnd::Tap> (stems, root.getChildFile (".sp16render"));
        for (int t = 0; t < 16; ++t)                                                              // [tidy3] OUT ASSIGN
            tap->route[t] = (uint8_t) trackmix::assign (app, t);                       // [testerfix] stock's TrackRoutingData
        tap->stopAt = length;
        tap->startMono = nettime::monoNow();                                                      // [clock]
        phase = 0; cancel = false;
        app.engine.setRenderTap (tap.get());
        setPop (POP_PROGRESS, "RENDERING", "");                          // stock: percent, bar, CANCEL
        pop.buttons[0] = "CANCEL";
        logLine ("render: start " + juce::String (arr ? "arrangement" : "pattern") + ", " + juce::String (length) + " frames, stems 0x"
                 + juce::String::toHexString ((int) stems));
        app.setPlaying (true);
    }

    void finishRender (bool cancelled)
    {
        if (tap == nullptr) return;
        tap->open = false;
        app.engine.waitAudioBlock(); app.engine.waitAudioBlock();
        app.engine.setRenderTap (nullptr);
        app.engine.waitAudioBlock(); app.engine.waitAudioBlock();
        if (app.engine.isPlaying() || app.model.playing) app.setPlaying (false);
        if (app.song != nullptr && app.song->isOn() != songWasOn) app.song->setOn (songWasOn);
        const auto got = tap->frames.load();
        const int dropped = tap->dropped.load();
        juce::String err;
        if (cancelled) err = tap->finish (got, 0, names);                  // [tidy3] stock keeps the partial WAVs
        else err = tap->finish (length > 0 ? length : (tailFrom > 0 ? tailFrom : got), remainder, names);
        tap.reset();
        closePop();
        if (dropped > 0) logLine ("render: " + juce::String (dropped) + " frames dropped (writer too slow)");
        if (cancelled) { logLine ("render: cancelled, " + juce::String (got) + " frames kept"); return; }   // [tidy3] no message (stock)
        logLine ("render: " + juce::String (got) + " frames -> " + names[0].getParentDirectory().getFullPathName() + (err.isEmpty() ? "" : " ERROR " + err));
        message (err.isEmpty() ? "Rendering successfully." : "Rendering failure.");
    }

    // ---------------------------------------------------------------- popups
    void setPop (int kind, const juce::String& t, const juce::String& l)
    {
        pop = {}; pop.kind = kind; popTitle = t; popLine = l; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLine.toRawUTF8();

        repaintAll();
    }
    void popup (const juce::String& t, const juce::String& l) { setPop (POP_MESSAGE, t, l); pop.buttons[0] = "OK"; logLine (t + ": " + l); }   // [jamrec]
    void message (const juce::String& l) { setPop (POP_MESSAGE, "RENDERING", l); pop.buttons[0] = "OK"; logLine ("RENDER AUDIO: " + l); }   // stock title
    void closePop() { pop.kind = POP_NONE; repaintAll(); }
};
