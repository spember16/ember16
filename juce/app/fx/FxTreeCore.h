// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxframe] Insert FX node <-> values (JUCE data structures only, no app state: Mac-testable, tools/fxtree_test.cpp).
// Storage facts: see fx/FxTree.h.
#pragma once
#include <JuceHeader.h>
#include "Registry.h"
#include "FxHost.h"
#include "stock/StockFx.h"
#include <cstring>

namespace fxtree
{
// a node shaped like stock's empty insert slot (mastress.prj, saved by our 1.62: InsertFx2 is exactly this)
inline juce::ValueTree makeInsertFxNode (const juce::Identifier& name)
{
    juce::ValueTree n (name);
    n.setProperty ("effectType", "Off", nullptr);
    n.setProperty ("bSync", false, nullptr);
    n.setProperty ("bBypass", false, nullptr);
    n.setProperty ("bType1", "FilterTypeOff", nullptr);
    n.setProperty ("bType2", "FilterTypeOff", nullptr);
    juce::Array<juce::var> ps;
    for (int k = 0; k < 6; ++k) { juce::Array<juce::var> pr; pr.add ("None"); pr.add (0.0); ps.add (juce::var (pr)); }
    n.setProperty ("params", ps, nullptr);
    return n;
}

// [airwindows] A LOADED effect (fx/Loaded.h) never writes its name where stock and other apps look: the node stays stock's
// empty slot (effectType "Off", zero params) and carries our side data, which the re-save sidecar brings back:
//     sp16xFx      the effect's id ("org.ember16.aw.debess")      sp16xFxName  its name, shown while it is missing
//     sp16xFxVals  "key=value key=value ..." in the effect's own whole numbers, unknown keys kept
// They count only while effectType is "Off" (as Sp16BusFx on the bus): an effect picked in stock wins.
inline const juce::Identifier& kFxId() { static const juce::Identifier i ("sp16xFx"); return i; }
inline const juce::Identifier& kFxName() { static const juce::Identifier i ("sp16xFxName"); return i; }
inline const juce::Identifier& kFxVals() { static const juce::Identifier i ("sp16xFxVals"); return i; }

inline juce::String typeName (const juce::ValueTree& n)
{
    if (! n.isValid()) return "Off";
    const auto t = n.getProperty ("effectType", "Off").toString();
    if (t == "Off") if (const auto x = n.getProperty (kFxId()).toString(); x.isNotEmpty()) return x;      // [airwindows]
    return t;
}
// [airwindows] the slot's loaded effect is not on this unit: its name ("DE-ESSER"), else empty
inline juce::String missingName (const juce::ValueTree& n)
{
    if (! n.isValid() || n.getProperty ("effectType", "Off").toString() != "Off") return {};
    const auto x = n.getProperty (kFxId()).toString();
    if (x.isEmpty() || fx::loaded().byTree (x.toRawUTF8()) != nullptr) return {};
    const auto nm = n.getProperty (kFxName()).toString();
    return nm.isNotEmpty() ? nm : juce::String ("EFFECT");
}
// [airwindows] commit a type to a slot-shaped node: stock and one-file effects by effectType, loaded ones as above
inline void writeType (juce::ValueTree n, const char* treeName)
{
    const auto* e = fx::load::entryOf (treeName);
    for (auto* id : { &kFxId(), &kFxName(), &kFxVals() }) n.removeProperty (*id, nullptr);
    if (e == nullptr) { n.setProperty ("effectType", juce::String (treeName), nullptr); return; }
    const auto blank = makeInsertFxNode ("InsertFx0");
    for (const char* k : { "effectType", "bSync", "bType1", "bType2", "params" }) n.setProperty (k, blank.getProperty (k), nullptr);
    n.removeProperty ("sp16Params", nullptr);
    n.setProperty (kFxId(), juce::String (e->d->id), nullptr);
    n.setProperty (kFxName(), juce::String (e->d->name), nullptr);
}
inline juce::StringPairArray loadedVals (const juce::ValueTree& n)
{
    juce::StringPairArray a (false);
    for (auto& kv : juce::StringArray::fromTokens (n.getProperty (kFxVals()).toString(), " ", ""))
        if (kv.containsChar ('=')) a.set (kv.upToFirstOccurrenceOf ("=", false, false), kv.fromFirstOccurrenceOf ("=", false, false));
    return a;
}
inline const fx::TypeInfo* type (const juce::ValueTree& n) { return fx::find (typeName (n).toRawUTF8(), fx::Kind::Insert); }
inline bool bypassed (const juce::ValueTree& n) { return n.isValid() && (bool) n.getProperty ("bBypass", false); }

inline int positional (const fx::TypeInfo& ty, int k)          // index among the params without a treeKey
{
    int i = 0;
    for (int j = 0; j < k; ++j) if (ty.params[j].treeKey == nullptr || ! ty.params[j].treeKey[0]) ++i;
    return i;
}

// [stockdiv] RING MOD / TREMOLO / AUTO PAN: SYNC RATE moved to stock's PHASER list (fx/stock/Extras.h). A node of these
// types carries kDivMark once its values are today's; a node without it was saved before: readValues maps its synced
// RATE (lfoRateOfOld, the same length), the first write rewrites it and marks it, so it is never mapped twice. FREE
// values (Hz on the same 0..100) never move. Only these three types get the property (stock nodes save unchanged).
inline const char* const kDivMark = "sp16Div";
inline int legacyRate (const fx::TypeInfo& ty)                  // the RATE param, -1 = not one of them
{
    if (! std::strcmp (ty.treeName, "RingMod")) return 2;
    if (! std::strcmp (ty.treeName, "Tremolo") || ! std::strcmp (ty.treeName, "AutoPan")) return 0;
    return -1;
}

// [echotimes] DELAY / SEND DELAY: TIME on one of our added sync entries (fx/EchoTimes.h). Stock's own value holds stock's
// nearest entry (stock plays that), this property names ours as text ("1/3"). It counts only while SYNC is on and stock's
// value is still that entry; any other TIME, or another effect, removes it. Kept over a stock re-save by the sidecar.
inline const char* const kSyncTime = "sp16xSyncTime";

inline void readValues (const juce::ValueTree& n, const fx::TypeInfo& ty, int32_t* out)
{
    if (const auto* e = fx::load::entryOf (ty.treeName))                     // [airwindows]
    {
        const auto vals = loadedVals (n);
        for (int k = 0; k < ty.numParams && k < fx::kMaxParams; ++k)
        {
            const auto v = vals.getValue (e->d->params[k].key, {});
            out[k] = v.isEmpty() ? ty.params[k].defaultValue : juce::jlimit (ty.params[k].minValue, ty.params[k].maxValue, v.getIntValue());
        }
        return;
    }
    const auto* arr = n.getProperty ("params").getArray();
    const auto* ext = n.getProperty ("sp16Params").getArray();
    for (int k = 0; k < ty.numParams && k < fx::kMaxParams; ++k)
    {
        const auto& p = ty.params[k];
        out[k] = p.defaultValue;
        if (p.treeKey != nullptr && p.treeKey[0])
        {
            const auto v = n.getProperty (p.treeKey);
            if (v.isVoid()) continue;
            if (v.isString())
            {
                const int x = fx::attrToInt != nullptr ? fx::attrToInt (&ty, k, v.toString().toRawUTF8()) : -1;
                if (x >= 0) out[k] = juce::jlimit (p.minValue, p.maxValue, x);
            }
            else out[k] = juce::jlimit (p.minValue, p.maxValue, v.isBool() ? ((bool) v ? 1 : 0) : (int) v);
            continue;
        }
        const int i = positional (ty, k);
        const juce::var* e = nullptr;
        if (i < 6 && arr != nullptr && i < arr->size())
        {
            const auto* pr = (*arr)[i].getArray();
            if (pr != nullptr && pr->size() >= 2) e = &pr->getReference (1);
        }
        else if (i >= 6 && ext != nullptr && i - 6 < ext->size()) e = &ext->getReference (i - 6);
        if (e != nullptr) out[k] = fx::fromNorm (p, (double) *e);
    }
    for (int k = 0; k < ty.numParams && k < fx::kMaxParams; ++k)          // [echotimes] an added TIME, while stock's value is the one we wrote
        if (ty.params[k].times != nullptr && n.hasProperty (kSyncTime) && (bool) n.getProperty ("bSync", false))
            if (const int32_t v = fx::echoFromText (ty.params[k], n.getProperty (kSyncTime).toString().toRawUTF8()); v >= 0 && fx::echoStored (ty.params[k], v) == out[k]) out[k] = v;
    const int lk = legacyRate (ty);                                    // [stockdiv] a node saved before: old SYNC RATE
    if (lk >= 0 && lk < ty.numParams && ! n.hasProperty (kDivMark) && (bool) n.getProperty ("bSync", false))
        out[lk] = fx::stock::lfoRateOfOld (out[lk]);
}

inline void writeRaw (juce::ValueTree n, const fx::TypeInfo& ty, int k, int32_t v);

// [lofidust] LO-FI's texture in the tree. The amounts ARE the state: sp16xLoFiDust / sp16xLoFiNoise = 1..100, no property
// = off, so the TEXTURE box and the knobs cannot disagree. The box switching one off keeps its amount beside it
// (sp16xLoFiDustKept) for the next time; sp16xLoFiTone is absent at 50. All of them are extras to the re-save sidecar.
constexpr int kTexDust = 8, kTexNoise = 9;                             // params of fx::stock::kLoFiType
constexpr int kTexStart = 40;                                          // the box's amount for a texture never set
inline juce::Identifier keptKey (const fx::ParamInfo& p) { return juce::Identifier (juce::String (p.treeKey) + "Kept"); }
inline int textureOf (const int32_t* v) { return (v[kTexDust] > 0 ? 1 : 0) | (v[kTexNoise] > 0 ? 2 : 0); }   // 0 OFF 1 DUST 2 NOISE 3 both
// the box picks `choice`: set (k, amount) for each amount that changes (the caller's tree + engine write)
template <typename Set>
inline void pickTexture (juce::ValueTree n, const fx::TypeInfo& ty, int choice, Set set)
{
    if (! n.isValid() || &ty != &fx::stock::kLoFiType) return;
    int32_t v[fx::kMaxParams] {};
    readValues (n, ty, v);
    for (int b = 0; b < 2; ++b)
    {
        const int k = kTexDust + b;
        const auto& p = ty.params[k];
        const bool want = (choice >> b & 1) != 0;
        if (want == (v[k] > 0)) continue;
        const int kept = juce::jlimit (0, p.maxValue, (int) n.getProperty (keptKey (p), 0));
        set (k, want ? (kept > 0 ? kept : kTexStart) : 0);
        if (! want) n.setProperty (keptKey (p), (int) v[k], nullptr);
    }
}
// another effect takes the node: LO-FI's own values go with it (a later LO-FI there starts clean)
inline void dropTexture (juce::ValueTree n)
{
    for (int i = n.getNumProperties(); --i >= 0;)
        if (n.getPropertyName (i).toString().startsWith ("sp16xLoFi")) n.removeProperty (n.getPropertyName (i), nullptr);
}
// [stockdiv] an old node -> today's values + kDivMark (no-op for other types / marked nodes)
inline void upgrade (juce::ValueTree n, const fx::TypeInfo& ty)
{
    const int lk = legacyRate (ty);
    if (lk < 0 || ! n.isValid() || n.hasProperty (kDivMark)) return;
    if ((bool) n.getProperty ("bSync", false))
    {
        int32_t v[fx::kMaxParams] {};
        readValues (n, ty, v);                                         // mapped (not marked yet)
        writeRaw (n, ty, lk, v[lk]);
    }
    n.setProperty (kDivMark, 1, nullptr);
}
inline void writeValue (juce::ValueTree n, const fx::TypeInfo& ty, int k, int32_t v)
{
    if (! n.isValid() || k < 0 || k >= ty.numParams) return;
    upgrade (n, ty);                                                   // [stockdiv] before today's value lands
    writeRaw (n, ty, k, v);
}
inline void writeRaw (juce::ValueTree n, const fx::TypeInfo& ty, int k, int32_t v)
{
    if (! n.isValid() || k < 0 || k >= ty.numParams) return;
    if (const auto* e = fx::load::entryOf (ty.treeName))                     // [airwindows]
    {
        auto vals = loadedVals (n);
        vals.set (e->d->params[k].key, juce::String (v));
        juce::StringArray o;
        for (int i = 0; i < vals.size(); ++i) o.add (vals.getAllKeys()[i] + "=" + vals.getAllValues()[i]);
        n.setProperty (kFxVals(), o.joinIntoString (" "), nullptr);
        return;
    }
    const auto& p = ty.params[k];
    if (fx::ownKey (p))                                                // [lofidust] ours: a default leaves no property
    {
        if (v == p.defaultValue) n.removeProperty (p.treeKey, nullptr); else n.setProperty (p.treeKey, (int) v, nullptr);
        n.removeProperty (keptKey (p), nullptr);                       // a set amount replaces the remembered one
        return;
    }
    if (p.treeKey != nullptr && p.treeKey[0])
    {
        const auto cur = n.getProperty (p.treeKey);
        if (const char* str = fx::attrFromInt != nullptr ? fx::attrFromInt (&ty, k, v) : nullptr) n.setProperty (p.treeKey, juce::String (str), nullptr);
        else if (cur.isBool() || (p.minValue == 0 && p.maxValue == 1)) n.setProperty (p.treeKey, v != 0, nullptr);
        else n.setProperty (p.treeKey, v, nullptr);
        return;
    }
    const int i = positional (ty, k);
    if (i >= 6 && ! p.name[0]) return;           // [merge] unnamed extras (DUCKER's TRIGGER pulse) never reach the tree
    if (i == 0)                                  // [echotimes]
    {
        if (fx::echoIsAdded (p, v)) n.setProperty (kSyncTime, juce::String (fx::echoEntry (*p.times, fx::echoIndex (p, v)).text), nullptr);
        else n.removeProperty (kSyncTime, nullptr);
    }
    const double d = (double) (float) fx::toNorm (p, fx::echoStored (p, v));
    if (i < 6)
    {
        juce::Array<juce::var> ps;
        if (const auto* arr = n.getProperty ("params").getArray()) ps = *arr;
        while (ps.size() < 6) { juce::Array<juce::var> pr; pr.add ("None"); pr.add (0.0); ps.add (juce::var (pr)); }
        juce::Array<juce::var> pr;
        if (const auto* old = ps[i].getArray()) pr = *old;
        while (pr.size() < 2) pr.add (pr.isEmpty() ? juce::var ("None") : juce::var (0.0));
        pr.set (1, d);
        ps.set (i, juce::var (pr));
        n.setProperty ("params", ps, nullptr);
    }
    else
    {
        juce::Array<juce::var> ex;
        if (const auto* arr = n.getProperty ("sp16Params").getArray()) ex = *arr;
        while (ex.size() <= i - 6) ex.add (0.0);
        ex.set (i - 6, d);
        n.setProperty ("sp16Params", ex, nullptr);
    }
}

}
