// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [busfx] MIXER > MASTER/SEND FX: every effect the bus can run (user 2026-11-27, OPTIMIZATION_NOTES item 9: "fx
// setting in mixer should also have all the fx in track available").
//   - picker page 1 = stock's 11 bus tiles exactly as stock (NONE + mix::busTypes(), stock's bank order);
//   - page 2+ = every insert effect the bus bank does not hold, in the track picker's order (fx::insertPickerOrder()
//     minus the eight classes the bank shares with the inserts): stock's insert DELAY and DUCKER, our REVERB plate,
//     TAPE ECHO, RING MOD, TREMOLO, AUTO PAN, AUTO WAH, LIMITER and every one-file effect (fx/ours/*.h) - a new effect
//     shows up here by itself.
// Storage (mix/MixTree.h): a bank type lives in stock's own SendFx / MasterFx node; one of these (stock cannot run them
// on a bus) = stock node effectType "Off" + our child node Sp16BusFx shaped like an InsertFxN node (fxtree read /
// write unchanged; the re-save sidecar brings it back after a stock save, stock keeps its own choice when it edited
// the scene). Plain C++ (no JUCE): tools/busfx_test.cpp.
#pragma once
#include <cstring>
#include <vector>
#include "BusFx.h"
#include "../fx/Registry.h"

namespace mix
{
struct BusChoice
{
    const char* tree;               // stock node effectType (bank) or Sp16BusFx effectType (insert); "Off" = NONE
    int bank;                       // bank index 0..9, -1 = NONE or an insert type
    const fx::TypeInfo* type;       // nullptr = NONE
    const char* caption;            // picker tile text
};

// insert types the bus bank already has (the same TypeInfo objects): skipped on page 2
inline bool inBank (const fx::TypeInfo* t)
{
    for (int i = 0; i < kBusTypes; ++i) if (busTypes()[i].type == t) return true;
    return false;
}

inline const std::vector<BusChoice>& busChoices()
{
    static std::vector<BusChoice> v = []
    {
        std::vector<BusChoice> l; l.reserve (fx::kMaxDefs + fx::kMaxLoaded);
        l.push_back ({ "Off", -1, nullptr, "NONE" });
        for (int i = 0; i < kBusTypes; ++i)
            l.push_back ({ busTypes()[i].type->treeName, i, busTypes()[i].type,
                           busTypes()[i].type == &fx::stock::kEq2BandType ? "2 BAND EQ" : busTypes()[i].label });
        for (const char* tn : fx::insertPickerOrder())
        {
            const auto* t = fx::find (tn, fx::Kind::Insert);
            if (t == nullptr || inBank (t) || fx::loaded().byTree (tn) != nullptr) continue;   // [airwindows] loaded: below
            const auto* ex = fx::extra (tn);
            // page 1 already has a DELAY and a REVERB (stock's send classes): the insert twins say what they are
            const char* cap = ! std::strcmp (tn, "FxType_InsertDelay") ? "TRACK DELAY"
                            : ! std::strcmp (tn, "Reverb") ? "TRACK REVERB"
                            : ex != nullptr && ex->tileName != nullptr ? ex->tileName : t->displayName;
            l.push_back ({ tn, -1, t, cap });
        }
        return l;
    }();
    static int have = 0;                                          // [airwindows] effects loaded since (UI thread)
    for (; have < fx::loaded().n; ++have) { const auto* t = fx::loaded().order[have]->type; v.push_back ({ t->treeName, -1, t, t->displayName }); }
    return v;
}
constexpr int kBusPage1 = 1 + kBusTypes;                 // NONE + the bank

// choice index of a stored state: stock node type + (when that is "Off") our child's type; 0 = NONE
inline int choiceOf (const char* stockType, const char* oursType)
{
    const auto& c = busChoices();
    const int b = busIndex (stockType);
    if (b >= 0) return 1 + b;
    if (oursType != nullptr && oursType[0] && std::strcmp (oursType, "Off"))
        for (size_t i = kBusPage1; i < c.size(); ++i) if (! std::strcmp (c[i].tree, oursType)) return (int) i;
    return 0;
}

// stock picker codes of the bank tiles (icons p61(code+1)): their insert twins', DELAY 0xa, REVERB 0xb
inline int bankCode (int bank)
{
    static const int codes[kBusTypes] = { 0xa, 0xb, 1, 2, 0xc, 0xd, 9, 0xe, 8, 3 };
    return bank >= 0 && bank < kBusTypes ? codes[bank] : -1;
}
}
