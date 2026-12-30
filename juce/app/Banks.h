// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [songx] BANKS at the file boundary. In memory the project tree holds scenes 0..63 as SceneData0..63 and patterns
// 0..63 of each scene as PatternData0..63 (so every "SceneData" + n lookup in the app works for any bank). On disk only
// bank A keeps stock's names; banks B-D are stored under our own names, which stock 1.60 ignores:
//   ProjectData > Sp16xSceneData16..63          (a whole scene, same content as a SceneData)
//   SceneData* > Sp16xPatternData16..63         (a pattern of bank B-D, same content as a PatternData)
//   sceneIndex / patternIndex (stock's) = the bank-A slot (index & 15); sp16xSceneIndex / sp16xPatternIndex = the real
//   index (written only when >= 16).
// Emulator (stock sp16-1.60-ff1cc60c4b6e, 2026-11-26, mastress copies): stock opens a project with unknown properties
// on ProjectData / SceneData / PatternData, unknown children (Sp16x...) and even SceneData16 / PatternData16, plays it,
// and its own SAVE writes bank A back intact - but DROPS every unknown property and node (also SceneData16 /
// PatternData16): a stock re-save loses banks B-D and every follow action.
// Our own save -> stock (emulator 2026-11-26, AAfollow.prj: patterns 1, 2, B5 with rules, scene B1 created, saved on
// B1 / pattern 21): stock opens it on scene 01 pattern 05 (the bank-A slots), plays bank A, and its SAVE keeps bank A's
// steps byte for byte; Sp16xSceneData16, Sp16xPatternData20, every sp16x property (and our other 1.6x extras) are gone.
// UI thread (the tree's thread).
#pragma once
#include <JuceHeader.h>

namespace banks
{
constexpr int kScenes = 64, kPatterns = 64;
inline const char* kDiskScene = "Sp16xSceneData";
inline const char* kDiskPattern = "Sp16xPatternData";

// [integrate] THE in-memory scene node (0..63, every bank): the one name used by the loaders, ON DEMAND and SCENE ops
inline juce::Identifier sceneId (int s) { return juce::Identifier ("SceneData" + juce::String (s)); }
inline juce::ValueTree sceneNode (const juce::ValueTree& root, int s) { return s >= 0 && s < kScenes ? root.getChildWithName (sceneId (s)) : juce::ValueTree(); }

inline int indexOf (const juce::String& type, const char* prefix)           // "PatternData23" -> 23, else -1
{
    if (! type.startsWith (prefix)) return -1;
    auto rest = type.substring ((int) std::strlen (prefix));
    if (rest.isEmpty() || ! rest.containsOnly ("0123456789")) return -1;
    return rest.getIntValue();
}

// a node of another type with the same properties and children (moved, not copied)
inline juce::ValueTree renamed (juce::ValueTree n, const juce::String& type)
{
    juce::ValueTree r (type);
    r.copyPropertiesFrom (n, nullptr);
    while (n.getNumChildren() > 0) { auto c = n.getChild (0); n.removeChild (0, nullptr); r.appendChild (c, nullptr); }
    return r;
}

// rename the direct children of `parent` named from+N (N >= 16) to to+N, in place
inline int renameKids (juce::ValueTree parent, const char* from, const char* to)
{
    int n = 0;
    for (int c = 0; c < parent.getNumChildren(); ++c)
    {
        auto k = parent.getChild (c);
        const int i = indexOf (k.getType().toString(), from);
        if (i < 16 || i >= 64) continue;
        parent.removeChild (c, nullptr);
        parent.addChild (renamed (k, to + juce::String (i)), c, nullptr);
        ++n;
    }
    return n;
}

// after reading a file: our names -> the in-memory names
inline void fromDisk (juce::ValueTree root)
{
    if (! root.isValid()) return;
    renameKids (root, kDiskScene, "SceneData");
    for (auto sc : root)
        if (indexOf (sc.getType().toString(), "SceneData") >= 0) renameKids (sc, kDiskPattern, "PatternData");
    for (auto* p : { "Scene", "Pattern" })
    {
        const juce::Identifier ours (juce::String ("sp16x") + p + "Index"), stock (juce::String (p).toLowerCase() + "Index");
        if (root.hasProperty (ours)) { root.setProperty (stock, root.getProperty (ours), nullptr); root.removeProperty (ours, nullptr); }
    }
}

inline bool needsDisk (const juce::ValueTree& root)
{
    if ((int) root.getProperty ("sceneIndex", 0) >= 16 || (int) root.getProperty ("patternIndex", 0) >= 16) return true;
    for (auto sc : root)
    {
        const int s = indexOf (sc.getType().toString(), "SceneData");
        if (s >= 16) return true;
        if (s >= 0) for (auto pd : sc) if (indexOf (pd.getType().toString(), "PatternData") >= 16) return true;
    }
    return false;
}

// before writing: the tree as stored (the same tree when there is nothing of banks B-D: no copy)
inline juce::ValueTree toDisk (const juce::ValueTree& root)
{
    if (! root.isValid() || root.getType().toString() != "ProjectData" || ! needsDisk (root)) return root;
    auto t = root.createCopy();
    for (auto sc : t)
        if (indexOf (sc.getType().toString(), "SceneData") >= 0) renameKids (sc, "PatternData", kDiskPattern);
    renameKids (t, "SceneData", kDiskScene);
    for (auto* p : { "Scene", "Pattern" })
    {
        const juce::Identifier ours (juce::String ("sp16x") + p + "Index"), stock (juce::String (p).toLowerCase() + "Index");
        const int v = (int) t.getProperty (stock, 0);
        if (v >= 16) { t.setProperty (ours, v, nullptr); t.setProperty (stock, v & 15, nullptr); }
    }
    return t;
}
} // namespace banks
