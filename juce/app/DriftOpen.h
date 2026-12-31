// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [driftread] DriftOS projects in the OPEN list. A DriftOS project is a folder <name>.sixteen; OPEN makes a normal SP-16 project
// out of it, "<name> (DriftOS).prj" in the Projects folder of the same drive, and opens that. The DriftOS project stays as it
// is (lib/driftread cannot write). Samples: one that is in a PIONEER DJ SAMPLER/Samples folder is used where it is; any other is
// copied to Samples/DriftOS/<name>/ (byte for byte, FileOps copyOne), so the SP-16's own software finds it too.
#pragma once
#include "FileOps.h"
#include "MoveToUsb.h"
#include <map>
#include <memory>
#include <pthread.h>
#include <set>
#if defined (SP16_DRIFTREAD)
#include "../../lib/driftread/DriftRead.h"
#endif

namespace drift
{
inline bool isProject (const juce::File& f) { return f.hasFileExtension ("sixteen"); }
// as the lists show it
inline juce::String listName (const juce::File& f) { return isProject (f) ? f.getFileNameWithoutExtension() + "  (DriftOS)" : f.getFileName(); }

// the folders DriftOS puts projects in, on a drive with this top and this PIONEER DJ SAMPLER (0.0.4 to 0.0.8)
inline std::vector<juce::File> folders (const juce::File& top, const juce::File& pds)
{
    std::vector<juce::File> v { pds.getChildFile ("Projects") };
    if (top != juce::File())
        for (auto* n : { "Projects", "driftos-projects", "hdslaveos-sp16-projects", "data/driftos/Projects", "driftos-data/driftos/Projects",
                         "sp16boot/data/driftos/Projects", "sp16boot/driftos-data/driftos/Projects", "sp16boot/driftos-home/driftos/Projects" })
            v.push_back (top.getChildFile (n));
    return v;
}
inline juce::File topOf (const juce::File& pds) { return pds.getParentDirectory(); }     // both drives: the folder PIONEER DJ SAMPLER is in
inline std::vector<prj::ProjectEntry> list (const fops::Roots& r)
{
    std::vector<prj::ProjectEntry> out;
   #if defined (SP16_DRIFTREAD)
    for (bool usb : { true, false })
    {
        std::vector<juce::File> here;
        for (auto& d : folders (topOf (usb ? r.usb : r.internal), usb ? r.usb : r.internal))
            for (auto& f : d.findChildFiles (juce::File::findDirectories, false, "*.sixteen"))
                if (! f.getFileName().startsWithChar ('.') && driftread::looksLikeProject (f.getFullPathName().toStdString())) here.push_back (f);
        std::sort (here.begin(), here.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName().compare (b.getFileName()) < 0; });
        for (auto& f : here) out.push_back ({ f, usb });
    }
   #else
    juce::ignoreUnused (r);
   #endif
    return out;
}

struct Opened { juce::File prj; juce::StringArray notes; };

