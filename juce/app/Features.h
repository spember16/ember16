// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [package] Custom packages (docs/CUSTOM_PACKAGE.md). User 2026-12-08: people build their own stick package on a web
// page; every package carries the SAME binary plus apps/sp16app/package.ini:
//
//   name=My package
//   [defaults]      starting settings: used only while our settings file has no value of its own for them
//   syncSource=ABLETON LINK
//   [features]      off = hidden from pages, pickers and shortcuts; the engine keeps it (projects still open and play)
//   midiFx=off
//
// Rules: a feature whose parent ("needs") is off counts as off; a required feature is always on; unknown keys and bad
// values are ignored and logged; no package.ini = every feature on, no defaults (the plain stick build). The same
// dependency table is in the builder page's manifest (tools/package_test.cpp checks the two match).
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <JuceHeader.h>
#include <array>
#include <cstdlib>
#include <cstring>

namespace feat
{
enum Id
{
    About, Files, MidiImport, Chop, ChopFromFiles,
    ExtraFx, ExtraFxMod, Grain, GrainMod, MidiFx, Freeze, MasterKey, FollowKey, Motion, MotionMixer, Follow,
    PluginTracks, PluginFx,
    ModMatrix,                                       // [modmatrix] the XY pad (header icon) + TRACK MENU > MOD
    Euclid, LengthPop, Emberline, DjKey,             // [switches] user 2026-12-14 "yeah add switches"
    Chords,                                          // [chords] TRACK MENU > SET SCALE > CHORDS
    GlobalKey,                                       // [globalkey] the KEY drives every melodic track's notes
    kCount
};
struct Info { const char* key; const char* label; bool required; int needs[2]; };   // needs: -1 = none
inline const Info& info (int i)
{
    static const Info t[kCount] = {
        { "about",        "ABOUT page",                    true,  { -1, -1 } },
        { "files",        "FILES app",                     false, { -1, -1 } },
        { "midiImport",   "MIDI file import",              false, { Files, -1 } },
        { "chop",         "CHOP app",                      false, { -1, -1 } },
        { "chopFromFiles","CHOP from FILES",               false, { Files, Chop } },
        { "extraFx",      "Our extra effects",             false, { -1, -1 } },
        { "extraFxMod",   "Modulation of extra effects",   false, { ExtraFx, -1 } },
        { "grain",        "GRAIN + WAVE stretch",          false, { -1, -1 } },
        { "grainMod",     "GRAIN modulation",              false, { Grain, -1 } },
        { "midiFx",       "MIDI FX",                       false, { -1, -1 } },
        { "freeze",       "FREEZE TO PATTERN",             false, { MidiFx, -1 } },
        { "masterKey",    "MASTER KEY",                    false, { -1, -1 } },
        { "followKey",    "Tracks follow the key",         false, { MasterKey, -1 } },
        { "motion",       "MOTION RECORD",                 false, { -1, -1 } },
        { "motionMixer",  "Motion on the MIXER",           false, { Motion, -1 } },
        { "follow",       "Follow actions",                false, { -1, -1 } },
        { "pluginTracks", "PLUGIN tracks",                 false, { -1, -1 } },
        { "pluginFx",     "PLUGIN FX",                     false, { -1, -1 } },
        { "modMatrix",    "XY pad + MOD matrix",           false, { -1, -1 } },
        { "euclid",       "EUCLID / RHYTHM + GENERATE",    false, { -1, -1 } },
        { "lengthPop",    "PATTERN LENGTH pop-up",         false, { -1, -1 } },
        { "emberline",    "EMBERLINE network audio",       false, { -1, -1 } },
        { "djKeyFollow",  "Key from PRO DJ LINK",          false, { MasterKey, -1 } },
        { "chords",       "CHORDS library + MIDI import",  false, { -1, -1 } },
        { "globalKey",    "GLOBAL KEY (KEY drives the notes)", false, { MasterKey, -1 } },
    };
    return t[i];
}
inline int find (const juce::String& key)
{
    for (int i = 0; i < kCount; ++i) if (key == info (i).key) return i;
    return -1;
}

// [defaults] keys: the builder's key, the settings attribute(s) it fills, the values it may take
struct DefaultKey { const char* key; const char* values; };   // values: '|'-separated, the exact strings the builder writes
inline const std::array<DefaultKey, 11>& defaultKeys()
{
    static const std::array<DefaultKey, 11> k { {
        { "syncSource",          "INTERNAL|PRO DJ LINK|DIN MIDI|USB MIDI|ABLETON LINK" },
        { "audioCores",          "ALL CORES|BACKUP|1 CORE" },   // [xrunlog] the first = the default (2.0: ALL CORES)
        { "waveformStyle",       "TWO TONE|STOCK" },
        { "gpuGraphics",         "AUTO|ON|OFF" },
        { "muteMemory",          "PATTERN|SCENE" },
        { "sampleLoading",       "ALL AT OPEN|ON DEMAND" },
        { "touchButtonResponse", "ON RELEASE|ON TOUCH" },
        { "cpuMeter",            "OFF|ON" },
        { "animatedFxIcons",     "ON|OFF" },
        { "midiInToMidiTracks",  "ON|OFF" },
        { "theme",               "DARK|EMBER|NIGHT|CONTRAST|DAY" },       // [theme] user 2026-12-08; DAY = [ownassets]; DARK was STOCK
    } };
    return k;
}
inline const DefaultKey* findDefault (const juce::String& key)
{
    for (auto& d : defaultKeys()) if (key == d.key) return &d;
    return nullptr;
}

struct Package
{
    bool present = false;
    juce::String name, path;
    std::array<bool, kCount> want {};                 // as written (missing = on)
    std::array<bool, kCount> on {};                   // after the rules
    juce::StringPairArray defaults;                   // valid [defaults] only
    juce::StringArray notes;                          // what was ignored / forced, for the log

