// [mod] Our 1.63 modulation destinations: one table of every target the track LFO (DEST 1 / DEST 2), the envelope
// (ENV DEST) and aftertouch (AFTERTOUCH SETTING) can drive, with stock / 1.63 ids so saved projects keep their meaning.
// Plain C++ (no JUCE): used by the audio thread (kind lookups) and the pages (names, list order). Read-only data.
//
// SP16_1.63_GUIDE.md section 19, sp16-grain-v2 notes):
//   0 NONE | 10..13 PITCH START LOOP START LENGTH | 20..23 VELOCITY ATTACK HOLD RELEASE | 30..32 VOLUME PAN SEND
//   33 PROBABILITY, 34 MUTE (1.63 TRIG group) | 35 DECAY, 36 SUSTAIN (1.63 AMP ENVELOPE group)
//   37..42 GRAIN SCATTER SCAN SIZE DENSITY SPRAY SPREAD (1.63 GRAIN group; reserved here, the GRAIN agent consumes them)
//   [wave] 43..48 WAVE POSITION SCAN (45 FRAME SIZE: reserved, never listed / routed) MORPH DETUNE TONE (ours, new)
//   100*(slot+1) + off: FX1 / FX2 / FX3, off 0..55 stock effects, 56..61 REVERB, 62..67 TAPE ECHO, [merge] 68..94
//   RING MOD / TREMOLO / AUTO PAN / AUTO WAH / LIMITER (fx/Mod.h)
//   1000+ MIDI NOTE / CC1 / CC2 (MIDI tracks; not handled here, kept untouched)
// Stock offsets per effect (LFO_FX_DEST_PLAN.md 1b; checked anchors: 125 = FX1 DELAY MIX RATIO, 327 = FX3 LO-FI
// REDUCTION): CHORUS 0-4, FLANGER 5-10, 2BAND 11-16, MMF 17-21, DELAY 22-25, LO-FI 26-31, COMP 32-37, DIST 38-43,
// PHASER 44-49, DUCKER 50-55 (one hidden). The parameter order inside an effect follows stock's LFO list strings
// order inside every effect (only the two anchors above are confirmed), and which DUCKER offset is the hidden one
// (we take 54).
//   [fxapps] 400..999: one-file effects (fx/FxDef.h: 400 + 36 * (uid - 1) + 12 * slot + k), names from their Def
#pragma once
#include <cstdio>
#include <cstring>
#include "../fx/FxDef.h"                                 // [fxapps]

