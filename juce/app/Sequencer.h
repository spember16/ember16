// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// The step sequencer, UI side: the typed model of every scene x pattern x track step (raw stock StepData words, so
// saving writes back exactly what was read), the snapshots the engine plays (SeqCore.h), and the panel workflow:
// step keys, BAR1..4, PATTERN / SCENE / LENGTH modes, REC, SHIFT + step copy, pattern chains, step lamps and the header
// SCENE / PATTERN / BAR:BEAT:STEP. UI thread only. Every action logs a "seq:" line.
//
// playing, dim = has steps, off = empty, blinking = queued) / SceneModeStepController / LengthModeStepController
// (SHIFT + PATTERN latches LENGTH mode, a BAR key sets the length); pattern switch queued to the last step of the
// pattern (Sequencer pattern switcher). 1.63 additions carried over (user request): SHIFT + step = copy / paste a
// step, pattern chains (hold a pattern key + press another), SHIFT + pattern key keeps the chain.
#pragma once
#include "Mod163.h"                              // [mod163]
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <JuceHeader.h>
#include <memory>
#include <map>
#include <vector>
#include "SeqCore.h"
#include "Engine.h"
#include "Project.h"
#include "TrackType.h"                                 // [instpads] ttype::isPluginLike
#include "Log.h"
#include "FollowCore.h"                                 // [songx] follow actions + banks
#include "SceneOps.h"                                  // [songx] used scenes
#include "LiveQuant.h"                                 // [quantfx3] live quantize
#include "motion/Motion.h"                             // [motionrec]
#include "plugin/InstLocks.h"                          // [instlocks]
extern "C" {
#include "../../src/sp16.h"
#include "../../src/home.h"
}

class Sequencer
{
public:
    // QUANTIZE choices of the BPM/QUANTIZE popup (ProjectData padQuantizeUnit = 16:16 fraction, hits per beat).
    // OFF has no confirmed encoding: kept in the app only, never written (UNVERIFIED).
    struct Quant { const char* name; int perBeat; };
    static constexpr Quant kQuant[6] = { { "OFF", 0 }, { "1/32", 8 }, { "1/16T", 6 }, { "1/16", 4 }, { "1/8T", 3 }, { "1/8", 2 } };

    static constexpr const char* kQuantPic[6] = { "p0163_quantizeoff", "p0164_quantize32", "p0165_quantize16t",
                                                  "p0166_quantize16", "p0167_quantize8t", "p0168_quantize8" };
    enum class Mode { Steps, Pattern, Scene, Length, TrackLength };   // [polylong] + TRACK LENGTH (one track's loop)

    Sequencer (Engine& e, home_model_t& m) : engine (e), model (m) { std::memset (hasStepsCache, -1, sizeof hasStepsCache); }
    ~Sequencer() { engine.takeRetired ([] (seq::PatternSnap* p) { delete p; }); for (auto* p : freeSnaps) delete p; motionDropAll(); }   // [motionrec]

    std::function<void (int)> onSceneChange;     // [sequencer] hook: the project side loads that scene's tracks
    // [scenecut] every snapshot queued to play next passes here first: the project side attaches what changes with it
    // at its hand-over frame (ProjectService::decorate: another scene's changed samples, the scene / section BPM)
    std::function<void (seq::PatternSnap&)> decorate;
    // [ondemand] SAMPLE LOADING ON DEMAND: true = scene s can play now; false = its samples are being loaded first
    // (ProjectService::prepareScene). A scene key then keeps this scene playing and queues s once it is ready (tick).
    std::function<bool (int)> prepareScene;
    std::function<void()> prepareDrop;           // [scenekeys] a scene chosen with its key is not wanted any more
    std::function<void()> repaintHeader;
    std::function<void()> repaintPosition;   // [pbplay] only BAR:BEAT:STEP changed (else repaintHeader)
    // pad mode: SCALE = the last played scale pad's pitch / note, SLICE = the last played slice)
    std::function<void (int track, int step)> onNewStep;
    // [song] every pass that starts playing a queued pattern (scene, pattern): the arrangement player counts repeats
    // and queues the next section from here
    std::function<void (int, int)> onPassStart;
    std::function<int()> positionOffset;          // [song] steps added to the header BAR:BEAT:STEP (song position)
    // [polylong] SHIFT held now (BAR lamps show the bar groups; set by the shell). [lengthfix] the page no longer picks
    // LENGTH or TRACK LENGTH (was trackLengthContext): SHIFT + PATTERN cycles LENGTH > TRACK LENGTH > STEP everywhere
    std::function<bool()> shiftHeld;

    // ---- model ------------------------------------------------------------------------------------------------
    void load (ProjectInfo* p)
    {
        undo.armed = false;                                             // [stockgaps] an undo point never crosses projects
        project = p;
        freezeUndo.valid = false;                                            // [freeze] never into another project
        editUndo.valid = false;                                              // [push2w2]
        for (auto& sc : pats) for (auto& pt : sc) pt = Pat();
        std::memset (hasStepsCache, -1, sizeof hasStepsCache);              // [opt A5]
        ++editGen;
        shadowKey = -1; snapDirty = 0xffffu;                                 // [opt C10]
        if (p == nullptr) return;
        auto root = p->tree;
        scene = juce::jlimit (0, 63, p->scene); pattern = juce::jlimit (0, 63, p->pattern);   // [songx] banks
        swing = juce::jlimit (0, 100, (int) root.getProperty ("swingRate", 0));
        const int pq = (int) root.getProperty ("padQuantizeUnit", seq::makeFraction (4));
        quant = 3;
        for (int i = 1; i < 6; ++i) if (seq::makeFraction (kQuant[i].perBeat) == pq) quant = i;
        model.quantize_pic = kQuantPic[quant];
        int blobs = 0, onSteps = 0;
        for (auto& row : defs) for (auto& d : row) d.prob = 0;                       // [pads] not in the .prj
        openMod163 (root, p->trailer);
        for (int s = 0; s < kS; ++s) readScene (root, s, blobs, onSteps);     // [scenes] shared with reloadScene ([songx] 64)
        mutes163New = 0;
        for (int s = 0; s < kS; ++s) (void) engine.takePatternMutesDirty (s);   // [patmute] the old project's are gone
        pmSeenGen = engine.patternMutesGen();
        sceneBank = scene / 16; patBank = lastPlayBank = pattern / 16; followReset();     // [songx]
        chainLo = chainHi = chainAt = -1;
        deferredScene = -1;                                                          // [ondemand]
        if (waitScene >= 0) { waitScene = waitPattern = -1; waitLanded = false; setMode (Mode::Steps); }   // [scenekeys] another project
        loadTrackProbs();                                                            // [pads]
        logLine ("seq: loaded " + juce::String (blobs) + " patterns with steps (" + juce::String (onSteps) + " steps), scene "
                 + juce::String (scene + 1) + " pattern " + juce::String (pattern + 1) + ", swing " + juce::String (swing)
                 + ", quantize " + kQuant[quant].name);
        model.scene = scene + 1; model.pattern = pattern + 1;
        motionReload();                                                              // [motionrec] every pattern's lanes
        if (auto* old = engine.setPattern (build (scene, pattern))) delete old;
        engine.setSwing (swing);
    }

    // Write every edited pattern / track setting into the project tree (call before saving; also runs 0.5 s after
    // the last edit). Untouched patterns keep their stock bytes.
    void flushToTree()
    {
        if (project == nullptr) return;
        syncMutes();                                                               // [patmute] the engine's latest first
        auto root = project->tree;
        int n = 0;
        for (int s = 0; s < kS; ++s)                                               // [songx] banks A-D
        {
            auto sd = root.getChildWithName ("SceneData" + juce::String (s));
            if (! sd.isValid()) continue;
            if (sceneRuleDirty[s]) { sceneRuleDirty[s] = false; putRule (sd, "sp16xFollow", sceneRules[s]); ++n; }   // [songx]
            for (int k = 0; k < kS; ++k)
            {
                auto& pt = pats[s][k];
                if (! pt.dirty && ! pt.ruleDirty && ! pt.muteDirty) continue;       // [songx] follow rules too [patmute] + mutes
                if ((pt.ruleDirty || (pt.muteDirty && pt.mutes != 0)) && ! sd.getChildWithName ("PatternData" + juce::String (k)).isValid())
                {   // [songx] a rule on a pattern stock has no node for: the node gets (empty) Steps + Length as stock's
                    if (pt.words == nullptr) { pt.words = std::make_unique<seq::PatternWords>(); pt.words->clear(); }
                    pt.dirty = true;
                }
                if (pt.muteDirty)                                                   // [patmute]
                {
                    pt.muteDirty = false;
                    auto pd = sd.getChildWithName ("PatternData" + juce::String (k));
                    if (pd.isValid()) { putMutes (pd, pt.mutes); keepMod163 (root, pd, s, k, pt.mutes); ++n; }
                    if (! pt.dirty && ! pt.ruleDirty) continue;
                }
                if (pt.ruleDirty)
                {
                    pt.ruleDirty = false;
                    auto pd = sd.getChildWithName ("PatternData" + juce::String (k));
                    if (pd.isValid()) { putRule (pd, "sp16xFollow", pt.rule); putTrackRules (pd, pt); ++n; }
                    if (! pt.dirty) continue;
                }
                pt.dirty = false;
                auto pd = sd.getChildWithName ("PatternData" + juce::String (k));
                if (! pd.isValid())
                {   // stock writes PatternData only for patterns it has; a new one gets Steps + Length
                    // (TrackMutes / TrackSolos left out: UNVERIFIED whether stock needs them)
                    pd = juce::ValueTree ("PatternData" + juce::String (k));
                    int at = 0;                                  // after the last PatternData child, as stock orders them
                    for (int c = 0; c < sd.getNumChildren(); ++c) if (sd.getChild (c).getType().toString().startsWith ("PatternData")) at = c + 1;
                    sd.addChild (pd, at, nullptr);
                }
                if (pt.words != nullptr)
                {
                    juce::MemoryOutputStream mo;
                    {
                        juce::GZIPCompressorOutputStream z (mo);           // level 6, zlib header: stock's bytes (Mac test)
                        if (! echoLocks (pt)) z.write (pt.words->w, sizeof pt.words->w);
                        else
                        {   // [echotimes] added DELAY TIME locks: stock's nearest entry in the words, ours in sp16xTimeLocks
                            auto c = std::make_unique<seq::PatternWords> (*pt.words);
                            for (int t = 0; t < 16; ++t) for (int st = 0; st < seq::kStockSteps; ++st) echoLocksOut (c->step (t, st));
                            z.write (c->w, sizeof c->w);
                        }
                    }
                    pd.setProperty ("Steps", mo.getMemoryBlock(), nullptr);
                }
                pd.setProperty ("Length", juce::jmin (pt.length, seq::kStockSteps), nullptr);   // [polylong] stock: bars 1-4
                putLong (pd, pt);                                                        // [polylong]
                putRule (pd, "sp16xFollow", pt.rule); putTrackRules (pd, pt);           // [songx]
                putMutes (pd, pt.mutes);                                                 // [patmute]
                keepMod163 (root, pd, s, k, pt.mutes);
                ++n;
            }
            for (int t = 0; t < 16; ++t)
            {
                if (! defsDirty[s][t]) continue;
                defsDirty[s][t] = false;
                auto q = sd.getChildWithName ("TrackData" + juce::String (t)).getChildWithName ("SequencerData");
                if (! q.isValid()) continue;
                const auto& d = defs[s][t];
                q.setProperty ("retriggerCount", d.retrigCount, nullptr);
                q.setProperty ("retriggerSpeed", d.retrigSpeed, nullptr);
                q.setProperty ("offset", d.offset, nullptr);
                q.setProperty ("stepShiftArea", shiftArea[s][t], nullptr);
                ++n;
            }
        }
        // only what the user changed (an unknown stock value stays as it was)
        if (swingDirty) { swingDirty = false; root.setProperty ("swingRate", swing, nullptr); ++n; }
        if (quantDirty)
        {
            quantDirty = false;
            if (kQuant[quant].perBeat > 0) { root.setProperty ("padQuantizeUnit", seq::makeFraction (kQuant[quant].perBeat), nullptr); ++n; }
        }
        if (posDirty)
        {
            posDirty = false;
            root.setProperty ("sceneIndex", scene, nullptr);
            root.setProperty ("patternIndex", pattern, nullptr);
            ++n;
        }
        if (probDirty) { probDirty = false; saveTrackProbs(); }                     // [pads] our sidecar, not the .prj
        if (n > 0) logLine ("seq: wrote " + juce::String (n) + " changes into the project tree");
        flushAt = 0.0;
    }

    // ---- state the pages read / change -----------------------------------------------------------------------
    int currentScene() const { return scene; }
    int currentPattern() const { return pattern; }
    int patternLength() const { return pats[scene][pattern].length; }
    int patternLengthOf (int s, int k) const { return pats[s & 63][k & 63].length; }        // [song]
    bool patternHasSteps (int s, int k) const { return hasSteps (s & 63, k & 63); }          // [song] SCENE MANAGER
    // [song] SCENE MANAGER pattern PASTE: the source pattern's steps + length into the target (stock: COPY marks the
    // pattern, PASTE into the focused one; UNVERIFIED whether stock also copies TrackMutes / TrackSolos)
    // [instlocks] INSTRUMENT step locks live on the track's node (plugin/InstLocks.h): they go where their steps go
    std::function<void (int)> instLocksChanged;                              // track of the scene shown (Shell: the rack's table)
    void instSaid (int s, int t) { if (s == scene && instLocksChanged) instLocksChanged (t); }
    void instClear (int s, int k, int t, int a, int n)                      // t -1 = all tracks
    {
        if (project == nullptr) return;
        for (int i = t < 0 ? 0 : t; i < (t < 0 ? 16 : t + 1); ++i) if (instlocks::clear (instlocks::track (project->tree, s, i), k, a, n)) instSaid (s, i);
    }
    void instCopy (int ss, int sk, int st, int a, int n, int ds, int dk, int dt, int da)   // st -1 = all; dt -1 = the same tracks
    {
        if (project == nullptr) return;
        for (int i = st < 0 ? 0 : st; i < (st < 0 ? 16 : st + 1); ++i)
        {
            const int to = st < 0 || dt < 0 ? i : dt;
            const auto f = instlocks::track (project->tree, ss, i); auto d = instlocks::track (project->tree, ds, to);
            // another instrument there: its parameters are others, so the locks stay behind
            const auto what = instlocks::engine (f) == instlocks::engine (d) ? instlocks::take (f, sk, a, n) : juce::StringArray();
            if (instlocks::put (d, what, dk, da, n)) instSaid (ds, to);
        }
    }
    void copyPattern (int ss, int sk, int ds, int dk)
    {
        ss &= 63; sk &= 63; ds &= 63; dk &= 63;                 // [songx] banks
        if (ss == ds && sk == dk) return;
        if (undo.scene == ds && undo.pattern == dk) undo.armed = false;        // [stockgaps] the pattern was replaced
        syncMutes();                                                           // [patmute]
        auto& src = pats[ss][sk];
        auto& dst = pats[ds][dk];
        dst.mutes = src.mutes; dst.muteDirty = true; engine.setPatternMutes (ds * 64 + dk, dst.mutes);   // [patmute] the snapshot goes along
        if (dst.words == nullptr) dst.words = std::make_unique<seq::PatternWords>();
        if (src.words != nullptr) *dst.words = *src.words; else dst.words->clear();
        if (src.ext != nullptr) dst.ext = std::make_unique<seq::ExtWords> (*src.ext); else dst.ext.reset();   // [polylong]
        dst.copyMeter (src);
        dst.lmodes = src.lmodes;                                               // [locks]
        dst.mfxOff = src.mfxOff;                                               // [freeze]
        dst.mlocks = src.mlocks;                                               // [midimixer]
        dst.motion = src.motion; motionMark (ds, dk);                          // [motionrec]
        instCopy (ss, sk, -1, 0, seq::kMaxSteps, ds, dk, -1, 0);               // [instlocks]
        dst.length = src.length; dst.dirty = true;
        dst.rule = src.rule; dst.ruleDirty = true;                             // [songx] the follow actions go along
        if (src.trules != nullptr) { dst.trules.reset (new follow::Rule[16]); std::copy (src.trules.get(), src.trules.get() + 16, dst.trules.get()); }
        else dst.trules.reset();
        hasStepsCache[ds][dk] = -1; ++editGen; snapDirty = 0xffffu;
        logLine ("seq: pattern " + juce::String (ss + 1) + "-" + juce::String (sk + 1) + " pasted to " + juce::String (ds + 1) + "-" + juce::String (dk + 1));
        changed();
    }
    // [scenes] SCENE MANAGER edits (stock SceneEditor copyAndPaste / reset of Scene, Pattern, Track and Sequence
    // parameters; what each touches = stock's own saves, docs/TOUCH_AUDIT.md [scenes]). UI thread; the caller has flushed the tree
    // (flushToTree) before any tree-level copy and calls reloadScene after it.
    void reloadScene (int s)                                    // re-read scene s (steps, lengths, track defaults)
    {
        if (project == nullptr || s < 0 || s >= kS) return;                 // [songx] banks
        if (undo.scene == s) undo.armed = false;                             // [stockgaps] SCENE MANAGER edits
        int blobs = 0, onSteps = 0;
        readScene (project->tree, s, blobs, onSteps);
        for (int k = 0; k < kS; ++k) motionMark (s, k);                     // [motionrec]
        for (int k = 0; k < kS; ++k) { pats[s][k].dirty = pats[s][k].ruleDirty = pats[s][k].muteDirty = false; hasStepsCache[s][k] = -1; }
        sceneRuleDirty[s] = false;
        for (int t = 0; t < 16; ++t) defsDirty[s][t] = false;
        sceneEdited (s);
    }
    void copyTrackProbs (int ss, int st, int ds, int dt) { defs[ds & 63][dt & 15].prob = defs[ss & 63][st & 15].prob; probDirty = true; }
    void clearTrackProb (int s, int t) { if (defs[s & 63][t & 15].prob != 0) { defs[s & 63][t & 15].prob = 0; probDirty = true; } }
    // pattern DELETE: every step off, length back to 16 (UNVERIFIED: stock may keep the length)
    void clearPattern (int s, int k)
    {
        s &= 63; k &= 63;                                      // [songx] banks
        if (undo.scene == s && undo.pattern == k) undo.armed = false;   // [stockgaps]
        auto& pt = pats[s][k];
        if (pt.words == nullptr) pt.words = std::make_unique<seq::PatternWords>();
        for (int i = 0; i < seq::kTracks * seq::kStockSteps; ++i) stepReset (pt.words->w + i * seq::kWords);
        pt.ext.reset(); pt.meterClear();                       // [polylong] bars 5-16 and the track meters go too
        pt.lmodes.clear();                                     // [locks]
        pt.mfxOff = 0;                                         // [freeze]
        pt.mlocks.clear();                                     // [midimixer]
        pt.motion.clear(); motionMark (s, k);                  // [motionrec]
        instClear (s, k, -1, 0, seq::kMaxSteps);               // [instlocks]
        syncMutes();                                           // [patmute] DELETE: no mute snapshot (the live mutes stay)
        if (pt.mutes != 0) { pt.mutes = 0; pt.muteDirty = true; engine.setPatternMutes (s * 64 + k, 0); }
        pt.length = 16;
        if (pt.rule.on() || pt.trules != nullptr) { pt.rule = {}; pt.trules.reset(); pt.ruleDirty = true; }   // [songx] DELETE clears the follow actions
        patternEdited (s, k);
        sceneEdited (s);
        logLine ("seq: pattern " + juce::String (s + 1) + "-" + juce::String (k + 1) + " cleared");
    }
    // Steps [bar * 16, (bar + bars) * 16) of track st (-1 = all 16) of (ss, sk) onto (ds, dk) from dbar, track dt
    // (-1 = the same tracks). Stock (saved .prj): a step that lands on another track carries that track in word 0;
    // the steps off in the source come out off. src / dst may overlap (copied through a buffer).
    void copySteps (int ss, int sk, int st, int bar, int bars, int ds, int dk, int dt, int dbar)
    {
        ss &= 63; sk &= 63; ds &= 63; dk &= 63;                 // [songx] banks
        // [polylong] bars 1..16 (steps beyond what the source stores are empty)
        const int n = juce::jmin (bars * 16, seq::kMaxSteps - bar * 16, seq::kMaxSteps - dbar * 16);
        if (n <= 0) return;
        const int t0 = st < 0 ? 0 : st, nt = st < 0 ? 16 : 1;
        std::vector<int32_t> buf ((size_t) (nt * n * seq::kWords));
        const auto& sp = pats[ss][sk];
        for (int i = 0; i < nt; ++i)
            for (int j = 0; j < n; ++j)
            {
                int32_t* d = &buf[(size_t) ((i * n + j) * seq::kWords)];
                if (const int32_t* f = sp.r (t0 + i, bar * 16 + j)) std::memcpy (d, f, sizeof (int32_t) * seq::kWords); else seq::stepInit (d);
            }
        std::vector<uint32_t> mbuf;                                             // [locks] the source steps' lock modes
        for (const auto e : sp.lmodes)
        {
            const int et = seq::lockModeEntryTrack (e), es = seq::lockModeEntryStep (e) - bar * 16;
            if (et >= t0 && et < t0 + nt && es >= 0 && es < n) mbuf.push_back (e);
        }
        std::vector<uint32_t> xbuf;                                             // [midimixer] the source steps' MIXER locks
        for (const auto e : sp.mlocks)
        {
            const int et = seq::lockModeEntryTrack (e >> 6), es = seq::lockModeEntryStep (e >> 6) - bar * 16;
            if (et >= t0 && et < t0 + nt && es >= 0 && es < n) xbuf.push_back (e);
        }
        auto& pd = pats[ds][dk];
        if (pd.words == nullptr) { pd.words = std::make_unique<seq::PatternWords>(); pd.words->clear(); }
        for (int i = 0; i < nt; ++i)
            for (int j = 0; j < n; ++j) pd.clearStepModes (st < 0 ? i : (dt < 0 ? t0 : dt), dbar * 16 + j);
        for (const auto e : mbuf)
        {
            const int i = seq::lockModeEntryTrack (e) - t0;
            pd.setLockMode (st < 0 ? i : (dt < 0 ? t0 : dt), seq::lockModeEntryStep (e) - bar * 16 + dbar * 16, seq::lockModeEntryWord (e), (int) (e & 3u));
        }
        for (const auto e : xbuf)                                               // [midimixer]
        {
            const int i = seq::lockModeEntryTrack (e >> 6) - t0;
            pd.setMixLock (st < 0 ? i : (dt < 0 ? t0 : dt), seq::lockModeEntryStep (e >> 6) - bar * 16 + dbar * 16, seq::lockModeEntryWord (e >> 6), (int) (e & 0x7fu), (e >> 7 & 1u) != 0);
        }
        {   // [motionrec] the motion points of those steps go along (the target range is replaced)
            const motion::Set src = sp.motion;
            pd.motion.copySteps (src, st, bar * 16, n, dt, dbar * 16);
            motionMark (ds, dk);
            instCopy (ss, sk, st, bar * 16, n, ds, dk, dt, dbar * 16);   // [instlocks]
        }
        for (int i = 0; i < nt; ++i)
        {
            const int to = st < 0 ? i : (dt < 0 ? t0 : dt);
            for (int j = 0; j < n; ++j)
            {
                const auto* f0 = &buf[(size_t) ((i * n + j) * seq::kWords)];
                if (! seq::stepOn (f0) && pd.r (to, dbar * 16 + j) == nullptr) continue;   // empty onto unstored: nothing to do
                auto* w = pd.w (to, dbar * 16 + j);
                const auto* f = &buf[(size_t) ((i * n + j) * seq::kWords)];
                if (seq::stepOn (f)) { std::memcpy (w, f, sizeof (int32_t) * seq::kWords); w[0] = to; }
                else stepReset (w);
            }
        }
        patternEdited (ds, dk);
        sceneEdited (ds);
    }
    void clearSteps (int s, int k, int t, int bar, int bars)    // t -1 = all tracks
    {
        s &= 63; k &= 63;                                      // [songx] banks
        auto& pt = pats[s][k];
        if (pt.words == nullptr) return;
        for (int tr = (t < 0 ? 0 : t); tr < (t < 0 ? 16 : t + 1); ++tr)
            for (int j = bar * 16; j < juce::jmin (pt.stored(), (bar + bars) * 16); ++j) { stepReset (pt.w (tr, j)); pt.clearStepModes (tr, j); }   // [polylong] [locks]
        pt.motion.clearSteps (t, bar * 16, bars * 16);         // [motionrec]
        instClear (s, k, t, bar * 16, bars * 16);              // [instlocks]
        patternEdited (s, k);
        sceneEdited (s);
    }
    // [midiimport] MIDI FILE IMPORT (midi/MidiImport.h): track t of pattern (s, k) gets exactly the steps `fill` writes
    // (its 64 steps reset first, other tracks untouched); the pattern Length grows to `minLength` (never shrinks).
    // The caller ends a batch with importDone (s).
    template <typename Fill> void importTrackSteps (int s, int k, int t, int minLength, Fill&& fill)
    {
        s &= 63; k &= 63; t &= 15;
        auto& pt = pats[s][k];
        if (pt.words == nullptr) { pt.words = std::make_unique<seq::PatternWords>(); pt.words->clear(); }
        const int want = juce::jlimit (1, seq::kMaxSteps, minLength);              // [polylong] up to 16 bars
        const int n = juce::jmax (pt.stored(), want);
        for (int j = 0; j < n; ++j) { auto* w = pt.w (t, j); stepReset (w); pt.clearStepModes (t, j); fill (j, w); }   // [locks]
        pt.length = juce::jmax (pt.length, want);
        patternEdited (s, k);
    }
    void importDone (int s) { sceneEdited (s & 63); }
    // [push2dec] Push Duplicate + Session clip (Live: a clip keeps its loop): track st's own loop / RATE / generator of
    // pattern (s, sk) onto track dt of (s, dk), as copyTrackSteps carries them. A target pattern with no steps on any other
    // track also takes the source pattern's Length (so a 4-bar clip copied into an empty slot plays its 4 bars); a used
    // one keeps its own Length. The steps themselves: copySteps.
    void copyClipMeter (int s, int sk, int st, int dk, int dt)
    {
        s &= 63; sk &= 63; dk &= 63; st &= 15; dt &= 15;
        auto& sp = pats[s][sk]; auto& dp = pats[s][dk];
        dp.tlen[dt] = sp.tlen[st]; dp.tstart[dt] = sp.tstart[st]; dp.trate[dt] = sp.trate[st];
        dp.euc[dt] = sp.euc[st]; dp.gen[dt] = sp.gen[st]; dp.seed[dt] = sp.seed[st]; dp.mov.set (dt, sp.mov[st]);
        dp.custCopy (dt, sp, st);
        bool others = false;
        for (int t = 0; t < 16 && ! others; ++t) others = t != dt && dp.anyOnTrack (t);
        const bool grow = ! others && dp.length != sp.length;
        if (grow) dp.length = sp.length;                           // no bar repeat (LENGTH's rule): the steps follow
        if (grow && s == scene && dk == pattern && page * 16 >= dp.length) page = 0;
        patternEdited (s, dk);
        sceneEdited (s);
        if (grow && repaintHeader) repaintHeader();
    }
    // TRACK view with INCLUDE SEQUENCE: track st's steps of all 16 patterns of scene ss onto track dt of scene ds
    void copyTrackSteps (int ss, int st, int ds, int dt)
    {
        for (int k = 0; k < kS; ++k)                                  // [songx] all 64 patterns
        {
            if (pats[ss & 63][k].words == nullptr && pats[ds & 63][k].words == nullptr) continue;
            auto& sp = pats[ss & 63][k]; auto& dp = pats[ds & 63][k];             // [polylong] the track's loop / rate first:
            dp.tlen[dt & 15] = sp.tlen[st & 15]; dp.tstart[dt & 15] = sp.tstart[st & 15]; dp.trate[dt & 15] = sp.trate[st & 15];
            dp.euc[dt & 15] = sp.euc[st & 15]; dp.gen[dt & 15] = sp.gen[st & 15]; dp.seed[dt & 15] = sp.seed[st & 15]; dp.mov.set (dt, sp.mov[st]);   // [euclid]
            dp.custCopy (dt & 15, sp, st & 15);                                                // [userrhythm]
            dp.mfxOff = (uint16_t) ((dp.mfxOff & ~(1u << (dt & 15))) | ((sp.mfxOff >> (st & 15) & 1u) << (dt & 15)));   // [freeze]
            copySteps (ss, k, st, 0, seq::kMaxSteps / 16, ds, k, dt, 0);      // the republish below carries it ([polylong] 16 bars)
        }
    }
    // their steps in every pattern (word 0 = the track the step now belongs to) and their track PROBABILITY
    void swapTrackSteps (int s, int a, int b)
    {
        if (s == scene && motionTrack (a) != motionTrack (b)) { const bool x = motionTrack (a); setMotionTrack (a, ! x); setMotionTrack (b, x); }   // [motionswitch]
        s &= 63; a &= 15; b &= 15;
        if (a == b) return;
        for (int k = 0; k < kS; ++k)
        {
            auto& pt = pats[s][k];
            if (pt.words == nullptr) continue;
            std::swap (pt.tlen[a], pt.tlen[b]); std::swap (pt.tstart[a], pt.tstart[b]); std::swap (pt.trate[a], pt.trate[b]);   // [polylong]
            std::swap (pt.euc[a], pt.euc[b]); std::swap (pt.gen[a], pt.gen[b]); std::swap (pt.seed[a], pt.seed[b]); pt.mov.swap (a, b);              // [euclid]
            if (pt.cust != nullptr) { auto& c = *pt.cust; std::swap (c.hits[a], c.hits[b]); std::swap (c.acc[a], c.acc[b]); std::swap (c.ghost[a], c.ghost[b]); std::swap (c.name[a], c.name[b]); }
            if (((pt.mfxOff >> a) ^ (pt.mfxOff >> b)) & 1u) pt.mfxOff ^= (uint16_t) ((1u << a) | (1u << b));                   // [freeze]
            {   // [midimixer] the MIXER locks and the lock end modes go with their steps (re-keyed, sorted again)
                auto swapT = [a, b] (std::vector<uint32_t>& v, int shift)
                {
                    for (auto& e : v)
                    {
                        const int et = seq::lockModeEntryTrack (e >> shift);
                        if (et == a || et == b) e = (e & ~((uint32_t) 15 << (8 + shift))) | (uint32_t) (et == a ? b : a) << (8 + shift);
                    }
                    std::sort (v.begin(), v.end());
                };
                swapT (pt.mlocks, 6);
                swapT (pt.lmodes, 0);
            }
            pt.motion.swapTracks (a, b);                                       // [motionrec]
            for (int j = 0; j < pt.stored(); ++j)
            {
                int32_t* wa = pt.w (a, j);
                int32_t* wb = pt.w (b, j);
                for (int i = 0; i < seq::kWords; ++i) std::swap (wa[i], wb[i]);
                if (seq::stepOn (wa)) wa[0] = a;
                if (seq::stepOn (wb)) wb[0] = b;
            }
            patternEdited (s, k);
        }
        std::swap (defs[s][a].prob, defs[s][b].prob); probDirty = true;
        sceneEdited (s);
    }
    void clearTrackSteps (int s, int t) { for (int k = 0; k < kS; ++k) clearSteps (s, k, t, 0, seq::kMaxSteps / 16); }   // [songx] 64 [polylong] 16 bars
    bool patternEmpty (int s, int k) const { return ! hasSteps (s & 63, k & 63); }
    // ---- [freeze] FREEZE TO PATTERN (mfx/Freeze.h, mfx/FreezeOps.h, docs/MIDI_FX.md): the per-pattern MIDI FX OFF flag,
    // the frozen track's steps, one undo copy. UI thread.
    bool patternMfxOff (int s, int k, int t) const { return (pats[s & 63][k & 63].mfxOff >> (t & 15) & 1u) != 0; }
    bool patternMfxOff (int t) const { return patternMfxOff (scene, pattern, t); }
    void setPatternMfxOff (int s, int k, int t, bool on)
    {
        s &= 63; k &= 63;
        auto& pt = pats[s][k];
        const uint16_t v = (uint16_t) (on ? pt.mfxOff | (1u << (t & 15)) : pt.mfxOff & ~(1u << (t & 15)));
        if (v == pt.mfxOff) return;
        pt.mfxOff = v;
        if (pt.words == nullptr) { pt.words = std::make_unique<seq::PatternWords>(); pt.words->clear(); }   // a node with Steps
        patternEdited (s, k);
        if (s == scene) changed(); else touched();
        logLine ("seq: pattern " + juce::String (s + 1) + "-" + juce::String (k + 1) + " track " + juce::String ((t & 15) + 1) + " MIDI FX " + (on ? "OFF" : "ON"));
    }
    seq::PatternSnap* snapshotOf (int s, int k) const { return build (s & 63, k & 63); }   // the caller deletes it
    int nextEmptyPattern (int s, int k) const                       // the next pattern after k without steps (wraps), -1 none
    {
        for (int i = 1; i < kS; ++i) { const int c = (k + i) % kS; if (! hasSteps (s & 63, c)) return c; }
        return -1;
    }
    // Write a frozen track: pattern dk of scene s = a copy of pattern sk (dk == sk: in place) with track t's steps
    // replaced by `step` (n track steps at RATE 1/32 when r32, else 1/16), the pattern Length `len` (16ths: n, or n / 2 x
    // 2 at 1/32: the track loops twice), the other tracks keeping their loops (explicit loop lengths when the Length
    // grows) and t's MIDI FX OFF flag set. Each step: NOTE + NOTE2..4 (0 = none), VELOCITY, LENGTH, OFFSET, RETRIGGER
    // CNT 1 locks, so nothing falls back to the track's own values. The pattern before is kept for undoFrozen().
    struct FrozenStep { bool on; uint8_t keys[4]; int nk, vel, lenQ, off; };
    void writeFrozen (int s, int sk, int dk, int t, const FrozenStep* step, int n, bool r32, int len)
    {
        s &= 63; sk &= 63; dk &= 63; t &= 15;
        syncMutes();
        freezeUndo.valid = true; freezeUndo.s = s; freezeUndo.k = dk; freezeUndo.back = sk; freezeUndo.newPattern = sk != dk;
        assignPat (freezeUndo.pat, pats[s][dk]);
        if (sk != dk) copyPattern (s, sk, s, dk);
        auto& pt = pats[s][dk];
        if (pt.words == nullptr) { pt.words = std::make_unique<seq::PatternWords>(); pt.words->clear(); }
        // [midimixer] the source track's MIXER locks (by step, with its loop / RATE) - carried onto the frozen steps below
        struct MixL { int s, k, v; bool latch; };
        std::vector<MixL> srcMix;
        const int srcLoop = pt.loopLen (t), srcStart = pt.loopStart (t), srcTicks = seq::kRates[juce::jlimit (0, 5, (int) pt.trate[t])].ticks;
        for (const auto e : pt.mlocks)
            if (seq::lockModeEntryTrack (e >> 6) == t)
                srcMix.push_back ({ seq::lockModeEntryStep (e >> 6), seq::lockModeEntryWord (e >> 6), (int) (e & 0x7fu), (e >> 7 & 1u) != 0 });
        len = juce::jlimit (1, seq::kMaxSteps, len);
        if (len != pt.length)
        {   // the other tracks keep the loop they had (a Length change would stretch a default loop)
            int lp[16], st[16];
            for (int o = 0; o < 16; ++o) { lp[o] = pt.loopLen (o); st[o] = pt.loopStart (o); }
            const int b = seq::kResets[juce::jlimit (0, 6, (int) pt.reset)].bars;
            if (b > 0 && b * 16 < len) { pt.reset = 1; logLine ("seq: freeze: RESET " + juce::String (b) + " BARS -> PATTERN (the frozen track is longer)"); }
            pt.length = len;
            for (int o = 0; o < 16; ++o) if (o != t) { pt.tlen[o] = (int16_t) lp[o]; pt.tstart[o] = (int16_t) st[o]; }
        }
        for (int j = 0; j < pt.stored(); ++j) if (seq::stepOn (pt.r (t, j))) stepReset (pt.w (t, j));
        for (int j = 0; j < seq::kMaxSteps; ++j) pt.clearStepModes (t, j);
        pt.tlen[t] = 0; pt.tstart[t] = 0; pt.trate[t] = (int8_t) (r32 ? 0 : seq::kRateDefault);
        pt.euc[t] = 0; pt.gen[t] = 0; pt.seed[t] = 0; pt.mov.set (t, 0);                        // [euclid] frozen steps are plain steps
        if (pt.cust != nullptr) { pt.cust->hits[t] = pt.cust->acc[t] = pt.cust->ghost[t] = 0; pt.cust->name[t].clear(); }
        for (int j = 0; j < n && j < seq::kMaxSteps; ++j)
        {
            const auto& f = step[j];
            if (! f.on || f.nk < 1) continue;
            int32_t* w = pt.w (t, j);
            stepReset (w);
            seq::stepSetOn (w, t, j);
            w[2] = seq::kNewFlags;
            auto put = [w] (int k, int32_t v) { w[3 + k] = (int32_t) (((uint32_t) w[3 + k] & 0xc0000000u) | (((uint32_t) v & 0x3fffffu) << 8) | (uint32_t) (0x80 + k)); };
            put (0, f.keys[0]);                                                         // NOTE (as setStepChord)
            for (int i = 1; i < 4; ++i) put (i, i < f.nk ? (int) f.keys[i] - (int) f.keys[0] : 0);   // NOTE2..4 intervals, 0 = OFF
            put (4, juce::jlimit (1, 127, f.vel));                                      // VELOCITY
            put (6, juce::jlimit (1, 4096, f.lenQ));                                    // LENGTH (quarter steps)
            seq::paramSetRaw (w, 10, juce::jlimit (-seq::kOffsetMax, seq::kOffsetMax, f.off));   // OFFSET (as the SEQUENCE page)
            seq::paramSetRaw (w, 0xb, 1);                                              // RETRIGGER CNT: no repeats
        }
        int mixCopied = 0, mixLost = 0;
        {   // [midimixer] a source step's MIXER locks land on the frozen step at the same time (every repeat of the source
            // loop inside the frozen length) when that step plays a note; a lock with no frozen note there is dropped
            const double frozen16 = r32 ? len / 2.0 : len, grid16 = r32 ? 0.5 : 1.0;
            for (const auto& m : srcMix)
            {
                if (m.s < srcStart || m.s >= srcStart + srcLoop) continue;
                for (int r = 0;; ++r)
                {
                    const double pos16 = ((m.s - srcStart) + (double) r * srcLoop) * srcTicks / 24.0;
                    if (pos16 >= frozen16 - 1e-9) break;
                    const double jd = pos16 / grid16;
                    const int j = (int) std::lround (jd);
                    if (std::abs (jd - j) < 1e-9 && j < n && step[j].on && step[j].nk > 0) { pt.setMixLock (t, j, m.k, m.v, m.latch); ++mixCopied; }
                    else ++mixLost;
                }
            }
        }
        pt.mfxOff = (uint16_t) (pt.mfxOff | (1u << t));
        patternEdited (s, dk);
        hasStepsCache[s][dk] = -1;
        sceneEdited (s);
        logLine ("seq: freeze track " + juce::String (t + 1) + " of pattern " + juce::String (sk + 1) + " -> pattern " + juce::String (dk + 1)
                 + " (" + juce::String (n) + " steps at " + (r32 ? "1/32" : "1/16") + ", Length " + juce::String (len) + ", MIXER locks carried "
                 + juce::String (mixCopied) + ", dropped " + juce::String (mixLost) + ")");
    }
    void selectPatternNow (int k) { selectPattern (k & 63); }      // [freeze] as a pattern key (queued while playing)
    // [midiincc] MIDI IN CC 0 + CC 32 (docs/MIDI_IN.md): scene s (absolute 0..15, -1 = the playing one) with pattern k,
    // the way the SCENE / PATTERN keys do it (queued while playing, at once while stopped)
    void midiSelect (int s, int k)
    {
        if (s < 0 || s == scene) selectPattern (k & 63);
        else sceneKeyAbs (s & 15, k & 63);
    }
    // [midiincc] a switch the user queued (keys or MIDI) is waiting: stock drops MIDI notes / CC / bend meanwhile. A
    // chain / arrangement / follow-action hand-over does not count (stock 1.60 has none).
    bool userSwitchQueued() const
    {
        return engine.isPlaying() && queuedPattern >= 0 && chainLo < 0 && ! arrangementActive && fr.pend == FollowRun::None;
    }

