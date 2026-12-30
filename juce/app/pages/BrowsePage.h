// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [project] TRACK MENU > BROWSE: stock's sample browser for the selected track (src/browse.c draws it).
// FOLDER tree: Samples [INTERNAL] (/mnt/emmc/PIONEER DJ SAMPLER/Samples) and Samples [USB] (the stick's), folders and
// *.wav / *.aif / *.aiff (stock's filter) + FLAC / MP3 (ours). Big encoder turns the cursor; press on a folder opens /
// closes it, press on a sample assigns it to the track (tree first, audio decoded in the background, swapped under a
// track hold). Touch selects a row, a second touch acts like the press. PREVIEW (on by default, like stock) plays the
// highlighted sample once. ASSIGNED SAMPLE jumps to the track's sample; UNLOAD removes it. BACK = to the Track Menu.
//    ModelInterface::setBrowseSimplePlayerMonitor / Volume);
//  - ASSIGNED SAMPLE / UNLOAD never greyed (emulator: also with an empty track).
// Ours on top (FILE MANAGEMENT): SHIFT + big-encoder press on a file or folder = RENAME / DELETE / INFO (delete = to
// the hidden trash, restorable in UTILITY > SYSTEM > APPS > FILES; used samples: the projects are shown and asked, option C).
#pragma once
#include "PushListKit.h"           // [push2flow] the Push list browser
#include "../Page.h"
#include "../Log.h"
#include "../FileOps.h"
#include "SamplingPages.h"                 // [files] smpui::NameKeys (soft keyboard), monitorGain
#include "../apps/AppRegistry.h"             // [chop] OPEN IN CHOP
#include "../DirCount.h"                     // [chop] folder item counts
extern "C" {
#include "../../../src/browse.h"
#include "../../../src/project.h"   // [pads] stock's message popup (SAMPLE LIMIT)
#include "../../../src/utility.h"   // [files] the small list popups (FILTER TYPE / SETTING / file actions)
}

class BrowsePage : public Page, private juce::Thread
{
public:
    bool popupOpen() const override { return pop.kind != POP_NONE || lp != LP::None; }  // [uitweaks] a popup: no header BPM box (Shell); [uipolish] + the list popups
    explicit BrowsePage (AppContext& c) : Page (c), juce::Thread ("sp16 preview")
    {
        std::memset (&model, 0, sizeof model);
        model.preview = 1;
        kb.kind = POP_NAME; kb.measure = &smpui::NameKeys::measure; model.kbd = &kb;   // [ui] inline TEXT keyboard
        roots.push_back ({ prj::samplesDir (false), "Samples [INTERNAL]", 0, true, false });
        roots.push_back ({ prj::samplesDir (true), "Samples [USB]", 0, true, false });
    }
    ~BrowsePage() override { stopThread (4000); stopPreview(); }

    const char* title() const override { return "TRACK MENU > BROWSE"; }

    void enter() override
    {
        model.home = &app.model;
        model.track = app.model.selected;
        model.track_color = app.model.track[model.track].color;
        dircount::shared().invalidate();                                     // [chop] counts fresh on every visit
        if (nodes.empty()) { nodes = roots; }
        if (model.filter == 1) clearSearch();                              // [ui] stock: TEXT stays, text + results cleared
        app.engine.setPreviewPhones (monitor == 1);
        rebuild();
        lastPreviewRow = -1;
    }

