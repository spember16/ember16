// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pads] Plain C++ (no JUCE) logic of the pad modes and the 1.63 sequencer extras, shared by the app (UI + audio
// thread) and the Mac tests (tools/pads_test.cpp). Every rule cites where it comes from.
//
//    strategy Trigger (+0x28) / Mute (+0x2c) / Slice (+0x30) / Scale (+0x34); the active button again = back to Trigger.
//    TRACK = the Trigger strategy with its "select" flag (+0x37c) toggled. Release does nothing (default setting).
//    selected track keeps its colour), hit flash on each trigger.
//    mutes every other track, and if that pad is already the only unmuted one, unmutes all (solo by muting).
//    pads beyond the slice count are dark, the rest in the track colour; THRU / MIDI tracks: all dark.
//    semitone = scale[k + windowOffset + 24] + key (+ track pitch); pitch range by TIME STRETCH: OFF +-24 st,
//    M.TMP +-12 st, RESMPL only the original pitch; pads out of range are dark, octaves of the root are bright.
//    button is held the tempo is bent by +-5 BPM, clamped to 60..220 BPM; released = back to the set tempo.
// Ours (1.61 / 1.63, feat_probability.py via the lead): step probability / trig conditions in StepData word 25
// (id 0x16): 0 none, 1..7 = 10/25/33/50/66/75/90 %, 8 1ST, 9 !1S, 10..44 A:B (b 2..8, a 1..b), 45 ALWAYS ("--" set on
// a step while the track has a value). Read values > 74 = none.
#pragma once
#include <cstdlib>                                         // [midiimport] drum map text
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include "../../src/padsense.h"   // [pads audit] stock pad sensing (velocity, threshold, sensitivity, curve, calibration)