    bool canUndoFrozen() const { return freezeUndo.valid; }
    // the last writeFrozen undone: the pattern as it was; a new pattern -> the source pattern is selected again
    bool undoFrozen()
    {
        if (! freezeUndo.valid) return false;
        freezeUndo.valid = false;
        auto& pt = pats[freezeUndo.s][freezeUndo.k];
        assignPat (pt, freezeUndo.pat);
        pt.dirty = pt.ruleDirty = pt.muteDirty = true;
        engine.setPatternMutes (freezeUndo.s * 64 + freezeUndo.k, pt.mutes);
        patternEdited (freezeUndo.s, freezeUndo.k);
        sceneEdited (freezeUndo.s);
        logLine ("seq: freeze undone (pattern " + juce::String (freezeUndo.k + 1) + ")");
        if (freezeUndo.newPattern && freezeUndo.s == scene) selectPattern (freezeUndo.back);
        return true;
    }
    // ---- [push2w2] Push edits (Duplicate / Delete / New / Double Loop / Fixed Length): one undo copy of the whole
    // pattern (s, k) taken before the edit (steps, length, meter, locks, motion, mutes, follow actions), restored by
    // undoEdit. Push's Undo takes the newer of this and the REC undo point. Never saved; never crosses projects.
    bool canUndoEdit() const { return editUndo.valid; }
    bool editUndoNewer() const { return editUndo.valid && (! undo.armed || editUndo.serial > recUndoSerial); }
    void editUndoPoint (int s, int k, int back = -1)
    {
        s &= 63; k &= 63;
        editUndo.valid = true; editUndo.s = s; editUndo.k = k; editUndo.back = back; editUndo.serial = ++undoSerial;
        assignPatFull (editUndo.pat, pats[s][k]);
    }
    bool undoEdit()
    {
        if (! editUndo.valid) return false;
        editUndo.valid = false;
        motionFinishAll (motionNow(), true);
        const int s = editUndo.s, k = editUndo.k;
        auto& pt = pats[s][k];
        assignPatFull (pt, editUndo.pat);
        pt.dirty = pt.ruleDirty = pt.muteDirty = true;
        engine.setPatternMutes (s * 64 + k, pt.mutes);
        hasStepsCache[s][k] = -1; ++editGen; snapDirty = 0xffffu;
        motionMark (s, k);
        patternEdited (s, k);
        sceneEdited (s);
        if (s == scene) changed();
        if (repaintHeader) repaintHeader();
        logLine ("seq: Push edit undone (scene " + juce::String (s + 1) + " pattern " + juce::String (k + 1) + ")");
        if (editUndo.back >= 0 && s == scene && (pattern == k || queuedPattern == k)) selectPatternNow (editUndo.back);   // also a queue not taken yet
        return true;
    }
    // [push2w2] the notes of a MIDI note step (stock ids: NOTE 0 + NOTE2..4 intervals 1..3), n of them; 0 = off / none
    int midiStepNotes (int t, int s, int* out, int max) const
    {
        const auto& pt = pats[scene][pattern];
        const int32_t* w = pt.r (t & 15, s);
        if (w == nullptr || ! seq::stepOn (w) || max <= 0) return 0;
        const int r = seq::paramGetRaw (w, 0);
        if (r == seq::kNoLock || r < 0 || r > 127) return 0;
        int n = 0; out[n++] = r;
        for (int k = 1; k < 4 && n < max; ++k)
            if (const int iv = seq::paramGetRaw (w, k); iv != seq::kNoLock && iv != 0 && r + iv >= 0 && r + iv <= 127) out[n++] = r + iv;
        return n;
    }
    // [push2w2] Push melodic sequencer: note `key` on step s of MIDI track t on / off (a chord keeps its other notes,
    // up to 4, as MIDI IN REC builds it). Returns true = the note is on now.
    bool toggleMidiStepNote (int t, int s, int key, int vel7)
    {
        if (project == nullptr || s < 0 || s >= patternLength()) return false;
        int notes[4]; const int n = midiStepNotes (t, s, notes, 4);
        bool had = false; for (int i = 0; i < n; ++i) had = had || notes[i] == key;
        if (! had) { if (n >= 4) return false; captureMidiNote (t, s, 0, (uint8_t) (key & 127), vel7, 4); return true; }
        int32_t* w = editStep (t & 15, s);
        const int vel = seq::paramGetRaw (w, 4), len = seq::paramGetRaw (w, 6);
        stepReset (w); pats[scene][pattern].clearStepModes (t & 15, s);
        for (int i = 0; i < n; ++i)
            if (notes[i] != key) captureMidiNote (t, s, 0, (uint8_t) notes[i], vel != seq::kNoLock && vel >= 1 ? vel : 100, len != seq::kNoLock && len >= 1 ? len : 4);
        changed();
        return false;
    }
    // ---- [push2lanes] Push melodic sequencer on PLUGIN and SAMPLE tracks (MIDI / AS-1: midiStepNotes above) ----
    // PLUGIN: the notes of a note step through noteParam (root = the PITCH lock, intervals in our words, SeqCore.h
    // kPlugIvId); an old PLUGIN step with no PITCH lock plays key 60, so it reads as 60. n of them; 0 = off.
    int plugStepNotes (int t, int s, int* out, int max) const
    {
        if (! stepIsOn (t & 15, s) || max <= 0) return 0;
        int32_t r = noteParam (t & 15, s, 0);
        if (r == seq::kNoLock) r = 60;
        if (r < 0 || r > 127) return 0;
        int n = 0; out[n++] = (int) r;
        for (int k = 1; k <= 3 && n < max; ++k)
            if (const int32_t iv = noteParam (t & 15, s, k); iv != seq::kNoLock && iv != 0 && r + iv >= 0 && r + iv <= 127) out[n++] = (int) (r + iv);
        return n;
    }
    // PLUGIN: note `key` on step s on / off (a chord keeps its other notes, up to 4; the last note off = the step off).
    // Returns true = the note is on now.
    bool togglePlugStepNote (int t, int s, int key, int vel7)
    {
        t &= 15;
        if (project == nullptr || s < 0 || s >= patternLength() || s >= seq::kMaxSteps) return false;
        int notes[4]; const int n = plugStepNotes (t, s, notes, 4);
        uint8_t all[4]; int na = 0; bool had = false;
        for (int i = 0; i < n; ++i) { if (notes[i] == key) had = true; else all[na++] = (uint8_t) notes[i]; }
        if (! had) { if (n >= 4) return false; all[na++] = (uint8_t) (key & 127); }
        if (na == 0) { toggleStepAt (t, s); return false; }      // the last note: the step off (its words stay, as a step key)
        uint8_t root; int8_t iv[3] { 0, 0, 0 };
        if (pads::buildChord (all, na, root, iv) <= 0) return false;
        setStepChord (t, s, root, iv, n == 0 ? juce::jlimit (1, 127, vel7) : 0);
        return ! had;
    }
    // SAMPLE: one pitch per step = the stock PITCH lock (id 0, cents = the track's PITCH + semitones x 100, as a SCALE
    // pad's REC writes it, PadModes.h). Key 60 = the track's own pitch (no lock). -1 = the step is off.
    int sampleStepNote (int t, int s) const
    {
        if (! stepIsOn (t & 15, s)) return -1;
        const int32_t c = stepParam (t & 15, s, 0);
        return c == seq::kNoLock ? 60 : 60 + (int) std::lround ((c - trackCents (t & 15)) / 100.0);
    }
    // SAMPLE: tap = the step on at `key` (a new step: the track's entry type, VELOCITY lock when vel7 < 127); the same
    // key again = the step off; another key = the step's pitch moved there. Returns true = on at `key` now.
    bool toggleSampleStepNote (int t, int s, int key, int vel7)
    {
        t &= 15;
        if (project == nullptr || s < 0 || s >= patternLength() || s >= seq::kMaxSteps) return false;
        const int was = sampleStepNote (t, s);
        if (was == key) { toggleStepAt (t, s); return false; }
        if (was < 0)
        {
            toggleStepAt (t, s);
            if (vel7 >= 1 && vel7 < 127) setStepParam (t, s, 4, vel7);
        }
        setStepParam (t, s, 0, key == 60 ? seq::kNoLock : trackCents (t) + (key - 60) * 100);
        return true;
    }
    // one 16-step bar of track t as a bit mask per step (SCENE MANAGER SEQ. grid)
    uint64_t trackStepMask (int s, int k, int t) const
    {
        const auto& pt = pats[s & 63][k & 63];
        uint64_t m = 0;
        if (pt.words != nullptr) for (int j = 0; j < 64; ++j) if (seq::stepOn (pt.words->step (t & 15, j))) m |= 1ull << j;
        return m;
    }

    // [song] the arrangement: play (scene, pattern) next (end of this pass; at once while stopped); clears a chain
    // [integrate] the arrangement plays (SongPlayer): its sections hand over at the pattern end like a chain - PATTERN
    // QUANTIZE STEP / BAR would otherwise cut every section after one step / bar (each pass queues the next one)
    bool arrangementActive = false;
    // bpm > 0 ([scenecut]): the section's own BPM, set at the hand-over (the next section; a repeat passes 0)
    void queueSection (int s, int k, double bpm = 0.0)
    {
        if (project != nullptr && s >= project->numScenes) s = scene;   // no such scene in this project: keep ours
        s &= 63; k &= 63;                                          // [songx]
        chainLo = chainHi = chainNext = chainAt = -1;
        if (waitPattern >= 0) waitLanded = true;                 // [scenekeys] the pick is replaced: its step keys close
        deferredScene = -1;                                     // [ondemand] the arrangement keeps its time: tracks
        if (s != scene && prepareScene) prepareScene (s);       // still loading play silence, then join
        followCancel();                                         // [songx] the arrangement overrides follow actions
        queuedScene = s; queuedPattern = k;
        engine.setChainActive (arrangementActive);              // [integrate] before the queue: no early hand-over
        auto* snap = build (s, k);
        if (bpm > 0.0) snap->tempoAt = bpm;                     // [scenecut] (decorate keeps it: the section wins)
        if (auto* old = queueSnap (snap)) delete old;
    }
    // [scenecut] engine.queuePattern for every queued snapshot, after the project side decorated it
    seq::PatternSnap* queueSnap (seq::PatternSnap* snap)
    {
        if (snap != nullptr && ! snap->stopMark && decorate) decorate (*snap);
        return engine.queuePattern (snap);
    }
    int swingPercent() const { return swing; }
    void setSwingPercent (int v) { swing = juce::jlimit (0, 100, v); engine.setSwing (swing); swingDirty = true; touched(); logLine ("seq: swing " + juce::String (swing)); }
    int quantize() const { return quant; }
    void setQuantize (int q) { quant = juce::jlimit (0, 5, q); quantDirty = true; model.quantize_pic = kQuantPic[quant]; touched(); logLine (juce::String ("seq: quantize ") + kQuant[quant].name); }
    bool isRecording() const { return recording; }

    // ---- [motionrec] MOTION RECORD (motion/Motion.h; docs/STEP_LOCKS.md "Motion record"). Stock 1.60 has none
    // (emulator 2026-12-01: knob sweeps in REC + PLAY on HOME / PLAYBACK / FX1, with and without pad hits, change only
    // the track's own value; no lock, no other data). Ours: a parameter of track t moved to v (the lane's units,
    // Motion.h) while REC + PLAY = a point of the shown pattern's lane (t, dest) at the track's playhead, gaps since
    // the last point of this move filled with a line; the value is held into the following slots while the move goes
    // on (kHold after the last change), so a pass overwrites exactly where the parameter was moved. While moved the
    // lane does not play (the knob / controller is heard); the new points play from the moment the move ends.
    // SHIFT + REC undoes a pass with the pad hits (one undo point). Returns true when a point was written.
    static constexpr double kMotionHold = 0.15;                 // s the last value keeps being written after a change
    static constexpr double kMotionJoin = 0.5;                  // s within which a new point joins the last by a line
    bool motionTouch (int t, int dest, float v)
    {
        if (! engine.isPlaying() || project == nullptr || t < 0 || t > 15 || dest == mod::None || ! std::isfinite (v)) return false;
        const double now = motionNow();
        if (motionHeld (now) && ! recHoldUsed && ! (recording && motionTrack (t)))
        {   // [motionswitch] REC held + a knob: this move is recorded, REC itself stays as it was before the press
            recHoldUsed = true;
            if (recording != recWas) { recording = recWas; model.recording = recording; if (repaintHeader) repaintHeader(); }
            undo.armed = false;                                // SHIFT + REC undoes the moves of this hold
            logLine (juce::String ("seq: REC held: motion only (REC stays ") + (recording ? "on)" : "off)"));
        }
        if (! motionRecording (t))                             // [motionswitch] the track's MOTION REC off: take-over, as REC off
        {
            if (recording && ! motionHinted) { motionHinted = true; if (say) say ("MOTION REC IS OFF"); }   // [motionrec] user 2026-12-01: REC off, a knob turned while its lane plays takes over until the pass ends
            // (heard, not recorded); the lane plays again from the next pass
            const auto* l = pats[scene][pattern].motion.find (t, dest);
            if (l == nullptr || l->off) return false;
            for (auto& o : moverride) if (o.t == t && o.dest == dest) { o.pass = engine.passCount(); return false; }
            moverride.push_back ({ t, dest, engine.passCount() });
            engine.motionPlayer().setLive (t, dest, true);
            logLine ("seq: motion lane track " + juce::String (t + 1) + " dest " + juce::String (dest) + " taken over by the knob until the pass ends");
            return false;
        }
        MTouch* m = nullptr;
        for (auto& x : mtouch) if (x.state != 0 && x.t == t && x.dest == dest) m = &x;   // also one just ending: it goes on
        if (m != nullptr && (m->s != scene || m->k != pattern)) { motionFinish (*m, now); m = nullptr; }
        if (m == nullptr)
        {
            for (auto& x : mtouch) if (x.state == 0) { m = &x; break; }
            if (m == nullptr)
            {   // all busy: the oldest move ends (its live flag clears at once)
                m = &mtouch[0];
                for (auto& x : mtouch) if (x.moved < m->moved) m = &x;
                motionFinish (*m, now);
                engine.motionPlayer().setLive (m->t, m->dest, false);
            }
            *m = MTouch();
            m->t = t; m->dest = dest; m->s = scene; m->k = pattern;
            engine.motionPlayer().setLive (t, dest, true);
        }
        m->state = 1; m->v = v; m->moved = now;
        return motionWrite (*m, now);
    }
    // ---- [motionswitch] user 2026-12-27: REC recorded pad hits AND knobs, always. Now each track has MOTION REC (TRACK MENU,
    // MOTION page, Push Automate; off at first, hdslave's DriftOS showed the idea of a switch per track): off = REC records
    // hits / notes, a knob moved meanwhile is heard (take-over, as REC off) and not written. And REC held (kRecHold) while a
    // knob moves = that move is recorded, whatever the switch says. Kept in the project (ProjectData sp16xMotionRec, a bit
    // per track, every scene). Lanes already recorded play as before.
    static constexpr const char* kMotionRecProp = "sp16xMotionRec";
    static constexpr double kRecHold = 0.25, kRecHoldMax = 60.0;   // s; (max: a lost release never records for ever)
    bool motionAll = false;                                     // tests of the lanes themselves: every track on
    uint32_t motionTracks() const
    {
        static const juce::Identifier id (kMotionRecProp);
        return motionAll ? 0xffffu : project != nullptr ? (uint32_t) (int) project->tree.getProperty (id, 0) & 0xffffu : 0u;
    }
    bool motionTrack (int t) const { return (motionTracks() >> (t & 15) & 1u) != 0; }
    void setMotionTrack (int t, bool on)
    {
        if (project == nullptr || motionTrack (t) == on) return;
        const uint32_t m = (motionTracks() & ~(1u << (t & 15))) | (on ? 1u << (t & 15) : 0u);
        project->tree.setProperty (kMotionRecProp, (int) m, nullptr);
        if (! on) for (auto& x : mtouch) if (x.t == t && ! motionRecording (t)) motionFinish (x, motionNow());
        logLine ("seq: MOTION REC track " + juce::String ((t & 15) + 1) + (on ? " ON" : " OFF"));
    }
    bool motionHeld (double now) const { return recHold && now - recHoldAt >= kRecHold && now - recHoldAt < kRecHoldMax; }
    bool motionRecording (int t) const { return engine.isPlaying() && ((recording && motionTrack (t)) || recHoldUsed || motionHeld (motionNow())); }
    uint32_t motionRecMask() const                              // the tracks a knob / CC would be recorded on now
    { return ! engine.isPlaying() ? 0u : recHoldUsed || motionHeld (motionNow()) ? 0xffffu : recording ? motionTracks() : 0u; }
    bool motionArmed() const { return engine.isPlaying(); }      // knob moves matter now (REC: recorded, else take-over)
    // [motionrec] the shown pattern's lane state of (t, dest) for the UI: 0 none, 1 a lane, 2 being recorded now,
    // 3 a lane switched OFF, 4 taken over by the knob (REC off)
    int motionState (int t, int dest) const
    {
        const auto* l = pats[scene][pattern].motion.find (t, dest);
        for (const auto& m : mtouch) if (m.state == 1 && m.t == t && m.dest == dest && m.s == scene && m.k == pattern) return 2;
        if (l == nullptr) return 0;
        if (l->off) return 3;
        for (const auto& o : moverride) if (o.t == t && o.dest == dest) return 4;
        return 1;
    }
    bool setMotionLaneOff (int t, int dest, bool off)
    {
        auto* l = pats[scene][pattern].motion.find (t, dest);
        if (l == nullptr || l->off == off) return false;
        l->off = off;
        motionPatDirty (scene, pattern);
        logLine ("seq: motion lane track " + juce::String (t + 1) + " dest " + juce::String (dest) + (off ? " OFF" : " ON"));
        return true;
    }
    // [motionrec] user 2026-12-01: a TRACK TYPE change drops the track's lanes in every pattern of the scene
    int dropMotionTrack (int s, int t)
    {
        s &= 63; t &= 15;
        int n = 0;
        for (int k = 0; k < kS; ++k) if (const int c = pats[s][k].motion.clearTrack (t)) { n += c; motionPatDirty (s, k); }
        if (n > 0) logLine ("seq: TRACK TYPE change: " + juce::String (n) + " motion lane(s) of track " + juce::String (t + 1) + " dropped");
        return n;
    }
    // [motionrec] SEQUENCE strip: bit i = step (first + i) of track t holds a motion point of any ON lane
    uint32_t motionStepMask (int t, int first, int n) const
    {
        uint32_t m = 0;
        for (const auto& l : pats[scene][pattern].motion.lanes)
            if (l.track == t && ! l.off)
                for (int i = 0; i < n && i < 32; ++i)
                    for (int j = 0; j < motion::kRes; ++j)
                    {
                        const int x = (first + i) * motion::kRes + j;
                        if (x >= 0 && x < motion::kSlots && ! motion::isNone (l.pt[(size_t) x])) { m |= 1u << i; break; }
                    }
        return m;
    }
    bool motionTrackHasLanes (int t) const { for (const auto& l : pats[scene][pattern].motion.lanes) if (l.track == t) return true; return false; }
    // lanes of the shown pattern (UI / tests); points of a lane; remove a lane / every lane of a track
    const motion::Set& motionLanes() const { return pats[scene][pattern].motion; }
    const motion::Set& motionLanesOf (int s, int k) const { return pats[s & 63][k & 63].motion; }
    float motionPoint (int t, int dest, int slot) const
    {
        const auto* l = pats[scene][pattern].motion.find (t, dest);
        return l != nullptr && slot >= 0 && slot < motion::kSlots ? l->pt[(size_t) slot] : motion::none();
    }
    bool clearMotionLane (int t, int dest)
    {
        if (! pats[scene][pattern].motion.removeLane (t, dest)) return false;
        motionPatDirty (scene, pattern);
        logLine ("seq: motion lane cleared (track " + juce::String (t + 1) + " dest " + juce::String (dest) + ")");
        return true;
    }
    int clearMotionTrack (int t)
    {
        const int n = pats[scene][pattern].motion.clearTrack (t);
        if (n > 0) { motionPatDirty (scene, pattern); logLine ("seq: " + juce::String (n) + " motion lane(s) of track " + juce::String (t + 1) + " cleared"); }
        return n;
    }
    int motionLaneCount() const { return (int) pats[scene][pattern].motion.lanes.size(); }
    void motionFlushForTest() { motionTick(); }
    int heldStep() const                                        // absolute step (0..63) held on the step keys, -1 none
    {   // [testerfix] -1 for one UI tick after hold step + BACK: the pages see the held step "change" and re-read its locks
        return hideHeldTicks > 0 || hideHeld ? -1 : held;
    }
    int hideHeldTicks = 0;
    bool hideHeld = false;                                      // [pushpage] Push's own page works on another track than the step keys
    // [testerfix] hold a step + BACK = every lock of that step goes (the trigger stays; the release does not toggle it).
    // Stock has no such gesture: there a step tapped off and on again is a fresh step (emulator 2026-11-30). Returns the
    // number of locks removed (-1 = no step held / not in STEP mode).
    int clearHeldStepLocks()
    {
        if (mode != Mode::Steps || held < 0 || held >= seq::kMaxSteps || project == nullptr) return -1;
        const int t = model.selected & 15, s = held;
        int n = 0;
        if (const int32_t* r = pats[scene][pattern].r (t, s))
            for (int k = model.track[t].type >= 2 ? 16 : 3; k < seq::kWords; ++k)   // [testerfix] MIDI: CC words only
                if (seq::wordValue (r[k]) != seq::kNoLock) ++n;
        for (int k = 0; k < 4; ++k) if (pats[scene][pattern].mixLock (t, s, k) >= 0) ++n;   // [testerfix] + MIDI MIXER locks ([stockgaps] + PROBABILITY)
        n += instlocks::take (instlocks::track (project->tree, scene, t), pattern, s, 1).size();   // [instlocks] freshWords below clears them
        keepOn[s] = true;
        if (n == 0) { logLine ("seq: track " + juce::String (t + 1) + " step " + juce::String (s + 1) + " has no locks"); return 0; }
        int32_t* w = editStep (t, s);
        // [testerfix] SAMPLE / THRU: words 3..37 go. MIDI / AS-1 (type 2 / 3): the step's NOTE / chord / VELOCITY / LENGTH,
        // PITCH BEND and AFTER TOUCH words (3..15) stay - they are the step's notes, not knob locks; the CC words go
        const int keepTo = model.track[t].type >= 2 ? 16 : 3;
        int32_t keep[16];
        std::memcpy (keep, w, sizeof (int32_t) * (size_t) keepTo);
        freshWords (t, s, w);
        std::memcpy (w, keep, sizeof (int32_t) * (size_t) keepTo);
        changed();
        logLine ("seq: track " + juce::String (t + 1) + " step " + juce::String (s + 1) + " locks cleared (" + juce::String (n) + ")");
        hideHeldTicks = 2;                                       // tick() counts it down (one page tick sees -1)
        return n;
    }
    void stepKnobTurned() { if (held >= 0 && held < seq::kMaxSteps) keepOn[held] = true; }   // [locks] a lock edit: no toggle on release
    // [push2] Push (juce/app/push): a step of ANY track, any bar, toggled as a step-key tap (on = a fresh step with the
    // track's entry type; off = its params stay), the locks of any (t, s) cleared as hold step + BACK, the queued
    // pattern for the Session grid's blink
    void toggleStepAt (int t, int s)
    {
        t &= 15;
        if (s < 0 || s >= patternLength() || s >= seq::kMaxSteps || project == nullptr) return;
        int32_t* w = editStep (t, s);
        if (seq::stepOn (w)) seq::stepSetOff (w);
        else
        {
            freshWords (t, s, w);
            seq::stepSetOn (w, t, s);
            w[2] = kEntryFlags[entryType[t]];
            lockPlayPart (t, w);                                          // [instpads]
            if (onNewStep) onNewStep (t, s);
        }
        changed();
        logLine ("seq: push: track " + juce::String (t + 1) + " step " + juce::String (s + 1) + (stepIsOn (t, s) ? " on" : " off"));
    }
    void clearStepLocksAt (int t, int s)
    {
        t &= 15;
        if (s < 0 || s >= seq::kMaxSteps || project == nullptr || pats[scene][pattern].r (t, s) == nullptr) return;
        int32_t* w = editStep (t, s);
        const int keepTo = model.track[t].type >= 2 ? 16 : 3;
        int32_t keep[16];
        std::memcpy (keep, w, sizeof (int32_t) * (size_t) keepTo);
        freshWords (t, s, w);
        std::memcpy (w, keep, sizeof (int32_t) * (size_t) keepTo);
        for (int k = 0; k < 4; ++k) pats[scene][pattern].setMixLock (t, s, k, -1, false);
        changed();
    }
    int queuedPatternNow() const { return queuedScene == scene ? queuedPattern : -1; }
    // [push2map] Push SESSION clip launch: track t plays pattern k's steps from the end of this pass, through the TRACK
    // follow hand-over (queueFollow Tracks, as a TRACK follow action): transient, any pattern change puts every track
    // back on the playing pattern. Only while playing, with no chain / arrangement / other pattern change queued
    // (false = not done: the caller queues the whole pattern row instead).
    // [push2nav] the Push launch takes over at the next BAR (Engine::setLaunchBar: 4 beats from the pass start, the
    // track joins at the same place in the pattern, so it stays in phase with the others; a pattern of one bar = its
    // end), not at the pass end as a TRACK follow rule does. k = kStopSrc: the track plays nothing (Push Stop Clip)
    // until it is launched again or the pattern changes. Transient: never saved, any pattern / scene change puts
    // every track back (followPass).
    bool launchTrack (int t, int k)
    {
        t &= 15;
        if (k != kStopSrc) k &= 63;
        if (! engine.isPlaying() || chainLo >= 0 || arrangementActive || project == nullptr) return false;
        if (fr.pend != FollowRun::None && fr.pend != FollowRun::Tracks) return false;
        if (fr.pend == FollowRun::None && queuedPatternNow() >= 0) return false;
        if (fr.pend == FollowRun::Tracks && fr.pendKey != scene * 64 + pattern) return false;
        if (fr.pend == FollowRun::Tracks && ! fr.pushPend) return false;          // a TRACK follow rule's hand-over: it goes first
        int8_t ns[16];
        std::memcpy (ns, fr.pend == FollowRun::Tracks ? fr.pendSrc : fr.src, sizeof ns);
        ns[t] = (int8_t) (k == pattern ? -1 : k);
        queueFollow (FollowRun::Tracks, scene, pattern, ns);
        fr.pushPend = true;
        engine.setLaunchBar (true);
        logLine ("seq: push: track " + juce::String (t + 1) + (k == kStopSrc ? juce::String (" -> stop") : " -> steps of pattern " + juce::String (k + 1)) + " at the next bar");
        return true;
    }
    // the pattern track t is queued to play (launchTrack), -1 = none queued, kStopSrc = a stop queued
    int trackLaunchQueued (int t) const
    {
        if (fr.pend != FollowRun::Tracks || fr.pendSrc[t & 15] == fr.src[t & 15]) return -1;
        return fr.pendSrc[t & 15] == kStopSrc ? kStopSrc : fr.pendSrc[t & 15] < 0 ? pattern : fr.pendSrc[t & 15];
    }
    bool trackStopped (int t) const { return fr.src[t & 15] == kStopSrc; }
    // [push2nav] Push Session: the scene queued (-1 none), the scenes in use, a scene key (any bank)
    int queuedSceneNow() const { return queuedPattern >= 0 || deferredScene >= 0 ? queuedScene : -1; }
    uint64_t usedScenesMask() const { return usedScenes(); }
    void goScene (int s) { sceneKeyAbs (s & 63, pattern); }   // OSC: scene s with the current pattern number, whatever SCENE KEYS is

    // ---- [scenekeys] SCENE KEYS (UTILITY, machine setting): what a scene key does with the pattern ---------------------
    // pattern when the chosen scene is the playing one. Until then SCENE clears the choice and leaves to STEP mode, and
    // PATTERN does nothing. Stopped, the keys go back to STEP at once; playing, they stay until the switch has landed
    // PATTERN 1 = the scene starts at its pattern 1. SAME PATTERN = the scene with the current pattern number (all
    // Ours on top of stock: pattern banks (BAR keys, SHIFT + PATTERN = the next one), pattern chains (hold + press), and
    // a pick whose key is still held keeps the step keys until it is let go, so the second key of a chain is no step edit.
    enum class SceneKeys { Pick, First, Same };
    void setSceneKeys (SceneKeys m)
    {
        if (m == sceneKeysMode) return;
        sceneKeysMode = m;
        if (waitScene >= 0) setMode (Mode::Steps);
        static const char* n[] = { "PICK PATTERN", "PATTERN 1", "SAME PATTERN" };
        logLine (juce::String ("seq: scene keys ") + n[(int) m]);
    }
    SceneKeys sceneKeys() const { return sceneKeysMode; }
    int waitingScene() const { return waitScene; }              // the chosen scene (-1 none), also until its pick has landed
    int waitingPattern() const { return waitPattern; }          // the pattern picked for it, not landed yet (-1 = still to pick)
    // the SCENE key (absolute 0..63) and Push's scene buttons / pads
    void chooseScene (int s)
    {
        s &= 63;
        if (sceneKeysMode == SceneKeys::Pick) { waitForPattern (s); return; }
        if (sceneKeysMode == SceneKeys::Same) { sceneKeyAbs (s, pattern); return; }
        if (const int q = queuedSceneNow(); s == scene && q >= 0 && q != scene) { sceneKeyAbs (s, pattern); return; }   // takes the queued scene back
        if (chainLo >= 0) { chainLo = chainHi = chainAt = -1; logLine ("seq: chain cleared"); }   // the old scene's chain
        sceneKeyAbs (s, 0);
    }
    // the pattern (absolute 0..63) for the chosen scene; no scene chosen = a plain pattern pick
    void pickPattern (int k)
    {
        if (chainLo >= 0) { chainLo = chainHi = chainAt = -1; logLine ("seq: chain cleared"); }
        pickQueue (k & 63);
    }
    void cancelSceneChoice() { if (waitScene >= 0) setMode (Mode::Steps); }
    void stayInScene() { cancelSceneChoice(); sceneKeyAbs (scene, pattern); }   // Push: a queued scene taken back
    // the centre readout, brief = the status bar, while a scene is chosen ("" = none)
    juce::String sceneChoiceText (bool brief = false) const
    {
        if (waitScene < 0) return {};
        const auto s = "SCENE " + juce::String (waitScene + 1).paddedLeft ('0', 2);
        if (brief && waitPattern >= 0) return s + " > PATTERN " + juce::String (waitPattern + 1).paddedLeft ('0', 2);
        return waitPattern < 0 ? s + ": PICK PATTERN" : s + " PATTERN " + juce::String (waitPattern + 1).paddedLeft ('0', 2) + " NEXT";
    }
    static constexpr int kStopSrc = -2;                          // [push2nav] fr.src / pendSrc: no steps (Push Stop Clip)
    // [push2nav] Push SHIFT + step pad: the SP-16 SHIFT + step copy / paste (stepKey) on any track and bar
    void copyPasteStepAt (int t, int s) { if (s >= 0 && s < patternLength() && s < seq::kMaxSteps) shiftCopyPaste (t & 15, s); }
    void endStepCopy() { if (copyValid) { copyValid = false; logLine ("seq: copy buffer cleared"); } }   // [fix163] SHIFT / Push Duplicate let go
    bool tracksLaunchPending() const { return fr.pend == FollowRun::Tracks; }
    double testNow = -1.0;                                      // [locks] Mac tests: the clock stepKey uses (< 0 = real time)
    static constexpr double kHoldNoToggle = 0.3;                // [locks] stock: an ON step held this long stays on (timer 300 ms)

    const seq::TrackSeqDefaults& trackDefaults (int t) const { return defs[scene][t]; }
    int trackShiftArea (int t) const { return shiftArea[scene][t]; }
    void setTrackDefaults (int t, const seq::TrackSeqDefaults& d)
    {
        defs[scene][t] = d; defsDirty[scene][t] = true; touched(); republish();
    }
    void setTrackShiftArea (int t, int a) { shiftArea[scene][t] = juce::jlimit (-1, 3, a); defsDirty[scene][t] = true; touched(); }

