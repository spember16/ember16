// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [instruments] The one-time "use the onboard instrument" switch (docs/INSTRUMENTS_DESIGN.md 2.2 gate 6, docs/ENGINES.md
// section 8.6): a PLUGIN track whose CLAP plug-in an engine says it can take over (e16_engine.convert_from) becomes an
// INSTRUMENT track of that engine, carrying the plug-in's saved state (sp16xPluginState, clap.state as base64) through
// the engine's own conversion (convert_state: the plug-in's format is the engine's knowledge, GPL code stays in its
// folder). The note steps, CHANNEL, NOTE THRU and BYPASS stay (the PLUGIN family's). The PLUGIN page's picker does it:
// picking the engine on a PLUGIN track that plays the plug-in it takes over (PluginRack::choose).
#pragma once
#include <JuceHeader.h>
#include <cstddef>
#include "E16Registry.h"
#include "../TrackType.h"

namespace e16
{
inline bool convertsFrom (const e16_engine* d, const std::string& clapId)
{
    if (d == nullptr || d->struct_size < offsetof (e16_engine, convert_state) + sizeof (d->convert_state)) return false;
    if (d->convert_from == nullptr || d->convert_state == nullptr) return false;
    for (auto p = d->convert_from; *p != nullptr; ++p) if (clapId == *p) return true;
    return false;
}
// td: a PLUGIN track. true = it is now an INSTRUMENT track of `e` with the converted state (why: the reason when not)
inline bool convertPluginTrack (juce::ValueTree td, const Engine& e, std::string* why = nullptr)
{
    auto fail = [&] (const char* w) { if (why) *why = w; return false; };
    if (! e.ok()) return fail ("engine not usable");
    if (ttype::of (td) != ttype::Plugin) return fail ("not a PLUGIN track");
    const std::string clapId = td.getProperty (ttype::kPluginProp).toString().toStdString();
    if (! convertsFrom (e.d, clapId)) return fail ("the engine does not take this plug-in over");
    juce::MemoryBlock mb;
    const auto b64 = td.getProperty ("sp16xPluginState").toString();
    if (b64.isEmpty() || ! mb.fromBase64Encoding (b64)) return fail ("no saved plug-in state");
    std::string text = "e16=1\nengine=" + e.id + "\nversion=" + std::string (e.d->version) + "\n";
    const int ok = e.d->convert_state (clapId.c_str(), mb.getData(), (uint32_t) mb.getSize(), [] (void* c, const char* k, const char* v)
    {
        if (k == nullptr || v == nullptr || std::strchr (v, '\n') != nullptr) return;
        *static_cast<std::string*> (c) += std::string (k) + "=" + v + "\n";
    }, &text);
    if (! ok) return fail ("the engine refused the plug-in's state");
    ttype::write (td, ttype::Instrument);                                 // drops sp16xPlugin / File / Name / State
    td.setProperty (ttype::kEngineProp, juce::String (e.id), nullptr);
    td.setProperty ("sp16xEngineName", juce::String (e.name), nullptr);
    td.setProperty ("sp16xEngineState", juce::String (text), nullptr);
    td.removeProperty ("sp16xEngineLocks", nullptr);
    return true;
}
}
