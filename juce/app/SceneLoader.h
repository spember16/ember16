// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [ondemand] SAMPLE LOADING = ON DEMAND (UTILITY row; ALL AT OPEN = every scene's samples decoded at open, the default
// and the old behaviour, untouched). OPTIMIZATION_NOTES.md "Next after Wave 3" ON-DEMAND SAMPLE LOADING:
// - open decodes only the scene the project was saved on (prj::load onDemand); the other scenes get their settings and
//   the samples they share with it. Each sample's .wav.dat sidecar is written when that sample loads (stock: per scene).
// - this loader then brings, on its own low-priority thread, the scenes in `wanted` order: the live scene (if any of its
//   tracks is still silent), a scene the user / the arrangement queued, hints (follow actions), the neighbours.
// - a scene key on a scene not loaded yet keeps the old scene playing; the sequencer queues the switch once the samples
//   are in (Sequencer::prepareScene; the queued scene lamp blinks meanwhile), so it lands on the engine's next hand-over
//   point (PATTERN QUANTIZE) in time. A hand-over that cannot wait (the arrangement) switches in time and the tracks
//   still loading play silence, then join under a short track hold (ProjectService::joinScene) at their next trigger.
// - eviction: least recently used samples first, while the decoded samples exceed `budget` or the system's free memory
//   is below `reserve`. Never evicted: the live scene's samples, the needed-now / queued scene's, a preload's own
//   higher-priority scenes', a sample without a file on disk (an unsaved LIVE SAMPLING take).
// Threads: the tree, `p->samples`, every SceneInfo and this object's state are UI-thread only. The worker decodes into
// a private cache (as ProjectService::assign) and hands results back through `post`. The audio thread is not involved:
// a non-live scene's samples are never in a voice's snapshot, and the live scene's are never evicted.
//
// MEMORY (sources; numbers for the 32 s limit, 44.1 kHz): the unit has MemTotal 1,016,612 kB (noturderek's live
// filesystem snapshot of 2026-10-13, thanks);
// stock EP085_Main_R was 184 MB resident after ~20 min there. Pioneer: 256 slots share 256 MB of sample RAM. Ours
// stores stereo float = 8 bytes per frame (+ 2 x that for an M.TMP sample's two bands): a 32 s sample is 11.3 MB
// (33.9 MB with M.TMP); 256 MB = 760 s of stereo audio = 23.7 full-length samples; one scene at worst 16 x 11.3 = 181 MB.
// ALL AT OPEN of a full 16-scene project of 32 s samples would need 256 x 11.3 = 2.9 GB: impossible on the unit, which is
// the case ON DEMAND is for. Budget = 256 MB (Pioneer's own figure) + a 96 MB floor of free system memory (kernel 3.0:
// MemFree + Buffers + Cached - Shmem; no MemAvailable). The live scene (and a queued one) is always loaded whole, even
// above the budget. Peak: a preload stops once it no longer fits (budget + at most one sample, <= 33.9 MB at 32 s
// M.TMP); a needed-now scene can push the cache to budget + that scene (<= 181 MB; 543 MB if all 16 tracks are 32 s
// M.TMP) until the next eviction.
// Real headroom with our app running is a unit-only measurement (report).
// [lookahead] LOOK-AHEAD (OPTIMIZATION_NOTES item 16): the arrangement (SongPlayer) and scene follow chains (Sequencer)
// name the scenes coming next with the time until each starts; ProjectService::setLookahead takes the first 2 and more
// while the next one would start before the summed load time of the scenes up to it (+ half its own + 0.25 s; from this
// loader's own measured ms per MB of file) or within 2 bars. ahead[0] is pinned (never evicted once loaded; loaded as a preload, so within the
// budget: a scene that does not fit becomes needed-now when the sequencer queues it, as before). Eviction order: scenes
// not wanted at all first (least recently used first), then the wanted ones from the tail. While the arrangement plays
// (`trim`) samples no wanted scene uses are dropped at once, so a long arrangement keeps ~live + 2 scenes in RAM.
#pragma once
#include "Project.h"
#include "Log.h"
#include "../../src/plat/plat_display.h"     // [plat] the GPU driver's pool
#include <algorithm>
#include <atomic>
#include <climits>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#if JUCE_LINUX
 #include <sys/resource.h>
 #include <sys/syscall.h>
 #include <unistd.h>