#if defined (SP16_DRIFTREAD)
inline bool sameFile (const juce::File& a, const juce::File& b)
{
    if (a.getSize() != b.getSize()) return false;
    uint64_t x = 0, y = 1;
    return fops::hashFile (a, x, nullptr) && fops::hashFile (b, y, nullptr) && x == y;
}
// worker thread. "" or what to tell the user
inline juce::String make (const juce::File& six, const fops::Roots& r, Opened& out, fops::Job& job)
{
    const bool usb = r.usb != juce::File() && six.isAChildOf (topOf (r.usb));
    const auto pds = usb ? r.usb : r.internal, top = topOf (pds), samples = pds.getChildFile ("Samples");
    const auto name = prj::cleanName (six.getFileNameWithoutExtension()).substring (0, 60);
    const auto into = samples.getChildFile ("DriftOS").getChildFile (name);

    driftread::Options o;
    auto dir = [] (const juce::File& f) { return f.getFullPathName().toStdString(); };
    // the library beside the project first (<data>/Projects/x.sixteen: <data> is the library), then every place it can be
    o.libraries.push_back (dir (six.getParentDirectory().getParentDirectory()));
    for (auto& root : { r.usb, r.internal })
        if (root != juce::File())
            for (auto* n : { "data/driftos", "driftos-data/driftos", "sp16boot/data/driftos", "sp16boot/driftos-data/driftos", "sp16boot/driftos-home/driftos" })
                o.libraries.push_back (dir (topOf (root).getChildFile (n)));
    auto ext = [&] (const char* n, const juce::File& f) { o.externals.emplace_back (n, dir (f)); };
    ext ("INTERNAL", r.internal.getChildFile ("Samples"));
    ext ("DriftOSInternalSamples", r.internal.getChildFile ("Samples")); ext ("DriftOSInternalRenders", r.internal.getChildFile ("RenderedAudio")); ext ("DriftOSInternalOlder", topOf (r.internal).getChildFile ("Samples"));
    ext ("DriftOSSamples", r.usb.getChildFile ("Samples")); ext ("DriftOSRenders", r.usb.getChildFile ("RenderedAudio")); ext ("DriftOSBootSamples", topOf (r.usb).getChildFile ("Samples"));
    ext ("", r.usb.getChildFile ("Samples")); ext ("", topOf (r.usb).getChildFile ("Samples")); ext ("", topOf (r.usb));     // any other stick name = the stick that is in

    struct Copy { juce::File from, to; };
    std::vector<Copy> copies; std::map<juce::String, juce::String> urlOf; std::set<juce::String> taken;
    auto urlIn = [&] (const juce::File& f) -> juce::String
    {
        for (bool u : { true, false })
            if (const auto s = (u ? r.usb : r.internal).getChildFile ("Samples"); (u ? r.usb : r.internal) != juce::File() && f.isAChildOf (s))
                return juce::String (u ? "$Ext0" : "$Int0") + "/%Smp/" + f.getRelativePathFrom (s).replaceCharacter ('\\', '/');
        return {};
    };
    o.url = [&] (const std::string& path) -> std::string
    {
        const juce::File f (juce::String::fromUTF8 (path.c_str()));
        const auto key = f.getFullPathName();
        if (const auto it = urlOf.find (key); it != urlOf.end()) return it->second.toStdString();
        auto u = urlIn (f);
        if (u.isEmpty())
        {
            juce::File to;
            for (int n = 1; n < 1000; ++n)
            {
                to = into.getChildFile (n == 1 ? f.getFileName() : f.getFileNameWithoutExtension() + " " + juce::String (n) + f.getFileExtension());
                if (taken.count (to.getFullPathName().toLowerCase())) continue;         // another sample of this project has the name (FAT: any case)
                if (! to.exists() || sameFile (f, to)) break;                          // copied by an earlier OPEN: used again
            }
            taken.insert (to.getFullPathName().toLowerCase());
            if (! to.exists()) copies.push_back ({ f, to });
            u = urlIn (to);
        }
        urlOf[key] = u;
        return u.toStdString();
    };
    o.havePlugin = [&] (const std::string& n) { for (auto& root : { r.usb, r.internal }) if (root != juce::File() && topOf (root).getChildFile ("Plugins").getChildFile (juce::String (n)).existsAsFile()) return true; return false; };
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    o.frames = [&] (const std::string& path) -> long long
    {
        const std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (juce::File (juce::String::fromUTF8 (path.c_str()))));
        return rd != nullptr ? (long long) rd->lengthInSamples : 0;
    };

    // DriftOS's converter keeps large tables on the stack (8 MB there): a thread of its own with room
    struct Call { const juce::File& f; const driftread::Options& o; driftread::Result r; } call { six, o, {} };
    pthread_attr_t at; pthread_attr_init (&at); pthread_attr_setstacksize (&at, 12u << 20);
    pthread_t th;
    const bool ran = pthread_create (&th, &at, [] (void* p) -> void* { auto& c = *static_cast<Call*> (p); c.r = driftread::read (c.f.getFullPathName().toStdString(), c.o); return nullptr; }, &call) == 0;
    pthread_attr_destroy (&at);
    if (! ran) return "Not enough memory to open this project.";
    pthread_join (th, nullptr);
    auto& res = call.r;
    for (auto& l : juce::StringArray::fromLines (juce::String::fromUTF8 (res.report.c_str()))) if (l.isNotEmpty()) logLine ("driftos: " + l);
    if (! res.error.empty()) return juce::String::fromUTF8 (res.error.c_str());

    juce::int64 need = (juce::int64) res.prj.size() + (1 << 20);
    for (auto& c : copies) need += c.from.getSize();
    if (m2u::wouldFill (pds, need)) return "Not enough space for its samples:\n" + fops::sizeText (need) + " needed.";
    job.total = juce::jmax<juce::int64> (1, need * 2); job.done = 0;                      // every byte is written, then read back
    if (! copies.empty() && ! into.isDirectory() && ! into.createDirectory()) return "The samples cannot be copied.";
    for (auto& c : copies)
        if (const auto e = fops::copyOne (c.from, c.to, job); e.isNotEmpty()) { logLine ("driftos: " + c.from.getFullPathName() + ": " + e); return "The samples cannot be copied."; }

    const auto raw = prj::readRaw (juce::MemoryBlock (res.prj.data(), res.prj.size()));
    if (! raw.ok) return "The DriftOS project cannot be converted.";
    juce::File dest;
    for (int n = 1; n < 1000; ++n)
        if (dest = pds.getChildFile ("Projects").getChildFile (name + (n == 1 ? juce::String (" (DriftOS)") : " (DriftOS " + juce::String (n) + ")") + ".prj"); ! dest.exists()) break;
    if (const auto e = prj::writeFile (dest, raw.payload, {}); e.isNotEmpty()) { logLine ("driftos: " + e); return "CANNOT SAVE PROJECT FILE"; }
    dest.getSiblingFile (dest.getFileName() + ".sp16x").deleteFile();                  // a stale sidecar of that name
    out.prj = dest;
    for (auto& n : res.notes) out.notes.add (juce::String::fromUTF8 (n.c_str()));
    if (! res.missing.empty())
    {
        out.notes.insert (0, juce::String ((int) res.missing.size()) + (res.missing.size() == 1 ? " sample was" : " samples were") + " not found.");
        for (auto& m : res.missing) logLine ("driftos: sample not found: " + juce::String::fromUTF8 (m.c_str()));
    }
    logLine ("driftos: " + six.getFullPathName() + " -> " + dest.getFullPathName() + ": " + juce::String (res.samples) + " samples (" + juce::String ((int) copies.size()) + " copied), "
             + juce::String (res.plugins) + " PLUGIN tracks, " + juce::String ((int) res.missing.size()) + " missing; " + out.notes.joinIntoString (" "));
    return {};
}
#endif
}
