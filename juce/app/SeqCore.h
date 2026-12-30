// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Step sequencer core: plain C++ (no JUCE), shared by the engine (audio thread) and the Mac tests.
//
//  - StepData = 38 words (152 bytes): word 0 = track index (-127 = empty step), word 1 = step position (-126 empty),
//    word 2 = trigger flags (stock writes 0xf; passed to the voice), words 3..37 = parameter words: low byte = id,
//    bits 8..29 = value (22-bit signed, -0x8000 = no lock), bits 30..31 = lock flags. Generic id k lives in word k+3.
//    retrigger speed = id 0xc (else SequencerData.retriggerSpeed, a 16:16 fraction: low half / high half = hits per
//    peak on the off-16ths: frac/3 up to 0.25, then back down. Scale = swing / 100 (constant not readable: UNVERIFIED,
//    peak 1/12 beat at 100 % = a full triplet shuffle, which is what the continuity of the shape implies).
//
// Polyrhythm-ready (docs/SEQUENCER_METER.md): no 16-steps-a-bar constant here; a Meter value carries the bar, every
// track has its own length and rate, and every track's step is derived from ONE master tick position (96 PPQ), so
// tracks can't drift against each other or the sync sources. Stock = 4/4, all tracks = pattern Length at 1/16.
#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>
#include <atomic>
#include <vector>
#include <algorithm>
#include <memory>                                         // [scenecut]
#include <initializer_list>                               // [euclid]
#include <string>                                         // [userrhythm]
#include <cstdlib>
#include "PadCore.h"                                      // [pads] step probability

