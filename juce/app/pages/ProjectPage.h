// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [project] PROJECT (header project icon): stock's menu CREATE NEW / OPEN / SAVE / SAVE AS / DELETE / SAVE AS PACKAGE /
// RENDER AUDIO, the OPEN and DELETE lists, stock's popups and the name entry with the on-screen keyboard.
//   CREATE NEW: a project is loaded -> "Any unsaved progress will be lost and / playback will stop. / Would you like to
//               continue?" -> name entry ("PROJECT NAME:") -> new project.
//   OPEN:       list of projects (USB icon per USB entry) -> load (stops playback) -> HOME.
//   SAVE:       no file yet -> SAVE AS; else confirm -> save over it.
//   SAVE AS:    "Save Current PROJECT as:" -> if it exists "Project already exists. Overwrite?" -> save.
//   DELETE:     list "DELETE PROJECT" -> confirm -> delete the file.
//   SAVE AS PACKAGE, RENDER AUDIO: shown like stock, not built yet.
// Controls: big encoder turns / presses (lists), touch rows, BACK (panel or the header back icon) goes up one level;
// in a popup: touch the buttons; selector press = OK in the name entry and closes messages (never confirms a
// CONFIRM popup: those need the OK touch); BACK = CANCEL (UNVERIFIED: stock popups are touch-driven).
#pragma once
#include "../BlankProject.h"   // [system] CREATE NEW
#include "../Page.h"
#include "../Package.h"                // [files] SAVE AS PACKAGE
#include "../DriftOpen.h"              // [driftread] OPEN of DriftOS projects
#include "../MoveToUsb.h"              // [knobfiles] m2u::wouldFill
#include "../Log.h"
extern "C" {
#include "../../../src/project.h"
}

class ProjectPage final : public Page
{
public:
    enum class Start { Menu, Open, SaveAs };
    ProjectPage (AppContext& c, Start s) : Page (c), start (s) { std::memset (&list, 0, sizeof list); std::memset (&pop, 0, sizeof pop); }

    PageId backTo = PageId::Home;                                         // [arrfix] set by the Shell's header icon
    const char* title() const override { return start == Start::Open ? "PROJECT > OPEN" : start == Start::SaveAs ? "PROJECT > SAVE AS" : "PROJECT"; }

    void enter() override
    {
        list.home = &app.model;
        list.crumb = "p0058_titleproject";
        pop = {};
        pop.measure = &measureText;
        showMenu();
        if (start == Start::Open) showOpen (false);
        if (start == Start::SaveAs) saveAs();
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c) { plist_walk (&list, e, c); popup_walk (&pop, e, c); });
    }

    bool button (const char* n, bool down) override
    {
        if (kbd_shift (&pop, n, down)) repaint ({ 0, 312, SCREEN_W, 168 });   // [ui] stock: capitals while SHIFT is held
        if (! down) return false;
        const bool sel = ! std::strcmp (n, "selector"), back = ! std::strcmp (n, "back");
        if (pop.kind != POP_NONE)
        {
            if (pop.kind == POP_PROGRESS) return true;                     // busy: wait
            // confirms (delete, overwrite, lose unsaved work) take OK by touch only, so a double press can't confirm
            if (sel && pop.kind != POP_CONFIRM && popup_button_enabled (&pop, 2))   // [sys] greyed while the name is empty
                popupButton (pop.kind == POP_MESSAGE ? 0 : 1);
            else if (back) popupButton (0);
            return sel || back;
        }
        if (sel) { activate(); return true; }
        if (back) { goBack(); return true; }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        const int d = ps.enc_delta[6];
        if (d == 0) return;
        if (pop.kind == POP_NAME) { moveCaret (d); return; }
        if (pop.kind != POP_NONE) return;
        list.cursor = juce::jlimit (0, juce::jmax (0, list.n - 1), list.cursor + d);
        plist_scroll_to_cursor (&list);
        repaintList();
    }

    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE) { touchPopup (x, y); return true; }
        if (juce::Rectangle<int> (18, 36, 71, 50).contains (x, y)) { goBack(); return true; }   // header back icon
        const int r = plist_row_at (&list, y);
        if (r < 0 || x < 18 || x >= 768) return false;
        if (r == list.cursor) activate();                                  // UNVERIFIED: stock activates on a 2nd tap
        else { list.cursor = r; repaintList(); }
        return true;
    }

    // [touch2] popup buttons / keyboard keys and the back icon are stock buttons (release); rows: tap on the lift,
    // (UNVERIFIED which keys; the pass-through looks like the pressed look only).
    TouchTarget touchTarget (int x, int y) override
    {
        if (pop.kind != POP_NONE)
        {
            if (pop.kind == POP_PROGRESS) return {};
            char key[96];
            if (! popup_hit (&pop, x, y, key, sizeof key)) return {};    // [sys] sized popups, greyed buttons
            return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        }
        if (juce::Rectangle<int> (18, 36, 71, 50).contains (x, y)) return TouchTarget::button ({ 18, 36, 71, 50 });
        return plist_row_at (&list, y) >= 0 && x >= 18 && x < 768 ? TouchTarget::list() : TouchTarget {};
    }
    void listScroll (int dy) override { if (dragRows (listAcc, dy, list.top, list.n, PL_VISIBLE)) repaintList(); }
    bool popupOpen() const override { return pop.kind != POP_NONE; }   // [uitweaks] confirm / name / progress: no BPM box, no KEY

