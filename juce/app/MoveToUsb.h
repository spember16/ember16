// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [knobfiles] FILES > "MOVE TO USB COPY" (OPTIMIZATION_NOTES.md NEXT UNIT FIX ROUND item 4). UI-free core (the Mac test
// tools/m2u_test.cpp runs it on temp trees); the page is apps/FilesApp.h. Internal storage is small (eMMC ~7.3 GB) and
// many internal samples also sit byte-identical on the stick: this frees the internal copies without breaking projects.
//  scan():  internal Samples files with a byte-identical file under the stick's Samples (size first, then FNV-64 when
//           several stick files have that size, then a full byte compare - a hash match alone never counts), the
//           projects (internal + stick, sidecar extras included) that name each one, and what blocks one:
//             - a project names it in a form we do not parse (anything but "$Int0/%Smp/..." / "$Ext0/%Smp/...") that
//               resolves to it or ends in its file name: that sample and project are left untouched and listed;
//             - its "<sample>.dat" (stock's adjunct sidecar) differs from the stick's, or only the stick copy has one
//               (the projects would pick up BPM / adjunct data they never had): left untouched;
//             - a SCENE FILE (Scenes/*.scn, either volume) names it: left untouched (scene files are not rewritten);
//             - the open project names it and has unsaved changes (the page refuses the whole run then).
//  apply(): (1) the stick copy is checked again (still there, same size); a missing stick-side .dat is copied first
//           (verified copy); (2) every user project is rewritten through the normal safe save (prj::writeFile: temp,
//           read back, rename; fresh .prj.sp16x sidecar - fops::retarget) and read back to check no old path is left;
//           (3) only a sample whose every user project succeeded goes to the internal trash (fops::trash, restorable,
//           its .dat with it). Never a hard delete. Cancel stops between steps; what is done stays consistent.
// The space comes back when the internal trash is emptied (FILES > Trash > EMPTY TRASH, or TRASH AUTO-EMPTY).
#pragma once
#include "FileOps.h"
#include "SceneOps.h"                     // stock SCENE FILEs (.scn) name samples too

