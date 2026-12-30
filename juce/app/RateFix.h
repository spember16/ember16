// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [stockrates] Projects from before 2.0 and the two lists it corrected (docs/STOCK_RATES.md): the track LFO's SPEED with SYNC
// on (LfoData speed = entry / 11, step lock id 8) and the RETRIGGER SPD step lock (id 0xc = entry). EMBER16 1.x wrote the
// same numbers as stock but played and named them with its own two lists. (The track's RETRIGGER SPD is a fraction: right in
// both, never touched.)
//
// Who wrote a number can not be read from it: 1.x and stock write identical words, floats and zlib data, and 1.x kept no
// record. So:
//  - no trace of EMBER16 in the project -> stock's meaning, nothing changed;
//  - traces, and the project holds such values -> the Shell asks once (Shell.h rates popup). EMBER16 1.x = every one of
//    them is rewritten to the speed 1.x played; SP-16 = they stay, except GENERATE rolls (3 hits, old 1/32T, on a track whose
//    ROLL is on): only 1.x wrote those, they are rewritten in both cases;
//  - the answer is marked (ProjectData sp16xRates = 1) and never asked again; a project EMBER16 2.0 saves with such values
//    gets the mark too. Files change only on SAVE. A stock re-save drops the mark, the re-save sidecar brings it back.
// Traces: any sp16* property / Sp16* node (after the sidecar was read), or a pattern without TrackMutes in a project of
// stock 1.60's own format (minorVersionNo): stock 1.60 always writes them, a pattern node made by EMBER16 has none.
// UI thread, on the project tree, before or between the sequencer's loads.
#pragma once
#include <JuceHeader.h>
#include "SeqCore.h"
#include "VoiceTree.h"

