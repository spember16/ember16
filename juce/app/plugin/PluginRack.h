// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [plugintrack] The PLUGIN tracks of the shown scene and the PLUGIN FX inserts (docs/PLUGINS.md), UI thread only.
//
//  * Folders: <stick>/Plugins (where the official releases unzip) and <stick>/PIONEER DJ SAMPLER/Plugins; *.clap.
//  * Catalog: every file is first tried in a CHILD process (Probe.h, --clap-probe) on a background thread; only plug-ins
//    that passed there are loaded into the app. Results are cached by path + size + time in /root/data/
//    sp16app_plugins.txt. Crash guard: /root/data/sp16app_plugin_loading.txt is written before an in-process load and
//    removed after it; found at start = that plug-in took the app down: it is blocked (sp16app_plugin_blocked.txt)
//    until it is picked again by hand.
//  * Slots: track t's instrument (PLUGIN track: TrackData sp16xPlugin / sp16xPluginFile / sp16xPluginState) and its
//    PLUGIN FX after FX3 (sp16xPluginFx / ...File / ...State, any track type). sync() makes the live instances follow
//    the tree (project load, scene change, TRACK TYPE, a pick); state goes back into the tree on SAVE (saveAll) and
//    when a slot is taken down. Lazy: nothing is loaded at start unless the project has PLUGIN tracks.
//  * Stress test: a file sp16_plugin_stress at the stick root, lines "<file.clap> <N> [<plug-in id>]": that plug-in on
//    the next N tracks (instrument: as PLUGIN tracks, notes 60..75 every 125 ms; effect: as PLUGIN FX), not saved.
//  * logLines(): every 10 s, per instance "plugin <name> track N: avg / max us per block".
#pragma once
#include "../BlockLen.h"   // [lowlat]
#include "../../../src/plat/plat_storage.h"     // [plat] the data / internal / stick paths
#include "../Features.h"   // [package] app folder
#include <JuceHeader.h>
#include <mutex>
#include <set>
#include <thread>
#include <dirent.h>
#include "Probe.h"
#include "KeyEar.h"
#include "../AppContext.h"
#include "../Log.h"
#include "../TrackType.h"
#include "../engines/E16Clap.h"                                       // [instruments] engines in the catalog
#include "../engines/E16Convert.h"                                    // [instruments] the "use the onboard instrument" switch

class PluginRack
{
public:
    struct Entry
    {
        juce::String path, fileName, id, name, vendor, version, why, summary;
        bool instrument = false, effect = false, ok = false;
        bool engine = false;                                               // [instruments] an EMBER16 engine (path "e16:<id>")
        double createMs = 0.0, blockUs = 0.0;
    };
    // where to look, the probe executable ("" = no probe: load directly), the data dir ("" = nothing persisted)
    struct Config { juce::StringArray folders, engineFolders; juce::String probeExe, dataDir, stressFile; bool keyEar = false;    // [instruments] engineFolders
                    juce::StringArray roots, stray, flat; };              // [plugfind] sticks searched for older / misplaced plug-ins; found: stray (recursive), flat (that folder only)
    // [sp16conf] SPEC 2.1: <shared> = the boot menu's stick (BOOTMENU_STICK, when set and not empty), else /root/data
    static juce::String sharedRoot (const char* bootmenuStick, const juce::String& dataDir = PLAT_DATA_DIR)
    {
        return bootmenuStick != nullptr && *bootmenuStick ? juce::String (bootmenuStick) : dataDir;
    }
    // [sp16conf] SPEC 2.2 / 2.3: <shared>/Plugins first, then our older places in a fixed order (the stick's Plugins
    // where the releases unzip, PIONEER DJ SAMPLER/Plugins, the app folder's Plugins); each once
    static juce::StringArray folderOrder (const juce::String& shared, const juce::String& stick, const juce::String& appDir)
    {
        juce::StringArray f;
        auto add = [&] (const juce::String& d) { if (d.isNotEmpty()) f.addIfNotAlreadyThere (juce::File (d).getFullPathName()); };
        add (shared + "/Plugins");
        add (stick + "/Plugins");
        add (stick + "/PIONEER DJ SAMPLER/Plugins");
        if (appDir.isNotEmpty()) add (appDir + "/Plugins");
        if (appDir.isNotEmpty()) add (juce::File (appDir).getSiblingFile ("sp16app").getFullPathName() + "/Plugins");   // where 1.x told people to put them (its README)
        return f;
    }
    // [plugfind] where older versions and hand-copied ZIPs left plug-ins, searched after folderOrder() and only read (STICK.md 8.1:
    // nothing is moved). Fixed: the older app folder of 2.0.0 / 2.0.1 (also where an update keeps it) and freesp16's. Then what
    // lies beside Plugins: .clap files at the top, in updates, and in a folder a ZIP was unpacked to (its own Plugins folder too).
    static void findStray (Config& c)
    {
        c.stray.clear(); c.flat.clear();
        static const char* const older[] = { "apps/sp16app612/Plugins", "data/bootmenu/replaced/apps/sp16app612/Plugins", "data/bootmenu/replaced/apps/ember16/Plugins",
                                             "freesp16-data/freesp16/Plugins" };
        static const char* const skip[] = { "PIONEER DJ SAMPLER", "TORAIZ", "Plugins", "PluginDocs", "Projects", "Samples", "Presets", "Tracks", "apps", "data", "kernel",
                                            "System Volume Information", "sp16app-data", "driftos-data", "freesp16-data" };
        for (auto& r : c.roots)
        {
            for (auto* o : older)
                if (const juce::File f (r + "/" + o); f.isDirectory() && ! c.folders.contains (f.getFullPathName())) c.stray.addIfNotAlreadyThere (f.getFullPathName());
            juce::StringArray dirs;
            if (looseClaps (r, &dirs)) c.flat.addIfNotAlreadyThere (juce::File (r).getFullPathName());
            dirs.sort (true);
            for (auto& d : dirs)
            {
                bool no = false; for (auto* k : skip) no = no || d.equalsIgnoreCase (k);
                if (no) continue;
                juce::StringArray sub;
                const juce::String at = r + "/" + d;
                if (looseClaps (at, &sub)) c.flat.addIfNotAlreadyThere (juce::File (at).getFullPathName());
                for (auto& x : sub) if (x.equalsIgnoreCase ("Plugins")) c.stray.addIfNotAlreadyThere (juce::File (at + "/" + x).getFullPathName());
            }
        }
    }
    // names only (no stat per file: a stick may hold thousands of samples): is a .clap in dir, and its folders
    static bool looseClaps (const juce::String& dir, juce::StringArray* dirs)
    {
        bool any = false;
        DIR* d = opendir (dir.toRawUTF8());
        if (d == nullptr) return false;
        while (dirent* e = readdir (d))
        {
            if (e->d_name[0] == '.') continue;
            const size_t n = std::strlen (e->d_name);
            if (e->d_type == DT_DIR) { if (dirs != nullptr) dirs->add (juce::String::fromUTF8 (e->d_name)); }
            else if (n > 5 && strcasecmp (e->d_name + n - 5, ".clap") == 0) any = true;
        }
        closedir (d);
        return any;
    }
    static Config unitConfig()
    {
        Config c;
        const auto d = feat::appDir();                                     // [package] survives an internal install
        c.folders = folderOrder (sharedRoot (std::getenv ("BOOTMENU_STICK")), PLAT_STICK_DIR, d != juce::File() ? d.getFullPathName() : juce::String());
        for (auto& f : e16::Registry::folderOrder (sharedRoot (std::getenv ("BOOTMENU_STICK")).toStdString(), PLAT_STICK_DIR,
                                                   d != juce::File() ? d.getFullPathName().toStdString() : std::string()))
            c.engineFolders.add (juce::String (f));                       // [instruments] <shared> / <stick> / <app> + /Engines
        c.roots.addIfNotAlreadyThere (sharedRoot (std::getenv ("BOOTMENU_STICK")));   // [plugfind]
        c.roots.addIfNotAlreadyThere (PLAT_STICK_DIR);
        c.probeExe = plug::selfExe();
        c.keyEar = true;                                                     // [keylearn] listen to the plug-ins for GLOBAL KEY (KeyEar.h)
        c.dataDir = PLAT_DATA_DIR;
        c.stressFile = PLAT_STICK_DIR "/sp16_plugin_stress";
        return c;
    }

