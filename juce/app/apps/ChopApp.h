// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [chop] UTILITY > SYSTEM > APPS > CHOP: slice and process LONG recordings (a 3-10 minute track, a jam, a vinyl rip) into short
// samples for projects (which keep stock's 32 s per-sample limit). Core: Chop.h (streamed source, peaks, onsets, tempo,
// process, export, preview player); document + model: ChopView.h; drawing: src/chop.c (SET SLICE's look).
// Pages:
//  - OPEN: a file list in the UTILITY look (INTERNAL PIONEER DJ SAMPLER, the whole USB stick): folders + WAV / AIFF /
//    FLAC / MP3; big knob = cursor, push = open the folder / the file; BACK = up. Also reached by "OPEN IN CHOP" (SHIFT +
//    push menu) from BROWSE and FILES (BACK then returns there). Opening = one pass on a worker with progress, BACK cancels.
//  - main page: L / R lanes (zoomable) + overview; ADD SLICE / DELETE SLICE / AUTO SLICE / MARK, OPEN / PROCESS / EXPORT.
//    [chopslicer] view and controls as stock PLAYBACK > SET SLICE (docs/SET_SLICE.md, CHOP column): big knob = zoom x2 a
//    detent about the selected slice's start (level 0 = whole file; the view does not follow selections); push = ADD
//    SLICE at POSITION (ours; stock: nothing), SHIFT + push (or a tap on the file box) = the menu (play modes, loop, mark
//    all / none, zoom, snap, clear, info). Knobs: SLICE No. / POSITION / START / END / AREA (the 16-pad window, one
//    slice a detent) / VOLUME (ours). PLAY = preview from POSITION (SHIFT + PLAY = from the start), STOP = stop. Pad k =
//    slice AREA + k: plays it (processed as it will export; LOOP in the menu) and selects it; SHIFT + pad = mark /
//    unmark. Playhead black + white 2 px, POSITION black + green 2 px. Touch: the overview grabs / centres the zoom box
//    (stock); dragging a slice line moves it, dragging elsewhere scrolls (ours; stock: detail touches do nothing).
//  - AUTO SLICE: TRANSIENT (sensitivity, min length) / BPM GRID (detected tempo + first beat, every 4 bars .. 1 step,
//    nudge) / EQUAL (N parts); zero-crossing snap; up to 999 slices (pads in pages of 16).
//  - [slice1] slice 1's START moves too (knob 3 / line drag / snap): the frames before it are in no slice (not exported);
//    AUTO SLICE and CLEAR SLICES keep it and slice the rest from it (docs/SET_SLICE.md)
//  - PROCESS (per slice, the marked ones or all; non-destructive until export): gain, normalize, fade in / out,
//    reverse, trim silence, mono / stereo, time stretch to the project BPM and pitch (WSOLA, Stretch.h).
//  - EXPORT: all or marked slices as <name>_01.wav .. into <Samples>/<name>_chops on USB or INTERNAL, at the source's
//    bit depth (unprocessed = bit exact), temp + rename, refused when the target would fill; slices over the sample limit
//    (prj::overSampleLimit: 32 s, or the MAX SAMPLE LENGTH setting once it exists) are
//    exported with a warning; then optionally LOAD TO TRACK n (the slices joined into one <name>_chain.wav with its
//    SET SLICE grid, within the sample limit, <= 64 slices; loaded through prj::loadSample, the normal decode path) or MAKE KIT (slices 1-16 onto tracks 1-16 of the current scene).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../ChopView.h"
#include "../SliceGrid.h"
#include "../SampleEdit.h"                         // [zeroall] ZERO SNAP on the knobs too
#include "../pages/SampleTools.h"
#include "../pages/TrackShared.h"                  // tracks::track
#include "../pages/SamplingPages.h"                // smpui::NameKeys (keyboard)
#include "AppRegistry.h"
#include "../DirCount.h"                           // [chopslicer] folder item counts (as FILES)
extern "C" {
#include "../../../src/project.h"
#include "../../../src/threads.h"
#include "../../../src/listwin.h"
}

class ChopApp final : public Page
{
public:
    using Page::Page;
    ~ChopApp() override { shutdown(); }
    const char* title() const override { return mode == Mode::Main ? "UTILITY > SYSTEM > APPS > CHOP" : "UTILITY > SYSTEM > APPS > CHOP > OPEN"; }

