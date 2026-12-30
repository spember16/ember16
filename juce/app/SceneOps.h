// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [scenes] SCENE MANAGER project-tree edits and stock's SCENE FILE (.scn). UI thread (the tree's thread).
//
// What each edit touches = stock 1.60's own saves (emulator 2026-11-26, Demo 01 edited in SCENE MANAGER, SAVE AS, the
// .prj decoded node by node; docs/TOUCH_AUDIT.md [scenes]):
//  - scene DELETE: the scene as a fresh one (no PatternData, tracks = blank::track: stretch Off, nGrids 1, colourIndex
//    = track number) - the same nodes as CREATE NEW's scenes.
//  - TRACK PASTE: the whole TrackData (colour, sample, FX, LFO, MIDI ...); with INCLUDE SEQUENCE also the track's
//    steps in all 16 patterns (Sequencer::copyTrackSteps). TRACK DELETE: blank::track (+ steps cleared).
//  - pattern PASTE: steps + Length (Sequencer::copyPattern) and the PatternData's TrackMutes / TrackSolos.
// a zip with stored (uncompressed) entries "<name>.prj" = a project file (vltrgzip) whose ProjectData has a fresh
// project's properties (not the open project's: BPM 120, sceneIndex 0, no projectFilePath) and holds the one scene as SceneData0 with every audioSourceUrl emptied, and "uid.spid" =
// vltrgzip ScenePackId > SourceId0..15 {size, adjunctSize, url = the track's sample}. Folder: <storage>/PIONEER DJ
// SAMPLER/Scenes. Stock's file for factory samples has size = adjunctSize = 0 (path only); whether stock packs USB
// samples into the zip (size > 0) is UNVERIFIED - ours always writes the path only and reads an embedded entry
// nowhere (logged).
#pragma once
#include <JuceHeader.h>
#include "BlankProject.h"
#include "Project.h"
#include "Log.h"

namespace sceneops
{
inline juce::ValueTree scene (const juce::ValueTree& root, int s) { return banks::sceneNode (root, s); }   // [integrate]

inline void ensureScene (juce::ValueTree root, int s)                  // a project saved with fewer scene nodes
{
    for (int i = 0; i <= s; ++i)
        if (! scene (root, i).isValid())
        {
            int at = 0;
            for (int c = 0; c < root.getNumChildren(); ++c) if (root.getChild (c).getType().toString().startsWith ("SceneData")) at = c + 1;
            root.addChild (blank::scene (i), at, nullptr);
        }
}

// dst's props and children become copies of src's (node type keeps dst's name)
inline void copyNode (const juce::ValueTree& src, juce::ValueTree dst)
{
    dst.copyPropertiesFrom (src, nullptr);
    dst.removeAllChildren (nullptr);
    for (auto c : src) dst.appendChild (c.createCopy(), nullptr);
}

inline void copyScene (juce::ValueTree root, int ss, int ds)
{
    ensureScene (root, juce::jmax (ss, ds));
    if (ss != ds) copyNode (scene (root, ss), scene (root, ds));
}

inline void resetScene (juce::ValueTree root, int s)
{
    ensureScene (root, s);
    copyNode (blank::scene (s), scene (root, s));
}

inline void copyTrack (juce::ValueTree root, int ss, int st, int ds, int dt)
{
    ensureScene (root, juce::jmax (ss, ds));
    auto src = scene (root, ss).getChildWithName ("TrackData" + juce::String (st));
    auto dst = scene (root, ds).getChildWithName ("TrackData" + juce::String (dt));
    if (src.isValid() && dst.isValid() && src != dst) copyNode (src.createCopy(), dst);
}

inline void resetTrack (juce::ValueTree root, int s, int t)
{
    ensureScene (root, s);
    auto dst = scene (root, s).getChildWithName ("TrackData" + juce::String (t));
    if (dst.isValid()) copyNode (blank::track (t), dst);
}

// pattern PASTE: the mute / solo lanes of the PatternData (steps + Length go through the Sequencer)
inline void copyPatternLanes (juce::ValueTree root, int ss, int sk, int ds, int dk)
{
    auto src = scene (root, ss).getChildWithName ("PatternData" + juce::String (sk));
    auto sd = scene (root, ds);
    auto dst = sd.getChildWithName ("PatternData" + juce::String (dk));
    if (! src.isValid() || ! sd.isValid()) return;
    if (! dst.isValid())
    {
        dst = juce::ValueTree ("PatternData" + juce::String (dk));
        int at = 0;
        for (int c = 0; c < sd.getNumChildren(); ++c) if (sd.getChild (c).getType().toString().startsWith ("PatternData")) at = c + 1;
        sd.addChild (dst, at, nullptr);
    }
    for (auto* id : { "TrackMutes", "TrackSolos" })
        if (src.hasProperty (id)) dst.setProperty (id, src.getProperty (id), nullptr); else dst.removeProperty (id, nullptr);
}

inline bool tracksEmpty (const juce::ValueTree& root, int s)
{
    auto sd = scene (root, s);
    for (int t = 0; t < 16; ++t)
        if (sd.getChildWithName ("TrackData" + juce::String (t)).getChildWithName ("PlaybackData").getProperty ("audioSourceUrl").toString().isNotEmpty())
            return false;
    return true;
}

// ---------------------------------------------------------------- SCENE FILE
inline juce::File scenesDir (bool usb) { return juce::File (usb ? prj::usbRoot() : prj::internalRoot()).getChildFile ("Scenes"); }

struct SceneFileEntry { juce::File file; bool usb = false; };
inline std::vector<SceneFileEntry> listSceneFiles()                    // USB first, then internal; by name (as OPEN)
{
    std::vector<SceneFileEntry> out;
    for (bool usb : { true, false })
    {
        auto files = scenesDir (usb).findChildFiles (juce::File::findFiles, false, "*.scn");
        std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName().compare (b.getFileName()) < 0; });
        for (auto& f : files) if (! f.getFileName().startsWithChar ('.')) out.push_back ({ f, usb });
    }
    return out;
}