    explicit PluginRack (AppContext& a, Config c = unitConfig()) : app (a), cfg (std::move (c))
    {
        plug::mainThread() = pthread_self();
        plug::logHook() = [] (const char* s) { logLine (s); };
        loadCache(); KeyEar::get().configure (cfg.probeExe.isNotEmpty() && cfg.keyEar ? cfg.probeExe : juce::String(), cfg.dataDir);   // [keylearn]
        if (cfg.dataDir.isNotEmpty())
        {
            const juce::File marker (cfg.dataDir + "/sp16app_plugin_loading.txt"), bl (cfg.dataDir + "/sp16app_plugin_blocked.txt");
            juce::StringArray b; b.addLines (bl.loadFileAsString()); b.removeEmptyStrings();
            if (marker.existsAsFile())
            {
                const auto what = marker.loadFileAsString().trim();
                logLine ("plugin: the app ended while loading " + what + " last time: blocked until picked again");
                b.addIfNotAlreadyThere (what);
                bl.replaceWithText (b.joinIntoString ("\n") + "\n");
                marker.deleteFile();
            }
            for (auto& s : b) blocked.insert (s.toStdString());
        }
        readStress();
        lookForStray();                                                    // [plugfind]
        rescanEngines();                                                   // [instruments]
        auto& h = mod::instHook();                                         // [instruments] MOD destinations of the
        h.ctx = this;                                                      // selected INSTRUMENT track
        h.count = [] (void* c) -> int { return static_cast<PluginRack*> (c)->selInst() != nullptr ? mod::InstCount : 0; };   // offsets 0..69
        h.modulatable = [] (void* c, int off) -> bool
        {
            auto* I = static_cast<PluginRack*> (c)->selInst();
            const int i = I != nullptr ? I->indexOfDestOffset (off) : -1;
            return i >= 0 && ! (I->param (i).flags & (E16_PARAM_NO_MOD | E16_PARAM_HIDDEN));
        };
        h.names = [] (void* c, int off, char* l, int ln, char* s, int sn) -> bool
        {
            auto* I = static_cast<PluginRack*> (c)->selInst();
            const int i = I != nullptr ? I->indexOfDestOffset (off) : -1;
            if (i < 0) return false;
            std::snprintf (l, (size_t) ln, "%s > %s", I->desc().name, I->param (i).name);
            std::snprintf (s, (size_t) sn, "%s", I->param (i).short_name);
            return true;
        };
        if (cfg.dataDir.isNotEmpty())                                      // noexec on the stick would stop every dlopen
        {
            logLine ("plugin: probe executable " + cfg.probeExe);
            juce::StringArray m; m.addLines (juce::File ("/proc/mounts").loadFileAsString());
            for (auto& l : m) if (l.contains (PLAT_MEDIA_DIR "usb1")) logLine ("plugin: stick mount: " + l + (l.contains ("noexec") ? "  <- noexec: plug-ins cannot load" : ""));
        }
    }
    e16::Instrument* selInst() const                                       // [instruments] the selected track's engine
    {
        auto* in = instrument (app.model.selected);
        return in != nullptr ? e16clap::instrumentOf (in->clapPlugin()) : nullptr;
    }
    ~PluginRack()
    {
        if (mod::instHook().ctx == this) mod::instHook() = {};           // [instruments]
        beforeDown = nullptr;
        stopScan();
        for (int t = 0; t < 16; ++t) { down (ins[t], t, false, false); down (fxs[t], t, true, false); }
        plug::closeLibraries();                                            // [sp16conf] SPEC 10.1 (libraries still in use stay)
    }

