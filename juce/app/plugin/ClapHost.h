// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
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
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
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
#include "../Simd.h"                                       // [optaudio]
#include "clap/clap/clap.h"
#include "clap/clap/ext/draft/transport-control.h"   // [transportctl] not in clap.h (a draft)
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

// [transportctl] clap.transport-control: what a plug-in asked for (the latest request wins until the UI thread takes it)
enum TcOp : uint8_t { TcNone = 0, TcStart, TcStop, TcContinue, TcPause, TcToggle };
inline const char* tcOpName (int op)
{
    static const char* n[6] = { "none", "request_start", "request_stop", "request_continue", "request_pause", "request_toggle_play" };
    return op >= 0 && op < 6 ? n[op] : "?";
}
// the requests we take but do not act on (bits), logged once per instance
enum TcIgnored : uint32_t { TcJump = 1u, TcLoopRegion = 2u, TcToggleLoop = 4u, TcEnableLoop = 8u, TcRecord = 16u, TcToggleRecord = 32u,
                            TcTempo = 64u, TcTimeSig = 128u };
// every id a plug-in may ask for: /2 = the vendored 1.2.10 header; /1 and draft/0 (older CLAP) are prefixes of the same
// struct (same order, /2 only adds request_tempo + request_time_signature at the end), so one table serves all three
inline bool isTransportControlId (const char* id)
{
    return ! std::strcmp (id, CLAP_EXT_TRANSPORT_CONTROL) || ! std::strcmp (id, "clap.transport-control/1")
        || ! std::strcmp (id, "clap.transport-control.draft/0");
}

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
    int users = 0;                                     // [sp16conf] live instances (SPEC 10.1: deinit after the last)
    bool inited = false;                               // [sp16conf] entry->init succeeded, deinit not yet called
    bool ok() const { return factory != nullptr; }
};