namespace pads
{
// ---- pad modes ------------------------------------------------------------------------------------------------
enum Mode { Play = 0, Track, Mute, Slice, Scale };
enum ModeButton { BtnTrack = 0, BtnMute, BtnSlice, BtnScale };

// Stock: the active button again = back to PLAY (Trigger); another = that mode.
inline Mode pressModeButton (Mode cur, ModeButton b)
{
    const Mode want = b == BtnTrack ? Track : b == BtnMute ? Mute : b == BtnSlice ? Slice : Scale;
    return cur == want ? Play : want;
}

inline uint32_t mutePad (uint32_t mutes, int pad, bool shift)
{
    const uint32_t me = 1u << pad, all = 0xffffu;
    if (! shift) return (mutes ^ me) & all;
    const uint32_t unmuted = ~mutes & all;
    if (unmuted == me) return 0;                    // already the only one playing: unmute all
    return all & ~me;
}

// ---- SCALE -----------------------------------------------------------------------------------------------------
// Stock has 22 scales (pictures p4201..p4222; identifiers in the project's ScaleSetting scaleType). [pads audit] Checked
// root, read from the running stock app): every row equals the degree sets below (tools/pads_test.cpp holds the dump).
struct ScaleDef { const char* id; int n; int deg[12]; };
constexpr ScaleDef kScales[22] = {
    { "Chromatic", 12, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 } },
    { "Ionian", 7, { 0, 2, 4, 5, 7, 9, 11 } },
    { "Dorian", 7, { 0, 2, 3, 5, 7, 9, 10 } },
    { "Phrigian", 7, { 0, 1, 3, 5, 7, 8, 10 } },
    { "Lydian", 7, { 0, 2, 4, 6, 7, 9, 11 } },
    { "Mixolydian", 7, { 0, 2, 4, 5, 7, 9, 10 } },
    { "Aeorian", 7, { 0, 2, 3, 5, 7, 8, 10 } },
    { "Locrian", 7, { 0, 1, 3, 5, 6, 8, 10 } },
    { "MajorPentatonic", 5, { 0, 2, 4, 7, 9 } },
    { "MinorPentatonic", 5, { 0, 3, 5, 7, 10 } },
    { "WholeTone", 6, { 0, 2, 4, 6, 8, 10 } },
    { "Diminish", 8, { 0, 2, 3, 5, 6, 8, 9, 11 } },
    { "CombinationDiminish", 8, { 0, 1, 3, 4, 6, 7, 9, 10 } },
    { "Altered", 7, { 0, 1, 3, 4, 6, 8, 10 } },
    { "MajotrBlues", 6, { 0, 2, 3, 4, 7, 9 } },
    { "MinorBlues", 6, { 0, 3, 5, 6, 7, 10 } },
    { "RagaBhairav", 7, { 0, 1, 4, 5, 7, 8, 11 } },
    { "RagaGamanasrama", 7, { 0, 1, 4, 6, 7, 9, 11 } },
    { "RagaTodi", 7, { 0, 1, 3, 6, 7, 8, 11 } },
    { "Hawaiian", 5, { 0, 2, 3, 7, 9 } },                    // stock table: 5 notes (not the 7-note set)
    { "Ryukyu", 5, { 0, 4, 5, 7, 11 } },
    { "JapaneseMiyakobushi", 5, { 0, 1, 5, 7, 8 } },
};
// "MajotrBlues"); our earlier spellings are still read
inline int scaleIndex (const char* id)
{
    for (int i = 0; i < 22; ++i) if (std::strcmp (kScales[i].id, id) == 0) return i;
    if (! std::strcmp (id, "Diminished")) return 11;
    if (! std::strcmp (id, "CombinationOfDiminished")) return 12;
    if (! std::strcmp (id, "MajorBlues")) return 14;
    return 0;                                                   // unknown identifier: chromatic
}
inline const char* scaleShown (int i)
{
    static const char* n[22] = { "Chromatic", "Ionian", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Aeolian",
        "Locrian", "Major Pentatonic", "Minor Pentatonic", "Whole Tone", "Diminish", "Combination Diminish", "Altered",
        "Major Blues", "Minor Blues", "Raga Bhairav", "Raga Gamanasrama", "Raga Todi", "Hawaiian", "Ryukyu",
        "Japanese Miyakobushi" };
    return n[i >= 0 && i < 22 ? i : 0];
}
// semitones from the track's own pitch for pad k (0..15)
inline int scaleSemitone (int scale, int pad, int windowOffset, int keyShift)
{
    const ScaleDef& s = kScales[scale >= 0 && scale < 22 ? scale : 0];
    const int i = pad + windowOffset;
    const int oct = i >= 0 ? i / s.n : -((-i + s.n - 1) / s.n);
    const int k = i - oct * s.n;
    return s.deg[k] + 12 * oct + keyShift;
}
// stretch: 0 OFF, 1 RESMPL, 2 M.TMP. Is this semitone playable (stock lamp + pad gate)?
inline bool scaleInRange (int stretch, int semis, int trackCents)
{
    const int c = semis * 100 + trackCents;
    if (stretch == 1) return semis == 0;
    if (stretch == 2) return c >= -1200 && c <= 1200;
    return c >= -2400 && c <= 2400;
}

// ScaleSettingMidi rootNote (map index 60); pad k = map[k + scalePosition], scalePosition 36..72 (else 60) counts scale
// steps, so 60 = pad 1 plays the root.
inline int midiScaleRaw (int scale, int pad, int scalePosition, int rootNote)
{
    const int pos = scalePosition < 36 || scalePosition > 72 ? 60 : scalePosition;
    return rootNote + scaleSemitone (scale, pad + pos - 60, 0, 0);
}
inline int midiScaleNote (int scale, int pad, int scalePosition, int rootNote)
{
    const int n = midiScaleRaw (scale, pad, scalePosition, rootNote);
    return n < 0 ? 0 : n > 127 ? 127 : n;
}
// [padoct] with the pads' OCTAVE (PadOctave.h): outside 0..127 = -1, silent (never another note). Octave 0 = stock's note
inline int midiPadNote (int scale, int pad, int scalePosition, int rootNote, int octave)
{
    if (octave == 0) return midiScaleNote (scale, pad, scalePosition, rootNote);
    const int n = midiScaleRaw (scale, pad, scalePosition, rootNote) + 12 * octave;
    return n < 0 || n > 127 ? -1 : n;
}