namespace ratefix
{
inline const char* const kMark = "sp16xRates";
inline double oldLfoSteps (int i) { static const double s[12] = { 64, 32, 16, 8, 4, 2, 1, 0.5, 16.0 / 3, 8.0 / 3, 4.0 / 3, 2.0 / 3 }; return s[juce::jlimit (0, 11, i)]; }
inline double oldRetrigBeats (int i) { static const double s[9] = { 1.0 / 2, 1.0 / 4, 1.0 / 8, 1.0 / 16, 1.0 / 3, 1.0 / 6, 1.0 / 12, 1.0 / 24, 1.0 / 32 }; return s[juce::jlimit (0, 8, i)]; }
inline int newLfo (int old)
{
    for (int i = 0; i < vc::kLfoSyncAll; ++i) if (std::fabs (vc::lfoSyncSteps (i) - oldLfoSteps (old)) < 1e-9) return i;
    return 0;
}
inline int newRetrig (int old)
{
    for (int i = 0; i < seq::kRetrigAll; ++i) if (std::fabs ((double) seq::kRetrigSpeeds[i].beats / seq::kRetrigSpeeds[i].perBeat - oldRetrigBeats (old)) < 1e-9) return i;
    return 2;
}
constexpr int kOldRoll = 6;                               // 1.x's kRollSpeed (its 1/32T)

struct Report
{
    int lfos = 0, locks = 0, lfoLocks = 0, rolls = 0;     // values that mean something else in the two lists (rolls apart)
    bool traces = false, marked = false;
    int values() const { return lfos + locks + lfoLocks; }
    bool any() const { return values() + rolls > 0; }
    bool ask() const { return ! marked && traces && any(); }
};

inline bool traces (const juce::ValueTree& root)
{
    std::function<bool (const juce::ValueTree&)> ours = [&] (const juce::ValueTree& n)
    {
        if (n.getType().toString().startsWith ("Sp16")) return true;
        for (int i = 0; i < n.getNumProperties(); ++i) if (n.getPropertyName (i).toString().startsWith ("sp16")) return true;
        for (auto c : n) if (ours (c)) return true;
        return false;
    };
    if (ours (root)) return true;
    if (! root.hasProperty ("minorVersionNo")) return false;
    for (auto sc : root)
        if (sc.getType().toString().startsWith ("SceneData"))
            for (auto c : sc)
                if (c.getType().toString().startsWith ("PatternData") && c.hasProperty ("Steps") && ! c.hasProperty ("TrackMutes")) return true;
    return false;
}

enum class Do { look, rolls, all };                       // count only / the GENERATE rolls / every value
inline bool isTrackMidi (const juce::ValueTree& td) { return td.getProperty ("trackMode", "Sample").toString() == "Midi"; }
// f (words of one track's step) over a pattern's saved steps (stock's 64 + our sp16appSteps); true from f = changed
template <class F> inline bool eachStep (juce::ValueTree pd, F&& f)
{
    bool any = false;
    for (const char* id : { "Steps", "sp16appSteps" })
    {
        const auto* mb = pd.getProperty (id).getBinaryData();
        if (mb == nullptr) continue;
        juce::MemoryInputStream raw (*mb, false);
        juce::GZIPDecompressorInputStream z (&raw, false, juce::GZIPDecompressorInputStream::zlibFormat);
        juce::MemoryBlock out; z.readIntoMemoryBlock (out);
        const size_t per = 16 * seq::kWords * sizeof (int32_t);
        const bool stock = id[0] == 'S';
        const int n = (int) (out.getSize() / per);                    // steps per track, track-major
        if (n <= 0 || out.getSize() != per * (size_t) n || (stock && n != seq::kStockSteps)) continue;
        auto* w = static_cast<int32_t*> (out.getData());
        bool ch = false;
        for (int t = 0; t < 16; ++t)
            for (int s = 0; s < n; ++s) ch |= f (w + ((size_t) t * (size_t) n + (size_t) s) * seq::kWords, t, s + (stock ? 0 : seq::kStockSteps));
        if (! ch) continue;
        juce::MemoryOutputStream mo;
        { juce::GZIPCompressorOutputStream c (mo); c.write (w, out.getSize()); }
        pd.setProperty (id, mo.getMemoryBlock(), nullptr);
        any = true;
    }
    return any;
}

inline Report run (juce::ValueTree root, Do what)
{
    Report r;
    r.marked = root.hasProperty (kMark);
    for (auto sc : root)
    {
        if (! sc.getType().toString().startsWith ("SceneData")) continue;
        bool sync[16] {}, midi[16] {};
        for (int t = 0; t < 16; ++t)
        {
            const auto td = sc.getChildWithName ("TrackData" + juce::String (t));
            midi[t] = isTrackMidi (td);
            auto lfo = td.getChildWithName ("LfoData");
            sync[t] = (bool) lfo.getProperty ("sync", false);
            if (! sync[t] || lfo.hasProperty (vtree::kLfoSyncProp)) continue;
            const int old = juce::jlimit (0, 11, (int) std::lround ((double) lfo.getProperty ("speed", 0.0) * 11.0));   // as 1.x read it
            if (newLfo (old) == vtree::lfoSyncOf (lfo)) continue;                // the same length in both
            ++r.lfos;
            if (what == Do::all) vtree::setLfoSyncOf (lfo, newLfo (old));
        }
        for (auto pd : sc)
        {
            if (! pd.getType().toString().startsWith ("PatternData")) continue;
            const auto gen = juce::StringArray::fromTokens (pd.getProperty ("sp16appGen").toString(), ",", "");
            const bool kept = pd.hasProperty ("sp16xRetrigLocks");               // written by 2.0
            juce::String side;
            eachStep (pd, [&] (int32_t* w, int t, int s)
            {
                bool ch = false;
                if (const int32_t v = seq::wordValue (w[3 + 0xc]); ! kept && ! midi[t] && (w[3 + 0xc] & 0xff) == 0xc && v >= 0 && v < 9 && newRetrig (v) != v)
                {
                    const bool roll = v == kOldRoll && seq::paramGet (w, 0xb) == seq::kRollCount && t < gen.size() && ((gen[t].getLargeIntValue() >> 15) & 7) != 0;
                    ++(roll ? r.rolls : r.locks);
                    if (what == Do::all || (what == Do::rolls && roll))
                    {
                        const int nv = newRetrig (v);
                        seq::paramSetRaw (w, 0xc, nv < seq::kRetrigStock ? nv : 0);
                        if (nv >= seq::kRetrigStock) side << (t + 1) << "," << (s + 1) << "," << seq::kRetrigSpeeds[nv].name << ";";
                        ch = true;
                    }
                }
                // an LFO SPEED lock on a track whose LFO is synced: 1.x could only lock it FREE, then played entry index * 12 / 128
                if (const int32_t v = seq::wordValue (w[3 + 8]); sync[t] && ! midi[t] && (w[3 + 8] & 0xff) == 8 && v != seq::kNoLock)
                {
                    const int old = std::min (11, vc::lockIndex (v) * 12 / 128);
                    const int nv = newLfo (old), st = nv < vc::kLfoSyncStock ? nv : vc::lfoSyncNearest (nv);   // no side data for a triplet here
                    if (nv != vc::lfoSpeedLockOf (v) >> 8)
                    {
                        ++r.lfoLocks;
                        if (what == Do::all) { seq::paramSetRaw (w, 8, (int32_t) std::lround (st / 11.0f * vc::kLockNorm)); ch = true; }
                    }
                }
                return ch;
            });
            if (side.isNotEmpty()) pd.setProperty ("sp16xRetrigLocks", side, nullptr);
        }
    }
    if (what != Do::look) root.setProperty (kMark, 1, nullptr);
    r.traces = ! r.marked && r.any() && traces (root);
    return r;
}
inline Report look (const juce::ValueTree& root) { return run (root, Do::look); }

// before every save (the sequencer's edits are in the tree): such values in a project that has traces of EMBER16 were
// answered for or made by 2.0 -> marked. A stock project we only re-save stays without extras.
inline void markForSave (juce::ValueTree root)
{
    if (! root.isValid() || root.hasProperty (kMark)) return;
    const auto r = look (root);
    if (r.any() && r.traces) root.setProperty (kMark, 1, nullptr);
}
}