    void leave() override
    {
        stopPreview();
        if (settingChanged) { settingChanged = false; if (! app.settings.saveOurs()) logLine ("settings not saved"); }   // [filesroot]
    }
    // [chop] folder rows: the item count right-aligned in grey (ours; stock BROWSE shows none), counted on a worker
    void walkCounts (emit_fn e, void* c)
    {
        if (model.filter) return;
        static char buf[BR_VISIBLE][16];
        const int vis = browse_visible (&model);
        for (int k = 0; k < vis && k < BR_VISIBLE; ++k)
        {
            const int i = model.top + k;
            if (i >= (int) nodes.size() || ! nodes[(size_t) i].dir) continue;
            const int n = dircount::shared().get (nodes[(size_t) i].file);
            if (n < 0) continue;
            std::snprintf (buf[k], sizeof buf[k], "%d", n);
            draw_op_t o {};
            o.kind = OP_TEXT; o.text = buf[k]; o.x = 600; o.y = BR_Y0 + k * BR_ROW_H + PJ_TEXT_BASE; o.w = 156; o.h = BR_ROW_H;
            o.clip_y = BR_Y0 + k * BR_ROW_H; o.size = PJ_TEXT_SIZE; o.xscale = PJ_TEXT_XSCALE; o.align = 2;
            o.argb = i == model.cursor ? 0xff5a6973u : 0xff8a949cu;
            e (c, &o);
        }
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            browse_walk (&model, e, c);
            walkCounts (e, c);                                                  // [chop]
            if (lp != LP::None) listPopupWalk (e, c);
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);
        });
    }

    // [push2flow] the Push list browser: the file list (pick = the big-knob push: a folder opens / closes, a sample is
    // assigned; BACK = the TRACK MENU), FILTER TYPE and the file actions (SETTING edits values: not a list here)
    bool pushList (PushList& l) override
    {
        if (pop.kind != POP_NONE || lp == LP::Setting) return false;
        if (lp == LP::Filter) { l.title = "FILTER TYPE"; l.n = lpN; l.cursor = lpCursor; return true; }
        if (lp == LP::Actions) { l.title = "FILE"; l.n = lpN; l.cursor = lpCursor; return true; }
        if (app.held ("shift")) return false;                // SHIFT + selector (folder jump / FILE actions): the panel's own
        l.title = "BROWSE"; l.n = model.n; l.cursor = model.cursor;
        return true;
    }
    void pushListRow (int i, char* out, int n, bool& ok) override
    {
        static const char* filt[] = { "FOLDER", "TEXT" };
        static const char* acts[] = { "RENAME", "DELETE", "INFO", "OPEN IN CHOP" };
        ok = false; if (n > 0) out[0] = 0;
        if (lp != LP::None) { if (i >= 0 && i < lpN) { std::snprintf (out, (size_t) n, "%s", lp == LP::Filter ? filt[i & 1] : acts[i & 3]); ok = true; } return; }
        if (i < 0 || i >= model.n) return;
        if (model.filter) { if (i < (int) results.size()) std::snprintf (out, (size_t) n, "%s", results[(size_t) i].getFileName().toRawUTF8()); }
        else if (i < (int) nodes.size())
        {
            const auto& nd = nodes[(size_t) i];
            std::snprintf (out, (size_t) n, "%s%s", nd.dir ? (nd.open ? "- " : "+ ") : "", nd.name.toRawUTF8());
        }
        ok = true;
    }
    void pushListMove (int i) override
    {
        if (lp != LP::None) { lpCursor = juce::jlimit (0, juce::jmax (0, lpN - 1), i); repaintAll(); return; }
        if (model.n <= 0) return;
        model.cursor = juce::jlimit (0, model.n - 1, i);
        moved();
    }
    void pushListChoose() override { if (lp != LP::None) listPick(); else activate(); }   // never SHIFT's file actions
    void pushListCancel() override { if (lp != LP::None) closeList(); else app.go (PageId::TrackMenu); }
    bool button (const char* n, bool down) override
    {
        if (kbd_shift (&pop, n, down)) repaint ({ 0, 312, SCREEN_W, 168 });   // [ui] stock: capitals while SHIFT is held
        if (kbd_shift (&kb, n, down) && model.filter == 1) repaint ({ 0, 312, SCREEN_W, 168 });   // [ui] (every edge: never stuck)
        if (! down) return false;
        if (pop.kind != POP_NONE)
        {
            if (! std::strcmp (n, "back")) { if (pop.kind != POP_PROGRESS) closePopup(); else if (job) job->cancel = true; return true; }
            if (! std::strcmp (n, "selector")) { if (pop.kind == POP_MESSAGE) closePopup(); else if (pop.kind == POP_NAME) popButton (1); return true; }
            return false;
        }
        if (lp != LP::None)
        {
            if (! std::strcmp (n, "back")) { closeList(); return true; }
            if (! std::strcmp (n, "selector")) { listPick(); return true; }
            return false;
        }
        if (! std::strcmp (n, "selector"))
        {
            if (app.held ("shift")) openActions();                         // [files] ours: RENAME / DELETE / INFO
            else activate();
            return true;
        }
        if (! std::strcmp (n, "back")) { app.go (PageId::TrackMenu); return true; }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        const int d = ps.enc_delta[6];
        if (d == 0 || pop.kind != POP_NONE) return;
        if (lp != LP::None) { listTurn (d); return; }
        if (app.held ("shift") && model.filter == 0) { folderJump (d); return; }
        model.cursor = juce::jlimit (0, juce::jmax (0, model.n - 1), model.cursor + d);
        moved();
    }

    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE) { touchPopup (x, y); return true; }
        if (lp != LP::None)
        {
            const int r = utility_popup_row_at (lpN, x, y);
            if (r == -2 || utility_popup_close_at (x, y)) closeList();
            else if (r >= 0) { lpCursor = r; listPick(); }
            return true;
        }
        if (juce::Rectangle<int> (18, 36, 71, 50).contains (x, y)) { app.go (PageId::TrackMenu); return true; }   // back icon
        if (model.filter == 1 && y >= 312)                                 // [ui] stock's inline TEXT keyboard
        {
            if (kbd_apply (&kb, kbd_key_at (&kb, 0, 312, x, y), 64)) repaint ({ 0, 108, SCREEN_W, SCREEN_H - 108 });
            return true;
        }
        if (browse_go_at (&model, x, y)) { go(); return true; }           // [ui] GO
        if (model.filter == 1 && juce::Rectangle<int> (711, 108, 71, 28).contains (x, y))    // [files] sort button
        {
            model.sort_desc = ! model.sort_desc; model.cursor = 0; model.top = 0; showResults(); return true;   // stock: cursor to the top
        }
        switch (browse_button_at (x, y))
        {
            case 0: openList (LP::Filter); return true;
            case 1: model.preview = ! model.preview; if (! model.preview) stopPreview(); else lastPreviewRow = -1, moved(); repaint ({ 18, 178, 112, 64 }); return true;
            case 2: openList (LP::Setting); return true;
            case 3: if (model.filter == 0) showAssigned(); return true;              // TEXT: hidden under the keyboard (stock)
            case 4: if (model.filter == 0 && app.projects) { app.projects->unload (model.track); rebuild(); } return true;
            default: break;
        }
        const int r = browse_row_at (&model, x, y);
        if (r < 0) return false;
        if (r == model.cursor) activate();                                 // UNVERIFIED: stock's second tap
        else { model.cursor = r; moved(); }
        return true;
    }

    // [touch2] OK / back icon / left buttons = stock buttons (release); rows: tap on the lift, drag scrolls (ours)
    TouchTarget touchTarget (int x, int y) override
    {
        if (pop.kind != POP_NONE || lp != LP::None) return TouchTarget::button ({ 0, 0, SCREEN_W, SCREEN_H });   // [files]
        if (juce::Rectangle<int> (18, 36, 71, 50).contains (x, y)) return TouchTarget::button ({ 18, 36, 71, 50 });
        if (model.filter == 1 && y >= 312)                                 // [ui] a keyboard key = a stock button (lit while held)
            return kbd_key_at (&kb, 0, 312, x, y) != KBD_NONE ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
        if (browse_go_at (&model, x, y)) return TouchTarget::button ({ 634, 108, 71, 28 });
        if (model.filter == 1 && juce::Rectangle<int> (711, 108, 71, 28).contains (x, y)) return TouchTarget::button ({ 711, 108, 71, 28 });
        if (browse_button_at (x, y) >= 0) return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        return browse_row_at (&model, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};
    }
    void listScroll (int dy) override { if (dragRows (listAcc, dy, model.top, model.n, browse_visible (&model))) { fill(); repaintList(); } }

    void tick() override                                                   // [files] background file jobs
    {
        if (app.model.selected != model.track)                             // [bugfix] TRACK + pad on BROWSE: follow it (assign /
        {                                                                  // UNLOAD acted on the track BROWSE was opened on)
            model.track = app.model.selected;
            model.track_color = app.model.track[model.track].color;
            stopPreview();
            lastPreviewRow = -1;
            repaintAll();
        }
        if (const int g = dircount::shared().gen(); g != countGen) { countGen = g; repaint ({ 146, BR_Y0, 636, BR_VISIBLE * BR_ROW_H }); }   // [chop]
        if (job == nullptr) return;
        if (pop.kind == POP_PROGRESS && pop.progress != job->percent()) { pop.progress = job->percent(); repaintAll(); }
        if (! job->finished.load()) return;
        auto j = job; job.reset();
        auto then = std::move (jobDone); jobDone = nullptr;
        if (then) then (*j);
    }