#endif

namespace ondemand
{
constexpr juce::int64 kBudgetBytes = (juce::int64) 256 << 20;
constexpr juce::int64 kReserveBytes = (juce::int64) 96 << 20;
// [pcm] hand-edited sampleBudgetMB (sp16app_settings.xml; 0 / absent = 256): a unit A/B knob, not raised by default
inline std::atomic<int>& budgetMBSetting() { static std::atomic<int> v { 0 }; return v; }
inline juce::int64 budgetBytes() { const int mb = budgetMBSetting().load(); return mb > 0 ? (juce::int64) mb << 20 : kBudgetBytes; }

inline juce::int64 sampleBytes (const SampleData& s)
{
    return s.bytes();                             // [pcm] the real bytes: native sample (mono = one channel) + low band + hits
}

// /proc/meminfo text -> MemFree + Buffers + Cached - Shmem in bytes (-1: none of them found). Kernel 3.0 has no
// MemAvailable. UNVERIFIED on the unit (never run there).
inline juce::int64 parseMemInfo (const char* text)
{
    long long sum = 0, v = 0;
    bool any = false;
    for (const char* line = text; line != nullptr && *line != 0; )
    {
        if (std::sscanf (line, "MemFree: %lld", &v) == 1 || std::sscanf (line, "Buffers: %lld", &v) == 1
            || std::sscanf (line, "Cached: %lld", &v) == 1) { sum += v; any = true; }
        else if (std::sscanf (line, "Shmem: %lld", &v) == 1) sum -= v;
        line = std::strchr (line, '\n');
        if (line != nullptr) ++line;
    }
    return any ? (juce::int64) sum * 1024 : -1;
}
// the system's free memory now; -1 where there is no /proc/meminfo (the Mac)
inline juce::int64 systemFree()
{
    FILE* f = std::fopen ("/proc/meminfo", "r");
    if (f == nullptr) return -1;
    char buf[4096];
    const size_t n = std::fread (buf, 1, sizeof buf - 1, f);
    std::fclose (f);
    buf[n] = 0;
    return parseMemInfo (buf);
}

// [pcm] the sample settings (MachineSettings: MAX SAMPLE LENGTH, sampleBudgetMB, sampleStorage, pcm24) into the
// loader; storage applies to samples decoded from now on. Returns the log text.
inline juce::String applySampleSettings (bool long64, int budgetMB, const juce::String& storage, const juce::String& p24)
{
    prj::sampleLimitSetting().store (long64 ? prj::kLongSampleSec : prj::kSampleLimitSec);
    budgetMBSetting().store (juce::jlimit (0, 900, budgetMB));
    pcm::keepFloat().store (storage.equalsIgnoreCase ("float"));
    pcm::wide24().store (p24.equalsIgnoreCase ("wide"));
    return juce::String ("samples: max length ") + (long64 ? "64" : "32") + " s, ON DEMAND budget " + juce::String ((int) (budgetBytes() >> 20))
         + " MB, storage " + (pcm::keepFloat().load() ? "FLOAT (sampleStorage)" : "NATIVE") + (pcm::wide24().load() ? ", 24-bit as int32 (pcm24 wide)" : "");
}

// [pcm] the measurement line for the unit A/B of the sample budget (item 18 a): system memory, our RSS / locked
// memory, the X server's RSS, the GPU driver's reserved pool (galcore contiguousSize) and CMA where the kernel has them.
// Reads /proc and /sys only (UI thread, once per project open). "-" = not there (the Mac).
inline juce::String memReport()
{
    auto file = [] (const char* path)                                   // /proc files report size 0: fread, not JUCE
    {
        FILE* f = std::fopen (path, "r");
        if (f == nullptr) return juce::String();
        char buf[8192];
        const size_t n = std::fread (buf, 1, sizeof buf - 1, f);
        std::fclose (f);
        buf[n] = 0;
        return juce::String (buf);
    };
    auto kb = [] (const juce::String& text, const char* key) -> juce::int64
    {
        for (auto line : juce::StringArray::fromLines (text))
            if (line.startsWith (key)) return line.fromFirstOccurrenceOf (":", false, false).trim().getLargeIntValue();
        return -1;
    };
    auto mb = [] (juce::int64 k) { return k < 0 ? juce::String ("-") : juce::String ((double) k / 1024.0, 1); };
    const auto mi = file ("/proc/meminfo"), me = file ("/proc/self/status");
    juce::String line = "mem: MemTotal " + mb (kb (mi, "MemTotal")) + " MB, MemFree " + mb (kb (mi, "MemFree")) + ", Buffers " + mb (kb (mi, "Buffers"))
                      + ", Cached " + mb (kb (mi, "Cached")) + ", Shmem " + mb (kb (mi, "Shmem"))
                      + ", free+cache " + (systemFree() < 0 ? juce::String ("-") : juce::String ((double) systemFree() / 1048576.0, 1))
                      + "; app VmRSS " + mb (kb (me, "VmRSS")) + " VmLck " + mb (kb (me, "VmLck"));
    juce::int64 xrss = -1;                                              // the X server (Xorg / X)
    for (auto d : juce::File ("/proc").findChildFiles (juce::File::findDirectories, false))
    {
        if (! d.getFileName().containsOnly ("0123456789")) continue;
        const auto st = file (d.getChildFile ("status").getFullPathName().toRawUTF8());
        const auto name = st.upToFirstOccurrenceOf ("\n", false, false).fromFirstOccurrenceOf (":", false, false).trim();
        if (name == "Xorg" || name == "X" || name == "Xfbdev") { xrss = kb (st, "VmRSS"); break; }
    }
    line << "; X VmRSS " << mb (xrss);
    const auto gc = file (PLAT_GPU_POOL_PARAM).trim();
    line << "; GPU pool " << (gc.isEmpty() ? juce::String ("-") : juce::String ((double) gc.getLargeIntValue() / 1048576.0, 1) + " MB");
    line << "; CmaTotal " << mb (kb (mi, "CmaTotal")) << " CmaFree " << mb (kb (mi, "CmaFree"));
    return line;
}

// [lookahead] stick log lines of the loader / look-ahead decisions: at most 4 per second, the rest counted and noted on
// the next line that is written. UI thread.
inline void rateLog (const juce::String& line)
{
    static double winStart = 0.0;
    static int inWin = 0, dropped = 0;
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (now - winStart > 1000.0) { winStart = now; inWin = 0; }
    if (++inWin > 4) { ++dropped; return; }
    logLine (dropped > 0 ? line + " (" + juce::String (dropped) + " log lines skipped)" : line);
    dropped = 0;
}

struct Need { juce::String path; bool bands = false; std::shared_ptr<SampleData> have; };

// The sample files scene s plays (Sample-mode tracks with a file), once each; bands = an M.TMP track uses it. UI thread.
inline void sceneNeeds (const ProjectInfo& p, int s, std::vector<Need>& out)
{
    out.clear();
    auto sc = banks::sceneNode (p.tree, s);                          // [integrate] any bank
    for (int t = 0; t < 16; ++t)
    {
        auto td = sc.getChildWithName ("TrackData" + juce::String (t));
        if (td.getProperty ("trackMode").toString() != "Sample") continue;
        auto pb = td.getChildWithName ("PlaybackData");
        const auto url = pb.getProperty ("audioSourceUrl").toString();
        if (url.isEmpty()) continue;
        Need n;
        n.path = prj::resolve (url).getFullPathName();
        n.bands = pb.getProperty ("stretchMode").toString() == "MT";
        bool dup = false;
        for (auto& o : out) if (o.path == n.path) { o.bands = o.bands || n.bands; dup = true; }
        if (! dup) out.push_back (std::move (n));
    }
}

class Loader
{
public:
    explicit Loader (juce::AudioFormatManager& f) : formats (f) { worker = std::thread ([this] { loop(); }); }
    ~Loader()
    {
        alive.reset();
        { std::lock_guard<std::mutex> l (m); quit = true; }
        cv.notify_all();
        worker.join();
    }

