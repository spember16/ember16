// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [chords] CHORDS (user 2026-12-14, "a library of chord generator - kinda like the scaler device" + import of progressions
// made elsewhere as MIDI files): the music side, JUCE-free and pure (UI thread; tools/chords_test.cpp checks it). Our own
// theory tables and progression list (common-practice harmony; nothing taken from any product).
//
//  - A chord = root pitch class + a quality (interval table) + optional bass (slash chord). Names are ASCII ("Bb", "m7b5",
//    roman "bVII", "viio"): the unit's fonts have no flat / half-diminished glyphs.
//  - Keys: the MASTER KEY (root 0..11 + minor). A set or progression is written in its own mode (major or minor) and
//    played in the master key's RELATIVE key when the modes differ (a minor progression under C major plays in A minor,
//    so its chords stay in the key the track is in); no key set = C major / A minor.
//  - Roles (the tile colours): in the key -> HOME (degrees 1, 3, 6), AWAY (2, 4), PULL (5, 7); a chord with a note
//    outside the key = BORROWED.
//  - Voicing: root near C3, INVERSION, SPREAD (CLOSE / OPEN / DROP 2), OCTAVE, VOICE LEAD (each chord's inversion and
//    octave chosen to move the least from the last one).
//  - A step holds 4 notes (root + NOTE2..4): reduce() keeps the bass, the 3rd, the 7th (6th), the top colour note
//    (9 / 11 / 13), then the 5th.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>

