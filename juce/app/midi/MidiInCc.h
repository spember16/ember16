// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midiincc] MIDI IN control rules of stock 1.60 (docs/MIDI_IN.md), plain C++17 (no JUCE) so tools/midiin_test.cpp
//   - ccTarget (cc)      which parameter a CC number drives (Target::None = no stock handler)
//   - accepts (t, mode)  the track-type gate of that handler (stock trackMode 0 SAMPLE, 1 THRU, 2 MIDI / AS-1)
//   - scale / scaleShift the two value laws of the handlers (hi exclusive, as stock's range getters)
//   - pitchCents, fxSlot, bendCents, BankSelect: the value rules
// Threads: EchoGuard::mark runs on the MIDI sender thread, EchoGuard::echo on the MIDI-in thread (atomics only).
#pragma once
#include <atomic>
#include <cstdint>

namespace midiin
{
enum class Target : uint8_t
{
    None = 0, Noop,                                   // Noop: stock registers CC 3 with an empty handler
    Scene, Pattern,                                   // CC 0 / CC 32
    Volume, Pan, TimeStretch, Loop, Trigger, Send, Mute,
    Pitch, Start, LoopStart, Length,
    Velocity, Attack, Hold, Release,
    Fx,                                               // + slot 0 / 1, param 0..5 (CC 46..51 / 63..68)
    SeqOffset, RetrigCount, RetrigSpeed,
    LfoSpeed, LfoDepth, LfoPhase
};
struct CcRule { Target t = Target::None; int8_t slot = -1, param = -1; };

// [quantfx3] FX3 Param1-6 (ours; stock has FX1 = CC 46-51 and FX2 = CC 63-68 only): CC 110-115. Why this block
// (docs/MIDI_IN.md "FX3"): undefined in the MIDI spec, no stock 1.60 handler, outside the AS-1's CC map (its filter is
// CC 102-109; 110-119 undefined there), not one of our outgoing defaults (MIXER 7 / 10 / 91, CC1-CC4 page defaults),
// not in the installed Roland JP-08 guide. The DeepMind 12 guide uses every CC 1-117: no block avoids it.
constexpr int kFx3CcFirst = 110;
inline CcRule ccTarget (int cc)
{
    CcRule r;
    if (cc >= 46 && cc <= 51) { r.t = Target::Fx; r.slot = 0; r.param = (int8_t) (cc - 46); return r; }
    if (cc >= 63 && cc <= 68) { r.t = Target::Fx; r.slot = 1; r.param = (int8_t) (cc - 63); return r; }
    if (cc >= kFx3CcFirst && cc < kFx3CcFirst + 6) { r.t = Target::Fx; r.slot = 2; r.param = (int8_t) (cc - kFx3CcFirst); return r; }   // [quantfx3] ours
    switch (cc)
    {
        case 0: r.t = Target::Scene; break;          case 3: r.t = Target::Noop; break;
        case 7: r.t = Target::Volume; break;         case 10: r.t = Target::Pan; break;
        case 14: r.t = Target::TimeStretch; break;   case 15: r.t = Target::Loop; break;
        case 16: r.t = Target::Trigger; break;       case 17: r.t = Target::Send; break;
        case 18: r.t = Target::Mute; break;          case 20: r.t = Target::Pitch; break;
        case 21: r.t = Target::Start; break;         case 22: r.t = Target::LoopStart; break;
        case 23: r.t = Target::Length; break;        case 26: r.t = Target::Velocity; break;
        case 27: r.t = Target::Attack; break;        case 28: r.t = Target::Hold; break;
        case 29: r.t = Target::Release; break;       case 32: r.t = Target::Pattern; break;
        case 54: r.t = Target::SeqOffset; break;     case 55: r.t = Target::RetrigCount; break;
        case 56: r.t = Target::RetrigSpeed; break;   case 60: r.t = Target::LfoSpeed; break;
        case 61: r.t = Target::LfoDepth; break;      case 62: r.t = Target::LfoPhase; break;
        default: break;
    }
    return r;
}
// a CC with a stock handler (the NOTE/CC switch gates these; 120 / 123 are handled before the table, ungated)
inline bool hasHandler (int cc) { return cc >= 0 && cc < 120 && ccTarget (cc).t != Target::None; }

enum Mode { ModeSample = 0, ModeThru = 1, ModeMidi = 2 };
// the handler's track-type gate: FX and LFO handlers test mode != 2 (SAMPLE + THRU), all others mode == 0
inline bool accepts (Target t, int mode)
{
    if (t == Target::Fx || t == Target::LfoSpeed || t == Target::LfoDepth || t == Target::LfoPhase) return mode != ModeMidi;
    if (t == Target::Noop) return true;
    return mode == ModeSample;
}

// stock value laws: lo + ((hi - 1 - lo) * v) / 127 (C division) and lo + ((hi - lo) * v >> 7) (RETRIGGER SPD, LFO sync)
inline int scale (int lo, int hiExcl, int v) { return lo + ((hiExcl - 1 - lo) * v) / 127; }
inline int scaleShift (int lo, int hiExcl, int v) { int p = (hiExcl - lo) * v; if (p < 0) p += 127; return lo + (p >> 7); }
inline bool high (int v) { return v > 63; }                       // LOOP / TRIGGER (GATE) / MUTE
inline int stretchIndex (int v) { return (v * 3) >> 7; }          // 0 OFF, 1 RESMPL, 2 M.TMP

// CC 20 PITCH in cents: half semitones around 64; M.TMP +-12 semitones (40..88), else +-24 (16..112)
inline int pitchCents (int v, bool masterTempo)
{
    const int lim = masterTempo ? 1200 : 2400, lo = masterTempo ? 40 : 16, hi = masterTempo ? 88 : 112;
    if (v > hi) return lim;
    if (v < lo) return -lim;
    return (v - 64) * 50;
}
// CC 21..23: index into the slice-grid points (n points)
inline int gridIndex (int n, int v) { return n > 0 ? ((n - 1) * v) / 127 : 0; }

// FX Param1..6 -> the stored parameter slot of the effect (fx/stock order); -1 = nothing. bank = fx::stock::types()
// index (0 CHORUS, 1 FLANGER, 2 EQ, 3 MMF, 4 DELAY, 5 LO-FI, 6 DISTORTION, 7 COMPRESSOR, 8 PHASER, 9 DUCKER), i.e.
inline int fxSlot (int bank, int param)
{
    static const signed char m[10][6] = {
        { 0, 1, 2, 3, -1, 5 },      // CHORUS (id 4)
        { 0, 1, 2, 3, 4, 5 },       // FLANGER (6)
        { 2, 0, 1, 5, 3, 4 },       // 2 BAND EQ (8)
        { 0, 1, 2, 3, -1, 5 },      // MULTI MODE FILTER (10)
        { 0, 1, 2, -1, -1, 5 },     // DELAY (1)
        { 0, 1, 2, 3, 4, 5 },       // LO-FI (14)
        { 0, 2, 3, 4, 1, 5 },       // DISTORTION (12)
        { 1, 2, 3, 0, 4, 5 },       // COMPRESSOR (16)
        { 0, 1, 2, 3, 4, 5 },       // PHASER (18)
        { 0, 1, 2, 3, -1, 5 } };    // DUCKER (20)
    if (bank < 0 || bank > 9 || param < 0 || param > 5) return -1;
    return m[bank][param];
}

// [leanings] ours: FX Param1..6 on an effect stock 1.60 does not have (REVERB, TAPE ECHO, RING MOD, TREMOLO, AUTO PAN,
// AUTO WAH, LIMITER, CHANNEL EQ, PARAMETRIC EQ, TRANSIENT, later one-file effects) = the effect page's knobs 1..6 in
// page order. Our effects' knob k is stored param slot k (fx/FxPageModel.h knobSlot: identity for every non-stock
// type); a slot with no name (an empty knob) or the SYNC flag is no knob -> -1 (the CC does nothing, as stock's "-").
// named(k) / sync(k): the effect's param k has a name / is the bSync flag; n = its number of params.
template <typename Named, typename Sync>
inline int ourFxSlot (int param, int n, Named named, Sync sync)
{
    if (param < 0 || param > 5 || param >= n) return -1;
    return named (param) && ! sync (param) ? param : -1;
}

inline int bendCents (int v, int range)
{
    if (v < 8192) return -((range * (8192 - v)) >> 13);
    return (range * (v - 8192)) / 8191;
}
inline int bendRange (int bottomCent, int topCent)
{
    if (bottomCent == -topCent && (topCent == 200 || topCent == 400 || topCent == 1200)) return topCent;
    return 200;
}

struct BankSelect
{
    int pendingScene = -1;                            // 0..15, -1 none
    void cc0 (int v) { pendingScene = v > 14 ? 15 : v; }
    // returns false when nothing is to be done; else scene (-1 = the playing one) and pattern 0..15
    bool cc32 (int v, int playingScene, bool switchQueued, int& scene, int& pattern)
    {
        pattern = v > 14 ? 15 : v;
        scene = pendingScene >= 0 && pendingScene != playingScene ? pendingScene : -1;
        pendingScene = -1;
        return ! switchQueued;
    }
};

// [midiincc] Feedback guard (ours): a ring of the CCs we put on the wire (channel, number, value, time); an incoming CC
// equal to any of them sent within kWindowMs is an echo. A ring (not one value per CC) so a moving value - a knob sweep,
// an LFO on a MIDI MIXER CC - echoed back a few ms late is still recognised. One writer (the MIDI sender thread), one
// reader (the MIDI-in thread); entries are time-ordered, the reader stops at the first one older than the window.
// Entry: bit 63 valid | ch << 48 | cc << 40 | value << 32 | time ms (32 bits, compared modulo 2^32).
struct EchoGuard
{
    static constexpr uint32_t kWindowMs = 200;
    static constexpr int kRing = 256;                     // > what a DIN port can carry in 200 ms (~640 3-byte messages / s)
    std::atomic<uint64_t> ring[kRing] {};
    std::atomic<uint32_t> head { 0 };
    std::atomic<uint32_t> hits[16] {};
    static uint32_t ms (double now) { return (uint32_t) (uint64_t) (int64_t) (now * 1000.0); }
    void mark (int ch, int cc, int v, double now)
    {
        if (ch < 0 || ch > 15 || cc < 0 || cc > 127) return;
        const uint32_t h = head.load (std::memory_order_relaxed);
        ring[h & (kRing - 1)].store (1ull << 63 | (uint64_t) ch << 48 | (uint64_t) cc << 40 | (uint64_t) (v & 0x7f) << 32 | ms (now), std::memory_order_release);
        head.store (h + 1, std::memory_order_release);
    }
    bool echo (int ch, int cc, int v, double now)
    {
        if (ch < 0 || ch > 15 || cc < 0 || cc > 127) return false;
        const uint32_t h = head.load (std::memory_order_acquire), t = ms (now);
        const uint64_t want = 1ull << 63 | (uint64_t) ch << 48 | (uint64_t) cc << 40 | (uint64_t) (v & 0x7f) << 32;
        for (int k = 1; k <= kRing; ++k)
        {
            const uint64_t e = ring[(h - (uint32_t) k) & (kRing - 1)].load (std::memory_order_acquire);
            if (! (e >> 63)) break;
            if (t - (uint32_t) e > kWindowMs) break;                     // older than the window (and all before it)
            if ((e & 0xffffffff00000000ull) == want) { hits[ch].fetch_add (1, std::memory_order_relaxed); return true; }
        }
        return false;
    }
};

// CHANNEL MAPPING warning (ours): IN channel of track t equals the OUT channel of another track that is MIDI / AS-1
// (a MIDI track hearing its own OUT channel is the default mapping and ignores CC: not flagged). Returns that MIDI
// track (0..15) or -1. inCh / outCh: -1 = off; isMidi: bit per track.
inline int echoRiskTrack (int t, const int8_t* inCh, const int8_t* outCh, uint32_t isMidi)
{
    if (t < 0 || t > 15 || inCh[t] < 0) return -1;
    for (int m = 0; m < 16; ++m)
        if (m != t && (isMidi >> m & 1u) && outCh[m] == inCh[t]) return m;
    return -1;
}
}