// ---- pad lamps (stock, measured in the emulator: docs/PADS_AUDIT.md A2) ------------------------------------------
// Colour bank for PAD/BUTTON BRIGHTNESS NORMAL, panel bytes 0..74, by TrackData colourIndex (-1 = the track index).
constexpr uint8_t kLampBright[16][3] = {
    { 69, 6, 0 }, { 74, 21, 0 }, { 74, 36, 0 }, { 74, 53, 0 }, { 74, 74, 0 }, { 67, 74, 6 }, { 40, 74, 0 }, { 22, 74, 0 },
    { 11, 74, 18 }, { 7, 43, 47 }, { 3, 23, 74 }, { 12, 9, 74 }, { 32, 0, 74 }, { 48, 0, 74 }, { 72, 0, 74 }, { 74, 8, 26 } };
constexpr uint8_t kLampNormal[16][3] = {
    { 22, 1, 0 }, { 22, 6, 0 }, { 22, 10, 0 }, { 22, 15, 0 }, { 22, 22, 0 }, { 25, 28, 0 }, { 11, 22, 0 }, { 6, 22, 0 },
    { 0, 32, 3 }, { 2, 17, 19 }, { 0, 7, 25 }, { 2, 3, 27 }, { 9, 0, 22 }, { 14, 0, 22 }, { 21, 0, 22 }, { 29, 0, 7 } };
inline uint32_t lampRgb (const uint8_t (&t)[16][3], int colour)
{
    const auto& c = t[colour & 15];
    return (uint32_t) c[0] << 16 | (uint32_t) c[1] << 8 | c[2];
}
// 74 (muted track in MUTE mode: 74 / 3 = 24, fade row 1), then one fade step per lamp frame (15 ms measured), each
// channel falling to the pad's own colour, never below it. Returns the white level, -1 when the flash is over.
constexpr double kFlashFrame = 0.015;
constexpr int kFlashRow[2][11] = { { 2, 2, 4, 4, 6, 6, 8, 8, 10, 11, 13 }, { 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 7 } };
inline int flashLevel (double age, bool mutedRow, int start = -1)   // start: 74, 24 (SLICE muted: 24 on row 0)
{
    if (age < 0) return -1;
    const int n = (int) (age / kFlashFrame);
    if (n > 11) return -1;
    int lv = start > 0 ? start : mutedRow ? 24 : 74;
    for (int k = 0; k < n; ++k) lv -= kFlashRow[mutedRow ? 1 : 0][k];
    return lv > 0 ? lv : -1;
}
inline uint32_t flashOver (uint32_t c, int lv)
{
    if (lv < 0) return c;
    const int r = std::max ((int) (c >> 16 & 255), lv), g = std::max ((int) (c >> 8 & 255), lv), b = std::max ((int) (c & 255), lv);
    return (uint32_t) (r << 16 | g << 8 | b);
}

constexpr double kModeSelectHold = 0.5;

// ---- chords (1.62 MIDI chord entry) ----------------------------------------------------------------------------
// Held notes -> root (lowest) + up to 3 intervals; more than 4 held: root + the top three. Returns the count (0..4).
inline int buildChord (const uint8_t* held, int n, uint8_t& root, int8_t iv[3])
{
    uint8_t s[16];
    n = std::min (n, 16);
    std::memcpy (s, held, (size_t) n);
    std::sort (s, s + n);
    n = (int) (std::unique (s, s + n) - s);
    iv[0] = iv[1] = iv[2] = 0;
    if (n == 0) return 0;
    root = s[0];
    const int first = n > 4 ? n - 3 : 1;
    int k = 0;
    for (int i = first; i < n && k < 3; ++i) iv[k++] = (int8_t) std::min (127, s[i] - root);
    return k + 1;
}

