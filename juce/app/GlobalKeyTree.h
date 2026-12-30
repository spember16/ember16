// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [globalkey] GLOBAL KEY: the project-tree side (UI thread) - the sp16x properties, FOLLOW KEY defaults, publish() to the
// engine's gkey::Shared, the edits. The stage itself and the rules: GlobalKey.h (JUCE-free).
#pragma once
#include <JuceHeader.h>
#include "GlobalKey.h"
#include "MasterKey.h"
#include "TrackType.h"

namespace gkey
{
constexpr const char* kPropOn = "sp16xGkOn";            // ProjectData: 1 = GLOBAL KEY on
constexpr const char* kPropWritten = "sp16xGkWritten";  // ProjectData: WRITTEN IN (Camelot code)
constexpr const char* kPropMode = "sp16xGkMode";        // ProjectData: DEFAULT MODE; TrackData: the track's (0 FIT, 1 TRANSPOSE)
constexpr const char* kPropKey = "sp16xGkKey";          // SceneDataN: relative key code 1..24
constexpr const char* kPropPatKeys = "sp16xGkPatKeys";  // SceneDataN: the patterns' keys "k:code,k:code" (k = 0-based
                                                        // pattern; on the scene: a pattern stock never saved has no node)
constexpr const char* kPropFollow = "sp16xGkFollow";    // TrackData: FOLLOW KEY 1 / 0

inline juce::ValueTree sceneNode (const juce::ValueTree& prj, int sc) { return prj.getChildWithName ("SceneData" + juce::String (sc)); }
inline juce::ValueTree trackNode (const juce::ValueTree& prj, int sc, int t) { return sceneNode (prj, sc).getChildWithName ("TrackData" + juce::String (t)); }

inline bool isOn (const juce::ValueTree& prj) { return (int) prj.getProperty (kPropOn, 0) != 0; }
inline Key project (const juce::ValueTree& prj) { return mkey::read (prj); }
inline Key written (const juce::ValueTree& prj)
{
    const Key w = mkey::parse (prj.getProperty (kPropWritten).toString().toRawUTF8());
    return w.on() ? w : project (prj);
}
inline int projectMode (const juce::ValueTree& prj) { return (int) prj.getProperty (kPropMode, 0) == 1 ? Transpose : Fit; }
inline int sceneCode (const juce::ValueTree& prj, int sc) { const int v = (int) sceneNode (prj, sc).getProperty (kPropKey, 0); return v >= 1 && v <= 24 ? v : 0; }
inline void patternCodes (const juce::ValueTree& sn, uint8_t out[kPatterns])
{
    for (int i = 0; i < kPatterns; ++i) out[i] = 0;
    for (const auto& e : juce::StringArray::fromTokens (sn.getProperty (kPropPatKeys).toString(), ",", ""))
    {
        const int k = e.upToFirstOccurrenceOf (":", false, false).getIntValue(), v = e.fromFirstOccurrenceOf (":", false, false).getIntValue();
        if (k >= 0 && k < kPatterns && v >= 1 && v <= 24) out[k] = (uint8_t) v;
    }
}
inline int patternCode (const juce::ValueTree& prj, int sc, int pt)
{
    uint8_t c[kPatterns]; patternCodes (sceneNode (prj, sc), c);
    return pt >= 0 && pt < kPatterns ? c[pt] : 0;
}

// FOLLOW KEY default by track type: melodic yes, drums / one-shots / THRU no
inline bool defaultFollow (const juce::ValueTree& td)
{
    const auto ty = ttype::of (td);
    if (ty == ttype::Thru) return false;
    if (ty == ttype::Midi || ty == ttype::As1 || ty == ttype::Plugin || ty == ttype::Instrument)   // [instruments] INSTRUMENT too
        return (int) td.getChildWithName ("ScaleSettingMidi").getProperty ("sp16DrumOn", 0) != 1;
    return td.getChildWithName ("ScaleSetting").getProperty ("scaleType", "Chromatic").toString() != "Chromatic";
}
inline bool follows (const juce::ValueTree& td)
{
    const juce::var f = td.getProperty (kPropFollow);
    return f.isVoid() ? defaultFollow (td) : (int) f != 0;
}
inline bool followSet (const juce::ValueTree& td) { return td.hasProperty (kPropFollow); }
inline int trackModeRaw (const juce::ValueTree& td) { const juce::var m = td.getProperty (kPropMode); return m.isVoid() ? -1 : ((int) m == 1 ? Transpose : Fit); }   // -1 = DEFAULT
inline int trackMode (const juce::ValueTree& td, int projMode) { const int m = trackModeRaw (td); return m < 0 ? projMode : m; }

// the tables -> the engine (UI thread). Cheap enough for a slow tick (64 scenes x 16 tracks property reads).
inline void publishCfg (const juce::ValueTree& prj, Shared& s) { s.setCfg (isOn (prj) && project (prj).on(), written (prj), project (prj)); }
inline void publish (const juce::ValueTree& prj, Shared& s)
{
    const int pm = projectMode (prj);
    for (int sc = 0; sc < kScenes; ++sc)
    {
        const auto sn = sceneNode (prj, sc);
        uint32_t m = 0;
        if (sn.isValid())
            for (int t = 0; t < 16; ++t)
            {
                const auto td = sn.getChildWithName ("TrackData" + juce::String (t));
                if (! td.isValid() || ! follows (td)) continue;
                m |= 1u << t;
                if (trackMode (td, pm) == Transpose) m |= 1u << (16 + t);
            }
        s.tracks[sc].store (m, std::memory_order_relaxed);
        s.scene[sc].store ((uint8_t) (sn.isValid() ? sceneCode (prj, sc) : 0), std::memory_order_relaxed);
        uint8_t pc[kPatterns]; patternCodes (sn, pc);
        for (int pt = 0; pt < kPatterns; ++pt) s.pattern[sc][pt].store (pc[pt], std::memory_order_relaxed);
    }
    publishCfg (prj, s);
}

// ---- edits (UI thread). Each returns nothing; the caller publishes.
template <typename T> inline void put (juce::ValueTree n, const char* p, const T& v) { if (n.isValid() && n.getProperty (p) != juce::var (v)) n.setProperty (p, v, nullptr); }
// GLOBAL KEY on: WRITTEN IN = the KEY now (no KEY yet: 8B C becomes the KEY); off: the property goes and the tracks'
// SET SCALE follow the KEY again (mkey, as before GLOBAL KEY)
inline void setOn (juce::ValueTree prj, bool on)
{
    if (on)
    {
        Key k = project (prj);
        if (! k.on()) { k = { 0, false }; char code[8]; mkey::camelotCode (k, code, sizeof code); prj.setProperty ("masterKey", juce::String (code), nullptr); }
        if (! isOn (prj) || ! mkey::parse (prj.getProperty (kPropWritten).toString().toRawUTF8()).on())
        { char code[8]; mkey::camelotCode (k, code, sizeof code); put (prj, kPropWritten, juce::String (code)); }
        put (prj, kPropOn, 1);
        return;
    }
    if (! isOn (prj)) return;
    prj.removeProperty (kPropOn, nullptr);
    if (const Key k = project (prj); k.on()) mkey::applyProject (prj, k, written (prj).minor != k.minor);
}
// WRITTEN IN: the following tracks' SET SCALE move to it too (their pads play the written key; the stage moves them)
inline void setWritten (juce::ValueTree prj, Key k)
{
    if (! k.on()) return;
    const Key old = written (prj);
    char code[8]; mkey::camelotCode (k, code, sizeof code);
    put (prj, kPropWritten, juce::String (code));
    mkey::applyProject (prj, k, old.minor != k.minor);
}
inline void setProjectMode (juce::ValueTree prj, int m) { put (prj, kPropMode, m == Transpose ? 1 : 0); }
inline void setSceneCode (juce::ValueTree prj, int sc, int code)
{
    auto n = sceneNode (prj, sc);
    if (! n.isValid()) return;
    if (code < 1 || code > 24) n.removeProperty (kPropKey, nullptr); else put (n, kPropKey, code);
}
inline void setPatternCode (juce::ValueTree prj, int sc, int pt, int code)
{
    auto n = sceneNode (prj, sc);
    if (! n.isValid() || pt < 0 || pt >= kPatterns) return;
    uint8_t c[kPatterns]; patternCodes (n, c);
    c[pt] = (uint8_t) (code >= 1 && code <= 24 ? code : 0);
    juce::StringArray a;
    for (int i = 0; i < kPatterns; ++i) if (c[i] != 0) a.add (juce::String (i) + ":" + juce::String ((int) c[i]));
    if (a.isEmpty()) n.removeProperty (kPropPatKeys, nullptr); else put (n, kPropPatKeys, a.joinIntoString (","));
}
inline void setFollow (juce::ValueTree td, bool f) { if (td.isValid()) { if (f == defaultFollow (td)) td.removeProperty (kPropFollow, nullptr); else put (td, kPropFollow, f ? 1 : 0); } }
inline void setTrackMode (juce::ValueTree td, int m) { if (! td.isValid()) return; if (m < 0) td.removeProperty (kPropMode, nullptr); else put (td, kPropMode, m == Transpose ? 1 : 0); }

// the key a scene / pattern plays (absolute) and what it is set to
inline Key sceneKey (const juce::ValueTree& prj, int sc) { return resolve (project (prj), sceneCode (prj, sc)); }
inline Key patternKey (const juce::ValueTree& prj, int sc, int pt) { const int c = patternCode (prj, sc, pt); return c != 0 ? resolve (project (prj), c) : sceneKey (prj, sc); }
} // namespace gkey