    // results to the UI thread (tests replace it with their own queue)
    std::function<void (std::function<void()>)> post = [] (std::function<void()> fn) { juce::MessageManager::callAsync (std::move (fn)); };
    std::function<void (int)> onLoaded;          // UI thread: every readable sample of scene s is in the cache now
    juce::int64 budget = budgetBytes(), reserve = kReserveBytes;     // [pcm] the setting (read when the loader is made)
    bool useSystemFree = true;
    int jobs = 0, evicted = 0, decoded = 0;      // measurement (log / tests) ([lookahead] decoded = samples merged)
    bool trim = false;                           // [lookahead] drop samples no wanted scene uses (the arrangement plays)
    std::atomic<int> testDelayMs { 0 };          // [lookahead] tests: extra worker time per sample decoded (a slow stick)
    // [lookahead] measured decode cost, ms per MB of sample FILE (plain / M.TMP with its band split). The start values
    // assume the unit (USB 2 stick ~25 MB/s + Cortex-A9; UNVERIFIED - the Mac measures 0.9 / 4.3 ms per MB,
    // tools/lookahead_test --measure); the first finished job replaces them, later ones step by step (EWMA 0.3).
    double msPerMB = 60.0, msPerMBBands = 150.0;

    // A new project (nullptr / ALL AT OPEN: idle). Results of the old one are dropped.
    void attach (ProjectInfo* np)
    {
        p = np != nullptr && np->onDemand ? np : nullptr;
        ++gen;
        wanted.clear(); failed.clear(); stamps.clear();
        stopAt = INT_MAX; inflight = -1; clock = 0;
        if (p != nullptr) touch (p->scene);
    }
    bool active() const { return p != nullptr; }
    bool idle() const { return inflight < 0; }

