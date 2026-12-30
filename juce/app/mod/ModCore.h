// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mod] Our 1.63 modulation features, engine side (audio thread safe: plain C++, no JUCE, no allocation, no locks).
//
//   TrackMod   the per-track settings (part of vc::VoiceParams, built from the project by VoiceTree.h)
//   decay      AMP DECAY / SUSTAIN / ENV DECAY time table (1.63: OFF / AMP, 10 ms .. 10 s, -60 dB times)
//   AtTable    the project's AFTERTOUCH SETTING page (8 slots: target, BOTTOM, TOP), UI -> audio by AtMailbox
//   Targets    what all sources (LFO DEST 1 / DEST 2, ENV DEST, aftertouch) add up to on one track, per block / note
//   ExtFrame   per track, per block: the SEND / GRAIN part of Targets for the mixer send and the GRAIN engine
//              (ids = 1.63's LFO destination ids, see ModDest.h). FX parameters go to fx::ModInput (FxModInput.h).
//
// 1.63 behaviour followed (SP16_1.63_GUIDE.md 13-16, 19; ampdecay.c; atvel.c; LFO_*_SPEC/PLAN.md):
//   * DECAY: per-sample multiplier m on the stock envelope: 1 on each hit and through the attack; while the envelope
//     HOLDS (incl. HOLD INF) m = s + (m - s) * k, k = 0.001^(1 / (ms * 44.1)) (-60 dB over the DECAY time), s =
//     (SUSTAIN / 127)^2. AMP bypass: no decay.
//     DEFAULT = option C of AMP_ENV_CURVE.md (user decision 2026-11-25, TrackMod::decayMode 1): m keeps falling through
//     the release, so after the attack the level is release fade x decay curve (HOLD 0 + a DECAY shorter than RELEASE
//     = a plucky curved tail). Every track, 1.63 projects included (nothing is saved: the mode is not a project value).
//     decayMode 0 = 1.63's rule (m only falls while the envelope holds and stays put through the release), kept for
//     the tests.
//   * ENV DECAY 0 = AMP: ENV DEST follows the newest voice's amp level; 1..127: an own envelope, 1 on each hit, falling
//     -60 dB over the ENV DECAY time, per block (1.63 dc_post).
//   * Time table: ms(v) = 10 * 1000^((v - 1) / 126) for v = 1..127 (derived: matches the guide's 64 -> 316 ms,
//     83 -> 896 ms, 50 -> 147 ms, 10 ms .. 10 s). UNVERIFIED that it is 1.63's exact table (its builder is not ours to read).
#pragma once
#include "ModDest.h"
#include "ModMatrix.h"                                   // [modmatrix]
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>

