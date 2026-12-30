// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [integrate] STOCK RE-SAVE SAFETY (user 2026-11-26: option B; OPTIMIZATION_NOTES "STOCK RE-SAVE SAFETY").
// Stock 1.60 opens our projects, but its own SAVE writes only what it knows: every unknown property and node is
// dropped (banks B-D, FX3, LFO extras, follow rules, master key, guide bindings, ...) and projectFilePath is rewritten;
// everything it knows is written back unchanged (emulator 2026-11-26, scratchpad songx ours_saved.prj ->
// stock_resaved.prj: the ONLY differences are dropped unknowns + projectFilePath).
// So every save of ours also writes "<name>.prj.sp16x" next to the project (same container + temp / verify / rename as
// the project, in the same background job) holding ONLY our extras + a fingerprint of the stock part:
//   Sp16xSidecar (v 1, sceneIndex, patternIndex)
//     Fp: one child U (n = unit, h = hash) per unit: "" (project-level stock props / nodes), "SceneDataN" (scene props,
//         MasterFx, SendFx, RoutingData), "SceneDataN/TrackDataM", "SceneDataN/PatternDataK" - bank A only (disk form)
//     Ex: P (p = node path, k = property, v = value) / N (p = parent path, at = index, + the node itself as child)
// "Extra" = anything outside the stock schema below (built from stock-saved projects: private/proj Demo 01-05,
// zz_*_stock, zz_stock_createnew_blank_bar and the re-saved file). A stock property missing from the table only
// costs a sidecar entry: a restore never overwrites what the file has.
// On open (prj::load, disk form, before banks::fromDisk): if the file carries NO extras and a sidecar exists:
//   - fewer than half of the sidecar's OWN units (those not as CREATE NEW makes them: blank scenes / tracks / patterns
//     match in any two projects) match -> not this project (a different one saved under the same name): nothing
//     restored, logged;
//   - every unit matches -> everything restored;
//   - else (bank A edited on stock) -> stock's data wins: project-level extras (banks B-D, master key, arrangement /
//     project extras) are restored; a scene / track / pattern extra only when that unit is unchanged; sp16xSceneIndex /
//     sp16xPatternIndex only when stock's sceneIndex / patternIndex are still the saved ones. Dropped ones are logged.
//   The master key property comes back without being re-applied to the tracks (the tracks keep the values the file
//   has; the next key change applies it again).
// Save: a project with no extras writes no sidecar and deletes a stale one. SAVE AS = the same for the new file. CREATE
// NEW = no extras, a stale sidecar of that name is deleted. DELETE removes it. A .scn export carries our extras inline
// (no sidecar; stock's own import drops them). Any thread (works on its own trees).
#pragma once
#include <JuceHeader.h>
#include "BlankProject.h"
#include <climits>
#include <map>
#include <set>
#include <vector>

