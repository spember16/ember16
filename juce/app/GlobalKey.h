// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [globalkey] GLOBAL KEY (user 2026-12-21, backlog "GLOBAL KEY / progressions"; docs/GLOBAL_KEY.md): the project KEY
// (BPM/QUANTIZE, can follow PRO DJ LINK) drives the notes of every melodic track. It is a STAGE ON THE OUTGOING NOTES,
// after the MIDI FX chain and right before each sink (MIDI out, the plug-in, a sample voice's pitch), so any plug-in /
// MIDI FX / pad / step follows the key with no scale code of its own. The stored steps never change (stock plays the
// project as written).
//
// Keys (mkey::Key: 12 roots x major / natural minor):
//   WRITTEN IN = the key the material is written in (ProjectData sp16xGkWritten, a Camelot code; set to the KEY when
//                GLOBAL KEY is switched on). The MIDI FX run in it (their Ctx key), pads play in it (mkey no longer
//                re-roots SET SCALE while GLOBAL KEY is on).
//   PLAYING    = PATTERN key ?? SCENE key ?? the project KEY (masterKey). Scene / pattern keys are stored RELATIVE to
//                the project KEY (SceneDataN sp16xGkKey = 1 + semitones * 2 + minor, 1..24; absent = none; the patterns' keys in
//                SceneDataN sp16xGkPatKeys "k:code,..."),
//                so a KEY change (by hand or from PRO DJ LINK) moves the whole progression with it.
// Follow modes (per track TrackData sp16xGkMode 0 / 1, absent = the project's DEFAULT MODE ProjectData sp16xGkMode):
//   FIT TO SCALE (default): a note of the written scale moves to the SAME DEGREE of the playing key's scale (by the
//     shortest root move, -6..+5 semitones), so a mode change (A <-> B) works and a progression keeps each chord's
//     quality; a note outside the written scale moves by the root interval and snaps to the nearest note of the playing
//     scale (a tie goes down) - so a plug-in's / generator's random notes land in the key.
//   TRANSPOSE: every note moves by the root interval (shortest, -6..+5), nothing snaps.
//   Either way a note pushed outside 0..127 folds back by octaves.
// FOLLOW KEY per track (TrackData sp16xGkFollow 1 / 0; absent = by type: MIDI / AS-1 / PLUGIN yes unless a DRUM MAP is
// on; SAMPLE yes when its SET SCALE is not Chromatic (a pitched track), else no (drums / one-shots); THRU no).
// Per scene, like every stock track setting (TrackData lives in SceneDataN).
//
// Timing: a scene / pattern / chain / arrangement hand-over changes the key AT ITS HAND-OVER FRAME (as the scene BPM,
// [scenecut]); any other change (KEY by hand or PRO DJ LINK, a scene key edited while it plays) waits for the next bar
// line of the playing pattern (bar = 16 steps from the pattern start, the pattern start itself); stopped: at once.
// STUCK NOTES: map() is called ONLY at a note-on, at the last point before the sink; every sink stores the key it sent
// and its note-off ends exactly that (the 645d11a rule). No note-off path ever maps.
// Stock 1.60 ignores every sp16x property (the re-save sidecar keeps them, Resave.h): it plays the project as written.
#pragma once
#include <atomic>
#include <cstdint>
#include "MasterKeyCore.h"