private:
    enum class Mode { Menu, Open, Delete };
    enum class Pending { None, CreateConfirm, CreateName, SaveConfirm, SaveAsName, OverwriteConfirm, DeleteConfirm, Message,
                         PackageName, PackageOverwrite, OpenConfirm, DriftNotes };   // [files] [tidy3] OpenConfirm [driftread]
    Start start;
    Mode mode = Mode::Menu;
    Pending pending = Pending::None;
    plist_t list {};                                                   // [integrate] zeroed (current = 0)
    popup_t pop;
    std::vector<prj::ProjectEntry> entries;
    juce::File target;                                                     // SAVE AS / DELETE file
    bool saveToUsb = false;                                                // [files] SAVE AS: SAVE = internal, SAVE TO USB = the stick (UNVERIFIED stock's SAVE target)
    juce::String lines[8];                                                 // [sys] popup_t holds up to 8
    juce::String popTitle, popText;

    static int measureText (const char* s, int size, int xscale)
    {
        static juce::Typeface::Ptr tf = [] {
            juce::MemoryBlock mb;
            return juce::File (skin_font_path()).loadFileAsData (mb)
                       ? juce::Typeface::createSystemTypefaceFor (mb.getData(), mb.getSize()) : juce::Typeface::Ptr();
        }();
        if (tf == nullptr) return (int) std::strlen (s) * size / 2;
        juce::Font f (juce::FontOptions (tf).withPointHeight ((float) size).withHorizontalScale ((float) xscale / 100.0f)
                          .withFeatureDisabled ("kern"));   // [miditracks] as JuceRenderer: caret = drawn text
        return juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, juce::String::fromUTF8 (s)));
    }

    void repaintList() { repaint ({ 18, 100, 764, 360 }); }

    // ---------------------------------------------------------------- lists
    void showMenu()
    {
        static const char* items[] = { "CREATE NEW", "OPEN", "SAVE", "SAVE AS", "DELETE", "SAVE AS PACKAGE", "RENDER AUDIO" };
        mode = Mode::Menu;
        list.title = "PROJECT"; list.crumb_tail = nullptr;                  // [uipolish] back to HOME > PROJECT
        list.n = 7;
        for (int i = 0; i < 7; ++i) { std::snprintf (list.rows[i], sizeof list.rows[i], "%s", items[i]); list.icon[i] = 0; }
        list.cursor = 0; list.top = 0; list.current = 0;                    // [integrate]
        repaintAll();
    }

    void showOpen (bool forDelete)
    {
        mode = forDelete ? Mode::Delete : Mode::Open;
        list.title = forDelete ? "DELETE PROJECT" : "OPEN PROJECT";
        list.crumb_tail = forDelete ? "DELETE" : "OPEN";                  // [uipolish] HOME > PROJECT > OPEN / DELETE
        entries = prj::listProjects (true);                               // [tidy3] stock lists the .tpkg packages too
        std::stable_partition (entries.begin(), entries.end(), [] (const prj::ProjectEntry& e) { return ! e.file.hasFileExtension ("tpkg"); });   // [uipolish] projects first, then the packages
        if (! forDelete)                                                  // [driftread] then DriftOS's projects, before the packages. Never in DELETE: they are DriftOS's
        {
            const auto theirs = drift::list (fops::unitRoots());
            entries.insert (std::find_if (entries.begin(), entries.end(), [] (const prj::ProjectEntry& e) { return e.file.hasFileExtension ("tpkg"); }), theirs.begin(), theirs.end());
        }
        list.n = juce::jmin ((int) entries.size(), PL_MAX);
        for (int i = 0; i < list.n; ++i)
        {
            std::snprintf (list.rows[i], sizeof list.rows[i], "%s", drift::listName (entries[(size_t) i].file).toRawUTF8());
            list.icon[i] = entries[(size_t) i].usb ? 1 : 2;
        }
        list.cursor = 0; list.top = 0; list.current = 0;
        // [integrate] stock (emulator 2026-11-26): the cursor starts on the TOP row; the open project's name is blue
        if (auto* p = app.project)
            for (int i = 0; i < list.n; ++i) if (entries[(size_t) i].file == p->file) list.current = i + 1;
        plist_scroll_to_cursor (&list);
        logLine (juce::String (forDelete ? "DELETE" : "OPEN") + " list: " + juce::String (list.n) + " projects");
        repaintAll();
    }

    void goBack()
    {
        if (mode != Mode::Menu) { const bool del = mode == Mode::Delete; showMenu(); list.cursor = del ? 4 : 1; return; }
        app.go (backTo);                                                  // [arrfix] the page the icon was tapped on
    }

    void activate()
    {
        if (mode == Mode::Open)
        {
            if (list.cursor >= list.n) return;
            target = entries[(size_t) list.cursor].file;
            // [tidy3] stock (emulator tidy3_open_tpkg_confirm.png, also for a .prj): with a project loaded it asks first
            if (app.project != nullptr)
                confirm (Pending::OpenConfirm, "OPEN PROJECT", { "Any unsaved progress will be lost and", "playback will stop.", "Would you like to continue?" });
            else openProject (target);
            return;
        }
        if (mode == Mode::Delete)
        {
            if (list.cursor >= list.n) return;
            target = entries[(size_t) list.cursor].file;
            confirm (Pending::DeleteConfirm, "DELETE PROJECT", { target.getFileName(), "Are you sure?" });
            return;
        }
        switch (list.cursor)
        {
            case 0:                                                        // CREATE NEW
                if (app.project != nullptr)
                    confirm (Pending::CreateConfirm, "CREATE NEW", { "Any unsaved progress will be lost and", "playback will stop.", "Would you like to continue?" });
                else nameEntry (Pending::CreateName, "CREATE NEW", "PROJECT NAME:", "");
                break;
            case 1: showOpen (false); break;
            case 2: save(); break;
            case 3: saveAs(); break;
            case 4: showOpen (true); break;
            case 5:                                                        // [files] SAVE AS PACKAGE (Package.h)
                if (app.project == nullptr) { message ("SAVE AS PACKAGE", "No project is loaded."); break; }
                nameEntry (Pending::PackageName, "SAVE AS PACKAGE", "PACKAGE NAME", app.project->file.getFileNameWithoutExtension());   // stock (emulator)
                break;
            case 6: app.go (PageId::RenderAudio); break;                   // [files]
            default: break;
        }
    }

    // ---------------------------------------------------------------- actions
    void openProject (const juce::File& f)
    {
        if (app.projects == nullptr) return;
        if (f.hasFileExtension ("tpkg")) { openPackage (f); return; }    // [tidy3]
        if (drift::isProject (f)) { openDrift (f); return; }               // [driftread]
        logLine ("open " + f.getFullPathName());
        progress ("LOAD PROJECT", f.getFileName());
        app.projects->open (f, [this] (bool ok, const juce::String& msg)
        {
            closePopup();
            if (ok) app.go (PageId::Home);                                 // UNVERIFIED: stock returns to HOME
            else message ("OPEN PROJECT", msg);
        });
    }

    void save()
    {
        auto* p = app.project;
        if (p == nullptr) { message ("SAVE PROJECT", "No project is loaded."); return; }
        if (p->file == juce::File()) { saveAs(); return; }
        target = p->file;
        confirm (Pending::SaveConfirm, "SAVE", { "Overwrite?" });         // [tidy3] stock (check2_save_overwrite.png)
    }

    void saveAs()
    {
        auto* p = app.project;
        if (p == nullptr) { message ("SAVE AS", "No project is loaded."); return; }
        nameEntry (Pending::SaveAsName, "SAVE AS", "Save Current PROJECT as:", p->file.getFileNameWithoutExtension());
    }

    // Where SAVE AS / CREATE NEW put a project: next to the current one, else USB if a stick is in, else internal
    // (UNVERIFIED: stock's choice of storage). [system] stock CREATE NEW with no project loaded: internal, also with a
    // stick in (emulator 2026-11-26).
    juce::File folderForNew() const
    {
        if (pending == Pending::SaveAsName) return prj::projectsDir (saveToUsb);              // [files] SAVE / SAVE TO USB
        if (pending == Pending::PackageName) return pkg::packagesDir (juce::File (saveToUsb ? prj::usbRoot() : prj::internalRoot()));   // [files]
        if (auto* p = app.project; p != nullptr && p->file != juce::File()) return p->file.getParentDirectory();
        if (pending == Pending::CreateName) return prj::projectsDir (false);                   // [system]
        return prj::projectsDir (juce::File (prj::usbRoot()).isDirectory());
    }

    // [pcm] what stock 1.60 does with a > 32 s sample in a project (emulator 2026-11-29, OPTIMIZATION_NOTES [pcm]):
    // it opened and played a 64 s sample fully, and a 40 s START step lock at 40 s; the unit's memory is UNVERIFIED
    static constexpr const char* kLongSampleNote = "stock 1.60 played a 64 s sample fully in the emulator; check on the unit";
    void doSave (const juce::File& dest)
    {
        if (app.projects == nullptr) return;
        progress ("SAVE PROJECT", dest.getFileName());
        app.projects->save (dest, [this] (bool ok, const juce::String& msg)
        {
            closePopup();
            if (! ok) { message ("SAVE PROJECT", msg); return; }
            if (app.project != nullptr)                                      // [pcm] 64 s option: say what stock does
                if (const int n = prj::longSamples (*app.project); n > 0)
                {
                    logLine ("save: " + juce::String (n) + " sample(s) over 32 s [64]: " + kLongSampleNote);
                    message ("SAVE PROJECT", "Saved. " + juce::String (n) + (n == 1 ? " sample" : " samples") + " over 32 sec.");
                }
        });
    }

    // [tidy3] OPEN of a .tpkg: unpack into %Tmp (background, progress), then open its project (Package.h expand)
    std::shared_ptr<fops::Job> unpackJob;
    std::shared_ptr<juce::File> unpackPrj;
    void openPackage (const juce::File& f)
    {
        logLine ("open package " + f.getFullPathName());
        progress ("LOAD PROJECT", f.getFileName());
        auto out = std::make_shared<juce::File>();
        unpackPrj = out;
        unpackJob = fops::launch ([f, out] (fops::Job& j)
        {
            juce::File p;
            j.error = pkg::expand (f, pkg::tmpDir (juce::File (prj::internalRoot())), p, j);
            *out = p;
        });
    }

    // [driftread] OPEN of a DriftOS project: a normal project is made of it (background, progress), then that one opens
    std::shared_ptr<fops::Job> driftJob;
    std::shared_ptr<drift::Opened> driftMade;
    int driftSeen = -1;
    void openDrift (const juce::File& f)
    {
       #if defined (SP16_DRIFTREAD)
        logLine ("open DriftOS project " + f.getFullPathName());
        progress ("OPEN DRIFTOS PROJECT", f.getFileNameWithoutExtension());
        driftSeen = -1;
        auto made = std::make_shared<drift::Opened>();
        driftMade = made;
        driftJob = fops::launch ([f, made, roots = fops::unitRoots()] (fops::Job& j) { j.error = drift::make (f, roots, *made, j); });
       #else
        message ("OPEN PROJECT", "This is a DriftOS project.");
       #endif
    }
    bool tickDrift()
    {
        if (driftJob == nullptr) return false;
        if (! driftJob->finished.load())
        {
            if (pop.kind == POP_PROGRESS && driftSeen != driftJob->percent()) { driftSeen = pop.progress = driftJob->percent(); repaintAll(); }
            return true;
        }
        const auto err = driftJob->error; const auto made = *driftMade;
        driftJob.reset(); driftMade.reset();
        closePopup();
        if (err.isNotEmpty()) { message ("OPEN DRIFTOS PROJECT", err); return true; }
        target = made.prj;
        if (made.notes.isEmpty()) { openProject (target); return true; }
        confirm (Pending::DriftNotes, "OPEN DRIFTOS PROJECT", {});         // what did not come along, once, before it opens
        int i = 0;
        for (auto& n : made.notes) if (i < 6) lines[i++] = n;
        for (int k = 0; k < 8; ++k) pop.lines[k] = lines[k].isEmpty() ? nullptr : lines[k].toRawUTF8();
        pop.buttons[0] = "OK"; pop.buttons[1] = nullptr;
        return true;
    }

    // [files] SAVE AS PACKAGE: the tree now (disk form) -> background writer with progress
    std::shared_ptr<fops::Job> pkgJob;
    int pkgSeen = -1;                                                     // [tidy3]
    int usbPoll = 0;                                                      // [uipolish]
    void savePackage()
    {
        if (app.project == nullptr || app.projects == nullptr) { closePopup(); return; }
        if (app.projects->beforeSave) app.projects->beforeSave();
        const auto payload = prj::serialise (app.project->tree);
        auto tree = juce::ValueTree::readFromData (payload.getData(), payload.getSize());
        const auto dest = target;
        const auto name = dest.getFileNameWithoutExtension();
        if (fops::volumeOf (fops::unitRoots(), dest) == 0)    // [knobfiles] the samples it copies would fill internal storage
        {
            std::set<juce::String> us; fops::urlsIn (tree, us);
            juce::int64 need = 1 << 20;
            for (auto& u : us) if (const auto f = prj::resolve (u); f.existsAsFile()) need += f.getSize();
            if (m2u::wouldFill (dest.getParentDirectory(), need))
            {
                message ("SAVE AS PACKAGE", "Not enough internal storage (" + fops::sizeText (need) + " needed). Use SAVE TO USB.");
                return;
            }
        }
        progress ("SAVE AS PACKAGE", "SAVING........");                   // [tidy3] stock (check2 S_p05): + "NN%" in tick
        pkgSeen = -1;
        pkgJob = fops::launch ([tree, dest, name] (fops::Job& j)
        {
            j.error = pkg::write (tree, name, dest, [] (const juce::String& u) { return prj::resolve (u); }, j);
        });
    }
    void tick() override
    {
        if (pop.kind == POP_NAME && ++usbPoll % 30 == 0)                  // [uipolish] a stick in / out while the keyboard is up
            if (const int m = usbMask(); m != pop.disabled) { pop.disabled = m; repaint ({ 110, 33, 580, 270 }); }
        if (tickDrift()) return;                                               // [driftread]
        if (unpackJob != nullptr && unpackJob->finished.load())                // [tidy3] package unpacked
        {
            const auto err = unpackJob->error; const auto p = *unpackPrj;
            unpackJob.reset(); unpackPrj.reset();
            closePopup();
            logLine ("open package: " + (err.isEmpty() ? p.getFullPathName() : "FAILED " + err));
            if (err.isEmpty()) openProject (p); else message ("OPEN PROJECT", "Cannot open the package.");
            return;
        }
        if (pkgJob == nullptr) return;
        if (pop.kind == POP_PROGRESS && pkgSeen != pkgJob->percent())
        {   // [tidy3] stock: "SAVING........" then the percentage line over the bar
            pkgSeen = pop.progress = pkgJob->percent();
            setLines ({ "SAVING........", juce::String (pkgSeen) + "%" });
            repaintAll();
        }
        if (! pkgJob->finished.load()) return;
        const auto err = pkgJob->error;
        pkgJob.reset();
        closePopup();
        logLine ("SAVE AS PACKAGE " + target.getFullPathName() + (err.isEmpty() ? juce::String (" ok") : " FAILED: " + err));
        if (err.isNotEmpty()) message ("SAVE AS PACKAGE", failText (target.getParentDirectory(), "CANNOT SAVE PACKAGE"));
    }

    void nameDone (const juce::String& raw)
    {
        const auto name = prj::cleanName (raw);
        if (name.isEmpty()) { closePopup(); return; }
        const auto dest = folderForNew().getChildFile (name + ".prj");
        if (pending == Pending::CreateName)
        {
            // [system] stock's blank project, built in code (BlankProject.h, equal node for node to stock's CREATE NEW
            // capture), written at once like stock (the new file shows in OPEN right away)
            if (dest.exists()) { message ("CREATE NEW", "Project already exists."); return; }
            const auto err = prj::writeFile (dest, prj::serialise (blank::project (dest.getFullPathName())), {});
            if (err.isNotEmpty()) { logLine ("CREATE NEW: " + err); message ("CREATE NEW", failText (dest.getParentDirectory(), "CANNOT SAVE PROJECT FILE")); return; }
            logLine ("CREATE NEW: " + dest.getFullPathName());
            resave::sidecarOf (dest).deleteFile();                       // [integrate] a stale sidecar of that name
            openProject (dest);
            return;
        }
        target = dest;
        logLine ("SAVE AS -> " + dest.getFullPathName());                  // [files]
        if (dest.exists())                                                 // also the open project's own file
        {
            confirm (Pending::OverwriteConfirm, "SAVE AS", { dest.getFileName(), "Project already exists. Overwrite?" });
            return;
        }
        doSave (dest);
    }

    void popupOk()
    {
        const auto was = pending;
        switch (was)
        {
            case Pending::CreateConfirm: nameEntry (Pending::CreateName, "CREATE NEW", "PROJECT NAME:", ""); break;
            case Pending::OpenConfirm: closePopup(); openProject (target); break;   // [tidy3]
            case Pending::CreateName: case Pending::SaveAsName: nameDone (juce::String::fromUTF8 (pop.text)); break;
            case Pending::PackageName:                                     // [files]
            {
                const auto name = prj::cleanName (juce::String::fromUTF8 (pop.text));
                if (name.isEmpty()) { closePopup(); break; }
                target = folderForNew().getChildFile (name + ".tpkg");
                if (target.exists()) confirm (Pending::PackageOverwrite, "SAVE AS PACKAGE", { "File already exists. Overwrite?" });   // [tidy3] stock (check2 S_p03)
                else savePackage();
                break;
            }
            case Pending::PackageOverwrite: savePackage(); break;
            case Pending::SaveConfirm: case Pending::OverwriteConfirm: doSave (target); break;
            case Pending::DeleteConfirm:
            {
                closePopup();
                const bool ok = app.projects != nullptr && app.projects->remove (target);
                showOpen (true);
                if (! ok) message ("DELETE PROJECT", "CANNOT DELETE PROJECT FILE");
                break;
            }
            default: closePopup(); break;
        }
    }

    // ---------------------------------------------------------------- popups
    void setLines (std::initializer_list<juce::String> ls)
    {
        int i = 0;
        for (auto& l : lines) l = {};
        for (auto& l : ls) if (i < 8) lines[i++] = l;
        for (i = 0; i < 8; ++i) pop.lines[i] = lines[i].isEmpty() ? nullptr : lines[i].toRawUTF8();
    }

    void confirm (Pending p, const juce::String& title, std::initializer_list<juce::String> ls)
    {
        pending = p;
        popTitle = title;
        pop.kind = POP_CONFIRM; pop.title = popTitle.toRawUTF8(); setLines (ls); pop.disabled = 0;   // [uipolish]
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
        repaintAll();
    }

    // [drivesafety] after a failed write: full, locked or gone, else what was said before
    static juce::String failText (const juce::File& dir, const char* plain) { return drivecheck::message (drivecheck::look (dir.getFullPathName().toStdString()), plain); }
    void message (const juce::String& title, const juce::String& line)
    {
        pending = Pending::Message;
        popTitle = title;
        pop.kind = POP_MESSAGE; pop.title = popTitle.toRawUTF8(); setLines ({ line.upToFirstOccurrenceOf ("\n", false, false), line.fromFirstOccurrenceOf ("\n", false, false) }); pop.disabled = 0;   // [uipolish] [drivesafety] two lines
        pop.buttons[0] = "OK";
        logLine (title + ": " + line.replace ("\n", " / "));
        repaintAll();
    }

    void progress (const juce::String& title, const juce::String& line)
    {
        popTitle = title;
        pop.kind = POP_PROGRESS; pop.title = popTitle.toRawUTF8(); setLines ({ line, "Please wait..." }); pop.disabled = 0;   // [uipolish]
        pop.buttons[0] = pop.buttons[1] = nullptr;                         // [tidy3] no button left over from a confirm
        pop.progress = 0;                                                  // no progress figure yet: empty bar
        repaintAll();
    }

    void nameEntry (Pending p, const juce::String& title, const juce::String& prompt, const juce::String& initial)
    {
        pending = p;
        popTitle = title;
        pop.kind = POP_NAME; pop.title = popTitle.toRawUTF8(); setLines ({ prompt });
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
        std::snprintf (pop.text, sizeof pop.text, "%s", initial.toRawUTF8());
        pop.caret = (int) std::strlen (pop.text);
        pop.layer = 0; pop.caps = app.held ("shift") ? 1 : 0;                                       // [ui] stock: every keyboard opens on lowercase letters
        if (p == Pending::CreateName) pop.buttons[1] = "CREATE";          // [system] stock: CREATE
        pop.button3 = nullptr;
        if (p == Pending::SaveAsName || p == Pending::PackageName) { pop.buttons[1] = "SAVE"; pop.button3 = "SAVE TO USB"; saveToUsb = false; }
        pop.disabled = usbMask();                                          // [uipolish] SAVE TO USB greyed with no stick
        repaintAll();
    }
    // [uipolish] SAVE TO USB (button 3) is greyed and inert while no stick is in; checked again every tick
    int usbMask() const
    {
        if (pop.kind != POP_NAME || pop.button3 == nullptr) return 0;
        return juce::File (prj::usbRoot()).getParentDirectory().isDirectory() ? 0 : 1 << 3;
    }

    void closePopup() { pop.kind = POP_NONE; pending = Pending::None; repaintAll(); }

    void popupButton (int i)                                               // 0 CANCEL / OK of a message, 1 OK
    {
        if (pending == Pending::DriftNotes) { closePopup(); openProject (target); return; }   // [driftread] its only button is OK
        if (pop.kind == POP_MESSAGE || i == 0) { closePopup(); return; }
        popupOk();
    }

    void touchPopup (int x, int y)
    {
        if (pop.kind == POP_PROGRESS) return;
        char key[96];
        if (! popup_hit (&pop, x, y, key, sizeof key)) return;         // [sys]
        const juce::String k (key);
        if (k == "bt_1_p0001_genbtn") { popupButton (0); return; }
        if (k == "bt_2_p0001_genbtn") { saveToUsb = false; popupButton (1); return; }
        if (k == "bt_3_p0001_genbtn" && (pending == Pending::SaveAsName || pending == Pending::PackageName))   // [files] SAVE TO USB
        {
            if (! juce::File (prj::usbRoot()).getParentDirectory().isDirectory()) { message ("SAVE AS", "USB storage is not connected."); return; }
            saveToUsb = true; popupButton (1); return;
        }
        if (pop.kind != POP_NAME || ! k.startsWith ("130/")) return;
        const int c = k.startsWith ("130/") ? kbd_key_code (key) : KBD_NONE;                          // [ui] shared key codes (project.h)
        if (c == KBD_DEL) backspace();
        else if (c == KBD_LAYER) { pop.layer = ! pop.layer; repaintKeys(); }
        else if (c >= 1 && c <= 26) typeText (kbd_char (pop.layer, pop.caps, c));
        else if (c == KBD_LEFT) moveCaret (-1);
        else if (c == KBD_RIGHT) moveCaret (1);
        else if (c == KBD_SPACE) typeText (" ");
    }

    void repaintKeys() { repaint ({ 0, 0, SCREEN_W, SCREEN_H }); }

    void typeText (const char* s)
    {
        if (s == nullptr || *s == 0) return;                               // [ui] a hidden key
        const int len = (int) std::strlen (pop.text), add = (int) std::strlen (s);
        if (len + add >= 41) return;                                       // UNVERIFIED: stock's name length limit
        std::memmove (pop.text + pop.caret + add, pop.text + pop.caret, (size_t) (len - pop.caret + 1));
        std::memcpy (pop.text + pop.caret, s, (size_t) add);
        pop.caret += add;
        repaintName (len == 0);
    }

    void backspace()
    {
        if (pop.caret <= 0) return;
        const int len = (int) std::strlen (pop.text);
        std::memmove (pop.text + pop.caret - 1, pop.text + pop.caret, (size_t) (len - pop.caret + 1));
        --pop.caret;
        repaintName (len == 1);
    }

    // [sys] the name field; also the buttons when the name turns empty / not empty (stock greys CREATE / OK)
    void repaintName (bool buttonsToo) { repaint (buttonsToo ? juce::Rectangle<int> { 110, 33, 580, 270 } : juce::Rectangle<int> { 151, 141, 498, 50 }); }

    void moveCaret (int d)
    {
        pop.caret = juce::jlimit (0, (int) std::strlen (pop.text), pop.caret + d);
        repaint ({ 151, 141, 498, 50 });
    }
};
