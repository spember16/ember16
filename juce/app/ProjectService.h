// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [project] Owns the loaded project and does the slow work off the UI thread: open (decode every sample of every
// scene), save (serialise on the UI thread, compress + write + verify in the background), delete, sample assign.
// One background job at a time; results come back on the UI thread (MessageManager::callAsync).
//
// Swapping what the engine plays (a new project, a track's new sample) follows one protocol: hold the tracks
// (Engine::holdAll / holdTrack: they neither start nor mix), wait two audio blocks, change, release, wait two blocks,
// then free the old data. The audio thread never sees a half-changed track and never reads freed memory.
#pragma once
#include <JuceHeader.h>
#include <functional>
#include <memory>
#include <set>
#include <map>
#include "Project.h"
#include "Engine.h"
#include "Log.h"
#include "DriveCheck.h"                                            // [drivesafety] full, locked or gone
#include "SceneLoader.h"                                           // [ondemand]
#include "BlankProject.h"                                          // [bugfix] the blank project at start

class ProjectService final : private juce::Thread
{
public:
    using Done = std::function<void (bool ok, const juce::String& message)>;

    ProjectService (Engine& e, juce::AudioFormatManager& f) : juce::Thread ("sp16 project io"), engine (e), formats (f)
    {
        loader.onLoaded = [this] (int s) { joinScene (s); };       // [ondemand]
    }
    ~ProjectService() override { stopThread (10000); }

    ProjectInfo* get() const { return current.get(); }
    bool busy() const { return isThreadRunning(); }

    // Called after the engine got a different project (the app updates the header, HOME tiles, tempo).
    std::function<void()> onProjectChanged;
    // A track's sample changed (BROWSE assign / UNLOAD): HOME tiles only, tempo and position untouched.
    std::function<void()> onTracksChanged;
    // [merge] a scene change brought another BPM (the scene's own, or the project's when the scene has none)
    std::function<void (double)> onSceneTempo;
    // Called on the UI thread just before SAVE serialises the tree: the sequencer flushes its step edits into it
    // (wire to app.seq->flushToTree() at merge).
    std::function<void()> beforeSave;
    // Stop playback (the shell's transport), before a project is swapped.
    std::function<void()> stopTransport;

    // Synchronous first load at start (before the audio renderer runs).
    // [powerdown] `as`: a resume copy loaded under its original's name / path (File() = a new, never saved project)
    bool loadAtStart (const juce::File& f, const juce::File* as = nullptr)
    {
        auto p = std::make_unique<ProjectInfo>();
        if (! prj::load (f, *p, formats, onDemandNext)) return false;   // [ondemand]
        if (as != nullptr) p->file = *as;                               // [powerdown]
        current = std::move (p);
        engine.setProject (current.get());
        if (as == nullptr) prj::rememberProject (f);
        else if (*as != juce::File()) prj::rememberProject (*as);       // [powerdown]
        startLoader();                                                  // [ondemand]
        return true;
    }

    // [bugfix] no playable project at start: stock's blank project (BlankProject.h) in memory, unsaved and nameless
    // (file = none: SAVE asks for a name, like CREATE NEW's; nothing remembered as the last project). Without it the
    // pages ran with app.project == nullptr (a PLAYBACK / AMP ENVELOPE full page crashed, external report P1-1).
    bool loadBlankAtStart()
    {
        auto p = std::make_unique<ProjectInfo>();
        if (! prj::loadTree (blank::project ({}), {}, *p, formats, false)) return false;
        p->file = juce::File();
        current = std::move (p);
        engine.setProject (current.get());
        startLoader();
        return true;
    }

    // OPEN: stop, load in the background, swap. `done` on the UI thread.
    void open (const juce::File& f, Done done)
    {
        const bool od = onDemandNext;                                   // [ondemand]
        if (! run ([this, f, done, od]
        {
            auto p = std::make_shared<std::unique_ptr<ProjectInfo>> (std::make_unique<ProjectInfo>());
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            const bool ok = prj::load (f, **p, formats, od);
            const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
            juce::MessageManager::callAsync ([this, f, p, ok, ms, done]
            {
                if (! ok) { logLine ("open " + f.getFileName() + ": not a readable project"); done (false, "This project cannot be loaded."); return; }
                const int missing = (*p)->missingSamples, decoded = (int) (*p)->samples.size();
                adopt (std::move (*p));
                prj::rememberProject (f);
                logLine ("open " + f.getFileName() + ": " + juce::String (decoded) + " samples decoded, "
                         + juce::String (missing) + " missing, " + juce::String (ms, 0) + " ms");
                done (true, {});
            });
        })) done (false, "busy, try again");
    }