namespace resave
{
inline juce::File sidecarOf (const juce::File& prj) { return juce::File (prj.getFullPathName() + ".sp16x"); }
// [sharedstd] another SP-16 app (DriftOS) writes its own "<name>.prj.sp16x" in another format: a side file that is not
// ours (or that we cannot read) is never overwritten or deleted; our extras then travel inline only (shared standard 2.3)
inline bool isOurs (const juce::ValueTree& sc) { return sc.hasType ("Sp16xSidecar"); }

// ---- the stock 1.60 schema (type with trailing digits -> "N"; children by the same names) ----
struct Schema
{
    std::map<juce::String, std::set<juce::String>> props, kids;
    Schema()
    {
        static const char* t[][3] = {
            { "AmpEnvelopeData", "attackCurveType attackIndex attackNorm bBypass bRetriggerMode bSync bVelocityEffective holdIndex holdNorm releaseCurveType releaseIndex releaseNorm volumeIndex", "" },
            { "ArrangementDataN", "Sections length", "" },
            { "Input", "bUseClock bUseNoteCC bUseSongPosition bUseStartStop channelNo", "" },
            { "InsertFxN", "bBypass bSync bType1 bType2 effectType params", "" },
            { "ItemN", "bottomValue target topValue", "" },
            { "LfoData", "bypass depth destination phaseOffset randStartNum speed sync triggerMode triggerOn type", "" },
            { "MasterFx", "bBypass bSync bType1 bType2 effectType params", "" },
            { "MidiCc1Data", "MidiBypassFlg afterTouchActive afterTouchValue param3Active param3CcNo param3Value param4Active param4CcNo param4Value param5Active param5CcNo param5Value param6Active param6CcNo param6Value pitchBendActive pitchBendValue", "" },
            { "MidiCc2Data", "MidiBypassFlg param1Active param1CcNo param1Value param2Active param2CcNo param2Value param3Active param3CcNo param3Value param4Active param4CcNo param4Value param5Active param5CcNo param5Value param6Active param6CcNo param6Value", "" },
            { "MidiModeData", "midimode", "" },
            { "MidiNoteData", "length note1 note2 note3 note4 velocity", "" },
            { "MidiOtherData", "banksellsb bankselmsb programchange", "" },
            { "MidiSettingData", "", "Input Output" },
            { "MidiTrackData", "", "MidiCc1Data MidiCc2Data MidiModeData MidiNoteData MidiOtherData" },
            { "Output", "bUseClock bUseNoteCC bUseSongPosition bUseStartStop channelNo", "" },
            { "PatternDataN", "Length TrackMutes TrackSolos Steps", "" },
            { "PitchSetting", "bottomCent topCent", "" },
            { "PlaybackData", "audioSourceUrl bBypass bLoop bReverse lengthSample loopStartSample pitchCent startSample stretchMode", "" },
            { "ProjectData", "bDaveSmithFilter bPlayArrangement bSoftLimitter daveSmithRouteMode daveSmithSendMode daveSmithSendTrack headphoneVolume masterVolume minorVersionNo monitorVolume padQuantizeUnit padSequenceStart patternIndex patternQuantizeUnit projectBpm projectFilePath sceneIndex sendTrackVolume swingRate versionNo", "ArrangementDataN MidiSettingData RibbonData SceneDataN" },
            { "RibbonData", "", "PitchSetting UserSettingN" },
            { "RoutingData", "assignMode bDaveSmithFilter daveSmithRouteMode daveSmithSendMode daveSmithSendTrack effectMode headphoneOutCh", "TrackRoutingDataN" },
            { "ScaleSetting", "keyShift scaleType windowOffset", "" },
            { "ScaleSettingMidi", "rootNote scalePosition scaleTypeMidi", "" },
            { "SceneDataN", "bpm colourIndex name", "MasterFx PatternDataN RoutingData SendFx TrackDataN" },
            { "SendData", "sendAmount sendChannel", "" },
            { "SendFx", "bBypass bSync bType1 bType2 effectType params", "" },
            { "SequencerData", "offset retriggerCount retriggerSpeed stepShiftArea transpose", "" },
            { "SliceData", "grids nGrids windowOffset", "" },
            { "TrackDataN", "chokeGroup colourIndex instrument muteSetting pan soloSetting trackMode triggerMode volume", "AmpEnvelopeData InsertFxN LfoData MidiTrackData PlaybackData ScaleSetting ScaleSettingMidi SendData SequencerData SliceData" },
            { "TrackRoutingDataN", "assignableOutCh", "" },
            { "UserSettingN", "", "ItemN" },
        };
        for (auto& r : t)
        {
            auto& p = props[r[0]]; for (auto& s : juce::StringArray::fromTokens (r[1], " ", "")) p.insert (s);
            auto& k = kids[r[0]]; for (auto& s : juce::StringArray::fromTokens (r[2], " ", "")) k.insert (s);
        }
    }
    // "TrackData12" -> "TrackDataN" (+ the index); stock's index limits: 16 scenes / tracks / patterns, InsertFx0..1
    static juce::String norm (const juce::String& type, int* idx = nullptr)
    {
        int e = type.length();
        while (e > 0 && juce::CharacterFunctions::isDigit (type[e - 1])) --e;
        if (idx != nullptr) *idx = e < type.length() ? type.substring (e).getIntValue() : -1;
        return e < type.length() ? type.substring (0, e) + "N" : type;
    }
    bool knownKid (const juce::String& parentNorm, const juce::String& type) const
    {
        int i = -1;
        const auto n = norm (type, &i);
        auto it = kids.find (parentNorm);
        if (it == kids.end() || it->second.count (n) == 0) return false;
        if (n == "InsertFxN") return i >= 0 && i <= 1;
        if (n == "SceneDataN" || n == "TrackDataN" || n == "PatternDataN" || n == "TrackRoutingDataN") return i >= 0 && i <= 15;
        return true;
    }
    bool knownProp (const juce::String& typeNorm, const juce::Identifier& p) const
    {
        auto it = props.find (typeNorm);
        return it != props.end() && it->second.count (p.toString()) != 0;
    }
    static const Schema& get() { static const Schema s; return s; }
};

// ---- hashing (FNV-1a 64 over a canonical stream of the stock part) ----
struct Hash
{
    uint64_t h = 1469598103934665603ull;
    void add (const void* d, size_t n) { auto* b = (const uint8_t*) d; for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; } }
    void add (const juce::String& s) { add (s.toRawUTF8(), s.getNumBytesAsUTF8() + 1); }
    void add (const juce::var& v) { juce::MemoryOutputStream o; v.writeToStream (o); add (o.getData(), o.getDataSize()); }
};