    Package() { want.fill (true); on.fill (true); }

    // the rules: required on; a feature is on only when it and every parent is on (parents come first in the table)
    void resolve()
    {
        for (int i = 0; i < kCount; ++i)
        {
            bool v = info (i).required || want[(size_t) i];
            if (info (i).required && ! want[(size_t) i]) notes.add (juce::String (info (i).key) + "=off ignored: required");
            for (int p : info (i).needs)
                if (p >= 0 && ! on[(size_t) p] && v) { v = false; notes.add (juce::String (info (i).key) + " off: needs " + info (p).key); }
            on[(size_t) i] = v;
        }
    }

    static Package parse (const juce::String& text, const juce::String& path = {})
    {
        Package p;
        p.present = true; p.path = path;
        juce::String section;
        for (auto line : juce::StringArray::fromLines (text))
        {
            line = line.upToFirstOccurrenceOf (";", false, false).upToFirstOccurrenceOf ("#", false, false).trim();
            if (line.isEmpty()) continue;
            if (line.startsWithChar ('[') && line.endsWithChar (']')) { section = line.substring (1, line.length() - 1).trim().toLowerCase(); continue; }
            const auto k = line.upToFirstOccurrenceOf ("=", false, false).trim(), v = line.fromFirstOccurrenceOf ("=", false, false).trim();
            if (! line.containsChar ('=') || k.isEmpty()) { p.notes.add ("bad line: " + line); continue; }
            if (section.isEmpty() && k == "name") { p.name = v.substring (0, 40); continue; }
            if (section == "features")
            {
                const int i = find (k);
                const auto lv = v.toLowerCase();
                if (i < 0) p.notes.add ("unknown feature " + k);
                else if (lv != "on" && lv != "off") p.notes.add ("bad value " + k + "=" + v);
                else p.want[(size_t) i] = lv == "on";
                continue;
            }
            if (section == "defaults")
            {
                if (k == "skin") continue;                    // [noStock] retired (always our own set): ignored silently
                const auto* d = findDefault (k);
                juce::String v2 = v;
                if (k == "theme" && v == "STOCK") v2 = "DARK"; // [noStock] the old name of DARK
                if (d == nullptr) p.notes.add ("unknown default " + k);
                else if (! juce::StringArray::fromTokens (d->values, "|", "").contains (v2)) p.notes.add ("bad value " + k + "=" + v);
                else p.defaults.set (k, v2);
                continue;
            }
            p.notes.add ("ignored: " + line);
        }
        p.resolve();
        return p;
    }