    // [pretest] "modified since opened / saved" for the quit prompt: a hash of the serialised tree (after the
    // sequencer / song flush, as SAVE does) against the one taken when the project came in (markClean, Main.cpp
    // projectChanged) or was last written. UI thread. A false "modified" only asks once too often; it never drops work.
    void markClean() { cleanHash = current != nullptr ? hashOf (prj::serialise (current->tree)) : 0; }
    void markUnsaved() { cleanHash = 0; }                                // [powerdown] a restored resume copy
    bool isModified()
    {
        if (current == nullptr) return false;
        if (beforeSave) beforeSave();
        return hashOf (prj::serialise (current->tree)) != cleanHash;
    }
    static juce::uint64 hashOf (const juce::MemoryBlock& m)
    {
        juce::uint64 h = 1469598103934665603ull;                                 // FNV-1a 64
        auto* d = static_cast<const juce::uint8*> (m.getData());
        for (size_t i = 0; i < m.getSize(); ++i) { h ^= d[i]; h *= 1099511628211ull; }
        return h;
    }
    juce::uint64 cleanHash = 0;

    // SAVE / SAVE AS: the tree as it is now, written safely to `dest` (see Project.h writeFile).
    void save (const juce::File& dest, Done done)
    {
        if (current == nullptr) { done (false, "no project"); return; }
        if (busy()) { done (false, "busy, try again"); return; }
        if (beforeSave) beforeSave();
        auto payload = std::make_shared<juce::MemoryBlock> (prj::serialise (current->tree));   // UI thread: the tree's
        const auto savedHash = hashOf (*payload);                                // [pretest] clean once written
        auto trailer = std::make_shared<juce::MemoryBlock> (current->trailer);
        if (! run ([this, dest, payload, trailer, done, savedHash]
        {
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            const auto err = prj::writeFile (dest, *payload, *trailer);
            const auto why = err.isEmpty() ? drivecheck::State::ok : drivecheck::look (dest.getParentDirectory().getFullPathName().toStdString());   // [drivesafety]
            if (err.isEmpty()) { writeSidecar (dest, *payload); prj::settleDrive (dest); }                 // [integrate] stock re-save safety
            const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
            juce::MessageManager::callAsync ([this, dest, err, why, ms, done, savedHash]
            {
                if (err.isNotEmpty()) { logLine ("save " + dest.getFullPathName() + " FAILED: " + err + ", the drive: " + drivecheck::name (why)); done (false, drivecheck::message (why, "CANNOT SAVE PROJECT FILE")); return; }
                if (current != nullptr) current->file = dest;
                cleanHash = savedHash;                                           // [pretest]
                prj::rememberProject (dest);
                std::thread ([dest] { prj::settleDrive (dest); }).detach();      // [drivesafety] what follows the save, too
                logLine ("saved " + dest.getFullPathName() + " (" + juce::String (ms, 0) + " ms)");
                done (true, {});
            });
        })) done (false, "busy, try again");
    }

    // [integrate] STOCK RE-SAVE SAFETY (Resave.h): our extras + a fingerprint of the stock part next to the project;
    // no extras = no sidecar (a stale one goes). Background job, after the project itself was written.
    static void writeSidecar (const juce::File& dest, const juce::MemoryBlock& payload)
    {
        const auto t = juce::ValueTree::readFromData (payload.getData(), payload.getSize());   // the disk form
        const auto sc = resave::build (t);
        const auto f = resave::sidecarOf (dest);
        if (f.existsAsFile() && ! resave::isOurs (prj::readTree (f)))                    // [sharedstd]
        { logLine ("save: " + f.getFileName() + " belongs to another app: left as it is (our extras stay inline only)"); return; }
        if (! sc.isValid()) { if (f.existsAsFile()) { f.deleteFile(); logLine ("save: no extras, stale " + f.getFileName() + " removed"); } return; }
        juce::MemoryOutputStream o; sc.writeToStream (o);
        const auto err = prj::writeFile (f, o.getMemoryBlock(), {});
        logLine ("save: " + f.getFileName() + (err.isEmpty() ? " (" + juce::String (sc.getChildWithName ("Ex").getNumChildren()) + " extras)" : " FAILED: " + err));
    }

