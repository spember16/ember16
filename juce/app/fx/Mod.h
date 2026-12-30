// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxframe] Modulation input for the insert FX (for the modulation agent: LFO DEST / DEST 2, ENV DEST, aftertouch,
// touch strip). Plain C++, audio thread only. The FX host (fx/FxHost.h, owned by the Engine) implements it.
//
// Model: per track a few modulation SOURCES; each source points at most one FX parameter at a time and SETS its value
// every block (set, not add: sources are summed by the host, so several sources can hit one parameter and a source
// that moves to another target leaves nothing behind). Values are in the parameter's stored integer domain
// (TypeInfo::params[k].minValue..maxValue, the numbers the FX page shows). The host applies, per parameter:
//     value = clamp (absolute-source ?: (step lock ?: base) + sum of offset sources, min, max)
// at the next FX process call of that track (the engine renders a track's voice, then its FX chain, per piece, so a
// source set while the track's voice renders - e.g. the track LFO inside TrackVoices::renderTrack - lands in the same
// piece).
//
//     dest = 100 * (slot + 1) + off        slot 0 = FX1 (100..), 1 = FX2 (200..), 2 = FX3 (300.., ours)
//                 FILTER 17-21, DELAY 22-25, LO-FI 26-31, COMPRESSOR 32-37, DISTORTION 38-43, PHASER 44-49,
//                 DUCKER 50-55 (54 hidden)                     (ranges: our LFO_FX_DEST_PLAN.md; k = off - first
//                                                               off of the effect is UNVERIFIED for stock types)
//     off 56..61  REVERB (ours):    PRE DELAY, ROOM SIZE, DECAY, DAMPING, TONE, MIX RATIO   (k 0..5)
//     off 62..67  TAPE ECHO (ours): TIME, FEEDBACK, TONE, DRIVE, FLUTTER, MIX RATIO         (k 0..5)
//     [merge] ours, the names stock shows but never built (fx/stock/Extras.h), 6 offsets each, k = param slot:
//     off 68..70  RING MOD:  FREQUENCY, DEPTH, RATE (71 MIX RATIO = k 5)
//     off 74..77  TREMOLO:   RATE, DEPTH, SHAPE, PHASE
//     off 80..82  AUTO PAN:  RATE, DEPTH, SHAPE
//     off 86..90  AUTO WAH:  SENS, FREQUENCY, RANGE, RESONANCE, MIX RATIO (k 5)
//     off 92..94  LIMITER:   GAIN, CEILING, RELEASE
//     off 97..99  LO-FI texture (ours, [lofidust]): DUST, NOISE, TONE (k 8..10); stock's LO-FI block 26..31 is full
//     [fxapps] 400..999: one-file effects (fx/FxDef.h): dest = 400 + 36 * (uid - 1) + 12 * slot + k
//     [airwindows] 3000..4151: loaded effects, the same formula from 3000 with their own uid 1..32
// Stock rule kept: a destination only acts while its effect is the one committed in that slot (setByDest drops it
// otherwise).
#pragma once
#include <cstdint>
#include <cstring>
#include "FxDef.h"                       // [fxapps]

