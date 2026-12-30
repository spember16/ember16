// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [busfx] The bus effect in the project tree (JUCE data only, no app state: tools/busfx_tree_test.cpp).
//   SceneDataN > SendFx / MasterFx  {effectType, bSync, bBypass, bType1, bType2, params}   stock's node
//                 > Sp16BusFx       {effectType, bSync, bBypass, bType1, bType2, params, sp16Params}   ours (InsertFxN shape)
// A bank type (stock's ten bus effects) lives in stock's node exactly as stock writes it, and picking one removes our
// child. Any other effect (mix/BusPick.h page 2) = stock's effectType "Off" + our child holding the type and values.
// Our child counts ONLY while stock's effectType is "Off": stock 1.60 opening the project sees "Off" = no effect (dry,
// MIXER TYPE NONE) and ignores the unknown child; stock's own SAVE drops the child, the re-save sidecar (Resave.h)
// puts it back unless stock edited that scene (then stock's choice stands).
#pragma once
#include <JuceHeader.h>
#include <array>
#include <map>
#include "BusPick.h"
#include "../fx/FxTreeCore.h"

namespace bustree
{
inline const juce::Identifier& kOurs() { static const juce::Identifier id ("Sp16BusFx"); return id; }

inline juce::ValueTree ours (const juce::ValueTree& stock) { return stock.isValid() ? stock.getChildWithName (kOurs()) : juce::ValueTree(); }
inline bool isOurs (const juce::ValueTree& n) { return n.isValid() && n.hasType (kOurs()); }

// the node holding the running effect's type + values
inline juce::ValueTree eff (const juce::ValueTree& stock)
{
    if (fxtree::typeName (stock) == "Off")
    {
        auto c = ours (stock);
        if (c.isValid() && fx::find (fxtree::typeName (c).toRawUTF8(), fx::Kind::Insert) != nullptr) return c;
    }
    return stock;
}
// [airwindows] our child holds a loaded effect that is not on this unit: its name, else empty (the child is kept)
inline juce::String missingName (const juce::ValueTree& stock) { return fxtree::typeName (stock) == "Off" ? fxtree::missingName (ours (stock)) : juce::String(); }
inline const fx::TypeInfo* type (const juce::ValueTree& n)
{
    if (! n.isValid()) return nullptr;
    const auto tn = fxtree::typeName (n);
    return isOurs (n) ? fx::find (tn.toRawUTF8(), fx::Kind::Insert) : mix::busType (tn.toRawUTF8());
}
// picker choice index (mix::busChoices) of the stored state, 0 = NONE
inline int choice (const juce::ValueTree& stock)
{
    const auto e = eff (stock);
    return mix::choiceOf (fxtree::typeName (stock).toRawUTF8(), isOurs (e) ? fxtree::typeName (e).toRawUTF8() : nullptr);
}

// one value into n (eff()): our child = the insert layout (fx/FxTreeCore.h); stock's node = the same, plus stock's
// param names for the named bank types (DelayTime .., ReverbPreDelay ..)
inline void writeValue (juce::ValueTree n, const fx::TypeInfo& ty, int k, int32_t v)
{
    fxtree::writeValue (n, ty, k, v);
    if (isOurs (n)) return;
    const int bi = mix::busIndex (ty.treeName);
    if (bi < 0) return;
    const auto& bt = mix::busTypes()[bi];
    const int i = fxtree::positional (ty, k);
    if (i < 6 && bt.names[i] != nullptr && bt.names[i][0] && (ty.params[k].treeKey == nullptr || ty.params[k].treeKey[0] == 0))
    {
        juce::Array<juce::var> ps;
        if (const auto* arr = n.getProperty ("params").getArray()) ps = *arr;
        if (i < ps.size())
            if (const auto* pr = ps[i].getArray())
            {
                juce::Array<juce::var> q = *pr;
                if (q.size() >= 1) q.set (0, juce::String (bt.names[i]));
                ps.set (i, juce::var (q));
                n.setProperty ("params", ps, nullptr);
            }
    }
}

using Memory = std::map<juce::String, std::array<int32_t, fx::kMaxParams>>;

// commit choice ci (mix::busChoices index, 0 = NONE) to a SendFx / MasterFx node. mem / key: the values each type had
// before (key = scene + mode), so a type picked again comes back as it was (stock: DELAY re-picked kept 509 .. 100).
inline void setChoice (juce::ValueTree stock, int ci, Memory* mem, const juce::String& key)
{
    const auto& ch = mix::busChoices();
    if (! stock.isValid() || ci < 0 || ci >= (int) ch.size()) return;
    {   // remember the outgoing type's values
        const auto e = eff (stock);
        if (const auto* ty = type (e); ty != nullptr && mem != nullptr)
        {
            std::array<int32_t, fx::kMaxParams> a {};
            fxtree::readValues (e, *ty, a.data());
            (*mem)[key + (isOurs (e) ? "/i/" : "/b/") + ty->treeName] = a;
        }
    }
    const auto& c = ch[(size_t) ci];
    fxtree::dropTexture (stock);                                      // [lofidust]
    stock.removeProperty (fxtree::kSyncTime, nullptr);            // [echotimes] the old effect's (a DELAY writes its own below)
    juce::ValueTree n;
    if (c.type == nullptr || c.bank >= 0)
    {
        if (auto o = ours (stock); o.isValid()) stock.removeChild (o, nullptr);
        stock.setProperty ("effectType", juce::String (c.tree), nullptr);
        n = stock;
    }
    else
    {
        stock.setProperty ("effectType", "Off", nullptr);
        if (auto o = ours (stock); o.isValid()) stock.removeChild (o, nullptr);
        n = fxtree::makeInsertFxNode (kOurs());
        fxtree::writeType (n, c.tree);                                 // [airwindows] loaded effects: side data in our child
        stock.appendChild (n, nullptr);
    }
    if (c.type == nullptr) return;
    const juce::String mk = key + (c.bank >= 0 ? "/b/" : "/i/") + c.type->treeName;
    const auto it = mem != nullptr ? mem->find (mk) : Memory::iterator();
    for (int k = 0; k < c.type->numParams; ++k)
        writeValue (n, *c.type, k, mem != nullptr && it != mem->end() ? it->second[(size_t) k] : fx::pickOf (c.type->params[k]));   // [fix163]
}
}