    // [files] FILES / BROWSE renamed or moved samples (old url -> new url, a folder's url = its prefix): the open
    // project follows: tree (every scene, banks B-D), each scene's track url / file, the decoded-sample cache keys.
    // UI thread (tree, scenes and p->samples are UI-thread data; voices hold the decoded data, not the paths).
    int retarget (const std::map<juce::String, juce::String>& map)
    {
        if (current == nullptr || map.empty()) return 0;
        int n = 0;
        std::function<void (juce::ValueTree)> walk = [&] (juce::ValueTree t)
        {
            if (const auto u = t.getProperty ("audioSourceUrl").toString(); u.isNotEmpty())
                for (auto& [a, b] : map)
                    if (u == a || u.startsWith (a + "/")) { t.setProperty ("audioSourceUrl", b + u.substring (a.length()), nullptr); ++n; break; }
            for (auto c : t) walk (c);
        };
        walk (current->tree);
        auto moved = [&] (const juce::String& u) -> juce::String
        {
            for (auto& [a, b] : map) if (u == a || u.startsWith (a + "/")) return b + u.substring (a.length());
            return {};
        };
        for (auto& sc : current->scenes)
            for (auto& tr : sc.tracks)
                if (const auto nu = moved (tr.url); nu.isNotEmpty()) { tr.url = nu; tr.file = prj::resolve (nu); }
        for (auto& tr : current->tracks)                                   // [bugfix] the live tracks too (keepSet / joinScene)
            if (const auto nu = moved (tr.url); nu.isNotEmpty()) { tr.url = nu; tr.file = prj::resolve (nu); }
        std::map<juce::String, std::shared_ptr<SampleData>> keyed;
        for (auto& kv : current->samples)
        {
            const auto u = prj::toUrl (juce::File (kv.first)), nu = moved (u);
            keyed[nu.isNotEmpty() ? prj::resolve (nu).getFullPathName() : kv.first] = kv.second;
        }
        current->samples.swap (keyed);
        if (n > 0) logLine ("files: open project follows " + juce::String (n) + " sample path(s)");
        return n;
    }
    // [files] the sample urls the open project names (unsaved edits included)
    std::set<juce::String> urls() const
    {
        std::set<juce::String> out;
        std::function<void (const juce::ValueTree&)> walk = [&] (const juce::ValueTree& t)
        {
            if (const auto u = t.getProperty ("audioSourceUrl").toString(); u.isNotEmpty()) out.insert (u);
            for (auto c : t) walk (c);
        };
        if (current != nullptr) walk (current->tree);
        return out;
    }
    // [files] a project file was renamed / moved: the open one keeps its new name
    void fileMoved (const juce::File& from, const juce::File& to)
    {
        if (current != nullptr && current->file == from) { current->file = to; prj::rememberProject (to); }
    }

    // DELETE: the file only (its samples stay, like stock's deleteProject UNVERIFIED for samples).
    bool remove (const juce::File& f)
    {
        const bool ok = f.deleteFile();
        if (const auto sc = resave::sidecarOf (f); ok && sc.existsAsFile() && resave::isOurs (prj::readTree (sc))) sc.deleteFile();   // [integrate] [sharedstd] ours only
        logLine ("delete " + f.getFullPathName() + (ok ? "" : " FAILED"));
        if (ok && current != nullptr && current->file == f) current->file = juce::File();   // now unsaved
        if (ok && prj::lastProject() == f.getFullPathName()) prj::lastProjectRecord().deleteFile();
        return ok;
    }

    // BROWSE: put `sample` on track t of the current scene: tree first (stock path form, region = whole sample:
    // startSample 0, loopStartSample 0, lengthSample = its length; UNVERIFIED which other PlaybackData fields stock
    // resets), then decode in the background and swap the track's audio under a hold.
    // [pads] SAMPLE LIMIT: the sample's length in seconds at its own rate, from its header (-1 = unreadable)
    double sampleLength (const juce::File& f)
    {
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
        if (r != nullptr) prj::realLength (*r, f, formats, (juce::int64) ((prj::sampleLimitSec() + 0.1) * r->sampleRate));   // [integrate] MP3: decoded
        return r != nullptr ? prj::sampleSeconds (*r) : -1.0;
    }

    void assign (int t, const juce::File& sample, Done done)
    {
        if (current == nullptr) { done (false, "no project"); return; }
        const auto url = prj::toUrl (sample);
        if (url.isEmpty()) { done (false, "not in a Samples folder"); return; }
        auto* p = current.get();
        const bool mt = p->tracks[t].stretch == "MT";
        if (! run ([this, p, t, sample, url, mt, done]
        {
            auto scratch = std::make_unique<ProjectInfo>();          // private cache: decode off the UI thread
            auto s = prj::loadSample (*scratch, sample, mt, formats);
            juce::MessageManager::callAsync ([this, p, t, sample, url, s, done]
            {
                if (current.get() != p) { done (false, "project changed"); return; }
                if (s == nullptr) { logLine ("assign: cannot read " + sample.getFullPathName()); done (false, "cannot read sample"); return; }
                auto td = p->tree.getChildWithName ("SceneData" + juce::String (p->scene)).getChildWithName ("TrackData" + juce::String (t));
                auto pb = td.getChildWithName ("PlaybackData");
                if (! pb.isValid()) { done (false, "track has no PlaybackData"); return; }
                pb.setProperty ("audioSourceUrl", url, nullptr);
                pb.setProperty ("startSample", 0, nullptr);
                pb.setProperty ("loopStartSample", 0, nullptr);
                pb.setProperty ("lengthSample", s->audio.getNumSamples(), nullptr);
                p->samples[sample.getFullPathName()] = s;
                swapTrack (t, td);
                logLine ("assign track " + juce::String (t + 1) + ": " + url);
                done (true, {});
            });
        })) done (false, "busy, try again");
    }