    void enter() override
    {
        formats.registerBasicFormats();
        origin = apps::returnPage(); apps::returnPage() = -1;
        originApp = apps::returnApp(); apps::returnApp() = -1;
        const auto f = apps::pendingFile(); apps::pendingFile() = juce::File();
        for (auto root : { R.internal, R.usb })                                // scratch files a crash left behind
            for (auto& s : root.getChildFile (".sp16chop").findChildFiles (juce::File::findFiles, false, ".chop_*.wav")) s.deleteFile();
        u = {}; u.home = &app.model;                                          // (the list model is drawn under any popup)
        dircount::shared().invalidate();                                      // [chopslicer] counts fresh on every visit
        if (f.existsAsFile())                                                 // OPEN IN CHOP: its folder under the progress
        {
            showList (f.getParentDirectory());
            for (int i = 0; i < (int) rows.size(); ++i) if (rows[(size_t) i].file == f) { cursor = i; showRows(); }
            startOpen (f);
        }
        else showList (lastDir().isDirectory() ? lastDir() : juce::File());
    }
    void leave() override { shutdown(); }
    const chop::Doc& document() const { return doc; }                         // [zeroall] Mac tests
    bool wantsPads() const override { return mode == Mode::Main && doc.A != nullptr; }
    bool popupOpen() const override { return sh.open || pop.kind != POP_NONE; }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        if (mode == Mode::Main && dirty) rebuild();
        r.run (g, [this] (emit_fn e, void* c)
        {
            if (mode == Mode::List)
            {
                utility_walk (&u, e, c);
                skin_sliced ("p0401_listtitle", nullptr, 18, 108, 764, 28, e, c);
                draw_op_t o {};
                o.kind = OP_TEXT; o.text = listTitle.toRawUTF8(); o.x = 39; o.y = 108 + UTIL_TEXT_BASE; o.w = 720; o.h = 28;
                o.size = UTIL_TEXT_SIZE; o.xscale = UTIL_TEXT_XSCALE; o.argb = 0xffffffff; o.ellipsis = 1;
                e (c, &o);
                walkCounts (e, c);                                            // [chopslicer]
            }
            else { chop_walk (&m, e, c); if (app.settings.zeroSnap && doc.A != nullptr) setools::zeroSnapMark (e, c, CHV_X + CHV_W); }   // [zeroall]
            if (sh.open) sh.walk (e, c);
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);
        });
    }

    // [chopslicer] a folder row's item count in the value cell, right-aligned grey (FILES' walkCounts; worker-counted)
    void walkCounts (emit_fn e, void* c)
    {
        static char buf[UTIL_VISIBLE][16];
        for (int i = 0; i < UTIL_VISIBLE && top + i < (int) rows.size(); ++i)
        {
            const auto& r = rows[(size_t) (top + i)];
            if (r.kind != LKind::Dir && (r.kind != LKind::Place || ! r.file.isDirectory())) continue;
            const int n = dircount::shared().get (r.file);
            if (n < 0) continue;
            std::snprintf (buf[i], sizeof buf[i], "%d", n);
            const auto o = chop::listCountOp (i, buf[i]);
            e (c, &o);
        }
    }

    // ------------------------------------------------------------------------------------------------ buttons
    bool button (const char* n, bool down) override
    {
        if (kbd_shift (&pop, n, down)) repaintAll();
        const bool sel = ! std::strcmp (n, "selector"), back = ! std::strcmp (n, "back");
        const bool play = ! std::strcmp (n, "play"), stopB = ! std::strcmp (n, "stop");
        if (! down) return sel || back || (mode == Mode::Main && (play || stopB));
        if (job != nullptr) { if (back) job->cancel = true; return true; }
        if (pop.kind != POP_NONE)
        {
            if (back) closePop();
            else if (sel) popOk();
            return true;
        }
        if (sh.open)
        {
            if (back) { if (sh.editing) { sh.editing = false; repaintAll(); } else closeSheet(); return true; }
            if (sel) { sheetPress(); return true; }
            return play || stopB ? mainButton (n) : true;
        }
        if (mode == Mode::List)
        {
            if (sel) { listPress(); return true; }
            if (back) return listBack();
            return false;
        }
        if (back) { stopPreview(); if (origin >= 0 || originApp >= 0) return leaveApp(); goList(); return true; }   // opened from BROWSE / FILES: back there
        if (sel) { if (app.held ("shift")) openMenu(); else addAtCursor(); return true; }
        return mainButton (n);
    }
    bool mainButton (const char* n)
    {
        if (doc.A == nullptr) return false;
        if (! std::strcmp (n, "play")) { if (app.held ("shift")) playPath (0, doc.frames(), false); else playPath (doc.cursor, doc.frames(), false); return true; }
        if (! std::strcmp (n, "stop")) { stopPreview(); return true; }
        return false;
    }

    // ------------------------------------------------------------------------------------------------ knobs
    void encoders (const panel_state_t& ps) override
    {
        if (pop.kind != POP_NONE || job != nullptr) return;
        const int d6 = ps.enc_delta[6];
        if (sh.open) { if (d6) { if (sh.editing) sheetChange (d6); else sh.move (d6); repaintAll(); } return; }
        if (mode == Mode::List) { if (d6) listMove (d6); return; }
        if (doc.A == nullptr) return;
        const bool shift = app.held ("shift");
        bool ch = false;
        // [chopslicer] SET SLICE (docs/SET_SLICE.md): big knob = zoom x2 a detent about the selected start (SHIFT + turn
        // = stock's amplitude zoom: not built, ignored); SLICE No. / POSITION / START / END / AREA; the view never follows
        if (d6 != 0 && ! shift) ch = doc.zoomStep (d6);
        if (const int d = ps.enc_delta[0]) { doc.select (doc.sel + (d > 0 ? 1 : -1)); ch = true; }
        const juce::int64 step = (juce::int64) encaccel_pos_step (doc.f1 - doc.f0, CHV_W, shift ? 1 : 0);
        if (const int d = ps.enc_fast[1]) { const auto from = doc.addPoint(); if (doc.movePosition (d, step)) { snapPosition (from); posExact = shift; ch = true; } }
        if (const int d = ps.enc_fast[2]) { const auto cur = doc.b[(size_t) doc.sel]; doc.move (doc.sel, snapKnob (cur, cur + d * step)); ch = true; }   // [slice1] slice 1 too
        if (const int d = ps.enc_fast[3]; d != 0 && doc.sel + 1 < doc.count()) { const auto cur = doc.b[(size_t) doc.sel + 1]; doc.move (doc.sel + 1, snapKnob (cur, cur + d * step)); ch = true; }
        if (const int d = ps.enc_fast[4] != 0 ? ps.enc_fast[4] : ps.enc_delta[4]) { doc.moveWindow (d); ch = true; }   // one slice a detent (stock); fast turns go further (ours: up to 999 slices)
        if (const int d = ps.enc_delta[5]) { volume = juce::jlimit (0, 127, volume + d); if (player) player->setGain (gainOf (volume)); ch = true; }
        if (ch) changed();
    }

    // ------------------------------------------------------------------------------------------------ touch
    TouchTarget touchTarget (int x, int y) override
    {
        if (job != nullptr || pop.kind != POP_NONE || sh.open) return {};
        if (mode == Mode::List) return TouchTarget::button ({ 0, 0, SCREEN_W, SCREEN_H });
        const int h = chop_hit (x, y);
        if (h >= 1 && h <= 9) { int rx, ry, rw, rhh; chop_hit_rect (h, &rx, &ry, &rw, &rhh); return TouchTarget::button ({ rx, ry, rw, rhh }); }
        return {};
    }
    bool touch (int x, int y) override
    {
        if (job != nullptr) return true;
        if (pop.kind != POP_NONE)
        {
            char key[96];
            if (pop.kind == POP_PROGRESS || ! popup_hit (&pop, x, y, key, sizeof key)) return true;
            const juce::String k (key);
            if (k == "bt_1_p0001_genbtn") closePop();
            else if (k == "bt_2_p0001_genbtn") popOk();
            else if (pop.kind == POP_NAME && smpui::NameKeys::key (pop, k)) repaintAll();
            return true;
        }
        if (sh.open)
        {
            const int r = sh.rowAt (x, y);
            if (r == -2 || r == -3) closeSheet();
            else if (r >= 0) { if (r == sh.cursor) sheetPress(); else { sh.cursor = r; sh.editing = false; } }
            repaintAll();
            return true;
        }
        if (mode == Mode::List)
        {
            if (y >= UTIL_Y0 && y < UTIL_Y0 + UTIL_VISIBLE * UTIL_ROW_H && x >= 18 && x < 768)
            {
                const int r = top + (y - UTIL_Y0) / UTIL_ROW_H;
                if (r < (int) rows.size() && rows[(size_t) r].kind != LKind::Header) { if (r == cursor) listPress(); else { cursor = r; showRows(); } }
            }
            return true;
        }
        switch (chop_hit (x, y))
        {
            case 1: addAtCursor(); return true;
            case 2: if (doc.remove (doc.sel)) { logLine ("chop: delete slice, " + juce::String (doc.count()) + " slices"); changed(); } return true;
            case 3: if (doc.A) openAuto(); return true;
            case 4: if (doc.A && doc.count() > 0) { doc.marked[(size_t) doc.sel] ^= 1; changed(); } return true;
            case 5: goList(); return true;
            case 6: if (doc.A) openProcess(); return true;
            case 7: if (doc.A) openExport(); return true;
            case 8: goList(); return true;
            case 9: if (doc.A) openMenu(); return true;
            case 10:
            {
                if (doc.A == nullptr) return true;
                // [chopslicer] stock SET SLICE: detail taps do nothing; ours keeps dragging a slice line (CHOP edit)
                if (const int k = chop_line_at (&m, x, y); k >= 0) { doc.drag = k; grabDx = x - doc.toX ((double) doc.b[(size_t) k]); grabX = x; dragMoved = false; changed(); return true; }
                dragX = x; scrolling = true;                                  // ours: a drag scrolls (a tap does nothing, as stock)
                return true;
            }
            case 11:                                                          // [chopslicer] stock: grab / centre the zoom box
                if (doc.A == nullptr) return true;
                doc.overviewDown (x); panning = doc.zoom > 0; changed();
                return true;
            default: return false;
        }
    }
    bool touchDrag (int x, int) override
    {
        if (doc.A == nullptr || mode != Mode::Main) return false;
        if (doc.drag >= 0)
        {   // [slice1] a tap (no movement) leaves the line where it is (slice 1's start at 0 too)
            if (! dragMoved && x == grabX) return true;
            dragMoved = true; doc.move (doc.drag, doc.fromX (x - grabDx)); changed(); return true;
        }
        if (panning) { doc.overviewDrag (x); changed(); return true; }
        if (scrolling && x != dragX) { doc.scrollBy (-(x - dragX) * doc.framesPerPx()); dragX = x; changed(); return true; }
        return false;
    }
    void touchUp() override
    {
        if (doc.drag >= 0)
        {
            if (dragMoved && app.settings.zeroSnap && doc.A) if (auto r = reader()) doc.move (doc.drag, chop::zeroCross (*r, doc.b[(size_t) doc.drag], doc.frames()));
            if (dragMoved) logLine ("chop: slice line " + juce::String (doc.drag + 1) + " moved to " + juce::String (doc.b[(size_t) doc.drag]));
            else if (doc.drag < doc.count()) { doc.select (doc.drag); logLine ("chop: slice " + juce::String (doc.drag + 1) + " selected (zoom anchor)"); }   // [touchtap] a tap on a line = the zoom anchor
            doc.drag = -1; changed();
        }
        panning = false; scrolling = false;
    }

    void pad (int index, float velocity) override
    {
        if (doc.A == nullptr || velocity <= 0.0f) return;
        const int k = doc.padSlice (index);                                   // [chopslicer] pad k = window + k (AREA)
        if (k < 0) return;
        if (app.held ("shift")) { doc.marked[(size_t) k] ^= 1; changed(); return; }
        doc.select (k); changed();                                            // stock: selects it, the view stays
        audition (k);
    }

    void tick() override
    {
        if (mode == Mode::List)                                               // [chopslicer] a count came in
            if (const int g = dircount::shared().gen(); g != countGen) { countGen = g; repaint ({ 18, UTIL_Y0, 764, UTIL_VISIBLE * UTIL_ROW_H }); }
        if (job != nullptr)
        {
            if (pop.kind == POP_PROGRESS && pop.progress != job->percent()) { pop.progress = job->percent(); repaintAll(); }
            if (job->finished.load())
            {
                auto j = job; job.reset();
                dircount::shared().invalidate();                              // [chopslicer] an export made folders / files
                auto then = std::move (jobDone); jobDone = nullptr;
                if (pop.kind == POP_PROGRESS) closePop();
                if (then) then (*j);
            }
        }
        if (regionJob != nullptr && regionJob->finished.load())
        {
            regionJob.reset();
            if (regionNext != nullptr) { reg = std::move (*regionNext); regionNext.reset(); changed(); }
        }
        if (mode == Mode::Main && doc.A != nullptr)
        {
            if (doc.needsRegion() && regionJob == nullptr && ! ((double) reg.a <= doc.f0 && (double) (reg.a + reg.n) >= doc.f1)) loadRegion();
            if (player != nullptr)
            {
                const double p = player->position();
                if ((p < 0) != (doc.play < 0) || std::abs (p - doc.play) >= juce::jmax (1.0, doc.framesPerPx()))
                {
                    doc.play = p;
                    m.play_x = p >= 0 && p >= doc.f0 && p < doc.f1 ? doc.toX (p) : -1;
                    m.ov_play_x = p >= 0 ? CHV_X + juce::jlimit (0, CHV_W - 1, (int) (p * CHV_W / (double) doc.frames())) : -1;
                    repaint ({ 145, 105, 610, 285 });
                }
            }
        }
        if (pendingKit >= 0 && job == nullptr) kitStep();
        auditionReady();
    }

