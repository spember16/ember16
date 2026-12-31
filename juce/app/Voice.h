// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [voice] The sample voice: everything that shapes one track's sound, as plain C++ (no JUCE, no allocation, no locks)
// so it runs on the audio thread and builds natively in the Mac harness (tools/voice_test.cpp).
//
//   VoiceParams   per-track snapshot of the project (PlaybackData, AmpEnvelopeData, LfoData, SliceData, TrackData),
//                 built on the UI thread (VoiceTree.h) and handed to the audio thread through ParamMailbox.
//   StepOverrides per-hit values from the step sequencer / pads (velocity, slice, gate length, pitch).
//   Envelope      stock AMP ENVELOPE: ATTACK - HOLD - RELEASE (+ [mod] our DECAY / SUSTAIN multiplier, DECAY OFF by default).
//   Lfo           the track LFO (shape, speed, depth, phase offset, destination), control rate (once per block).
//   Voice         one playing note: sample reader (plain / RESMPL / M.TMP), loop, reverse, envelope, gain, pan;
//                 [grain] GRAIN cloud (Grain.h), [wave] WAVE wavetable oscillator (Wave.h).
//
//     (hold/release) regenerated below from their step pattern (checked entry by entry in tools/voice_test.cpp).
//     index = round(norm x 127) (AmpEnvelopeData attackNorm/holdNorm/releaseNorm are k/127 floats).
//   * ATTACK index 0 skips the attack stage (note starts at full level); [voice] attack = a samples at k / (a + 1).
//   * HOLD = h samples counted from note-on ([voice] wave 10); HOLD 127 shows "INF" on stock's page (tm_ampenv.png) -> infinite hold.
//   * [unitfix2] RELEASE 127 shows "INF" too (stock emulator, unitfix2 captures) and does not decay: HOLD 0 + RELEASE
//     INF on a 15 s sample follows the sample's own level (-13 -24 -30 -33 -36 dB at 0.1 / 1 / 2 / 3 / 3.5 s, as with
//     HOLD INF), RELEASE 126 falls a little faster (8.1 s ramp), RELEASE 100 is silent by 2 s. The note ends with
//     the sample (OneShot), a retrigger / choke (2 ms close) or STOP; a track never has more than its two voice slots.
//   * [touch2] SETTING Attack Curve / Release Curve (AmpEnvelopeData attackCurveType / releaseCurveType, "Linear" /
//     right AFTER that close (no overlap, measured: DC and fs/4 test samples, retrigger, choke, ATTACK 0 and > 0).
//     No fade at sample START, OneShot END or the LOOP point (hard edges, measured). The HOLD counter runs from
//     Reads: forward = advance, then read: START + 1 .. START + LENGTH inclusive (file end at most), the loop pass
//     starts AT LOOP START; slice bounds floored (measured sample by sample against stock in the emulator).
//   * A new hit on a playing track closes the old sound with a short fade (PlayerUnit "CloseSample" / "NextTrig").
//   * [voice] Live on a sounding note (stock emulator, wave 10): LOOP (OFF mid-loop = on to the region end, then stop)
//     and REVERSE (flips at once). Latched at note-on: START, LENGTH, LOOP START, ATTACK, HOLD (INF stays), RELEASE.
//     0 none, 10..13 PLAYBACK (PITCH START LOOP START LENGTH), 20..23 AMP (VELOCITY ATTACK HOLD RELEASE),
//     100+/200+ FX1/FX2 (FX agent, wave 2), 30..32 and 1000/1001 unknown (kept untouched). LFO adds in the normalised
// Measured earlier on stock (emulator, sp16-new-app notes): volume (v/127)^2 [fxstock2: square law re-measured, was 1.44*(v/127)^2.08], balance pan, pad velocity
// (V/127)^2.08 when bVelocityEffective, RESMPL/M.TMP tempo rule.
#pragma once
#include "Simd.h"                                       // [optaudio]
#include "Stretch.h"
#include "PitchPath.h"            // [pitchpath] stock varispeed read
#define VC_STRETCH_POOL 1                  // [opt] B6: TrackVoices::ensureStretch exists (tests use it)
#include "mod/ModBus.h"                // [mod] our 1.63 modulation (DEST 2, ENV DEST, DECAY, aftertouch)
#include "Grain.h"     // [grain]
#include "Wave.h"      // [wave]
#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

static_assert (wav::kTag == grn::kWaveTag, "[wave] GRAIN and WAVE must agree on the WAVE lock tag");
namespace vc
{
constexpr double kRate = 44100.0;
constexpr double kStageUnit = 5512.5;          // samples per envelope table unit (stock constant, = 44100 / 8)
constexpr int kCloseSamples = 44;              // [voice] stock 44 (1 ms): choke / retrigger close and minimum release
constexpr int kMaxBlock = 256;                 // render scratch size (the unit runs 64-frame periods)

// ---- stock tables, regenerated from their step pattern -------------------------------------------------------
struct Seg { int count; double step; };
inline double segValue (const Seg* s, int n, double v, int idx)
{
    for (int i = 0; i < n && idx > 0; ++i) { const int k = std::min (idx, s[i].count); v += k * s[i].step; idx -= k; }
    return v;
}
inline double attackUnits (int i)
{
    static const Seg s[] = { { 20, .05 }, { 10, .1 }, { 30, .2 }, { 32, .25 }, { 6, .5 }, { 13, 1 }, { 16, 2 } };
    return segValue (s, 7, 0.0, std::max (0, std::min (127, i)));
}
inline double holdReleaseUnits (int i)
{
    static const Seg s[] = { { 20, .05 }, { 10, .1 }, { 30, .2 }, { 32, .25 }, { 4, .5 }, { 14, 1 }, { 16, 2 }, { 1, 1 } };
    return segValue (s, 8, 0.0, std::max (0, std::min (127, i)));
}
// + 1.5 x 2^52 (the double round-to-nearest-EVEN trick) -> 27562 for 27562.5 (RELEASE 45), 5512 for RELEASE 20.
// Hardware A/B round 3 measured the release lengths this way; ours rounded .5 up before.
inline int64_t roundHalfEven (double x)
{
    double r = std::floor (x); const double f = x - r;
    if (f > 0.5 || (f == 0.5 && std::fmod (r, 2.0) != 0.0)) r += 1.0;
    return (int64_t) r;
}
inline int64_t stageSamples (double units, double unit = kStageUnit)
{
    if (unit == kStageUnit) return roundHalfEven ((double) ((float) units * (float) kStageUnit));
    return roundHalfEven (units * unit);
}
// 60 x (1 / BPM) x rate, i.e. the table value counts 16th notes (120 BPM = the unsynced length)
inline double syncStageUnit (double bpm) { return 0.25 * 60.0 / std::max (20.0, bpm) * kRate; }

// straight segments rising 0.001 per step up to 8, 0.003 per step up to 14, 0.006 per step up to 19, and from there
// a straight line to unity at 127.
inline float ampVelocityGain (int v)
{
    if (v <= 0) return 0.0f;
    if (v >= 127) return 1.0f;
    const float g1 = 0.0031622777f;                                    // 10^(-50/20)
    const float g8 = g1 + 7 * 0.001f, g14 = g8 + 6 * 0.003f, g19 = g14 + 5 * 0.006f;
    if (v <= 8) return g1 + (v - 1) * 0.001f;
    if (v <= 14) return g8 + (v - 8) * 0.003f;
    if (v <= 19) return g14 + (v - 14) * 0.006f;
    return g19 + (v - 19) * (1.0f - g19) / 108.0f;
}
// measured on stock: track VOLUME and pad velocity curves
// [fxstock2] stock's VOLUME law is a square (emulator 2026-11-26, track and step-lock VOLUME: 50 / 95 vs 100 = 0.2500 /
// 0.9024 = (v / 100)^2 exactly); the old 2.08 fit was 0.5 dB off at 50. Absolute: scaled to stock's level at VOLUME 100
// (emulator, same hit: ours with 1.44 was x1.015 = +0.13 dB); [fixes] 101..127 measured since: a steeper law, below.
// [fixes] stock above 100 measured (emulator 2026-11-26, RS Tonal Hit 009, velocity-insensitive track, pad 127, gain vs
// the source WAV, unclipped samples): 100 / 105 / 110 / 115 / 120 / 125 / 127 = 0.8757 / 1.0088 / 1.1545 / 1.3134 /
// 1.4859 / 1.6727 / 1.7515 = (v / 100)^2.90 x the gain at 100 (127 = x2.000, +6.02 dB); the square law
// (1.418 (v/127)^2) gave 1.418 at 127 (-1.85 dB short) and 0.8792 at 100 (+0.035 dB). Below 100 stock's square law
// stays (50 / 95 = 0.2500 / 0.9024 of 100).
// [levelmatch] ABSOLUTE scale fixed: those captures were stock's MAIN with the analog filter in MASTER + ACTIVE, where
// stock's MAIN DAC = master x DRIVE (mix/Dsf.h; emulator pot at mid = 1 + 3 (512/1023)^2 = 1.7515). Stock 1.60 in the
// emulator (2026-12-02, mastress track 2, pad 127): 0.85584 with the drive on MAIN, 0.48864 after ACTIVE off, DRIVE pot
// 0 = 0.48864 too, pot full = x4 (clipped) - so the undriven gain at VOLUME 100 is 0.8757 / 1.7515 = 0.5000 (127 = 1.000).
// The relative law (square to 100, ^2.9 above) is unchanged. Ours at 0.8757 played MAIN / PHONES / OUT 3-8 +4.87 dB hot
// whenever stock's drive is not at mid (on the unit: DRIVE x1.00 in the 2026-12-01 log) and sent that into the filter.
constexpr float kVolumeGain100 = 0.5f;
inline float volumeGain (float v)
{
    if (v <= 0.0f) return 0.0f;
    const float x = std::min (127.0f, v) / 100.0f;
    return kVolumeGain100 * (x <= 1.0f ? x * x : std::pow (x, 2.9f));
}
// [pads audit] hit velocity -> gain = the same stock curve as AMP ENVELOPE VELOCITY (the old (v/127)^2.08 fit was made
// with velocities from a fitted pressure table; with stock's real velocity numbers this curve matches stock's audio
// within 0.3 dB at all six measured points, docs/PADS_AUDIT.md A1)
inline float padVelocityGain (int v) { return ampVelocityGain (v); }

// LFO speed index 0..127 (stored speed = index / 127) -> Hz, FREE mode. [lfosend] MEASURED on stock 1.60 (emulator
// 2026-12-02, LFO -> SEND AMOUNT on a sample track, echo level fitted with a clipped sine; docs/MIXOUT.md):
// the PERIOD grows with the square of the speed and HIGHER = SLOWER: period = 1/16 s + (16 - 1/16) s x (index / 127)^2
// (index 0 -> 16 Hz, 21 (the default) -> 2.01 Hz, 49 -> 0.411, 80 -> 0.157, 105 -> 0.091, 127 -> 0.0625 Hz; all six
// within 0.5 %). Was an unmeasured guess, rising 0.05..20 Hz (the default ran at 0.13 Hz instead of stock's 2 Hz).
// [unitfix] no pow / exp on the audio thread (glibc 2.13 slow paths): plain arithmetic.
inline double lfoHz (int idx)
{
    const double x = std::max (0, std::min (127, idx)) / 127.0;
    return 1.0 / (0.0625 + 15.9375 * x * x);
}
// SYNC ([stockrates] stock 1.60, docs/STOCK_RATES.md): speed index 0..11 = round (norm * 11) -> cycle length in 16th steps
// only EMBER16 before 2.0 had (its triplets): kept for old projects (LfoData sp16xLfoSync), the knob does not reach them.
constexpr int kLfoSyncStock = 12, kLfoSyncAll = 16;
inline double lfoSyncSteps (int idx)
{
    static const double s[kLfoSyncAll] = { 0.5, 1, 2, 3, 4, 8, 12, 16, 32, 48, 64, 128, 2.0 / 3, 4.0 / 3, 8.0 / 3, 16.0 / 3 };
    return s[std::max (0, std::min (kLfoSyncAll - 1, idx))];
}
inline const char* lfoSyncName (int idx)
{
    static const char* const s[kLfoSyncAll] = { "1/2", "1", "2", "3", "4", "8", "12", "16", "32", "48", "64", "128", "2/3", "4/3", "8/3", "16/3" };
    return s[std::max (0, std::min (kLfoSyncAll - 1, idx))];
}
inline int lfoSyncIndex (double norm) { return std::max (0, std::min (kLfoSyncStock - 1, (int) std::nearbyint ((float) norm * 11.0f))); }   // half to even, as stock
inline double lfoSyncNorm (int idx) { return (double) (float) (std::max (0, std::min (kLfoSyncStock - 1, idx)) / 11.0f); }
inline int lfoSyncNearest (int idx)                       // stock's entry closest in length (ratio)
{
    int best = 0;
    for (int i = 1; i < kLfoSyncStock; ++i)
        if (std::fabs (std::log (lfoSyncSteps (i) / lfoSyncSteps (idx))) < std::fabs (std::log (lfoSyncSteps (best) / lfoSyncSteps (idx))) - 1e-9) best = i;
    return best;
}
inline int lfoSyncTurn (int idx, int d)                   // the knob: stock's entries; from an old triplet to its neighbour
{
    if (idx >= kLfoSyncStock)
    {
        int up = 0; while (up < kLfoSyncStock - 1 && lfoSyncSteps (up) < lfoSyncSteps (idx)) ++up;
        idx = d > 0 ? up - 1 : up;
    }
    return std::max (0, std::min (kLfoSyncStock - 1, idx + d));
}

enum class Stretch : int { Off = 0, Resample = 1, MT = 2 };
enum LfoShape { Sine, Triangle, Saw, Square, Pulse25, Pulse12, Random, NumShapes };
// LFO destinations (stock ids)
enum LfoDest { DestNone = 0, DestPitch = 10, DestStart = 11, DestLoopStart = 12, DestLength = 13,
               DestVelocity = 20, DestAttack = 21, DestHold = 22, DestRelease = 23,
               DestVolume = 30, DestPan = 31,             // [mod] stock 0x1e / 0x1f (LFO_FX_DEST_PLAN.md 1b; 0x20 SEND
                                                          // goes to the FX framework through mod::ExtFrame)
               // [grain] 1.63's GRAIN group (LFO DEST 1 / DEST 2 / ENV DEST codes 0x25..0x2a): SCATTER SCAN SIZE DENSITY
               // SPRAY SPREAD; [merge] the mod bus routes them (ModBus::grainMods -> BlockMods::grain / grainAt)
               DestGrain0 = 0x25, DestGrainLast = 0x2a,
               // [wave] WAVE group 0x2b..0x30 = POSITION SCAN (FRAME SIZE: reserved, never a target) MORPH DETUNE TONE
               DestWave0 = 0x2b, DestWaveLast = 0x30 };

// ---- per-track parameter snapshot (POD; copied to the audio thread) ---------------------------------------------
struct VoiceParams
{
    // sample data: owned by the project (TrackInfo), valid while it is loaded; replaced only via Engine::setProject
    // [pcm] L / R in the sample's native format `fmt` (Pcm.h; float by default: tests hand float arrays); R == L mono
    const void* L = nullptr;
    const void* R = nullptr;
    uint8_t fmt = 0;                                    // [pcm] pcm::Fmt
    int64_t frames = 0;
    double srRatio = 1.0;                               // file rate / 44100
    double sampleBpm = 0.0;                             // [sampling2] the sample's own tempo (Project.h fileBpm), 0 = region rule
    const float *lowL = nullptr, *lowR = nullptr, *highL = nullptr, *highR = nullptr;   // M.TMP bands ([pcm] the app
                                                        // leaves highL / highR null: high = sample - low, on the fly)
    const std::vector<double>* hits = nullptr;          // M.TMP transient positions

