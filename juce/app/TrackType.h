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
#pragma once
#include <JuceHeader.h>

namespace ttype
{
enum Type { Sample = 0, Thru = 1, Midi = 2, As1 = 3, Plugin = 4 };
constexpr int kCount = 5;
inline int clampType (int t) { return t >= 0 && t < kCount ? t : 0; }
inline const char* listName (int t)  { static const char* n[kCount] = { "SAMPLE", "THRU", "MIDI", "TORAIZ AS-1", "PLUGIN" }; return n[clampType (t)]; }
inline const char* modeString (int t) { static const char* m[kCount] = { "Sample", "Thru", "Midi", "Midi", "Sample" }; return m[clampType (t)]; }
constexpr const char* kPluginProp = "sp16xPlugin";                    // [plugintrack]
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
    return td.hasProperty (kPluginProp) ? Plugin : Sample;                // [plugintrack]
}
inline bool isMidiFamily (Type t) { return t == Midi || t == As1; }

// = -1), so leaving MIDI and coming back counts as a change. Returns true when midimode changed to 0 / 1 (the caller then
inline bool write (juce::ValueTree td, Type t)
{
    td.setProperty ("trackMode", juce::String (modeString (t)), nullptr);
    if (t == Plugin) { if (! td.hasProperty (kPluginProp)) td.setProperty (kPluginProp, juce::String(), nullptr); }   // [plugintrack]
    else for (const char* k : { kPluginProp, "sp16xPluginFile", "sp16xPluginName", "sp16xPluginState" }) td.removeProperty (k, nullptr);
    auto mm = td.getOrCreateChildWithName ("MidiTrackData", nullptr).getOrCreateChildWithName ("MidiModeData", nullptr);
    if ((int) mm.getProperty ("midimode", -1) == midiMode (t)) return false;
    mm.setProperty ("midimode", midiMode (t), nullptr);
    return isMidiFamily (t);
}
}