protected:                                                                  // [library] LibraryPage builds on it
    struct Node { juce::File file; juce::String name; int depth = 0; bool dir = false, open = false; };
    browse_model_t model;
    std::vector<Node> roots, nodes;                                        // nodes = the visible rows, in order
    int lastPreviewRow = -1;
    // preview decoding (background) and the buffer the engine plays
    juce::File previewFile;                                                // guarded by lock (UI writes, decoder reads)
    juce::CriticalSection lock;
    juce::File wanted() { const juce::ScopedLock sl (lock); return previewFile; }
    std::shared_ptr<pcm::Buf> playing, decoded;                        // [pcm] native storage
    double decodedRate = 44100.0;
    juce::AudioFormatManager formats;
    bool formatsReady = false;
    // [files] TEXT SEARCH
    std::vector<juce::File> results;
    juce::String searchText, listTitle;
    juce::File lastFolderFile;
    // [files] SETTING (stock: SimplePlayer monitor / volume; UNVERIFIED stock's storage). [filesroot] now machine
    // settings shared with FILES' preview (MachineSettings previewMonitor / previewVolume, saved in our file)
    int& monitor = app.settings.previewMonitor;
    int& volume = app.settings.previewVolume;
    bool settingChanged = false;

    void repaintList() { repaint ({ 146, 100, 636, 356 }); }
    void repaintAll() { repaint ({ 0, 0, SCREEN_W, SCREEN_H }); }

    static bool isSample (const juce::File& f)
    {
        return f.hasFileExtension ("wav;aif;aiff;flac;mp3") && ! f.getFileName().startsWithChar ('.');   // [integrate] + FLAC, MP3 (read only)
    }

    // children of a folder, stock's order (emulator 2026-11-26: _lead.wav _under a2 a10 acase afolder Bcase Bfolder ...)
    static std::vector<Node> children (const Node& parent)
    {
        std::vector<Node> out;
        auto all = parent.file.findChildFiles (juce::File::findFilesAndDirectories, false, "*");
        std::sort (all.begin(), all.end(), [] (const juce::File& a, const juce::File& b)   // [files] stock (emulator):
        { return a.getFileName().compareNatural (b.getFileName()) < 0; });                 // folders + files mixed, a2 < a10, case ignored
        for (auto& f : all)
        {
            if (f.getFileName().startsWithChar ('.')) continue;
            if (f.isDirectory()) out.push_back ({ f, f.getFileName(), parent.depth + 1, true, false });
            else if (isSample (f)) out.push_back ({ f, f.getFileName(), parent.depth + 1, false, false });
        }
        return out;
    }

    juce::File assignedFile() const
    {
        if (auto* p = app.project) return p->tracks[model.track].file;
        return {};
    }

    bool isLast (int i) const
    {
        const int d = nodes[(size_t) i].depth;
        for (int j = i + 1; j < (int) nodes.size() && nodes[(size_t) j].depth >= d; ++j)
            if (nodes[(size_t) j].depth == d) return false;
        return true;
    }

    // [files] the model holds only the shown rows (BR_MAX): fill rows top .. top + BR_VISIBLE
    void fill()
    {
        model.base = model.top;
        const auto af = assignedFile();
        model.assigned = -1;
        const int total = model.filter ? (int) results.size() : (int) nodes.size();
        for (int k = 0; k < BR_MAX; ++k)
        {
            const int i = model.top + k;
            if (i >= total) break;
            auto& r = model.rows[k];
            if (model.filter)
            {
                std::snprintf (r.name, sizeof r.name, "%s", results[(size_t) i].getFileName().toRawUTF8());
                r.depth = 0; r.kind = BR_FILE; r.last = 1; r.more = 0; r.usb = prj::isOnUsb (results[(size_t) i]) ? 1 : 0;
                continue;
            }
            const auto& nd = nodes[(size_t) i];
            std::snprintf (r.name, sizeof r.name, "%s", nd.name.toRawUTF8());
            r.depth = juce::jmin (nd.depth, 20);
            r.kind = nd.dir ? (nd.open ? BR_FOLDER_OPEN : BR_FOLDER) : BR_FILE;
            r.last = isLast (i) ? 1 : 0;
            r.more = 0;
            r.usb = ! nd.dir && prj::isOnUsb (nd.file) ? 1 : 0;
            for (int d = 0; d < nd.depth; ++d)                             // ancestor at depth d not its parent's last
                for (int j = i - 1; j >= 0; --j)
                    if (nodes[(size_t) j].depth == d) { if (! isLast (j)) r.more |= 1u << d; break; }
        }
        for (int i = 0; i < total && af != juce::File(); ++i)
            if ((model.filter ? results[(size_t) i] : nodes[(size_t) i].file) == af) { model.assigned = i; break; }
    }

    virtual void rebuild()
    {
        model.n = model.filter ? (int) results.size() : (int) nodes.size();
        model.flat = model.filter;
        model.cursor = juce::jlimit (0, juce::jmax (0, model.n - 1), model.cursor);
        browse_scroll_to_cursor (&model);
        fill();
        repaintAll();
    }

    void toggle (int i)
    {
        auto& nd = nodes[(size_t) i];
        if (nd.open)
        {
            size_t end = (size_t) i + 1;
            while (end < nodes.size() && nodes[end].depth > nd.depth) ++end;
            nodes.erase (nodes.begin() + i + 1, nodes.begin() + (long) end);
            nd.open = false;
        }
        else
        {
            if (! nd.file.isDirectory()) { logLine ("browse: " + nd.file.getFullPathName() + " is missing"); return; }
            auto kids = children (nd);
            if (kids.size() > 1000)                                        // [files] stock: the folder stays shut
            {
                pend = Pend::None;
                setPop (POP_MESSAGE, "WARNING", { "Could not open folder.", "The folder has over 1000 files/folders inside." });   // stock (emulator)
                pop.buttons[0] = "OK";
                return;
            }
            nd.open = true;                                                // [files] before the insert (nd dangles after it)
            nodes.insert (nodes.begin() + i + 1, kids.begin(), kids.end());
            if (kids.empty()) logLine ("browse: " + nodes[(size_t) i].file.getFullPathName() + " is empty");
        }
        rebuild();
    }

    // [files] stock SHIFT + big encoder: the |d|-th folder row after / before the cursor among the shown rows; when
    // there are fewer, the last one found (none: stays)
    void folderJump (int d)
    {
        int found = model.cursor, count = 0;
        for (int i = model.cursor + (d > 0 ? 1 : -1); i >= 0 && i < (int) nodes.size(); i += d > 0 ? 1 : -1)
            if (nodes[(size_t) i].dir) { found = i; if (++count == std::abs (d)) break; }
        if (found == model.cursor) return;
        model.cursor = found;
        moved();
    }

    virtual juce::File cursorFile() const
    {
        if (model.cursor < 0 || model.cursor >= model.n) return {};
        return model.filter ? results[(size_t) model.cursor] : nodes[(size_t) model.cursor].file;
    }

    void activate()
    {
        if (model.cursor >= model.n) return;
        if (model.filter == 0 && nodes[(size_t) model.cursor].dir) { toggle (model.cursor); return; }
        assignFile (cursorFile());
    }
    virtual void assigned (const juce::File&) {}                             // [library] it is on the track now
    void assignFile (const juce::File& file)
    {
        if (app.projects == nullptr || app.project == nullptr) { logLine ("browse: no project to assign to"); return; }
        if (const double secs = app.projects->sampleLength (file); prj::overSampleLimit (secs))     // [pads] SAMPLE LIMIT
        {
            logLine ("browse: " + file.getFileName() + " is " + juce::String (secs, 1) + " s: over the "
                     + juce::String (prj::sampleLimitSec(), 0) + " s sample limit, not assigned");
            message ("SAMPLE LIMIT", "Sample is longer than " + juce::String (prj::sampleLimitSec(), 0) + " sec.");
            return;
        }
        logLine ("browse: assign " + file.getFullPathName() + " to track " + juce::String (model.track + 1));
        app.projects->assign (model.track, file, [this, file] (bool ok, const juce::String& msg)
        {
            if (! ok) logLine ("browse: assign failed: " + msg);
            else assigned (file);
            rebuild();
        });
    }

    // ---------------------------------------------------------------- popups (stock's message / confirm / keyboard)
    popup_t pop {};
    juce::String popTitle, popLines[8];
    enum class Pend { None, Search, Rename, RenameUsed, Delete } pend = Pend::None;
    std::shared_ptr<fops::Job> job;
    std::function<void (fops::Job&)> jobDone;
    juce::File target;
    juce::String newName;
    juce::Array<juce::File> users;

    void setPop (int kind, const juce::String& title, const juce::StringArray& lines)
    {
        stopPreview();
        pop = {}; pop.measure = &smpui::NameKeys::measure;
        pop.kind = kind; popTitle = title; pop.title = popTitle.toRawUTF8();
        for (int i = 0; i < 8; ++i) { popLines[i] = i < lines.size() ? lines[i] : juce::String(); pop.lines[i] = i < lines.size() ? popLines[i].toRawUTF8() : nullptr; }
        repaintAll();
    }
    void message (const juce::String& title, const juce::String& line)
    {
        pend = Pend::None;
        setPop (POP_MESSAGE, title, { line });
        pop.buttons[0] = "OK";
        logLine (title + ": " + line);
    }
    void confirm (Pend p, const juce::String& title, const juce::StringArray& lines)
    {
        setPop (POP_CONFIRM, title, lines); pend = p;
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
    }
    void nameEntry (Pend p, const juce::String& title, const juce::String& prompt, const juce::String& initial)
    {
        setPop (POP_NAME, title, { prompt }); pend = p;
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
        std::snprintf (pop.text, sizeof pop.text, "%s", initial.toRawUTF8());
        pop.caret = (int) std::strlen (pop.text);
        pop.layer = 0; pop.caps = app.held ("shift") ? 1 : 0;              // [ui] stock: lowercase letters first
    }
    void progress (const juce::String& title, const juce::String& line)
    {
        setPop (POP_PROGRESS, title, { line, "Please wait..." });
    }
    void closePopup() { pop.kind = POP_NONE; pend = Pend::None; repaintAll(); }

    void touchPopup (int x, int y)
    {
        if (pop.kind == POP_PROGRESS) return;
        char key[96];
        if (! popup_hit (&pop, x, y, key, sizeof key)) return;
        const juce::String k (key);
        if (k == "bt_1_p0001_genbtn") { popButton (0); return; }
        if (k == "bt_2_p0001_genbtn") { popButton (1); return; }
        if (pop.kind == POP_NAME && smpui::NameKeys::key (pop, k)) repaintAll();
    }

    void popButton (int i)
    {
        if (pop.kind == POP_MESSAGE || i == 0) { closePopup(); return; }
        const auto p = pend;
        const auto text = juce::String::fromUTF8 (pop.text).trim();
        if (pop.kind == POP_NAME && text.isEmpty()) return;                // stock: OK greyed while empty
        closePopup();
        switch (p)
        {
            case Pend::Search: search (text); break;
            case Pend::Rename: newName = text; checkUsers ([this] { renameNow (false); }); break;
            case Pend::RenameUsed: renameNow (true); break;
            case Pend::Delete: deleteNow(); break;
            default: break;
        }
    }

    // ---------------------------------------------------------------- list popups (FILTER TYPE, SETTING, file)
    enum class LP { None, Filter, Setting, Actions } lp = LP::None;
    int settingRows = 2;                                                    // [library] + OPENS ON
    int lpCursor = 0, lpN = 0, lpEditing = 0;
    int countGen = -1;                                                       // [chop] dircount generation shown
    juce::String lpVals[3];

    void openList (LP which)
    {
        lp = which; lpEditing = 0;
        lpN = which == LP::Actions ? (canChop() ? 4 : 3) : which == LP::Setting ? settingRows : 2;                // [chop] + OPEN IN CHOP on a sample
        lpCursor = which == LP::Filter ? model.filter : 0;
        repaintAll();
    }
    void closeList()
    {
        lp = LP::None; lpEditing = 0; repaintAll();
        if (settingChanged) { settingChanged = false; if (! app.settings.saveOurs()) logLine ("settings not saved"); }   // [filesroot]
    }
    void listTurn (int d)
    {
        if (lp == LP::Setting && lpEditing)
        {
            if (lpCursor == 0) monitor = juce::jlimit (0, 1, monitor + (d > 0 ? 1 : -1));
            else if (lpCursor == 2) app.settings.libraryOpen = d > 0 ? 1 : 0;   // [library]
            else volume = juce::jlimit (0, 127, volume + d);
            app.engine.setPreviewPhones (monitor == 1);
            settingChanged = true;                                          // [filesroot] saved when the list closes
        }
        else lpCursor = juce::jlimit (0, lpN - 1, lpCursor + (d > 0 ? 1 : -1));
        repaintAll();
    }
    void listPick()
    {
        if (lp == LP::Filter)
        {
            closeList();
            // [ui] stock (emulator 2026-11-28, scratchpad ui/cap/st_br*): TEXT = the keyboard under a 6-row list with a
            // search field (magnifier), GO and the sort button (LS_L_403); typing does not search, GO does (an empty
            // field: nothing); the big knob moves the list cursor, its press assigns; BACK = TRACK MENU
            if (lpCursor == 1) { if (model.filter == 0) startSearch(); }
            else showFolder();
            return;
        }
        if (lp == LP::Setting) { lpEditing = ! lpEditing; repaintAll(); return; }
        const int c = lpCursor;
        closeList();
        const auto f = cursorFile();
        if (c == 0) nameEntry (Pend::Rename, "RENAME", "Rename as:", f.isDirectory() ? f.getFileName() : f.getFileNameWithoutExtension());
        else if (c == 1) checkUsers ([this] { askDelete(); });
        else if (c == 3) openInChop (f);                                     // [chop]
        else showInfo (f);
    }
    void listPopupWalk (emit_fn e, void* c)
    {
        static const char* filt[] = { "FOLDER", "TEXT" };                 // stock (emulator)
        static const char* sett[] = { "PREVIEW MONITOR", "PREVIEW VOLUME", "OPENS ON" };   // stock (emulator)
        static const char* acts[] = { "RENAME", "DELETE", "INFO", "OPEN IN CHOP" };   // [chop]
        const char* vals[4] = { "", "", "", "" };
        if (lp == LP::Setting)
        {
            lpVals[0] = monitor ? "Headphones" : "Master + Headphones"; lpVals[1] = juce::String (volume);
            vals[0] = lpVals[0].toRawUTF8(); vals[1] = lpVals[1].toRawUTF8(); vals[2] = app.settings.libraryOpen ? "SOUNDS" : "FOLDERS";   // [library]
        }
        utility_popup_walk (lp == LP::Filter ? "FILTER TYPE" : lp == LP::Setting ? "SETTING" : "FILE",
                            lp == LP::Filter ? filt : lp == LP::Setting ? sett : acts, vals, lpN, lpCursor, lpEditing, e, c);
    }

    void search (const juce::String& text)
    {
        searchText = text;
        const auto words = juce::StringArray::fromTokens (text, " ", "");
        auto found = std::make_shared<std::vector<juce::File>>();
        progress ("TEXT SEARCH", text);
        job = fops::launch ([found, words, d0 = prj::samplesDir (false), d1 = prj::samplesDir (true)] (fops::Job& j)
        {
            for (auto& d : { d0, d1 })
                if (d.isDirectory())
                    for (const auto& e : juce::RangedDirectoryIterator (d, true, "*", juce::File::findFiles))
                    {
                        if (j.cancel.load()) return;
                        const auto f = e.getFile();
                        if (! isSample (f) || f.getFullPathName().contains ("/.")) continue;
                        const auto stem = f.getFileNameWithoutExtension();
                        bool all = true;
                        for (auto& w : words) if (w.isNotEmpty() && ! stem.containsIgnoreCase (w)) { all = false; break; }
                        if (all) found->push_back (f);
                    }
        });
        jobDone = [this, found] (fops::Job&)
        {
            closePopup();
            results = *found;
            model.filter = 1; model.cursor = 0; model.top = 0;
            listTitle = searchText; model.list_title = listTitle.toRawUTF8();
            logLine ("TEXT SEARCH \"" + searchText + "\": " + juce::String ((int) results.size()) + " samples");
            showResults();
        };
    }
    // [ui] the inline TEXT view
    popup_t kb {};
    void clearSearch()
    {
        std::memset (kb.text, 0, sizeof kb.text); kb.caret = 0; kb.layer = 0; kb.caps = app.held ("shift") ? 1 : 0;
        results.clear(); searchText = {}; listTitle = {}; model.list_title = nullptr;
        model.cursor = 0; model.top = 0;
    }
    void startSearch()
    {
        if (model.cursor < (int) nodes.size()) lastFolderFile = nodes[(size_t) model.cursor].file;
        stopPreview();
        model.filter = 1;
        clearSearch();
        logLine ("browse: FILTER TYPE TEXT");
        rebuild();
    }
    void go()
    {
        const auto text = juce::String::fromUTF8 (kb.text).trim();
        if (text.isEmpty()) return;                                        // stock: GO on an empty field does nothing
        stopPreview();
        search (text);
    }
    void showResults()
    {
        std::sort (results.begin(), results.end(), [this] (const juce::File& a, const juce::File& b)
        {
            const int c = a.getFileName().compareIgnoreCase (b.getFileName());   // stock: zap_fx_2 > zap_fx (byte order, case ignored)
            return model.sort_desc ? c > 0 : c < 0;
        });
        rebuild();
    }
    void showFolder()
    {
        if (model.filter == 0) return;
        model.filter = 0; model.list_title = nullptr;
        model.cursor = 0;
        for (int i = 0; i < (int) nodes.size(); ++i) if (nodes[(size_t) i].file == lastFolderFile) model.cursor = i;
        rebuild();
    }

    // [chop] UTILITY > SYSTEM > APPS > CHOP on the file under the cursor; BACK there returns to BROWSE (deferred: leaving this page)
    bool canChop() const
    {
        const auto f = cursorFile();
        return f.existsAsFile() && f.hasFileExtension ("wav;aif;aiff;flac;mp3") && apps::find ("CHOP") >= 0;
    }
    void openInChop (const juce::File& f)
    {
        apps::pendingFile() = f; apps::pending() = apps::find ("CHOP"); apps::returnPage() = (int) PageId::Browse;
        logLine ("browse: open in CHOP " + f.getFullPathName());
        AppContext* a = &app;
        juce::MessageManager::callAsync ([a] { if (a->go) a->go (PageId::App); });
    }

    // ---------------------------------------------------------------- [files] quick RENAME / DELETE / INFO
    void openActions()
    {
        const auto f = cursorFile();
        if (f == juce::File() || ! fops::inside (fops::unitRoots(), f)) return;   // not the Samples roots themselves
        openList (LP::Actions);
    }

    // option C: the projects that use the file (background scan), then `next`
    void checkUsers (std::function<void()> next)
    {
        target = cursorFile();
        auto out = std::make_shared<juce::Array<juce::File>>();
        progress ("CHECKING PROJECTS", target.getFileName());
        job = fops::launch ([out, f = target] (fops::Job& j)
        {
            const auto R = fops::unitRoots();
            *out = fops::usersOf (R, fops::scanProjects (R, &j), f);
        });
        jobDone = [this, out, next] (fops::Job& j)
        {
            closePopup();
            if (j.cancel.load()) return;
            users = *out;
            if (app.projects != nullptr && app.project != nullptr)           // the open project, unsaved edits too
            {
                const auto url = fops::urlOf (fops::unitRoots(), target);
                for (auto& u : app.projects->urls()) if (u == url || u.startsWith (url + "/")) { users.addIfNotAlreadyThere (juce::File ("/(open project)")); break; }
            }
            next();
        };
    }
    juce::StringArray userLines (const juce::String& head, const juce::String& tail)
    {
        juce::StringArray l { head };
        for (int i = 0; i < users.size() && i < 4; ++i) l.add ("  " + users[i].getFileNameWithoutExtension());
        if (users.size() > 4) l.add ("  + " + juce::String (users.size() - 4) + " more");
        l.add (tail);
        return l;
    }

    void renameNow (bool asked)
    {
        if (! asked && ! users.isEmpty())
        {
            confirm (Pend::RenameUsed, "RENAME", userLines ("Used by " + juce::String (users.size()) + " project(s):", "Update their sample paths?"));
            return;
        }
        const auto R = fops::unitRoots();
        const auto oldUrl = fops::urlOf (R, target);
        juce::File made;
        dircount::shared().invalidate();                                     // [chop]
        if (auto e = fops::rename (R, target, newName, &made); e.isNotEmpty()) { message ("RENAME", e); return; }
        logLine ("files: renamed " + target.getFullPathName() + " -> " + made.getFileName());
        const std::map<juce::String, juce::String> map { { oldUrl, fops::urlOf (R, made) } };
        if (app.projects != nullptr) app.projects->retarget (map);
        const auto list = users;
        replaceNode (target, made);
        if (list.isEmpty()) return;
        progress ("RENAME", "Updating projects");
        job = fops::launch ([list, map] (fops::Job& j)
        {
            for (auto& p : list) if (p.existsAsFile()) if (auto e = fops::retarget (p, map); e.isNotEmpty()) j.error += p.getFileName() + ": " + e + " ";
        });
        jobDone = [this] (fops::Job& j) { closePopup(); if (j.error.isNotEmpty()) message ("RENAME", j.error); };
    }

    void askDelete()
    {
        const auto name = target.getFileName();
        const bool files = feat::on (feat::Files);                           // [package] FILES hidden: no restore hint
        if (users.isEmpty()) confirm (Pend::Delete, "DELETE", files ? juce::StringArray (name, "Delete? It goes to the trash", "(UTILITY > SYSTEM > APPS > FILES).")
                                                                    : juce::StringArray (name, "Delete? It goes to the trash."));
        else confirm (Pend::Delete, "DELETE", userLines (name + " is used by:", files ? "Delete anyway? (restorable in FILES)" : "Delete anyway?"));
    }
    void deleteNow()
    {
        dircount::shared().invalidate();                                     // [chop]
        if (auto e = fops::trash (fops::unitRoots(), target); e.isNotEmpty()) { message ("DELETE", e); return; }
        logLine ("files: " + target.getFullPathName() + " to the trash");
        replaceNode (target, {});
    }

    // a file / folder changed name or went: its row follows (folders close first)
    virtual void replaceNode (const juce::File& from, const juce::File& to)
    {
        for (auto& f : results) if (f == from) f = to;
        results.erase (std::remove (results.begin(), results.end(), juce::File()), results.end());
        for (int i = 0; i < (int) nodes.size(); ++i)
        {
            if (nodes[(size_t) i].file != from) continue;
            if (nodes[(size_t) i].open) toggle (i);
            if (to == juce::File()) nodes.erase (nodes.begin() + i);
            else { nodes[(size_t) i].file = to; nodes[(size_t) i].name = to.getFileName(); }
            break;
        }
        rebuild();
    }

    void showInfo (const juce::File& f)
    {
        if (f.isDirectory())
        {
            int n = 0;
            for (const auto& e : juce::RangedDirectoryIterator (f, true, "*", juce::File::findFiles)) { juce::ignoreUnused (e); ++n; }
            message ("INFO", f.getFileName() + ": " + juce::String (n) + " files, " + fops::sizeText (fops::bytesOf (f)));
            return;
        }
        if (! formatsReady) { formats.registerBasicFormats(); formatsReady = true; }
        pend = Pend::None;
        setPop (POP_MESSAGE, "INFO", infoLines (formats, f));
        pop.buttons[0] = "OK";
    }

