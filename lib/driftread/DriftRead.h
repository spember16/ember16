// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [driftread] OPEN of a DriftOS project (<name>.sixteen, a folder). Reads it with DriftOS's own reader and turns it into a
// normal SP-16 project (.prj bytes) with DriftOS's own exporter (lib/driftos, by hdslave and contributors, AGPL-3.0-only),
// then adds what EMBER16 has and the SP-16's own format does not: FX3, EMBER16's effects, MIDI FX, follow actions, track
// loops, recorded motion, steps after 64, step chance, PLUGIN tracks with their sound and notes.
// The DriftOS project is only ever read: the file layer it is linked with (DriftFiles.cpp) cannot write at all.
// Plain C++17 types here, so the app can call it; the code behind it is C++20. Any worker thread, not the audio thread.
#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace driftread
{
struct Options
{
    // where DriftOS's names for places are here. Several for one name: the first that has the file
    std::vector<std::string> libraries;                               // "$Lib/..."
    std::vector<std::pair<std::string, std::string>> externals;       // "$Ext:<name>/..." -> folder; "" = any other name
    // a sample's file (found, full path) -> the url the project gets ("$Ext0/%Smp/..."); "" = leave it out
    std::function<std::string (const std::string& file)> url;
    std::function<bool (const std::string& name)> havePlugin;         // is there a plug-in file of this name (for those that were renamed)
    std::function<long long (const std::string& file)> frames;        // a sample file's length, for slices cut by hand
};
struct Result
{
    std::string error;                                               // "" = done
    std::vector<unsigned char> prj;                                  // the .prj file's bytes
    int samples = 0, plugins = 0;
    std::vector<std::string> missing;                                // samples that were not found, by name
    std::vector<std::string> notes;                                  // short sentences for the screen: what did not come along
    std::string report;                                              // everything, for the log
};
bool looksLikeProject (const std::string& folder);                   // has the reader's list of parts (manifest.cbor)
Result read (const std::string& folder, const Options&);
}
