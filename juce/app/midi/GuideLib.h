// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midiguides] The instrument guides on the unit: <root>/MIDI/Guides/ on internal storage and on the USB stick
// (OPTIMIZATION_NOTES FOLDERS: PIONEER DJ SAMPLER/MIDI/Guides, created when first needed - the INSTRUMENT list opens;
// stock never looks there). The dataset's layout <Manufacturer>/<Device>.csv is used as is (copy the repository's
// folders); a loose .csv directly in Guides/ is listed under the manufacturer its first row names.
// Index = directory names only (cheap on the unit); a file is parsed when a track uses it (cached, UI thread).
// Per track: TrackData > MidiTrackData property sp16Guide = "<Manufacturer>/<Device>.csv" (relative; looked up on the
// stick first, then internal storage). Stock ignores the property.
#pragma once
#include "../../../src/plat/plat_storage.h"     // [plat] the data / internal / stick paths
#include "../Features.h"   // [package] app folder
#include <JuceHeader.h>
#include <map>
#include <memory>
#include "Guide.h"
#include "../Project.h"
#include "../Log.h"

namespace guide
{
struct Entry { juce::String manufacturer, device, rel; };

class Library
{
public:
    // roots: the PIONEER DJ SAMPLER folders (tests inject their own)
    // [package] + the app's own folder (apps/sp16app: <dir>/MIDI/Guides), where a package puts its guides so they survive
    // an internal install (the installer copies only apps/*)
    juce::StringArray roots = [] { juce::StringArray r { prj::usbRoot(), prj::internalRoot() };
                                   if (const auto d = feat::appDir(); d != juce::File()) r.add (d.getFullPathName()); return r; }();

    // macOS ._ files, and the dataset's drum note maps (<Device>.triggers.csv: sound name -> note, not CCs; not read
    // yet - listing them would show an instrument with no parameters)
    static bool skipFile (const juce::File& f)
    {
        const auto n = f.getFileName();
        return n.startsWithChar ('.') || n.endsWithIgnoreCase (".triggers.csv");
    }
    static juce::File dirOf (const juce::String& root) { return juce::File (root).getChildFile ("MIDI").getChildFile ("Guides"); }

    // our folders (internal always; the stick's when it is mounted). [integrate] no longer called when a list opens
    void ensureFolders()
    {
        for (int i = 0; i < juce::jmin (2, roots.size()); ++i)               // [package] never in the app's own folder
        {
            const juce::File root (roots[i]);
            if (! mounted (root.getParentDirectory())) continue;            // no stick mounted
            auto d = dirOf (roots[i]);
            if (! d.isDirectory() && d.createDirectory().wasOk()) logLine ("MIDI guides: created " + d.getFullPathName());
        }
    }

    // [integrate] user 2026-11-26: the CC list's "INSTRUMENT" row shows only when a guide file exists (any CSV under
    // MIDI/Guides, stick or internal) or the track already has an instrument; otherwise the list is exactly stock's.
    // Looks only (creates nothing; the folders are made when needed elsewhere, e.g. file management).
    bool anyGuides() const
    {
        for (auto& r : roots)
        {
            const auto d = dirOf (r);
            if (! d.isDirectory()) continue;
            for (const juce::RangedDirectoryIterator it (d, true, "*.csv;*.CSV", juce::File::findFiles); const auto& e : it)
                if (! skipFile (e.getFile())) return true;   // stops at the first hit
        }
        return false;
    }
    bool showInstrumentRow (const juce::String& trackRel) const { return trackRel.isNotEmpty() || anyGuides(); }

    // every guide, sorted by manufacturer then device; the same <Manufacturer>/<Device> on both: the stick's
    const std::vector<Entry>& scan()
    {
        entries.clear();
        std::map<juce::String, Entry> byKey;
        for (auto& r : roots)
        {
            const auto d = dirOf (r);
            if (! d.isDirectory()) continue;
            for (const auto& man : d.findChildFiles (juce::File::findDirectories, false))
                for (const auto& f : man.findChildFiles (juce::File::findFiles, false, "*.csv;*.CSV"))
                {
                    if (skipFile (f)) continue;     // macOS ._ files, drum maps
                    Entry e { man.getFileName(), f.getFileNameWithoutExtension(), man.getFileName() + "/" + f.getFileName() };
                    const auto key = (e.manufacturer + "/" + e.device).toLowerCase();
                    if (byKey.find (key) == byKey.end()) byKey[key] = e;
                }
            for (const auto& f : d.findChildFiles (juce::File::findFiles, false, "*.csv;*.CSV"))
            {
                if (skipFile (f)) continue;
                juce::String man, dev;
                firstRow (f, man, dev);
                Entry e { man.isNotEmpty() ? man : juce::String ("OTHER"), dev.isNotEmpty() ? dev : f.getFileNameWithoutExtension(), f.getFileName() };
                const auto key = (e.manufacturer + "/" + e.device).toLowerCase();
                if (byKey.find (key) == byKey.end()) byKey[key] = e;
            }
        }
        for (auto& kv : byKey) entries.push_back (kv.second);
        return entries;
    }
    const std::vector<Entry>& list() const { return entries; }
    juce::StringArray manufacturers() const
    {
        juce::StringArray m;
        for (auto& e : entries) if (! m.contains (e.manufacturer)) m.add (e.manufacturer);
        return m;
    }