// ---- probability / trig conditions (1.61) ------------------------------------------------------------------------
constexpr int kProbNone = 0, kProbFirst = 8, kProbNotFirst = 9, kProbAlways = 45, kProbMaxEdit = 44;
constexpr int kProbPct[7] = { 10, 25, 33, 50, 66, 75, 90 };
inline void probRatio (int v, int& a, int& b)
{
    int k = v - 10;
    for (b = 2; b <= 8; ++b) { if (k < b) { a = k + 1; return; } k -= b; }
    a = b = 0;
}
inline int probClean (int32_t v) { return v < 0 || v > kProbAlways ? kProbNone : (int) v; }   // 1.61: > 74 = none; 46..74 unused -> none
inline void probName (int v, char* out, int n)
{
    v = probClean (v);
    if (v == kProbNone || v == kProbAlways) std::snprintf (out, (size_t) n, "--");
    else if (v <= 7) std::snprintf (out, (size_t) n, "%d%%", kProbPct[v - 1]);
    else if (v == kProbFirst) std::snprintf (out, (size_t) n, "1ST");
    else if (v == kProbNotFirst) std::snprintf (out, (size_t) n, "!1S");
    else { int a, b; probRatio (v, a, b); std::snprintf (out, (size_t) n, "%d:%d", a, b); }
}
// the value that applies to a step: its own, else the track default
inline int probEffective (int32_t stepValue, int trackDefault)
{
    const int s = probClean (stepValue);
    return s != kProbNone ? s : probClean (trackDefault);
}
// Does a step fire? loop = pattern passes since PLAY / pattern change (0 = first pass); roll = 0..255.
inline bool probFires (int v, long loop, uint32_t roll)
{
    v = probClean (v);
    if (v == kProbNone || v == kProbAlways) return true;
    if (v <= 7) return (int) (roll & 255u) < (kProbPct[v - 1] * 256 + 50) / 100;
    if (v == kProbFirst) return loop == 0;
    if (v == kProbNotFirst) return loop != 0;
    int a, b; probRatio (v, a, b);
    return b > 0 && loop % b == a - 1;
}
// Knob 6 on a held step (1.63 tester fix): starts from the shown value; turning down onto "--" while the track has a
// value stores ALWAYS (45), else removes the value (0). Track default: 0..44.
inline int probStepEdit (int32_t stepValue, int trackDefault, int delta)
{
    const int own = probClean (stepValue), trk = probClean (trackDefault);
    int shown = own == kProbAlways ? 0 : own != kProbNone ? own : trk;
    shown = std::max (0, std::min (kProbMaxEdit, shown + delta));
    if (shown == 0) return trk != kProbNone ? kProbAlways : kProbNone;
    return shown;
}
struct XorShift { uint32_t s = 0x2545f491u; uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; } };

// ---- SLICE step locks -------------------------------------------------------------------------------------------
// START / LOOP START / LENGTH (ids 1, 2, 3) hold sample counts. [pcm] Past 32 s (1411200) they are written as stock
// paramSet / paramGet), so any position up to 8 x 32 s fits.
constexpr int32_t kLockMax = 8 * 1411200;
inline bool sliceLockFits (int64_t start, int64_t len) { return start >= 0 && len > 0 && start + len <= kLockMax; }

// ---- NUDGE (stock Nudger) ----------------------------------------------------------------------------------------
constexpr double kNudgeBpm = 5.0, kNudgeMin = 60.0, kNudgeMax = 220.0;
inline double nudgedTempo (double bpm, int dir)
{
    if (dir == 0) return bpm;
    const double t = bpm + (dir > 0 ? kNudgeBpm : -kNudgeBpm);
    return t < kNudgeMin ? kNudgeMin : t > kNudgeMax ? kNudgeMax : t;
}