    bool used = false;
    // PlaybackData
    int64_t start = 0, length = 0, loopStart = 0;       // samples, loopStart absolute (as stock stores it)
    bool loop = false, reverse = false;
    int pitchCent = 0;
    Stretch stretch = Stretch::Off;
    // TrackData
    int volume = 100, pan = 0, choke = -1;              // choke -1 = none, 0..8 = groups 1..9
    bool gate = false;                                  // triggerMode "Gate" (else "OneShot")
    // AmpEnvelopeData (indices 0..127)
    int attack = 0, hold = 127, release = 0, velocity = 127;
    bool velocityEffective = false;
    bool ampSync = false;                               // [touch2] bSync: stage table values in 16th notes (syncStageUnit)
    bool attackCurve = false, releaseCurve = false;     // [touch2] attackCurveType / releaseCurveType "Curve" (else "Linear")
    bool ampBypass = false;
    mod::TrackMod mod;                                  // [mod] DEST 2, ENV DEST, AMP DECAY / SUSTAIN, ENV DECAY, AT
    // LfoData
    int lfoShape = Sine, lfoSpeed = 21, lfoDepth = 63, lfoPhase = 0, lfoDest = DestNone;
    bool lfoSync = false, lfoRetrigger = true, lfoBypass = false;
    bool lfoTrigHalf = false;                           // [lfofix] TRIGGER ON = FULL & HALF (stock LfoData triggerOn "FullAndHalf")
    uint32_t lfoSeed = 0;
    // SliceData
    int slices = 1;
    int sliceManual = 0;                                // [song] SET SLICE by hand: sliceAt = the n + 1 absolute bounds
    int32_t sliceAt[65] {};
    // [1.63 extra] playback engine: 0 = sampler (stock), 1 = grain (Grain.h; TIME STRETCH = GRAIN)
    int engine = 0;
    int grain[grn::NumKnobs] { 0, 32, 40, 80, 0, 0 };   // [grain] SCATTER SCAN SIZE DENSITY SPRAY SPREAD (track values)
    // [wave] engine 2: the track's table (built off the audio thread, Engine::trackChanged; read every block, never
    // kept by a voice: a newer snapshot may carry a newer table) and the six knob values (Wave.h order)
    const wav::Table* wave = nullptr;
    int waveKnob[wav::NumKnobs] { 0, 0, 0, 127, 0, 127 };
};
enum { EngineSampler = 0, EngineGrain = 1, EngineWave = 2 };   // [grain] [wave] VoiceParams::engine

// Per-hit values from the sequencer (per-step parameters) or pads. Unset fields keep the track's value.
// [voice] This is the struct the step sequencer fills; extend it here (the sequencer agent merges onto it).
struct StepOverrides
{
    int velocity = -1;              // 1..127 hit velocity (pads: from pressure; steps: step velocity); -1 = 127
    int slice = -1;                 // play slice k of the region (SliceData nGrids equal parts); -1 = whole region
    int pitchCent = INT_MIN;        // absolute pitch for this hit; INT_MIN = track pitch
    int64_t gateSamples = -1;       // Gate tracks: release after this many samples (step length); -1 = until noteOff
    // step locks (stock StepData ids, see applyStepLocks); -1 / INT_MIN = the track's value
    int64_t start = -1, loopStart = -1, length = -1;  // absolute samples
    int attack = -1, hold = -1, release = -1;         // envelope indices 0..127
    int lfoSpeed = -1, lfoDepth = INT_MIN;            // (lfoSpeedLockOf) track LFO (held until the next hit that has no lock)
    int decay = -1, sustain = -1;                     // [mod] 1.63 DECAY / SUSTAIN locks (step ids 0x11 / 0x12, 0..127)
    unsigned grainLockSet = 0;                        // [grain] bit k: knob k locked by the step (ids 0x13..0x15)
    int grainLock[grn::NumKnobs] {};
    unsigned waveLockSet = 0;                         // [wave] bit k: knob k locked (ids 0x13..0x15 tagged WAVE, Wave.h)
    int waveLock[wav::NumKnobs] {};
    bool step = false;                                // [ringout] a sequencer step's hit (false: a pad / MIDI IN note, held by hand)
    int volume = -1, pan = INT_MIN, send = -1;        // [fxstock2] VOLUME / PAN / SEND AMOUNT locks (ids 0xd / 0xe / 0xf)
};

// projects): 0 PITCH (cents) 1 START 2 LOOP START 3 LENGTH (samples, ints) 4 VELOCITY (0..127) -> voice;
// 5 ATTACK 6 HOLD 7 RELEASE (norms as 21-bit fixed point, 2097151 = 1.0) -> amp; 8 LFO SPEED (norm) 9 LFO DEPTH (int)
// -> LFO. noLock = stock's empty value (-0x8000). The sequencer's seq::StepParams carries these raw.
constexpr int32_t kNoLock = -0x8000;
constexpr double kLockNorm = 2097151.0;
inline int lockIndex (int32_t v) { return (int) std::lround (std::max (0.0, std::min (1.0, v / kLockNorm)) * 127.0); }
// [stockrates] LFO SPEED lock (id 8, norm): FREE index in the low byte, SYNC entry above it (the track's SYNC decides)
inline int lfoSpeedLockOf (int32_t raw) { return lockIndex (raw) | lfoSyncIndex (std::max (0.0, raw / kLockNorm)) << 8; }
inline void applyStepLocks (StepOverrides& o, const int32_t* lock, int n, float velocity01)
{
    auto get = [&] (int id) { return id < n ? lock[id] : kNoLock; };
    o.velocity = std::max (1, std::min (127, (int) std::lround (velocity01 * 127.0f)));
    if (get (0) != kNoLock) o.pitchCent = std::max (-2400, std::min (2400, (int) get (0)));
    if (get (1) != kNoLock && get (1) >= 0) o.start = get (1);
    if (get (2) != kNoLock && get (2) >= 0) o.loopStart = get (2);
    if (get (3) != kNoLock && get (3) > 0) o.length = get (3);
    if (get (5) != kNoLock) o.attack = lockIndex (get (5));
    if (get (6) != kNoLock) o.hold = lockIndex (get (6));
    if (get (7) != kNoLock) o.release = lockIndex (get (7));
    if (get (8) != kNoLock) o.lfoSpeed = lfoSpeedLockOf (get (8));
    if (get (9) != kNoLock) o.lfoDepth = (int) get (9);
    // [fxstock2] VOLUME 0..127 / PAN -64..64 / SEND AMOUNT 0..127 as plain ints (stock saved .prj: 95, -3, 7, 50, -64);
    // the track's volume / pan unit takes them for this hit (stock audio: the level stays until the next hit, a hit
    // without a lock goes back to the track's value)
    if (get (0xd) != kNoLock) o.volume = std::max (0, std::min (127, (int) get (0xd)));
    if (get (0xe) != kNoLock) o.pan = std::max (-64, std::min (64, (int) get (0xe)));
    if (get (0xf) != kNoLock) o.send = std::max (0, std::min (127, (int) get (0xf)));
    if (get (0x11) != kNoLock) o.decay = mod::clamp127 ((int) get (0x11));    // [mod] 1.63: raw 0..127 in the free
    if (get (0x12) != kNoLock) o.sustain = mod::clamp127 ((int) get (0x12));  // sample-track words (sp16-stepdata-layout)
    for (int k = 0; k < grn::NumKnobs; ++k)                       // [grain] 1.63 grain locks, two knobs per id
    {
        const int32_t raw = get (grn::kLockId0 + (k >> 1));
        int v;
        if (raw != kNoLock && grn::decodeLock (raw, k, v)) { o.grainLock[k] = v; o.grainLockSet |= 1u << k; }
    }
    for (int k = 0; k < wav::NumKnobs; ++k)                       // [wave] the same ids, tagged WAVE (Wave.h)
    {
        const int32_t raw = get (wav::kLockId0 + (k >> 1));
        int v;
        if (raw != kNoLock && wav::decodeLock (raw, k, v)) { o.waveLock[k] = v; o.waveLockSet |= 1u << k; }
    }
}

// Values sampled from the modulators when a note starts (normalised offsets, added then clamped like stock).
struct NoteMods { float start = 0, length = 0, loopStart = 0, attack = 0, hold = 0, release = 0, velocity = 0; };
// Values applied continuously, per block.
struct BlockMods
{
    float pitchCent = 0, volume = 0, pan = 0;
    // [grain] modulation of the six grain knobs (Grain.h order). grain = what LFO DEST 1 / DEST 2 / ENV DEST add,
    // -1..1 of the knob's whole range (summed by the modulation code); grainAt = where pad aftertouch puts the knob
    // between its ends while pressed, 0..1 (< 0 = not driven). Only read on a GRAIN track.
    float grain[grn::NumKnobs] {};
    float grainAt[grn::NumKnobs] { -1, -1, -1, -1, -1, -1 };
    float wave[wav::NumKnobs] {};                                    // [wave] the same for the WAVE knobs
    float waveAt[wav::NumKnobs] { -1, -1, -1, -1, -1, -1 };
    bool dry = false;          // [merge] volume / pan are applied after the track's inserts (TrackVoices::applyTrackGain)
};

// ---- AMP envelope -------------------------------------------------------------------------------------------------
class Envelope
{
public:
    enum Stage { Idle, Attack, Hold, Decay, Sustain, Release };