    // [sampling] put an already decoded sample (a recording) on track t of the current scene, without reading a file:
    // the tree gets `url` (stock path form) and the whole sample as the region (+ bLoop when loop >= 0), the sample goes
    // into the project's cache under `file` (so fillTrack finds it even before the file exists: an unsaved LIVE
    // SAMPLING take, as stock binds its take to Int0:Lrc/<name>.wav), then the track is re-read under a hold. UI thread.
    bool assignData (int t, const juce::File& file, const juce::String& url, std::shared_ptr<SampleData> s, int loop = -1,
                     const char* stretch = nullptr, const juce::int64* region = nullptr)   // [sampleedit] region: start, loop start, length
    {
        auto* p = current.get();
        if (p == nullptr || s == nullptr || t < 0 || t >= 16) return false;
        auto td = trackNode (*p, t);
        auto pb = td.getChildWithName ("PlaybackData");
        if (! pb.isValid()) return false;
        if (stretch != nullptr) pb.setProperty ("stretchMode", juce::String (stretch), nullptr);
        if ((stretch != nullptr ? juce::String (stretch) : p->tracks[t].stretch) == "MT" && ! s->bands)   // M.TMP: two-band split
        {
            prj::makeLowBand (s->audio, s->lowBand, s->sampleRate);                // [pcm] low band only
            s->hits = findOnsets (s->audio, s->audio.getNumSamples(), s->sampleRate);
            s->bands = true;
        }
        const auto old = p->tracks[t].file.getFullPathName();
        p->samples[file.getFullPathName()] = s;
        pb.setProperty ("audioSourceUrl", url, nullptr);
        pb.setProperty ("startSample", region != nullptr ? (int) region[0] : 0, nullptr);                     // [sampleedit]
        pb.setProperty ("loopStartSample", region != nullptr ? (int) region[1] : 0, nullptr);
        pb.setProperty ("lengthSample", region != nullptr ? (int) region[2] : s->audio.getNumSamples(), nullptr);
        if (loop >= 0) pb.setProperty ("bLoop", loop != 0, nullptr);
        swapTrack (t, td);
        dropTake (old);
        logLine ("assign track " + juce::String (t + 1) + ": " + url + " (recorded, " + juce::String (s->audio.getNumSamples()) + " frames)");
        return true;
    }
    // [sampling] an unsaved LIVE SAMPLING take (cached under .../LiveRec/) no track of any scene uses any more leaves the
    // cache (else every replaced take keeps up to 11 MB). The tracks' own shared_ptrs keep a playing one alive.
    void dropTake (const juce::String& path)
    {
        auto* p = current.get();
        if (p == nullptr || ! path.contains ("/LiveRec/")) return;
        for (int sc = 0; sc < p->numScenes; ++sc)                      // [songx] all banks
            for (int t = 0; t < 16; ++t)
                if (p->scenes[sc].tracks[t].file.getFullPathName() == path) return;
        for (int t = 0; t < 16; ++t) if (p->tracks[t].file.getFullPathName() == path) return;
        p->samples.erase (path);
    }

    // [merge] M.TMP chosen at run time (HOME TIME STRETCH): the track's sample needs its two-band split (made at load
    // only for M.TMP tracks). Split on the io thread, then re-read the track under a short hold; until then the voice
    // plays as OFF. Call after the tree says stretchMode "MT". UI thread; the re-read always comes later (callAsync).
    void splitTrack (int t)
    {
        auto* p = current.get();
        if (p == nullptr || t < 0 || t >= 16) return;
        auto s = p->tracks[t].sample;
        if (s == nullptr || p->tracks[t].lowBand.getNumSamples() == p->tracks[t].audio.getNumSamples()) return;   // has them
        // swapTrack rebuilds the HOME page (onTracksChanged): never from inside the caller's own call
        auto later = [this, p, t] { juce::MessageManager::callAsync ([this, p, t] { if (current.get() == p) swapTrack (t, trackNode (*p, t)); }); };
        if (s->bands) { later(); return; }
        if (! run ([this, p, t, s]
        {
            const int n = s->audio.getNumSamples();
            auto lo = std::make_shared<pcm::Buf>();                                 // [pcm] low band only
            prj::makeLowBand (s->audio, *lo, s->sampleRate);
            auto hits = std::make_shared<std::vector<double>> (findOnsets (s->audio, n, s->sampleRate));
            juce::MessageManager::callAsync ([this, p, t, s, lo, hits]
            {
                if (current.get() != p) return;
                if (! s->bands)                          // nothing refers to these buffers before bands is set
                {
                    s->lowBand = std::move (*lo); s->hits = std::move (*hits); s->bands = true;   // [pcm]
                }
                swapTrack (t, trackNode (*p, t));
                logLine ("M.TMP: track " + juce::String (t + 1) + " band split done: + " + juce::String ((double) s->lowBand.bytes() / 1048576.0, 1)
                         + " MB low band (sample " + juce::String ((double) s->audio.bytes() / 1048576.0, 1) + " MB"
                         + (s->sampleRate > 0 && prj::isLongSample (s->audio.getNumSamples() / s->sampleRate) ? ", [64] over 32 s" : "") + ")");   // [pcm]
            });
        }))
            later();                                     // io thread busy: fillTrack splits it then (UI thread)
    }