    // a step's lock by stock param id (kNoLock = none)
    int32_t stepParam (int t, int step, int id) const
    {
        const int32_t* w = pats[scene][pattern].r (t, step);
        return w != nullptr ? seq::paramGet (w, id) : seq::kNoLock;
    }
    // [seqmarks] StepData word 2 (stock: 0xf a new step; the TRACK MENU strip shades 0xb / 8 marks), 0 = no pattern
    int32_t stepFlags (int t, int step) const
    {
        const int32_t* w = pats[scene][pattern].r (t, step);
        return w != nullptr ? w[2] : 0;
    }
    int shownBar() const { return page; }                       // [seqmarks] bar shown on the step keys (0..3)
    bool stepIsOn (int t, int step) const
    {
        const int32_t* w = pats[scene][pattern].r (t, step);
        return w != nullptr && seq::stepOn (w);
    }
    void setStepParam (int t, int step, int id, int32_t v)
    {
        int32_t* w = editStep (t, step);
        const bool had = id >= 0 && id < seq::kParamIds && seq::wordValue (w[3 + id]) != seq::kNoLock;
        seq::paramSet (w, id, v);
        if (id >= 0 && id < seq::kParamIds && (! had || v == seq::kNoLock)) pats[scene][pattern].setLockMode (t, step, 3 + id, 0);   // [locks] a new / removed lock: STEP
        changed();
    }
    // ---- [midimixer] MIDI track MIXER locks of the shown pattern (k 0 VOLUME, 1 PAN, 2 SEND; wire 0..127, -1 none) ----
    int mixLock (int t, int step, int k, bool* latch = nullptr) const { return pats[scene][pattern].mixLock (t & 15, step, k, latch); }
    void setMixLock (int t, int step, int k, int v, bool latch = false)
    {
        editStep (t & 15, step);
        pats[scene][pattern].setMixLock (t & 15, step, k, v < 0 ? -1 : juce::jlimit (0, 127, v), latch);
        changed();
    }
    // ---- [locks] lock end modes (SeqCore.h LockMode) of the shown pattern; word = StepData word 3..37 ----
    int lockMode (int t, int step, int word) const { return pats[scene][pattern].lockMode (t & 15, step, word); }
    bool setLockMode (int t, int step, int word, int mode)
    {
        if (! seq::lockModeAllowed (word, mode)) return false;
        const int32_t* w = pats[scene][pattern].r (t & 15, step);
        if (mode != seq::kModeStep && (w == nullptr || seq::wordValue (w[word]) == seq::kNoLock)) return false;   // only on a lock
        editStep (t & 15, step);
        pats[scene][pattern].setLockMode (t & 15, step, word, mode);
        changed();
        logLine ("seq: track " + juce::String ((t & 15) + 1) + " step " + juce::String (step + 1) + " word " + juce::String (word)
                 + " lock mode " + seq::lockModeName (mode));
        return true;
    }
    // the next allowed mode (dir +1 / -1, wraps); returns the mode set, -1 = this lock has no modes / no lock there
    int cycleLockMode (int t, int step, int word, int dir)
    {
        if (seq::lockModeShift (word) < 0) return -1;
        const int32_t* w = pats[scene][pattern].r (t & 15, step);
        if (w == nullptr || seq::wordValue (w[word]) == seq::kNoLock) return -1;
        int m = lockMode (t, step, word);
        for (int i = 0; i < 3; ++i)
        {
            m = (m + (dir < 0 ? 2 : 1)) % 3;
            if (seq::lockModeAllowed (word, m)) break;
        }
        return setLockMode (t, step, word, m) ? m : -1;
    }

    // [fxframe] FX lock lanes (StepData words 26..37: FX1 = lanes 0..5, FX2 = 6..11) of the shown pattern. raw = the
    // clears the two flag bits).
    int32_t stepLane (int t, int step, int lane) const
    {
        const int32_t* sw = pats[scene][pattern].r (t, step);
        if (sw == nullptr || lane < 0 || lane >= 12) return seq::kNoLock;
        const int32_t w = sw[26 + lane];
        return (w & 0xff) == seq::kCcLaneId ? seq::kNoLock : seq::wordValue (w);        // [midicc34] a CC3 / CC4 word
    }
    // [midicc34] the shown pattern's raw words of one step (read only; nullptr = no steps yet). Mac tests.
    const int32_t* stepWords (int t, int step) const
    {
        return t < 0 || t >= seq::kTracks ? nullptr : pats[scene][pattern].r (t, step);
    }
    // [midicc34] MIDI CC3 / CC4 step locks (SeqCore.h kCcLaneId): lane 0..11 = CC3 PARAMETER1..6, CC4 PARAMETER1..6
    int32_t stepMidiLane (int t, int step, int lane) const
    {
        const int32_t* sw = t < 0 || t >= seq::kTracks ? nullptr : pats[scene][pattern].r (t, step);
        if (sw == nullptr || lane < 0 || lane >= 12) return seq::kNoLock;
        const int32_t w = sw[26 + lane];
        return (w & 0xff) == seq::kCcLaneId ? seq::wordValue (w) : seq::kNoLock;
    }
    void setStepMidiLane (int t, int step, int lane, int32_t v)
    {
        if (lane < 0 || lane >= 12) return;
        int32_t* w = editStep (t, step) + 26 + lane;
        *w = v == seq::kNoLock ? laneEmpty (lane) : (int32_t) ((((uint32_t) v & 0x3fffffu) << 8) | (uint32_t) seq::kCcLaneId);
        changed();
    }
    // [testerfix] a step's words back to a never-used step (stock's template, no locks) + its lock modes dropped
    void freshWords (int t, int s, int32_t* w)
    {
        seq::stepInit (w);
        pats[scene][pattern].clearStepModes (t & 15, s);   // lock modes + [midimixer] MIXER locks (sp16appMixLocks)
        instClear (scene, pattern, t & 15, s, 1);          // [instlocks] a clean step
        snapDirty |= 1u << (t & 15);
    }
    static int32_t laneEmpty (int lane) { return (int32_t) ((((uint32_t) seq::kNoLock & 0x3fffffu) << 8) | (uint32_t) (lane % 6)); }   // as stepInit
    void setStepLane (int t, int step, int lane, int32_t raw, int id)
    {
        if (lane < 0 || lane >= 12) return;
        int32_t* w = editStep (t, step) + 26 + lane;
        const bool had = (*w & 0xff) != seq::kCcLaneId && seq::wordValue (*w) != seq::kNoLock;
        *w = (int32_t) ((((uint32_t) raw & 0x3fffffu) << 8) | (uint32_t) (id & 0xff));
        if (! had || raw == seq::kNoLock) pats[scene][pattern].setLockMode (t, step, 26 + lane, 0);   // [locks] a new / removed lock: STEP
        changed();
    }
    // [sampleedit] TRIM: track t's START / LOOP START / LENGTH locks (ids 1..3, absolute frames) in every pattern of the
    // current scene (the scene whose track gets the new file) go through f (-1 = no lock; f may set -1 = remove).
    // Returns the steps changed.
    int remapRegionLocks (int t, const std::function<void (juce::int64&, juce::int64&, juce::int64&)>& f)
    {
        if (t < 0 || t >= seq::kTracks) return 0;
        int n = 0;
        for (auto& pt : pats[scene])
            if (pt.words != nullptr)
                for (int st = 0; st < pt.stored(); ++st)
                {
                    int32_t* w = pt.w (t, st);
                    juce::int64 v[3], o[3];
                    for (int k = 0; k < 3; ++k) { const int32_t x = seq::paramGet (w, k + 1); o[k] = v[k] = x == seq::kNoLock || x < 0 ? -1 : x; }
                    if (v[0] < 0 && v[1] < 0 && v[2] < 0) continue;
                    f (v[0], v[1], v[2]);
                    bool any = false;
                    for (int k = 0; k < 3; ++k)
                        if (v[k] != o[k])
                        {
                            seq::paramSet (w, k + 1, v[k] < 0 ? seq::kNoLock : (int32_t) v[k]);
                            if (v[k] < 0) pt.setLockMode (t, st, 4 + k, 0);
                            any = true;
                        }
                    if (any) { ++n; pt.dirty = true; hasStepsCache[scene][&pt - pats[scene]] = -1; snapDirty |= 1u << t; }
                }
        if (n > 0) changed();
        return n;
    }
    // [stockdiv] an FX parameter's stored values changed meaning (fx/FxTreeCore.h upgrade): track t's lock lane `lane`
    // (raw lock values, -1 = none) and motion lane `dest` (values, 0 = none) in every pattern of scene sc (the node's
    // scene, given by the caller) go through fLane / fMotion. Returns the locks + points changed.
    int remapFxValues (int sc, int t, int lane, int dest, const std::function<int32_t (int32_t)>& fLane, const std::function<float (float)>& fMotion)
    {
        if (t < 0 || t >= seq::kTracks || sc < 0 || sc >= kS) return 0;
        int n = 0;
        for (int k = 0; k < kS; ++k)
        {
            auto& pt = pats[sc][k];
            bool lk = false, mo = false;
            if (lane >= 0 && lane < 12 && pt.words != nullptr)
                for (int st = 0; st < pt.stored(); ++st)
                {
                    int32_t* w = pt.w (t, st) + 26 + lane;
                    if ((*w & 0xff) == seq::kCcLaneId || seq::wordValue (*w) == seq::kNoLock) continue;
                    const int32_t nv = fLane (seq::wordValue (*w));
                    if (nv == seq::wordValue (*w)) continue;
                    *w = (int32_t) ((((uint32_t) nv & 0x3fffffu) << 8) | ((uint32_t) *w & 0xffu));
                    lk = true; ++n;
                }
            if (dest != 0)
                if (auto* l = pt.motion.find (t, dest))
                    for (auto& v : l->pt)
                        if (! motion::isNone (v)) { const float nv = fMotion (v); if (nv != v) { v = nv; mo = true; ++n; } }
            if (lk) { pt.dirty = true; hasStepsCache[sc][k] = -1; snapDirty |= 1u << t; }
            if (mo) motionPatDirty (sc, k);
        }
        if (n > 0) changed();
        return n;
    }
    // stock: changing a slot's effect type clears that slot's locks (every pattern of the scene, UNVERIFIED: maybe all scenes)
    void clearLanes (int t, int slot)
    {
        if (slot < 0 || slot > 1) return;
        bool any = false;
        for (auto& pt : pats[scene])
            if (pt.words != nullptr)
                for (int st = 0; st < pt.stored(); ++st)
                    for (int k = 0; k < 6; ++k)
                    {
                        int32_t* w = pt.w (t, st) + 26 + slot * 6 + k;
                        if (seq::wordValue (*w) == seq::kNoLock) continue;
                        *w = (int32_t) ((((uint32_t) seq::kNoLock & 0x3fffffu) << 8) | ((uint32_t) *w & 0xffu));
                        pt.dirty = true; any = true; hasStepsCache[scene][&pt - pats[scene]] = -1; snapDirty |= 1u << t;
                    }
        if (any) changed();
    }

    // NOTE2..4 locks (ids 0x81..0x83) and CC1 PARAM3..6 / CC2 PARAM1..6 locks (ids 0x8d..0x96) go; NOTE / VELOCITY /
    // LENGTH, PITCH BEND (0x85) and AFTER TOUCH (0x87) locks stay. Stock does not remove those locks: it writes value 0
    // 0; emulator: a MIDI track whose NOTE2 / NOTE3 locks went through MIDI -> AS-1 still asked before SAMPLE). So the
    // locks stay, at 0 (NOTE2..4 OFF, CC value 0). Stock visits steps 0..62 only; we do all 64.
    // [plugnotes] a track leaves PLUGIN: our note-step words (SeqCore kPlugIvTag / kPlugLenTag) go in every pattern of the
    // scene (a SAMPLE track would read id 0x13 / 0x14 as GRAIN / WAVE locks); the root stays as the PITCH lock it is
    int clearPlugNoteWords (int t)
    {
        if (t < 0 || t >= seq::kTracks) return 0;
        int n = 0;
        for (int k = 0; k < kS; ++k)
        {
            auto& pt = pats[scene][k];
            if (pt.words == nullptr) continue;
            int nk = 0;
            for (int st = 0; st < pt.stored(); ++st)
            {
                int32_t* w = pt.w (t, st);
                if ((w[3 + seq::kPlugIvId] & 0xff) == seq::kPlugIvTag) { seq::paramSetRaw (w, seq::kPlugIvId, seq::kNoLock); ++nk; }
                if ((w[3 + seq::kPlugLenId] & 0xff) == seq::kPlugLenTag) { seq::paramSetRaw (w, seq::kPlugLenId, seq::kNoLock); ++nk; }
                if ((w[3 + seq::kPlugVelId] & 0xff) == seq::kPlugVelTag) { seq::paramSetRaw (w, seq::kPlugVelId, seq::kNoLock); ++nk; }
            }
            if (nk > 0) { patternEdited (scene, k); n += nk; }
        }
        if (n > 0) { edit (t); changed(); logLine ("seq: track " + juce::String (t + 1) + " left PLUGIN: " + juce::String (n) + " note-step words cleared"); }
        return n;
    }
    int clearMidiModeLocks (int t)
    {
        auto& pt = pats[scene][pattern];
        if (pt.words == nullptr || t < 0 || t >= seq::kTracks) return 0;
        int n = 0;
        for (int st = 0; st < pt.stored(); ++st)
        {
            int32_t* w = pt.w (t, st);
            for (int slot = 1; slot <= 0x16; ++slot)
            {
                if ((slot > 3 && slot < 0x0d) || seq::wordValue (w[3 + slot]) == seq::kNoLock) continue;
                if (seq::wordValue (w[3 + slot]) == 0) continue;
                w[3 + slot] = (int32_t) ((uint32_t) w[3 + slot] & 0xc00000ffu);       // value 0, the lock stays
                ++n;
            }
            for (int k = 26; k < seq::kWords; ++k)                                  // [midicc34] CC3 / CC4: as CC1 / CC2
                if ((w[k] & 0xff) == seq::kCcLaneId && seq::wordValue (w[k]) != seq::kNoLock && seq::wordValue (w[k]) != 0)
                { w[k] = (int32_t) ((uint32_t) w[k] & 0xc00000ffu); ++n; }
        }
        if (n > 0) { edit (t); changed(); }
        return n;
    }

    // [miditracks] the MIDI-only step locks of track t in the current scene's patterns: every lock except NOTE (word 3,
    // = sample PITCH) and VELOCITY (word 7, = sample VELOCITY); counted, and removed when `clear`. Stock (emulator
    // 2026-11-26, mt_tt_*): a MIDI / AS-1 track with such locks asks "Parameters will be lost." before SAMPLE / THRU, a
    // NOTE-only lock does not ask; on OK, NOTE + VELOCITY locks stayed, LENGTH / NOTE2 were gone. UNVERIFIED: whether
    int trackLocks (int t, bool clear)
    {
        if (t < 0 || t >= seq::kTracks) return 0;
        int n = 0;
        for (int k = 0; k < kS; ++k)                                  // [songx] all 64 patterns
        {
            auto& pt = pats[scene][k];
            if (pt.words == nullptr) continue;
            for (int st = 0; st < pt.stored(); ++st)
            {
                int32_t* w = pt.w (t, st);
                for (int slot = 1; slot < seq::kParamIds; ++slot)
                {
                    if (slot == 4 || seq::wordValue (w[3 + slot]) == seq::kNoLock) continue;
                    ++n;
                    if (! clear) continue;
                    w[3 + slot] = (int32_t) (((uint32_t) w[3 + slot] & 0xc00000ffu) | (((uint32_t) seq::kNoLock & 0x3fffffu) << 8));
                    pt.dirty = true; hasStepsCache[scene][k] = -1; snapDirty |= 1u << t;
                }
                for (int j = 0; j < 12; ++j)                                       // [midicc34] CC3 / CC4 lane locks
                {
                    int32_t& lw = w[26 + j];
                    if ((lw & 0xff) != seq::kCcLaneId) continue;
                    if (seq::wordValue (lw) != seq::kNoLock) ++n;                   // (an emptied 0xff word: no lock)
                    if (! clear) continue;
                    lw = laneEmpty (j);                                            // stock's empty lane word again
                    pt.dirty = true; hasStepsCache[scene][k] = -1; snapDirty |= 1u << t;
                }
            }
        }
        if (clear && n > 0) { ++editGen; changed(); }
        return n;
    }

    // [midiguides] a MIDI track's lock (id 0..0x16) tagged with stock's MIDI id byte 0x80 | id (as setStepChord)
    void setStepMidiParam (int t, int step, int id, int32_t v)
    {
        if (id < 0 || id >= seq::kParamIds) return;
        int32_t* w = editStep (t, step) + 3 + id;
        *w = (int32_t) (((uint32_t) *w & 0xc0000000u) | (((uint32_t) v & 0x3fffffu) << 8) | (uint32_t) (0x80 | id));
        changed();
    }
    // [pads] 1.61 probability / trig condition (PadCore.h): step value = id 0x16 (word 25), track default in memory.
    // Sample tracks only (on MIDI tracks word 25 is a MIDI lock).
    // [stockgaps] MIDI / AS-1 (user 2026-12-01): word 25 is a MIDI lock there, so the step's value is kept with the MIDI
    // MIXER locks (entry k = kMidiProbK, value 1..45; our sp16appMixLocks property - stock never sees it)
    static constexpr int kMidiProbK = 3;
    int stepProb (int t, int step) const
    {
        if (! isSampleTrack (scene, t & 15)) { const int v = pats[scene][pattern].mixLock (t & 15, step, kMidiProbK); return v < 0 ? 0 : pads::probClean (v); }
        const int32_t v = stepParam (t, step, 0x16); return pads::probClean (v == seq::kNoLock ? 0 : v);
    }
    void setStepProb (int t, int step, int v)
    {
        if (! isSampleTrack (scene, t & 15)) { setMixLock (t, step, kMidiProbK, v <= 0 ? -1 : juce::jlimit (1, pads::kProbAlways, v)); return; }
        setStepParam (t, step, 0x16, v <= 0 ? seq::kNoLock : juce::jlimit (1, pads::kProbAlways, v));   // none = stock's empty word
    }
    int trackProb (int t) const { return defs[scene][t].prob; }
    void setTrackProb (int t, int v) { defs[scene][t].prob = juce::jlimit (0, pads::kProbMaxEdit, v); probDirty = true; touched(); republish(); }
    // [pads] MIDI chord entry: write a step's notes (UNVERIFIED layout: MIDI ids 0x80..0x83 in words 3..6 = NoteNum,
    // Note2..4 as intervals, 0 = OFF; SP16_CHORDREC_BUILD.md selectors 0xffffff80..83)
    void setStepChord (int t, int step, uint8_t root, const int8_t iv[3], int velocity)
    {
        if (held < 0 && recording && engine.isPlaying()) recUndoPoint();   // [stockgaps] a REC'd chord (SCALE pads)
        int32_t* w = editStep (t, step);
        if (! seq::stepOn (w)) { freshWords (t, step, w); seq::stepSetOn (w, t, step); }   // [testerfix] new = clean
        if (plugTrack (t)) { plugWrite (t, w, root, iv, velocity, -1); changed(); return; }   // [plugnotes] PITCH + our words
        auto put = [w] (int k, int32_t v) { w[3 + k] = (int32_t) (((uint32_t) w[3 + k] & 0xc0000000u) | (((uint32_t) v & 0x3fffffu) << 8) | (uint32_t) (0x80 + k)); };
        put (0, root);
        for (int k = 0; k < 3; ++k) put (1 + k, iv[k]);
        if (velocity > 0) put (4, juce::jlimit (1, 127, velocity));        // UNVERIFIED: MIDI velocity = id 0x84 (word 7)
        changed();
        logLine ("seq: track " + juce::String (t + 1) + " step " + juce::String (step + 1) + " chord " + juce::String (root)
                 + " +" + juce::String (iv[0]) + " +" + juce::String (iv[1]) + " +" + juce::String (iv[2]));
    }
    // ---- [plugnotes] note data of a step on a MIDI / AS-1 track (stock MIDI ids) or a PLUGIN track (SeqCore kPlugIvId:
    // root = PITCH lock, intervals / LENGTH in our words). id as the NOTE page's locks: 0 NOTE, 1..3 NOTE2..4, 4 VELOCITY,
    // 6 LENGTH. kNoLock = none (a PLUGIN step that is no note step yet: NOTE from its PITCH lock, the rest none).
    bool plugTrack (int t) const
    {
        if (project == nullptr) return false;
        auto td = project->tree.getChildWithName ("SceneData" + juce::String (scene)).getChildWithName ("TrackData" + juce::String (t & 15));
        return ttype::isPluginLike (ttype::of (td));                       // [instpads] INSTRUMENT tracks too
    }
    int trackCents (int t) const
    {
        if (project == nullptr) return 0;
        auto td = project->tree.getChildWithName ("SceneData" + juce::String (scene)).getChildWithName ("TrackData" + juce::String (t & 15));
        return (int) td.getChildWithName ("PlaybackData").getProperty ("pitchCent", 0);
    }
    // [plugnotes] CH: a PLUGIN note step's channel lock, 1..16 (= CLAP channel 0..15); none = the track's CHANNEL
    static constexpr int kNoteCh = 0x100;
    int trackPlugCh (int t) const                                       // the track's CHANNEL, CLAP 0..15 (sp16xPluginCh 1..16)
    {
        if (project == nullptr) return 0;
        auto td = project->tree.getChildWithName ("SceneData" + juce::String (scene)).getChildWithName ("TrackData" + juce::String (t & 15));
        return juce::jlimit (1, 16, (int) td.getProperty ("sp16xPluginCh", 1)) - 1;
    }
    // [instpads] the channel the player's notes use now: the part picked on the instrument's screen, else CHANNEL
    int playPlugCh (int t) const { const int c = engine.playChannel (t & 15); return c != engine.pluginChannel (t & 15) ? c : trackPlugCh (t); }
    // [instpads] a NEW plain step while another part is picked: a CH lock on that part, else it would play on CHANNEL. It
    // stays what a plain step is (key 60 + PITCH, one step long, full velocity unless it has its own)
    void lockPlayPart (int t, int32_t* w)
    {
        if (! plugTrack (t) || seq::stepNoteless (w[2])) return;
        const int c = playPlugCh (t);
        if (c == trackPlugCh (t)) return;
        auto ps = seq::plugRead (w);
        if (! ps.note) { ps.note = true; ps.lenQ = 4; if (seq::paramGet (w, 4) == seq::kNoLock) ps.vel12 = 4095; }
        ps.chLock = true;
        for (auto& x : ps.ch) x = (uint8_t) c;
        seq::plugWriteWords (w, ps);
    }
    int32_t noteParam (int t, int step, int id) const
    {
        if (id == kNoteCh)
        {
            if (! plugTrack (t)) return seq::kNoLock;
            const int32_t* w = pats[scene][pattern].r (t, step);
            if (w == nullptr) return seq::kNoLock;
            const auto ps = seq::plugRead (w);
            return ps.note && ps.chLock ? ps.ch[0] + 1 : seq::kNoLock;
        }
        if (! plugTrack (t)) return stepParam (t, step, id);
        const int32_t* w = pats[scene][pattern].r (t, step);
        if (w == nullptr) return seq::kNoLock;
        const auto ps = seq::plugRead (w);
        if (id == 0) { const int32_t p = seq::paramGet (w, 0); return ps.note || p != seq::kNoLock ? seq::plugRootOf (p, trackCents (t)) : seq::kNoLock; }
        if (id >= 1 && id <= 3) return ps.note ? ps.iv[id - 1] : seq::kNoLock;
        if (id == 6) return ps.note && ps.lenQ > 0 ? ps.lenQ : seq::kNoLock;
        return seq::paramGet (w, id);
    }
    // [plugnotes] a PLUGIN note step's full extras (channels, 12-bit velocity, FINE), tests / CAPTURE
    seq::PlugStep plugStep (int t, int step) const
    {
        const int32_t* w = pats[scene][pattern].r (t, step);
        return w != nullptr ? seq::plugRead (w) : seq::PlugStep {};
    }
    void setNoteParam (int t, int step, int id, int32_t v)
    {
        if (id == kNoteCh && ! plugTrack (t)) return;
        if (! plugTrack (t)) { setStepMidiParam (t, step, id, v); return; }
        int32_t* w = editStep (t, step);
        auto ps = seq::plugRead (w);
        ps.note = true;
        const int root = seq::plugRootOf (seq::paramGet (w, 0), trackCents (t));
        if (id == kNoteCh)                                              // CH lock: every note of the step on that channel
        {
            ps.chLock = v != seq::kNoLock;
            for (auto& c : ps.ch) c = (uint8_t) (ps.chLock ? juce::jlimit (1, 16, (int) v) - 1 : 0);
            plugWrite (t, w, (uint8_t) root, ps);
            changed();
            return;
        }
        if (id == 0) plugWrite (t, w, (uint8_t) juce::jlimit (0, 127, (int) v), ps);
        else if (id >= 1 && id <= 3) { ps.iv[id - 1] = (int8_t) juce::jlimit (-64, 63, (int) v); plugWrite (t, w, (uint8_t) root, ps); }
        else if (id == 6) { ps.lenQ = v == seq::kNoLock ? 0 : juce::jlimit (1, 4095, (int) v); plugWrite (t, w, (uint8_t) root, ps); }
        else if (id == 4) { seq::paramSet (w, 4, v == seq::kNoLock ? v : juce::jlimit (1, 127, (int) v)); if (ps.note) { ps.vel12 = 0; plugWrite (t, w, (uint8_t) root, ps); } }   // a hand-set VELOCITY wins
        else seq::paramSet (w, id, v);
        changed();
    }
    // a PLUGIN note step's words: root as the PITCH lock, our words (SeqCore PlugStep), velocity (id 4, 7-bit as stock's
    // sample velocity) when > 0
    void plugWrite (int t, int32_t* w, uint8_t root, const seq::PlugStep& ps, int velocity = -1)
    {
        seq::paramSet (w, 0, seq::plugPitchOf (root, trackCents (t)));
        seq::plugWriteWords (w, ps);
        if (velocity > 0) seq::paramSet (w, 4, juce::jlimit (1, 127, velocity));
    }
    // pads / MIDI IN / REC / held-step SCALE pads: the step's CH lock = the part played (screen's part / CHANNEL)
    void plugWrite (int t, int32_t* w, uint8_t root, const int8_t iv[3], int velocity, int32_t lenQ)
    {
        seq::PlugStep ps; ps.note = true;
        if (seq::plugNoteStep (w)) ps.lenQ = seq::plugRead (w).lenQ;
        ps.chLock = true;
        for (auto& c : ps.ch) c = (uint8_t) playPlugCh (t);               // [instpads] the part that was played
        for (int k = 0; k < 3; ++k) ps.iv[k] = iv[k];
        if (lenQ != seq::kNoLock && lenQ >= 1) ps.lenQ = juce::jlimit (1, 4095, (int) lenQ);
        plugWrite (t, w, root, ps, velocity);
    }
    // [plugnotes] CAPTURE (PluginNotes.h): one captured note onto step `s` of track t of the shown pattern. A new step gets
    // OFFSET units `off` + FINE (sixteenths of a unit), the velocity (7-bit in id 4 for stock, 12-bit in our word), the
    // note's CLAP channel and length (quarter steps). Overdub: a note on a step that has notes joins its chord (up to 4
    // notes, MIDI IN REC's buildChord; each keeps its channel); the step keeps its time and velocity.
    void captureNote (int t, int s, int off, int fine, uint8_t key, double vel01, int channel, int lenQ)
    {
        if (project == nullptr) return;
        int32_t* w = editStep (t & 15, s);
        uint8_t all[8], allCh[8]; int na = 0;
        const bool had = seq::stepOn (w) && seq::plugNoteStep (w);
        seq::PlugStep ps;
        if (had)
        {
            ps = seq::plugRead (w);
            const int r = seq::plugRootOf (seq::paramGet (w, 0), trackCents (t));
            if (! ps.chLock) for (auto& c : ps.ch) c = (uint8_t) trackPlugCh (t);   // no CH lock: they played on the track's CHANNEL
            if (r >= 0 && r <= 127) { all[na] = (uint8_t) r; allCh[na++] = ps.ch[0]; }
            for (int k = 0; k < 3; ++k) if (ps.iv[k] != 0 && r + ps.iv[k] >= 0 && r + ps.iv[k] <= 127) { all[na] = (uint8_t) (r + ps.iv[k]); allCh[na++] = ps.ch[k + 1]; }
        }
        else { freshWords (t & 15, s, w); seq::stepSetOn (w, t & 15, s); }
        bool dup = false; for (int k = 0; k < na; ++k) dup = dup || (all[k] == key && allCh[k] == (channel & 15));
        if (! dup) { all[na] = key; allCh[na++] = (uint8_t) (channel & 15); }
        uint8_t root; int8_t iv[3] { 0, 0, 0 };
        if (pads::buildChord (all, na, root, iv) <= 0) return;
        auto chOf = [&] (int k) { for (int i = 0; i < na; ++i) if (all[i] == k) return allCh[i]; return (uint8_t) 0; };
        seq::stepSetOn (w, t & 15, s);
        ps.note = true; ps.chLock = true;                               // the plug-in's own channels, as a CH lock
        for (int k = 0; k < 3; ++k) ps.iv[k] = iv[k];
        ps.ch[0] = chOf (root);
        for (int k = 0; k < 3; ++k) ps.ch[k + 1] = iv[k] != 0 ? chOf (root + iv[k]) : 0;
        ps.lenQ = juce::jlimit (1, 4095, juce::jmax (had ? ps.lenQ : 1, lenQ));
        int v7 = -1;
        if (! had)
        {
            ps.vel12 = juce::jlimit (1, 4095, (int) std::lround (vel01 * 4095.0));
            v7 = juce::jlimit (1, 127, (int) std::lround (vel01 * 127.0));
            ps.fine = off == 0 && fine == 0 ? 0 : juce::jlimit (-8, 7, fine);
            seq::paramSet (w, 10, off == 0 && ps.fine == 0 ? seq::kNoLock : juce::jlimit (-seq::kOffsetMax, seq::kOffsetMax, off));
        }
        plugWrite (t, w, root, ps, v7);
        changed();
    }
    // [multitrack] CAPTURE SPLIT BY CH: a captured note written onto a MIDI track (a NOTES TO part) as a stock MIDI note
    // step (NOTE + NOTE2..4 intervals, VELOCITY, LENGTH in quarter steps, OFFSET units; the MIDI ids as freeze writes
    // them), so stock and other apps play it as an ordinary MIDI step. Overdub: a note on a step with notes joins its
    // chord (up to 4, buildChord); the step keeps its time, velocity; the longer LENGTH wins. No FINE / 12-bit velocity /
    // channel on a MIDI step (those stay PLUGIN-track features).
    void captureMidiNote (int t, int s, int off, uint8_t key, int vel7, int lenQ)
    {
        if (project == nullptr) return;
        int32_t* w = editStep (t & 15, s);
        auto get = [w] (int k) { return seq::paramGetRaw (w, k); };
        uint8_t all[8]; int na = 0;
        const bool had = seq::stepOn (w) && get (0) != seq::kNoLock && (w[3] & 0xff) == 0x80;
        int lenWas = 1;
        if (had)
        {
            const int r = get (0);
            if (r >= 0 && r <= 127) all[na++] = (uint8_t) r;
            for (int k = 1; k < 4; ++k) if (const int iv = get (k); iv != seq::kNoLock && iv != 0 && r + iv >= 0 && r + iv <= 127) all[na++] = (uint8_t) (r + iv);
            if (const int l = get (6); l != seq::kNoLock && l >= 1) lenWas = l;
        }
        else { freshWords (t & 15, s, w); seq::stepSetOn (w, t & 15, s); }
        bool dup = false; for (int k = 0; k < na; ++k) dup = dup || all[k] == key;
        if (! dup) all[na++] = key;
        uint8_t root; int8_t iv[3] { 0, 0, 0 };
        if (pads::buildChord (all, na, root, iv) <= 0) return;
        seq::stepSetOn (w, t & 15, s);
        auto put = [w] (int k, int32_t v) { w[3 + k] = (int32_t) (((uint32_t) w[3 + k] & 0xc0000000u) | (((uint32_t) v & 0x3fffffu) << 8) | (uint32_t) (0x80 + k)); };
        put (0, root);
        for (int k = 0; k < 3; ++k) put (1 + k, iv[k]);
        put (6, juce::jlimit (1, 4096, juce::jmax (lenWas, lenQ)));
        if (! had)
        {
            put (4, juce::jlimit (1, 127, vel7));
            if (off != 0) seq::paramSetRaw (w, 10, juce::jlimit (-seq::kOffsetMax, seq::kOffsetMax, off));
        }
        changed();
    }
    void captureUndoPoint() { recUndoPoint(); }

    // [pads] the step a REC'd pad would land on now (same rounding as padHit), -1 when not recording
    int recordStep() const { return recordStepOf (model.selected & 15); }
    // [quantfx3] the step a REC'd hit on track t lands on now (MIDI IN notes record on their own track), -1 = not recording
    int recordStepOf (int t) const
    {
        if (! recording || ! engine.isPlaying() || project == nullptr) return -1;
        int s = 0, off = 0;
        recPlace (t & 15, s, off);                                       // [polylong] the track's own loop
        return s;
    }
    // [quantfx3] live quantize: the next REC writes go on this decided point (16ths, LiveQuant Decision::point) / at
    // this position; -1 = from the engine's position now. Set around one hit by PadModes.
    void setRecPoint (double point, double pos) { recAt = point; recPos = pos; }
    // [plugnotes] CAPTURE: where a note heard at sequencer position `pos` (16ths) lands on track t - the same rule REC
    // uses for a live hit (QUANTIZE: the stock live-quantize point; OFF: nearest step + OFFSET units in `off`)
    int placeAt (int t, double pos, int& off)
    {
        const double a = recAt, p = recPos;
        recAt = -1.0; recPos = pos;
        int s = 0; off = 0;
        recPlace (t & 15, s, off);
        recAt = a; recPos = p;
        return s;
    }
    int quantPerBeat() const { return kQuant[quant].perBeat; }

    // SHIFT knob on TRACK MENU > SEQUENCE: rotate the track's steps by one inside SHIFT AREA (ALL = the pattern,
    // BAR n = those 16 steps). UNVERIFIED: stock's exact SHIFT AREA choices.
    void shiftTrack (int t, int dir)
    {
        const int area = shiftArea[scene][t];
        const auto& pp = pats[scene][pattern];
        const int len = patternLength();
        // [polylong] ALL = the track's own loop (start .. start + length; the pattern when it has none)
        const int a0 = area < 0 ? pp.loopStart (t) : area * 16, a1 = area < 0 ? pp.loopStart (t) + pp.loopLen (t) : juce::jmin (len, area * 16 + 16);
        if (a1 - a0 < 2) return;
        edit (t);
        auto& pt = pats[scene][pattern];
        std::vector<std::array<int32_t, seq::kWords>> tmp ((size_t) seq::kMaxSteps);
        for (int s = a0; s < a1; ++s) std::memcpy (tmp[(size_t) s].data(), pt.w (t, s), sizeof (int32_t) * seq::kWords);
        for (int s = a0; s < a1; ++s)
        {
            const int from = a0 + ((s - a0 - dir) % (a1 - a0) + (a1 - a0)) % (a1 - a0);
            int32_t* w = pt.w (t, s);
            std::memcpy (w, tmp[(size_t) from].data(), sizeof (int32_t) * seq::kWords);
            if (seq::stepOn (w)) seq::stepSetOn (w, t, s);
        }
        changed();
        logLine ("seq: track " + juce::String (t + 1) + " shifted " + (dir > 0 ? "right" : "left"));
    }

