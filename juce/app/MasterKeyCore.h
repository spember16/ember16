// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [masterkey] MASTER KEY, the JUCE-free core (keys, Camelot, octave windows, paired shapes). The rules and the tree side:
// MasterKey.h. Split out ([globalkey]) so JUCE-free headers (GlobalKey.h, via midi/MidiCore.h) can use the keys without
// pulling MasterKey.h in before JUCE / home.h (its #ifdef sections are decided at the first include).
#pragma once
#include <cstdio>
#include <cstring>

namespace mkey
{
struct Key { int root = -1; bool minor = true; bool on() const { return root >= 0; } };   // root 0 = C .. 11 = B

inline int mod12 (int v) { return ((v % 12) + 12) % 12; }

// Camelot number 1..12: minor 8A = A, major 8B = C; +1 = a fifth up
inline int camelotNumber (Key k) { return mod12 (7 * (k.minor ? k.root - 9 : k.root) + 7) + 1; }
inline Key fromCamelot (int number, bool minor)
{
    const int r = mod12 (7 * (number - 8));
    return { minor ? mod12 (r + 9) : r, minor };
}
inline const char* standardName (Key k)
{
    static const char* maj[12] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    static const char* mnr[12] = { "Cm", "Dbm", "Dm", "Ebm", "Em", "Fm", "F#m", "Gm", "Abm", "Am", "Bbm", "Bm" };
    return k.on() ? (k.minor ? mnr : maj)[mod12 (k.root)] : "";
}
inline void camelotCode (Key k, char* out, int n)
{
    if (! k.on()) { if (n > 0) out[0] = 0; return; }
    std::snprintf (out, (size_t) n, "%d%c", camelotNumber (k), k.minor ? 'A' : 'B');
}
inline Key parse (const char* s)
{
    if (s == nullptr) return {};
    int num = 0, i = 0;
    while (s[i] >= '0' && s[i] <= '9' && i < 3) num = num * 10 + (s[i++] - '0');
    if (num < 1 || num > 12 || i == 0 || (s[i] != 'A' && s[i] != 'B') || s[i + 1] != 0) return {};
    return fromCamelot (num, s[i] == 'A');
}

// encoder: d Camelot steps (fifths, mode kept); SHIFT: d semitones (mode kept); press: the relative minor / major
inline Key stepCamelot (Key k, int d) { return k.on() ? fromCamelot (mod12 (camelotNumber (k) - 1 + d) + 1, k.minor) : Key { 0, false }; }
inline Key stepChromatic (Key k, int d) { return k.on() ? Key { mod12 (k.root + d), k.minor } : Key { 0, false }; }
inline Key relative (Key k) { return k.on() ? Key { mod12 (k.root + (k.minor ? 3 : -3)), ! k.minor } : Key { 0, false }; }

// the root's pitch class inside the value's own octave window [12w - 6, 12w + 5], clamped to lo..hi in octaves
inline int rootInWindow (int value, int root, int lo, int hi)
{
    const int w = (value + 6 >= 0 ? (value + 6) / 12 : -((-(value + 6) + 11) / 12));
    int f = mod12 (root); if (f > 5) f -= 12;
    int v = 12 * w + f;
    while (v > hi) v -= 12;
    while (v < lo) v += 12;
    return v;
}
inline int keyShiftFor (int keyShift, Key k) { return rootInWindow (keyShift, k.root, -24, 24); }
inline int rootNoteFor (int rootNote, Key k) { return rootInWindow (rootNote, k.root, 0, 108); }

// paired shapes (stock ids, PadCore.h kScales): returns the id for the mode, or nullptr when the shape has no pair
inline const char* pairedShape (const char* id, bool minor)
{
    static const char* pr[3][2] = { { "Ionian", "Aeorian" }, { "MajorPentatonic", "MinorPentatonic" }, { "MajotrBlues", "MinorBlues" } };
    for (auto& p : pr)
        if (! std::strcmp (id, p[0]) || ! std::strcmp (id, p[1])) return p[minor ? 1 : 0];
    if (! std::strcmp (id, "MajorBlues")) return minor ? "MinorBlues" : "MajotrBlues";   // our old spelling
    return nullptr;
}
} // namespace mkey