    // UNLOAD: the track keeps its settings but has no sample (UNVERIFIED: which fields stock clears).
    void unload (int t)
    {
        if (current == nullptr) return;
        auto* p = current.get();
        auto td = p->tree.getChildWithName ("SceneData" + juce::String (p->scene)).getChildWithName ("TrackData" + juce::String (t));
        auto pb = td.getChildWithName ("PlaybackData");
        if (! pb.isValid()) return;
        pb.setProperty ("audioSourceUrl", juce::String(), nullptr);
        pb.setProperty ("startSample", 0, nullptr);
        pb.setProperty ("loopStartSample", 0, nullptr);
        pb.setProperty ("lengthSample", 0, nullptr);
        const auto old = p->tracks[t].file.getFullPathName();          // [sampling]
        swapTrack (t, td);
        dropTake (old);                                                // [sampling]
        logLine ("unload track " + juce::String (t + 1));
    }

    // Replace the whole project (CREATE NEW from a template, or a fresh open). UI thread.
    void adopt (std::unique_ptr<ProjectInfo> np)
    {
        if (stopTransport) stopTransport();
        engine.stopPreview();
        loader.attach (nullptr);                                 // [ondemand] drop the old project's loads
        engine.holdAll (true);
        engine.waitAudioBlock(); engine.waitAudioBlock();
        engine.setProject (np.get());                            // [voice] posts every track's new voice snapshot
        engine.waitAudioBlock();                                 // [merge] the audio thread has taken them before release
        auto old = std::move (current);
        current = std::move (np);
        engine.holdAll (false);
        engine.waitAudioBlock(); engine.waitAudioBlock();
        handScene = -1; handMask = 0; for (auto& tr : handTracks) tr = TrackInfo();   // [scenecut] the old project's
        old.reset();
        startLoader();                                           // [ondemand]
        if (onProjectChanged) onProjectChanged();
    }

    // [scenecut] scene s's tracks become the engine's snapshot. Only the tracks whose voices cannot carry over
    // (vtree::cutMask: another sample, engine, TIME STRETCH, direction or trigger mode) are held and stopped; the others
    // keep playing and take the new settings as a knob edit does (stock 1.60 plays a scene change through; this used to
    // hold all 16 tracks, which cut every sound at each scene change: tester report 2026-12-07). Returns the cut mask.
    // Tracks the audio thread already gave their new settings at the hand-over frame (decorate, SceneHandover) are
    // neither held nor re-read: they take the very TrackInfo the hand-over was built from (same sample objects).
    uint32_t takeScene (ProjectInfo& p, int s)
    {
        TrackInfo next[16];
        prj::readSceneTracks (p, s, next, formats);
        uint32_t handed = engine.takeHandedOver (s);
        if (handed != 0 && (handScene != s || (handed & ~handMask) != 0))
        {   // (another scene's copies: never seen; safe fallback = hold those tracks like any changed track)
            logLine ("scene " + juce::String (s + 1) + ": hand-over copies missing, tracks held");
            handed = 0;
        }
        for (int t = 0; t < 16; ++t) if (handed >> t & 1u) next[t] = handTracks[t];
        const uint32_t cut = vtree::cutMask (p, s, next) & ~handed;
        if (cut != 0)
        {
            for (int t = 0; t < 16; ++t) if (cut >> t & 1u) engine.holdTrack (t, true);
            engine.waitAudioBlock(); engine.waitAudioBlock();        // their voices are stopped before the buffers go
        }
        prj::adoptScene (p, s, p.pattern, next);
        for (int t = 0; t < 16; ++t) engine.trackChanged (t);    // [merge] voices read the new scene's tracks
        engine.releaseHandGuards();                              // (after the posts: the new scene's snapshots apply)
        if (cut != 0)
        {
            engine.waitAudioBlock();                             // taken by the audio thread before the release
            for (int t = 0; t < 16; ++t) if (cut >> t & 1u) engine.holdTrack (t, false);
        }
        if (handScene == s) { handScene = -1; handMask = 0; for (auto& tr : handTracks) tr = TrackInfo(); }
        logLine ("scene " + juce::String (s + 1) + ": " + (cut == 0 && handed == 0 ? juce::String ("every track plays through")
                 : juce::String (juce::countNumberOfBits (handed)) + " track(s) changed sample on the beat, "
                   + juce::String (juce::countNumberOfBits (cut)) + " held, the rest play through"));
        lastCut = cut; lastHanded = handed;
        return cut;
    }
    uint32_t lastCut = 0, lastHanded = 0;                        // [scenecut] the last scene change (tests)