    // ---- [songx] BANKS + FOLLOW ACTIONS (FollowCore.h) -------------------------------------------------------
    static char bankLetter (int b) { return (char) ('A' + (b & 3)); }
    int sceneBankShown() const { return sceneBank; }
    int patternBankShown() const { return patBank; }
    void showSceneBank (int b) { sceneBank = b & 3; }
    void showPatternBank (int b) { patBank = b & 3; }
    // a scene of banks B-D that has no node yet: the shell creates it (tree + tracks), true = it exists now
    std::function<bool (int)> ensureScene;
    std::function<void()> onFollowStop;                  // a follow STOP ended the transport (the shell stops)
    // a SCENE follow action chose scene s (one pass before the switch): ON DEMAND loading preloads it
    // (Shell: ProjectService::preloadHint). [integrate] the hand-over then waits for its samples (fr.waitScene)
    std::function<void (int)> onFollowScene;
    // [lookahead] ON DEMAND: the scenes the live scene's SCENE follow chain goes to next, (scene, seconds from the scene's
    // start), and 2 bars in seconds (Shell: ProjectService::setLookahead source 1). Sent on a scene change, at PLAY and
    // when a scene rule changes; empty while the arrangement plays (it is the plan then).
    std::function<void (const std::vector<std::pair<int, double>>&, double)> onFollowAhead;
    // NEXT / PREV / FIRST / LAST / GOTO are followed hop by hop (CHANCE below 100 too: still the likely next scene) until
    // OFF / STOP, a scene already in the chain, or 16 hops. RANDOM / OTHER: their candidates when there are at most 2
    // (both fit the look-ahead), else nothing more: the pick is not known ahead, and a follow hand-over to a scene still
    // loading waits whole passes for its samples (fr.waitScene) - late, but never silent tracks. frng is not touched.
    void followAhead()
    {
        if (! onFollowAhead) return;
        std::vector<std::pair<int, double>> c;
        const double bpm = engine.getTempo() > 1.0 ? engine.getTempo() : 120.0;
        if (! arrangementActive && project != nullptr && sceneRules[scene & 63].on() && sceneRules[scene & 63].act != follow::Stop)
        {
            const uint64_t used = usedScenes();
            follow::Rng scratch;
            int s = scene;
            double t = 0.0;
            for (int hop = 0; hop < 16; ++hop)
            {
                const auto& r = sceneRules[s & 63];
                if (! r.on() || r.act == follow::Stop) break;
                const int len = std::max (1, patternLengthOf (s, pattern));
                const double passes = r.bars ? std::max (1.0, std::ceil (r.count * 16.0 / len - 1e-9)) : (double) r.count;
                t += passes * len * 15.0 / bpm;
                if (r.act == follow::Random || r.act == follow::Other)
                {
                    const int b0 = (s / follow::kBankSize) * follow::kBankSize;
                    std::vector<int> cand;
                    for (int i = b0; i < b0 + follow::kBankSize; ++i)
                        if ((used >> i & 1u) != 0 && ! (r.act == follow::Other && i == s) && i < project->numScenes) cand.push_back (i);
                    if (cand.size() <= 2) for (int i : cand) c.emplace_back (i, t);
                    break;
                }
                const int nxt = follow::pick (r, s, s, used, scratch);
                if (nxt < 0 || nxt == scene || nxt >= project->numScenes) break;
                bool seen = false;
                for (auto& x : c) seen = seen || x.first == nxt;
                if (seen) break;
                c.emplace_back (nxt, t);
                s = nxt;
            }
        }
        onFollowAhead (c, 8.0 * 60.0 / bpm);
    }
    follow::Rule patternRule (int s, int k) const { return pats[s & 63][k & 63].rule; }
    void setPatternRule (int s, int k, const follow::Rule& r)
    {
        auto& pt = pats[s & 63][k & 63];
        if (pt.rule == r) return;
        pt.rule = r; pt.ruleDirty = true; touched();
        logLine ("seq: follow pattern " + juce::String ((s & 63) + 1) + "-" + juce::String ((k & 63) + 1) + " " + follow::actName (r.act)
                 + " x" + juce::String (r.count) + " " + juce::String (r.chance) + "%" + (r.act == follow::Goto ? " -> " + juce::String (r.target + 1) : juce::String()));
    }
    follow::Rule sceneRule (int s) const { return sceneRules[s & 63]; }
    void setSceneRule (int s, const follow::Rule& r)
    {
        if (sceneRules[s & 63] == r) return;
        sceneRules[s & 63] = r; sceneRuleDirty[s & 63] = true; touched();
        followAhead();                                                   // [lookahead]
        logLine ("seq: follow scene " + juce::String ((s & 63) + 1) + " " + follow::actName (r.act) + " x" + juce::String (r.count)
                 + (r.bars ? " bars " : " plays ") + juce::String (r.chance) + "%" + (r.act == follow::Goto ? " -> " + juce::String (r.target + 1) : juce::String()));
    }
    follow::Rule trackRule (int s, int k, int t) const
    {
        const auto& pt = pats[s & 63][k & 63];
        return pt.trules != nullptr ? pt.trules[t & 15] : follow::Rule();
    }
    void setTrackRule (int s, int k, int t, follow::Rule r)
    {
        if (r.act == follow::Stop) r.act = follow::Off;                  // tracks: no STOP
        auto& pt = pats[s & 63][k & 63];
        if (trackRule (s, k, t) == r) return;
        if (pt.trules == nullptr) pt.trules.reset (new follow::Rule[16]);
        pt.trules[t & 15] = r; pt.ruleDirty = true; touched();
        logLine ("seq: follow track " + juce::String ((t & 15) + 1) + " of pattern " + juce::String ((s & 63) + 1) + "-" + juce::String ((k & 63) + 1)
                 + " " + follow::actName (r.act) + " x" + juce::String (r.count) + " " + juce::String (r.chance) + "%");
    }
    int trackSource (int t) const { return fr.src[t & 15] == kStopSrc ? kStopSrc : fr.src[t & 15] < 0 ? pattern : fr.src[t & 15]; }   // the pattern track t plays now ([push2nav] kStopSrc = stopped)
    bool followPending() const { return fr.pend != FollowRun::None; }
    void setFollowSeed (uint32_t seed) { frng.s = seed != 0 ? seed : 1u; }                     // tests

    // ---- panel ------------------------------------------------------------------------------------------------
    // Buttons the sequencer owns (after the page declined them). Returns true when handled.
    bool button (const char* n, bool down, bool shift)
    {
        const int step = stepIndex (n), bar = barIndex (n);
        if (step >= 0) { stepKey (step, down, shift); return true; }
        if (bar >= 0) { if (down) barKey (bar); return true; }
        if (! std::strcmp (n, "shift"))
        {
            if (! down) endStepCopy();
            if (down) lenShiftFresh = true;                     // [testerfix] a NEW SHIFT press counts in LENGTH modes
            return false;                                       // pages read SHIFT too
        }
        if (! std::strcmp (n, "pattern"))
        {   // [pads audit] stock (emu): plain PATTERN toggles PATTERN mode on RELEASE, and not at all when a pad cleared a
            // track while it was held (PATTERN + pad, clearTrackSteps); SHIFT + PATTERN (1.63 LENGTH) stays on press
            if (down)
            {
                patternUsedAsModifier = false;
                if (waitScene >= 0)
                {   // [scenekeys] stock: PATTERN does nothing while a scene waits; ours: SHIFT + PATTERN = the next bank
                    patternShiftPress = true;
                    if (shift) { patBank = (patBank + 1) % follow::kBanks; logLine (juce::String ("seq: pattern bank ") + bankLetter (patBank)); }
                    return true;
                }
                if (shift)
                {
                    patternShiftPress = true;
                    // [lengthfix] user 2026-11-30: one rule on every page: SHIFT + PATTERN = LENGTH (stock), again = TRACK
                    // LENGTH (the selected track's loop; ours), a third time = back to STEP. Stock (emulator 1.60) leaves
                    // LENGTH on the second press. SHIFT may stay held or be released between the presses (`shift` is
                    // the live SHIFT state, not lenShiftFresh).
                    setMode (mode == Mode::Length ? Mode::TrackLength : mode == Mode::TrackLength ? Mode::Steps : Mode::Length);
                    lenShiftFresh = false;                     // [testerfix] the SHIFT that entered LENGTH is not SHIFT + BAR
                }
                else patternShiftPress = false;
            }
            else if (! patternShiftPress && ! patternUsedAsModifier && waitScene < 0) setMode (mode == Mode::Pattern ? Mode::Steps : Mode::Pattern);
            return true;
        }
        if (! down && ! std::strcmp (n, "rec") && recHold)
        {   // [motionswitch] let go: the moves of this hold end
            recHold = false;
            if (recHoldUsed) { recHoldUsed = false; motionFinishAll (motionNow(), false); logLine ("seq: REC let go"); }
            return false;
        }
        if (! down) return false;
        if (! std::strcmp (n, "scene"))
        {   // [songx] SHIFT + SCENE: the next scene bank (A > B > C > D > A), SCENE mode shown
            if (shift) { sceneBank = (sceneBank + 1) % follow::kBanks; logLine (juce::String ("seq: scene bank ") + bankLetter (sceneBank)); setMode (Mode::Scene); lastStep = -2; return true; }
            if (waitScene >= 0) { setMode (Mode::Steps); return true; }      // [scenekeys] stock: SCENE again = the choice cleared
            setMode (mode == Mode::Scene ? Mode::Steps : Mode::Scene); return true;
        }
        if (! std::strcmp (n, "rec") && shift)
        {   // [stockgaps] SHIFT + REC = undo the live recording (stock prj::UndoManager); REC stays as it is
            undoRecording();
            return true;
        }
        if (! std::strcmp (n, "rec"))
        {
            recHold = true; recHoldUsed = false; recHoldAt = motionNow(); recWas = recording;   // [motionswitch]
            motionHinted = false;
            recording = ! recording;
            if (! recording) motionFinishAll (motionNow(), false);     // [motionrec]
            if (recording) undo.armed = false;                          // [stockgaps] a new REC: the next hit takes the point
            model.recording = recording;
            if (repaintHeader) repaintHeader();
            logLine (recording ? "seq: REC on" : "seq: REC off");
            return true;
        }
        return false;
    }

    // ---- [stockgaps] SHIFT + REC: undo the live (dynamic) recording. Stock 1.60 (prj::UndoManager: setUndoablePoint
    // 2026-12-01 (mastress, pads on tracks 1 / 2): ONE level (a second SHIFT + REC does nothing); it takes back every
    // hit since REC was switched on - across passes, and across STOP / PLAY - but not hits from before a REC off / on;
    // after an undo with REC still on, the next hit takes a new point; works while playing (keeps playing, REC stays
    // on) and stopped. Ours: the point = the pattern as it was just before the first hit written after REC on (stock's
    // own moment is not known: same result). Ours also carries the extras of the pattern (bars 5-16, per-track LENGTH /
    // RATE / RESET, lock end modes, MIDI MIXER locks). UNVERIFIED: whether a step-key edit or a pattern switch between
    // the hits and SHIFT + REC changes stock's point (ours: the point stays, the undo restores its own pattern).
    // ---- [motionrec] recording state + publishing (UI thread) ----
    struct MTouch
    {
        int state = 0;                                         // 0 free, 1 moving, 2 ended (live flag clears at clearAt)
        int t = -1, dest = 0, s = -1, k = -1;
        float v = 0, lastV = 0;
        double moved = -1e9, lastT = -1e9, clearAt = 0;
        int lastIdx = -1;
    };
    MTouch mtouch[12];                                         // [striprec] 8 -> 12: 8 USER strip rows + knobs
    struct MOverride { int t, dest; long pass; };
    std::vector<MOverride> moverride;                          // [motionrec] lanes the knob took over (REC off)
    bool motionPub[follow::kSlots][follow::kSlots] {};                               // a table is published for (s, k)
    std::vector<int> motionDirtyKeys;
    std::vector<std::pair<uint32_t, const motion::Snap*>> motionRetired;
    bool motionFullLogged = false;
    bool recHold = false, recHoldUsed = false, recWas = false, motionHinted = false;   // [motionswitch] REC is down; a knob moved meanwhile; REC before it
    double recHoldAt = 0.0;
    double motionNow() const { return testNow >= 0.0 ? testNow : juce::Time::getMillisecondCounterHiRes() / 1000.0; }
    void motionMark (int s, int k)
    {
        s &= 63; k &= 63;
        if (! pats[s][k].motion.any() && ! motionPub[s][k]) return;
        const int key = s * 64 + k;
        if (std::find (motionDirtyKeys.begin(), motionDirtyKeys.end(), key) == motionDirtyKeys.end()) motionDirtyKeys.push_back (key);
    }
    void motionPatDirty (int s, int k)                         // lanes edited: saved later + published now
    {
        auto& pt = pats[s & 63][k & 63];
        if (pt.words == nullptr) { pt.words = std::make_unique<seq::PatternWords>(); pt.words->clear(); }   // a node with Steps
        pt.dirty = true; touched();
        motionMark (s, k);
        motionFlush();
    }
    // the slot (step x kRes + part) track t plays now on the shown pattern, -1 = none
    int motionSlotNow (int t) const
    {
        const auto& pt = pats[scene][pattern];
        const double pos = motion::trackPos (engine.trackPhaseBeats(), trackPlayOf (pt, t), pt.length, resetStepsOf (pt));
        const int i = (int) std::floor (pos * motion::kRes);
        return i >= 0 && i < motion::kSlots ? i : -1;
    }
    bool motionWrite (MTouch& m, double now)
    {
        if (m.s != scene || m.k != pattern) return false;
        const int i = motionSlotNow (m.t);
        if (i < 0) return false;
        if (i == m.lastIdx && now - m.lastT < kMotionJoin) return true;   // [striprec] a slot keeps its FIRST value of
        auto& pt = pats[scene][pattern];                                // the move (= the value at the slot's start):
                                                                        // playback no longer leads a sweep by a slot
        recUndoPoint();                                        // [stockgaps] one undo point with the pad hits
        motion::Lane* l = pt.motion.get (m.t, m.dest);
        if (l == nullptr)
        {
            if (! motionFullLogged) logLine ("seq: motion lanes full (track " + juce::String (m.t + 1) + "): not recorded");
            motionFullLogged = true;
            return false;
        }
        const int lo = pt.loopStart (m.t) * motion::kRes, L = pt.loopLen (m.t) * motion::kRes;
        if (m.lastIdx >= 0 && L > 0 && now - m.lastT < kMotionJoin)
        {
            const int d = (((i - m.lastIdx) % L) + L) % L;          // forward, inside the loop
            if (d > 1 && d <= 4 * motion::kRes)
                for (int q = 1; q < d; ++q)
                {
                    const int j = lo + (((m.lastIdx - lo + q) % L) + L) % L;
                    if (j >= 0 && j < motion::kSlots) l->pt[(size_t) j] = motionStepped (m.dest) ? m.lastV : m.lastV + (m.v - m.lastV) * (float) q / (float) d;
                }
        }
        l->pt[(size_t) i] = m.v;
        if (m.lastIdx < 0)
            logLine ("seq: motion rec track " + juce::String (m.t + 1) + " dest " + juce::String (m.dest) + " from step "
                     + juce::String (i / motion::kRes + 1));
        m.lastIdx = i; m.lastV = m.v; m.lastT = now;
        if (pt.words == nullptr) { pt.words = std::make_unique<seq::PatternWords>(); pt.words->clear(); }
        pt.dirty = true; touched();
        return true;
    }
    void motionFinish (MTouch& m, double now)
    {
        if (m.state != 1) return;
        // the new table first, then the lane plays again - not before kMotionJoin after the last change: a slow turn
        // (a detent every 0.2-0.5 s) stays one move (the knob heard, the gaps joined by a line), never the old points
        m.state = 2; m.clearAt = juce::jmax (now + 0.03, m.moved + kMotionJoin);
        motionMark (m.s, m.k);
        motionFlush();
    }
    void motionFinishAll (double now, bool clearNow)
    {
        for (auto& m : mtouch)
        {
            motionFinish (m, now);
            if (clearNow && m.state == 2) { engine.motionPlayer().setLive (m.t, m.dest, false); m.state = 0; }
        }
    }
    void motionTick()
    {
        const double now = motionNow();
        if (recHold && now - recHoldAt >= kRecHoldMax) { recHold = false; recHoldUsed = false; }
        for (auto& m : mtouch)
        {
            if (m.state == 1)
            {
                if (! motionRecording (m.t) || m.s != scene || m.k != pattern || now - m.moved >= kMotionHold) motionFinish (m, now);
                else motionWrite (m, now);                     // the value is held while the move goes on
            }
            if (m.state == 2 && now >= m.clearAt) { engine.motionPlayer().setLive (m.t, m.dest, false); m.state = 0; }
        }
        for (size_t i = moverride.size(); i-- > 0;)               // a take-over ends with its pass (or STOP)
        {
            const auto o = moverride[i];
            if (engine.isPlaying() && engine.passCount() == o.pass) continue;
            bool touched = false;
            for (const auto& m : mtouch) touched = touched || (m.state != 0 && m.t == o.t && m.dest == o.dest);
            if (! touched) engine.motionPlayer().setLive (o.t, o.dest, false);
            moverride.erase (moverride.begin() + (long) i);
        }
        motionFlush();
    }
    static bool motionStepped (int dest)                       // switch-like FX parameter: steps, never a line / glide
    {
        fx::DestRef r;
        if (! fx::decodeDest (dest, r)) return false;
        const fx::TypeInfo* ty = fx::find (r.treeName);
        if (ty == nullptr || r.k < 0 || r.k >= ty->numParams) return false;
        const auto& p = ty->params[r.k];
        return p.maxValue - p.minValue <= 8 || (p.treeKey != nullptr && p.treeKey[0] != 0 && ! fx::ownKey (p));   // [lofidust]
    }
    void motionPublish (int s, int k)
    {
        const auto& pt = pats[s][k];
        int ls[16], ll[16];
        for (int t = 0; t < 16; ++t) { ls[t] = pt.loopStart (t); ll[t] = pt.loopLen (t); }
        const motion::Snap* nw = motion::build (pt.motion, ls, ll, [] (int d) { return motionStepped (d); });
        motionPub[s][k] = nw != nullptr;
        if (const auto* old = engine.motionPlayer().publish (s * 64 + k, nw)) motionRetired.push_back ({ engine.blockCount(), old });
    }
    void motionFlush()
    {
        for (const int key : motionDirtyKeys) motionPublish (key / 64, key % 64);
        motionDirtyKeys.clear();
        const uint32_t b = engine.blockCount();                // freed once the audio thread ran two blocks since
        for (size_t i = motionRetired.size(); i-- > 0;)
            if (b - motionRetired[i].first >= 2) { delete motionRetired[i].second; motionRetired.erase (motionRetired.begin() + (long) i); }
    }
    void motionReload()                                        // a project was loaded: every table again
    {
        for (auto& m : mtouch) m = MTouch();
        moverride.clear();
        engine.motionPlayer().clearLive();
        motionDirtyKeys.clear();
        for (int s = 0; s < kS; ++s) for (int k = 0; k < kS; ++k) if (pats[s][k].motion.any() || motionPub[s][k]) motionDirtyKeys.push_back (s * 64 + k);
        motionFlush();
    }
    void motionDropAll()                                       // destructor: the engine may outlive us in tests
    {
        for (int key = 0; key < motion::Player::kKeys; ++key) if (const auto* old = engine.motionPlayer().publish (key, nullptr)) motionRetired.push_back ({ 0u, old });
        engine.waitAudioBlock();
        for (auto& r : motionRetired) delete r.second;
        motionRetired.clear();
    }
    // [eucsq] a pattern's 16 squeeze words; only a pattern that uses one has storage (4096 patterns are always in memory)
    struct Moves
    {
        Moves() = default;
        Moves (const Moves& o) { *this = o; }
        Moves& operator= (const Moves& o) { if (this != &o) { if (o.w == nullptr) w.reset(); else { need(); std::copy (o.w.get(), o.w.get() + 16, w.get()); } } return *this; }
        uint64_t operator[] (int t) const { return w != nullptr ? w[(size_t) (t & 15)] : 0; }
        void set (int t, uint64_t v) { if (v == 0 && w == nullptr) return; need(); w[(size_t) (t & 15)] = v; }
        void swap (int a, int b) { const uint64_t x = (*this)[a]; set (a, (*this)[b]); set (b, x); }
        void clear() { w.reset(); }
    private:
        std::unique_ptr<uint64_t[]> w;
        void need() { if (w == nullptr) w.reset (new uint64_t[16] ()); }
    };
    struct UndoPoint
    {
        bool armed = false;                                    // a point is held (canUndo)
        int scene = -1, pattern = -1, length = 16;
        std::unique_ptr<seq::PatternWords> words;
        std::unique_ptr<seq::ExtWords> ext;
        int16_t tlen[16] {}, tstart[16] {};                    // the per-track meter (Pat's)
        int8_t trate[16] {}, reset = 0;
        uint32_t euc[16] {}, gen[16] {}; uint16_t seed[16] {}; Moves mov;  // [euclid] [eucsq]
        std::unique_ptr<seq::GenCustom> cust;                  // [userrhythm]
        std::vector<uint32_t> lmodes, mlocks;
        motion::Set motion;                                    // [motionrec] the motion lanes too
        juce::StringArray inst[16];                            // [instlocks]
    } undo;
    void recUndoPoint()
    {
        if (undo.armed || project == nullptr) return;
        const auto& pt = pats[scene][pattern];
        undo.scene = scene; undo.pattern = pattern; undo.length = pt.length;
        if (pt.words != nullptr) { if (undo.words == nullptr) undo.words = std::make_unique<seq::PatternWords>(); *undo.words = *pt.words; }
        else undo.words.reset();
        if (pt.ext != nullptr) undo.ext = std::make_unique<seq::ExtWords> (*pt.ext); else undo.ext.reset();
        std::memcpy (undo.tlen, pt.tlen, sizeof undo.tlen); std::memcpy (undo.tstart, pt.tstart, sizeof undo.tstart);
        std::memcpy (undo.trate, pt.trate, sizeof undo.trate); undo.reset = pt.reset;
        std::memcpy (undo.euc, pt.euc, sizeof undo.euc); std::memcpy (undo.gen, pt.gen, sizeof undo.gen); std::memcpy (undo.seed, pt.seed, sizeof undo.seed); undo.mov = pt.mov;   // [euclid]
        undo.cust.reset (pt.cust != nullptr ? new seq::GenCustom (*pt.cust) : nullptr);
        undo.lmodes = pt.lmodes; undo.mlocks = pt.mlocks;
        undo.motion = pt.motion;                                // [motionrec]
        for (int t = 0; t < 16; ++t) undo.inst[t] = instlocks::take (instlocks::track (project->tree, scene, t), pattern, 0, seq::kMaxSteps);   // [instlocks]
        undo.armed = true;
        recUndoSerial = ++undoSerial;                           // [push2w2] Push Undo: the newer point first
    }
public:
    bool canUndoRecording() const { return undo.armed; }
    void armUndo() { undo.armed = false; recUndoPoint(); }          // [chords] WRITE TO PATTERN: SHIFT + REC undoes it
    void undoRecording()
    {
        if (! undo.armed || project == nullptr) { logLine ("seq: SHIFT + REC: nothing to undo"); return; }
        undo.armed = false;
        motionFinishAll (motionNow(), true);                   // [motionrec] a pass being written ends here
        const int s = undo.scene & 63, k = undo.pattern & 63;
        auto& pt = pats[s][k];
        if (undo.words != nullptr) { if (pt.words == nullptr) pt.words = std::make_unique<seq::PatternWords>(); *pt.words = *undo.words; }
        else if (pt.words != nullptr) pt.words->clear();
        if (undo.ext != nullptr) pt.ext = std::make_unique<seq::ExtWords> (*undo.ext); else pt.ext.reset();
        std::memcpy (pt.tlen, undo.tlen, sizeof pt.tlen); std::memcpy (pt.tstart, undo.tstart, sizeof pt.tstart);
        std::memcpy (pt.trate, undo.trate, sizeof pt.trate); pt.reset = undo.reset;
        std::memcpy (pt.euc, undo.euc, sizeof pt.euc); std::memcpy (pt.gen, undo.gen, sizeof pt.gen); std::memcpy (pt.seed, undo.seed, sizeof pt.seed); pt.mov = undo.mov;   // [euclid]
        pt.cust.reset (undo.cust != nullptr ? new seq::GenCustom (*undo.cust) : nullptr);
        pt.lmodes = undo.lmodes; pt.mlocks = undo.mlocks;
        pt.motion = undo.motion; motionMark (s, k);            // [motionrec]
        for (int t = 0; t < 16; ++t) if (instlocks::put (instlocks::track (project->tree, s, t), undo.inst[t], k, 0, seq::kMaxSteps)) instSaid (s, t);   // [instlocks]
        pt.length = undo.length;
        pt.dirty = true;
        patternEdited (s, k);
        changed();
        if (repaintHeader) repaintHeader();
        logLine ("seq: SHIFT + REC: recording undone (scene " + juce::String (s + 1) + " pattern " + juce::String (k + 1) + ")");
    }

    // [pads audit] PATTERN held + pad (stock: state +0x5d set while PATTERN is held, found with the emulator's gdb
    void clearTrackSteps (int t)
    {
        if (t < 0 || t > 15 || project == nullptr) return;
        patternUsedAsModifier = true;                                    // stock +0x828: no PATTERN mode toggle
 edit (t);
        auto& pt = pats[scene][pattern];
        int n = 0;
        for (int s = 0; s < pt.stored(); ++s)                           // [polylong] all 16 bars
            if (int32_t* w = pt.w (t, s); seq::stepOn (w)) { seq::stepSetOff (w); ++n; }
        changed();
        logLine ("seq: PATTERN + pad: track " + juce::String (t + 1) + " cleared (" + juce::String (n) + " steps)");
    }

    // A pad was hit (the shell still plays it). While recording and playing: write a step on that track at the
    // quantized position (QUANTIZE OFF / 1/32 / triplets: nearest step + OFFSET).
    void padHit (int t, float velocity)
    {
        if (! recording || ! engine.isPlaying() || project == nullptr) return;
        int s = 0, off = 0;
        recPlace (t, s, off);                                            // [polylong] on the track's own loop / rate
        recUndoPoint();                                                  // [stockgaps] before the first written hit
        int32_t* w = editStep (t, s);
        if (! seq::stepOn (w)) freshWords (t, s, w);                     // [testerfix] a new step is a clean step
        seq::stepSetOn (w, t, s);
        if (seq::stepNoteless (w[2])) w[2] = seq::kNewFlags;            // [testerfix] a REC'd hit is a note: onto an old HALF /
                                                                         // PARAM step it would stay silent (stock's REC word 2
        // velocity only when the track's AMP ENVELOPE VELOCITY switch (bVelocityEffective) is on, else "none"
        seq::paramSet (w, 4, velocityEffective (t) ? juce::jlimit (1, 127, (int) std::lround (velocity * 127.0f)) : seq::kNoLock);
        seq::paramSet (w, 10, off == 0 ? seq::kNoLock : juce::jlimit (-seq::kOffsetMax, seq::kOffsetMax, off));
        lockPlayPart (t, w);                                             // [instpads]
        recHeld[t & 15] = { s, scene, pattern, juce::Time::getMillisecondCounterHiRes() / 1000.0 };   // [gatehold]
        changed();
        logLine ("seq: rec track " + juce::String (t + 1) + " step " + juce::String (s + 1) + " vel "
                 + juce::String ((int) std::lround (velocity * 127.0f)) + (off ? " offset " + juce::String (off) : juce::String()));
    }

    // [gatehold] user 2026-12-08: stock records how long a Gate pad was held. Stock capture (gatehold.prj, Gate + LOOP,
    // REC): on release the step written at the press gets a HOLD lock (id 6, the AMP envelope's HOLD as a 21-bit norm,
    // index k -> k / 127 x 2097151) = the time held: a tap = HOLD 22 (0.15 s), ~6 steps at 120 = HOLD 53 (0.83 s).
    // The nearest HOLD index (the envelope's table, SYNC = 16ths at the tempo); longer than the table = INF (127).
    // Gate sample tracks only; a pad let go after STOP / REC off / a pattern or scene change writes nothing.
    void padRelease (int t)
    {
        auto& h = recHeld[t & 15];
        const RecHeld held = h;
        h = {};
        if (held.step < 0 || ! recording || ! engine.isPlaying() || project == nullptr) return;
        if (held.scene != scene || held.pattern != pattern || ! isSampleTrack (scene, t & 15)) return;
        auto td = project->tree.getChildWithName ("SceneData" + juce::String (scene)).getChildWithName ("TrackData" + juce::String (t & 15));
        if (td.getProperty ("triggerMode").toString() != "Gate") return;
        const bool sync = (bool) td.getChildWithName ("AmpEnvelopeData").getProperty ("bSync", false);
        const double bpm = engine.getTempo() > 1.0 ? engine.getTempo() : 120.0;
        const double unitSec = (sync ? vc::syncStageUnit (bpm) : vc::kStageUnit) / 44100.0;
        const double sec = juce::Time::getMillisecondCounterHiRes() / 1000.0 - held.at;
        int best = 127;
        double bestErr = 1.0e9;
        for (int k = 0; k < 127; ++k)
        {
            const double e = std::fabs (vc::holdReleaseUnits (k) * unitSec - sec);
            if (e < bestErr) { bestErr = e; best = k; }
        }
        if (sec > vc::holdReleaseUnits (126) * unitSec) best = 127;
        int32_t* w = editStep (t & 15, held.step);
        if (! seq::stepOn (w)) return;                                   // taken off meanwhile
        seq::paramSet (w, 6, (int32_t) std::lround (best * vc::kLockNorm / 127.0));
        changed();
        logLine ("seq: rec track " + juce::String ((t & 15) + 1) + " step " + juce::String (held.step + 1) + " held "
                 + juce::String (sec, 3) + " s = HOLD " + juce::String (best));
    }

