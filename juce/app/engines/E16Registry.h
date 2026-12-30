// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [instruments] The engine loader (docs/ENGINES.md, docs/INSTRUMENTS_DESIGN.md 3.4). No JUCE (Mac tests include it).
//
//  * Folders, in this order, each scanned once per rescan: <shared>/Engines (the boot menu's stick or /root/data, as
//    the plug-in SPEC 2.1), <stick>/Engines, <app>/Engines (apps/sp16app/Engines: the release zip / package builder put
//    them there; the internal installer copies apps/* so they survive an internal install). Mirrors PluginRack's order.
//  * An engine is a FOLDER Engines/<name>/ holding <name>.e16 (+ LICENSE, CREDITS.txt, optional pictures / presets).
//    The first folder that offers an id wins (a stick copy can override the internal one by coming earlier).
//  * Checks before anything runs: the ELF header (32-bit ARM, this app's float ABI) on the unit; dlopen RTLD_LOCAL;
//    the one symbol e16_get_engine; API version + struct_size; the description (ids unique and append-safe, names,
//    ranges, defaults inside, page / slot hints, sizes, required calls, declared cost > 0). A failure keeps the reason;
//    the engine is listed as NOT USABLE and its tracks show ENGINE MISSING (their data stays in the project).
//  * Signing: TODO (docs/ENGINES.md "Signing"). verifySignature() is the hook: today it only reports whether a
//    <name>.e16.sig file is next to the engine ("UNSIGNED" / "SIGNED (NOT CHECKED)") and never refuses.
//  * The library stays mapped for the life of the app (no dlclose: an instrument may still point into it). Its file is
//    locked in RAM (mlock of its segments, as plug-ins) so the audio thread never page-faults into it.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#if defined(__linux__)
#include <link.h>
#include <sys/mman.h>
#endif
#include "e16_engine.h"