namespace seq
{

// ---- [euclid] EUCLID / GENERATE (ours) ------------------------------------------------------------------------------
// A generated track: HITS spread as evenly as possible over STEPS (= the track's loop length), or a named RHYTHM from
// kRhythms; turned by ROTATE; ACCENT = that many hits louder (spread over the hits), GHOST = quiet hits spread over
// the rests, ROLL = a chance (by SEED) that a hit becomes a quick roll (stock RETRIGGER). The cycle is written through
// the whole pattern from the loop start (stock plays every step), or with LIVE applied to what plays only (the stored
// steps stay; REPLACE / ADD / MASK say how the generated hits meet the track's own steps) until WRITE STEPS.
// Settings per pattern per track: word A (sp16appEuclid, unchanged since the first unit build): bit 0 on, 1..7 HITS,
// 8..14 ROTATE, 15..21 ACCENT; word B (sp16appGen): bit 0 LIVE, 1..2 COMBINE, 3 SOURCE (1 = RHYTHM), 4..9 rhythm,
// 10..14 GHOST, 15..17 ROLL, 18..24 MUTATE (kept, not played yet); SEED (sp16appSeed) 0..9999.
struct Euclid
{
    bool on = false; int hits = 0, rotate = 0, accent = 0;
    bool live = false; int combine = 0, source = 0, rhythm = 0, ghost = 0, roll = 0, mutate = 0, seed = 0;
    bool custom = false; uint64_t chits = 0, cacc = 0, cghost = 0;      // [userrhythm] a saved rhythm (source RHYTHM)
    enum { Replace = 0, Add = 1, Mask = 2 };
    static Euclid unpack (uint32_t v, uint32_t g = 0, int seed = 0)
    {
        Euclid e; e.on = (v & 1u) != 0; e.hits = (int) (v >> 1 & 0x7f); e.rotate = (int) (v >> 8 & 0x7f); e.accent = (int) (v >> 15 & 0x7f);
        e.live = (g & 1u) != 0; e.combine = (int) (g >> 1 & 3) % 3; e.source = (int) (g >> 3 & 1); e.rhythm = (int) (g >> 4 & 0x3f);
        e.ghost = (int) (g >> 10 & 0x1f); e.roll = (int) (g >> 15 & 7) % 6; e.mutate = (int) (g >> 18 & 0x7f); e.seed = seed;
        e.custom = (g >> 25 & 1u) != 0;
        return e;
    }
    uint32_t pack() const
    {
        if (! on) return 0;
        return 1u | (uint32_t) (hits & 0x7f) << 1 | (uint32_t) (rotate & 0x7f) << 8 | (uint32_t) (accent & 0x7f) << 15;
    }
    uint32_t packGen() const
    {
        if (! on) return 0;
        return (live ? 1u : 0u) | (uint32_t) (combine & 3) << 1 | (uint32_t) (source & 1) << 3 | (uint32_t) (rhythm & 0x3f) << 4
               | (uint32_t) (ghost & 0x1f) << 10 | (uint32_t) (roll & 7) << 15 | (uint32_t) (mutate & 0x7f) << 18
               | (custom ? 1u << 25 : 0u);
    }
};
constexpr int kEuclidAccent = 127, kEuclidSoft = 90, kEuclidGhost = 40;   // velocity of accented / other (ACCENT > 0) / ghost hits
constexpr int kRollCount = 3, kRollSpeed = 1;                             // a roll = 3 hits at 1/32T (kRetrigSpeeds index)
constexpr int kRollChance16[6] = { 0, 2, 4, 5, 8, 16 };                   // ROLL OFF, 1 IN 8, 1 IN 4, 1 IN 3, 1 IN 2, ALL
constexpr const char* kRollNames[6] = { "OFF", "1 IN 8", "1 IN 4", "1 IN 3", "1 IN 2", "ALL" };
// hit at step i of n (0 <= i < n) for k hits turned right by r: the even spread starting on step 0 (E(3,8) = x..x..x.)
inline bool euclidHit (int k, int n, int r, int i)
{
    if (n <= 0 || k <= 0) return false;
    if (k >= n) return true;
    const int j = ((i - r) % n + n) % n;
    return (j * k) % n < k;
}
// named rhythms (traditional, ours to list): steps and the hits (bit i = step i)
struct Rhythm { const char* name; const char* from; int steps; uint64_t hits; };
constexpr uint64_t bits (std::initializer_list<int> l) { uint64_t b = 0; for (int i : l) b |= 1ull << i; return b; }
constexpr Rhythm kRhythms[] = {
    { "SON CLAVE 3-2",     "From Cuban son and salsa",        16, bits ({ 0, 3, 6, 10, 12 }) },
    { "SON CLAVE 2-3",     "Son clave, starting on the 2 side", 16, bits ({ 2, 4, 8, 11, 14 }) },
    { "RUMBA CLAVE 3-2",   "From Cuban rumba",                16, bits ({ 0, 3, 7, 10, 12 }) },
    { "BOSSA NOVA",        "From Brazilian bossa nova",       16, bits ({ 0, 3, 6, 10, 13 }) },
    { "TRESILLO",          "Cuba and the Caribbean",           8, bits ({ 0, 3, 6 }) },
    { "CINQUILLO",         "From Cuban danzon",                8, bits ({ 0, 2, 3, 5, 6 }) },
    { "HABANERA",          "From Cuban contradanza",           8, bits ({ 0, 3, 4, 6 }) },
    { "BEMBE BELL",        "West African 12/8 bell",          12, bits ({ 0, 2, 4, 5, 7, 9, 11 }) },
    { "GAHU BELL",         "From Ewe music, Ghana",           16, bits ({ 0, 3, 6, 10, 14 }) },
    { "SHIKO",             "From West Africa",                16, bits ({ 0, 4, 6, 10, 12 }) },
    { "SOUKOUS",           "From Congolese soukous",          16, bits ({ 0, 3, 6, 10, 11 }) },
    { "DEMBOW",            "Reggaeton and dancehall snare",   16, bits ({ 3, 6, 11, 14 }) },
    { "BACKBEAT",          "Rock and pop snare",              16, bits ({ 4, 12 }) },
    { "FOUR ON THE FLOOR", "House and disco kick",            16, bits ({ 0, 4, 8, 12 }) },
};
constexpr int kNumRhythms = (int) (sizeof kRhythms / sizeof kRhythms[0]);
inline int countBits (uint64_t b) { int n = 0; for (; b; b &= b - 1) ++n; return n; }
// "Euclidean 3 in 8" when a rhythm is a turn of the even spread (0 = not)
inline int rhythmEuclid (const Rhythm& r)
{
    const int k = countBits (r.hits);
    for (int rot = 0; rot < r.steps; ++rot)
    {
        bool same = true;
        for (int i = 0; i < r.steps && same; ++i) same = euclidHit (k, r.steps, rot, i) == ((r.hits >> i & 1) != 0);
        if (same) return k;
    }
    return 0;
}
// [userrhythm] a saved rhythm, one text line "NAME;STEPS;PATTERN" (shared-standard proposal): PATTERN = one character
// per step, x hit, X accent, g ghost, . rest; lines starting with # are comments
struct UserRhythm { std::string name; int steps = 16; uint64_t hits = 0, acc = 0, ghost = 0; };
struct GenCustom { uint64_t hits[16] {}, acc[16] {}, ghost[16] {}; std::string name[16]; };   // a pattern's saved rhythms, by track
inline bool parseUserRhythm (const std::string& line, UserRhythm& r)
{
    if (line.empty() || line[0] == '#') return false;
    const auto a = line.find (';'); if (a == std::string::npos || a == 0) return false;
    const auto b = line.find (';', a + 1); if (b == std::string::npos) return false;
    r = {};
    r.name = line.substr (0, a);
    r.steps = std::atoi (line.substr (a + 1, b - a - 1).c_str());
    if (r.steps < 1 || r.steps > 64) return false;
    const std::string p = line.substr (b + 1);
    for (int i = 0; i < r.steps && i < (int) p.size(); ++i)
    {
        const char c = p[(size_t) i];
        if (c == 'x' || c == 'X') r.hits |= 1ull << i;
        if (c == 'X') r.acc |= 1ull << i;
        if (c == 'g') r.ghost |= 1ull << i;
    }
    return r.hits != 0;
}
inline std::string formatUserRhythm (const UserRhythm& r)
{
    std::string p;
    for (int i = 0; i < r.steps; ++i)
        p += (r.acc >> i & 1) ? 'X' : (r.hits >> i & 1) ? 'x' : (r.ghost >> i & 1) ? 'g' : '.';
    return r.name + ";" + std::to_string (r.steps) + ";" + p;
}
// one cycle of n steps: 0 rest, 1 hit, 2 accented hit, 3 ghost
enum { kGenRest = 0, kGenHit = 1, kGenAccent = 2, kGenGhost = 3 };
// accents / ghosts at all (ACCENT / GHOST, or a saved rhythm's own): the generator then owns the hits' velocity
inline bool genAccents (const Euclid& e) { return e.accent > 0 || (e.source == 1 && e.custom && e.accent == 0 && e.cacc != 0); }
inline bool genVelocity (const Euclid& e) { return genAccents (e) || e.ghost > 0 || (e.source == 1 && e.custom && e.ghost == 0 && e.cghost != 0); }
inline int genHits (const Euclid& e, int n)                          // the hits per cycle (HITS, or the rhythm's within n)
{
    const uint64_t within = n >= 64 ? ~0ull : ((1ull << n) - 1);
    if (e.source == 1 && e.custom) return countBits (e.chits & within);
    if (e.source == 1) { const auto& r = kRhythms[e.rhythm % kNumRhythms]; return countBits (r.hits & within); }
    return std::min (e.hits, n);
}
inline void genCycle (const Euclid& e, int n, uint8_t* out /* n */)
{
    if (n <= 0) return;
    const auto& rh = kRhythms[e.rhythm % kNumRhythms];
    int m = 0;
    const int k = genHits (e, n);
    for (int i = 0; i < n; ++i)
    {
        const int j = ((i - e.rotate) % n + n) % n;
        const uint64_t hm = e.source == 1 ? (e.custom ? e.chits : rh.hits) : 0;
        const bool h = e.source == 1 ? (j < 64 && (hm >> j & 1) != 0) : euclidHit (e.hits, n, e.rotate, i);
        out[i] = kGenRest;
        if (! h)
        {   // [userrhythm] a saved rhythm's own ghosts, unless GHOST is set
            if (e.source == 1 && e.custom && e.ghost == 0 && j < 64 && (e.cghost >> j & 1) != 0) out[i] = kGenGhost;
            continue;
        }
        if (e.accent > 0) out[i] = euclidHit (std::min (e.accent, k), k, 0, m) ? kGenAccent : kGenHit;
        else out[i] = e.source == 1 && e.custom && j < 64 && (e.cacc >> j & 1) != 0 ? kGenAccent : kGenHit;   // its own accents
        ++m;
    }
    if (e.ghost > 0)
    {
        int rests = 0;
        for (int i = 0; i < n; ++i) rests += out[i] == kGenRest;
        const int g = std::min (e.ghost, rests);
        for (int i = 0, q = 0; i < n && g > 0; ++i)
            if (out[i] == kGenRest) { if ((q * g) % rests < g) out[i] = kGenGhost; ++q; }
    }
}
// does hit i of cycle c roll? (by SEED: the same SEED gives the same rolls)
inline bool genRolls (const Euclid& e, int cycle, int i)
{
    if (e.roll <= 0) return false;
    uint32_t h = (uint32_t) e.seed * 2654435761u ^ (uint32_t) cycle * 40503u ^ (uint32_t) i * 2246822519u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (int) (h & 15u) < kRollChance16[e.roll];
}
// ---- [eucsq] THE EUCLIDEAN SQUEEZE (ours; docs/EUCLID_SQUEEZE.md) ------------------------------------------------
// A second euclidean cycle beside the hits of a generated track, felt like an accent: it moves one parameter (the drum's
// SQUEEZE, a pitch, a filter ...). Its own HITS / STEPS / ROTATE run on the track's step grid from the start (free of the
// track's loop, so 5 in 16 against 3 in 7 keeps turning); every one of its hits takes the WALK one level on. The level
// is a plain function of the grid index, so the same place in the song always gives the same level. A STRONG hit of the
// track puts the parameter there BEFORE it sounds; ghosts, rests and rolls leave it where it is.
// Stored per pattern per track in one 64-bit word (sp16appMove): bits 0..6 HITS (0 = off), 7..13 STEPS, 14..20 ROTATE,
// 21..23 WALK, 24..31 AMOUNT (-100..100, signed), 32..47 destination + 1 (0 = AUTO); 0 = never used.
enum Walk { kWalkOnOff = 0, kWalkTalk, kWalkUp, kWalkDown, kWalkZigzag, kWalkRandom, kNumWalks };
constexpr const char* kWalkNames[kNumWalks] = { "ON/OFF", "TALK", "UP", "DOWN", "ZIGZAG", "RANDOM" };
constexpr int kMoveMaxSteps = 64;
constexpr float kGhostTop = 50.0f / 127.0f;               // a hit at or below this velocity is a ghost (as captureRhythm)
struct Move
{
    uint8_t hits = 0, steps = 0, rotate = 0, walk = 0;
    int8_t amount = 0;
    int16_t dest = -1;                                    // mod::Dest id, -1 = AUTO
    uint16_t seed = 0;                                    // RANDOM: the generator's SEED (filled for the player)
    bool on() const { return hits > 0 && steps > 0 && amount != 0; }
    static Move first() { Move m; m.hits = 3; m.steps = 7; m.walk = kWalkTalk; m.amount = 100; return m; }
    static Move unpack (uint64_t v, int seed = 0)
    {
        Move m;
        m.steps = (uint8_t) std::min ((int) (v >> 7 & 0x7f), kMoveMaxSteps);
        m.hits = (uint8_t) std::min ((int) (v & 0x7f), (int) m.steps);
        m.rotate = (uint8_t) (m.steps > 0 ? (int) (v >> 14 & 0x7f) % m.steps : 0);
        m.walk = (uint8_t) ((v >> 21 & 7) % kNumWalks);
        m.amount = (int8_t) std::max (-100, std::min (100, (int) (int8_t) (uint8_t) (v >> 24 & 0xff)));
        m.dest = (int16_t) ((int) (v >> 32 & 0xffff) - 1);
        m.seed = (uint16_t) seed;
        return m;
    }
    uint64_t pack() const
    {
        if (steps == 0) return 0;
        return (uint64_t) (hits & 0x7f) | (uint64_t) (steps & 0x7f) << 7 | (uint64_t) (rotate & 0x7f) << 14 | (uint64_t) (walk & 7) << 21
               | (uint64_t) (uint8_t) amount << 24 | (uint64_t) (uint16_t) (dest + 1) << 32;
    }
};
// the level (0..1 of AMOUNT) the walk is on at grid index k of the track (k counts from its start)
inline float moveLevel (const Move& m, long k)
{
    if (! m.on() || k < 0) return 0.0f;
    if (m.walk == kWalkOnOff) return euclidHit (m.hits, m.steps, m.rotate, (int) (k % m.steps)) ? 1.0f : 0.0f;
    long c = k / m.steps * m.hits - 1;                                       // the walk's hits up to and with k, less one
    for (int i = 0, n = (int) (k % m.steps); i <= n; ++i) c += euclidHit (m.hits, m.steps, m.rotate, i);
    if (c < 0) return 0.0f;                                                   // (turned by ROTATE: at rest until its first hit)
    static constexpr float shape[4][5] = { { 0.0f, 0.42f, 0.70f, 0.42f, 0.85f }, { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f },
                                           { 1.0f, 0.75f, 0.5f, 0.25f, 0.0f }, { 0.0f, 1.0f, 0.25f, 0.75f, 0.5f } };
    if (m.walk < kWalkRandom) return shape[m.walk - 1][c % 5];
    uint32_t h = (uint32_t) m.seed * 2654435761u ^ (uint32_t) c * 2246822519u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (float) (h % 5u) * 0.25f;
}
// [polylong] LONG PATTERNS: a pattern holds up to kMaxSteps = 256 steps (16 bars). Steps 0..63 (bars 1-4) live in stock's
// StepData blob (PatternWords, kStockSteps per track: the layout stock reads and writes); steps 64..255 in our own block
// (ExtWords, allocated per used pattern in 4-bar pieces, ~150 KB each).
constexpr int kTracks = 16, kStockSteps = 64, kMaxSteps = 256, kWords = 38, kParamIds = 0x17;   // generic ids 0..0x16 (words 3..25)
constexpr int32_t kNoLock = -0x8000;
constexpr int kPpq = 96;                                  // master ticks per beat
constexpr int32_t kEmptyTrack = -127, kEmptyPos = -126, kNewFlags = 0xf;

constexpr double kOffsetBeats = 1.0 / 192.0;
constexpr int kOffsetMax = 47;                            // [check2] stock 1.60 emulator: knob ends -47 / +47 (track + step lock)

struct Meter                                              // stock: 4/4 only (setTimeSigniture is never called)
{
    int beatsPerBar = 4, beatUnit = 4;
    int stepsPerBeat() const { return beatUnit == 8 ? 2 : 4; }
    int stepsPerBar() const { return beatsPerBar * stepsPerBeat(); }
};

// ---- StepData words -------------------------------------------------------------------------------------------
inline bool stepOn (const int32_t* w) { return w[0] != kEmptyTrack; }
inline int32_t wordValue (int32_t word) { return (int32_t) ((uint32_t) word << 2) >> 10; }      // bits 8..29, signed
// of a > 32 s position (ids 0x10..0x12) only exists next to its lo word (ids 1..3): it adds no step of its own.
inline bool anyLock (const int32_t* w) { for (int k = 3; k < kWords; ++k) if (wordValue (w[k]) != kNoLock) return true; return false; }
// LOOP START / LENGTH (ids 1..3) as hi * 1411200 + lo, the hi part (v / 1411200, empty when 0) in the words of ids
// 0x10 / 0x11 / 0x12; stock reads the hi word's value only (its id byte stays whatever it was). Ours writes the same
// split, so a > 32 s lock plays the same on stock, and tags OUR hi words with id byte 0x40 | id (kPosHiTag): our 1.63
// DECAY / SUSTAIN locks also live in 0x11 / 0x12 (id byte 0x11 / 0x12). Read: a hi word tagged ours is a hi part; one
// tagged 0x10..0x12 (stock's, or a DECAY / SUSTAIN value) holding 1..kPosHiMax is taken too, and the voice drops it
// when the position lands past the sample's end (Voice::start: then it was a DECAY / SUSTAIN value, as before).
// Writing a position >= 32 s replaces that step's DECAY (LOOP START) / SUSTAIN (LENGTH) lock; a shorter one clears only
// a hi part of ours (and any for START: 0x10 is no lock of ours).
constexpr int32_t kPosHiUnit = 1411200, kPosHiMax = 8;          // 8 x 32 s: 64 s at up to 176.4 kHz
constexpr int kPosHiTag = 0x40;
inline int posHiId (int id) { return 0x10 + id - 1; }
inline int32_t paramGetRaw (const int32_t* w, int id) { return id >= 0 && id < kParamIds ? wordValue (w[3 + id]) : kNoLock; }
inline int32_t paramGet (const int32_t* w, int id)
{
    const int32_t lo = paramGetRaw (w, id);
    if (id >= 0x10 && id <= 0x12 && (w[3 + id] & 0xff) == (kPosHiTag | id)) return kNoLock;   // our hi part: part of the
                                                                    // position lock, no DECAY / SUSTAIN lock (pages, decode)
    if (id < 1 || id > 3 || lo == kNoLock || lo < 0 || (w[3 + id] & 0xff) != id) return lo;
    const int h = posHiId (id), tag = w[3 + h] & 0xff;
    const int32_t hi = tag == h || tag == (kPosHiTag | h) ? wordValue (w[3 + h]) : kNoLock;
    return hi >= 1 && hi <= kPosHiMax ? hi * kPosHiUnit + lo : lo;
}
inline void paramSetRaw (int32_t* w, int id, int32_t v, int tag = -1)
{
    if (id < 0 || id >= kParamIds) return;
    uint32_t x = (uint32_t) w[3 + id];
    x = (x & 0xc0000000u) | (((uint32_t) v & 0x3fffffu) << 8) | (uint32_t) ((tag < 0 ? id : tag) & 0xff);
    w[3 + id] = (int32_t) x;
}
inline void paramSet (int32_t* w, int id, int32_t v)
{
    if (id < 1 || id > 3) { paramSetRaw (w, id, v); return; }
    const int h = posHiId (id);
    if (v != kNoLock && v >= kPosHiUnit)                          // [pcm] stock's split, the hi word tagged ours
    {
        paramSetRaw (w, h, v / kPosHiUnit, kPosHiTag | h);
        paramSetRaw (w, id, v % kPosHiUnit);
        return;
    }
    paramSetRaw (w, id, v);
    const int tag = w[3 + h] & 0xff;
    if (tag == (kPosHiTag | h) || (id == 1 && wordValue (w[3 + h]) != kNoLock)) paramSetRaw (w, h, kNoLock);   // a stale hi part
}
// [midicc34] MIDI CC3 / CC4 step locks live in the FX lane words 26..37 of MIDI / AS-1 steps (lane j = CC3 PARAMETER
// show such a value after stock turns the track into SAMPLE. So a 0xff word is inert on stock playback. decodeTrack hands such a
// word on as ccLaneEncode (value) in StepParams::fxLane: outside the 22-bit lock range, so FX code reads it as no lock.
constexpr int kCcLaneId = 0xff;
constexpr int32_t kCcLaneBase = 0x10000000;           // = midi::kCcLaneBase (MidiCore.h)
inline int32_t ccLaneEncode (int32_t v) { return v == kNoLock ? kNoLock : kCcLaneBase + v; }
inline bool isCcLane (int32_t x) { return x >= kCcLaneBase - 0x200000 && x < kCcLaneBase + 0x200000; }
// [plugnotes] PLUGIN track note steps (ours, docs/PLUGINS.md section 2b). A PLUGIN track is a SAMPLE track to stock
// note words (0x80 NOTE, 0x81..0x83 intervals) there would play as PITCH cents and START / LOOP / LENGTH samples. So a
// PLUGIN note step keeps its root as a real PITCH lock (id 0, cents over the track's PITCH: root = 60 + cents / 100, the
// key the old PLUGIN steps already played), its velocity as the stock 7-bit VELOCITY (id 4) and its OFFSET (id 10), and
// our extras in words stock never reads on a sample track (ids 0x13..0x15: no stock reader, memory note
// sp16-stepdata-layout), tagged with id bytes of our own. Each holds 22 bits (never the empty pattern -0x8000):
//   id 0x13, tag 0xD3: the note-step marker + NOTE2..4 intervals (bits 0-20, 7 bits each, +64, 0 = OFF, -63..+63),
//                      bit 21 = the CH lock (the channels below apply; none = the track's CHANNEL, sp16xPluginCh)
//   id 0x14, tag 0xD4: bits 0-11 LENGTH in quarter steps (0 = the track's NOTE LENGTH), 12-15 / 16-19 the CLAP channel
//                      of note 1 / 2, 20-21 the low half of FINE
//   id 0x15, tag 0xD5: bits 0-11 velocity 1..4095 (12-bit, the plug-in's float; 0 = id 4's 7-bit value), 12-15 / 16-19
//                      the channel of note 3 / 4, 20-21 the high half of FINE
// FINE = -8..7 sixteenths of an OFFSET unit (1/192 beat): with OFFSET, a captured note replays within ~4 samples at 120.
// A step without the marker is an old PLUGIN step and plays exactly as before (key 60 + its PITCH, one step / HOLD).
constexpr int kPlugIvId = 0x13, kPlugLenId = 0x14, kPlugVelId = 0x15;
constexpr int kPlugIvTag = 0xC0 | kPlugIvId, kPlugLenTag = 0xC0 | kPlugLenId, kPlugVelTag = 0xC0 | kPlugVelId;
inline int32_t plugIvPack (const int8_t iv[3], bool chLock = false)
{
    uint32_t v = 0;
    for (int k = 0; k < 3; ++k) v |= (uint32_t) ((iv[k] < -63 ? -63 : iv[k] > 63 ? 63 : iv[k]) + 64) << (7 * k);   // never 0: not the empty pattern
    if (chLock) v |= 1u << 21;
    return (int32_t) (v << 10) >> 10;
}
inline void plugIvUnpack (int32_t v, int8_t iv[3]) { for (int k = 0; k < 3; ++k) iv[k] = (int8_t) ((int) (((uint32_t) v >> (7 * k)) & 127u) - 64); }
inline bool plugNoteStep (const int32_t* w) { return (w[3 + kPlugIvId] & 0xff) == kPlugIvTag && wordValue (w[3 + kPlugIvId]) != kNoLock; }
// a PLUGIN note step's extras, as one value
struct PlugStep
{
    bool note = false;
    int8_t iv[3] { 0, 0, 0 };
    int lenQ = 0;                         // 0 = the track's NOTE LENGTH
    uint8_t ch[4] { 0, 0, 0, 0 };          // CLAP channel per note (root first, then NOTE2..4), used with chLock
    bool chLock = false;                  // the step's CH lock: else every note plays on the track's CHANNEL
    int vel12 = 0;                        // 0 = none (the 7-bit VELOCITY lock)
    int fine = 0;                         // -8..7 sixteenths of an OFFSET unit
    bool extras() const { return lenQ != 0 || ch[0] || ch[1] || ch[2] || ch[3] || vel12 != 0 || fine != 0; }
};
constexpr int32_t kPlugWordMask = 0x3fffff;
// from the decoded values (wordValue / StepParams::lock) of ids 0x13..0x15; has = which words carry our tags (bits 0..2)
inline PlugStep plugFrom (int32_t iv, int32_t len, int32_t vel, unsigned has)
{
    PlugStep p;
    p.note = (has & 1u) != 0 && iv != kNoLock;
    if (! p.note) return p;
    plugIvUnpack (iv, p.iv);
    p.chLock = ((uint32_t) iv >> 21 & 1u) != 0;
    int f = 0;
    if ((has & 2u) && len != kNoLock)
    {
        const uint32_t x = (uint32_t) len & kPlugWordMask;
        p.lenQ = (int) (x & 0xfffu); p.ch[0] = (uint8_t) (x >> 12 & 15u); p.ch[1] = (uint8_t) (x >> 16 & 15u); f |= (int) (x >> 20 & 3u);
    }
    if ((has & 4u) && vel != kNoLock)
    {
        const uint32_t x = (uint32_t) vel & kPlugWordMask;
        p.vel12 = (int) (x & 0xfffu); p.ch[2] = (uint8_t) (x >> 12 & 15u); p.ch[3] = (uint8_t) (x >> 16 & 15u); f |= (int) (x >> 20 & 3u) << 2;
    }
    p.fine = f >= 8 ? f - 16 : f;
    return p;
}
inline unsigned plugTags (const int32_t* w)
{
    return ((w[3 + kPlugIvId] & 0xff) == kPlugIvTag ? 1u : 0u) | ((w[3 + kPlugLenId] & 0xff) == kPlugLenTag ? 2u : 0u) | ((w[3 + kPlugVelId] & 0xff) == kPlugVelTag ? 4u : 0u);
}
inline PlugStep plugRead (const int32_t* w)
{
    return plugFrom (wordValue (w[3 + kPlugIvId]), wordValue (w[3 + kPlugLenId]), wordValue (w[3 + kPlugVelId]), plugTags (w));
}
inline int32_t plugSigned (uint32_t x) { return (int32_t) (x << 10) >> 10; }          // 22-bit field -> signed value
// writes the marker word always, the other two only when they hold something (an unused one is emptied, its id kept)
inline void plugWriteWords (int32_t* w, const PlugStep& p)
{
    auto put = [w] (int id, int tag, int32_t v) { w[3 + id] = (int32_t) (((uint32_t) w[3 + id] & 0xc0000000u) | (((uint32_t) v & 0x3fffffu) << 8) | (uint32_t) tag); };
    auto clear = [w] (int id) { w[3 + id] = (int32_t) (((uint32_t) w[3 + id] & 0xc0000000u) | (((uint32_t) kNoLock & 0x3fffffu) << 8) | (uint32_t) id); };
    put (kPlugIvId, kPlugIvTag, plugIvPack (p.iv, p.chLock));
    const uint32_t f = (uint32_t) (p.fine < -8 ? -8 : p.fine > 7 ? 7 : p.fine) & 15u;
    const uint32_t len = (uint32_t) (p.lenQ < 0 ? 0 : p.lenQ > 4095 ? 4095 : p.lenQ);
    const uint32_t a = len | (uint32_t) (p.ch[0] & 15) << 12 | (uint32_t) (p.ch[1] & 15) << 16 | (f & 3u) << 20;
    const uint32_t vl = (uint32_t) (p.vel12 < 0 ? 0 : p.vel12 > 4095 ? 4095 : p.vel12);
    const uint32_t b = vl | (uint32_t) (p.ch[2] & 15) << 12 | (uint32_t) (p.ch[3] & 15) << 16 | (f >> 2) << 20;
    // a value equal to the empty pattern would read as "no word": only possible with LENGTH 0 + channel 8 / 15 + FINE 3
    // (velocity 0 likewise); then the length / velocity field takes 1 / its 7-bit value instead
    const uint32_t empty = (uint32_t) kNoLock & 0x3fffffu;
    if (a != 0) put (kPlugLenId, kPlugLenTag, plugSigned (a == empty ? a | 1u : a)); else clear (kPlugLenId);
    if (b != 0) put (kPlugVelId, kPlugVelTag, plugSigned (b == empty ? b | 1u : b)); else clear (kPlugVelId);
}
inline int32_t plugLen (const int32_t* w) { const auto p = plugRead (w); return p.note && p.lenQ > 0 ? p.lenQ : kNoLock; }
// root note <-> PITCH lock cents (trackCents = the track's own PITCH, PlaybackData pitchCent)
inline int plugRootOf (int32_t pitchLock, int trackCents) { return pitchLock == kNoLock ? 60 : 60 + (int) std::lround ((pitchLock - trackCents) / 100.0); }
inline int32_t plugPitchOf (int root, int trackCents) { return trackCents + (root - 60) * 100; }

inline void stepInit (int32_t* w)
{
    w[0] = kEmptyTrack; w[1] = kEmptyPos; w[2] = kNewFlags;
    for (int k = 3; k < kWords; ++k) w[k] = (int32_t) (0x3f800000u | (uint32_t) (k - 3));
    for (int k = 26; k < kWords; ++k) w[k] = (int32_t) (0x3f800000u | (uint32_t) ((k - 26) % 6));   // FX lanes, as most stock saves
}
inline void stepSetOn (int32_t* w, int track, int pos) { w[0] = track; w[1] = pos; }
// MIDI CC ids to their units for every word 2). 0 = our own writers that never set word 2 (generators, imports): a
// note, as before (stock's 0 means "no trigger", but no stock-made ON step carries 0).
inline bool stepNoteless (int32_t flags) { return flags != 0 && (flags & 4) == 0; }
inline void stepSetOff (int32_t* w) { w[0] = kEmptyTrack; w[1] = kEmptyPos; }

// RETRIGGER SPD ([stockrates] stock 1.60, docs/STOCK_RATES.md): a step lock (id 0xc) and MIDI CC 56 hold an index into
// fraction, so it never depended on the order. EMBER16 before 2.0 had another order (kOldRetrigSpeeds, RateFix.h); two of
// its lengths stock does not have: entries 9 and 10 here, kept for old projects only (the knob does not reach them). A lock
// on one is saved as stock's nearest entry (0) + PatternData sp16xRetrigLocks (Sequencer.h).
struct RetrigSpeed { const char* name; int perBeat, beats; };
constexpr int kRetrigStock = 9, kRetrigAll = 11;
constexpr RetrigSpeed kRetrigSpeeds[kRetrigAll] = { { "1/64", 16, 1 }, { "1/32T", 12, 1 }, { "1/32", 8, 1 }, { "1/16T", 6, 1 },
                                                    { "1/16", 4, 1 }, { "1/8T", 3, 1 }, { "1/8", 2, 1 }, { "1/4T", 3, 2 }, { "1/4", 1, 1 },
                                                    { "1/64T", 24, 1 }, { "1/128", 32, 1 } };
inline int retrigStep (int i, int d)                    // the knob: stock's entries; from 1/64T or 1/128 right = 1/64
{
    if (i >= kRetrigStock) return d > 0 ? std::min (d - 1, kRetrigStock - 1) : i;
    return std::max (0, std::min (kRetrigStock - 1, i + d));
}
// 16:16 fraction as stock stores it (retriggerSpeed, padQuantizeUnit): low half / high half = hits per beat.
inline double fractionBeats (int32_t f)
{
    const int lo = f & 0xffff, hi = (f >> 16) & 0xffff;
    return lo > 0 ? (double) (hi > 0 ? hi : 1) / lo : 0.0;
}
inline int32_t makeFraction (int perBeat, int beats = 1) { return (int32_t) (((uint32_t) beats << 16) | (uint32_t) perBeat); }

// Stock swing curve (see above): offset in beats for a pattern-relative time in beats.
inline double swingBeats (double t, int swingPercent)
{
    if (swingPercent <= 0) return 0.0;
    double f = t - std::floor (t);
    if (f > 0.5) f -= 0.5;                                 // the shape repeats every half beat
    const double tri = f <= 0.25 ? f / 3.0 : (0.5 - f) / 3.0;
    return tri * swingPercent / 100.0;
}

// One pattern's steps as stock stores them (16 tracks x 64 steps x 38 words), kept raw so a save writes back exactly
// what was read; edits change only the words they mean.
struct PatternWords
{
    int32_t w[kTracks * kStockSteps * kWords];
    int32_t* step (int t, int s) { return w + (t * kStockSteps + s) * kWords; }
    const int32_t* step (int t, int s) const { return w + (t * kStockSteps + s) * kWords; }
    void clear() { for (int i = 0; i < kTracks * kStockSteps; ++i) stepInit (w + i * kWords); }
    bool any() const { for (int i = 0; i < kTracks * kStockSteps; ++i) if (stepOn (w + i * kWords)) return true; return false; }
    bool anyOnTrack (int t) const { for (int s = 0; s < kStockSteps; ++s) if (stepOn (step (t, s))) return true; return false; }
};

// [polylong] steps kStockSteps.. of the 16 tracks (bars 5-16): n steps per track (a multiple of 64, up to 192), per
// track contiguous; grown in 4-bar pieces, the new steps stock-initialised (stepInit). Saved as our sp16appSteps.
struct ExtWords
{
    int n = 0;
    std::vector<int32_t> w;
    int32_t* step (int t, int s) { return w.data() + ((size_t) t * (size_t) n + (size_t) (s - kStockSteps)) * kWords; }
    const int32_t* step (int t, int s) const { return w.data() + ((size_t) t * (size_t) n + (size_t) (s - kStockSteps)) * kWords; }
    int steps() const { return kStockSteps + n; }                 // steps per track it covers
    void grow (int total)                                          // cover steps 0..total-1
    {
        int want = total - kStockSteps;
        if (want <= n) return;
        want = ((want + kStockSteps - 1) / kStockSteps) * kStockSteps;
        if (want > kMaxSteps - kStockSteps) want = kMaxSteps - kStockSteps;
        std::vector<int32_t> nw ((size_t) kTracks * (size_t) want * kWords);
        for (int t = 0; t < kTracks; ++t)
            for (int s = 0; s < want; ++s)
            {
                int32_t* d = nw.data() + ((size_t) t * (size_t) want + (size_t) s) * kWords;
                if (s < n) std::memcpy (d, w.data() + ((size_t) t * (size_t) n + (size_t) s) * kWords, sizeof (int32_t) * kWords);
                else stepInit (d);
            }
        w.swap (nw); n = want;
    }
    bool any() const { for (size_t i = 0; i < w.size(); i += kWords) if (stepOn (w.data() + i)) return true; return false; }
    // [lengthfix] a step on or a lock word anywhere (bars 5-16 of a pattern made shorter keep their locks when saved)
    bool anyData() const { for (size_t i = 0; i < w.size(); i += kWords) if (stepOn (w.data() + i) || anyLock (w.data() + i)) return true; return false; }
    bool anyOnTrack (int t) const { for (int s = 0; s < n; ++s) if (stepOn (step (t, kStockSteps + s))) return true; return false; }
};

// [polylong] POLYMETER / POLYRHYTHM (docs/SEQUENCER_METER.md): per-track RATE (ticks per step at kPpq) and phase RESET
// per pattern. The default (1/16, FREE) is the stock path, arithmetic unchanged.
struct Rate { const char* name; int ticks; bool triplet; };
constexpr Rate kRates[6] = { { "1/32", 12, false }, { "1/16T", 16, true }, { "1/16", 24, false },
                             { "1/8T", 32, true }, { "1/8", 48, false }, { "1/4", 96, false } };
constexpr int kRateDefault = 2;
inline int rateIndexOfTicks (int ticks) { for (int i = 0; i < 6; ++i) if (kRates[i].ticks == ticks) return i; return kRateDefault; }
// RESET: steps (16ths) between phase resets of every track, from the pattern start; 0 = FREE (run on), -1 = PATTERN
// (every pass), else 1 / 2 / 4 / 8 / 16 bars
struct Reset { const char* name; int bars; };
constexpr Reset kResets[7] = { { "FREE", 0 }, { "PATTERN", -1 }, { "1 BAR", 1 }, { "2 BARS", 2 }, { "4 BARS", 4 },
                               { "8 BARS", 8 }, { "16 BARS", 16 } };

// ---- what the engine plays ------------------------------------------------------------------------------------
// Per-step values handed to the voice with each trigger ([sequencer] agreed minimal signature, see Engine::start):
// raw step locks by stock param id (kNoLock = use the track's value) and the trigger velocity 0..1.
struct StepParams
{
    int32_t lock[kParamIds];
    int32_t flags;                                        // StepData word 2 (stock passes it to the voice)
    float velocity;
    int32_t fxLane[12];                                   // [fxframe] words 26..37: FX1/FX2 lock lanes (22-bit value, kNoLock = none)
    uint32_t modeBits;                                    // [locks] lock end modes (lockModeShift: 2 bits per word, 0 = STEP)
    int8_t mixLock[3];                                    // [midimixer] MIDI track MIXER locks VOLUME / PAN / SEND (wire 0..127, -1 none)
    uint8_t mixLatch;                                     // [midimixer] bit k: that lock is LATCH
    uint8_t plugNote;                                     // [plugnotes] bits 0..2: our words 0x13 / 0x14 / 0x15 (SeqCore plugTags)
};

struct StepPlay
{
    bool on;
    int16_t offset;                                       // OFFSET units (kOffsetBeats)
    int8_t fine;                                          // [plugnotes] + sixteenths of an OFFSET unit (PLUGIN note steps)
    int16_t retrigCount;                                  // total hits, >= 1
    int8_t prob;                                          // [pads] 1.61 probability / condition (PadCore.h), 0 = always
    double retrigBeats;                                   // interval between hits
    StepParams params;
};

struct TrackPlay
{
    int lengthSteps = 16;                                 // stock: = the pattern Length for every track
    int ticksPerStep = kPpq / 4;                          // stock: 1/16 for every track
    bool mute = false;
    int startStep = 0;                                    // [polylong] the track's loop = steps start .. start + length - 1
    bool mfxOff = false;                                  // [freeze] per-pattern MIDI FX OFF: this pattern's steps skip the chain
    Move move;                                            // [eucsq] its euclidean squeeze (default: none)
};

// [scenecut] what takes effect together with a queued pattern, at its hand-over frame (Engine.h SceneHandover: the
// new settings of the tracks whose sample changes with the scene). Built and freed off the audio thread; immutable once
// queued, so a copied snapshot (Freeze) may share it.
struct SnapExtra { virtual ~SnapExtra() = default; };

struct PatternSnap
{
    int scene = 0, pattern = 0;
    int length = 16;                                      // the pattern Length (steps) = the loop the transport follows
    bool stopMark = false;                                // [songx] follow STOP: queued, it ends the transport at the pass end
    int resetSteps = 0;                                   // [polylong] phase RESET every this many 16ths (0 = FREE)
    bool bounceOnStop = false;   // [patmute] a follow hand-over: taken by a STOPPED engine it is put back at once (no mute memory)
    double tempoAt = 0.0;        // [scenecut] the BPM from this pattern's hand-over on (scene / section BPM; 0 = keep)
    std::shared_ptr<const SnapExtra> extra;               // [scenecut] (nullptr = nothing)
    TrackPlay track[kTracks];
    StepPlay step[kTracks][kMaxSteps];
};

// the track (a note), then the knob's value returns (a jump, applied on stock's message thread). That is STEP, the
// default. Ours per lock: LATCH = the value stays through unlocked notes until the next lock of that parameter on the
// track, or until the transport stops / starts or the pattern changes (then the knob's value); RING = as STEP for the
// live input, but the effect's tail keeps ringing with the locked values (FX lanes: a second unit runs the tail).
// Modes exist for the FX1 / FX2 lanes (words 26..37) and the mixer locks VOLUME / PAN (words 16..17, ids 0xd / 0xe;
// LATCH only; SEND AMOUNT locks are not played yet, so no modes); every other lock acts at its note (per voice) and has no mode. Kept in our own PatternData
// property sp16appLockModes (stock ignores it; the re-save sidecar keeps it); a stock edit of the lock leaves it STEP
// in stock and ours keeps the mode until the lock is removed.
enum LockMode : uint8_t { kModeStep = 0, kModeLatch = 1, kModeRing = 2 };
inline int lockModeShift (int word)                       // bit position in StepParams::modeBits, -1 = no modes for it
{
    if (word >= 26 && word < 38) return (word - 26) * 2;              // FX lanes 0..11
    if (word >= 16 && word <= 18) return 24 + (word - 16) * 2;        // VOLUME / PAN / SEND AMOUNT (ids 0xd..0xf)
    return -1;
}
constexpr bool kRingBuilt = true;                         // RING: the FX host's tail unit (fx/FxHost.h)
inline bool lockModeAllowed (int word, int mode)
{
    if (mode == kModeStep) return true;
    const int sh = lockModeShift (word);
    return sh >= 0 && word != 18 && (mode == kModeLatch || (mode == kModeRing && kRingBuilt && word >= 26));   // SEND: plays no lock yet
}
inline int lockModeOf (uint32_t bits, int word) { const int sh = lockModeShift (word); return sh < 0 ? 0 : (int) (bits >> sh & 3u); }
inline const char* lockModeName (int m) { return m == kModeLatch ? "LATCH" : m == kModeRing ? "RING" : "STEP"; }
// one stored mode: step (8 bits), track (4), word (6), mode (2) packed in a uint32 (sorted lists, no allocation per step)
inline uint32_t lockModeKey (int t, int s, int word) { return ((uint32_t) (s & 0xff) << 10) | ((uint32_t) (t & 15) << 6) | (uint32_t) (word & 63); }
inline uint32_t lockModeEntry (int t, int s, int word, int mode) { return lockModeKey (t, s, word) << 2 | (uint32_t) (mode & 3); }
inline int lockModeEntryStep (uint32_t e) { return (int) (e >> 12 & 0xff); }
inline int lockModeEntryTrack (uint32_t e) { return (int) (e >> 8 & 15); }
inline int lockModeEntryWord (uint32_t e) { return (int) (e >> 2 & 63); }

// Track SequencerData defaults (per scene/track) used where a step has no lock.
// [pads] prob = the track's probability default (1.61 TRK_PROB, 0..44): not in the .prj (stock has no slot; kept in
// memory like 1.61; UNVERIFIED whether to persist it in our sidecar).
struct TrackSeqDefaults { int retrigCount = 1; int32_t retrigSpeed = makeFraction (8); int offset = 0; int prob = 0; };

// Decode one track's raw step words into playable steps (UI thread). [polylong] n steps (contiguous words).
inline void decodeTrack (const int32_t* words /* n * kWords */, const TrackSeqDefaults& d, StepPlay* out, int n = kStockSteps)
{
    for (int s = 0; s < n; ++s)
    {
        const int32_t* w = words + s * kWords;
        StepPlay& p = out[s];
        p.on = stepOn (w);
        const int32_t off = paramGet (w, 10), cnt = paramGet (w, 0xb), spd = paramGet (w, 0xc);
        p.offset = (int16_t) (off == kNoLock ? d.offset : off);
        p.retrigCount = (int16_t) (cnt == kNoLock ? d.retrigCount : cnt < 1 ? 1 : cnt);
        double rb = spd == kNoLock ? fractionBeats (d.retrigSpeed)
                  : spd >= 0 && spd < ((w[3 + 0xc] & 0xff) == 0xc ? kRetrigAll : kRetrigStock) ? (double) kRetrigSpeeds[spd].beats / kRetrigSpeeds[spd].perBeat : 0.125;
        p.retrigBeats = rb > 0.0 ? rb : 0.125;
        p.prob = (int8_t) pads::probEffective (paramGet (w, 0x16), d.prob);      // [pads] word 25
        for (int i = 0; i < kParamIds; ++i) p.params.lock[i] = (w[3 + i] & 0xff) == (kPosHiTag | i) ? kNoLock : paramGet (w, i);   // [pcm] our hi parts are no locks
        p.params.flags = w[2];
        p.params.modeBits = 0;                                                            // [locks] filled by the sequencer
        p.params.mixLock[0] = p.params.mixLock[1] = p.params.mixLock[2] = -1; p.params.mixLatch = 0;   // [midimixer] filled by the sequencer
        p.params.plugNote = (uint8_t) plugTags (w);                                     // [plugnotes]
        p.fine = (int8_t) ((p.params.plugNote & 1u) ? plugRead (w).fine : 0);               // [plugnotes] FINE: sub-OFFSET time
        for (int i = 0; i < 12; ++i)                                                      // [fxframe]
            p.params.fxLane[i] = (w[26 + i] & 0xff) == kCcLaneId ? ccLaneEncode (wordValue (w[26 + i])) : wordValue (w[26 + i]);   // [midicc34]
        // passes id 4 to the voice). No value = 127.
        const int32_t v = p.params.lock[4];
        p.params.velocity = v == kNoLock ? 1.0f : (float) (v < 0 ? 0 : v > 127 ? 127 : v) / 127.0f;
    }
}

// ---- [polylong] a track's grid: grid index k (k = 0 at the track's phase origin) -> time and step ---------------
// FREE: time = k x stepBeats, step = start + k % length (the stock arithmetic). RESET every R beats: the grid restarts
// at every multiple of R (nSeg grid points per segment; a point at or past the segment end is not played).
struct TrackGrid
{
    double stepBeats = 0.25, resetBeats = 0.0;
    long nSeg = 0;
    int len = 16, start = 0;
    TrackGrid (const TrackPlay& tr, int patLen, int resetSteps)
    {
        len = tr.lengthSteps > 0 ? tr.lengthSteps : patLen;
        if (len < 1) len = 1;
        start = tr.startStep > 0 ? tr.startStep : 0;
        stepBeats = (double) tr.ticksPerStep / kPpq;
        const int rs = resetSteps < 0 ? patLen : resetSteps;
        if (rs > 0) { resetBeats = rs / 4.0; nSeg = (long) std::ceil (resetBeats / stepBeats - 1e-9); if (nSeg < 1) nSeg = 1; }
    }
    static long floorDiv (long a, long b) { const long q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }
    long local (long k) const { return nSeg > 0 ? k - floorDiv (k, nSeg) * nSeg : k; }      // index inside its segment
    double timeOf (long k) const
    {
        if (nSeg <= 0) return (double) k * stepBeats;
        const long seg = floorDiv (k, nSeg);
        return (double) seg * resetBeats + (double) (k - seg * nSeg) * stepBeats;
    }
    int stepOf (long k) const { const long j = local (k); return start + (int) (((j % len) + len) % len); }
    long indexAt (double r, double eps = 0.0) const            // the last grid index at or before r (beats from origin)
    {
        if (nSeg <= 0) return (long) std::floor (r / stepBeats + eps);
        const long seg = (long) std::floor (r / resetBeats);
        long j = (long) std::floor ((r - (double) seg * resetBeats) / stepBeats + eps);
        if (j > nSeg - 1) j = nSeg - 1;
        if (j < 0) j = 0;
        return seg * nSeg + j;
    }
};
// the step a track is on, `phase` beats after its phase origin (UI: Engine::trackPhaseBeats; tests)
inline int trackStepAt (double phase, const TrackPlay& tr, int patLen, int resetSteps)
{
    const TrackGrid g (tr, patLen, resetSteps);
    return g.stepOf (g.indexAt (phase, 1e-9));
}
// swing of grid point k on a track: 1/16 = stock's curve on pattern time (unchanged); other straight rates = the same
// shape on the track's own grid (its odd steps late by swing x stepBeats / 3, as stock's off-16ths); triplets straight
inline double trackSwingBeats (const TrackGrid& g, int ticksPerStep, long k, double rel, int swing)
{
    if (ticksPerStep == kPpq / 4) return swingBeats (rel, swing);
    if (swing <= 0 || kRates[rateIndexOfTicks (ticksPerStep)].triplet) return 0.0;
    return (g.local (k) & 1) != 0 ? g.stepBeats / 3.0 * swing / 100.0 : 0.0;
}

// ---- the clock: one master position, events placed by time ----------------------------------------------------
// [merge] probPct = the step's percentage probability (1.61 10..90 %, 100 = none): rolled by the engine together with
// the LFO PROBABILITY (mod::Bus::stepGate). retrig = a repeat of the step before it (follows that step's roll).
// [patmute] fresh = collected after this block's pattern hand-over (Clock::adoptAt): it plays with the new pattern's mutes
// [eucsq] level = where the track's euclidean squeeze stands at this step (0..1; 0 on a track without one)
struct Event { int track; int sampleOffset; const StepParams* params; int probPct = 100; bool retrig = false; bool fresh = false; int step = -1; const Move* move = nullptr; float level = 0.0f; };   // [quantfx3] step index

class Clock
{
public:
    static constexpr int kMaxEvents = 64;

