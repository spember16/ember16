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
#include "../Features.h"   // [package] app folder
#include <JuceHeader.h>
#include <mutex>
#include <set>
#include <thread>
#include "Probe.h"
#include "../AppContext.h"
#include "../Log.h"
#include "../TrackType.h"

class PluginRack
{
public:
    struct Entry
    {
        juce::String path, fileName, id, name, vendor, version, why, summary;
        bool instrument = false, effect = false, ok = false;
        double createMs = 0.0, blockUs = 0.0;
    };
    // where to look, the probe executable ("" = no probe: load directly), the data dir ("" = nothing persisted)
    struct Config { juce::StringArray folders; juce::String probeExe, dataDir, stressFile; };
    static Config unitConfig()
    {
        Config c;
        c.folders.add ("/media/usb1/sda1/Plugins");
        c.folders.add ("/media/usb1/sda1/PIONEER DJ SAMPLER/Plugins");
        if (const auto d = feat::appDir(); d != juce::File()) c.folders.add (d.getChildFile ("Plugins").getFullPathName());   // [package] survives an internal install
        c.probeExe = plug::selfExe();
        c.dataDir = "/root/data";
        c.stressFile = "/media/usb1/sda1/sp16_plugin_stress";
        return c;
    }

    explicit PluginRack (AppContext& a, Config c = unitConfig()) : app (a), cfg (std::move (c))
    {
        plug::mainThread() = pthread_self();
        plug::logHook() = [] (const char* s) { logLine (s); };
        loadCache();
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
        if (cfg.dataDir.isNotEmpty())                                      // noexec on the stick would stop every dlopen
        {
            logLine ("plugin: probe executable " + cfg.probeExe);
            juce::StringArray m; m.addLines (juce::File ("/proc/mounts").loadFileAsString());
            for (auto& l : m) if (l.contains ("/media/usb1")) logLine ("plugin: stick mount: " + l + (l.contains ("noexec") ? "  <- noexec: plug-ins cannot load" : ""));
        }
    }
    ~PluginRack()
    {
        beforeDown = nullptr;
        stopScan();
        for (int t = 0; t < 16; ++t) { down (ins[t], t, false, false); down (fxs[t], t, true, false); }
    }

