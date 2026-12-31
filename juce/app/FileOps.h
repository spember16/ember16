// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [files] FILE MANAGEMENT core (UI-free; UTILITY > SYSTEM > APPS > FILES and BROWSE's quick RENAME / DELETE use it).
// Every function takes the roots (the two "PIONEER DJ SAMPLER" folders) as a parameter, so the Mac test
// (tools/files_test.cpp) runs on temp folders only; the app passes fops::unitRoots().
// Rules (OPTIMIZATION_NOTES.md FILE MANAGEMENT / FOLDERS / STOCK RE-SAVE SAFETY):
//  - only inside PIONEER DJ SAMPLER (internal or USB): no "..", no symbolic links on the way, never a root itself;
//  - copies are byte-exact: written to a hidden temp name, read back and compared (FNV-64) before the rename; a cancel
//    or failure removes the partial file; a move on one volume is a rename, across volumes copy + verify + delete;
//  - companions travel with their file: "<sample>.dat" (stock's SampleAdjunctData sidecar, e.g. a.wav.dat) and
//    "<project>.sp16x" (our re-save sidecar, Resave.h);
//  - DELETE goes to a hidden trash per volume (<root>/.sp16trash/<id>/<name> + "origin" = the original path), restorable;
//  - names follow FAT rules (fatName); a case-only rename goes through a temp name (FAT is case-insensitive);
//  - projects that use a sample are found by their audioSourceUrl values (every node: all 64 scenes, banks B-D under
//    their disk names, and the extras a stock re-save dropped, read back from the .sp16x sidecar); option C: the UI shows
//    them and asks, then retarget() rewrites each project through the normal safe save (writeFile + a new sidecar).
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <map>
#include <set>
#include "Project.h"
#include "Resave.h"