    // every sample scene s needs is in the cache (with its bands for M.TMP) or cannot be read
    bool ready (int s) { std::vector<Need> n; missing (s, n); return n.empty(); }

    // The scenes to have loaded, most needed first ([0] = the live scene); the first `keep` are needed now (live +
    // queued: never evicted), the rest are preloads (kept while they fit). Same list = no-op (cheap to call often).
    // [lookahead] pin >= keep: the first `pin` are never evicted (the next ones are still loaded as preloads)
    void want (std::vector<int> list, int keep = 1, int pin = -1)
    {
        if (p == nullptr) return;
        if (pin < keep) pin = keep;
        std::vector<int> clean;
        for (int s : list)
            if (s >= 0 && s < p->numScenes && std::find (clean.begin(), clean.end(), s) == clean.end()) clean.push_back (s);
        if (clean != wanted || keep != keepNow || pin != pinNow)
        {
            wanted = std::move (clean); keepNow = keep; pinNow = pin;
            stopAt = INT_MAX;                                         // a new plan may fit the budget again
            const int top = firstNotReady();
            if (inflight >= 0)
            {   // [lookahead] the in-flight scene's place in the NEW list (it may have moved up: then it is not preempted)
                inflightIdx = indexOf (inflight);
                if (top >= 0 && top < inflightIdx) preempt.store (true);   // stop a lower preload early
            }
            evict (pinNow - 1);                                       // the live scene moved: older samples may go now
        }
        pump();
    }
    // [lookahead] seconds to decode all of scene s from its files (cached or not), from the measured rates. UI thread.
    double estimateSeconds (int s)
    {
        if (p == nullptr) return 0.0;
        std::vector<Need> n; sceneNeeds (*p, s, n);
        double ms = 0.0;
        for (auto& x : n)
        {
            auto it = fileMB.find (x.path);
            if (it == fileMB.end()) it = fileMB.emplace (x.path, (double) juce::File (x.path).getSize() / 1048576.0).first;
            ms += it->second * (x.bands ? msPerMBBands : msPerMB);
        }
        return ms / 1000.0;
    }
    const std::vector<int>& wantedList() const { return wanted; }
    void retry() { if (p != nullptr) p->missingSamples = std::max (0, p->missingSamples - (int) failed.size()); failed.clear(); stopAt = INT_MAX; pump(); }   // [stickback] files that could not be read may be there again
    int pinned() const { return pinNow; }
    void touch (int s)                                                // LRU: scene s just played / loaded
    {
        if (p == nullptr) return;
        std::vector<Need> n; sceneNeeds (*p, s, n);
        ++clock;
        for (auto& x : n) stamps[x.path] = clock;
    }
    juce::int64 cachedBytes() const
    {
        juce::int64 b = 0;
        if (p != nullptr) for (auto& kv : p->samples) if (kv.second != nullptr) b += sampleBytes (*kv.second);
        return b;
    }

private:
    struct Job { int gen = 0, scene = -1, idx = 0; juce::int64 room = -1; std::vector<Need> needs; };   // room -1: needed now
    struct Band { std::shared_ptr<SampleData> s; pcm::Buf lo; std::vector<double> hits; };   // [pcm] low band only
    struct Result
    {
        int gen = 0, scene = -1, idx = 0;
        std::vector<std::pair<juce::String, std::shared_ptr<SampleData>>> got;
        std::vector<juce::String> failed;
        std::vector<Band> bands;
        double ms = 0.0, fileBytes = 0.0;                             // [lookahead] file bytes decoded (rate)
        bool full = false;                                            // a preload stopped: it did not fit the budget
        bool cut = false, anyBands = false;                           // [lookahead] stopped early / an M.TMP decode
    };