    // ---- catalog ---------------------------------------------------------------------------------------------------
    juce::Array<juce::File> files() const
    {
        juce::Array<juce::File> out;
        for (auto& d : cfg.folders)
            for (const auto& e : juce::RangedDirectoryIterator (juce::File (d), false, "*.clap", juce::File::findFiles))
                if (! e.getFile().getFileName().startsWith ("._")) out.add (e.getFile());
        return out;
    }
    // start probing every file not in the cache (background); true when there is work
    bool rescan()
    {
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
    std::vector<Entry> catalog() const
    {
        std::vector<Entry> v;
        for (auto& f : files())
            if (auto it = cache.find (f.getFullPathName()); it != cache.end() && it->second.size == f.getSize())
                for (auto& e : it->second.entries) v.push_back (e);
        std::sort (v.begin(), v.end(), [] (const Entry& a, const Entry& b) { return a.name.compareIgnoreCase (b.name) < 0; });
        return v;
    }

    // ---- choosing (UI pages) ---------------------------------------------------------------------------------------
    // the PLUGIN track t plays e (an effect on a PLUGIN track gets LINE IN); asFx: e is the track's PLUGIN FX instead
    void choose (int t, const Entry& e, bool asFx)
    {
        auto td = trackTree (t);
        if (! td.isValid()) return;
        const juce::String pre = asFx ? "sp16xPluginFx" : "sp16xPlugin";
        if (! asFx && ttype::of (td) != ttype::Plugin) ttype::write (td, ttype::Plugin);
        down (asFx ? fxs[t] : ins[t], t, asFx, false);                   // a new pick starts from its defaults
        td.setProperty (pre, e.id, nullptr);
        td.setProperty (pre + "File", e.fileName, nullptr);
        td.setProperty (pre + "Name", e.name, nullptr);
        td.removeProperty (pre + "State", nullptr);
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
        td.setProperty ("sp16xPlugin", juce::String(), nullptr);
        for (const char* k : { "sp16xPluginFile", "sp16xPluginName", "sp16xPluginState" }) td.removeProperty (k, nullptr);
        ins[t].status = ""; ins[t].state = SlotState::None; ins[t].failedKey.clear();
        logLine ("plugin: track " + juce::String (t + 1) + " PLUGIN NONE");
        sync();
    }
    void clearFx (int t)
    {
        auto td = trackTree (t);
        down (fxs[t], t, true, false);
        for (const char* k : { "sp16xPluginFx", "sp16xPluginFxFile", "sp16xPluginFxName", "sp16xPluginFxState" }) td.removeProperty (k, nullptr);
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
                wf = wantOf (td, "sp16xPluginFx");
            }
            follow (ins[t], wi, td, t, false);
            follow (fxs[t], wf, td, t, true);
        }
        app.engine.setPluginTracks (treeMask | stressIns);
    }
    // SAVE: every live instance's state into its track
    void saveAll()
    {
        for (int t = 0; t < 16; ++t) { saveState (ins[t], false); saveState (fxs[t], true); }
    }

    // every 5 ms (Shell::timerCallback)
    void tick()
    {
        bool got = false;
        {
            std::lock_guard<std::mutex> g (scanMx);
            for (auto& s : scanDone) { if (! direct (s)) store (s); got = true; }
            scanDone.clear();
        }
        if (got) { saveCache(); if (stressPending()) resolveStress(); sync(); if (onCatalog) onCatalog(); }
        for (auto* s : { ins, fxs })
            for (int t = 0; t < 16; ++t) if (s[t].inst) s[t].inst->idle();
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
    }
    std::function<void()> onCatalog;                                       // the SELECT list re-reads it
    std::function<void (plug::Instance*)> beforeDown;                     // a page showing it lets go first (PluginPage)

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
                    total += avg; ++n;
                    out.add ("plugin " + juce::String (in->info().name) + " track " + juce::String (t + 1) + (k ? " (PLUGIN FX)" : "") + ": avg "
                             + juce::String (avg, 1) + " / max " + juce::String (mx, 1) + " us per block (" + juce::String ((juce::int64) b) + " blocks, out peak "
                             + [&] { const float p = in->takePeak(); return p > 1e-6f ? juce::String (20.0 * std::log10 (p), 1) + " dB" : juce::String ("silent"); }()
                             + (in->hasFailed() ? ", FAILED start_processing" : in->errorCount() ? ", " + juce::String ((juce::int64) in->errorCount()) + " process errors" : juce::String()) + ")");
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
    struct Want { juce::String id, file; bool any() const { return id.isNotEmpty(); } };
    struct Slot
    {
        std::unique_ptr<plug::Instance> inst;
        juce::ValueTree td;                                                // the track it was loaded from (state goes back there)
        juce::String id, path, status, failedKey;
        SlotState state = SlotState::None;                                 // [plugintype] set with status
        uint32_t gen = 0;                                                  // [plugintype] +1 per instance up / down
        bool stress = false;
    };
    Slot ins[16], fxs[16];
    struct CacheFile { juce::int64 size = 0, mtime = 0; std::vector<Entry> entries; juce::String error; };
    std::map<juce::String, CacheFile> cache;
    std::set<std::string> blocked;
    struct Scanned { juce::String path; juce::int64 size = 0, mtime = 0; plug::ProbeResult res; };
    std::vector<Scanned> scanDone;
    std::mutex scanMx;
    std::thread scanner;
    std::atomic<bool> scanBusy { false }, scanStop { false };
    struct Stress { Want want; bool fx = false; };
    std::vector<Stress> stress;                                            // per track 0..
    uint32_t stressIns = 0;
    int noteTick = 0, noteStep = 0;
    bool noteOn = false;

    static double audio_period_us() { return 64.0 * 1e6 / 44100.0; }
    juce::ValueTree trackTree (int t) const
    {
        if (app.project == nullptr) return {};
        return app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t));
    }
    static Want wantOf (const juce::ValueTree& td, const juce::String& pre)
    {
        Want w; w.id = td.getProperty (pre).toString(); w.file = td.getProperty (pre + "File").toString(); return w;
    }
    juce::File findFile (const juce::String& name) const
    {
        if (juce::File::isAbsolutePath (name) && juce::File (name).existsAsFile()) return juce::File (name);
        for (auto& d : cfg.folders) if (auto f = juce::File (d).getChildFile (name); f.existsAsFile()) return f;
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
                          && juce::File (s.path).getFileName() == juce::File (w.file).getFileName();
        if (same) return;
        if (s.inst != nullptr) down (s, t, fx, ! s.stress && (s.td != td || w.any()));   // a removed plug-in leaves no state
        if (! w.any()) { s.status = ""; s.state = SlotState::None; s.failedKey.clear(); return; }
        const juce::String key = w.file + "\t" + w.id + "\t" + juce::String (app.project != nullptr ? app.project->scene : -1) + "\t" + juce::String ((juce::pointer_sized_int) app.project);
        if (s.failedKey == key) return;                                    // tried and failed: not again until something changes
        const auto file = findFile (w.file);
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
    }

    void up (Slot& s, int t, bool fx, const juce::File& file, const juce::String& id, const juce::ValueTree& td, bool isStress, const juce::String& key)
    {
        const juce::File marker (cfg.dataDir + "/sp16app_plugin_loading.txt");
        if (cfg.dataDir.isNotEmpty()) marker.replaceWithText (file.getFullPathName() + "\t" + id);
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        auto& lib = plug::openLibrary (file.getFullPathName().toStdString());
        std::string err;
        auto in = plug::Instance::create (lib, id.toStdString(), 44100.0, err);
        if (in != nullptr && ! isStress && td.isValid())
        {
            juce::MemoryBlock mb;
            const auto b64 = td.getProperty (juce::String (fx ? "sp16xPluginFx" : "sp16xPlugin") + "State").toString();
            if (b64.isNotEmpty() && mb.fromBase64Encoding (b64))
            {
                const bool ok = in->loadState (std::string (static_cast<const char*> (mb.getData()), mb.getSize()));
                logLine ("plugin: track " + juce::String (t + 1) + ": state " + juce::String ((int) mb.getSize()) + " bytes " + (ok ? "loaded" : "NOT loaded (defaults)"));
            }
        }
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
        s.inst = std::move (in); s.td = td; s.id = id; s.path = file.getFullPathName(); s.status = ""; s.state = SlotState::Up; s.failedKey.clear(); s.stress = isStress; ++s.gen;
        if (fx) app.engine.setPluginFx (t, s.inst.get()); else app.engine.setPlugin (t, s.inst.get());
    }
    void saveState (Slot& s, bool fx)
    {
        if (s.inst == nullptr || s.stress || ! s.td.isValid()) return;
        std::string st;
        const juce::String prop = juce::String (fx ? "sp16xPluginFx" : "sp16xPlugin") + "State";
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
        s.inst.reset(); s.td = {}; s.id.clear(); s.path.clear(); s.stress = false; ++s.gen;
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
    }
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
