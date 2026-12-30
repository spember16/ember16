// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] One-file insert effects: the registration record every effect header carries, the registry it lands in,
// and the LFO / ENV / aftertouch destination ids of effects registered this way. Plain C++ (no JUCE, no allocation
// after static initialisation): fx/Mod.h and mod/ModDest.h read it on the audio thread.
//
// An effect = ONE header in juce/app/fx/ours/ (see docs/ADDING_FX.md, template fx/ours/_Template.h):
//     its Unit, its TypeInfo (fx/FxUnit.h) and a Def, registered with  SP16_REGISTER_FX (name, def)  at file scope.
// tools/gen_registry.sh writes fx/ours/_All.h (every fx/ours/*.h not starting with '_'); fx/Registry.h includes it,
// so the effect is in the picker, the FX pages, the tree, step locks and the modulation lists without any table edit.
//
// Destination ids of one-file effects (stock / 1.63 ids 0..397 and 1000+ are untouched, see fx/Mod.h):
//     dest = 400 + 36 * (uid - 1) + 12 * slot + k        uid 1..16 (Def::uid), slot 0..2 = FX1..FX3, k = param 0..11
// 400..999 is the only range no stock / 1.63 id uses (FX ids end at 397, kindOf() treats 1000+ as MIDI), so the
// scheme holds 16 one-file effects; uid is the effect's own constant: never reuse or renumber one (saved projects keep
// the number). A 17th effect needs a second range (UNVERIFIED which ids above 1000 stock leaves free).
// Effects from before the scheme (REVERB, TAPE ECHO, RING MOD .. LIMITER: fx/ours/Builtin.h) keep their fixed
// 1.63 numbers: uid 0, lfoOffBase = their offset in the 100 * (slot + 1) + off scheme.
#pragma once
#include <atomic>
#include <cstring>
#include "FxUnit.h"