    // unit = samples per table unit (kStageUnit, or syncStageUnit (bpm) with SYNC); [touch2] aCurve / rCurve = stock's
    // Curve setting (cubic), else linear (the default, unchanged)
    void start (int attackIdx, int holdIdx, int releaseIdx, double unit = kStageUnit, bool aCurve = false, bool rCurve = false)
    {
        curveA = aCurve; curveR = rCurve;
        relLen = std::max<int64_t> (kCloseSamples, stageSamples (holdReleaseUnits (releaseIdx), unit));
        infHold = holdIdx >= 127;
        infRelease = releaseIdx >= 127;                   // [unitfix2] RELEASE 127 = "INF" (stock: no release decay)
        holdLen = stageSamples (holdReleaseUnits (holdIdx), unit);
        m = 1.0f;                                        // [mod] every hit starts again from full
        // runs from note-on (through the attack), so full level lasts max (0, HOLD - a) samples, then the release
        if (attackIdx <= 0) { level = 1.0f; endAttack (0); }
        else
        {
            const int64_t a = stageSamples (attackUnits (attackIdx), unit);
            level = 0.0f; inc = 1.0f / (float) (a + 1); left = a; k = 0; stage = Attack;
            if (a <= 0) { level = 1.0f; endAttack (0); }
        }
    }
    // [voice] samples of the close / release still to run (0 = not closing); the next note waits for them
    int closing() const { return stage == Release ? (int) std::min<int64_t> (left, INT_MAX) : 0; }
    // [mod] DECAY / SUSTAIN (1.63 ampdecay.c dc_amp): per-sample factor k (1 = OFF), level s = (SUSTAIN/127)^2;
    // m falls toward s from the attack's end; thru (option C, the default: TrackMod::decayMode 1) = it keeps falling
    // through the release; !thru = 1.63's rule (only while the envelope holds, then it stays put).
    // Set every block; k = 1 mid-note holds m where it got to.
    void setDecay (float k, float s, bool thru) { dk = k; ds = s; dthru = thru; }
    void release()                                       // gate off / auto release: fall from the current level
    {
        if (stage == Idle || stage == Release) return;
        if (infRelease) return;                          // [unitfix2] INF: the level stays (sample end / close() end it)
        startRelease (relLen, curveR);
    }
    void close()                                         // choke / retrigger: short fade
    {
        if (stage == Idle) return;
        if (stage == Release && left <= kCloseSamples) return;
        startRelease (kCloseSamples);
    }
    bool done() const { return stage == Idle; }
    bool faded() const { return dk < 1.0f && ds == 0.0f && m < 1.0e-5f && stage != Attack; }   // [wave] DECAY to -100 dB, SUSTAIN 0
    Stage getStage() const { return stage; }
    bool endless() const { return (stage == Attack || stage == Hold) && (infHold || infRelease); }   // [ringout] no end of its own (HOLD / RELEASE INF)
    bool releaseInf() const { return infRelease; }                                                   // [ringout]
    int64_t releaseLen() const { return relLen; }                                                    // [ringout] samples
    float getLevel() const { return level; }            // the stock envelope level (without DECAY)

    // fills g[0..n) with the envelope; returns the number of samples before it ended (== n while running)
    int render (float* g, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            if (stage == Hold && dk >= 1.0f)                       // [optaudio] no DECAY: a constant until the HOLD ends
            {
                const int r = infHold ? n - i : (int) std::min<int64_t> (n - i, left - 1);
                if (r > 0) { std::fill (g + i, g + i + r, level * m); if (! infHold) left -= r; i += r; if (i >= n) return n; }
            }
            switch (stage)
            {
                case Idle: std::fill (g + i, g + n, 0.0f); return i;
                case Attack:
                    level = toFloat (++k) * inc;                 // counter based: no drift on long attacks
                    if (curveA) { const float u = 1.0f - level; level = 1.0f - u * u * u; }   // [touch2] Curve
                    if (--left <= 0) { g[i] = level * m; level = 1.0f; endAttack (k); continue; }
                    break;
                case Hold:
                    if (dk < 1.0f) m = ds + (m - ds) * dk;          // [mod] DECAY
                    if (! infHold && --left <= 0) { g[i] = level * m; endHold(); continue; }
                    break;
                case Decay: case Sustain: break;                    // (unused: 1.63's DECAY is the m multiplier)
                case Release:
                    if (dthru && dk < 1.0f) m = ds + (m - ds) * dk; // [mod] option C (default): also in the release
                {   // [r3fix] counter based like stock: exactly L0 x (1 - j/N) (Curve: cubed), sample N = 0; no float drift
                    const float u = 1.0f - toFloat (++rj) / toFloat (rN);
                    level = relCurve ? relL0 * u * u * u : relL0 * u;   // [touch2] Curve
                    if (--left <= 0 || u <= 0.0f) { level = 0.0f; g[i] = 0.0f; stage = Idle; std::fill (g + i, g + n, 0.0f); return i; }
                    break;
                }
            }
            g[i] = level * m;
        }
        return n;
    }

private:
    Stage stage = Idle;
    float level = 0, inc = 0;
    float m = 1.0f, dk = 1.0f, ds = 0.0f;                // [mod] DECAY multiplier, factor, SUSTAIN level
    bool dthru = false;
    int64_t left = 0, k = 0, holdLen = 0, relLen = kCloseSamples;
    bool infHold = true;
    bool infRelease = false;                             // [unitfix2] RELEASE 127 = INF
    bool curveA = false, curveR = false, relCurve = false;   // [touch2] Curve settings; this release is cubic
    // [optaudio] a count as float: through 32 bits when it fits (the same value; 64 bits is a library call per sample here)
    static float toFloat (int64_t v) { return v <= INT_MAX && v >= 0 ? (float) (int32_t) v : (float) v; }
    float relL0 = 0;                                        // [touch2] release start level
    int64_t rN = 1, rj = 0;                                 // [r3fix] release length, samples done

    // [voice] after `done` attack samples: the rest of the HOLD (counted from note-on), else straight to the release
    void endAttack (int64_t done)
    {
        stage = Hold;
        if (infHold) return;
        left = holdLen - done;
        if (left <= 0) endHold();
    }
    void endHold()
    {
        if (infRelease) { stage = Hold; infHold = true; }   // [unitfix2] RELEASE INF: stays at the hold level
        else startRelease (relLen, curveR);
    }
    void startRelease (int64_t len, bool curve = false)     // close() (choke / retrigger) stays linear
    {
        stage = Release; left = std::max<int64_t> (1, len);
        relCurve = curve; rN = left; rj = 0; relL0 = level;
    }
};

// ---- track LFO (one per track, control rate) ----------------------------------------------------------------------
class Lfo
{
public:
    void reset (const VoiceParams& p) { phase = std::max (0, std::min (99, p.lfoPhase)) / 100.0; seed = p.lfoSeed * 2654435761u + 12345u; held = nextRandom(); }
    void noteOn (const VoiceParams& p) { if (p.lfoRetrigger) reset (p); }
    bool active (const VoiceParams& p) const { return ! p.lfoBypass && p.lfoDest != DestNone && p.lfoDepth != 0; }

    // value now, -1..1
    float value (int shape) const
    {
        const double ph = phase;                                    // [opt] already in [0, 1)
        switch (shape)
        {
            case Sine:     return std::sin (6.2831853f * (float) ph);              // [unitfix] float sin (see lfoHz)
            case Triangle: return (float) (ph < 0.25 ? 4 * ph : ph < 0.75 ? 2 - 4 * ph : 4 * ph - 4);
            case Saw:      return (float) (2 * ph - 1);
            case Square:   return ph < 0.5 ? 1.0f : -1.0f;
            case Pulse25:  return ph < 0.25 ? 1.0f : -1.0f;
            case Pulse12:  return ph < 0.125 ? 1.0f : -1.0f;
            case Random:   return held;
            default:       return 0.0f;
        }
    }
    // normalised offset added to the destination (depth -64..63; full depth = +-0.5 of the range). UNVERIFIED scale.
    float offset (const VoiceParams& p) const { return active (p) ? value (p.lfoShape) * (float) p.lfoDepth / 128.0f : 0.0f; }
    // [mod] the raw wave for the mod bus (DEST 1 / DEST 2 / PROB / MUTE each scale it by their own depth)
    float wave (const VoiceParams& p) const { return p.lfoBypass ? 0.0f : value (p.lfoShape); }
    double phaseNow() const { return phase; }                     // [lfoanim] 0..1 (the LFO page's playhead)

    void advance (const VoiceParams& p, int n, double samplesPerStep)
    {
        // [optaudio] the two double divisions only when something they read changed (the same value otherwise)
        if (n != cN || p.lfoSpeed != cSpeed || p.lfoSync != cSync || (cSync && samplesPerStep != cSps))
        {
            cN = n; cSpeed = p.lfoSpeed; cSync = p.lfoSync; cSps = samplesPerStep;
            cCycles = p.lfoSync ? n / (lfoSyncSteps (p.lfoSpeed) * samplesPerStep) : n * lfoHz (p.lfoSpeed) / kRate;
        }
        again();
    }
    void again()                                                  // [optaudio] the same step as last time
    {
        const double cycles = cCycles;
        // [opt] phase kept in [0, 1) (reset sets it there, cycles >= 0): a crossed cycle = phase reaching 1 - the same
        // test as floor (phase) changing, without three libm floor calls per track per block
        phase += cycles;
        if (phase >= 1.0) { held = nextRandom(); do phase -= 1.0; while (phase >= 1.0); }   // Random: new value every cycle (sample & hold)
    }

private:
    double phase = 0;
    uint32_t seed = 1;
    float held = 0;
    int cN = 0, cSpeed = 0; bool cSync = false; double cSps = 0.0, cCycles = 0.0;   // [optaudio] advance()'s last step
    float nextRandom() { seed = seed * 1664525u + 1013904223u; return (float) ((seed >> 8) & 0xffff) / 32767.5f - 1.0f; }
};