    // [polylong] where a pad hit now lands on track t: step + OFFSET units. A track with the pattern's loop at 1/16 and
    // RESET FREE: as before (pattern 16ths); else on the track's own grid from the one master phase (Engine::trackPhaseBeats).
    void recPlace (int t, int& s, int& off) const
    {
        const auto& pt = pats[scene][pattern];
        const int per = kQuant[quant].perBeat;
        if (! trackOwnGrid (t))
        {   // [quantfx3] stock's live-quantize rule (LiveQuant.h): a hit in the first quarter of a grid interval goes on
            // the point just passed, later ones on the next point (was: the nearest point); OFF = nearest step + OFFSET.
            // recAt >= 0: the point the caller already decided (the heard hit and the step agree)
            const double pos = recPos >= 0.0 ? recPos : engine.positionSteps();     // 16ths, fractional
            lq::recPlace (pos, per, patternLength(), recAt, s, off);
            return;
        }
        const seq::TrackGrid g (trackPlayOf (pt, t), pt.length, resetStepsOf (pt));
        double ph = engine.trackPhaseBeats();
        if (g.nSeg > 0) ph -= std::floor (ph / g.resetBeats) * g.resetBeats;    // inside its RESET segment
        double q = ph;
        if (per > 0) q = lq::decide (ph * 4.0, per).point / 4.0;            // [quantfx3] stock rule (was: nearest)
        long k = std::lround (q / g.stepBeats);
        off = juce::jlimit (-seq::kOffsetMax, seq::kOffsetMax, (int) std::lround ((q - (double) k * g.stepBeats) / seq::kOffsetBeats));
        if (g.nSeg > 0) k %= g.nSeg;
        s = g.start + (int) (((k % g.len) + g.len) % g.len);
    }
public:
    // ---- [polylong] per-track LENGTH / START / RATE and the pattern's RESET (shown pattern) -----------------------
    bool trackOwnGrid (int t) const
    {
        const auto& pt = pats[scene][pattern];
        return pt.loopLen (t) != pt.length || pt.loopStart (t) != 0 || pt.trate[t & 15] != seq::kRateDefault || pt.reset != 0;
    }
    int trackLength (int t) const { return pats[scene][pattern].loopLen (t); }          // effective (the pattern's when none)
    int trackStart (int t) const { return pats[scene][pattern].loopStart (t); }
    bool trackHasLength (int t) const { const auto& pt = pats[scene][pattern]; return pt.loopLen (t) != pt.length || pt.loopStart (t) != 0; }
    int trackRate (int t) const { return juce::jlimit (0, 5, (int) pats[scene][pattern].trate[t & 15]); }
    int patternReset() const { return juce::jlimit (0, 6, (int) pats[scene][pattern].reset); }
    // loop = steps start .. start + len - 1 (0-based, inside the pattern Length); len = the pattern Length and start 0 =
    // the track follows the pattern again (no own length stored)
    void setTrackLoop (int t, int start, int len)
    {
        t &= 15;
        auto& pt = pats[scene][pattern];
        len = juce::jlimit (1, pt.length, len);
        start = juce::jlimit (0, pt.length - len, start);
        const int16_t nl = (int16_t) (len == pt.length && start == 0 ? 0 : len), ns = (int16_t) (nl == 0 ? 0 : start);
        if (pt.tlen[t] == nl && pt.tstart[t] == ns) return;
        pt.tlen[t] = nl; pt.tstart[t] = ns;
        meterEdited (t);
        logLine ("seq: track " + juce::String (t + 1) + " loop " + juce::String (start + 1) + "-" + juce::String (start + len)
                 + " (" + juce::String (len) + " steps)");
    }
    void setTrackLength (int t, int len) { setTrackLoop (t, trackStart (t), len); }
    void setTrackRate (int t, int r)
    {
        t &= 15;
        auto& pt = pats[scene][pattern];
        r = juce::jlimit (0, 5, r);
        if (pt.trate[t] == r) return;
        pt.trate[t] = (int8_t) r;
        meterEdited (t);
        logLine (juce::String ("seq: track ") + juce::String (t + 1) + " rate " + seq::kRates[r].name);
    }
    void setPatternReset (int r)
    {
        auto& pt = pats[scene][pattern];
        r = juce::jlimit (0, 6, r);
        if (pt.reset == r) return;
        pt.reset = (int8_t) r;
        meterEdited (-1);
        logLine (juce::String ("seq: pattern ") + juce::String (pattern + 1) + " reset " + seq::kResets[r].name);
    }
private:
    struct Pat;                                              // [generate] defined below
public:
    // ---- [euclid] [generate] the generator of track t in the shown pattern (seq::Euclid, SeqCore.h). STEPS is the
    // track's loop length (the SHIFT layer's LENGTH). Switching it on alone changes no step. Without LIVE every edit
    // writes the cycle into the steps through the whole pattern (only steps whose on / off changes; a step that stays
    // on keeps its locks); with LIVE the cycle is applied to what plays only (decodeInto), the stored steps stay, until
    // writeGenerated(). The same word transform (genApply) serves both, so LIVE and WRITE STEPS sound the same.
    static seq::Euclid euclidOfPat (const Pat& pt, int t)
    {
        t &= 15;
        auto e = seq::Euclid::unpack (pt.euc[t], pt.gen[t], pt.seed[t]);
        if (e.custom && pt.cust != nullptr) { e.chits = pt.cust->hits[t]; e.cacc = pt.cust->acc[t]; e.cghost = pt.cust->ghost[t]; }   // [userrhythm]
        return e;
    }
    seq::Euclid euclidOf (int t) const { return euclidOfPat (pats[scene][pattern], t); }
    bool euclidOn (int t) const { return (pats[scene][pattern].euc[t & 15] & 1u) != 0; }
    void setEuclidOn (int t, bool on)
    {
        t &= 15;
        if (euclidOn (t) == on) return;
        seq::Euclid e;
        if (on)
        {
            e.on = true;
            const int a = trackStart (t), n = juce::jmin (trackLength (t), 16);
            for (int i = 0; i < n; ++i) if (stepIsOn (t, a + i)) ++e.hits;     // starts from what is there (first bar)
            e.hits = juce::jmin (e.hits, 127);
        }
        storeGen (t, e);
        meterEdited (t);
        logLine ("seq: track " + juce::String (t + 1) + (on ? " EUCLID (hits " + juce::String (e.hits) + ")" : juce::String (" STANDARD")));
    }
    // k: 0 HITS, 1 STEPS, 2 ROTATE, 3 ACCENT, 4 GHOST, 5 ROLL, 6 MUTATE, 7 SEED
    void euclidKnob (int t, int k, int d)
    {
        t &= 15;
        if (d == 0 || ! euclidOn (t)) return;
        auto& pt = pats[scene][pattern];
        if (! trackHasLength (t) && pt.length > 16) setTrackLength (t, 16);   // first turn: the cycle starts at one bar
        if (k == 1) setTrackLength (t, trackLength (t) + d);
        genEdit (t, [&] (seq::Euclid& e)
        {
            const int n = trackLength (t);
            if (k == 0 && e.source == 0) e.hits += d;
            if (k == 2) e.rotate = ((e.rotate + d) % n + n) % n;
            if (k == 3) e.accent += d;
            if (k == 4) e.ghost += d;
            if (k == 5) e.roll += d;
            if (k == 6) e.mutate += d;
            if (k == 7) e.seed = ((e.seed + d) % 10000 + 10000) % 10000;
        });
    }
    // ---- [eucsq] the euclidean squeeze of a generated track (SeqCore.h seq::Move): nothing of it is in the steps, LIVE or
    // written; HITS 0 = off (the other settings stay)
    seq::Move moveOf (int t) const { const auto& pt = pats[scene][pattern]; return seq::Move::unpack (pt.mov[t & 15], pt.seed[t & 15]); }
    bool moveKnown (int t) const { return pats[scene][pattern].mov[t & 15] != 0; }
    uint64_t moveWord (int t) const { return pats[scene][pattern].mov[t & 15]; }
    void setMove (int t, seq::Move m)
    {
        t &= 15;
        if (! euclidOn (t)) return;
        m.steps = (uint8_t) juce::jlimit (1, seq::kMoveMaxSteps, (int) m.steps); m.hits = (uint8_t) juce::jmin ((int) m.hits, (int) m.steps); m.rotate = (uint8_t) (m.rotate % m.steps);
        const uint64_t w = m.pack();
        if (pats[scene][pattern].mov[t] == w) return;
        pats[scene][pattern].mov.set (t, w);
        meterEdited (t);
        logLine ("seq: track " + juce::String (t + 1) + " squeeze " + juce::String ((int) m.hits) + "/" + juce::String ((int) m.steps) + " rotate " + juce::String ((int) m.rotate)
                 + " " + seq::kWalkNames[m.walk] + " " + juce::String ((int) m.amount) + "% dest " + juce::String ((int) m.dest));
    }
    // k: 0 HITS, 1 STEPS, 2 ROTATE, 3 WALK, 4 AMOUNT
    void moveKnob (int t, int k, int d)
    {
        if (d == 0 || ! euclidOn (t)) return;
        auto m = moveKnown (t) ? moveOf (t) : seq::Move::first();
        if (! moveKnown (t) && k == 0) m.hits = 0;                         // HITS turned up from off
        const int n = juce::jmax (1, (int) m.steps);
        if (k == 0) m.hits = (uint8_t) juce::jlimit (0, n, m.hits + d);
        if (k == 1) m.steps = (uint8_t) juce::jlimit (1, seq::kMoveMaxSteps, n + d);
        if (k == 2) m.rotate = (uint8_t) (((m.rotate + d) % n + n) % n);
        if (k == 3) m.walk = (uint8_t) juce::jlimit (0, seq::kNumWalks - 1, m.walk + d);
        if (k == 4) m.amount = (int8_t) juce::jlimit (-100, 100, m.amount + d);
        setMove (t, m);
    }
    // the levels of the cycle the track is in now (out[i]: step i of its loop, 0..100), for the page; RESET counts too
    void moveLevels (int t, uint8_t* out, int n) const
    {
        const auto& pt = pats[scene][pattern];
        const auto tp = trackPlayOf (pt, t & 15);
        const seq::TrackGrid g (tp, pt.length, resetStepsOf (pt));
        const long k = g.local (g.indexAt (engine.trackPhaseBeats(), 1e-9)), k0 = k - ((k % g.len) + g.len) % g.len;
        for (int i = 0; i < n; ++i) out[i] = (uint8_t) std::lround (seq::moveLevel (tp.move, k0 + i) * 100.0f);
    }
    // the page's buttons: SOURCE (0 EUCLID, 1 RHYTHM), the rhythm, COMBINE, LIVE
    void setGenSource (int t, int source, int rhythm = -1)
    {
        t &= 15;
        if (! euclidOn (t)) setEuclidOn (t, true);
        if (source == 1 && rhythm >= 0)
        {
            const int n = seq::kRhythms[rhythm % seq::kNumRhythms].steps;
            if (trackLength (t) != n) setTrackLength (t, n);          // a rhythm brings its own length
        }
        genEdit (t, [&] (seq::Euclid& e) { e.source = source & 1; if (rhythm >= 0) { e.rhythm = rhythm % seq::kNumRhythms; e.custom = false; } if (source == 0) e.custom = false; if (source == 1) e.rotate = 0; });
    }
    void setGenCombine (int t, int c) { genEdit (t & 15, [&] (seq::Euclid& e) { e.combine = juce::jlimit (0, 2, c); if (e.combine != seq::Euclid::Replace) e.live = true; }, false); }
    void setGenLive (int t, bool live)
    {
        genEdit (t & 15, [&] (seq::Euclid& e) { e.live = live; if (! live) e.combine = seq::Euclid::Replace; }, ! live);
    }
    // [userrhythm] the track plays a saved rhythm (its own copy kept in the project: sp16appRhythm)
    void setGenUserRhythm (int t, const seq::UserRhythm& r)
    {
        t &= 15;
        if (! euclidOn (t)) setEuclidOn (t, true);
        if (trackLength (t) != r.steps) setTrackLength (t, r.steps);
        pats[scene][pattern].custW().name[t] = r.name;
        genEdit (t, [&] (seq::Euclid& e) { e.source = 1; e.custom = true; e.chits = r.hits; e.cacc = r.acc; e.cghost = r.ghost; e.rotate = 0; e.accent = 0; e.ghost = 0; });
        pats[scene][pattern].custW().name[t] = r.name;
    }
    juce::String userRhythmName (int t) const { const auto& pt = pats[scene][pattern]; return pt.cust != nullptr ? juce::String (pt.cust->name[t & 15]) : juce::String(); }
    // what track t plays now over its loop (<= 64 steps), as a rhythm: full-level hits, accents (when some hits are
    // louder than others), quiet hits (velocity <= 50) as ghosts
    seq::UserRhythm captureRhythm (int t) const
    {
        t &= 15;
        seq::UserRhythm r;
        std::unique_ptr<seq::PatternSnap> q (build (scene, pattern, fr.src));
        const int a = trackStart (t), n = juce::jmin (trackLength (t), 64);
        r.steps = n;
        float top = 0.0f, low = 1.0f;
        for (int i = 0; i < n; ++i)
            if (const auto& sp = q->step[t][a + i]; sp.on && sp.params.velocity > 50.0f / 127.0f) { top = juce::jmax (top, sp.params.velocity); low = juce::jmin (low, sp.params.velocity); }
        for (int i = 0; i < n; ++i)
        {
            const auto& sp = q->step[t][a + i];
            if (! sp.on) continue;
            if (sp.params.velocity <= 50.0f / 127.0f) { r.ghost |= 1ull << i; continue; }
            r.hits |= 1ull << i;
            if (top > low + 0.05f && sp.params.velocity >= top - 0.01f) r.acc |= 1ull << i;
        }
        return r;
    }
    // WRITE STEPS: what LIVE plays becomes the stored steps (REPLACE / ADD / MASK as set); LIVE off, REPLACE
    void writeGenerated (int t)
    {
        t &= 15;
        if (! euclidOn (t)) return;
        auto e = euclidOf (t);
        genWriteAll (t, e, e.combine, true);
        e.live = false; e.combine = seq::Euclid::Replace;
        storeGen (t, e);
        meterEdited (t);
        logLine ("seq: track " + juce::String (t + 1) + " generated steps written");
    }
    // the cycle the page draws: one entry per step of the loop (seq::kGen*), roll flags for cycle 0
    int genCycleOf (int t, uint8_t* out, bool* rolls, int max) const
    {
        const auto e = euclidOf (t);
        const int n = juce::jmin (trackLength (t), max);
        seq::genCycle (e, n, out);
        for (int i = 0; i < n; ++i) rolls[i] = (out[i] == seq::kGenHit || out[i] == seq::kGenAccent) && seq::genRolls (e, 0, i);
        return n;
    }
    // where the track is in its loop now, in steps (fraction included), for the turning rings
    double trackPosition (int t) const
    {
        const auto& pt = pats[scene][pattern];
        const seq::TrackGrid g (trackPlayOf (pt, t & 15), pt.length, resetStepsOf (pt));
        const double ph = engine.trackPhaseBeats();
        const long k = g.indexAt (ph, 1e-9);
        const double f = juce::jlimit (0.0, 1.0, (ph - g.timeOf (k)) / g.stepBeats);
        return (double) (g.stepOf (k) - g.start) + f;
    }
private:
    void storeGen (int t, const seq::Euclid& e)
    {
        auto& pt = pats[scene][pattern];
        pt.euc[t & 15] = e.pack(); pt.gen[t & 15] = e.packGen(); pt.seed[t & 15] = (uint16_t) (e.on ? e.seed : 0);
        if (! e.on) pt.mov.set (t, 0);                                  // [eucsq] STANDARD: no squeeze either
        if (e.on && e.custom) { auto& c = pt.custW(); c.hits[t & 15] = e.chits; c.acc[t & 15] = e.cacc; c.ghost[t & 15] = e.cghost; }   // [userrhythm]
        else if (pt.cust != nullptr) { pt.cust->hits[t & 15] = pt.cust->acc[t & 15] = pt.cust->ghost[t & 15] = 0; pt.cust->name[t & 15].clear(); }
    }
    template <typename F> void genEdit (int t, F f, bool write = true)
    {
        auto e = euclidOf (t);
        if (! e.on) return;
        const auto was = e;
        f (e);
        const int n = trackLength (t);
        e.hits = juce::jlimit (0, juce::jmin (n, 127), e.hits);
        e.rotate = juce::jlimit (0, juce::jmin (n - 1, 127), e.rotate);
        e.accent = juce::jlimit (0, seq::genHits (e, n), e.accent);
        e.ghost = juce::jlimit (0, 31, e.ghost);
        e.roll = juce::jlimit (0, 5, e.roll);
        e.mutate = juce::jlimit (0, 100, e.mutate);
        storeGen (t, e);
        if (write && ! e.live) genWriteAll (t, e, seq::Euclid::Replace, seq::genVelocity (was) && ! seq::genVelocity (e), was.roll > 0 && e.roll == 0);
        meterEdited (t);
        logLine ("seq: track " + juce::String (t + 1) + " generate " + (e.source ? juce::String (seq::kRhythms[e.rhythm].name) : juce::String (e.hits) + "/" + juce::String (n))
                 + " rotate " + juce::String (e.rotate) + " accent " + juce::String (e.accent) + " ghost " + juce::String (e.ghost)
                 + " roll " + seq::kRollNames[e.roll] + " seed " + juce::String (e.seed) + (e.live ? " LIVE" : ""));
    }
    // one step's words after the generator: hand = the stored step (on / off), g = its generated part
    static void genApply (int32_t* w, int t, int s, bool sample, bool handOn, uint8_t g, bool roll, int combine,
                          bool setVel, bool clearVel, bool setRetrig, bool clearRetrig, int32_t flags, const seq::Euclid& e)
    {
        const bool gh = g != seq::kGenRest;
        const bool want = combine == seq::Euclid::Add ? (handOn || gh) : combine == seq::Euclid::Mask ? (handOn && gh) : gh;
        if (want && ! handOn) { seq::stepInit (w); seq::stepSetOn (w, t, s); w[2] = flags; }
        else if (! want && handOn) seq::stepSetOff (w);
        if (! want || ! gh) return;
        auto put = [w, sample] (int id, int32_t v)
        {
            if (sample) seq::paramSet (w, id, v);
            else w[3 + id] = (int32_t) (((uint32_t) w[3 + id] & 0xc0000000u) | (((uint32_t) v & 0x3fffffu) << 8) | (uint32_t) (0x80 | id));
        };
        if (setVel || clearVel)
            put (4, ! setVel ? seq::kNoLock : g == seq::kGenAccent ? seq::kEuclidAccent : g == seq::kGenGhost ? seq::kEuclidGhost
                                         : seq::genAccents (e) ? seq::kEuclidSoft : seq::kNoLock);
        if (sample && (setRetrig || clearRetrig))                       // ROLL: sample tracks (MIDI word 0xb / 0xc are MIDI locks)
        {
            const bool r = setRetrig && roll && g != seq::kGenGhost;
            put (0xb, r ? seq::kRollCount : seq::kNoLock);
            put (0xc, r ? seq::kRollSpeed : seq::kNoLock);
        }
    }
    void genWriteAll (int t, const seq::Euclid& e, int combine, bool clearVel, bool clearRetrig = false)
    {
        const int a = trackStart (t), n = trackLength (t), len = pats[scene][pattern].length;
        const bool sample = isSampleTrack (scene, t);
        uint8_t cyc[256] {};
        seq::genCycle (e, juce::jmin (n, 256), cyc);
        const bool setVel = seq::genVelocity (e), setRetrig = e.roll > 0;
        for (int s = 0; s < len; ++s)
        {
            const int rel = s - a, i = ((rel % n) + n) % n, c = (int) seq::TrackGrid::floorDiv (rel, n);
            const uint8_t g = i < 256 ? cyc[i] : seq::kGenRest;
            const bool on = stepIsOn (t, s);
            const bool gh = g != seq::kGenRest;
            const bool want = combine == seq::Euclid::Add ? (on || gh) : combine == seq::Euclid::Mask ? (on && gh) : gh;
            if (want == on && ! (want && gh && (setVel || clearVel || setRetrig || clearRetrig))) continue;   // nothing to change
            int32_t* w = editStep (t, s);
            if (want && ! on) freshWords (t, s, w);
            genApply (w, t, s, sample, on, g, seq::genRolls (e, c, i), combine, setVel, clearVel, setRetrig, clearRetrig, kEntryFlags[entryType[t]], e);
        }
        changed();
    }
    // [generate] LIVE: the decoded steps of track t become what the generator plays (decodeInto)
    void genOverlay (seq::PatternSnap& p, int s0, int t, const Pat& pt, bool sample, int n) const
    {
        const auto e = euclidOfPat (pt, t);
        if (! e.on || ! e.live) return;
        const auto tp = trackPlayOf (pt, t);
        const int a = tp.startStep, L = tp.lengthSteps > 0 ? tp.lengthSteps : pt.length;
        if (L <= 0) return;
        uint8_t cyc[256] {};
        seq::genCycle (e, juce::jmin (L, 256), cyc);
        const bool setVel = seq::genVelocity (e), setRetrig = e.roll > 0;
        int32_t w[seq::kWords];
        for (int s = 0; s < n; ++s)
        {
            const int rel = s - a, i = ((rel % L) + L) % L, c = (int) seq::TrackGrid::floorDiv (rel, L);
            const uint8_t g = i < 256 ? cyc[i] : seq::kGenRest;
            const int32_t* src = s < seq::kStockSteps ? (pt.words != nullptr ? pt.words->step (t, s) : emptyWords()->step (t, 0))
                                                      : (pt.ext != nullptr && s < pt.ext->steps() ? pt.ext->step (t, s) : emptyWords()->step (t, 0));
            std::memcpy (w, src, sizeof w);
            const bool on = seq::stepOn (w);
            genApply (w, t, s, sample, on, g, seq::genRolls (e, c, i), e.combine, setVel, false, setRetrig, false, 0xf, e);
            seq::decodeTrack (w, defs[s0][t], &p.step[t][s], 1);
        }
    }
public:
    // the step track t plays now (its own loop / rate / RESET), -1 = stopped
    int trackPlayStep (int t) const
    {
        if (! engine.isPlaying()) return -1;
        if (! trackOwnGrid (t)) return engine.currentStep();
        const auto& pt = pats[scene][pattern];
        return seq::trackStepAt (engine.trackPhaseBeats(), trackPlayOf (pt, t), pt.length, resetStepsOf (pt));
    }
    // bar groups (4 bars each) on the step keys: the group shown / the groups the pattern has
    int shownGroup() const { return page / 4; }
    int groupsOf (int len) const { return juce::jlimit (1, 4, (len + 63) / 64); }
    void showGroup (int g)
    {
        if (g < 0 || g > 3 || g * 64 >= patternLength()) return;
        page = g * 4 + (page & 3);
        if (page * 16 >= patternLength()) page = g * 4;
        lastStep = -2;
        logLine ("seq: showing bars " + juce::String (g * 4 + 1) + "-" + juce::String (g * 4 + 4));
    }
    // header readout (status bar): LENGTH mode = the pattern's length in bars + steps; TRACK LENGTH = the track's loop;
    // a pattern over 4 bars in STEP mode = the bar group on the step keys. "" = none
    // [lead] user 2026-11-29: count bars like the BAR lamps do (a partial last bar is a bar: 50 steps = "4 BARS", all
    // 4 lamps lit), the exact step count in brackets only when the last bar is partial
    static juce::String lengthText (int n)
    {
        const int b = (n + 15) / 16, r = n % 16;
        return juce::String (b) + (b == 1 ? " BAR" : " BARS") + (r > 0 ? " (" + juce::String (n) + " STEPS)" : juce::String());
    }
    // [lengthfix] compact: the page's breadcrumb is three levels long ("HOME > TRACK MENU > SEQUENCE" ends at x 265, the box
    // at 377: ~104 px left): "LENGTH 12 BARS" / "LENGTH 196 STEPS" (<= 88 px), "TRACK 16 LENGTH" (88 px)
    juce::String lengthReadout (bool compact = false) const
    {
        if (project == nullptr) return {};
        if (waitScene >= 0) return sceneChoiceText();              // [scenekeys]
        const int len = patternLength();
        auto barsText = [] (int n) { return lengthText (n); };
        if (compact && mode == Mode::Length)
            return "LENGTH " + (len % 16 != 0 ? juce::String (len) + " STEPS" : juce::String (len / 16) + (len == 16 ? " BAR" : " BARS"));
        if (compact && mode == Mode::TrackLength) return "TRACK " + juce::String ((model.selected & 15) + 1) + " LENGTH";
        if (mode == Mode::Length)
        {   // [testerfix] + a short hint of what the BAR keys do now (only when it fits the 205 px box)
            // [lengthfix] "LENGTH ..." / "TRACK n LENGTH ..." so the two modes read apart (user 2026-11-30); widths
            // measured with decker 13 px x 85 %: "LENGTH 16 BARS  SHIFT+BAR=MORE" 177 px, worst fallback 182 px
            // [barmeter] hint now SHIFT+STEP=BARS (one character more, about 185 px of the 205)
            const juce::String base = "LENGTH " + barsText (len);
            const juce::String hint = lenGroup > 0 ? "  BAR=" + juce::String (lenGroup * 4 + 1) + "-" + juce::String (lenGroup * 4 + 4)
                                                   : juce::String ("  SHIFT+STEP=BARS");
            return base.length() + hint.length() <= 33 ? base + hint
                 : base + (len > 64 || lenGroup > 0 ? " [" + juce::String (lenGroup * 4 + 1) + "-" + juce::String (lenGroup * 4 + 4) + "]" : juce::String());
        }
        const int t = model.selected & 15;
        if (mode == Mode::TrackLength)
            // [lengthfix] "TRACK n LENGTH a-b (n) RATE" (was "Tn LOOP"); worst "TRACK 16 LENGTH 129-256 (128) 1/16T" = 191 px
            return "TRACK " + juce::String (t + 1) + " LENGTH " + juce::String (trackStart (t) + 1) + "-" + juce::String (trackStart (t) + trackLength (t))
                   + " (" + juce::String (trackLength (t)) + ") " + seq::kRates[trackRate (t)].name;
        if (mode == Mode::Steps && len > 64) return "BARS " + juce::String (shownGroup() * 4 + 1) + "-" + juce::String (juce::jmin (shownGroup() * 4 + 4, (len + 15) / 16)) + "/" + juce::String ((len + 15) / 16);
        return {};
    }
private:
    void meterEdited (int t)
    {
        motionMark (scene, pattern);                // [motionrec] the lanes follow the track loops
        edit (t);                                   // dirty + the words a stock PatternData always carries (Steps)
        changed();
        if (repaintHeader) repaintHeader();
    }
public:
    // ---- [patmute] MUTE MEMORY (UTILITY; Engine::setMuteMemory has the rules). The engine keeps the table and does the
    // hand-overs; the patterns' copies (Pat::mutes -> PatternData sp16appMutes) and the playing scene's TrackData
    // muteSetting follow it here. Stock ignores sp16appMutes and plays the scene's muteSetting = the live mutes.
    void setMuteMemory (bool perPattern) { engine.setMuteMemory (perPattern); logLine (juce::String ("seq: mute memory ") + (perPattern ? "PATTERN" : "SCENE")); }
    std::function<void()> onMutesSynced;          // the live mutes changed under the UI (lamps / tiles / MIXER)
    // engine -> patterns + tree (UI thread). Call before any UI read or edit of the mutes.
    void syncMutes()
    {
        const uint32_t g = engine.patternMutesGen();
        if (g == pmSeenGen) return;
        pmSeenGen = g;
        for (int s = 0; s < kS; ++s)
            if (const uint64_t d = engine.takePatternMutesDirty (s))
                for (int k = 0; k < kS; ++k)
                    if (d >> k & 1u) { auto& pt = pats[s][k]; pt.mutes = engine.patternMutes (s * 64 + k); pt.muteDirty = true; }
        const int key = engine.muteMemoryKey();
        if (project != nullptr && key >= 0)
        {
            const uint32_t live = engine.muteBits(), solo = engine.soloBits();
            auto sd = project->tree.getChildWithName ("SceneData" + juce::String (key / 64));
            int changed = 0;
            for (int t = 0; t < 16; ++t)
            {
                auto td = sd.getChildWithName ("TrackData" + juce::String (t));
                if (td.isValid() && (bool) td.getProperty ("muteSetting", false) != (bool) (live >> t & 1u))
                { td.setProperty ("muteSetting", (bool) (live >> t & 1u), nullptr); ++changed; }
                if (td.isValid() && (bool) td.getProperty ("soloSetting", false) != (bool) (solo >> t & 1u))   // [patsolo]
                { td.setProperty ("soloSetting", (bool) (solo >> t & 1u), nullptr); ++changed; }
            }
            logLine ("seq: mute memory, scene " + juce::String (key / 64 + 1) + " pattern " + juce::String (key % 64 + 1)
                     + " mutes 0x" + juce::String::toHexString ((int) live) + " solos 0x" + juce::String::toHexString ((int) solo)
                     + (changed ? "" : " (unchanged)"));
            if (onMutesSynced && changed > 0) onMutesSynced();
        }
        touched();
    }
    uint32_t patternMuteSnapshot (int s, int k) { syncMutes(); return (uint32_t) pats[s & 63][k & 63].mutes; }   // tests / pages
    uint32_t patternSoloSnapshot (int s, int k) { syncMutes(); return (uint32_t) (pats[s & 63][k & 63].mutes >> 32); }   // [patsolo]

    // Every 5 ms: snapshots back from the engine, pattern changes taking effect, lamps, header position, saving.
    void tick (double now, bool havePanel)
    {
        if (hideHeldTicks > 0) --hideHeldTicks;                         // [testerfix]
        if (shiftHeld && ! shiftHeld()) lenShiftFresh = true;           // [testerfix] SHIFT seen released (also when a
                                                                        // popup swallowed its button event)
        engine.takeRetired ([this] (seq::PatternSnap* p) { recycle (p); });        // [opt C10] reused
        syncMutes();                                                    // [patmute] before a scene change re-reads the tree
        if (const int a = engine.patternAdoptions(); a != lastAdoptions)
        {
            lastAdoptions = a;
            const int key = engine.playingPatternKey();
            if (key >= 0) adoptedPattern (key / 64, key % 64);        // [songx] scene * 64 + pattern
            adoptedTick = true;
        }
        if (deferredScene >= 0 && prepareScene && prepareScene (deferredScene))       // [ondemand] its samples are in
        {
            const int s = deferredScene, k = deferredPattern;
            deferredScene = -1;
            if (auto* old = queueSnap (build (s, k))) delete old;
            logLine ("seq: scene " + juce::String (s + 1) + " loaded, " + (engine.isPlaying() ? "queued" : "selected"));
        }
        if (chainLo >= 0 && chainAt < 0 && engine.isPlaying() && queuedPattern < 0) queueChainNext();
        if (waitPattern >= 0 && queuedPattern < 0 && deferredScene < 0) waitLanded = true;   // [scenekeys] nothing queued any more
        if (waitLanded && heldPatternKey < 0) setMode (Mode::Steps);                      // stock: back to STEP mode
        followTick();                                                // [songx] follow actions decide at each pass start
        engine.setChainActive (chainLo >= 0 || arrangementActive || fr.pend != FollowRun::None);   // [songx] + a follow hand-over   // [system] a chain hands over at the pattern end (PATTERN QUANTIZE aside)
        engine.setLaunchBar (fr.pend == FollowRun::Tracks && fr.pushPend);   // [push2nav] a Push launch: at the next bar
                                                                     // [integrate] so does the arrangement (song)
        showPosition();
        if (mode == Mode::TrackLength && model.selected != readoutSel && repaintHeader) repaintHeader();   // [polylong] TRACK n LENGTH
        readoutSel = model.selected;
        if (havePanel) lamps (now);
        motionTick();                                                // [motionrec] held values, ends, publishing
        if (flushAt > 0.0 && now >= flushAt) flushToTree();
    }

    void transportStopped() { lastStep = -2; showPosition(); }

    Mode currentMode() const { return mode; }
    // [lengthfix] BACK: LENGTH / TRACK LENGTH back to STEP in one press (the SHIFT + PATTERN cycle needs two from LENGTH)
    // [barmeter] whole bars, one step = one bar (1-16), for the LENGTH popup's BARS knob (user 2026-12-09: not a page knob
    // in LENGTH mode: knob 1 is VOLUME on HOME). Up
    // from a part bar = the next whole bar (2 bars + 4 -> 3 bars), down = the whole bars below it (2 bars + 4 -> 2 bars);
    // never lengthens on a turn down (a pattern under one bar stays). The centre readout shows the new length.
    void lengthKnob (int d)
    {
        if (d == 0) return;
        const int len = patternLength();
        const int n = juce::jlimit (1, seq::kMaxSteps / 16, d > 0 ? len / 16 + d : (len + 15) / 16 + d);
        if (d < 0 && n * 16 > len) return;
        setLength (n * 16);
    }
    // [lenpop] the PATTERN LENGTH popup: a tapped bar box (whole bars) / knob 2 = steps of the last bar (stock's LENGTH
    // step keys: under 4 steps in all refused)
    void setPatternLength (int len) { setLength (len); }
    void lastBarKnob (int d)
    {
        if (d == 0) return;
        const int len = patternLength(), base = (len - 1) / 16 * 16;
        const int n = base + juce::jlimit (1, 16, len - base + d);
        if (n >= 4) setLength (n);
    }
    bool leaveLength() { if (mode != Mode::Length && mode != Mode::TrackLength) return false; setMode (Mode::Steps); return true; }
    int selectedTrack() const { return model.selected; }

private:
    struct Pat
    {
        std::unique_ptr<seq::PatternWords> words; int length = 16; bool dirty = false;
        follow::Rule rule; bool ruleDirty = false;                       // [songx] pattern follow action
        std::unique_ptr<follow::Rule[]> trules;                          // [songx] per-track follow actions (16), none = null
        uint64_t mutes = 0; bool muteDirty = false;                      // [patmute] Engine::setPatternMutes value ([patsolo] + solos), 0 = no snapshot
        // [polylong] steps 64.. (bars 5-16), null = none; per-track loop (length 0 = the pattern's, start), RATE index
        // (seq::kRates) and the pattern's phase RESET (seq::kResets index)
        std::unique_ptr<seq::ExtWords> ext;
        int16_t tlen[16] {}, tstart[16] {};
        int8_t trate[16] { 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2 };
        int8_t reset = 0;
        uint16_t mfxOff = 0;                                             // [freeze] per-pattern MIDI FX OFF, bit = track
        uint32_t euc[16] {};                                             // [euclid] seq::Euclid packed, 0 = STANDARD
        Moves mov;                                                       // [eucsq] seq::Move packed per track, 0 = none
        uint32_t gen[16] {}; uint16_t seed[16] {};                       // [generate] seq::Euclid::packGen, SEED
        // [userrhythm] the saved rhythms tracks play (only for patterns that use one)
        using GenCustom = seq::GenCustom;
        std::unique_ptr<GenCustom> cust;
        GenCustom& custW() { if (cust == nullptr) cust = std::make_unique<GenCustom>(); return *cust; }
        uint64_t chit (int t) const { return cust != nullptr ? cust->hits[t & 15] : 0; }
        void custCopy (int dt, const Pat& o, int st)
        {
            if (o.cust == nullptr) { if (cust != nullptr) { cust->hits[dt] = cust->acc[dt] = cust->ghost[dt] = 0; cust->name[dt].clear(); } return; }
            auto& c = custW(); c.hits[dt] = o.cust->hits[st]; c.acc[dt] = o.cust->acc[st]; c.ghost[dt] = o.cust->ghost[st]; c.name[dt] = o.cust->name[st];
        }
        motion::Set motion;                                              // [motionrec] motion lanes (sp16appMotion)
        std::vector<uint32_t> lmodes;                                    // [locks] sorted seq::lockModeEntry list (non-STEP only)
        int lockMode (int t, int s, int word) const
        {
            const uint32_t k = seq::lockModeKey (t, s, word);
            auto it = std::lower_bound (lmodes.begin(), lmodes.end(), k << 2);
            return it != lmodes.end() && (*it >> 2) == k ? (int) (*it & 3u) : 0;
        }
        void setLockMode (int t, int s, int word, int mode)
        {
            const uint32_t k = seq::lockModeKey (t, s, word);
            auto it = std::lower_bound (lmodes.begin(), lmodes.end(), k << 2);
            if (it != lmodes.end() && (*it >> 2) == k) { if (mode == 0) lmodes.erase (it); else *it = k << 2 | (uint32_t) mode; }
            else if (mode != 0) lmodes.insert (it, k << 2 | (uint32_t) mode);
        }
        void clearStepModes (int t, int s) { for (int w = 3; w < seq::kWords; ++w) setLockMode (t, s, w, 0); for (int k = 0; k < 4; ++k) setMixLock (t, s, k, -1, false); }   // [midimixer] + MIXER locks ([stockgaps] + k 3 PROBABILITY)
        // [midimixer] MIDI track MIXER locks (VOLUME / PAN / SEND; the step words are all in use on MIDI tracks): sorted
        // entries seq::lockModeKey (t, s, k) << 8 | latch << 7 | wire value 0..127 (k in the key's word field)
        std::vector<uint32_t> mlocks;
        int mixLock (int t, int s, int k, bool* latch = nullptr) const
        {
            const uint32_t key = seq::lockModeKey (t, s, k);
            auto it = std::lower_bound (mlocks.begin(), mlocks.end(), key << 8);
            if (it == mlocks.end() || (*it >> 8) != key) return -1;
            if (latch != nullptr) *latch = (*it >> 7 & 1u) != 0;
            return (int) (*it & 0x7fu);
        }
        void setMixLock (int t, int s, int k, int v, bool latch)
        {
            const uint32_t key = seq::lockModeKey (t, s, k);
            auto it = std::lower_bound (mlocks.begin(), mlocks.end(), key << 8);
            const bool have = it != mlocks.end() && (*it >> 8) == key;
            const uint32_t e = key << 8 | (latch ? 0x80u : 0u) | (uint32_t) (v & 0x7f);
            if (v < 0) { if (have) mlocks.erase (it); }
            else if (have) *it = e;
            else mlocks.insert (it, e);
        }
        bool anyMixLock (int t, int s) const { for (int k = 0; k < 4; ++k) if (mixLock (t, s, k) >= 0) return true; return false; }
        int stored() const { return ext != nullptr ? ext->steps() : seq::kStockSteps; }   // steps per track held
        bool meterDefault() const
        {
            for (int t = 0; t < 16; ++t) if (tlen[t] != 0 || tstart[t] != 0 || trate[t] != seq::kRateDefault) return false;
            return reset == 0;
        }
        void meterClear() { std::memset (tlen, 0, sizeof tlen); std::memset (tstart, 0, sizeof tstart); std::memset (trate, seq::kRateDefault, sizeof trate); reset = 0; std::memset (euc, 0, sizeof euc); std::memset (gen, 0, sizeof gen); std::memset (seed, 0, sizeof seed); mov.clear(); cust.reset(); }
        void copyMeter (const Pat& o) { std::memcpy (tlen, o.tlen, sizeof tlen); std::memcpy (tstart, o.tstart, sizeof tstart); std::memcpy (trate, o.trate, sizeof trate); reset = o.reset; std::memcpy (euc, o.euc, sizeof euc); std::memcpy (gen, o.gen, sizeof gen); std::memcpy (seed, o.seed, sizeof seed); mov = o.mov; cust.reset (o.cust != nullptr ? new GenCustom (*o.cust) : nullptr); }
        // the track's loop as it plays: [start, start + len) inside the pattern Length
        int loopLen (int t) const { const int l = tlen[t & 15]; return l > 0 && l <= length ? l : length; }
        int loopStart (int t) const { const int l = tlen[t & 15], s = tstart[t & 15]; return l > 0 && l <= length && s + l <= length ? s : 0; }
        // [polylong] one step's words: read (nullptr = not stored: an empty step) / write (storage created / grown)
        const int32_t* r (int t, int s) const
        {
            if (s < 0 || s >= seq::kMaxSteps) return nullptr;
            if (s < seq::kStockSteps) return words != nullptr ? words->step (t, s) : nullptr;
            return ext != nullptr && s < ext->steps() ? ext->step (t, s) : nullptr;
        }
        int32_t* w (int t, int s)
        {
            if (words == nullptr) { words = std::make_unique<seq::PatternWords>(); words->clear(); }
            if (s < seq::kStockSteps) return words->step (t, s);
            if (ext == nullptr) ext = std::make_unique<seq::ExtWords>();
            ext->grow (s + 1);
            return ext->step (t, s);
        }
        bool any() const { return (words != nullptr && words->any()) || (ext != nullptr && ext->any()); }
        bool anyOnTrack (int t) const { return (words != nullptr && words->anyOnTrack (t)) || (ext != nullptr && ext->anyOnTrack (t)); }
    };
    static void assignPat (Pat& d, const Pat& s)                    // [freeze] a full copy (undo)
    {
        if (s.words != nullptr) { if (d.words == nullptr) d.words = std::make_unique<seq::PatternWords>(); *d.words = *s.words; } else d.words.reset();
        if (s.ext != nullptr) d.ext = std::make_unique<seq::ExtWords> (*s.ext); else d.ext.reset();
        d.length = s.length; d.rule = s.rule; d.mutes = s.mutes; d.copyMeter (s); d.lmodes = s.lmodes; d.mfxOff = s.mfxOff;
        d.mlocks = s.mlocks;                                                                  // [midimixer]
        d.motion = s.motion;                                                                  // [motionrec]
        if (s.trules != nullptr) { d.trules.reset (new follow::Rule[16]); std::copy (s.trules.get(), s.trules.get() + 16, d.trules.get()); }
        else d.trules.reset();
    }
    struct FreezeUndo { bool valid = false, newPattern = false; int s = 0, k = 0, back = 0; Pat pat; } freezeUndo;   // [freeze]
    // [push2w2] assignPat + the per-track meter, RESET and the generator state (a whole pattern as Push edits it)
    static void assignPatFull (Pat& d, const Pat& s)
    {
        assignPat (d, s);
        std::memcpy (d.tlen, s.tlen, sizeof d.tlen); std::memcpy (d.tstart, s.tstart, sizeof d.tstart);
        std::memcpy (d.trate, s.trate, sizeof d.trate); d.reset = s.reset;
        std::memcpy (d.euc, s.euc, sizeof d.euc); std::memcpy (d.gen, s.gen, sizeof d.gen); std::memcpy (d.seed, s.seed, sizeof d.seed); d.mov = s.mov;
        d.cust.reset (s.cust != nullptr ? new seq::GenCustom (*s.cust) : nullptr);
    }
    struct EditUndo { bool valid = false; int s = 0, k = 0, back = -1; unsigned serial = 0; Pat pat; } editUndo;   // [push2w2]
    unsigned undoSerial = 0, recUndoSerial = 0;                                                                 // [push2w2]
    static int resetStepsOf (const Pat& pt) { const int b = seq::kResets[juce::jlimit (0, 6, (int) pt.reset)].bars; return b < 0 ? -1 : b * 16; }
    static seq::TrackPlay trackPlayOf (const Pat& pt, int t)
    {
        seq::TrackPlay tp;
        tp.lengthSteps = pt.loopLen (t); tp.startStep = pt.loopStart (t);
        tp.ticksPerStep = seq::kRates[juce::jlimit (0, 5, (int) pt.trate[t & 15])].ticks;
        tp.mfxOff = (pt.mfxOff >> (t & 15) & 1u) != 0;                   // [freeze]
        if ((pt.euc[t & 15] & 1u) != 0 && pt.mov[t & 15] != 0) tp.move = seq::Move::unpack (pt.mov[t & 15], pt.seed[t & 15]);   // [eucsq]
        return tp;
    }
    // [mod163] the mutes a 1.61 - 1.63 project carries behind its data (Mod163.h). They are read at every open for the patterns that
    // have no snapshot of ours (all scenes of bank A: the mod kept them by pattern number); nothing is written for that. A
    // pattern we do write keeps its sp16appMutes, 0 = no snapshot (a DELETE must not bring the mod's back). Root property
    // sp16app163Mutes = the block's content at that time: where the block says something else at the next open, the mod saved
    // the project after us, and its newer snapshot counts.
    mod163::Mutes mutes163;
    uint32_t mutes163New = 0;                                          // while load() reads: patterns the mod changed after us
    void openMod163 (const juce::ValueTree& root, const juce::MemoryBlock& trailer)
    {
        mutes163 = mod163::readMutes (trailer.getData(), trailer.getSize());
        mutes163New = 0;
        if (mutes163.damaged) logLine ("seq: the project's 1.63 mute block is damaged: ignored");
        if (! mutes163.ok) return;
        if (root.hasProperty ("sp16app163Mutes"))
        {
            const auto was = juce::StringArray::fromTokens (root.getProperty ("sp16app163Mutes").toString(), ",", "");
            const auto now = juce::StringArray::fromTokens (juce::String (mutes163.text()), ",", "");
            if (was.size() == 16) for (int k = 0; k < 16; ++k) if (was[k] != now[k]) mutes163New |= 1u << k;
        }
        int n = 0; for (int k = 0; k < 16; ++k) n += mutes163.has >> k & 1;
        logLine ("seq: mutes of the 1.61 - 1.63 mod: " + juce::String (n) + " pattern(s)" + (mutes163New != 0 ? ", some newer than ours" : ""));
    }
    void keepMod163 (juce::ValueTree root, juce::ValueTree pd, int s, int k, uint64_t mutes)
    {
        if (! mutes163.ok || s >= 16 || k >= 16) return;
        if ((mutes & Engine::kPmSaved) == 0 && (mutes163.has >> k & 1u)) pd.setProperty ("sp16appMutes", 0, nullptr);
        const juce::String now (mutes163.text());
        if (root.getProperty ("sp16app163Mutes").toString() != now) root.setProperty ("sp16app163Mutes", now, nullptr);
    }
    // [scenes] read scene s of the tree into pats / defs / shiftArea (load and SCENE MANAGER edits)
    void readScene (const juce::ValueTree& root, int s, int& blobs, int& onSteps)
    {
        auto sd = root.getChildWithName ("SceneData" + juce::String (s));
        for (int t = 0; t < 16; ++t)
        {
            auto q = sd.getChildWithName ("TrackData" + juce::String (t)).getChildWithName ("SequencerData");
            auto& d = defs[s][t];
            d.retrigCount = juce::jlimit (1, 16, (int) q.getProperty ("retriggerCount", 1));
            d.retrigSpeed = (int) q.getProperty ("retriggerSpeed", seq::makeFraction (8));
            d.offset = juce::jlimit (-seq::kOffsetMax, seq::kOffsetMax, (int) q.getProperty ("offset", 0));
            shiftArea[s][t] = (int) q.getProperty ("stepShiftArea", -1);
        }
        sceneRules[s] = getRule (sd, "sp16xFollow");                   // [songx]
        for (int k = 0; k < kS; ++k)                                   // [songx] banks A-D
        {
            auto pd = sd.getChildWithName ("PatternData" + juce::String (k));
            auto& pt = pats[s][k];
            pt.words.reset();
            pt.rule = getRule (pd, "sp16xFollow"); getTrackRules (pd, pt);   // [songx]
            pt.mutes = getMutes (pd); pt.muteDirty = false;                // [patmute]
            if (s < 16 && k < 16 && (mutes163.has >> k & 1u) && sd.isValid())       // [mod163] the mod's snapshot, unless ours is there
            {
                const bool newer = (mutes163New >> k & 1u) != 0 && pt.mutes != 0;
                if (! pd.hasProperty ("sp16appMutes") || newer) { pt.mutes = (uint64_t) (Engine::kPmSaved | mutes163.mask[k]); pt.muteDirty = newer; }
            }
            engine.setPatternMutes (s * 64 + k, pt.mutes);
            pt.length = juce::jlimit (1, seq::kStockSteps, (int) pd.getProperty ("Length", 16));
            pt.ext.reset(); pt.meterClear();
            getLong (pd, pt);                                              // [polylong] bars 5-16, track meters
            if (auto* mb = pd.getProperty ("Steps").getBinaryData())
            {
                juce::MemoryInputStream raw (*mb, false);
                juce::GZIPDecompressorInputStream z (&raw, false, juce::GZIPDecompressorInputStream::zlibFormat);
                juce::MemoryBlock out;
                z.readIntoMemoryBlock (out);
                if (out.getSize() == sizeof (seq::PatternWords::w))
                {
                    pt.words = std::make_unique<seq::PatternWords>();
                    std::memcpy (pt.words->w, out.getData(), out.getSize());
                    for (int t = 0; t < 16; ++t) for (int st = 0; st < 64; ++st) onSteps += seq::stepOn (pt.words->step (t, st));
                    if (pt.ext != nullptr) for (int t = 0; t < 16; ++t) for (int st = 64; st < pt.ext->steps(); ++st) onSteps += seq::stepOn (pt.ext->step (t, st));
                    ++blobs;
                }
            }
            getEchoLocks (pd, pt);                                         // [echotimes]
            getRetrigLocks (pd, pt);                                       // [stockrates]
        }
    }
    // [scenes] a step stock's SceneEditor cleared (saved .prj): as stepInit, FX lanes (words 26..37) numbered 5..10
    static void stepReset (int32_t* w)
    {
        seq::stepInit (w);
        for (int k = 26; k < seq::kWords; ++k) w[k] = (int32_t) (0x3f800000u | (uint32_t) (5 + (k - 26) % 6));
    }
    void patternEdited (int s, int k)
    {
        motionMark (s, k);                                                   // [motionrec] loops / lanes may have changed
        pats[s][k].dirty = true; hasStepsCache[s][k] = -1; ++editGen;
        if (s == scene && k == pattern) snapDirty = 0xffffu;
        if (s == scene) for (int t = 0; t < 16; ++t) if (fr.src[t] == k) snapDirty |= 1u << t;   // [songx] a TRACK follow source
    }
    void sceneEdited (int s)
    {
        ++editGen; touched();
        if (s == scene) { snapDirty = 0xffffu; shadowKey = -1; republish(); }
    }

