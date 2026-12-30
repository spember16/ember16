// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [files] UTILITY > SYSTEM > APPS > FILES: the file manager (OPTIMIZATION_NOTES.md FILE MANAGEMENT / FOLDERS). Work is done by
// FileOps.h (fops) on its own thread with a progress popup (BACK = cancel); only inside PIONEER DJ SAMPLER.
// Look: the UTILITY list (src/utility.c) with our title; stock's popups (message / confirm / keyboard / progress) and
// the small list popup for the action menu.
// Places (top level): INTERNAL / USB sections (free space) with Samples, Projects, MIDI (made with MIDI/Guides when
// first opened), Trash; TOOLS: FIND UNUSED SAMPLES.
// Controls: big encoder = cursor; press = open a folder / select or unselect a file (multi-select); SHIFT + press (or
// a second tap on the title bar) = the action menu: SELECT ALL / NONE, COPY TO, MOVE TO, RENAME, DELETE, NEW FOLDER,
// SORT (NAME / DATE / SIZE / LENGTH), INFO; in the trash: RESTORE, DELETE FOREVER, EMPTY TRASH. COPY / MOVE TO: go to
// the destination folder and press its first row ("> COPY HERE" / "> MOVE HERE"). BACK = up one folder, at the top
// back to UTILITY. [tidy3] A .mid file inside a MIDI folder: IMPORT TO TRACK (user option C; was the SEQUENCE strip's
// 2nd tap) -> stock's list popup of the 16 tracks (selector / BACK) -> midi/MidiImport.h into the current scene /
// pattern of the picked track -> stock's MESSAGE popup with the result. Used samples (rename / move / delete): the projects that use them are shown first (option C); OK
// updates their sample paths through the normal safe save (and the open project's in memory).
// [knobfiles] TOOLS: MOVE TO USB COPY (MoveToUsb.h): internal samples with a byte-identical stick copy -> a list (press =
// include / leave out, the first row = MOVE, SHIFT + press = menu with INFO = the projects using it); OK rewrites those
// projects to the stick path and puts the internal copies in the internal trash (restorable); the space returns when
// the trash is emptied. TRASH AUTO-EMPTY (OFF / 7 / 30 DAYS): FILES empties older trash entries when it opens.
// [filesroot] ALL FILES rows (one per drive, first under its section): INTERNAL = the PIONEER DJ SAMPLER folder, USB =
// the whole stick (as CHOP's OPEN list); full folder browsing with every action above; BACK climbs to the drive's top,
// then to the places. Protected system areas (fops::guardOf: System, the boot menu's files, app data folders ...) are
// shown but never renamed, moved or deleted; nothing is put into a read only one (value "SYSTEM", title "(READ ONLY)").
// PREVIEW (FilePreview.h): the cursor resting on an audio file plays it once, streamed (any length), as BROWSE's
// preview; the dock ([uipolish] stock's dock, 9 list rows above it): PREVIEW ON / OFF (knob 1 or tap; machine setting),
// OUTPUT (BROWSE's MONITOR, shared: knob 5 or tap), VOLUME (BROWSE's preview VOLUME, shared: knob 6). Stops on a
// folder, BACK, a menu / popup / job and leaving. [uipolish] SORT and TRASH AUTO-EMPTY are drop-downs (the stock list
// popup); multi-selected rows carry a check mark; COPY / MOVE TO shows "COPY TO: <folder>" and a CANCEL row.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../FileOps.h"
#include "../MoveToUsb.h"                    // [knobfiles] MOVE TO USB COPY, TRASH AUTO-EMPTY
#include "../pages/BrowsePage.h"                 // BrowsePage::infoLines, smpui::NameKeys
#include "../pages/SongPages.h"                  // [tidy3] songui::List (stock list popup)
#include "../midi/MidiImport.h"                  // [tidy3]
#include "AppRegistry.h"
#include "../DirCount.h"                         // [chop] folder item counts
#include "../SampleEdit.h"                       // [sampleedit] NORMALIZE (COPY)
#include "../Adjunct.h"                          // [sampleedit] the original's tempo for the copy
#include "../FilePreview.h"                      // [filesroot] PREVIEW WHILE SCROLLING
#include <thread>
extern "C" {
#include "../../../src/utility.h"
#include "../../../src/project.h"
#include "../../../src/trackmenu.h"            // [uipolish] the stock dock (PREVIEW / OUTPUT / VOLUME)
}

class FilesApp final : public Page
{
    friend struct UiSweepFiles;                                           // [uipolish] tools/uisweep_test (files group)
public:
    using Page::Page;
   #ifdef SP16_UI_PROBE
    static FilesApp*& live() { static FilesApp* p = nullptr; return p; }  // [uipolish] the shown FILES, for the harness
    ~FilesApp() override { if (live() == this) live() = nullptr; }
   #endif
    const char* title() const override { return "UTILITY > SYSTEM > APPS > FILES"; }

    void enter() override
    {
       #ifdef SP16_UI_PROBE
        live() = this;
       #endif
        u = {}; u.home = &app.model; formats.registerBasicFormats();
        if (const int n = m2u::autoEmpty (R, juce::Time::getCurrentTime())) logLine ("files: trash auto-empty: " + juce::String (n) + " item(s) purged");   // [knobfiles]
        dircount::shared().invalidate();                                  // [chop] counts fresh on every visit
        pvEnter();                                                        // [filesroot]
        if (lastFolder().isDirectory()) { const auto d = lastFolder(); lastFolder() = juce::File(); rootMode = lastRootMode(); openFolder (d); }   // back from CHOP
        else showPlaces();
    }
    void leave() override { pvLeave(); }                                  // [filesroot]

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        fillAux();                                                        // [uipolish] counts arrive from a worker
        r.run (g, [this] (emit_fn e, void* c)
        {
            utility_walk (&u, e, c);
            utility_walk_crumb ("SYSTEM > APPS > FILES", e, c);                   // [uipolish] F6, as CHOP's crumbs
            walkTitle (e, c);                                             // [uipolish] path cut from the left + SORT
            if ((int) rows.size() > kVis)                                 // our own thumb: the model holds only the window
            {
                int ty = 0, h = 0;                                        // [ui] listwin.h
                if (listwin_thumb ((int) rows.size(), kVis, top, kVis * UTIL_ROW_H - 11, 0, &ty, &h)) skin_sliced ("p0405_scrollbar", nullptr, 773, 149 + ty, 3, h, e, c);
            }
            walkDock (e, c);                                              // [uipolish] PREVIEW / OUTPUT / VOLUME, the stock dock
            if (menuOpen) utility_popup_walk_at ("FILES", menuLabels.data(), menuVals.data(), (int) menu.size(), menuCursor, 0, menuY0(), menuTop, menuVis(), e, c);
            if (pick.open) song_popup_walk (&pick.pop, e, c);                     // [tidy3] IMPORT TO TRACK, [uipolish] SORT, AUTO-EMPTY
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);
        });
    }
    // [uipolish] any popup (action menu, list, message / confirm / keyboard / progress): the Shell dims the status bar
    bool popupOpen() const override { return menuOpen || pick.open || pop.kind != POP_NONE; }

    bool button (const char* n, bool down) override
    {
        if (kbd_shift (&pop, n, down)) repaint ({ 0, 312, SCREEN_W, 168 });   // [ui] stock: capitals while SHIFT is held
        if (! down) return false;
        const bool sel = ! std::strcmp (n, "selector"), back = ! std::strcmp (n, "back");
        if (back || sel) pvStop();                                        // [filesroot] BACK / an action: the preview stops
        if (job != nullptr)                                               // a file job runs: every button is ours (HOME too),
        {                                                                 // so its completion (option C) is never dropped
            if (back) job->cancel = true;
            return true;
        }
        if (pick.open && pop.kind == POP_NONE)                            // [tidy3] the track list, [uipolish] SORT / AUTO-EMPTY
        {
            if (back) { pick.open = false; repaintAll(); return true; }
            if (sel) { pick.open = false; picked (pick.selected()); return true; }
            return false;
        }
        if (pop.kind != POP_NONE)
        {
            if (back) { if (pop.kind == POP_PROGRESS) { if (job) job->cancel = true; } else closePop(); return true; }
            if (sel) { if (pop.kind == POP_MESSAGE) closePop(); else if (pop.kind == POP_NAME) popOk(); return true; }
            return false;
        }
        if (menuOpen)
        {
            if (back) { menuOpen = false; repaintAll(); return true; }
            if (sel) { menuOpen = false; runMenu (menuCursor); return true; }
            return false;
        }
        if (sel) { if (app.held ("shift")) openMenu(); else press(); return true; }
        if (back) { return up(); }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        const int d = ps.enc_delta[6];
        if (pop.kind == POP_NONE && ! pick.open && ! menuOpen) pvKnobs (ps);   // [filesroot] knob 5 OUTPUT, knob 6 VOLUME
        if (d == 0 || pop.kind != POP_NONE) return;
        if (pick.open) { pick.move (d); repaintAll(); return; }          // [tidy3]
        if (menuOpen) { menuCursor = juce::jlimit (0, (int) menu.size() - 1, menuCursor + (d > 0 ? 1 : -1)); menuFollow(); repaintAll(); return; }
        moveCursor (d);
    }

    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE)
        {
            if (pop.kind == POP_PROGRESS) return true;
            char key[96];
            if (! popup_hit (&pop, x, y, key, sizeof key)) return true;
            const juce::String k (key);
            if (k == "bt_1_p0001_genbtn") { if (pop.kind == POP_MESSAGE) closePop(); else closePop(); }
            else if (k == "bt_2_p0001_genbtn") popOk();
            else if (pop.kind == POP_NAME && smpui::NameKeys::key (pop, k)) repaintAll();
            return true;
        }
        if (pick.open)                                                    // [uipolish] SORT / AUTO-EMPTY rows: tap = choose;
        {                                                                 // [tidy3] the track list stays as stock (not touchable)
            if (pickFor == PickFor::Track) return true;
            if (! song_popup_inside (&pick.pop, x, y)) { pick.open = false; repaintAll(); return true; }
            const int ry = pick.pop.y0 + 39;
            if (y >= ry && y < ry + pick.pop.visible * UTIL_ROW_H)
            {
                const int rI = pick.pop.top + (y - ry) / UTIL_ROW_H;
                if (rI >= 0 && rI < pick.pop.n) { pick.pop.cursor = rI; pick.open = false; picked (pick.selected()); }
            }
            return true;
        }
        if (menuOpen)
        {
            const int r = menuRowAt (x, y);
            if (r == -2 || r == -3) menuOpen = false;
            else if (r >= 0) { menuOpen = false; runMenu (r); return true; }
            repaintAll();
            return true;
        }
        if (juce::Rectangle<int> (18, 108, 764, 28).contains (x, y)) { openMenu(); return true; }   // the title = menu
        if (stripTouch (x, y)) return true;                                       // [filesroot] [uipolish] the dock
        if (y >= UTIL_Y0 && y < UTIL_Y0 + kVis * UTIL_ROW_H && x >= 18 && x < 768)
        {
            const int r = top + (y - UTIL_Y0) / UTIL_ROW_H;
            if (r >= (int) rows.size() || inert (rows[(size_t) r])) return true;
            if (r == cursor) { pvStop(); press(); } else { cursor = r; show(); pvFollow(); }   // [filesroot] preview
            return true;
        }
        return false;
    }
    TouchTarget touchTarget (int, int) override { return TouchTarget::button ({ 0, 0, SCREEN_W, SCREEN_H }); }

    void tick() override
    {
        fprev::shared().poll (juce::Time::getMillisecondCounterHiRes());   // [filesroot] the debounced preview start
        if (const int g = dircount::shared().gen(); g != countGen) { countGen = g; repaint ({ 18, UTIL_Y0, 764, kVis * UTIL_ROW_H }); }   // [chop]
        if (job == nullptr) return;
        if (pop.kind == POP_PROGRESS && pop.progress != job->percent()) { pop.progress = job->percent(); repaintAll(); }
        if (! job->finished.load()) return;
        auto j = job; job.reset();
        dircount::shared().invalidate();                                  // [chop] a file job changed folders
        auto then = std::move (jobDone); jobDone = nullptr;
        if (pop.kind == POP_PROGRESS) closePop();
        if (then) then (*j);
    }