namespace fx
{
using FormatFn = void (*) (char* out, int k, int value, const int* allValues, double bpm);   // out >= 16 bytes
using IconFn = int (*) (float x, float y);   // 57x57 picker icon, sampled at (x, y): 0 empty, 1 front (light), 2 middle, 3 back
// [fxvis] magnitude response for the FX page's static picture (UI thread, from the stored integers of all params):
// db[i] at hz[i] for i < n; false = no picture for these values (e.g. a filter switched OFF). Mirror the DSP's design.
using ResponseFn = bool (*) (const int* values, const float* hz, float* db, int n);

struct Def
{
    const TypeInfo* type = nullptr;          // Unit factory + params (names, ranges, defaults, tree keys)
    int uid = 0;                             // 1..kMaxUid: stable effect number (dest ids); 0 = fixed 1.63 numbers
    const char* listName = nullptr;          // LFO / ENV / AT lists: "FX1 > <listName> <param name>" (nullptr = displayName)
    const char* abbr = nullptr;              // <= 3 letters: MOD short name abbr + slot + " " + param abbr ("CEQ2 MID")
    const char* pabbr[kMaxParams] {};        // <= 4 letters per param (nullptr = first letters of the name); CAPS shown
    unsigned lfoMask = 0;                    // params that are modulation destinations (bit k); 0 = every named param
    IconFn icon = nullptr;                   // code-drawn icon, only for effects without a picture in src/fxicons.h ([fxicons3])
    const char* iconFile = nullptr;          // or /root/data/sp16app_skin/<iconFile>.png (wins when the file exists)
    FormatFn format = nullptr;               // value text on the FX page (nullptr = the integer)
    const char* tileName = nullptr;          // picker caption (nullptr = displayName)
    ResponseFn response = nullptr;           // [fxvis] EQ / filter picture on the FX page (nullptr = none)
    // numbers stock / 1.63 gave the effects from before this scheme (one-file effects keep the defaults)
    int pickerCode = -1;                     // stock picker code (skin icon p61(code+1)); -1 = own icon
    int tmIndex = -1;                        // src/trackmenu.c FX table index (stock label pictures); -1 = text row
    int lfoOffBase = -1;                     // fixed LFO offset base (uid 0 only)
    int lockIdBase = 0x17;                   // step-lock word id byte for param k = lockIdBase + k (FX1/FX2, k 0..5)
    int pickerOrder = 0;                     // tile order (one-file effects: 1000 + uid, after every older tile)
    const char* origin = nullptr;            // [airwindows] loaded effects: the original's name, for credit ("DeBess")
    const char* note = nullptr;              // [airwindows] loaded effects: one CAPS line about it (picker, page)
    unsigned knobMask = 0;                   // [rings-fx] loaded effects: word-valued params that stay knobs (E16_FX_PARAM_KNOB)
    bool ownPicture = false;                 // [rings-fx] loaded effects: it brings a moving picture (e16_fx_screen, pages/PicScreen.h)
    int8_t hand[2][2] = { { -1, -1 }, { -1, -1 } }, hands = 0, tap = -1;   // [clouds-fx] that picture's handles (x, y parameter) and tap (e16_fx_handles)
    const char* group = nullptr;             // [airwindows] loaded effects: their set's name ("AIRWINDOWS")
    const char* treeName() const { return type != nullptr ? type->treeName : ""; }
    bool modulates (int k) const
    {
        if (type == nullptr || k < 0 || k >= type->numParams || ! type->params[k].name[0]) return false;
        if (type->params[k].treeKey != nullptr && ! std::strcmp (type->params[k].treeKey, "bSync")) return false;
        return lfoMask == 0 || (lfoMask >> k & 1u) != 0;
    }
};

constexpr int kMaxUid = 16;
// [airwindows] LOADED effects (Engines/<name>/<name>.e16fx, engines/e16_effect.h; fx/Loaded.h makes their Defs): Def::uid
// = kLoadedUid + the effect's own uid (1..32). Their destination ids are a second range nobody else uses (INSTRUMENT:
// 2000..2069): dest = 3000 + 36 * (uid - 1) + 12 * slot + k. They sit in their own table, not in defs().
constexpr int kLoadedUid = 100, kMaxLoaded = 32;
constexpr int kLoadDestFirst = 3000, kLoadDestLast = kLoadDestFirst + 36 * kMaxLoaded - 1;
constexpr int kExtDestFirst = 400, kExtDestLast = 999;
constexpr int kMaxDefs = 64;

inline int extDest (int uid, int slot, int k)
{
    if (uid > kLoadedUid) return kLoadDestFirst + 36 * (uid - kLoadedUid - 1) + 12 * slot + k;      // [airwindows]
    return kExtDestFirst + 36 * (uid - 1) + 12 * slot + k;
}
inline bool isExtDest (int dest) { return (dest >= kExtDestFirst && dest <= kExtDestLast) || (dest >= kLoadDestFirst && dest <= kLoadDestLast); }

// [airwindows] the loaded effects: written on the UI thread (a scan), each entry published once and never changed or
// removed while the app runs, so the audio thread may read it (destination ids) without a lock
struct LoadedDefs
{
    std::atomic<const Def*> slot[kMaxLoaded] {};      // by uid - 1
    const Def* order[kMaxLoaded] {};                  // UI thread: picker order
    int n = 0;
    const Def* byUid (int uid) const                  // Def::uid (kLoadedUid + 1 ..)
    {
        const int i = uid - kLoadedUid - 1;
        return i >= 0 && i < kMaxLoaded ? slot[i].load (std::memory_order_acquire) : nullptr;
    }
    const Def* byTree (const char* tn) const
    {
        if (tn != nullptr)
            for (auto& s : slot) if (const Def* d = s.load (std::memory_order_acquire); d != nullptr && ! std::strcmp (d->treeName(), tn)) return d;
        return nullptr;
    }
    const Def* const* begin() const { return order; }
    const Def* const* end() const { return order + n; }
};
inline LoadedDefs& loaded() { static LoadedDefs l; return l; }

// The registry: fixed capacity, filled during static initialisation (one Registrar per effect), read-only afterwards.
// Kept sorted by pickerOrder (one-file effects: by uid), so the order never depends on include order.
struct DefList
{
    const Def* d[kMaxDefs] {};
    int n = 0;
    const char* problem = nullptr;           // first registration error (duplicate uid / tree name, bad uid, full)
    const Def* const* begin() const { return d; }
    const Def* const* end() const { return d + n; }
    const Def* byTree (const char* tn) const
    {
        if (tn == nullptr) return nullptr;
        for (int i = 0; i < n; ++i) if (! std::strcmp (d[i]->treeName(), tn)) return d[i];
        return loaded().byTree (tn);                  // [airwindows]
    }
    const Def* byUid (int uid) const
    {
        if (uid <= 0) return nullptr;
        if (uid > kLoadedUid) return loaded().byUid (uid);                                          // [airwindows]
        for (int i = 0; i < n; ++i) if (d[i]->uid == uid) return d[i];
        return nullptr;
    }
};
inline DefList& defsMutable() { static DefList l; return l; }
inline const DefList& defs() { return defsMutable(); }

inline bool registerDef (const Def& x)
{
    auto& l = defsMutable();
    if (x.type == nullptr) { if (! l.problem) l.problem = "FX def without a TypeInfo"; return false; }
    if (x.uid < 0 || x.uid > kMaxUid) { if (! l.problem) l.problem = "FX uid out of range 1..16"; return false; }
    if (x.uid == 0 && x.lfoOffBase < 0) { if (! l.problem) l.problem = "FX def needs a uid"; return false; }
    if (l.byTree (x.treeName()) != nullptr) { if (! l.problem) l.problem = "duplicate FX tree name"; return false; }
    if (l.byUid (x.uid) != nullptr) { if (! l.problem) l.problem = "duplicate FX uid"; return false; }
    if (l.n >= kMaxDefs) { if (! l.problem) l.problem = "FX registry full"; return false; }
    const int order = x.uid > 0 ? 1000 + x.uid : x.pickerOrder;
    int i = l.n++;
    for (; i > 0; --i)                                       // insertion by order
    {
        const Def* p = l.d[i - 1];
        if ((p->uid > 0 ? 1000 + p->uid : p->pickerOrder) <= order) break;
        l.d[i] = p;
    }
    l.d[i] = &x;
    return true;
}

struct Registrar { explicit Registrar (const Def& d) { registerDef (d); } };

// dest id -> effect / slot / param of a one-file effect (false: not such an id, or the param is no destination)
inline bool extDecode (int dest, const Def*& def, int& slot, int& k)
{
    if (! isExtDest (dest)) return false;
    const bool ld = dest >= kLoadDestFirst;                                                             // [airwindows]
    const int r = dest - (ld ? kLoadDestFirst : kExtDestFirst), uid = (ld ? kLoadedUid : 0) + r / 36 + 1;
    slot = r % 36 / 12; k = r % 12;
    def = defs().byUid (uid);
    return def != nullptr && def->modulates (k);
}
}

// file scope of an effect header:  SP16_REGISTER_FX (ChannelEq, channelEqDef());
#define SP16_REGISTER_FX(name, def) inline const ::fx::Registrar sp16FxRegistrar_##name { def }