public:
    // [files] shared with the FILES app: a sample's INFO lines (format, length, size + date, BPM / key, loop)
    static juce::StringArray infoLines (juce::AudioFormatManager& formats, const juce::File& f)
    {
        const auto i = fops::info (formats, f);
        juce::StringArray l { f.getFileName() };
        if (i.rate > 0)
        {
            l.add (juce::String (i.rate / 1000.0, 1) + " kHz  " + juce::String (i.bits) + " bit  " + (i.channels == 1 ? "MONO" : "STEREO"));
            const double s = i.seconds();
            l.add ("Length " + juce::String ((int) s / 60) + ":" + juce::String (std::fmod (s, 60.0), 3).paddedLeft ('0', 6)
                   + " (" + juce::String (i.frames) + " samples)");   // [uipolish] one space (F14)
        }
        l.add ("Size " + fops::sizeText (i.bytes) + "  " + i.modified.formatted ("%Y-%m-%d %H:%M"));
        if (i.bpm > 0) l.add ("BPM " + juce::String (i.bpm, 2) + " (" + i.bpmFrom + ")" + (i.key.isNotEmpty() ? "  KEY " + i.key : juce::String()));
        if (i.loopStart >= 0) l.add ("Loop " + juce::String (i.loopStart) + " - " + juce::String (i.loopEnd));
        if (i.title.isNotEmpty()) l.add ("Title " + i.title.substring (0, 48));          // [uipolish] labelled like the
        if (i.artist.isNotEmpty() && l.size() < 8) l.add ("Artist " + i.artist.substring (0, 48));   // other lines (F14)
        if (i.software.isNotEmpty() && l.size() < 8) l.add ("Software " + i.software.substring (0, 48));
        return l;
    }