    // [scenecut] Sequencer::queueSnap: a pattern of another scene is queued. While playing, the tracks whose sample
    // changes (vtree::cutMask; SAMPLE engine on both sides - GRAIN / WAVE keep takeScene's hold) get their new settings
    // at the hand-over frame (SceneHandover, built and locked here). tempoOk (no outside tempo source leads): the
    // scene's BPM, as switchScene applies it, is set at that frame too (a section's own BPM, already in tempoAt, wins).
    // A snapshot withdrawn from the queue takes its hand-over with it.
    void decorate (seq::PatternSnap& snap, bool tempoOk)
    {
        auto* p = current.get();
        if (! tempoOk) snap.tempoAt = 0.0;
        if (p == nullptr || snap.scene < 0 || snap.scene >= p->numScenes || snap.scene == p->scene) return;
        const auto sc = p->tree.getChildWithName ("SceneData" + juce::String (snap.scene));
        if (tempoOk && snap.tempoAt <= 0.0)
        {
            double nb = (double) p->tree.getProperty ("projectBpm", 120.0);
            if (double sb = (double) sc.getProperty ("bpm", 0.0); sb > 0.0) nb = sb;
            if (nb != p->bpm) snap.tempoAt = nb;
        }
        if (! engine.isPlaying()) return;                     // stopped: switchScene changes the tracks at once
        TrackInfo next[16];
        prj::readSceneTracks (*p, snap.scene, next, formats);
        const uint32_t cut = vtree::cutMask (*p, snap.scene, next);
        if (cut == 0) return;
        auto ho = std::make_shared<SceneHandover>();
        for (int t = 0; t < 16; ++t)
        {
            if (! (cut >> t & 1u)) continue;
            const auto td = sc.getChildWithName ("TrackData" + juce::String (t));
            if (vtree::engineOf (vtree::track (*p, t)) != 0 || vtree::engineOf (td) != 0) continue;   // GRAIN / WAVE
            ho->params[t] = vtree::buildFrom (td, next[t]);
            engine.prepareHandover (t, ho->params[t]);
            ho->keep[t] = next[t].sample;
            ho->cut |= 1u << t;
            handTracks[t] = next[t];
        }
        if (ho->cut == 0) return;
        handScene = snap.scene; handMask = ho->cut;
        snap.extra = ho;
    }
private:
    TrackInfo handTracks[16];                                    // [scenecut] the latest hand-over's tracks (decorate)
    int handScene = -1; uint32_t handMask = 0;
public:

    // Scene change (Sequencer::onSceneChange; UI thread - post there from the audio thread): the scene's tracks
    // become the engine's. Audio-safe part = prj::setLiveScene; the `tracks` snapshot the current engine plays is
    // refilled from the already decoded samples (no decoding), holding only the tracks that change sample (takeScene).
    void switchScene (int scene)
    {
        auto* p = current.get();
        if (p == nullptr || scene < 0 || scene >= p->numScenes || scene == p->scene) return;
        prj::setLiveScene (*p, scene);
        const double oldBpm = p->bpm;
        takeScene (*p, scene);                                   // [scenecut]
        if (p->bpm != oldBpm && onSceneTempo) onSceneTempo (p->bpm);   // [merge] the scene's own BPM (0 = the project's)
        if (onTracksChanged) onTracksChanged();
        if (loader.active())                                     // [ondemand] (the old scene's samples may be evicted:
        {                                                        // two more blocks first, as adopt() before freeing)
            engine.waitAudioBlock(); engine.waitAudioBlock();
            loader.touch (scene); hints.clear(); queuedNow = -1; planLoads();   // [lookahead] the look-ahead lists stay
        }
    }

    // [scenes] SCENE MANAGER changed scene s in the tree (paste / delete / import / track copy): re-read its tracks
    // (samples from the cache or the file) into the snapshot; the live scene's under a hold, like a scene change.
    void reloadScene (int s)
    {
        auto* p = current.get();
        if (p == nullptr || s < 0 || s >= banks::kScenes) return;     // [songx] banks B-D
        auto sc = banks::sceneNode (p->tree, s);                       // [integrate]
        if (! sc.isValid()) return;
        if (s >= p->numScenes) p->numScenes = s + 1;
        const bool live = s == p->liveScene.load();
        p->scenes[s].bpm = (double) sc.getProperty ("bpm", 0.0);
        for (int t = 0; t < 16; ++t) prj::fillTrack (*p, p->scenes[s].tracks[t], sc.getChildWithName ("TrackData" + juce::String (t)), formats);
        if (live)
        {   // [scenecut] (the per-scene snapshots above are never read by a voice) only changed tracks are held
            const double oldBpm = p->bpm;
            takeScene (*p, s);
            if (p->bpm != oldBpm && onSceneTempo) onSceneTempo (p->bpm);
            if (onTracksChanged) onTracksChanged();
            if (loader.active()) { engine.waitAudioBlock(); engine.waitAudioBlock(); }   // [ondemand] before any eviction
        }
        if (loader.active()) planLoads();                        // [ondemand] its samples may not be cached yet
    }

