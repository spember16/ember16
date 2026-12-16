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
#include <cstdio>
#include <cstring>

namespace mkey
{
struct Key { int root = -1; bool minor = true; bool on() const { return root >= 0; } };   // root 0 = C .. 11 = B

inline int mod12 (int v) { return ((v % 12) + 12) % 12; }

// Camelot number 1..12: minor 8A = A, major 8B = C; +1 = a fifth up
inline int camelotNumber (Key k) { return mod12 (7 * (k.minor ? k.root - 9 : k.root) + 7) + 1; }
inline Key fromCamelot (int number, bool minor)
{
    const int r = mod12 (7 * (number - 8));
    return { minor ? mod12 (r + 9) : r, minor };
}
inline const char* standardName (Key k)
{
    static const char* maj[12] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    static const char* mnr[12] = { "Cm", "Dbm", "Dm", "Ebm", "Em", "Fm", "F#m", "Gm", "Abm", "Am", "Bbm", "Bm" };
    return k.on() ? (k.minor ? mnr : maj)[mod12 (k.root)] : "";
}
inline void camelotCode (Key k, char* out, int n)
{
    if (! k.on()) { if (n > 0) out[0] = 0; return; }
    std::snprintf (out, (size_t) n, "%d%c", camelotNumber (k), k.minor ? 'A' : 'B');
}
inline Key parse (const char* s)
{
    if (s == nullptr) return {};
    int num = 0, i = 0;
    while (s[i] >= '0' && s[i] <= '9' && i < 3) num = num * 10 + (s[i++] - '0');
    if (num < 1 || num > 12 || i == 0 || (s[i] != 'A' && s[i] != 'B') || s[i + 1] != 0) return {};
    return fromCamelot (num, s[i] == 'A');
}

// encoder: d Camelot steps (fifths, mode kept); SHIFT: d semitones (mode kept); press: the relative minor / major
inline Key stepCamelot (Key k, int d) { return k.on() ? fromCamelot (mod12 (camelotNumber (k) - 1 + d) + 1, k.minor) : Key { 0, false }; }
inline Key stepChromatic (Key k, int d) { return k.on() ? Key { mod12 (k.root + d), k.minor } : Key { 0, false }; }
inline Key relative (Key k) { return k.on() ? Key { mod12 (k.root + (k.minor ? 3 : -3)), ! k.minor } : Key { 0, false }; }

// the root's pitch class inside the value's own octave window [12w - 6, 12w + 5], clamped to lo..hi in octaves
inline int rootInWindow (int value, int root, int lo, int hi)
{
    const int w = (value + 6 >= 0 ? (value + 6) / 12 : -((-(value + 6) + 11) / 12));
    int f = mod12 (root); if (f > 5) f -= 12;
    int v = 12 * w + f;
    while (v > hi) v -= 12;
    while (v < lo) v += 12;
    return v;
}
inline int keyShiftFor (int keyShift, Key k) { return rootInWindow (keyShift, k.root, -24, 24); }
inline int rootNoteFor (int rootNote, Key k) { return rootInWindow (rootNote, k.root, 0, 108); }

// paired shapes (stock ids, PadCore.h kScales): returns the id for the mode, or nullptr when the shape has no pair
inline const char* pairedShape (const char* id, bool minor)
{
    static const char* pr[3][2] = { { "Ionian", "Aeorian" }, { "MajorPentatonic", "MinorPentatonic" }, { "MajotrBlues", "MinorBlues" } };
    for (auto& p : pr)
        if (! std::strcmp (id, p[0]) || ! std::strcmp (id, p[1])) return p[minor ? 1 : 0];
    if (! std::strcmp (id, "MajorBlues")) return minor ? "MinorBlues" : "MajotrBlues";   // our old spelling
    return nullptr;
}
} // namespace mkey

#ifdef JUCE_DATA_STRUCTURES_H_INCLUDED
namespace mkey
{
inline Key read (const juce::ValueTree& project) { return parse (project.getProperty ("masterKey").toString().toRawUTF8()); }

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