inline void hashStock (const juce::ValueTree& n, const juce::String& typeNorm, Hash& h, bool rootProps)
{
    const auto& sc = Schema::get();
    h.add (n.getType().toString());
    for (int i = 0; i < n.getNumProperties(); ++i)
    {
        const auto id = n.getPropertyName (i);
        if (! sc.knownProp (typeNorm, id)) continue;
        if (rootProps && (id.toString() == "projectFilePath" || id.toString() == "sceneIndex" || id.toString() == "patternIndex")) continue;
        h.add (id.toString()); h.add (n.getProperty (id));
    }
    for (auto c : n)
        if (sc.knownKid (typeNorm, c.getType().toString()))
            hashStock (c, Schema::norm (c.getType().toString()), h, false);
}

// the unit hashes of a disk-form project tree (bank A only: the stock part)
inline std::map<juce::String, uint64_t> units (const juce::ValueTree& root)
{
    const auto& sc = Schema::get();
    std::map<juce::String, uint64_t> u;
    Hash top; hashStock (juce::ValueTree (root.getType()), "ProjectData", top, true);   // the name only
    for (int i = 0; i < root.getNumProperties(); ++i)
    {
        const auto id = root.getPropertyName (i);
        const auto s = id.toString();
        if (sc.knownProp ("ProjectData", id) && s != "projectFilePath" && s != "sceneIndex" && s != "patternIndex") { top.add (s); top.add (root.getProperty (id)); }
    }
    for (auto c : root)
    {
        const auto type = c.getType().toString();
        if (! sc.knownKid ("ProjectData", type)) continue;
        if (Schema::norm (type) == "ArrangementDataN") { Hash ah; hashStock (c, "ArrangementDataN", ah, false); u[type] = ah.h; continue; }   // sp16xBanks is per section
        if (Schema::norm (type) != "SceneDataN") { hashStock (c, Schema::norm (type), top, false); continue; }
        Hash sh; sh.add (type);
        for (int i = 0; i < c.getNumProperties(); ++i)
            if (const auto id = c.getPropertyName (i); sc.knownProp ("SceneDataN", id)) { sh.add (id.toString()); sh.add (c.getProperty (id)); }
        for (auto k : c)
        {
            const auto kt = k.getType().toString();
            if (! sc.knownKid ("SceneDataN", kt)) continue;
            const auto kn = Schema::norm (kt);
            if (kn == "TrackDataN" || kn == "PatternDataN") { Hash kh; hashStock (k, kn, kh, false); u[type + "/" + kt] = kh.h; }
            else hashStock (k, kn, sh, false);
        }
        u[type] = sh.h;
    }
    u[""] = top.h;
    return u;
}