    // Audio thread. Plays the next n samples of `pat` at `samplesPerBeat`. A pattern change waits for the end of the
    // current pass (stock queues it to the pattern end): `queued` is taken over there and `adopted` is set.
    // Fills ev (sorted by sampleOffset) and returns the count.
    int advance (int n, double samplesPerBeat, int swing, const PatternSnap*& pat, const PatternSnap*& queued,
                 bool& adopted, Event* ev)
    {
        adopted = false;
        adoptAt = -1; int adoptIdx = kMaxEvents;                       // [patmute]
        if (pat == nullptr) return 0;
        int ne = 0;
        double done = 0.0, remaining = n;
        while (remaining > 1e-9)
        {
            const double passEnd = passStart + pat->length / 4.0;      // stock: Length is in 16ths
            if (queued != nullptr && ! queued->stopMark && quantUnitBeats > 0.0)   // [system] PATTERN QUANTIZE STEP / BAR ([songx] STOP: pass end)
            {
                const double rel = abs - passStart;
                const double at = passStart + std::ceil (rel / quantUnitBeats - 1e-9) * quantUnitBeats;
                if (at < passEnd - 1e-9 && at <= abs + 1e-9)            // on a boundary now: the new pattern takes over,
                {                                                       // same place in the bar (UNVERIFIED: stock's place)
                    const double newLen = queued->length / 4.0;
                    const double pos = newLen > 0.0 ? std::fmod (rel, newLen) : 0.0;
                    pat = queued; queued = nullptr; adopted = true;
                    passStart = abs - pos; phaseRef = passStart; cancelRetrigs(); markPass();
                    adoptAt = (int) (done + 1e-6); adoptIdx = ne;              // [patmute]
                    continue;
                }
                if (at < passEnd - 1e-9 && (at - abs) * samplesPerBeat < remaining)   // stop this span at the boundary
                {
                    const double span = (at - abs) * samplesPerBeat;
                    ne = collect (pat, abs, at, done, samplesPerBeat, swing, ev, ne);
                    done += span; remaining -= span; abs = at;
                    continue;
                }
            }
            const double toEnd = (passEnd - abs) * samplesPerBeat;
            const double span = toEnd > 1e-9 && toEnd < remaining ? toEnd : remaining;
            const double b1 = abs + span / samplesPerBeat;
            ne = collect (pat, abs, b1, done, samplesPerBeat, swing, ev, ne);
            done += span; remaining -= span;
            abs = b1;
            if (abs >= passEnd - 1e-9)                                  // end of the pass
            {
                abs = passEnd;
                passStart = passEnd;
                ++loops;
                if (queued != nullptr && queued->stopMark)              // [songx] follow STOP: nothing after this pass
                {
                    pat = queued; queued = nullptr; adopted = true; phaseRef = passStart; cancelRetrigs(); markPass();
                    stopHit = true;
                    break;
                }
                if (queued != nullptr)
                {
                    pat = queued; queued = nullptr; adopted = true; phaseRef = passStart; cancelRetrigs(); markPass();
                    adoptAt = (int) (done + 1e-6); adoptIdx = ne;              // [patmute]
                }
            }
        }
        for (int i = adoptIdx; i < ne; ++i) ev[i].fresh = true;          // [patmute] before the sort (stable: old ones first)
        sortEvents (ev, ne);
        return ne;
    }