// [sp16conf] SPEC 1.3 / 1.4 (sp16plugins, MIT): before dlopen on the unit, the file's ELF header must be a 32-bit
// little-endian ARM shared object, EABI version 5, with the float calling convention of this app (stock build:
// softfp, no EF_ARM_ABI_FLOAT_HARD; the 6.12 hard-float build: hard-float only, so a SPEC plug-in is refused there:
// its float arguments would arrive in the wrong registers). A file that breaks it is refused with the reason, never
// loaded. Pure function of the bytes (Mac tests feed made-up headers); the kit's conformance/check/elf_check.cpp reads
// much more (symbols, glibc versions, build attributes) - here only what decides whether dlopen is safe.
inline bool elfHeaderOk (const unsigned char* b, size_t n, bool wantHardFloat, std::string& why)
{
    auto u16 = [&] (size_t o) { return (uint32_t) b[o] | (uint32_t) b[o + 1] << 8; };
    auto u32 = [&] (size_t o) { return u16 (o) | u16 (o + 2) << 16; };
    if (n < 52 || b[0] != 0x7f || b[1] != 'E' || b[2] != 'L' || b[3] != 'F') { why = "not an ELF file"; return false; }
    if (b[4] != 1) { why = b[4] == 2 ? "64-bit ELF (the unit runs 32-bit ARM)" : "not a 32-bit ELF"; return false; }
    if (b[5] != 1) { why = "big-endian ELF"; return false; }
    if (u16 (18) != 40) { why = "not built for ARM (ELF machine " + std::to_string (u16 (18)) + ")"; return false; }
    if (u16 (16) != 3) { why = "not a shared object (ELF type " + std::to_string (u16 (16)) + ")"; return false; }
    const uint32_t flags = u32 (36);
    if ((flags & 0xff000000u) != 0x05000000u) { why = "not ARM EABI version 5"; return false; }
    const bool hard = (flags & 0x400u) != 0;                                  // EF_ARM_ABI_FLOAT_HARD
    if (hard != wantHardFloat)
    {
        why = hard ? "built hard-float (the SP-16 plug-in ABI is softfp)" : "built softfp: this hard-float (6.12) build of the app cannot call it";
        return false;
    }
    return true;
}
inline bool elfFileOk (const std::string& path, bool wantHardFloat, std::string& why)
{
    unsigned char b[52] {};
    FILE* f = std::fopen (path.c_str(), "rb");
    if (f == nullptr) { why = "cannot read the file"; return false; }
    const size_t n = std::fread (b, 1, sizeof b, f);
    std::fclose (f);
    return elfHeaderOk (b, n, wantHardFloat, why);
}
#if defined (__arm__)
constexpr bool kCheckElf = true;
#if defined (__ARM_PCS_VFP)
constexpr bool kHardFloat = true;
#else
constexpr bool kHardFloat = false;
#endif
#else
constexpr bool kCheckElf = false, kHardFloat = false;   // Mac tests: Mach-O plug-ins, no check
#endif
inline std::map<std::string, std::unique_ptr<Library>>& libraries() { static std::map<std::string, std::unique_ptr<Library>> m; return m; }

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
    auto& slot = libraries()[path];
    if (slot) return *slot;
    slot = std::make_unique<Library>();
    auto& L = *slot;
    L.path = path;
    const uint64_t t0 = nowNs();
    if (kCheckElf && ! elfFileOk (path, kHardFloat, L.error)) { L.error = "refused (SPEC 1.3): " + L.error; plog ("plugin: " + path + " " + L.error); return L; }   // [sp16conf] 1.4
    L.dl = dlopen (path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (L.dl == nullptr) { const char* e = dlerror(); L.error = std::string ("dlopen: ") + (e ? e : "?"); return L; }
    L.entry = static_cast<const clap_plugin_entry_t*> (dlsym (L.dl, "clap_entry"));
    if (L.entry == nullptr) { L.error = "no clap_entry"; return L; }
    if (! clap_version_is_compatible (L.entry->clap_version)) { L.error = "CLAP version " + std::to_string (L.entry->clap_version.major) + "." + std::to_string (L.entry->clap_version.minor); L.entry = nullptr; return L; }
    if (L.entry->init == nullptr || ! L.entry->init (path.c_str())) { L.error = "entry init failed"; L.entry = nullptr; return L; }
    L.inited = true;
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
// [sp16conf] SPEC 10.1: pair clap_entry.init with deinit once the last user is done (the rack going away: app quit).
// Libraries with live instances stay. The library itself stays mapped (no dlclose: C++ statics at exit, see the top);
// a later openLibrary of the same path calls init again (matched pairs are allowed).
inline void closeLibraries()
{
    auto& m = libraries();
    for (auto it = m.begin(); it != m.end();)
    {
        auto& L = *it->second;
        if (L.users > 0) { ++it; continue; }
        if (L.inited && L.entry != nullptr && L.entry->deinit != nullptr) L.entry->deinit();
        L.inited = false;
        it = m.erase (it);
    }
}

// ---- [sp16conf] SPEC 7.2 params-v1: the state of a plug-in with clap.params but without clap.state -------------------
// writer: "params-v1:[[id,value],...]", ids as integers, values with the fewest of 15..17 significant digits that read
// back as the same double (byte-stable), non-finite values left out
inline std::string paramsV1Write (const std::vector<std::pair<uint32_t, double>>& v)
{
    std::string s = "params-v1:[";
    bool first = true;
    for (auto& [id, x] : v)
    {
        if (! std::isfinite (x)) continue;
        char b[40];
        for (int p = 15; p <= 17; ++p) { std::snprintf (b, sizeof b, "%.*g", p, x); if (std::strtod (b, nullptr) == x) break; }
        for (char* c = b; *c; ++c) if (*c == ',') *c = '.';                // a locale with a decimal comma
        if (! first) s += ",";
        s += "[" + std::to_string (id) + "," + b + "]";
        first = false;
    }
    return s + "]";
}
// reader: any JSON whitespace and number form; false = malformed (refused in full). Pairs with a fractional or
// out-of-range id are dropped here; unknown / read-only ids and clamping are the caller's (it knows the parameters).
inline bool paramsV1Read (const std::string& text, std::vector<std::pair<uint32_t, double>>& out)
{
    out.clear();
    static const char pre[] = "params-v1:";
    if (text.compare (0, sizeof pre - 1, pre) != 0) return false;
    const char* p = text.c_str() + sizeof pre - 1;
    const char* end = text.c_str() + text.size();
    auto ws = [&] { while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p; };
    auto num = [&] (double& d) -> bool
    {   // a JSON number: -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
        const char* s = p;
        if (p < end && *p == '-') ++p;
        if (p >= end || ! std::isdigit ((unsigned char) *p)) return false;
        if (*p == '0') ++p; else while (p < end && std::isdigit ((unsigned char) *p)) ++p;
        if (p < end && *p == '.') { ++p; if (p >= end || ! std::isdigit ((unsigned char) *p)) return false; while (p < end && std::isdigit ((unsigned char) *p)) ++p; }
        if (p < end && (*p == 'e' || *p == 'E')) { ++p; if (p < end && (*p == '+' || *p == '-')) ++p; if (p >= end || ! std::isdigit ((unsigned char) *p)) return false; while (p < end && std::isdigit ((unsigned char) *p)) ++p; }
        std::string tok (s, p);
        d = std::strtod (tok.c_str(), nullptr);                         // overflow: +-HUGE_VAL, clamped by the caller
        return true;
    };
    ws();
    if (p >= end || *p != '[') return false;
    ++p; ws();
    if (p < end && *p == ']') { ++p; ws(); return p == end; }
    for (;;)
    {
        ws();
        if (p >= end || *p != '[') return false;
        ++p; ws();
        double id, v;
        if (! num (id)) return false;
        ws(); if (p >= end || *p != ',') return false; ++p; ws();
        if (! num (v)) return false;
        ws(); if (p >= end || *p != ']') return false; ++p; ws();
        if (id == std::floor (id) && id >= 0.0 && id <= 4294967294.0) out.push_back ({ (uint32_t) id, v });
        if (p < end && *p == ',') { ++p; continue; }
        if (p < end && *p == ']') { ++p; ws(); return p == end; }
        return false;
    }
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
    // an event at time t, kept in time order (equal times: in push order; [multitrack] a note-off goes before the
    // note-ons of other notes at the same time, so a part's retrigger of a key is never cut by its own previous
    // note-off; never before the note-on of its own (key, channel): an on + off in one frame stays on, off)
    template <typename E> bool push (const E& e)
    {
        if (n >= kCap) { ++dropped; return false; }
        uint32_t at = n;
        const auto* ei = reinterpret_cast<const Item*> (&e);
        const bool off = isOff (e.header, ei);
        while (at > 0 && (items[at - 1].h.time > e.header.time
                          || (off && items[at - 1].h.time == e.header.time && isOn (items[at - 1]) && ! sameNote (items[at - 1], *ei))))
        { items[at] = items[at - 1]; --at; }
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
    // [plugnotes] the keys of the note-ons / note-offs delivered in this call (time < frames), for the echo guard
    void deliveredKeys (uint32_t frames, uint16_t on[128], uint16_t off[128]) const   // [plugnotes] bit c = channel c
    {
        std::memset (on, 0, 128 * sizeof on[0]); std::memset (off, 0, 128 * sizeof off[0]);
        for (uint32_t i = 0; i < n && items[i].h.time < frames; ++i)
        {
            const auto& h = items[i].h;
            if (h.space_id != CLAP_CORE_EVENT_SPACE_ID) continue;
            if (h.type == CLAP_EVENT_NOTE_ON || h.type == CLAP_EVENT_NOTE_OFF)
            {
                const int k = items[i].note.key, c = items[i].note.channel < 0 ? 0 : items[i].note.channel & 15;
                if (k >= 0 && k < 128) (h.type == CLAP_EVENT_NOTE_ON ? on : off)[k] |= (uint16_t) (1u << c);
            }
            else if (h.type == CLAP_EVENT_MIDI)
            {
                const int st = items[i].midi.data[0] & 0xF0, k = items[i].midi.data[1] & 0x7F, c = items[i].midi.data[0] & 0x0F;
                if (st == 0x90 && (items[i].midi.data[2] & 0x7F) > 0) on[k] |= (uint16_t) (1u << c); else if (st == 0x80 || st == 0x90) off[k] |= (uint16_t) (1u << c);
            }
        }
    }
    void setVisible (uint32_t k) { visible = k; }
private:
    union Item
    {
        clap_event_header_t h;
        clap_event_note_t note;
        clap_event_midi_t midi;
        clap_event_param_value_t param;
        clap_event_note_expression_t expr;                         // [plugnotes] pressure
    };
    static bool isOn (const Item& i)
    {
        if (i.h.space_id != CLAP_CORE_EVENT_SPACE_ID) return false;
        if (i.h.type == CLAP_EVENT_NOTE_ON) return true;
        return i.h.type == CLAP_EVENT_MIDI && (i.midi.data[0] & 0xF0) == 0x90 && (i.midi.data[2] & 0x7F) != 0;
    }
    static bool sameNote (const Item& a, const Item& b)          // [multitrack] (key, channel) of two note events
    {
        auto kc = [] (const Item& i, int& k, int& c)
        {
            if (i.h.type == CLAP_EVENT_MIDI) { k = i.midi.data[1] & 0x7F; c = i.midi.data[0] & 0x0F; }
            else { k = i.note.key; c = i.note.channel < 0 ? 0 : i.note.channel & 15; }
        };
        int ka, ca, kb, cb; kc (a, ka, ca); kc (b, kb, cb);
        return ka == kb && ca == cb;
    }
    static bool isOff (const clap_event_header_t& h, const Item* i)
    {
        if (h.space_id != CLAP_CORE_EVENT_SPACE_ID) return false;
        if (h.type == CLAP_EVENT_NOTE_OFF) return true;
        if (h.type != CLAP_EVENT_MIDI || h.size < sizeof (clap_event_midi_t)) return false;
        const int st = i->midi.data[0] & 0xF0;
        return st == 0x80 || (st == 0x90 && (i->midi.data[2] & 0x7F) == 0);
    }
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

// [plugnotes] a note the plug-in sent on its note-out port (CLAP_EVENT_NOTE_ON / NOTE_OFF, or MIDI 0x9n / 0x8n): frame =
// sample of the engine block (the piece start + the event's time), velocity 0..127 (0 = off) and the plug-in's own
// velocity 0..1 at 16 bits (vel16, 0..65535), its channel 0..15 (multi-part plug-ins: one channel per part)
struct OutNote { uint32_t frame; uint16_t vel16; uint8_t key, vel, on, channel; };

class OutEvents                                   // accepted and counted (param values from touch gestures, note ends)
{                                                 // [plugnotes] + the plug-in's output notes, for this process() call
public:
    OutEvents() { iface.ctx = this; iface.try_push = &pushFn; }
    const clap_output_events_t* list() const { return &iface; }
    uint64_t params = 0, other = 0, notes = 0;
    static constexpr uint32_t kNotes = 128;
    OutNote note[kNotes] {};
    uint32_t nNotes = 0, dropped = 0;
private:
    clap_output_events_t iface {};
    void addNote (uint32_t t, int key, double vel01, bool on, int ch)
    {
        if (key < 0 || key > 127) return;
        if (nNotes >= kNotes) { ++dropped; return; }
        const double v = std::max (0.0, std::min (1.0, vel01));
        note[nNotes++] = { t, (uint16_t) (on ? std::max (1L, std::lround (v * 65535.0)) : 0L), (uint8_t) key,
                           (uint8_t) (on ? std::max (1, std::min (127, (int) std::lround (v * 127.0))) : 0), (uint8_t) (on ? 1 : 0), (uint8_t) (ch & 15) };
        ++notes;
    }
    static bool pushFn (const clap_output_events_t* l, const clap_event_header_t* e)
    {
        auto* s = static_cast<OutEvents*> (l->ctx);
        if (e == nullptr || e->space_id != CLAP_CORE_EVENT_SPACE_ID) { ++s->other; return true; }
        if (e->type == CLAP_EVENT_PARAM_VALUE) ++s->params;
        else if ((e->type == CLAP_EVENT_NOTE_ON || e->type == CLAP_EVENT_NOTE_OFF) && e->size >= sizeof (clap_event_note_t))
        {
            const auto* n = reinterpret_cast<const clap_event_note_t*> (e);
            const bool on = e->type == CLAP_EVENT_NOTE_ON && n->velocity > 0.0;
            s->addNote (e->time, n->key, n->velocity, on, n->channel < 0 ? 0 : n->channel);
        }
        else if (e->type == CLAP_EVENT_MIDI && e->size >= sizeof (clap_event_midi_t))
        {
            const auto* m = reinterpret_cast<const clap_event_midi_t*> (e);
            const int st = m->data[0] & 0xF0;
            if (st == 0x90 || st == 0x80) s->addNote (e->time, m->data[1] & 0x7F, (m->data[2] & 0x7F) / 127.0, st == 0x90 && (m->data[2] & 0x7F) > 0, m->data[0] & 0x0F);
            else ++s->other;
        }
        else ++s->other;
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
    uint32_t size() const { return wr.load (std::memory_order_acquire) - rd.load (std::memory_order_acquire); }   // [sp16conf]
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

    // main thread: create, init, extensions, ports, parameters, [sp16conf] the saved state (SPEC 7.4: before activating;
    // clap.state bytes or 7.2 params-v1 text; *stateOk = it loaded), activate at sr with 1..64 frames (SPEC 3.2; our
    // engine pieces of up to maxFrames are split into calls of at most 64), the latency (3.6). nullptr + err
    static std::unique_ptr<Instance> create (Library& lib, const std::string& id, double sr, std::string& err, uint32_t maxFrames = kMaxFrames,
                                             const std::string* state = nullptr, bool* stateOk = nullptr)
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
        ++lib.users; in->counted = true;                                  // [sp16conf] 10.1
        if (! in->plugin->init (in->plugin)) { err = "init failed"; in->plugin->destroy (in->plugin); in->plugin = nullptr; return nullptr; }
        in->queryExtensions();
        if (state != nullptr && ! state->empty())
        {
            const bool ok = in->loadState (*state);
            if (stateOk != nullptr) *stateOk = ok;
        }
        if (! in->plugin->activate (in->plugin, sr, 1, in->actFrames())) { err = "activate failed"; return nullptr; }
        in->active.store (true, std::memory_order_release);
        in->readLatency();
        in->createMs = (uint32_t) ((nowNs() - t0) / 1000000ull);
        return in;
    }
    ~Instance()                                       // main thread, after the engine let go of it
    {
        if (counted && lib != nullptr) --lib->users;
        if (plugin == nullptr) return;
        if (started)                                  // the audio side never got to stop it (no audio running)
        {
            tlAudio = true; stopNow(); tlAudio = false;
        }
        if (active.load()) plugin->deactivate (plugin);
        plugin->destroy (plugin);
    }
    static constexpr uint32_t kPluginFrames = 64;    // [sp16conf] SPEC 3.2: activate (rate, 1, 64), process 1..64
    uint32_t actFrames() const { return std::min (maxFrames, kPluginFrames); }
    uint32_t latencyFrames() const { return latency; }
    // [sp16conf] SPEC 12 BYPASS (any thread sets it; the audio side acts in its next call): not heard, no notes, an
    // instrument choked in the first block, an effect crossfaded to its input over one block; parameter edits, the
    // state and process() go on (tails and internal sequencers keep their place; its note output is dropped)
    void setBypass (bool on) { bypassReq.store (on, std::memory_order_relaxed); }
    bool bypassed() const { return bypassReq.load (std::memory_order_relaxed); }
    uint32_t restartCount() const { return restarts; }
    bool restartPending() const { return restartReq.load() && (int32_t) (nowMs() - restartRetryAt) >= 0; }   // [sp16conf] backs off after a miss
    // [sp16conf] SPEC 3.6: honour request_restart (main thread, PluginRack::tick): the audio side stops the plug-in
    // (stop_processing + reset: nothing held, 4.6) and acks; then deactivate, audio ports, note ports, parameters again,
    // activate, the latency again; the audio side starts it on its next call. waitBlock waits one audio block (empty:
    // no audio running, the stop is done here). False when the audio side did not let go in time (tried again later).
    bool restart (const std::function<void()>& waitBlock)
    {
        restartReq.store (false);
        if (plugin == nullptr) return false;
        requestStop();
        if (waitBlock) for (int k = 0; k < 8 && ! stopAcked(); ++k) waitBlock();
        if (! stopAcked())
        {
            if (waitBlock)
            {   // the audio side did not take the instance (a held track is not rendered): try again in 0.5 s
                stopReq.store (false, std::memory_order_release); restartReq.store (true); restartRetryAt = nowMs() + 500;
                return false;
            }
            if (started) { tlAudio = true; stopNow(); tlAudio = false; }
        }
        if (active.load()) { active.store (false, std::memory_order_release); plugin->deactivate (plugin); }
        queryPorts();
        rescanParams();
        if (extRc != nullptr) rcPages = extRc->count (plugin);
        const bool ok = plugin->activate (plugin, sampleRate, 1, actFrames());
        if (ok) { readLatency(); failed = false; active.store (true, std::memory_order_release); } else failed = true;   // 10.4: activated again
        ++restarts;
        plog ("plugin " + desc.name + ": restarted on its request" + (ok ? ", latency " + std::to_string (latency) : ": activate FAILED"));
        stopAck.store (false, std::memory_order_release);
        stopReq.store (false, std::memory_order_release);
        return ok;
    }

    const Desc& info() const { return desc; }
    const clap_plugin_t* clapPlugin() const { return plugin; }   // [instruments] engines/E16Clap.h instrumentOf
    const std::string& file() const { return lib->path; }
    bool isEffect() const { return desc.effect && ! desc.instrument; }
    uint32_t createMillis() const { return createMs; }
    std::string summary() const
    {
        std::string s = "in " + std::to_string (audioIns) + " ports / out " + std::to_string (audioOuts) + " ports (" + std::to_string (outCh) + " ch main), notes "
                       + (noteInPorts == 0 ? "none" : midiDialect ? "MIDI" : "CLAP") + (noteOutPorts > 0 ? " (+ note out)" : "") + ", " + std::to_string (params.size()) + " params, "
                      + std::to_string (rcPages) + " remote pages, latency " + std::to_string (latency) + ", ext:";
        if (extParams) s += " params"; if (extState) s += " state"; if (extTimer) s += " timer"; if (extPool) s += " thread-pool";
        if (extRc) s += " remote-controls"; if (extLatency) s += " latency"; if (screen2) s += " screen/2"; else if (screen1) s += " screen/1";
        return s;
    }

    // ---- audio thread ----------------------------------------------------------------------------------------------
    // notes go into the next process() call at frame `at` (0 = its start; [plugnotes] a later frame of the coming pieces:
    // the event list carries it over); gateFrames > 0: its note-off follows that many frames after the note-on
    // [plugnotes] ch = the CLAP channel (0 for pads / MIDI IN / plain steps; a captured note keeps the plug-in's own)
    void noteOn (int key, double vel, int64_t gateFrames, uint32_t at = 0, int ch = 0)
    {
        if (bypassNow) return;                                         // [sp16conf] SPEC 12.1: no notes while bypassed
        key = std::max (0, std::min (127, key)); ch &= 15;
        if (midiDialect)                              // [sp16conf] SPEC 4.4: one MIDI note-off for each note-on - a key
        {                                             // still sounding ends first (same frame, off before on)
            bool sounding = (held[key] >> ch & 1u) != 0;
            for (auto& p : pend) sounding = sounding || (p.key == key && p.ch == ch);
            if (sounding) { sendNote (CLAP_EVENT_NOTE_OFF, key, 0.0, at, ch); held[key] &= (uint16_t) ~(1u << ch); }
        }
        sendNote (CLAP_EVENT_NOTE_ON, key, vel, at, ch);
        for (auto& p : pend) if (p.key == key && p.ch == ch) p.key = -1;   // a retrigger: the older gate no longer ends it
        if (gateFrames > 0)
        {
            for (auto& p : pend) if (p.key < 0) { p.key = key; p.ch = ch; p.left = gateFrames + at; pendAny = true; return; }
            sendNote (CLAP_EVENT_NOTE_OFF, key, 0.0, at, ch);         // no room: as short as possible
        }
        else held[key] |= (uint16_t) (1u << ch);
    }
    void noteOff (int key, uint32_t at = 0, int ch = 0)
    {
        key = std::max (0, std::min (127, key)); ch &= 15;
        if (held[key] >> ch & 1u) { held[key] &= (uint16_t) ~(1u << ch); sendNote (CLAP_EVENT_NOTE_OFF, key, 0.0, at, ch); }
    }
    // [plugnotes] channel pressure 0..1 (MIDI IN pressure on the track): CLAP note expression PRESSURE on every key it
    // holds (key -1), MIDI dialect: channel pressure. [multitrack] ch = the CLAP channel (a part); -1 = every channel
    void pressure (double v, int ch = -1)
    {
        if (bypassNow) return;                                         // [sp16conf] 12.1
        if (! noteSink) return;                                        // [sp16conf] 4.1
        v = std::max (0.0, std::min (1.0, v));
        if (midiDialect) { midi ((uint8_t) (0xD0 | (ch < 0 ? 0 : ch & 15)), (uint8_t) std::lround (v * 127.0), 0); return; }
        clap_event_note_expression_t e {}; head (e.header, CLAP_EVENT_NOTE_EXPRESSION, sizeof e, 0);
        e.expression_id = CLAP_NOTE_EXPRESSION_PRESSURE; e.note_id = -1; e.port_index = (int16_t) notePort; e.channel = (int16_t) (ch < 0 ? -1 : ch & 15); e.key = -1; e.value = v;
        ev.push (e);
    }
    // [multitrack] MIDI IN pitch bend of a NOTES TO track on its channel: raw 0..16383 (8192 = centre). CLAP dialect: note
    // expression TUNING on every key of the channel, +-2 semitones (the MIDI default range); MIDI dialect: 0xEn as it came.
    void bend (int raw, int ch)
    {
        if (bypassNow) return;                                         // [sp16conf] 12.1
        if (! noteSink) return;                                        // [sp16conf] 4.1
        raw = std::max (0, std::min (16383, raw)); ch &= 15;
        if (midiDialect) { midi ((uint8_t) (0xE0 | ch), (uint8_t) (raw & 0x7f), (uint8_t) (raw >> 7)); return; }
        clap_event_note_expression_t e {}; head (e.header, CLAP_EVENT_NOTE_EXPRESSION, sizeof e, 0);
        e.expression_id = CLAP_NOTE_EXPRESSION_TUNING; e.note_id = -1; e.port_index = (int16_t) notePort; e.channel = (int16_t) ch; e.key = -1;
        e.value = (raw - 8192) / 8192.0 * 2.0;
        ev.push (e);
    }
    // [multitrack] end (key, ch) now whether it is held or a step gate still running (MUTE of a NOTES TO track: its notes
    // only; releaseAll would end every part's)
    void noteEnd (int key, uint32_t at, int ch)
    {
        key = std::max (0, std::min (127, key)); ch &= 15;
        bool sent = false;
        if (held[key] >> ch & 1u) { held[key] &= (uint16_t) ~(1u << ch); sendNote (CLAP_EVENT_NOTE_OFF, key, 0.0, at, ch); sent = true; }
        for (auto& p : pend) if (p.key == key && p.ch == ch) { if (! sent) sendNote (CLAP_EVENT_NOTE_OFF, key, 0.0, at, ch); sent = true; p.key = -1; }
    }
    // [plugnotes] the plug-in's output notes of this engine block (audio thread, after every piece; renderJob stamped the
    // piece start). Notes that echo what this host sent in are already gone (echo guard in process). Returns the count.
    uint32_t takeOutNotes (OutNote* dst, uint32_t max)
    {
        const uint32_t k = std::min (max, blockOutN);
        std::copy (blockOut, blockOut + k, dst);
        blockOutN = 0;
        return k;
    }
    uint32_t outNoteDrops() const { return outDrops; }
    uint64_t inEventDrops() const { return ev.dropped; }              // [multitrack] input events past InEvents::kCap
    uint32_t echoesDropped() const { return echoDrops; }
    uint32_t noteOutPortCount() const { return noteOutPorts; }
    void setPieceAt (uint32_t frame) { pieceAt = frame; }
    void setEchoGuard (bool on) { echoGuard = on; }                   // tests: off = every output note passes
    void releaseHeld() { for (int k = 0; k < 128; ++k) if (held[k]) { offHeld (k); } }   // pad up
    void releaseAll()                                                  // transport stop: every note this host started
    {
        for (int k = 0; k < 128; ++k) if (held[k]) offHeld (k);
        for (auto& p : pend) if (p.key >= 0) { sendNote (CLAP_EVENT_NOTE_OFF, p.key, 0.0, 0, p.ch); p.key = -1; }
    }
    void chokeAll()                                                    // SHIFT + pad: the sound stops now
    {
        releaseAll();
        if (midiDialect) { for (int c = 0; c < 16; ++c) { midi ((uint8_t) (0xB0 | c), 120, 0); midi ((uint8_t) (0xB0 | c), 123, 0); } }   // [sp16conf] every channel (parts)
        else if (noteSink) { clap_event_note_t e {}; head (e.header, CLAP_EVENT_NOTE_CHOKE, sizeof e, 0); e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1; ev.push (e); }
    }
    // [stopkill] ALL SOUND OFF (audio thread, after chokeAll and the host's fade): clap_plugin.reset() - "clears all
    // buffers ... kills all voices", [audio-thread & active] by the spec - so no tail (a delay, a reverb inside the
    // plug-in) comes back at the next note; our records of held notes end with it. Parameter events still queued stay.
    void resetTails()
    {
        if (plugin == nullptr || failed) return;
        plugin->reset (plugin);
        std::memset (held, 0, sizeof held);
        for (auto& p : pend) p.key = -1;
    }
    // [sp16conf] SPEC 4.5: the sequencer stopped (the first STOP): every note this host started ends, then the wildcard
    // release (NOTE_OFF with port, channel, key, id -1; MIDI dialect: CC 123 on every channel): tails ring
    void stopRelease()
    {
        releaseAll();
        if (midiDialect) { for (int c = 0; c < 16; ++c) midi ((uint8_t) (0xB0 | c), 123, 0); }
        else if (noteSink) { clap_event_note_t e {}; head (e.header, CLAP_EVENT_NOTE_OFF, sizeof e, 0); e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1; ev.push (e); }
    }

    // [optaudio] nothing but time would go into the next process() (no event, gate, edit, stop or BYPASS change): an
    // in-process instrument that has nothing to play may then skip it (Engine: e16::Instrument::idlePiece) and says so
    // with idled()
    bool nothingIn() const
    {
        if (! started || failed || bypassNow || bypassG != 0.0f || ev.size() != 0 || edits.size() != 0) return false;
        if (stopReq.load (std::memory_order_acquire) || ! active.load (std::memory_order_acquire) || bypassReq.load (std::memory_order_relaxed)) return false;
        return ! pendAny;
    }
    void idled (uint32_t n) { steady += n; ++pieces; }
    // render n frames (n <= maxFrames) into L / R (overwritten). inL / inR: the effect input (nullptr = silence).
    // Returns false when it output nothing usable (silence written).
    bool process (float* L, float* R, uint32_t n, const clap_event_transport_t* tr, const float* inL = nullptr, const float* inR = nullptr)
    {
        if (n == 0) return true;
        n = std::min (n, maxFrames);
        if (stopReq.load (std::memory_order_acquire))                   // [sp16conf] first: a failed instance acks too
        {
            tlAudio = true;
            if (started) stopNow();                                      // [sp16conf] + reset: nothing left held (4.6)
            stopAck.store (true, std::memory_order_release);
            tlAudio = false;
            std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f);
            return false;
        }
        if (! active.load (std::memory_order_acquire) || failed) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); return false; }
        const uint64_t t0 = nowNs();
        tlAudio = true;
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
        // [sp16conf] SPEC 3.2: the piece in calls of at most 64 frames (events, gates, transport, steady time per call)
        if (const bool want = bypassReq.load (std::memory_order_relaxed); want != bypassNow)
        {   // [sp16conf] SPEC 12.1: the first block under BYPASS chokes what an instrument holds; then no notes reach it
            if (want && ! isEffect()) chokeAll();
            bypassNow = want;
        }
        bool okAll = true;
        for (uint32_t at = 0; at < n;)
        {
            const uint32_t k = std::min (n - at, actFrames());
            bool waits = false;                                          // [optaudio] no gate open: the list is not walked
            if (pendAny) for (auto& p : pend)                           // step gates ending inside this call
            {
                if (p.key < 0) continue;
                if (p.left < (int64_t) k) { sendNote (CLAP_EVENT_NOTE_OFF, p.key, 0.0, (uint32_t) std::max<int64_t> (0, p.left), p.ch); p.key = -1; }
                else { p.left -= k; waits = true; }
            }
            pendAny = waits;
            // buffers: main output into outBuf (channels beyond 2 and other ports to scratch), inputs from copies
            for (uint32_t c = 0; c < 2; ++c) std::fill (outBuf[c], outBuf[c] + k, 0.0f);
            feedInputs (inL != nullptr ? inL + at : nullptr, inR != nullptr ? inR + at : nullptr, k);
            clap_event_transport_t trc;
            const clap_event_transport_t* trp = tr;
            if (tr != nullptr && at > 0) { trc = *tr; advanceTransport (trc, at); trp = &trc; }
            clap_process_t pr {};
            pr.steady_time = steady;
            pr.frames_count = k;
            pr.transport = trp;
            pr.audio_inputs = inPorts; pr.audio_inputs_count = audioIns;
            pr.audio_outputs = outPorts; pr.audio_outputs_count = audioOuts;
            ev.setVisible (ev.countBefore (k));
            ev.deliveredKeys (k, sentOn, sentOff);                     // [plugnotes] echo guard: what goes in now
            pr.in_events = ev.list();
            pr.out_events = outEv.list();
            outEv.nNotes = 0;
            chunkAt = at;
            const clap_process_status st = plugin->process (plugin, &pr);
            collectOut();
            ev.keepAfter (k);
            steady += k;
            if (bypassNow || bypassG != 0.0f)
            {   // [sp16conf] SPEC 12: wet -> dry (an effect: its input; an instrument: silence) over about one block
                const bool err = st == CLAP_PROCESS_ERROR;
                if (err) { ++errors; okAll = false; }
                const float* wl = outBuf[0]; const float* wr = outCh >= 2 ? outBuf[1] : outBuf[0];
                const bool dryIn = isEffect() && inL != nullptr;
                const float target = bypassNow ? 1.0f : 0.0f, step = 1.0f / (float) kPluginFrames;
                for (uint32_t i = 0; i < k; ++i)
                {
                    bypassG = bypassG < target ? std::min (target, bypassG + step) : std::max (target, bypassG - step);
                    const float dl = dryIn ? inL[at + i] : 0.0f, dr = dryIn ? (inR != nullptr ? inR[at + i] : inL[at + i]) : 0.0f;
                    const float xl = err ? 0.0f : wl[i], xr = err ? 0.0f : wr[i];
                    L[at + i] = bypassG >= 1.0f ? dl : xl * (1.0f - bypassG) + dl * bypassG;
                    R[at + i] = bypassG >= 1.0f ? dr : xr * (1.0f - bypassG) + dr * bypassG;
                }
            }
            else if (st == CLAP_PROCESS_ERROR) { std::fill (L + at, L + at + k, 0.0f); std::fill (R + at, R + at + k, 0.0f); ++errors; okAll = false; }
            else if (outCh >= 2) { std::copy (outBuf[0], outBuf[0] + k, L + at); std::copy (outBuf[1], outBuf[1] + k, R + at); }
            else { std::copy (outBuf[0], outBuf[0] + k, L + at); std::copy (outBuf[0], outBuf[0] + k, R + at); }
            at += k;
        }
        const clap_process_status st = okAll ? CLAP_PROCESS_CONTINUE : CLAP_PROCESS_ERROR;
        tlAudio = false;
        ++pieces;
        blockNs += nowNs() - t0;
        blockPeak = simd::peak (R, (int) n, simd::peak (L, (int) n, blockPeak));
        return st != CLAP_PROCESS_ERROR;
    }
    // end of an audio block (audio thread, after every piece of it): this block's time into the stats
    void endBlock()
    {
        const uint64_t ns = blockNs; blockNs = 0;
        if (blockPeak > stats.peak.load (std::memory_order_relaxed)) stats.peak.store (blockPeak, std::memory_order_relaxed);
        if (blockPeak > uiPeak.load (std::memory_order_relaxed)) uiPeak.store (blockPeak, std::memory_order_relaxed);   // [initpage]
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
    float takeUiPeak() { return uiPeak.exchange (0.0f); }      // [initpage] the same for the page's picture (takePeak feeds the log)
    std::atomic<float> uiPeak { 0.0f };
    float takePeak() { return stats.peak.exchange (0.0f); }      // UI: the output peak since the last call (linear)
    uint64_t pieceCount() const { return pieces; }
    uint64_t errorCount() const { return errors; }
    bool hasFailed() const { return failed; }

    // ---- tear-down handshake (main thread) ---------------------------------------------------------------------------
    void requestStop() { stopAck.store (false, std::memory_order_release); stopReq.store (true, std::memory_order_release); }   // [sp16conf] no stale ack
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
        if (const uint32_t ig = tcIgnored.load (std::memory_order_relaxed) & ~tcLogged)   // [transportctl] once per kind
        {
            tcLogged |= ig;
            static const char* n[8] = { "request_jump", "request_loop_region", "request_toggle_loop", "request_enable_loop",
                                        "request_record", "request_toggle_record", "request_tempo", "request_time_signature" };
            std::string l;
            for (int b = 0; b < 8; ++b) if (ig >> b & 1u) { if (! l.empty()) l += ", "; l += n[b]; }
            plog ("plugin " + desc.name + ": transport-control " + l + " ignored (not supported)");
        }
        if (const uint32_t d = logDropped.exchange (0)) plog ("plugin " + desc.name + ": " + std::to_string (d) + " log lines from the audio side dropped");
    }
    // parameters
    const std::vector<Param>& paramList() const { return params; }
    void rescanParams()
    {
        ++paramSerial;                                                  // [push2plug] the Push parameter banks rebuild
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
    // ---- [globalkey] parameters GLOBAL KEY drives (main thread; GlobalKeyPlug.h). intercept: the plug-in plays the
    // overlay, so an edit from any host route (page knobs, Push, MIDI, anything through setValue) becomes the user's
    // stored value instead (restored when the overlay ends, saved with the project); value() reads it, valueShown() marks
    // it "K:". Without intercept (an INSTRUMENT engine keeps its own knobs; its set_key overlay is inside): the mark only.
    struct Driven { clap_id id; double user; bool intercept; };
    void setDriven (clap_id id, bool on, double user = 0.0, bool intercept = true)
    {
        for (size_t i = 0; i < driven.size(); ++i) if (driven[i].id == id) { if (on) driven[i] = { id, user, intercept }; else driven.erase (driven.begin() + (long) i); return; }
        if (on) driven.push_back ({ id, user, intercept });
    }
    const Driven* drivenOf (clap_id id) const { for (auto& d : driven) if (d.id == id) return &d; return nullptr; }
    void setDrivenUser (clap_id id, double v) { for (auto& d : driven) if (d.id == id) d.user = v; }
    uint32_t drivenEdits = 0;                                        // host edits taken as the user's value (tests)
    // [keyfix] is what the plug-in reports the value we mean? Many keep a parameter as 0..1 in a float: 2 comes back as 1.9999995
    bool sameValue (clap_id id, double a, double b) const
    {
        const Param* p = param (id); const double tol = p == nullptr ? 1e-9 : (p->flags & CLAP_PARAM_IS_STEPPED) ? 0.49 : std::max (1e-9, 1e-3 * (p->max - p->min));
        return std::fabs (a - b) <= tol;
    }
    // what the plug-in itself reports (get_value), whatever drives it
    double pluginValue (clap_id id) const
    {
        double v = 0.0;
        if (extParams != nullptr && extParams->get_value (plugin, id, &v)) return v;
        const Param* p = param (id); return p ? p->def : 0.0;
    }
    std::string valueShown (clap_id id, double v) const { return drivenOf (id) != nullptr ? "K:" + valueText (id, v) : valueText (id, v); }
    double value (clap_id id) const
    {
        if (const Driven* d = drivenOf (id); d != nullptr && d->intercept) return d->user;   // [globalkey]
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
    // [globalkey] AUDIO THREAD, right before process(): a parameter value at frame 0 of that call (GLOBAL KEY's overlay of
    // a plug-in's KEY / SCALE; sample exact because the engine splits the piece at the key change). Not shown, not saved
    // by us: the overlay ends with the user's value again (Engine::gkPlugApply)
    void audioParam (clap_id id, double v)
    {
        const Param* p = param (id);
        if (p == nullptr) return;
        clap_event_param_value_t e {}; head (e.header, CLAP_EVENT_PARAM_VALUE, sizeof e, 0);
        e.param_id = id; e.cookie = p->cookie; e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1; e.value = std::max (p->min, std::min (p->max, v));
        ev.push (e);
    }
    void setValue (clap_id id, double v)
    {
        const Param* p = param (id);
        if (p == nullptr) return;
        v = std::max (p->min, std::min (p->max, v));
        for (auto& d : driven) if (d.id == id && d.intercept) { d.user = (p->flags & CLAP_PARAM_IS_STEPPED) ? std::round (v) : v; ++drivenEdits; return; }   // [globalkey]
        if (edits.push ({ id, v, p->cookie })) shown[id] = { v, nowMs() };
    }
    // state
    bool saveState (std::string& out)
    {
        out.clear();
        if (extState == nullptr)
        {   // [sp16conf] SPEC 7.2: clap.params without clap.state -> params-v1 text of every writable parameter
            if (extParams == nullptr) return false;
            std::vector<std::pair<uint32_t, double>> v;
            for (auto& p : params) if (! (p.flags & CLAP_PARAM_IS_READONLY)) v.push_back ({ p.id, value (p.id) });
            out = paramsV1Write (v);
            return true;
        }
        clap_ostream_t os { &out, [] (const clap_ostream_t* s, const void* b, uint64_t n) -> int64_t
        { static_cast<std::string*> (s->ctx)->append (static_cast<const char*> (b), (size_t) n); return (int64_t) n; } };
        return extState->save (plugin, &os);
    }
    // main thread. clap.state bytes, or [sp16conf] params-v1 text (SPEC 7.2 / 8.4: applied as parameter edits when the
    // plug-in has clap.params; before activation through params.flush, else as edits on the audio thread)
    bool loadState (const std::string& in)
    {
        if (in.empty()) return false;
        if (in.compare (0, 10, "params-v1:") == 0 && extParams != nullptr)
        {
            std::vector<std::pair<uint32_t, double>> v;
            if (! paramsV1Read (in, v)) { plog ("plugin " + desc.name + ": params-v1 state malformed, refused"); return false; }
            std::vector<std::pair<const Param*, double>> apply;
            for (auto& [id, x] : v)
                if (const Param* p = param (id); p != nullptr && ! (p->flags & CLAP_PARAM_IS_READONLY))
                    apply.push_back ({ p, std::max (p->min, std::min (p->max, x)) });
            if (! active.load())
            {
                auto evs = std::make_unique<InEvents>();
                for (auto& [p, x] : apply)
                {
                    clap_event_param_value_t e {}; head (e.header, CLAP_EVENT_PARAM_VALUE, sizeof e, 0);
                    e.param_id = p->id; e.cookie = p->cookie; e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1; e.value = x;
                    evs->push (e);
                }
                evs->setVisible (evs->size());
                OutEvents out;
                if (! apply.empty() && extParams->flush != nullptr) extParams->flush (plugin, evs->list(), out.list());
            }
            else for (auto& [p, x] : apply) setValue (p->id, x);
            return true;
        }
        if (extState == nullptr) return false;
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
    bool editsPending() const { return edits.size() > 0; }                // [sp16conf] 7.3: host edits still on their way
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
    // [push2plug] read-only views for the Push encoders (never consume the SP-16 page's one-shot flags): a counter that
    // moves when the parameter list or the remote-controls pages change, and the page count asked now (main thread)
    uint32_t paramsSerial() const { return paramSerial + rcSerial.load (std::memory_order_relaxed) * 65537u; }
    uint32_t remotePagesNow() const { return extRc != nullptr ? extRc->count (plugin) : 0; }
    bool remoteChanged() { const bool c = rcChanged.exchange (false); if (c && extRc) rcPages = extRc->count (plugin); return c; }
    // screen extension (v2, else v1)
    const sixteen_plugin_screen_t* screenV2() const { return screen2; }
    const sixteen_plugin_screen_v1_t* screenV1() const { return screen1; }
    bool redrawRequested() { return redrawReq.exchange (false); }
    // [transportctl] UI thread: the plug-in's pending transport request (TcOp), taken (TcNone = none)
    int takeTransport() { return tcOp.exchange (TcNone, std::memory_order_acq_rel); }
    uint32_t transportIgnored() const { return tcIgnored.load (std::memory_order_relaxed); }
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
        static const clap_host_latency_t lat_ { [] (const clap_host_t*) {} };   // [sp16conf] read after each activate (3.6)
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
            [] (const clap_host_t* h) { self (h)->rcChanged.store (true); self (h)->rcSerial.fetch_add (1); },
            [] (const clap_host_t* h, clap_id page) { self (h)->suggested.store (page); } };
        static const clap_host_audio_ports_t ap_ { [] (const clap_host_t*, uint32_t) { return false; }, [] (const clap_host_t*, uint32_t) {} };
        static const clap_host_note_ports_t np_ { [] (const clap_host_t*) -> uint32_t { return CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; },
                                                  [] (const clap_host_t*, uint32_t) {} };
        // [transportctl] any thread (also the audio side): an atomic store only, nothing else; the UI thread acts on it
        // (PluginRack::tick -> the PLAY / STOP button path)
        static const clap_host_transport_control_t tctl_ {
            [] (const clap_host_t* h) { self (h)->tcOp.store (TcStart, std::memory_order_release); },
            [] (const clap_host_t* h) { self (h)->tcOp.store (TcStop, std::memory_order_release); },
            [] (const clap_host_t* h) { self (h)->tcOp.store (TcContinue, std::memory_order_release); },
            [] (const clap_host_t* h) { self (h)->tcOp.store (TcPause, std::memory_order_release); },
            [] (const clap_host_t* h) { self (h)->tcOp.store (TcToggle, std::memory_order_release); },
            [] (const clap_host_t* h, clap_beattime) { self (h)->tcIgnored.fetch_or (TcJump, std::memory_order_relaxed); },
            [] (const clap_host_t* h, clap_beattime, clap_beattime) { self (h)->tcIgnored.fetch_or (TcLoopRegion, std::memory_order_relaxed); },
            [] (const clap_host_t* h) { self (h)->tcIgnored.fetch_or (TcToggleLoop, std::memory_order_relaxed); },
            [] (const clap_host_t* h, bool) { self (h)->tcIgnored.fetch_or (TcEnableLoop, std::memory_order_relaxed); },
            [] (const clap_host_t* h, bool) { self (h)->tcIgnored.fetch_or (TcRecord, std::memory_order_relaxed); },
            [] (const clap_host_t* h) { self (h)->tcIgnored.fetch_or (TcToggleRecord, std::memory_order_relaxed); },
            [] (const clap_host_t* h, double) { self (h)->tcIgnored.fetch_or (TcTempo, std::memory_order_relaxed); },
            [] (const clap_host_t* h, uint16_t, uint16_t) { self (h)->tcIgnored.fetch_or (TcTimeSig, std::memory_order_relaxed); } };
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
        if (isTransportControlId (id)) return &tctl_;                  // [transportctl]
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
        screen1 = ext<sixteen_plugin_screen_v1_t> (SIXTEEN_EXT_SCREEN_V1);   // [sp16conf] kept also with /2 (v2 wins)
        if (extRc != nullptr) rcPages = extRc->count (plugin);
        rescanParams();
        queryPorts();
    }
    // [sp16conf] SPEC 3.6: the latency after each successful activate (CLAP: only valid while active)
    void readLatency() { latency = extLatency != nullptr ? extLatency->get (plugin) : 0; }
    // audio + note ports (after init, and again on a restart). [sp16conf] SPEC 3.3: the main port of each direction is
    // the one flagged CLAP_AUDIO_PORT_IS_MAIN, else port 0; it gets our buffers (1 or 2 channels used), every other port
    // scratch (inputs: silence with constant_mask, 3.4). SPEC 4.1: notes go to the first input note port that supports
    // the CLAP dialect, else to the first that supports MIDI (MIDI 1.0); no note-ports: CLAP events on port 0.
    void queryPorts()
    {
        audioIns = audioOuts = 0; outCh = 2; mainIn = mainOut = 0;
        if (auto* ap = ext<clap_plugin_audio_ports_t> (CLAP_EXT_AUDIO_PORTS))
        {
            for (int isIn = 0; isIn < 2; ++isIn)
            {
                const uint32_t n = std::min<uint32_t> (ap->count (plugin, isIn != 0), kPorts);
                clap_audio_port_info_t info[kPorts] {};
                uint32_t k = 0, main = 0;
                bool flagged = false;
                for (uint32_t i = 0; i < n; ++i)
                {
                    if (! ap->get (plugin, i, isIn != 0, &info[k])) continue;
                    if (! flagged && (info[k].flags & CLAP_AUDIO_PORT_IS_MAIN)) { main = k; flagged = true; }
                    ++k;
                }
                for (uint32_t j = 0; j < k; ++j)
                {
                    const uint32_t ch = std::max<uint32_t> (1, std::min<uint32_t> (info[j].channel_count, kPortCh));
                    clap_audio_buffer_t& b = isIn ? inPorts[j] : outPorts[j];
                    b = {};
                    b.channel_count = ch;
                    float** ptr = isIn ? inPtrs[j] : outPtrs[j];
                    for (uint32_t c = 0; c < ch; ++c)
                        ptr[c] = j == main && c < 2 ? (isIn ? inBuf[c] : outBuf[c]) : scratch[(isIn ? 0 : 1)][std::min<uint32_t> (c, kPortCh - 1)];
                    b.data32 = ptr;
                    if (! isIn && j == main) outCh = ch;
                }
                (isIn ? audioIns : audioOuts) = k;
                (isIn ? mainIn : mainOut) = main;
            }
        }
        else { audioOuts = 1; outPorts[0] = {}; outPorts[0].channel_count = 2; outPtrs[0][0] = outBuf[0]; outPtrs[0][1] = outBuf[1]; outPorts[0].data32 = outPtrs[0]; }
        noteInPorts = noteOutPorts = 0; notePort = 0; midiDialect = false;
        noteSink = ! isEffect();                                       // without note-ports: CLAP on port 0, never to an effect
        if (auto* np = ext<clap_plugin_note_ports_t> (CLAP_EXT_NOTE_PORTS))
        {
            noteInPorts = np->count (plugin, true);
            noteOutPorts = np->count (plugin, false);                  // [plugnotes] note output (CAPTURE / NOTE THRU)
            bool found = false;
            for (int pass = 0; pass < 2 && ! found; ++pass)
                for (uint32_t i = 0; i < noteInPorts && ! found; ++i)
                {
                    clap_note_port_info_t ni {};
                    if (! np->get (plugin, i, true, &ni)) continue;
                    if (ni.supported_dialects & (pass == 0 ? CLAP_NOTE_DIALECT_CLAP : CLAP_NOTE_DIALECT_MIDI)) { notePort = i; midiDialect = pass == 1; found = true; }
                }
            noteSink = found;                                          // no CLAP / MIDI input port: no notes at all
        }
    }
    // [sp16conf] SPEC 3.4 / 3.5: the main input gets the effect input (mono port: (L + R) / 2), every other input (and
    // an instrument's) silence with each channel's bit of constant_mask set; outputs start with no constant bits
    void feedInputs (const float* inL, const float* inR, uint32_t k)
    {
        for (uint32_t p = 0; p < audioIns; ++p)
        {
            auto& b = inPorts[p];
            if (p == mainIn && inL != nullptr)
            {
                if (b.channel_count == 1) { if (inR != nullptr) for (uint32_t i = 0; i < k; ++i) inBuf[0][i] = 0.5f * (inL[i] + inR[i]); else std::copy (inL, inL + k, inBuf[0]); }
                else { std::copy (inL, inL + k, inBuf[0]); std::copy (inR != nullptr ? inR : inL, (inR != nullptr ? inR : inL) + k, inBuf[1]); }
                for (uint32_t c = 2; c < b.channel_count; ++c) std::fill (b.data32[c], b.data32[c] + k, 0.0f);
                b.constant_mask = 0;
            }
            else
            {
                for (uint32_t c = 0; c < b.channel_count; ++c) std::fill (b.data32[c], b.data32[c] + k, 0.0f);
                b.constant_mask = b.channel_count >= 64 ? ~0ull : (1ull << b.channel_count) - 1ull;
            }
        }
        for (uint32_t p = 0; p < audioOuts; ++p) outPorts[p].constant_mask = 0;
    }
    // [sp16conf] the transport of a 64-frame call later in the piece: the beat / seconds position moved on
    void advanceTransport (clap_event_transport_t& t, uint32_t frames) const
    {
        if (! (t.flags & CLAP_TRANSPORT_IS_PLAYING) || ! (t.flags & CLAP_TRANSPORT_HAS_TEMPO)) return;
        const double beats = frames * t.tempo / 60.0 / sampleRate;
        if (t.flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE)
        {
            t.song_pos_beats += (clap_beattime) std::llround (beats * (double) CLAP_BEATTIME_FACTOR);
            const double perBar = (t.flags & CLAP_TRANSPORT_HAS_TIME_SIGNATURE) && t.tsig_denom > 0 ? t.tsig_num * 4.0 / t.tsig_denom : 4.0;
            const double bar = std::floor ((double) t.song_pos_beats / (double) CLAP_BEATTIME_FACTOR / perBar);
            t.bar_number = (int32_t) bar; t.bar_start = (clap_beattime) std::llround (bar * perBar * (double) CLAP_BEATTIME_FACTOR);
        }
        if (t.flags & CLAP_TRANSPORT_HAS_SECONDS_TIMELINE) t.song_pos_seconds += (clap_sectime) std::llround (frames / sampleRate * (double) CLAP_SECTIME_FACTOR);
    }
    // [sp16conf] SPEC 4.6 / 10.2: stop processing and end every voice (reset), our records of held notes with it
    void stopNow()
    {
        plugin->stop_processing (plugin);
        started = false;
        plugin->reset (plugin);
        std::memset (held, 0, sizeof held);
        for (auto& p : pend) p.key = -1;
        ev.clear();
    }

    static void head (clap_event_header_t& h, uint16_t type, uint32_t size, uint32_t time)
    {
        h.size = size; h.time = time; h.space_id = CLAP_CORE_EVENT_SPACE_ID; h.type = type; h.flags = 0;
    }
    void offHeld (int k)                                               // [plugnotes] every channel holding key k
    {
        for (int c = 0; c < 16; ++c) if (held[k] >> c & 1u) sendNote (CLAP_EVENT_NOTE_OFF, k, 0.0, 0, c);
        held[k] = 0;
    }
    void sendNote (uint16_t type, int key, double vel, uint32_t time, int ch = 0)
    {
        if (! noteSink) return;                                        // [sp16conf] 4.1
        if (midiDialect)
        {
            clap_event_midi_t e {}; head (e.header, CLAP_EVENT_MIDI, sizeof e, time);
            e.port_index = (uint16_t) notePort; e.data[0] = (uint8_t) ((type == CLAP_EVENT_NOTE_ON ? 0x90 : 0x80) | (ch & 15)); e.data[1] = (uint8_t) key;
            e.data[2] = (uint8_t) (type == CLAP_EVENT_NOTE_ON ? std::max (1, std::min (127, (int) std::lround (vel * 127.0))) : 0);
            ev.push (e);
            return;
        }
        clap_event_note_t e {}; head (e.header, type, sizeof e, time);
        e.note_id = -1; e.port_index = (int16_t) notePort; e.channel = (int16_t) (ch & 15); e.key = (int16_t) key; e.velocity = vel;
        ev.push (e);
    }
    // [plugnotes] echo guard: an output note-on whose key this host delivered as a note-on in the same process() call,
    // or that the host still holds (a pad / gate), is the plug-in echoing its input (many pass their input on to the
    // note-out port): dropped, and so is its note-off (echoed[]). An output note-off for a key the host ended in this
    // call is dropped as well. Everything else (the plug-in's own sequencer / arp) is kept for CAPTURE / NOTE THRU.
    void collectOut()
    {
        if (bypassNow) { outEv.nNotes = 0; outEv.dropped = 0; return; }   // [sp16conf] a bypassed plug-in is not heard: nor are its notes
        if (outEv.dropped != 0) { outDrops += outEv.dropped; outEv.dropped = 0; }
        for (uint32_t i = 0; i < outEv.nNotes; ++i)
        {
            const OutNote& o = outEv.note[i];
            bool echo;
            const uint16_t bit = (uint16_t) (1u << (o.channel & 15));       // [plugnotes] per channel
            if (o.on)
            {
                bool hostHolds = (held[o.key] & bit) != 0;
                for (auto& p : pend) hostHolds = hostHolds || (p.key == o.key && p.ch == (o.channel & 15));
                echo = (sentOn[o.key] & bit) != 0 || hostHolds;
                if (echo) echoed[o.key] |= bit; else echoed[o.key] &= (uint16_t) ~bit;
            }
            else
            {
                echo = (echoed[o.key] & bit) != 0 || (sentOff[o.key] & bit) != 0;
                echoed[o.key] &= (uint16_t) ~bit;
            }
            if (echo && echoGuard) { ++echoDrops; continue; }
            if (blockOutN >= kBlockOut) { ++outDrops; continue; }
            blockOut[blockOutN] = o;
            blockOut[blockOutN].frame = pieceAt + chunkAt + o.frame;   // [sp16conf] + the 64-frame call inside the piece
            ++blockOutN;
        }
        outEv.nNotes = 0;
    }
    void midi (uint8_t s, uint8_t a, uint8_t b) { if (! noteSink) return; clap_event_midi_t e {}; head (e.header, CLAP_EVENT_MIDI, sizeof e, 0); e.port_index = (uint16_t) notePort; e.data[0] = s; e.data[1] = a; e.data[2] = b; ev.push (e); }

    clap_host_t host {};
    Library* lib = nullptr;
    std::vector<Driven> driven;                                       // [globalkey] main thread
public:
    const std::string& libraryPath() const { static const std::string none; return lib != nullptr ? lib->path : none; }
private:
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
    uint32_t paramSerial = 0;                                         // [push2plug] rescanParams count (main thread)
    std::atomic<uint32_t> rcSerial { 0 };                             // [push2plug] remote-controls changed count
    std::atomic<bool> active { false };                               // [sp16conf] atomic: restart() clears it
    std::atomic<bool> bypassReq { false };                            // [sp16conf] SPEC 12: BYPASS asked (UI thread)
    bool bypassNow = false;                                           // audio side: in force
    float bypassG = 0.0f;                                             // audio side: 0 = wet .. 1 = dry / silent
    bool midiDialect = false, counted = false;
    uint32_t notePort = 0, restarts = 0, chunkAt = 0, mainIn = 0, mainOut = 0, restartRetryAt = 0;   // [sp16conf]
    bool noteSink = true;                                             // [sp16conf] 4.1: false = no note input (an effect)
    std::vector<Param> params;
    struct Shown { double v; uint32_t at; };
    std::map<clap_id, Shown> shown;
    struct Timer { clap_id id; uint32_t period, next; };
    std::vector<Timer> timers;
    clap_id nextTimer = 1;
    std::atomic<bool> callbackReq { false }, restartReq { false }, dirty { false }, redrawReq { true }, rcChanged { false };
    std::atomic<uint32_t> suggested { CLAP_INVALID_ID }, logDropped { 0 };
    std::atomic<bool> stopReq { false }, stopAck { false };
    std::atomic<uint8_t> tcOp { TcNone };                             // [transportctl] latest request, any thread
    std::atomic<uint32_t> tcIgnored { 0 };                            // [transportctl] TcIgnored bits seen
    uint32_t tcLogged = 0;                                            // [transportctl] UI thread: bits already logged
    // audio side
    struct ParamEdit { clap_id id; double value; void* cookie; };
    Ring<ParamEdit, 256> edits;
    InEvents ev;
    OutEvents outEv;
    static constexpr uint32_t kBlockOut = 256;                        // [plugnotes] output notes of one engine block
    OutNote blockOut[kBlockOut] {};
    uint32_t blockOutN = 0, outDrops = 0, echoDrops = 0, pieceAt = 0, noteOutPorts = 0;
    uint16_t sentOn[128] {}, sentOff[128] {}, echoed[128] {};        // [plugnotes] bit c = channel c
    bool echoGuard = true;
    struct Pending { int key; int64_t left; int ch; };
    Pending pend[64] {};
    bool pendAny = false;                                               // [optaudio] false: no gate is open (audio side)
    uint16_t held[128] {};                                            // [plugnotes] bit c = held on CLAP channel c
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