inline float clamp01 (float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
inline int modIndex (int idx, float off) { return off == 0.0f ? idx : (int) std::lround (clamp01 (idx / 127.0f + off) * 127.0f); }

// ---- one playing note ---------------------------------------------------------------------------------------------
class Voice
{
public:
    int64_t loopAt() const { return loopPoint; }       // [pcm] tests: this note's loop point / DECAY lock
    int decayLockAt() const { return decayLock; }
    bool active() const { return on; }
    void stop() { on = false; }

    // tempo: project BPM now (RESMPL / M.TMP fit the region to it)
    // st: this voice slot's M.TMP stretcher (TrackVoices::ensureStretch), nullptr while the track has none
    void start (const VoiceParams& p, const StepOverrides* o, const NoteMods& m, double tempo, LockedTwoBand* st = nullptr)
    {
        on = false;
        if (! p.used || p.L == nullptr || p.frames < 2) return;
        // region (slice / LFO start / length / loop start); absolute sample positions
        int64_t rs = p.start, len = p.length;
        // [pcm] a START / LOOP START / LENGTH lock past 32 s = stock's hi * 1411200 + lo (SeqCore paramGet); one that
        // lands past this sample's end had no hi part (the word was a 1.63 DECAY / SUSTAIN lock): lo alone, as before.
        // A hi part that was used is not a DECAY / SUSTAIN lock.
        constexpr int64_t kHiUnit = 1411200;
        bool loopHi = false, lenHi = false;
        auto fit = [&] (int64_t v, bool& used) { if (v < kHiUnit) return v; if (v < p.frames) { used = true; return v; } return v % kHiUnit; };
        const int64_t oStart = o != nullptr && o->start >= 0 ? [&] { bool u = false; return fit (o->start, u); }() : -1;
        const int64_t oLoop = o != nullptr && o->loopStart >= 0 ? fit (o->loopStart, loopHi) : -1;
        const int64_t oLen = o != nullptr && o->length > 0 ? fit (o->length, lenHi) : -1;
        if (oStart >= 0) rs = oStart;
        if (oLen > 0) len = oLen;
        if (o != nullptr && o->slice >= 0 && p.sliceManual && p.slices > 0)   // [song] hand-made slices (whole file)
        {
            const int k = std::min (o->slice, p.slices - 1);
            rs = p.sliceAt[k]; len = p.sliceAt[k + 1] - p.sliceAt[k];
        }
        else if (o != nullptr && o->slice >= 0 && p.slices > 1)
        {
            const int k = std::min (o->slice, p.slices - 1);
            rs = p.start + p.length * k / p.slices;
            len = p.length * (k + 1) / p.slices - p.length * k / p.slices;
        }
        if (m.start != 0.0f) rs = (int64_t) (clamp01 ((float) rs / (float) p.frames + m.start) * (float) (p.frames - 1));
        if (m.length != 0.0f) len = (int64_t) (clamp01 ((float) len / (float) p.frames + m.length) * (float) p.frames);
        rs = std::max<int64_t> (0, std::min (rs, p.frames - 2));
        len = std::max<int64_t> (2, std::min (len, p.frames - rs));
        regionStart = rs; regionEnd = rs + len;
        int64_t lp = oLoop >= 0 ? oLoop : p.loopStart;                            // [pcm]
        if (m.loopStart != 0.0f) lp = (int64_t) (clamp01 ((float) lp / (float) p.frames + m.loopStart) * (float) (p.frames - 1));
        loopPoint = (lp > rs && lp < regionEnd - 1) ? lp : rs;
        loop = p.loop; reverse = p.reverse;

        const int pitch = (o != nullptr && o->pitchCent != INT_MIN) ? o->pitchCent : p.pitchCent;
        baseRate = std::exp2 (pitch / 1200.0) * p.srRatio;
        mt = false;
        if (p.stretch != Stretch::Off)
        {
            // the sample's own tempo = the power-of-two beat count giving 90 <= BPM < 180 over the region (measured)
            const double srcSec = (double) len / (p.srRatio * kRate);
            double beats = 1.0;
            while (beats * 60.0 / srcSec < 90.0) beats *= 2.0;
            while (beats * 60.0 / srcSec >= 180.0 && beats > 1.0 / 64.0) beats *= 0.5;
            // [sampling2] stock: the sample's tempo (sidecar / whole file, PlayerParameterManager +0x48) when known
            const double speed = std::max (20.0, tempo) / (p.sampleBpm > 0.0 ? p.sampleBpm : beats * 60.0 / srcSec);
            if (p.stretch == Stretch::Resample) baseRate = speed * p.srRatio;              // PITCH ignored (stock greys it)
            else if (p.lowL != nullptr && p.hits != nullptr && p.engine == EngineSampler)   // ([opt] GRAIN / WAVE clear mt below anyway)
            {
                if (st == nullptr) return;                 // [opt] no stretcher handed out (never in the app: see ensureStretch)
                ws = st;
                mt = true; mtSpeed = speed * p.srRatio; mtPitch = std::exp2 (pitch / 1200.0) * p.srRatio;
            }
        }
        pos = reverse && ! mt ? (double) (regionEnd - 1) : (double) rs;   // [pbplay] M.TMP ignores reverse: its playhead runs forward

        // velocity: stock (hardware A/B round 3, 2026-12-06): a velocity-sensitive track uses the note / pad / step
        // velocity curve ALONE (AMP VELOCITY is ignored); otherwise AMP VELOCITY alone. NOT the product of both.
        const int hitVel = (o != nullptr && o->velocity >= 0) ? o->velocity : 127;
        const int ampVel = modIndex (p.velocity, m.velocity);
        velGain = p.velocityEffective ? padVelocityGain (hitVel) : ampVelocityGain (ampVel);
        // [opt] M.TMP: velGain is the voice's only gain while it renders dry (volume / pan come after the inserts) and
        // is fixed for the note, so velGain 0 = silent for good: the stretcher then only keeps time (LockedTwoBand::skip)
        if (mt) { mtAudible = velGain != 0.0f; startStretch (p, (double) rs); }
        decayLock = (o != nullptr && ! loopHi) ? o->decay : -1;  // [mod] this note's DECAY / SUSTAIN step locks
        sustainLock = (o != nullptr && ! lenHi) ? o->sustain : -1;   // [pcm] (not when the word was a position's hi part)
        env.setDecay (1.0f, 0.0f, false);
        if (p.ampBypass) env.start (0, 127, 0);
        else
        {
            const int a = (o != nullptr && o->attack >= 0) ? o->attack : p.attack;
            const int h = (o != nullptr && o->hold >= 0) ? o->hold : p.hold;
            const int r = (o != nullptr && o->release >= 0) ? o->release : p.release;
            env.start (modIndex (a, m.attack), modIndex (h, m.hold), modIndex (r, m.release),
                       p.ampSync ? syncStageUnit (tempo) : kStageUnit, p.attackCurve, p.releaseCurve);   // [touch2]
        }
        gateLeft = (o != nullptr && p.gate) ? o->gateSamples : -1;
        byHand = p.gate && ! (o != nullptr && o->step); lastPass = false;          // [ringout]
        // [grain] a GRAIN note: a fresh cloud (the old note fades out in the other voice slot) with this step's locks
        grainOn = p.engine == EngineGrain;
        if (grainOn)
        {
            mt = false;
            baseRate = std::exp2 (pitch / 1200.0) * p.srRatio;          // PITCH sets every grain's speed
            grainLockSet = o != nullptr ? o->grainLockSet : 0u;
            for (int k = 0; k < grn::NumKnobs; ++k) grainLock[k] = o != nullptr ? o->grainLock[k] : 0;
            gs.reset ((uint32_t) (regionStart * 2654435761u) ^ (uint32_t) (++noteCount * 40503u));
        }
        // [wave] a WAVE note: the oscillator at the note's pitch (PITCH 0 = file rate / 256 Hz, Wave.h), this step's locks
        waveOn = p.engine == EngineWave;
        if (waveOn)
        {
            mt = false;
            baseRate = std::exp2 (pitch / 1200.0) * p.srRatio / wav::kRefCycle;   // cycles per output sample
            waveLockSet = o != nullptr ? o->waveLockSet : 0u;
            for (int k = 0; k < wav::NumKnobs; ++k) waveLock[k] = o != nullptr ? o->waveLock[k] : 0;
            wst.reset();
        }
        // M.TMP keeps its note-on pitch (the stretcher takes no live pitch: a known gap).
        noteCent = pitch; seenTrackCent = p.pitchCent;
        pitchLive = ! mt && (grainOn || waveOn || p.stretch != Stretch::Resample);
        firstBlock = true;
        wait = 0;
        ps.start (pp::History());                   // [pitchpath] TrackVoices hands the track's level history in after
        on = true;
    }
    // [pitchpath] stock keeps the speed level per track (one engine): the newest note takes it over / hands it back
    void setPitchHistory (const pp::History& h) { ps.start (h); }
    pp::History pitchHistory() const { return ps.h; }
    // [voice] stock: a retrigger / choke closes the old sound first (44 samples) and this note starts after it
    void startAfter (int samples) { wait = std::max (0, samples); if (gateLeft >= 0) gateLeft += wait; }
    int closing() const { return on ? env.closing() : 0; }

    void release() { env.release(); byHand = false; }   // Gate tracks: pad / note off
    // [ringout] the track was just muted (UTILITY MUTE = RING OUT) and no step will replace this note any more: one that would
    // sound for ever gets an end. A looped sample plays the pass it is in to the region's end, as when LOOP is switched OFF
    // under it (render below); a loop shorter than the track's RELEASE (a held tone) and WAVE's oscillator take the RELEASE at
    // once. One-shots, step gates and finite HOLDs end by themselves; a Gate pad still held by hand waits for its release.
    void finish()
    {
        if (! on || byHand || ! env.endless() || (gateLeft >= 0 && ! env.releaseInf())) return;
        if (waveOn) { if (env.releaseInf()) env.close(); else env.release(); return; }
        const double r = mt ? mtSpeed : baseRate;
        if (loop && ! env.releaseInf() && (double) env.releaseLen() * r > (double) (regionEnd - loopPoint)) env.release();
        else lastPass = true;
    }
    // [mod] DECAY / SUSTAIN for this block: track values (or this note's step locks) + modulation (index offsets)
    void setDecay (const VoiceParams& p, float dOff, float sOff)
    {
        if (! on || p.ampBypass) { env.setDecay (1.0f, 0.0f, false); return; }
        const int d = mod::clamp127 ((decayLock >= 0 ? decayLock : p.mod.decay) + (int) std::lround (dOff));
        const float s = mod::clamp127 ((sustainLock >= 0 ? sustainLock : p.mod.sustain) + (int) std::lround (sOff)) / 127.0f;
        env.setDecay (mod::decayTable().k[d], s * s, p.mod.decayMode == 1);
    }
    float ampLevel() const { return on ? env.getLevel() : 0.0f; }   // [mod] ENV DEST (ENV DECAY = AMP)
    void close() { if (wait > 0) on = false; else env.close(); }   // choke, retrigger ([voice] a note still waiting never sounds)

    // adds n samples (n <= kMaxBlock) into L/R
    void render (const VoiceParams& p, const BlockMods& bm, float* L, float* R, int n)
    {
        if (! on) return;
        if (p.pitchCent != seenTrackCent) followPitch (p);       // [livepitch] one int compare per block otherwise
        if (wait > 0)                                         // [voice] waiting for the old note's close
        {
            const int d = std::min (wait, n);
            wait -= d;
            if (gateLeft >= 0) gateLeft -= d;
            if (d == n) return;
            L += d; R += d; n -= d;
        }
        // [voice] PLAYBACK LOOP / REVERSE act on the sounding note (stock 1.60, emulator wave 10: LOOP OFF mid-loop =
        // plays on to the region end and stops; REVERSE flips the direction at once). START / LENGTH / LOOP START and
        // the AMP stages stay as they were at note-on (measured: docs/VOICE_LIVE.md). M.TMP ignores REVERSE.
        loop = p.loop && ! lastPass; reverse = p.reverse && ! mt;                  // [ringout] lastPass
        if (gateLeft >= 0) { if (gateLeft <= n) { env.release(); gateLeft = -1; } else gateLeft -= n; }
        float g[kMaxBlock];
        const int envN = env.render (g, n);
        // gains (volume, pan, velocity) ramped across the block
        const float vg = bm.dry ? velGain : volumeGain ((float) p.volume + bm.volume * 127.0f) * velGain;
        const float pn = bm.dry ? 0.0f : std::max (-1.0f, std::min (1.0f, ((float) p.pan + bm.pan * 128.0f) / 64.0f));
        const float tL = vg * (pn > 0.0f ? 1.0f - pn : 1.0f), tR = vg * (pn < 0.0f ? 1.0f + pn : 1.0f);
        if (firstBlock) { gL = tL; gR = tR; firstBlock = false; }
        const float dL = (tL - gL) / (float) n, dR = (tR - gR) / (float) n;

        int got;
        if (waveOn) got = renderWave (p, bm, L, R, g, envN, dL, dR);                    // [wave]
        else if (grainOn) got = renderGrain (p, bm, L, R, g, envN, dL, dR);            // [grain]
        else if (mt) got = renderMT (p, L, R, g, envN, dL, dR);
        else got = renderPlain (p, bm, L, R, g, envN, dL, dR);
        gL = tL; gR = tR;
        if (got < envN || envN < n || env.done()) on = false;
        if (waveOn && env.faded()) on = false;                    // [wave] an endless oscillator faded out by DECAY
    }

    // [grain] the cloud of this voice (waveform animation) and its region
    bool isGrain() const { return on && grainOn; }
    void grainView (grn::View& v) const { grn::fillView (gs, (int) regionStart, (int) (regionEnd - regionStart), v); }
    // [wave] the table position now (0..1 across the frames) for the thumbnail
    bool isWave() const { return on && waveOn; }
    float wavePos() const { return wst.headpos; }
    // [pbplay] the play position (file frame) the PLAYBACK / SAMPLING-EDIT playhead shows; WAVE has none (-1)
    int shownFrame() const { return on && ! waveOn ? (int) pos : -1; }

private:
    bool on = false, loop = false, reverse = false, mt = false, firstBlock = true, mtAudible = true;
    bool byHand = false, lastPass = false;                  // [ringout] a Gate note a pad / key holds; no further loop pass (finish)
    bool grainOn = false;                                   // [grain]
    bool waveOn = false;                                    // [wave]
    unsigned waveLockSet = 0;
    int waveLock[wav::NumKnobs] {};
    wav::State wst;
    unsigned grainLockSet = 0, noteCount = 0;
    int grainLock[grn::NumKnobs] {};
    grn::State gs;
    int64_t regionStart = 0, regionEnd = 0, loopPoint = 0, gateLeft = -1;
    double pos = 0, baseRate = 1, mtSpeed = 1, mtPitch = 1;
    float velGain = 1, gL = 0, gR = 0;
    int decayLock = -1, sustainLock = -1;          // [mod]
    int noteCent = 0, seenTrackCent = 0;           // [livepitch] this note's pitch (cents) / the track PITCH last seen
    bool pitchLive = false;                        // [livepitch] PITCH drives baseRate (OFF / GRAIN / WAVE; not RESMPL, M.TMP)
    // [livepitch] the track's PITCH changed under this note: like stock, the note takes the new track value as its pitch
    // (absolute: a step lock or a chromatic offset of this note is replaced, as stock's single pitch register is).
    // baseRate is rebuilt with the note-on expression, so a return to the note's first pitch gives the same rate bit for
    // bit (PITCH 0: exactly 1 x srRatio) and the unity snap (renderPlainT) brings the read back to whole samples.
    void followPitch (const VoiceParams& p)
    {
        seenTrackCent = p.pitchCent;
        if (! pitchLive || p.pitchCent == noteCent) return;
        noteCent = p.pitchCent;
        const double r = std::exp2 (noteCent / 1200.0) * p.srRatio;
        baseRate = waveOn ? r / wav::kRefCycle : r;
    }
    int wait = 0;                                  // [voice] samples before this note starts (old note closing)
    Envelope env;
    LockedTwoBand* ws = nullptr;                   // [opt] B6: borrowed from TrackVoices (M.TMP tracks only)
    pp::State ps;                                  // [pitchpath] interpolator cache, level, filters

    // [pcm] the M.TMP stretcher on this note's region: the stored low band + the high band read as sample - low
    // (or, tests, explicit float high bands)
    void startStretch (const VoiceParams& p, double from)
    {
        if (p.highL != nullptr) ws->start (p.lowL, p.lowR, p.highL, p.highR, p.hits, from, (double) regionEnd, mtSpeed, mtPitch, mtAudible);
        else
        {
            pcm::View x; x.ch[0] = p.L; x.ch[1] = p.R; x.n = (int) p.frames; x.fmt = p.fmt;
            ws->start (p.lowL, p.lowR, x, p.hits, from, (double) regionEnd, mtSpeed, mtPitch, mtAudible);
        }
    }

    // [optaudio] d += ((x * lv) * gain) * env
    static void addRead (float* d, const float* x, float lv, float gain, const float* env, int n)
    {
        int i = 0;
#if SP16_SIMD
        for (; i + 4 <= n; i += 4)
            vst1q_f32 (d + i, vaddq_f32 (vld1q_f32 (d + i), vmulq_f32 (vmulq_n_f32 (vmulq_n_f32 (vld1q_f32 (x + i), lv), gain), vld1q_f32 (env + i))));
#endif
        for (; i < n; ++i) { const float v = x[i] * lv; d[i] += v * gain * env[i]; }
    }
    int renderPlain (const VoiceParams& p, const BlockMods& bm, float* L, float* R, const float* g, int n, float dL, float dR)
    {
        switch (p.fmt)                                   // [pcm] the format once per block
        {
            case pcm::S16:  return renderPlainT<pcm::S16> (p, bm, L, R, g, n, dL, dR);
            case pcm::S24:  return renderPlainT<pcm::S24> (p, bm, L, R, g, n, dL, dR);
            case pcm::S24W: return renderPlainT<pcm::S24W> (p, bm, L, R, g, n, dL, dR);
            default:        return renderPlainT<pcm::F32> (p, bm, L, R, g, n, dL, dR);
        }
    }
    // [pitchpath] stock 1.60's varispeed read (PitchPath.h, docs/SAMPLE_PATH.md section 2): 2x halfband + Lagrange-4
    // (replaces our 4-point Hermite), x the speed-dependent level, then the tracking low-passes (r < 1) and the
    // high-pass (r < 0.5); r = |speed| without the file-rate ratio (stock plays every file as if 44.1 kHz). A whole-
    // sample position reads the sample itself (x level), so PITCH 0 stays an exact copy of the file.
    template <int F>
    inline void halfPair (const void* a, const void* b, bool mono, int j, int last, float& hl, float& hr)
    {
        const int s = j & 3;
        if (ps.tag[s] != j)
        {
            ps.tag[s] = j;
            ps.hl[s] = pp::halfPoint<F> (a, j, last);
            ps.hr[s] = mono ? ps.hl[s] : pp::halfPoint<F> (b, j, last);
        }
        hl = ps.hl[s]; hr = ps.hr[s];
    }
    template <int F>
    int renderPlainT (const VoiceParams& p, const BlockMods& bm, float* L, float* R, const float* g, int n, float dL, float dR)
    {
        const double rate = bm.pitchCent != 0.0f && p.stretch != Stretch::Resample ? baseRate * std::exp2 (bm.pitchCent / 1200.0) : baseRate;
        const void* a = p.L;
        const void* b = p.R;
        const bool mono = a == b;
        if (ps.src != a) { ps.src = a; for (auto& t : ps.tag) t = INT_MIN; }   // [pitchpath] a new sample: drop the cache
        const int last = (int) (p.frames - 1);          // int index: no 64-bit conversions per sample on 32-bit ARM
        const double lastRead = (double) std::min<int64_t> (regionEnd, p.frames - 1);   // [voice]
        ps.setSpeed ((float) std::fabs (p.srRatio > 0.0 ? rate / p.srRatio : rate));
        const float lv2 = ps.h.level2, lv1 = lv2 * 0.5f;
        const bool filt = ps.lpNext;
        const bool snap = std::fabs (rate - 1.0) <= (double) pp::kEps;
        if (! readScalar() && std::fabs (rate) <= kMaxRunRate) return renderRuns<F> (p, L, R, g, n, dL, dR, rate, last, lastRead, lv1, lv2, filt, snap);   // [optaudio]
        float l = gL, r = gR;
        int i = 0;
        for (; i < n; ++i)
        {
            // [optaudio] speed 1 from a whole sample (PITCH 0, the usual drum hit): whole-sample reads up to the region's
            // end. The same products in the same order as below, without its double arithmetic per sample
            if (! reverse && rate == 1.0 && ! filt && pos >= 0.0 && pos == (double) (int) pos)
            {
                const int k0 = (int) pos, m = (int) std::min<double> ((double) (n - i), lastRead - pos);   // reads k0 + 1 .. k0 + m <= lastRead
                if (m > 0)
                {
                    float x[kMaxBlock], y[kMaxBlock];
                    for (int j = 0; j < m; ++j) x[j] = pcm::at<F> (a, k0 + 1 + j);
                    if (! mono) for (int j = 0; j < m; ++j) y[j] = pcm::at<F> (b, k0 + 1 + j);
                    if (dL == 0.0f && dR == 0.0f)
                    {
                        addRead (L + i, x, lv1, l, g + i, m);
                        addRead (R + i, mono ? x : y, lv1, r, g + i, m);
                    }
                    else
                        for (int j = 0; j < m; ++j)
                        {
                            l += dL; r += dR;
                            const float e = g[i + j], xl = x[j] * lv1, xr = mono ? xl : y[j] * lv1;
                            L[i + j] += xl * l * e; R[i + j] += xr * r * e;
                        }
                    pos += (double) m; i += m;
                    if (i >= n) break;
                }
            }
            if (! reverse)
            {
                // [voice] stock reads AFTER advancing, START + 1 .. START + LENGTH inclusive (the file's last sample
                // at most), then the loop pass from LOOP START itself (emulator wave 10: fs/4 sample start + wrap,
                // slices 3 and 4 of 16 = 16537 / 16538 samples; ramp sample values equal)
                pos += rate;
                if (snap)
                {
                    const double w = pos >= 0.0 && pos < 2147483647.0 ? (double) (int) pos : std::floor (pos), f = pos - w;   // [optaudio] floor without the library call
                    if (f > (double) pp::kEps) pos = f > pp::kSnapFine ? pos - f * pp::kSnapRate : w;
                }
                if (pos >= lastRead + 1.0)
                {
                    if (! loop) { pos -= rate; break; }
                    pos = (double) loopPoint + (pos - lastRead - 1.0);
                    if (pos >= lastRead + 1.0) pos = (double) loopPoint;
                }
            }
            else if (pos < (double) regionStart)
            {
                // reverse loop: wrap to the mirror of the loop point (UNVERIFIED stock behaviour)
                if (! loop) break;
                pos = (double) (regionEnd - 1 - (loopPoint - regionStart));
            }
            const int k = (int) pos;
            const float f = (float) (pos - (double) k);
            float xl, xr;
            if (f == 0.0f)
            {
                const float x0 = pcm::at<F> (a, k);
                xl = x0 * lv1;                           // lv1 = 1 at r >= 1: the sample itself, bit for bit
                xr = mono ? xl : pcm::at<F> (b, k) * lv1;
            }
            else
            {
                const int k1 = k + 1 <= last ? k + 1 : last;
                float h0l, h0r, h1l, h1r, t;
                if (f < 0.5f)
                {
                    halfPair<F> (a, b, mono, k - 1, last, h0l, h0r);
                    halfPair<F> (a, b, mono, k, last, h1l, h1r);
                    t = f + f;
                    xl = pp::lagrange (h0l, 0.5f * pcm::at<F> (a, k), h1l, 0.5f * pcm::at<F> (a, k1), t) * lv2;
                    xr = mono ? xl : pp::lagrange (h0r, 0.5f * pcm::at<F> (b, k), h1r, 0.5f * pcm::at<F> (b, k1), t) * lv2;
                }
                else
                {
                    halfPair<F> (a, b, mono, k, last, h0l, h0r);
                    halfPair<F> (a, b, mono, k1, last, h1l, h1r);
                    t = (f - 0.5f) * 2.0f;
                    xl = pp::lagrange (0.5f * pcm::at<F> (a, k), h0l, 0.5f * pcm::at<F> (a, k1), h1l, t) * lv2;
                    xr = mono ? xl : pp::lagrange (0.5f * pcm::at<F> (b, k), h0r, 0.5f * pcm::at<F> (b, k1), h1r, t) * lv2;
                }
            }
            if (filt) ps.filter (xl, xr);
            l += dL; r += dR;
            const float e = g[i];
            L[i] += xl * l * e;
            R[i] += xr * r * e;
            if (reverse) pos -= rate;
        }
        ps.endBlock();
        return i;
    }

public:
    static bool& readScalar() { static bool b = false; return b; }                  // [optaudio] tests: the sample loop above
private:
    // [optaudio] renderPlainT's loop in runs: the positions first (its own double arithmetic, sample by sample), then the file
    // samples the run needs as one window of floats, every half-sample point in it (NEON, four at a time instead of 22 reads
    // and conversions a point), the interpolation four outputs at a time, the filters both channels at once. Same values, bit
    // for bit (tools/voiceread_test.cpp): each sum keeps its order.
    static constexpr double kMaxRunRate = 16.0;
    static constexpr int kRun = 64, kSpan = 448;                                    // outputs a run, file samples it may span
    template <int F>
    int renderRuns (const VoiceParams& p, float* L, float* R, const float* g, int n, float dL, float dR, double rate, int last, double lastRead,
                    float lv1, float lv2, bool filt, bool snap)
    {
        const void* a = p.L;
        const void* b = p.R;
        const bool mono = a == b;
        float l = gL, r = gR;
        int i = 0;
        bool end = false;
        while (i < n && ! end)
        {
            int32_t k[kRun]; float f[kRun];
            int m = 0, lo = 0, hi = 0;
            bool whole = true, frac = true;
            for (; m < kRun && i + m < n; ++m)
            {
                const double was = pos;
                if (! reverse)
                {
                    pos += rate;
                    if (snap)
                    {
                        const double w = pos >= 0.0 && pos < 2147483647.0 ? (double) (int) pos : std::floor (pos), q = pos - w;
                        if (q > (double) pp::kEps) pos = q > pp::kSnapFine ? pos - q * pp::kSnapRate : w;
                    }
                    if (pos >= lastRead + 1.0)
                    {
                        if (! loop) { pos -= rate; end = true; break; }
                        pos = (double) loopPoint + (pos - lastRead - 1.0);
                        if (pos >= lastRead + 1.0) pos = (double) loopPoint;
                    }
                }
                else if (pos < (double) regionStart)
                {
                    if (! loop) { end = true; break; }
                    pos = (double) (regionEnd - 1 - (loopPoint - regionStart));
                }
                const int at = (int) pos;
                if (m > 0 && (std::max (hi, at) - std::min (lo, at) > kSpan || (reverse ? at > k[m - 1] : at < k[m - 1]))) { pos = was; break; }   // a wrap / too far apart: the next run
                lo = m > 0 ? std::min (lo, at) : at; hi = m > 0 ? std::max (hi, at) : at;
                k[m] = at; f[m] = (float) (pos - (double) at);
                if (f[m] == 0.0f) frac = false; else whole = false;
                if (reverse) pos -= rate;
            }
            if (m == 0) break;
            float x[kRun], y[kRun];
            readRun<F> (a, k, f, m, lo, hi, last, lv1, lv2, whole, frac, x);
            if (! mono) readRun<F> (b, k, f, m, lo, hi, last, lv1, lv2, whole, frac, y);
            if (filt) { if (mono) std::memcpy (y, x, sizeof (float) * (size_t) m); ps.filterBlock (x, y, m); }
            const float* const yr = mono && ! filt ? x : y;
            if (dL == 0.0f && dR == 0.0f) { addRead (L + i, x, 1.0f, l, g + i, m); addRead (R + i, yr, 1.0f, r, g + i, m); }
            else
                for (int j = 0; j < m; ++j)
                {
                    l += dL; r += dR;
                    const float e = g[i + j];
                    L[i + j] += x[j] * l * e; R[i + j] += yr[j] * r * e;
                }
            i += m;
        }
        ps.endBlock();
        return i;
    }
    // one channel of a run: positions k + f, all within [lo, hi] -> out, at the level
    template <int F>
    static void readRun (const void* src, const int32_t* k, const float* f, int m, int lo, int hi, int last, float lv1, float lv2, bool whole, bool frac, float* out)
    {
        float w[kSpan + 32], h[kSpan + 8];
        if (whole)
        {
            pcm::window<F> (src, lo, hi - lo + 1, last, w);
            for (int j = 0; j < m; ++j) out[j] = w[k[j] - lo] * lv1;
            return;
        }
        const int w0 = lo - 11;                                                     // the first half point is j = lo - 1: 10 before it
        pcm::window<F> (src, w0, hi - lo + 25, last, w);                            // .. hi + 1 + 12
        pp::halfPoints (w, hi - lo + 3, h);                                         // h[j - (lo - 1)], j = lo - 1 .. hi + 1
        const float* const e = w + 11;                                              // e[k - lo] = the file sample k
        int j = 0;
#if SP16_SIMD
        for (; j + 4 <= m; j += 4)
        {
            float q[4][4];
            for (int c = 0; c < 4; ++c)
            {
                const int d = k[j + c] - lo;
                const float x0 = e[d], x1 = k[j + c] + 1 <= last ? e[d + 1] : e[last - lo];
                if (f[j + c] < 0.5f) { q[c][0] = h[d]; q[c][1] = 0.5f * x0; q[c][2] = h[d + 1]; q[c][3] = 0.5f * x1; }
                else { q[c][0] = 0.5f * x0; q[c][1] = h[d + 1]; q[c][2] = 0.5f * x1; q[c][3] = k[j + c] + 1 <= last ? h[d + 2] : h[last - lo + 1]; }
            }
            const float32x4x2_t A = vtrnq_f32 (vld1q_f32 (q[0]), vld1q_f32 (q[1])), B = vtrnq_f32 (vld1q_f32 (q[2]), vld1q_f32 (q[3]));
            const float32x4_t p0 = vcombine_f32 (vget_low_f32 (A.val[0]), vget_low_f32 (B.val[0])), p1 = vcombine_f32 (vget_low_f32 (A.val[1]), vget_low_f32 (B.val[1])),
                              p2 = vcombine_f32 (vget_high_f32 (A.val[0]), vget_high_f32 (B.val[0])), p3 = vcombine_f32 (vget_high_f32 (A.val[1]), vget_high_f32 (B.val[1]));
            const float32x4_t fr = vld1q_f32 (f + j);
            const uint32x4_t up = vcgeq_u32 (vreinterpretq_u32_f32 (fr), vdupq_n_u32 (0x3f000000u));    // f >= 0.5 (f >= 0: ordered as integers)
            const float32x4_t t = vbslq_f32 (up, vmulq_n_f32 (vsubq_f32 (fr, vdupq_n_f32 (0.5f)), 2.0f), vaddq_f32 (fr, fr));
            const float32x4_t m1 = vsubq_f32 (t, vdupq_n_f32 (1.0f)), m2 = vsubq_f32 (t, vdupq_n_f32 (2.0f)), t1 = vaddq_f32 (t, vdupq_n_f32 (1.0f));
            const float32x4_t a = vmulq_f32 (vmulq_n_f32 (vmulq_f32 (vmulq_f32 (vnegq_f32 (t), m1), m2), 1.0f / 6.0f), p0),
                              b = vmulq_f32 (vmulq_n_f32 (vmulq_f32 (vmulq_f32 (t1, m1), m2), 0.5f), p1),
                              c = vmulq_f32 (vmulq_n_f32 (vmulq_f32 (vmulq_f32 (t1, t), m2), 0.5f), p2),
                              d = vmulq_f32 (vmulq_n_f32 (vmulq_f32 (vmulq_f32 (t1, t), m1), 1.0f / 6.0f), p3);
            vst1q_f32 (out + j, vmulq_n_f32 (vaddq_f32 (vsubq_f32 (vaddq_f32 (a, b), c), d), lv2));
        }
#endif
        for (; j < m; ++j)
        {
            const int d = k[j] - lo;
            const float x0 = e[d], x1 = k[j] + 1 <= last ? e[d + 1] : e[last - lo];
            if (f[j] < 0.5f) out[j] = pp::lagrange (h[d], 0.5f * x0, h[d + 1], 0.5f * x1, f[j] + f[j]) * lv2;
            else out[j] = pp::lagrange (0.5f * x0, h[d + 1], 0.5f * x1, k[j] + 1 <= last ? h[d + 2] : h[last - lo + 1], (f[j] - 0.5f) * 2.0f) * lv2;
        }
        if (! frac) for (j = 0; j < m; ++j) if (f[j] == 0.0f) out[j] = e[k[j] - lo] * lv1;
    }
    // [grain] GRAIN: the play position only moves (OneShot end, LOOP wrap, reverse) - no sample read under the cloud -
    // and the grain engine renders the block; envelope, velocity, volume, pan as any voice.
    int renderGrain (const VoiceParams& p, const BlockMods& bm, float* L, float* R, const float* g, int n, float dL, float dR)
    {
        const double rate = bm.pitchCent != 0.0f ? baseRate * std::exp2 (bm.pitchCent / 1200.0) : baseRate;
        const double oldpos = pos;
        int got = n;
        if (! reverse)
        {
            const double last = (double) (regionEnd - 1);
            if (! loop && pos + rate * n >= last) got = std::max (0, std::min (n, (int) std::ceil ((last - pos) / rate)));
            pos += rate * got;
            if (loop) while (pos >= last) pos = (double) loopPoint + (pos - last);
        }
        else
        {
            const double first = (double) regionStart;
            if (! loop && pos - rate * n < first) got = std::max (0, std::min (n, (int) std::ceil ((pos - first) / rate)));
            pos -= rate * got;
            if (loop) while (pos < first) pos += (double) (regionEnd - 1 - loopPoint);
        }
        if (got <= 0) return 0;
        int prm[grn::NumKnobs];
        grn::effective (p.grain, grainLock, grainLockSet, bm.grainAt, bm.grain, prm);
        float tl[kMaxBlock], tr[kMaxBlock];
        grn::Io io;
        io.L = p.L; io.R = p.R; io.fmt = p.fmt;          // [pcm]
        io.start = (int) regionStart; io.end = (int) regionEnd;
        io.ratio = (float) rate; io.n = got;
        io.outL = tl; io.outR = tr;
        io.oldpos = oldpos; io.newpos = loop ? oldpos + (reverse ? -rate : rate) * got : pos;
        io.noend = loop; io.reverse = reverse;
        io.fs = (float) kRate;
        float c0, c1;
        if (! grn::render (gs, prm, io, c0, c1)) return got;           // a gap between sparse grains: silence
        const float cs = (c1 - c0) / (float) got;
        float l = gL, r = gR, c = c0;
        for (int i = 0; i < got; ++i)
        {
            l += dL; r += dR; c += cs;
            const float e = g[i] * c;
            L[i] += tl[i] * l * e;
            R[i] += tr[i] * r * e;
        }
        return got;
    }

    // [wave] WAVE: the oscillator renders the block (no sample read, no play position: LOOP / reverse do not apply);
    // envelope, velocity as any voice. No table yet (being built): silence while the envelope runs.
    int renderWave (const VoiceParams& p, const BlockMods& bm, float* L, float* R, const float* g, int n, float dL, float dR)
    {
        if (p.engine != EngineWave) return 0;                // TIME STRETCH turned away from WAVE: this note ends
        if (p.wave == nullptr || p.wave->frames <= 0) return n;
        const double rate = bm.pitchCent != 0.0f ? baseRate * std::exp2 (bm.pitchCent / 1200.0) : baseRate;
        int prm[wav::NumKnobs];
        wav::effective (p.waveKnob, waveLock, waveLockSet, bm.waveAt, bm.wave, prm);
        float tl[kMaxBlock], tr[kMaxBlock];
        wav::render (wst, *p.wave, prm, (float) std::min (0.5, rate), tl, tr, n, (float) kRate);
        float l = gL, r = gR;
        for (int i = 0; i < n; ++i) { l += dL; r += dR; L[i] += tl[i] * l * g[i]; R[i] += tr[i] * r * g[i]; }
        return n;
    }

    int renderMT (const VoiceParams& p, float* L, float* R, const float* g, int n, float dL, float dR)
    {
        if (mtAudible)
        {
            float tl[kMaxBlock], tr[kMaxBlock];
            std::fill (tl, tl + n, 0.0f); std::fill (tr, tr + n, 0.0f);
            ws->render (tl, tr, n, 1.0f, 1.0f);
            float l = gL, r = gR;
            for (int i = 0; i < n; ++i) { l += dL; r += dR; L[i] += tl[i] * l * g[i]; R[i] += tr[i] * r * g[i]; }
        }
        else ws->skip (n);                        // [opt] adds exactly 0 x ... = nothing: keep the timing only
        pos += mtSpeed * n;                      // [pbplay] nominal position for the playhead only (the stretcher reads its own)
        if (pos >= (double) (regionEnd - 1)) pos = loop ? (double) loopPoint : (double) (regionEnd - 1);
        if (ws->isFinished())
        {
            if (! loop) return 0;                // the stretcher's tail is out: the voice ends after this block
            pos = (double) loopPoint;                                                    // [pbplay]
            // M.TMP + LOOP: restart the stretch at the loop point (UNVERIFIED vs stock; reverse is ignored in M.TMP)
            startStretch (p, (double) loopPoint);
        }
        return n;
    }
};

// ---- lock-free hand-off of one VoiceParams from the UI thread to the audio thread (seqlock, single writer) --------
class ParamMailbox
{
public:
    std::atomic<bool>* any = nullptr;                              // [optaudio] TrackVoices::mailAny: raised after a post
    void post (const VoiceParams& p)                               // UI thread
    {
        seq.fetch_add (1, std::memory_order_acq_rel);
        std::memcpy (static_cast<void*> (&box), &p, sizeof p);
        seq.fetch_add (1, std::memory_order_release);
        dirty.store (true, std::memory_order_release);
        if (any != nullptr) any->store (true, std::memory_order_release);
    }
    bool take (VoiceParams& out)                                   // audio thread; false = nothing new / try later
    {
        if (! dirty.load (std::memory_order_acquire)) return false;
        const uint32_t s1 = seq.load (std::memory_order_acquire);
        if (s1 & 1u) return false;
        dirty.store (false, std::memory_order_relaxed);
        VoiceParams tmp;
        std::memcpy (static_cast<void*> (&tmp), &box, sizeof tmp);
        std::atomic_thread_fence (std::memory_order_acquire);
        if (seq.load (std::memory_order_relaxed) != s1) { dirty.store (true, std::memory_order_relaxed); return false; }
        out = tmp;
        return true;
    }
private:
    std::atomic<uint32_t> seq { 0 };
    std::atomic<bool> dirty { false };
    VoiceParams box;
};

// ---- the 16 tracks: two voice slots each (the new note + the old one fading out), LFOs, choke ---------------------
class TrackVoices
{
public:
    VoiceParams params[16];
    ParamMailbox mail[16];

    // [opt] B6 M.TMP stretchers (~130 KB each): two per track (its two voice slots), allocated on the UI / loader thread
    // the first time the track is M.TMP - call before posting its params - and kept until TrackVoices goes (a voice may
    // still hold one). A track that was never M.TMP costs nothing; 16 M.TMP tracks = the old fixed 32.
    void ensureStretch (int t)
    {
        if (t < 0 || t >= 16) return;
        for (auto& s : stretch[t])
            if (s.load (std::memory_order_relaxed) == nullptr) s.store (new LockedTwoBand(), std::memory_order_release);
    }
    int stretchers() const { int c = 0; for (auto& tr : stretch) for (auto& s : tr) c += s.load() != nullptr; return c; }
    TrackVoices() { for (auto& m : mail) m.any = &mailAny; }
    TrackVoices (const TrackVoices&) = delete;
    TrackVoices& operator= (const TrackVoices&) = delete;
    ~TrackVoices() { for (auto& tr : stretch) for (auto& s : tr) delete s.load(); }

    mod::Bus bus;                                                  // [mod] DEST 2 / ENV DEST / aftertouch / PROB-MUTE
    uint32_t chokeQuiet = 0;                                       // [stockgaps] tracks muted / soloed out (audio thread; Engine::noteOn)
    fx::ModInput* fxMod = nullptr;                                 // [mod] MERGE: the Engine's fx::Host (fxMod())
    int freshStart = kCloseSamples;                                // [r3fix] a note from silence starts this late (tests: 0)
    void takeParams()
    {
        if (guardOff.load (std::memory_order_relaxed) != 0) guard &= ~guardOff.exchange (0, std::memory_order_acq_rel);    // [scenecut]
        // [optaudio] the 16 mailboxes only after a post (a take that met one half written: its post raises the flag again)
        if (mailAny.load (std::memory_order_relaxed) && mailAny.exchange (false, std::memory_order_acquire))
        for (int t = 0; t < 16; ++t)
        {
            if (! (guard >> t & 1u)) { if (mail[t].take (params[t])) calmT &= ~(1u << t); continue; }
            VoiceParams v;                                         // [scenecut] a track the scene hand-over gave new
            if (mail[t].take (v) && v.L == guardL[t]) { params[t] = v; calmT &= ~(1u << t); }   // settings: an old scene's snapshot, posted before
        }                                                          // the UI saw the change, is dropped (its sample)
        bus.beginBlock();
    }
    // [scenecut] audio: track t now plays the sample at L (Engine::applyHandover); UI: guardOff = the tracks whose
    // new scene the UI has posted (ProjectService::takeScene), from then on its snapshots apply again
    void guardTrack (int t, const void* L) { guard |= 1u << t; guardL[t] = L; calmT &= ~(1u << t); }
    std::atomic<uint32_t> guardOff { 0 };
    std::atomic<bool> mailAny { true };                            // [optaudio]
    void closeTrack (int t) { v[t][0].close(); v[t][1].close(); }   // [scenecut] the short choke fade
    uint32_t guard = 0;                                            // [scenecut] audio thread
    const void* guardL[16] {};
    void stopAll() { for (auto& tv : v) for (auto& x : tv) x.stop(); }
    void resetLfos() { for (int t = 0; t < 16; ++t) lfo[t].reset (params[t]); }

    // [voice] voice-start API (audio thread). The sequencer calls noteOn for each step that plays, with its per-step
    // values in StepOverrides; pads come through Engine::triggerPad. tempo = current BPM.
    void noteOn (int t, const StepOverrides* o, double tempo)
    {
        const auto& p = params[t];
        if (! p.used) return;
        calmT &= ~(1u << t);                                       // [optaudio]
        int after = 0;                                             // [voice] the new note waits for these closes
        // [stockgaps] stock 1.40+ (addendum 5.4; 1.60 emulator 2026-12-01: a muted track's hit starts its voice, silent,
        // heard when unmuted, and the group keeps playing): a silent track (MUTE, or SOLO elsewhere: UNVERIFIED on stock)
        // does not choke its group
        if (p.choke >= 0 && ! (chokeQuiet >> t & 1u))             // choke group: silence the others in the group
            for (int u = 0; u < 16; ++u)
                if (u != t && params[u].choke == p.choke)
                    for (auto& x : v[u]) { x.close(); after = std::max (after, x.closing()); }
        auto& old = v[t][cur[t]];
        if (old.active()) { old.close(); after = std::max (after, old.closing()); }   // retrigger: stock CloseSample
        cur[t] ^= 1;
        auto& nv = v[t][cur[t]];
        nv.stop();                                                 // a slot still fading from two hits ago: cut
        // LFO SPEED / DEPTH step locks: held for the track until a hit without them (stock holdParameters)
        lfoSpeedLock[t] = (o != nullptr) ? o->lfoSpeed : -1;
        lfoDepthLock[t] = (o != nullptr) ? o->lfoDepth : INT_MIN;
        hitVol[t] = (o != nullptr) ? o->volume : -1;               // [fxstock2] VOLUME / PAN / SEND locks of this hit
        hitPan[t] = (o != nullptr) ? o->pan : INT_MIN;
        hitSend[t] = (o != nullptr) ? o->send : -1;
        hitPitch[t] = o != nullptr && o->pitchCent != INT_MIN;     // [motionrec] an absolute pitch on this note
        lfo[t].noteOn (p);
        NoteMods m;
        bus.noteSources (t, o != nullptr ? o->velocity : -1);      // [modmatrix] VELOCITY / RANDOM sources of this note
        const auto in = busIn (t);                                 // [mod] DEST 1 + DEST 2 + ENV DEST + aftertouch
        const mod::Targets nt = bus.noteStart (t, in);
        m.start = nt.start; m.length = nt.length; m.loopStart = nt.loopStart; m.velocity = nt.velocity;
        m.attack = nt.attack; m.hold = nt.hold; m.release = nt.release;
        nv.start (p, o, m, tempo, stretch[t][cur[t]].load (std::memory_order_acquire));
        nv.setPitchHistory (pitchHist[t]);                         // [pitchpath]
        // [r3fix] stock (hardware A/B round 3, 110 onsets): a note from silence also starts 44 samples late, as if its
        // 44-sample close stage always runs first (INFERRED); retriggers already wait for the old note's close
        nv.startAfter (std::max (after, freshStart));
    }
    void finishTrack (int t) { v[t][0].finish(); v[t][1].finish(); }   // [ringout] muted: endless notes get an end
    void cutTrack (int t) { v[t][0].close(); v[t][1].close(); }   // [pads audit] SHIFT + pad: the track's sound stops
    void noteOff (int t)                                           // Gate tracks only
    {
        if (params[t].gate) v[t][cur[t]].release();
    }

    // mixes all voices for n samples (n <= kMaxBlock), LFOs advanced once per call
    void render (float* L, float* R, int n, double samplesPerStep)
    {
        for (int t = 0; t < 16; ++t) renderTrack (t, L, R, n, samplesPerStep);
    }
    // [merge] one track's voices added into L/R (n <= kMaxBlock), its LFO advanced, volume / pan applied: both stages
    // below (the tests measure this; the engine runs its inserts between the two).
    void renderTrack (int t, float* L, float* R, int n, double samplesPerStep)
    {
        float a[kMaxBlock], b[kMaxBlock];
        std::fill (a, a + n, 0.0f); std::fill (b, b + n, 0.0f);
        if (! renderTrackDry (t, a, b, n, samplesPerStep)) { resetTrackGain (t, n); return; }
        applyTrackGain (t, a, b, n);
        for (int i = 0; i < n; ++i) { L[i] += a[i]; R[i] += b[i]; }
    }
    // pan unit; the send tap sits after volume): the voices at unity volume / centre (velocity, envelope, GRAIN spread
    // stay in the voice), added into L/R. Returns false when no voice played (only the bus and the LFO advanced).
    bool renderTrackDry (int t, float* L, float* R, int n, double samplesPerStep)
    {
        const auto& p = params[t];
        const auto& lp = lfoParams (t);
        // [mod] the bus runs every block, voice or not (PROB / MUTE latches, ENV DECAY, aftertouch glide, FX frame)
        const mod::Targets bt = bus.block (t, busIn (t), n);
        bus.applyFx (t, fxMod);                                    // [mod] FX params -> the FX host
        trackVol[t] = bt.volume; trackPan[t] = bt.pan;             // [merge] for applyTrackGain (also over FX tails)
        if (! v[t][0].active() && ! v[t][1].active())
        {
            shownPos[t].store (-1, std::memory_order_relaxed);                      // [pbplay]
            lfo[t].advance (lp, n, samplesPerStep);
            if (t == grainWatch.load (std::memory_order_relaxed)) publishGrain (t);  // [grain] (shows "stopped")
            quietDone[t] = true;                                                     // [optaudio] see settle()
            return false;
        }
        quietDone[t] = false;                                      // [optaudio]
        BlockMods bm;
        bm.pitchCent = bt.pitchCent; bm.volume = bt.volume; bm.pan = bt.pan; bm.dry = true;
        bus.grainMods (t, bm.grain, bm.grainAt);                   // [merge] LFO / ENV / aftertouch -> GRAIN knobs
        bus.waveMods (t, bm.wave, bm.waveAt);                      // [wave] ... -> WAVE knobs
        v[t][0].setDecay (p, bt.decay, bt.sustain);
        v[t][1].setDecay (p, bt.decay, bt.sustain);
        v[t][0].render (p, bm, L, R, n);
        v[t][1].render (p, bm, L, R, n);
        if (v[t][cur[t]].active()) pitchHist[t] = v[t][cur[t]].pitchHistory();   // [pitchpath] the newest note
        lfo[t].advance (lp, n, samplesPerStep);
        if (t == grainWatch.load (std::memory_order_relaxed)) publishGrain (t);              // [grain]
        shownPos[t].store (v[t][cur[t]].shownFrame(), std::memory_order_relaxed);           // [pbplay] the newest voice
        return true;
    }
    // [merge] the track's VOLUME (Wave 1 measured curve, volumeGain) and PAN (same balance law as before) on its
    // post-insert signal, ramped across the block; LFO / ENV / AT VOLUME and PAN of this block (renderTrackDry).
    // [mixout] preL / preR (optional): stock's send tap = the PANNED signal BEFORE the volume (emulator, stock 1.60:
    // a track's VOLUME 100 -> 50 left its send echo unchanged, PAN L64 removed the echo's right side)
    // [mixout] post = FX SEND POST (ours, 1.61-1.63): the tap also takes the VOLUME gain (follows the fader); the
    // PRE <-> POST change is ramped over ~5 ms
    void applyTrackGain (int t, float* L, float* R, int n, float* preL = nullptr, float* preR = nullptr, bool post = false)
    {
        float vg, pL, pR;
        gainTargets (t, vg, pL, pR);
        // starting at the sample the change happens (the block is split at the step), so a step lock's change straddles
        // the new note (which waits ~44 samples for the old one's close fade). Emulator 1.60: VOLUME 50 / PAN L64 locks.
        // [rlevel] stock's units run while the track is silent and keep their value: a lock on the first hit after
        // silence still ramps from the level reached (emulator 1.60, short one-shot: VOLUME 50 / PAN R64 locks)
        if (! gainOn[t]) { gVol[t].snap (vg); gPanL[t].snap (pL); gPanR[t].snap (pR); gainOn[t] = true; }   // first use only
        if (postIdle[t]) { postMix[t] = post ? 1.0f : 0.0f; postIdle[t] = false; }      // [mixout] idle track: no POST ramp
        auto& gv = gVol[t]; auto& ga = gPanL[t]; auto& gb = gPanR[t];
        gv.set (vg); ga.set (pL); gb.set (pR);
        if (preL != nullptr)                                                                // [mixout]
        {
            float m = postMix[t];
            const float mt = post ? 1.0f : 0.0f;
            if (gv.left == 0 && ga.left == 0 && gb.left == 0 && m == mt)                        // [optaudio] settled: constants
            {
                const float pa = ga.cur, pb = gb.cur, v = gv.cur, s = 1.0f - m + m * v;
                simd::scaleTo (preL, L, pa, n); simd::scale (preL, s, n); simd::scaleTo (preR, R, pb, n); simd::scale (preR, s, n);
                simd::scale (L, pa * v, n); simd::scale (R, pb * v, n);
                return;
            }
            for (int i = 0; i < n; ++i)
            {
                const float pa = ga.next(), pb = gb.next(), v = gv.next();
                if (m != mt) m = mt > m ? std::min (mt, m + 1.0f / 220.0f) : std::max (mt, m - 1.0f / 220.0f);
                const float s = 1.0f - m + m * v;
                preL[i] = L[i] * pa * s; preR[i] = R[i] * pb * s;
                L[i] *= pa * v; R[i] *= pb * v;
            }
            postMix[t] = m;
            return;
        }
        postMix[t] = post ? 1.0f : 0.0f;
        if (gv.left == 0 && ga.left == 0 && gb.left == 0)                                  // [rlevel] settled: constant
        {
            const float l = ga.cur * gv.cur, r = gb.cur * gv.cur;
            simd::scale (L, l, n); simd::scale (R, r, n);
            return;
        }
        for (int i = 0; i < n; ++i) { const float pa = ga.next(), pb = gb.next(), v = gv.next(); L[i] *= pa * v; R[i] *= pb * v; }
    }
    // from the current value; each sample uses the value BEFORE the step; the last step lands exactly on the target.
    struct GainRamp
    {
        static constexpr int kLen = 100;
        float cur = 1.0f, target = 1.0f, step = 0.0f;
        int left = 0;
        void snap (float v) { cur = target = v; step = 0.0f; left = 0; }
        void set (float v) { if (v == target) return; target = v; step = (v - cur) / (float) kLen; left = kLen; }
        float next() { const float v = cur; if (left > 0) { if (--left == 0) cur = target; else cur += step; } return v; }
        void skip (int n) { if (left <= 0) return; if (n >= left) { left = 0; cur = target; } else { left -= n; cur += step * (float) n; } }
    };
    // [rlevel] a coming hit without a VOLUME / PAN lock: the track's own value from now (the engine calls this at the
    // start of the block that holds the step, as stock); noteOn sets the same again. Only for a hit that surely plays
    // (probPct = the step's PROBABILITY; with LFO PROB / MUTE it may not): else the restore waits for its noteOn
    void restoreUnlocked (int t, bool volLocked, bool panLocked, int probPct = 100)
    {
        if (! bus.surelyFires (t, probPct)) return;
        if (! volLocked) hitVol[t] = -1;
        if (! panLocked) hitPan[t] = INT_MIN;
        calmT &= ~(1u << t);                                       // [optaudio]
    }
    // [locks] a LATCH VOLUME / PAN lock: a hit without its own lock keeps the latched value (INT_MIN / -1 = leave)
    void latchHit (int t, int vol, int pan) { if (vol >= 0) hitVol[t & 15] = vol; if (pan != INT_MIN) hitPan[t & 15] = pan; calmT &= ~(1u << (t & 15)); }
    // [homemix] a PLUGIN / INSTRUMENT track (no voice, so no noteOn sets these): its step's SEND lock (-1 none), and whether
    // any of the three is still held (let go when the sequencer stops, and by a note played by hand)
    void hitSendLock (int t, int send) { hitSend[t & 15] = send; }
    bool mixLocked (int t) const { t &= 15; return hitVol[t] >= 0 || hitPan[t] != INT_MIN || hitSend[t] >= 0; }
    void mixUnlock (int t) { t &= 15; hitVol[t] = -1; hitPan[t] = INT_MIN; hitSend[t] = -1; calmT &= ~(1u << t); }
    // [rlevel] idle track (no voice, no FX tail): its volume / pan ramps still advance by n samples, as stock's units
    void resetTrackGain (int t, int n)
    {
        postIdle[t] = true;
        if (! gainOn[t]) return;
        float vg, pL, pR;
        gainTargets (t, vg, pL, pR);
        gVol[t].set (vg); gPanL[t].set (pL); gPanR[t].set (pR);
        gVol[t].skip (n); gPanL[t].skip (n); gPanR[t].skip (n);
    }
    // [optaudio] CALM tracks: a track with no voice and no FX running, whose modulation goes nowhere that outlives a
    // block, does not need its whole block: only its LFO moves on (the engine calls calmAdvance on the audio thread and
    // hands nothing to the pool). settle() decides it after a full idle block (renderTrackDry + resetTrackGain): the
    // volume / pan ramps have landed, ENV DECAY's envelope is over, and no LFO / ENV / MOD row points at VOLUME, PAN,
    // SEND, PROBABILITY / MUTE, a MIDI CC or an INSTRUMENT parameter. FX, PITCH, GRAIN, WAVE, note-start targets are set
    // afresh by the first full block. New params, a hit, a lock restore end it (calmT); what moves by itself
    // (pressure, touch strip, motion lanes, a watched LFO / GRAIN display) is asked every block. Audio thread only, never
    // while the tracks render.
    bool calm (int t) const
    {
        return (calmT >> t & 1u) != 0 && bus.still (t, params[t].mod) && t != lfoWatch.load (std::memory_order_relaxed) && t != grainWatch.load (std::memory_order_relaxed);
    }
    void calmAdvance (int t, int n, double samplesPerStep) { lfo[t].advance (lfoParams (t), n, samplesPerStep); }
    // [optaudio] calm (t) for all 16; and their LFOs' next step, as long as (n, samplesPerStep) are those of the last calmAdvance
    bool calmAll() const { return (calmT & 0xffffu) == 0xffffu && lfoWatch.load (std::memory_order_relaxed) < 0 && grainWatch.load (std::memory_order_relaxed) < 0 && bus.stillAll(); }
    void calmAgain (int t) { lfo[t].again(); }
    void settle (int t)
    {
        if (! quietDone[t]) return;
        quietDone[t] = false;
        const auto& p = params[t];
        if (gainOn[t] && (gVol[t].left != 0 || gPanL[t].left != 0 || gPanR[t].left != 0)) return;
        if (lfoSpeedLock[t] >= 0 || lfoDepthLock[t] != INT_MIN) return;       // (held LFO locks: the plain way)
        if (! bus.settled (t, p.mod) || ! mod::Bus::passing (p.lfoDest) || ! mod::Bus::passing (p.mod.dest2) || ! mod::Bus::passing (p.mod.envDest)) return;
        for (const auto& r : p.mod.mx.r) if (! mod::Bus::passing (r.dest)) return;
        calmT |= 1u << t;
    }
    // [merge] the track's VOLUME (with its lock / LFO / ENV / AT) and PAN gains
    void gainTargets (int t, float& vg, float& pL, float& pR) const
    {
        const auto& p = params[t];
        const int vol = hitVol[t] >= 0 ? hitVol[t] : p.volume, pan = hitPan[t] != INT_MIN ? hitPan[t] : p.pan;   // [fxstock2] locks
        vg = volumeGain ((float) vol + trackVol[t] * 127.0f);
        const float pn = std::max (-1.0f, std::min (1.0f, ((float) pan + trackPan[t] * 128.0f) / 64.0f));
        pL = pn > 0.0f ? 1.0f - pn : 1.0f; pR = pn < 0.0f ? 1.0f + pn : 1.0f;
    }
    // [grain] waveform animation: the UI names the track it shows (-1 none); its cloud is published once per block
    void watchGrain (int t) { grainWatch.store (t, std::memory_order_relaxed); }
    // [fxanim] the TRACK MENU LFO tile's live trace: the watched track's LFO output (-1..1) of the newest block, -1 = none
    void watchLfo (int t) { lfoWatch.store (t, std::memory_order_relaxed); }
    int lfoWatched() const { return lfoWatch.load (std::memory_order_relaxed); }   // [lfoanim]
    // trigger (0xf), and with TRIGGER ON = FULL & HALF on a HALF one (0xb) too. FREE never. A PARAM step (8) never.
    // Sample voices also restart it in noteOn (their FULL hits); MIDI / AS-1 / PLUGIN / NOTES TO tracks come here from
    // the engine (steps, retrigs, live notes). 0 = our own writers' steps = FULL. Audio thread.
    // UNVERIFIED: stock restarts 0x2c (44) frames after the trigger (+0x84 = offset + 0x2c); ours at the trigger. Stock's
    void lfoTrigger (int t, int32_t flags)
    {
        const auto& p = params[t & 15];
        const int32_t f = flags == 0 ? 0xf : flags;
        if (! p.lfoRetrigger || ! (f & 2)) return;
        if (f == 0xf || (p.lfoTrigHalf && f == 0xb)) lfo[t & 15].reset (p);
    }
    float lfoShownValue() const { return lfoShown.load (std::memory_order_relaxed); }
    float lfoShownPhase() const { return lfoShownPh.load (std::memory_order_relaxed); }      // [lfoanim]
    bool readGrain (grn::View& out) const { return grainBox.read (out); }
    bool readWave (wav::View& out) const { return waveBox.read (out); }   // [wave] the watched track's table position
    bool trackActive (int t) const { return v[t][0].active() || v[t][1].active(); }
    // after the last block, -1 = not playing. Any thread (one relaxed atomic per track, written once per block).
    int playPosition (int t) const { return shownPos[t].load (std::memory_order_relaxed); }
    // [fxstock2] the SEND AMOUNT the track's last hit carries (its step lock, else -1 = the track's): [mixout] the
    // engine's send tap uses it (mix/MixBus.h sendOf).
    int hitSendAmount (int t) const { return hitSend[t]; }
    void stopTrack (int t) { v[t][0].stop(); v[t][1].stop(); }                        // [merge] hold / MIDI all-off

    int activeVoices() const { int c = 0; for (auto& tv : v) for (auto& x : tv) c += x.active(); return c; }

private:
    Voice v[16][2];
    pp::History pitchHist[16];                                    // [pitchpath] stock: per-track speed level history
    std::atomic<LockedTwoBand*> stretch[16][2] {};               // [opt] B6 (ensureStretch)
    int cur[16] {};
    std::atomic<int> grainWatch { -1 };                           // [grain]
    std::atomic<bool> grainBusy { false };                        // [multicore] one publisher at a time (watch moved mid-block)
    std::atomic<int> lfoWatch { -1 };                             // [fxanim]
    std::atomic<float> lfoShown { 0.0f };                         // [fxanim]
    std::atomic<float> lfoShownPh { -1.0f };                      // [lfoanim] the watched track's LFO phase (0..1)
    std::atomic<int> shownPos[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // [pbplay]
    float trackVol[16] {}, trackPan[16] {}, postMix[16] {};       // [mixout] POST send   // [merge] post-insert volume / pan
    GainRamp gVol[16], gPanL[16], gPanR[16];                       // [rlevel] stock 100-sample volume / pan ramps
    int hitVol[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // [fxstock2] step locks of the last hit
    int hitPan[16] { INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN };
    int hitSend[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    bool hitPitch[16] {};                                         // [motionrec] the last hit had its own pitch (lock / SCALE pad)
    uint32_t calmT = 0;                                           // [optaudio] bit t: see calm()
    bool quietDone[16] {};                                        // [optaudio] this block ran the idle path (any core)
    bool gainOn[16] {}, postIdle[16] {};                         // [rlevel] postIdle: snap the POST mix on the next sound
    grn::ViewBox grainBox;
    grn::View grainTmp;
    uint32_t grainBlocks = 0;
    wav::ViewBox waveBox;                                         // [wave]
    void publishGrain (int t)
    {
        if (grainBusy.exchange (true, std::memory_order_acquire)) return;   // [multicore] another core is publishing
        publishGrainNow (t);
        grainBusy.store (false, std::memory_order_release);
    }
    void publishGrainNow (int t)
    {
        if (params[t].engine == EngineWave)                       // [wave] the watched track is WAVE: its position
        {
            const Voice& x = v[t][cur[t]];
            wav::View w;
            w.active = x.isWave() ? 1 : 0; w.block = ++grainBlocks;
            w.frames = params[t].wave != nullptr ? params[t].wave->frames : 0;
            w.pos = w.active ? x.wavePos() : 0.0f;
            waveBox.post (w);
            return;
        }
        const Voice& x = v[t][cur[t]];
        grainTmp.active = x.isGrain() ? 1 : 0;
        grainTmp.block = ++grainBlocks;
        if (grainTmp.active) x.grainView (grainTmp);
        else grainTmp.ng = 0;
        grainBox.post (grainTmp);
    }
    Lfo lfo[16];
    int lfoSpeedLock[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    int lfoDepthLock[16] { INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN,
                           INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN };
    VoiceParams lfoTmp[16];                                       // [multicore] per track: tracks render on several cores
    // [mod] the bus inputs of track t now: LFO wave x DEPTH (DEST 1, with its held step lock) and x DEPTH 2 (DEST 2),
    // the newest voice's amp level, the track's own pitch / volume / pan (aftertouch absolute targets)
    mod::Bus::In busIn (int t)
    {
        const auto& p = params[t];
        const auto& lp = lfoParams (t);
        mod::Bus::In in;
        in.m = &p.mod;
        const float w = lfo[t].wave (lp);
        in.wave = w;
        if (t == lfoWatch.load (std::memory_order_relaxed))                                      // [fxanim]
        { lfoShown.store (w, std::memory_order_relaxed); lfoShownPh.store ((float) lfo[t].phaseNow(), std::memory_order_relaxed); }   // [lfoanim] + phase
        in.d1 = p.lfoDest; in.a1 = w * mod::depthAmount (lp.lfoDepth);
        in.d2 = p.mod.dest2; in.a2 = w * mod::depthAmount (p.mod.depth2);
        in.ampLevel = v[t][cur[t]].ampLevel();
        in.pitchCent = p.pitchCent; in.volume = p.volume; in.pan = p.pan;
        in.locked = (uint8_t) ((hitVol[t] >= 0 ? 1 : 0) | (hitPan[t] != INT_MIN ? 2 : 0) | (hitPitch[t] ? 4 : 0) | (hitSend[t] >= 0 ? 8 : 0));   // [motionrec]
        return in;
    }
    const VoiceParams& lfoParams (int t)                 // the track's params with held LFO step locks applied
    {
        const auto& st = bus.stripNow();                          // [striprows] USER rows LFO SPEED / DEPTH: they win while touched
        const bool sp = st.track == t && st.on && (st.lfoSpeed >= 0 || st.lfoDepth != INT_MIN);
        if (lfoSpeedLock[t] < 0 && lfoDepthLock[t] == INT_MIN && ! sp) return params[t];
        auto& lt = lfoTmp[t];                                     // [multicore]
        lt = params[t];
        if (lfoSpeedLock[t] >= 0) lt.lfoSpeed = lt.lfoSync ? lfoSpeedLock[t] >> 8 : lfoSpeedLock[t] & 0xff;   // [stockrates]
        if (lfoDepthLock[t] != INT_MIN) lt.lfoDepth = lfoDepthLock[t];
        if (sp && st.lfoSpeed >= 0) lt.lfoSpeed = lt.lfoSync ? st.lfoSpeed >> 8 : st.lfoSpeed & 0xff;
        if (sp && st.lfoDepth != INT_MIN) lt.lfoDepth = st.lfoDepth;
        return lt;
    }
};
}