    // [system] UTILITY PATTERN QUANTIZE: where a queued pattern takes over. 0 = at the pattern end (PATTERN, as
    // before), else every `beats` (STEP = 0.25, BAR = 4) from the start of the current pass. Audio thread.
    double quantUnitBeats = 0.0;
    // [patmute] the frame of the last advance() at which a queued pattern took over (-1 none; a follow STOP: -1), and
    // how many frames from now the queued pattern `q` would take over (same rules as advance; -1 none queued)
    int adoptAt = -1;
    // [midifx] MIDI FX SHIFT earlier: beats (<= 0) every step of track t plays early (as a negative OFFSET; audio thread)
    double trackShift[kTracks] {};
    double framesToHandover (const PatternSnap* pat, const PatternSnap* q, double samplesPerBeat) const
    {
        if (pat == nullptr || q == nullptr) return -1.0;
        const double passEnd = passStart + pat->length / 4.0;
        if (! q->stopMark && quantUnitBeats > 0.0)
        {
            const double at = passStart + std::ceil ((abs - passStart) / quantUnitBeats - 1e-9) * quantUnitBeats;
            if (at < passEnd - 1e-9) return std::max (0.0, (at - abs) * samplesPerBeat);
        }
        return std::max (0.0, (passEnd - abs) * samplesPerBeat);
    }