inline juce::MemoryBlock vltr (const juce::ValueTree& t) { return prj::encode (prj::serialise (t), {}); }

// The .scn bytes for scene s of the project (stored zip, see the top of the file).
inline juce::MemoryBlock exportScene (const juce::ValueTree& root, int s, const juce::String& name)
{
    juce::ValueTree pd ("ProjectData");                                  // stock: a fresh project's properties
    pd.copyPropertiesFrom (blank::project (""), nullptr);                 // (BPM 120, scene 1, no file path ...)
    pd.setProperty ("patternQuantizeUnit", root.getProperty ("patternQuantizeUnit", 0x100001), nullptr);   // UNVERIFIED
    auto sc = scene (root, s).createCopy();
    juce::ValueTree spid ("ScenePackId");
    juce::ValueTree out ("SceneData0");
    out.copyPropertiesFrom (sc, nullptr);
    for (auto c : sc) out.appendChild (c.createCopy(), nullptr);
    for (int t = 0; t < 16; ++t)
    {
        auto pb = out.getChildWithName ("TrackData" + juce::String (t)).getChildWithName ("PlaybackData");
        juce::ValueTree id ("SourceId" + juce::String (t));
        id.setProperty ("size", 0, nullptr); id.setProperty ("adjunctSize", 0, nullptr);
        id.setProperty ("url", pb.getProperty ("audioSourceUrl", ""), nullptr);
        spid.appendChild (id, nullptr);
        if (pb.isValid()) pb.setProperty ("audioSourceUrl", "", nullptr);
    }
    pd.appendChild (out, nullptr);
    juce::ZipFile::Builder zb;
    const auto now = juce::Time::getCurrentTime();
    zb.addEntry (std::make_unique<juce::MemoryInputStream> (vltr (pd), true), 0, name + ".prj", now);
    zb.addEntry (std::make_unique<juce::MemoryInputStream> (vltr (spid), true), 0, "uid.spid", now);
    juce::MemoryOutputStream mo;
    zb.writeToStream (mo, nullptr);
    return mo.getMemoryBlock();
}

// A .scn file -> the scene (SceneData, sample paths put back), or an invalid tree. `bpm` = the file project's BPM.
inline juce::ValueTree readSceneFile (const juce::File& f, double& bpm)
{
    juce::ZipFile zip (f);
    juce::ValueTree sc, spid;
    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto* e = zip.getEntry (i);
        std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (i));
        if (e == nullptr || in == nullptr) continue;
        juce::MemoryBlock mb;
        in->readIntoMemoryBlock (mb);
        auto r = prj::readRaw (mb);
        if (! r.ok) { logLine ("SCENE FILE: entry " + e->filename + " not read (embedded sample? UNVERIFIED)"); continue; }
        auto t = juce::ValueTree::readFromData (r.payload.getData(), r.payload.getSize());
        if (t.getType().toString() == "ProjectData") banks::fromDisk (t);     // [songx] patterns of banks B-D
        if (e->filename.endsWithIgnoreCase (".prj") && t.getType().toString() == "ProjectData")
        {
            sc = t.getChildWithName ("SceneData0");
            bpm = (double) t.getProperty ("projectBpm", 0.0);
        }
        else if (t.getType().toString() == "ScenePackId") spid = t;
    }
    if (! sc.isValid()) return {};
    for (int t = 0; t < 16; ++t)
    {
        auto pb = sc.getChildWithName ("TrackData" + juce::String (t)).getChildWithName ("PlaybackData");
        auto id = spid.getChildWithName ("SourceId" + juce::String (t));
        if (pb.isValid() && id.isValid()) pb.setProperty ("audioSourceUrl", id.getProperty ("url", ""), nullptr);
    }
    return sc;
}
}
