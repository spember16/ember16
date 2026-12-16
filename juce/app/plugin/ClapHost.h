// [plugintrack] Our own CLAP host (docs/PLUGINS.md): load a .clap file, list its plug-ins, make an instance, run it on
// the audio thread. No JUCE here (the Mac tests build it with plain c++ -I juce/app).
//
// Threads, as CLAP 1.2 rules them:
//   main thread  = our UI thread (recorded by Host::setMainThread): entry init, factory, create / init / activate /
//                  deactivate / destroy, params info + get_value + value_to_text, state save / load, timers,
//                  on_main_thread, the screen extension (render, touch, selector), remote-controls pages.
//   audio thread = whoever runs Engine::renderJob for the track (the audio thread or a multicore helper; one at a time
//                  per track, mc::Pool claims each track exactly once per piece): start_processing, process,
//                  stop_processing. No allocation, no locks, no logging there (events in fixed lists, UI -> audio
//                  parameter edits through a fixed ring).
// Libraries are never closed (dlclose of a plug-in with C++ statics at exit is a classic crash; a stick holds a handful).
// The loaded segments are locked (threads_mlock_range): page faults from the stick would otherwise look like plug-in CPU.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <dlfcn.h>
#ifdef __linux__
#include <link.h>
#endif
#include <pthread.h>
#include <time.h>
#include "clap/clap/clap.h"
#include "sixteen/sixteen_screen.h"
#include "sixteen/sixteen_screen_v1.h"
#include "../../../src/threads.h"