    double positionBeats() const { return abs - passStart; }           // inside the current pass
    double positionSteps() const { return positionBeats() * 4.0; }
    // Jump to a position (PLAY from a position, MIDI song position): s = 16ths from the song / pattern start, not
    // wrapped. [polylong] the pass position is s wrapped to the pattern; every track's phase follows s itself, so a
    // 12-step track is where it would be after s 16ths of play (phase-exact with the sync source). s inside the
    // pattern = as before (phase origin at the pattern start).
    void setPositionSteps (double s, int length)
    {
        const double len = length > 0 ? length : 16;
        double w = std::fmod (s, len); if (w < 0.0) w += len;
        abs = w / 4.0; passStart = 0.0;
        phaseRef = s >= 0.0 && s < len ? 0.0 : (w - s) / 4.0;
        cancelRetrigs();
    }
    // [polylong] a phase PULL (Ableton Link / Pro DJ Link beat lock): the pass position becomes s (16ths, wrapped to the
    // pattern, the nearest way); the master position moves by that difference and every track moves with it (their
    // own phases kept: a polymeter survives the sync corrections).
    void pullPositionSteps (double s, int length)
    {
        const double len = length > 0 ? length : 16, lenB = len / 4.0;
        double d = s - positionSteps();
        d -= len * std::floor (d / len + 0.5);
        abs += d / 4.0;
        while (abs < passStart - 1e-12) passStart -= lenB;
        while (abs >= passStart + lenB) passStart += lenB;
    }
    double phaseBeats() const { return abs - phaseRef; }            // [polylong] beats since every track's step 0 (UI)
    void reset (double startSteps = 0.0) { abs = startSteps / 4.0; passStart = phaseRef = 0.0; loops = passBase = 0; stopHit = false; cancelRetrigs(); }
    long loopCount() const { return loops; }
    bool takeStopHit() { const bool h = stopHit; stopHit = false; return h; }   // [songx] audio thread
    void markPass() { passBase = loops; }                 // [pads] probability: this pass counts as the first
    void cancel() { cancelRetrigs(); }
    // A live edit replaced the snapshot: running retriggers point into the old one, move them to the same step.
    void rebind (const PatternSnap* from, const PatternSnap* to)
    {
        if (from == nullptr || to == nullptr) { cancelRetrigs(); return; }
        const char* b0 = reinterpret_cast<const char*> (from);
        for (auto& r : retrig)
            if (r.left > 0)
            {
                const char* q = reinterpret_cast<const char*> (r.params);
                if (q >= b0 && q < b0 + sizeof (PatternSnap))
                    r.params = reinterpret_cast<const StepParams*> (reinterpret_cast<const char*> (to) + (q - b0));
                else r.left = 0;
            }
    }

