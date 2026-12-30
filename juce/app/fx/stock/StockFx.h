// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxstock] Stock insert effects (all but REVERB, which is the framework's) as fx::Unit DSP, plus our own versions of
// the five names stock shows but never implemented. Entry points for the framework (fx/Registry.h MERGE lines):
//   fx::stock::extraTypes() / extraCount()  NOT STOCK: RING MOD, TREMOLO, AUTO PAN, AUTO WAH, LIMITER (ours)
//   fx::stock::attrToInt / attrFromInt      bType1/bType2 strings <-> integer values of params 6..11
//   fx::stock::format                        stock-style value text for a parameter
// Parameter index = the stored slot (0..5 = the six [name, double] pairs of the InsertFx "params" blob, which is also
// stock's setParameter index); 6..11 = attributes of the InsertFx node (treeKey). Unused slots have name "".
#pragma once
#include <cstdio>
#include <cstring>
#include "Modulation.h"
#include "Filters.h"
#include "Delay.h"
#include "LoFi.h"
#include "Distortion.h"
#include "Dynamics.h"
#include "Extras.h"

namespace fx::stock
{
// range-for iterable AND indexable: for (auto* t : fx::stock::types()) ...  /  types()[i], count()
struct TypeList
{
    const TypeInfo* const* p; int n;
    const TypeInfo* const* begin() const { return p; }
    const TypeInfo* const* end() const { return p + n; }
    const TypeInfo* operator[] (int i) const { return p[i]; }
    int size() const { return n; }
};
inline TypeList types()
{
    static const TypeInfo* const t[] = { &kChorusType, &kFlangerType, &kEq2BandType, &kMultiModeFilterType, &kInsertDelayType,
                                         &kLoFiType, &kDistortionType, &kCompressorType, &kPhaserType, &kDuckerType };
    return { t, 10 };
}
inline int count() { return 10; }

inline TypeList extraTypes()
{
    static const TypeInfo* const t[] = { &kRingModType, &kTremoloType, &kAutoPanType, &kAutoWahType, &kLimiterType };
    return { t, 5 };
}
inline int extraCount() { return 5; }

// matched fall to the converter's default exactly as stock does) ------------------------------------------------------
namespace detail
{
    struct Enum { const TypeInfo* type; int k; const char* const* names; int n; int fallback; };
    inline const char* const kEqBand[] = { "FilterTypeLowShelving", "FilterTypeHighShelving", "FilterTypePeaking", "FilterTypeLowPass", "FilterTypeHighPass" };
    inline const char* const kMmfType[] = { "FilterTypeLowPass", "FilterTypeHighPass", "FilterTypeBandPass", "FilterTypeLowPass24", "FilterTypeHighPass24", "FilterTypeBandPass24", "FilterTypeOff" };
    inline const char* const kMmfOrder[] = { "FilterOrder1", "FilterOrder2", "FilterOrder4" };
    inline const char* const kLoFiFilt[] = { "FilterTypeLowPass", "FilterTypeHighPass", "FilterTypeBandPass", "FilterTypeOff" };   // order UNVERIFIED
    inline const char* const kLoFiPos[] = { "FilterPositionPre", "FilterPositionPost" };
    inline const char* const kKnee[] = { "CompressorKneeHard", "CompressorKneeSoft" };
    inline const char* const kDetect[] = { "LevelDetectPeak", "LevelDetectRMS" };
    inline const char* const kSource[] = { "SourceTrackNone", "SourceTrack1", "SourceTrack2", "SourceTrack3", "SourceTrack4", "SourceTrack5",
        "SourceTrack6", "SourceTrack7", "SourceTrack8", "SourceTrack9", "SourceTrack10", "SourceTrack11", "SourceTrack12", "SourceTrack13",
        "SourceTrack14", "SourceTrack15", "SourceTrack16" };
    inline const Enum kEnums[] = {
        { &kEq2BandType, 6, kEqBand, 5, 0 }, { &kEq2BandType, 7, kEqBand, 5, 0 },
        { &kMultiModeFilterType, 6, kMmfType, 7, 6 }, { &kMultiModeFilterType, 7, kMmfOrder, 3, 0 },
        { &fx::stock::kLoFiType, 6, kLoFiFilt, 4, 3 }, { &fx::stock::kLoFiType, 7, kLoFiPos, 2, 1 },
        { &kCompressorType, 6, kKnee, 2, 0 }, { &kCompressorType, 7, kDetect, 2, 0 },
        { &kDuckerType, 7, kSource, 17, 0 } };
    inline const Enum* find (const TypeInfo* t, int k) { for (auto& e : kEnums) if (e.type == t && e.k == k) return &e; return nullptr; }
}

// -1 = this attribute is not a string enum of this type (bools like bSync are the framework's)
inline int attrToInt (const TypeInfo* t, int k, const char* s)
{
    const auto* e = detail::find (t, k);
    if (e == nullptr) return -1;
    if (s != nullptr) for (int i = 0; i < e->n; ++i) if (! std::strcmp (s, e->names[i])) return i;
    return e->fallback;          // stock: e.g. "FilterTypeOff" on a 2BAND EQ band = LowShelving
}
inline const char* attrFromInt (const TypeInfo* t, int k, int v)
{
    const auto* e = detail::find (t, k);
    if (e == nullptr) return nullptr;
    return e->names[std::clamp (v, 0, e->n - 1)];
}

// ---- [fxstock2] SYNC (stock, emulator 2026-11-26) ---------------------------------------------------------------------
// With SYNC on, RATE / TIME (DUCKER: ATTACK and RELEASE) step through a note table: one detent = one entry, the knob
// sits at index / (n - 1), the stored value is that norm (saved .prj: DELAY 1/2 = 0.4, DUCKER 0.24 = 24/127). Turning
// SYNC on or off converts the value at the tempo (stock: 9.5 Hz -> 1/4 -> 8.0 Hz at 120 BPM; DUCKER 30 ms -> 0.24).
// zones: TAPE ECHO's TIME (stored 0..100, shared with its FREE ms) indexes floor(norm * n) as its DSP does
// (tape_core.inc te_derive), a detent goes to the next zone's centre, and SYNC on / off keeps the value
// [echotimes] echo: an echo's list (fx/EchoTimes.h). DELAY and SEND DELAY (ParamInfo::times) index stock's entries and
// our added ones through it: syncIndex / syncValue count places in that list
// keep: SYNC on / off leaves the value as it is (our LFO effects' RATE: FREE is 0.05 * 400^n Hz, not stock's scale)
struct SyncSpec { int n; const float* beats; bool duck; bool release; bool zones = false; bool keep = false; const EchoList* echo = nullptr; };
inline bool syncSpec (const TypeInfo* t, int k, SyncSpec& sp)
{
    sp = { 0, nullptr, false, false };
    if (t == &kChorusType && k == 0) sp = { 10, kChorusSync, false, false };
    else if (t == &kFlangerType && k == 0) sp = { 7, kFlangerSync, false, false };
    else if (t == &kPhaserType && k == 0) sp = { 12, kPhaserSync, false, false };
    else if (t != nullptr && k >= 0 && k < t->numParams && t->params[k].times != nullptr) sp = { t->params[k].times->n, nullptr, false, false, false, false, t->params[k].times };   // [echotimes]
    else if (t != nullptr && k == 0 && ! std::strcmp (t->treeName, "TapeEcho")) sp = { kTapeTimes.n, nullptr, false, false, true, false, &kTapeTimes };
    else if ((t == &kRingModType && k == 2) || ((t == &kTremoloType || t == &kAutoPanType) && k == 0))
        sp = { kLfoSyncN, kPhaserSync, false, false, false, true };                                                   // [stockdiv]
    else if (t == &kDuckerType && (k == 0 || k == 2)) sp = { 128, nullptr, true, k == 2 };
    return sp.n > 0;
}
inline int syncIndex (const TypeInfo* t, int k, int v)
{
    SyncSpec sp;
    if (! syncSpec (t, k, sp)) return 0;
    if (t->params[k].times != nullptr) return echoIndex (t->params[k], v);                              // [echotimes]
    if (sp.zones) return std::clamp ((int) (normOf (t->params[k], v) * (float) sp.n), 0, sp.n - 1);   // [stockdiv]
    return std::clamp ((int) std::floor (normOf (t->params[k], v) * (sp.n - 1) + 0.5f), 0, sp.n - 1);
}
inline int syncValue (const TypeInfo* t, int k, int index)              // stored integer of a sync index
{
    SyncSpec sp;
    if (! syncSpec (t, k, sp)) return t->params[k].minValue;
    const auto& p = t->params[k];
    if (p.times != nullptr) return echoValue (p, index);                                                // [echotimes]
    if (sp.zones) return p.minValue + (int) std::lround ((std::clamp (index, 0, sp.n - 1) + 0.5) / sp.n * (p.maxValue - p.minValue));
    const double n = (double) std::clamp (index, 0, sp.n - 1) / (sp.n - 1);
    return p.minValue + (int) std::lround (n * (p.maxValue - p.minValue));
}
inline float syncBeatsAt (const SyncSpec& sp, int i)                      // entry i in beats (quarter notes)
{
    if (sp.echo != nullptr) return (float) echoEntry (*sp.echo, i).beats;                               // [echotimes]
    if (! sp.duck) return sp.beats[i];
    return 0.25f * (sp.release ? duckSyncRelease (i) : duckSyncAttack (i));
}
inline void syncText (const TypeInfo* t, int k, int v, char* out, int n)
{
    SyncSpec sp;
    if (! syncSpec (t, k, sp)) { std::snprintf (out, n, "%d", v); return; }
    const int i = syncIndex (t, k, v);
    if (sp.duck) { std::snprintf (out, n, "%.2f", sp.release ? duckSyncRelease (i) : duckSyncAttack (i)); return; }
    if (sp.echo != nullptr) { std::snprintf (out, n, "%s", echoEntry (*sp.echo, i).text); return; }     // [echotimes]
    const float b = sp.beats[i];
    if (b >= 1.0f) std::snprintf (out, n, "%d/1", (int) b);
    else if (b == 0.75f) std::snprintf (out, n, "3/4");
    else std::snprintf (out, n, "1/%d", (int) std::lround (1.0f / b));
}
// [echotimes] the page text of an echo's synced TIME: the entry, + " MAX" while it does not fit the delay line at this
// tempo (the effect then plays its longest time: DELAY 1000 ms, SEND DELAY 4000 ms, TAPE ECHO 2.95 s)
inline void syncTextAt (const TypeInfo* t, int k, int v, double bpm, char* out, int n)
{
    syncText (t, k, v, out, n);
    SyncSpec sp;
    if (! syncSpec (t, k, sp) || sp.echo == nullptr || ! echoTooLong (*sp.echo, syncIndex (t, k, v), bpm)) return;
    const int m = (int) std::strlen (out);
    if (m < n) std::snprintf (out + m, (size_t) (n - m), " MAX");
}
// the free value's length in beats at bpm (rates: one cycle; DELAY / DUCKER: the time)
inline double freeBeats (const TypeInfo* t, int k, int v, double bpm)
{
    if (t->params[k].times != nullptr) return v * bpm / 60000.0;                // DELAY, SEND DELAY
    if (t == &kDuckerType) return v * 0.1 * bpm / 60000.0;
    const double hz = t == &kChorusType ? v * 0.1 : v * 0.01;
    return hz > 0 ? bpm / 60.0 / hz : 1.0e9;
}
inline int freeFromBeats (const TypeInfo* t, int k, double beats, double bpm)
{
    const auto& p = t->params[k];
    double v;
    if (p.times != nullptr) v = beats * 60000.0 / bpm;
    else if (t == &kDuckerType) v = beats * 60000.0 / bpm * 10.0;
    else { const double hz = bpm / 60.0 / beats; v = t == &kChorusType ? hz * 10.0 : hz * 100.0; }
    return std::clamp ((int) std::lround (v), p.minValue, p.maxValue);
}
inline int toSync (const TypeInfo* t, int k, int v, double bpm)          // SYNC on: the nearest entry (log distance)
{
    SyncSpec sp;
    if (! syncSpec (t, k, sp) || sp.zones || sp.keep) return v;
    const double b = std::max (1.0e-6, freeBeats (t, k, v, bpm));
    int best = 0, same = -1; double bd = 1.0e30;
    // [echotimes] DELAY / SEND DELAY: stock's nearest entry, as stock; one of ours only when the time is that entry's
    // length to the ms, so an added entry survives SYNC off and on again
    const auto* tm = t->params[k].times;
    for (int i = 0; i < sp.n; ++i)
    {
        if (tm != nullptr && echoIsAdded (t->params[k], syncValue (t, k, i)))
        {
            if (! echoTooLong (*tm, i, bpm) && freeFromBeats (t, k, syncBeatsAt (sp, i), bpm) == v) same = i;
            continue;
        }
        const double e = syncBeatsAt (sp, i);
        const double d = e > 0 ? std::fabs (std::log (e / b)) : (b < 1.0e-3 ? 0.0 : 1.0e20);
        if (d < bd) { bd = d; best = i; }
    }
    if (same >= 0 && freeFromBeats (t, k, syncBeatsAt (sp, best), bpm) != v) best = same;
    return syncValue (t, k, best);
}
inline int fromSync (const TypeInfo* t, int k, int v, double bpm)        // SYNC off: the entry's length at the tempo
{
    SyncSpec sp;
    if (! syncSpec (t, k, sp) || sp.zones || sp.keep) return v;
    return freeFromBeats (t, k, syncBeatsAt (sp, syncIndex (t, k, v)), bpm);
}

// ---- [fixes] stock's knob step on a coarse grid (stock shows DUCKER CURVE -100 .. 100 in 5s, DISTORTION DRIVE 0.0 ..
// 40.0 in 1.0s per detent). Our stored ranges stay (CURVE 0..127, DRIVE 0..100: old projects load unchanged); a detent
// moves to the next of `steps` + 1 grid points, the stored integer is that point rounded. 0 = no grid (plain +-1).
inline int gridSteps (const TypeInfo* t, int k)
{
    if (t == &kDuckerType && (k == 1 || k == 3)) return 40;
    if (t == &kDistortionType && k == 0) return 40;
    return 0;
}
inline int gridIndex (const TypeInfo* t, int k, int v)                   // nearest grid point of a stored value
{
    const int n = gridSteps (t, k);
    return n > 0 ? (int) std::lround (normOf (t->params[k], v) * n) : v;
}
inline int gridValue (const TypeInfo* t, int k, int index)               // stored integer of a grid point
{
    const int n = gridSteps (t, k);
    const auto& p = t->params[k];
    if (n <= 0) return std::clamp (index, p.minValue, p.maxValue);
    const double x = (double) std::clamp (index, 0, n) / n;
    return p.minValue + (int) std::lround (x * (p.maxValue - p.minValue));
}

// ---- value text (stock's text, emulator 2026-11-25/26: bare numbers, 997.8 / 44100 / 20000, 1.0 : 1, OFF) ----------
inline void format (const TypeInfo* t, int k, int v, char* out, int n)
{
    if (t == nullptr || k < 0 || k >= t->numParams) { std::snprintf (out, n, "%d", v); return; }
    if (ownKey (t->params[k])) { std::snprintf (out, n, "%d", v); return; }          // [lofidust] DUST / NOISE / TONE: 0..100
    const auto& p = t->params[k];
    const float nn = normOf (p, v);
    auto hz = [&] (float f) { if (f >= 1000) std::snprintf (out, n, "%.0f", f); else std::snprintf (out, n, "%.1f", f); };
    if (! std::strcmp (p.treeKey, "bSync")) { std::snprintf (out, n, "%s", v ? "ON" : "OFF"); return; }
    if (const char* s = attrFromInt (t, k, v))
    {
        static const char* const pretty[][2] = { { "FilterTypeLowShelving", "LO-SHELF" }, { "FilterTypeHighShelving", "HI-SHELF" },
            { "FilterTypePeaking", "PEAK" }, { "FilterTypeLowPass", "LPF" }, { "FilterTypeHighPass", "HPF" }, { "FilterTypeBandPass", "BPF" },
            { "FilterTypeOff", "OFF" }, { "FilterOrder1", "-6dB" }, { "FilterOrder2", "12dB/Oct" }, { "FilterOrder4", "24dB/Oct" },
            { "FilterPositionPre", "PRE" }, { "FilterPositionPost", "POST" }, { "CompressorKneeHard", "HARD" }, { "CompressorKneeSoft", "SOFT" },
            { "LevelDetectPeak", "PEAK" }, { "LevelDetectRMS", "RMS" }, { "SourceTrackNone", "NONE" } };
        for (auto& q : pretty) if (! std::strcmp (q[0], s)) { std::snprintf (out, n, "%s", q[1]); return; }
        if (! std::strncmp (s, "SourceTrack", 11)) { std::snprintf (out, n, "TRACK %s", s + 11); return; }
        std::snprintf (out, n, "%s", s); return;
    }
    const char* name = p.name;
    if (t == &kChorusType && k == 0) { std::snprintf (out, n, "%.1f", v * 0.1f); return; }
    if (t == &kFlangerType && k == 0) { std::snprintf (out, n, "%.2f", v * 0.01f); return; }
    if (t == &kPhaserType && k == 0) { std::snprintf (out, n, "%.2f", v * 0.01f); return; }
    if (t == &kPhaserType && k == 3) { hz (300.0f * std::pow (60.0f, v / 256.0f)); return; }
    if ((t == &kChorusType || t == &kFlangerType) && k == 3) { std::snprintf (out, n, "%.1f", v * 0.1f); return; }
    if (! std::strcmp (name, "PHASE")) { std::snprintf (out, n, "%d", v); return; }
    if (! std::strcmp (name, "CUT OFF") || ! std::strcmp (name, "B1 FREQUENCY") || ! std::strcmp (name, "B2 FREQUENCY")
        || ! std::strcmp (name, "LO FREQ") || ! std::strcmp (name, "HI FREQ") || ! std::strcmp (name, "TONE")) { hz (freqOf (nn)); return; }
    if (! std::strcmp (name, "B1 Q") || ! std::strcmp (name, "B2 Q") || ! std::strcmp (name, "RESONANCE")) { std::snprintf (out, n, "%.1f", v * 0.1f); return; }
    if (t == &kCompressorType && k == 1) { std::snprintf (out, n, "%.1f : 1", v * 0.1f); return; }      // stock "1.0 : 1"
    if (t == &kInsertDelayType && k == 0) { std::snprintf (out, n, "%d", v); return; }
    if (t == &kCompressorType && k == 2) { if (v <= 20) std::snprintf (out, n, "%.2f", v * 0.05f); else std::snprintf (out, n, "%d", v - 19); return; }
    if (t == &kCompressorType && k == 3) { std::snprintf (out, n, "%d", v); return; }
    if (t == &kDuckerType && (k == 0 || k == 2)) { std::snprintf (out, n, "%.1f", v * 0.1f); return; }
    if (t == &kDuckerType && (k == 1 || k == 3))                          // stock: -100 .. 100 in steps of 5, 0 = linear
    {
        const int c = (int) std::lround ((nn * 200.0f - 100.0f) / 5.0f) * 5;
        std::snprintf (out, n, "%d", c); return;
    }
    if (t == &kDistortionType && k == 0)                                   // stock 0.0 .. 40.0 in 1.0s ([fixes] grid)
    { std::snprintf (out, n, "%.1f", (float) std::lround (nn * 40.0f) * (kDistDriveMaxDb / 40.0f)); return; }
    if (! std::strcmp (name, "GAIN") || ! std::strcmp (name, "B1 GAIN") || ! std::strcmp (name, "B2 GAIN") || ! std::strcmp (name, "THRESHOLD")
        || ! std::strcmp (name, "PREAMP")) { std::snprintf (out, n, "%d", v); return; }               // stock "0", "-10"
    if (t == &kLoFiType && k == 1) { hz (44.1f * std::pow (1000.0f, v / 127.0f)); return; }
    if (t == &kLoFiType && k == 2) { const int b = kLoFiBits[std::clamp (v, 0, 17)]; if (v >= 17) std::snprintf (out, n, "OFF"); else std::snprintf (out, n, "%d", b); return; }
    std::snprintf (out, n, "%d", v);
}
}