    // [ondemand] ---- SAMPLE LOADING (SceneLoader.h) -----------------------------------------------------------------
    // UTILITY SAMPLE LOADING: takes effect at the next project open (the open project keeps the way it was loaded).
    void setOnDemand (bool on) { onDemandNext = on; }
    bool onDemandSetting() const { return onDemandNext; }
    // Sequencer::prepareScene: true = scene s can play now; false = its samples are loading first (asked here). UI thread.
    bool prepareScene (int s)
    {
        auto* p = current.get();
        if (p == nullptr || ! loader.active() || s == p->scene) return true;
        if (queuedNow != s) { queuedNow = s; planLoads(); }
        else planLoads();
        return loader.ready (s);
    }
    // [scenekeys] a scene chosen with its key and let go again: no longer kept as the queued one
    int queuedScene() const { return queuedNow; }                  // tests
    void prepareDrop() { if (loader.active() && queuedNow >= 0) { queuedNow = -1; planLoads(); } }
    // follow actions etc.: scene s may come next (preloaded after the queued scene, before the neighbours)
    void preloadHint (int s)
    {
        if (! loader.active() || std::find (hints.begin(), hints.end(), s) != hints.end()) return;
        hints.push_back (s);
        planLoads();
    }
    ondemand::Loader& sceneLoader() { return loader; }
    void driveBack() { if (loader.active()) { loader.retry(); planLoads(); } }   // [stickback]

    // [lookahead] the scenes coming next, (scene, seconds until it starts) in play order, from the arrangement (src 0,
    // SongPlayer) or a scene follow chain (src 1, Sequencer); empty = none. minSec: look at least this far (2 bars).
    // Taken: the first 2 other scenes, then more while the next starts before max (minSec, the summed load estimate of
    // the scenes up to it + half its own + 0.25 s): loads run one after another, so a later scene must start loading
    // now if it could not be in otherwise. At most kMaxAhead. The first is pinned. The arrangement's list wins and trims what is behind.
    static constexpr int kMaxAhead = 8;
    void setLookahead (int src, const std::vector<std::pair<int, double>>& cand, double minSec)
    {
        auto* p = current.get();
        if (! loader.active() || p == nullptr) return;
        src = src != 0 ? 1 : 0;
        std::vector<int> out;
        double cum = 0.0, horizon = minSec;
        for (auto& c : cand)
        {
            const int s = c.first;
            if (s < 0 || s >= p->numScenes || s == p->scene || std::find (out.begin(), out.end(), s) != out.end()) continue;
            const double est = loader.estimateSeconds (s);
            cum += est;
            horizon = std::max (minSec, cum + 0.5 * est + 0.25);
            if ((int) out.size() >= 2 && c.second >= horizon) break;
            out.push_back (s);
            if ((int) out.size() >= kMaxAhead) break;
        }
        if (out == ahead[src]) return;
        ahead[src] = out;
        juce::String which;
        for (int s : out) which << " " << (s + 1);
        ondemand::rateLog (juce::String ("ondemand: look-ahead ") + (src == 0 ? "arrangement" : "follow") + ":"
                           + (out.empty() ? juce::String (" off") : which + " (scene " + juce::String (out[0] + 1) + " pinned), horizon "
                                                                     + juce::String (horizon, 1) + " s, load estimate " + juce::String (cum, 2) + " s"));
        planLoads();
    }
    const std::vector<int>& lookahead (int src) const { return ahead[src != 0 ? 1 : 0]; }
    int joins = 0;                                                 // [lookahead] scenes whose silent tracks joined late (tests)

private:
    Engine& engine;
    juce::AudioFormatManager& formats;
    std::unique_ptr<ProjectInfo> current;
    std::function<void()> job;
    // [ondemand]
    ondemand::Loader loader { formats };
    bool onDemandNext = false;
    int queuedNow = -1;
    std::vector<int> hints;
    std::vector<int> ahead[2];                                     // [lookahead] arrangement, follow chain