namespace fops
{
// [filesroot] drives = true: the operations may also reach the whole stick outside its PIONEER DJ SAMPLER (FILES'
// ALL FILES rows); false (default) = only inside the two PIONEER DJ SAMPLER folders, as before
struct Roots { juce::File internal, usb; bool drives = false; };
#ifdef SP16_UI_PROBE
inline Roots*& sweepRoots() { static Roots* r = nullptr; return r; }   // [uipolish] tools/uisweep_test: fake drives on the Mac
inline Roots unitRoots() { if (sweepRoots() != nullptr) return *sweepRoots(); return { juce::File (prj::internalRoot()), juce::File (prj::usbRoot()) }; }
#else
inline Roots unitRoots() { return { juce::File (prj::internalRoot()), juce::File (prj::usbRoot()) }; }
#endif

// ---------------------------------------------------------------- where a file is
inline int volumeOf (const Roots& r, const juce::File& f)          // 0 internal, 1 USB, -1 outside
{
    if (r.internal != juce::File() && f.isAChildOf (r.internal)) return 0;
    if (r.usb != juce::File() && f.isAChildOf (r.usb)) return 1;
    return -1;
}
inline juce::File rootOf (const Roots& r, int v) { return v == 1 ? r.usb : r.internal; }

// inside a root (not the root itself), no ".." and no symbolic link between the root and f
inline bool inside (const Roots& r, const juce::File& f)
{
    const auto p = f.getFullPathName();
    if (p.contains ("/../") || p.endsWith ("/..") || p.contains ("/./")) return false;
    const int v = volumeOf (r, f);
    if (v < 0) return false;
    const auto root = rootOf (r, v);
    for (auto x = f; x != root && x != juce::File(); x = x.getParentDirectory())
    {
        if (x.isSymbolicLink()) return false;
        if (x.getParentDirectory() == x) return false;
    }
    return true;
}

// ---------------------------------------------------------------- [filesroot] drive tops + protected system areas
// The top of each drive as FILES' ALL FILES rows show it (CHOP's OPEN list does the same): INTERNAL = the PIONEER DJ
// SAMPLER folder (the user's part of the eMMC; what is above it is the unit's own), USB = the whole stick (the mount
// point above its PIONEER DJ SAMPLER; never "/"). R keeps meaning the two PIONEER DJ SAMPLER folders (urls, trash,
// project scans).
inline juce::File topOf (const Roots& r, int v)
{
    if (v != 1) return r.internal;
    if (r.usb == juce::File()) return {};
    const auto s = r.usb.getParentDirectory();
    return s == r.usb || s.getParentDirectory() == s ? juce::File() : s;
}
inline bool isTop (const Roots& r, const juce::File& f) { return f != juce::File() && (f == topOf (r, 0) || f == topOf (r, 1)); }
inline int driveOf (const Roots& r, const juce::File& f)           // 0 internal, 1 the stick, -1 neither (a top itself counts)
{
    for (int v : { 0, 1 })
        if (const auto t = topOf (r, v); t != juce::File() && (f == t || f.isAChildOf (t))) return v;
    return -1;
}
// on a drive (a top itself too), no "..", no symbolic link between the top and f
inline bool onDrive (const Roots& r, const juce::File& f)
{
    const auto p = f.getFullPathName();
    if (p.contains ("/../") || p.endsWith ("/..") || p.contains ("/./")) return false;
    const int v = driveOf (r, f);
    if (v < 0) return false;
    const auto top = topOf (r, v);
    for (auto x = f; x != top && x != juce::File(); x = x.getParentDirectory())
    {
        if (x.isSymbolicLink()) return false;
        if (x.getParentDirectory() == x) return false;
    }
    return true;
}

// Protection rules (FILES never renames, moves or deletes these; names compared ignoring case, FAT):
//   Tree = read only with everything inside (may be viewed, previewed and COPIED out; nothing goes in):
//     <PIONEER DJ SAMPLER>/System on both drives (stock's resume data.rsm + "resuming" marker, opened packages .tmp),
//     the hidden "."-folders directly in a PIONEER DJ SAMPLER (our trash, CHOP's scratch);
//     at the stick's top: autoexec.bin (the boot menu), apps/ (boot menu apps), bootmenu.* (its settings / log),
//     data/ (every app's settings since the shared start menu: ours = data/ember16), and from before it
//     every "*-data" folder (a boot menu app's /root/data: ours = sp16app-data with settings, calibration, resume, log),
//     every "*-gui" folder (skin overlays), every "*.conf" file (an app's environment), any program file (ELF: the
//     boot menu lists those in the top too), "System Volume Information", "lost+found";
//   Self = the item itself cannot be renamed / moved / deleted, its contents can: the drive tops, the stick's PIONEER
//     DJ SAMPLER folder, and Samples / Projects / MIDI / Scenes in either PIONEER DJ SAMPLER (stock and the app look
//     for them).
enum class Lock { None, Self, Tree };
struct Guard { Lock lock = Lock::None; juce::String why; };
inline bool isProgram (const juce::File& f)
{
    char m[4] {};
    juce::FileInputStream in (f);
    return in.openedOk() && in.read (m, 4) == 4 && m[0] == 0x7f && m[1] == 'E' && m[2] == 'L' && m[3] == 'F';
}
inline Guard guardOf (const Roots& r, const juce::File& f)
{
    const int v = driveOf (r, f);
    if (v < 0) return { Lock::Tree, "outside the drives" };
    const auto top = topOf (r, v);
    if (f == top) return { Lock::Self, "the top of the drive" };
    const auto pds = rootOf (r, v);
    auto under = [&f] (const juce::File& base) { juce::File x = f; while (x.getParentDirectory() != base && x.getParentDirectory() != x) x = x.getParentDirectory(); return x; };
    if (pds != juce::File() && (f == pds || f.isAChildOf (pds)))
    {
        if (f == pds) return { Lock::Self, "the PIONEER DJ SAMPLER folder" };
        const auto first = under (pds);
        const auto n = first.getFileName().toLowerCase();
        if (n == "system") return { Lock::Tree, "the unit's System folder (resume data)" };
        if (n.startsWithChar ('.')) return { Lock::Tree, "a hidden folder of the app" };
        if (f == first && (n == "samples" || n == "projects" || n == "midi" || n == "scenes")) return { Lock::Self, "a main folder (stock and the app look for it)" };
        return {};
    }
    if (v != 1) return {};
    const auto first = under (top);
    const auto n = first.getFileName().toLowerCase();
    const bool dir = first.isDirectory() || ! first.exists(), file = ! first.isDirectory();   // a new name: both rules apply
    if (n == "autoexec.bin") return { Lock::Tree, "the boot menu" };
    if (n == "apps" && dir) return { Lock::Tree, "the boot menu's apps" };
    if (n.startsWith ("bootmenu")) return { Lock::Tree, "the boot menu's settings / log" };
    if (dir && n == "data") return { Lock::Tree, "the apps' settings" };                      // [sharedmenu] data/<id>, data/bootmenu
    if (dir && n.endsWith ("-data")) return { Lock::Tree, "an app's data folder (settings, resume, log)" };
    if (dir && n.endsWith ("-gui")) return { Lock::Tree, "an app's skin folder" };
    if (file && n.endsWith (".conf")) return { Lock::Tree, "an app's settings file" };
    if (n == "system volume information" || n == "lost+found") return { Lock::Tree, "the drive's own folder" };
    if (file && f == first && f.existsAsFile() && isProgram (f)) return { Lock::Tree, "a boot menu app" };
    return {};
}
inline bool isProtected (const Roots& r, const juce::File& f) { return guardOf (r, f).lock != Lock::None; }
// an item the operations may name / a folder they may read (copy from) or write into
inline bool reach (const Roots& r, const juce::File& f) { return r.drives ? onDrive (r, f) && ! isTop (r, f) : inside (r, f); }
inline bool reachDir (const Roots& r, const juce::File& d) { return r.drives ? onDrive (r, d) : inside (r, d) || d == r.internal || d == r.usb; }
inline juce::String outsideText (const Roots& r) { return r.drives ? "outside the drives" : "outside PIONEER DJ SAMPLER"; }
// rename / move / delete f: "" or why not
inline juce::String canChange (const Roots& r, const juce::File& f)
{
    if (! reach (r, f)) return outsideText (r);
    if (const auto g = guardOf (r, f); g.lock != Lock::None) return "protected: " + g.why;
    return {};
}
// [filesroot] a new name that would itself be protected (NEW FOLDER "x-data" or a rename to "apps" at the stick's top,
// a "System" in PIONEER DJ SAMPLER ...): refused, or it could never be removed again in FILES
inline juce::String reservedName (const Roots& r, const juce::File& dst)
{
    if (const auto g = guardOf (r, dst); g.lock != Lock::None) return "that name is reserved (" + g.why + ")";
    return {};
}
// copy / move into, new folder in d: "" or why not
inline juce::String canWriteInto (const Roots& r, const juce::File& d)
{
    if (! reachDir (r, d)) return outsideText (r);
    if (const auto g = guardOf (r, d); g.lock == Lock::Tree) return "protected: " + g.why;
    return {};
}

// ---------------------------------------------------------------- names
// FAT long-name rules: no \ / : * ? " < > | or control characters, no trailing dots / spaces, not a DOS device name,
// at most 255 characters. "" = nothing usable left.
inline juce::String fatName (const juce::String& s)
{
    juce::String t;
    for (auto c : s) if (c >= 32 && c != 127 && ! juce::String ("\\/:*?\"<>|").containsChar (c)) t += juce::String::charToString (c);
    t = t.trim();
    while (t.endsWithChar ('.') || t.endsWithChar (' ')) t = t.dropLastCharacters (1);
    if (t.length() > 255) t = t.substring (0, 255);
    const auto base = t.upToFirstOccurrenceOf (".", false, false).toUpperCase();
    static const juce::StringArray dev { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
                                         "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };
    if (dev.contains (base)) t = "_" + t;
    if (t == "." || t == "..") return {};
    return t;
}

// "name.wav" in dir, or "name 2.wav", "name 3.wav" ... (case-insensitive: FAT)
inline juce::File uniqueIn (const juce::File& dir, const juce::String& name)
{
    auto taken = [&] (const juce::String& n)
    {
        for (auto& c : dir.findChildFiles (juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles, false, "*"))
            if (c.getFileName().equalsIgnoreCase (n)) return true;
        return dir.getChildFile (n).exists();
    };
    if (! taken (name)) return dir.getChildFile (name);
    const auto stem = juce::File (name).getFileNameWithoutExtension(), ext = juce::File (name).getFileExtension();
    for (int i = 2; i < 10000; ++i)
        if (const auto n = stem + " " + juce::String (i) + ext; ! taken (n)) return dir.getChildFile (n);
    return {};
}

// the sidecars that travel with f
inline juce::Array<juce::File> companions (const juce::File& f)
{
    juce::Array<juce::File> out;
    for (auto* ext : { ".dat", ".sp16x" })
        if (const juce::File c (f.getFullPathName() + ext); c.existsAsFile()) out.add (c);
    return out;
}
inline bool isCompanion (const juce::File& f)
{
    const auto n = f.getFullPathName();
    if (n.endsWithIgnoreCase (".sp16x")) return true;
    return n.endsWithIgnoreCase (".dat") && juce::File (n.dropLastCharacters (4)).existsAsFile();
}
inline bool isSample (const juce::File& f) { return f.hasFileExtension ("wav;aif;aiff;flac;mp3"); }
inline bool isProject (const juce::File& f) { return f.hasFileExtension ("prj"); }

// ---------------------------------------------------------------- stock's sample path form, with these roots
inline juce::String urlOf (const Roots& r, const juce::File& f)
{
    for (int v : { 1, 0 })
    {
        const auto dir = rootOf (r, v).getChildFile ("Samples");
        if (rootOf (r, v) != juce::File() && f.isAChildOf (dir))
            return juce::String (v ? "$Ext0" : "$Int0") + "/%Smp/" + f.getRelativePathFrom (dir).replaceCharacter ('\\', '/');
    }
    return {};
}
inline juce::File fileOf (const Roots& r, const juce::String& url)
{
    auto rest = url;
    juce::File root;
    if (rest.startsWith ("$Int0/")) root = r.internal; else if (rest.startsWith ("$Ext0/")) root = r.usb; else return juce::File (url);
    rest = rest.substring (6);
    if (rest.startsWith ("%Smp/")) rest = "Samples/" + rest.substring (5);
    return root.getChildFile (rest);
}

// ---------------------------------------------------------------- jobs: progress + cancel
struct Job
{
    std::atomic<bool> cancel { false };
    std::atomic<juce::int64> done { 0 }, total { 1 };
    juce::String error;                       // set by the worker; read after it finished
    std::atomic<bool> finished { false };
    int percent() const { const auto t = total.load(); return t > 0 ? (int) juce::jlimit<juce::int64> (0, 100, done.load() * 100 / t) : 0; }
};

// run `work` on its own thread; the UI polls job->finished (tick) and then reads what work wrote into captured
// shared state. Never capture a Page in `work` (it may be gone when the work ends).
inline std::shared_ptr<Job> launch (std::function<void (Job&)> work)
{
    auto j = std::make_shared<Job>();
    juce::Thread::launch ([j, work] { work (*j); j->finished = true; });
    return j;
}

inline juce::int64 bytesOf (const juce::File& f)
{
    if (! f.isDirectory()) { juce::int64 n = f.getSize(); for (auto& c : companions (f)) n += c.getSize(); return n; }
    juce::int64 n = 0;
    for (const auto& e : juce::RangedDirectoryIterator (f, true, "*", juce::File::findFiles)) n += e.getFileSize();
    return n;
}

struct Fnv { uint64_t h = 1469598103934665603ull; void add (const void* p, size_t n) { auto* b = (const uint8_t*) p; for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; } } };

inline bool hashFile (const juce::File& f, uint64_t& out, Job* job = nullptr)
{
    juce::FileInputStream in (f);
    if (! in.openedOk()) return false;
    Fnv h; juce::HeapBlock<char> buf (1 << 16);
    for (;;)
    {
        if (job != nullptr && job->cancel.load()) return false;
        const int n = in.read (buf, 1 << 16);
        if (n <= 0) break;
        h.add (buf, (size_t) n);
        if (job != nullptr) job->done += n;
    }
    out = h.h;
    return true;
}

// one file, byte-exact: temp name, hash while writing, read back + compare, rename. "" or the error.
inline juce::String copyOne (const juce::File& src, const juce::File& dst, Job& job)
{
    const auto tmp = dst.getSiblingFile ("." + dst.getFileName() + ".sp16copy");
    tmp.deleteFile();
    Fnv h;
    {
        juce::FileInputStream in (src);
        if (! in.openedOk()) return "cannot read " + src.getFileName();
        juce::FileOutputStream out (tmp);
        if (! out.openedOk()) return "cannot write " + dst.getParentDirectory().getFileName();
        juce::HeapBlock<char> buf (1 << 16);
        for (;;)
        {
            if (job.cancel.load()) { out.flush(); tmp.deleteFile(); return "cancelled"; }
            const int n = in.read (buf, 1 << 16);
            if (n <= 0) break;
            h.add (buf, (size_t) n);
            if (! out.write (buf, (size_t) n)) { tmp.deleteFile(); return "write failed (storage full?)"; }
            job.done += n;
        }
        out.flush();
        if (out.getStatus().failed()) { tmp.deleteFile(); return "write failed (storage full?)"; }
    }
    uint64_t back = 0;
    if (! hashFile (tmp, back, &job) || back != h.h || tmp.getSize() != src.getSize())
    { tmp.deleteFile(); return job.cancel.load() ? "cancelled" : "verify failed"; }
    if (! tmp.moveFileTo (dst)) { tmp.deleteFile(); return "rename failed"; }
    dst.setLastModificationTime (src.getLastModificationTime());
    return {};
}

// a file (+ companions) or a whole folder, into dstDir under `name` (made unique if taken)
inline juce::String copyTree (const juce::File& src, const juce::File& dst, Job& job)
{
    if (src.isDirectory())
    {
        if (! dst.createDirectory()) return "cannot create " + dst.getFileName();
        for (auto& c : src.findChildFiles (juce::File::findFilesAndDirectories, false, "*"))
        {
            if (c.getFileName().startsWithChar ('.') || (! c.isDirectory() && isCompanion (c))) continue;
            if (auto e = copyTree (c, dst.getChildFile (c.getFileName()), job); e.isNotEmpty()) return e;
        }
        return {};
    }
    if (auto e = copyOne (src, dst, job); e.isNotEmpty()) return e;
    for (auto& c : companions (src))
        if (auto e = copyOne (c, juce::File (dst.getFullPathName() + c.getFullPathName().fromLastOccurrenceOf (src.getFileName(), false, false)), job); e.isNotEmpty()) return e;
    return {};
}

// COPY src into dstDir. Result file in *made.
inline juce::String copy (const Roots& r, const juce::File& src, const juce::File& dstDir, Job& job, juce::File* made = nullptr)
{
    if (! reach (r, src)) return outsideText (r);                                // [filesroot] read only areas copy out
    if (auto e = canWriteInto (r, dstDir); e.isNotEmpty()) return e;
    if (src.isDirectory() && (dstDir == src || dstDir.isAChildOf (src))) return "cannot copy a folder into itself";
    const auto dst = uniqueIn (dstDir, src.getFileName());
    if (dst == juce::File()) return "no free name";
    if (auto e = reservedName (r, dst); e.isNotEmpty()) return e;                    // [filesroot]
    job.total = juce::jmax<juce::int64> (1, bytesOf (src) * 2);    // write + read back
    auto e = copyTree (src, dst, job);
    if (e.isNotEmpty()) { if (dst.isDirectory()) dst.deleteRecursively(); return e; }
    if (made != nullptr) *made = dst;
    return {};
}

inline bool renameWithCompanions (const juce::File& from, const juce::File& to)
{
    const auto comps = companions (from);
    if (! from.moveFileTo (to)) return false;
    for (auto& c : comps)
        c.moveFileTo (juce::File (to.getFullPathName() + c.getFullPathName().substring (from.getFullPathName().length())));
    return true;
}

// MOVE src into dstDir (same volume: a rename; across volumes: copy + verify, then the source goes).
inline juce::String move (const Roots& r, const juce::File& src, const juce::File& dstDir, Job& job, juce::File* made = nullptr)
{
    if (auto e = canChange (r, src); e.isNotEmpty()) return e;                       // [filesroot] + protected
    if (auto e = canWriteInto (r, dstDir); e.isNotEmpty()) return e;
    if (dstDir == src.getParentDirectory()) { if (made) *made = src; return {}; }
    if (src.isDirectory() && (dstDir == src || dstDir.isAChildOf (src))) return "cannot move a folder into itself";
    if (driveOf (r, src) == driveOf (r, dstDir))                                       // [filesroot] one drive: a rename
    {
        const auto dst = uniqueIn (dstDir, src.getFileName());
        if (dst != juce::File()) if (auto e = reservedName (r, dst); e.isNotEmpty()) return e;   // [filesroot]
        if (dst == juce::File() || ! renameWithCompanions (src, dst)) return "move failed";
        if (made) *made = dst;
        return {};
    }
    juce::File dst;
    if (auto e = copy (r, src, dstDir, job, &dst); e.isNotEmpty()) return e;
    for (auto& c : companions (src)) c.deleteFile();
    if (! (src.isDirectory() ? src.deleteRecursively() : src.deleteFile())) return "copied, but the original could not be removed";
    if (made) *made = dst;
    return {};
}

// RENAME in place (companions follow; a case-only change goes through a temp name)
inline juce::String rename (const Roots& r, const juce::File& f, const juce::String& wanted, juce::File* made = nullptr)
{
    if (auto e = canChange (r, f); e.isNotEmpty()) return e;                         // [filesroot] + protected
    auto name = fatName (wanted);
    if (name.isEmpty()) return "invalid name";
    if (! f.isDirectory() && juce::File (name).getFileExtension().isEmpty()) name += f.getFileExtension();   // keep the type
    const auto dst = f.getSiblingFile (name);
    if (name == f.getFileName()) { if (made) *made = f; return {}; }
    if (auto e = reservedName (r, dst); e.isNotEmpty()) return e;                     // [filesroot]
    if (name.equalsIgnoreCase (f.getFileName()))
    {
        const auto tmp = f.getSiblingFile (".sp16ren-" + juce::String (juce::Time::currentTimeMillis()));
        if (! renameWithCompanions (f, tmp) || ! renameWithCompanions (tmp, dst)) return "rename failed";
    }
    else
    {
        for (auto& c : f.getParentDirectory().findChildFiles (juce::File::findFilesAndDirectories, false, "*"))
            if (c.getFileName().equalsIgnoreCase (name)) return "name already exists";
        if (! renameWithCompanions (f, dst)) return "rename failed";
    }
    if (made) *made = dst;
    return {};
}

inline juce::String newFolder (const Roots& r, const juce::File& dir, const juce::String& wanted, juce::File* made = nullptr)
{
    if (auto e = canWriteInto (r, dir); e.isNotEmpty()) return e;                    // [filesroot] + protected
    const auto name = fatName (wanted);
    if (name.isEmpty()) return "invalid name";
    const auto d = uniqueIn (dir, name);
    if (d != juce::File()) if (auto e = reservedName (r, d); e.isNotEmpty()) return e;   // [filesroot]
    if (d == juce::File() || ! d.createDirectory()) return "cannot create folder";
    if (made) *made = d;
    return {};
}

// ---------------------------------------------------------------- trash (hidden, per volume, restorable)
inline juce::File trashDir (const juce::File& root) { return root.getChildFile (".sp16trash"); }
struct TrashItem { juce::File holder, item; juce::String origin; juce::Time when; };

inline juce::String trash (const Roots& r, const juce::File& f, juce::File* holder = nullptr)
{
    if (auto e = canChange (r, f); e.isNotEmpty()) return e;                         // [filesroot] + protected
    // [filesroot] a stick item outside its PIONEER DJ SAMPLER goes to that drive's trash too (same FAT volume: a
    // rename); its origin is "@stick/<path from the stick's top>"
    const bool outer = volumeOf (r, f) < 0;
    const auto root = outer ? r.usb : rootOf (r, volumeOf (r, f));
    static std::atomic<int> seq { 0 };
    const auto h = trashDir (root).getChildFile (juce::String (juce::Time::currentTimeMillis()) + "-" + juce::String (++seq));
    if (! h.createDirectory()) return "cannot create the trash";
    h.getChildFile ("origin").replaceWithText (outer ? "@stick/" + f.getRelativePathFrom (topOf (r, 1)).replaceCharacter ('\\', '/')
                                                     : f.getRelativePathFrom (root).replaceCharacter ('\\', '/'));
    if (! renameWithCompanions (f, h.getChildFile (f.getFileName()))) { h.deleteRecursively(); return "delete failed"; }
    if (holder) *holder = h;
    return {};
}

inline std::vector<TrashItem> trashList (const juce::File& root)
{
    std::vector<TrashItem> out;
    for (auto& h : trashDir (root).findChildFiles (juce::File::findDirectories, false, "*"))
    {
        TrashItem t { h, {}, h.getChildFile ("origin").loadFileAsString().trim(), juce::Time (h.getFileName().getLargeIntValue()) };
        for (auto& c : h.findChildFiles (juce::File::findFilesAndDirectories, false, "*"))
            if (c.getFileName() != "origin" && ! (c.existsAsFile() && isCompanion (c))) t.item = c;
        if (t.item != juce::File()) out.push_back (t);
    }
    std::sort (out.begin(), out.end(), [] (const TrashItem& a, const TrashItem& b) { return a.when > b.when; });
    return out;
}

// back to where it was (a taken name gets " 2"); the folder is made again if it went
inline juce::String restore (const juce::File& root, const TrashItem& t, juce::File* made = nullptr)
{
    const bool outer = t.origin.startsWith ("@stick/");                                // [filesroot] outside PIONEER DJ SAMPLER
    const auto base = outer ? root.getParentDirectory() : root;
    const auto want = base.getChildFile (outer ? t.origin.substring (7) : t.origin);
    if (t.origin.contains ("..") || ! want.isAChildOf (base)) return "bad trash entry";
    if (! want.getParentDirectory().createDirectory()) return "cannot create " + want.getParentDirectory().getFileName();
    const auto dst = uniqueIn (want.getParentDirectory(), want.getFileName());
    if (dst == juce::File() || ! renameWithCompanions (t.item, dst)) return "restore failed";
    t.holder.deleteRecursively();
    if (made) *made = dst;
    return {};
}
inline bool purge (const TrashItem& t) { return t.holder.deleteRecursively(); }
inline juce::int64 trashBytes (const juce::File& root) { return trashDir (root).isDirectory() ? bytesOf (trashDir (root)) : 0; }

// ---------------------------------------------------------------- projects and the samples they use
inline void urlsIn (const juce::ValueTree& n, std::set<juce::String>& out)
{
    if (const auto u = n.getProperty ("audioSourceUrl").toString(); u.isNotEmpty()) out.insert (u);
    for (auto c : n) urlsIn (c, out);
}

// a project's tree as the app would open it: + the extras a stock re-save dropped (sidecar); disk names (banks)
inline juce::ValueTree readProject (const juce::File& f, juce::MemoryBlock* trailer = nullptr)
{
    auto t = prj::readTree (f, trailer);
    if (t.isValid())
        if (const auto sc = resave::sidecarOf (f); sc.existsAsFile()) resave::restore (t, prj::readTree (sc));
    return t;
}

struct ProjectUse { juce::File file; std::set<juce::String> urls; };

inline juce::Array<juce::File> projectFiles (const Roots& r)
{
    juce::Array<juce::File> out;
    for (int v : { 0, 1 })
        if (rootOf (r, v) != juce::File())
            for (auto& f : rootOf (r, v).getChildFile ("Projects").findChildFiles (juce::File::findFiles, false, "*.prj"))
                if (! f.getFileName().startsWithChar ('.')) out.add (f);
    return out;
}

inline std::vector<ProjectUse> scanProjects (const Roots& r, Job* job = nullptr)
{
    std::vector<ProjectUse> out;
    const auto files = projectFiles (r);
    if (job) { job->total = juce::jmax (1, files.size()); job->done = 0; }
    for (auto& f : files)
    {
        if (job && job->cancel.load()) break;
        ProjectUse u { f, {} };
        urlsIn (readProject (f), u.urls);
        out.push_back (u);
        if (job) ++job->done;
    }
    return out;
}

// the urls a file or folder stands for are "used" if a project names it or anything below it
inline bool uses (const ProjectUse& p, const juce::String& url, bool folder)
{
    if (url.isEmpty()) return false;
    if (! folder) return p.urls.count (url) > 0;
    for (auto& u : p.urls) if (u.startsWith (url + "/")) return true;
    return false;
}

inline juce::Array<juce::File> usersOf (const Roots& r, const std::vector<ProjectUse>& scan, const juce::File& f)
{
    juce::Array<juce::File> out;
    const auto url = urlOf (r, f);
    for (auto& p : scan) if (uses (p, url, f.isDirectory())) out.add (p.file);
    return out;
}

// samples under Samples (both volumes) no project names. `extra` = the open project's (unsaved) urls.
inline juce::Array<juce::File> unusedSamples (const Roots& r, const std::vector<ProjectUse>& scan, const std::set<juce::String>& extra = {})
{
    std::set<juce::String> used (extra);
    for (auto& p : scan) used.insert (p.urls.begin(), p.urls.end());
    juce::Array<juce::File> out;
    for (int v : { 0, 1 })
    {
        const auto dir = rootOf (r, v).getChildFile ("Samples");
        if (rootOf (r, v) == juce::File() || ! dir.isDirectory()) continue;
        for (const auto& e : juce::RangedDirectoryIterator (dir, true, "*", juce::File::findFiles))
        {
            const auto f = e.getFile();
            if (f.getFullPathName().contains ("/.") || ! isSample (f)) continue;
            if (used.count (urlOf (r, f)) == 0) out.add (f);
        }
    }
    return out;
}

// option C: replace sample urls (old -> new; a folder prefix "old/" -> "new/" too) in one project, through the normal
// safe write (verified temp + rename) and a fresh re-save sidecar. Returns "" or the error. *changed = how many.
inline juce::String retargetTree (juce::ValueTree n, const std::map<juce::String, juce::String>& map, int& changed)
{
    if (const auto u = n.getProperty ("audioSourceUrl").toString(); u.isNotEmpty())
        for (auto& [a, b] : map)
            if (u == a || u.startsWith (a + "/")) { n.setProperty ("audioSourceUrl", b + u.substring (a.length()), nullptr); ++changed; break; }
    for (auto c : n) retargetTree (c, map, changed);
    return {};
}

inline juce::String retarget (const juce::File& prjFile, const std::map<juce::String, juce::String>& map, int* changed = nullptr)
{
    juce::MemoryBlock trailer;
    auto t = readProject (prjFile, &trailer);
    if (! t.isValid()) return "cannot read " + prjFile.getFileName();
    int n = 0;
    retargetTree (t, map, n);
    if (changed) *changed = n;
    if (n == 0) return {};
    juce::MemoryOutputStream o; t.writeToStream (o);                // already the disk form (bank names)
    const auto payload = o.getMemoryBlock();
    if (auto e = prj::writeFile (prjFile, payload, trailer); e.isNotEmpty()) return e;
    const auto sc = resave::build (t);
    const auto scf = resave::sidecarOf (prjFile);
    if (scf.existsAsFile() && ! resave::isOurs (prj::readTree (scf))) return {};   // [sharedstd] another app's side file: left alone
    if (! sc.isValid()) { scf.deleteFile(); return {}; }
    juce::MemoryOutputStream so; sc.writeToStream (so);
    return prj::writeFile (scf, so.getMemoryBlock(), {});
}

// ---------------------------------------------------------------- INFO
struct Info
{
    juce::int64 bytes = 0, frames = 0, loopStart = -1, loopEnd = -1;
    double rate = 0, bpm = 0;
    int bits = 0, channels = 0;
    juce::String bpmFrom, key, title, artist, comment, software;   // [uipolish] software: the tool that wrote it
    juce::Time modified;
    double seconds() const { return rate > 0 ? (double) frames / rate : 0.0; }
};

inline Info info (juce::AudioFormatManager& formats, const juce::File& f)
{
    Info i;
    i.bytes = f.getSize(); i.modified = f.getLastModificationTime();
    std::unique_ptr<juce::AudioFormatReader> rd (formats.createReaderFor (f));
    if (rd == nullptr) return i;
    i.frames = rd->lengthInSamples; i.rate = rd->sampleRate; i.bits = (int) rd->bitsPerSample; i.channels = (int) rd->numChannels;
    const auto& m = rd->metadataValues;
    if (m.containsKey ("Loop0Start")) { i.loopStart = m["Loop0Start"].getLargeIntValue(); i.loopEnd = m["Loop0End"].getLargeIntValue(); }
    using W = juce::WavAudioFormat;
    i.key = m[W::acidRootSet] == "1" && m[W::acidRootNote].isNotEmpty() ? juce::MidiMessage::getMidiNoteName (m[W::acidRootNote].getIntValue(), true, true, 4) : juce::String();
    i.title = m.getValue ("INAM", m.getValue ("bwav description", {}));
    i.artist = m.getValue ("IART", {});
    i.software = m.getValue ("ISFT", m.getValue ("bwav originator", {}));   // [uipolish] F14: not an artist
    i.comment = m.getValue ("ICMT", {});
    const double dat = adjunctBpm (f, i.frames, i.rate);
    if (juce::File (f.getFullPathName() + ".dat").existsAsFile() && dat > 0) { i.bpm = dat; i.bpmFrom = ".dat"; }
    else if (m[W::acidTempo].getDoubleValue() > 0) { i.bpm = m[W::acidTempo].getDoubleValue(); i.bpmFrom = "acid"; }
    return i;
}

// ---------------------------------------------------------------- disk space
struct Space { juce::int64 freeBytes = 0, totalBytes = 0; };
inline Space space (const juce::File& root) { return { root.getBytesFreeOnVolume(), root.getVolumeTotalSize() }; }
inline juce::String sizeText (juce::int64 b)
{
    if (b < 1024) return juce::String (b) + " B";
    if (b < 1024 * 1024) return juce::String ((double) b / 1024.0, 1) + " KB";
    if (b < (juce::int64) 1024 * 1024 * 1024) return juce::String ((double) b / 1048576.0, 1) + " MB";
    return juce::String ((double) b / 1073741824.0, 2) + " GB";
}

// ---------------------------------------------------------------- our folders (FOLDERS): made when first needed
inline juce::File midiDir (const juce::File& root, bool create)
{
    const auto d = root.getChildFile ("MIDI");
    if (create) d.createDirectory();
    return d;
}
inline juce::File guidesDir (const juce::File& root, bool create)
{
    const auto d = midiDir (root, create).getChildFile ("Guides");
    if (create) d.createDirectory();
    return d;
}
} // namespace fops
