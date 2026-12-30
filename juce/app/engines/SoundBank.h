// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [sounds] the sounds you make on an INSTRUMENT track (PLAITS, DREAMS, ELEMENTS, any engine): one small text file each in our data folder,
// <data>/instrument-sounds/<engine id>/<MODEL>/<NAME>.e16sound (every model has its own; an engine without models: no folder), so they are there in every project and can be copied to another stick. The text is
// the engine's own saved state (E16Instrument::saveText: every knob by name). A project keeps its own copy of what a track plays.
#pragma once
#include "../../../src/plat/plat_storage.h"
#include <JuceHeader.h>
#include <vector>
#include "E16Instrument.h"
#include "../Log.h"

#ifndef E16_HAS_PRESETS
#define E16_PARAM_PRESET 0u                                  // (engines that bring their own sounds come with ELEMENTS)
#endif

namespace sounds
{
inline juce::File& rootOverride() { static juce::File f; return f; }              // tests
inline juce::File dir (const char* engine, const juce::String& model = {})
{
    const auto root = rootOverride() != juce::File() ? rootOverride() : juce::File (PLAT_DATA_DIR "/instrument-sounds");
    const auto e = root.getChildFile (juce::File::createLegalFileName (engine)); return model.isEmpty() ? e : e.getChildFile (juce::File::createLegalFileName (model));
}
constexpr int kMax = 200;
constexpr const char* kExt = ".e16sound";
struct Item { juce::String name, model; juce::File file; };
// every model's; `model`'s own first, the rest by model
inline std::vector<Item> list (const char* engine, const juce::String& model = {})
{
    std::vector<Item> v; const auto mine = juce::File::createLegalFileName (model);
    for (const auto& f : dir (engine).findChildFiles (juce::File::findFiles, true, juce::String ("*") + kExt))
        if (! f.getFileName().startsWithChar ('.') && (int) v.size() < kMax) v.push_back ({ f.getFileNameWithoutExtension(), f.getParentDirectory() == dir (engine) ? juce::String() : f.getParentDirectory().getFileName(), f });
    std::sort (v.begin(), v.end(), [&] (const Item& a, const Item& b)
    {
        if (a.model != b.model) { if ((a.model == mine) != (b.model == mine)) return a.model == mine; return a.model.compareNatural (b.model) < 0; }
        return a.name.compareNatural (b.name) < 0;
    });
    return v;
}
inline juce::String cleanName (const juce::String& s)
{
    return s.retainCharacters ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_.").trimCharactersAtStart (" .").trimEnd().substring (0, 24).trimEnd();
}
inline std::string nameIn (const std::string& t) { const auto p = t.find ("\nh.sound="); return p == std::string::npos ? std::string() : t.substr (p + 9, t.find ('\n', p + 9) - p - 9); }
// the part a track plays (h.part) belongs to the track, not to the sound; the name (h.sound) is set by who loads it
inline std::string withPart (const std::string& text, const std::string& partOf)
{
    std::string out, part;
    const auto each = [] (const std::string& t, auto&& f) { size_t p = 0; while (p < t.size()) { size_t e = t.find ('\n', p); if (e == std::string::npos) e = t.size(); f (t.substr (p, e - p)); p = e + 1; } };
    each (partOf, [&] (const std::string& l) { if (l.rfind ("h.part=", 0) == 0) part = l + "\n"; });
    each (text, [&] (const std::string& l) { if (l.rfind ("h.part=", 0) != 0 && l.rfind ("h.sound=", 0) != 0 && ! l.empty()) out += l + "\n"; });
    return out + part;
}
inline bool save (const char* engine, const juce::String& model, const juce::String& name, const std::string& text)
{
    const auto d = dir (engine, model); const auto f = d.getChildFile (name + kExt), tmp = d.getChildFile ("." + name + ".part");
    if (! d.createDirectory() || ! tmp.replaceWithText (juce::String (withPart (text, {})), false, false, "\n") || ! tmp.moveFileTo (f))
    { tmp.deleteFile(); logLine ("sounds: could not write " + f.getFullPathName()); return false; }
    logLine ("sounds: saved " + f.getFullPathName());
    return true;
}
// empty = unreadable, or the sound of another engine
inline std::string load (const char* engine, const juce::File& f)
{
    const auto t = f.getSize() < 262144 ? f.loadFileAsString().toStdString() : std::string();
    return t.rfind ("e16=1\n", 0) == 0 && t.find (std::string ("\nengine=") + engine + "\n") != std::string::npos ? t : std::string();
}
// INIT, the default state: every knob where the engine starts. The MODEL stays (it is what you shape: PLAITS). An engine that
// brings its own sounds (E16_PARAM_PRESET) may name one of them INIT: then that one, and initPreset() says which.
inline int initPreset (const e16::Instrument& I, int& param)
{
    for (int i = 0; i < I.paramCount(); ++i)
    {
        const auto* p = &I.param (i); if (! (p->flags & E16_PARAM_PRESET) || p->value_names == nullptr) continue;
        for (int k = (int) p->max; k >= (int) p->min; --k) if (! std::strcmp (p->value_names[k], "INIT")) { param = i; return k; }
    }
    return -1;
}
inline std::string initText (const e16::Instrument& I, const std::string& now)
{
    std::string out; size_t p = 0;
    while (p < now.size())
    {
        size_t e = now.find ('\n', p); if (e == std::string::npos) e = now.size(); std::string l = now.substr (p, e - p); p = e + 1;
        if (l.rfind ("p.", 0) == 0) if (const size_t q = l.find ('='); q != std::string::npos)
            if (const int i = I.indexOfKey (l.substr (2, q - 2)); i >= 0) if (const auto* d = &I.param (i); ! (d->flags & E16_PARAM_MODEL)) { char b[48]; std::snprintf (b, sizeof b, "%.9g", d->id == e16::HP_VOICES ? (double) I.slots() : (double) d->def); l = l.substr (0, q + 1) + b; }
        if (! l.empty()) out += l + "\n";
    }
    return out;
}
}
