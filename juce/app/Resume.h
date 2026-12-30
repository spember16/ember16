// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [powerdown] The project state kept over a power-off, as stock 1.60 does it (no question asked):
//
// (doSaveProject into that file; the project file itself is not touched), waits 50 ms, then hands over to the
// puts the project's own path back (its projectFilePath), so SAVE writes the original; the marker goes after the load.
// A marker found at start = the last resume crashed: "resume file was broken!", data.rsm is set aside, no resume.
// VOLUME 100 -> 54 and PAN C -> R9 unsaved, POWER: no popup; data.rsm held VOLUME 54 / PAN 9 with the stick path;
// after an app restart HOME showed 54 / R9; mastress.prj on the stick unchanged (VOLUME 100). Stock has no "modified"
// state (OPEN PROJECT always warns "Any unsaved progress will be lost").
//
// Ours (never stock's data.rsm): <dir> = /root/data/sp16app_resume (a boot-menu session: the stick's sp16app-data/).
//   resume.prj   the project as stock writes a .prj (prj::writeFile: temp file, fsync, read back, rename), the last one only
//   resume.txt   our record: state, the original's path + fingerprint (size, FNV-1a of its bytes), the remembered
//                last project, the copy's size + hash, "unsaved" (written after the copy, also temp + rename)
//   resuming     the crash guard marker (stock's)
// Written at POWER / AUTO STANDBY / USB STOP (state "resume") and at a quit WITHOUT saving (state "discarded": the
// user threw the changes away, so the next start opens the original as saved; the copy stays as one fallback until
// the next power-off overwrites it). The next start restores a "resume" copy only when it is intact (size + hash),
// the original is unchanged since (its fingerprint: no clocks, FAT times are not comparable) and no other project was
// opened since (the remembered last project is the same). Restored = the original's name and path, still unsaved.
// Not carried: unsaved LIVE SAMPLING takes (memory only, not yet a WAV): those tracks come back empty (logged).
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <JuceHeader.h>
#include <atomic>
#include <memory>
#include <thread>
#include "Project.h"

namespace resume
{
inline juce::uint64 fnv (const void* data, size_t n)
{
    juce::uint64 h = 1469598103934665603ull;
    auto* d = static_cast<const juce::uint8*> (data);
    for (size_t i = 0; i < n; ++i) { h ^= d[i]; h *= 1099511628211ull; }
    return h;
}
struct Fingerprint
{
    juce::int64 size = -1; juce::uint64 hash = 0;          // size -1 = no such file
    bool operator== (const Fingerprint& o) const { return size == o.size && hash == o.hash; }
    static Fingerprint of (const juce::File& f)
    {
        Fingerprint p;
        juce::MemoryBlock mb;
        if (f != juce::File() && f.existsAsFile() && f.loadFileAsData (mb)) { p.size = (juce::int64) mb.getSize(); p.hash = fnv (mb.getData(), mb.getSize()); }
        return p;
    }
};

struct Record
{
    juce::String state;                                    // "resume" | "discarded" | "broken"
    juce::String original, lastProject, why;
    Fingerprint orig, copy;
    bool unsaved = false;
    juce::int64 when = 0;

    juce::String format() const
    {
        juce::String s;
        s << "state=" << state << "\n" << "original=" << original << "\n" << "origSize=" << orig.size << "\n"
          << "origHash=" << juce::String::toHexString ((juce::int64) orig.hash) << "\n" << "lastProject=" << lastProject << "\n"
          << "copySize=" << copy.size << "\n" << "copyHash=" << juce::String::toHexString ((juce::int64) copy.hash) << "\n"
          << "unsaved=" << (unsaved ? 1 : 0) << "\n" << "when=" << when << "\n" << "why=" << why << "\n";
        return s;
    }
    static Record parse (const juce::String& text)
    {
        Record r;
        for (auto& l : juce::StringArray::fromLines (text))
        {
            const auto k = l.upToFirstOccurrenceOf ("=", false, false), v = l.fromFirstOccurrenceOf ("=", false, false);
            if (k == "state") r.state = v;
            else if (k == "original") r.original = v;
            else if (k == "origSize") r.orig.size = v.getLargeIntValue();
            else if (k == "origHash") r.orig.hash = (juce::uint64) v.getHexValue64();
            else if (k == "lastProject") r.lastProject = v;
            else if (k == "copySize") r.copy.size = v.getLargeIntValue();
            else if (k == "copyHash") r.copy.hash = (juce::uint64) v.getHexValue64();
            else if (k == "unsaved") r.unsaved = v.getIntValue() != 0;
            else if (k == "when") r.when = v.getLargeIntValue();
            else if (k == "why") r.why = v;
        }
        return r;
    }
};

// text written whole and safely: temp file, fsync, rename
inline bool writeText (const juce::File& dest, const juce::String& text)
{
    const auto tmp = dest.getSiblingFile ("." + dest.getFileName() + ".tmp");
    tmp.deleteFile();
    {
        juce::FileOutputStream os (tmp);
        if (! os.openedOk() || ! os.writeText (text, false, false, "\n")) { tmp.deleteFile(); return false; }
        os.flush();
        if (os.getStatus().failed()) { tmp.deleteFile(); return false; }
    }
    return tmp.moveFileTo (dest);
}

enum class Verdict { none, restore, discarded, broken, stale };
inline const char* verdictName (Verdict v)
{
    switch (v) { case Verdict::none: return "none"; case Verdict::restore: return "restore"; case Verdict::discarded: return "discarded";
                 case Verdict::broken: return "broken"; case Verdict::stale: return "stale"; }
    return "?";
}
struct Decision { Verdict verdict = Verdict::none; Record rec; juce::String why; };

class Store
{
public:
    explicit Store (juce::File d) : dir (std::move (d)) {}
    static juce::File defaultDir() { return juce::File (PLAT_DATA_DIR "/sp16app_resume"); }
    juce::File copyFile() const   { return dir.getChildFile ("resume.prj"); }
    juce::File recordFile() const { return dir.getChildFile ("resume.txt"); }
    juce::File marker() const     { return dir.getChildFile ("resuming"); }
    juce::File brokenFile() const { return dir.getChildFile ("resume.broken.prj"); }
    Record record() const { return Record::parse (recordFile().loadFileAsString()); }