private:
    enum class Mode { List, Main } mode = Mode::List;
    enum class LKind { Header, Place, Dir, File };
    struct LRow { LKind kind; juce::String label, value; juce::File file; };
    enum class SheetKind { None, Auto, Process, Export, Menu } sk = SheetKind::None;

    const fops::Roots R = fops::unitRoots();
    juce::AudioFormatManager formats;
    int origin = -1, originApp = -1;
    // list
    std::vector<LRow> rows;
    int cursor = 0, top = 0, countGen = -1;
    utility_model_t u {};
    juce::String listTitle;
    juce::File listDir;
    // main
    chop::Doc doc;
    chop_model_t m {};
    juce::String nameText, infoText;
    bool dirty = true;
    chop::Region reg;
    std::shared_ptr<fops::Job> regionJob;
    std::shared_ptr<chop::Region> regionNext;
    std::unique_ptr<chop::Player> player;
    struct Hook final : Engine::ExtraSource { chop::Player* p = nullptr; void render (float* L, float* R2, int n) noexcept override { p->render (L, R2, n); } } hook;
    bool hooked = false;
    int volume = 100, grabDx = 0, dragX = 0, grabX = 0;
    bool dragMoved = false;                                                   // [slice1] the grabbed line was dragged
    bool panning = false, scrolling = false, loop = false;
    bool posExact = false;                                                    // [zeroall] POSITION last moved with SHIFT: ADD cuts exactly there
    std::shared_ptr<juce::AudioBuffer<float>> audBuf, audOut;
    std::shared_ptr<fops::Job> audJob;
    bool audLoop = false;
    // auto slice settings
    int autoMode = 0, sens = 50, minMs = 100, everyIdx = 4, parts = 16, nudgeMs10 = 0;
    double bpm = 0.0;
    // process settings
    int applyTo = 0;                                   // 0 the slice, 1 marked, 2 all
    // export settings
    int exAll = 1, exUsb = 1, exAfter = 0, exTrack = 0;
    juce::String exFolder;
    int pendingKit = -1;
    std::vector<std::pair<juce::File, std::shared_ptr<SampleData>>> kit;
    // jobs + popups
    std::shared_ptr<fops::Job> job;
    std::function<void (fops::Job&)> jobDone;
    popup_t pop {};
    juce::String popTitle, popLines[8];
    std::function<void()> onOk;
    std::function<void (const juce::String&)> onName;
    chop::Sheet sh;

    static constexpr struct { const char* name; double beats; } kEvery[] = {
        { "4 BARS", 16 }, { "2 BARS", 8 }, { "1 BAR", 4 }, { "2 BEATS", 2 }, { "1 BEAT", 1 }, { "1/2 BEAT", 0.5 }, { "1 STEP", 0.25 } };
    static juce::File& lastDir() { static juce::File d; return d; }
    static float gainOf (int v) { return v <= 0 ? 0.0f : juce::Decibels::decibelsToGain ((v - 100) * 0.3f); }
    std::unique_ptr<juce::AudioFormatReader> reader() { return doc.A != nullptr ? doc.A->src.reader (formats) : nullptr; }
    void changed() { dirty = true; repaintAll(); }
    juce::File stickRoot() const { return R.usb.getParentDirectory(); }
    bool haveStick() const { return R.usb != juce::File() && stickRoot().isDirectory() && stickRoot() != juce::File ("/"); }

    // ================================================================================================ OPEN list
    void showList (const juce::File& d)
    {
        mode = Mode::List; rows.clear();
        if (d == juce::File() || ! d.isDirectory())
        {
            listTitle = "APPS > CHOP > OPEN";
            rows.push_back ({ LKind::Header, "INTERNAL   " + fops::sizeText (fops::space (R.internal).freeBytes) + " free", {}, {} });
            rows.push_back ({ LKind::Place, "PIONEER DJ SAMPLER", R.internal.isDirectory() ? "FOLDER" : "(not made yet)", R.internal });   // [chopslicer] FILES' columns
            rows.push_back ({ LKind::Header, "USB   " + (haveStick() ? fops::sizeText (fops::space (stickRoot()).freeBytes) + " free" : juce::String ("(no stick)")), {}, {} });
            if (haveStick()) rows.push_back ({ LKind::Place, "USB STICK", "FOLDER", stickRoot() });
            listDir = juce::File();
        }
        else
        {
            listDir = d; lastDir() = d;
            const bool in = d.isAChildOf (R.internal) || d == R.internal;
            const auto rel = in ? d.getRelativePathFrom (R.internal.getParentDirectory()) : d == stickRoot() ? juce::String() : d.getRelativePathFrom (stickRoot());
            listTitle = (juce::String (in ? "INTERNAL" : "USB") + (rel.isEmpty() || rel == "." ? juce::String() : " > " + rel)).replace ("/", " > ");
            auto all = d.findChildFiles (juce::File::findFilesAndDirectories, false, "*");
            all.removeIf ([] (const juce::File& f) { return f.getFileName().startsWithChar ('.') || (! f.isDirectory() && ! chop::isAudio (f)); });
            std::sort (all.begin(), all.end(), [] (const juce::File& a, const juce::File& b)
            {
                if (a.isDirectory() != b.isDirectory()) return a.isDirectory();
                return a.getFileName().compareNatural (b.getFileName()) < 0;
            });
            for (auto& f : all) rows.push_back ({ f.isDirectory() ? LKind::Dir : LKind::File, f.getFileName(), chop::listValue (f), f });   // [chopslicer] FOLDER
            if (rows.empty()) rows.push_back ({ LKind::Header, "(no folders or WAV / AIFF / FLAC / MP3 files here)", {}, {} });
        }
        cursor = 0; top = 0;
        while (cursor + 1 < (int) rows.size() && rows[(size_t) cursor].kind == LKind::Header) ++cursor;
        showRows();
    }
    void showRows()
    {
        u = {}; u.home = &app.model;
        top = listwin_follow (cursor, top, (int) rows.size(), UTIL_VISIBLE);
        u.cursor = cursor - top;
        static char labels[UTIL_VISIBLE][140];
        for (int i = 0; i < UTIL_VISIBLE && top + i < (int) rows.size(); ++i)
        {
            const auto& r = rows[(size_t) (top + i)];
            std::snprintf (labels[i], sizeof labels[i], "%s", r.label.toRawUTF8());   // [chopslicer] as FILES (FOLDER column, no "> ")
            u.rows[i].label = labels[i];
            u.rows[i].header = r.kind == LKind::Header ? 1 : 0;
            std::snprintf (u.rows[i].value, sizeof u.rows[i].value, "%s", r.value.toRawUTF8());
            u.n = i + 1;
        }
        repaintAll();
    }
    void listMove (int d)
    {
        int c = cursor;
        for (int k = 0; k < std::abs (d); ++k)
        {
            int n = c + (d > 0 ? 1 : -1);
            while (n >= 0 && n < (int) rows.size() && rows[(size_t) n].kind == LKind::Header) n += d > 0 ? 1 : -1;
            if (n < 0 || n >= (int) rows.size()) break;
            c = n;
        }
        cursor = c; showRows();
    }
    void listPress()
    {
        if (cursor >= (int) rows.size()) return;
        const auto r = rows[(size_t) cursor];
        if (r.kind == LKind::Place || r.kind == LKind::Dir) showList (r.file);
        else if (r.kind == LKind::File) startOpen (r.file);
    }
    bool listBack()
    {
        if (listDir != juce::File())
        {
            const auto p = listDir.getParentDirectory();
            const bool atRoot = listDir == R.internal || listDir == stickRoot();
            const auto from = listDir;
            showList (atRoot ? juce::File() : p);
            for (int i = 0; i < (int) rows.size(); ++i) if (rows[(size_t) i].file == from) { cursor = i; showRows(); }
            return true;
        }
        if (doc.A != nullptr) { mode = Mode::Main; changed(); return true; }   // back to the open file
        return leaveApp();
    }
    bool leaveApp()
    {
        if (originApp >= 0)                                                   // back to the app it came from (FILES)
        {
            AppContext* a = &app; const int ap = originApp;
            juce::MessageManager::callAsync ([a, ap] { if (! a->go) return; apps::pending() = ap; a->go (PageId::Utility); a->go (PageId::App); });
            return true;
        }
        if (origin >= 0)                                                      // deferred: going away destroys this page
        {
            AppContext* a = &app; const auto o = (PageId) origin;
            juce::MessageManager::callAsync ([a, o] { if (a->go) a->go (o); });
            return true;
        }
        return false;                                                         // AppHost: UTILITY
    }
    void goList()
    {
        stopPreview();
        if (sh.open) closeSheet();
        showList (listDir.isDirectory() ? listDir : doc.A != nullptr ? doc.A->src.file.getParentDirectory() : juce::File());
        if (doc.A != nullptr) for (int i = 0; i < (int) rows.size(); ++i) if (rows[(size_t) i].file == doc.A->src.file) { cursor = i; showRows(); }
    }

    // ================================================================================================ open a file
    juce::File scratchDir (const juce::File& f) const
    {
        const bool usb = haveStick() && f.isAChildOf (stickRoot());
        return (usb ? R.usb : R.internal).getChildFile (".sp16chop");
    }
    void startOpen (const juce::File& f)
    {
        stopPreview();
        chop::OpenOptions o; o.scratchDir = scratchDir (f);
        auto out = std::make_shared<std::shared_ptr<chop::Analysis>>();
        progress ("OPEN", f.getFileName());
        logLine ("chop: open " + f.getFullPathName() + " (" + fops::sizeText (f.getSize()) + ")");
        run ([out, f, o] (fops::Job& j) { thread_role ("worker"); *out = chop::open (f, o, j); },
             [this, out, f] (fops::Job& j)
             {
                 if (*out == nullptr) { if (! j.cancel.load()) message ("OPEN", j.error.isNotEmpty() ? j.error : juce::String ("Cannot open the file.")); logLine ("chop: open " + juce::String (j.cancel.load() ? "cancelled" : "failed: " + j.error)); return; }
                 dropScratch();
                 doc.reset (*out);
                 reg = {}; regionNext.reset();                                  // an old file's region never draws here
                 if (regionJob != nullptr) { regionJob->cancel = true; regionJob.reset(); }
                 bpm = doc.A->bpm; nudgeMs10 = 0;
                 exFolder = fops::fatName (f.getFileNameWithoutExtension()) + "_chops";
                 exUsb = haveStick() ? 1 : 0;
                 ensurePlayer();
                 player->setSource (doc.A);
                 const auto& s = doc.A->src;
                 logLine ("chop: opened " + s.format + " " + juce::String (s.bits) + "-bit " + juce::String (s.rate, 0) + " Hz " + juce::String (s.ch) + " ch, "
                          + chop::timeText (s.seconds()) + ", " + (s.ram != nullptr ? "held in RAM" : s.scratch ? "decoded to a scratch WAV, streamed" : "streamed from disk")
                          + ", memory " + fops::sizeText ((juce::int64) doc.A->memBytes()) + " (peaks " + fops::sizeText ((juce::int64) doc.A->peaks.bytes())
                          + ", onsets " + fops::sizeText ((juce::int64) doc.A->env.bytes()) + ", preview ring " + fops::sizeText ((juce::int64) player->ringBytes()) + "), "
                          + (doc.A->bpm > 0 ? "tempo " + juce::String (doc.A->bpm, 2) + " BPM" : juce::String ("no tempo")) + ", " + juce::String (doc.A->ms, 0) + " ms");
                 mode = Mode::Main; changed();
             });
    }
    void ensurePlayer()
    {
        if (player != nullptr) return;
        player = std::make_unique<chop::Player>();
        threads_mlock_range (player->ringData(), player->ringBytes());
        player->setGain (gainOf (volume));
        player->startThread ([] { thread_role ("worker"); });
        hook.p = player.get();
        app.engine.setExtraSource (&hook); hooked = true;
    }
    void dropScratch()
    {
        if (doc.A != nullptr && doc.A->src.scratch)
        {
            if (player != nullptr) player->setSource (nullptr);
            const auto f = doc.A->src.pcm;
            doc.A.reset();
            juce::Thread::sleep (20);                                           // the player's reader lets go
            f.deleteFile();
        }
    }
    void shutdown()
    {
        if (job != nullptr) job->cancel = true;
        if (hooked) { app.engine.setExtraSource (nullptr); app.engine.waitAudioBlock(); app.engine.waitAudioBlock(); hooked = false; }
        if (player != nullptr) { player->stopThread(); player.reset(); }
        if (regionJob != nullptr) { regionJob->cancel = true; }
        if (job != nullptr) { const auto t0 = juce::Time::getMillisecondCounter(); while (! job->finished.load() && juce::Time::getMillisecondCounter() - t0 < 3000) juce::Thread::sleep (5); job.reset(); }
        dropScratch();
        doc.A.reset();
    }

    // ================================================================================================ main page model
    void rebuild()
    {
        dirty = false;
        infoText = info();
        chop::fillModel (m, doc, &reg, &app.model, nameText, infoText);
        static const char* lt[4] = { "ADD SLICE", "DELETE SLICE", "AUTO SLICE", "MARK" };
        for (int i = 0; i < 4; ++i) m.left_text[i] = lt[i];
        m.left_on[3] = doc.A != nullptr && doc.count() > 0 && doc.marked[(size_t) doc.sel];
        m.info_warn = doc.A != nullptr && prj::overSampleLimit (doc.seconds (doc.sel));
        if (player != nullptr && doc.play >= 0) { m.play_x = doc.play >= doc.f0 && doc.play < doc.f1 ? doc.toX (doc.play) : -1; m.ov_play_x = CHV_X + juce::jlimit (0, CHV_W - 1, (int) (doc.play * CHV_W / juce::jmax (1.0, (double) doc.frames()))); }
        static const char* kl[6] = { "SLICE No.", "POSITION", "START", "END", "AREA", "VOLUME" };   // [chopslicer] SET SLICE + ours
        for (int i = 0; i < 6; ++i) { m.knob[i] = {}; m.knob_label[i] = kl[i]; }
        if (doc.A == nullptr) { for (int i = 0; i < 6; ++i) m.knob[i].dim = 1; return; }
        auto v = [this] (int i, const juce::String& s) { std::snprintf (m.knob[i].value, sizeof m.knob[i].value, "%s", s.toRawUTF8()); };
        const double rate = doc.A->src.rate;
        v (0, juce::String (doc.sel + 1) + "/" + juce::String (doc.count()));
        v (1, "< >");                                                        // [chopslicer] stock SET SLICE: POSITION / AREA show "< >"
        v (2, chop::timeText ((double) doc.b[(size_t) doc.sel] / rate));
        v (3, chop::timeText ((double) doc.b[(size_t) doc.sel + 1] / rate));
        v (4, "< >");
        v (5, juce::String (volume));
        m.knob[5].gauge = 1; m.knob[5].pos = volume / 127.0f;
        m.knob[3].dim = doc.sel + 1 >= doc.count();
    }
    juce::String info() const
    {
        if (doc.A == nullptr) return {};
        const auto& s = doc.A->src;
        const double sl = doc.seconds (doc.sel);
        juce::String t = chop::timeText (s.seconds(), false) + " " + s.format + " " + juce::String (s.isFloat ? 32 : s.bits) + (s.isFloat ? "f" : "") + "/"
                         + juce::String (s.rate / 1000.0, 1) + "k " + (s.ch > 1 ? "ST" : "MONO");
        t += "  S" + juce::String (doc.sel + 1) + " " + juce::String (sl, sl < 10 ? 3 : 1) + "s";
        if (prj::overSampleLimit (sl)) t += " >LIMIT";
        if (doc.markedCount() > 0) t += "  M" + juce::String (doc.markedCount());
        return t;
    }
    // [zeroall] ZERO SNAP = the machine setting PLAYBACK, SAMPLING/EDIT and SET SLICE use too; SHIFT + knob = one frame, no snap.
    // The file is opened for the moment of the scan only (an open file would hold the USB drive).
    static auto fileRead (juce::AudioFormatReader& r) { return [&r] (juce::int64 a, int n, float* l, float* rr) { chop::readFloat (r, a, n, l, rr); }; }
    juce::int64 snapKnob (juce::int64 cur, juce::int64 target)
    {
        if (! app.settings.zeroSnap || app.held ("shift") || target == cur) return target;
        auto r = reader();
        return r != nullptr ? sedit::snapMoveIn (fileRead (*r), doc.frames(), doc.A->src.rate, cur, juce::jlimit<juce::int64> (0, doc.frames(), target)) : target;
    }
    void snapPosition (juce::int64 from)
    {
        const auto t = snapKnob (from, doc.cursor), lo = doc.b[(size_t) doc.sel] + chop::kMinLen, hi = doc.b[(size_t) doc.sel + 1] - chop::kMinLen;
        doc.cursor = juce::jlimit (lo, hi, t);
    }
    void addAtCursor()                                                        // [chopslicer] at POSITION (stock: start + 128 untouched)
    {
        if (doc.A == nullptr) return;
        juce::int64 at = doc.addPoint();
        if (app.settings.zeroSnap && ! (doc.posSet && posExact) && doc.canAdd (at))            // [zeroall] stays inside its slice (was: a cut that snapped onto the start did nothing)
            if (auto r = reader())
            {
                const int k = doc.sliceAt (at);
                at = sedit::snapCutIn (fileRead (*r), doc.frames(), doc.A->src.rate, at, doc.b[(size_t) k] + chop::kMinLen, doc.b[(size_t) k + 1] - chop::kMinLen);
            }
        if (doc.add (at)) { logLine ("chop: add slice at " + juce::String (at) + ", " + juce::String (doc.count()) + " slices"); changed(); }
    }
    void loadRegion()
    {
        const double w = doc.f1 - doc.f0;
        const juce::int64 a = juce::jmax<juce::int64> (0, (juce::int64) (doc.f0 - w)), n = juce::jmin<juce::int64> (doc.frames() - a, (juce::int64) (w * 3) + 2);
        auto A = doc.A;
        auto out = std::make_shared<chop::Region>();
        regionNext = out;
        regionJob = fops::launch ([A, a, n, out] (fops::Job&)
        {
            thread_role ("worker");
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            auto r = A->src.reader (fm);
            out->a = a; out->n = (int) n; out->l.assign ((size_t) n, 0.0f); out->r.assign ((size_t) n, 0.0f);
            if (r != nullptr) chop::readFloat (*r, a, (int) n, out->l.data(), out->r.data());
        });
    }

    // ================================================================================================ preview
    void stopPreview() { if (player != nullptr) player->stop(); doc.play = -1; }
    void playPath (juce::int64 a, juce::int64 b, bool lp)
    {
        if (player == nullptr || b <= a) return;
        player->play (a, b, lp);
        logLine ("chop: play " + chop::timeText ((double) a / doc.A->src.rate) + " .. " + chop::timeText ((double) b / doc.A->src.rate) + (lp ? " loop" : ""));
    }
    double stretchRatio() const { return doc.A != nullptr && (bpm > 0 || doc.A->bpm > 0) && app.model.bpm > 0 ? app.model.bpm / (bpm > 0 ? bpm : doc.A->bpm) : 0.0; }
    void audition (int k)
    {
        const auto a = doc.b[(size_t) k], b = doc.b[(size_t) k + 1];
        const auto& p = doc.proc[(size_t) k];
        if (p.identity() || (double) (b - a) / doc.A->src.rate > 60.0) { playPath (a, b, loop); return; }
        // processed: rendered on a worker (as the export will write it), then played from that buffer
        auto A = doc.A; const double ratio = stretchRatio(); const bool lp = loop;
        auto out = std::make_shared<juce::AudioBuffer<float>>();
        stopPreview();
        audLoop = lp;
        audOut = out;
        audJob = fops::launch ([A, a, b, p, ratio, out] (fops::Job&)
        {
            thread_role ("worker");
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            auto r = A->src.reader (fm);
            if (r == nullptr) return;
            int oc = 2;
            chop::render (*r, A->src, a, b, p, ratio, *out, oc);
            if (std::abs (A->src.rate - chop::Player::kOutRate) > 1.0 && out->getNumSamples() > 1)   // plays at 44.1 kHz
            {
                const double st = A->src.rate / chop::Player::kOutRate;
                const int n = (int) (out->getNumSamples() / st);
                juce::AudioBuffer<float> rs (2, juce::jmax (1, n));
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < n; ++i)
                    {
                        const double f = i * st; const int i0 = (int) f; const float fr = (float) (f - i0);
                        const float x0 = out->getSample (c, i0), x1 = out->getSample (c, juce::jmin (out->getNumSamples() - 1, i0 + 1));
                        rs.setSample (c, i, x0 + (x1 - x0) * fr);
                    }
                *out = std::move (rs);
            }
        });
    }
    void auditionReady()                                                       // tick: the processed slice is there
    {
        if (audJob == nullptr || ! audJob->finished.load()) return;
        audJob.reset();
        if (audOut != nullptr && audOut->getNumSamples() > 0 && player != nullptr) { audBuf = audOut; player->playBuffer (audBuf, 0, audLoop); }
        audOut.reset();
    }

    // ================================================================================================ sheets
    void closeSheet() { sh.open = false; sh.editing = false; sk = SheetKind::None; repaintAll(); }
    void openSheet (SheetKind k, const juce::String& t, bool keepCursor = false)
    {
        const int c = sh.cursor, tp = sh.top;
        sk = k; sh.title = t; sh.rows.clear(); sh.open = true;
        if (! keepCursor) { sh.cursor = 0; sh.top = 0; sh.editing = false; } else { sh.cursor = c; sh.top = tp; }
        fillSheet();
        sh.cursor = juce::jlimit (0, (int) sh.rows.size() - 1, sh.cursor);
        repaintAll();
    }
    void refill() { const int c = sh.cursor, tp = sh.top; sh.rows.clear(); fillSheet(); sh.cursor = juce::jlimit (0, (int) sh.rows.size() - 1, c); sh.top = tp; sh.move (0); repaintAll(); }
    static juce::String onOff (bool b) { return b ? "ON" : "OFF"; }
    void fillSheet()
    {
        if (sk == SheetKind::Auto)
        {
            static const char* modes[] = { "TRANSIENT", "BPM GRID", "EQUAL" };
            sh.add ("MODE", modes[autoMode], 1);
            if (autoMode == 0) { sh.add ("SENSITIVITY", juce::String (sens), 2); sh.add ("MIN LENGTH", juce::String (minMs) + " ms", 3); }
            if (autoMode == 1)
            {
                sh.add ("BPM", bpm > 0 ? juce::String (bpm, 2) + (doc.A && std::abs (bpm - doc.A->bpm) < 1e-6 ? " (found)" : "") : juce::String ("- - -"), 4);
                sh.add ("SLICE EVERY", kEvery[everyIdx].name, 5);
                sh.add ("NUDGE GRID", juce::String (nudgeMs10 / 10.0, 1) + " ms", 6);
            }
            if (autoMode == 2) sh.add ("PARTS", juce::String (parts), 7);
            sh.add ("ZERO SNAP", onOff (app.settings.zeroSnap), 8);
            sh.add ("> SLICE NOW", "replaces the slices", 9, true);
        }
        else if (sk == SheetKind::Process)
        {
            const auto t = targetsOf (applyTo);
            const auto& p = doc.proc[(size_t) t.front()];
            sh.add ("APPLY TO", applyTo == 0 ? "SLICE " + juce::String (doc.sel + 1) : applyTo == 1 ? "MARKED (" + juce::String (doc.markedCount()) + ")" : "ALL (" + juce::String (doc.count()) + ")", 20);
            sh.add ("GAIN", (p.gainDb > 0 ? "+" : "") + juce::String (p.gainDb, 1) + " dB", 21);
            sh.add ("NORMALIZE", onOff (p.normalize), 22);
            sh.add ("FADE IN", juce::String (p.fadeInMs) + " ms", 23);
            sh.add ("FADE OUT", juce::String (p.fadeOutMs) + " ms", 24);
            sh.add ("REVERSE", onOff (p.reverse), 25);
            sh.add ("TRIM SILENCE", onOff (p.trim), 26);
            sh.add ("CHANNELS", p.chans == 1 ? "MONO" : p.chans == 2 ? "STEREO" : "KEEP", 27);
            const double srcBpm = bpm > 0 ? bpm : doc.A->bpm;
            sh.add ("TIME STRETCH", p.stretch ? (srcBpm > 0 ? juce::String (srcBpm, 1) + " > " + juce::String (app.model.bpm, 1) + " BPM" : juce::String ("NO TEMPO")) : juce::String ("OFF"), 28);
            sh.add ("PITCH", (p.pitch > 0 ? "+" : "") + juce::String (p.pitch) + " st", 29);
            sh.add ("> AUDITION (pad = the same)", "", 31, true);
            sh.add ("> RESET", "", 30, true);
        }
        else if (sk == SheetKind::Export)
        {
            sh.add ("SLICES", exAll ? "ALL (" + juce::String (doc.count()) + ")" : "MARKED (" + juce::String (doc.markedCount()) + ")", 40);
            sh.add ("TO", exUsb ? "USB" : "INTERNAL", 41);
            sh.add ("FOLDER", "Samples/" + exFolder, 42);
            const auto& s = doc.A->src;
            sh.add ("FORMAT", "WAV " + juce::String (s.outBits()) + (s.isFloat ? "f" : "") + "-bit " + juce::String (s.rate / 1000.0, 1) + " kHz", 43);
            static const char* after[] = { "NOTHING", "LOAD TO TRACK", "MAKE KIT (1-16)" };
            sh.add ("THEN", after[exAfter], 44);
            if (exAfter == 1) sh.add ("TRACK", juce::String (exTrack + 1), 45);
            sh.add ("> EXPORT", "", 46, true);
        }
        else if (sk == SheetKind::Menu)
        {
            sh.add ("> PLAY FROM START", "", 60, true);
            sh.add ("> PLAY FROM POSITION", "", 61, true);
            sh.add ("> PLAY SLICE", "", 62, true);
            sh.add ("LOOP (pads / PLAY SLICE)", onOff (loop), 63);
            sh.add ("> STOP", "", 64, true);
            sh.add ("> MARK ALL", "", 65, true);
            sh.add ("> MARK NONE", "", 66, true);
            sh.add ("> ZOOM TO SLICE", "", 67, true);
            sh.add ("> ZOOM OUT (WHOLE FILE)", "", 68, true);
            sh.add ("> SNAP SLICE START TO ZERO", "", 69, true);
            sh.add ("> CLEAR SLICES", "", 70, true);
            sh.add ("> OPEN ANOTHER FILE", "", 71, true);
            sh.add ("> INFO", "", 72, true);
        }
    }
    std::vector<int> targetsOf (int mode_) const
    {
        std::vector<int> t;
        if (mode_ == 1) for (int k = 0; k < doc.count(); ++k) if (doc.marked[(size_t) k]) t.push_back (k);
        if (mode_ == 2) for (int k = 0; k < doc.count(); ++k) t.push_back (k);
        if (t.empty()) t.push_back (doc.sel);
        return t;
    }
    void openAuto() { if (bpm <= 0 && doc.A) bpm = doc.A->bpm; openSheet (SheetKind::Auto, "AUTO SLICE"); }
    void openProcess() { if (doc.count() > 0) openSheet (SheetKind::Process, "PROCESS"); }
    void openExport() { if (doc.markedCount() == 0) exAll = 1; openSheet (SheetKind::Export, "EXPORT"); }
    void openMenu() { if (doc.A) openSheet (SheetKind::Menu, "CHOP"); }

    void sheetPress()
    {
        if (sh.rows.empty()) return;
        const auto r = sh.rows[(size_t) sh.cursor];
        if (! r.action)
        {
            if (r.id == 42) { askName ("FOLDER", "Folder name (in Samples):", exFolder, [this] (const juce::String& n) { const auto f = fops::fatName (n); if (f.isNotEmpty()) exFolder = f; refill(); }); return; }
            if (r.id == 43) return;
            sh.editing = ! sh.editing; repaintAll(); return;
        }
        switch (r.id)
        {
            case 9: closeSheet(); runAuto(); return;
            case 30: for (int k : targetsOf (applyTo)) doc.proc[(size_t) k] = {}; refill(); changed(); return;
            case 31: audition (doc.sel); return;
            case 46: closeSheet(); startExport(); return;
            case 60: closeSheet(); playPath (0, doc.frames(), false); return;
            case 61: closeSheet(); playPath (doc.cursor, doc.frames(), false); return;
            case 62: closeSheet(); audition (doc.sel); return;
            case 64: closeSheet(); stopPreview(); return;
            case 65: std::fill (doc.marked.begin(), doc.marked.end(), 1); closeSheet(); changed(); return;
            case 66: std::fill (doc.marked.begin(), doc.marked.end(), 0); closeSheet(); changed(); return;
            case 67: closeSheet(); doc.zoomToSlice(); changed(); return;
            case 68: closeSheet(); doc.setZoom (0, 0.0); changed(); return;
            case 69: closeSheet(); if (auto rr = reader()) doc.move (doc.sel, chop::zeroCross (*rr, doc.b[(size_t) doc.sel], doc.frames())); changed(); return;
            case 70: closeSheet(); confirm ("CLEAR SLICES", { "All slice cuts and processing go", "(slice 1's start stays). Clear them?" }, [this] { doc.setBounds ({ doc.b.front(), doc.frames() }); changed(); }); return;   // [slice1]
            case 71: closeSheet(); goList(); return;
            case 72: closeSheet(); showInfo(); return;
            default: return;
        }
    }
    void sheetChange (int d)
    {
        const int s = d > 0 ? 1 : -1;
        const bool shift = app.held ("shift");
        auto forTargets = [this] (std::function<void (chop::Proc&)> f) { for (int k : targetsOf (applyTo)) f (doc.proc[(size_t) k]); changed(); };
        switch (sh.id())
        {
            case 1: autoMode = (autoMode + 3 + s) % 3; break;
            case 2: sens = juce::jlimit (0, 100, sens + d); break;
            case 3: minMs = juce::jlimit (10, 10000, minMs + d * (minMs >= 1000 ? 100 : minMs >= 200 ? 10 : 5)); break;
            case 4: bpm = juce::jlimit (40.0, 300.0, (bpm > 0 ? bpm : 120.0) + d * (shift ? 0.01 : 0.1)); break;
            case 5: everyIdx = juce::jlimit (0, 6, everyIdx + s); break;
            case 6: nudgeMs10 = juce::jlimit (-5000, 5000, nudgeMs10 + d * (shift ? 1 : 10)); break;
            case 7: parts = juce::jlimit (1, chop::kMaxSlices, parts + d); break;
            case 8:
                app.settings.zeroSnap = ! app.settings.zeroSnap;                                // [zeroall] kept, and the same on every page
                if (! app.settings.saveOurs()) logLine ("settings not saved");
                logLine (juce::String ("chop: ZERO SNAP ") + onOff (app.settings.zeroSnap)); break;
            case 20: applyTo = (applyTo + 3 + s) % 3; break;
            case 21: forTargets ([d] (chop::Proc& p) { p.gainDb = juce::jlimit (-48.0f, 24.0f, p.gainDb + d * 0.5f); }); break;
            case 22: forTargets ([] (chop::Proc& p) { p.normalize = ! p.normalize; }); break;
            case 23: forTargets ([d] (chop::Proc& p) { p.fadeInMs = juce::jlimit (0, 10000, p.fadeInMs + d * (p.fadeInMs >= 100 ? 10 : 1)); }); break;
            case 24: forTargets ([d] (chop::Proc& p) { p.fadeOutMs = juce::jlimit (0, 10000, p.fadeOutMs + d * (p.fadeOutMs >= 100 ? 10 : 1)); }); break;
            case 25: forTargets ([] (chop::Proc& p) { p.reverse = ! p.reverse; }); break;
            case 26: forTargets ([] (chop::Proc& p) { p.trim = ! p.trim; }); break;
            case 27: forTargets ([s] (chop::Proc& p) { p.chans = (p.chans + 3 + s) % 3; }); break;
            case 28: forTargets ([] (chop::Proc& p) { p.stretch = ! p.stretch; }); break;
            case 29: forTargets ([d] (chop::Proc& p) { p.pitch = juce::jlimit (-24, 24, p.pitch + d); }); break;
            case 40: exAll = exAll ? 0 : 1; if (doc.markedCount() == 0) exAll = 1; break;
            case 41: exUsb = haveStick() ? (exUsb ? 0 : 1) : 0; break;
            case 44: exAfter = (exAfter + 3 + s) % 3; break;
            case 45: exTrack = juce::jlimit (0, 15, exTrack + s); break;
            case 63: loop = ! loop; break;
            default: break;
        }
        refill();
    }

    // ================================================================================================ auto slice
    void runAuto()
    {
        auto A = doc.A;
        const int md = autoMode, sn = sens; const juce::int64 gap = (juce::int64) (minMs * A->src.rate / 1000.0);
        const double tempo = bpm > 0 ? bpm : A->bpm, beats = kEvery[everyIdx].beats;
        const int np = parts; const bool zero = app.settings.zeroSnap;
        const juce::int64 from = doc.b.empty() ? 0 : doc.b.front();          // [slice1] a moved slice 1 start stays: the rest is sliced from it
        // [slice1] BPM GRID: a moved slice 1 start is the first beat (NUDGE shifts the grid from it), else the found one
        const double start = (from > 0 ? (double) from : A->gridStart) + nudgeMs10 / 10000.0 * A->src.rate;
        if (md == 1 && tempo <= 0) { message ("AUTO SLICE", "No tempo: set the BPM first."); return; }
        auto out = std::make_shared<std::vector<juce::int64>>();
        progress ("AUTO SLICE", md == 0 ? "Finding transients" : md == 1 ? "BPM grid" : "Equal parts");
        run ([A, md, sn, gap, tempo, beats, start, np, zero, out, from] (fops::Job& j)
        {
            thread_role ("worker");
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            auto r = A->src.reader (fm);
            const auto n = A->src.frames;
            std::vector<juce::int64> b;
            if (md == 0)
            {
                auto on = chop::pickOnsets (A->env, A->src.rate, sn, gap);
                j.total = juce::jmax<juce::int64> (1, (juce::int64) on.size());
                for (auto& t : on) { if (j.cancel.load()) return; if (r) t = chop::refineOnset (*r, t, n); ++j.done; }
                b = chop::clean (on, n, from);
            }
            else if (md == 1) b = chop::grid (n, A->src.rate, tempo, beats, start, from);
            else b = chop::equalParts (n, np, from);
            if (zero && r != nullptr)
                for (size_t k = 1; k + 1 < b.size(); ++k) { if (j.cancel.load()) return; b[k] = chop::zeroCross (*r, b[k], n); }
            *out = chop::clean (std::vector<juce::int64> (b.begin() + 1, b.end() - 1), n, from);
        },
        [this, out, md] (fops::Job& j)
        {
            if (j.cancel.load() || out->empty()) return;
            const juce::int64 at = doc.cursor;                                // the new slice under POSITION is selected
            doc.setBounds (*out);
            doc.bpmUsed = md == 1;
            doc.select (doc.sliceAt (at));
            logLine ("chop: auto slice " + juce::String (md == 0 ? "TRANSIENT" : md == 1 ? "BPM GRID" : "EQUAL") + ": " + juce::String (doc.count()) + " slices");
            if (doc.count() >= chop::kMaxSlices) message ("AUTO SLICE", "Stopped at " + juce::String (chop::kMaxSlices) + " slices.");
            changed();
        });
    }

    // ================================================================================================ export
    juce::File exportDir() const { return prj::samplesDir (exUsb != 0 && haveStick()).getChildFile (exFolder); }
    void startExport()
    {
        std::vector<int> t;
        for (int k = 0; k < doc.count(); ++k) if (exAll || doc.marked[(size_t) k]) t.push_back (k);
        if (t.empty()) { message ("EXPORT", "No slices to export."); return; }
        const auto dir = exportDir();
        if (! fops::inside (R, dir) && dir.getParentDirectory() != prj::samplesDir (exUsb != 0 && haveStick())) { message ("EXPORT", "Cannot write there."); return; }
        const double ratio = stretchRatio();
        juce::int64 need = 0; int over = 0;
        for (int k : t)
        {
            need += chop::sliceBytes (doc.A->src, doc.b[(size_t) k + 1] - doc.b[(size_t) k], doc.proc[(size_t) k], ratio);
            if (prj::overSampleLimit (doc.seconds (k))) ++over;
        }
        if (m2u::wouldFill (dir, need)) { message ("EXPORT", "Not enough free space (" + fops::sizeText (need) + " needed)."); return; }
        auto go = [this, t, dir, ratio] { doExport (t, dir, ratio); };
        juce::StringArray l { juce::String (t.size()) + " slice(s) to " + (exUsb ? "USB" : "INTERNAL") + " Samples/" + exFolder, "(" + fops::sizeText (need) + ")" };
        if (over > 0) l.add (juce::String (over) + " slice(s) are over the sample limit: they export, but cannot load into a project track.");
        if (dir.isDirectory() && dir.getNumberOfChildFiles (juce::File::findFiles, "*.wav") > 0) l.add ("Files of the same names are replaced.");
        if (exAfter == 2) l.add ("MAKE KIT replaces the samples of tracks 1-16 in this scene.");
        if (exAfter == 1) l.add ("LOAD TO TRACK replaces track " + juce::String (exTrack + 1) + "'s sample.");
        confirm ("EXPORT", l, go);
    }
    void doExport (std::vector<int> t, juce::File dir, double ratio)
    {
        struct Item { juce::int64 a, b; chop::Proc p; juce::File f; };
        std::vector<Item> items;
        const auto base = fops::fatName (doc.A->src.file.getFileNameWithoutExtension());
        int idx = 0;
        for (int k : t) items.push_back ({ doc.b[(size_t) k], doc.b[(size_t) k + 1], doc.proc[(size_t) k], dir.getChildFile (chop::sliceName (base, exAll ? k : idx++, exAll ? doc.count() : (int) t.size())) });
        const double sideBpm = doc.bpmUsed ? (bpm > 0 ? bpm : doc.A->bpm) : 0.0, projBpm = app.model.bpm;
        auto A = doc.A;
        const int after = exAfter; const int track = exTrack;
        auto res = std::make_shared<std::vector<juce::File>>();
        auto chain = std::make_shared<std::pair<juce::File, std::vector<juce::int64>>>();
        progress ("EXPORT", juce::String (items.size()) + " slice(s)");
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        run ([A, items, dir, ratio, sideBpm, projBpm, res, after, chain, base] (fops::Job& j)
        {
            thread_role ("worker");
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            auto r = A->src.reader (fm);
            if (r == nullptr || ! dir.createDirectory()) { j.error = "Cannot write to " + dir.getFileName() + "."; return; }
            juce::int64 total = 0; for (auto& it : items) total += it.b - it.a;
            j.total = juce::jmax<juce::int64> (1, total);
            for (auto& it : items)
            {
                if (j.cancel.load()) return;
                const double bpmOut = sideBpm > 0 ? (it.p.stretch && projBpm > 0 ? projBpm : sideBpm) : 0.0;
                const auto e = chop::writeSlice (*r, A->src, it.a, it.b, it.p, ratio, it.f, bpmOut, &j.cancel);
                if (e.isNotEmpty()) { j.error = e; return; }
                res->push_back (it.f);
                j.done += it.b - it.a;
            }
            if (after == 1)                                                   // LOAD TO TRACK: the slices joined
            {
                juce::AudioBuffer<float> all (2, 0);
                std::vector<juce::int64> bounds { 0 };
                for (auto& f : *res)
                {
                    std::unique_ptr<juce::AudioFormatReader> rr (fm.createReaderFor (f));
                    if (rr == nullptr) continue;
                    const int n = (int) rr->lengthInSamples, at = all.getNumSamples();
                    if (prj::overSampleLimit ((double) (at + n) / A->src.rate) || (int) bounds.size() > 64) { j.error = "chain"; break; }
                    all.setSize (2, at + n, true, true, false);
                    rr->read (&all, at, n, 0, true, true);
                    bounds.push_back (at + n);
                }
                if (j.error == "chain") { j.error = {}; chain->first = juce::File(); return; }
                const auto cf = dir.getChildFile (base + "_chain.wav");
                const auto tmp = cf.getSiblingFile ("." + cf.getFileName() + ".part");
                std::unique_ptr<juce::OutputStream> os (tmp.createOutputStream().release());
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::AudioFormatWriter> w;
                if (os != nullptr) w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (A->src.rate).withNumChannels (2).withBitsPerSample (A->src.outBits() == 32 ? 24 : A->src.outBits()));
                bool ok = w != nullptr && w->writeFromAudioSampleBuffer (all, 0, all.getNumSamples());
                w.reset();
                if (ok) { cf.deleteFile(); ok = tmp.moveFileTo (cf); }
                if (! ok) { tmp.deleteFile(); j.error = "Cannot write the chain file."; return; }
                cf.getSiblingFile (cf.getFileName() + ".dat").deleteFile();
                chain->first = cf; chain->second = bounds;
            }
        },
        [this, res, after, track, chain, items, t0] (fops::Job& j)
        {
            logLine ("chop: export " + juce::String ((int) res->size()) + " / " + juce::String ((int) items.size()) + " slices to " + (items.empty() ? juce::String() : items[0].f.getParentDirectory().getFullPathName())
                     + (j.cancel.load() ? " (cancelled)" : j.error.isNotEmpty() ? " FAILED: " + j.error : "") + ", " + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) + " ms");
            if (j.cancel.load()) { message ("EXPORT", juce::String ((int) res->size()) + " slice(s) were written before CANCEL."); return; }
            if (j.error.isNotEmpty()) { message ("EXPORT", j.error); return; }
            if (after == 1)
            {
                if (chain->first == juce::File()) { message ("EXPORT", "Exported. Not loaded: the slices together are over the sample limit (or over 64)."); return; }
                loadChain (track, chain->first, chain->second);
                return;
            }
            if (after == 2) { startKit (*res); return; }
            message ("EXPORT", juce::String ((int) res->size()) + " slice(s) exported.");
        });
    }
    // the joined slices onto track t with their SET SLICE grid
    void loadChain (int t, const juce::File& f, const std::vector<juce::int64>& bounds)
    {
        if (app.projects == nullptr || app.project == nullptr) { message ("LOAD TO TRACK", "No project open."); return; }
        const auto url = prj::toUrl (f);
        if (url.isEmpty()) { message ("LOAD TO TRACK", "The folder is not under Samples."); return; }
        auto s = loadFile (f);
        if (s == nullptr) { message ("LOAD TO TRACK", "Cannot read " + f.getFileName()); return; }
        auto td = tracks::track (app, t);
        auto sd = td.getChildWithName ("SliceData");
        if (! sd.isValid() && td.isValid()) { sd = juce::ValueTree ("SliceData"); td.appendChild (sd, nullptr); }
        if (sd.isValid()) slices::writeManual (sd, bounds);
        if (! app.projects->assignData (t, f, url, s)) { message ("LOAD TO TRACK", "Track " + juce::String (t + 1) + " cannot take a sample."); return; }
        app.engine.trackChanged (t);
        logLine ("chop: " + f.getFileName() + " on track " + juce::String (t + 1) + " with " + juce::String ((int) bounds.size() - 1) + " slices");
        message ("LOAD TO TRACK", "Track " + juce::String (t + 1) + ": " + juce::String ((int) bounds.size() - 1) + " slices (SLICE pad mode plays them).");
    }
    std::shared_ptr<SampleData> loadFile (const juce::File& f)
    {
        ProjectInfo scratch;
        return prj::loadSample (scratch, f, false, formats);
    }
    void startKit (const std::vector<juce::File>& files)
    {
        kit.clear();
        for (auto& f : files) if ((int) kit.size() < 16) kit.push_back ({ f, nullptr });
        pendingKit = 0;
    }
    void kitStep()
    {
        if (app.projects == nullptr || app.project == nullptr) { pendingKit = -1; message ("MAKE KIT", "No project open."); return; }
        int loaded = 0, skipped = 0;
        for (int t = 0; t < (int) kit.size(); ++t)
        {
            const auto& f = kit[(size_t) t].first;
            const auto url = prj::toUrl (f);
            std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
            if (url.isEmpty() || r == nullptr || prj::overSampleLimit (prj::sampleSeconds (*r))) { ++skipped; continue; }
            r.reset();
            auto s = loadFile (f);
            if (s != nullptr && app.projects->assignData (t, f, url, s)) { app.engine.trackChanged (t); ++loaded; } else ++skipped;
        }
        pendingKit = -1;
        logLine ("chop: MAKE KIT " + juce::String (loaded) + " tracks loaded, " + juce::String (skipped) + " skipped");
        message ("MAKE KIT", juce::String (loaded) + " track(s) loaded" + (skipped ? ", " + juce::String (skipped) + " skipped (over the sample limit)" : juce::String()) + ".");
    }

    void showInfo()
    {
        const auto& s = doc.A->src;
        setPop (POP_MESSAGE, "INFO", {
            s.file.getFileName(),
            s.format + ", " + juce::String (s.isFloat ? 32 : s.bits) + "-bit, " + juce::String (s.rate, 0) + " Hz, " + juce::String (s.ch) + " ch, " + chop::timeText (s.seconds()),
            s.ram != nullptr ? "Held in RAM (" + fops::sizeText ((juce::int64) s.ram->getSize()) + ")" : s.scratch ? juce::String ("Decoded to a scratch WAV, read from disk") : juce::String ("Read from disk as needed"),
            "Memory: peaks " + fops::sizeText ((juce::int64) doc.A->peaks.bytes()) + ", onsets " + fops::sizeText ((juce::int64) doc.A->env.bytes()) + ", preview " + fops::sizeText ((juce::int64) (player ? player->ringBytes() : 0)),
            "Tempo: " + (doc.A->bpm > 0 ? juce::String (doc.A->bpm, 2) + " BPM" : juce::String ("not found")) + "   Slices: " + juce::String (doc.count()) });
        pop.buttons[0] = "OK";
    }

    // ================================================================================================ jobs + popups
    void run (std::function<void (fops::Job&)> work, std::function<void (fops::Job&)> done) { job = fops::launch (std::move (work)); jobDone = std::move (done); }
    void setPop (int kind, const juce::String& t, const juce::StringArray& lines)
    {
        pop = {}; pop.measure = &smpui::NameKeys::measure;
        pop.kind = kind; popTitle = t; pop.title = popTitle.toRawUTF8();
        for (int i = 0; i < 8; ++i) { popLines[i] = i < lines.size() ? lines[i] : juce::String(); pop.lines[i] = i < lines.size() ? popLines[i].toRawUTF8() : nullptr; }
        repaintAll();
    }
    void message (const juce::String& t, const juce::String& l) { setPop (POP_MESSAGE, t, { l }); pop.buttons[0] = "OK"; logLine ("chop: " + t + ": " + l); }
    void confirm (const juce::String& t, const juce::StringArray& l, std::function<void()> ok) { setPop (POP_CONFIRM, t, l); pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK"; onOk = std::move (ok); }
    void askName (const juce::String& t, const juce::String& prompt, const juce::String& initial, std::function<void (const juce::String&)> done)
    {
        setPop (POP_NAME, t, { prompt }); pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK"; pop.layer = 0; pop.caps = app.held ("shift") ? 1 : 0;
        std::snprintf (pop.text, sizeof pop.text, "%s", initial.toRawUTF8()); pop.caret = (int) std::strlen (pop.text);
        onName = std::move (done);
    }
    void progress (const juce::String& t, const juce::String& l) { setPop (POP_PROGRESS, t, { l, "BACK cancels" }); }
    void closePop() { pop.kind = POP_NONE; onOk = nullptr; onName = nullptr; repaintAll(); }
    void popOk()
    {
        if (pop.kind == POP_MESSAGE) { closePop(); return; }
        if (pop.kind == POP_NAME)
        {
            const auto t = juce::String::fromUTF8 (pop.text).trim();
            if (t.isEmpty()) return;
            auto f = std::move (onName); closePop(); if (f) f (t); return;
        }
        auto f = std::move (onOk); closePop(); if (f) f();
    }
};

SP16_REGISTER_APP (Chop, "CHOP", 20, [] (AppContext& c) -> Page* { return new ChopApp (c); });