namespace m2u
{
struct Item
{
    juce::File internal, usb;                    // the pair (byte-identical)
    juce::int64 bytes = 0;                       // the internal file + its companions (what the trash takes)
    juce::String usbUrl;                         // "$Ext0/%Smp/..."
    juce::StringArray urls;                      // the exact url strings projects use for the internal file
    juce::Array<juce::File> users;               // projects to rewrite
    bool openUses = false;                       // the open project names it
    bool copyDat = false;                        // internal .dat, none on the stick: copy it there first
    juce::String keep;                           // non-empty: left untouched, why
};
struct Plan
{
    std::vector<Item> items;                     // the matches (keep = "" -> will move)
    juce::StringArray unclear;                   // "project: path" we did not understand (left untouched)
    juce::String error;                          // the run cannot start (no stick ...)
    int internalSamples = 0, compared = 0;
    juce::int64 movable() const { juce::int64 b = 0; for (auto& i : items) if (i.keep.isEmpty()) b += i.bytes; return b; }
    int movableCount() const { int n = 0; for (auto& i : items) if (i.keep.isEmpty()) ++n; return n; }
};
struct Open { bool open = false, dirty = false; juce::File file; std::set<juce::String> urls; };

inline bool understood (const juce::String& u) { return u.startsWith ("$Int0/%Smp/") || u.startsWith ("$Ext0/%Smp/"); }
inline juce::String keyOf (const juce::File& f) { return f.getFullPathName().toLowerCase(); }   // FAT: case-insensitive

// byte compare of two files (job progress = bytes read)
inline bool sameBytes (const juce::File& a, const juce::File& b, fops::Job* job)
{
    if (a.getSize() != b.getSize()) return false;
    juce::FileInputStream x (a), y (b);
    if (! x.openedOk() || ! y.openedOk()) return false;
    juce::HeapBlock<char> p (1 << 16), q (1 << 16);
    for (;;)
    {
        if (job != nullptr && job->cancel.load()) return false;
        const int n = x.read (p, 1 << 16), m = y.read (q, 1 << 16);
        if (n != m) return false;
        if (n <= 0) return true;
        if (std::memcmp (p, q, (size_t) n) != 0) return false;
        if (job != nullptr) job->done += 2 * n;
    }
}

inline void samplesUnder (const juce::File& dir, juce::Array<juce::File>& out)
{
    if (! dir.isDirectory()) return;
    for (const auto& e : juce::RangedDirectoryIterator (dir, true, "*", juce::File::findFiles))
    {
        const auto f = e.getFile();
        if (f.getRelativePathFrom (dir).startsWithChar ('.') || f.getRelativePathFrom (dir).contains ("/.") || ! fops::isSample (f)) continue;
        if (f.isSymbolicLink()) continue;
        out.add (f);
    }
}

// the scan (worker thread). `open` = the open project's state, taken on the UI thread.
inline Plan scan (const fops::Roots& r, const Open& open, fops::Job& job)
{
    Plan pl;
    if (r.usb == juce::File() || ! r.usb.isDirectory()) { pl.error = "No USB stick with a PIONEER DJ SAMPLER folder."; return pl; }
    juce::Array<juce::File> ints, usbs;
    samplesUnder (r.internal.getChildFile ("Samples"), ints);
    samplesUnder (r.usb.getChildFile ("Samples"), usbs);
    pl.internalSamples = ints.size();
    std::map<juce::int64, juce::Array<juce::File>> bySize;
    for (auto& f : usbs) bySize[f.getSize()].add (f);
    juce::int64 total = 0;
    for (auto& f : ints)
        if (auto it = bySize.find (f.getSize()); it != bySize.end()) total += f.getSize() * 2 * (it->second.size() > 1 ? 2 : 1);
    job.total = juce::jmax<juce::int64> (1, total); job.done = 0;
    std::map<juce::String, uint64_t> hashes;                 // stick files hashed so far
    for (auto& f : ints)
    {
        if (job.cancel.load()) { pl.error = "cancelled"; return pl; }
        auto it = bySize.find (f.getSize());
        if (it == bySize.end() || f.getSize() == 0) continue;
        auto cands = it->second;
        const auto rel = f.getRelativePathFrom (r.internal.getChildFile ("Samples"));
        for (int c = 1; c < cands.size(); ++c)                         // the same path first
            if (cands[c].getRelativePathFrom (r.usb.getChildFile ("Samples")).equalsIgnoreCase (rel)) { cands.swap (0, c); break; }
        juce::File match;
        if (cands.size() == 1) { ++pl.compared; if (sameBytes (f, cands[0], &job)) match = cands[0]; }
        else
        {
            uint64_t h = 0;
            if (! fops::hashFile (f, h, &job)) continue;
            for (auto& c : cands)
            {
                auto hk = hashes.find (c.getFullPathName());
                if (hk == hashes.end()) { uint64_t ch = 0; if (! fops::hashFile (c, ch, &job)) break; hk = hashes.emplace (c.getFullPathName(), ch).first; }
                if (hk->second == h) { ++pl.compared; if (sameBytes (f, c, nullptr)) { match = c; break; } }
            }
        }
        if (job.cancel.load()) { pl.error = "cancelled"; return pl; }
        if (match == juce::File()) continue;
        Item i;
        i.internal = f; i.usb = match; i.bytes = fops::bytesOf (f); i.usbUrl = fops::urlOf (r, match);
        const juce::File idat (f.getFullPathName() + ".dat"), udat (match.getFullPathName() + ".dat");
        if (idat.existsAsFile())
        {
            if (! udat.existsAsFile()) i.copyDat = true;
            else if (! sameBytes (idat, udat, nullptr)) i.keep = "its .dat differs from the stick's";
        }
        else if (udat.existsAsFile()) i.keep = "only the stick copy has a .dat";
        if (i.usbUrl.isEmpty()) i.keep = "no stick path";
        pl.items.push_back (i);
    }
    // who uses them
    std::map<juce::String, size_t> byKey;                    // internal path (lower case) -> item
    std::multimap<juce::String, size_t> byName;              // file name (lower case) -> items
    for (size_t k = 0; k < pl.items.size(); ++k) { byKey[keyOf (pl.items[k].internal)] = k; byName.emplace (pl.items[k].internal.getFileName().toLowerCase(), k); }
    auto fileKey = [&] (const juce::String& u) { return u.startsWithChar ('$') || u.startsWithChar ('/') ? keyOf (fops::fileOf (r, u)) : juce::String(); };
    auto look = [&] (const juce::String& u, const juce::String& who, const juce::File& prjFile, bool isOpen)
    {
        if (u.startsWith ("$Ext0/%Smp/")) return;
        if (understood (u))
        {
            if (auto it = byKey.find (fileKey (u)); it != byKey.end())
            {
                auto& i = pl.items[it->second];
                i.urls.addIfNotAlreadyThere (u);
                if (isOpen) i.openUses = true; else i.users.addIfNotAlreadyThere (prjFile);
            }
            return;
        }
        // a form we do not parse: does it point at one of ours (resolves to it, or ends in its name)?
        std::vector<size_t> hit;
        if (auto a = byKey.find (fileKey (u)); a != byKey.end()) hit.push_back (a->second);
        const auto nm = u.fromLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("\\", false, false).toLowerCase();
        for (auto [b, e] = byName.equal_range (nm); b != e; ++b) hit.push_back (b->second);
        for (auto k : hit) pl.items[k].keep = "unclear path in " + who;
        if (! hit.empty()) pl.unclear.addIfNotAlreadyThere (who + ": " + u);
    };
    for (int v : { 0, 1 })                                    // SCENE FILEs: a sample one names stays where it is
    {
        const auto dir = fops::rootOf (r, v).getChildFile ("Scenes");
        if (fops::rootOf (r, v) == juce::File() || ! dir.isDirectory()) continue;
        for (auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.scn"))
        {
            double bpm = 0;
            std::set<juce::String> us;
            fops::urlsIn (sceneops::readSceneFile (f, bpm), us);
            for (auto& u : us)
                if (u.startsWith ("$Int0/%Smp/"))
                    if (auto it = byKey.find (fileKey (u)); it != byKey.end() && pl.items[it->second].keep.isEmpty())
                        pl.items[it->second].keep = "used by the scene file " + f.getFileNameWithoutExtension();
        }
    }
    const auto scanned = fops::scanProjects (r);
    for (auto& p : scanned) for (auto& u : p.urls) look (u, p.file.getFileNameWithoutExtension(), p.file, false);
    if (open.open)
        for (auto& u : open.urls) look (u, open.file == juce::File() ? juce::String ("(open project)") : open.file.getFileNameWithoutExtension(), open.file, true);
    // the open project: a clean one that is a file on disk is rewritten with the others (and followed in memory); an
    // unsaved / modified one blocks its samples (the page refuses the run, OPTIMIZATION_NOTES item 4)
    for (auto& i : pl.items)
    {
        if (! i.openUses) continue;
        if (open.dirty || ! open.file.existsAsFile()) { if (i.keep.isEmpty()) i.keep = "the open project has unsaved changes"; }
        else i.users.addIfNotAlreadyThere (open.file);           // saved: rewritten on disk too, wherever it is
    }
    return pl;
}

struct Result
{
    int moved = 0, kept = 0, projects = 0;
    juce::int64 bytes = 0;                       // now in the internal trash
    juce::String errors;
    std::map<juce::String, juce::String> map;    // old url -> stick url (the open project follows on the UI thread)
};

// the plan's movable items (worker thread)
inline Result apply (const fops::Roots& r, const Plan& pl, fops::Job& job)
{
    Result res;
    std::vector<const Item*> go;
    for (auto& i : pl.items)
    {
        if (! i.keep.isEmpty()) { ++res.kept; continue; }
        if (! i.internal.existsAsFile() || ! i.usb.existsAsFile() || i.usb.getSize() != i.internal.getSize())
        { ++res.kept; res.errors += i.internal.getFileName() + ": changed since the scan  "; continue; }
        if (i.copyDat)
        {
            fops::Job one;
            const juce::File idat (i.internal.getFullPathName() + ".dat"), udat (i.usb.getFullPathName() + ".dat");
            if (auto e = fops::copyOne (idat, udat, one); e.isNotEmpty()) { ++res.kept; res.errors += i.internal.getFileName() + ".dat: " + e + "  "; continue; }
        }
        go.push_back (&i);
    }
    std::map<juce::String, juce::String> map;
    std::map<juce::String, std::vector<const Item*>> byProject;       // project path -> its items
    for (auto* i : go)
    {
        for (auto& u : i->urls) map[u] = i->usbUrl;
        for (auto& p : i->users) byProject[p.getFullPathName()].push_back (i);
    }
    std::set<const Item*> failed;
    job.total = juce::jmax<juce::int64> (1, (juce::int64) byProject.size() + (juce::int64) go.size()); job.done = 0;
    for (auto& [path, its] : byProject)
    {
        if (job.cancel.load()) { for (auto* i : its) failed.insert (i); continue; }   // not rewritten: its samples stay
        const juce::File pf (path);
        auto e = fops::retarget (pf, map);
        if (e.isEmpty())                                               // read back: no old path left
        {
            std::set<juce::String> left;
            fops::urlsIn (fops::readProject (pf), left);
            for (auto& u : left) if (map.count (u)) { e = "old path still there after the save"; break; }
        }
        if (e.isNotEmpty()) { res.errors += pf.getFileName() + ": " + e + "  "; for (auto* i : its) failed.insert (i); }
        else ++res.projects;
        ++job.done;
    }
    for (auto* i : go)
    {
        if (failed.count (i) || job.cancel.load()) { ++res.kept; continue; }
        const auto b = i->bytes;
        if (auto e = fops::trash (r, i->internal); e.isNotEmpty()) { ++res.kept; res.errors += i->internal.getFileName() + ": " + e + "  "; continue; }
        ++res.moved; res.bytes += b;
        for (auto& u : i->urls) res.map[u] = i->usbUrl;
        ++job.done;
    }
    return res;
}

// ---------------------------------------------------------------- TRASH AUTO-EMPTY (FILES places row)
// days kept in a trash before FILES empties it (0 = off); stored in the internal trash folder (our own file)
inline juce::File autoEmptyFile (const fops::Roots& r) { return fops::trashDir (r.internal).getChildFile ("autoempty"); }
inline int autoEmptyDays (const fops::Roots& r) { return juce::jlimit (0, 365, autoEmptyFile (r).loadFileAsString().trim().getIntValue()); }
inline void setAutoEmptyDays (const fops::Roots& r, int d)
{
    fops::trashDir (r.internal).createDirectory();
    autoEmptyFile (r).replaceWithText (juce::String (d));
}
// purge entries older than the setting on both volumes; returns how many went
inline int autoEmpty (const fops::Roots& r, juce::Time now)
{
    const int d = autoEmptyDays (r);
    if (d <= 0 || now.getYear() < 2026) return 0;            // a clock that was never set: purge nothing
    int n = 0;
    for (int v : { 0, 1 })
    {
        const auto root = fops::rootOf (r, v);
        if (root == juce::File() || ! root.isDirectory()) continue;
        for (auto& t : fops::trashList (root))
            if (t.when.getYear() >= 2026 && t.when < now && now - t.when > juce::RelativeTime::days (d) && fops::purge (t)) ++n;   // never a future
                                                                                                                       // or unset-clock stamp
    }
    return n;
}

// ---------------------------------------------------------------- "would this fill internal storage?"
// RENDER AUDIO / SAVE AS PACKAGE: true when writing `need` bytes would leave less than the reserve free
constexpr juce::int64 kReserve = (juce::int64) 64 * 1024 * 1024;
inline bool wouldFill (const juce::File& dirOnVolume, juce::int64 need)
{
    auto d = dirOnVolume;
    while (d != juce::File() && ! d.isDirectory() && d.getParentDirectory() != d) d = d.getParentDirectory();
    const auto freeB = d.getBytesFreeOnVolume();
    return freeB > 0 && need + kReserve > freeB;
}
} // namespace m2u