    Engine& engine;
    home_model_t& model;
    ProjectInfo* project = nullptr;
    bool patternUsedAsModifier = false, patternShiftPress = false;     // [pads audit]
    static constexpr int kS = follow::kSlots;    // [songx] 64 scenes, 64 patterns per scene (banks A-D)
    Pat pats[kS][kS];
    seq::TrackSeqDefaults defs[kS][16];
    int shiftArea[kS][16] {};
    bool defsDirty[kS][16] {};
    int scene = 0, pattern = 0;
    int queuedScene = -1, queuedPattern = -1;
    int deferredScene = -1, deferredPattern = -1;               // [ondemand] a scene key waiting for its samples
    SceneKeys sceneKeysMode = SceneKeys::Pick;                   // [scenekeys]
    int waitScene = -1, waitPattern = -1;                       // the chosen scene, the pattern picked for it (not landed)
    bool waitLanded = false;                                    // the pick plays: STEP mode once its key is up
    int swing = 0, quant = 3;
    Mode mode = Mode::Steps;
    int page = 0;                                // bar shown on the step keys (0..3)
    int held = -1;                               // absolute step held
    // own step whatever other keys are down; keyStep = the step the key pressed (-1 up), keyAt = when, keyWasOn = it was
    // on at the press; keepOn = the step must not go off on its release (a knob edited its locks while held)
    int keyStep[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    double keyAt[16] {};
    bool keyWasOn[16] {};
    bool keepOn[seq::kMaxSteps] {};
    int heldPatternKey = -1;                     // pattern key held (for a chain)
    int chainLo = -1, chainHi = -1, chainNext = -1, chainResume = 0;
    int chainAt = -1;                            // [scenekeys] the chain starts when this scene does (-1 = it runs)
    bool copyValid = false;
    int copyTrack = 0;                           // [fix163] the track the copied step came from
    int32_t copyWords[seq::kWords] {};
    int8_t copyModes[seq::kWords] {};                                 // [locks] the copied step's lock end modes
    int16_t copyMix[4] { -1, -1, -1, -1 };                                // [midimixer] the copied step's MIXER locks (| 0x100 LATCH)
    bool recording = false;
    double recAt = -1.0, recPos = -1.0;                          // [quantfx3] setRecPoint
    int lastStep = -2, lastAdoptions = 0;
    uint32_t pmSeenGen = 0;                      // [patmute] Engine::patternMutesGen seen by syncMutes
    double flushAt = 0.0;
    bool swingDirty = false, quantDirty = false, posDirty = false;

    // ---- [songx] follow actions (UI thread; decided at each pass start, handed over at that pass's end) ------------
    int sceneBank = 0, patBank = 0, lastPlayBank = 0;
    follow::Rule sceneRules[kS];
    bool sceneRuleDirty[kS] {};
    bool adoptedTick = false;
    follow::Rng frng;
    struct FollowRun
    {
        enum Kind { None, Pattern, Scene, Stop, Tracks };
        Kind pend = None;
        int pendKey = -1, key = -1, sceneOf = -1, chainLoSeen = -1, chainHiSeen = -1;
        long plays = 0, scenePlays = 0, chainCycles = 0, lastPass = -1;
        double sceneBars = 0.0;
        bool wasPlaying = false;
        int waitScene = -1, waitPattern = -1;   // [integrate] a SCENE follow waiting for its samples (ON DEMAND)
        long trackPlays[16] {};
        int8_t src[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
        int8_t pendSrc[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
        bool pushPend = false;                  // [push2nav] the queued Tracks hand-over is a Push launch (at the bar)
    } fr;
    // [push2nav] the pattern a track source plays (kStopSrc: none, an empty pattern)
    const Pat& srcPat (int s, int k, int v) const { static const Pat none; return v == kStopSrc ? none : pats[s][v >= 0 ? v : k]; }

    static follow::Rule getRule (const juce::ValueTree& n, const char* id)
    {
        return n.hasProperty (id) ? follow::Rule::unpack ((int) n.getProperty (id)) : follow::Rule();
    }
    static void putRule (juce::ValueTree n, const char* id, const follow::Rule& r)
    {
        if (r.on()) n.setProperty (id, (int) r.pack(), nullptr); else n.removeProperty (id, nullptr);
    }
    // per-track rules: "sp16xFollowTracks" = 16 packed rules (64 bytes, little endian); only while one is on
    static void getTrackRules (const juce::ValueTree& pd, Pat& pt)
    {
        pt.trules.reset();
        if (auto* mb = pd.getProperty ("sp16xFollowTracks").getBinaryData(); mb != nullptr && mb->getSize() >= 64)
        {
            pt.trules.reset (new follow::Rule[16]);
            const auto* b = static_cast<const uint8_t*> (mb->getData());
            for (int t = 0; t < 16; ++t)
                pt.trules[t] = follow::Rule::unpack ((int32_t) ((uint32_t) b[t * 4] | (uint32_t) b[t * 4 + 1] << 8 | (uint32_t) b[t * 4 + 2] << 16 | (uint32_t) b[t * 4 + 3] << 24));
        }
    }
    static void putTrackRules (juce::ValueTree pd, const Pat& pt)
    {
        bool any = false;
        if (pt.trules != nullptr) for (int t = 0; t < 16; ++t) any = any || pt.trules[t].on();
        if (! any) { pd.removeProperty ("sp16xFollowTracks", nullptr); return; }
        juce::MemoryBlock mb (64, true);
        auto* b = static_cast<uint8_t*> (mb.getData());
        for (int t = 0; t < 16; ++t)
        {
            const uint32_t v = (uint32_t) pt.trules[t].pack();
            b[t * 4] = (uint8_t) v; b[t * 4 + 1] = (uint8_t) (v >> 8); b[t * 4 + 2] = (uint8_t) (v >> 16); b[t * 4 + 3] = (uint8_t) (v >> 24);
        }
        pd.setProperty ("sp16xFollowTracks", mb, nullptr);
    }

    // ---- [polylong] our pattern properties (PatternData; stock ignores them, a stock re-save drops them and the
    // re-save sidecar (Resave.h) brings them back while the pattern's stock part is unchanged):
    //   sp16appPatternLength  the real Length when over 64 (stock's Length then = 64: stock plays bars 1-4)
    //   sp16appSteps          zlib of steps 64.. of the 16 tracks (n per track, track-major, 38 words each)
    //   sp16appLength / sp16appStart / sp16appRate  16 comma-separated values (track loop length 0 = the pattern's,
    //                         loop start step, RATE index into seq::kRates; written only when not all default)
    //   sp16appReset          phase RESET (seq::kResets index), only when not FREE
    //   sp16appMfxOff         [freeze] 16-bit track mask: MIDI FX OFF for this pattern's steps (FREEZE TO PATTERN), when not 0
    static void getLong (const juce::ValueTree& pd, Pat& pt)
    {
        if (pd.hasProperty ("sp16appPatternLength") && pt.length == seq::kStockSteps)
            pt.length = juce::jlimit (1, seq::kMaxSteps, (int) pd.getProperty ("sp16appPatternLength"));
        if (auto* mb = pd.getProperty ("sp16appSteps").getBinaryData())
        {
            juce::MemoryInputStream raw (*mb, false);
            juce::GZIPDecompressorInputStream z (&raw, false, juce::GZIPDecompressorInputStream::zlibFormat);
            juce::MemoryBlock out;
            z.readIntoMemoryBlock (out);
            const size_t per = (size_t) 16 * seq::kWords * sizeof (int32_t);
            const int n = (int) (out.getSize() / per);
            if (n > 0 && n <= seq::kMaxSteps - seq::kStockSteps && out.getSize() == per * (size_t) n)
            {
                pt.ext = std::make_unique<seq::ExtWords>();
                pt.ext->grow (seq::kStockSteps + n);
                const auto* src = static_cast<const int32_t*> (out.getData());
                for (int t = 0; t < 16; ++t)
                    std::memcpy (pt.ext->step (t, seq::kStockSteps), src + (size_t) t * (size_t) n * seq::kWords, sizeof (int32_t) * (size_t) n * seq::kWords);
            }
        }
        auto list = [&pd] (const char* id, auto* dst, int lo, int hi)
        {
            if (! pd.hasProperty (id)) return;
            auto v = juce::StringArray::fromTokens (pd.getProperty (id).toString(), ",", "");
            for (int t = 0; t < 16 && t < v.size(); ++t) dst[t] = (std::remove_reference_t<decltype (dst[0])>) juce::jlimit (lo, hi, v[t].getIntValue());
        };
        list ("sp16appLength", pt.tlen, 0, seq::kMaxSteps);
        list ("sp16appStart", pt.tstart, 0, seq::kMaxSteps - 1);
        list ("sp16appRate", pt.trate, 0, 5);
        {   // [euclid] packed seq::Euclid per track (unsigned: list() parses ints)
            if (pd.hasProperty ("sp16appEuclid"))
            {
                auto v = juce::StringArray::fromTokens (pd.getProperty ("sp16appEuclid").toString(), ",", "");
                for (int t = 0; t < 16 && t < v.size(); ++t) pt.euc[t] = (uint32_t) v[t].getLargeIntValue() & 0x3fffffu;
            }
            auto ints = [&pd] (const char* id, auto* dst, juce::int64 mask)                  // [generate]
            {
                if (! pd.hasProperty (id)) return;
                auto v = juce::StringArray::fromTokens (pd.getProperty (id).toString(), ",", "");
                for (int t = 0; t < 16 && t < v.size(); ++t) dst[t] = (std::remove_reference_t<decltype (dst[0])>) (v[t].getLargeIntValue() & mask);
            };
            ints ("sp16appGen", pt.gen, 0x3ffffff);
            ints ("sp16appSeed", pt.seed, 0xffff);
            if (pd.hasProperty ("sp16appMove"))                                               // [eucsq]
            {
                uint64_t mw[16] {}; ints ("sp16appMove", mw, 0xffffffffffffll);
                for (int t = 0; t < 16; ++t) pt.mov.set (t, mw[t]);
            }
            if (pd.hasProperty ("sp16appRhythm"))                                             // [userrhythm]
                for (const auto& l : juce::StringArray::fromLines (pd.getProperty ("sp16appRhythm").toString()))
                {
                    const int c = l.indexOfChar (':');
                    seq::UserRhythm r;
                    if (c <= 0 || ! seq::parseUserRhythm (l.substring (c + 1).toStdString(), r)) continue;
                    const int t = l.substring (0, c).getIntValue() & 15;
                    auto& cu = pt.custW(); cu.hits[t] = r.hits; cu.acc[t] = r.acc; cu.ghost[t] = r.ghost; cu.name[t] = r.name;
                }
        }
        pt.reset = (int8_t) juce::jlimit (0, 6, (int) pd.getProperty ("sp16appReset", 0));
        pt.mfxOff = (uint16_t) ((int) pd.getProperty ("sp16appMfxOff", 0) & 0xffff);   // [freeze]
        pt.mlocks.clear();                                                    // [midimixer] sp16appMixLocks: 4 bytes each, LE entries
        if (auto* mb = pd.getProperty ("sp16appMixLocks").getBinaryData())
        {
            const auto* e = static_cast<const uint8_t*> (mb->getData());
            for (size_t i = 0; i + 4 <= mb->getSize(); i += 4)
            {
                const uint32_t v = (uint32_t) e[i] | (uint32_t) e[i + 1] << 8 | (uint32_t) e[i + 2] << 16 | (uint32_t) e[i + 3] << 24;
                // [stockgaps] + k 3 = MIDI step PROBABILITY
                if (seq::lockModeEntryWord (v >> 6) <= kMidiProbK) pt.setMixLock (seq::lockModeEntryTrack (v >> 6), seq::lockModeEntryStep (v >> 6), seq::lockModeEntryWord (v >> 6), (int) (v & 0x7fu), (v & 0x80u) != 0);
            }
        }
        pt.motion.clear();                                                    // [motionrec] sp16appMotion (Motion.h Set::encode)
        if (auto* mb = pd.getProperty ("sp16appMotion").getBinaryData())
            pt.motion.decode (static_cast<const uint8_t*> (mb->getData()), mb->getSize());
        pt.lmodes.clear();                                                    // [locks] sp16appLockModes
        if (auto* mb = pd.getProperty ("sp16appLockModes").getBinaryData())
        {
            const auto* e = static_cast<const uint8_t*> (mb->getData());
            for (size_t i = 0; i + 4 <= mb->getSize(); i += 4)
            {
                const uint32_t v = (uint32_t) e[i] | (uint32_t) e[i + 1] << 8 | (uint32_t) e[i + 2] << 16 | (uint32_t) e[i + 3] << 24;
                if ((v & 3u) != 0 && (v & 3u) != 3u && seq::lockModeAllowed (seq::lockModeEntryWord (v), (int) (v & 3u)))
                    pt.setLockMode (seq::lockModeEntryTrack (v), seq::lockModeEntryStep (v), seq::lockModeEntryWord (v), (int) (v & 3u));
            }
        }
    }
    // [patmute] sp16appMutes = Engine::kPmSaved (bit 16, the "saved" flag) | the 16-bit track mute mask; absent = no snapshot
    // [patsolo] sp16appSolos = the same for the solo mask (a project saved before solos had none: the live solos stay)
    static uint32_t getPart (const juce::ValueTree& pd, const char* id)
    {
        if (! pd.hasProperty (id)) return 0;
        const uint32_t v = (uint32_t) (int) pd.getProperty (id);
        return (v & Engine::kPmSaved) != 0 ? v & (Engine::kPmSaved | 0xffffu) : 0u;
    }
    static void putPart (juce::ValueTree pd, const char* id, uint32_t v)
    {
        if ((v & Engine::kPmSaved) != 0) pd.setProperty (id, (int) (v & (Engine::kPmSaved | 0xffffu)), nullptr);
        else pd.removeProperty (id, nullptr);
    }
    static uint64_t getMutes (const juce::ValueTree& pd) { return getPart (pd, "sp16appMutes") | (uint64_t) getPart (pd, "sp16appSolos") << 32; }
    static void putMutes (juce::ValueTree pd, uint64_t v) { putPart (pd, "sp16appMutes", (uint32_t) v); putPart (pd, "sp16appSolos", (uint32_t) (v >> 32)); }
    // ---- [echotimes] step locks on an added DELAY TIME (fx/EchoTimes.h). In memory such a lock word holds a code no stock
    // lock has (fx::kEchoAddedLane + list place), so copies, moves and clears of steps carry it. In the project the word
    // holds the lock of stock's nearest entry (stock plays that) and PatternData's sp16xTimeLocks names ours:
    // "track,step,fx,time;" each (1-based, e.g. "3,17,1,1/3;"). An entry counts only while the word is still that lock.
    static const fx::ParamInfo& delayTime() { return fx::stock::kInsertDelayType.params[0]; }
    static constexpr int kEchoWord[2] = { 26, 32 };                      // TIME = the first lane of FX1 / FX2
    // [stockrates] the same for RETRIGGER SPD locks on the two lengths only old projects have (SeqCore.h entries 9, 10):
    // the word holds stock's 1/64, PatternData's sp16xRetrigLocks "track,step,name;" names ours
    static constexpr int kRetrigWord = 3 + 0xc;
    static bool retrigLock (int32_t w) { const int32_t v = seq::wordValue (w); return (w & 0xff) == 0xc && v >= seq::kRetrigStock && v < seq::kRetrigAll; }
    static void putRetrigLocks (juce::ValueTree pd, const Pat& pt)
    {
        juce::String s;
        for (int t = 0; t < 16; ++t)
            for (int st = 0; st < pt.stored(); ++st)
                if (const int32_t* w = pt.r (t, st)) if (retrigLock (w[kRetrigWord])) s << (t + 1) << "," << (st + 1) << "," << seq::kRetrigSpeeds[seq::wordValue (w[kRetrigWord])].name << ";";
        if (s.isNotEmpty()) pd.setProperty ("sp16xRetrigLocks", s, nullptr); else pd.removeProperty ("sp16xRetrigLocks", nullptr);
    }
    static void getRetrigLocks (const juce::ValueTree& pd, Pat& pt)
    {
        if (pt.words == nullptr || ! pd.hasProperty ("sp16xRetrigLocks")) return;
        for (const auto& e : juce::StringArray::fromTokens (pd.getProperty ("sp16xRetrigLocks").toString(), ";", ""))
        {
            const auto a = juce::StringArray::fromTokens (e, ",", "");
            const int t = a[0].getIntValue() - 1, st = a[1].getIntValue() - 1;
            if (a.size() != 3 || t < 0 || t > 15 || st < 0 || st >= pt.stored()) continue;
            int32_t* w = pt.w (t, st);
            for (int i = seq::kRetrigStock; i < seq::kRetrigAll; ++i)
                if (a[2] == seq::kRetrigSpeeds[i].name && (w[kRetrigWord] & 0xff) == 0xc && seq::wordValue (w[kRetrigWord]) == 0) { seq::paramSetRaw (w, 0xc, i); break; }
        }
    }
    static bool echoLock (int32_t w)
    {
        const int32_t v = seq::wordValue (w);
        return (w & 0xff) != seq::kCcLaneId && v >= fx::kEchoAddedLane && v < fx::kEchoAddedLane + delayTime().times->n;
    }
    static bool echoLocks (const Pat& pt)
    {
        for (int t = 0; t < 16; ++t)
            for (int st = 0; st < pt.stored(); ++st)
                if (const int32_t* w = pt.r (t, st)) if (echoLock (w[kEchoWord[0]]) || echoLock (w[kEchoWord[1]]) || retrigLock (w[kRetrigWord])) return true;
        return false;
    }
    static int32_t echoWordStored (int32_t w)                            // the word as saved
    {
        const int32_t raw = fx::valueToLane (delayTime(), fx::echoStored (delayTime(), fx::laneToValue (delayTime(), seq::wordValue (w))));
        return (int32_t) ((((uint32_t) raw & 0x3fffffu) << 8) | ((uint32_t) w & 0xffu));
    }
    static void echoLocksOut (int32_t* w)
    {
        for (const int k : kEchoWord) if (echoLock (w[k])) w[k] = echoWordStored (w[k]);
        if (retrigLock (w[kRetrigWord])) seq::paramSetRaw (w, 0xc, 0);
    }
    static void putEchoLocks (juce::ValueTree pd, const Pat& pt)
    {
        juce::String s;
        for (int t = 0; t < 16; ++t)
            for (int st = 0; st < pt.stored(); ++st)
                if (const int32_t* w = pt.r (t, st))
                    for (int f = 0; f < 2; ++f)
                        if (echoLock (w[kEchoWord[f]]))
                            s << (t + 1) << "," << (st + 1) << "," << (f + 1) << "," << fx::echoEntry (*delayTime().times, seq::wordValue (w[kEchoWord[f]]) - fx::kEchoAddedLane).text << ";";
        if (s.isNotEmpty()) pd.setProperty ("sp16xTimeLocks", s, nullptr); else pd.removeProperty ("sp16xTimeLocks", nullptr);
    }
    static void getEchoLocks (const juce::ValueTree& pd, Pat& pt)
    {
        if (pt.words == nullptr || ! pd.hasProperty ("sp16xTimeLocks")) return;
        for (const auto& e : juce::StringArray::fromTokens (pd.getProperty ("sp16xTimeLocks").toString(), ";", ""))
        {
            const auto a = juce::StringArray::fromTokens (e, ",", "");
            if (a.size() != 4) continue;
            const int t = a[0].getIntValue() - 1, st = a[1].getIntValue() - 1, f = a[2].getIntValue() - 1;
            const int32_t v = fx::echoFromText (delayTime(), a[3].toRawUTF8());
            if (t < 0 || t > 15 || st < 0 || st >= pt.stored() || f < 0 || f > 1 || v < 0) continue;
            int32_t& w = pt.w (t, st)[kEchoWord[f]];
            const int32_t ours = (int32_t) ((((uint32_t) fx::valueToLane (delayTime(), v) & 0x3fffffu) << 8) | ((uint32_t) w & 0xffu));
            if ((w & 0xff) != seq::kCcLaneId && w == echoWordStored (ours)) w = ours;
        }
    }
    static void putLong (juce::ValueTree pd, const Pat& pt)
    {
        putEchoLocks (pd, pt);                                           // [echotimes]
        putRetrigLocks (pd, pt);                                         // [stockrates]
        {   // [locks] lock end modes: 4 bytes per entry (little endian seq::lockModeEntry), only modes on a lock that exists
            juce::MemoryBlock mb;
            for (const auto e : pt.lmodes)
            {
                const int32_t* w = pt.r (seq::lockModeEntryTrack (e), seq::lockModeEntryStep (e));
                if (w == nullptr || seq::wordValue (w[seq::lockModeEntryWord (e)]) == seq::kNoLock) continue;
                const uint8_t b[4] = { (uint8_t) e, (uint8_t) (e >> 8), (uint8_t) (e >> 16), (uint8_t) (e >> 24) };
                mb.append (b, 4);
            }
            if (mb.getSize() > 0) pd.setProperty ("sp16appLockModes", mb, nullptr); else pd.removeProperty ("sp16appLockModes", nullptr);
        }
        {   // [midimixer] MIDI track MIXER locks
            juce::MemoryBlock mb;
            for (const auto e : pt.mlocks) { const uint8_t b[4] = { (uint8_t) e, (uint8_t) (e >> 8), (uint8_t) (e >> 16), (uint8_t) (e >> 24) }; mb.append (b, 4); }
            if (mb.getSize() > 0) pd.setProperty ("sp16appMixLocks", mb, nullptr); else pd.removeProperty ("sp16appMixLocks", nullptr);
        }
        {   // [motionrec] motion lanes
            const auto b = pt.motion.encode();
            if (! b.empty()) pd.setProperty ("sp16appMotion", juce::MemoryBlock (b.data(), b.size()), nullptr); else pd.removeProperty ("sp16appMotion", nullptr);
        }
        if (pt.length > seq::kStockSteps) pd.setProperty ("sp16appPatternLength", pt.length, nullptr);
        else pd.removeProperty ("sp16appPatternLength", nullptr);
        if (pt.ext != nullptr && pt.ext->n > 0 && (pt.length > seq::kStockSteps || pt.ext->anyData()))   // [lengthfix] + locks
        {
            juce::MemoryOutputStream mo;
            {
                juce::GZIPCompressorOutputStream z (mo);
                const bool echo = echoLocks (pt);                               // [echotimes] as the stock steps above
                std::vector<int32_t> c;
                for (int t = 0; t < 16; ++t)
                {
                    const int32_t* w = pt.ext->step (t, seq::kStockSteps);
                    const size_t len = (size_t) pt.ext->n * seq::kWords;
                    if (echo)
                    {
                        c.assign (w, w + len);
                        for (size_t i = 0; i < len; i += seq::kWords) echoLocksOut (c.data() + i);
                        w = c.data();
                    }
                    z.write (w, sizeof (int32_t) * len);
                }
            }
            pd.setProperty ("sp16appSteps", mo.getMemoryBlock(), nullptr);
        }
        else pd.removeProperty ("sp16appSteps", nullptr);
        auto put = [&pd] (const char* id, const auto* v, int def)
        {
            bool any = false;
            juce::StringArray a;
            for (int t = 0; t < 16; ++t) { any = any || v[t] != def; a.add (juce::String ((int) v[t])); }
            if (any) pd.setProperty (id, a.joinIntoString (","), nullptr); else pd.removeProperty (id, nullptr);
        };
        put ("sp16appLength", pt.tlen, 0);
        put ("sp16appStart", pt.tstart, 0);
        put ("sp16appRate", pt.trate, seq::kRateDefault);
        {   // [euclid] none in STANDARD: the property is left out
            bool any = false; juce::StringArray a;
            for (int t = 0; t < 16; ++t) { any = any || pt.euc[t] != 0; a.add (juce::String ((juce::int64) pt.euc[t])); }
            if (any) pd.setProperty ("sp16appEuclid", a.joinIntoString (","), nullptr); else pd.removeProperty ("sp16appEuclid", nullptr);
            auto outs = [&pd] (const char* id, const auto& v)                                 // [generate]
            {
                bool any2 = false; juce::StringArray b;
                for (int t = 0; t < 16; ++t) { any2 = any2 || v[t] != 0; b.add (juce::String ((juce::int64) v[t])); }
                if (any2) pd.setProperty (id, b.joinIntoString (","), nullptr); else pd.removeProperty (id, nullptr);
            };
            outs ("sp16appGen", pt.gen);
            outs ("sp16appSeed", pt.seed);
            outs ("sp16appMove", pt.mov);                                                     // [eucsq]
            juce::StringArray rl;                                                             // [userrhythm]
            for (int t = 0; t < 16; ++t)
                if (pt.chit (t) != 0 && (pt.gen[t] >> 25 & 1u) != 0)
                {
                    seq::UserRhythm r; r.name = pt.cust->name[t]; r.hits = pt.cust->hits[t]; r.acc = pt.cust->acc[t]; r.ghost = pt.cust->ghost[t];
                    r.steps = 64; while (r.steps > 1 && ((r.hits | r.ghost) >> (r.steps - 1) & 1) == 0) --r.steps;
                    rl.add (juce::String (t) + ":" + juce::String (seq::formatUserRhythm (r)));
                }
            if (rl.isEmpty()) pd.removeProperty ("sp16appRhythm", nullptr); else pd.setProperty ("sp16appRhythm", rl.joinIntoString ("\n"), nullptr);
        }
        if (pt.reset != 0) pd.setProperty ("sp16appReset", (int) pt.reset, nullptr); else pd.removeProperty ("sp16appReset", nullptr);
        if (pt.mfxOff != 0) pd.setProperty ("sp16appMfxOff", (int) pt.mfxOff, nullptr); else pd.removeProperty ("sp16appMfxOff", nullptr);   // [freeze]
    }

    void followReset()
    {
        const bool wp = fr.wasPlaying;
        fr = FollowRun();
        fr.wasPlaying = wp;
    }
    // a pick by the user / the arrangement: our queued hand-over is gone (the new queue replaces it)
    void followCancel()
    {
        fr.waitScene = -1;                                         // [integrate] a scene follow waiting to load is gone too
        if (fr.pend == FollowRun::None) return;
        fr.pend = FollowRun::None; fr.pushPend = false;
        engine.setLaunchBar (false);                               // [push2nav]
        engine.setChainActive (chainLo >= 0 || arrangementActive);   // the user's pick follows PATTERN QUANTIZE again
    }
    uint64_t usedPatterns (int s) const
    {
        uint64_t m = 0;
        for (int k = 0; k < kS; ++k) if (hasSteps (s, k)) m |= 1ull << k;
        return m;
    }
    uint64_t usedTrackPatterns (int s, int t) const
    {
        uint64_t m = 0;
        for (int k = 0; k < kS; ++k) if (pats[s][k].anyOnTrack (t)) m |= 1ull << k;
        return m;
    }
    uint64_t usedScenes() const
    {
        uint64_t m = 0;
        const int n = project != nullptr ? project->numScenes : 16;
        for (int s = 0; s < n && s < kS; ++s)
        {
            bool u = project != nullptr && ! sceneops::tracksEmpty (project->tree, s);
            for (int k = 0; k < kS && ! u; ++k) u = hasSteps (s, k);
            if (u) m |= 1ull << s;
        }
        return m;
    }
    void queueFollow (FollowRun::Kind kind, int s, int k, const int8_t* src = nullptr)
    {
        fr.pend = kind; fr.pendKey = s * 64 + k; fr.pushPend = false;
        engine.setLaunchBar (false);                               // [push2nav] launchTrack sets it again
        if (src != nullptr) std::memcpy (fr.pendSrc, src, sizeof fr.pendSrc);
        queuedScene = s; queuedPattern = k;
        engine.setChainActive (true);                              // before the queue: hand over at the pass end
        auto* q = build (s, k, src);
        q->bounceOnStop = true;                                    // [patmute] a STOP puts it back (followTick)
        if (auto* old = queueSnap (q)) delete old;
    }
    void queueStop()
    {
        auto* p = new seq::PatternSnap();                         // no steps: nothing sounds after the pass
        snapMeta.erase (p);
        p->scene = scene; p->pattern = pattern; p->length = patternLength(); p->stopMark = true;
        for (auto& tr : p->track) { tr.lengthSteps = p->length; tr.ticksPerStep = seq::kPpq / 4; tr.startStep = 0; }
        fr.pend = FollowRun::Stop; fr.pendKey = scene * 64 + pattern;
        engine.setChainActive (true);
        if (auto* old = queueSnap (p)) delete old;
        logLine ("seq: follow STOP at the end of this pass");
    }
    void followTick()
    {
        const bool adopted = adoptedTick;
        adoptedTick = false;
        if (engine.takeFollowStop())
        {   // the engine stopped at the pass end: the real pattern back in place, then the shell's STOP
            followReset(); fr.wasPlaying = false;
            republish();
            logLine ("seq: follow STOP");
            if (onFollowStop) onFollowStop();
            return;
        }
        if (engine.patternAdoptions() != lastAdoptions) return;       // an adoption not seen yet: both next tick
        const bool playing = engine.isPlaying();
        if (! playing)
        {
            if (fr.wasPlaying || fr.pend != FollowRun::None)
            {   // STOP: the pattern that was playing stays (a stopped engine takes a queued hand-over at once: put the
                // plain pattern back - the follow target / STOP mark / track mix never becomes the stopped pattern)
                bool anySrc = false;
                for (auto v : fr.src) anySrc = anySrc || v != -1;   // [push2nav] a stopped track too
                const int k = fr.pend != FollowRun::None && fr.key >= 0 ? fr.key : scene * 64 + pattern;
                const bool restore = fr.pend != FollowRun::None || anySrc;
                followReset(); fr.wasPlaying = false;
                if (restore)
                {
                    queuedScene = k / 64; queuedPattern = k % 64;
                    if (auto* old = queueSnap (build (k / 64, k % 64))) delete old;
                    logLine ("seq: STOP: back on scene " + juce::String (k / 64 + 1) + " pattern " + juce::String (k % 64 + 1));
                }
            }
            return;
        }
        if (fr.waitScene >= 0 && fr.pend == FollowRun::None && (! prepareScene || prepareScene (fr.waitScene)))
        {   // [integrate] the follow target's samples are in: hand over at the end of this pass
            const int t = fr.waitScene, k = fr.waitPattern;
            fr.waitScene = -1;
            queueFollow (FollowRun::Scene, t, k);
            logLine ("seq: follow scene " + juce::String (t + 1) + " loaded, at the end of this pass");
        }
        const long pc = engine.passCount();
        const bool started = ! fr.wasPlaying;
        if (started) followAhead();                                 // [lookahead] PLAY: the tempo / arrangement now
        if (! started && ! adopted && pc == fr.lastPass) return;
        const bool newPass = pc != fr.lastPass;                     // [push2nav] false = a mid-pass (bar) adoption
        fr.wasPlaying = true; fr.lastPass = pc;
        followPass (adopted, started, newPass);
    }
    void followPass (bool adopted, bool started, bool newPass = true)
    {
        const int key = scene * 64 + pattern;
        const auto pend = fr.pend;
        const bool pushPend = fr.pushPend;
        fr.pend = FollowRun::None; fr.pushPend = false;
        if (adopted && ! started && ! newPass && pend == FollowRun::Tracks && pushPend && key == fr.pendKey && ! arrangementActive)
        {   // [push2nav] a Push launch took over at a bar inside the pass: the sources change, nothing is counted (no
            // pass ended: follow COUNT, scene bars and the rules wait for the real pass end)
            for (int t = 0; t < 16; ++t) if (fr.src[t] != fr.pendSrc[t]) { fr.trackPlays[t] = 0; fr.src[t] = fr.pendSrc[t]; }
            shadowKey = -1;
            return;
        }
        if (arrangementActive) { followReset(); fr.key = key; fr.sceneOf = scene; return; }   // the arrangement overrides
        bool srcChanged = false;
        if (adopted && pend == FollowRun::Tracks && key == fr.pendKey)
        {   // our track switch took over: those tracks start counting again
            for (int t = 0; t < 16; ++t) if (fr.src[t] != fr.pendSrc[t]) { fr.trackPlays[t] = 0; fr.src[t] = fr.pendSrc[t]; }
            srcChanged = true;
        }
        else if (started || key != fr.key || adopted)
        {   // another pattern (or the same one picked again, or PLAY): every track back on it, counts from 1
            if (key != fr.key || started) fr.plays = 0;
            for (int t = 0; t < 16; ++t) { if (fr.src[t] != -1) srcChanged = true; fr.src[t] = -1; fr.trackPlays[t] = 0; }   // [push2nav] stopped too
            if (started || scene != fr.sceneOf) { fr.scenePlays = 0; fr.sceneBars = 0.0; fr.sceneOf = scene; }
        }
        if (srcChanged) { shadowKey = -1; }
        fr.key = key;
        ++fr.plays; ++fr.scenePlays;
        for (auto& n : fr.trackPlays) ++n;
        const double passBars = patternLength() / 16.0, barsBefore = fr.sceneBars;
        fr.sceneBars += passBars;
        if (chainLo != fr.chainLoSeen || chainHi != fr.chainHiSeen) { fr.chainCycles = 0; fr.chainLoSeen = chainLo; fr.chainHiSeen = chainHi; }
        if (chainAt >= 0) return;                                  // [scenekeys] a chain picked for the next scene
        if (queuedPattern >= 0 && chainLo < 0 && ! adopted) return;   // the user queued a pattern: it goes first
        if (fr.waitScene >= 0) return;                              // [integrate] a scene follow still loading decides

        // SCENE (wins over the pattern / track rules of this pass)
        const auto& sr = sceneRules[scene];
        if (sr.on() && (sr.bars ? follow::firesOnBars (sr, barsBefore, passBars, frng) : follow::firesOnPlay (sr, fr.scenePlays, frng)))
        {
            if (sr.act == follow::Stop) { queueStop(); return; }
            int t = follow::pick (sr, scene, scene, usedScenes(), frng);
            if (t >= 0 && t != scene && project != nullptr && t >= project->numScenes && ensureScene) ensureScene (t);
            if (t >= 0 && t != scene && (project == nullptr || t < project->numScenes))
            {
                if (onFollowScene) onFollowScene (t);
                chainLo = chainHi = chainNext = chainAt = -1;
                if (prepareScene && ! prepareScene (t))
                {   // [integrate] ON DEMAND: like a scene key - this scene keeps playing (whole passes) until t's samples
                    // are in, then the hand-over is queued for the end of the pass then playing (followWaitTick)
                    fr.waitScene = t; fr.waitPattern = pattern;
                    logLine ("seq: follow scene " + juce::String (scene + 1) + " -> " + juce::String (t + 1) + " waiting for its samples");
                    return;
                }
                queueFollow (FollowRun::Scene, t, pattern);
                logLine ("seq: follow scene " + juce::String (scene + 1) + " -> " + juce::String (t + 1) + " at the end of this pass");
                return;
            }
        }
        // PATTERN (a chain counts as one: the rule of its first pattern, per whole cycle, at its last pattern)
        follow::Rule pr = pats[scene][pattern].rule;
        int lo = pattern, hi = pattern;
        long plays = fr.plays;
        bool decide = true;
        if (chainLo >= 0)
        {
            decide = pattern == chainHi;
            if (decide) { pr = pats[scene][chainLo].rule; lo = chainLo; hi = chainHi; plays = ++fr.chainCycles; }
        }
        if (decide && pr.on() && follow::firesOnPlay (pr, plays, frng))
        {
            if (pr.act == follow::Stop) { queueStop(); return; }
            const int t = follow::pick (pr, lo, hi, usedPatterns (scene), frng);
            if (t >= 0 && ! (lo == hi && t == pattern))
            {
                chainLo = chainHi = chainNext = chainAt = -1;
                queueFollow (FollowRun::Pattern, scene, t);
                logLine ("seq: follow pattern " + juce::String (pattern + 1) + " -> " + juce::String (t + 1) + " at the end of this pass");
                return;
            }
        }
        if (chainLo >= 0) return;                                  // chains: no track follow
        // TRACKS: the rule of the pattern each track plays now
        int8_t ns[16];
        bool any = false;
        for (int t = 0; t < 16; ++t)
        {
            ns[t] = fr.src[t];
            if (fr.src[t] == kStopSrc) continue;                    // [push2nav] a stopped track: no rule
            const int k = fr.src[t] < 0 ? pattern : fr.src[t];
            const auto tr = trackRule (scene, k, t);
            if (! tr.on() || tr.act == follow::Stop || ! follow::firesOnPlay (tr, fr.trackPlays[t], frng)) continue;
            const int g = follow::pick (tr, k, k, usedTrackPatterns (scene, t), frng);
            if (g < 0 || g == k) continue;
            ns[t] = (int8_t) (g == pattern ? -1 : g); any = true;
            logLine ("seq: follow track " + juce::String (t + 1) + " -> steps of pattern " + juce::String (g + 1) + " at the end of this pass");
        }
        if (any) queueFollow (FollowRun::Tracks, scene, pattern, ns);
    }

    static int stepIndex (const char* n)
    {
        if (std::strncmp (n, "step", 4) != 0) return -1;
        const int k = std::atoi (n + 4);
        return k >= 1 && k <= 16 ? k - 1 : -1;
    }
    static int barIndex (const char* n)
    {
        if (std::strncmp (n, "bar", 3) != 0) return -1;
        const int k = std::atoi (n + 3);
        return k >= 1 && k <= 4 ? k - 1 : -1;
    }

    void touched() { flushAt = juce::Time::getMillisecondCounterHiRes() / 1000.0 + 0.5; }

    seq::PatternWords* edit (int track = -1)     // the shown pattern's words, created empty on first edit
    {                                            // track: the one the caller changes (-1 = any / all)
        snapDirty |= track >= 0 && track < 16 ? 1u << track : 0xffffu;   // [opt C10]
        auto& pt = pats[scene][pattern];
        if (pt.words == nullptr) { pt.words = std::make_unique<seq::PatternWords>(); pt.words->clear(); }
        pt.dirty = true;
        hasStepsCache[scene][pattern] = -1;      // [opt A5] the caller may switch steps on / off
        ++editGen;                               // [opt A5] step lamps
        return pt.words.get();
    }
    void changed() { touched(); republish(); }
    int32_t* editStep (int t, int s) { edit (t); return pats[scene][pattern].w (t, s); }   // [polylong] any step 0..255
    struct RecHeld { int step = -1, scene = -1, pattern = -1; double at = 0.0; };
    RecHeld recHeld[16];                                                 // [gatehold] the step a held REC pad wrote

    // [songx] src: per track the pattern whose steps that track plays (TRACK follow action), -1 / nullptr = pattern k
    seq::PatternSnap* build (int s, int k, const int8_t* src = nullptr) const
    {
        auto* p = new seq::PatternSnap();
        snapMeta.erase (p);                                  // [opt C10]
        p->scene = s; p->pattern = k; p->length = pats[s][k].length;
        p->resetSteps = resetStepsOf (pats[s][k]);                   // [polylong]
        for (int t = 0; t < 16; ++t)
        {
            const auto& pt = srcPat (s, k, src != nullptr ? src[t] : -1);   // [songx] [push2nav] kStopSrc = none
            decodeInto (*p, s, t, pt, isSampleTrack (s, t));          // [polylong] one path with the shadow's
        }
        return p;
    }
    // [pads] track probability defaults: stock's .prj has no slot (1.61 kept them in RAM only); ours live in
    // /root/data/sp16app_trkprob.xml, one element per project file name, attribute "s<scene>t<track>" = value.
    bool probDirty = false;
    static juce::File probFile() { return juce::File (PLAT_DATA_DIR "/sp16app_trkprob.xml"); }
    juce::String probKey() const { return project != nullptr ? project->file.getFileName() : juce::String(); }
    void loadTrackProbs()
    {
        const auto key = probKey();
        if (key.isEmpty()) return;
        if (auto xml = juce::XmlDocument::parse (probFile()))
            for (auto* e : xml->getChildIterator())
                if (e->getStringAttribute ("file") == key)
                    for (int s = 0; s < kS; ++s) for (int t = 0; t < 16; ++t)
                        defs[s][t].prob = juce::jlimit (0, pads::kProbMaxEdit, e->getIntAttribute ("s" + juce::String (s) + "t" + juce::String (t), 0));
    }
    void saveTrackProbs() const
    {
        const auto key = probKey();
        if (key.isEmpty()) return;
        auto xml = juce::XmlDocument::parse (probFile());
        if (xml == nullptr) xml = std::make_unique<juce::XmlElement> ("SP16TRKPROB");
        juce::XmlElement* e = nullptr;
        for (auto* c : xml->getChildIterator()) if (c->getStringAttribute ("file") == key) e = c;
        if (e == nullptr) { e = xml->createNewChildElement ("PROJECT"); e->setAttribute ("file", key); }
        for (int s = 0; s < kS; ++s) for (int t = 0; t < 16; ++t)
        {
            const auto a = "s" + juce::String (s) + "t" + juce::String (t);
            if (defs[s][t].prob != 0) e->setAttribute (a, defs[s][t].prob); else e->removeAttribute (a);
        }
        if (! xml->writeTo (probFile())) logLine ("seq: track probabilities not saved");
    }
    bool velocityEffective (int t) const                                          // [pads audit] AMP ENVELOPE VELOCITY
    {
        if (project == nullptr) return true;
        auto td = project->tree.getChildWithName ("SceneData" + juce::String (scene)).getChildWithName ("TrackData" + juce::String (t));
        return (bool) td.getChildWithName ("AmpEnvelopeData").getProperty ("bVelocityEffective", false);
    }
    bool isSampleTrack (int s, int t) const                                       // [pads]
    {
        if (project == nullptr) return true;
        auto td = project->tree.getChildWithName ("SceneData" + juce::String (s)).getChildWithName ("TrackData" + juce::String (t));
        return td.getProperty ("trackMode", "Sample").toString() == "Sample";
    }
    // [opt C10] an edit republishes the shown pattern from a UI-private decoded copy (`shadow`) in which only the
    // tracks whose inputs changed are decoded again: the edited track(s) (snapDirty, set by edit (t) / clearLanes),
    // any track whose SequencerData defaults or TRACK TYPE (sample-only probability) differ from what the shadow was
    // decoded with. A pattern / scene / length / words change decodes everything. The engine still gets a whole new
    // snapshot (copied from the shadow into a recycled buffer): published snapshots are never written.
    // SP16_SNAP_FULL builds every edit from scratch (the old path, for measurement).
    std::unique_ptr<seq::PatternSnap> shadow;
    int shadowKey = -1, shadowLen = -1;
    const seq::PatternWords* shadowWords = nullptr;
    const seq::ExtWords* shadowExt = nullptr; int shadowExtN = 0, shadowReset = 0;       // [polylong]
    const seq::ExtWords* shadowSrcExt[16] {}; int shadowSrcExtN[16] {};
    seq::TrackSeqDefaults shadowDefs[16];
    int8_t shadowSrc[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // [songx]
    const seq::PatternWords* shadowSrcWords[16] {};
    int shadowSrcLen[16] {};
    bool shadowSample[16] {};
    uint32_t snapDirty = 0xffffu;
    // Buffers we filled from the shadow remember which shadow content they hold (epoch = one full decode of one
    // pattern, ver = per-track decode count), so a recycled one only needs the tracks decoded since.
    struct SnapMeta { uint32_t epoch = 0, ver[16] {}; };
    uint32_t shadowEpoch = 0, shadowVer[16] {};
    // every allocation erases its address here first, so a deleted buffer's entry can never describe a new one
    mutable std::map<const seq::PatternSnap*, SnapMeta> snapMeta;   // filled from the shadow (published or free)
    std::vector<seq::PatternSnap*> freeSnaps;          // retired snapshots, reused (UI thread only)
    void recycle (seq::PatternSnap* p)
    {
        if (p == nullptr) return;
        if (freeSnaps.size() < 4) { freeSnaps.push_back (p); return; }
        snapMeta.erase (p);
        delete p;
    }
    seq::PatternSnap* fromShadow()
    {   // a buffer holding the shadow's content now
        seq::PatternSnap* p = nullptr;
        for (size_t i = 0; i < freeSnaps.size() && p == nullptr; ++i)       // prefer one of this epoch
            if (auto it = snapMeta.find (freeSnaps[i]); it != snapMeta.end() && it->second.epoch == shadowEpoch)
            { p = freeSnaps[i]; freeSnaps.erase (freeSnaps.begin() + (long) i); }
        if (p == nullptr && ! freeSnaps.empty()) { p = freeSnaps.back(); freeSnaps.pop_back(); }
        if (p == nullptr) { p = new seq::PatternSnap(); snapMeta.erase (p); }
        auto& m = snapMeta[p];
        // [polylong] copies bounded to the steps each track uses (a snapshot holds 16 x 256 steps)
        const bool all = m.epoch != shadowEpoch;
        p->scene = shadow->scene; p->pattern = shadow->pattern; p->length = shadow->length;
        p->stopMark = shadow->stopMark; p->resetSteps = shadow->resetSteps;
        p->bounceOnStop = false;                                    // [patmute] (a recycled buffer)
        p->tempoAt = 0.0; p->extra.reset();                         // [scenecut] set by the caller that queues it
        for (int t = 0; t < 16; ++t)
            if (all || m.ver[t] != shadowVer[t])
            {
                p->track[t] = shadow->track[t];
                std::memcpy (p->step[t], shadow->step[t], sizeof (seq::StepPlay) * (size_t) snapSteps (shadow->track[t]));
                if (! all) ++snapTrackCopies;
            }
        if (all) ++snapFullCopies;
        m.epoch = shadowEpoch;
        std::memcpy (m.ver, shadowVer, sizeof m.ver);
        return p;
    }
    static bool sameDefs (const seq::TrackSeqDefaults& a, const seq::TrackSeqDefaults& b)
    {
        return a.retrigCount == b.retrigCount && a.retrigSpeed == b.retrigSpeed && a.offset == b.offset && a.prob == b.prob;
    }
    // [polylong] steps a snapshot track uses: 0 .. start + loop length - 1 (decoded / copied; the rest is never read)
    static int snapSteps (const seq::TrackPlay& tr) { return juce::jlimit (1, seq::kMaxSteps, tr.startStep + tr.lengthSteps); }
    void decodeInto (seq::PatternSnap& p, int s, int t, const Pat& pt, bool sample) const
    {   // one track of build(): stock = every track the pattern Length at 1/16; [polylong] its own loop / RATE
        p.track[t] = trackPlayOf (pt, t);
        const int n = snapSteps (p.track[t]);
        const auto& d = defs[s][t];
        seq::decodeTrack (pt.words != nullptr ? pt.words->step (t, 0) : emptyWords()->step (t, 0), d, p.step[t], juce::jmin (n, seq::kStockSteps));
        if (n > seq::kStockSteps)
        {
            const int e = pt.ext != nullptr ? juce::jmin (n, pt.ext->steps()) : seq::kStockSteps;
            if (e > seq::kStockSteps) seq::decodeTrack (pt.ext->step (t, seq::kStockSteps), d, p.step[t] + seq::kStockSteps, e - seq::kStockSteps);
            for (int i = e; i < n; ++i) seq::decodeTrack (emptyWords()->step (t, 0), d, p.step[t] + i, 1);
        }
        genOverlay (p, s, t, pt, sample, n);                                // [generate] LIVE
        if (! sample) for (int i = 0; i < n; ++i) p.step[t][i].prob = (int8_t) pads::probEffective (0, d.prob);   // [stockgaps] MIDI: the track's
        for (const auto e : pt.lmodes)                                       // [locks] lock end modes of this track
            if (seq::lockModeEntryTrack (e) == t && seq::lockModeEntryStep (e) < n)
                if (const int sh = seq::lockModeShift (seq::lockModeEntryWord (e)); sh >= 0)
                    p.step[t][seq::lockModeEntryStep (e)].params.modeBits |= (e & 3u) << sh;
        for (const auto e : pt.mlocks)                                       // [midimixer] MIXER locks of this track
            if (seq::lockModeEntryTrack (e >> 6) == t && seq::lockModeEntryStep (e >> 6) < n && seq::lockModeEntryWord (e >> 6) == kMidiProbK)
            {   // [stockgaps] MIDI step PROBABILITY (word 25 is a MIDI lock there)
                if (! sample) p.step[t][seq::lockModeEntryStep (e >> 6)].prob = (int8_t) pads::probEffective ((int32_t) (e & 0x7fu), d.prob);
            }
            else if (seq::lockModeEntryTrack (e >> 6) == t && seq::lockModeEntryStep (e >> 6) < n && seq::lockModeEntryWord (e >> 6) < 3)
            {
                auto& sp = p.step[t][seq::lockModeEntryStep (e >> 6)].params;
                const int k = seq::lockModeEntryWord (e >> 6);
                sp.mixLock[k] = (int8_t) (e & 0x7fu);
                if (e & 0x80u) sp.mixLatch |= (uint8_t) (1u << k);
            }
    }
    static const seq::PatternWords* emptyWords() { static seq::PatternWords* e = [] { auto* w = new seq::PatternWords(); w->clear(); return w; }(); return e; }
public:
    int snapTracksDecoded = 0, snapPublishes = 0, snapFullCopies = 0, snapTrackCopies = 0;   // [opt C10] measurement
#ifdef SP16_SNAP_VERIFY
    int snapMismatches = 0;
#endif
private:
    void republish()
    {
        const auto& pt = pats[scene][pattern];
        const int key = scene * 64 + pattern;                        // [songx]
        bool full = shadow == nullptr || shadowKey != key || shadowLen != pt.length || shadowWords != pt.words.get()
                    || shadowExt != pt.ext.get() || shadowExtN != (pt.ext != nullptr ? pt.ext->n : 0) || shadowReset != pt.reset;   // [polylong]
#ifdef SP16_SNAP_FULL
        full = true;
#endif
        if (shadow == nullptr) shadow = std::make_unique<seq::PatternSnap>();
        if (full) ++shadowEpoch;
        auto& sh = *shadow;
        sh.scene = scene; sh.pattern = pattern; sh.length = pt.length; sh.resetSteps = resetStepsOf (pt);
        for (int t = 0; t < 16; ++t)
        {
            const bool sample = isSampleTrack (scene, t);
            const auto& tp = fr.src[t] == -1 ? pt : srcPat (scene, pattern, fr.src[t]);   // [songx] TRACK follow source ([push2nav] or none)
            const bool srcMoved = shadowSrc[t] != fr.src[t] || shadowSrcWords[t] != tp.words.get() || shadowSrcLen[t] != tp.length
                                  || shadowSrcExt[t] != tp.ext.get() || shadowSrcExtN[t] != (tp.ext != nullptr ? tp.ext->n : 0);   // [polylong]
            if (full || srcMoved || (snapDirty >> t & 1u) || ! sameDefs (shadowDefs[t], defs[scene][t]) || shadowSample[t] != sample)
            {
                decodeInto (sh, scene, t, tp, sample);
                shadowSrc[t] = fr.src[t]; shadowSrcWords[t] = tp.words.get(); shadowSrcLen[t] = tp.length;   // [songx]
                shadowSrcExt[t] = tp.ext.get(); shadowSrcExtN[t] = tp.ext != nullptr ? tp.ext->n : 0;      // [polylong]
                shadowDefs[t] = defs[scene][t]; shadowSample[t] = sample;
                ++shadowVer[t]; ++snapTracksDecoded;
            }
        }
        shadowKey = key; shadowLen = pt.length; shadowWords = pt.words.get(); snapDirty = 0;
        shadowExt = pt.ext.get(); shadowExtN = pt.ext != nullptr ? pt.ext->n : 0; shadowReset = pt.reset;   // [polylong]
        auto* p = fromShadow();
        ++snapPublishes;
#ifdef SP16_SNAP_VERIFY
        {
            std::unique_ptr<seq::PatternSnap> ref (build (scene, pattern, fr.src));
            if (! sameSnap (*ref, *p)) ++snapMismatches;
        }
#endif
        recycle (engine.setPattern (p));
        if (fr.pend == FollowRun::Tracks)                            // [songx] the queued track switch carries this edit too
            if (auto* old = queueSnap (build (scene, pattern, fr.pendSrc))) delete old;
    }
#ifdef SP16_SNAP_VERIFY
    static bool sameSnap (const seq::PatternSnap& a, const seq::PatternSnap& b)
    {
        if (a.scene != b.scene || a.pattern != b.pattern || a.length != b.length || a.resetSteps != b.resetSteps) return false;
        for (int t = 0; t < 16; ++t)
        {
            if (a.track[t].lengthSteps != b.track[t].lengthSteps || a.track[t].ticksPerStep != b.track[t].ticksPerStep || a.track[t].mute != b.track[t].mute
                || a.track[t].startStep != b.track[t].startStep || a.track[t].move.pack() != b.track[t].move.pack() || a.track[t].mfxOff != b.track[t].mfxOff) return false;   // [freeze]
            for (int k = 0; k < snapSteps (a.track[t]); ++k)
            {
                const auto& x = a.step[t][k]; const auto& y = b.step[t][k];
                if (x.on != y.on || x.offset != y.offset || x.fine != y.fine || x.retrigCount != y.retrigCount || x.prob != y.prob || x.retrigBeats != y.retrigBeats
                    || x.params.flags != y.params.flags || x.params.velocity != y.params.velocity
                    || std::memcmp (x.params.lock, y.params.lock, sizeof x.params.lock) != 0
                    || std::memcmp (x.params.fxLane, y.params.fxLane, sizeof x.params.fxLane) != 0
                    || x.params.modeBits != y.params.modeBits) return false;                       // [locks]
            }
        }
        return true;
    }
#endif

    // ---- workflow ----
    void setMode (Mode m)
    {
        if (waitScene >= 0)
        {   // [scenekeys] every mode change ends the choice (a pattern already picked stays queued, as stock)
            if (waitPattern < 0)
            {
                logLine ("seq: scene " + juce::String (waitScene + 1) + " no longer chosen");
                if (const int q = queuedSceneNow(); prepareDrop && (q < 0 || q == scene)) prepareDrop();
            }
            waitScene = waitPattern = -1; waitLanded = false;
            patBank = lastPlayBank;
        }
        mode = m;
        held = -1; heldPatternKey = -1; lenHeld = -1;
        for (auto& k : keyStep) k = -1;                                        // [locks]
        if (m == Mode::Length) lenGroup = 0;    // [testerfix] always bars 1-4 first (stock's BAR 1-4 = 1-4 bars, also from a
                                                // longer pattern; was: the group of the last bar, so BAR 2 on a 5-bar
                                                // pattern gave 6 bars). SHIFT + BAR picks bars 5-16.
        if (repaintHeader) repaintHeader();                                    // [polylong] the length readout
        static const char* names[] = { "STEP", "PATTERN", "SCENE", "LENGTH", "TRACK LENGTH" };
        logLine (juce::String ("seq: ") + names[(int) m] + " mode");
    }

    // SHIFT + step: the first press copies the step (words, lock modes, MIXER locks), the next ones paste it; SHIFT
    // released clears the buffer (button "shift"). [push2nav] shared with Push (copyPasteStepAt: any track, its pads name
    // the track they mean; [fix163] the SP-16's own step keys always paste onto the track the copy came from, as 1.63)
    juce::StringArray copyInst; juce::String copyEngine;       // [instlocks]
    void shiftCopyPaste (int t, int s)
    {
        if (project == nullptr) return;
        if (! copyValid)
        {
            if (const int32_t* f = pats[scene][pattern].r (t, s)) std::memcpy (copyWords, f, sizeof copyWords);   // [polylong] any bar
            else seq::stepInit (copyWords);
            for (int j = 0; j < seq::kWords; ++j) copyModes[j] = (int8_t) pats[scene][pattern].lockMode (t, s, j);   // [locks]
            for (int k = 0; k < 4; ++k) { bool la = false; const int v = pats[scene][pattern].mixLock (t, s, k, &la); copyMix[k] = (int16_t) (v < 0 ? -1 : v | (la ? 0x100 : 0)); }   // [midimixer]
            copyInst = instlocks::take (instlocks::track (project->tree, scene, t), pattern, s, 1);   // [instlocks]
            copyEngine = instlocks::engine (instlocks::track (project->tree, scene, t));
            copyValid = true; copyTrack = t;
            logLine ("seq: copied track " + juce::String (t + 1) + " step " + juce::String (s + 1));
        }
        else
        {
            int32_t* w = editStep (t, s);
            std::memcpy (w, copyWords, sizeof copyWords);
            if (seq::stepOn (w)) seq::stepSetOn (w, t, s);     // an empty source erases (1.63 rule)
            for (int j = 3; j < seq::kWords; ++j) pats[scene][pattern].setLockMode (t, s, j, copyModes[j]);   // [locks]
            for (int k = 0; k < 4; ++k) pats[scene][pattern].setMixLock (t, s, k, copyMix[k] < 0 ? -1 : copyMix[k] & 0x7f, (copyMix[k] & 0x100) != 0);   // [midimixer]
            { auto td = instlocks::track (project->tree, scene, t); if (instlocks::put (td, instlocks::engine (td) == copyEngine ? copyInst : juce::StringArray(), pattern, s, 1)) instSaid (scene, t); }   // [instlocks]
            changed();
            logLine ("seq: pasted onto track " + juce::String (t + 1) + " step " + juce::String (s + 1));
        }
    }
    void stepKey (int k, bool down, bool shift)
    {
        switch (mode)
        {
            case Mode::Pattern: patternKey (k, down, shift); return;
            case Mode::Scene: if (down) sceneKey (k); return;
            case Mode::Length:
            {
                // refused; SHIFT ignored. [polylong] hold a step + press another = the same end (a pattern always starts
                // at step 1, stock: the held start is taken as step 1)
                // [barmeter] ours (user 2026-12-09): a NEW SHIFT press held = the 16 step keys are bars, step key n = n
                // whole bars (1-16), one press for any length. The SHIFT that entered LENGTH does not count (as BAR).
                if (lenShift()) { if (down) setLength ((k + 1) * 16); return; }
                const int n = (patternLength() - 1) / 16 * 16 + k + 1;
                if (down && n >= 4) setLength (n);
                return;
            }
            case Mode::TrackLength: trackLengthKey (page * 16 + k, down); return;   // [polylong]
            case Mode::Steps: break;
        }
        const int t = model.selected, s = page * 16 + k;
        if (s >= patternLength()) return;                         // beyond the pattern: dark, ignored
        if (shift && down) { shiftCopyPaste (copyValid ? copyTrack : t, s); return; }    // SHIFT + step: copy, then paste (1.63)
        const double now = testNow >= 0.0 ? testNow : juce::Time::getMillisecondCounterHiRes() / 1000.0;
        if (down && holdLength (t, s, now)) return;                                       // [notelen] a step held, this one = where its note ends
        if (down)
        {   // [locks] stock (emulator sweeps): an empty step goes on at once; an ON step goes off on ITS OWN release when
            // it was held less than 0.3 s and no knob edited it, whatever other keys were down meanwhile. The held step
            // (locks, dock) = the last key pressed.
            held = s; keepOn[s] = false; lenFrom = lenTo = -1;
            keyStep[k] = s; keyAt[k] = now; keyWasOn[k] = stepIsOn (t, s);
            if (! keyWasOn[k])
            {
                int32_t* w = editStep (t, s);
                freshWords (t, s, w);                             // [testerfix] stock: a re-entered step starts clean
                seq::stepSetOn (w, t, s);                         // no velocity value: plays at full (stock's mastress steps)
                w[2] = kEntryFlags[entryType[t & 15]];            // [tidy3] SEQUENCE page FULL / HALF / PARAM
                lockPlayPart (t, w);                              // [instpads]
                changed();
                if (onNewStep) onNewStep (t, s);                  // [pads audit]
                logLine ("seq: track " + juce::String (t + 1) + " step " + juce::String (s + 1) + " on");
            }
        }
        else if (keyStep[k] >= 0)
        {
            const int ks = keyStep[k];
            keyStep[k] = -1;
            if (keyWasOn[k] && ! keepOn[ks] && now - keyAt[k] < kHoldNoToggle && stepIsOn (t, ks))
            {
                seq::stepSetOff (editStep (t, ks));                 // params stay, as stock's empty steps show
                changed();
                logLine ("seq: track " + juce::String (t + 1) + " step " + juce::String (ks + 1) + " off");
            }
            keepOn[ks] = false;
            if (held == ks) held = -1;                            // stock: a release ends the held-step edit
        }
    }

public:
    // ---- [notelen] user 2026-12-24: hold a step (0.3 s, stock's own line between a tap and a hold) and tap a later one = the note lasts from the
    // first to the end of the second, on every kind of track; the same one again = back to its own length. Quicker, it is stock: both steps.
    // MIDI and plug-in / instrument notes: the LENGTH lock; samples and LINE IN: the envelope's HOLD lock (nearest value it has).
    std::function<void (const juce::String&)> say;                          // Shell: the line in the status bar
    static int noteTicks (const Pat& pt, int t) { return seq::kRates[juce::jlimit (0, 5, (int) pt.trate[t & 15])].ticks; }   // 24 = 1/16
    // how many of the track's steps the note of step s covers (1 = as every step); 0 = no step there
    int noteSteps (int t, int s) const
    {
        t &= 15; if (project == nullptr || ! stepIsOn (t, s)) return 0;
        const auto& pt = pats[scene][pattern]; double q = 4.0;                                       // quarters of a 1/16
        if (model.track[t].type >= 2 || plugTrack (t)) { if (const int32_t v = noteParam (t, s, 6); v != seq::kNoLock && v >= 1) q = (double) v; }
        else if (const int32_t v = seq::paramGet (pt.r (t, s), 6); v != seq::kNoLock)
        {
            const int k = juce::jlimit (0, 127, (int) std::lround (v * 127.0 / vc::kLockNorm));
            q = k >= 127 ? 4.0 * seq::kMaxSteps : vc::holdReleaseUnits (k) * holdUnit (t) / (44100.0 * 60.0 / tempoNow() / 16.0);
        }
        return juce::jmax (1, (int) std::lround (q * 6.0 / noteTicks (pt, t)));
    }
private:
    double tempoNow() const { return engine.getTempo() > 1.0 ? engine.getTempo() : 120.0; }
    double holdUnit (int t) const
    {
        const auto e = project->tree.getChildWithName ("SceneData" + juce::String (scene)).getChildWithName ("TrackData" + juce::String (t)).getChildWithName ("AmpEnvelopeData");
        return (bool) e.getProperty ("bSync", false) ? vc::syncStageUnit (tempoNow()) : vc::kStageUnit;
    }
    int lenFrom = -1, lenTo = -1;                                           // the last pair set while this step is held
    bool holdLength (int t, int s, double now)
    {
        if (held < 0 || s <= held || ! stepIsOn (t, held)) return false;
        int key = -1; for (int i = 0; i < 16; ++i) if (keyStep[i] == held) key = i;
        if (key < 0 || now - keyAt[key] < kHoldNoToggle) return false;
        const bool same = lenFrom == held && lenTo == s;                     // again: its own length
        const int n = same ? 0 : s - held + 1;
        const double q = n * noteTicks (pats[scene][pattern], t) / 6.0;
        const bool note = model.track[t].type >= 2 || plugTrack (t);
        if (note) setNoteParam (t, held, 6, n == 0 ? seq::kNoLock : juce::jlimit (1, 4095, (int) std::lround (q)));
        else
        {
            int32_t v = seq::kNoLock;
            if (n > 0)
            {
                const double want = q * 44100.0 * 60.0 / tempoNow() / 16.0, u = holdUnit (t); int best = 1; double err = 1e18;
                for (int k = 1; k < 127; ++k) if (const double e = std::fabs (vc::holdReleaseUnits (k) * u - want); e < err) { err = e; best = k; }
                v = (int32_t) std::lround (best * vc::kLockNorm / 127.0);
            }
            seq::paramSet (editStep (t, held), 6, v);
            changed();
        }
        keepOn[held] = true; lenFrom = same ? -1 : held; lenTo = same ? -1 : s;
        juce::String m = same ? juce::String ("NOTE: ITS OWN LENGTH") : "NOTE: STEP " + juce::String (held + 1) + " TO " + juce::String (s + 1);
        if (n > 0 && ! note && isSampleTrack (scene, t) && ! model.track[t].loop) m << " (LOOP IS OFF)";
        logLine ("seq: track " + juce::String (t + 1) + " step " + juce::String (held + 1) + (n > 0 ? " lasts " + juce::String (n) + " steps" : juce::String (" lasts its own length")));
        if (say) say (m);
        return true;
    }
public:
    // 8 PARAM): what a step key writes into word 2 of a new step.
    static constexpr int32_t kEntryFlags[3] = { 0xf, 0xb, 8 };
    int entryTypeOf (int t) const { return entryType[t & 15]; }
    void setEntryType (int t, int type) { entryType[t & 15] = (uint8_t) juce::jlimit (0, 2, type); logLine ("seq: track " + juce::String ((t & 15) + 1) + " step input " + juce::String (type == 0 ? "FULL" : type == 1 ? "HALF" : "PARAM")); }
    // [polylong] b = BAR1..4 of the shown group
    void showBar (int b) { if (b >= 0 && b < 4 && (shownGroup() * 4 + b) * 16 < patternLength()) { page = shownGroup() * 4 + b; lastStep = -2; } }
    // CLEAR TRIGGERS: every step of track t in the shown pattern goes off, its parameter words kept as a step key's
    // off does (UNVERIFIED stock: scope = whole pattern, locks kept or wiped)
    void clearTriggers (int t)
    {
        auto& pt = pats[scene][pattern];
        if (! pt.anyOnTrack (t)) return;
        edit (t);
        for (int s = 0; s < pt.stored(); ++s) seq::stepSetOff (pt.w (t, s));     // [polylong] all 16 bars
        changed();
        logLine ("seq: track " + juce::String (t + 1) + " triggers cleared");
    }
    // QUANTIZE: the steps of track t lose their OFFSET locks (UNVERIFIED stock rule)
    void quantizeTrack (int t)
    {
        auto& pt = pats[scene][pattern];
        if (pt.words == nullptr) return;
        edit (t);
        int n = 0;
        for (int s = 0; s < pt.stored(); ++s)                                       // [polylong] all 16 bars
            if (seq::paramGet (pt.w (t, s), 10) != seq::kNoLock) { seq::paramSet (pt.w (t, s), 10, seq::kNoLock); ++n; }
        changed();
        logLine ("seq: track " + juce::String (t + 1) + " quantized (" + juce::String (n) + " offsets)");
    }
    // [push2dec] Push Quantize (Live: quantize the selected clip, PUSH2_MAPPING.md 2.15). Track t of pattern (s, k): each
    // ON step's time (its step on the track's RATE + its OFFSET lock + a PLUGIN note step's FINE) moves `amountPct` %
    // toward the nearest point of a `gridBeats` grid counted from step 1. A step that lands nearer another step moves
    // there with its words, lock modes and MIXER locks (the set SHIFT + step copies); a target step that is ON already, or
    // taken by an earlier move, keeps the step where it is with its OFFSET as near the grid point as +-47 allows. Past
    // the last step = round to step 1 (as it plays). Motion lanes stay. No undo here (the caller takes one). Returns the
    // steps whose time changed (apply false: only counts them, nothing written).
    int quantizeSteps (int s, int k, int t, double gridBeats, int amountPct, bool apply = true)
    {
        s &= 63; k &= 63; t &= 15;
        auto& pt = pats[s][k];
        if (pt.words == nullptr || ! pt.anyOnTrack (t) || gridBeats <= 0.0) return 0;
        constexpr long kSub = 16;                                   // FINE: sixteenths of an OFFSET unit
        const double unitBeats = seq::kOffsetBeats / (double) kSub;
        const int n = juce::jmin (pt.length, pt.stored());
        if (n < 1) return 0;
        const long stepU = std::lround ((double) seq::kRates[juce::jlimit (0, 5, (int) pt.trate[t])].ticks / seq::kPpq / unitBeats);
        const long gridU = juce::jmax (1L, std::lround (gridBeats / unitBeats));
        const long maxOff = (long) seq::kOffsetMax * kSub;
        amountPct = juce::jlimit (0, 100, amountPct);
        struct Move { int from, to; long off16; bool plug; };
        std::vector<Move> moves;
        std::vector<uint8_t> taken ((size_t) n, 0);
        for (int j = 0; j < n; ++j) if (const int32_t* w = pt.r (t, j); w != nullptr && seq::stepOn (w)) taken[(size_t) j] = 1;
        for (int j = 0; j < n; ++j)
        {
            const int32_t* w = pt.r (t, j);
            if (w == nullptr || ! seq::stepOn (w)) continue;
            const bool plug = seq::plugNoteStep (w);
            const int32_t o = seq::paramGetRaw (w, 10);
            const long off16 = (o == seq::kNoLock ? 0L : (long) o * kSub) + (plug ? (long) seq::plugRead (w).fine : 0L);
            const long pos = (long) j * stepU + off16;
            const long target = (long) std::floor ((double) pos / (double) gridU + 0.5) * gridU;
            const long np = pos + std::lround ((double) (target - pos) * amountPct / 100.0);
            if (np == pos) continue;
            const long d = (long) std::floor ((double) np / (double) stepU + 0.5);
            long rest = np - d * stepU;
            int to = (int) (((d % n) + n) % n);
            if (to != j && taken[(size_t) to]) { to = j; rest = juce::jlimit (-maxOff, maxOff, np - (long) j * stepU); }   // the target step is used
            if (to != j) taken[(size_t) to] = 1;
            if (to == j && rest == off16) continue;
            moves.push_back ({ j, to, rest, plug });
        }
        if (! apply) return (int) moves.size();
        for (const auto& m : moves)
        {
            const int to = m.to;
            if (to != m.from)
            {   // words, lock modes, MIXER locks onto the empty target; the source emptied
                int32_t* dst = pt.w (t, to);
                std::memcpy (dst, pt.r (t, m.from), sizeof (int32_t) * seq::kWords);
                seq::stepSetOn (dst, t, to);
                for (int x = 3; x < seq::kWords; ++x) pt.setLockMode (t, to, x, pt.lockMode (t, m.from, x));
                for (int x = 0; x < 4; ++x) { bool la = false; const int v = pt.mixLock (t, m.from, x, &la); pt.setMixLock (t, to, x, v, la); }
                stepReset (pt.w (t, m.from)); pt.clearStepModes (t, m.from);
            }
            int32_t* w = pt.w (t, to);
            const long off = juce::jlimit ((long) -seq::kOffsetMax, (long) seq::kOffsetMax, (long) std::lround ((double) m.off16 / (double) kSub));
            seq::paramSet (w, 10, off == 0 ? seq::kNoLock : (int32_t) off);
            if (m.plug)
            {
                auto ps = seq::plugRead (w);
                ps.fine = (int) juce::jlimit (-8L, 7L, m.off16 - off * kSub);
                if (off == 0 && ps.fine != 0) seq::paramSet (w, 10, 0);   // FINE alone: OFFSET 0 kept as a lock (as CAPTURE)
                seq::plugWriteWords (w, ps);
            }
        }
        if (moves.empty()) return 0;
        if (s == scene && k == pattern) edit (t);
        patternEdited (s, k);
        sceneEdited (s);
        logLine ("seq: Push quantize track " + juce::String (t + 1) + " pattern " + juce::String (k + 1) + " grid "
                 + juce::String (gridBeats, 4) + " beat " + juce::String (amountPct) + " %: " + juce::String ((int) moves.size()) + " steps");
        return (int) moves.size();
    }
private:

    // [testerfix] tester 2026-11-30 ("could not set 2, 3 or 4 bars, then got 5 bars"): LENGTH is entered with SHIFT +
    // PATTERN, and people keep SHIFT down while they press BAR 2 - stock then sets 2 bars (emulator 2026-11-30, stock
    // ignores SHIFT in LENGTH), ours read SHIFT + BAR 2 = "bar group 5-8", so the next BAR 1 gave 5 bars. Now the SHIFT
    // that entered LENGTH / TRACK LENGTH does not count until it is released and pressed again (lenShiftFresh).
    bool lenShiftFresh = true;
    bool lenShift() const { return shiftHeld && shiftHeld() && lenShiftFresh; }     // [barmeter] SHIFT that counts in LENGTH
    void barKey (int b)
    {
        const bool shift = shiftHeld && shiftHeld() && ((mode != Mode::Length && mode != Mode::TrackLength) || lenShiftFresh);
        if (mode == Mode::Length)
        {
            // [polylong] up to 16 bars: SHIFT + BAR g = bar group g (bars 4g+1..4g+4), BAR b = bar b of that group
            if (shift) { lenGroup = b; logLine ("seq: length bars " + juce::String (b * 4 + 1) + "-" + juce::String (b * 4 + 4)); if (repaintHeader) repaintHeader(); return; }
            const int len = patternLength(), r = len % 16, bb = lenGroup * 4 + b;
            setLength (r == 0 ? (bb + 1) * 16 : r + bb * 16);
            return;
        }
        if (mode == Mode::Steps || mode == Mode::TrackLength)
        {   // [polylong] SHIFT + BAR g = the bar group g on the step keys; BAR b = bar b of the shown group
            // [testerfix] only on a pattern over 4 bars and a group it has; else SHIFT + BAR = BAR (stock, PADS_AUDIT)
            if (shift && patternLength() > 64 && b * 64 < patternLength()) { showGroup (b); if (repaintHeader) repaintHeader(); return; }
            b += shownGroup() * 4;
        }
        if (mode == Mode::Pattern || mode == Mode::Scene)
        {   // [songx] PATTERN / SCENE mode: BAR1..4 = bank A..D of what the step keys pick
            (mode == Mode::Pattern ? patBank : sceneBank) = b;
            logLine (juce::String ("seq: ") + (mode == Mode::Pattern ? "pattern" : "scene") + " bank " + bankLetter (b));
            return;
        }
        if (b * 16 >= patternLength()) return;
        page = b;
        logLine ("seq: showing bar " + juce::String (b + 1));
        if (repaintHeader) repaintHeader();
        lastStep = -2;
    }

    void setLength (int len)
    {
        len = juce::jlimit (1, seq::kMaxSteps, len);              // [polylong] up to 16 bars
        auto& pt = pats[scene][pattern];
        const int old = pt.length;
        if (len == old) return;
        const bool hadWords = pt.words != nullptr;
        edit();                                                   // a stock PatternData always carries Steps
        if (len > old && old % 16 == 0 && hadWords)
        {   // lengthening by whole bars repeats the pattern into the new bars: new bar b = bar b % (old bars) (stock,
            // emulator 1.60 2026-11-30: 1 -> 2 bars = bar 1 twice, 2 -> 4 bars = bars 1 2 1 2; was: always bar 1).
            // [lengthfix] user 2026-11-30: only a bar that is EMPTY gets the copy; a bar that still holds steps / locks
            // from before (a pattern made shorter, then longer again) keeps them. Stock is stricter: when ANY of the
            // new bars holds something it copies nothing at all (emulator: 4 -> 1, then 1 -> 4 left an empty bar 3 empty).
            const int ob = old / 16;
            for (int b = ob; b * 16 < len; ++b)
                if (barEmpty (pt, b)) { copyBar (pt, b % ob, b, len); instCopy (scene, pattern, -1, (b % ob) * 16, juce::jmin (16, len - b * 16), scene, pattern, -1, b * 16); }   // [instlocks]
        }
        pt.length = len; pt.dirty = true;
        motionMark (scene, pattern);                                 // [motionrec] lanes loop over the new length
        if (page * 16 >= len) page = 0;
        changed();
        if (repaintHeader) repaintHeader();                          // [polylong] the LENGTH readout
        logLine ("seq: pattern " + juce::String (pattern + 1) + " length " + juce::String (len));
    }

    // [lengthfix] bar b holds nothing on any track: no step on, no lock word (also on an off step), no lock mode, no
    // MIDI MIXER lock. Read only (r(): a bar never stored is empty).
    static bool barEmpty (const Pat& pt, int b)
    {
        const int a = b * 16, e = a + 16;
        for (int t = 0; t < 16; ++t)
            for (int s = a; s < e; ++s)
            {
                if (const int32_t* w = pt.r (t, s); w != nullptr && (seq::stepOn (w) || seq::anyLock (w))) return false;
                if (pt.anyMixLock (t, s)) return false;
            }
        for (const auto m : pt.lmodes) if (const int s = seq::lockModeEntryStep (m); s >= a && s < e) return false;
        for (const auto& l : pt.motion.lanes)                                   // [motionrec] motion points
            for (int i = a * motion::kRes; i < e * motion::kRes; ++i) if (! motion::isNone (l.pt[(size_t) i])) return false;
        return true;
    }
    // [lengthfix] bar `from` onto the (empty) bar `to` of the same pattern, steps < len: words, lock modes, MIXER locks
    static void copyBar (Pat& pt, int from, int to, int len)
    {
        std::vector<uint32_t> lm, mx;
        for (const auto m : pt.lmodes) if (seq::lockModeEntryStep (m) / 16 == from) lm.push_back (m);
        for (const auto m : pt.mlocks) if (seq::lockModeEntryStep (m >> 6) / 16 == from) mx.push_back (m);
        for (int t = 0; t < 16; ++t)
            for (int j = 0; j < 16 && to * 16 + j < len; ++j)
            {
                const int32_t* f = pt.r (t, from * 16 + j);
                if (f == nullptr || (! seq::stepOn (f) && ! seq::anyLock (f))) continue;   // empty onto empty
                int32_t* w = pt.w (t, to * 16 + j);
                std::memcpy (w, pt.r (t, from * 16 + j), seq::kWords * 4);              // (w() may have grown ext)
                if (seq::stepOn (w)) seq::stepSetOn (w, t, to * 16 + j);
            }
        { const motion::Set src = pt.motion; pt.motion.copySteps (src, -1, from * 16, juce::jmin (16, len - to * 16), -1, to * 16); }   // [motionrec]
        const int d = (to - from) * 16;
        for (const auto m : lm)
            if (seq::lockModeEntryStep (m) + d < len)
                pt.setLockMode (seq::lockModeEntryTrack (m), seq::lockModeEntryStep (m) + d, seq::lockModeEntryWord (m), (int) (m & 3u));
        for (const auto m : mx)
            if (seq::lockModeEntryStep (m >> 6) + d < len)
                pt.setMixLock (seq::lockModeEntryTrack (m >> 6), seq::lockModeEntryStep (m >> 6) + d, seq::lockModeEntryWord (m >> 6), (int) (m & 0x7fu), (m >> 7 & 1u) != 0);
    }

    // [polylong] TRACK LENGTH mode ([lengthfix] SHIFT + PATTERN twice, any page): the selected track's loop. A single press
    // (released without another) = steps 1..that step; hold one step + press another = start..end (inclusive, either
    // order; BAR / SHIFT + BAR page while one is held, so a range can cross bars and groups).
    int lenHeld = -1, lenGroup = 0, readoutSel = -1;
    bool lenRange = false;
    void trackLengthKey (int s, bool down)
    {
        const int t = model.selected & 15;
        if (down)
        {
            if (s >= patternLength()) return;
            if (lenHeld < 0) { lenHeld = s; lenRange = false; lastStep = -2; return; }
            setTrackLoop (t, juce::jmin (lenHeld, s), std::abs (s - lenHeld) + 1);
            lenRange = true;
            return;
        }
        if (s != lenHeld) return;
        if (! lenRange) setTrackLoop (t, 0, s + 1);
        lenHeld = -1;
    }

    // [opt A5] pattern / scene lamps: "has steps" per pattern, cached (was: up to 1024-step scans per pattern per
    // tick). Step words change only through edit() (invalidates its pattern) and load() (invalidates all).
    uint8_t entryType[16] {};                            // [tidy3] 0 FULL, 1 HALF, 2 PARAM
    mutable int8_t hasStepsCache[kS][kS];                // [songx] banks
    bool hasSteps (int s, int k) const
    {
        auto& c = hasStepsCache[s][k];
        if (c < 0) c = pats[s][k].any() ? 1 : 0;
        return c != 0;
    }
    bool hasStepsRaw (int s, int k) const { return pats[s][k].any(); }

    void patternKey (int k, bool down, bool shift)
    {
        if (! down) { if (heldPatternKey == k) heldPatternKey = -1; return; }
        const int key = k;
        k = patBank * 16 + key;                                   // [songx] the pattern of the shown bank (absolute 0..63)
        if (heldPatternKey >= 0 && heldPatternKey != key)
        {   // hold a pattern key + press another: chain the range (1.61/1.63 chain, queued on the last step)
            // [scenekeys] for a chosen scene: that scene's patterns, from the first of them when the scene starts
            const int h = patBank * 16 + heldPatternKey;
            chainLo = juce::jmin (h, k); chainHi = juce::jmax (h, k); chainResume = chainLo; chainNext = -1;
            chainAt = waitScene >= 0 && waitScene != scene ? waitScene : -1;
            logLine ("seq: chain patterns " + juce::String (chainLo + 1) + ".." + juce::String (chainHi + 1));
            pickQueue (chainLo);
            return;
        }
        heldPatternKey = key;
        if (shift && chainLo >= 0 && waitScene < 0)
        {   // SHIFT + pattern key keeps the chain: inside = continue from there, outside = play once, then resume
            chainNext = k;
            logLine ("seq: pattern " + juce::String (k + 1) + " next, chain kept");
            if (engine.isPlaying()) queueChainNext(); else selectPattern (k);
            return;
        }
        pickPattern (k);
    }

    // [scenekeys] pattern k plays next: in the chosen scene when one waits, else in this one
    void pickQueue (int k)
    {
        if (waitScene < 0) { selectPattern (k); return; }
        waitPattern = k; waitLanded = false;
        if (waitScene == scene) selectPattern (k); else sceneKeyAbs (waitScene, k);
        if (repaintHeader) repaintHeader();
    }
    void waitForPattern (int s)
    {
        if (! onSceneChange || (project != nullptr && s >= project->numScenes && ! ensureScene))
        {
            logLine ("seq: scene " + juce::String (s + 1) + " ignored");
            return;
        }
        setMode (Mode::Pattern);
        waitScene = s;
        if (s != scene)
        {
            patBank = 0;                                          // another scene: its patterns from bank A
            if (project == nullptr || s < project->numScenes)
            {   // [ondemand] its samples load while it waits; a scene already queued / loading keeps its first place
                const int q = queuedSceneNow();
                if ((q < 0 || q == scene) && fr.waitScene < 0) { if (prepareScene) (void) prepareScene (s); }
                else if (onFollowScene) onFollowScene (s);
            }
        }
        logLine ("seq: scene " + juce::String (s + 1) + " chosen, pick a pattern");
        if (repaintHeader) repaintHeader();
    }

    void selectPattern (int k)
    {
        deferredScene = -1;                                     // [ondemand]
        followCancel();                                           // [songx] the user's pick wins over a follow action
        queuedScene = scene; queuedPattern = k;
        if (auto* old = queueSnap (build (scene, k))) delete old;   // at once while stopped
        logLine ("seq: pattern " + juce::String (k + 1) + (engine.isPlaying() ? " queued" : " selected"));
    }

    void sceneKey (int s) { chooseScene (sceneBank * 16 + s); }   // [songx] the shown bank; [scenekeys] by the setting
    void sceneKeyAbs (int s, int k)                               // [midiincc] scene s (absolute 0..63) with pattern k
    {
        if (project != nullptr && s >= project->numScenes && s < kS && ensureScene && ensureScene (s))   // [songx] a new bank B-D scene
            logLine ("seq: scene " + juce::String (s + 1) + " created");
        if (project != nullptr && s >= project->numScenes)
        {   // [merge] no SceneData for it: never select (flushToTree would save a sceneIndex without a scene)
            logLine ("seq: scene " + juce::String (s + 1) + " ignored (project has " + juce::String (project->numScenes) + " scenes)");
            return;
        }
        if (! onSceneChange)
        {   // nobody loads another scene's tracks yet: switching would play its steps on this scene's samples
            logLine ("seq: scene " + juce::String (s + 1) + " ignored (scene loading not built)");
            return;
        }
        followCancel();                                           // [songx]
        if (s != scene && prepareScene && ! prepareScene (s))
        {   // [ondemand] not loaded yet: this scene keeps playing (a pattern queued before is withdrawn), the queued
            // lamp blinks, tick() queues s once its samples are in
            if (queuedPattern >= 0 && queuedScene != s)
                if (auto* old = queueSnap (build (scene, pattern))) delete old;
            deferredScene = s; deferredPattern = k;
            queuedScene = s; queuedPattern = k;
            logLine ("seq: scene " + juce::String (s + 1) + " waiting for its samples");
            return;
        }
        deferredScene = -1;                                     // [ondemand]
        queuedScene = s; queuedPattern = k;
        if (auto* old = queueSnap (build (s, k))) delete old;
        logLine ("seq: scene " + juce::String (s + 1) + (engine.isPlaying() ? " queued" : " selected"));
    }

    void adoptedPattern (int s, int k)
    {
        const bool sceneChanged = s != scene;
        scene = s; pattern = k;
        queuedScene = queuedPattern = -1;
        if (deferredScene >= 0) { queuedScene = deferredScene; queuedPattern = deferredPattern; }   // [ondemand] still waiting
        posDirty = true; touched();
        model.scene = s + 1; model.pattern = k + 1;
        if (sceneChanged) sceneBank = s / 16;                     // [songx] the shown banks follow what plays
        if (k / 16 != lastPlayBank) { patBank = k / 16; lastPlayBank = k / 16; }
        if (waitPattern == k && waitScene == s) waitLanded = true;   // [scenekeys]
        if (chainAt >= 0)
        {   // the chain's scene plays now: it runs from here; another one came instead: the chain is gone
            if (s == chainAt) { chainAt = -1; fr.chainLoSeen = -1; }
            else if (deferredScene != chainAt) { chainLo = chainHi = chainAt = -1; logLine ("seq: chain cleared"); }
        }
        if (page * 16 >= patternLength()) page = 0;
        held = -1;
        if (repaintHeader) repaintHeader();
        logLine ("seq: now playing scene " + juce::String (s + 1) + " pattern " + juce::String (k + 1)
                 + " (length " + juce::String (patternLength()) + ")");
        if (sceneChanged && onSceneChange) onSceneChange (s);
        if (sceneChanged) followAhead();                              // [lookahead]
        if (chainLo >= 0 && chainAt < 0 && engine.isPlaying()) queueChainNext();    // takes over at the end of this one
        if (onPassStart) onPassStart (s, k);                          // [song]
    }

    // the chain's next pattern after the playing one (a SHIFT pick outside the chain plays once, then the chain
    // resumes after the pattern that was playing before it)
    void queueChainNext()
    {
        int nxt = -1;
        if (chainNext >= 0) { nxt = chainNext; chainNext = -1; }
        if (nxt < 0) nxt = pattern >= chainLo && pattern < chainHi ? pattern + 1 : pattern == chainHi ? chainLo : chainResume;
        if (pattern >= chainLo && pattern <= chainHi) chainResume = pattern < chainHi ? pattern + 1 : chainLo;
        if (nxt < chainLo || nxt > chainHi) { if (nxt < 0 || nxt > 63) nxt = chainLo; }
        queuedScene = scene; queuedPattern = nxt;
        if (auto* old = queueSnap (build (scene, nxt))) delete old;
    }

    // header BAR:BEAT:STEP (moved here from the shell)
    void showPosition()
    {
        const bool playing = engine.isPlaying();
        const int s = playing ? engine.currentStep() : -1;
        if (s == lastStep) return;
        lastStep = s;
        int st = juce::jmax (0, s);
        if (playing && positionOffset) st += positionOffset();   // [song] arrangement: the song position (stock)
        const seq::Meter meter;                                   // stock: 4/4
        model.bar = st / meter.stepsPerBar() + 1; model.beat = st % meter.stepsPerBar() / meter.stepsPerBeat() + 1;
        model.step = st % meter.stepsPerBeat() + 1;
        if (repaintPosition) repaintPosition(); else if (repaintHeader) repaintHeader();   // [pbplay] the digits only
    }

    // Step key and BAR lamps. Steps mode: the selected track's steps in its colour (dim), the playhead white, beyond
    // the pattern dark. Pattern / scene mode: playing bright, queued blinking, with steps dim, empty off; chain members
    // dim white. UNVERIFIED: stock's exact step colours (pattern-mode rules from PatternModeStepController).
    // [opt A5] gate: the step / BAR lamp frame is recomputed (and written) only when an input changed; the panel
    // keeps what was written last (panel_set_* only marks changed bytes anyway). editGen covers the step words.
    struct LampSig { int mode, page, len, sel, playStep, held, blink, scene, pattern, qScene, qPattern, chainLo, chainHi, playing, banks;
                     uint32_t color, editGen, sceneCols;
                     int shift, trkStep, lenHeld, lenGroup;                                // [polylong]
                     int lockDark;                                                        // [locks] blink phase
                     int srcSel, qSel;                                                    // [push2nav] selected track's launch
                     int waitS, waitK, chainAt, waitDark; };                              // [scenekeys]
    // [unitfix2] SceneData colourIndex per scene (-1 = none), re-read twice a second on the UI thread (the SCENE page
    // may change it); sceneColour() = the lamp colour index stock uses (vt+0x44, -1 -> the scene's own index)
    int8_t sceneCol[kS] {};
    double sceneColAt = -1.0; const void* sceneColProject = nullptr; uint32_t sceneColSum = 0;
    void readSceneColours (double now)
    {
        if (project == sceneColProject && now - sceneColAt < 0.5 && now >= sceneColAt) return;
        sceneColAt = now; sceneColProject = project; sceneColSum = 0;
        for (int s = 0; s < kS; ++s)
        {
            int c = -1;
            if (project != nullptr) c = (int) project->tree.getChildWithName ("SceneData" + juce::String (s)).getProperty ("colourIndex", -1);
            sceneCol[s] = (int8_t) (c >= 0 && c < 16 ? c : -1);
            sceneColSum = sceneColSum * 31u + (uint32_t) (sceneCol[s] + 1);
        }
    }
public:
    // that scene's colour, a pattern key the current scene's colour - bright = current, normal = has steps, off =
    // empty (normal = the pad bank, PadCore.h: the 15 "has steps" scene keys matched kLampNormal exactly; bright =
    // stepBright, 3 of 16 colours measured, the rest follow the fitted rule: UNVERIFIED). Our banks B-D (user request, a
    // proposal inside stock's palette): bank A = stock; a scene without its own colour turns 4 steps round the colour
    // wheel per bank, and pattern keys turn the scene colour 4 steps per pattern bank (a red scene: A red, B yellow,
    // C green, D blue), so each bank reads differently at a glance.
    // The lamp colour is stock's per-scene table indexed by the colour index (or the scene index when -1); measured
    // (15 keys, colourIndex 7..15, 0..5): lamp colour = (3 - c % 4) x 4 + c / 4 (the 4 x 4 picker read by columns).
    // stock's bright step-key colour = the pad bank's bright colour a little toward white: p + (74 - p) x 0.162,
    // truncated - fitted to the three measured (colour 1 74,29,11 / 5 68,74,17 / 12 38,11,74; all 9 channels exact)
    static int stepBright (int col, int ch) { const int p = pads::kLampBright[col & 15][ch]; return p + (int) ((74 - p) * 0.162f); }
    static int sceneLampColour (int c) { return (3 - (c & 3)) * 4 + ((c & 15) >> 2); }
    // [polylong] pattern-key length cue: up to 4 bars unchanged; 5-8 bars 40 %, 9-16 bars 70 % toward a dim white (30)
    static void lengthTint (int len, int& r, int& g, int& b)
    {
        const int bars = (len + 15) / 16;
        if (bars <= 4) return;
        const int pc = bars <= 8 ? 40 : 70;
        r += (30 - r) * pc / 100; g += (30 - g) * pc / 100; b += (30 - b) * pc / 100;
    }
    int sceneColour (int s) const
    {
        if (s < 0 || s >= kS) return 0;
        if (sceneCol[s] >= 0) return sceneLampColour (sceneCol[s]);
        return (sceneLampColour (s & 15) + 4 * (s / 16)) & 15;           // our banks B-D: 4 steps round per bank
    }
    int keyScene() const { return waitScene >= 0 ? waitScene : scene; }   // [scenekeys] the scene the pattern keys show
    int patternColour (int bank) const { return (sceneColour (keyScene()) + 4 * bank) & 15; }
private:
    LampSig lastLampSig {};
    bool lampSigValid = false;
    uint32_t editGen = 0;
public:
#ifdef SP16_LAMP_VERIFY
    // [opt A5] Mac check (tools/lamps_test.cpp): the frame the original code computes now (no gate, no has-steps cache)
    void referenceFrame (double now, int rgb[16][3], int mono[8]) const { computeLamps (now, rgb, mono, false); }
#endif
    int recomputes = 0;                                  // [opt A5] lamp frames computed (log line)
private:
    void lamps (double now)
    {
        LampSig sg;
        std::memset (&sg, 0, sizeof sg);
        sg.mode = (int) mode; sg.page = page; sg.len = patternLength(); sg.sel = model.selected;
        sg.playStep = engine.isPlaying() ? engine.currentStep() : -1; sg.held = held; sg.blink = std::fmod (now, 0.5) < 0.25;
        sg.scene = scene; sg.pattern = pattern; sg.qScene = queuedScene; sg.qPattern = queuedPattern;
        sg.chainLo = chainLo; sg.chainHi = chainHi; sg.playing = engine.isPlaying(); sg.color = model.track[model.selected].color;
        sg.banks = sceneBank | patBank << 2 | (int) fr.pend << 4;                // [songx]
        sg.editGen = editGen;
        sg.shift = shiftHeld && shiftHeld() ? 1 + (int) lenShiftFresh : 0;   // [barmeter] fresh SHIFT = meter
        sg.trkStep = trackPlayStep (model.selected & 15); sg.lenHeld = lenHeld; sg.lenGroup = lenGroup;   // [polylong]
        sg.lockDark = mode == Mode::Steps && lockDark (now);                // [locks] 2 changes per 0.435 s, only in STEP mode
        sg.srcSel = trackSource (model.selected & 15); sg.qSel = trackLaunchQueued (model.selected & 15);   // [push2nav]
        sg.waitS = waitScene; sg.waitK = waitPattern; sg.chainAt = chainAt; sg.waitDark = waitPattern >= 0 && lockDark (now);   // [scenekeys]
        readSceneColours (now); sg.sceneCols = sceneColSum;                // [unitfix2]
        transportLamps();                                                  // [unitfix2]
        if (lampSigValid && std::memcmp (&sg, &lastLampSig, sizeof sg) == 0) return;
        std::memcpy (&lastLampSig, &sg, sizeof sg); lampSigValid = true;
        ++recomputes;                            // [opt A5] frames really computed (log)
        int rgb[16][3], mono[8];
        computeLamps (now, rgb, mono, true);
        for (int i = 0; i < 16; ++i) panel_set_rgb (i, rgb[i][0], rgb[i][1], rgb[i][2]);
        for (int b = 0; b < 4; ++b) { panel_set_mono_level (26 + b, mono[b]); panel_set_mono (30 + b, mono[4 + b]); }   // [integrate]
    }

    // [unitfix2] stock transport + mode lamps (emulator TX frames, every state steady, no blink): REC full while
    // recording is armed (playing or not), else dim; STOP full while stopped, else dim; PLAY full while playing
    // (count-in counts as playing: UNVERIFIED), else dim; SCENE / PATTERN full in their mode, else dim.
    // panel_set_mono_level only marks the frame dirty on a change.
    void transportLamps() const
    {
        const bool play = engine.isPlaying() || engine.isCountingIn();
        panel_set_mono_level (5, recording ? 2 : 1);
        panel_set_mono_level (6, play ? 1 : 2);
        panel_set_mono_level (7, play ? 2 : 1);
        panel_set_mono_level (8, mode == Mode::Scene || waitScene >= 0 ? 2 : 1);   // [scenekeys] both lit while a scene waits (stock's lamps here: UNVERIFIED)
        panel_set_mono_level (9, mode == Mode::Pattern ? 2 : 1);
    }

public:
    // FX lanes) goes dark 5 of every 29 lamp frames (counter +0x84, 0..28, 15 ms frames): dark 75 ms every 435 ms.
    static constexpr double kLockBlinkPeriod = 0.435, kLockBlinkDark = 0.075;
    static bool lockDark (double now) { return std::fmod (now, kLockBlinkPeriod) < kLockBlinkDark; }
private:
    // the former lamps() body, filling the frame instead of writing it
    void computeLamps (double now, int rgb[16][3], int mono[8], bool cached) const
    {
        const bool blink = std::fmod (now, 0.5) < 0.25;
        // of the track's colourIndex (-1 = the track's index). Stock picks other entries for HALF (0xb) / PARAM (8) steps
        int ci = model.selected & 15;
        if (project != nullptr)
            if (const int c = (int) project->tree.getChildWithName ("SceneData" + juce::String (scene)).getChildWithName ("TrackData" + juce::String (ci)).getProperty ("colourIndex", -1); c >= 0 && c < 16) ci = c;
        const int tail = mode == Mode::Steps && held >= 0 ? held + noteSteps (model.selected, held) : -1;   // [notelen]
        const int cr = pads::kLampBright[ci][0], cg = pads::kLampBright[ci][1], cb = pads::kLampBright[ci][2];
        const int playStep = engine.isPlaying() ? engine.currentStep() : -1;
        for (int i = 0; i < 16; ++i)
        {
            int r = 0, g = 0, b = 0;
            if (mode == Mode::Steps)
            {
                const int s = page * 16 + i, t = model.selected & 15;
                if (s < patternLength())
                {   // [polylong] a track with its own loop: steps outside it dimmed, its own playhead
                    const bool own = trackOwnGrid (t);
                    const bool in = ! own || (s >= trackStart (t) && s < trackStart (t) + trackLength (t));
                    // [locks] stock (emulator lamp frames): an on step = the track colour at full, the held step the same
                    // (no highlight), a step with locks dark during the blink's dark phase; [polylong] outside the
                    // track's own loop: a third
                    const int32_t* w = pats[scene][pattern].r (t, s);
                    if (w != nullptr && seq::stepOn (w))
                    {
                        const int dv = in ? 1 : 3; r = cr / dv; g = cg / dv; b = cb / dv;
                        if (lockDark (now) && (seq::anyLock (w) || pats[scene][pattern].anyMixLock (t, s))) r = g = b = 0;   // [midimixer] + MIXER locks
                    }
                    else if (s > held && s < tail) { r = cr / 4; g = cg / 4; b = cb / 4; }             // [notelen] how far the held step's note reaches
                    if (s == (own ? trackPlayStep (t) : playStep)) r = g = b = 74;
                }
            }
            else if (mode == Mode::TrackLength)
            {   // [polylong] the loop in the track colour (its first step full), outside dark; held step + playhead white
                const int s = page * 16 + i, t = model.selected & 15, a = trackStart (t), e = a + trackLength (t);
                if (s < patternLength())
                {
                    if (s >= a && s < e) { const int dv = s == a ? 1 : 3; r = cr / dv; g = cg / dv; b = cb / dv; }
                    if (s == lenHeld) r = g = b = 74;
                    if (s == trackPlayStep (t)) { r = g = b = 40; }
                }
            }
            else if (mode == Mode::Length && lenShift())
            {   // [barmeter] SHIFT held: the bar meter, step key n = bar n; whole bars full white, a part bar dim
                const int len = patternLength(), full = len / 16;
                if (i < full) r = g = b = 74;
                else if (i == full && len % 16 != 0) r = g = b = 24;
            }
            else if (mode == Mode::Length)
            {
                // [integrate] stock (emu lamplog2): steps 1..last of the LAST bar, all white
                const int len = patternLength(), inLast = len - (len - 1) / 16 * 16;
                if (i < inLast) r = g = b = 74;
            }
            else
            {
                const bool isScene = mode == Mode::Scene;
                const int ks = keyScene();                                   // [scenekeys] the chosen scene's patterns while it waits
                const bool waiting = ! isScene && waitScene >= 0;
                const int cur = isScene ? scene : ks == scene ? pattern : -1, q = isScene ? queuedScene : waiting ? -1 : queuedPattern;
                const int i0 = i;
                i = (isScene ? sceneBank : patBank) * 16 + i0;           // [songx] the key's scene / pattern in the shown bank
                bool content = false;
                if (isScene) { for (int k = 0; k < kS && ! content; ++k) content = cached ? hasSteps (i, k) : hasStepsRaw (i, k); }
                else content = cached ? hasSteps (ks, i) : hasStepsRaw (ks, i);
                // [unitfix2] stock colours: the scene's own (scene keys) / the current scene's (pattern keys), see sceneColour
                const int col = isScene ? sceneColour (i) : patternColour (patBank);
                if (content)
                {   // [polylong] VISUAL LENGTH CUE (pattern keys): 1-4 bars stock's colour, 5-8 bars a pale tint of it,
                    // 9-16 bars paler (toward a dim white; the hue = the bank colour stays)
                    r = pads::kLampNormal[col][0]; g = pads::kLampNormal[col][1]; b = pads::kLampNormal[col][2];
                    if (! isScene) { const int l = pats[ks][i].length; lengthTint (l, r, g, b); }
                }
                if (! isScene && chainLo >= 0 && (chainAt >= 0 ? chainAt : scene) == ks && i >= chainLo && i <= chainHi) r = g = b = 24;   // [pads] 1.62: dim white
                if (i == cur) { r = stepBright (col, 0); g = stepBright (col, 1); b = stepBright (col, 2); }
                // [pads] 1.62 chain lights: while a chain runs, its "next" pattern blinks only during the last step
                // (the switch itself stays queued at the pass end: no dependence on UI timing)
                const bool chainWait = (fr.pend != FollowRun::None || (! isScene && chainLo >= 0)) && engine.isPlaying() && playStep < patternLength() - 1;   // [songx] + follow
                if (i == q && (isScene ? q != scene : true) && q != cur && blink && ! chainWait) r = g = b = 74;
                if (waiting && i == waitPattern && ! waitLanded)
                {
                    if (lockDark (now)) r = g = b = 0;
                    else { r = stepBright (col, 0); g = stepBright (col, 1); b = stepBright (col, 2); }
                }
                if (! isScene && ! waiting)
                {   // [push2nav] Push per-track launch: the pattern the SELECTED track plays from (another pattern's steps)
                    // lit as the playing key, the one queued for it blinks at the bar
                    const int sel = model.selected & 15, src = trackSource (sel), ql = trackLaunchQueued (sel);
                    if (src >= 0 && src != pattern && i == src) { r = stepBright (col, 0); g = stepBright (col, 1); b = stepBright (col, 2); }
                    if (ql >= 0 && ql != src && i == ql && blink) r = g = b = 74;
                }
                i = i0;
            }
            rgb[i][0] = r; rgb[i][1] = g; rgb[i][2] = b;
        }
        // (0 off, 1 dim, 2 full), steady; mono[4..7] = the playing-bar position LEDs 30..33.
        // Steps: shown bar full, the pattern's other bars dim, missing bars off. LENGTH: bars 1..N full.
        const int len = patternLength();
        const int nbars = (len + 15) / 16, grp = mode == Mode::Length ? lenGroup : shownGroup();
        const bool shift = shiftHeld && shiftHeld();
        for (int b = 0; b < 4; ++b)
        {   // [polylong] bar groups: BAR b = bar 4 x group + b; a group past bar 4 blinks the lit bars (full / dim);
            // SHIFT held = the groups (shown full, others the pattern has dim)
            const int bb = grp * 4 + b;
            mono[b] = bb >= nbars ? 0 : mode == Mode::Length || bb == page ? 2 : 1;
            if (grp > 0 && mono[b] == 2 && ! blink) mono[b] = 1;
            if (shift && (mode == Mode::Steps || mode == Mode::Length || mode == Mode::TrackLength))
                mono[b] = b * 64 >= len ? 0 : b == grp ? 2 : 1;
        }
        if (mode == Mode::Pattern || mode == Mode::Scene)
        {   // stock: off here; [songx] banks: the shown bank full, the playing one (when another) dim
            const int shown = mode == Mode::Pattern ? patBank : sceneBank, play = mode == Mode::Scene ? scene / 16 : keyScene() == scene ? pattern / 16 : -1;   // [scenekeys]
            for (int b = 0; b < 4; ++b) mono[b] = b == shown ? 2 : b == play ? 1 : 0;
        }
        // position: while playing, the LED of the bar being played is lit on the first step of each beat (every mode)
        for (int b = 0; b < 4; ++b) mono[4 + b] = playStep >= 0 && playStep / 16 == grp * 4 + b && playStep % 4 == 0;   // [polylong] in the shown group
    }
};
