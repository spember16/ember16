// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [voice] Project tree <-> voice parameters (UI thread only). Reads the current scene's TrackData<t> (PlaybackData,
// AmpEnvelopeData, LfoData, SliceData) plus the loaded sample (TrackInfo) into a vc::VoiceParams snapshot, and writes
// edits back into the tree with stock's value types (int32 ints, double norms that are float k/127, strings), so the
// project stays loadable by stock.
#pragma once
#include "SliceGrid.h"                                 // [song]
#include "Project.h"
#include "Voice.h"

namespace vtree
{
inline juce::ValueTree track (const ProjectInfo& p, int t)
{
    return p.tree.getChildWithName ("SceneData" + juce::String (p.scene)).getChildWithName ("TrackData" + juce::String (t));
}
inline juce::ValueTree node (const ProjectInfo& p, int t, const char* type) { return track (p, t).getChildWithName (type); }

inline int normIndex (const juce::var& v, int def) { return v.isVoid() ? def : juce::jlimit (0, 127, (int) std::lround ((double) v * 127.0)); }
inline juce::var indexNorm (int i) { return (double) (float) (juce::jlimit (0, 127, i) / 127.0f); }   // stock stores k/127 as float

inline int lfoShape (const juce::String& s)
{
    static const char* n[] = { "Sine", "Triangle", "Saw", "Square", "Pulse25", "Pulse12", "Random" };
    for (int i = 0; i < 7; ++i) if (s == n[i]) return i;
    return vc::Sine;
}
inline const char* lfoShapeName (int i)
{
    static const char* n[] = { "Sine", "Triangle", "Saw", "Square", "Pulse25", "Pulse12", "Random" };
    return n[juce::jlimit (0, 6, i)];
}

// [stockrates] LfoData speed with SYNC on: stock's entry (norm * 11), or the old EMBER16 triplet named by sp16xLfoSync
// while the speed is still stock's nearest entry to it
inline const char* const kLfoSyncProp = "sp16xLfoSync";
inline int lfoSyncOf (const juce::ValueTree& lfo)
{
    const int s = vc::lfoSyncIndex ((double) lfo.getProperty ("speed", 0.0));
    if (lfo.hasProperty (kLfoSyncProp))
        for (int i = vc::kLfoSyncStock; i < vc::kLfoSyncAll; ++i)
            if (lfo.getProperty (kLfoSyncProp).toString() == vc::lfoSyncName (i) && vc::lfoSyncNearest (i) == s) return i;
    return s;
}
inline void setLfoSyncOf (juce::ValueTree lfo, int idx)
{
    if (! lfo.isValid()) return;
    lfo.setProperty ("speed", vc::lfoSyncNorm (idx < vc::kLfoSyncStock ? idx : vc::lfoSyncNearest (idx)), nullptr);
    if (idx >= vc::kLfoSyncStock) lfo.setProperty (kLfoSyncProp, vc::lfoSyncName (idx), nullptr); else lfo.removeProperty (kLfoSyncProp, nullptr);
}

// [grain] GRAIN per track, stored as 1.63 did: extra properties on the track's LfoData node (1.63 kept them on its LFO
// binding), with stock's PlaybackData stretchMode parked at "Off" - stock ignores properties it does not know, so it
// opens such a project with TIME STRETCH OFF. [merge] 1.63's names (feat_lfodest2.py GR_PROPS): the flag "grainOn" is an
// int (bit 0 = GRAIN on, bit 1 = the six defaults were set once), the knobs grainScatter grainScan grainSize
// grainDensity grainSpray grainSpread.
inline const char* grainFlagProp() { return "grainOn"; }
inline const char* grainProp (int k)
{
    static const char* n[grn::NumKnobs] = { "grainScatter", "grainScan", "grainSize", "grainDensity", "grainSpray", "grainSpread" };
    return n[juce::jlimit (0, grn::NumKnobs - 1, k)];
}
inline int grainFlags (const ProjectInfo& p, int t) { return (int) node (p, t, "LfoData").getProperty (grainFlagProp(), 0); }
inline bool isGrain (const ProjectInfo& p, int t) { return (grainFlags (p, t) & 1) != 0; }
inline int grainKnob (const ProjectInfo& p, int t, int k)
{
    return grn::clampKnob (k, (int) node (p, t, "LfoData").getProperty (grainProp (k), grn::kDefault[k]));
}
inline void setGrainKnob (ProjectInfo& p, int t, int k, int v)
{
    auto n = track (p, t).getOrCreateChildWithName ("LfoData", nullptr);
    if (n.isValid()) n.setProperty (grainProp (k), grn::clampKnob (k, v), nullptr);
}
// GRAIN on / off. On: stock's TIME STRETCH parks at Off and the six values get 1.63's defaults the first time (bit 1).
inline void setGrain (ProjectInfo& p, int t, bool on)
{
    auto n = track (p, t).getOrCreateChildWithName ("LfoData", nullptr);
    if (! n.isValid()) return;
    int f = (int) n.getProperty (grainFlagProp(), 0);
    if (on && ! (f & 2))
    {
        for (int k = 0; k < grn::NumKnobs; ++k)
            if (! n.hasProperty (grainProp (k))) n.setProperty (grainProp (k), grn::kDefault[k], nullptr);
        f |= 2;
    }
    f = on ? (f | 1) : (f & ~1);
    n.setProperty (grainFlagProp(), f, nullptr);
    if (! on) return;
    if ((int) n.getProperty ("waveOn", 0) & 1) n.setProperty ("waveOn", (int) n.getProperty ("waveOn", 0) & ~1, nullptr);   // [wave] exclusive
    auto pb = node (p, t, "PlaybackData");
    if (pb.isValid()) pb.setProperty ("stretchMode", "Off", nullptr);
    p.tracks[t].stretch = "Off";
}

// [wave] WAVE per track, on the same LfoData node, our own names (1.63 had no WAVE): "waveOn" int (bit 0 = WAVE on,
// bit 1 = defaults set once), knobs wavePosition waveScan waveFrameSize waveMorph waveDetune waveTone. stretchMode is
// parked at "Off" like GRAIN, so stock (and 1.63) open the project as TIME STRETCH OFF. GRAIN and WAVE exclude each
// other: switching one on switches the other off (its knob values stay for later).
inline const char* waveFlagProp() { return "waveOn"; }
inline const char* waveProp (int k)
{
    static const char* n[wav::NumKnobs] = { "wavePosition", "waveScan", "waveFrameSize", "waveMorph", "waveDetune", "waveTone" };
    return n[juce::jlimit (0, wav::NumKnobs - 1, k)];
}
inline bool isWave (const ProjectInfo& p, int t) { return ((int) node (p, t, "LfoData").getProperty (waveFlagProp(), 0) & 1) != 0; }

// [scenecut] Can track t's voices keep playing when scene s takes over (ProjectService::switchScene)? A voice reads its
// sample (and the M.TMP bands / onsets) through the posted parameters, so it carries over only when that sample stays:
// the same decoded sample (prj::attachedTo keeps the snapshot's views then), the same SAMPLE / GRAIN / WAVE engine, the
// same TIME STRETCH, direction and trigger mode. The rest (volume, pan, envelope, LFO, start / length, pitch, FX ...)
// changes under the playing voice as a knob edit does. Stock 1.60 plays a scene change through (a tester's
// project, 2026-12-07); a track whose sample changes is still cut, as before (stock UNVERIFIED).
inline int engineOf (const juce::ValueTree& td)
{
    const auto l = td.getChildWithName ("LfoData");
    if ((int) l.getProperty (grainFlagProp(), 0) & 1) return 1;
    if ((int) l.getProperty (waveFlagProp(), 0) & 1) return 2;
    return 0;
}
// a = the live snapshot's track t, b = the same track as scene s reads it (prj::readSceneTracks, not adopted yet)
inline bool carriesOver (const ProjectInfo& p, int s, int t, const TrackInfo& a, const TrackInfo& b)
{
    if (a.sample == nullptr) return true;                     // no sample: no voice reads anything
    if (a.sample != b.sample || a.mode != b.mode || a.stretch != b.stretch || a.trigger != b.trigger || a.reverse != b.reverse) return false;
    if (! prj::attachedTo (a, b.sample)) return false;        // (its M.TMP bands came in since: the views change)
    const auto sc = p.tree.getChildWithName ("SceneData" + juce::String (s)).getChildWithName ("TrackData" + juce::String (t));
    return engineOf (track (p, t)) == engineOf (sc);
}
// tracks whose voices must stop when `next` (scene s, prj::readSceneTracks) takes over (bit t)
inline uint32_t cutMask (const ProjectInfo& p, int s, const TrackInfo* next)
{
    uint32_t m = 0;
    for (int t = 0; t < 16; ++t) if (! carriesOver (p, s, t, p.tracks[t], next[t])) m |= 1u << t;
    return m;
}

inline int waveKnob (const ProjectInfo& p, int t, int k)
{
    return wav::clampKnob (k, (int) node (p, t, "LfoData").getProperty (waveProp (k), wav::kDefault[k]));
}
inline void setWaveKnob (ProjectInfo& p, int t, int k, int v)
{
    auto n = track (p, t).getOrCreateChildWithName ("LfoData", nullptr);
    if (n.isValid()) n.setProperty (waveProp (k), wav::clampKnob (k, v), nullptr);
}
inline void setWave (ProjectInfo& p, int t, bool on)
{
    auto n = track (p, t).getOrCreateChildWithName ("LfoData", nullptr);
    if (! n.isValid()) return;
    int f = (int) n.getProperty (waveFlagProp(), 0);
    if (on && ! (f & 2))
    {
        for (int k = 0; k < wav::NumKnobs; ++k)
            if (! n.hasProperty (waveProp (k))) n.setProperty (waveProp (k), wav::kDefault[k], nullptr);
        f |= 2;
    }
    f = on ? (f | 1) : (f & ~1);
    n.setProperty (waveFlagProp(), f, nullptr);
    if (! on) return;
    if (isGrain (p, t)) n.setProperty (grainFlagProp(), grainFlags (p, t) & ~1, nullptr);      // exclusive
    auto pb = node (p, t, "PlaybackData");
    if (pb.isValid()) pb.setProperty ("stretchMode", "Off", nullptr);
    p.tracks[t].stretch = "Off";
}

// [scenecut] td = the track's TrackData node of any scene, tr = that track as TrackInfo (build: the live scene's; a
// scene hand-over: the coming scene's, prj::readSceneTracks)
inline vc::VoiceParams buildFrom (const juce::ValueTree& td, const TrackInfo& tr)
{
    vc::VoiceParams v;
    v.used = tr.used && tr.audio.getNumSamples() > 1;
    if (v.used)
    {
        v.L = tr.audio.raw (0); v.R = tr.audio.raw (1); v.fmt = tr.audio.fmt;        // [pcm] native storage
        v.frames = tr.audio.getNumSamples();
        v.srRatio = tr.sampleRate / vc::kRate;
        v.sampleBpm = tr.sample != nullptr ? tr.sample->fileBpm : 0.0;    // [sampling2]
        if (tr.stretch == "MT" && tr.sample != nullptr && tr.lowBand.getNumSamples() == tr.audio.getNumSamples())
        {
            v.lowL = tr.lowBand.floats (0); v.lowR = tr.lowBand.floats (1);           // [pcm] high = sample - low
            // [scenecut] the sample's own onsets (written once, when its bands come in, before anything refers to them),
            // not the TrackInfo copy: a scene change may replace the TrackInfo while a voice plays
            v.hits = &tr.sample->hits;
        }
    }
    // typed snapshot fields (HOME edits these; the tree is updated by the page that changes them)
    v.start = tr.start; v.length = tr.length; v.loopStart = tr.loopStart;
    v.loop = tr.loop; v.reverse = tr.reverse; v.pitchCent = tr.pitchCent;
    v.stretch = tr.stretch == "Resample" ? vc::Stretch::Resample : tr.stretch == "MT" ? vc::Stretch::MT : vc::Stretch::Off;
    if (v.sampleBpm < 0.0) v.stretch = vc::Stretch::Off;                // [sampling2] stock: a sidecar with no tempo = OFF
    v.volume = tr.volume; v.pan = tr.pan; v.choke = tr.choke; v.gate = tr.trigger == "Gate";
    v.velocityEffective = tr.velocityEffective;

    const auto amp = td.getChildWithName ("AmpEnvelopeData");
    v.attack = normIndex (amp.getProperty ("attackNorm"), 0);
    v.hold = normIndex (amp.getProperty ("holdNorm"), 127);
    v.release = normIndex (amp.getProperty ("releaseNorm"), 0);
    v.velocity = juce::jlimit (0, 127, (int) amp.getProperty ("volumeIndex", 127));
    v.ampSync = (bool) amp.getProperty ("bSync", false);
    v.attackCurve = amp.getProperty ("attackCurveType", "Linear").toString() == "Curve";
    v.releaseCurve = amp.getProperty ("releaseCurveType", "Linear").toString() == "Curve";
    v.ampBypass = (bool) amp.getProperty ("bBypass", false);

    const auto lfo = td.getChildWithName ("LfoData");
    v.lfoShape = lfoShape (lfo.getProperty ("type", "Sine").toString());
    v.lfoSync = (bool) lfo.getProperty ("sync", false);
    v.lfoSpeed = v.lfoSync ? lfoSyncOf (lfo)                                                 // [stockrates]
                           : normIndex (lfo.getProperty ("speed"), 21);
    v.lfoDepth = juce::jlimit (-64, 127, (int) lfo.getProperty ("depth", 63));
    v.lfoPhase = juce::jlimit (0, 99, (int) lfo.getProperty ("phaseOffset", 0));   // [lfofix] stock 0..99 (Voice.h Lfo::reset)
    v.lfoDest = (int) lfo.getProperty ("destination", 0);
    v.lfoRetrigger = lfo.getProperty ("triggerMode", "Trigger").toString() != "Free";
    v.lfoTrigHalf = lfo.getProperty ("triggerOn", "Full").toString() == "FullAndHalf";
    v.lfoBypass = (bool) lfo.getProperty ("bypass", false);
    v.lfoSeed = (uint32_t) (int) lfo.getProperty ("randStartNum", 0);
    // [mod] our 1.63 extras, extra LfoData properties (stock ignores unknown properties; absent = 1.63's defaults).
    // Names as 1.63 saves them (mastress.prj: destination2 depth2 envDestination envDepth atDestination atDepth;
    // ampDecay / ampSustain / envDecay from the 1.63 guide's builder notes, UNVERIFIED in a saved file).
    v.mod.dest2 = (int) lfo.getProperty ("destination2", 0);
    v.mod.depth2 = juce::jlimit (-64, 63, (int) lfo.getProperty ("depth2", 0));
    v.mod.envDest = (int) lfo.getProperty ("envDestination", 0);
    v.mod.envDepth = juce::jlimit (-64, 63, (int) lfo.getProperty ("envDepth", 0));
    v.mod.atOn = (int) lfo.getProperty ("atDestination", 0) != 0;            // 1.62 AT DEST index / 1.63 ON = non-zero
    v.mod.atPoly = (int) lfo.getProperty ("atDepth", 0) == 1;               // 1.63 AT MODE: 1 = POLY
    v.mod.decay = mod::clamp127 ((int) lfo.getProperty ("ampDecay", 0));
    v.mod.sustain = mod::clamp127 ((int) lfo.getProperty ("ampSustain", 0));
    v.mod.envDecay = mod::clamp127 ((int) lfo.getProperty ("envDecay", 64));
    v.mod.mx = mod::mx::fromText (lfo.getProperty ("sp16appMod").toString().toRawUTF8());   // [modmatrix] (absent: empty)
    (void) mod::decayTable();                                                // built here (UI thread), not on audio

    const auto sl = td.getChildWithName ("SliceData");
    v.slices = juce::jlimit (1, 64, (int) sl.getProperty ("nGrids", 1));   // equal grids; custom "grids" array not read yet
    if (const auto* ga = sl.getProperty ("grids").getArray(); ga != nullptr && ga->size() > 1)   // [song]
    {   // SET SLICE by hand (SliceGrid.h): absolute bounds, clamped to the file
        const juce::int64 fr = (juce::int64) tr.audio.getNumSamples();
        const auto b = slices::read (sl, fr);
        v.sliceManual = 1; v.slices = juce::jlimit (1, 64, (int) b.size() - 1);
        for (int k = 0; k <= v.slices; ++k) v.sliceAt[k] = (int32_t) b[(size_t) k];
    }

    const int eng = engineOf (td);                                             // [scenecut] (isGrain / isWave)
    if (eng == 1)                                                              // [grain]
    {
        v.engine = vc::EngineGrain;
        v.stretch = vc::Stretch::Off;
        for (int k = 0; k < grn::NumKnobs; ++k) v.grain[k] = grn::clampKnob (k, (int) lfo.getProperty (grainProp (k), grn::kDefault[k]));
    }
    else if (eng == 2)                                                         // [wave] (the table: Engine::trackChanged)
    {
        v.engine = vc::EngineWave;
        v.stretch = vc::Stretch::Off;
        for (int k = 0; k < wav::NumKnobs; ++k) v.waveKnob[k] = wav::clampKnob (k, (int) lfo.getProperty (waveProp (k), wav::kDefault[k]));
    }
    return v;
}
inline vc::VoiceParams build (const ProjectInfo& p, int t) { return buildFrom (track (p, t), p.tracks[t]); }

// edit helpers: write the tree node property (stock types) and keep TrackInfo in step
inline void set (ProjectInfo& p, int t, const char* type, const char* prop, const juce::var& value)
{
    auto n = node (p, t, type);
    if (n.isValid()) n.setProperty (prop, value, nullptr);
}
inline void setTrack (ProjectInfo& p, int t, const char* prop, const juce::var& value)
{
    auto n = track (p, t);
    if (n.isValid()) n.setProperty (prop, value, nullptr);
}
}
