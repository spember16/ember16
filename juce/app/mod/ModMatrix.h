// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [modmatrix] PROTOTYPE (not wired into the app yet): the per-track MOD MATRIX + the one global XY pad.
//
// Rules (user + design 2026-12-13, docs: EMBER16-xy mock-ups):
//   * a row = one SOURCE -> one DESTINATION x AMOUNT (-1..+1 = minus / plus the destination's FULL range), with an
//     optional VIA source that scales the amount (scale = 1 - viaDepth + viaDepth x via, via taken as 0..1);
//   * any source -> any destination of mod::destList (0) (the LFO DEST list = everything a sample track can modulate);
//     NONE and unknown ids are refused; [modmidi] of the MIDI ids only a MIDI / AS-1 track's CC page slots
//     (mod::midiSlotOf: PITCH BEND, AFTER TOUCH, CC1..CC4 PARAMETER n) are rows (they act only while the track is
//     MIDI / AS-1: mod::Bus::midiAmt -> midi::OutCore::modSlots; on another track type the row is kept, inactive);
//   * one source may sit in many rows (one -> many); many rows may share a destination: they ADD (many -> one), the
//     consumer clamps the sum to the destination's range (Targets / fx::Host / the voice, as LFO + ENV already do);
//   * note-start destinations (START, LOOP START, LENGTH, VELOCITY, ATTACK, HOLD, RELEASE) are read when a note starts
//     (like every source on them today): a moving source changes the NEXT note, not the sounding one;
//   * kRows rows per track; each row that points at an FX parameter owns FX source id fx::ModMatrix0 + row;
//   * the XY pad is ONE pad for the whole unit: X / Y (from the centre, -1..+1: ASSUMPTION, centre = neutral),
//     DIST (0 centre .. 1 edge), CIRCLE (0..1 round the centre, no jump at a full turn; fades to 0 near the centre).
//     Released, the pad glides back to the centre over RELEASE (HOLD keeps it where the finger left);
//   * no loops: no destination in destList is a modulation source's own setting (asserted by the tests).
// Plain C++, no allocation, no locks: the UI writes the pad's atomics, the audio thread advances and reads it.
#pragma once
#include "ModDest.h"
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace mod
{
namespace mx
{
enum Src : int8_t
{
    SNone = -1,
    PadX = 0, PadY, PadDist, PadCircle,                    // the global XY pad
    Lfo, Env, At, Vel, Rand,                               // this track: LFO wave, amp envelope, pressure, hit velocity,
    kSrcCount                                              //   one random value per note
};
// display names only (saved rows store the numbers): [modsize] AFTTCH (was AFTERTOUCH: 99 px in the 87 px SP-16 dock
// box; user 2026-12-20), so the Push SOURCE / VIA list draws at 24 px
inline const char* srcName (int s)
{
    static const char* n[kSrcCount] = { "X", "Y", "DIST", "CIRCLE", "LFO", "ENV", "AFTTCH", "VELOCITY", "RANDOM" };
    return s >= 0 && s < kSrcCount ? n[s] : "NONE";
}
inline bool bipolar (int s) { return s == PadX || s == PadY || s == Lfo || s == Rand; }

constexpr int kRows = 8;
struct Row { int8_t src = SNone; int16_t dest = None; float amount = 0.0f; int8_t via = SNone; float viaDepth = 1.0f; };
struct Table { Row r[kRows]; };

enum Verdict { Ok = 0, Empty, BadSource, BadDest, BadVia, BadNumber };
inline bool finite (float v) { return std::isfinite (v); }
// may this row be stored? (the picker never offers anything else; a loaded project is checked the same way)
inline Verdict check (const Row& r)
{
    if (r.src == SNone && r.dest == None) return Empty;
    if (r.src < 0 || r.src >= kSrcCount) return BadSource;
    if (r.dest == None)                                    // being set up on the page: a source, no destination yet (kept,
        return finite (r.amount) && finite (r.viaDepth) && (r.via == SNone || (r.via >= 0 && r.via < kSrcCount)) ? Ok : BadNumber;   // does nothing)
    const Kind k = kindOf (r.dest);
    if (k == KNone || (k == KMidi && midiSlotOf (r.dest) < 0)) return BadDest;   // [modmidi] MIDI CC slots allowed
    if (r.via != SNone && (r.via < 0 || r.via >= kSrcCount)) return BadVia;
    if (! finite (r.amount) || ! finite (r.viaDepth)) return BadNumber;
    return Ok;
}
// a row as the audio thread will use it: refused rows become empty, numbers clamped
inline Row sanitize (Row r)
{
    if (check (r) != Ok) return Row {};
    r.amount = r.amount < -1.0f ? -1.0f : r.amount > 1.0f ? 1.0f : r.amount;
    r.viaDepth = r.viaDepth < 0.0f ? 0.0f : r.viaDepth > 1.0f ? 1.0f : r.viaDepth;
    return r;
}

// ---- the global XY pad ------------------------------------------------------------------------------------------
struct Pad
{
    // UI thread writes (0..1, 0 = left / bottom), audio thread reads
    std::atomic<float> x { 0.5f }, y { 0.5f };
    std::atomic<bool> touch { false }, hold { false };
    std::atomic<float> releaseMs { 300.0f }, glideMs { 20.0f };
    // [push2xy] DEPTH 0..1 (Push pad pressure): scales what the rows get from the pad (X / Y / DIST / CIRCLE); 1 = as before
    std::atomic<float> depth { 1.0f };
    static constexpr float kMinGlideMs = 15.0f;          // a finger jump never steps (an instant pitch jump clicks)

    // audio thread
    float cx = 0.5f, cy = 0.5f;                            // where the pad is now (glides)
    float rx = 0.5f, ry = 0.5f, relLeft = 0.0f, relLen = 0.0f;   // release glide: from, samples left / total
    bool wasDown = false;
    float dep = 1.0f;                                      // [push2xy] DEPTH, glided as the point
    float v[4] {};                                         // X Y DIST CIRCLE of this block
    std::atomic<float> shownX { 0.5f }, shownY { 0.5f };   // where the pad is now, for the page (audio writes)

    static float clamp01 (float f) { return std::isfinite (f) ? (f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f) : 0.5f; }
    void advance (int n, double sr)
    {
        const bool down = touch.load (std::memory_order_relaxed) || hold.load (std::memory_order_relaxed);
        if (down)
        {
            const float tx = clamp01 (x.load (std::memory_order_relaxed)), ty = clamp01 (y.load (std::memory_order_relaxed));
            const float g = std::max (kMinGlideMs, glideMs.load (std::memory_order_relaxed));
            const float c = g <= 0.0f ? 1.0f : 1.0f - std::exp (-(float) n / (g * 0.001f * (float) sr));
            cx += (tx - cx) * c; cy += (ty - cy) * c;
            if (std::fabs (tx - cx) < 1.0e-4f) cx = tx;    // arrived: exact (no endless tail)
            if (std::fabs (ty - cy) < 1.0e-4f) cy = ty;
            relLeft = 0.0f;
        }
        else
        {
            if (wasDown)                                   // just let go: glide back to the centre over RELEASE
            {
                const float r = releaseMs.load (std::memory_order_relaxed);
                relLen = std::isfinite (r) && r > 0.0f ? r * 0.001f * (float) sr : 0.0f;
                relLeft = relLen; rx = cx; ry = cy;
            }
            if (relLeft > 0.0f)
            {
                relLeft = relLeft > (float) n ? relLeft - (float) n : 0.0f;
                const float f = relLeft / relLen;
                cx = 0.5f + (rx - 0.5f) * f; cy = 0.5f + (ry - 0.5f) * f;
            }
            else { cx = 0.5f; cy = 0.5f; }
        }
        wasDown = down;
        shownX.store (cx, std::memory_order_relaxed); shownY.store (cy, std::memory_order_relaxed);
        const float X = 2.0f * cx - 1.0f, Y = 2.0f * cy - 1.0f;
        const float d = std::sqrt (X * X + Y * Y);
        v[0] = X; v[1] = Y;
        v[2] = d > 1.0f ? 1.0f : d;
        // CIRCLE: 0 at the right, 1 at the left, smooth both ways round (no jump at 360); near the centre the angle is
        // noise, so it fades in over the first 15 % of DIST
        const float fade = v[2] >= 0.15f ? 1.0f : v[2] / 0.15f;
        v[3] = d > 1.0e-6f ? fade * 0.5f * (1.0f - X / d) : 0.0f;
        {   // [push2xy] DEPTH: pressure steps arrive ~10 ms apart; glide it so the amount never steps
            const float t = depth.load (std::memory_order_relaxed), g = std::max (kMinGlideMs, glideMs.load (std::memory_order_relaxed));
            dep += ((std::isfinite (t) ? std::min (1.0f, std::max (0.0f, t)) : 1.0f) - dep) * (1.0f - std::exp (-(float) n / (g * 0.001f * (float) sr)));
            if (dep < 0.9999f) for (float& s : v) s *= dep;
        }
    }
};

// ---- the saved form: LfoData property sp16appMod = 8 rows "src,dest,amount,via,viaDepth" joined by ';' (amount
// -100..100, viaDepth 0..100, src / via -1 = none). Unknown or refused rows load empty (sanitize). Plain C (no JUCE).
inline void toText (const Table& t, char* out, int cap)
{
    int n = 0; out[0] = 0;
    for (int i = 0; i < kRows && n < cap; ++i)
    {
        const Row& r = t.r[i];
        n += std::snprintf (out + n, (size_t) (cap - n), "%s%d,%d,%d,%d,%d", i ? ";" : "", (int) r.src, (int) r.dest,
                            (int) std::lround (r.amount * 100.0f), (int) r.via, (int) std::lround (r.viaDepth * 100.0f));
    }
}
inline bool emptyTable (const Table& t) { for (const auto& r : t.r) if (r.src != SNone || r.dest != None) return false; return true; }
inline Table fromText (const char* s)
{
    Table t;
    for (int i = 0; i < kRows && s != nullptr && *s; ++i)
    {
        int a = -1, d = 0, m = 0, v = -1, vd = 100;
        if (std::sscanf (s, "%d,%d,%d,%d,%d", &a, &d, &m, &v, &vd) >= 3)
        {
            Row r; r.src = (int8_t) (a < -1 || a > 127 ? -2 : a); r.dest = (int16_t) (d < 0 || d > 30000 ? 9999 : d);
            r.amount = (float) m / 100.0f; r.via = (int8_t) (v >= 0 && v < kSrcCount ? v : SNone); r.viaDepth = (float) vd / 100.0f;   // an unknown VIA: the row keeps working without it
            t.r[i] = sanitize (r);
        }
        const char* n = std::strchr (s, ';');
        s = n != nullptr ? n + 1 : nullptr;
    }
    return t;
}

// one row's amount this block (0 = nothing); src values: bipolar sources -1..1, the rest 0..1
inline float rowAmount (const Row& r, const float* s)
{
    if (r.src < 0 || r.src >= kSrcCount || r.dest == None) return 0.0f;
    float a = s[r.src] * r.amount;
    if (r.via >= 0 && r.via < kSrcCount)
    {
        float v = s[r.via];
        if (bipolar (r.via)) v = 0.5f * (v + 1.0f);        // via is a 0..1 depth
        a *= 1.0f - r.viaDepth + r.viaDepth * v;
    }
    return std::isfinite (a) ? a : 0.0f;
}
}
}
