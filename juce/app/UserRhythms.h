// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [userrhythm] the rhythms you save on the GENERATE page: one text file in our data folder (a boot-menu session:
// the stick's sp16app-data/), so they are there in every project and can be copied to another stick. One line per
// rhythm, "NAME;STEPS;PATTERN" (seq::parseUserRhythm: x hit, X accent, g ghost, . rest), proposed for the shared
// standard so other SP-16 apps can read it. A project keeps its own copy of the rhythm a track plays (sp16appRhythm).
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <JuceHeader.h>
#include <vector>
#include "SeqCore.h"
#include "Log.h"

namespace rhythms
{
inline juce::File& fileOverride() { static juce::File f; return f; }              // tests
inline juce::File file() { return fileOverride() != juce::File() ? fileOverride() : juce::File (PLAT_DATA_DIR "/sp16app_rhythms.txt"); }
constexpr int kMax = 64;
inline std::vector<seq::UserRhythm> load()
{
    std::vector<seq::UserRhythm> v;
    juce::StringArray lines;
    file().readLines (lines);
    for (const auto& l : lines)
    {
        seq::UserRhythm r;
        if (seq::parseUserRhythm (l.trim().toStdString(), r) && (int) v.size() < kMax) v.push_back (r);
    }
    return v;
}
inline bool save (const std::vector<seq::UserRhythm>& v)
{
    juce::String out = "# EMBER16 rhythms: NAME;STEPS;PATTERN (x hit, X accent, g ghost, . rest)\n";
    for (const auto& r : v) out << juce::String (seq::formatUserRhythm (r)) << "\n";
    const auto f = file();
    const auto tmp = f.getSiblingFile ("." + f.getFileName() + ".part");
    if (! tmp.replaceWithText (out) || ! tmp.moveFileTo (f)) { tmp.deleteFile(); logLine ("rhythms: could not write " + f.getFullPathName()); return false; }
    logLine ("rhythms: " + juce::String ((int) v.size()) + " saved in " + f.getFullPathName());
    return true;
}
// a name for the file: letters, digits, space, - _ . ; no ';' (the field mark)
inline juce::String cleanName (const juce::String& s)
{
    return s.retainCharacters ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_.").trim().substring (0, 24);
}
}