    // ---- catalog ---------------------------------------------------------------------------------------------------
    // [sp16conf] SPEC 2.2 / 2.3: every folder recursively (up to 4 levels below it), folders in their fixed order,
    // inside a folder the paths in byte order; a macOS .clap bundle gives its binary, other .clap folders are not entered
    juce::Array<juce::File> files() const
    {
        juce::Array<juce::File> out;
        auto look = [&] (const juce::StringArray& dirs, int depth)
        {
            for (auto& d : dirs)
            {
                std::vector<std::string> found;
                collect (juce::File (d), depth, found);
                std::sort (found.begin(), found.end());
                for (auto& f : found) out.addIfNotAlreadyThere (juce::File (juce::String::fromUTF8 (f.c_str())));
            }
        };
        look (cfg.folders, 0); look (cfg.stray, 0); look (cfg.flat, 4);   // [plugfind] depth 4: this folder only
        return out;
    }
    // [plugfind] at the start and whenever a list opens; the log says where plug-ins were looked for and how many are there
    void lookForStray()
    {
        findStray (cfg);
        if (cfg.dataDir.isEmpty()) return;
        juce::String l;
        for (auto* a : { &cfg.folders, &cfg.stray, &cfg.flat })
            for (auto& d : *a)
            {
                std::vector<std::string> found;
                if (juce::File (d).isDirectory()) collect (juce::File (d), a == &cfg.flat ? 4 : 0, found);
                l << (l.isEmpty() ? "" : ", ") << d << (juce::File (d).isDirectory() ? " " + juce::String ((int) found.size()) : juce::String (" -"));
            }
        if (l != lookedAt) logLine ("plugin: .clap files: " + l);
        lookedAt = l;
    }
    static void collect (const juce::File& dir, int depth, std::vector<std::string>& out)
    {
        for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findFilesAndDirectories))
        {
            const auto f = e.getFile();
            const auto name = f.getFileName();
            if (name.startsWith (".")) continue;                           // ._ AppleDouble files, hidden folders
            if (f.isDirectory())
            {
                if (name.endsWithIgnoreCase (".clap"))
                {   // a macOS bundle: Contents/MacOS/<its binary>
                    const auto mac = f.getChildFile ("Contents/MacOS");
                    for (const auto& b : juce::RangedDirectoryIterator (mac, false, "*", juce::File::findFiles)) { out.push_back (b.getFile().getFullPathName().toStdString()); break; }
                }
                else if (depth < 4) collect (f, depth + 1, out);
                continue;
            }
            if (name.endsWithIgnoreCase (".clap")) out.push_back (f.getFullPathName().toStdString());
        }
    }
    // [sp16conf] the path of f relative to the plug-in folder holding it (what a project stores as the hint, SPEC 2.4)
    juce::String relName (const juce::String& path) const
    {
        for (auto* a : { &cfg.folders, &cfg.stray, &cfg.flat }) for (auto& d : *a)   // [plugfind]
            if (path.startsWith (juce::File (d).getFullPathName() + "/")) return path.substring (juce::File (d).getFullPathName().length() + 1);
        return juce::File (path).getFileName();
    }
    // start probing every file not in the cache (background); true when there is work
    bool rescan()
    {
        { const uint32_t g = engineGen; rescanEngines(); if (engineGen != g) sync(); }   // [instruments] new engine folders
        lookForStray();                                                    // [plugfind]
        std::vector<juce::File> todo;
        for (auto& f : files()) if (! cached (f)) todo.push_back (f);
        if (todo.empty() || scanBusy.load()) return ! todo.empty();
        stopScan();
        scanBusy.store (true);
        const auto exe = cfg.probeExe;
        scanner = std::thread ([this, todo, exe]
        {
            for (auto& f : todo)
            {
                if (scanStop.load()) break;
                Scanned s; s.path = f.getFullPathName(); s.size = f.getSize(); s.mtime = f.getLastModificationTime().toMilliseconds();
                if (exe.isNotEmpty()) s.res = plug::probe (exe.toStdString(), s.path.toStdString(), 60000);
                else
                {   // no probe (Mac tests): the descriptors from an in-process open
                    auto& L = plug::openLibrary (s.path.toStdString());
                    s.res.finished = true; s.res.error = L.error;
                    for (auto& d : L.descs) { plug::ProbeResult::Item it; it.d = d; it.ok = L.ok(); s.res.items.push_back (it); }
                }
                std::lock_guard<std::mutex> g (scanMx);
                scanDone.push_back (std::move (s));
            }
            scanBusy.store (false);
        });
        return true;
    }
    bool scanning() const { return scanBusy.load(); }
    // [instruments] the engine folders again (new Engines/<name>/ folders are opened; loaded ones stay)
    void rescanEngines()
    {
        std::vector<std::string> f;
        for (auto& d : cfg.engineFolders) f.push_back (d.toStdString());
        const size_t before = e16::Registry::get().engines().size();
        e16::Registry::get().scan (f);
        fx::load::scan (f);                                                // [airwindows] effect sets in the same folders
        if (e16::Registry::get().engines().size() != before) ++engineGen;
    }
    // [instruments] the engines as catalog entries (path "e16:<id>"), by name; the pickers list them FIRST
    std::vector<Entry> engineEntries() const
    {
        std::vector<Entry> v;
        for (auto& e : e16::Registry::get().engines())
        {
            Entry x;
            x.engine = true; x.instrument = true; x.ok = e.ok();
            x.id = e.id; x.name = e.ok() ? juce::String (e.d->name) : juce::File (e.folder).getFileName().toUpperCase();
            x.path = e16clap::pathOf (e.id); x.fileName = juce::File (e.path).getFileName();
            x.vendor = e.ok() ? juce::String (e.d->author) : juce::String(); x.version = e.ok() ? juce::String (e.d->version) : juce::String();
            x.why = e.error; x.summary = "ENGINE";
            v.push_back (x);
        }
        std::sort (v.begin(), v.end(), [] (const Entry& a, const Entry& b) { return a.name.compareIgnoreCase (b.name) < 0; });
        return v;
    }
    std::vector<Entry> catalog() const
    {
        std::vector<Entry> v = engineEntries();                            // [instruments] instruments first, then plug-ins
        const size_t nEngines = v.size();
        std::set<juce::String> ids;                                        // [sp16conf] SPEC 2.3: the first file offering an id wins
        for (auto& f : files())
            if (auto it = cache.find (f.getFullPathName()); it != cache.end() && it->second.size == f.getSize())
                for (auto& e : it->second.entries)
                {
                    if (! ids.insert (e.id).second)
                    {
                        if (dupLogged.insert ((e.id + "\t" + e.path).toStdString()).second)
                            logLine ("plugin: " + e.id + " in " + e.path + " ignored: an earlier file offers it (SPEC 2.3)");
                        continue;
                    }
                    v.push_back (e);
                }
        std::sort (v.begin() + (long) nEngines, v.end(), [] (const Entry& a, const Entry& b) { return a.name.compareIgnoreCase (b.name) < 0; });
        return v;
    }

    // ---- choosing (UI pages) ---------------------------------------------------------------------------------------
    // the PLUGIN track t plays e (an effect on a PLUGIN track gets LINE IN); asFx: e is the track's PLUGIN FX instead
    static const e16::Engine* engineOf (const Entry& e) { return e.engine ? e16::Registry::get().find (e.id.toStdString()) : nullptr; }
    void choose (int t, const Entry& e, bool asFx)
    {
        auto td = trackTree (t);
        if (! td.isValid()) return;
        if (e.engine && ! asFx)                                            // [instruments] an engine: an INSTRUMENT track
        {
            // [instruments] the "use the onboard instrument" switch: a PLUGIN track playing a plug-in this engine takes
            // over keeps its sound (the plug-in's state, converted by the engine: engines/E16Convert.h)
            if (ttype::of (td) == ttype::Plugin && engineOf (e) != nullptr && e16::convertsFrom (engineOf (e)->d, td.getProperty (ttype::kPluginProp).toString().toStdString()))
            {
                down (ins[t], t, false, true);                             // the plug-in's latest state first
                std::string why;
                if (e16::convertPluginTrack (td, *engineOf (e), &why))
                {
                    ins[t].failedKey.clear();
                    logLine ("instrument: track " + juce::String (t + 1) + " " + e.name + " took over the plug-in's state (" + e.id + ")");
                    sync();
                    return;
                }
                logLine ("instrument: track " + juce::String (t + 1) + " conversion refused: " + juce::String (why));
            }
            down (ins[t], t, false, false);
            if (ttype::of (td) != ttype::Instrument) ttype::write (td, ttype::Instrument);
            td.setProperty (ttype::kEngineProp, e.id, nullptr);
            td.setProperty ("sp16xEngineName", e.name, nullptr);
            for (const char* k : { "sp16xEngineState", "sp16xEngineLocks", "sp16xPluginBypass" }) td.removeProperty (k, nullptr);
            ins[t].failedKey.clear();
            logLine ("instrument: track " + juce::String (t + 1) + " " + e.name + " (" + e.id + ")");
            sync();
            return;
        }
        if (e.engine) return;                                              // engines are instruments only
        const juce::String pre = asFx ? "sp16xPluginFx" : "sp16xPlugin";
        if (! asFx && ttype::of (td) != ttype::Plugin) ttype::write (td, ttype::Plugin);
        down (asFx ? fxs[t] : ins[t], t, asFx, false);                   // a new pick starts from its defaults
        td.setProperty (pre, e.id, nullptr);
        td.setProperty (pre + "File", relName (e.path), nullptr);       // [sp16conf] relative to its plug-in folder (2.4 hint)
        td.setProperty (pre + "Name", e.name, nullptr);
        td.removeProperty (pre + "State", nullptr);
        td.removeProperty (pre + "Bypass", nullptr);                       // [sp16conf] a new pick starts un-bypassed
        if (blocked.erase ((e.path + "\t" + e.id).toStdString()) + blocked.erase ((e.path + "\t*").toStdString()) > 0 && cfg.dataDir.isNotEmpty())
        {                                                                  // picked by hand: tried again (and next start)
            juce::String b; for (auto& x : blocked) b << juce::String (x) << "\n";
            juce::File (cfg.dataDir + "/sp16app_plugin_blocked.txt").replaceWithText (b);
        }
        (asFx ? fxs[t] : ins[t]).failedKey.clear();
        logLine ("plugin: track " + juce::String (t + 1) + (asFx ? " PLUGIN FX " : " PLUGIN ") + e.name + " (" + e.id + ", " + e.fileName + ")");
        sync();
    }
    // [plugintype] NONE for the PLUGIN track's instrument: the track stays PLUGIN (sp16xPlugin ""), no plug-in plays
    void clearInstrument (int t)
    {
        auto td = trackTree (t);
        if (! td.isValid()) return;
        down (ins[t], t, false, false);
        if (ttype::of (td) == ttype::Instrument)                           // [instruments] NONE on an INSTRUMENT track
        {
            td.setProperty (ttype::kEngineProp, juce::String(), nullptr);
            for (const char* k : { "sp16xEngineName", "sp16xEngineState", "sp16xEngineLocks", "sp16xPluginBypass" }) td.removeProperty (k, nullptr);
            ins[t].status = ""; ins[t].state = SlotState::None; ins[t].failedKey.clear();
            sync();
            return;
        }
        td.setProperty ("sp16xPlugin", juce::String(), nullptr);
        for (const char* k : { "sp16xPluginFile", "sp16xPluginName", "sp16xPluginState", "sp16xPluginBypass" }) td.removeProperty (k, nullptr);
        ins[t].status = ""; ins[t].state = SlotState::None; ins[t].failedKey.clear();
        logLine ("plugin: track " + juce::String (t + 1) + " PLUGIN NONE");
        sync();
    }
    void clearFx (int t)
    {
        auto td = trackTree (t);
        down (fxs[t], t, true, false);
        for (const char* k : { "sp16xPluginFx", "sp16xPluginFxFile", "sp16xPluginFxName", "sp16xPluginFxState", "sp16xPluginFxBypass" }) td.removeProperty (k, nullptr);
    }
    plug::Instance* instrument (int t) const { return t >= 0 && t < 16 ? ins[t].inst.get() : nullptr; }
    plug::Instance* effect (int t) const { return t >= 0 && t < 16 ? fxs[t].inst.get() : nullptr; }
    juce::String status (int t, bool fx = false) const { return t >= 0 && t < 16 ? (fx ? fxs[t] : ins[t]).status : juce::String(); }
    // [plugintype] what a slot is doing, typed (the hub / HOME / picker read this, never the status text)
    enum class SlotState { None, Up, Scanning, Missing, NotUsable, Blocked, Failed };
    SlotState state (int t, bool fx = false) const
    {
        if (t < 0 || t >= 16) return SlotState::None;
        const auto& s = fx ? fxs[t] : ins[t];
        return s.inst != nullptr ? SlotState::Up : s.state == SlotState::Up ? SlotState::None : s.state;   // taken down: none
    }
    // [plugintype] changes whenever the slot's instance is replaced (a new one can sit at the old one's address)
    uint32_t generation (int t, bool fx = false) const { return t >= 0 && t < 16 ? (fx ? fxs[t] : ins[t]).gen : 0; }
    // [plugintype] the crash guard's block list holds e (picking it by hand = choose() unblocks it)
    bool isBlocked (const Entry& e) const
    {
        return blocked.count ((e.path + "\t" + e.id).toStdString()) > 0 || blocked.count ((e.path + "\t*").toStdString()) > 0;
    }
    // [plugintype] the catalog entry a track's tree names (vendor for the hub), nullptr = not on the stick / not scanned
    const Entry* entryOf (const juce::String& id, const juce::String& file) const
    {
        if (id.isEmpty()) return nullptr;
        const auto f = findFile (file);
        return f == juce::File() ? nullptr : entryFor (f.getFullPathName(), id);
    }
    uint32_t stressMask() const { return stressIns; }

    // ---- [instruments] INSTRUMENT step locks (TrackData sp16xEngineLocks: lines "<pattern>:<step>:<param id>=<value>") -----
    // A lock holds for its step (STEP end mode): every step of an INSTRUMENT track first clears the engine's locks,
    // then sets its own (Engine::applyInstLocks). The audio side gets the playing pattern's table (publishLocks).
    static juce::String lockKey (int pattern, int step, uint32_t id) { return juce::String (pattern) + ":" + juce::String (step) + ":" + juce::String ((juce::int64) id); }
    bool canLock (int t, uint32_t id) const                                // [locksview] as turnLock takes it
    {
        auto* in = instrument (t);
        auto* I = in != nullptr ? e16clap::instrumentOf (in->clapPlugin()) : nullptr;
        const int i = I != nullptr ? I->indexOf (id) : -1;
        return i >= 0 && ! (I->param (i).flags & (E16_PARAM_NO_MOD | E16_PARAM_HIDDEN));
    }
    bool lockValue (int t, int pattern, int step, uint32_t id, double& v) const
    {
        const auto td = trackTree (t);
        juce::StringArray l; l.addLines (td.getProperty ("sp16xEngineLocks").toString());
        const auto k = lockKey (pattern, step, id) + "=";
        for (auto& x : l) if (x.startsWith (k)) { v = x.substring (k.length()).getDoubleValue(); return true; }
        return false;
    }
    // a knob turned while a step is held: the lock starts from the step's lock, else the knob's value
    void turnLock (int t, int pattern, int step, uint32_t id, double delta)
    {
        auto td = trackTree (t);
        auto* in = instrument (t);
        auto* I = in != nullptr ? e16clap::instrumentOf (in->clapPlugin()) : nullptr;
        if (! td.isValid() || I == nullptr) return;
        const int i = I->indexOf (id);
        if (i < 0 || (I->param (i).flags & (E16_PARAM_NO_MOD | E16_PARAM_HIDDEN))) return;
        double v = I->base (i);
        lockValue (t, pattern, step, id, v);
        const auto& p = I->param (i);
        v = juce::jlimit ((double) p.min, (double) p.max, v + delta);
        if (p.flags & E16_PARAM_STEPPED) v = std::round (v);
        juce::StringArray l; l.addLines (td.getProperty ("sp16xEngineLocks").toString()); l.removeEmptyStrings();
        const auto k = lockKey (pattern, step, id) + "=";
        for (int j = l.size(); --j >= 0;) if (l[j].startsWith (k)) l.remove (j);
        l.add (k + juce::String (v, 6));
        td.setProperty ("sp16xEngineLocks", l.joinIntoString ("\n"), nullptr);
        publishLocks (t);
    }
    // [stripsq] the step's lock of parameter `id` = v (REC while the touch strip squeezes); false = nothing changed
    bool setLockTo (int t, int pattern, int step, uint32_t id, double v)
    {
        if (! canLock (t, id)) return false;
        double was = 0; if (lockValue (t, pattern, step, id, was) && std::abs (was - v) < 0.01) return false;
        auto td = trackTree (t); juce::StringArray l; l.addLines (td.getProperty ("sp16xEngineLocks").toString()); l.removeEmptyStrings();
        const auto k = lockKey (pattern, step, id) + "=";
        for (int j = l.size(); --j >= 0;) if (l[j].startsWith (k)) l.remove (j);
        l.add (k + juce::String (v, 6));
        td.setProperty ("sp16xEngineLocks", l.joinIntoString ("\n"), nullptr);
        publishLocks (t);
        return true;
    }
    void clearLocks (int t, int pattern, int step)                        // the step's locks of track t (step -1: the pattern's)
    {
        auto td = trackTree (t);
        juce::StringArray l; l.addLines (td.getProperty ("sp16xEngineLocks").toString()); l.removeEmptyStrings();
        const auto k = juce::String (pattern) + ":" + (step >= 0 ? juce::String (step) + ":" : juce::String());
        for (int j = l.size(); --j >= 0;) if (l[j].startsWith (k)) l.remove (j);
        if (l.isEmpty()) td.removeProperty ("sp16xEngineLocks", nullptr); else td.setProperty ("sp16xEngineLocks", l.joinIntoString ("\n"), nullptr);
        publishLocks (t);
    }
    // the playing pattern's locks of track t to the audio side (the old table freed after it let go)
    void publishLocks (int t)
    {
        const int pat = patternOf ? patternOf() : 0;
        Engine::InstLockTable* tb = nullptr;
        const auto td = trackTree (t);
        if (ttype::of (td) == ttype::Instrument)
        {
            juce::StringArray l; l.addLines (td.getProperty ("sp16xEngineLocks").toString());
            for (auto& x : l)
            {
                juce::StringArray f; f.addTokens (x, ":=", ""); 
                if (f.size() != 4 || f[0].getIntValue() != pat) continue;
                if (tb == nullptr) { tb = new Engine::InstLockTable(); tb->pattern = pat; }
                tb->e.push_back ({ (int16_t) f[1].getIntValue(), (uint32_t) f[2].getLargeIntValue(), (float) f[3].getDoubleValue() });
            }
            if (tb != nullptr) std::stable_sort (tb->e.begin(), tb->e.end(), [] (const auto& a, const auto& b) { return a.step < b.step; });
        }
        const auto* old = app.engine.setInstLocks (t, tb);
        if (old != nullptr) { if (app.haveAudio) { app.engine.waitAudioBlock(); app.engine.waitAudioBlock(); } delete old; }
        lockPattern = pat;
    }

    // ---- following the tree ----------------------------------------------------------------------------------------
    void sync()
    {
        uint32_t treeMask = 0;
        for (int t = 0; t < 16; ++t)
        {
            auto td = trackTree (t);
            Want wi, wf;
            if (t < (int) stress.size()) { (stress[(size_t) t].fx ? wf : wi) = stress[(size_t) t].want; }
            else if (td.isValid())
            {
                if (ttype::of (td) == ttype::Plugin) { wi = wantOf (td, "sp16xPlugin"); treeMask |= 1u << t; }
                else if (ttype::of (td) == ttype::Instrument)              // [instruments] the engine (no file: "e16:<id>")
                {
                    wi.id = td.getProperty (ttype::kEngineProp).toString();
                    wi.file = wi.id.isEmpty() ? juce::String() : juce::String (e16clap::pathOf (wi.id.toStdString()));
                    treeMask |= 1u << t;
                }
                wf = wantOf (td, "sp16xPluginFx");
            }
            follow (ins[t], wi, td, t, false);
            follow (fxs[t], wf, td, t, true);
            applyBypass (t);                                               // [sp16conf] SPEC 12
            publishLocks (t);                                              // [instruments]
        }
        app.engine.setPluginTracks (treeMask | stressIns);
    }
    // [sp16conf] SPEC 12 BYPASS of track t's plug-in (fx: its PLUGIN FX): TrackData sp16xPluginBypass /
    // sp16xPluginFxBypass (our side data, absent = off; stock ignores it), applied to the live instance
    bool bypassed (int t, bool fx) const
    {
        const auto td = trackTree (t);
        return td.isValid() && (bool) td.getProperty (fx ? "sp16xPluginFxBypass" : "sp16xPluginBypass", false);
    }
    bool toggleBypass (int t, bool fx)
    {
        auto td = trackTree (t);
        if (! td.isValid() || (td.getProperty (fx ? "sp16xPluginFx" : "sp16xPlugin").toString().isEmpty()
                               && (fx || td.getProperty (ttype::kEngineProp).toString().isEmpty()))) return false;   // [instruments]
        const bool on = ! bypassed (t, fx);
        const char* k = fx ? "sp16xPluginFxBypass" : "sp16xPluginBypass";
        if (on) td.setProperty (k, true, nullptr); else td.removeProperty (k, nullptr);
        applyBypass (t);
        logLine ("plugin: track " + juce::String (t + 1) + (fx ? " PLUGIN FX" : " PLUGIN") + " BYPASS " + (on ? "on" : "off"));
        return true;
    }
    void applyBypass (int t)
    {
        if (t < 0 || t >= 16) return;
        if (auto* i = ins[t].inst.get()) i->setBypass (! ins[t].stress && bypassed (t, false));
        if (auto* f = fxs[t].inst.get()) f->setBypass (! fxs[t].stress && bypassed (t, true));
    }
    // SAVE: every live instance's state into its track
    void saveAll()
    {
        for (int t = 0; t < 16; ++t) { saveState (ins[t], false); saveState (fxs[t], true); }
    }

    // every 5 ms (Shell::timerCallback)
    void tick()
    {
        if (patternOf && patternOf() != lockPattern) for (int t = 0; t < 16; ++t) publishLocks (t);   // [instruments]
        bool got = false;
        {
            std::lock_guard<std::mutex> g (scanMx);
            for (auto& s : scanDone) { if (! direct (s)) store (s); got = true; }
            scanDone.clear();
        }
        if (got) { saveCache(); if (stressPending()) resolveStress(); sync(); if (onCatalog) onCatalog(); }
        struct Tc { int op; juce::String who; };                          // [transportctl] taken now, acted on last
        Tc tc[32]; int nTc = 0;
        for (auto* s : { ins, fxs })
            for (int t = 0; t < 16; ++t)
                if (s[t].inst)
                {
                    s[t].inst->idle();
                    if (s[t].inst->restartPending())                       // [sp16conf] SPEC 3.6: request_restart honoured
                        s[t].inst->restart (app.haveAudio ? std::function<void()> ([this] { app.engine.waitAudioBlock(); }) : std::function<void()>());
                    if (const int op = s[t].inst->takeTransport(); op != plug::TcNone && nTc < 32)
                        tc[nTc++] = { op, juce::String (s[t].inst->info().name) + " track " + juce::String (t + 1) };
                }
        if (++sampleTick >= 40) { sampleTick = 0; giveSamples(); }          // [elements] 5 a second
        stressTick();
        if (stressIns != 0 && ++noteTick >= 25)                            // stress: a note on / off every 125 ms
        {
            noteTick = 0; noteOn = ! noteOn;
            for (int t = 0; t < 16; ++t)
                if (stressIns >> t & 1u)
                {
                    if (noteOn) app.engine.triggerPitched (t, ((noteStep + t) % 16) * 100, 0.8f);
                    else app.engine.releasePad (t);
                }
            if (! noteOn) ++noteStep;
        }
        // [transportctl] last: pressing PLAY may change the scene / sync() the slots, nothing above is touched after it
        for (int i = 0; i < nTc; ++i) transportRequest (tc[i].op, tc[i].who);
    }

    // [elements] an engine that plays with a sound of the project (e16_engine.sample_source: ELEMENTS' YOUR SAMPLE): the
    // asked track's sample from its START, mono, whenever the track, its sample or its START changes. UI thread.
    void giveSamples()
    {
        for (int t = 0; t < 16; ++t)
        {
            auto* I = ins[t].inst != nullptr ? e16clap::instrumentOf (ins[t].inst->clapPlugin()) : nullptr;
            if (I == nullptr || ! E16_HAS_SAMPLE (I->description()) || app.project == nullptr) { given[t] = {}; continue; }
            const auto& d = *I->description();
            const int from = d.sample_source (I->engineMemory());
            const TrackInfo* tr = from >= 1 && from <= 16 && from - 1 != t ? &app.project->liveTracks()[from - 1] : nullptr;
            Given g; g.inst = I; g.track = from;
            if (tr != nullptr && tr->used && tr->sample != nullptr && tr->audio.n > 0) { g.sample = tr->sample.get(); g.start = tr->start; }
            if (g == given[t]) continue;
            given[t] = g;
            if (g.sample == nullptr) { d.set_sample (I->engineMemory(), nullptr, 0, 44100.0f); continue; }
            const int at = (int) juce::jlimit ((juce::int64) 0, (juce::int64) tr->audio.n - 1, tr->start), n = juce::jmin (tr->audio.n - at, (int) (tr->sampleRate * d.sample_max_ms / 1000.0));
            std::vector<float> a ((size_t) n), b ((size_t) n);
            tr->audio.read (0, at, n, a.data()); tr->audio.read (1, at, n, b.data());
            for (int i = 0; i < n; ++i) a[(size_t) i] = 0.5f * (a[(size_t) i] + b[(size_t) i]);
            d.set_sample (I->engineMemory(), a.data(), (uint32_t) n, (float) tr->sampleRate);
            logLine ("instrument: track " + juce::String (t + 1) + " " + d.name + " plays with track " + juce::String (from) + "'s sample (" + juce::String (n) + " frames)");
        }
    }

    // [transportctl] clap.transport-control (docs/PLUGINS.md 2d), UI thread. A plug-in's request becomes a press of the
    // PLAY or STOP button through app.pluginTransport (the Shell: the hardware button path, so Link, MIDI clock out, REC,
    // COUNT IN, a page that takes PLAY, ... behave as for the button). start = PLAY (also while playing: stock PLAY
    // restarts from the top, = CLAP "jump back to the start and start"); continue = PLAY only when stopped; stop and
    // pause = STOP; toggle = STOP when playing / counting in / waiting for the downbeat, else PLAY. The same request as
    // the last one acted on, within 100 ms, is ignored (a double send; toggle + toggle counts too).
    static constexpr uint32_t kTcRepeatMs = 100;
    struct TcStats { uint32_t accepted = 0, repeats = 0, noHook = 0; };
    const TcStats& transportStats() const { return tcStats; }
    bool transportRequest (int op, const juce::String& who, uint32_t now = plug::nowMs())
    {
        if (op <= plug::TcNone || op > plug::TcToggle) return false;
        if (op == tcLastOp && (uint32_t) (now - tcLastAt) < kTcRepeatMs) { ++tcStats.repeats; return false; }
        if (! app.pluginTransport) { ++tcStats.noHook; return false; }
        tcLastOp = op; tcLastAt = now;
        const bool running = app.engine.isPlaying() || app.engine.isCountingIn() || app.engine.isWaitingForDownbeat();
        bool play;
        switch (op)
        {
            case plug::TcStart: play = true; break;
            case plug::TcContinue: if (running) { logLine ("plugin " + who + ": transport request_continue (already playing)"); ++tcStats.accepted; return true; }
                                   play = true; break;
            case plug::TcToggle: play = ! running; break;
            default: play = false; break;                               // stop, pause
        }
        ++tcStats.accepted;
        logLine ("plugin " + who + ": transport " + plug::tcOpName (op) + " -> " + (play ? "PLAY" : "STOP"));
        app.pluginTransport (play);
        return true;
    }
    std::function<void()> onCatalog;                                       // the SELECT list re-reads it
    std::function<int()> patternOf;                                        // [instruments] the playing pattern (Shell: seq)
    std::function<void (plug::Instance*)> beforeDown;                     // a page showing it lets go first (PluginPage)

    // [heavy] a plug-in that takes a big part of the unit's time all by itself, so that a crackle is not a riddle (Reverie: 735 of the 1451 us a
    // block has, on the unit 2026-12-24): measured by the import check, or while it played (since the start of the app)
    static constexpr double kHeavyProbe = 300.0, kHeavyLive = 450.0; juce::StringArray heavySeen;
    bool heavy (const Entry& e) const { return ! e.engine && e.ok && (e.blockUs >= kHeavyProbe || heavySeen.contains (e.id)); }
    // [sndfix] a whole sound loaded into a playing INSTRUMENT: out of the engine first (its load may not run beside its render), its notes ended
    template <typename F> void quietly (int t, F&& load)
    {
        auto* in = ins[t].inst.get(); if (in == nullptr) return;
        app.engine.setPlugin (t, nullptr); if (app.haveAudio) { app.engine.waitAudioBlock(); app.engine.waitAudioBlock(); }
        load(); if (auto* I = e16clap::instrumentOf (in->clapPlugin())) I->allNotesOff();
        app.engine.setPlugin (t, in);
    }

    // the 10 s lines (every live instance), "" = none
    juce::StringArray logLines()
    {
        juce::StringArray out;
        double total = 0.0; int n = 0;
        for (int k = 0; k < 2; ++k)
            for (int t = 0; t < 16; ++t)
                if (auto* in = (k ? fxs : ins)[t].inst.get())
                {
                    double avg, mx; uint64_t b;
                    in->takeStats (avg, mx, b);
                    if (avg > kHeavyLive && e16clap::instrumentOf (in->clapPlugin()) == nullptr) heavySeen.addIfNotAlreadyThere (juce::String (in->info().id));   // [heavy]
                    total += avg; ++n;
                    out.add ("plugin " + juce::String (in->info().name) + " track " + juce::String (t + 1) + (k ? " (PLUGIN FX)" : "") + ": avg "
                             + juce::String (avg, 1) + " / max " + juce::String (mx, 1) + " us per block (" + juce::String ((juce::int64) b) + " blocks, out peak "
                             + [&] { const float p = in->takePeak(); return p > 1e-6f ? juce::String (20.0 * std::log10 (p), 1) + " dB" : juce::String ("silent"); }()
                             + (in->hasFailed() ? ", FAILED start_processing" : in->errorCount() ? ", " + juce::String ((juce::int64) in->errorCount()) + " process errors" : juce::String()) + ")");
                    if (auto* I = k ? nullptr : e16clap::instrumentOf (in->clapPlugin()))   // [instsched] an engine's detail
                        out.add ("instrument " + juce::String (in->info().name) + " track " + juce::String (t + 1) + ": " + juce::String (I->takeStatsLine()));
                }
        if (n > 0)
        {
            const double period = audio_period_us();
            out.add ("plugins: " + juce::String (n) + " instance(s), together avg " + juce::String (total, 1) + " us per block = "
                     + juce::String (100.0 * total / period, 1) + " % of the " + juce::String (period, 0) + " us period");
        }
        return out;
    }