    // The step track t is on now (its own length, rate, start and the pattern's RESET, from the one master position).
    int trackStep (const PatternSnap& p, int t) const { return trackStepAt (abs - phaseRef, p.track[t], p.length, p.resetSteps); }

    // [striprows] touch strip USER rows SEQUENCE > RETRIGGER CNT / SPD on track t (-1 none), for the steps that fire while the
    // strip is touched; count 0 / speed -1 = the step's own. Audio thread, before advance().
    void stripRetrig (int t, int count, int spd)
    {
        stripTrack = count > 0 || spd >= 0 ? t : -1; stripCount = count;
        stripBeats = spd >= 0 && spd < kRetrigStock ? (double) kRetrigSpeeds[spd].beats / kRetrigSpeeds[spd].perBeat : 0.0;
    }

private:
    int stripTrack = -1, stripCount = 0; double stripBeats = 0.0;           // [striprows]
    double abs = 0.0;                                     // master position (beats since start / last jump)
    double passStart = 0.0;                               // where the current pass of the pattern began
    double phaseRef = 0.0;                                // where every track's step 0 is (start, jump, pattern change)
    bool stopHit = false;                                 // [songx]
    long loops = 0, passBase = 0;                         // [pads] passes since PLAY / pattern change = loops - passBase
    pads::XorShift rng;                                   // [pads] probability rolls (audio thread)
    struct Retrig { int left = 0; double next = 0.0, interval = 0.0; const StepParams* params = nullptr; };
    Retrig retrig[kTracks];

