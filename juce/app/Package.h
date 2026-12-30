// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// a zip "<name>.tpkg" in PIONEER DJ SAMPLER/Projects (internal; SAVE TO USB: the stick's) holding
//  - "<name>.prj": the project file (vltrgzip, stored), every sample url pointing into the package
//    a number; a missing sample's url is emptied);
//  - each sample file (deflate level 1) and its ".dat" sidecar (level 5) at the zip root.
// Entry names / the package url form / folder: constants below, from the emulator capture (docs/BROWSE_AUDIT.md);
// the numbering of two samples with the same name ("hit(1).wav") is UNVERIFIED;
// ours also adds our re-save sidecar "<name>.prj.sp16x" when the project has extras (stock ignores unknown entries:
// UNVERIFIED). Background thread (fops::Job: progress + cancel); written to a temp name, renamed when complete.
#pragma once
#include <JuceHeader.h>
#include "FileOps.h"

namespace pkg
{
// stock (emulator 2026-11-26, zz_pads_test.tpkg): entries at the zip root, "<name>.prj" stored, each sample
// deflated + "<sample>.dat"; urls become "$Int0/%Tmp/<file>"; the package goes into the Projects folder
inline const char* kSampleDir = "";
inline const char* kUrlRoot = "$Int0/%Tmp/";
inline juce::File packagesDir (const juce::File& root) { return root.getChildFile ("Projects"); }

// tree = the project in its disk form (prj::serialise -> readFromData); resolve = url -> file
inline juce::String write (juce::ValueTree tree, const juce::String& name, const juce::File& dest,
                           std::function<juce::File (const juce::String&)> resolve, fops::Job& job)
{
    tree = tree.createCopy();
    std::map<juce::String, juce::String> urlToEntry;     // url -> entry file name
    std::vector<std::pair<juce::String, juce::File>> entryFile;   // [tidy3] first-use (track) order, as stock's zip
    std::set<juce::String> taken;
    std::function<void (juce::ValueTree)> walk = [&] (juce::ValueTree n)
    {
        if (const auto u = n.getProperty ("audioSourceUrl").toString(); u.isNotEmpty())
        {
            auto it = urlToEntry.find (u);
            if (it == urlToEntry.end())
            {
                const auto f = resolve (u);
                juce::String e;
                if (f.existsAsFile())
                {
                    e = f.getFileName();
                    for (int k = 1; taken.count (e.toLowerCase()) > 0; ++k)
                        e = f.getFileNameWithoutExtension() + "(" + juce::String (k) + ")" + f.getFileExtension();   // UNVERIFIED form
                    taken.insert (e.toLowerCase());
                    entryFile.emplace_back (e, f);
                }
                it = urlToEntry.emplace (u, e).first;
            }
            n.setProperty ("audioSourceUrl", it->second.isEmpty() ? juce::String() : kUrlRoot + it->second, nullptr);
        }
        for (auto c : n) walk (c);
    };
    walk (tree);
    juce::int64 total = 1;
    for (auto& [e, f] : entryFile) total += fops::bytesOf (f);
    job.total = total; job.done = 0;

    juce::ZipFile::Builder zb;
    const auto now = juce::Time::getCurrentTime();
    juce::MemoryOutputStream o; tree.writeToStream (o);
    zb.addEntry (std::make_unique<juce::MemoryInputStream> (prj::encode (o.getMemoryBlock(), {}), true), 0, name + ".prj", now);
    if (const auto sc = resave::build (tree); sc.isValid())                            // ours: the extras travel too
    {
        juce::MemoryOutputStream so; sc.writeToStream (so);
        zb.addEntry (std::make_unique<juce::MemoryInputStream> (prj::encode (so.getMemoryBlock(), {}), true), 0, name + ".prj.sp16x", now);
    }
    for (auto& [e, f] : entryFile)
    {
        zb.addFile (f, 1, kSampleDir + e);
        if (const juce::File dat (f.getFullPathName() + ".dat"); dat.existsAsFile()) zb.addFile (dat, 5, kSampleDir + e + ".dat");
    }
    dest.getParentDirectory().createDirectory();
    const auto tmp = dest.getSiblingFile ("." + dest.getFileName() + ".sp16tmp");
    tmp.deleteFile();
    {
        std::unique_ptr<juce::FileOutputStream> os (tmp.createOutputStream (1 << 15));
        if (os == nullptr || ! os->openedOk()) return "cannot write " + dest.getParentDirectory().getFullPathName();
        double prog = 0;
        struct Watch : juce::Thread { fops::Job& j; double& p; juce::int64 t; Watch (fops::Job& jj, double& pp, juce::int64 tt) : juce::Thread ("pkg"), j (jj), p (pp), t (tt) {}
                                     void run() override { while (! threadShouldExit()) { j.done = (juce::int64) (p * (double) t); wait (50); } } } w (job, prog, total);
        w.startThread();
        const bool ok = zb.writeToStream (*os, &prog);
        w.stopThread (1000);
        os->flush();
        if (! ok || os->getStatus().failed()) { os.reset(); tmp.deleteFile(); return "write failed (storage full?)"; }
    }
    juce::ZipFile check (tmp);                                                          // verify: every entry readable
    if (check.getNumEntries() != (int) entryFile.size() * 1 + 1 + (resave::build (tree).isValid() ? 1 : 0)
                                  + [&] { int n = 0; for (auto& [e, f] : entryFile) n += juce::File (f.getFullPathName() + ".dat").existsAsFile(); return n; }())
    { tmp.deleteFile(); return "verify failed"; }
    if (job.cancel.load()) { tmp.deleteFile(); return "cancelled"; }
    dest.deleteFile();
    if (! tmp.moveFileTo (dest)) { tmp.deleteFile(); return "rename failed"; }
    if (const int fd = ::open (dest.getParentDirectory().getFullPathName().toRawUTF8(), O_RDONLY); fd >= 0) { (void) ::fsync (fd); ::close (fd); }
    job.done = job.total.load();
    return {};
}
// [tidy3] OPEN of a .tpkg (stock ProjectArchiver expand + clearExpandedTemporaryContents): the package is unpacked into
// the internal %Tmp folder (emptied first; the sample urls already point there, "$Int0/%Tmp/<file>"), then its .prj
// is opened from there. Returns "" and sets prjOut, or the error.
inline juce::File tmpDir (const juce::File& internalRoot) { return internalRoot.getChildFile ("System/.tmp"); }
inline juce::String expand (const juce::File& tpkg, const juce::File& dir, juce::File& prjOut, fops::Job& job)
{
    juce::ZipFile z (tpkg);
    if (z.getNumEntries() == 0) return "not a package";
    dir.deleteRecursively();
    if (! dir.createDirectory()) return "cannot write " + dir.getFullPathName();
    juce::int64 total = 1;
    for (int i = 0; i < z.getNumEntries(); ++i) total += z.getEntry (i)->uncompressedSize;
    job.total = total; job.done = 0;
    for (int i = 0; i < z.getNumEntries(); ++i)
    {
        if (job.cancel.load()) return "cancelled";
        const auto* e = z.getEntry (i);
        const auto name = juce::File::createLegalFileName (e->filename.fromLastOccurrenceOf ("/", false, false));
        if (name.isEmpty()) continue;
        if (auto r = z.uncompressEntry (i, dir, false); r.failed()) return r.getErrorMessage();
        if (name.endsWithIgnoreCase (".prj") && prjOut == juce::File()) prjOut = dir.getChildFile (name);
        job.done = job.done.load() + (juce::int64) e->uncompressedSize;
    }
    return prjOut.existsAsFile() ? juce::String() : juce::String ("no project in the package");
}
} // namespace pkg