// ---- CPU meter (CPU_METER_SPEC.md) -------------------------------------------------------------------------------
// load per audio block = render time / block period; the UI reads the sums every 50 ms.
struct CpuShown
{
    double disp = 0.0;          // 0..1+
    double overloadUntil = 0.0;
    // avg/peak over the last window; now = seconds. Returns true when what is shown changed.
    int lastPct = -1, lastSeg = -1; bool lastOver = false;
    bool update (double avg, double peak, double now)
    {
        disp = std::max (avg, 0.8 * disp);                                   // fast attack, ~200 ms release
        if (peak >= 1.0) overloadUntil = now + 1.0;
        const int pct = (int) (disp * 100.0 + 0.5), seg = std::min (10, (int) (disp * 10.0 + 0.5));
        const bool over = now < overloadUntil;
        const bool changed = pct != lastPct || seg != lastSeg || over != lastOver;
        lastPct = pct; lastSeg = seg; lastOver = over;
        return changed;
    }
};

// ---- [midiimport] pad DRUM MAP (ours, OPTIMIZATION_NOTES: Push-style live drumming of external machines) ----------
// A MIDI track's SET SCALE can be DRUM MAP: pad k (0 = bottom-left) sends one fixed note. Default = General MIDI /
// Push's 16-pad drum layout, notes 36..51 from pad 1 up (kick 36, rim 37, snare 38, clap 39, closed hat 42, open hat
// 46, toms 41 43 45 47 48 50, crash 49, ride 51). Stored as text "36 38 ..." (16 numbers, -1 = pad off) in our own
// ScaleSettingMidi property sp16DrumMap; sp16DrumOn 1 = the map is used (stock ignores both; scaleTypeMidi untouched).
constexpr int kDrumPads = 16, kDrumOff = -1;
inline void drumDefault (int m[16]) { for (int i = 0; i < kDrumPads; ++i) m[i] = 36 + i; }
inline void drumParse (const char* s, int m[16])
{
    drumDefault (m);
    if (s == nullptr) return;
    for (int i = 0; i < kDrumPads && *s; ++i)
    {
        while (*s == ' ') ++s;
        if (! *s) break;
        char* e = nullptr;
        const long v = std::strtol (s, &e, 10);
        if (e == s) break;
        m[i] = v < 0 ? kDrumOff : v > 127 ? 127 : (int) v;
        s = e;
    }
}
inline void drumFormat (const int m[16], char* out, int cap)
{
    int n = 0; out[0] = 0;
    for (int i = 0; i < kDrumPads && n < cap - 5; ++i) n += std::snprintf (out + n, (size_t) (cap - n), i ? " %d" : "%d", m[i] < 0 ? -1 : m[i]);
}
// short General MIDI percussion names (7 characters max: the SET SCALE pad label), nullptr = none
inline const char* drumName (int note)
{
    static const char* n[47] = { "AC KICK", "KICK", "RIM", "SNARE", "CLAP", "SNARE 2", "LO TOM2", "CL HAT", "LO TOM",
        "PED HAT", "MID TM2", "OP HAT", "MID TOM", "HI TOM", "CRASH", "HI TOM2", "RIDE", "CHINA", "RIDE BL", "TAMB",
        "SPLASH", "COWBELL", "CRASH 2", "VIBRA", "RIDE 2", "HI BONG", "LO BONG", "MUTE CG", "HI CONG", "LO CONG",
        "HI TIMB", "LO TIMB", "HI AGO", "LO AGO", "CABASA", "MARACAS", "WHIS HI", "WHIS LO", "GUIRO S", "GUIRO L",
        "CLAVES", "WOOD HI", "WOOD LO", "CUICA M", "CUICA O", "TRI M", "TRI O" };
    return note >= 35 && note <= 81 ? n[note - 35] : nullptr;
}
}