namespace e16
{
inline void (*&logFn())(const char*) { static void (*f)(const char*) = nullptr; return f; }
inline void log (const std::string& s) { if (auto* f = logFn()) f (s.c_str()); else std::fprintf (stderr, "%s\n", s.c_str()); }

struct Engine
{
    std::string id, name, folder, path, error, signature;
    const e16_engine* d = nullptr;       // valid when ok
    void* dl = nullptr;
    size_t lockedBytes = 0;
    bool ok() const { return d != nullptr && error.empty(); }
};

// ---- description checks (pure: the Mac conformance test feeds made-up descriptions) -------------------------------
inline bool capsOk (const char* s, size_t maxLen)
{
    if (s == nullptr || ! *s || std::strlen (s) > maxLen) return false;
    for (const char* p = s; *p; ++p) if (*p >= 'a' && *p <= 'z') return false;
    return true;
}
inline bool validate (const e16_engine* d, std::string& why)
{
    auto bad = [&why] (const std::string& w) { why = w; return false; };
    if (d == nullptr) return bad ("no description");
    if (d->api != E16_ENGINE_API) return bad ("API " + std::to_string (d->api) + ", the app speaks " + std::to_string (E16_ENGINE_API));
    if (d->struct_size < offsetof (e16_engine, load_kv) + sizeof (void*)) return bad ("description too small (struct_size " + std::to_string (d->struct_size) + ")");
    if (d->id == nullptr || std::strchr (d->id, '.') == nullptr || std::strlen (d->id) > 64) return bad ("id must be reverse DNS (org.example.name)");
    if (! capsOk (d->name, 16)) return bad ("name must be CAPS, 1..16 characters");
    if (d->version == nullptr || d->author == nullptr || d->licence == nullptr || d->credit == nullptr) return bad ("version / author / licence / credit missing");
    if (d->param_count > E16_MAX_PARAMS || (d->param_count > 0 && d->params == nullptr)) return bad ("params: up to " + std::to_string (E16_MAX_PARAMS));
    if (d->page_count == 0 || d->page_names == nullptr) return bad ("at least one page");
    for (uint32_t i = 0; i < d->page_count; ++i) if (! capsOk (d->page_names[i], 12)) return bad ("page " + std::to_string (i) + ": CAPS, 1..12 characters");
    std::set<uint32_t> ids; std::set<std::string> keys; std::set<int> slots;
    int models = 0;
    for (uint32_t i = 0; i < d->param_count; ++i)
    {
        const e16_param& p = d->params[i];
        const std::string at = "param " + std::to_string (i) + " ";
        if (p.id >= 1000) return bad (at + "id >= 1000 (the host's own parameters live there)");
        if (! ids.insert (p.id).second) return bad (at + "id " + std::to_string (p.id) + " twice");
        if (p.key == nullptr || ! *p.key || ! keys.insert (p.key).second) return bad (at + "key missing or twice");
        for (const char* c = p.key; *c; ++c) if (! ((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) return bad (at + "key: [a-z0-9_] only");
        if (! capsOk (p.name, 16)) return bad (at + "name: CAPS, 1..16");
        if (! capsOk (p.short_name, 4)) return bad (at + "short name: CAPS, 1..4");
        if (! (p.max > p.min) || p.def < p.min || p.def > p.max) return bad (at + p.name + ": range / default");
        if (p.curve == E16_CURVE_EXP && p.min <= 0.0f) return bad (at + p.name + ": EXP curve needs min > 0");
        if (p.page >= d->page_count) return bad (at + p.name + ": page hint past the pages");
        if (p.slot != 255 && p.slot > 5) return bad (at + p.name + ": slot hint 0..5 or 255");
        if (p.slot != 255 && ! (p.flags & E16_PARAM_HIDDEN) && ! slots.insert (p.page * 8 + p.slot).second) return bad (at + p.name + ": page / slot taken twice");
        if ((p.flags & E16_PARAM_STEPPED) && p.value_names != nullptr)
            for (int k = 0; k <= (int) (p.max - p.min); ++k) if (! capsOk (p.value_names[k], 8)) return bad (at + p.name + ": value name " + std::to_string (k) + ": CAPS, 1..8");
        if (p.flags & E16_PARAM_MODEL)
        {
            ++models;
            if (! (p.flags & E16_PARAM_STEPPED) || d->model_count != (uint32_t) (p.max - p.min + 1)) return bad (at + "MODEL param must be STEPPED over model_count values");
        }
    }
    if (models > 1) return bad ("more than one MODEL parameter");
    if (d->model_count > 0 && d->models == nullptr) return bad ("model_count without models");
    for (uint32_t i = 0; i < d->model_count; ++i)
        if (! capsOk (d->models[i].name, 16) || ! capsOk (d->models[i].short_name, 4)) return bad ("model " + std::to_string (i) + ": names");
    if (d->voice_state_size == 0 || d->state_align < 16 || (d->state_align & (d->state_align - 1)) != 0) return bad ("voice_state_size / state_align (>= 16, power of two)");
    if (d->max_voices == 0 || d->max_voices > 64) return bad ("max_voices 1..64");
    if (! (d->flags & (E16_ENGINE_POLY | E16_ENGINE_MONO))) return bad ("flags: POLY and / or MONO");
    if (d->native_rate != 0.0f && (d->native_rate < 8000.0f || d->native_rate > 192000.0f)) return bad ("native_rate");
    if (d->native_rate != 0.0f && d->native_rate != 32000.0f && d->native_rate != 44100.0f && d->native_rate != 48000.0f) return bad ("native_rate: 0, 32000, 44100 or 48000 (the host's resampler)");
    if (! (d->voice_cost.avg_us > 0.0f) || d->voice_cost.worst_us < d->voice_cost.avg_us) return bad ("voice_cost: avg > 0, worst >= avg");
    if (d->shared_cost.worst_us < d->shared_cost.avg_us) return bad ("shared_cost: worst >= avg");
    if (! d->init || ! d->voice_init || ! d->set_param || ! d->voice_start || ! d->voice_release || ! d->voice_kill || ! d->voice_render)
        return bad ("a required call is missing");
    return true;
}

// ---- ELF check (the unit: this app's float ABI) -------------------------------------------------------------------
#if defined(__arm__)
#if defined(__ARM_PCS_VFP)
constexpr bool kHardFloat = true;
#else
constexpr bool kHardFloat = false;
#endif
constexpr bool kCheckElf = true;
#else
constexpr bool kHardFloat = false;
constexpr bool kCheckElf = false;
#endif
inline bool elfOk (const std::string& path, std::string& why)
{
    unsigned char h[52] {};
    FILE* f = std::fopen (path.c_str(), "rb");
    if (f == nullptr) { why = "cannot read"; return false; }
    const size_t n = std::fread (h, 1, sizeof h, f);
    std::fclose (f);
    if (n < sizeof h || std::memcmp (h, "\177ELF", 4) != 0) { why = "not an ELF file"; return false; }
    if (h[4] != 1 || h[5] != 1) { why = "not 32-bit little-endian"; return false; }
    const unsigned type = h[16] | h[17] << 8, mach = h[18] | h[19] << 8;
    const uint32_t flags = (uint32_t) h[36] | (uint32_t) h[37] << 8 | (uint32_t) h[38] << 16 | (uint32_t) h[39] << 24;
    if (type != 3) { why = "not a shared object"; return false; }
    if (mach != 40) { why = "not ARM"; return false; }
    if ((flags & 0xff000000u) != 0x05000000u) { why = "not EABI 5"; return false; }
    const bool hard = (flags & 0x400u) != 0;
    if (hard != kHardFloat) { why = hard ? "a hard-float build (this app is softfp: use the stock build)" : "a softfp build (this app is hard-float: use the 6.12 build)"; return false; }
    return true;
}

// ---- signing (TODO) -------------------------------------------------------------------------------------------------
// The plan (docs/ENGINES.md): releases sign <name>.e16 with the EMBER16 release key (tools/release_sign.sh); the
// loader checks <name>.e16.sig against the public key built into the app and refuses a bad signature, while an
// unsigned engine is allowed only with UTILITY > DEVELOPER ENGINES on. Today: report only, never refuse.
inline std::string verifySignature (const std::string& path)
{
    struct stat st {};
    return ::stat ((path + ".sig").c_str(), &st) == 0 ? "SIGNED (NOT CHECKED)" : "UNSIGNED";
}

inline size_t lockFile (const std::string& path)
{
#if defined(__linux__)
    struct Ctx { const char* path; size_t n; } c { path.c_str(), 0 };
    dl_iterate_phdr ([] (dl_phdr_info* info, size_t, void* p) -> int
    {
        auto& c = *static_cast<Ctx*> (p);
        if (info->dlpi_name == nullptr || std::strcmp (info->dlpi_name, c.path) != 0) return 0;
        for (int i = 0; i < info->dlpi_phnum; ++i)
            if (info->dlpi_phdr[i].p_type == PT_LOAD)
            {
                const uintptr_t a = (info->dlpi_addr + info->dlpi_phdr[i].p_vaddr) & ~(uintptr_t) 4095;
                const size_t len = info->dlpi_phdr[i].p_memsz + ((info->dlpi_addr + info->dlpi_phdr[i].p_vaddr) & 4095);
                if (mlock ((void*) a, len) == 0) c.n += len;
            }
        return 1;
    }, &c);
    return c.n;
#else
    (void) path; return 0;
#endif
}

// ---- the registry ---------------------------------------------------------------------------------------------------
class Registry
{
public:
    static Registry& get() { static Registry r; return r; }

    // the folders that hold Engines/<name>/ folders, in priority order (each once)
    static std::vector<std::string> folderOrder (const std::string& shared, const std::string& stick, const std::string& appDir)
    {
        std::vector<std::string> f;
        auto add = [&] (const std::string& d) { if (! d.empty() && std::find (f.begin(), f.end(), d + "/Engines") == f.end()) f.push_back (d + "/Engines"); };
        add (shared); add (stick); add (appDir);
        return f;
    }
    // UI thread: (re)scan. An engine already loaded stays (same id: kept, its folder may not move while it plays).
    void scan (const std::vector<std::string>& folders)
    {
        std::set<std::string> seen;
        for (auto& e : list) seen.insert (e.id);
        for (auto& dir : folders)
        {
            std::vector<std::string> names;
            if (DIR* d = opendir (dir.c_str()))
            {
                while (dirent* de = readdir (d)) if (de->d_name[0] != '.') names.push_back (de->d_name);
                closedir (d);
            }
            std::sort (names.begin(), names.end());
            for (auto& n : names)
            {
                const std::string folder = dir + "/" + n, path = folder + "/" + n + ".e16";
                struct stat st {};
                if (::stat (path.c_str(), &st) != 0 || ! S_ISREG (st.st_mode)) continue;
                if (opened.count (path)) continue;
                opened.insert (path);
                Engine e = open (folder, path);
                if (e.ok() && seen.count (e.id)) { log ("engine: " + e.id + " in " + folder + " ignored: an earlier folder offers it"); continue; }
                if (e.ok()) seen.insert (e.id);
                list.push_back (e);
            }
        }
    }
    // tests / a host built with an engine inside (never the unit build): register a description directly
    const Engine* addStatic (const e16_engine* d, const std::string& folder = "(static)")
    {
        Engine e; e.folder = folder; e.path = folder; e.signature = "STATIC";
        std::string why;
        if (! validate (d, why)) { e.error = why; e.id = d && d->id ? d->id : "?"; list.push_back (e); return &list.back(); }
        e.d = d; e.id = d->id; e.name = d->name;
        for (auto& x : list) if (x.id == e.id && x.ok()) return &x;
        list.push_back (e);
        return &list.back();
    }
    const Engine* find (const std::string& id) const
    {
        for (auto& e : list) if (e.ok() && e.id == id) return &e;
        return nullptr;
    }
    const std::vector<Engine>& engines() const { return list; }
    void clearForTests() { list.clear(); opened.clear(); }

private:
    std::vector<Engine> list;            // never shrinks while the app runs (pointers into it stay valid: reserve)
    std::set<std::string> opened;
    Registry() { list.reserve (64); }

    static Engine open (const std::string& folder, const std::string& path)
    {
        Engine e; e.folder = folder; e.path = path;
        e.signature = verifySignature (path);
        auto fail = [&] (const std::string& w) { e.error = w; e.d = nullptr; log ("engine: " + path + " NOT USABLE: " + w); return e; };
        if (kCheckElf) { std::string why; if (! elfOk (path, why)) return fail (why); }
        e.dl = dlopen (path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (e.dl == nullptr) { const char* m = dlerror(); return fail (std::string ("dlopen: ") + (m ? m : "?")); }
        auto fn = reinterpret_cast<e16_get_engine_fn> (dlsym (e.dl, E16_ENTRY_SYMBOL));
        if (fn == nullptr) return fail ("no " E16_ENTRY_SYMBOL);
        const e16_engine* d = fn (E16_ENGINE_API);
        if (d == nullptr) return fail ("refused API " + std::to_string (E16_ENGINE_API));
        std::string why;
        if (! validate (d, why)) return fail (why);
        e.d = d; e.id = d->id; e.name = d->name;
        e.lockedBytes = lockFile (path);
        log ("engine: " + e.name + " " + d->version + " (" + e.id + ") from " + folder + ", " + d->licence + ", " + e.signature + ", "
             + std::to_string (d->param_count) + " params, " + std::to_string (d->model_count) + " models, voice " + std::to_string (d->voice_state_size)
             + " B, cost " + std::to_string ((int) d->voice_cost.avg_us) + "/" + std::to_string ((int) d->voice_cost.worst_us) + " us"
             + ((d->flags & E16_ENGINE_COST_ESTIMATE) ? " (estimate)" : "") + ", " + std::to_string (e.lockedBytes / 1024) + " KB locked");
        return e;
    }
};
}