    juce::AudioFormatManager& formats;
    ProjectInfo* p = nullptr;
    std::vector<int> wanted;
    std::set<juce::String> failed;
    std::map<juce::String, uint64_t> stamps;
    std::map<juce::String, double> fileMB;                            // [lookahead] file sizes (estimateSeconds)
    bool measured[2] {};                                              // [lookahead] a rate was measured (plain, M.TMP)
    uint64_t clock = 0;
    int stopAt = INT_MAX, inflight = -1, inflightIdx = 0, keepNow = 1, pinNow = 1;
    std::atomic<int> gen { 0 };
    std::atomic<bool> preempt { false };
    std::shared_ptr<int> alive = std::make_shared<int> (0);
    std::mutex m;
    std::condition_variable cv;
    bool quit = false, has = false;
    Job next;
    std::thread worker;

    void missing (int s, std::vector<Need>& out)
    {
        out.clear();
        if (p == nullptr) return;
        std::vector<Need> all; sceneNeeds (*p, s, all);
        for (auto& n : all)
        {
            if (failed.count (n.path) != 0) continue;
            auto it = p->samples.find (n.path);
            if (it == p->samples.end() || it->second == nullptr) { out.push_back (n); continue; }
            if (n.bands && ! it->second->bands) { n.have = it->second; out.push_back (n); }
        }
    }
    int indexOf (int s) const                                         // [lookahead] place in `wanted` (size = not in it)
    {
        const auto it = std::find (wanted.begin(), wanted.end(), s);
        return (int) (it - wanted.begin());
    }
    int firstNotReady()
    {
        for (int i = 0; i < (int) wanted.size(); ++i) if (! ready (wanted[i])) return i;
        return -1;
    }

    void pump()
    {
        if (p == nullptr || inflight >= 0) return;
        for (int i = 0; i < (int) wanted.size() && i < stopAt; ++i)
        {
            Job j; j.gen = gen.load(); j.scene = wanted[i]; j.idx = i;
            missing (j.scene, j.needs);
            if (j.needs.empty()) continue;
            if (i >= keepNow)
            {   // a preload: only what fits next to the scenes before it (the peak stays budget + one sample)
                juce::int64 kept = 0;
                for (auto& path : keepSet (i - 1)) if (auto it = p->samples.find (path); it != p->samples.end() && it->second != nullptr) kept += sampleBytes (*it->second);
                j.room = budget - kept;
                if (j.room <= 0) { stopAt = i; return; }
            }
            inflight = j.scene; inflightIdx = i;
            ++jobs;
            {
                std::lock_guard<std::mutex> l (m);
                next = std::move (j); has = true; preempt.store (false);
            }
            cv.notify_one();
            return;
        }
    }