    // seed the settings XML: only attributes it does not have yet (a value set on the unit wins)
    void seed (juce::XmlElement& x) const
    {
        for (auto& k : defaults.getAllKeys())
        {
            const auto v = defaults[k];
            if (k == "audioCores")
            {
                if (x.hasAttribute ("audioCores")) continue;
                x.setAttribute ("audioCores", v == "1 CORE" ? "1" : "3");
                if (v == "ALL CORES") x.setAttribute ("audioCoresMode", "balance");
                else if (v == "BACKUP") x.setAttribute ("audioCoresMode", "overflow");   // [xrunlog] explicit: ALL CORES is the 2.0 default
            }
            else if (k == "cpuMeter") { if (! x.hasAttribute (k)) x.setAttribute (k, v == "ON" ? "ENABLE" : "DISABLE"); }
            else if (! x.hasAttribute (k)) x.setAttribute (k, v);
        }
    }
};

// the folder the boot menu started us from (apps/sp16app on the stick or the eMMC); tests: SP16_APP_DIR
inline juce::File appDir()
{
    for (auto* k : { "SP16_APP_DIR", "BOOTMENU_APP_DIR" })
        if (const char* v = std::getenv (k); v != nullptr && *v) return juce::File (juce::String::fromUTF8 (v));
    return {};
}

inline Package& package()
{
    static Package p = []
    {
        const auto dir = appDir();
        const auto f = dir == juce::File() ? juce::File() : dir.getChildFile ("package.ini");
        if (f == juce::File() || ! f.existsAsFile()) return Package {};
        return Package::parse (f.loadFileAsString(), f.getFullPathName());
    }();
    return p;
}
inline bool on (Id i) { return package().on[(size_t) i]; }

// [xrunlog] AUDIO CORES as every reader sees it (Settings.h, Main.cpp startAudioCores): ONE rule. 2.0 default = ALL CORES
// (3 cores, balance: the 2026-12-21 dropout check had 227 xruns on BACKUP, none after ALL CORES). A file without
// audioCores (new install, no settings file) gets ALL CORES. A file WITH audioCores but no audioCoresMode is a choice
// saved before 2.0: those saved audioCores always and the mode only for ALL CORES, so "never chose" and "chose BACKUP"
// look the same there; the saved value wins (BACKUP). From 2.0 the mode is always written (balance / overflow).
struct AudioCores { juce::String cores; bool balance; };
inline AudioCores audioCoresOf (const juce::XmlElement* x)
{
    const bool hasCores = x != nullptr && x->hasAttribute ("audioCores");
    const bool hasMode = x != nullptr && x->getStringAttribute ("audioCoresMode").isNotEmpty();
    AudioCores r;
    r.cores = hasCores ? x->getStringAttribute ("audioCores").trim() : juce::String ("3");
    r.balance = hasMode ? x->getStringAttribute ("audioCoresMode").equalsIgnoreCase ("balance") : ! hasCores;
    return r;
}

// our settings file as every reader sees it: the file, plus the package's starting values it does not have yet
inline std::unique_ptr<juce::XmlElement> settingsXml (const char* file = PLAT_DATA_DIR "/sp16app_settings.xml")
{
    auto x = juce::XmlDocument::parse (juce::File (file));
    const auto& p = package();
    if (p.defaults.size() == 0) return x;
    if (x == nullptr) x = std::make_unique<juce::XmlElement> ("SP16APP");
    p.seed (*x);
    return x;
}

// one log line at start (Main)
inline juce::String describe()
{
    const auto& p = package();
    if (! p.present) return "package: none (every feature on)";
    juce::String off;
    for (int i = 0; i < kCount; ++i) if (! p.on[(size_t) i]) off << " " << info (i).key;
    return "package: \"" + p.name + "\" " + p.path + ", " + juce::String (p.defaults.size()) + " default(s), off:"
           + (off.isEmpty() ? juce::String (" none") : off) + (p.notes.isEmpty() ? juce::String() : ", notes: " + p.notes.joinIntoString ("; "));
}
}
