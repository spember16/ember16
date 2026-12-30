// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [chords] a chord progression from a MIDI file (Scaler's MIDI export, any DAW clip, a chord tool): the file's notes via
// midiimp::readHits (the MIDI FILE IMPORT reader, every track / channel), grouped into chords by ChordCore::groupHits.
// Files live in <USB>/EMBER16/CHORDS/*.mid (also listed: the stick's MIDI folder).
#pragma once
#include <JuceHeader.h>
#include <vector>
#include "ChordCore.h"
#include "../midi/MidiImport.h"

namespace chords
{
struct Imported { std::vector<Item> items; int totalSteps = 0, notes = 0, singles = 0; juce::String error, name; };

inline Imported fromMidi (const juce::MidiFile& mf, const juce::String& name)
{
    Imported r; r.name = name;
    std::vector<midiimp::Hit> hs;
    if (! midiimp::readHits (mf, hs, r.totalSteps, r.error)) return r;
    r.notes = (int) hs.size();
    std::vector<Hit> h; h.reserve (hs.size());
    for (auto& x : hs) h.push_back ({ x.pos16, x.note, x.vel, x.len16 });
    std::stable_sort (h.begin(), h.end(), [] (const Hit& a, const Hit& b) { return a.pos16 < b.pos16; });
    r.items.resize (kMaxItems);
    const int n = groupHits (h.data(), (int) h.size(), r.items.data(), kMaxItems, r.singles);
    r.items.resize ((size_t) n);
    if (n == 0) r.error = "NO CHORDS";
    return r;
}
inline juce::File dirOf (const juce::String& usbRoot) { return juce::File (usbRoot).getChildFile ("EMBER16").getChildFile ("CHORDS"); }
inline juce::Array<juce::File> listFiles (const juce::String& usbRoot)
{
    juce::Array<juce::File> out;
    for (auto d : { dirOf (usbRoot), midiimp::dirOf (usbRoot) })
        if (d.isDirectory())
            for (auto& f : d.findChildFiles (juce::File::findFiles, false, "*.mid;*.midi;*.MID;*.MIDI"))
                if (! f.getFileName().startsWith ("._")) out.add (f);
    std::sort (out.begin(), out.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName().compareIgnoreCase (b.getFileName()) < 0; });
    return out;
}
inline Imported load (const juce::File& f)
{
    juce::MidiFile mf;
    if (! midiimp::load (f, mf)) { Imported r; r.error = "NOT A MIDI FILE"; r.name = f.getFileNameWithoutExtension(); return r; }
    return fromMidi (mf, f.getFileNameWithoutExtension());
}
}