    // Any thread. The project bytes (prj::serialise of the tree + its trailer) as the copy, then the record. The
    // original is only read (its fingerprint). "" or an error.
    juce::String write (const juce::MemoryBlock& payload, const juce::MemoryBlock& trailer, const juce::File& original,
                        bool unsaved, const juce::String& state, const juce::String& lastProject, const juce::String& why) const
    {
        if (! dir.isDirectory() && ! dir.createDirectory()) return "cannot create " + dir.getFullPathName();
        const auto err = prj::writeFile (copyFile(), payload, trailer);
        if (err.isNotEmpty()) return err;
        Record r;
        r.state = state; r.original = original.getFullPathName(); r.lastProject = lastProject; r.why = why;
        if (original == juce::File()) r.original = {};
        r.orig = Fingerprint::of (original);
        r.copy = Fingerprint::of (copyFile());
        r.unsaved = unsaved;
        r.when = juce::Time::currentTimeMillis();
        if (! writeText (recordFile(), r.format())) return "cannot write " + recordFile().getFullPathName();
        return {};
    }

    // At start, before any project is opened. `lastProjectNow` = prj::lastProject().
    Decision decide (const juce::String& lastProjectNow) const
    {
        Decision d;
        d.rec = record();
        if (marker().exists())                                   // the last resume never finished: set it aside
        {
            marker().deleteFile();
            brokenFile().deleteFile();
            copyFile().moveFileTo (brokenFile());
            d.rec.state = "broken";
            writeText (recordFile(), d.rec.format());
            d.verdict = Verdict::broken;
            d.why = "resume file was broken (the last restore did not finish): set aside as " + brokenFile().getFileName();
            return d;
        }
        if (d.rec.state.isEmpty()) { d.why = "no resume record"; return d; }
        if (d.rec.state == "discarded") { d.verdict = Verdict::discarded; d.why = "the last session quit without saving: not restored (copy kept as a fallback: " + copyFile().getFullPathName() + ")"; return d; }
        if (d.rec.state != "resume") { d.why = "record state " + d.rec.state + ": nothing to restore"; return d; }
        if (! (Fingerprint::of (copyFile()) == d.rec.copy) || d.rec.copy.size <= 0) { d.verdict = Verdict::stale; d.why = "copy missing or not the one the record names"; return d; }
        if (d.rec.lastProject != lastProjectNow) { d.verdict = Verdict::stale; d.why = "another project was opened since (" + lastProjectNow + ")"; return d; }
        if (d.rec.original.isNotEmpty())
        {
            const auto now = Fingerprint::of (juce::File (d.rec.original));
            if (now.size >= 0 && ! (now == d.rec.orig)) { d.verdict = Verdict::stale; d.why = "the original changed since (saved here or elsewhere)"; return d; }
        }
        d.verdict = Verdict::restore;
        d.why = "restoring the state at the last power-off (" + d.rec.why + ")";
        return d;
    }
    // the crash guard around the restore load
    void begin() const { dir.createDirectory(); marker().replaceWithText ("1"); }
    void end() const { marker().deleteFile(); }

private:
    juce::File dir;
};

// The power-off write with a time bound: the bytes are taken on the caller's (UI) thread, the files are written on a
// helper thread; after `limitMs` the caller goes on (a late writer still finishes in the background; logged).
struct Timed { juce::String err; double ms = 0.0; bool finished = false; };
inline Timed writeBounded (const Store& st, juce::MemoryBlock payload, juce::MemoryBlock trailer, juce::File original, bool unsaved,
                           juce::String state, juce::String lastProject, juce::String why, int limitMs = 2000)
{
    struct Job { std::atomic<bool> done { false }; juce::String err; };
    auto job = std::make_shared<Job>();
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    std::thread ([job, st, payload, trailer, original, unsaved, state, lastProject, why]
    {
        job->err = st.write (payload, trailer, original, unsaved, state, lastProject, why);
        job->done.store (true);
    }).detach();
    while (! job->done.load() && juce::Time::getMillisecondCounterHiRes() - t0 < limitMs) juce::Thread::sleep (2);
    Timed r;
    r.ms = juce::Time::getMillisecondCounterHiRes() - t0;
    r.finished = job->done.load();
    if (r.finished) r.err = job->err;
    return r;
}
} // namespace resume
