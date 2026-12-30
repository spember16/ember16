// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [airwindows] LOADED effects: insert effects that live in their own folder (Engines/<name>/<name>.e16fx, interface
// engines/e16_effect.h, docs/AIRWINDOWS.md) and join the app's own as ordinary fx::Def / TypeInfo entries, so the picker,
// pages, step locks, modulation, motion, Push 2, the bus and MASTER treat them alike. Nothing of them is compiled in.
//   * scan (folders): UI thread. The same folder order as the instrument engines (E16Registry.h folderOrder); the first
//     folder offering an id wins; checks: ELF + float ABI, the one symbol, API, the whole description. A bad file is
//     logged with the reason and skipped. A library stays mapped (and locked in RAM) for the life of the app, entries are
//     only ever added: pointers to them stay valid on every thread.
//   * a project slot holding an effect that is not here: fxtree shows it as MISSING and keeps its data (FxTreeCore.h).
// Plain C++ (no JUCE).
#pragma once
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>
#include "FxDef.h"
#include "../engines/e16_effect.h"
#include "../engines/E16Registry.h"

namespace fx { namespace load
{
struct SetInfo { std::string id, name, folder, path, error, signature; const e16_effect_set* d = nullptr; size_t lockedBytes = 0; bool ok() const { return d != nullptr && error.empty(); } };
struct Entry { const e16_effect* d = nullptr; const e16_effect_set* set = nullptr; TypeInfo type {}; Def def {}; };

inline std::vector<SetInfo>& sets() { static std::vector<SetInfo> v; return v; }                  // UI thread
inline Entry* (&entries())[kMaxLoaded] { static Entry* e[kMaxLoaded] {}; return e; }              // by uid - 1; never freed
inline const Entry* entryOf (const char* tree) { const Def* d = loaded().byTree (tree); return d != nullptr ? entries()[d->uid - kLoadedUid - 1] : nullptr; }

// one running instance
class LoadedUnit final : public Unit
{
public:
    explicit LoadedUnit (const Entry& x) : e (x)
    {
        const size_t al = e.d->state_align, bytes = ((size_t) e.d->state_size + al - 1) / al * al;
        mem = ::operator new (bytes, std::align_val_t (al), std::nothrow);
        if (mem != nullptr) std::memset (mem, 0, bytes);                                          // zeroed + present
    }
    ~LoadedUnit() override { if (mem != nullptr) ::operator delete (mem, std::align_val_t (e.d->state_align)); }
    void prepare (double sampleRate, int maxBlock) override
    {
        ready = mem != nullptr && e.d->init (mem, (float) sampleRate, (uint32_t) std::max (1, std::min (maxBlock, E16_EFFECT_MAX_FRAMES))) == 0;
        for (uint32_t k = 0; ready && k < e.d->param_count; ++k) e.d->set_param (mem, k, value[k] = e.d->params[k].def);
        sounding = false;
    }
    void reset() override { if (ready) e.d->reset (mem); sounding = false; }
    void setParam (int k, int v) override
    {
        if (! ready || k < 0 || k >= (int) e.d->param_count) return;
        const auto& p = e.d->params[k];
        v = v < p.min ? p.min : v > p.max ? p.max : v;
        if (v != value[k]) e.d->set_param (mem, (uint32_t) k, value[k] = v);
    }
    // [rings-fx] the optional parts
    bool followsKey() const override { return E16_FX_HAS (e.d, set_key); }
    void setKey (const e16_fx_key& k) override
    {
        if (! ready || (keyed && std::memcmp (&k, &key, sizeof key) == 0)) return;
        key = k; keyed = true; key.struct_size = sizeof key;
        e.d->set_key (mem, &key); key = k;
    }
    bool monitor (e16_fx_monitor& m) override { if (! ready || ! E16_FX_HAS (e.d, monitor)) return false; e.d->monitor (mem, &m); return true; }
    void setTempo (double bpm) override { if (ready && e.d->set_tempo != nullptr) e.d->set_tempo (mem, bpm); }
    void process (float* L, float* R, int n) override
    {
        if (! ready) return;
        if (! sounding)
        {   // idle: the last call said its tail is over, and the input is still exactly silent
            bool silent = true;
            for (int i = 0; i < n && silent; ++i) silent = L[i] == 0.0f && R[i] == 0.0f;
            if (silent) return;
        }
        sounding = e.d->process (mem, L, R, (uint32_t) n) != 0;
        if (! sounding) for (int i = 0; i < n; ++i) L[i] = R[i] = 0.0f;
    }
    bool isSounding() const { return sounding; }                                                    // tests

private:
    const Entry& e;
    void* mem = nullptr;
    bool ready = false, sounding = false, keyed = false;
    e16_fx_key key {};                                             // the last one told
    int value[E16_EFFECT_MAX_PARAMS] {};
};

// TypeInfo::create and Def::format carry no context: one small function per table row
template <int I> Unit* makeUnit() { return new LoadedUnit (*entries()[I]); }
template <int I> void formatValue (char* out, int k, int value, const int*, double)
{
    const auto* d = entries()[I]->d;
    if (k >= 0 && k < (int) d->param_count)
    {
        const auto& p = d->params[k];
        if (p.value_names != nullptr && value >= p.min && value <= p.max) { std::snprintf (out, 16, "%s", p.value_names[value - p.min]); return; }
        if (d->format != nullptr && d->format ((uint32_t) k, value, out) != 0) return;
    }
    std::snprintf (out, 16, "%d", value);
}
struct Row { Unit* (*make)(); FormatFn format; };
template <int... I> inline const Row* rowTable (std::integer_sequence<int, I...>) { static const Row r[] = { { &makeUnit<I>, &formatValue<I> }... }; return r; }
inline const Row& row (int i) { static const Row* r = rowTable (std::make_integer_sequence<int, kMaxLoaded>()); return r[i]; }

// ---- description checks -----------------------------------------------------------------------------------------------
inline bool validate (const e16_effect_set* s, std::string& why)
{
    auto bad = [&why] (const std::string& w) { why = w; return false; };
    if (s == nullptr) return bad ("no description");
    if (s->api != E16_EFFECT_API) return bad ("effect API " + std::to_string (s->api) + ", the app speaks " + std::to_string (E16_EFFECT_API));
    if (s->struct_size < sizeof (e16_effect_set)) return bad ("description too small");
    if (s->id == nullptr || std::strchr (s->id, '.') == nullptr) return bad ("set id must be reverse DNS");
    if (! e16::capsOk (s->name, 16)) return bad ("set name must be CAPS, 1..16 characters");
    if (s->version == nullptr || s->author == nullptr || s->licence == nullptr || s->credit == nullptr) return bad ("version / author / licence / credit missing");
    if (s->effects == nullptr || s->effect_count < 1 || s->effect_count > 20) return bad ("1..20 effects");
    std::set<uint32_t> uids; std::set<std::string> ids;
    for (uint32_t i = 0; i < s->effect_count; ++i)
    {
        const e16_effect* d = s->effects[i];
        const std::string at = "effect " + std::to_string (i) + ": ";
        if (d == nullptr || d->struct_size < E16_EFFECT_SIZE_1) return bad (at + "description too small");
        if (d->uid < 1 || d->uid > E16_EFFECT_MAX_UID || ! uids.insert (d->uid).second) return bad (at + "uid 1..32, each once");
        if (d->id == nullptr || std::strchr (d->id, '.') == nullptr || std::strlen (d->id) > 64 || ! ids.insert (d->id).second) return bad (at + "id: reverse DNS, each once");
        for (const char* c = d->id; *c; ++c) if (*c <= ' ' || *c > '~') return bad (at + "id: plain characters only");
        if (! e16::capsOk (d->name, 12) || ! e16::capsOk (d->abbr, 3) || ! e16::capsOk (d->description, 34)) return bad (at + "name / abbr / description: CAPS, 12 / 3 / 34 characters at most");
        if (d->param_count < 1 || d->param_count > E16_EFFECT_MAX_PARAMS || d->params == nullptr) return bad (at + "1..12 params");
        std::set<std::string> keys;
        for (uint32_t k = 0; k < d->param_count; ++k)
        {
            const auto& p = d->params[k];
            if (p.key == nullptr || ! *p.key || ! keys.insert (p.key).second) return bad (at + "param key missing or twice");
            for (const char* c = p.key; *c; ++c) if (! ((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) return bad (at + "param key: [a-z0-9_] only");
            if (! e16::capsOk (p.name, 12) || ! e16::capsOk (p.short_name, 4)) return bad (at + p.key + ": name / short name: CAPS, 12 / 4 at most");
            if (! (p.max > p.min) || p.def < p.min || p.def > p.max) return bad (at + p.key + ": range / default");
            for (int v = p.min; p.value_names != nullptr && v <= p.max; ++v) if (! e16::capsOk (p.value_names[v - p.min], 8)) return bad (at + p.key + ": value names");
        }
        if (d->state_size == 0 || d->state_align < 16 || (d->state_align & (d->state_align - 1)) != 0) return bad (at + "state size / alignment");
        if (! (d->cost.avg_us > 0.0f) || d->cost.worst_us < d->cost.avg_us) return bad (at + "cost: avg > 0, worst >= avg");
        if (E16_FX_HAS (d, screen))
        {
            const auto& c = *d->screen;
            if (c.struct_size < sizeof (e16_fx_screen) || c.width < 1 || c.height < 1 || c.pixel_scale < 1 || c.width * c.pixel_scale > 764 || c.height * c.pixel_scale > 230
                || c.state_size < 1 || c.state_size > (4u << 20) || c.render == nullptr) return bad (at + "screen: canvas x scale at most 764 x 230, memory at most 4 MB, render");
        }
        if (E16_FX_HAS (d, handles))                                                                // [clouds-fx]
        {
            const auto& h = *d->handles; const int n = (int) d->param_count;
            bool good = h.struct_size >= sizeof (e16_fx_handles) && h.count <= 2 && h.tap < n && E16_FX_HAS (d, screen);
            for (uint32_t k = 0; good && k < h.count; ++k) good = h.at[k].x >= 0 && h.at[k].x < n && h.at[k].y < n;
            if (good && h.tap >= 0) good = d->params[h.tap].max == d->params[h.tap].min + 1;
            if (! good) return bad (at + "handles: at most 2, parameters that exist, a tap with two values, a screen");
        }
        if (! d->init || ! d->reset || ! d->set_param || ! d->process) return bad (at + "a required call is missing");
    }
    return true;
}

// put a checked set's effects into the tables; returns how many were new
inline int add (const e16_effect_set* s)
{
    int added = 0;
    for (uint32_t i = 0; i < s->effect_count; ++i)
    {
        const e16_effect* d = s->effects[i];
        const int at = (int) d->uid - 1;
        if (loaded().byTree (d->id) != nullptr) continue;                                          // an earlier folder's
        if (entries()[at] != nullptr) { e16::log (std::string ("effect: ") + d->id + " ignored: uid " + std::to_string (d->uid) + " belongs to " + entries()[at]->d->id); continue; }
        auto* e = new Entry();
        e->d = d; e->set = s;
        e->type.treeName = d->id; e->type.displayName = d->name; e->type.numParams = (int) d->param_count;
        for (uint32_t k = 0; k < d->param_count; ++k)
        {
            const auto& p = d->params[k];
            e->type.params[k] = { p.name, p.min, p.max, p.def, "" };
            e->def.pabbr[k] = p.short_name;
            if (! (p.flags & E16_FX_PARAM_NO_MOD)) e->def.lfoMask |= 1u << k;
            if (p.flags & E16_FX_PARAM_KNOB) e->def.knobMask |= 1u << k;                             // [rings-fx]
        }
        e->type.create = row (at).make;
        e->def.type = &e->type; e->def.uid = kLoadedUid + (int) d->uid; e->def.abbr = d->abbr; e->def.icon = d->icon;
        e->def.format = row (at).format; e->def.origin = d->origin; e->def.note = d->description; e->def.group = s->name;
        e->def.ownPicture = E16_FX_HAS (d, screen);                                                 // [rings-fx]
        if (E16_FX_HAS (d, handles))                                                                // [clouds-fx]
        {
            e->def.hands = (int8_t) d->handles->count; e->def.tap = (int8_t) d->handles->tap;
            for (int k = 0; k < e->def.hands; ++k) { e->def.hand[k][0] = (int8_t) d->handles->at[k].x; e->def.hand[k][1] = (int8_t) d->handles->at[k].y; }
        }
        entries()[at] = e;
        auto& l = loaded();
        l.order[l.n] = &e->def; ++l.n;
        l.slot[at].store (&e->def, std::memory_order_release);                                      // now others may see it
        ++added;
    }
    return added;
}

inline std::vector<std::string>& folders() { static std::vector<std::string> f; return f; }

// look for new sets; returns how many effects were added. A file that was opened (or refused) once is not tried again.
inline int scan (const std::vector<std::string>& dirs)
{
    folders() = dirs;
    static std::set<std::string> tried;
    int added = 0;
    for (auto& dir : dirs)
    {
        std::vector<std::string> names;
        if (DIR* d = opendir (dir.c_str())) { while (dirent* de = readdir (d)) if (de->d_name[0] != '.') names.push_back (de->d_name); closedir (d); }
        std::sort (names.begin(), names.end());
        for (auto& n : names)
        {
            SetInfo s; s.folder = dir + "/" + n; s.path = s.folder + "/" + n + ".e16fx";
            struct stat st {};
            if (::stat (s.path.c_str(), &st) != 0 || ! S_ISREG (st.st_mode) || ! tried.insert (s.path).second) continue;
            s.signature = e16::verifySignature (s.path);
            std::string why;
            if (e16::kCheckElf && ! e16::elfOk (s.path, why)) s.error = why;
            else if (void* dl = dlopen (s.path.c_str(), RTLD_NOW | RTLD_LOCAL); dl == nullptr) { const char* m = dlerror(); s.error = std::string ("dlopen: ") + (m ? m : "?"); }
            else if (auto fn = reinterpret_cast<e16_get_effect_set_fn> (dlsym (dl, E16_EFFECT_ENTRY_SYMBOL)); fn == nullptr) s.error = "no " E16_EFFECT_ENTRY_SYMBOL;
            else if (const auto* d = fn (E16_EFFECT_API); d == nullptr) s.error = "refused effect API " + std::to_string (E16_EFFECT_API);
            else if (! validate (d, why)) s.error = why;
            else { s.d = d; s.id = d->id; s.name = d->name; }
            if (! s.ok()) e16::log ("effect set: " + s.path + " NOT USABLE: " + s.error);
            else
            {
                s.lockedBytes = e16::lockFile (s.path);
                const int a = add (s.d);
                added += a;
                e16::log ("effect set: " + s.name + " " + s.d->version + " (" + s.id + ") from " + s.folder + ", " + s.d->licence + ", " + s.signature + ", "
                          + std::to_string (a) + " of " + std::to_string (s.d->effect_count) + " effects, " + std::to_string (s.lockedBytes / 1024) + " KB locked");
            }
            sets().push_back (s);
        }
    }
    return added;
}
inline int rescan() { return scan (std::vector<std::string> (folders())); }
}}
