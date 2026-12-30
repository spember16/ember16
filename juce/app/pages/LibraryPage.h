// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [library] TRACK MENU > BROWSE = the LIBRARY (user 2026-12-22). One list in five ways: SOUNDS (groups from the names, library/LibIndex.h),
// FAVORITES, RECENT, SEARCH, FOLDERS. The top right corner shows the pad that gets the sound: hitting a pad picks it (as everywhere), a press
// loads on it, nothing is replaced by a pad hit. Knobs: GROUP, KIND, BPM / KEY fitting the song, WHERE, PACK. STAR and SET GROUP teach it, for a
// sound or a whole folder. SETTING > OPENS ON: SOUNDS or FOLDERS (people sort their samples in many ways: nothing depends on the names).
// Assigning, the preview, RENAME / DELETE / INFO (SHIFT + press) are BrowsePage's own code. The marks: one file of ours, written on leaving.
#pragma once
#include "BrowsePage.h"
#include "../library/LibIndex.h"
#include "../GlobalKeyTree.h"
#include "../../../src/plat/plat_storage.h"
extern "C" {
#include "../../../src/library.h"
}

class LibraryPage final : public BrowsePage
{
public:
    explicit LibraryPage (AppContext& a) : BrowsePage (a), scanner (*this)
    {
        std::memset (&vm, 0, sizeof vm);
        field.kind = POP_NAME; field.measure = &smpui::NameKeys::measure; vm.field = &field;
        settingRows = 3;
    }
    ~LibraryPage() override { scanner.stop = true; scanner.stopThread (4000); }
    static juce::String& keptListPath() { static juce::String p (PLAT_DATA_DIR "/sp16app_library.bin"); return p; }
    static juce::String& marksPath() { static juce::String p (PLAT_DATA_DIR "/sp16app_library.txt"); return p; }

