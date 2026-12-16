// [fxframe] Insert FX node <-> values (JUCE data structures only, no app state: Mac-testable, tools/fxtree_test.cpp).
// Storage facts: see fx/FxTree.h.
#pragma once
#include <JuceHeader.h>
#include "Registry.h"
#include "FxHost.h"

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

inline juce::String typeName (const juce::ValueTree& n) { return n.isValid() ? n.getProperty ("effectType", "Off").toString() : juce::String ("Off"); }
inline const fx::TypeInfo* type (const juce::ValueTree& n) { return fx::find (typeName (n).toRawUTF8(), fx::Kind::Insert); }
inline bool bypassed (const juce::ValueTree& n) { return n.isValid() && (bool) n.getProperty ("bBypass", false); }

inline int positional (const fx::TypeInfo& ty, int k)          // index among the params without a treeKey
{
    int i = 0;
    for (int j = 0; j < k; ++j) if (ty.params[j].treeKey == nullptr || ! ty.params[j].treeKey[0]) ++i;
    return i;
}

inline void readValues (const juce::ValueTree& n, const fx::TypeInfo& ty, int32_t* out)
{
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
}

inline void writeValue (juce::ValueTree n, const fx::TypeInfo& ty, int k, int32_t v)
{
    if (! n.isValid() || k < 0 || k >= ty.numParams) return;
    const auto& p = ty.params[k];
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
    const double d = (double) (float) fx::toNorm (p, v);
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