// the unit an extra at `path` belongs to ("" = project level)
inline juce::String unitOf (const juce::String& path)
{
    auto parts = juce::StringArray::fromTokens (path, "/", "");
    if (! parts.isEmpty() && Schema::norm (parts[0]) == "ArrangementDataN") return parts[0];      // its sections' banks
    if (parts.isEmpty() || Schema::norm (parts[0]) != "SceneDataN" || ! Schema::get().knownKid ("ProjectData", parts[0])) return {};
    if (parts.size() >= 2 && (Schema::norm (parts[1]) == "TrackDataN" || Schema::norm (parts[1]) == "PatternDataN")
        && Schema::get().knownKid ("SceneDataN", parts[1])) return parts[0] + "/" + parts[1];
    return parts[0];
}

// our extras of a disk-form tree (P / N children, see the top); `limit` stops early (hasExtras)
inline void collect (const juce::ValueTree& n, const juce::String& typeNorm, const juce::String& path, juce::ValueTree& ex, int limit)
{
    const auto& sc = Schema::get();
    for (int i = 0; i < n.getNumProperties() && ex.getNumChildren() < limit; ++i)
    {
        const auto id = n.getPropertyName (i);
        if (sc.knownProp (typeNorm, id)) continue;
        juce::ValueTree p ("P"); p.setProperty ("p", path, nullptr); p.setProperty ("k", id.toString(), nullptr); p.setProperty ("v", n.getProperty (id), nullptr);
        ex.appendChild (p, nullptr);
    }
    for (int i = 0; i < n.getNumChildren() && ex.getNumChildren() < limit; ++i)
    {
        auto c = n.getChild (i);
        const auto type = c.getType().toString();
        if (! sc.knownKid (typeNorm, type))
        {
            juce::ValueTree x ("N"); x.setProperty ("p", path, nullptr); x.setProperty ("at", i, nullptr);
            x.appendChild (c.createCopy(), nullptr);
            ex.appendChild (x, nullptr);
            continue;
        }
        collect (c, Schema::norm (type), path.isEmpty() ? type : path + "/" + type, ex, limit);
    }
}
inline bool hasExtras (const juce::ValueTree& root)
{
    juce::ValueTree ex ("Ex");
    collect (root, "ProjectData", {}, ex, 1);
    return ex.getNumChildren() > 0;
}

// the sidecar of a disk-form tree; invalid = the project has no extras (no sidecar)
inline juce::ValueTree build (const juce::ValueTree& root)
{
    juce::ValueTree ex ("Ex");
    collect (root, "ProjectData", {}, ex, INT_MAX);
    if (ex.getNumChildren() == 0) return {};
    juce::ValueTree sc ("Sp16xSidecar");
    sc.setProperty ("v", 1, nullptr);
    sc.setProperty ("sceneIndex", root.getProperty ("sceneIndex", 0), nullptr);
    sc.setProperty ("patternIndex", root.getProperty ("patternIndex", 0), nullptr);
    juce::ValueTree fp ("Fp");
    for (auto& kv : units (root))
    {
        juce::ValueTree u ("U"); u.setProperty ("n", kv.first, nullptr); u.setProperty ("h", juce::String::toHexString ((juce::int64) kv.second), nullptr);
        fp.appendChild (u, nullptr);
    }
    sc.appendChild (fp, nullptr);
    sc.appendChild (ex, nullptr);
    return sc;
}

inline juce::ValueTree nodeAt (juce::ValueTree root, const juce::String& path)
{
    auto n = root;
    for (auto& part : juce::StringArray::fromTokens (path, "/", "")) { n = n.getChildWithName (part); if (! n.isValid()) break; }
    return n;
}

struct Result { bool restored = false; int put = 0, dropped = 0, matched = 0, unitsN = 0; juce::String why; };