private:
    enum class Kind { Header, Place, Dir, File, Trash, Unused, Here, Tool, Dup, DupGo, Setting, Root, Note };   // [knobfiles] Dup..Setting, [filesroot] Root, [uipolish] Note
    // [uipolish] aux = dim text right-aligned in the value cell (size, date, free space); dim = shown disabled, inert
    // fit = value is a folder path cut from the LEFT to what the cell has left beside aux (done for the shown rows only)
    struct Row { Kind kind; juce::String label, value; juce::File file; int vol = 0; bool selected = false; juce::String aux {}; bool dim = false; bool fit = false; };
    static constexpr int kVis = 9;       // [uipolish] list rows shown (143..395): the stock dock (404..480) below
    static bool inert (const Row& r) { return r.kind == Kind::Header || r.kind == Kind::Note || r.dim; }
    enum class View { Places, Folder, Trash, Unused, Dups } view = View::Places;   // [knobfiles] Dups
    enum class Sort { Name, Date, Size, Length } sort = Sort::Name;
    std::vector<Row> rows;
    int cursor = 0, top = 0;
    int countGen = -1;                   // [chop] dircount generation shown
    utility_model_t u {};
    juce::String titleText;
    juce::File dir;                      // Folder view
    int trashVol = 0;                    // Trash view
    juce::AudioFormatManager formats;
    std::map<juce::String, double> lengths;   // LENGTH sort: seconds by path (read in the background)
    // COPY / MOVE TO: what goes, waiting for a destination
    juce::Array<juce::File> clip;
    bool clipMove = false;
    // popups
    popup_t pop {};
    juce::String popTitle, popLines[8];
    std::function<void()> onOk;          // CONFIRM OK
    std::function<void (const juce::String&)> onName;
    std::shared_ptr<fops::Job> job;
    std::function<void (fops::Job&)> jobDone;
    // action menu
    bool menuOpen = false;
    int menuCursor = 0;
    std::vector<juce::String> menu;
    std::vector<const char*> menuLabels, menuVals;
    std::vector<std::function<void()>> menuDo;

    const fops::Roots R = [] { auto r = fops::unitRoots(); r.drives = true; return r; }();   // [filesroot] whole stick reachable
    bool rootMode = false;               // [filesroot] entered through an ALL FILES row: BACK climbs to the drive's top
    void repaintAll() { repaint ({ 0, 0, SCREEN_W, SCREEN_H }); }

    // ---------------------------------------------------------------- the list
    void show()
    {
        if (rows.empty()) rows.push_back ({ Kind::Note, "EMPTY", {}, {} });
        cursor = juce::jlimit (0, (int) rows.size() - 1, cursor);
        for (int k = cursor; k < (int) rows.size(); ++k) if (! inert (rows[(size_t) k])) { cursor = k; break; }   // [uipolish] never on a note
        top = listwin_follow (cursor, top, (int) rows.size(), kVis);    // [ui] window in 0 .. n - visible
        if (cursor <= 1) top = 0;
        u.visible = kVis; u.title = "";                                   // [uipolish] our own title (walkTitle)
        u.top = 0; u.n = 0; u.cursor = cursor - top;
        static char labels[kVis][140];
        for (int i = 0; i < kVis && top + i < (int) rows.size(); ++i)
        {
            const auto& r = rows[(size_t) (top + i)];
            std::snprintf (labels[i], sizeof labels[i], "%s", r.label.toRawUTF8());   // [uipolish] selection = check mark (no "* ")
            u.rows[i].label = labels[i];
            u.rows[i].header = r.kind == Kind::Header ? 1 : 0;
            u.rows[i].dim = r.kind == Kind::Note || r.dim ? 1 : 0;
            u.rows[i].check = r.selected ? 1 : 0;
            std::snprintf (u.rows[i].value, sizeof u.rows[i].value, "%s",
                           (r.fit ? cutLeft (r.value, 335 - (r.aux.isEmpty() ? 0 : textW (r.aux) + 12), 39) : r.value).toRawUTF8());   // [uipolish] F1
            u.n = i + 1;
        }
        repaintAll();
    }
    void moveCursor (int d)
    {
        int c = cursor;
        for (int k = 0; k < std::abs (d); ++k)
        {
            int n = c + (d > 0 ? 1 : -1);
            while (n >= 0 && n < (int) rows.size() && inert (rows[(size_t) n])) n += d > 0 ? 1 : -1;
            if (n < 0 || n >= (int) rows.size()) break;
            c = n;
        }
        cursor = c; show();
        pvFollow();                                                         // [filesroot]
    }
    static bool hidden (const juce::File& f) { return f.getFileName().startsWithChar ('.') || (f.existsAsFile() && fops::isCompanion (f)); }
    juce::Array<juce::File> selection() const
    {
        juce::Array<juce::File> s;
        for (auto& r : rows) if (r.selected) s.add (r.file);
        if (s.isEmpty() && cursor < (int) rows.size() && (rows[(size_t) cursor].kind == Kind::Dir || rows[(size_t) cursor].kind == Kind::File
                                                           || rows[(size_t) cursor].kind == Kind::Trash || rows[(size_t) cursor].kind == Kind::Unused))
            s.add (rows[(size_t) cursor].file);
        return s;
    }

    void showPlaces()
    {
        pvStop();                                                           // [filesroot]
        view = View::Places; rows.clear(); titleText = "FILES"; rootMode = false;   // [uipolish] the crumb has the path
        if (! clip.isEmpty())                                               // [uipolish] F10: COPY / MOVE TO shown, its way out first
        {
            titleText = juce::String (clipMove ? "MOVE" : "COPY") + " " + itemsText (clip.size()) + " TO: CHOOSE A FOLDER";
            rows.push_back ({ Kind::Tool, "CANCEL " + juce::String (clipMove ? "MOVE" : "COPY") + " (" + itemsText (clip.size()) + ")", {}, {} });
        }
        for (int v : { 0, 1 })
        {
            const auto root = fops::rootOf (R, v);
            const bool there = v == 0 || root.getParentDirectory().isDirectory();
            const auto sp = fops::space (root.isDirectory() ? root : root.getParentDirectory());
            // [uipolish] section title = the drive; its free space (caps) right-aligned, dim
            Row h { Kind::Header, v ? "USB" : "INTERNAL", {}, {} };
            h.aux = there ? fops::sizeText (sp.freeBytes) + " FREE OF " + fops::sizeText (sp.totalBytes) : juce::String ("NOT CONNECTED");
            rows.push_back (h);
            if (! there) continue;
            if (const auto top = fops::topOf (R, v); top != juce::File())       // [filesroot] the whole drive
                rows.push_back ({ Kind::Root, v ? "ALL FILES (WHOLE USB STICK)" : "ALL FILES (PIONEER DJ SAMPLER)",
                                  top.isDirectory() ? juce::String ("FOLDER") : juce::String ("NOT MADE YET"), top, v });
            for (auto* n : { "Samples", "Projects", "MIDI" })                   // [uipolish] FOLDER + count, as ALL FILES
                rows.push_back ({ Kind::Place, n, root.getChildFile (n).isDirectory() ? juce::String ("FOLDER") : juce::String ("NOT MADE YET"), root.getChildFile (n), v });
            const auto tl = fops::trashList (root);
            Row t { Kind::Trash, "TRASH", tl.empty() ? juce::String ("EMPTY") : juce::String ((int) tl.size()) + ((int) tl.size() == 1 ? " ITEM" : " ITEMS"), {}, v };
            if (! tl.empty()) t.aux = fops::sizeText (fops::trashBytes (root));   // [uipolish] TRASH in caps like its title (F13)
            rows.push_back (t);
        }
        rows.push_back ({ Kind::Header, "TOOLS", {}, {} });
        rows.push_back ({ Kind::Tool, "FIND UNUSED SAMPLES", {}, {} });
        {
            Row m { Kind::Tool, "MOVE TO USB COPY", {}, {} };                // [knobfiles]
            m.dim = ! R.usb.isDirectory();                                    // [uipolish] no stick: disabled, inert (F8)
            if (m.dim) m.value = R.usb.getParentDirectory().isDirectory() ? "NO SAMPLER FOLDER ON USB" : "NO USB STICK";
            rows.push_back (m);
        }
        {
            const int d = m2u::autoEmptyDays (R);
            rows.push_back ({ Kind::Setting, "TRASH AUTO-EMPTY", d > 0 ? juce::String (d) + " DAYS" : juce::String ("OFF"), {} });
        }
        show();
    }
    static juce::String itemsText (int n) { return juce::String (n) + (n == 1 ? " ITEM" : " ITEMS"); }   // [uipolish]

    juce::String valueOf (const juce::File& f)
    {
        if (fops::guardOf (R, f).lock == fops::Lock::Tree && fops::guardOf (R, f.getParentDirectory()).lock != fops::Lock::Tree) return "SYSTEM";   // [filesroot]
        if (f.isDirectory()) return "FOLDER";
        switch (sort)
        {
            case Sort::Date: return f.getLastModificationTime().formatted ("%Y-%m-%d %H:%M");
            case Sort::Length:
                if (auto it = lengths.find (f.getFullPathName()); it != lengths.end() && it->second >= 0)
                    return juce::String (it->second, 2) + " s";
                return fops::isSample (f) ? juce::String ("-") : fops::sizeText (f.getSize());
            default: return fops::sizeText (f.getSize());
        }
    }

    void openFolder (const juce::File d, const juce::File focus = {})   // [filesroot] by value: callers pass the member dir (BACK focus)
    {
        pvStop();                                                           // [filesroot] a folder: the preview stops
        if (! fops::reachDir (R, d) || ! d.isDirectory()) { message ("FILES", "Not on a drive."); return; }   // [filesroot] whole drives
        if (d.getFileName() == "MIDI" && fops::volumeOf (R, d) >= 0 && d.getParentDirectory() == fops::rootOf (R, fops::volumeOf (R, d)))
            fops::guidesDir (d.getParentDirectory(), true);               // FOLDERS: MIDI + MIDI/Guides when first needed
        view = View::Folder; dir = d;
        titleText = where (d);
        auto all = d.findChildFiles (juce::File::findFilesAndDirectories, false, "*");
        all.removeIf ([] (const juce::File& f) { return hidden (f); });
        std::sort (all.begin(), all.end(), [this] (const juce::File& a, const juce::File& b)
        {
            if (a.isDirectory() != b.isDirectory()) return a.isDirectory();
            if (a.isDirectory()) return a.getFileName().compareNatural (b.getFileName()) < 0;   // [uipolish] folders: by name
            switch (sort)
            {
                case Sort::Date: if (a.getLastModificationTime() != b.getLastModificationTime()) return a.getLastModificationTime() > b.getLastModificationTime(); break;
                case Sort::Size: if (a.getSize() != b.getSize()) return a.getSize() > b.getSize(); break;
                case Sort::Length:
                {
                    const double la = lengths.count (a.getFullPathName()) ? lengths[a.getFullPathName()] : -1, lb = lengths.count (b.getFullPathName()) ? lengths[b.getFullPathName()] : -1;
                    if (la != lb) return la > lb;
                    break;
                }
                default: break;
            }
            return a.getFileName().compareNatural (b.getFileName()) < 0;   // [uipolish] BROWSE's order: "[Imported]" first (F7)
        });
        rows.clear();
        if (! clip.isEmpty())                                                // [uipolish] COPY / MOVE TO: the action + a way out
        {
            if (fops::canWriteInto (R, d).isEmpty())                         // [filesroot] never into a protected folder
                rows.push_back ({ Kind::Here, juce::String (clipMove ? "MOVE" : "COPY") + " HERE (" + itemsText (clip.size()) + ")", {}, d });
            rows.push_back ({ Kind::Tool, "CANCEL " + juce::String (clipMove ? "MOVE" : "COPY"), {}, {} });
        }
        for (auto& f : all) rows.push_back ({ f.isDirectory() ? Kind::Dir : Kind::File, f.getFileName(), valueOf (f), f });
        cursor = 0;
        for (int i = 0; i < (int) rows.size(); ++i) if (rows[(size_t) i].file == focus && focus != juce::File()) cursor = i;
        top = 0;
        if (all.isEmpty()) rows.push_back ({ Kind::Note, "EMPTY FOLDER", {}, {} });   // [uipolish] a dim note, not a section bar
        show();
    }

    void showTrash (int v)
    {
        pvStop();                                                           // [filesroot]
        view = View::Trash; trashVol = v; rows.clear();
        titleText = juce::String (v ? "USB" : "INTERNAL") + " > TRASH";
        for (auto& t : fops::trashList (fops::rootOf (R, v)))
        {   // [uipolish] where it came from (cut from the left) + when (dim, right)
            Row r { Kind::Trash, t.item.getFileName(), {}, t.holder, v };
            r.aux = t.when.formatted ("%Y-%m-%d %H:%M");
            r.value = t.origin.upToLastOccurrenceOf ("/", false, false); r.fit = true;
            rows.push_back (r);
        }
        cursor = top = 0;
        if (rows.empty()) rows.push_back ({ Kind::Note, "TRASH IS EMPTY", {}, {} });   // [uipolish] F13
        show();
    }

    void findUnused()
    {
        auto out = std::make_shared<juce::Array<juce::File>>();
        const auto open = app.projects != nullptr ? app.projects->urls() : std::set<juce::String>();
        progress ("FIND UNUSED SAMPLES", "Reading every project");
        run ([out, open, r = R] (fops::Job& j)
             {
                 *out = fops::unusedSamples (r, fops::scanProjects (r, &j), open);
                 std::sort (out->begin(), out->end(), [] (const juce::File& a, const juce::File& b)   // [uipolish] by folder, then name
                            { return a.getFullPathName().compareNatural (b.getFullPathName()) < 0; });
             },
             [this, out] (fops::Job& j)
             {
                 if (j.cancel.load()) return;
                 view = View::Unused; rows.clear();
                 titleText = "UNUSED SAMPLES (" + juce::String (out->size()) + ")";
                 for (auto& f : *out)
                 {   // [uipolish] F1: the file name first; its folder (from the Samples folder, cut from the left) + size
                     const int v = fops::volumeOf (R, f);
                     Row r { Kind::Unused, f.getFileName(), {}, f, v };
                     r.aux = juce::String (v ? "USB  " : "") + fops::sizeText (f.getSize());
                     const auto folder = f.getParentDirectory().getRelativePathFrom (fops::rootOf (R, v).getChildFile ("Samples"));
                     r.value = folder == "." ? juce::String ("Samples") : folder; r.fit = true;   // cut in show(): shown rows only
                     rows.push_back (r);
                 }
                 cursor = top = 0;
                 if (rows.empty()) rows.push_back ({ Kind::Note, "NO UNUSED SAMPLES", {}, {} });
                 logLine ("files: " + juce::String (out->size()) + " unused samples");
                 show();
             });
    }

    void refresh()
    {
        const auto focus = cursor < (int) rows.size() ? rows[(size_t) cursor].file : juce::File();
        const int c = cursor;
        if (view == View::Folder) { openFolder (dir, focus); if (focus == juce::File() || ! focus.exists()) { cursor = c; show(); } }
        else if (view == View::Trash) showTrash (trashVol);
        else if (view == View::Places) showPlaces();
        else if (view == View::Dups) show();                                // [knobfiles]
        else { rows.erase (std::remove_if (rows.begin(), rows.end(), [] (const Row& r) { return r.kind == Kind::Unused && ! r.file.exists(); }), rows.end()); show(); }
    }

    // ---------------------------------------------------------------- press / back
    void press()
    {
        if (cursor >= (int) rows.size()) return;
        auto& r = rows[(size_t) cursor];
        switch (r.kind)
        {
            case Kind::Place: if (! r.file.isDirectory()) r.file.createDirectory(); rootMode = false; openFolder (r.file); return;
            case Kind::Root: if (! r.file.isDirectory()) r.file.createDirectory(); rootMode = true; openFolder (r.file); return;   // [filesroot]
            case Kind::Trash: if (view == View::Places) { showTrash (r.vol); return; } r.selected = ! r.selected; show(); return;
            case Kind::Tool:
                if (r.dim) return;                                               // [uipolish] disabled (no stick): inert
                if (r.label.startsWith ("CANCEL")) { clip.clear(); if (view == View::Folder) openFolder (dir); else showPlaces(); }   // [uipolish] in place
                else if (r.label == "MOVE TO USB COPY") dupScan(); else findUnused();
                return;
            case Kind::Setting:                                                  // [knobfiles] [uipolish] a drop-down: OFF / 7 / 30 DAYS
            {
                pick.clear();
                pick.add ("OFF", false, 0); pick.add ("7 DAYS", false, 7); pick.add ("30 DAYS", false, 30);
                pickFor = PickFor::AutoEmpty; pvStop();
                pick.show ("TRASH AUTO-EMPTY", kPickY, 3, m2u::autoEmptyDays (R));
                repaintAll();
                return;
            }
            case Kind::Dup: if (dups.items[(size_t) r.vol].keep.isEmpty()) { r.selected = ! r.selected; dupHeader(); moveCursor (1); } else dupInfo (r.vol); return;
            case Kind::DupGo: dupAsk(); return;
            case Kind::Dir: openFolder (r.file); return;
            case Kind::File: case Kind::Unused: r.selected = ! r.selected; moveCursor (1); return;
            case Kind::Here: dircount::shared().invalidate(); paste(); return;   // [chop]
            default: return;
        }
    }
    bool up()
    {
        if (view == View::Folder && rootMode)                               // [filesroot] up to the drive's top, then the places
        {
            if (fops::isTop (R, dir) || ! fops::reachDir (R, dir.getParentDirectory())) { const auto from = dir; showPlaces(); focusFile (from); return true; }
            openFolder (dir.getParentDirectory(), dir); return true;
        }
        if (view == View::Folder)
        {
            const auto parent = dir.getParentDirectory();
            if (fops::inside (R, parent)) { openFolder (parent, dir); return true; }
            const auto from = dir; showPlaces(); focusFile (from); return true;   // [uipolish] F12: back on its row
        }
        if (view != View::Places)                                           // [uipolish] F12: back on the row it came from
        {
            const auto was = view; const int v = trashVol;
            showPlaces();
            for (int i = 0; i < (int) rows.size(); ++i)
            {
                const auto& r = rows[(size_t) i];
                if ((was == View::Trash && r.kind == Kind::Trash && r.vol == v) || (was == View::Unused && r.label == "FIND UNUSED SAMPLES")
                    || (was == View::Dups && r.label == "MOVE TO USB COPY")) { cursor = i; show(); break; }
            }
            return true;
        }
        return false;                                                       // AppHost: back to UTILITY
    }

    // ---------------------------------------------------------------- the action menu
    void add (const juce::String& label, std::function<void()> f) { menu.push_back (label); menuDo.push_back (std::move (f)); }
    void openMenu()
    {
        pvStop();                                                           // [filesroot]
        menu.clear(); menuDo.clear();
        const auto sel = selection();
        if (view == View::Folder)
        {
            // [filesroot] protected items: COPY (out) and INFO only; a read only folder: nothing new inside
            juce::String locked;
            for (auto& f : sel) if (const auto g = fops::guardOf (R, f); g.lock != fops::Lock::None) { locked = f.getFileName() + ": " + g.why; break; }
            const bool ro = fops::canWriteInto (R, dir).isNotEmpty();
            add ("SELECT ALL", [this] { for (auto& r : rows) if ((r.kind == Kind::File || r.kind == Kind::Dir) && ! fops::isProtected (R, r.file)) r.selected = true; show(); });
            add ("SELECT NONE", [this] { for (auto& r : rows) r.selected = false; show(); });
            if (! sel.isEmpty())
            {
                add ("COPY TO...", [this, sel] { startClip (sel, false); });
                if (locked.isEmpty())
                {
                    add ("MOVE TO...", [this, sel] { startClip (sel, true); });
                    if (sel.size() == 1) add ("RENAME", [this, sel] { askRename (sel[0]); });
                    add ("DELETE", [this, sel] { askDelete (sel); });
                }
                else add ("PROTECTED: WHY?", [this, locked] { setPop (POP_MESSAGE, "PROTECTED", { locked, "It cannot be renamed, moved or deleted here.", "COPY TO still works." }); pop.buttons[0] = "OK"; });
                if (sel.size() == 1) add ("INFO", [this, sel] { info (sel[0]); });
                if (sel.size() == 1 && sel[0].existsAsFile() && sel[0].hasFileExtension ("wav;aif;aiff;flac;mp3") && apps::find ("CHOP") >= 0 && feat::on (feat::ChopFromFiles))   // [chop] [package]
                    add ("OPEN IN CHOP", [this, sel] { openInChop (sel[0]); });
                if (sel.size() == 1 && sel[0].existsAsFile() && sel[0].hasFileExtension ("wav;aif;aiff;flac;mp3") && ! ro)   // [sampleedit] [filesroot] writes beside it
                    add ("NORMALIZE (COPY)", [this, sel] { askNormalize (sel[0]); });
                if (sel.size() == 1 && feat::on (feat::MidiImport) && midiimp::importable (sel[0], fops::rootOf (R, fops::volumeOf (R, sel[0]))))   // [tidy3] [package]
                    add ("IMPORT TO TRACK", [this, sel] { pickTrack (sel[0]); });
            }
            if (! ro) add ("NEW FOLDER", [this] { askName ("NEW FOLDER", "Folder name:", "", [this] (const juce::String& n)
                { juce::File made; if (auto e = fops::newFolder (R, dir, n, &made); e.isNotEmpty()) message ("NEW FOLDER", e); else openFolder (dir, made); }); });
            add ("SORT", [this] { openSort(); });                           // [uipolish] F3: value = the sort; a drop-down
        }
        else if (view == View::Trash)
        {
            if (! sel.isEmpty())
            {
                add ("RESTORE", [this, sel] { trashOp (sel, true); });
                add ("DELETE FOREVER", [this, sel] { confirm ("DELETE FOREVER", { juce::String (sel.size()) + " item(s) cannot be restored afterwards.", "Delete them?" }, [this, sel] { trashOp (sel, false); }); });
            }
            add ("EMPTY TRASH", [this] { confirm ("EMPTY TRASH", { "Everything in this trash goes for good.", "Empty it?" }, [this] {
                for (auto& t : fops::trashList (fops::rootOf (R, trashVol))) fops::purge (t); showTrash (trashVol); }); });
        }
        else if (view == View::Dups)                                       // [knobfiles]
        {
            add ("SELECT ALL", [this] { for (auto& r : rows) if (r.kind == Kind::Dup && dups.items[(size_t) r.vol].keep.isEmpty()) r.selected = true; dupHeader(); show(); });
            add ("SELECT NONE", [this] { for (auto& r : rows) r.selected = false; dupHeader(); show(); });
            if (cursor < (int) rows.size() && rows[(size_t) cursor].kind == Kind::Dup) add ("INFO", [this] { dupInfo (rows[(size_t) cursor].vol); });
            add ("MOVE SELECTED", [this] { dupAsk(); });
        }
        else if (view == View::Unused)
        {
            add ("SELECT ALL", [this] { for (auto& r : rows) if (r.kind == Kind::Unused) r.selected = true; show(); });
            add ("SELECT NONE", [this] { for (auto& r : rows) r.selected = false; show(); });
            if (! sel.isEmpty()) add ("DELETE (TO TRASH)", [this, sel] { askDelete (sel); });
            if (sel.size() == 1) add ("INFO", [this, sel] { info (sel[0]); });
        }
        if (menu.empty()) return;
        menuLabels.clear(); menuVals.clear();
        for (auto& m : menu) { menuLabels.push_back (m.toRawUTF8()); menuVals.push_back (m == "SORT" ? sortName (sort) : ""); }   // [uipolish] F3
        menuCursor = 0; menuTop = 0; menuOpen = true; repaintAll();
    }
    // [uipolish] F2: at most 8 rows shown (the menu scrolls), the whole frame above the dock (bottom <= 390)
    int menuTop = 0;
    int menuVis() const { return juce::jmin (8, (int) menu.size()); }
    int menuY0() const { return juce::jmin (UPOP_Y, 390 - (41 + menuVis() * UTIL_ROW_H)); }
    void menuFollow() { menuTop = listwin_follow (menuCursor, menuTop, (int) menu.size(), menuVis()); }
    int menuRowAt (int x, int y) const                     // row, -1 elsewhere inside, -2 outside, -3 the close X
    {
        const int y0 = menuY0(), ry = y0 + UPOP_ROW_Y - UPOP_Y, n = menuVis();
        if (x >= 650 && x < 690 && y >= y0 && y < y0 + 36) return -3;
        if (x < UPOP_X || x >= UPOP_X + 580 || y < y0 || y >= ry + n * UTIL_ROW_H + 4) return -2;
        if (x >= 113 && x < 675 && y >= ry && y < ry + n * UTIL_ROW_H) return menuTop + (y - ry) / UTIL_ROW_H;
        return -1;
    }
    void runMenu (int i) { dircount::shared().invalidate(); repaintAll(); if (i >= 0 && i < (int) menuDo.size()) { auto f = menuDo[(size_t) i]; f(); } }

    // [chop] UTILITY > SYSTEM > APPS > CHOP on f; its BACK returns here. Deferred (this app is destroyed on the way) and through
    // UTILITY: the App page is already the shown one, so going "to" it again would not rebuild it
    void openInChop (const juce::File& f)
    {
        apps::returnApp() = apps::find ("FILES"); apps::pendingFile() = f;
        lastFolder() = dir; lastRootMode() = rootMode;                      // [filesroot]
        logLine ("files: open in CHOP " + f.getFullPathName());
        AppContext* a = &app;
        juce::MessageManager::callAsync ([a] { if (! a->go) return; apps::pending() = apps::find ("CHOP"); a->go (PageId::Utility); a->go (PageId::App); });
    }
    static juce::File& lastFolder() { static juce::File d; return d; }
    static bool& lastRootMode() { static bool m = false; return m; }       // [filesroot]
    // [sampleedit] NORMALIZE (COPY): CHOP's rule (peak -> -0.1 dBFS) over the whole file into <name>_norm.wav next to it
    // (same length / rate / bit depth / channels; a FLAC / MP3 becomes a WAV); the original is not touched, no project
    // changes. Two passes in chunks on the job thread (any length), progress, BACK cancels.
    void askNormalize (const juce::File& f)
    {
        const auto dst = sedit::uniqueFile (f.getParentDirectory(), f.getFileNameWithoutExtension(), "_norm");
        confirm ("NORMALIZE", { f.getFileName() + ": peak to -0.1 dB in a new file:", dst.getFileName(), "The original file stays unchanged." }, [this, f, dst]
        {
            progress ("NORMALIZE", dst.getFileName());
            auto nr = std::make_shared<sedit::NormResult>();
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            run ([f, dst, nr] (fops::Job& j)
                 {
                     juce::AudioFormatManager fm; fm.registerBasicFormats();
                     double bpm = 0.0;                                       // the original's sidecar tempo, if it has one
                     if (f.getSiblingFile (f.getFileName() + ".dat").existsAsFile())
                         if (std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f)); r != nullptr)
                             bpm = juce::jmax (0.0, adjunctBpm (f, r->lengthInSamples, r->sampleRate));
                     j.error = sedit::normalizeFile (fm, f, 0, std::numeric_limits<juce::int64>::max(), dst, bpm, &j, nr.get());
                 },
                 [this, f, dst, nr, t0] (fops::Job& j)
                 {
                     logLine ("files: NORMALIZE " + f.getFullPathName() + " -> " + dst.getFileName() + ": "
                              + (j.cancel.load() ? juce::String ("cancelled") : j.error.isNotEmpty() ? j.error
                                 : "peak " + juce::String (nr->peakDb, 2) + " dB, gain " + juce::String (nr->gainDb, 2) + " dB")
                              + " (" + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) + " ms)");
                     if (j.cancel.load()) { if (j.error.isEmpty()) { dst.deleteFile(); dst.getSiblingFile (dst.getFileName() + ".dat").deleteFile(); } openFolder (dir, f); return; }
                     if (j.error.isNotEmpty()) { message ("NORMALIZE", j.error); return; }
                     openFolder (dir, dst);
                     message ("NORMALIZE", dst.getFileName() + ": gain " + juce::String (nr->gainDb, 1) + " dB.");
                 });
        });
    }
    // ([chop] runMenu: any action may change folders, so the counts start over)

    // [uipolish] F3 / F4: SORT = a drop-down of the four orders (cursor on the current one); the title shows it
    static const char* sortName (Sort so) { static const char* n[] = { "NAME", "DATE", "SIZE", "LENGTH" }; return n[(int) so]; }
    void openSort()
    {
        pick.clear();
        for (int k = 0; k < 4; ++k) pick.add (sortName ((Sort) k), false, k);
        pickFor = PickFor::Sort; pvStop();
        pick.show ("SORT", kPickY, 4, (int) sort);
        repaintAll();
    }
    void setSort (Sort to)
    {
        sort = to;
        logLine (juce::String ("files: sort by ") + sortName (sort));
        if (sort != Sort::Length) { openFolder (dir, focusNow()); return; }
        auto out = std::make_shared<std::map<juce::String, double>>();
        auto list = dir.findChildFiles (juce::File::findFiles, false, "*");
        progress ("SORT BY LENGTH", "Reading sample headers");
        run ([out, list] (fops::Job& j)
             {
                 juce::AudioFormatManager fm; fm.registerBasicFormats();
                 j.total = juce::jmax (1, list.size());
                 for (auto& f : list)
                 {
                     if (j.cancel.load()) return;
                     ++j.done;
                     if (! fops::isSample (f)) continue;
                     std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
                     (*out)[f.getFullPathName()] = r != nullptr && r->sampleRate > 0 ? (double) r->lengthInSamples / r->sampleRate : -1.0;
                 }
             },
             [this, out, f = focusNow()] (fops::Job&) { for (auto& kv : *out) lengths[kv.first] = kv.second; openFolder (dir, f); });
    }
    juce::File focusNow() const { return cursor >= 0 && cursor < (int) rows.size() ? rows[(size_t) cursor].file : juce::File(); }
    // [uipolish] a choice from a drop-down (pick): the track of IMPORT TO TRACK, SORT, TRASH AUTO-EMPTY
    enum class PickFor { Track, Sort, AutoEmpty } pickFor = PickFor::Track;
    static constexpr int kPickY = 128;
    void picked (int v)
    {
        if (pickFor == PickFor::Track) { importTo (v); return; }
        if (pickFor == PickFor::Sort) { setSort ((Sort) juce::jlimit (0, 3, v)); return; }
        m2u::setAutoEmptyDays (R, v);
        logLine ("files: trash auto-empty " + (v ? juce::String (v) + " days" : juce::String ("off")));
        const int c = cursor; showPlaces(); cursor = c; show();
    }

    void info (const juce::File& f)
    {
        if (const auto g = fops::guardOf (R, f); g.lock != fops::Lock::None)   // [filesroot]
        {
            setPop (POP_MESSAGE, "INFO", { f.getFileName() + (f.isDirectory() ? "  (folder)" : "  " + fops::sizeText (f.getSize())),
                                           "PROTECTED: " + g.why, g.lock == fops::Lock::Tree ? "Read only: COPY TO still works." : "Its contents can be changed." });
            pop.buttons[0] = "OK"; return;
        }
        if (f.isDirectory()) { message ("INFO", f.getFileName() + ": " + fops::sizeText (fops::bytesOf (f))); return; }
        if (fops::isSample (f)) { setPop (POP_MESSAGE, "INFO", BrowsePage::infoLines (formats, f)); pop.buttons[0] = "OK"; return; }
        setPop (POP_MESSAGE, "INFO", { f.getFileName(), "Size " + fops::sizeText (f.getSize()), f.getLastModificationTime().formatted ("%Y-%m-%d %H:%M"),
                                       fops::companions (f).isEmpty() ? juce::String() : "Sidecars: " + juce::String (fops::companions (f).size()) });
        pop.buttons[0] = "OK";
    }

    // ---------------------------------------------------------------- [tidy3] IMPORT TO TRACK (MIDI FILE IMPORT)
    songui::List pick;
    juce::File pickFile;
    juce::StringArray pickLines;
    void pickTrack (const juce::File& f)
    {
        if (app.seq == nullptr || app.project == nullptr) { message ("IMPORT TO TRACK", "No project is open."); return; }
        pickFile = f; pick.clear();
        for (int t = 0; t < 16; ++t)
        {
            const auto ty = ttype::of (tracks::track (app, t));
            const juce::String name (app.model.track[t].name);
            pick.add (juce::String (t + 1) + "  " + (ty == ttype::Thru ? juce::String ("THRU") : ty == ttype::Midi ? juce::String ("MIDI")
                      : ty == ttype::As1 ? juce::String ("TORAIZ AS-1") : name.isNotEmpty() ? name : juce::String ("SAMPLE")), false, t);
        }
        pvStop();                                                           // [filesroot]
        pickFor = PickFor::Track;                                           // [uipolish]
        pick.show ("IMPORT TO TRACK", 30, 11, app.model.selected & 15);     // [uipolish] 30..381: inside the screen margin, above the dock
        logLine ("files: import " + f.getFileName() + ": pick a track");
        repaintAll();
    }
    void importTo (int t)
    {
        auto* sq = app.seq;
        if (sq == nullptr || app.project == nullptr || t < 0 || t > 15) { repaintAll(); return; }
        const juce::String title = "IMPORT TO TRACK " + juce::String (t + 1);
        auto lines = [this, &title] (const juce::StringArray& l) { setPop (POP_MESSAGE, title, l); pop.buttons[0] = "OK"; };
        midiimp::Target tg;
        if (! midiimp::targetOf (tracks::track (app, t), tg)) { lines ({ "A THRU track plays", "no notes." }); return; }
        juce::MidiFile mf;
        if (! midiimp::load (pickFile, mf)) { lines ({ "Cannot read", pickFile.getFileName() }); return; }
        const int s = sq->currentScene(), k0 = sq->currentPattern();
        const auto p = midiimp::plan (mf, tg, 64 - k0);
        const auto l = midiimp::summary (p, k0);
        logLine ("midiimport: " + pickFile.getFileName() + " -> track " + juce::String (t + 1) + ": " + l.joinIntoString (", ")
                 + (p.merged > 0 ? " (" + juce::String (p.merged) + " repeats merged)" : juce::String()));
        if (p.error.isEmpty())
            midiimp::apply (*sq, p, tg, s, k0, t, app.project->tree.getChildWithName ("SceneData" + juce::String (s)));   // false: nothing placed, nothing touched
        lines (l);
    }

    // ---------------------------------------------------------------- [knobfiles] MOVE TO USB COPY (MoveToUsb.h)
    m2u::Plan dups;
    m2u::Open openNow() const
    {
        m2u::Open o;
        if (app.projects == nullptr || app.project == nullptr) return o;
        o.open = true; o.dirty = app.projects->isModified(); o.file = app.project->file; o.urls = app.projects->urls();
        return o;
    }
    void dupScan()
    {
        if (! R.usb.isDirectory()) { message ("MOVE TO USB COPY", "No USB stick with a PIONEER DJ SAMPLER folder."); return; }
        auto out = std::make_shared<m2u::Plan>();
        const auto open = openNow();
        progress ("MOVE TO USB COPY", "Comparing internal samples with the stick");
        run ([out, open, r = R] (fops::Job& j) { *out = m2u::scan (r, open, j); },
             [this, out] (fops::Job& j)
             {
                 if (j.cancel.load() || out->error == "cancelled") { showPlaces(); return; }
                 if (out->error.isNotEmpty()) { message ("MOVE TO USB COPY", out->error); return; }
                 dups = std::move (*out);
                 logLine ("files: move to USB copy: " + juce::String (dups.internalSamples) + " internal samples, " + juce::String ((int) dups.items.size())
                          + " with a stick copy, " + juce::String (dups.movableCount()) + " movable (" + fops::sizeText (dups.movable()) + "), "
                          + juce::String (dups.unclear.size()) + " unclear paths");
                 showDups();
             });
    }
    void showDups()
    {
        view = View::Dups; rows.clear();
        rows.push_back ({ Kind::DupGo, "", {}, {} });
        for (size_t k = 0; k < dups.items.size(); ++k)
        {
            const auto& i = dups.items[k];
            if (! i.keep.isEmpty()) continue;
            Row r { Kind::Dup, i.internal.getFileName(), fops::sizeText (i.bytes), i.internal, (int) k };   // folder: INFO
            r.aux = juce::String (i.users.size()) + (i.users.size() == 1 ? " PROJECT" : " PROJECTS");   // [uipolish]
            r.selected = true;
            rows.push_back (r);
        }
        bool head = false;
        for (size_t k = 0; k < dups.items.size(); ++k)
        {
            const auto& i = dups.items[k];
            if (i.keep.isEmpty()) continue;
            if (! head) { rows.push_back ({ Kind::Header, "KEPT ON INTERNAL", {}, {} }); head = true; }   // [uipolish] no hint prose
            rows.push_back ({ Kind::Dup, i.internal.getFileName(), "KEPT", i.internal, (int) k });
        }
        if (! dups.unclear.isEmpty())
        {
            rows.push_back ({ Kind::Header, "PATHS NOT UNDERSTOOD (LEFT AS THEY ARE)", {}, {} });
            for (auto& l : dups.unclear) rows.push_back ({ Kind::Note, l, {}, {} });   // [uipolish] dim notes
        }
        if (dups.items.empty()) rows.push_back ({ Kind::Note, "NO INTERNAL SAMPLE HAS A STICK COPY", {}, {} });
        cursor = top = 0;
        dupHeader();
        show();
    }
    juce::Array<int> dupSelected() const
    {
        juce::Array<int> k;
        for (auto& r : rows) if (r.kind == Kind::Dup && r.selected && dups.items[(size_t) r.vol].keep.isEmpty()) k.add (r.vol);
        return k;
    }
    void dupHeader()
    {
        juce::int64 b = 0; const auto sel = dupSelected();
        for (auto k : sel) b += dups.items[(size_t) k].bytes;
        titleText = "MOVE TO USB COPY (" + juce::String (dups.movableCount()) + " OF " + juce::String ((int) dups.items.size()) + " MOVABLE)";   // [uipolish] caps
        if (! rows.empty() && rows[0].kind == Kind::DupGo)
        { rows[0].label = "MOVE " + juce::String (sel.size()) + " SELECTED"; rows[0].value = fops::sizeText (b); rows[0].dim = sel.isEmpty(); }   // [uipolish] nothing to move: disabled
    }
    void dupInfo (int k)
    {
        if (k < 0 || k >= (int) dups.items.size()) return;
        const auto& i = dups.items[(size_t) k];
        juce::StringArray l { i.internal.getFileName() + "  " + fops::sizeText (i.bytes),
                              "Internal: " + i.internal.getParentDirectory().getRelativePathFrom (R.internal.getChildFile ("Samples")),
                              "Stick: " + i.usbUrl.fromFirstOccurrenceOf ("%Smp/", false, false) };
        if (! i.keep.isEmpty()) l.add ("KEPT: " + i.keep);
        if (i.copyDat) l.add ("Its .dat is copied to the stick first.");
        if (! i.keep.startsWith ("unclear"))
            l.add (i.users.isEmpty() ? juce::String ("No project uses it.") : "Used by " + juce::String (i.users.size()) + " project(s):");
        for (int u = 0; u < i.users.size() && l.size() < 8; ++u) l.add ("  " + i.users[u].getFileNameWithoutExtension() + (fops::volumeOf (R, i.users[u]) == 1 ? " (USB)" : ""));
        setPop (POP_MESSAGE, "MOVE TO USB COPY", l); pop.buttons[0] = "OK";
    }
    void dupAsk()
    {
        const auto sel = dupSelected();
        if (sel.isEmpty()) { message ("MOVE TO USB COPY", "Nothing selected."); return; }
        if (! R.usb.isDirectory()) { message ("MOVE TO USB COPY", "The USB stick is not connected."); return; }
        auto plan = std::make_shared<m2u::Plan>();
        juce::Array<juce::File> users;
        juce::int64 b = 0;
        bool open = false;
        for (auto k : sel)
        {
            const auto& i = dups.items[(size_t) k];
            plan->items.push_back (i);
            b += i.bytes; open |= i.openUses;
            for (auto& p : i.users) users.addIfNotAlreadyThere (p);
        }
        const auto now = openNow();
        if (open && now.dirty)                                    // changed since the scan: refuse (save it first)
        { message ("MOVE TO USB COPY", "The open project has unsaved changes: SAVE it first."); return; }
        confirm ("MOVE TO USB COPY", { "Move " + juce::String (sel.size()) + " sample(s) (" + fops::sizeText (b) + ") to their stick copies?",
                                       juce::String (users.size()) + " project(s) will use the identical stick files",
                                       "and then need the stick. The internal copies go",
                                       "to the internal trash (restorable)." },
                 [this, plan, open] { dupApply (plan, open); });
    }
    void dupApply (std::shared_ptr<m2u::Plan> plan, bool openUses)
    {
        auto res = std::make_shared<m2u::Result>();
        progress ("MOVE TO USB COPY", "Updating projects, moving samples");
        run ([plan, res, r = R] (fops::Job& j) { *res = m2u::apply (r, *plan, j); },
             [this, res, openUses] (fops::Job&)
             {
                 if (app.projects != nullptr && ! res->map.empty())
                 {   // the internal files are in the trash now: the open project follows in memory either way (a note
                     // recorded during the job too); it stays clean only if it was (its file was rewritten the same way)
                     const bool wasClean = ! app.projects->isModified();
                     app.projects->retarget (res->map);
                     if (wasClean && openUses) app.projects->markClean();
                 }
                 logLine ("files: move to USB copy: " + juce::String (res->moved) + " moved (" + fops::sizeText (res->bytes) + " to the internal trash), "
                          + juce::String (res->projects) + " projects rewritten, " + juce::String (res->kept) + " kept" + (res->errors.isEmpty() ? juce::String() : ": " + res->errors));
                 juce::StringArray l { juce::String (res->moved) + " sample(s) moved to the internal trash: " + fops::sizeText (res->bytes) + ".",
                                       juce::String (res->projects) + " project(s) now use the stick copies.",
                                       "The space is freed when the trash is emptied",
                                       "(INTERNAL > Trash > EMPTY TRASH, or TRASH AUTO-EMPTY)." };
                 if (res->kept > 0) l.add (juce::String (res->kept) + " kept on internal.");
                 if (res->errors.isNotEmpty()) l.add (res->errors.substring (0, 60));
                 showPlaces();
                 setPop (POP_MESSAGE, "MOVE TO USB COPY", l); pop.buttons[0] = "OK";
             });
    }

    // ---------------------------------------------------------------- option C helpers
    // projects that use any of `files` (background scan), then next(users)
    void withUsers (const juce::Array<juce::File>& files, std::function<void (juce::Array<juce::File>)> next)
    {
        bool any = false;
        for (auto& f : files) any |= f.isDirectory() || fops::isSample (f);
        if (! any) { next ({}); return; }
        auto out = std::make_shared<juce::Array<juce::File>>();
        const auto open = app.projects != nullptr ? app.projects->urls() : std::set<juce::String>();   // unsaved edits too
        progress ("CHECKING PROJECTS", "Which projects use them?");
        run ([out, files, open, r = R] (fops::Job& j)
             {
                 const auto scan = fops::scanProjects (r, &j);
                 for (auto& f : files) for (auto& p : fops::usersOf (r, scan, f)) out->addIfNotAlreadyThere (p);
                 for (auto& f : files)
                 {
                     const auto url = fops::urlOf (r, f);
                     for (auto& u : open) if (url.isNotEmpty() && (u == url || u.startsWith (url + "/"))) { out->addIfNotAlreadyThere (juce::File ("/(open project)")); break; }
                 }
             },
             [out, next] (fops::Job& j) { if (! j.cancel.load()) next (*out); });
    }
    static juce::StringArray userLines (const juce::Array<juce::File>& users, const juce::String& head, const juce::String& tail)
    {
        juce::StringArray l { head };
        for (int i = 0; i < users.size() && i < 4; ++i) l.add ("  " + users[i].getFileNameWithoutExtension());
        if (users.size() > 4) l.add ("  + " + juce::String (users.size() - 4) + " more");
        l.add (tail);
        return l;
    }
    // after a rename / move: projects on disk (background) + the open one (now)
    void retargetAll (const std::map<juce::String, juce::String>& map, const juce::Array<juce::File>& users, std::function<void()> then)
    {
        if (app.projects != nullptr) app.projects->retarget (map);
        if (users.isEmpty() || map.empty()) { then(); return; }
        progress ("UPDATING PROJECTS", juce::String (users.size()) + " project(s)");
        run ([map, users] (fops::Job& j)
             {
                 j.total = users.size();
                 for (auto& p : users)
                 {
                     if (p.existsAsFile()) if (auto e = fops::retarget (p, map); e.isNotEmpty()) j.error += p.getFileName() + ": " + e + "  ";
                     ++j.done;
                 }
             },
             [this, then] (fops::Job& j) { then(); if (j.error.isNotEmpty()) message ("UPDATING PROJECTS", j.error); });
    }

    // ---------------------------------------------------------------- RENAME / DELETE / COPY / MOVE
    void askRename (const juce::File& f)
    {
        askName ("RENAME", "Rename as:", f.isDirectory() ? f.getFileName() : f.getFileNameWithoutExtension(), [this, f] (const juce::String& n)
        {
            withUsers ({ f }, [this, f, n] (juce::Array<juce::File> users)
            {
                auto go = [this, f, n, users]
                {
                    juce::File made;
                    const auto oldUrl = fops::urlOf (R, f);
                    if (auto e = fops::rename (R, f, n, &made); e.isNotEmpty()) { message ("RENAME", e); return; }
                    logLine ("files: renamed " + f.getFullPathName() + " -> " + made.getFileName());
                    if (fops::isProject (f) && app.projects != nullptr) app.projects->fileMoved (f, made);
                    std::map<juce::String, juce::String> map;
                    if (oldUrl.isNotEmpty()) map[oldUrl] = fops::urlOf (R, made);
                    retargetAll (map, users, [this, made] { openFolder (dir, made); });
                };
                if (users.isEmpty()) go();
                else confirm ("RENAME", userLines (users, "Used by " + juce::String (users.size()) + " project(s):", "Update their sample paths?"), go);
            });
        });
    }

    void askDelete (const juce::Array<juce::File>& files)
    {
        withUsers (files, [this, files] (juce::Array<juce::File> users)
        {
            const auto head = files.size() == 1 ? files[0].getFileName() : juce::String (files.size()) + " items";
            auto lines = users.isEmpty() ? juce::StringArray { head, "Delete? It goes to the trash (restorable)." }
                                         : userLines (users, head + " used by:", "Delete anyway? (restorable from the trash)");
            confirm ("DELETE", lines, [this, files]
            {
                juce::String err;
                for (auto& f : files)
                {
                    if (auto e = fops::trash (R, f); e.isNotEmpty()) err += f.getFileName() + ": " + e + "  ";
                    else logLine ("files: " + f.getFullPathName() + " to the trash");
                }
                refresh();
                if (err.isNotEmpty()) message ("DELETE", err);
            });
        });
    }

    void trashOp (const juce::Array<juce::File>& holders, bool restore)
    {
        const auto root = fops::rootOf (R, trashVol);
        juce::String err;
        for (auto& t : fops::trashList (root))
            if (holders.contains (t.holder))
            {
                if (! restore) { fops::purge (t); continue; }
                juce::File made;
                if (auto e = fops::restore (root, t, &made); e.isNotEmpty()) err += t.item.getFileName() + ": " + e + "  ";
                else logLine ("files: restored " + made.getFullPathName());
            }
        showTrash (trashVol);
        if (err.isNotEmpty()) message ("RESTORE", err);
    }

    void startClip (const juce::Array<juce::File>& files, bool move)
    {
        clip = files; clipMove = move;
        for (auto& r : rows) r.selected = false;
        logLine ("files: " + juce::String (move ? "move " : "copy ") + juce::String (files.size()) + " item(s): pick the destination folder");
        openFolder (dir);
    }

    void paste()
    {
        const auto dest = dir;
        if (auto e = fops::canWriteInto (R, dest); e.isNotEmpty()) { message ("FILES", e); return; }   // [filesroot]
        const auto files = clip;
        const bool mv = clipMove;
        for (auto& f : files)
            if (f.isDirectory() && (dest == f || dest.isAChildOf (f))) { message ("FILES", "Cannot put a folder into itself."); return; }
        auto doIt = [this, dest, files, mv] (juce::Array<juce::File> users)
        {
            auto map = std::make_shared<std::map<juce::String, juce::String>>();
            auto moved = std::make_shared<std::vector<std::pair<juce::File, juce::File>>>();
            progress (mv ? "MOVE" : "COPY", juce::String (files.size()) + " item(s) to " + dest.getFileName());
            run ([files, dest, mv, map, moved, r = R] (fops::Job& j)
                 {
                     juce::int64 total = 0, base = 0;
                     for (auto& f : files) total += fops::bytesOf (f);
                     for (auto& f : files)
                     {
                         if (j.cancel.load()) { j.error = "cancelled"; return; }
                         fops::Job one;                         // per item; progress = bytes so far
                         juce::File made;
                         std::atomic<bool> stop { false };
                         const auto oldUrl = fops::urlOf (r, f);
                         std::thread watch ([&] { while (! stop.load()) { if (j.cancel.load()) one.cancel = true;
                                                                          j.total = juce::jmax<juce::int64> (1, total * 2); j.done = base + one.done.load();
                                                                          juce::Thread::sleep (20); } });
                         const auto e = mv ? fops::move (r, f, dest, one, &made) : fops::copy (r, f, dest, one, &made);
                         stop = true; watch.join();
                         base += fops::bytesOf (made.exists() ? made : f) * 2;
                         if (e.isNotEmpty()) { j.error += f.getFileName() + ": " + e + "  "; continue; }
                         if (mv && oldUrl.isNotEmpty()) (*map)[oldUrl] = fops::urlOf (r, made);
                         moved->push_back ({ f, made });
                     }
                 },
                 [this, map, moved, users, mv] (fops::Job& j)
                 {
                     clip.clear();
                     if (mv && app.projects != nullptr) for (auto& m : *moved) if (fops::isProject (m.first)) app.projects->fileMoved (m.first, m.second);
                     const auto err = j.error;
                     retargetAll (*map, users, [this, err] { openFolder (dir); if (err.isNotEmpty()) message ("FILES", err); });
                 });
        };
        if (! mv) { doIt ({}); return; }
        withUsers (files, [this, doIt] (juce::Array<juce::File> users)
        {
            if (users.isEmpty()) { doIt ({}); return; }
            confirm ("MOVE", userLines (users, "Used by " + juce::String (users.size()) + " project(s):", "Move and update their sample paths?"), [doIt, users] { doIt (users); });
        });
    }

    // ---------------------------------------------------------------- jobs + stock popups
    void run (std::function<void (fops::Job&)> work, std::function<void (fops::Job&)> done) { pvStop(); job = fops::launch (std::move (work)); jobDone = std::move (done); }
    void setPop (int kind, const juce::String& title, const juce::StringArray& lines)
    {
        pvStop();                                                           // [filesroot] any popup: the preview stops
        pop = {}; pop.measure = &smpui::NameKeys::measure;
        pop.kind = kind; popTitle = title; pop.title = popTitle.toRawUTF8();
        for (int i = 0; i < 8; ++i) { popLines[i] = i < lines.size() ? lines[i] : juce::String(); pop.lines[i] = i < lines.size() ? popLines[i].toRawUTF8() : nullptr; }
        repaintAll();
    }
    void message (const juce::String& t, const juce::String& l) { setPop (POP_MESSAGE, t, { l }); pop.buttons[0] = "OK"; logLine ("files: " + t + ": " + l); }
    void confirm (const juce::String& t, const juce::StringArray& l, std::function<void()> ok)
    {
        setPop (POP_CONFIRM, t, l); pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK"; onOk = std::move (ok);
    }
    void askName (const juce::String& t, const juce::String& prompt, const juce::String& initial, std::function<void (const juce::String&)> done)
    {
        setPop (POP_NAME, t, { prompt }); pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK"; pop.layer = 0; pop.caps = app.held ("shift") ? 1 : 0;   // [ui] lowercase first
        std::snprintf (pop.text, sizeof pop.text, "%s", initial.toRawUTF8()); pop.caret = (int) std::strlen (pop.text);
        onName = std::move (done);
    }
    void progress (const juce::String& t, const juce::String& l) { setPop (POP_PROGRESS, t, { l, "BACK cancels" }); }
    void closePop() { pop.kind = POP_NONE; onOk = nullptr; onName = nullptr; repaintAll(); }
    void popOk()
    {
        dircount::shared().invalidate();                                  // [chop] confirm / name: an operation follows
        if (pop.kind == POP_MESSAGE) { closePop(); return; }
        if (pop.kind == POP_NAME)
        {
            const auto t = juce::String::fromUTF8 (pop.text).trim();
            if (t.isEmpty()) return;
            auto f = std::move (onName); closePop(); if (f) f (t); return;
        }
        auto f = std::move (onOk); closePop(); if (f) f();
    }

    // ---------------------------------------------------------------- [filesroot] drive titles
    juce::String where (const juce::File& d) const
    {
        const int v = fops::driveOf (R, d);
        const juce::String vol = v == 1 ? "USB" : "INTERNAL";
        juce::String t;
        if (fops::isTop (R, d)) t = vol + " (ALL FILES)";
        else if (v == 1 && (rootMode || fops::volumeOf (R, d) < 0)) t = "USB > " + d.getRelativePathFrom (fops::topOf (R, 1)).replace ("/", " > ");
        else t = vol + " > " + d.getRelativePathFrom (fops::rootOf (R, v)).replace ("/", " > ");
        if (fops::guardOf (R, d).lock == fops::Lock::Tree) t += "  (READ ONLY)";
        return t;
    }
    void focusFile (const juce::File& f)
    {
        for (int i = 0; i < (int) rows.size(); ++i) if ((rows[(size_t) i].kind == Kind::Root || rows[(size_t) i].kind == Kind::Place) && rows[(size_t) i].file == f) { cursor = i; show(); return; }
    }

    // ---------------------------------------------------------------- [filesroot] PREVIEW WHILE SCROLLING (FilePreview.h)
    // Collisions checked: FILES used only the big encoder (cursor / press / SHIFT + press), BACK, the title bar tap and
    // the list rows (143..451); knobs 1-6 and the screen below the list (452..479) were unused. Knobs act only with no
    // popup, menu or track list open.
    struct PvHook final : Engine::ExtraSource
    {
        void render (float* L, float* R2, int n) noexcept override { fprev::shared().render (L, R2, n); }
        bool followsPreviewMonitor() const noexcept override { return true; }
    };
    static PvHook& pvHook() { static auto* h = new PvHook(); return *h; }   // never freed: the audio side may hold it
    bool pvHooked = false, pvDirty = false;
    float pvGain() const { return juce::jmin (1.0f, smpui::monitorGain (app.settings.previewVolume) / smpui::monitorGain (50)); }   // BROWSE's curve
    void pvEnter()
    {
        auto& s = fprev::shared();
        static bool started = false;
        if (! started)
        {
            started = true;
            threads_mlock_range (s.player().ringData(), s.player().ringBytes());
            s.start ([] { thread_role ("worker"); });
        }
        s.stop(); s.setGain (pvGain());
        app.engine.setPreviewPhones (app.settings.previewMonitor == 1);
        app.engine.setExtraSource (&pvHook()); pvHooked = true;
    }
    void pvLeave()
    {
        pvStop();
        if (pvHooked) { app.engine.setExtraSource (nullptr); pvHooked = false; }
        if (pvDirty) { pvDirty = false; if (! app.settings.saveOurs()) logLine ("settings not saved"); }
    }
    void pvStop() { fprev::shared().stop(); }
    void pvFollow()
    {
        if (! app.settings.filesPreview || (view != View::Folder && view != View::Unused) || pop.kind != POP_NONE || menuOpen || pick.open
            || job != nullptr || cursor < 0 || cursor >= (int) rows.size()) { pvStop(); return; }
        const auto& r = rows[(size_t) cursor];
        if ((r.kind == Kind::File || r.kind == Kind::Unused) && fprev::playable (r.file)) fprev::shared().want (r.file, juce::Time::getMillisecondCounterHiRes());
        else pvStop();
    }
    void pvKnobs (const panel_state_t& ps)
    {
        bool ch = false;
        if (const int d = ps.enc_delta[0]; d != 0 && app.settings.filesPreview != (d > 0))   // [uipolish] knob 1 = PREVIEW ON / OFF
        { setPreview (d > 0); repaint ({ 0, kDockY, SCREEN_W, SCREEN_H - kDockY }); }
        if (const int d = ps.enc_delta[5]) { auto& v = app.settings.previewVolume; v = juce::jlimit (0, 127, v + d); fprev::shared().setGain (pvGain()); ch = true; }
        if (const int d = ps.enc_delta[4]) { app.settings.previewMonitor = d > 0 ? 1 : 0; app.engine.setPreviewPhones (app.settings.previewMonitor == 1); ch = true; }
        if (ch) { pvDirty = true; repaint ({ 0, kDockY, SCREEN_W, SCREEN_H - kDockY }); }
    }
    void setPreview (bool on)
    {
        app.settings.filesPreview = on;
        if (! app.settings.saveOurs()) logLine ("settings not saved");
        logLine (juce::String ("files: preview ") + (on ? "on" : "off"));
        if (on) pvFollow(); else pvStop();
    }
    // [uipolish] F5: the stock dock (404..480): PREVIEW over knob 1 (tap or turn), OUTPUT knob 5 (tap or turn), VOLUME
    // knob 6 (turn); labels as the stock label pictures (dock_text_label), values / gauge by the stock dock walker
    static constexpr int kDockY = 391;
    static int dockCol (int x) { static const int cx[6] = { 11, 150, 288, 426, 564, 702 }; for (int k = 0; k < 6; ++k) if (x >= cx[k] - 20 && x < cx[k] + 107) return k; return -1; }
    bool stripTouch (int x, int y)
    {
        if (y < 404 || y >= SCREEN_H) return false;
        const int k = dockCol (x);
        if (k == 0) setPreview (! app.settings.filesPreview);
        else if (k == 4)
        {
            app.settings.previewMonitor = app.settings.previewMonitor ? 0 : 1;
            app.engine.setPreviewPhones (app.settings.previewMonitor == 1); pvDirty = true;
        }
        repaint ({ 0, kDockY, SCREEN_W, SCREEN_H - kDockY });
        return true;                                                       // VOLUME: knob 6 only
    }
    void walkDock (emit_fn e, void* c)
    {
        knob_view_t kv[6] {};
        std::snprintf (kv[0].value, sizeof kv[0].value, "%s", app.settings.filesPreview ? "ON" : "OFF");
        std::snprintf (kv[4].value, sizeof kv[4].value, "%s", app.settings.previewMonitor ? "PHONES" : "MASTER");
        std::snprintf (kv[5].value, sizeof kv[5].value, "%d", app.settings.previewVolume);
        kv[5].gauge = 1; kv[5].pos = (float) app.settings.previewVolume / 127.0f;
        trackmenu_walk_dock (kv, nullptr, e, c);
        dock_text_label (e, c, "PREVIEW", 0, 0, 0);
        dock_text_label (e, c, "OUTPUT", 4, 0, 0);
        dock_text_label (e, c, "VOLUME", 5, 0, 0);
    }

    // ---------------------------------------------------------------- [uipolish] text fitting, title, right column
    static juce::Typeface::Ptr& font()                                     // the unit's font (the harness sets its own)
    {
        static juce::Typeface::Ptr tf = [] {
            juce::MemoryBlock mb;
            return juce::File (skin_font_path()).loadFileAsData (mb)
                       ? juce::Typeface::createSystemTypefaceFor (mb.getData(), mb.getSize()) : juce::Typeface::Ptr();
        }();
        return tf;
    }
    static int textW (const juce::String& t)                               // as JuceRenderer draws list text
    {
        if (font() == nullptr) return t.length() * UTIL_TEXT_SIZE / 2;
        const juce::Font f (juce::FontOptions (font()).withPointHeight ((float) UTIL_TEXT_SIZE).withHorizontalScale ((float) UTIL_TEXT_XSCALE / 100.0f)
                                .withFeatureDisabled ("kern"));
        return juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, t));
    }
    // a path that does not fit loses its LEFT part: whole folders first ("...SOUNDS/Bass"), then letters
    static juce::String cutLeft (const juce::String& t, int w, int maxBytes = 1 << 20)
    {
        auto fits = [&] (const juce::String& x) { return textW (x) <= w && (int) x.getNumBytesAsUTF8() <= maxBytes; };
        if (fits (t)) return t;
        for (int k = 1; k < t.length(); ++k)
        {
            const int at = t[k] == '/' ? k : (t[k] == '>' && t[k - 1] == ' ') ? k - 1 : -1;
            if (at >= 0 && fits ("..." + t.substring (at))) return "..." + t.substring (at);
        }
        for (int k = 1; k < t.length(); ++k) if (fits ("..." + t.substring (k))) return "..." + t.substring (k);
        return "...";
    }
    void walkTitle (emit_fn e, void* c)
    {
        static juce::String shown, tag;
        tag = view == View::Folder ? juce::String ("SORT: ") + sortName (sort) : juce::String();   // F4: the order in use
        const juce::String pre = view == View::Folder && ! clip.isEmpty() ? juce::String (clipMove ? "MOVE" : "COPY") + " TO: " : juce::String();   // F10
        const int room = 720 - (tag.isEmpty() ? 0 : textW (tag) + 24);
        shown = pre + cutLeft (titleText, room - textW (pre));
        draw_op_t o {};
        o.kind = OP_TEXT; o.text = shown.toRawUTF8(); o.x = 39; o.y = 108 + UTIL_TEXT_BASE; o.w = room; o.h = 28; o.clip_y = 108;
        o.size = UTIL_TEXT_SIZE; o.xscale = UTIL_TEXT_XSCALE; o.argb = 0xffffffff; o.ellipsis = 1;
        e (c, &o);
        if (tag.isEmpty()) return;
        o.text = tag.toRawUTF8(); o.x = 400; o.w = 360; o.align = 2; o.argb = 0xffcbd0dbu;
        e (c, &o);
    }
    // the right column of the shown rows: folder item counts (counted on a worker, [chop]) or the row's own aux
    void fillAux()
    {
        static char buf[kVis][40];
        for (int i = 0; i < kVis && i < u.n && top + i < (int) rows.size(); ++i)
        {
            const auto& r = rows[(size_t) (top + i)];
            buf[i][0] = 0;
            if (r.kind == Kind::Dir || ((r.kind == Kind::Root || r.kind == Kind::Place) && r.value == "FOLDER"))
            { if (const int n = dircount::shared().get (r.file); n >= 0) std::snprintf (buf[i], sizeof buf[i], "%d", n); }
            else std::snprintf (buf[i], sizeof buf[i], "%s", r.aux.toRawUTF8());
            u.rows[i].aux = buf[i];
        }
    }
};

SP16_REGISTER_APP (Files, "FILES", 10, [] (AppContext& c) -> Page* { return new FilesApp (c); });