namespace mod
{
enum Kind : unsigned char
{
    KNone = 0,
    KNote,        // read when a note starts (START, LOOP START, LENGTH, VELOCITY, ATTACK, HOLD, RELEASE)
    KPitch,       // continuous, cents
    KMix,         // continuous: VOLUME / PAN (voice gain); SEND goes to the FX frame (FX framework owns the send)
    KTrig,        // PROBABILITY / MUTE (step gate)
    KDecay,       // AMP DECAY / SUSTAIN (our envelope extra)
    KFx,          // FX1/FX2/FX3 parameter -> FX frame
    KGrain,       // GRAIN knob -> FX frame (the GRAIN agent reads its range)
    KMidi,        // MIDI track destinations (not ours)
    KWave         // [wave] WAVE knob -> the ext frame (Voice.h renderWave); after KMidi so older kinds keep their numbers
};

enum Dest : int
{
    None = 0, Pitch = 10, Start = 11, LoopStart = 12, Length = 13,
    Velocity = 20, Attack = 21, Hold = 22, Release = 23,
    Volume = 30, Pan = 31, Send = 32,
    Prob = 33, Mute = 34, Decay = 35, Sustain = 36,
    GrainFirst = 37, GrainLast = 42,
    WaveFirst = 43, WaveFrameSize = 45, WaveLast = 48,           // [wave]
    FxFirst = 100, FxLast = 397
};

// FX effects in offset order (first offset, count) and their LFO-list display order (alphabetical, as stock lists
// them, REVERB and TAPE ECHO after PHASER as in 1.63)
struct FxEffect { const char* name; const char* abbr; int first, count; const char* params[6]; const char* pabbr[6]; };
inline const FxEffect* fxEffects (int& n)
{
    static const FxEffect e[] = {
        { "2BAND EQ", "Eq", 11, 6, { "B1 Q", "B1 FREQUENCY", "B1 GAIN", "B2 Q", "B2 FREQUENCY", "B2 GAIN" },
                                   { "1Q", "1Frq", "1Gn", "2Q", "2Frq", "2Gn" } },
        { "CHORUS", "Cho", 0, 5, { "RATE", "WIDTH", "PHASE", "DELAY", "MIX RATIO" }, { "Rat", "Wid", "Phs", "Dly", "Mix" } },
        { "COMPRESSOR", "Cmp", 32, 6, { "RATIO", "ATTACK", "RELEASE", "THRESHOLD", "OUTPUT GAIN", "MIX RATIO" },
                                      { "Rto", "Atk", "Rel", "Thr", "Gn", "Mix" } },
        { "DELAY", "Dly", 22, 4, { "TIME", "FEEDBACK", "HI CUT", "MIX RATIO" }, { "Tim", "Fb", "Cut", "Mix" } },
        { "DISTORTION", "Dst", 38, 6, { "DRIVE", "LO FREQ", "HI FREQ", "DYNAMICS", "TONE", "MIX RATIO" },
                                      { "Drv", "Lo", "Hi", "Dyn", "Ton", "Mix" } },
        { "DUCKER", "Dck", 50, 6, { "ATTACK", "CURVE (ATTACK)", "RELEASE", "CURVE (RELEASE)", "", "DEPTH" },
                                  { "Atk", "CvA", "Rel", "CvR", "", "Dep" } },
        { "FLANGER", "Flg", 5, 6, { "RATE", "WIDTH", "PHASE", "DELAY", "FEEDBACK", "MIX RATIO" },
                                  { "Rat", "Wid", "Phs", "Dly", "Fb", "Mix" } },
        { "LO-FI", "Lfi", 26, 6, { "PREAMP", "REDUCTION", "BIT DEPTH", "CUTOFF", "RESONANCE", "MIX RATIO" },
                                 { "Pre", "Red", "Bit", "Cut", "Res", "Mix" } },
        { "MULTI MODE FILTER", "Flt", 17, 5, { "CUTOFF", "GAIN", "RESONANCE", "GLIDE", "MIX RATIO" },
                                             { "Cut", "Gn", "Res", "Gld", "Mix" } },
        { "PHASER", "Phs", 44, 6, { "RATE", "WIDTH", "PHASE", "FREQUENCY", "FEEDBACK", "MIX RATIO" },
                                  { "Rat", "Wid", "Phs", "Frq", "Fb", "Mix" } },
        { "REVERB", "Rvb", 56, 6, { "PRE DELAY", "ROOM SIZE", "DECAY", "DAMPING", "TONE", "MIX RATIO" },
                                  { "Pre", "Siz", "Dcy", "Dmp", "Ton", "Mix" } },
        { "TAPE ECHO", "Ech", 62, 6, { "TIME", "FEEDBACK", "TONE", "DRIVE", "FLUTTER", "MIX RATIO" },
                                     { "Tim", "Fb", "Ton", "Drv", "Flt", "Mix" } },
        // [merge] ours (fx/Mod.h offsets 68..94)
        { "RING MOD", "Rng", 68, 4, { "FREQUENCY", "DEPTH", "RATE", "MIX RATIO" }, { "Frq", "Dep", "Rat", "Mix" } },
        { "TREMOLO", "Trm", 74, 4, { "RATE", "DEPTH", "SHAPE", "PHASE" }, { "Rat", "Dep", "Shp", "Phs" } },
        { "AUTO PAN", "Pan", 80, 3, { "RATE", "DEPTH", "SHAPE" }, { "Rat", "Dep", "Shp" } },
        { "AUTO WAH", "Wah", 86, 5, { "SENS", "FREQUENCY", "RANGE", "RESONANCE", "MIX RATIO" }, { "Sns", "Frq", "Rng", "Res", "Mix" } },
        { "LIMITER", "Lim", 92, 3, { "GAIN", "CEILING", "RELEASE" }, { "Gn", "Ceil", "Rel" } },
    };
    n = (int) (sizeof e / sizeof e[0]);
    return e;
}

// FX id -> slot 0..2, effect (index into fxEffects), parameter 0..5 inside that effect; false = not an FX id
inline bool fxResolve (int id, int& slot, int& effect, int& param)
{
    if (id < FxFirst || id > FxLast) return false;
    slot = id / 100 - 1;
    const int off = id % 100;
    int n = 0; const FxEffect* e = fxEffects (n);
    for (int i = 0; i < n; ++i)
        if (off >= e[i].first && off < e[i].first + e[i].count && e[i].params[off - e[i].first][0])
        { effect = i; param = off - e[i].first; return slot >= 0 && slot <= 2; }
    return false;
}

// [midiguides] MIDI track destinations = the CC page slots (stock ids, as the touch-strip picker): 1020 PITCH BEND,
// 1021 AFTER TOUCH, 1022..1025 CC1 PARAMETER3..6, 1040..1045 CC2 PARAMETER1..6 -> midi::kSlots index 0..11, else -1
// [midicc34] + ours: 1060..1065 CC3 PARAMETER1..6, 1080..1085 CC4 PARAMETER1..6 -> slots 12..23 (stock's own MIDI ids
// are 1000 / 1001 / 1020..1025 / 1040..1045; 1060.. continue its 20-per-page pattern, UNVERIFIED that stock has none there)
inline int midiSlotOf (int id)
{
    if (id >= 1020 && id <= 1025) return id - 1020;
    if (id >= 1040 && id <= 1045) return id - 1040 + 6;
    if (id >= 1060 && id <= 1065) return id - 1060 + 12;
    if (id >= 1080 && id <= 1085) return id - 1080 + 18;
    return -1;
}
inline int midiSlotDest (int j) { return 1020 + (j < 6 ? 0 : 20 * ((j - 6) / 6 + 1)) + (j < 6 ? j : (j - 6) % 6); }
inline int midiSlotPage (int j) { return j < 6 ? 1 : (j - 6) / 6 + 2; }          // [midicc34] 1..4
inline int midiSlotParam (int j) { return j < 6 ? j : (j - 6) % 6; }             // [midicc34] 0..5 on its page

inline Kind kindOf (int id)
{
    if (id >= 10 && id <= 13) return id == Pitch ? KPitch : KNote;
    if (id >= 20 && id <= 23) return KNote;
    if (id == Volume || id == Pan) return KMix;
    if (id == Send) return KFx;                          // the FX framework owns the send amount
    if (id == Prob || id == Mute) return KTrig;
    if (id == Decay || id == Sustain) return KDecay;
    if (id >= GrainFirst && id <= GrainLast) return KGrain;
    if (id >= WaveFirst && id <= WaveLast) return id == WaveFrameSize ? KNone : KWave;      // [wave]
    int s, e, p;
    if (fxResolve (id, s, e, p)) return KFx;
    { const fx::Def* d; if (fx::extDecode (id, d, s, p)) return KFx; }      // [fxapps]
    if (id >= 1000) return KMidi;
    return KNone;
}

// Names: long (list / LFO page, stock style "FX1 > DELAY MIX RATIO") and short (7-character strip box, 1.63 style
// "1DlyMix", "Pitch", "Prob"). Returns false for an unknown id.
inline bool destNames (int id, char* longName, int ln, char* shortName, int sn)
{
    static const struct { int id; const char* l; const char* s; } fixed[] = {
        { None, "NONE", "NONE" },   // [uipolish] stock: NONE in caps (LFO DESTINATION)
        { Pitch, "PLAYBACK > PITCH", "Pitch" }, { Start, "PLAYBACK > START", "Start" },
        { LoopStart, "PLAYBACK > LOOP START", "LpStart" }, { Length, "PLAYBACK > LENGTH", "Length" },
        { Velocity, "AMP ENVELOPE > VELOCITY", "Veloc" }, { Attack, "AMP ENVELOPE > ATTACK", "Attack" },
        { Hold, "AMP ENVELOPE > HOLD", "Hold" }, { Release, "AMP ENVELOPE > RELEASE", "Release" },
        { Volume, "MIXER > VOLUME", "Volume" }, { Pan, "MIXER > PAN", "Pan" }, { Send, "MIXER > SEND AMOUNT", "Send" },
        { Prob, "TRIG > PROBABILITY", "Prob" }, { Mute, "TRIG > MUTE", "Mute" },
        { Decay, "AMP ENVELOPE > DECAY", "Decay" }, { Sustain, "AMP ENVELOPE > SUSTAIN", "Sustain" },
        { 37, "GRAIN > JITTER", "GrJitr" }, { 38, "GRAIN > SPEED", "GrSpd" }, { 39, "GRAIN > SIZE", "GrSize" },
        { 40, "GRAIN > DENSITY", "GrDens" }, { 41, "GRAIN > SPRAY", "GrSpry" }, { 42, "GRAIN > SPREAD", "GrSprd" },
        { 43, "WAVE > POSITION", "WvPos" }, { 44, "WAVE > SCAN", "WvScan" }, { 46, "WAVE > MORPH", "WvMrph" },   // [wave]
        { 47, "WAVE > DETUNE", "WvDtn" }, { 48, "WAVE > TONE", "WvTone" },
    };
    for (const auto& f : fixed)
        if (f.id == id) { std::snprintf (longName, (size_t) ln, "%s", f.l); std::snprintf (shortName, (size_t) sn, "%s", f.s); return true; }
    int s, e, p;
    if (fxResolve (id, s, e, p))
    {
        int n = 0; const FxEffect* fx = fxEffects (n);
        std::snprintf (longName, (size_t) ln, "FX%d > %s %s", s + 1, fx[e].name, fx[e].params[p]);
        std::snprintf (shortName, (size_t) sn, "%d%s%s", s + 1, fx[e].abbr, fx[e].pabbr[p]);
        return true;
    }
    if (const fx::Def* d = nullptr; fx::extDecode (id, d, s, p))            // [fxapps] one-file effect
    {
        const auto* ty = d->type;
        char pa[4] {}, ea[4] {};
        auto shortOf = [] (char* o, const char* given, const char* name)   // given, else letters of the name
        {
            int n = 0;
            if (given != nullptr) { for (; given[n] && n < 3; ++n) o[n] = given[n]; o[n] = 0; return; }
            for (const char* c = name; *c && n < 3; ++c) if (*c != ' ' && *c != '-') { o[n] = n == 0 ? *c : (char) (*c | 0x20); ++n; }
            o[n] = 0;
        };
        shortOf (ea, d->abbr, ty->displayName);
        shortOf (pa, d->pabbr[p], ty->params[p].name);
        std::snprintf (longName, (size_t) ln, "FX%d > %s %s", s + 1, d->listName != nullptr ? d->listName : ty->displayName, ty->params[p].name);
        std::snprintf (shortName, (size_t) sn, "%d%s%s", s + 1, ea, pa);
        return true;
    }
    std::snprintf (longName, (size_t) ln, "ID %d", id);
    std::snprintf (shortName, (size_t) sn, "ID%d", id);
    return false;
}

// [midiguides] names of the MIDI slot ids (kept out of destNames: its output is a golden file)
inline bool midiSlotNames (int id, char* longName, int ln, char* shortName, int sn)
{
    const int j = midiSlotOf (id);
    if (j < 0) return false;
    // stock's list rows "PARAMETER 1" .. "PARAMETER 6" under MIDI CC1 / MIDI CC2
    std::snprintf (longName, (size_t) ln, "MIDI CC%d > PARAMETER %d", midiSlotPage (j), midiSlotParam (j) + 1);
    std::snprintf (shortName, (size_t) sn, "CC%dP%d", midiSlotPage (j), midiSlotParam (j) + 1);
    return true;
}

// The lists the pages step through (1.63 order: PLAYBACK, AMP ENVELOPE, FX1, FX2, FX3, MIXER, TRIG, AMP ENVELOPE
// DECAY/SUSTAIN, GRAIN, [wave] WAVE). Which: 0 = LFO DEST 1 / DEST 2 (everything), 1 = ENV DEST (no TRIG, no DECAY/SUSTAIN: 1.63
// "ENV DEST stops at Send"), 2 = AFTERTOUCH SETTING (stock touch-strip picker set: PITCH, AMP VEL/ATK/HOLD/REL, FX,
// MIXER; + 1.63 REVERB / TAPE ECHO / FX3 / GRAIN; no START / LOOP START / LENGTH: read only at the hit).
// Fills ids (capacity cap) and returns the count; ids[0] = NONE.
// [package] destinations a package hides (set once at start, Main): bit 0 = our extra effects (REVERB / TAPE ECHO / RING
// MOD ... offsets >= 56 and the one-file effects), bit 1 = GRAIN + WAVE. Saved destinations keep working (engine side).
enum : unsigned { HideExtraFx = 1u, HideGrain = 2u };
inline unsigned& listHide() { static unsigned h = 0; return h; }
inline int destList (int which, int* ids, int cap)
{
    const unsigned hide = listHide();
    int n = 0;
    auto add = [&] (int id) { if (n < cap) ids[n++] = id; };
    add (None);
    add (Pitch);
    if (which != 2) { add (Start); add (LoopStart); add (Length); }
    add (Velocity); add (Attack); add (Hold); add (Release);
    int ne = 0; const FxEffect* fx = fxEffects (ne);
    for (int slot = 0; slot < 3; ++slot)
    {
        for (int i = 0; i < ne; ++i)
            for (int k = 0; k < fx[i].count; ++k)
                if (fx[i].params[k][0] && ! ((hide & HideExtraFx) && fx[i].first >= 56)) add (100 * (slot + 1) + fx[i].first + k);
        for (const ::fx::Def* d : ::fx::defs())                              // [fxapps] one-file effects, by uid
            if (d->uid > 0 && ! (hide & HideExtraFx))
                for (int k = 0; k < d->type->numParams; ++k)
                    if (d->modulates (k)) add (::fx::extDest (d->uid, slot, k));
    }
    // [midiguides] which 3 = a MIDI / AS-1 track's LFO: the whole list + MIDI CC1 / CC2 PARAMETER 1..6 before MIXER (stock
    // 1.60 emulator 2026-11-26: a MIDI track's DESTINATION list ends "... MIDI CC2 PARAMETER 1..6, MIXER VOLUME PAN SEND
    // AMOUNT"; CC2 PARAMETER 1 saved as destination 1040)
    if (which == 3) for (int j = 0; j < 24; ++j) add (midiSlotDest (j));        // [midicc34] + CC3 / CC4 (ours, after CC2)
    add (Volume); add (Pan); add (Send);
    if (which == 0 || which == 3) { add (Prob); add (Mute); add (Decay); add (Sustain); }
    if (! (hide & HideGrain))                                                  // [package]
    {
        for (int g = GrainFirst; g <= GrainLast; ++g) add (g);
        for (int w = WaveFirst; w <= WaveLast; ++w) if (w != WaveFrameSize) add (w);   // [wave]
    }
    return n;
}
constexpr int kMaxDests = 1024;                       // [fxapps] 280 stock/1.63 + up to 16 one-file effects x 36

// Stock LFO DEPTH -> amount: pct = round(d*100/63) for d >= 0, round(d*100/64) below; amount = pct / 100
inline float depthAmount (int d)
{
    const int pct = d >= 0 ? (d * 100 + 31) / 63 : -((-d * 100 + 32) / 64);
    return (float) pct / 100.0f;
}
}