protected:

    void showAssigned()
    {
        const auto f = assignedFile();
        if (f == juce::File()) { logLine ("ASSIGNED SAMPLE: none"); return; }
        if (model.filter) showFolder();
        for (int i = 0; i < (int) nodes.size(); ++i)
        {
            auto& nd = nodes[(size_t) i];
            if (nd.file == f) { model.cursor = i; rebuild(); moved(); return; }
            if (nd.dir && f.isAChildOf (nd.file) && ! nd.open)
            {
                const auto folder = nd.file;
                toggle (i);                                                // nd may dangle after this
                if (i >= (int) nodes.size() || ! nodes[(size_t) i].open)   // [bugfix] did not open (missing, > 1000): stop, no endless re-scan
                {
                    logLine ("ASSIGNED SAMPLE: " + folder.getFullPathName() + " does not open");
                    return;
                }
                i = -1;                                                    // re-scan after opening
            }
        }
        logLine ("ASSIGNED SAMPLE: " + f.getFullPathName() + " not under the Samples folders");
    }

    void moved()
    {
        browse_scroll_to_cursor (&model);
        if (model.base != model.top) fill();
        repaintList();
        if (! model.preview || model.cursor == lastPreviewRow || model.cursor >= model.n) return;
        lastPreviewRow = model.cursor;
        if (model.filter == 0 && nodes[(size_t) model.cursor].dir) { stopPreview(); return; }
        startPreview (cursorFile());
    }

    // ---------------------------------------------------------------- preview
    void startPreview (const juce::File& f)
    {
        stopPreview();
        { const juce::ScopedLock sl (lock); previewFile = f; }
        if (isThreadRunning()) return;                                     // the running decode will pick the newest
        startThread();
    }

    virtual void previewStarted (const pcm::Buf&) {}                        // [library]
    void stopPreview()
    {
        app.engine.stopPreview();
        if (playing != nullptr) { app.engine.waitAudioBlock(); app.engine.waitAudioBlock(); playing.reset(); }
    }

    void run() override                                                    // decode the highlighted sample
    {
        thread_role ("worker");                                            // [pretest] role
        if (! formatsReady) { formats.registerBasicFormats(); formatsReady = true; }
        for (;;)
        {
            const auto f = wanted();
            std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
            std::shared_ptr<pcm::Buf> b;
            double rate = 1.0;
            if (r != nullptr && r->lengthInSamples > 0)
            {
                const int n = (int) juce::jmin<juce::int64> (r->lengthInSamples, (juce::int64) (r->sampleRate * 30.0));   // first 30 s
                b = std::make_shared<pcm::Buf>();
                prj::decodeNative (*r, n, *b);                                  // [pcm] native (exact), mono = one channel
                rate = r->sampleRate / 44100.0;
            }
            if (threadShouldExit()) return;
            if (f != wanted()) continue;                                   // the cursor moved on meanwhile
            juce::MessageManager::callAsync ([this, f, b, rate]
            {
                if (f != wanted()) { if (! isThreadRunning()) startThread(); return; }   // a newer request came late
                if (! model.preview || b == nullptr) return;
                stopPreview();
                playing = b;
                // [files] SETTING PREVIEW VOLUME: stock default 50 = our unity (UNVERIFIED stock's curve)
                app.engine.startPreview (playing.get(), rate, juce::jmin (1.0f, smpui::monitorGain (volume) / smpui::monitorGain (50)));   // capped at unity (after the limiter)
                logLine ("preview " + f.getFileName());
                previewStarted (*b);
            });
            return;
        }
    }
};