    juce::File resolve (const juce::String& rel) const
    {
        for (auto& r : roots) { auto f = dirOf (r).getChildFile (rel); if (f.existsAsFile()) return f; }
        return {};
    }

    // the parsed guide of a relative path (nullptr: missing / unreadable; logged once per path)
    const Guide* get (const juce::String& rel)
    {
        if (rel.isEmpty()) return nullptr;
        auto it = cache.find (rel);
        if (it != cache.end()) return it->second.get();
        std::shared_ptr<Guide> g;
        const auto f = resolve (rel);
        std::string log;
        if (f.existsAsFile())
        {
            auto p = std::make_shared<Guide>();
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            if (load (f.getFullPathName().toRawUTF8(), *p, log)) g = p;
            logLine ("MIDI guide " + rel + ": " + juce::String (log) + ", " + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 1) + " ms");
        }
        else logLine ("MIDI guide " + rel + ": not found on the stick or internal storage");
        cache[rel] = g;
        return g.get();
    }
    void forget() { cache.clear(); drumCache.clear(); }   // the stick changed / list re-scanned

    // [drumguides] the drum note maps (<Manufacturer>/<Device>.triggers.csv, or loose in Guides/), sorted; the stick's
    // copy wins. For the SET SCALE > DRUM MAP page's MAP knob.
    std::vector<Entry> drumMaps() const
    {
        std::map<juce::String, Entry> byKey;
        auto add = [&] (const juce::String& man, const juce::File& f, const juce::String& rel)
        {
            if (f.getFileName().startsWithChar ('.')) return;
            Entry e { man, f.getFileName().dropLastCharacters (13), rel };     // ".triggers.csv"
            const auto key = (e.manufacturer + "/" + e.device).toLowerCase();
            if (byKey.find (key) == byKey.end()) byKey[key] = e;
        };
        for (auto& r : roots)
        {
            const auto d = dirOf (r);
            if (! d.isDirectory()) continue;
            for (const auto& man : d.findChildFiles (juce::File::findDirectories, false))
                for (const auto& f : man.findChildFiles (juce::File::findFiles, false, "*.triggers.csv;*.TRIGGERS.CSV"))
                    add (man.getFileName(), f, man.getFileName() + "/" + f.getFileName());
            for (const auto& f : d.findChildFiles (juce::File::findFiles, false, "*.triggers.csv;*.TRIGGERS.CSV"))
                add ("OTHER", f, f.getFileName());
        }
        std::vector<Entry> out;
        for (auto& kv : byKey) out.push_back (kv.second);
        return out;
    }
    // the parsed drum map of a relative path (nullptr: missing / unreadable; logged once per path)
    const DrumMap* drum (const juce::String& rel)
    {
        if (rel.isEmpty()) return nullptr;
        auto it = drumCache.find (rel);
        if (it != drumCache.end()) return it->second.get();
        std::shared_ptr<DrumMap> d;
        const auto f = resolve (rel);
        std::string log;
        if (f.existsAsFile())
        {
            auto p = std::make_shared<DrumMap>();
            if (loadTriggers (f.getFullPathName().toRawUTF8(), *p, log)) d = p;
            logLine ("MIDI drum map " + rel + ": " + juce::String (log));
        }
        else logLine ("MIDI drum map " + rel + ": not found on the stick or internal storage");
        drumCache[rel] = d;
        return d.get();
    }

    static Library& instance() { static Library l; return l; }

private:
    std::vector<Entry> entries;
    std::map<juce::String, std::shared_ptr<Guide>> cache;
    std::map<juce::String, std::shared_ptr<DrumMap>> drumCache;              // [drumguides]

    // a stick's mount point (/media/...) must be in /proc/mounts (an empty mount point lives on the root filesystem);
    // other roots (internal storage, Mac tests): the folder exists
    static bool mounted (const juce::File& dir)
    {
        if (! dir.isDirectory()) return false;
        const auto path = dir.getFullPathName();
        if (! path.startsWith (PLAT_MEDIA_DIR)) return true;
        const juce::File pm ("/proc/mounts");
        if (! pm.existsAsFile()) return true;
        juce::StringArray lines;
        lines.addLines (pm.loadFileAsString());
        for (auto& l : lines)
            if (l.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false) == path) return true;
        return false;
    }
    static void firstRow (const juce::File& f, juce::String& man, juce::String& dev)
    {
        juce::FileInputStream in (f);
        if (! in.openedOk()) return;
        juce::MemoryBlock mb;
        in.readIntoMemoryBlock (mb, 8192);
        Guide g;
        std::string t ((const char*) mb.getData(), mb.getSize());
        const auto nl = t.rfind ('\n');
        if (nl != std::string::npos) t.resize (nl + 1);
        if (parse (t, g)) { man = juce::String::fromUTF8 (g.manufacturer.c_str()); dev = juce::String::fromUTF8 (g.device.c_str()); }
    }
};

inline juce::String trackGuide (const juce::ValueTree& td) { return td.getChildWithName ("MidiTrackData").getProperty ("sp16Guide").toString(); }
inline const Guide* of (const juce::ValueTree& td) { return Library::instance().get (trackGuide (td)); }
}