private:
    AppContext& app;
    Config cfg;
    struct Given { const void* inst = nullptr; int track = 0; const void* sample = nullptr; juce::int64 start = 0; bool operator== (const Given& o) const { return inst == o.inst && track == o.track && sample == o.sample && start == o.start; } } given[16];   // [elements]
    int sampleTick = 0;
    struct Want { juce::String id, file; bool any() const { return id.isNotEmpty(); } };
    struct Slot
    {
        std::unique_ptr<plug::Instance> inst;
        juce::ValueTree td;                                                // the track it was loaded from (state goes back there)
        juce::String id, path, status, failedKey, want;                    // [sp16conf] want: the file the tree named
        SlotState state = SlotState::None;                                 // [plugintype] set with status
        uint32_t gen = 0;                                                  // [plugintype] +1 per instance up / down
        bool stress = false;
    };
    Slot ins[16], fxs[16];
    int tcLastOp = plug::TcNone;                                          // [transportctl] rate limit
    uint32_t tcLastAt = 0;
    TcStats tcStats;
    struct CacheFile { juce::int64 size = 0, mtime = 0; std::vector<Entry> entries; juce::String error; };
    std::map<juce::String, CacheFile> cache;
    std::set<std::string> blocked;
    mutable std::set<std::string> dupLogged;                               // [sp16conf] duplicates said once
    struct Scanned { juce::String path; juce::int64 size = 0, mtime = 0; plug::ProbeResult res; };
    std::vector<Scanned> scanDone;
    juce::String lookedAt;                                                 // [plugfind] the last line logged
    std::mutex scanMx;
    std::thread scanner;
    std::atomic<bool> scanBusy { false }, scanStop { false };
    struct Stress { Want want; bool fx = false; };
    std::vector<Stress> stress;                                            // per track 0..
    uint32_t stressIns = 0;
    int noteTick = 0, noteStep = 0;
    uint32_t engineGen = 0;                                                // [instruments] +1 when new engines appeared
    int lockPattern = -1;                                                  // [instruments] the pattern the lock tables are for
    bool noteOn = false;

    static double audio_period_us() { return (double) blk::len() * 1e6 / 44100.0; }   // [lowlat] the engine block
    juce::ValueTree trackTree (int t) const
    {
        if (app.project == nullptr) return {};
        return app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t));
    }
    static Want wantOf (const juce::ValueTree& td, const juce::String& pre)
    {
        Want w; w.id = td.getProperty (pre).toString(); w.file = td.getProperty (pre + "File").toString(); return w;
    }
    // [sp16conf] SPEC 2.4: the first file in search order that offers id (the scan cache), none = {}
    juce::File fileById (const juce::String& id) const
    {
        if (id.isEmpty()) return {};
        for (auto& f : files()) if (cached (f) && entryFor (f.getFullPathName(), id) != nullptr) return f;
        return {};
    }
    juce::File findFile (const juce::String& name) const
    {
        if (juce::File::isAbsolutePath (name) && juce::File (name).existsAsFile()) return juce::File (name);
        for (auto* a : { &cfg.folders, &cfg.stray, &cfg.flat })             // [plugfind]
            for (auto& d : *a) if (auto f = juce::File (d).getChildFile (name); f.existsAsFile()) return f;
        return {};
    }
    bool cached (const juce::File& f) const
    {
        auto it = cache.find (f.getFullPathName());
        return it != cache.end() && it->second.size == f.getSize() && it->second.mtime == f.getLastModificationTime().toMilliseconds();
    }
    const Entry* entryFor (const juce::String& path, const juce::String& id) const
    {
        auto it = cache.find (path);
        if (it == cache.end()) return nullptr;
        for (auto& e : it->second.entries) if (e.id == id) return &e;
        return nullptr;
    }

    void follow (Slot& s, const Want& w, const juce::ValueTree& td, int t, bool fx)
    {
        const bool isStress = t < (int) stress.size();
        const bool same = s.inst != nullptr && w.any() && s.id == w.id && (isStress ? s.stress : (s.td == td && ! s.stress))
                          && (s.want == w.file || juce::File (s.path).getFileName() == juce::File (w.file).getFileName());   // [sp16conf] s.want: a 2.4 fallback
        if (same) return;
        if (s.inst != nullptr) down (s, t, fx, ! s.stress && (s.td != td || w.any()));   // a removed plug-in leaves no state
        if (! w.any()) { s.status = ""; s.state = SlotState::None; s.failedKey.clear(); return; }
        const juce::String key = w.file + "\t" + w.id + "\t" + juce::String (app.project != nullptr ? app.project->scene : -1) + "\t" + juce::String ((juce::pointer_sized_int) app.project);
        if (! fx && e16clap::isEnginePath (w.file.toStdString()))           // [instruments] an engine: the registry, no file
        {
            const juce::String ekey = key + "\t" + juce::String (engineGen);
            if (s.failedKey == ekey) return;
            const e16::Engine* eng = e16::Registry::get().find (w.id.toStdString());
            if (eng == nullptr)
            {   // ENGINE MISSING: the track keeps all its data (nothing is written back while no instance runs)
                const auto nm = td.getProperty ("sp16xEngineName").toString();
                s.status = "ENGINE MISSING: " + (nm.isNotEmpty() ? nm : w.id); s.state = SlotState::Missing; s.failedKey = ekey;
                logLine ("instrument: track " + juce::String (t + 1) + ": " + s.status + " (" + w.id + "; folders " + cfg.engineFolders.joinIntoString (", ") + ")");
                return;
            }
            up (s, t, fx, juce::File(), w.id, td, isStress, ekey, eng);
            if (s.inst != nullptr) s.want = w.file;
            return;
        }
        if (s.failedKey == key) return;                                    // tried and failed: not again until something changes
        auto file = findFile (w.file);
        if (const auto byId = fileById (w.id); byId != juce::File()
            && (file == juce::File() || (cached (file) && entryFor (file.getFullPathName(), w.id) == nullptr)))
        {   // [sp16conf] SPEC 2.4: the hinted file is gone or offers another id: the id decides
            logLine ("plugin: track " + juce::String (t + 1) + ": " + w.file + (file == juce::File() ? " not found" : " has no " + w.id) + ", " + w.id + " from " + byId.getFullPathName() + " (SPEC 2.4)");
            file = byId;
        }
        if (file == juce::File())                                            // [driftread] known by its id only (a DriftOS project): not
            for (auto& f : files())                                         // "missing" before every file was looked at once
                if (! cached (f)) { s.status = "SCANNING..."; s.state = SlotState::Scanning; rescan(); return; }
        if (file == juce::File()) { s.status = "FILE MISSING: " + w.file; s.state = SlotState::Missing; s.failedKey = key; logLine ("plugin: track " + juce::String (t + 1) + ": " + s.status); return; }
        if (! cached (file)) { s.status = "SCANNING..."; s.state = SlotState::Scanning; rescan(); return; }  // tick() syncs again when the probe is back
        const Entry* e = entryFor (file.getFullPathName(), w.id);
        if (e == nullptr || ! e->ok)
        {
            s.status = "NOT USABLE: " + (e != nullptr ? e->why : juce::String ("no ") + w.id + " in " + w.file);
            s.state = e != nullptr ? SlotState::NotUsable : SlotState::Missing;   // [plugintype] no such id in the file = not found
            s.failedKey = key; logLine ("plugin: track " + juce::String (t + 1) + ": " + s.status); return;
        }
        const std::string bkey = (file.getFullPathName() + "\t" + w.id).toStdString();
        if (blocked.count (bkey) || blocked.count ((file.getFullPathName() + "\t*").toStdString())) { s.status = "BLOCKED (crashed the app)"; s.state = SlotState::Blocked; s.failedKey = key; logLine ("plugin: track " + juce::String (t + 1) + ": " + w.id + " blocked: it crashed the app last time"); return; }
        up (s, t, fx, file, w.id, td, isStress, key);
        if (s.inst != nullptr) s.want = w.file;
    }

    void up (Slot& s, int t, bool fx, const juce::File& file, const juce::String& id, const juce::ValueTree& td, bool isStress, const juce::String& key,
             const e16::Engine* eng = nullptr)
    {
        const juce::String where = eng != nullptr ? juce::String (eng->path) : file.getFullPathName();
        const juce::File marker (cfg.dataDir + "/sp16app_plugin_loading.txt");
        if (cfg.dataDir.isNotEmpty()) marker.replaceWithText (where + "\t" + id);
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        auto& lib = eng != nullptr ? e16clap::libraryFor (*eng) : plug::openLibrary (file.getFullPathName().toStdString());   // [instruments]
        std::string err, state;
        if (eng != nullptr && ! isStress && td.isValid())                  // [instruments] key = value text, as saved
            state = td.getProperty ("sp16xEngineState").toString().toStdString();
        else if (! isStress && td.isValid())                               // [sp16conf] SPEC 7.4: restored before activate
        {
            juce::MemoryBlock mb;
            const auto b64 = td.getProperty (juce::String (fx ? "sp16xPluginFx" : "sp16xPlugin") + "State").toString();
            if (b64.isNotEmpty() && mb.fromBase64Encoding (b64)) state.assign (static_cast<const char*> (mb.getData()), mb.getSize());
        }
        bool stateOk = false;
        auto in = plug::Instance::create (lib, id.toStdString(), 44100.0, err, plug::kMaxFrames, state.empty() ? nullptr : &state, &stateOk);
        if (in != nullptr && ! state.empty())
            logLine ("plugin: track " + juce::String (t + 1) + ": state " + juce::String ((int) state.size()) + " bytes " + (stateOk ? "loaded" : "NOT loaded (defaults)"));
        if (cfg.dataDir.isNotEmpty()) marker.deleteFile();
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        if (in == nullptr)
        {
            s.status = "LOAD FAILED: " + juce::String (err); s.state = SlotState::Failed; s.failedKey = key;
            logLine ("plugin: track " + juce::String (t + 1) + ": " + id + " " + s.status);
            return;
        }
        logLine ("plugin: track " + juce::String (t + 1) + (fx ? " PLUGIN FX " : " ") + juce::String (in->info().name) + " up in " + juce::String (ms, 0) + " ms"
                 + (isStress ? " (STRESS TEST)" : "") + ": " + juce::String (in->summary()));
        s.inst = std::move (in); s.td = td; s.id = id; s.path = eng != nullptr ? juce::String (e16clap::pathOf (eng->id)) : file.getFullPathName(); s.status = ""; s.state = SlotState::Up; s.failedKey.clear(); s.stress = isStress; ++s.gen;
        s.inst->setBypass (! isStress && td.isValid() && (bool) td.getProperty (fx ? "sp16xPluginFxBypass" : "sp16xPluginBypass", false));   // [sp16conf] before the engine has it
        if (fx) app.engine.setPluginFx (t, s.inst.get()); else app.engine.setPlugin (t, s.inst.get());
    }
    void saveState (Slot& s, bool fx)
    {
        if (s.inst == nullptr || s.stress || ! s.td.isValid()) return;
        if (app.haveAudio) for (int k = 0; k < 4 && s.inst->editsPending(); ++k) app.engine.waitAudioBlock();   // [sp16conf] 7.3
        std::string st;
        const juce::String prop = juce::String (fx ? "sp16xPluginFx" : "sp16xPlugin") + "State";
        if (! fx && e16clap::isEnginePath (s.path.toStdString()))          // [instruments] readable key = value text
        {
            if (s.inst->saveState (st) && ! st.empty() && s.td.getProperty ("sp16xEngineState").toString() != juce::String (st))
                s.td.setProperty ("sp16xEngineState", juce::String (st), nullptr);
            return;
        }
        // [globalkey] a plug-in whose KEY / SCALE GLOBAL KEY drives: its own values back while it saves (the overlay
        // is never saved), then the overlay again (Engine::gkPlugApply)
        const int gt = fx ? -1 : (int) (&s - ins);
        auto* gp = gt >= 0 && gt < 16 && app.engine.gkPlug[gt].applied.load() ? &app.engine.gkPlug[gt] : nullptr;
        bool back = true;
        if (gp != nullptr)
        {   // the restore reaches the plug-in on the audio thread; some apply parameters later on their main thread (a
            // timer), so keep idling it until it reports the user's values (at most ~100 ms)
            gp->hold.store (true);
            back = false;
            for (int k = 0; k < 60 && app.haveAudio && ! back; ++k)
            {
                app.engine.waitAudioBlock();
                s.inst->idle();
                const int kid = gp->keyId.load(), sid = gp->scaleId.load();
                // [keyfix] what the PLUG-IN has, not value() (that is the player's number while it is driven: always equal, and `applied` goes
                // before the block that carries the restore has run: 42 of 200 saves on a loaded unit kept the driven key)
                if (gp->applied.load()) continue;
                app.engine.waitAudioBlock(); s.inst->idle();
                back = (kid < 0 || s.inst->sameValue ((clap_id) kid, s.inst->pluginValue ((clap_id) kid), gp->baseKey.load())) && (sid < 0 || s.inst->sameValue ((clap_id) sid, s.inst->pluginValue ((clap_id) sid), gp->baseScale.load()));
            }
        }
        struct Unhold { Engine::GkPlug* p; ~Unhold() { if (p != nullptr) p->hold.store (false); } } unhold { gp };
        if (! back) { logLine ("plugin: track " + juce::String (gt + 1) + " state not saved now (GLOBAL KEY overlay could not be lifted)"); return; }
        if (s.inst->saveState (st) && ! st.empty())
        {
            const auto b64 = juce::MemoryBlock (st.data(), st.size()).toBase64Encoding();
            if (s.td.getProperty (prop).toString() != b64) s.td.setProperty (prop, b64, nullptr);
        }
    }
    void down (Slot& s, int t, bool fx, bool save)
    {
        if (s.inst == nullptr) return;
        if (save) saveState (s, fx);
        if (beforeDown) beforeDown (s.inst.get());
        s.inst->requestStop();
        if (app.haveAudio) for (int k = 0; k < 6 && ! s.inst->stopAcked(); ++k) app.engine.waitAudioBlock();
        if (fx) app.engine.setPluginFx (t, nullptr); else app.engine.setPlugin (t, nullptr);
        if (app.haveAudio) { app.engine.waitAudioBlock(); app.engine.waitAudioBlock(); }
        logLine ("plugin: track " + juce::String (t + 1) + (fx ? " PLUGIN FX " : " ") + juce::String (s.inst->info().name) + " down");
        s.inst.reset(); s.td = {}; s.id.clear(); s.path.clear(); s.want.clear(); s.stress = false; ++s.gen;
    }

    // the child probe cannot run (the emulator refuses exec: errno 95): list the file in this process instead, on the
    // UI thread, under the crash-guard marker. Returns true when it handled s.
    bool direct (Scanned& s)
    {
        if (s.res.error.rfind ("exec errno", 0) != 0 || ! s.res.items.empty()) return false;
        logLine ("plugin scan: no child probe here (" + juce::String (s.res.error) + "): " + s.path + " is opened in the app (crash guard only)");
        const juce::File marker (cfg.dataDir + "/sp16app_plugin_loading.txt");
        if (cfg.dataDir.isNotEmpty()) marker.replaceWithText (s.path + "\t*");
        auto& L = plug::openLibrary (s.path.toStdString());
        if (cfg.dataDir.isNotEmpty()) marker.deleteFile();
        s.res = {}; s.res.finished = true; s.res.error = L.error;
        for (auto& d : L.descs) { plug::ProbeResult::Item it; it.d = d; it.ok = L.ok(); it.summary = "not probed"; s.res.items.push_back (it); }
        store (s);
        return true;
    }
    void stopScan() { scanStop.store (true); if (scanner.joinable()) scanner.join(); scanStop.store (false); }
    void store (const Scanned& s)
    {
        auto& c = cache[s.path];
        c.size = s.size; c.mtime = s.mtime; c.entries.clear();
        c.error = s.res.error;
        const auto fileName = juce::File (s.path).getFileName();
        for (auto& it : s.res.items)
        {
            Entry e;
            e.path = s.path; e.fileName = fileName; e.id = it.d.id; e.name = it.d.name; e.vendor = it.d.vendor; e.version = it.d.version;
            e.instrument = it.d.instrument; e.effect = it.d.effect; e.ok = it.ok;                       // one plug-in crashing the probe does not spoil the others
            e.why = it.ok ? juce::String() : juce::String (it.why); e.summary = it.summary; e.createMs = it.createMs; e.blockUs = it.blockUs;
            c.entries.push_back (e);
        }
        logLine ("plugin scan: " + s.path + " (" + juce::String (s.res.ms, 0) + " ms)" + (s.res.error.empty() ? juce::String() : ", " + juce::String (s.res.error)));
        for (auto& e : c.entries)
            logLine ("plugin scan:   " + e.name + " [" + e.id + "] " + (e.instrument ? "instrument" : e.effect ? "effect" : "other") + ": "
                     + (e.ok ? "OK, create " + juce::String (e.createMs, 0) + " ms, " + juce::String (e.blockUs, 1) + " us per 64-frame block in the probe; " + e.summary : "NOT USABLE: " + e.why));
    }
    void loadCache()
    {
        if (cfg.dataDir.isEmpty()) return;
        juce::StringArray lines; lines.addLines (juce::File (cfg.dataDir + "/sp16app_plugins.txt").loadFileAsString());
        for (auto& l : lines)
        {
            juce::StringArray f; f.addTokens (l, "\t", "");
            if (f[0] == "F" && f.size() >= 4) { auto& c = cache[f[1]]; c.size = f[2].getLargeIntValue(); c.mtime = f[3].getLargeIntValue(); c.error = f[4]; }
            else if (f[0] == "P" && f.size() >= 13)
            {
                Entry e; e.path = f[1]; e.fileName = juce::File (f[1]).getFileName(); e.id = f[2]; e.name = f[3]; e.vendor = f[4]; e.version = f[5];
                e.instrument = f[6] == "I"; e.effect = f[6] == "E"; e.ok = f[7] == "ok"; e.why = f[8]; e.createMs = f[9].getDoubleValue(); e.blockUs = f[10].getDoubleValue();
                e.summary = f[11];
                cache[f[1]].entries.push_back (e);
            }
        }
        // [abicache] the data folder is shared by the builds (stock softfp, 6.12 hard-float), the float ABI is
        // not: a file one build refused (SPEC 1.3) may be right for this one, and the other way round. Such a line is
        // forgotten, so the file is tried again; every other result stays.
        if (plug::kCheckElf)
            for (auto it = cache.begin(); it != cache.end();)
            {
                std::string why; const bool here = juce::File (it->first).existsAsFile();
                it = here && staleForBuild (it->second.error, plug::elfFileOk (it->first.toStdString(), plug::kHardFloat, why)) ? cache.erase (it) : std::next (it);
            }
    }