namespace plug
{
constexpr uint32_t kMaxFrames = 256;               // Engine::kScratch: the largest piece renderJob hands a track
inline void (*&logHook())(const char*) { static void (*f)(const char*) = nullptr; return f; }
inline void plog (const std::string& s) { if (auto* f = logHook()) f (s.c_str()); else std::fprintf (stderr, "%s\n", s.c_str()); }
inline uint64_t nowNs() { timespec t; clock_gettime (CLOCK_MONOTONIC, &t); return (uint64_t) t.tv_sec * 1000000000ull + (uint64_t) t.tv_nsec; }
inline uint32_t nowMs() { return (uint32_t) (nowNs() / 1000000ull); }
inline pthread_t& mainThread() { static pthread_t t = pthread_self(); return t; }
inline bool onMain() { return pthread_equal (pthread_self(), mainThread()) != 0; }
inline thread_local bool tlAudio = false;          // set around every call we make on the audio side

// ---- one .clap file ------------------------------------------------------------------------------------------------
struct Desc
{
    std::string id, name, vendor, version, features;
    bool instrument = false, effect = false;
};
struct Library
{
    std::string path, error;
    void* dl = nullptr;
    const clap_plugin_entry_t* entry = nullptr;
    const clap_plugin_factory_t* factory = nullptr;
    std::vector<Desc> descs;
    size_t lockedBytes = 0;
    bool ok() const { return factory != nullptr; }
};

inline bool hasFeature (const char* const* f, const char* name)
{
    for (; f != nullptr && *f != nullptr; ++f) if (! std::strcmp (*f, name)) return true;
    return false;
}

// lock (and so fault in) every loaded segment of the library at `path`
inline size_t lockSegments (const std::string& path)
{
#ifndef __linux__
    (void) path; return 0;                            // Mac tests: nothing to lock
#else
    struct Ctx { const char* path; size_t n; } c { path.c_str(), 0 };
    dl_iterate_phdr ([] (dl_phdr_info* i, size_t, void* p) -> int
    {
        auto& c = *static_cast<Ctx*> (p);
        if (i->dlpi_name == nullptr || std::strcmp (i->dlpi_name, c.path) != 0) return 0;
        for (int k = 0; k < i->dlpi_phnum; ++k)
            if (i->dlpi_phdr[k].p_type == PT_LOAD && i->dlpi_phdr[k].p_memsz > 0)
            {
                const void* a = reinterpret_cast<const void*> (i->dlpi_addr + i->dlpi_phdr[k].p_vaddr);
                if (threads_mlock_range (a, i->dlpi_phdr[k].p_memsz) == 0) c.n += i->dlpi_phdr[k].p_memsz;
            }
        return 1;
    }, &c);
    return c.n;
#endif
}

// open (once) and keep; main thread. A failure is kept too (error set), so it is not retried in this run.
inline Library& openLibrary (const std::string& path)
{
    static std::map<std::string, std::unique_ptr<Library>> libs;
    auto& slot = libs[path];
    if (slot) return *slot;
    slot = std::make_unique<Library>();
    auto& L = *slot;
    L.path = path;
    const uint64_t t0 = nowNs();
    L.dl = dlopen (path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (L.dl == nullptr) { const char* e = dlerror(); L.error = std::string ("dlopen: ") + (e ? e : "?"); return L; }
    L.entry = static_cast<const clap_plugin_entry_t*> (dlsym (L.dl, "clap_entry"));
    if (L.entry == nullptr) { L.error = "no clap_entry"; return L; }
    if (! clap_version_is_compatible (L.entry->clap_version)) { L.error = "CLAP version " + std::to_string (L.entry->clap_version.major) + "." + std::to_string (L.entry->clap_version.minor); L.entry = nullptr; return L; }
    if (L.entry->init == nullptr || ! L.entry->init (path.c_str())) { L.error = "entry init failed"; L.entry = nullptr; return L; }
    L.factory = static_cast<const clap_plugin_factory_t*> (L.entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
    if (L.factory == nullptr) { L.error = "no plug-in factory"; return L; }
    const uint32_t n = L.factory->get_plugin_count (L.factory);
    for (uint32_t i = 0; i < n; ++i)
    {
        const clap_plugin_descriptor_t* d = L.factory->get_plugin_descriptor (L.factory, i);
        if (d == nullptr || d->id == nullptr) continue;
        Desc x;
        x.id = d->id; x.name = d->name ? d->name : d->id; x.vendor = d->vendor ? d->vendor : ""; x.version = d->version ? d->version : "";
        x.instrument = hasFeature (d->features, CLAP_PLUGIN_FEATURE_INSTRUMENT);
        x.effect = hasFeature (d->features, CLAP_PLUGIN_FEATURE_AUDIO_EFFECT) || (! x.instrument && hasFeature (d->features, CLAP_PLUGIN_FEATURE_FILTER));
        for (const char* const* f = d->features; f != nullptr && *f != nullptr; ++f) { if (! x.features.empty()) x.features += ","; x.features += *f; }
        L.descs.push_back (x);
    }
    L.lockedBytes = lockSegments (path);
    plog ("plugin: opened " + path + " in " + std::to_string ((nowNs() - t0) / 1000000ull) + " ms, " + std::to_string (L.descs.size())
         + " plug-in(s), " + std::to_string (L.lockedBytes / 1024) + " KB locked");
    return L;
}

// ---- fixed event lists ---------------------------------------------------------------------------------------------
class InEvents
{
public:
    static constexpr uint32_t kCap = 512;
    InEvents() { iface.ctx = this; iface.size = &sizeFn; iface.get = &getFn; }
    const clap_input_events_t* list() const { return &iface; }
    void clear() { n = 0; }
    uint32_t size() const { return n; }
    uint64_t dropped = 0;
    // an event at time t, kept in time order (equal times: in push order)
    template <typename E> bool push (const E& e)
    {
        if (n >= kCap) { ++dropped; return false; }
        uint32_t at = n;
        while (at > 0 && items[at - 1].h.time > e.header.time) { items[at] = items[at - 1]; --at; }
        std::memcpy (&items[at], &e, sizeof e);
        ++n;
        return true;
    }
    void shift (uint32_t frames)             // events past this call's end: their time moves to the next call
    {
        for (uint32_t i = 0; i < n; ++i) items[i].h.time = items[i].h.time > frames ? items[i].h.time - frames : 0;
    }
    // keep only events with time >= frames (shifted), drop the rest (they were delivered)
    void keepAfter (uint32_t frames)
    {
        uint32_t w = 0;
        for (uint32_t i = 0; i < n; ++i) if (items[i].h.time >= frames) { items[w] = items[i]; items[w].h.time -= frames; ++w; }
        n = w;
    }
    uint32_t countBefore (uint32_t frames) const { uint32_t k = 0; while (k < n && items[k].h.time < frames) ++k; return k; }
    void setVisible (uint32_t k) { visible = k; }
private:
    union Item
    {
        clap_event_header_t h;
        clap_event_note_t note;
        clap_event_midi_t midi;
        clap_event_param_value_t param;
    };
    Item items[kCap] {};
    uint32_t n = 0, visible = 0;
    clap_input_events_t iface {};
    static uint32_t sizeFn (const clap_input_events_t* l) { return static_cast<const InEvents*> (l->ctx)->visible; }
    static const clap_event_header_t* getFn (const clap_input_events_t* l, uint32_t i)
    {
        auto* s = static_cast<const InEvents*> (l->ctx);
        return i < s->visible ? &s->items[i].h : nullptr;
    }
};

class OutEvents                                   // accepted and counted (param values from touch gestures, note ends)
{
public:
    OutEvents() { iface.ctx = this; iface.try_push = &pushFn; }
    const clap_output_events_t* list() const { return &iface; }
    uint64_t params = 0, other = 0;
private:
    clap_output_events_t iface {};
    static bool pushFn (const clap_output_events_t* l, const clap_event_header_t* e)
    {
        auto* s = static_cast<OutEvents*> (l->ctx);
        if (e != nullptr && e->space_id == CLAP_CORE_EVENT_SPACE_ID && e->type == CLAP_EVENT_PARAM_VALUE) ++s->params; else ++s->other;
        return true;
    }
};

// single producer / single consumer ring (UI -> audio parameter edits)
template <typename T, uint32_t N> class Ring
{
public:
    bool push (const T& v)
    {
        const uint32_t w = wr.load (std::memory_order_relaxed);
        if (w - rd.load (std::memory_order_acquire) >= N) return false;
        buf[w % N] = v; wr.store (w + 1, std::memory_order_release); return true;
    }
    bool pop (T& v)
    {
        const uint32_t r = rd.load (std::memory_order_relaxed);
        if (r == wr.load (std::memory_order_acquire)) return false;
        v = buf[r % N]; rd.store (r + 1, std::memory_order_release); return true;
    }
private:
    T buf[N] {};
    std::atomic<uint32_t> wr { 0 }, rd { 0 };
};

// ---- one plug-in instance ------------------------------------------------------------------------------------------
class Instance
{
public:
    struct Param { clap_id id; uint32_t flags; std::string name, module; double min, max, def; void* cookie; };
    struct Stats { std::atomic<uint64_t> sumNs { 0 }, blocks { 0 }; std::atomic<uint32_t> maxNs { 0 }; std::atomic<float> peak { 0.0f }; };

    // main thread: create, init, extensions, ports, parameters, activate at sr with 1..maxFrames frames. nullptr + err
    static std::unique_ptr<Instance> create (Library& lib, const std::string& id, double sr, std::string& err, uint32_t maxFrames = kMaxFrames)
    {
        if (! lib.ok()) { err = lib.error.empty() ? "library not usable" : lib.error; return nullptr; }
        std::unique_ptr<Instance> in (new Instance());
        in->lib = &lib;
        for (auto& d : lib.descs) if (d.id == id) in->desc = d;
        if (in->desc.id.empty()) { err = "no plug-in " + id + " in " + lib.path; return nullptr; }
        in->sampleRate = sr; in->maxFrames = std::min (maxFrames, kMaxFrames);
        const uint64_t t0 = nowNs();
        in->plugin = lib.factory->create_plugin (lib.factory, &in->host, id.c_str());
        if (in->plugin == nullptr) { err = "create_plugin failed"; return nullptr; }
        if (! in->plugin->init (in->plugin)) { err = "init failed"; in->plugin->destroy (in->plugin); in->plugin = nullptr; return nullptr; }
        in->queryExtensions();
        if (! in->plugin->activate (in->plugin, sr, 1, in->maxFrames)) { err = "activate failed"; return nullptr; }
        in->active = true;
        in->createMs = (uint32_t) ((nowNs() - t0) / 1000000ull);
        return in;
    }
    ~Instance()                                       // main thread, after the engine let go of it
    {
        if (plugin == nullptr) return;
        if (started)                                  // the audio side never got to stop it (no audio running)
        {
            tlAudio = true; plugin->stop_processing (plugin); tlAudio = false; started = false;
        }
        if (active) plugin->deactivate (plugin);
        plugin->destroy (plugin);
    }

    const Desc& info() const { return desc; }
    const std::string& file() const { return lib->path; }
    bool isEffect() const { return desc.effect && ! desc.instrument; }
    uint32_t createMillis() const { return createMs; }
    std::string summary() const
    {
        std::string s = "in " + std::to_string (audioIns) + " ports / out " + std::to_string (audioOuts) + " ports (" + std::to_string (outCh) + " ch main), notes "
                      + (noteInPorts == 0 ? "none" : midiDialect ? "MIDI" : "CLAP") + ", " + std::to_string (params.size()) + " params, "
                      + std::to_string (rcPages) + " remote pages, latency " + std::to_string (latency) + ", ext:";
        if (extParams) s += " params"; if (extState) s += " state"; if (extTimer) s += " timer"; if (extPool) s += " thread-pool";
        if (extRc) s += " remote-controls"; if (extLatency) s += " latency"; if (screen2) s += " screen/2"; else if (screen1) s += " screen/1";
        return s;
    }

    // ---- audio thread ----------------------------------------------------------------------------------------------
    // notes go into the next process() call at frame 0; gateFrames > 0: its note-off follows that many frames later
    void noteOn (int key, double vel, int64_t gateFrames)
    {
        key = std::max (0, std::min (127, key));
        sendNote (CLAP_EVENT_NOTE_ON, key, vel, 0);
        for (auto& p : pend) if (p.key == key) p.key = -1;            // a retrigger: the older gate no longer ends it
        if (gateFrames > 0)
        {
            for (auto& p : pend) if (p.key < 0) { p.key = key; p.left = gateFrames; return; }
            sendNote (CLAP_EVENT_NOTE_OFF, key, 0.0, 0);              // no room: as short as possible
        }
        else held[key] = 1;
    }
    void noteOff (int key) { key = std::max (0, std::min (127, key)); if (held[key]) { held[key] = 0; sendNote (CLAP_EVENT_NOTE_OFF, key, 0.0, 0); } }
    void releaseHeld() { for (int k = 0; k < 128; ++k) if (held[k]) { held[k] = 0; sendNote (CLAP_EVENT_NOTE_OFF, k, 0.0, 0); } }   // pad up
    void releaseAll()                                                  // transport stop: every note this host started
    {
        for (int k = 0; k < 128; ++k) if (held[k]) { held[k] = 0; sendNote (CLAP_EVENT_NOTE_OFF, k, 0.0, 0); }
        for (auto& p : pend) if (p.key >= 0) { sendNote (CLAP_EVENT_NOTE_OFF, p.key, 0.0, 0); p.key = -1; }
    }
    void chokeAll()                                                    // SHIFT + pad: the sound stops now
    {
        releaseAll();
        if (midiDialect) { midi (0xB0, 120, 0); midi (0xB0, 123, 0); }
        else { clap_event_note_t e {}; head (e.header, CLAP_EVENT_NOTE_CHOKE, sizeof e, 0); e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1; ev.push (e); }
    }

    // render n frames (n <= maxFrames) into L / R (overwritten). inL / inR: the effect input (nullptr = silence).
    // Returns false when it output nothing usable (silence written).
    bool process (float* L, float* R, uint32_t n, const clap_event_transport_t* tr, const float* inL = nullptr, const float* inR = nullptr)
    {
        if (n == 0) return true;
        n = std::min (n, maxFrames);
        if (! active || failed) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); return false; }
        const uint64_t t0 = nowNs();
        tlAudio = true;
        if (stopReq.load (std::memory_order_acquire))
        {
            if (started) { plugin->stop_processing (plugin); started = false; }
            stopAck.store (true, std::memory_order_release);
            tlAudio = false;
            std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f);
            return false;
        }
        if (! started)
        {
            if (! plugin->start_processing (plugin)) { failed = true; tlAudio = false; std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); return false; }
            started = true;
        }
        ParamEdit pe;
        while (edits.pop (pe))
        {
            clap_event_param_value_t e {}; head (e.header, CLAP_EVENT_PARAM_VALUE, sizeof e, 0);
            e.param_id = pe.id; e.cookie = pe.cookie; e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1; e.value = pe.value;
            ev.push (e);
        }
        for (auto& p : pend)                                            // step gates ending inside this call
        {
            if (p.key < 0) continue;
            if (p.left < (int64_t) n) { sendNote (CLAP_EVENT_NOTE_OFF, p.key, 0.0, (uint32_t) std::max<int64_t> (0, p.left)); p.key = -1; }
            else p.left -= n;
        }
        // buffers: main output into oL / oR (channels beyond 2 to scratch), extra ports to scratch, inputs from copies
        for (uint32_t c = 0; c < 2; ++c) std::fill (outBuf[c], outBuf[c] + n, 0.0f);
        if (audioIns > 0)
        {
            if (inL != nullptr) std::copy (inL, inL + n, inBuf[0]); else std::fill (inBuf[0], inBuf[0] + n, 0.0f);
            if (inR != nullptr) std::copy (inR, inR + n, inBuf[1]); else std::copy (inBuf[0], inBuf[0] + n, inBuf[1]);
        }
        clap_process_t pr {};
        pr.steady_time = steady;
        pr.frames_count = n;
        pr.transport = tr;
        pr.audio_inputs = inPorts; pr.audio_inputs_count = audioIns;
        pr.audio_outputs = outPorts; pr.audio_outputs_count = audioOuts;
        ev.setVisible (ev.countBefore (n));
        pr.in_events = ev.list();
        pr.out_events = outEv.list();
        const clap_process_status st = plugin->process (plugin, &pr);
        ev.keepAfter (n);
        steady += n;
        tlAudio = false;
        if (st == CLAP_PROCESS_ERROR) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); ++errors; }
        else if (outCh >= 2) { std::copy (outBuf[0], outBuf[0] + n, L); std::copy (outBuf[1], outBuf[1] + n, R); }
        else { std::copy (outBuf[0], outBuf[0] + n, L); std::copy (outBuf[0], outBuf[0] + n, R); }
        ++pieces;
        blockNs += nowNs() - t0;
        float pk = blockPeak;
        for (uint32_t i = 0; i < n; ++i) pk = std::max (pk, std::max (std::abs (L[i]), std::abs (R[i])));
        blockPeak = pk;
        return st != CLAP_PROCESS_ERROR;
    }
    // end of an audio block (audio thread, after every piece of it): this block's time into the stats
    void endBlock()
    {
        const uint64_t ns = blockNs; blockNs = 0;
        if (blockPeak > stats.peak.load (std::memory_order_relaxed)) stats.peak.store (blockPeak, std::memory_order_relaxed);
        blockPeak = 0.0f;
        stats.sumNs.fetch_add (ns, std::memory_order_relaxed);
        stats.blocks.fetch_add (1, std::memory_order_relaxed);
        if (ns > stats.maxNs.load (std::memory_order_relaxed)) stats.maxNs.store ((uint32_t) std::min<uint64_t> (ns, 0xffffffffu), std::memory_order_relaxed);
    }
    uint64_t blockNsSoFar() const { return blockNs; }
    // UI: the stats since the last call (avg / max us per block, blocks)
    void takeStats (double& avgUs, double& maxUs, uint64_t& blocks)
    {
        const uint64_t s = stats.sumNs.exchange (0), b = stats.blocks.exchange (0);
        const uint32_t m = stats.maxNs.exchange (0);
        blocks = b; avgUs = b ? (double) s / (double) b / 1000.0 : 0.0; maxUs = m / 1000.0;
    }
    float takePeak() { return stats.peak.exchange (0.0f); }      // UI: the output peak since the last call (linear)
    uint64_t pieceCount() const { return pieces; }
    uint64_t errorCount() const { return errors; }
    bool hasFailed() const { return failed; }

    // ---- tear-down handshake (main thread) ---------------------------------------------------------------------------
    void requestStop() { stopReq.store (true, std::memory_order_release); }
    bool stopAcked() const { return stopAck.load (std::memory_order_acquire); }

    // ---- main thread -------------------------------------------------------------------------------------------------
    // main-thread callback, timers, log / restart requests
    void idle()
    {
        if (callbackReq.exchange (false)) plugin->on_main_thread (plugin);
        if (extTimer != nullptr && ! timers.empty())
        {
            const uint32_t now = nowMs();
            for (size_t i = 0; i < timers.size(); ++i)
                if ((int32_t) (now - timers[i].next) >= 0) { timers[i].next = now + timers[i].period; extTimer->on_timer (plugin, timers[i].id); }
        }
        if (restartReq.exchange (false)) plog ("plugin " + desc.name + ": asked for a restart (not done: reselect the plug-in)");
        if (const uint32_t d = logDropped.exchange (0)) plog ("plugin " + desc.name + ": " + std::to_string (d) + " log lines from the audio side dropped");
    }
    // parameters
    const std::vector<Param>& paramList() const { return params; }
    void rescanParams()
    {
        params.clear();
        if (extParams == nullptr) return;
        const uint32_t n = extParams->count (plugin);
        for (uint32_t i = 0; i < n; ++i)
        {
            clap_param_info_t pi {};
            if (! extParams->get_info (plugin, i, &pi)) continue;
            params.push_back ({ pi.id, pi.flags, pi.name, pi.module, pi.min_value, pi.max_value, pi.default_value, pi.cookie });
        }
    }
    const Param* param (clap_id id) const { for (auto& p : params) if (p.id == id) return &p; return nullptr; }
    double value (clap_id id) const
    {
        auto it = shown.find (id);
        if (it != shown.end() && nowMs() - it->second.at < 500) return it->second.v;   // our edit, until the plug-in has it
        double v = 0.0;
        if (extParams != nullptr && extParams->get_value (plugin, id, &v)) return v;
        const Param* p = param (id); return p ? p->def : 0.0;
    }
    std::string valueText (clap_id id, double v) const
    {
        char b[64] = {};
        if (extParams != nullptr && extParams->value_to_text (plugin, id, v, b, sizeof b) && b[0]) return b;
        std::snprintf (b, sizeof b, "%.2f", v); return b;
    }
    void setValue (clap_id id, double v)
    {
        const Param* p = param (id);
        if (p == nullptr) return;
        v = std::max (p->min, std::min (p->max, v));
        if (edits.push ({ id, v, p->cookie })) shown[id] = { v, nowMs() };
    }
    // state
    bool saveState (std::string& out)
    {
        out.clear();
        if (extState == nullptr) return false;
        clap_ostream_t os { &out, [] (const clap_ostream_t* s, const void* b, uint64_t n) -> int64_t
        { static_cast<std::string*> (s->ctx)->append (static_cast<const char*> (b), (size_t) n); return (int64_t) n; } };
        return extState->save (plugin, &os);
    }
    bool loadState (const std::string& in)
    {
        if (extState == nullptr || in.empty()) return false;
        struct R { const std::string* s; size_t at; } r { &in, 0 };
        clap_istream_t is { &r, [] (const clap_istream_t* s, void* b, uint64_t n) -> int64_t
        {
            auto& r = *static_cast<R*> (s->ctx);
            const size_t k = std::min<size_t> ((size_t) n, r.s->size() - r.at);
            std::memcpy (b, r.s->data() + r.at, k); r.at += k; return (int64_t) k;
        } };
        const bool ok = extState->load (plugin, &is);
        shown.clear();                                // the loaded values win over edits still in flight
        rescanParams();
        return ok;
    }
    bool stateDirty() { return dirty.exchange (false); }
    // remote controls (pages of 8: knobs 1-6 = slots 0-5, SHIFT + knobs 5 / 6 = slots 6 / 7)
    uint32_t remotePages() const { return rcPages; }
    bool remotePage (uint32_t i, clap_remote_controls_page_t& out) const { return extRc != nullptr && i < rcPages && extRc->get (plugin, i, &out); }
    int takeSuggestedPage()                                             // a page index the plug-in suggested, -1 none
    {
        const uint32_t id = suggested.exchange (CLAP_INVALID_ID);
        if (id == CLAP_INVALID_ID) return -1;
        clap_remote_controls_page_t pg {};
        for (uint32_t i = 0; i < rcPages; ++i) if (remotePage (i, pg) && pg.page_id == id) return (int) i;
        return -1;
    }
    bool remoteChanged() { const bool c = rcChanged.exchange (false); if (c && extRc) rcPages = extRc->count (plugin); return c; }
    // screen extension (v2, else v1)
    const sixteen_plugin_screen_t* screenV2() const { return screen2; }
    const sixteen_plugin_screen_v1_t* screenV1() const { return screen1; }
    bool redrawRequested() { return redrawReq.exchange (false); }
    const clap_plugin_t* raw() const { return plugin; }