namespace mod
{
struct TrackMod
{
    // LfoData (1.63 properties destination2 / depth2 / envDestination / envDepth / atDestination / atDepth /
    // ampDecay / ampSustain / envDecay)
    int dest2 = None, depth2 = 0;            // LFO DEST 2 / DEPTH 2 (-64..63)
    int envDest = None, envDepth = 0;        // ENV DEST / ENV DEPTH (-64..63)
    int decay = 0, sustain = 0;              // AMP DECAY (0 = OFF) / SUSTAIN 0..127
    int envDecay = 64;                       // ENV DECAY (0 = AMP), default 64 = 316 ms
    bool atOn = false;                       // Track Setting AT DEST OFF / ON (sample tracks)
    bool atPoly = false;                     // Track Setting AT MODE CHANNEL / POLY (MIDI tracks)
    int decayMode = 1;                       // 1 = option C (default: also in the release), 0 = 1.63 (only while holding)
    mx::Table mx;                            // [modmatrix] TRACK MENU > MOD rows (LfoData sp16appMod; sanitized on load)
};

// ---- DECAY / ENV DECAY times -----------------------------------------------------------------------------------
inline double decayMs (int v) { return v <= 0 ? 0.0 : 10.0 * std::pow (1000.0, (std::min (127, v) - 1) / 126.0); }
struct DecayTable
{
    float k[128];                            // per-sample factor (k[0] = 1: off)
    DecayTable() { k[0] = 1.0f; for (int v = 1; v < 128; ++v) k[v] = (float) std::pow (0.001, 1.0 / (decayMs (v) * 44.1)); }
};
inline const DecayTable& decayTable() { static const DecayTable t; return t; }   // first use on the UI thread (VoiceTree)
inline int clamp127 (int v) { return v < 0 ? 0 : v > 127 ? 127 : v; }

// "OFF" / "AMP" / "147ms" / "3.3s" (1.63 dc_fmt)
inline void decayText (char* out, int n, int v, bool amp)
{
    v = clamp127 (v);
    if (v == 0) { std::snprintf (out, (size_t) n, "%s", amp ? "AMP" : "OFF"); return; }
    const int ms = (int) std::lround (decayMs (v));
    if (ms < 1000) std::snprintf (out, (size_t) n, "%dms", ms);
    else { const int ds = (ms + 50) / 100; std::snprintf (out, (size_t) n, "%d.%ds", ds / 10, ds % 10); }
}

// ---- AFTERTOUCH SETTING (project page, 8 slots) -----------------------------------------------------------------
constexpr int kAtSlots = 8;
// [atfeel] rel = the slot's RELEASE in seconds (the page's AT RELEASE or the slot's own); atkTau = AT ATTACK as a time
// constant in samples (-1 = the default: 1.63's fixed 0.25 per block; 0 = INSTANT). Strip USER tables ignore both.
struct AtSlot { int dest = None; float nb = 0, nt = 1; float rel = 0.06f; };   // BOTTOM / TOP normalised over the target's range
struct AtTable { int n = 0; AtSlot s[kAtSlots]; float atkTau = -1.0f; };

// ---- [atfeel] aftertouch FEEL (UTILITY > PROJECT > AFTERTOUCH SETTING; machine-wide, separate from velocity) ----------------------
// Pad pressure = stock's shaped pad value 0..1023 (src/padsense.h: calibration + PAD THRESHOLD / SENSITIVITY / CURVE,
// which also drive velocity), then ours:
//   AT THRESHOLD   the dead zone (raw units): values at or below it = no pressure (default 16 = 1.63's anti-jitter zone)
//   AT SENSITIVITY the raw value that reaches TOP (1 = 1023, today; 10 = 200: light pressure reaches TOP)
//   AT CURVE       SOFT p' = 1 - (1 - p)^2 (more effect early), LINEAR (default), HARD p' = p^2
//   p = clamp01 ((value - THRESHOLD) / (FULL - THRESHOLD)); FULL is kept >= THRESHOLD + 64.
// The defaults give 1.63's (value - 16) / (1023 - 16) exactly (tools/mod_test.cpp checks every value bit for bit).
// Timing (ModBus.h): AT ATTACK = how fast the value follows pressure (default 1.63's 0.25 per 64-frame block ~ 5 ms);
// AT RELEASE (per project, + a per-slot override) = how slowly it lets go:
//   * lift-off (or pressure back inside the dead zone): the effect glides back to the target's own value over RELEASE
//     (linear, 1.62's rule; default 60 ms = today);
//   * pressure falling while held: the value falls no faster than full scale per (RELEASE - 60 ms) - so the default and
//     shorter releases fall at the ATTACK smoothing as today, and a 5 s RELEASE eases a lighter press down over ~5 s;
//   * with RELEASE > 60 ms a new press (also during the fade) glides in at the ATTACK rate: the weight back to full
//     and the level to the new pressure together, so nothing jumps; at 60 ms and less the 1.63 hand-over (weight back
//     to full at once; with a non-default ATTACK the level then starts from where the fade is, 0 after a finished one).
// Rises always follow ATTACK. ATTACK is a time constant (63 % of the way; ~3x to settle), RELEASE a full-scale time. MIDI out (channel / poly pressure, AtUi.h) uses the same pressure shaping, and ATTACK /
// RELEASE as (ATTACK - 5 ms) / (RELEASE - 60 ms) so the defaults send today's bytes (raw pressure, rest value at once).
namespace atfeel
{
constexpr int kSensN = 10, kThrN = 9, kAtkN = 9, kRelN = 19;
inline int fullOf (int sens) { static const int f[kSensN] = { 1023, 900, 800, 700, 600, 512, 420, 340, 270, 200 }; return f[sens < 1 ? 0 : sens > kSensN ? kSensN - 1 : sens - 1]; }
inline int thrOf (int i) { static const int t[kThrN] = { 4, 8, 16, 24, 32, 48, 64, 96, 128 }; return t[i < 0 ? 0 : i >= kThrN ? kThrN - 1 : i]; }
constexpr int kThrDefault = 2;                                  // 16
inline int atkMsOf (int i) { static const int a[kAtkN] = { 0, 5, 10, 20, 50, 100, 200, 500, 1000 }; return a[i < 0 ? 0 : i >= kAtkN ? kAtkN - 1 : i]; }
constexpr int kAtkDefault = 1;                                  // "5ms" = 1.63's 0.25 per block
inline int relMsOf (int i) { static const int r[kRelN] = { 10, 20, 30, 40, 60, 80, 100, 150, 200, 300, 500, 700, 1000, 1500, 2000, 3000, 5000, 7000, 10000 }; return r[i < 0 ? 0 : i >= kRelN ? kRelN - 1 : i]; }
constexpr int kRelDefaultMs = 60;
inline int relIndexOf (int ms) { int b = 0; for (int i = 0; i < kRelN; ++i) if (std::abs (relMsOf (i) - ms) < std::abs (relMsOf (b) - ms)) b = i; return b; }
inline float relSec (int ms) { return ms == kRelDefaultMs ? 0.06f : (float) ms / 1000.0f; }   // 0.06f = 1.63's literal
inline float atkTauOf (int i) { return i == kAtkDefault ? -1.0f : (float) atkMsOf (i) * 44.1f; }
inline void timeText (char* out, int n, int ms)
{
    if (ms < 1000) std::snprintf (out, (size_t) n, "%dms", ms);
    else if (ms % 1000 == 0) std::snprintf (out, (size_t) n, "%ds", ms / 1000);
    else std::snprintf (out, (size_t) n, "%d.%ds", ms / 1000, (ms % 1000) / 100);
}

// the shaped pad value 0..1023 -> pressure 0..1 (0 = released / inside the dead zone)
inline float shape (int value, int thr = 16, int full = 1023, int curve = 0)
{
    if (full < thr + 64) full = thr + 64;
    float p = (float) (value - thr) / (float) (full - thr);
    p = p < 0.0f ? 0.0f : (1.0f < p ? 1.0f : p);               // = juce::jlimit (0.0f, 1.0f, p)
    if (curve < 0) { const float q = 1.0f - p; p = 1.0f - q * q; }
    else if (curve > 0) p = p * p;
    return p;
}
struct Feel
{
    int sens = 1, curve = 0, thrIdx = kThrDefault, atkIdx = kAtkDefault;   // UTILITY values (curve -1 SOFT / 0 / 1 HARD)
    float pressure (int value) const { return shape (value, thrOf (thrIdx), fullOf (sens), curve); }
};

// MIDI out follower (UI thread, every panel frame, dt seconds): the 0..127 value to send. Defaults (ATTACK 5 ms,
// RELEASE 60 ms): round (p x 127) while pressed, the rest value at once otherwise (1.63 MIDIAT).
struct MidiFollow
{
    float lvl = 0, out = -1, from = 0, w = 0;                    // level 0..1, last value (-1 none), fade start / weight
    bool holding = false, moving = false;                        // moving: still easing, call again next frame
    int step (bool on, float p, int rest, float dt, int atkMs, int relMs)
    {
        const float a = (float) (atkMs - 5) / 1000.0f, r = (float) (relMs - kRelDefaultMs) / 1000.0f;
        if (on && p > 0.0f)
        {
            if (! holding) lvl = out >= 0.0f ? out / 127.0f : 0.0f;                    // a new press: from the value sent
            holding = true; w = 0.0f;
            float nl = a <= 0.0f ? p : lvl + (p - lvl) * (1.0f - std::exp (-dt / a));
            if (r > 0.0f && nl < lvl) nl = std::max (nl, lvl - dt / r);              // falls no faster than RELEASE
            if (std::fabs (nl - p) < 0.25f / 127.0f) nl = p;
            lvl = nl;
            moving = lvl != p;
            const int v = (int) std::lround (lvl * 127.0f);
            out = (float) (v < 0 ? 0 : v > 127 ? 127 : v);
            return (int) out;
        }
        if (holding && r > 0.0f && out >= 0.0f) { from = out; w = 1.0f; }            // lift-off: start the fade
        holding = false;
        if (w > 0.0f && r > 0.0f)
        {
            w = std::max (0.0f, w - dt / r);
            const float v = (float) rest + (from - (float) rest) * w;
            moving = w > 0.0f;
            out = v;
            return (int) std::lround (v);
        }
        w = 0.0f; moving = false; out = (float) rest;
        return rest;
    }
};
}

// display range of a target on the AFTERTOUCH SETTING page (BOTTOM / TOP values)
inline void atRange (int id, int& lo, int& hi)
{
    switch (kindOf (id))
    {
        case KPitch: lo = -24; hi = 24; return;                 // semitones (absolute pitch)
        case KMix: if (id == Pan) { lo = -64; hi = 63; } else { lo = 0; hi = 127; } return;
        case KNote: lo = 0; hi = 127; return;                   // AMP ENVELOPE: relative, by TOP - BOTTOM
        default: lo = 0; hi = (id == Send) ? 127 : 99; return;  // FX / GRAIN: 0..99 = the knob's range (1.63 phase 2)
    }
}

// seqlock hand-off of one POD (UI thread writes, audio thread reads)
template <typename T>
class Mailbox
{
public:
    void post (const T& v)
    {
        seq.fetch_add (1, std::memory_order_acq_rel);
        std::memcpy (static_cast<void*> (&box), &v, sizeof v);
        seq.fetch_add (1, std::memory_order_release);
        dirty.store (true, std::memory_order_release);
    }
    bool take (T& out)
    {
        if (! dirty.load (std::memory_order_acquire)) return false;
        const uint32_t s1 = seq.load (std::memory_order_acquire);
        if (s1 & 1u) return false;
        dirty.store (false, std::memory_order_relaxed);
        T tmp;
        std::memcpy (static_cast<void*> (&tmp), &box, sizeof tmp);
        std::atomic_thread_fence (std::memory_order_acquire);
        if (seq.load (std::memory_order_relaxed) != s1) { dirty.store (true, std::memory_order_relaxed); return false; }
        out = tmp;
        return true;
    }
private:
    std::atomic<uint32_t> seq { 0 };
    std::atomic<bool> dirty { false };
    T box {};
};

// ---- the SEND / GRAIN part of a track's modulation, per block (FX params go through fx::ModInput, ModBus.h) --------
// value the consumer applies = clamp01 (lerp (its base, abs, w) + add); base / abs / add are 0..1 of the parameter's
struct ExtEntry { int16_t id; float add; float abs; float w; };
struct ExtFrame
{
    static constexpr int kMax = 24;
    int n = 0;
    ExtEntry e[kMax];
    void clear() { n = 0; }
    ExtEntry* at (int id)
    {
        for (int i = 0; i < n; ++i) if (e[i].id == id) return &e[i];
        if (n >= kMax) return nullptr;
        e[n] = { (int16_t) id, 0.0f, 0.0f, 0.0f };
        return &e[n++];
    }
    float offset (int id) const { for (int i = 0; i < n; ++i) if (e[i].id == id) return e[i].add; return 0.0f; }
    const ExtEntry* find (int id) const { for (int i = 0; i < n; ++i) if (e[i].id == id) return &e[i]; return nullptr; }   // [lfosend]
};

// ---- the summed modulation of one track ------------------------------------------------------------------------------
// Scales: an amount a (-1..1 = depth +-63/64 full) moves PITCH by a * 2400 cents (1.62 AT test: +63 = x4), VOLUME /
// PAN by a of their range (1.63 test: ENV -> VOLUME -64 silences the track), START .. RELEASE by a / 2 of their
// normalised range (UNVERIFIED, Wave 1's choice for DEST 1, kept). FX / SEND /
// GRAIN by a of their range (stock FX path), DECAY / SUSTAIN by a * 127 (1.63 "DEPTH 63 = +-127"), PROBABILITY by
// a * 100 %, MUTE while a > 0.
struct Targets
{
    float start = 0, length = 0, loopStart = 0, velocity = 0, attack = 0, hold = 0, release = 0;   // normalised offsets
    float pitchCent = 0, volume = 0, pan = 0;
    float decay = 0, sustain = 0;                                                                // index offsets
    float prob = 0; bool probOn = false, mute = false;

    void add (int id, float a, ExtFrame* ext)
    {
        switch (id)
        {
            case Pitch: pitchCent += a * 2400.0f; return;
            case Start: start += a * 0.5f; return;
            case LoopStart: loopStart += a * 0.5f; return;
            case Length: length += a * 0.5f; return;
            case Velocity: velocity += a * 0.5f; return;
            case Attack: attack += a * 0.5f; return;
            case Hold: hold += a * 0.5f; return;
            case Release: release += a * 0.5f; return;
            case Volume: volume += a; return;            // full range: 1.63 "ENV -> VOLUME -64: silent" (guide 15)
            case Pan: pan += a; return;
            case Prob: prob += a; probOn = true; return;
            case Mute: mute = mute || a > 0.0f; return;
            case Decay: decay += a * 127.0f; return;
            case Sustain: sustain += a * 127.0f; return;
            default: break;
        }
        const Kind k = kindOf (id);                     // FX params go to fx::ModInput per source (ModBus.h);
        if ((id == Send || k == KGrain || k == KWave || k == KInst) && ext != nullptr) if (auto* x = ext->at (id)) x->add += a;   // SEND / GRAIN / WAVE here
    }
};
}