public:
    static bool staleForBuild (const juce::String& cachedError, bool headerOkNow) { return cachedError.contains ("refused (SPEC 1.3)") == headerOkNow; }
private:
    void saveCache() const
    {
        if (cfg.dataDir.isEmpty()) return;
        juce::String out;
        for (auto& [path, c] : cache)
        {
            out << "F\t" << path << "\t" << c.size << "\t" << c.mtime << "\t" << c.error.replaceCharacters ("\t\n", "  ") << "\n";
            for (auto& e : c.entries)
                out << "P\t" << path << "\t" << e.id << "\t" << e.name << "\t" << e.vendor << "\t" << e.version << "\t" << (e.instrument ? "I" : e.effect ? "E" : "-")
                    << "\t" << (e.ok ? "ok" : "bad") << "\t" << e.why.replaceCharacters ("\t\n", "  ") << "\t" << e.createMs << "\t" << e.blockUs << "\t"
                    << e.summary.replaceCharacters ("\t\n", "  ") << "\t.\n";
        }
        juce::File (cfg.dataDir + "/sp16app_plugins.txt").replaceWithText (out);
    }
    // the stress file: plug-in lines "<file.clap> <N> [<id>]" (the next N tracks), grouped in phases by "@<seconds>
    // [cores 1|backup|all] [play|stop]" lines (lines before the first @ = phase @0). Each phase replaces the last one
    // at its time (seconds after the first sync); "cores" switches UTILITY AUDIO CORES for this run (not saved).
    void readStress()
    {
        if (cfg.stressFile.isEmpty() || ! juce::File (cfg.stressFile).existsAsFile()) return;
        juce::StringArray lines; lines.addLines (juce::File (cfg.stressFile).loadFileAsString());
        phases.push_back ({});
        for (auto& l : lines)
        {
            juce::StringArray f; f.addTokens (l.trim(), " \t", "\""); f.removeEmptyStrings();
            if (f.isEmpty() || f[0].startsWith ("#")) continue;
            if (f[0].startsWith ("@"))
            {
                Phase ph; ph.at = f[0].substring (1).getDoubleValue();
                for (int k = 1; k < f.size(); ++k)
                {
                    if (f[k] == "cores" && k + 1 < f.size()) { const auto c = f[++k].toLowerCase(); ph.cores = c == "1" ? 0 : c == "backup" ? 1 : c == "all" ? 2 : -1; }
                    else if (f[k] == "play") ph.play = 1;
                    else if (f[k] == "stop") ph.play = 0;
                }
                if (phases.size() == 1 && phases[0].tracks.empty() && phases[0].cores < 0 && phases[0].play < 0) phases[0] = ph; else phases.push_back (ph);
                continue;
            }
            if (f.size() < 2) continue;
            auto& tr = phases.back().tracks;
            const int n = juce::jlimit (0, 16 - (int) tr.size(), f[1].getIntValue());
            for (int k = 0; k < n; ++k) { Stress st; st.want.file = f[0]; st.want.id = f[2]; tr.push_back (st); }
        }
        logLine ("plugin: STRESS TEST file " + cfg.stressFile + ": " + juce::String ((int) phases.size()) + " phase(s)");
    }
    struct Phase { double at = 0.0; int cores = -1, play = -1; std::vector<Stress> tracks; };
    int coresSaved = -1;                                                   // the AUDIO CORES choice before the stress run
    // AUDIO CORES as the UTILITY row does it (the audio side reads the saved settings file); the last phase puts the
    // user's choice back (a run cut short leaves the last phase's choice saved)
    void setCores (int v)
    {
        if (coresSaved < 0) coresSaved = app.settings.audioCoresChoice();
        app.settings.setAudioCoresChoice (v);
        if (! app.settings.saveOurs()) logLine ("plugin: STRESS: settings not saved (AUDIO CORES unchanged)");
        if (app.audioCoresApply) app.audioCoresApply();
    }
    std::vector<Phase> phases;
    int phase = -1;
    double stressT0 = 0.0;
    void stressTick()
    {
        if (phases.empty()) return;
        const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
        if (stressT0 == 0.0) stressT0 = now;
        int want = phase;
        while (want + 1 < (int) phases.size() && now - stressT0 >= phases[(size_t) want + 1].at) ++want;
        if (want == phase) return;
        phase = want;
        auto& ph = phases[(size_t) phase];
        stress = ph.tracks;
        if (ph.cores >= 0) setCores (ph.cores);
        if (phase + 1 == (int) phases.size() && coresSaved >= 0) { setCores (coresSaved); coresSaved = -1; }   // the user's setting back
        if (ph.play >= 0 && app.setPlaying) app.setPlaying (ph.play == 1);
        juce::String d;
        for (size_t t = 0; t < stress.size(); ++t) if (t == 0 || stress[t].want.file != stress[t - 1].want.file) d << " " << stress[t].want.file;
        logLine ("plugin: STRESS phase " + juce::String (phase + 1) + "/" + juce::String ((int) phases.size()) + " at " + juce::String (now - stressT0, 0) + " s: "
                 + juce::String ((int) stress.size()) + " track(s)" + d + ", AUDIO CORES " + MachineSettings::audioCoresName (app.settings.audioCoresChoice())
                 + (ph.play == 1 ? ", PLAY" : ph.play == 0 ? ", STOP" : ""));
        resolveStress();
        sync();
    }
public:
    // stress lines without an id take the file's first plug-in; effects become PLUGIN FX (called again after a scan)
    void resolveStress()
    {
        stressIns = 0;
        for (size_t t = 0; t < stress.size(); ++t)
        {
            auto& s = stress[t];
            const auto f = findFile (s.want.file);
            if (f == juce::File()) continue;
            if (! cached (f)) { rescan(); continue; }
            const auto& es = cache[f.getFullPathName()].entries;
            const Entry* e = nullptr;
            for (auto& x : es) if (s.want.id.isEmpty() ? x.ok : x.id == s.want.id) { e = &x; break; }
            if (e == nullptr) continue;
            s.want.id = e->id; s.want.file = f.getFileName(); s.fx = e->effect && ! e->instrument;
            if (! s.fx) stressIns |= 1u << t;
        }
    }
    bool stressPending() const { for (auto& s : stress) if (s.want.id.isEmpty()) return true; return false; }
};
