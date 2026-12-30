// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [masterkey] MASTER KEY (ours, OPTIMIZATION_NOTES.md "MASTER KEY"): one project-wide key, 12 roots x minor/major = 24
// keys, shown Camelot + standard ("8A" + "Am"). Stored as our own ProjectData property masterKey = the Camelot code
// ("1A".."12B"); absent (every stock project) = OFF: nothing is drawn and no track is touched.
//
// What the key drives = exactly what stock's own SET SCALE controls drive (PadCore.h scaleSemitone / midiScaleNote;
// docs/PADS_AUDIT.md B18 / B19), so the pads, lamps, step pitch locks and a stock re-open all agree:
//   sample / THRU track: ScaleSetting keyShift (stock range -24..+24, emulator 2026-11-26 mkey_setscale_keymin/max.png)
//   MIDI / AS-1 track:   ScaleSettingMidi rootNote (stock C0..C9 = 0..108)
// The root moves inside the value's own octave window (-6..+5 around each multiple of 12), so an octave offset the user
// dialled stays and repeated changes never drift (C = keyShift 0: an untagged sample is taken to be in C).
// Each track keeps its scale shape; only an A/B (minor/major) change swaps the paired shapes Ionian <-> Aeorian,
// MajorPentatonic <-> MinorPentatonic, MajotrBlues <-> MinorBlues.
// Per track "follow master key": our ScaleSetting property keyFollow (1 / 0); absent = follow unless that node's scale
// is Chromatic. One flag per track and scene (the SET SCALE dock, knob 4, shows and edits it; hidden while no key is
// set). A manual KEY SHIFT / ROOT NOTE turn keeps the flag: the next key change re-snaps the root in that octave.
// A RESMPL sample track keeps its keyShift (stock plays only semitone 0 there); its shape still swaps on A/B.
// Stock 1.60 opens such a project (it ignores the extra properties) and drops them when it saves it (emulator
// 2026-11-26); the track values it keeps are the ones the key wrote.
#pragma once
#include "MasterKeyCore.h"

#ifdef JUCE_DATA_STRUCTURES_H_INCLUDED
namespace mkey
{
inline Key read (const juce::ValueTree& project) { return parse (project.getProperty ("masterKey").toString().toRawUTF8()); }
// [globalkey] the key notes are MADE in (chords, CHORDS pads, MIDI FX, FREEZE): GLOBAL KEY on = its WRITTEN IN (the stage
// after them moves the notes to the key that plays), else the KEY
inline Key noteKey (const juce::ValueTree& project)
{
    const Key k = read (project);
    if (! k.on() || (int) project.getProperty ("sp16xGkOn", 0) == 0) return k;
    const Key w = parse (project.getProperty ("sp16xGkWritten").toString().toRawUTF8());
    return w.on() ? w : k;
}

// does this track node follow? (ScaleSetting holds the flag for the track; `scaleProp` = that node's scale type)
inline bool follows (const juce::ValueTree& scaleSetting, const juce::ValueTree& node, const char* scaleProp)
{
    const juce::var f = scaleSetting.getProperty ("keyFollow");
    if (! f.isVoid()) return (int) f != 0;
    return node.getProperty (scaleProp, "Chromatic").toString() != "Chromatic";
}
inline bool trackFollows (const juce::ValueTree& td)
{
    const auto ss = td.getChildWithName ("ScaleSetting"), sm = td.getChildWithName ("ScaleSettingMidi");
    return follows (ss, ss, "scaleType") || follows (ss, sm, "scaleTypeMidi");
}

template <typename T> inline void setIfChanged (juce::ValueTree n, const char* p, const T& v)
{
    if (n.getProperty (p) != juce::var (v)) n.setProperty (p, v, nullptr);
}

// Apply key k to one track (TrackDataN). swapMode: the minor/major mode changed (swap the paired shapes).
// Returns the number of properties written.
inline int applyTrack (juce::ValueTree td, Key k, bool swapMode)
{
    if (! k.on() || ! td.isValid()) return 0;
    int n = 0;
    auto ss = td.getChildWithName ("ScaleSetting"), sm = td.getChildWithName ("ScaleSettingMidi");
    auto one = [&] (juce::ValueTree node, const char* scaleProp, bool midi)
    {
        if (! node.isValid() || ! follows (ss, node, scaleProp)) return;
        if (midi)
        {
            const int r = rootNoteFor ((int) node.getProperty ("rootNote", 60), k);
            if ((int) node.getProperty ("rootNote", 60) != r) { node.setProperty ("rootNote", r, nullptr); ++n; }
        }
        else if (td.getChildWithName ("PlaybackData").getProperty ("stretchMode").toString() != "Resample")
        {   // RESMPL: stock plays only semitone 0 (PadCore scaleInRange), so a key shift would leave no playable pad
            const int s = keyShiftFor ((int) node.getProperty ("keyShift", 0), k);
            if ((int) node.getProperty ("keyShift", 0) != s) { node.setProperty ("keyShift", s, nullptr); ++n; }
        }
        if (swapMode)
            if (const char* p = pairedShape (node.getProperty (scaleProp, "Chromatic").toString().toRawUTF8(), k.minor))
                if (node.getProperty (scaleProp).toString() != p) { node.setProperty (scaleProp, juce::String (p), nullptr); ++n; }
    };
    one (ss, "scaleType", false);
    one (sm, "scaleTypeMidi", true);
    return n;
}

// Apply k to every following track of every scene the project has (SceneData0.. as present).
inline int applyProject (juce::ValueTree project, Key k, bool swapMode)
{
    int n = 0;
    for (auto scene : project)
        if (scene.getType().toString().startsWith ("SceneData"))
            for (auto td : scene)
                if (td.getType().toString().startsWith ("TrackData")) n += applyTrack (td, k, swapMode);
    return n;
}

// Set the project's key (an OFF key removes the property) and apply it. Returns the properties written to tracks.
inline int set (juce::ValueTree project, Key k)
{
    const Key old = read (project);
    if (! k.on()) { project.removeProperty ("masterKey", nullptr); return 0; }
    char code[8]; camelotCode (k, code, sizeof code);
    setIfChanged (project, "masterKey", juce::String (code));
    // [globalkey] GLOBAL KEY on (GlobalKey.h): the tracks keep their WRITTEN IN SET SCALE; the note stage plays the key
    if ((int) project.getProperty ("sp16xGkOn", 0) != 0) return 0;
    return applyProject (project, k, old.on() && old.minor != k.minor);
}
} // namespace mkey
#endif

#ifdef HOME_H
namespace mkey
{
// the header model's key readout (UI thread; the code text lives in a static buffer)
inline void show (home_model_t& m, Key k)
{
    static char code[8];
    camelotCode (k, code, sizeof code);
    m.key_code = k.on() ? code : nullptr;
    m.key_name = k.on() ? standardName (k) : nullptr;
}
} // namespace mkey
#endif
