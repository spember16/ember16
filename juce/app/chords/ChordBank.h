// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [chords] a track's chords, shared by the CHORDS page and the SCALE pads (user 2026-12-14: "one or the other - scale or
// chords": SET SCALE > PADS = NOTES / CHORDS). UI thread.
//   - TrackData sp16appPadChords = 1: the track's SCALE pad mode plays its 16 chords (from any page); 0 / none = notes.
//   - TrackData sp16appChords "kind,index,inv,spread,oct,lead,vel,file": the set / progression / .mid file and the
//     voicing knobs (stock never reads either property).
//   - The key: the MASTER KEY when one is set, else the track's SET SCALE ROOT NOTE and scale (minor-type scales:
//     a minor third and no major third -> minor: Dorian, Phrygian, Aeolian, Locrian, minor pentatonic / blues...); a set or progression in the other mode
//     plays in the relative key.
//   - One bank per track, rebuilt when its inputs change (the property text, the key, the stick's file); VOICE LEAD
//     remembers the last chord played on the track (page and pads alike).
#pragma once
#include <JuceHeader.h>
#include "ChordImport.h"
#include "../MasterKey.h"
#include "../Project.h"
#include "../PadCore.h"

namespace chords
{
struct Bank
{
    struct St { int kind = 0, index = 1, inv = 0, spread = 0, oct = 0, vel = 0; bool lead = true; juce::String file; } st;
    enum Kind { SetK = 0, ProgK = 1, FileK = 2 };
    Chord pads[16] {};
    Notes padNotes[16] {};                     // a file's own voicings (n = 0: voiced here)
    bool minorMode = false;
    Key key {};
    std::vector<Item> items;                   // a progression / file
    juce::String srcName, note;                // note: why a file did not load
    Notes prev;                                // VOICE LEAD: the last chord played
    int playing = -1;                          // the pad of the chord sounding / last played (tile + lamp)
    juce::String sig;                          // what the bank was built from

    // ---- the track's properties
    static bool padChords (const juce::ValueTree& td) { return (int) td.getProperty ("sp16appPadChords", 0) != 0; }
    static void setPadChords (juce::ValueTree td, bool on) { if (td.isValid()) td.setProperty ("sp16appPadChords", on ? 1 : 0, nullptr); }
    static St parse (const juce::String& v)
    {
        St s;
        const auto t = juce::StringArray::fromTokens (v, ",", "");
        if (t.size() >= 7)
        {
            s.kind = t[0].getIntValue(); s.index = t[1].getIntValue(); s.inv = t[2].getIntValue(); s.spread = t[3].getIntValue();
            s.oct = t[4].getIntValue(); s.lead = t[5].getIntValue() != 0; s.vel = t[6].getIntValue();
            if (t.size() >= 8) s.file = t[7];
        }
        return s;
    }
    void save (juce::ValueTree td) const
    {
        if (! td.isValid()) return;
        td.setProperty ("sp16appChords", juce::String (st.kind) + "," + juce::String (st.index) + "," + juce::String (st.inv) + ","
                        + juce::String (st.spread) + "," + juce::String (st.oct) + "," + juce::String (st.lead ? 1 : 0) + ","
                        + juce::String (st.vel) + "," + st.file.replace (",", " "), nullptr);
    }
    // the short name for the SET SCALE CHORDS box
    static juce::String shortName (const juce::ValueTree& td)
    {
        const St s = parse (td.getProperty ("sp16appChords").toString());
        if (s.kind == FileK && s.file.isNotEmpty()) return juce::File::createFileWithoutCheckingPath ("/" + s.file).getFileNameWithoutExtension().toUpperCase();
        if (s.kind == ProgK && s.index >= 0 && s.index < kNumProgs) return juce::String (kProgs[s.index].name).upToFirstOccurrenceOf ("  ", false, false);
        return kSets[juce::jlimit (0, kNumSets - 1, s.index)].name;
    }
    // the key without a MASTER KEY: SET SCALE (MIDI) ROOT NOTE + scale type
    static Key trackKey (const juce::ValueTree& td)
    {
        const auto ss = td.getChildWithName ("ScaleSettingMidi");
        const int root = (int) ss.getProperty ("rootNote", 60);
        const auto& sd = pads::kScales[pads::scaleIndex (ss.getProperty ("scaleTypeMidi", "Chromatic").toString().toRawUTF8())];
        bool m3 = false, M3 = false;                           // a minor third and no major third = a minor-type scale
        for (int i = 0; i < sd.n; ++i) { m3 = m3 || sd.deg[i] == 3; M3 = M3 || sd.deg[i] == 4; }
        const bool minor = m3 && ! M3;
        return { pc (root), minor };
    }
    static Key keyFor (const juce::ValueTree& td, const mkey::Key& m, bool minorMode)
    {
        if (m.on()) return playKey (m.root, m.minor, minorMode);
        const Key k = trackKey (td);
        return playKey (k.root, k.minor, minorMode);
    }