    void enter() override
    {
        model.home = &app.model; model.track = app.model.selected; model.track_color = app.model.track[model.track].color;
        app.engine.setPreviewPhones (monitor == 1);
        readMarks();
        early = false; takeList();                                              // read ahead already?
        teach = false; vm.wave_on = 0; lastFile = juce::File();
        if (const auto f = assignedFile(); model.track != cameFor || f != cameWith)      // another track or sound than last time: start at its kind
        {
            cameFor = model.track; cameWith = f;
            const int i = list != nullptr ? list->find (list->keyOfPath (f.getFullPathName().toStdString())) : -1;
            const auto stem = f.getFileNameWithoutExtension();
            const int g = i >= 0 ? list->e[(size_t) i].group : f == juce::File() ? (int) lib::All : lib::groupOf (stem.toRawUTF8(), std::strlen (stem.toRawUTF8()));
            flt.group = g == lib::Unsorted ? lib::All : g; cursor = top = 0;
        }
        if (scanner.isThreadRunning() && scanner.stop.load()) scanner.waitForThreadToExit (500);   // PLAY had just stopped the early one
        if (list == nullptr || app.nowSec() - scannedAt > 20.0 || list->present[1] != prj::samplesDir (true).isDirectory()) rescan();
        refill();
    }
    void leave() override
    {
        stopPreview();
        if (marks.dirty && ! marks.save (marksPath().toRawUTF8())) logLine ("library: the marks could not be saved");
        if (settingChanged) { settingChanged = false; if (! app.settings.saveOurs()) logLine ("settings not saved"); }
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            library_walk (&vm, e, c);
            if (lp != LP::None) listPopupWalk (e, c);
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);
        });
    }

    // ---------------------------------------------------------------- input
    bool button (const char* n, bool down) override
    {
        if (pop.kind != POP_NONE || lp != LP::None) return BrowsePage::button (n, down);
        if (kbd && kbd_shift (&field, n, down)) repaint ({ 0, 312, SCREEN_W, 168 });
        if (! down) return false;
        if (! std::strcmp (n, "back"))
        {
            if (teach) { teach = false; refill(); return true; }
            if (tab == LIB_FOLDERS && dir >= 0) { folderUp(); return true; }
            app.go (PageId::TrackMenu); return true;
        }
        if (! std::strcmp (n, "selector"))
        {
            if (teach) { setGroup (teachAt); return true; }
            if (app.held ("shift")) openActions(); else activate();
            return true;
        }
        return false;
    }
    void encoders (const panel_state_t& ps) override
    {
        if (pop.kind != POP_NONE || lp != LP::None) { BrowsePage::encoders (ps); return; }
        if (const int d = ps.enc_delta[6]; d != 0)
        {
            if (teach) { teachAt = juce::jlimit (1, lib::kGroups - 1, teachAt + (d > 0 ? 1 : -1)); fill(); repaintAll(); return; }
            cursor = juce::jlimit (0, juce::jmax (0, count() - 1), cursor + d); moved();
        }
        for (int k = 0; k < 6; ++k) if (const int d = ps.enc_delta[k]; d != 0 && ! teach) knob (k, d > 0 ? 1 : -1, false);
    }
    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE || lp != LP::None) return BrowsePage::touch (x, y);
        if (teach)
        {
            const int g = library_teach_at (x, y);
            if (g > 0) setGroup (g); else if (g < 0) { teach = false; refill(); }
            return true;
        }
        if (juce::Rectangle<int> (18, 36, 71, 50).contains (x, y)) { app.go (PageId::TrackMenu); return true; }
        if (kbd && y >= 312)
        {
            const std::string was = field.text;
            if (kbd_apply (&field, kbd_key_at (&field, 0, 312, x, y), 40)) { if (was != field.text) { cursor = top = 0; refill(); } else repaint ({ 0, 130, SCREEN_W, SCREEN_H - 130 }); }
            return true;
        }
        if (const int t = library_tab_at (x, y); t >= 0) { setTab (t); return true; }
        if (const int g = library_group_at (&vm, x, y); g >= 0) { flt.group = g; cursor = top = 0; refill(); return true; }
        if (library_up_at (&vm, x, y)) { folderUp(); return true; }
        if (const int f = library_field_at (&vm, x, y); f > 0)
        {
            if (f == 3) { std::memset (field.text, 0, sizeof field.text); field.caret = 0; cursor = top = 0; kbd = true; }
            else kbd = f == 1 || ! kbd;
            refill(); return true;
        }
        if (const int b = library_button_at (&vm, x, y); b >= 0) { column (b); return true; }
        if (! kbd) if (const int k = library_knob_at (x, y); k >= 0) { knob (k, 1, true); return true; }
        if (const int r = library_star_at (&vm, x, y); r >= 0) { star (r); return true; }
        const int r = library_row_at (&vm, x, y);
        if (r < 0) return false;
        if (r == cursor) activate(); else { cursor = r; moved(); }
        return true;
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (pop.kind != POP_NONE || lp != LP::None || teach) return TouchTarget::button ({ 0, 0, SCREEN_W, SCREEN_H });
        auto hit = [] { return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }); };
        if (juce::Rectangle<int> (18, 36, 71, 50).contains (x, y)) return TouchTarget::button ({ 18, 36, 71, 50 });
        if (kbd && y >= 312) return kbd_key_at (&field, 0, 312, x, y) != KBD_NONE ? hit() : TouchTarget {};
        if (library_tab_at (x, y) >= 0 || library_group_at (&vm, x, y) >= 0 || library_up_at (&vm, x, y) || library_field_at (&vm, x, y) > 0 || library_button_at (&vm, x, y) >= 0 || library_knob_at (x, y) >= 0) return hit();
        return library_row_at (&vm, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};
    }
    void listScroll (int dy) override { if (dragRows (listAcc, dy, top, count(), library_visible (&vm), LIB_ROW_H)) { fill(); repaintList(); } }

    void tick() override
    {
        const int was = model.track;
        BrowsePage::tick();                                                // the selected pad, file jobs
        if (was != model.track) { cameFor = model.track; cameWith = assignedFile(); fill(); repaintAll(); }
        {
            const bool first = list == nullptr; const auto keep = cursorKey();
            if (takeList()) { view(); if (! first) for (int i = 0; i < count(); ++i) if (keyAt (i) == keep) { cursor = i; break; } show(); }
        }
        scanner.playing = app.engine.isPlaying();
        if (scanner.isThreadRunning() && list == nullptr && scanner.found.load() != shownFound) { shownFound = scanner.found.load(); fill(); repaintList(); }
        if (vm.loaded && app.nowSec() - loadedAt > 0.9) { fill(); repaint ({ 504, 36, 278, 50 }); }
        if (flt.fitBpm && std::abs (app.engine.getTempo() - flt.songBpm) > 0.5) refill();
    }

    // [library] every poll while another page is shown: once the unit has settled after its start, the names are read quietly, so the first visit has
    // its list at once. Only while nothing plays; PLAY stops it, STOP lets it begin again
    static constexpr double kSettle = 8.0, kQuiet = 3.0;
    void readAhead (double now, bool playing)
    {
        if (playing && early && scanner.isThreadRunning()) scanner.stop = true;
        if (scanner.done.load()) { takeList(); return; }
        if (list != nullptr) return;
        if (startAt < 0) startAt = now;
        if (playing) { quietAt = now; return; }
        if (scanner.isThreadRunning() || now - startAt < kSettle || now - quietAt < kQuiet || app.project == nullptr) return;
        quietAt = now; early = true; rescan();
    }

    bool pushList (PushList& l) override
    {
        if (pop.kind != POP_NONE || lp != LP::None) return BrowsePage::pushList (l);
        if (app.held ("shift")) return false;
        if (teach) { l.title = "SET GROUP"; l.n = lib::kGroups - 1; l.cursor = teachAt - 1; return true; }
        l.title = "LIBRARY"; l.n = count(); l.cursor = cursor; return true;
    }
    void pushListRow (int i, char* out, int n, bool& ok) override
    {
        if (pop.kind != POP_NONE || lp != LP::None) { BrowsePage::pushListRow (i, out, n, ok); return; }
        ok = false; if (n > 0) out[0] = 0;
        if (teach) { if (i >= 0 && i < lib::kGroups - 1) { std::snprintf (out, (size_t) n, "%s", lib::groupName (i + 1)); ok = true; } return; }
        if (i < 0 || i >= count() || list == nullptr) return;
        if (isDir (i)) std::snprintf (out, (size_t) n, "+ %s", dirLabel (dirs[(size_t) i])); else std::snprintf (out, (size_t) n, "%s", list->name (entry (i)));
        ok = true;
    }
    void pushListMove (int i) override
    {
        if (pop.kind != POP_NONE || lp != LP::None) { BrowsePage::pushListMove (i); return; }
        if (teach) { teachAt = juce::jlimit (1, lib::kGroups - 1, i + 1); fill(); repaintAll(); return; }
        cursor = juce::jlimit (0, juce::jmax (0, count() - 1), i); moved();
    }
    void pushListChoose() override { if (pop.kind != POP_NONE || lp != LP::None) BrowsePage::pushListChoose(); else if (teach) setGroup (teachAt); else activate(); }
    void pushListCancel() override { if (pop.kind != POP_NONE || lp != LP::None) BrowsePage::pushListCancel(); else button ("back", true); }

    const library_model_t& shown() const { return vm; }                      // tests
    const lib::List* index() const { return list.get(); }
    bool scanning() const { return scanner.isThreadRunning(); }
    lib::Marks& marksForTests() { return marks; }