// put a sidecar's extras back into a disk-form tree that carries none (rules at the top). Only adds what is missing.
inline Result restore (juce::ValueTree root, const juce::ValueTree& sc)
{
    Result r;
    if (! sc.hasType ("Sp16xSidecar") || (int) sc.getProperty ("v", 0) != 1) { r.why = "not a sidecar"; return r; }
    if (hasExtras (root)) { r.why = "the project carries its own extras"; return r; }
    const auto now = units (root);
    // units still as CREATE NEW makes them (blank scenes / tracks / patterns) match in ANY two projects: the "same
    // project" test counts only the saved project's own (non-blank) units; a wholly blank project needs every unit
    static const auto blankUnits = units (blank::project ({}));
    std::set<juce::String> same;
    int own = 0, ownSame = 0;
    for (auto u : sc.getChildWithName ("Fp"))
    {
        ++r.unitsN;
        const auto name = u.getProperty ("n").toString(), h = u.getProperty ("h").toString();
        auto b = blankUnits.find (name);
        const bool blankUnit = name.isEmpty() || name.startsWith ("ArrangementData")   // project-level: defaults alike in most projects
                               || (b != blankUnits.end() && juce::String::toHexString ((juce::int64) b->second) == h);
        if (! blankUnit) ++own;
        auto it = now.find (name);
        if (it != now.end() && juce::String::toHexString ((juce::int64) it->second) == h)
        {
            same.insert (it->first); ++r.matched;
            if (! blankUnit) ++ownSame;
        }
    }
    const bool sameProject = own > 0 ? ownSame * 2 >= own && ownSame > 0 : r.matched == r.unitsN;
    if (r.unitsN == 0 || ! sameProject)
    {
        r.why = "fingerprint: " + juce::String (ownSame) + " of " + juce::String (own) + " own units match (another project?)";
        return r;
    }
    const bool posSame = root.getProperty ("sceneIndex", 0) == sc.getProperty ("sceneIndex") && root.getProperty ("patternIndex", 0) == sc.getProperty ("patternIndex");
    juce::StringArray droppedUnits;
    for (auto e : sc.getChildWithName ("Ex"))
    {
        const auto path = e.getProperty ("p").toString();
        const auto unit = unitOf (path);
        bool ok = unit.isEmpty() || same.count (unit) != 0;
        if (e.hasType ("N") && e.getNumChildren() == 1 && e.getChild (0).getType().toString().startsWith ("Sp16xPatternData"))
            ok = true;                                     // a bank B-D pattern: its own data, the scene just holds it
        if (e.hasType ("P") && path.isEmpty() && e.getProperty ("k").toString().startsWith ("sp16x") && e.getProperty ("k").toString().endsWith ("Index")) ok = ok && posSame;
        auto parent = nodeAt (root, path);
        if (! ok || ! parent.isValid()) { ++r.dropped; if (! droppedUnits.contains (unit.isEmpty() ? path : unit)) droppedUnits.add (unit.isEmpty() ? path : unit); continue; }
        if (e.hasType ("P"))
        {
            const juce::Identifier k (e.getProperty ("k").toString());
            if (! parent.hasProperty (k)) { parent.setProperty (k, e.getProperty ("v"), nullptr); ++r.put; }
        }
        else if (e.getNumChildren() == 1)
        {
            auto node = e.getChild (0).createCopy();
            if (! parent.getChildWithName (node.getType()).isValid())
            {
                parent.addChild (node, juce::jlimit (0, parent.getNumChildren(), (int) e.getProperty ("at", -1)), nullptr);
                ++r.put;
            }
        }
    }
    r.restored = r.put > 0;
    r.why = r.matched == r.unitsN ? "stock part unchanged" : "bank A edited on stock (" + juce::String (r.unitsN - r.matched) + " units changed)";
    if (r.dropped > 0) r.why << "; dropped " << r.dropped << " extras of " << droppedUnits.joinIntoString (", ");
    return r;
}
} // namespace resave