    void cancelRetrigs() { for (auto& r : retrig) r.left = 0; }

    int collect (const PatternSnap* p, double b0, double b1, double sampleBase, double spb, int swing, Event* ev, int ne)
    {
        for (int t = 0; t < kTracks; ++t)
        {
            const auto& tr = p->track[t];
            auto& r = retrig[t];
            if (tr.ticksPerStep == kPpq / 4 && tr.startStep == 0 && p->resetSteps == 0)
            {   // the stock path (1/16, FREE, from step 0): arithmetic as before ([multicore] bit-identity)
            const int len = tr.lengthSteps > 0 ? tr.lengthSteps : p->length;
            const double stepBeats = (double) tr.ticksPerStep / kPpq;
            // Every grid point k has one event time (grid + swing + offset); [b0, b1) ranges partition time, so each
            // step fires exactly once. Offset + swing are bounded, so `reach` grid points either side suffice.
            // A step 0 with a negative offset lands before its pass: at the start it is in the past (stock wraps it
            // to the pattern end, which is where the next pass's step 0 plays it).
            const long reach = (long) std::ceil ((kOffsetMax * kOffsetBeats + 1.0 / 12.0) / stepBeats) + 1;
            const long kFirst = (long) std::floor ((b0 - phaseRef) / stepBeats) - reach;
            const long kLast = (long) std::floor ((b1 - phaseRef) / stepBeats) + reach
                               + (trackShift[t] != 0.0 ? (long) std::ceil (-trackShift[t] / stepBeats) + 1 : 0);   // [midifx]
            for (long k = kFirst < 0 ? 0 : kFirst; k <= kLast; ++k)
            {
                const int s = (int) (k % len);
                const StepPlay& sp = p->step[t][s];
                if (! sp.on || tr.mute) continue;
                const double grid = phaseRef + (double) k * stepBeats;
                double rel = grid - passStart;                       // swing follows the pass (stock: pattern time)
                double at = grid + swingBeats (rel, swing) + (sp.offset + sp.fine / 16.0) * kOffsetBeats;   // [plugnotes] + FINE
                if (trackShift[t] != 0.0) at += trackShift[t];                // [midifx]
                if (at < b0 || at >= b1) continue;
                fire (t, sp, at, b0, sampleBase, spb, ev, ne, r, s, tr.move, k);
            }
            }
            else
            {   // [polylong] own rate / start / RESET (TrackGrid)
                const TrackGrid g (tr, p->length, p->resetSteps);
                const double reachB = kOffsetMax * kOffsetBeats + std::max (1.0 / 12.0, g.stepBeats / 3.0) + g.stepBeats - trackShift[t];   // [midifx] - shift
                const long kFirst = g.indexAt (b0 - phaseRef - reachB), kLast = g.indexAt (b1 - phaseRef + reachB) + 1;
                for (long k = kFirst < 0 ? 0 : kFirst; k <= kLast; ++k)
                {
                    const double gt = g.timeOf (k);
                    if (g.nSeg > 0 && g.local (k) * g.stepBeats >= g.resetBeats - 1e-9) continue;   // cut by the reset
                    const int s = g.stepOf (k);
                    if (s >= kMaxSteps) continue;
                    const StepPlay& sp = p->step[t][s];
                    if (! sp.on || tr.mute) continue;
                    const double grid = phaseRef + gt;
                    double at = grid + trackSwingBeats (g, tr.ticksPerStep, k, grid - passStart, swing) + (sp.offset + sp.fine / 16.0) * kOffsetBeats;
                    if (trackShift[t] != 0.0) at += trackShift[t];            // [midifx]
                    if (at < b0 || at >= b1) continue;
                    fire (t, sp, at, b0, sampleBase, spb, ev, ne, r, s, tr.move, g.local (k));
                }
            }
            while (r.left > 0 && r.next < b1)
            {
                if (r.next >= b0 && ne < kMaxEvents) ev[ne++] = { t, sampleAt (r.next, b0, sampleBase, spb), r.params, 100, true };
                r.next += r.interval; --r.left;
            }
        }
        return ne;
    }