    void startLoader()
    {
        loader.budget = ondemand::budgetBytes();                 // [pcm] sampleBudgetMB (read after this object is made)
        loader.attach (current.get());                           // idle unless the project was opened ON DEMAND
        queuedNow = -1; hints.clear(); ahead[0].clear(); ahead[1].clear();   // [lookahead]
        if (current != nullptr)                                  // [pcm] the sample RAM + the unit's memory, every open
        {
            logLine (prj::sampleRamLine (*current) + (current->onDemand ? " (ON DEMAND: so far)" : ""));
            if (! current->onDemand && prj::sampleRamBytes (*current) > ondemand::budgetBytes())
                logLine ("samples RAM: ALL AT OPEN holds more than the " + juce::String ((int) (ondemand::budgetBytes() >> 20))
                         + " MB sample budget (ON DEMAND would keep it under; item 12 guard not switching yet)");
            logLine (ondemand::memReport());
        }
        if (loader.active())
            logLine ("ondemand: scene " + juce::String (current->scene + 1) + " decoded at open (" + juce::String ((int) current->samples.size())
                     + " samples, " + juce::String ((double) loader.cachedBytes() / 1048576.0, 1) + " MB), the other scenes load in the background"
                     + ", system free " + (ondemand::systemFree() < 0 ? juce::String ("unknown")
                                                     : juce::String (ondemand::systemFree() / 1048576) + " MB"));
        planLoads();
    }
    // the live scene, the queued one, [lookahead] the look-ahead (arrangement, else follow chain), hints, then the
    // neighbours (only without a look-ahead: they would take the worker from the known next scenes). Deduplicated here so the needed-now / pinned counts stay right:
    // keep = live + queued (loaded whole, never evicted), pin = + the first look-ahead scene (never evicted).
    std::vector<int> plan (int& keep, int& pin) const
    {
        std::vector<int> w;
        keep = pin = 1;
        auto* p = current.get();
        if (p == nullptr) return w;
        auto add = [&w, p] (int s) { if (s >= 0 && s < p->numScenes && std::find (w.begin(), w.end(), s) == w.end()) w.push_back (s); };
        add (p->scene);
        add (queuedNow);
        keep = pin = (int) w.size();
        const auto& ah = ! ahead[0].empty() ? ahead[0] : ahead[1];
        for (size_t i = 0; i < ah.size(); ++i) { add (ah[i]); if (i == 0) pin = (int) w.size(); }
        for (int h : hints) add (h);
        if (ahead[0].empty() && ahead[1].empty()) { add (p->scene + 1); add (p->scene - 1); }   // [lookahead] a known plan: no guesses
        return w;
    }
    void planLoads()
    {
        if (! loader.active()) return;
        int keep = 1, pin = 1;
        auto w = plan (keep, pin);
        loader.trim = ! ahead[0].empty() && engine.isPlaying();   // [lookahead] the arrangement plays: scenes behind go at once
        loader.want (std::move (w), keep, pin);
    }
    // A scene's samples arrived: if it is the live one, its silent tracks join (short hold of just those tracks).
    void joinScene (int s)
    {
        auto* p = current.get();
        if (p == nullptr || s != p->scene) return;
        uint32_t mask = 0;
        for (int t = 0; t < 16; ++t)
        {
            const auto& tr = p->tracks[t];
            if (tr.mode != "Sample" || tr.url.isEmpty()) continue;
            auto it = p->samples.find (tr.file.getFullPathName());
            if (it == p->samples.end() || it->second == nullptr) continue;
            if (tr.sample != it->second || (it->second->bands && tr.lowBand.getNumSamples() == 0)) mask |= 1u << t;
        }
        if (mask == 0) return;
        ++joins;                                                 // [lookahead]
        for (int t = 0; t < 16; ++t) if (mask >> t & 1u) engine.holdTrack (t, true);
        engine.waitAudioBlock(); engine.waitAudioBlock();
        juce::String which;
        for (int t = 0; t < 16; ++t)
        {
            if (! (mask >> t & 1u)) continue;
            auto td = trackNode (*p, t);
            prj::fillTrack (*p, p->tracks[t], td, formats);
            prj::fillTrack (*p, p->scenes[p->scene].tracks[t], td, formats);
            engine.trackChanged (t);
            which << " " << (t + 1);
        }
        engine.waitAudioBlock();
        for (int t = 0; t < 16; ++t) if (mask >> t & 1u) engine.holdTrack (t, false);
        logLine ("ondemand: scene " + juce::String (s + 1) + " tracks" + which + " joined");
        if (onTracksChanged) onTracksChanged();
    }

    bool run (std::function<void()> j)
    {
        if (isThreadRunning()) { logLine ("project io busy"); return false; }
        job = std::move (j);
        startThread();
        return true;
    }
    void run() override { thread_role ("worker"); if (job) job(); }   // [pretest] role
    static juce::ValueTree trackNode (ProjectInfo& p, int t)
    {
        return p.tree.getChildWithName ("SceneData" + juce::String (p.scene)).getChildWithName ("TrackData" + juce::String (t));
    }

    // Re-read track t of the current scene from the tree (sample from the project's cache) under a hold.
    void swapTrack (int t, const juce::ValueTree& td)
    {
        auto* p = current.get();
        engine.holdTrack (t, true);
        engine.waitAudioBlock(); engine.waitAudioBlock();
        prj::fillTrack (*p, p->tracks[t], td, formats);
        prj::fillTrack (*p, p->scenes[p->scene].tracks[t], td, formats);
        engine.trackChanged (t);                                 // [merge] the voice gets the new sample pointers
        engine.waitAudioBlock();                                 // taken before the release (no stale buffer)
        engine.holdTrack (t, false);
        if (onTracksChanged) onTracksChanged();
    }
};
