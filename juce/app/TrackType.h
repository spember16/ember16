// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [tracktypes] TRACK TYPE of a track: the one place that knows how stock stores it.
//
//       0 SAMPLE (trackMode 0, midimode -1), 1 THRU (1, -1), 2 MIDI (2, 0), 3 "TORAIZ AS-1" (2, 1).
//     So an AS-1 track is a MIDI track whose MidiTrackData > MidiModeData midimode is 1.
//     1) re-initialises the MIDI CC data (CC1/CC2 parameters 2..11 to the mode's defaults: TrackCc::resetForMode) and
//     tells the FX param manager the mode (-1 for SAMPLE / THRU).
// TrackData trackMode strings: "Sample" seen in every stock save; "Thru" verified ([integrate] emulator 2026-11-26: a
// THRU track saved by stock reads trackMode='Thru'); "Midi" verified by tracktypes' stock save.
// [plugintrack] PLUGIN (ours, docs/PLUGINS.md): trackMode stays "Sample" (stock opens it as the SAMPLE track it was:
// silent unless a sample is still assigned) + our TrackData property sp16xPlugin = the CLAP id ("" = none chosen yet),
// sp16xPluginFile = the .clap file name, sp16xPluginState = its clap.state (base64). Unknown to stock: the re-save
// sidecar (Resave.h) keeps them.
// [instruments] INSTRUMENT (ours, docs/ENGINES.md): an EMBER16 engine (Engines/<name>/<name>.e16) plays the track. To
// stock / DriftOS it is exactly what a PLUGIN track is: trackMode "Sample" (no sample assigned = silent; the steps are
// the PLUGIN note steps, a PITCH lock + our words 0x13..0x15, SeqCore.h), so the .prj stays a valid stock project. Ours:
// TrackData sp16xEngine = the engine id ("" = none chosen yet), sp16xEngineName = its name (shown while the engine is
// missing), sp16xEngineState = the parameters + the engine's own data as key=value lines (readable text),
// sp16xEngineLocks = its step locks. The re-save sidecar keeps them; a missing engine never removes them.
#pragma once
#include <JuceHeader.h>

namespace ttype
{
enum Type { Sample = 0, Thru = 1, Midi = 2, As1 = 3, Plugin = 4, Instrument = 5 };   // [instruments] Instrument
constexpr int kCount = 6;
inline int clampType (int t) { return t >= 0 && t < kCount ? t : 0; }
inline const char* listName (int t)  { static const char* n[kCount] = { "SAMPLE", "THRU", "MIDI", "TORAIZ AS-1", "PLUGIN", "INSTRUMENT" }; return n[clampType (t)]; }
inline const char* modeString (int t) { static const char* m[kCount] = { "Sample", "Thru", "Midi", "Midi", "Sample", "Sample" }; return m[clampType (t)]; }
constexpr const char* kPluginProp = "sp16xPlugin";                    // [plugintrack]
constexpr const char* kEngineProp = "sp16xEngine";                    // [instruments]
inline int midiMode (int t) { return t == Midi ? 0 : t == As1 ? 1 : -1; }

inline juce::ValueTree modeNode (const juce::ValueTree& td)
{
    return td.getChildWithName ("MidiTrackData").getChildWithName ("MidiModeData");
}
inline Type of (const juce::ValueTree& td)
{
    const auto mode = td.getProperty ("trackMode", "Sample").toString();
    if (mode.equalsIgnoreCase ("Thru")) return Thru;
    if (mode.containsIgnoreCase ("Midi")) return (int) modeNode (td).getProperty ("midimode", -1) == 1 ? As1 : Midi;
    if (td.hasProperty (kEngineProp)) return Instrument;                 // [instruments]
    return td.hasProperty (kPluginProp) ? Plugin : Sample;                // [plugintrack]
}
inline bool isMidiFamily (Type t) { return t == Midi || t == As1; }
// [plugnotes] a track that plays notes (pads / SCALE / chords / note steps / MIDI IN / MIDI FX): MIDI, AS-1 and PLUGIN.
// isMidiFamily stays MIDI / AS-1 only (it also means: CC pages, MIDI MIXER, channels, DIN / USB output)
inline bool playsNotes (Type t) { return isMidiFamily (t) || t == Plugin || t == Instrument; }
// [instruments] the PLUGIN family: a track an instance of the rack plays (a CLAP plug-in or an EMBER16 engine)
inline bool isPluginLike (Type t) { return t == Plugin || t == Instrument; }

// = -1), so leaving MIDI and coming back counts as a change. Returns true when midimode changed to 0 / 1 (the caller then
inline bool write (juce::ValueTree td, Type t)
{
    td.setProperty ("trackMode", juce::String (modeString (t)), nullptr);
    if (t == Plugin) { if (! td.hasProperty (kPluginProp)) td.setProperty (kPluginProp, juce::String(), nullptr); }   // [plugintrack]
    else for (const char* k : { kPluginProp, "sp16xPluginFile", "sp16xPluginName", "sp16xPluginState" }) td.removeProperty (k, nullptr);
    if (t == Instrument) { if (! td.hasProperty (kEngineProp)) td.setProperty (kEngineProp, juce::String(), nullptr); }   // [instruments]
    else for (const char* k : { kEngineProp, "sp16xEngineName", "sp16xEngineState", "sp16xEngineLocks" }) td.removeProperty (k, nullptr);
    auto mm = td.getOrCreateChildWithName ("MidiTrackData", nullptr).getOrCreateChildWithName ("MidiModeData", nullptr);
    if ((int) mm.getProperty ("midimode", -1) == midiMode (t)) return false;
    mm.setProperty ("midimode", midiMode (t), nullptr);
    return isMidiFamily (t);
}
}