namespace gkey
{
using Key = mkey::Key;
enum Mode : int { Fit = 0, Transpose = 1 };
inline const char* modeName (int m) { return m == Transpose ? "TRANSPOSE" : "FIT TO SCALE"; }

static const int8_t kMaj[7] = { 0, 2, 4, 5, 7, 9, 11 }, kMin[7] = { 0, 2, 3, 5, 7, 8, 10 };
inline const int8_t* steps (bool minor) { return minor ? kMin : kMaj; }
inline int mod12 (int v) { return ((v % 12) + 12) % 12; }

// a key in one byte (also the relative code): 0 = none, 1 + root * 2 + minor
inline int pack (Key k) { return k.on() ? 1 + mod12 (k.root) * 2 + (k.minor ? 1 : 0) : 0; }
inline Key unpack (int v) { return v >= 1 && v <= 24 ? Key { (v - 1) / 2, ((v - 1) & 1) != 0 } : Key {}; }
inline bool same (Key a, Key b) { return a.on() == b.on() && (! a.on() || (mod12 (a.root) == mod12 (b.root) && a.minor == b.minor)); }

// the shortest move of the root: -6..+5 semitones
inline int shortest (int from, int to) { const int d = mod12 (to - from); return d > 5 ? d - 12 : d; }
inline int fold (int k) { while (k > 127) k -= 12; while (k < 0) k += 12; return k; }
inline int degreeOf (int pcFromRoot, bool minor)
{
    const int8_t* s = steps (minor);
    for (int i = 0; i < 7; ++i) if (s[i] == pcFromRoot) return i;
    return -1;
}
inline bool inScale (int key, Key k) { return k.on() && degreeOf (mod12 (key - k.root), k.minor) >= 0; }
// the nearest note of k's scale (a tie goes down)
inline int snap (int key, Key k)
{
    if (! k.on() || inScale (key, k)) return key;
    for (int d = 1; d <= 6; ++d)
    {
        if (inScale (key - d, k)) return key - d;
        if (inScale (key + d, k)) return key + d;
    }
    return key;
}
// THE STAGE: a note written in `written` as it plays in `now` (0..127 in, 0..127 out)
inline int map (int key, Key written, Key now, int mode)
{
    if (! written.on() || ! now.on()) return key;
    const int sh = shortest (written.root, now.root);
    if (mode == Transpose) return fold (key + sh);
    const int d = degreeOf (mod12 (key - written.root), written.minor);
    const int out = d >= 0 ? key + sh + (steps (now.minor)[d] - steps (written.minor)[d]) : snap (key + sh, now);
    return fold (out);
}

// the inverse: a note heard in `now` as it is written in `written` (CAPTURE of a following generator: the steps hold
// WRITTEN IN, the stage keys them once when they play). Exact for every note map() can produce.
inline int unmap (int key, Key written, Key now, int mode)
{
    if (! written.on() || ! now.on()) return key;
    const int sh = shortest (written.root, now.root);
    if (mode == Transpose) return fold (key - sh);
    const int d = degreeOf (mod12 (key - now.root), now.minor);
    return fold (d >= 0 ? key - sh - (steps (now.minor)[d] - steps (written.minor)[d]) : key - sh);
}

// relative keys (scene / pattern): code 1..24 = 1 + semitones above the project KEY * 2 + minor; 0 = the project KEY
inline Key resolve (Key project, int code)
{
    if (! project.on() || code < 1 || code > 24) return project;
    return { mod12 (project.root + (code - 1) / 2), ((code - 1) & 1) != 0 };
}
inline int relCode (Key project, Key abs) { return project.on() && abs.on() ? 1 + mod12 (abs.root - project.root) * 2 + (abs.minor ? 1 : 0) : 0; }

// UI <-> audio hand-off (UI writes the tables, the engine publishes what plays now). Lock-free, any thread reads.
constexpr int kScenes = 64, kPatterns = 64;
struct Shared
{
    std::atomic<uint32_t> cfg { 0 };                     // bit 0 on; bits 8..15 WRITTEN IN (pack); 16..23 project KEY
    std::atomic<uint32_t> tracks[kScenes] {};            // per scene: FOLLOW mask (bits 0..15) | TRANSPOSE mask << 16
    std::atomic<uint8_t> scene[kScenes] {};              // relative codes
    std::atomic<uint8_t> pattern[kScenes][kPatterns] {};
    std::atomic<uint32_t> gen { 0 };                     // bumped by every publish
    std::atomic<uint32_t> raw { 0 };                     // [keylearn] tracks whose plug-in is moved by its own knob: their notes stay as they are
    // engine -> any thread: the key playing now (pack | on << 8) and the playing scene's masks
    std::atomic<uint32_t> now { 0 }, nowTracks { 0 };
    std::atomic<uint32_t> switches { 0 };                // key changes the engine made (tests / log)
    std::atomic<int> lastSwitchAt { -1 };                // the frame of the last one inside its block (tests)
    void setCfg (bool on, Key written, Key project)
    {
        cfg.store ((on ? 1u : 0u) | (uint32_t) pack (written) << 8 | (uint32_t) pack (project) << 16, std::memory_order_release);
        gen.fetch_add (1, std::memory_order_release);
    }
};
inline bool cfgOn (uint32_t c) { return (c & 1u) != 0; }
inline Key cfgWritten (uint32_t c) { return unpack ((int) (c >> 8 & 0xff)); }
inline Key cfgProject (uint32_t c) { return unpack ((int) (c >> 16 & 0xff)); }

// a live note mapped on a non-audio thread (UI pads, MIDI-in thru): the key the engine plays now. The caller remembers
// what it sent (MidiHub liveOut / ThruKeys / OutCore uiHeld) and its release ends that.
inline int liveMap (const Shared* s, int t, int key)
{
    if (s == nullptr || t < 0 || t > 15) return key;
    const uint32_t c = s->cfg.load (std::memory_order_acquire), n = s->now.load (std::memory_order_acquire);
    if (! cfgOn (c) || ! (n >> 8 & 1u)) return key;
    const uint32_t m = s->nowTracks.load (std::memory_order_acquire);
    if (! (m >> t & 1u) || (s->raw.load (std::memory_order_relaxed) >> t & 1u)) return key;
    return map (key, cfgWritten (c), unpack ((int) (n & 0xff)), (m >> (16 + t) & 1u) ? Transpose : Fit);
}

// The engine's side (audio thread): the key in force at a frame of this block. A switch inside the block splits it at
// switchAt: earlier frames keep the old key / masks.
struct Stage
{
    bool on = false, init = false;
    Key written, cur, prev;
    uint32_t masks = 0, prevMasks = 0, raw = 0;
    int switchAt = 0;
    // scene / pattern = the playing snapshot's; adoptAt >= 0: a hand-over in this block at that frame; barAt >= 0: the
    // first bar line in this block (playing only)
    void begin (Shared& s, int scene, int pattern, int adoptAt, bool playing, int barAt)
    {
        raw = s.raw.load (std::memory_order_relaxed);
        const uint32_t c = s.cfg.load (std::memory_order_acquire);
        on = cfgOn (c); written = cfgWritten (c);
        const int sc = scene >= 0 && scene < kScenes ? scene : 0, pt = pattern >= 0 && pattern < kPatterns ? pattern : 0;
        const int pc = s.pattern[sc][pt].load (std::memory_order_relaxed);
        const Key want = resolve (cfgProject (c), pc != 0 ? pc : s.scene[sc].load (std::memory_order_relaxed));
        const uint32_t wantMasks = s.tracks[sc].load (std::memory_order_relaxed);
        prev = cur; prevMasks = masks; switchAt = 0;
        if (! init) { init = true; cur = prev = want; masks = prevMasks = wantMasks; }
        else if (adoptAt >= 0)                                         // a hand-over: key and masks at its frame
        {
            if (! same (want, cur) || wantMasks != masks) { cur = want; masks = wantMasks; switchAt = adoptAt; note (s); }
        }
        else
        {
            masks = wantMasks;                                         // FOLLOW / MODE edits: at once (offs are exact anyway)
            prevMasks = wantMasks;
            if (! same (want, cur) && (! playing || barAt >= 0)) { cur = want; switchAt = playing ? barAt : 0; note (s); }
        }
        s.now.store ((uint32_t) pack (cur) | (on && cur.on() && written.on() ? 1u << 8 : 0u), std::memory_order_release);
        s.nowTracks.store (masks, std::memory_order_release);
    }
    void note (Shared& s) { s.switches.fetch_add (1, std::memory_order_relaxed); s.lastSwitchAt.store (switchAt, std::memory_order_relaxed); }
    bool follows (int t, int off) const { return on && t >= 0 && t < 16 && (((off < switchAt ? prevMasks : masks) >> t) & 1u) != 0; }
    Key keyAt (int off) const { return off < switchAt ? prev : cur; }
    int modeOf (int t, int off) const { return ((((off < switchAt ? prevMasks : masks) >> (16 + (t & 15))) & 1u) != 0) ? Transpose : Fit; }
    bool switched() const { return switchAt > 0 && (! same (prev, cur) || prevMasks != masks); }
    // the note to send for `key` on track t at frame `off` (identity when off / not following)
    int note (int t, int key, int off) const
    {
        if (! follows (t, off) || (raw >> t & 1u)) return key;
        const uint32_t m = off < switchAt ? prevMasks : masks;
        return map (key, written, keyAt (off), (m >> (16 + t) & 1u) ? Transpose : Fit);
    }
};
} // namespace gkey