namespace chords
{
struct Quality { const char* suffix; uint8_t n; int8_t iv[7]; bool minor; };   // iv ascending from the root
// index = the id stored in sets / progressions; keep the order (append only)
static const Quality kQ[] = {
    { "",       3, { 0, 4, 7 },              false },   //  0 major
    { "m",      3, { 0, 3, 7 },              true  },   //  1
    { "dim",    3, { 0, 3, 6 },              true  },   //  2
    { "aug",    3, { 0, 4, 8 },              false },   //  3
    { "sus2",   3, { 0, 2, 7 },              false },   //  4
    { "sus4",   3, { 0, 5, 7 },              false },   //  5
    { "5",      2, { 0, 7 },                 false },   //  6 power chord
    { "6",      4, { 0, 4, 7, 9 },           false },   //  7
    { "m6",     4, { 0, 3, 7, 9 },           true  },   //  8
    { "7",      4, { 0, 4, 7, 10 },          false },   //  9
    { "maj7",   4, { 0, 4, 7, 11 },          false },   // 10
    { "m7",     4, { 0, 3, 7, 10 },          true  },   // 11
    { "m7b5",   4, { 0, 3, 6, 10 },          true  },   // 12
    { "dim7",   4, { 0, 3, 6, 9 },           true  },   // 13
    { "mMaj7",  4, { 0, 3, 7, 11 },          true  },   // 14
    { "7sus4",  4, { 0, 5, 7, 10 },          false },   // 15
    { "add9",   4, { 0, 4, 7, 14 },          false },   // 16
    { "madd9",  4, { 0, 3, 7, 14 },          true  },   // 17
    { "9",      5, { 0, 4, 7, 10, 14 },      false },   // 18
    { "maj9",   5, { 0, 4, 7, 11, 14 },      false },   // 19
    { "m9",     5, { 0, 3, 7, 10, 14 },      true  },   // 20
    { "11",     6, { 0, 4, 7, 10, 14, 17 },  false },   // 21
    { "m11",    6, { 0, 3, 7, 10, 14, 17 },  true  },   // 22
    { "maj7#11",5, { 0, 4, 7, 11, 18 },      false },   // 23
    { "13",     6, { 0, 4, 7, 10, 14, 21 },  false },   // 24
    { "maj13",  6, { 0, 4, 7, 11, 14, 21 },  false },   // 25
    { "m13",    6, { 0, 3, 7, 10, 14, 21 },  true  },   // 26
    { "7b9",    5, { 0, 4, 7, 10, 13 },      false },   // 27
    { "7#9",    5, { 0, 4, 7, 10, 15 },      false },   // 28
    { "6/9",    5, { 0, 4, 7, 9, 14 },       false },   // 29
    { "m6/9",   5, { 0, 3, 7, 9, 14 },       true  },   // 30
    { "9sus4",  5, { 0, 5, 7, 10, 14 },      false },   // 31
};
constexpr int kNumQ = (int) (sizeof (kQ) / sizeof (kQ[0]));
enum Q { Maj = 0, Min, Dim, Aug, Sus2, Sus4, Pow, Six, Min6, Dom7, Maj7, Min7, HalfDim, Dim7, MinMaj7, Sus7, Add9, MinAdd9,
         Dom9, Maj9, Min9, Dom11, Min11, Maj7s11, Dom13, Maj13, Min13, Dom7b9, Dom7s9, SixNine, MinSixNine, Sus9 };

inline int pc (int n) { return ((n % 12) + 12) % 12; }
inline uint16_t qMask (int q, int root)
{
    uint16_t m = 0;
    for (int i = 0; i < kQ[q].n; ++i) m = (uint16_t) (m | (1u << pc (root + kQ[q].iv[i])));
    return m;
}
inline int popcount12 (uint16_t m) { int c = 0; for (int i = 0; i < 12; ++i) c += (m >> i) & 1; return c; }

// ---- names -----------------------------------------------------------------------------------------------------------
// flats in the flat-side keys (F, Bb, Eb, Ab, Db, Gb majors and their relative minors), sharps elsewhere
inline bool flatKey (int keyRoot, bool minor)
{
    if (keyRoot < 0) return false;
    const int maj = minor ? pc (keyRoot + 3) : pc (keyRoot);
    return maj == 5 || maj == 10 || maj == 3 || maj == 8 || maj == 1 || maj == 6;
}
inline const char* noteName (int p, bool flats)
{
    static const char* const sh[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    static const char* const fl[12] = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
    return (flats ? fl : sh)[pc (p)];
}

struct Chord
{
    int8_t root = -1;     // pitch class, -1 = empty
    uint8_t q = 0;        // kQ index
    int8_t bass = -1;     // pitch class of a slash bass, -1 = the root
    bool empty() const { return root < 0; }
};

inline void name (const Chord& c, bool flats, char* out, int len)
{
    if (c.empty()) { std::snprintf (out, (size_t) len, "--"); return; }
    if (c.bass >= 0 && c.bass != c.root) std::snprintf (out, (size_t) len, "%s%s/%s", noteName (c.root, flats), kQ[c.q].suffix, noteName (c.bass, flats));
    else std::snprintf (out, (size_t) len, "%s%s", noteName (c.root, flats), kQ[c.q].suffix);
}

// ---- keys --------------------------------------------------------------------------------------------------------------
struct Key;
inline void nameIn (const Chord& c, const Key& k, char* out, int len);
static const int8_t kMajorSteps[7] = { 0, 2, 4, 5, 7, 9, 11 };
static const int8_t kMinorSteps[7] = { 0, 2, 3, 5, 7, 8, 10 };
struct Key { int root = 0; bool minor = false; };
inline uint16_t scaleMask (Key k)
{
    uint16_t m = 0;
    for (int i = 0; i < 7; ++i) m = (uint16_t) (m | (1u << pc (k.root + (k.minor ? kMinorSteps : kMajorSteps)[i])));
    return m;
}
// the key a set / progression written in `minorMode` plays in under the master key (relative when the modes differ)
inline Key playKey (int masterRoot, bool masterMinor, bool minorMode)
{
    if (masterRoot < 0) return minorMode ? Key { 9, true } : Key { 0, false };
    if (masterMinor == minorMode) return { pc (masterRoot), minorMode };
    return minorMode ? Key { pc (masterRoot + 9), true } : Key { pc (masterRoot + 3), false };
}

// roman numeral relative to the key's tonic (flats against the parallel major: bIII, bVI, bVII); lower case for minor
// qualities; dim "o", m7b5 "m7b5" -> "o7"-free ASCII ("viim7b5" reads as written)
inline void roman (const Chord& c, Key k, char* out, int len)
{
    if (c.empty()) { std::snprintf (out, (size_t) len, " "); return; }
    static const char* const up[12] = { "I", "bII", "II", "bIII", "III", "IV", "bV", "V", "bVI", "VI", "bVII", "VII" };
    static const char* const lo[12] = { "i", "bii", "ii", "biii", "iii", "iv", "bv", "v", "bvi", "vi", "bvii", "vii" };
    const int d = pc (c.root - k.root);
    const Quality& q = kQ[c.q];
    const char* base = q.minor ? lo[d] : up[d];
    const char* sfx = q.suffix;
    if (c.q == Dim) sfx = "o";
    else if (c.q == Dim7) sfx = "o7";
    else if (q.minor && sfx[0] == 'm') sfx = c.q == MinMaj7 ? "maj7" : sfx + 1;    // "m7" -> "7" on a lower-case numeral
    std::snprintf (out, (size_t) len, "%s%s", base, sfx);
}

// a chord spelled for its place in the key: borrowed roots a flat degree away (bII, bIII, bVI, bVII) take flats (Bb in
// C major, not A#), the tritone a sharp; the key's own notes as the key spells them
inline void nameIn (const Chord& c, const Key& k, char* out, int len)
{
    if (c.empty()) { name (c, false, out, len); return; }
    const int d = pc (c.root - k.root);
    const bool fl = d == 1 || d == 3 || d == 8 || d == 10 ? true : d == 6 ? false : flatKey (k.root, k.minor);
    if (k.minor && (d == 3 || d == 8 || d == 10)) { name (c, flatKey (k.root, k.minor), out, len); return; }   // minor's own
    name (c, fl, out, len);
}

enum Role { Home = 0, Away, Pull, Borrowed };
inline int role (const Chord& c, Key k)
{
    if (c.empty()) return Borrowed;
    const uint16_t s = scaleMask (k), m = qMask (c.q, c.root);
    if ((m & ~s) != 0) return Borrowed;
    const int8_t* st = k.minor ? kMinorSteps : kMajorSteps;
    int deg = -1;
    for (int i = 0; i < 7; ++i) if (pc (k.root + st[i]) == c.root) deg = i;
    if (deg == 0 || deg == 2 || deg == 5) return Home;
    if (deg == 1 || deg == 3) return Away;
    return Pull;
}

// ---- naming played notes ------------------------------------------------------------------------------------------------
// the best chord for a set of notes: every root candidate x every quality, scored by notes explained minus notes extra /
// missing (a missing 5th is free: reduced voicings drop it); ties -> the bass as root, then the simpler quality
inline Chord identify (const uint8_t* notes, int n)
{
    Chord best;
    if (n <= 0) return best;
    uint16_t have = 0; int lo = 128;
    for (int i = 0; i < n; ++i) { have = (uint16_t) (have | (1u << pc (notes[i]))); lo = std::min (lo, (int) notes[i]); }
    const int bass = pc (lo);
    if (popcount12 (have) == 1) { best.root = (int8_t) bass; best.q = Pow; return best; }   // one pitch class: shown as "X5"
    int bestScore = -1000;
    for (int r = 0; r < 12; ++r)
    {
        if (! (have >> r & 1u)) continue;
        for (int q = 0; q < kNumQ; ++q)
        {
            const uint16_t m = qMask (q, r);
            const uint16_t fifth = (uint16_t) (1u << pc (r + 7));
            const int hit = popcount12 (have & m), extra = popcount12 (have & ~m);
            int missing = popcount12 (m & ~have);
            if ((m & fifth) && ! (have & fifth)) --missing;
            int score = hit * 4 - extra * 6 - missing * 3;
            if (r == bass) score += 2;
            score -= kQ[q].n / 3;                              // simpler first on a tie
            if (score > bestScore) { bestScore = score; best.root = (int8_t) r; best.q = (uint8_t) q; }
        }
    }
    best.bass = best.root == bass ? -1 : (int8_t) bass;
    return best;
}

// ---- voicing -------------------------------------------------------------------------------------------------------------
enum Spread { Close = 0, Open, Drop2 };
struct Voicing { int inversion = 0, spread = Close, octave = 0; bool lead = true; };
constexpr int kMaxNotes = 8;
struct Notes { int n = 0; uint8_t k[kMaxNotes] {}; };

inline void sortNotes (Notes& v) { std::sort (v.k, v.k + v.n); }
// root position: the root in F#2..F3 (42..53), the rest stacked on it; a slash bass goes below
inline Notes rootPosition (const Chord& c)
{
    Notes v;
    if (c.empty()) return v;
    const int root = 42 + pc (c.root - 6);
    for (int i = 0; i < kQ[c.q].n && v.n < kMaxNotes; ++i) v.k[v.n++] = (uint8_t) (root + kQ[c.q].iv[i]);
    if (c.bass >= 0 && c.bass != c.root && v.n < kMaxNotes)
    {
        int b = root - 12 + pc (c.bass - root);
        while (b >= root) b -= 12;
        v.k[v.n++] = (uint8_t) b;
    }
    sortNotes (v);
    return v;
}
inline Notes voice (const Chord& c, int inversion, int spread, int octave)
{
    Notes v = rootPosition (c);
    if (v.n == 0) return v;
    const bool slash = c.bass >= 0 && c.bass != c.root;
    const int first = slash ? 1 : 0;                           // a slash bass stays at the bottom
    const int upper = v.n - first;
    inversion = upper > 0 ? ((inversion % upper) + upper) % upper : 0;
    for (int i = 0; i < inversion; ++i) { v.k[first] = (uint8_t) (v.k[first] + 12); std::sort (v.k + first, v.k + v.n); }
    if (spread == Open && upper >= 3) { v.k[first + 1] = (uint8_t) (v.k[first + 1] + 12); sortNotes (v); }
    else if (spread == Drop2 && upper >= 3) { v.k[v.n - 2] = (uint8_t) (v.k[v.n - 2] - 12); sortNotes (v); }
    for (int i = 0; i < v.n; ++i) v.k[i] = (uint8_t) std::max (0, std::min (127, v.k[i] + 12 * octave));
    return v;
}
// movement between two voicings: each note to the nearest note of the other (both ways), in semitones
inline int distance (const Notes& a, const Notes& b)
{
    if (a.n == 0 || b.n == 0) return 0;
    int d = 0;
    for (int i = 0; i < a.n; ++i) { int m = 999; for (int j = 0; j < b.n; ++j) m = std::min (m, std::abs (a.k[i] - b.k[j])); d += m; }
    for (int j = 0; j < b.n; ++j) { int m = 999; for (int i = 0; i < a.n; ++i) m = std::min (m, std::abs (a.k[i] - b.k[j])); d += m; }
    return d;
}
// VOICE LEAD: the inversion / octave (the knob's octave +-1) that moves least from `prev`, the lowest note kept in
// 36..64 (no mud, no squeak); prev empty = the knobs as set
inline Notes voiceLead (const Chord& c, const Voicing& vc, const Notes& prev)
{
    if (! vc.lead || prev.n == 0) return voice (c, vc.inversion, vc.spread, vc.octave);
    Notes best; int bestD = 1 << 30;
    for (int o = vc.octave - 1; o <= vc.octave + 1; ++o)
        for (int inv = 0; inv < kMaxNotes; ++inv)
        {
            const Notes v = voice (c, inv, vc.spread, o);
            if (v.n == 0 || v.k[0] < 36 || v.k[0] > 64) continue;
            const int d = distance (v, prev) * 4 + std::abs (inv - vc.inversion) + std::abs (o - vc.octave) * 2;
            if (d < bestD) { bestD = d; best = v; }
            if (inv >= kQ[c.q].n) break;
        }
    return best.n > 0 ? best : voice (c, vc.inversion, vc.spread, vc.octave);
}

// ---- a step's 4 notes -----------------------------------------------------------------------------------------------------
// keep the lowest note, then by role: 3rd, 7th / 6th, the highest colour note (9 / 11 / 13 / altered), 5th, the rest
inline Notes reduce (const Notes& in, const Chord& c, int maxN = 4)
{
    if (in.n <= maxN || c.empty()) return in;
    Notes s = in; sortNotes (s);
    auto rank = [&] (int note) -> int
    {
        const int iv = pc (note - c.root);
        if (iv == 3 || iv == 4) return 1;                      // 3rd
        if (iv == 10 || iv == 11 || (iv == 9 && (c.q == Six || c.q == Min6 || c.q == Dim7))) return 2;   // 7th / 6th
        if (iv == 7) return 5;                                 // 5th
        if (iv == 0) return 6;                                 // a doubled root
        if (iv == 5 && (c.q == Sus4 || c.q == Sus7 || c.q == Sus9)) return 1;   // sus: the 4th stands for the 3rd
        if (iv == 2 && c.q == Sus2) return 1;
        if (iv == 6 && (c.q == Dim || c.q == HalfDim || c.q == Dim7)) return 3;  // b5 of a diminished chord
        return 4;                                              // colour
    };
    Notes out; out.k[out.n++] = s.k[0];
    for (int r = 1; r <= 6 && out.n < maxN; ++r)
        for (int i = s.n - 1; i >= 1 && out.n < maxN; --i)     // from the top: the highest colour note first
            if (rank (s.k[i]) == r) out.k[out.n++] = s.k[i];
    sortNotes (out);
    return out;
}

// ---- library -----------------------------------------------------------------------------------------------------------------
struct Deg { int8_t off; uint8_t q; uint8_t beats; };   // semitones from the tonic, quality, length (progressions)
struct Set { const char* name; const char* group; bool minor; uint8_t n; Deg d[16]; };
inline Chord chordOf (const Deg& d, Key k) { Chord c; c.root = (int8_t) pc (k.root + d.off); c.q = d.q; return c; }

// the 16 pads (pad 1 = d[0]); sets in a major or a minor mode
static const Set kSets[] = {
    { "TRIADS", "IN KEY", false, 14, { { 0, Maj }, { 2, Min }, { 4, Min }, { 5, Maj }, { 7, Maj }, { 9, Min }, { 11, Dim },
        { 5, Min }, { 8, Maj }, { 10, Maj }, { 3, Maj }, { 2, Maj }, { 4, Maj }, { 1, Maj } } },
    { "7THS", "IN KEY", false, 16, { { 0, Maj7 }, { 2, Min7 }, { 4, Min7 }, { 5, Maj7 }, { 7, Dom7 }, { 9, Min7 }, { 11, HalfDim },
        { 0, Add9 }, { 2, Min9 }, { 5, Min6 }, { 7, Sus7 }, { 8, Maj7 }, { 10, Dom9 }, { 4, Dom7 }, { 0, Six }, { 5, Maj9 } } },
    { "MINOR 7THS", "IN KEY", true, 16, { { 0, Min7 }, { 2, HalfDim }, { 3, Maj7 }, { 5, Min7 }, { 7, Min7 }, { 8, Maj7 }, { 10, Dom7 },
        { 0, Min9 }, { 5, Min9 }, { 7, Dom7 }, { 7, Dom7b9 }, { 3, Add9 }, { 8, Maj9 }, { 10, Sus7 }, { 0, MinMaj7 }, { 1, Maj7 } } },
    { "EXTENDED", "IN KEY", false, 16, { { 0, Maj9 }, { 2, Min9 }, { 4, Min7 }, { 5, Maj9 }, { 7, Dom13 }, { 9, Min9 }, { 11, HalfDim },
        { 0, SixNine }, { 2, Min11 }, { 5, Maj7s11 }, { 7, Sus9 }, { 9, Min11 }, { 4, Dom7s9 }, { 10, Dom9 }, { 0, Maj13 }, { 8, Maj7 } } },
    { "NEO SOUL", "FLAVOURS", false, 16, { { 0, Maj9 }, { 2, Min9 }, { 4, Min7 }, { 5, Maj9 }, { 7, Sus9 }, { 9, Min11 }, { 4, Dom7s9 },
        { 3, Maj7 }, { 5, Min9 }, { 10, Dom13 }, { 2, Dom9 }, { 9, Dom7b9 }, { 0, SixNine }, { 8, Maj7s11 }, { 7, Dom13 }, { 1, Maj7 } } },
    { "HOUSE MINOR", "FLAVOURS", true, 16, { { 0, Min7 }, { 5, Min7 }, { 7, Min7 }, { 8, Maj7 }, { 10, Dom7 }, { 3, Maj7 }, { 0, Min9 },
        { 5, Min9 }, { 10, Sus7 }, { 8, Maj9 }, { 3, Add9 }, { 7, Min9 }, { 0, Min11 }, { 2, HalfDim }, { 10, Dom9 }, { 7, Dom7 } } },
    { "CINEMATIC", "FLAVOURS", true, 16, { { 0, MinAdd9 }, { 8, Maj7 }, { 3, Maj }, { 10, Maj }, { 5, Min6 }, { 7, Maj }, { 1, Maj },
        { 0, Sus2 }, { 8, Add9 }, { 3, Add9 }, { 10, Sus2 }, { 5, MinAdd9 }, { 7, Sus4 }, { 0, MinMaj7 }, { 6, Maj }, { 0, Pow } } },
    { "DARK TRAP", "FLAVOURS", true, 16, { { 0, Min }, { 5, Min }, { 8, Maj }, { 7, Min }, { 1, Maj }, { 2, Dim }, { 10, Maj },
        { 0, MinAdd9 }, { 5, Min6 }, { 8, Maj7 }, { 7, Dom7b9 }, { 1, Maj7 }, { 3, Aug }, { 0, Min7 }, { 6, Dim }, { 0, Pow } } },
    { "GOSPEL", "FLAVOURS", false, 16, { { 0, Maj }, { 0, Dom7 }, { 5, Maj }, { 6, Dim7 }, { 9, Min7 }, { 2, Min7 }, { 7, Sus7 },
        { 7, Dom13 }, { 4, Dom7s9 }, { 5, Maj9 }, { 5, Min6 }, { 2, Dom9 }, { 0, SixNine }, { 9, Dom7b9 }, { 10, Dom9 }, { 3, Dim7 } } },
    { "LO-FI JAZZ", "FLAVOURS", false, 16, { { 0, Maj7 }, { 9, Min7 }, { 2, Min9 }, { 7, Dom13 }, { 4, Min7 }, { 3, Maj7 }, { 5, Maj7s11 },
        { 8, Dom9 }, { 1, Dom7 }, { 0, SixNine }, { 10, Dom9 }, { 6, HalfDim }, { 11, Dom7b9 }, { 2, Dom7 }, { 5, Min6 }, { 0, Maj9 } } },
};
constexpr int kNumSets = (int) (sizeof (kSets) / sizeof (kSets[0]));

// progressions (beats: 4 = one bar in 4/4); common progressions, our own voicing choices
static const Set kProgs[] = {
    { "I-V-vi-IV  POP", "PROGRESSIONS", false, 4, { { 0, Maj, 4 }, { 7, Maj, 4 }, { 9, Min, 4 }, { 5, Maj, 4 } } },
    { "vi-IV-I-V  SAD POP", "PROGRESSIONS", false, 4, { { 9, Min, 4 }, { 5, Maj, 4 }, { 0, Maj, 4 }, { 7, Maj, 4 } } },
    { "i-VI-III-VII  MINOR POP", "PROGRESSIONS", true, 4, { { 0, Min, 4 }, { 8, Maj, 4 }, { 3, Maj, 4 }, { 10, Maj, 4 } } },
    { "I-vi-IV-V  50S", "PROGRESSIONS", false, 4, { { 0, Maj, 4 }, { 9, Min, 4 }, { 5, Maj, 4 }, { 7, Maj, 4 } } },
    { "ii-V-I  JAZZ", "PROGRESSIONS", false, 3, { { 2, Min7, 4 }, { 7, Dom7, 4 }, { 0, Maj7, 8 } } },
    { "i-VII-VI-V  ANDALUSIAN", "PROGRESSIONS", true, 4, { { 0, Min, 4 }, { 10, Maj, 4 }, { 8, Maj, 4 }, { 7, Maj, 4 } } },
    { "IV-V-iii-vi  ROYAL ROAD", "PROGRESSIONS", false, 4, { { 5, Maj7, 4 }, { 7, Dom7, 4 }, { 4, Min7, 4 }, { 9, Min7, 4 } } },
    { "i-iv-v-i  MINOR CADENCE", "PROGRESSIONS", true, 4, { { 0, Min, 4 }, { 5, Min, 4 }, { 7, Min, 4 }, { 0, Min, 4 } } },
    { "i7-IV7  DORIAN VAMP", "PROGRESSIONS", true, 2, { { 0, Min7, 8 }, { 5, Dom9, 8 } } },
    { "i-bVI-bIII-bVII  EPIC", "PROGRESSIONS", true, 4, { { 0, Min, 4 }, { 8, Maj, 4 }, { 3, Maj, 4 }, { 10, Maj, 4 } } },
    { "ii9-V13-Imaj9  NEO SOUL", "PROGRESSIONS", false, 4, { { 2, Min9, 4 }, { 7, Dom13, 4 }, { 0, Maj9, 4 }, { 9, Min9, 4 } } },
    { "i7-iv7-bVII7-bIIImaj7  HOUSE", "PROGRESSIONS", true, 4, { { 0, Min7, 4 }, { 5, Min7, 4 }, { 10, Dom7, 4 }, { 3, Maj7, 4 } } },
    { "I-IV-I-V  BLUES 12", "PROGRESSIONS", false, 7, { { 0, Dom7, 16 }, { 5, Dom7, 8 }, { 0, Dom7, 8 }, { 7, Dom7, 4 }, { 5, Dom7, 4 },
        { 0, Dom7, 4 }, { 7, Dom7, 4 } } },
    { "I-V-vi-iii-IV-I-IV-V  CANON", "PROGRESSIONS", false, 8, { { 0, Maj, 4 }, { 7, Maj, 4 }, { 9, Min, 4 }, { 4, Min, 4 }, { 5, Maj, 4 },
        { 0, Maj, 4 }, { 5, Maj, 4 }, { 7, Maj, 4 } } },
};
constexpr int kNumProgs = (int) (sizeof (kProgs) / sizeof (kProgs[0]));

// ---- progressions as timed chords (library or a MIDI file) --------------------------------------------------------------
struct Item { Chord chord; Notes notes; double start16 = 0, len16 = 0; };   // notes: as played (a file) or empty (voice it)
struct Hit { double pos16; int note, vel; double len16; };
constexpr int kMaxItems = 128;
// a library progression in key k
inline int progItems (const Set& s, Key k, Item* out, int maxN)
{
    double at = 0; int n = 0;
    for (int i = 0; i < s.n && n < maxN; ++i) { out[n].chord = chordOf (s.d[i], k); out[n].notes = Notes(); out[n].start16 = at; out[n].len16 = s.d[i].beats * 4.0; at += s.d[i].beats * 4.0; ++n; }
    return n;
}
// notes of a file -> chords: notes starting within a 32nd of a chord's first note belong to it (a strum or a loose hand
// stays one chord); up to 8 notes (the lowest + the top 7); a chord lasts its longest note, cut at the next chord.
// hits must be sorted by position. singles = chords of one pitch class (a melody line: still kept).
inline int groupHits (const Hit* h, int nh, Item* out, int maxN, int& singles)
{
    int n = 0; singles = 0;
    for (int i = 0; i < nh && n < maxN;)
    {
        int j = i + 1;
        while (j < nh && h[j].pos16 - h[i].pos16 < 0.5) ++j;
        uint8_t ks[32]; int nk = 0; double len = 0;
        for (int k = i; k < j; ++k)
        {
            bool dup = false; for (int m = 0; m < nk; ++m) dup = dup || ks[m] == h[k].note;
            if (! dup && nk < 32) ks[nk++] = (uint8_t) h[k].note;
            len = std::max (len, h[k].len16 + (h[k].pos16 - h[i].pos16));
        }
        std::sort (ks, ks + nk);
        Item& it = out[n];
        it.notes = Notes();
        it.notes.k[it.notes.n++] = ks[0];
        for (int m = std::max (1, nk - (kMaxNotes - 1)); m < nk; ++m) it.notes.k[it.notes.n++] = ks[m];
        it.chord = identify (it.notes.k, it.notes.n);
        uint16_t pcs = 0; for (int q = 0; q < it.notes.n; ++q) pcs = (uint16_t) (pcs | (1u << pc (it.notes.k[q])));
        if (popcount12 (pcs) == 1) ++singles;
        it.start16 = h[i].pos16;
        it.len16 = std::max (0.25, len);
        if (n > 0) out[n - 1].len16 = std::min (out[n - 1].len16, std::max (0.25, it.start16 - out[n - 1].start16));
        ++n; i = j;
    }
    return n;
}
// WRITE TO PATTERN: one step per chord (the nearest 16th), its notes reduced to the step's 4, LENGTH in quarter steps
// (the NOTE dock's unit, 1..256). Chords voiced here when they came without notes (library), voice-led in order.
struct StepChord { int step; Notes notes; int lenQ; };
inline int toSteps (const Item* it, int n, const Voicing& vc, int maxSteps, StepChord* out, int maxOut)
{
    Notes prev; int m = 0;
    for (int i = 0; i < n && m < maxOut; ++i)
    {
        const int step = (int) (it[i].start16 + 0.5);
        if (step < 0 || step >= maxSteps) continue;
        Notes v = it[i].notes.n > 0 ? it[i].notes : voiceLead (it[i].chord, vc, prev);
        prev = v;
        out[m].step = step;
        out[m].notes = reduce (v, it[i].chord, 4);
        out[m].lenQ = std::max (1, std::min (256, (int) (it[i].len16 * 4.0 + 0.5)));
        if (m > 0 && out[m - 1].step == step) { out[m - 1] = out[m]; continue; }   // two chords on one step: the later
        ++m;
    }
    return m;
}
}