namespace fx
{
struct TypeInfo;
constexpr int kSlots = 3;                 // FX1, FX2 (stock), FX3 (ours)
constexpr int kTracks = 16;
constexpr int kModSources = 29;           // per track ([integrate] 8 -> 16: the touch strip's 8 USER rows, one each; [modmatrix] -> 24: 8 matrix rows; [at8] -> 28: 8 aftertouch slots; [eucsq] 28 = the squeeze)
constexpr int32_t kNoValue = INT32_MIN;

// Suggested source ids (any 0..kModSources-1 may be used; one owner per id).
enum ModSource { ModLfo1 = 0, ModLfo2 = 1, ModEnv = 2, ModAftertouch = 3, ModStrip = 4, ModSpare5 = 5, ModSpare6 = 6, ModSpare7 = 7,
                 ModStripRow0 = 8,
                 ModMatrix0 = 16,      // [modmatrix] 16..23 = MOD MATRIX rows 1..8 (prototype)
                 ModAt5 = 24,          //  [at8] 24..27 = aftertouch FX slots 5..8 (1..4 = 3, 5, 6, 7); [integrate] 8..15 = touch strip USER rows 1..8 (one slide moves all = a macro)
                 ModSqueeze = 28 };    // [eucsq] the euclidean squeeze (one parameter per track)

// A destination id split up (see the table above).
struct DestRef { int slot = -1; const char* treeName = nullptr; int k = -1; };

// dest -> slot / effect / parameter index. Returns false for non-FX ids (0, 10..32, MIDI ids, unknown offsets).
inline bool decodeDest (int dest, DestRef& r)
{
    // [lfodest]): in order, but 2BAND EQ = 2 0 1 5 3 4 (Q before FREQUENCY; EMBER16 before 2.0 counted it in order too: Motion.h) and
    // CHORUS / FILTER without slot 4, DELAY without 3 / 4. DUCKER slot 4 unused = 1.63's "54 hidden".
    static const struct { int first; const char* tree; signed char slots[6]; } kOff[] = {
        { 0, "Chorus", { 0, 1, 2, 3, 5, -1 } }, { 5, "Flanger", { 0, 1, 2, 3, 4, 5 } },
        { 11, "FxType_2BandEQ", { 2, 0, 1, 5, 3, 4 } }, { 17, "FxType_MultiModeFilter", { 0, 1, 2, 3, 5, -1 } },
        { 22, "FxType_InsertDelay", { 0, 1, 2, 5, -1, -1 } }, { 26, "FxType_LoFi", { 0, 1, 2, 3, 4, 5 } },
        { 32, "FxType_Compressor", { 0, 1, 2, 3, 4, 5 } }, { 38, "FxType_Distortion", { 0, 1, 2, 3, 4, 5 } },
        { 44, "FxType_Phaser", { 0, 1, 2, 3, 4, 5 } }, { 50, "FxType_Ducker", { 0, 1, 2, 3, 4, 5 } },
        { 56, "Reverb", { 0, 1, 2, 3, 4, 5 } }, { 62, "TapeEcho", { 0, 1, 2, 3, 4, 5 } },
        { 68, "RingMod", { 0, 1, 2, 5, -1, -1 } }, { 74, "Tremolo", { 0, 1, 2, 3, -1, -1 } },
        { 80, "AutoPan", { 0, 1, 2, -1, -1, -1 } }, { 86, "AutoWah", { 0, 1, 2, 3, 5, -1 } },
        { 92, "Sp16Limiter", { 0, 1, 2, -1, -1, -1 } },
        { 97, "FxType_LoFi", { 8, 9, 10, -1, -1, -1 } } };     // [lofidust] the last three offsets of the hundred
    {   // [fxapps] one-file effects
        const Def* d = nullptr; int slot = 0, k = 0;
        if (extDecode (dest, d, slot, k)) { r.slot = slot; r.treeName = d->treeName(); r.k = k; return true; }
    }
    if (dest < 100 || dest >= 100 * (kSlots + 1)) return false;
    const int slot = dest / 100 - 1, off = dest % 100;
    for (const auto& e : kOff)
        if (off >= e.first && off < e.first + 6 && e.slots[off - e.first] >= 0)
        {
            r.slot = slot; r.treeName = e.tree; r.k = e.slots[off - e.first];
            return true;
        }
    return false;
}
inline int encodeDest (int slot, int off) { return 100 * (slot + 1) + off; }

// The interface the modulation code calls (implemented by fx::Host). Audio thread only, no allocation, no locks.
class ModInput
{
public:
    virtual ~ModInput() = default;
    // source `src` of track t adds `offset` (stored integer domain) to FX slot `slot` param k from now on
    virtual void setMod (int t, int src, int slot, int k, int32_t offset) = 0;
    // source `src` of track t sets FX slot `slot` param k to `value` (absolute; wins over base, locks and offsets;
    // 1.63's touch strip / aftertouch BOTTOM..TOP rows work this way)
    virtual void setModAbsolute (int t, int src, int slot, int k, int32_t value) = 0;
    virtual void clearMod (int t, int src) = 0;                         // that source no longer modulates
    // [motionrec] a MOTION RECORD lane of track t plays `value` (stored integer domain, rounded) on LFO destination
    // `dest`: it takes the knob's place (value = (step lock ?: motion ?: base) + offsets; absolute sources still win).
    // Call for every lane each block, then motionDone (t): a lane not set since the last motionDone glides back to the
    // knob. Defaults: no motion support.
    virtual void setMotionByDest (int, int, float) {}
    virtual void motionDone (int) {}
    // LFO-style: a normalised offset (-1..1 of the parameter's full range) to an LFO destination id; dropped (the
    // source is cleared) when the dest's effect is not the one committed in that slot. Returns true when applied.
    virtual bool setModByDest (int t, int src, int dest, float normOffset) = 0;
    // what is there now (for absolute sources, displays and normalising)
    virtual const TypeInfo* committed (int t, int slot) const = 0;      // nullptr = NONE / unknown type
    virtual int32_t base (int t, int slot, int k) const = 0;            // the knob value (no lock, no modulation)
    virtual bool range (int t, int slot, int k, int32_t& lo, int32_t& hi) const = 0;
};
}