    void loop()                                                       // worker thread
    {
        thread_role ("worker");   // [pretest] role map (default nice 10, cores 0,3); was: setpriority nice 10
        for (;;)
        {
            Job j;
            {
                std::unique_lock<std::mutex> l (m);
                cv.wait (l, [this] { return quit || has; });
                if (quit) return;
                j = std::move (next); has = false;
            }
            auto r = std::make_shared<Result>();
            r->gen = j.gen; r->scene = j.scene; r->idx = j.idx;
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            {
                auto scratch = std::make_unique<ProjectInfo>();            // private cache (sidecars written as at open)
                juce::int64 bytes = 0;
                for (auto& n : j.needs)
                {
                    if (j.room >= 0 && bytes > j.room) { r->full = true; break; }
                    if (gen.load() != j.gen || (j.idx > 0 && preempt.load())) { r->cut = true; break; }   // new project / a more urgent scene
                    if (n.have != nullptr)                                  // cached already, an M.TMP track needs its bands
                    {
                        Band b; b.s = n.have;
                        const int len = n.have->audio.getNumSamples();
                        prj::makeLowBand (n.have->audio, b.lo, n.have->sampleRate);          // [pcm] low band only
                        b.hits = findOnsets (n.have->audio, len, n.have->sampleRate);
                        r->bands.push_back (std::move (b));
                        continue;
                    }
                    if (const int d = testDelayMs.load(); d > 0) std::this_thread::sleep_for (std::chrono::milliseconds (d));
                    auto s = prj::loadSample (*scratch, juce::File (n.path), n.bands, formats);
                    if (s == nullptr) r->failed.push_back (n.path);
                    else
                    {
                        bytes += sampleBytes (*s);
                        r->fileBytes += (double) juce::File (n.path).getSize(); r->anyBands = r->anyBands || n.bands;   // [lookahead]
                        r->got.emplace_back (n.path, std::move (s));
                    }
                }
            }
            r->ms = juce::Time::getMillisecondCounterHiRes() - t0;
            std::weak_ptr<int> a = alive;
            post ([this, a, r] { if (! a.expired()) merge (*r); });
        }
    }

    void merge (Result& r)                                            // UI thread
    {
        if (r.gen != gen.load()) return;                              // an older project's (attach reset inflight)
        inflight = -1;
        if (p == nullptr) return;
        juce::int64 bytes = 0;
        decoded += (int) r.got.size();                                // [lookahead]
        for (auto& g : r.got)
        {
            auto& slot = p->samples[g.first];
            if (slot == nullptr || (g.second->bands && ! slot->bands)) slot = g.second;   // (an assign may have put one there)
            bytes += sampleBytes (*g.second);
        }
        for (auto& b : r.bands)
            if (! b.s->bands)                                         // nothing refers to empty band buffers (as splitTrack)
            {
                b.s->lowBand = std::move (b.lo); b.s->hits = std::move (b.hits); b.s->bands = true;   // [pcm]
            }
        for (auto& f : r.failed) { failed.insert (f); ++p->missingSamples; }
        if (! r.cut && ! r.full && r.bands.empty() && r.fileBytes > 65536.0)   // [lookahead] measured rate (whole decodes only)
        {
            const int k = r.anyBands ? 1 : 0;
            double& rate = k ? msPerMBBands : msPerMB;
            const double now = r.ms / (r.fileBytes / 1048576.0);
            rate = measured[k] ? rate * 0.7 + now * 0.3 : now;
            measured[k] = true;
        }
        touch (r.scene);
        const int idx = indexOf (r.scene);                            // [lookahead] its place now (the plan may have moved)
        const auto gone = evict (std::max (pinNow, idx) - 1);          // the scenes before it stay; its own go last (newest)
        std::vector<Need> mine; sceneNeeds (*p, r.scene, mine);
        bool lost = false;
        for (auto& n : mine) lost = lost || gone.count (n.path) != 0;
        if ((lost || r.full) && idx > 0) stopAt = idx;               // the budget is full: no lower preloads for now
        rateLog ("ondemand: scene " + juce::String (r.scene + 1) + ": " + juce::String ((int) r.got.size()) + " samples ("
                 + juce::String ((double) bytes / 1048576.0, 1) + " MB) in " + juce::String (r.ms, 0) + " ms"
                 + (r.failed.empty() ? juce::String() : ", " + juce::String ((int) r.failed.size()) + " unreadable")
                 + (r.bands.empty() ? juce::String() : ", " + juce::String ((int) r.bands.size()) + " band splits")
                 + ", cache " + juce::String ((double) cachedBytes() / 1048576.0, 1) + " MB" + (lost || r.full ? " (preload stopped: budget full)" : ""));
        if (ready (r.scene) && onLoaded) onLoaded (r.scene);
        pump();
    }