private:
    Instance()
    {
        host.clap_version = CLAP_VERSION;
        host.host_data = this;
        host.name = "SP-16 APP"; host.vendor = "sp16-app"; host.url = ""; host.version = "0.1";
        host.get_extension = &hostExt;
        host.request_restart = [] (const clap_host_t* h) { self (h)->restartReq.store (true); };
        host.request_process = [] (const clap_host_t*) {};             // we process every block anyway
        host.request_callback = [] (const clap_host_t* h) { self (h)->callbackReq.store (true); };
        for (int c = 0; c < 2; ++c) { outPtr[c] = outBuf[c]; inPtr[c] = inBuf[c]; }
        for (auto& p : pend) p.key = -1;
    }
    static Instance* self (const clap_host_t* h) { return static_cast<Instance*> (h->host_data); }

    // host extensions
    static const void* hostExt (const clap_host_t*, const char* id)
    {
        static const clap_host_log_t log_ { [] (const clap_host_t* h, clap_log_severity sev, const char* msg)
        {
            if (! onMain() || tlAudio) { self (h)->logDropped.fetch_add (1); return; }
            plog ("plugin " + self (h)->desc.name + " log[" + std::to_string ((int) sev) + "]: " + (msg ? msg : ""));
        } };
        static const clap_host_thread_check_t tc_ { [] (const clap_host_t*) { return onMain() && ! tlAudio; }, [] (const clap_host_t*) { return tlAudio; } };
        static const clap_host_params_t params_ {
            [] (const clap_host_t* h, clap_param_rescan_flags) { if (onMain()) self (h)->rescanParams(); },
            [] (const clap_host_t*, clap_id, clap_param_clear_flags) {},
            [] (const clap_host_t*) {} };                                  // we process every block: a flush comes anyway
        static const clap_host_state_t state_ { [] (const clap_host_t* h) { self (h)->dirty.store (true); } };
        static const clap_host_latency_t lat_ { [] (const clap_host_t* h) { auto* s = self (h); if (s->extLatency) s->latency = s->extLatency->get (s->plugin); } };
        static const clap_host_timer_support_t timer_ {
            [] (const clap_host_t* h, uint32_t ms, clap_id* id) -> bool
            {
                auto* s = self (h);
                if (! onMain() || id == nullptr) return false;
                *id = s->nextTimer++;
                s->timers.push_back ({ *id, std::max<uint32_t> (ms, 15), nowMs() + std::max<uint32_t> (ms, 15) });   // >= 15 ms
                return true;
            },
            [] (const clap_host_t* h, clap_id id) -> bool
            {
                auto& t = self (h)->timers;
                for (size_t i = 0; i < t.size(); ++i) if (t[i].id == id) { t.erase (t.begin() + (long) i); return true; }
                return false;
            } };
        static const clap_host_thread_pool_t pool_ { [] (const clap_host_t* h, uint32_t n) -> bool
        {   // serially, on the calling audio thread (allowed: the host may run the tasks in sequence)
            auto* s = self (h);
            if (s->extPool == nullptr || ! tlAudio) return false;
            for (uint32_t i = 0; i < n; ++i) s->extPool->exec (s->plugin, i);
            return true;
        } };
        static const clap_host_remote_controls_t rc_ {
            [] (const clap_host_t* h) { self (h)->rcChanged.store (true); },
            [] (const clap_host_t* h, clap_id page) { self (h)->suggested.store (page); } };
        static const clap_host_audio_ports_t ap_ { [] (const clap_host_t*, uint32_t) { return false; }, [] (const clap_host_t*, uint32_t) {} };
        static const clap_host_note_ports_t np_ { [] (const clap_host_t*) -> uint32_t { return CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; },
                                                  [] (const clap_host_t*, uint32_t) {} };
        static const sixteen_host_screen_t scr_ { sizeof (sixteen_host_screen_t), SIXTEEN_SCREEN_VERSION,
                                                  [] (const void* h) { self (static_cast<const clap_host_t*> (h))->redrawReq.store (true); } };
        if (id == nullptr) return nullptr;
        if (! std::strcmp (id, CLAP_EXT_LOG)) return &log_;
        if (! std::strcmp (id, CLAP_EXT_THREAD_CHECK)) return &tc_;
        if (! std::strcmp (id, CLAP_EXT_PARAMS)) return &params_;
        if (! std::strcmp (id, CLAP_EXT_STATE)) return &state_;
        if (! std::strcmp (id, CLAP_EXT_LATENCY)) return &lat_;
        if (! std::strcmp (id, CLAP_EXT_TIMER_SUPPORT)) return &timer_;
        if (! std::strcmp (id, CLAP_EXT_THREAD_POOL)) return &pool_;
        if (! std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS) || ! std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS_COMPAT)) return &rc_;
        if (! std::strcmp (id, CLAP_EXT_AUDIO_PORTS)) return &ap_;
        if (! std::strcmp (id, CLAP_EXT_NOTE_PORTS)) return &np_;
        if (! std::strcmp (id, SIXTEEN_EXT_SCREEN_HOST)) return &scr_;
        return nullptr;
    }

    template <typename T> const T* ext (const char* id, const char* compat = nullptr)
    {
        const void* p = plugin->get_extension (plugin, id);
        if (p == nullptr && compat != nullptr) p = plugin->get_extension (plugin, compat);
        return static_cast<const T*> (p);
    }
    void queryExtensions()
    {
        extParams = ext<clap_plugin_params_t> (CLAP_EXT_PARAMS);
        extState = ext<clap_plugin_state_t> (CLAP_EXT_STATE);
        extTimer = ext<clap_plugin_timer_support_t> (CLAP_EXT_TIMER_SUPPORT);
        extPool = ext<clap_plugin_thread_pool_t> (CLAP_EXT_THREAD_POOL);
        extRc = ext<clap_plugin_remote_controls_t> (CLAP_EXT_REMOTE_CONTROLS, CLAP_EXT_REMOTE_CONTROLS_COMPAT);
        extLatency = ext<clap_plugin_latency_t> (CLAP_EXT_LATENCY);
        screen2 = ext<sixteen_plugin_screen_t> (SIXTEEN_EXT_SCREEN);
        if (screen2 != nullptr && (screen2->struct_size < offsetof (sixteen_plugin_screen_t, selector_push) + sizeof (void*) || screen2->render == nullptr)) screen2 = nullptr;
        if (screen2 == nullptr) screen1 = ext<sixteen_plugin_screen_v1_t> (SIXTEEN_EXT_SCREEN_V1);
        if (extRc != nullptr) rcPages = extRc->count (plugin);
        if (extLatency != nullptr) latency = extLatency->get (plugin);
        rescanParams();
        // audio ports: the first output port is the main out (1 or 2 channels used), every other port gets scratch
        audioIns = audioOuts = 0; outCh = 2;
        if (auto* ap = ext<clap_plugin_audio_ports_t> (CLAP_EXT_AUDIO_PORTS))
        {
            for (int isIn = 0; isIn < 2; ++isIn)
            {
                const uint32_t n = std::min<uint32_t> (ap->count (plugin, isIn != 0), kPorts);
                for (uint32_t i = 0; i < n; ++i)
                {
                    clap_audio_port_info_t pi {};
                    if (! ap->get (plugin, i, isIn != 0, &pi)) continue;
                    const uint32_t ch = std::max<uint32_t> (1, std::min<uint32_t> (pi.channel_count, kPortCh));
                    clap_audio_buffer_t& b = isIn ? inPorts[audioIns] : outPorts[audioOuts];
                    b = {};
                    b.channel_count = ch;
                    float** ptr = isIn ? inPtrs[audioIns] : outPtrs[audioOuts];
                    for (uint32_t c = 0; c < ch; ++c)
                        ptr[c] = (isIn ? audioIns : audioOuts) == 0 && c < 2 ? (isIn ? inBuf[c] : outBuf[c]) : scratch[(isIn ? 0 : 1)][std::min<uint32_t> (c, kPortCh - 1)];
                    b.data32 = ptr;
                    if (! isIn && audioOuts == 0) outCh = ch;
                    (isIn ? audioIns : audioOuts)++;
                }
            }
        }
        else { audioOuts = 1; outPorts[0] = {}; outPorts[0].channel_count = 2; outPtrs[0][0] = outBuf[0]; outPtrs[0][1] = outBuf[1]; outPorts[0].data32 = outPtrs[0]; }
        if (auto* np = ext<clap_plugin_note_ports_t> (CLAP_EXT_NOTE_PORTS))
        {
            noteInPorts = np->count (plugin, true);
            clap_note_port_info_t ni {};
            if (noteInPorts > 0 && np->get (plugin, 0, true, &ni))
                midiDialect = ! (ni.supported_dialects & CLAP_NOTE_DIALECT_CLAP) && (ni.supported_dialects & CLAP_NOTE_DIALECT_MIDI);
        }
    }

    static void head (clap_event_header_t& h, uint16_t type, uint32_t size, uint32_t time)
    {
        h.size = size; h.time = time; h.space_id = CLAP_CORE_EVENT_SPACE_ID; h.type = type; h.flags = 0;
    }
    void sendNote (uint16_t type, int key, double vel, uint32_t time)
    {
        if (midiDialect)
        {
            clap_event_midi_t e {}; head (e.header, CLAP_EVENT_MIDI, sizeof e, time);
            e.port_index = 0; e.data[0] = (uint8_t) (type == CLAP_EVENT_NOTE_ON ? 0x90 : 0x80); e.data[1] = (uint8_t) key;
            e.data[2] = (uint8_t) (type == CLAP_EVENT_NOTE_ON ? std::max (1, std::min (127, (int) std::lround (vel * 127.0))) : 0);
            ev.push (e);
            return;
        }
        clap_event_note_t e {}; head (e.header, type, sizeof e, time);
        e.note_id = -1; e.port_index = 0; e.channel = 0; e.key = (int16_t) key; e.velocity = vel;
        ev.push (e);
    }
    void midi (uint8_t s, uint8_t a, uint8_t b) { clap_event_midi_t e {}; head (e.header, CLAP_EVENT_MIDI, sizeof e, 0); e.data[0] = s; e.data[1] = a; e.data[2] = b; ev.push (e); }

    clap_host_t host {};
    Library* lib = nullptr;
    Desc desc;
    const clap_plugin_t* plugin = nullptr;
    const clap_plugin_params_t* extParams = nullptr;
    const clap_plugin_state_t* extState = nullptr;
    const clap_plugin_timer_support_t* extTimer = nullptr;
    const clap_plugin_thread_pool_t* extPool = nullptr;
    const clap_plugin_remote_controls_t* extRc = nullptr;
    const clap_plugin_latency_t* extLatency = nullptr;
    const sixteen_plugin_screen_t* screen2 = nullptr;
    const sixteen_plugin_screen_v1_t* screen1 = nullptr;
    double sampleRate = 44100.0;
    uint32_t maxFrames = kMaxFrames, createMs = 0, rcPages = 0, latency = 0, noteInPorts = 0;
    bool active = false, midiDialect = false;
    std::vector<Param> params;
    struct Shown { double v; uint32_t at; };
    std::map<clap_id, Shown> shown;
    struct Timer { clap_id id; uint32_t period, next; };
    std::vector<Timer> timers;
    clap_id nextTimer = 1;
    std::atomic<bool> callbackReq { false }, restartReq { false }, dirty { false }, redrawReq { true }, rcChanged { false };
    std::atomic<uint32_t> suggested { CLAP_INVALID_ID }, logDropped { 0 };
    std::atomic<bool> stopReq { false }, stopAck { false };
    // audio side
    struct ParamEdit { clap_id id; double value; void* cookie; };
    Ring<ParamEdit, 256> edits;
    InEvents ev;
    OutEvents outEv;
    struct Pending { int key; int64_t left; };
    Pending pend[64] {};
    uint8_t held[128] {};
    static constexpr uint32_t kPorts = 4, kPortCh = 8;
    uint32_t audioIns = 0, audioOuts = 0, outCh = 2;
    clap_audio_buffer_t inPorts[kPorts] {}, outPorts[kPorts] {};
    float* inPtrs[kPorts][kPortCh] {};
    float* outPtrs[kPorts][kPortCh] {};
    float* outPtr[2] {}; float* inPtr[2] {};
    alignas(16) float outBuf[2][kMaxFrames] {};
    alignas(16) float inBuf[2][kMaxFrames] {};
    alignas(16) float scratch[2][kPortCh][kMaxFrames] {};
    int64_t steady = 0;
    bool started = false, failed = false;
    uint64_t blockNs = 0, pieces = 0, errors = 0;
    float blockPeak = 0.0f;
    Stats stats;
};
}
