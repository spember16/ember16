// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midifx] MIDI FX storage: our own child of the track's node (stock 1.60 ignores it; a stock re-save drops it and the
// re-save sidecar, Resave.h, restores it; scene copy / track SWAP / .scn export copy whole TrackData nodes, so it goes
// along as every track setting does):
//   SceneDataN/TrackDataM/Sp16MidiFx
//     Slot (index 0..2, type = the effect's tree name, "" = NONE, p0 .. p11 = the values)
// Absent node / slot = NONE. UI thread.
#pragma once
#include <JuceHeader.h>
#include "Core.h"

namespace mfxtree
{
inline const char* kNode = "Sp16MidiFx";

inline juce::ValueTree slotNode (const juce::ValueTree& track, int s)
{
    const auto n = track.getChildWithName (kNode);
    for (auto c : n) if (c.hasType ("Slot") && (int) c.getProperty ("index", -1) == s) return c;
    return {};
}
inline const mfx::Def* type (const juce::ValueTree& track, int s)
{
    const auto n = slotNode (track, s);
    return n.isValid() ? mfx::Registry::get().byName (n.getProperty ("type").toString().toRawUTF8()) : nullptr;
}
inline void values (const juce::ValueTree& track, int s, int32_t* v)
{
    const auto* d = type (track, s);
    mfx::defaults (d, v);
    if (d == nullptr) return;
    const auto n = slotNode (track, s);
    for (int k = 0; k < d->numParams; ++k)
    {
        const auto key = juce::Identifier ("p" + juce::String (k));
        if (n.hasProperty (key)) v[k] = juce::jlimit (d->params[k].lo, d->params[k].hi, (int) n.getProperty (key));
    }
}
// a new type: its defaults (nullptr = NONE: the slot node goes, the node too once empty)
inline void setType (juce::ValueTree track, int s, const mfx::Def* d)
{
    if (! track.isValid()) return;
    auto n = track.getChildWithName (kNode);
    auto sl = slotNode (track, s);
    if (d == nullptr)
    {
        if (sl.isValid()) n.removeChild (sl, nullptr);
        if (n.isValid() && n.getNumChildren() == 0) track.removeChild (n, nullptr);
        return;
    }
    if (! n.isValid()) { n = juce::ValueTree (kNode); track.appendChild (n, nullptr); }
    if (! sl.isValid()) { sl = juce::ValueTree ("Slot"); sl.setProperty ("index", s, nullptr); n.appendChild (sl, nullptr); }
    sl.removeAllProperties (nullptr);
    sl.setProperty ("index", s, nullptr);
    sl.setProperty ("type", juce::String (d->treeName), nullptr);
    for (int k = 0; k < d->numParams; ++k) sl.setProperty ("p" + juce::String (k), d->params[k].def, nullptr);
}
inline void setValue (juce::ValueTree track, int s, int k, int32_t v)
{
    auto sl = slotNode (track, s);
    if (sl.isValid()) sl.setProperty ("p" + juce::String (k), (int) v, nullptr);
}
// the track's three slots -> the engine's chain
inline void push (mfx::Host& h, const juce::ValueTree& track, int t)
{
    for (int s = 0; s < mfx::kSlots; ++s)
    {
        int32_t v[mfx::kParams];
        values (track, s, v);
        h.setSlot (t, s, type (track, s), v);
    }
}
}
