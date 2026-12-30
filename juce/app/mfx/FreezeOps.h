// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [freeze] FREEZE TO PATTERN, the app side (UI thread): the selected MIDI / AS-1 track's MIDI FX output for the shown
// pattern -> rendered offline (mfx/Freeze.h, the engine's own code path), fitted onto steps (1/16, else 1/32), written
// into the next empty pattern of the scene (or this pattern, `replace`) with the track's MIDI FX OFF flag for that
// pattern, which is then selected. Undo: undo() (one level). docs/MIDI_FX.md "FREEZE TO PATTERN".
#pragma once
#include "../AppContext.h"
#include "../Sequencer.h"
#include "../midi/MidiHub.h"
#include "../MasterKey.h"
#include "../TrackType.h"
#include "../Log.h"
#include "Tree.h"
#include "Freeze.h"

namespace mfreeze
{
struct Report
{
    bool ok = false;
    juce::String why;                         // not ok: the reason (popup text)
    bool noEmpty = false;                     // no empty pattern left: the caller may offer REPLACE
    int scene = 0, src = 0, dst = 0, track = 0;
    bool replaced = false, r32 = false, repeats = true;
    int lengthSteps = 16, patLength = 16, notes = 0, moved = 0, merged = 0, dropped = 0, chainDrops = 0, lengthened = 0;
    double ms = 0.0;
};

inline juce::ValueTree trackNode (AppContext& app, int s, int t)
{
    return app.project->tree.getChildWithName ("SceneData" + juce::String (s)).getChildWithName ("TrackData" + juce::String (t));
}

// the render input of track t, pattern (s, k) as the engine would play it now (caller deletes in.snap)
inline bool input (AppContext& app, int s, int k, int t, mfz::RenderIn& in, juce::String& why)
{
    const auto td = trackNode (app, s, t);
    if (! ttype::isMidiFamily (ttype::of (td))) { why = "MIDI / AS-1 tracks only"; return false; }
    bool any = false;
    for (int sl = 0; sl < mfx::kSlots; ++sl)
    {
        const auto n = mfxtree::slotNode (td, sl);
        const bool byp = n.isValid() && (bool) n.getProperty ("bBypass", false);
        in.def[sl] = byp ? nullptr : mfxtree::type (td, sl);
        mfxtree::values (td, sl, in.p[sl]);
        any |= in.def[sl] != nullptr;
    }
    if (! any) { why = "no MIDI FX on this track"; return false; }
    in.snap = app.seq->snapshotOf (s, k);
    in.track = t;
    in.bpm = app.engine.runTempo();
    in.swing = app.seq->swingPercent();
    // [globalkey] GLOBAL KEY on: the chains run in WRITTEN IN (as Engine::ctxKey); the frozen notes are written in it and
    // the stage keys them when they play, as it keyed the live chain's output
    const auto key = mkey::noteKey (app.project->tree);
    in.keyRoot = key.root; in.keyMinor = key.minor;
    if (app.midi != nullptr)
    {
        const auto& tk = app.midi->link.tracks[t];
        in.notes.note1 = tk.note1.load(); in.notes.vel = tk.velocity.load(); in.notes.lengthQ = tk.lengthQ.load();
        in.notes.iv[0] = tk.note2.load(); in.notes.iv[1] = tk.note3.load(); in.notes.iv[2] = tk.note4.load();
        in.notes.transpose = tk.transpose.load();                                                           // [stockgaps]
    }
    return true;
}

// the fit the freeze uses: 1/16 when every note fits, else 1/32 (twice the steps) when that is better and fits 16 bars
inline mfz::Fit choose (const mfz::RenderOut& r, int swing)
{
    auto f = mfz::fit (r.notes, r.lengthSteps, false, swing);
    if (f.trouble() > 0 && r.lengthSteps * 2 <= seq::kMaxSteps)
    {
        auto g = mfz::fit (r.notes, r.lengthSteps, true, swing);
        if (g.trouble() < f.trouble()) return g;
    }
    return f;
}

inline Report run (AppContext& app, int t, bool replace)
{
    Report rep;
    rep.track = t;
    if (app.project == nullptr || app.seq == nullptr) { rep.why = "no project"; return rep; }
    auto& sq = *app.seq;
    const int s = sq.currentScene(), k = sq.currentPattern();
    rep.scene = s; rep.src = k;
    if (sq.patternMfxOff (s, k, t)) { rep.why = "MIDI FX are OFF for this pattern"; return rep; }
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    mfz::RenderIn in;
    if (! input (app, s, k, t, in, rep.why)) return rep;
    std::unique_ptr<seq::PatternSnap> snap (const_cast<seq::PatternSnap*> (in.snap));
    bool steps = false;
    for (int j = 0; j < seq::kMaxSteps && j < snap->track[t].startStep + snap->track[t].lengthSteps; ++j) steps |= snap->step[t][j].on;
    if (! steps) { rep.why = "no steps on this track"; return rep; }
    const int dst = replace ? k : sq.nextEmptyPattern (s, k);
    if (dst < 0) { rep.why = "no empty pattern in this scene"; rep.noEmpty = true; return rep; }
    const auto r = mfz::render (in);
    const auto f = choose (r, in.swing);
    std::vector<Sequencer::FrozenStep> fs ((size_t) f.steps);
    for (int j = 0; j < f.steps; ++j)
    {
        const auto& x = f.step[(size_t) j];
        auto& y = fs[(size_t) j];
        y.on = x.on; y.nk = x.nk; std::copy (x.keys, x.keys + 4, y.keys); y.vel = x.vel; y.lenQ = x.lenQ; y.off = x.off;
        // [stockgaps] the render ran with the track's TRANSPOSE (the FX saw what they see live); the stored notes are
        // untransposed, as the track adds TRANSPOSE again when it plays them
        for (int q = 0; q < y.nk && q < 4; ++q) y.keys[q] = (uint8_t) juce::jlimit (0, 127, (int) y.keys[q] - in.notes.transpose);
    }
    const int len = f.r32 ? r.lengthSteps * 2 : r.lengthSteps;
    sq.writeFrozen (s, k, dst, t, fs.data(), f.steps, f.r32, len);
    if (dst != k) sq.selectPatternNow (dst);
    rep.ok = true; rep.dst = dst; rep.replaced = dst == k; rep.r32 = f.r32; rep.repeats = r.repeats;
    rep.lengthSteps = r.lengthSteps; rep.patLength = len; rep.notes = f.notes; rep.moved = f.moved; rep.merged = f.merged;
    rep.dropped = f.dropped; rep.chainDrops = r.drops; rep.lengthened = f.lengthened;
    rep.ms = juce::Time::getMillisecondCounterHiRes() - t0;
    logLine ("MIDI FX freeze: track " + juce::String (t + 1) + " pattern " + juce::String (k + 1) + " -> " + juce::String (dst + 1)
             + ", " + juce::String (r.lengthSteps) + " steps (" + juce::String (r.passes) + (r.repeats ? " passes" : " passes, no repeat") + "), "
             + (f.r32 ? "1/32" : "1/16") + ", " + juce::String (f.notes) + " notes, moved " + juce::String (f.moved) + ", merged "
             + juce::String (f.merged) + ", dropped " + juce::String (f.dropped) + ", " + juce::String (rep.ms, 1) + " ms");
    return rep;
}

// the report popup's lines
inline juce::StringArray lines (const Report& r)
{
    juce::StringArray l;
    if (! r.ok) { l.add (r.why); return l; }
    l.add ("TRACK " + juce::String (r.track + 1) + " -> PATTERN " + juce::String (r.dst + 1) + (r.replaced ? " (REPLACED)" : ""));
    const auto bars = [] (int st) { return juce::String (st / 16.0, st % 16 ? 2 : 0) + (st == 16 ? " BAR" : " BARS"); };
    l.add (bars (r.lengthSteps) + ", " + (r.r32 ? "1/32 GRID (RATE 1/32, PATTERN " + bars (r.patLength) + ")" : juce::String ("1/16 GRID")));
    l.add (juce::String (r.notes) + " NOTES" + (r.repeats ? "" : " (NO REPEAT: 16 BARS TAKEN)"));
    if (r.moved + r.merged + r.dropped == 0) l.add ("EVERY NOTE IN PLACE");
    else l.add (juce::String (r.moved) + " MOVED, " + juce::String (r.merged) + " MERGED, " + juce::String (r.dropped) + " DROPPED");
    if (r.lengthened > 0) l.add (juce::String (r.lengthened) + " SHORT NOTES PLAY 1/64 LONG");
    l.add ("MIDI FX OFF FOR PATTERN " + juce::String (r.dst + 1));
    return l;
}
}