private:
    struct Scanner : juce::Thread
    {
        explicit Scanner (LibraryPage& o) : juce::Thread ("sp16-library"), page (o) {}
        void run() override
        {
            thread_role ("worker");
            const double t = juce::Time::getMillisecondCounterHiRes();
            const auto sig = lib::topSig (roots);
            if (wantKept)                                                       // last time's list first, then the check
            {
                kept = lib::readFile (keptPath.c_str());
                if (auto k = lib::listFrom (kept, roots, sig, marks)) hand (k, juce::Time::getMillisecondCounterHiRes() - t, true);
            }
            auto l = lib::scan (roots, marks, stop, &found);
            if (l == nullptr) return;
            hand (l, juce::Time::getMillisecondCounterHiRes() - t, false);
            // keep it when it changed; not while playing (a write), and not the short one without the stick (the stick's stays)
            if (const auto b = lib::listBytes (*l, sig); b != kept && ! playing.load() && (l->present[1] || kept.empty())) { if (lib::writeFile (keptPath.c_str(), b)) kept = b; }
        }
        void hand (std::shared_ptr<lib::List> l, double took, bool old)
        {
            { const juce::ScopedLock sl (lock); result = l; ms = took; isKept = old; }
            done = true;
        }
        LibraryPage& page; std::string roots[2]; lib::Marks marks; std::atomic<bool> stop { false }, done { false }, playing { false }; bool wantKept = true, isKept = false; std::string keptPath, kept; std::atomic<int> found { 0 };
        juce::CriticalSection lock; std::shared_ptr<lib::List> result; double ms = 0;
    };
    library_model_t vm;
    popup_t field {};
    Scanner scanner;
    std::shared_ptr<lib::List> list;                                         // UI thread only once it is here
    lib::Marks marks; bool marksRead = false;
    lib::Filter flt;
    int tab = LIB_SOUNDS, cursor = 0, top = 0, dir = -1, teachAt = 1, shownFound = -1, cameFor = -1;   // dir: the open folder, -1 = the top
    bool kbd = false, teach = false;
    bool early = false; double startAt = -1.0, quietAt = -1.0e9;               // readAhead
    double scannedAt = -1.0e9, loadedAt = -1.0e9;
    juce::File cameWith, lastFile;
    std::vector<uint32_t> rows;                                              // the sounds shown (after the folders)
    std::vector<int> dirs;
    std::string barText; char countText[48] {};

    int count() const { return (int) (dirs.size() + rows.size()); }
    bool isDir (int i) const { return i >= 0 && i < (int) dirs.size(); }
    uint32_t entry (int i) const { return rows[(size_t) i - dirs.size()]; }
    const char* dirLabel (int k) const { return k == 0 ? "INTERNAL" : k == 1 ? "USB" : list->dirName (k); }
    std::string keyAt (int i) const { return list == nullptr || i < 0 || i >= count() ? std::string() : isDir (i) ? list->dirKey (dirs[(size_t) i]) : list->key (entry (i)); }
    std::string cursorKey() const { return keyAt (cursor); }
    juce::File cursorFile() const override
    {
        if (list == nullptr || cursor < 0 || cursor >= count()) return {};
        return juce::File (juce::String::fromUTF8 ((isDir (cursor) ? list->dirPath (dirs[(size_t) cursor]) : list->file (entry (cursor))).c_str()));
    }
    void readMarks() { if (! marksRead) { marksRead = true; marks.load (marksPath().toRawUTF8()); tab = app.settings.libraryOpen ? LIB_SOUNDS : LIB_FOLDERS; } }
    bool takeList()                                                           // the worker's list, when there is one
    {
        if (! scanner.done.exchange (false)) return false;
        std::shared_ptr<lib::List> l; bool keptOne = false; { const juce::ScopedLock sl (scanner.lock); l = scanner.result; scanner.result.reset(); keptOne = scanner.isKept; }
        if (l == nullptr) return false;
        const auto in = dir >= 0 && list != nullptr ? list->dirKey (dir) : std::string();
        list = l; list->apply (marks); scannedAt = keptOne ? -1.0e9 : app.nowSec();   // (the kept one: still to be checked)
        dir = in.empty() ? -1 : list->findDir (in);
        dirs.clear(); rows.clear();                                           // (numbers of the list before)
        logLine ("library: " + juce::String ((int) list->e.size()) + " sounds in " + juce::String ((int) list->d.size()) + " folders, " + juce::String (scanner.ms, 0) + " ms" + (keptOne ? " (kept from last time)" : early ? " (read ahead)" : ""));
        return true;
    }
    void rescan()
    {
        readMarks();
        if (scanner.isThreadRunning()) return;
        for (int r = 0; r < 2; ++r) scanner.roots[r] = prj::samplesDir (r == 1).getFullPathName().toStdString();
        scanner.marks = marks; scanner.wantKept = list == nullptr || list->present[1] != prj::samplesDir (true).isDirectory(); scanner.keptPath = keptListPath().toStdString(); scanner.playing = app.engine.isPlaying(); scanner.stop = false; scanner.found = 0; shownFound = -1;
        scanner.startThread (juce::Thread::Priority::low);
    }
    void view()                                                               // the rows of this tab with these filters
    {
        dirs.clear(); rows.clear();
        if (list == nullptr) return;
        flt.songBpm = app.engine.getTempo(); flt.songKey = songKey();
        lib::Filter f = flt; f.text.clear();
        if (tab != LIB_SOUNDS) f.group = lib::All;
        if (tab == LIB_FAVORITES) f.starred = true;
        if (tab == LIB_SEARCH) { f.text = field.text; if (juce::String (field.text).trim().isEmpty()) return; }
        if (tab == LIB_FOLDERS)
        {
            if (dir >= 0) { lib::children (*list, dir, dirs, rows); return; }
            for (int i = 2; i < (int) list->d.size(); ++i) if (list->d[(size_t) i].star) dirs.push_back (i);   // the starred folders, then the two drives
            std::sort (dirs.begin(), dirs.end(), [this] (int a, int b) { return lib::natural (list->dirName (a), list->dirName (b)) < 0; });
            for (int r = 0; r < 2; ++r) if (list->present[r]) dirs.push_back (r);
            return;
        }
        lib::select (*list, f, rows);
        if (tab == LIB_RECENT)
        {
            std::vector<bool> in (list->e.size()); for (auto i : rows) in[i] = true;
            lib::recent (*list, marks, rows); rows.erase (std::remove_if (rows.begin(), rows.end(), [&in] (uint32_t i) { return ! in[i]; }), rows.end());
        }
        else if (flt.fitBpm) std::stable_sort (rows.begin(), rows.end(), [this] (uint32_t a, uint32_t b) { return near (a) < near (b); });   // the closest tempo first
    }
    double near (uint32_t i) const { const int b = list->e[i].bpm; double d = 9; if (b > 0) for (double m : { 0.5, 1.0, 2.0 }) d = std::min (d, std::abs (b * m / flt.songBpm - 1.0)); return d; }
    int songKey() const { const auto k = app.project != nullptr ? gkey::project (app.project->tree) : gkey::Key {}; return k.on() ? gkey::pack (k) : 0; }

    void fill()
    {
        vm.home = &app.model; vm.track = model.track; vm.track_color = model.track_color;
        vm.loaded = app.nowSec() - loadedAt < 0.9; vm.tab = tab; vm.group = flt.group; vm.kbd = tab == LIB_SEARCH && kbd ? &field : nullptr;
        vm.n = count(); vm.cursor = cursor; vm.top = top; vm.preview = model.preview;
        model.n = vm.n; model.cursor = cursor;                                   // (BrowsePage's file actions)
        const auto af = list != nullptr ? list->keyOfPath (assignedFile().getFullPathName().toStdString()) : std::string();
        for (int k = 0; k < LIB_ROWS; ++k)
        {
            auto& w = vm.rows[k]; w = {};
            const int i = top + k; if (i >= vm.n) continue;
            if (isDir (i))
            {
                const auto& d = list->d[(size_t) dirs[(size_t) i]];
                std::snprintf (w.name, sizeof w.name, "%s", dirLabel (dirs[(size_t) i])); w.folder = 1; w.star = d.star;
                std::snprintf (w.where, sizeof w.where, "%u", d.count);
                continue;
            }
            const auto& e = list->e[entry (i)];
            std::snprintf (w.name, sizeof w.name, "%s", list->name (entry (i))); if (char* p = std::strrchr (w.name, '.')) *p = 0;
            w.star = (e.flags & lib::Star) != 0; if (e.bpm) std::snprintf (w.bpm, sizeof w.bpm, "%d", e.bpm); std::snprintf (w.key, sizeof w.key, "%s", lib::keyName (e.key));
            w.bpm_fits = lib::bpmFits (app.engine.getTempo(), e.bpm); w.key_fits = lib::keyFits (flt.songKey, e.key);
            std::snprintf (w.where, sizeof w.where, "%s", list->d[e.dir].root ? "USB" : "INT"); w.assigned = ! af.empty() && list->key (entry (i)) == af;
        }
        const bool on = cursor < vm.n && list != nullptr;
        vm.star = on && (isDir (cursor) ? list->d[(size_t) dirs[(size_t) cursor]].star : (list->e[entry (cursor)].flags & lib::Star) != 0);
        vm.up = tab == LIB_FOLDERS && dir >= 0;
        if (tab == LIB_FAVORITES) barText = "The sounds with a star"; else if (tab == LIB_RECENT) barText = "Last used, then last recorded";
        else barText = dir < 0 ? "Starred folders, then the drives" : dir < 2 ? dirLabel (dir) : std::string (dirLabel (list->d[(size_t) dir].root)) + " / " + list->d[(size_t) dir].path;
        vm.bar = barText.c_str();
        static char reading[40];
        if (list == nullptr) { std::snprintf (reading, sizeof reading, "READING YOUR SOUNDS  %d", juce::jmax (0, scanner.found.load())); vm.empty = reading; }
        else vm.empty = tab == LIB_FAVORITES ? "TAP A STAR TO KEEP A SOUND" : tab == LIB_RECENT ? "NOTHING USED OR RECORDED YET" : tab == LIB_SEARCH ? (field.text[0] ? "NOTHING FOUND" : "") : tab == LIB_FOLDERS ? "NO SOUNDS HERE" : list->e.empty() ? "NO SOUNDS ON THE SP-16 OR THE STICK" : "NOTHING LEFT WITH THESE FILTERS";
        std::snprintf (countText, sizeof countText, "%d %s", (int) rows.size() + (tab == LIB_FOLDERS && rows.empty() ? (int) dirs.size() : 0), tab == LIB_FOLDERS && rows.empty() ? "FOLDERS" : "SOUNDS"); vm.count = countText;
        vm.teach = teach; vm.teach_folder = on && isDir (cursor); vm.teach_group = teachAt; vm.teach_name = on && teach ? (isDir (cursor) ? dirLabel (dirs[(size_t) cursor]) : list->name (entry (cursor))) : nullptr;
        // the knobs: no filters in FOLDERS (a folder shows what is in it)
        static const char* const kKind[3] = { "ALL", "ONE-SHOT", "LOOP" };
        for (auto& k : vm.knob) k = {};
        auto put = [this] (int k, const char* t, double pos, bool dim) { std::snprintf (vm.knob[k].value, sizeof vm.knob[k].value, "%s", t); vm.knob[k].gauge = 1; vm.knob[k].pos = (float) pos; vm.knob[k].dim = dim; };
        if (tab == LIB_FOLDERS) { for (auto& k : vm.knob) k.dim = 1; return; }
        put (0, tab == LIB_SOUNDS ? lib::groupName (flt.group) : "-", tab == LIB_SOUNDS ? flt.group / 12.0 : 0, tab != LIB_SOUNDS);
        put (1, kKind[flt.kind], flt.kind / 2.0, false); put (2, flt.fitBpm ? "FITS SONG" : "ANY", flt.fitBpm, false);
        put (3, songKey() == 0 ? "NO KEY SET" : flt.fitKey ? "FITS SONG" : "ANY", flt.fitKey && songKey() != 0, songKey() == 0);
        put (4, flt.where < 0 ? "ALL" : flt.where ? "USB" : "INTERNAL", (flt.where + 1) / 2.0, false);
        const int np = list != nullptr ? (int) list->packs.size() : 0;
        put (5, flt.pack < 0 || flt.pack >= np ? "ALL" : juce::String::fromUTF8 (list->packs[(size_t) flt.pack].c_str()).substring (0, 11).toRawUTF8(), np > 0 ? (flt.pack + 1) / (double) np : 0, false);
    }
    void show() { cursor = juce::jlimit (0, juce::jmax (0, count() - 1), cursor); vm.kbd = tab == LIB_SEARCH && kbd ? &field : nullptr; top = listwin_follow (cursor, top, count(), library_visible (&vm)); if (cursor >= count() || isDir (cursor) || cursorFile() != lastFile) vm.wave_on = 0; fill(); repaintAll(); }
    void refill() { view(); show(); }
    void rebuild() override { fill(); repaintAll(); }                         // BrowsePage: a sound was assigned / unloaded
    void repaintList() { repaint ({ 18, 130, 764, 350 }); }

    void setTab (int t)
    {
        if (t == tab && t == LIB_FOLDERS) dir = -1;                            // the tab again: back to the top
        tab = t; cursor = top = 0; kbd = t == LIB_SEARCH && field.text[0] == 0; refill();
    }
    void knob (int k, int d, bool wrap)
    {
        if (tab == LIB_FOLDERS || list == nullptr) return;
        auto step = [&] (int v, int lo, int hi) { v += d; return v > hi ? (wrap ? lo : hi) : v < lo ? lo : v; };
        const auto was = flt;
        if (k == 0) { if (tab != LIB_SOUNDS) return; flt.group = step (flt.group, 0, lib::kGroups - 1); }
        else if (k == 1) flt.kind = step (flt.kind, 0, 2);
        else if (k == 2) flt.fitBpm = step (flt.fitBpm, 0, 1) != 0;
        else if (k == 3) { if (songKey() == 0) return; flt.fitKey = step (flt.fitKey, 0, 1) != 0; }
        else if (k == 4) flt.where = step (flt.where, -1, 1);
        else flt.pack = step (flt.pack, -1, (int) list->packs.size() - 1);
        if (flt.group == was.group && flt.kind == was.kind && flt.fitBpm == was.fitBpm && flt.fitKey == was.fitKey && flt.where == was.where && flt.pack == was.pack) return;
        cursor = top = 0; refill();
    }
    void column (int b)
    {
        switch (b)
        {
            case LIBB_PREVIEW: model.preview = ! model.preview; lastFile = juce::File(); if (! model.preview) stopPreview(); vm.wave_on = 0; fill(); repaintAll(); if (model.preview) moved(); return;
            case LIBB_STAR: star (cursor); return;
            case LIBB_GROUP:
                if (cursor >= count() || (isDir (cursor) && dirs[(size_t) cursor] < 2)) return;                   // (not a whole drive)
                teach = true; { const int k = isDir (cursor) ? -1 : (int) entry (cursor); const auto g = marks.groupDir.find (cursorKey()); teachAt = k >= 0 ? list->e[(size_t) k].group : g != marks.groupDir.end() ? g->second : 1; }
                fill(); repaintAll(); return;
            case LIBB_ASSIGNED: showTheTracks(); return;
            case LIBB_UNLOAD: if (app.projects) { app.projects->unload (model.track); rebuild(); } return;
            case LIBB_SETTING: openList (LP::Setting); return;
            default: return;
        }
    }
    void star (int i)
    {
        if (i >= count() || i < 0 || list == nullptr) return;
        const auto k = keyAt (i); auto& s = isDir (i) ? marks.starDirs : marks.stars;
        if (isDir (i) && dirs[(size_t) i] < 2) return;
        const bool on = s.insert (k).second; if (! on) s.erase (k);
        marks.dirty = true;
        if (isDir (i)) list->d[(size_t) dirs[(size_t) i]].star = on; else { auto& f = list->e[entry (i)].flags; f = (uint8_t) (on ? f | lib::Star : f & ~lib::Star); }
        logLine (juce::String ("library: star ") + (on ? "on " : "off ") + juce::String::fromUTF8 (k.c_str()));
        fill(); repaintAll();                                                  // the row stays where it is until the list is made again
    }
    void setGroup (int g)
    {
        const auto k = cursorKey(); if (k.empty()) { teach = false; refill(); return; }
        auto& m = isDir (cursor) ? marks.groupDir : marks.group;
        if (g == lib::Unsorted) m.erase (k); else m[k] = (uint8_t) g;             // UNSORTED = what its name says again
        marks.dirty = true; teach = false; list->apply (marks);
        logLine ("library: " + juce::String::fromUTF8 (k.c_str()) + " = " + (g == lib::Unsorted ? "as its name" : lib::groupName (g)));
        view(); show();
    }
    void folderUp()
    {
        if (dir < 0 || list == nullptr) return;
        const int was = dir; dir = list->d[(size_t) dir].parent; view(); cursor = top = 0;
        for (int i = 0; i < (int) dirs.size(); ++i) if (dirs[(size_t) i] == was) cursor = i;
        show();
    }
    void activate()
    {
        if (list == nullptr || cursor >= count()) return;
        if (isDir (cursor)) { dir = dirs[(size_t) cursor]; cursor = top = 0; refill(); return; }
        assignFile (cursorFile());
    }
    void assigned (const juce::File& f) override
    {
        loadedAt = app.nowSec(); cameFor = model.track; cameWith = f;
        if (list != nullptr) if (const auto k = list->keyOfPath (f.getFullPathName().toStdString()); ! k.empty()) marks.use (k);
    }
    void showTheTracks()
    {
        const auto f = assignedFile(); const int i = list != nullptr && f != juce::File() ? list->find (list->keyOfPath (f.getFullPathName().toStdString())) : -1;
        if (i < 0) { logLine ("ASSIGNED SAMPLE: " + (f == juce::File() ? juce::String ("none") : f.getFullPathName() + " not under the Samples folders")); return; }
        auto at = [&] { for (int k = (int) dirs.size(); k < count(); ++k) if (entry (k) == (uint32_t) i) return k; return -1; };
        if (at() < 0) { tab = LIB_FOLDERS; kbd = false; dir = (int) list->e[(size_t) i].dir; view(); }      // not in this list: its folder
        cursor = juce::jmax (0, at()); show(); moved();
    }
    void moved()
    {
        vm.kbd = tab == LIB_SEARCH && kbd ? &field : nullptr;
        top = listwin_follow (cursor, top, count(), library_visible (&vm));
        const auto f = cursor < count() && ! isDir (cursor) ? cursorFile() : juce::File();
        if (f != lastFile) vm.wave_on = 0;
        fill(); repaintList(); repaint ({ 686, 140, 96, 50 });
        if (! model.preview || f == lastFile) return;
        lastFile = f;
        if (f == juce::File()) stopPreview(); else startPreview (f);
    }
    void previewStarted (const pcm::Buf& b) override                          // the sound's outline (its first 30 s)
    {
        int peak = 1; int w[LIB_WAVE] {};
        const int n = b.getNumSamples(); if (n <= 0) return;
        for (int k = 0; k < LIB_WAVE; ++k)
        {
            const int a = (int) ((int64_t) n * k / LIB_WAVE), z = juce::jmax (a + 1, (int) ((int64_t) n * (k + 1) / LIB_WAVE)), st = juce::jmax (1, (z - a) / 64);
            float m = 0; for (int i = a; i < z; i += st) m = juce::jmax (m, std::abs (b.getSample (0, i)));
            w[k] = (int) (m * 1000.0f); peak = juce::jmax (peak, w[k]);
        }
        for (int k = 0; k < LIB_WAVE; ++k) vm.wave[k] = (unsigned char) (w[k] * 255 / peak);
        vm.wave_on = 1; repaintList();
    }
    void replaceNode (const juce::File& from, const juce::File& to) override   // renamed / deleted: the marks go along, the list is read again
    {
        if (list == nullptr) return;
        const auto a = list->keyOfPath (from.getFullPathName().toStdString());
        if (! a.empty()) marks.renamed (a, to == juce::File() ? std::string() : list->keyOfPath (to.getFullPathName().toStdString()));
        rescan();
    }
};