    void fire (int t, const StepPlay& sp, double at, double b0, double sampleBase, double spb, Event* ev, int& ne, Retrig& r, int step, const Move& mv, long k)
    {
        // [pads] trig conditions (1ST, !1S, A:B) gate here; [merge] percentages go to the engine (one roll with
        // the LFO PROBABILITY, mod::Bus::stepGate)
        const int pc = sp.prob >= 1 && sp.prob <= 7 ? pads::kProbPct[sp.prob - 1] : 100;
        if (pc == 100 && sp.prob != 0 && ! pads::probFires (sp.prob, loops - passBase, rng.next())) return;
        if (ne < kMaxEvents) ev[ne++] = { t, sampleAt (at, b0, sampleBase, spb), &sp.params, pc, false, false, step, mv.on() ? &mv : nullptr, moveLevel (mv, k) };   // [eucsq]
        const bool sr = t == stripTrack;                                    // [striprows] the touch strip's RETRIGGER rows win
        const double rb = sr && stripBeats > 0.0 ? stripBeats : sp.retrigBeats;
        r.left = stepNoteless (sp.params.flags) ? 0 : (sr && stripCount > 0 ? stripCount : (int) sp.retrigCount) - 1;
        r.interval = rb; r.next = at + rb; r.params = &sp.params;
    }

    static int sampleAt (double at, double b0, double sampleBase, double spb)
    {
        const double s = sampleBase + (at - b0) * spb;
        return s < 0.0 ? 0 : (int) (s + 1e-6);          // float error must not move a hit a sample early
    }

    static void sortEvents (Event* ev, int n)
    {
        for (int i = 1; i < n; ++i)
            for (int j = i; j > 0 && ev[j].sampleOffset < ev[j - 1].sampleOffset; --j) { Event x = ev[j]; ev[j] = ev[j - 1]; ev[j - 1] = x; }
    }
};

// Single-producer (UI) / single-consumer (audio) pointer handoff without allocation on the audio side: the UI
// publishes a snapshot, the audio thread takes it; snapshots the audio thread drops go back through `retired`, which
// the UI drains (and frees or reuses) on its timer.
template <typename T, int N = 16>
struct Handoff
{
    std::atomic<T*> slot { nullptr };
    std::atomic<T*> retired[N] {};
    // UI: returns a snapshot that was never taken (replaced before the audio thread saw it), or nullptr
    T* publish (T* p) { return slot.exchange (p); }
    T* take() { return slot.load (std::memory_order_relaxed) == nullptr ? nullptr : slot.exchange (nullptr); }   // audio ([optaudio] a plain read while nothing came)
    bool retire (T* p)                                               // audio; false = ring full (caller keeps it)
    {
        for (auto& r : retired) { T* e = nullptr; if (r.compare_exchange_strong (e, p)) return true; }
        return false;
    }
    template <typename F> void drain (F free) { for (auto& r : retired) if (r.load (std::memory_order_relaxed) != nullptr) if (T* p = r.exchange (nullptr)) free (p); }   // UI
};
}
