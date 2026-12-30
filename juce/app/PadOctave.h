// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [padoct] the OCTAVE of the SCALE pads (ours; user 2026-12-21): hold SCALE + turn the selector (PadModes::scaleTurn), or
// PLUGIN page > NOTES > OCTAVE. UI thread.
//   - One octave per track, -4..+4. An instrument whose parts are its own voices (DREAMS' six windows; e16_engine
//     part_count / Engine::playSlot) has one PER VOICE: the voice the pads play now, so BASS moves and KEYS stays.
//   - It moves only what the SCALE pads play next (and what REC / a held step takes from them): PadModes adds it to the
//     pad's note, before TRANSPOSE and the GLOBAL KEY stage. Steps, generators, MIDI IN and Push's notes never read it.
//     A note outside 0..127 (a sample track: outside its TIME STRETCH pitch range) stays silent, its pad dark.
//   - DRUM MAP (fixed notes) and THRU tracks have none.
// Stored: TrackData sp16xPadOct = "<slot>:<octave>,..." (slot 0 = the whole track, 1..16 = that voice), only what is not
// 0; none = no property. Stock never reads it; it goes with the track (scene / track copy, SWAP, the re-save sidecar).
#pragma once
#include <JuceHeader.h>
#include "AppContext.h"
#include "TrackType.h"
#include "Features.h"
#include "Log.h"
#include "chords/ChordBank.h"

namespace padoct
{
constexpr const char* kProp = "sp16xPadOct";
constexpr int kMax = 4, kSlots = 17;

inline int read (const juce::ValueTree& td, int slot)
{
    if (! td.hasProperty (kProp)) return 0;
    for (const auto& e : juce::StringArray::fromTokens (td.getProperty (kProp).toString(), ",", ""))
        if (e.containsChar (':') && e.upToFirstOccurrenceOf (":", false, false).getIntValue() == slot)
            return juce::jlimit (-kMax, kMax, e.fromFirstOccurrenceOf (":", false, false).getIntValue());
    return 0;
}
inline void write (juce::ValueTree td, int slot, int oct)
{
    if (! td.isValid() || slot < 0 || slot >= kSlots) return;
    juce::String s;
    for (int k = 0; k < kSlots; ++k)
        if (const int o = k == slot ? juce::jlimit (-kMax, kMax, oct) : read (td, k); o != 0) s << (s.isEmpty() ? "" : ",") << k << ":" << o;
    if (s.isEmpty()) td.removeProperty (kProp, nullptr); else td.setProperty (kProp, s, nullptr);
}

inline juce::ValueTree node (AppContext& app, int t)
{
    if (app.project == nullptr) return {};
    return app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t & 15));
}
inline int get (AppContext& app, int t) { return read (node (app, t), app.engine.playSlot (t & 15)); }
inline void set (AppContext& app, int t, int oct)
{
    const int slot = app.engine.playSlot (t & 15);
    write (node (app, t), slot, oct);
    logLine ("pads: track " + juce::String ((t & 15) + 1) + (slot > 0 ? " voice " + juce::String (slot) : juce::String()) + " octave " + juce::String (get (app, t)));
}
// why this track's SCALE pads have no octave ("" = they have one)
inline juce::String blocked (AppContext& app, int t)
{
    const auto td = node (app, t);
    const auto ty = ttype::of (td);
    if (ty == ttype::Thru) return "THRU";
    if (! ttype::playsNotes (ty) || (feat::on (feat::Chords) && chords::Bank::padChords (td))) return {};
    return (int) td.getChildWithName ("ScaleSettingMidi").getProperty ("sp16DrumOn", 0) == 1 ? "DRUM MAP" : "";
}
// "BASS" (the instrument's own name of the voice; two of a name: "3 KEYS", as DREAMS' windows), "VOICE 2", "TRACK 5"
inline juce::String who (AppContext& app, int t)
{
    const int slot = app.engine.playSlot (t & 15);
    if (slot <= 0) return "TRACK " + juce::String ((t & 15) + 1);
    const auto name = app.engine.partName (t & 15, slot);
    if (name.isEmpty()) return "VOICE " + juce::String (slot);
    for (int k = 1; k < kSlots; ++k) if (k != slot && app.engine.partName (t & 15, k) == name) return juce::String (slot) + " " + name;
    return name;
}
inline juce::String text (int oct) { return (oct > 0 ? "+" : "") + juce::String (oct); }
inline juce::String message (AppContext& app, int t)
{
    const auto dot = juce::String::fromUTF8 (" \xc2\xb7 ");
    if (const auto b = blocked (app, t); b.isNotEmpty()) return b + dot + "NO OCTAVE";
    return who (app, t) + dot + "OCTAVE " + text (get (app, t));
}
}