    // ---- (re)build when the inputs changed
    void refresh (const juce::ValueTree& td, const mkey::Key& m)
    {
        const auto ss = td.getChildWithName ("ScaleSettingMidi");
        const juce::String s = td.getProperty ("sp16appChords").toString() + "|" + juce::String (m.root) + (m.minor ? "m" : "M") + "|"
                             + ss.getProperty ("rootNote").toString() + "/" + ss.getProperty ("scaleTypeMidi").toString();
        if (s == sig) return;
        sig = s;
        st = parse (td.getProperty ("sp16appChords").toString());
        build (td, m);
    }
    void rebuild (const juce::ValueTree& td, const mkey::Key& m) { sig = {}; refresh (td, m); }

    static juce::File findFile (const juce::String& name)
    {
        for (auto& f : listFiles (prj::usbRoot())) if (f.getFileName() == name) return f;
        return {};
    }
    void build (const juce::ValueTree& td, const mkey::Key& m)
    {
        items.clear(); note = {};
        for (auto& p : pads) p = Chord();
        for (auto& p : padNotes) p = Notes();
        if (st.kind == FileK)
        {
            const auto f = findFile (st.file);
            const auto r = f.existsAsFile() ? load (f) : Imported {};
            if (! r.items.empty())
            {
                items = r.items; srcName = r.name.toUpperCase(); minorMode = false; key = keyFor (td, m, false);
                int n = 0;
                for (auto& it : items)                                  // the first 16 different chords onto the pads
                {
                    bool dup = false;
                    for (int k = 0; k < n; ++k) dup = dup || (padNotes[k].n == it.notes.n && std::equal (it.notes.k, it.notes.k + it.notes.n, padNotes[k].k));
                    if (dup || n >= 16) continue;
                    pads[n] = it.chord; padNotes[n] = it.notes; ++n;
                }
                return;
            }
            note = f.existsAsFile() ? r.error : juce::String ("FILE NOT FOUND");
            st.kind = SetK; st.index = 1;
        }
        if (st.kind == ProgK && st.index >= 0 && st.index < kNumProgs)
        {
            const auto& pr = kProgs[st.index];
            minorMode = pr.minor; srcName = pr.name; key = keyFor (td, m, minorMode);
            Item buf[32];
            const int n = progItems (pr, key, buf, 32);
            items.assign (buf, buf + n);
            int np = 0;
            for (int i = 0; i < n; ++i)
            {
                bool dup = false; for (int k = 0; k < np; ++k) dup = dup || (pads[k].root == buf[i].chord.root && pads[k].q == buf[i].chord.q);
                if (! dup && np < 16) pads[np++] = buf[i].chord;
            }
            return;
        }
        st.kind = SetK;
        st.index = juce::jlimit (0, kNumSets - 1, st.index);
        const auto& s = kSets[st.index];
        minorMode = s.minor; srcName = juce::String (s.group) + " - " + s.name; key = keyFor (td, m, minorMode);
        for (int i = 0; i < s.n; ++i) pads[i] = chordOf (s.d[i], key);
    }

    // ---- the notes pad i plays now (VOICE LEAD moves on from the last one)
    Voicing voicing() const { Voicing v; v.inversion = st.inv; v.spread = st.spread; v.octave = st.oct; v.lead = st.lead; return v; }
    Notes notesFor (int i)
    {
        if (i < 0 || i > 15 || pads[i].empty()) return {};
        prev = peek (i);
        return prev;
    }
    Notes peek (int i) const                                   // [padoct] the same, nothing played (VOICE LEAD stays)
    {
        if (i < 0 || i > 15 || pads[i].empty()) return {};
        if (padNotes[i].n == 0) return voiceLead (pads[i], voicing(), prev);
        Notes v = padNotes[i];
        for (int k = 0; k < v.n; ++k) v.k[k] = (uint8_t) juce::jlimit (0, 127, v.k[k] + 12 * st.oct);
        return v;
    }
    // [padoct] a chord moved by the SCALE pads' OCTAVE: a note that leaves 0..127 is left out
    static Notes shifted (const Notes& n, int octave)
    {
        Notes v;
        for (int k = 0; k < n.n; ++k) if (const int q = n.k[k] + 12 * octave; q >= 0 && q <= 127) v.k[v.n++] = (uint8_t) q;
        return v;
    }
    int velocity (float padV) const { return st.vel > 0 ? st.vel : juce::jlimit (1, 127, (int) std::lround (padV * 127.0f)); }
};

inline Bank& bank (int t) { static Bank b[16]; return b[t & 15]; }
}