    // Drop least recently used samples until under budget. Kept: the live scene's, wanted[0..keepUpTo]. Returns the dropped paths.
    std::set<juce::String> keepSet (int keepUpTo)
    {
        std::set<juce::String> keep;
        std::vector<Need> n;
        for (auto& tr : p->tracks) if (tr.sample != nullptr) keep.insert (tr.file.getFullPathName());
        sceneNeeds (*p, p->scene, n); for (auto& x : n) keep.insert (x.path);
        for (int i = 0; i <= keepUpTo && i < (int) wanted.size(); ++i) { sceneNeeds (*p, wanted[(size_t) i], n); for (auto& x : n) keep.insert (x.path); }
        return keep;
    }
    std::set<juce::String> evict (int keepUpTo)
    {
        std::set<juce::String> gone;
        const auto keep = keepSet (keepUpTo);
        juce::int64 total = cachedBytes();
        juce::int64 sys = useSystemFree ? systemFree() : -1;
        auto over = [&] { return total > budget || (sys >= 0 && sys < reserve); };
        if (! over() && ! trim) return gone;
        // [lookahead] order: samples no wanted scene uses (rank 0, least recently used first), then the wanted ones from
        // the tail (rank = distance of the first wanted scene using it from the end). trim: rank 0 goes even under budget.
        std::map<juce::String, int> need;
        {
            std::vector<Need> n;
            for (int i = (int) wanted.size() - 1; i >= 0; --i) { sceneNeeds (*p, wanted[(size_t) i], n); for (auto& x : n) need[x.path] = (int) wanted.size() - i; }
        }
        struct Cand { int rank; uint64_t stamp; juce::String path; };
        std::vector<Cand> cand;
        for (auto& kv : p->samples)
        {
            if (kv.second == nullptr || keep.count (kv.first) != 0 || kv.first.contains ("/LiveRec/")) continue;
            if (! juce::File (kv.first).existsAsFile()) continue;      // only here: nothing to load it back from
            auto st = stamps.find (kv.first);
            auto nd = need.find (kv.first);
            cand.push_back ({ nd != need.end() ? nd->second : 0, st != stamps.end() ? st->second : 0, kv.first });
        }
        std::sort (cand.begin(), cand.end(), [] (const Cand& a, const Cand& b) { return a.rank != b.rank ? a.rank < b.rank : a.stamp < b.stamp; });
        for (auto& cc : cand)
        {
            if (! over() && ! (trim && cc.rank == 0)) break;
            auto it = p->samples.find (cc.path);
            auto sp = it->second;
            for (int s = 0; s < p->numScenes; ++s)                    // non-live scenes only (the live one keeps all)
            {
                if (s == p->scene) continue;
                for (auto& tr : p->scenes[s].tracks) if (tr.sample == sp) { prj::attach (tr, nullptr); tr.used = false; }
            }
            const juce::int64 b = sampleBytes (*sp);
            total -= b; if (sys >= 0) sys += b;
            p->samples.erase (it);
            gone.insert (cc.path);
            ++evicted;
        }
        if (! gone.empty())
            rateLog ("ondemand: evicted " + juce::String ((int) gone.size()) + " samples, cache " + juce::String ((double) total / 1048576.0, 1)
                     + " MB of " + juce::String ((double) budget / 1048576.0, 0) + " MB"
                     + (sys >= 0 ? ", system free " + juce::String ((double) sys / 1048576.0, 0) + " MB" : juce::String())
                     + (trim ? ", look-ahead: scenes behind first" : juce::String()));
        return gone;
    }
};
}
