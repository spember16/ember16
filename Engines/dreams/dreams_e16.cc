// SPDX-License-Identifier: GPL-3.0-only
// DREAMS: EMBER16's own take on Mutable Dreams (Kid Bunka), as an EMBER16 engine (juce/app/engines/e16_engine.h).
// docs/ENGINES.md section 8 has the decisions; this file is the glue.
//
//  * The core: Mutable Dreams 2.5's engine (upstream/app/dsp/dreams.cpp, the CLAP port's tree with its CPU work) made
//    into one class per instrument (gen/md_core_class.h, tools/wrap_core.py): several DREAMS tracks, every buffer in
//    the host's engine memory, nothing global. stmlib::Random is per voice / per core (the Plaits patch).
//  * Voices: one EMBER16 voice = one Dreams voice of one PART (Dreams' track 1-6 = MIDI channel 1-6; channels 7-16
//    fold onto 1-6). The host's voice manager does the polyphony (Dreams has one voice per track); each voice renders
//    the part's sound model with the part's Biome / Tone settings (gen/md_voice_hv.inc, Dreams' own loop body).
//  * The generator: Dreams' sequencer (Biomes, Euclid / step sequences, kits, chords, Marbles / Tides) runs in
//    block_begin on EMBER16's transport (24 pulses a beat, START on a bar line) and plays through emit_note, channel =
//    part. INTERNAL SEQ (PLUGIN SEQ OFF knows the name) switches its notes off; the sequencer keeps running.
//  * FX: ONBOARD (default) = the voices go dry to the track's chain (inserts, sends: REVERB, TAPE ECHO); INTERNAL =
//    Dreams' grains, echo, room, shimmer and finish stages in shared_render on the summed voices and their sends.
#include "e16_engine.h"
#include <atomic>
#include "md_core_class.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <atomic>
#include <chrono>
#include <cstddef>
#include "screen/dreams_screen.h"

namespace {

enum
{
    P_DENSITY = 0, P_MOTION, P_COLOUR, P_SPACE, P_BIOME, P_MODEL,                       // MACROS
    P_TIMBRE, P_HARM, P_SHAPE, P_DECAY, P_CUTOFF, P_ATTACK,                             // SOUND (offsets)
    P_SEQ, P_FREEZE, P_SWING, P_ROOT, P_SCALE, P_TRANSPOSE,                             // GENERATE
    P_LEVEL1, P_LEVEL6 = P_LEVEL1 + 5,                                                  // PARTS
    P_TONE1, P_TONE6 = P_TONE1 + 5,                                                     // TONES
    P_FX, P_FXLEVEL, P_ROOM, P_ECHO, P_GRAIN, P_OUTPUT,                                 // FX
    // appended (dreams-screen): Mutable Dreams' finishing controls (its 2.4 / 2.5 preferences), and QUALITY
    P_AIR, P_WIDTH, P_CHORUS, P_VINTAGE, P_SHIMMER2, P_ROOMHOLD,                        // FINISH
    P_QUALITY,                                                                          // SETUP
    // appended (stop-grain): Dreams' grains with FX ONBOARD (OFF = as before: the voices go out dry)
    P_GRAINS,                                                                           // FX
    P_COUNT
};

const char* const kPages[] = { "MACROS", "SOUND", "GENERATE", "PARTS", "TONES", "FX", "FINISH", "SETUP" };
const char* const kLevel3[] = { "OFF", "1", "2", "3" };
const char* const kVintage[] = { "OFF", "LIGHT", "DEEP" };
const char* const kShimmer2[] = { "OFF", "5TH UP", "OCT DOWN" };
const char* const kQuality[] = { "BIOME", "ECO", "FULL" };
const char* const kOffOn[] = { "OFF", "ON" };
const char* const kFxNames[] = { "ONBOARD", "INTERNAL" };
const char* const kRoots[] = { "BIOME", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
const char* const kScales[] = { "BIOME", "CHROMA", "MINOR", "MAJOR", "DORIAN", "MIN PENT", "MAJ PENT", "WHOLE", "PHRYGIAN",
                                "UKR DOR", "HARM MIN", "HUNG MIN", "HARM MAJ", "DBL HARM" };   // md_scale_name 11, 12
// Dreams' 24 sound models (md_model_name order), and BIOME (each part keeps its Biome's model)
const char* const kModelValue[25] = { "BIOME", "KICK", "SNARE", "HAT", "FM", "VA", "RINGS", "HARMONIC", "CHOIR", "BASS",
    "ELEMENTS", "MELLOW", "SATIN", "VELVET", "SPECTRAL", "BREATH", "CEDAR", "REED", "SKIN", "BOWED", "AERO", "FELT",
    "SILK", "COPPER", "VOWEL" };
const char* const kModelName[25] = { "BIOME", "PLAITS KICK", "PLAITS SNARE", "PLAITS HAT", "PLAITS FM", "PLAITS VA",
    "RINGS MODAL", "PLAITS HARMONIC", "CHOIR", "BASS", "ELEMENTS", "MELLOW", "SATIN", "VELVET KEYS", "SPECTRAL", "BREATH",
    "CEDAR", "REED", "SKIN", "BOWED", "AERO", "FELT", "SILK", "COPPER", "VOWEL" };
const char* const kModelShort[25] = { "BIOM", "KICK", "SNAR", "HAT", "FM", "VA", "RING", "HARM", "CHOI", "BASS", "ELEM",
    "MELL", "SATN", "VELV", "SPEC", "BRTH", "CEDR", "REED", "SKIN", "BOWD", "AERO", "FELT", "SILK", "COPR", "VOWL" };

// value names of the BIOME and TONE knobs: the names cut to 8 characters (built once, UI thread, e16_get_engine)
char gBiomeNameBuf[MD_BIOMES][9];
const char* gBiomeNames[MD_BIOMES];
char gToneNameBuf[MD_TONE_PRESETS + 1][9];
const char* gToneNames[MD_TONE_PRESETS + 1];

#define PRM(i, k, n, s, lo, hi, d, u, c, pg, sl, fl, vn) { (uint32_t) (i), k, n, s, lo, hi, d, u, c, E16_SMOOTH_BLOCK, pg, sl, {0,0,0}, fl, vn }
const uint32_t BI = E16_PARAM_BIPOLAR, ST = E16_PARAM_STEPPED, NM = E16_PARAM_NO_MOD;
e16_param kParams[P_COUNT] = {
    PRM (P_DENSITY,  "density",   "DENSITY",      "DENS", -1, 1, 0, E16_UNIT_NONE, 0, 0, 0, BI, nullptr),
    PRM (P_MOTION,   "motion",    "MOTION",       "MOTN", -1, 1, 0, E16_UNIT_NONE, 0, 0, 1, BI, nullptr),
    PRM (P_COLOUR,   "colour",    "COLOUR",       "COLR", -1, 1, 0, E16_UNIT_NONE, 0, 0, 2, BI, nullptr),
    PRM (P_SPACE,    "space",     "SPACE",        "SPAC", -1, 1, 0, E16_UNIT_NONE, 0, 0, 3, BI, nullptr),
    PRM (P_BIOME,    "biome",     "BIOME",        "BIOM", 0, MD_BIOMES - 1, 0, E16_UNIT_NONE, 0, 0, 4, ST | NM, gBiomeNames),
    PRM (P_MODEL,    "model",     "MODEL",        "MODL", 0, 24, 0, E16_UNIT_NONE, 0, 0, 5, ST | NM | E16_PARAM_MODEL, kModelValue),
    PRM (P_TIMBRE,   "timbre",    "TIMBRE",       "TIMB", -1, 1, 0, E16_UNIT_NONE, 0, 1, 0, BI, nullptr),
    PRM (P_HARM,     "harmonics", "HARMONICS",    "HARM", -1, 1, 0, E16_UNIT_NONE, 0, 1, 1, BI, nullptr),
    PRM (P_SHAPE,    "shape",     "SHAPE",        "SHAP", -1, 1, 0, E16_UNIT_NONE, 0, 1, 2, BI, nullptr),
    PRM (P_DECAY,    "decay",     "DECAY",        "DECY", -1, 1, 0, E16_UNIT_NONE, 0, 1, 3, BI, nullptr),
    PRM (P_CUTOFF,   "cutoff",    "CUTOFF",       "CUT",  -1, 1, 0, E16_UNIT_NONE, 0, 1, 4, BI, nullptr),
    PRM (P_ATTACK,   "attack",    "ATTACK",       "ATK",  -1, 1, 0, E16_UNIT_NONE, 0, 1, 5, BI, nullptr),
    PRM (P_SEQ,      "internal_seq", "INTERNAL SEQ", "SEQ", 0, 1, 1, E16_UNIT_NONE, 0, 2, 0, ST | NM, kOffOn),
    PRM (P_FREEZE,   "freeze",    "FREEZE",       "FRZ",  0, 1, 0, E16_UNIT_NONE, 0, 2, 1, ST, kOffOn),
    PRM (P_SWING,    "swing",     "SWING",        "SWNG", -1, 1, 0, E16_UNIT_NONE, 0, 2, 2, BI, nullptr),
    PRM (P_ROOT,     "root",      "ROOT",         "ROOT", 0, 12, 0, E16_UNIT_NONE, 0, 2, 3, ST, kRoots),
    PRM (P_SCALE,    "scale",     "SCALE",        "SCAL", 0, 13, 0, E16_UNIT_NONE, 0, 2, 4, ST, kScales),
    PRM (P_TRANSPOSE,"transpose", "TRANSPOSE",    "TRNS", -24, 24, 0, E16_UNIT_SEMITONES, 0, 2, 5, ST | BI, nullptr),
    PRM (P_LEVEL1 + 0, "level1",  "LEVEL 1",      "LVL1", 0, 2, 1, E16_UNIT_NONE, 0, 3, 0, 0, nullptr),
    PRM (P_LEVEL1 + 1, "level2",  "LEVEL 2",      "LVL2", 0, 2, 1, E16_UNIT_NONE, 0, 3, 1, 0, nullptr),
    PRM (P_LEVEL1 + 2, "level3",  "LEVEL 3",      "LVL3", 0, 2, 1, E16_UNIT_NONE, 0, 3, 2, 0, nullptr),
    PRM (P_LEVEL1 + 3, "level4",  "LEVEL 4",      "LVL4", 0, 2, 1, E16_UNIT_NONE, 0, 3, 3, 0, nullptr),
    PRM (P_LEVEL1 + 4, "level5",  "LEVEL 5",      "LVL5", 0, 2, 1, E16_UNIT_NONE, 0, 3, 4, 0, nullptr),
    PRM (P_LEVEL1 + 5, "level6",  "LEVEL 6",      "LVL6", 0, 2, 1, E16_UNIT_NONE, 0, 3, 5, 0, nullptr),
    PRM (P_TONE1 + 0, "tone1",    "TONE 1",       "TON1", 0, MD_TONE_PRESETS, 0, E16_UNIT_NONE, 0, 4, 0, ST | NM, gToneNames),
    PRM (P_TONE1 + 1, "tone2",    "TONE 2",       "TON2", 0, MD_TONE_PRESETS, 0, E16_UNIT_NONE, 0, 4, 1, ST | NM, gToneNames),
    PRM (P_TONE1 + 2, "tone3",    "TONE 3",       "TON3", 0, MD_TONE_PRESETS, 0, E16_UNIT_NONE, 0, 4, 2, ST | NM, gToneNames),
    PRM (P_TONE1 + 3, "tone4",    "TONE 4",       "TON4", 0, MD_TONE_PRESETS, 0, E16_UNIT_NONE, 0, 4, 3, ST | NM, gToneNames),
    PRM (P_TONE1 + 4, "tone5",    "TONE 5",       "TON5", 0, MD_TONE_PRESETS, 0, E16_UNIT_NONE, 0, 4, 4, ST | NM, gToneNames),
    PRM (P_TONE1 + 5, "tone6",    "TONE 6",       "TON6", 0, MD_TONE_PRESETS, 0, E16_UNIT_NONE, 0, 4, 5, ST | NM, gToneNames),
    PRM (P_FX,       "fx",        "FX",           "FX",   0, 1, 0, E16_UNIT_NONE, 0, 5, 0, ST | NM, kFxNames),
    PRM (P_FXLEVEL,  "fx_level",  "FX LEVEL",     "FXLV", -1, 1, 0, E16_UNIT_NONE, 0, 5, 1, BI, nullptr),
    PRM (P_ROOM,     "room",      "ROOM",         "ROOM", -1, 1, 0, E16_UNIT_NONE, 0, 5, 2, BI, nullptr),
    PRM (P_ECHO,     "echo",      "ECHO",         "ECHO", -1, 1, 0, E16_UNIT_NONE, 0, 5, 3, BI, nullptr),
    PRM (P_GRAIN,    "grain",     "GRAIN",        "GRN",  -1, 1, 0, E16_UNIT_NONE, 0, 5, 4, BI, nullptr),
    PRM (P_OUTPUT,   "output",    "OUTPUT",       "OUT",  -24, 12, 0, E16_UNIT_DB, 0, 7, 1, 0, nullptr),   // (stop-grain: to SETUP, its FX slot is GRAINS')
    // FINISH (Mutable Dreams' finishing stage). AIR, WIDTH, CHORUS: on the summed output, VINTAGE: in each voice, so
    // all four act with FX ONBOARD too; SHIMMER 2 and ROOM HOLD are Dreams' room: INTERNAL only
    PRM (P_AIR,      "air",       "AIR",          "AIR",  0, 3, 0, E16_UNIT_NONE, 0, 6, 0, ST, kLevel3),
    PRM (P_WIDTH,    "width",     "WIDTH",        "WIDE", 0, 3, 0, E16_UNIT_NONE, 0, 6, 1, ST, kLevel3),
    PRM (P_CHORUS,   "chorus",    "CHORUS",       "CHOR", 0, 1, 0, E16_UNIT_NONE, 0, 6, 2, ST, kOffOn),
    PRM (P_VINTAGE,  "vintage",   "VINTAGE",      "VINT", 0, 2, 0, E16_UNIT_NONE, 0, 6, 3, ST, kVintage),
    PRM (P_SHIMMER2, "shimmer2",  "SHIMMER 2",    "SHM2", 0, 2, 0, E16_UNIT_NONE, 0, 6, 4, ST, kShimmer2),
    PRM (P_ROOMHOLD, "room_hold", "ROOM HOLD",    "HOLD", 0, 1, 0, E16_UNIT_NONE, 0, 6, 5, ST, kOffOn),
    PRM (P_QUALITY,  "quality",   "QUALITY",      "QUAL", 0, 2, 0, E16_UNIT_NONE, 0, 7, 0, ST | NM, kQuality),
    // GRAINS (FX ONBOARD): Dreams' grain stage (GRAIN, SPACE, FREEZE) on the voices, out with them into the track's own
    // chain; its room, echo and shimmer stay off. INTERNAL runs the grains anyway (inactive there).
    PRM (P_GRAINS,   "grains",    "GRAINS",       "GRNS", 0, 1, 0, E16_UNIT_NONE, 0, 5, 5, ST, kOffOn),
};

#include "dreams_cost.inc"            // kModelCost[25], kSharedCost (A9 estimates, COST.md)
e16_model kModels[25];
constexpr uint32_t gEnginePageCount = 8;                 // (kPages)

// ---- the engine state (host memory) --------------------------------------------------------------------------------
struct RandomScope                                       // stmlib::Random's word while the core runs (this instrument's)
{
    explicit RandomScope (uint32_t* w) { stmlib::Random::state_ptr() = w; }
    ~RandomScope() { stmlib::Random::state_ptr() = nullptr; }
};
struct Eng
{
    MdCore core;
    uint32_t rnd = 0x21;                                 // stmlib::Random's word for the core (and copied by new voices)
    MdCore::HV* voice[E16_MAX_VOICES] {};
    uint32_t nVoices = 0;
    float prm[P_COUNT] {};
    int biome = 0, tone[6] {};                           // the Biome loaded, each part's Tone override (0 = the Biome's)
    md_patch base {};                                    // the project without the knobs' offsets (what is saved)
    md_patch tmp {};
    bool fxInternal = false;
    bool grainsOn = false;                               // [stop-grain] GRAINS (ONBOARD)
    uint64_t grainHeard = 0, grainClock = 0;             // [stop-grain] frames: the last piece the grains were audible (INTERNAL)
    float gain = 1.0f;
    uint32_t quietFrames = 0;
    bool loaded[3] {};
    // SAVE runs while the audio thread renders: the saved copy is published through a triple buffer (audio writes pw and
    // swaps it in; SAVE, on the UI thread, swaps the newest out to pr): no lock, no torn read
    struct Pub { md_patch patch; int biome, tone[6]; } pubs[3] {};
    int pw = 0, pr = 1;
    std::atomic<int> pback { 2 };
    bool dirty = true;
    e16_key key {};                                      // [globalkey] the GLOBAL KEY overlay (never saved)
    // ---- dreams-screen: the host, the snapshot the screen reads, the screen (UI memory while open) ----
    const e16_host* host = nullptr;
    // the screen's snapshot: a triple buffer (the audio thread writes vw and swaps it in; the UI thread swaps the newest
    // out to vr and reads it): no lock, no wait, no torn read
    DView views[3] {};
    int vw = 0, vr = 1;
    std::atomic<int> vback { 2 };
    float partPeak[6] {};
    uint32_t viewEvents[6] {}; int viewBiome = -1, viewLit = 0; uint64_t redrawPiece = 0;
    std::atomic<int> scrOpen { 0 };
    std::atomic<int> partModel[6] { { -1 }, { -1 }, { -1 }, { -1 }, { -1 }, { -1 } };   // [padoct] part_name's view (a closed screen too)
    std::atomic<int> actInternal { 0 }, actAir { 0 }, actGrains { 0 };    // param_active's view of FX / AIR (UI thread reads, set_param writes)
    DScreen* scr = nullptr;
    DScreenHost sh {};
    MdCore* cat = nullptr;                               // the screen's own Dreams (Biome previews: factory rows only)
    int shownPage = 0;
    alignas(16) float lr[2 * 128], send[128], dsend[128], rsend[128];
};
inline Eng* E (void* p) { return static_cast<Eng*> (p); }
inline const Eng* E (const void* p) { return static_cast<const Eng*> (p); }
void fillView (Eng& e, DView& v, double tempo, bool playing, uint64_t frames);

// [globalkey] GLOBAL KEY (e16_engine.h set_key; docs/GLOBAL_KEY.md "Generators"). An overlay on the live patch only:
// the user's ROOT / SCALE / TRANSPOSE (prm[], base) and the saved state never change; follow 0 = the Biome's own again.
// Dreams' scale indices (md_scale_name): 0 CHROMATIC 1 MINOR 2 MAJOR 3 DORIAN 4 MINOR PENT 5 MAJOR PENT 7 PHRYGIAN.
//  TRANSPOSE: the own scale; the root and the notes move by the shortest root interval WRITTEN IN -> playing.
//  FIT TO SCALE: the Biome's own root (the ROOT knob's, else the Biome's) keeps its DEGREE in the written key: on the
//    written key's tonic it plays the playing key's major / minor; on another degree it plays the mode of the playing
//    key that starts there (dorian / phrygian / major / minor; Dreams has no lydian / mixolydian / locrian: then the
//    playing key's own scale on its tonic). A Biome root off the written scale counts as the tonic. A MAJOR / MINOR
//    PENT Biome stays pentatonic where its mode is major / minor. Every note it makes is in the playing key.
void gkOverlay (Eng& e, md_patch& p)
{
    static const int kMaj[7] = { 0, 2, 4, 5, 7, 9, 11 }, kMin[7] = { 0, 2, 3, 5, 7, 8, 10 };
    const e16_key& k = e.key;
    auto pc = [] (int v) { return ((v % 12) + 12) % 12; };
    auto moveBy = [&] (int semis) { const int t = p.transpose + semis; p.transpose = t < -24 ? -24 : t > 24 ? 24 : t; };
    if (k.mode == E16_KEY_TRANSPOSE) { p.root = pc (p.root + k.shift); moveBy (k.shift); return; }   // root and notes move
    const int* ws = k.written_minor ? kMin : kMaj;
    int d = -1;
    for (int i = 0; i < 7; ++i) if (ws[i] == pc (p.root - k.written_root)) d = i;
    if (d < 0) d = 0;
    const int m = (d + (k.minor ? 5 : 0)) % 7;                       // the mode, Ionian order
    static const int kModeScale[7] = { 2, 3, 7, -1, -1, 1, -1 };     // MAJOR DORIAN PHRYGIAN - - MINOR -
    int root = pc (k.root + (k.minor ? kMin : kMaj)[d]), sc = kModeScale[m];
    if (sc < 0) { root = pc (k.root); sc = k.minor ? 1 : 2; }
    if (sc == 2 && p.scale == 5) sc = 5;                             // a pentatonic Biome stays pentatonic
    if (sc == 1 && p.scale == 4) sc = 4;
    // the notes move with the root (Dreams quantizes note + transpose to root / scale as it plays: without the move a
    // melody would only snap, not change key); drum models are neither transposed nor quantized by Dreams
    const int mv = ((root - p.root) % 12 + 12) % 12;
    moveBy (mv > 5 ? mv - 12 : mv);
    p.root = root; p.scale = sc;
}

// the knobs on top of the project: base -> the live patch
void applyLive (Eng& e)
{
    md_patch& p = e.core.patch;
    const md_patch& b = e.base;
    auto clampi = [] (int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; };
    for (int k = 0; k < 4; ++k) p.macro[k] = clampi (b.macro[k] + (int) lrintf (e.prm[P_DENSITY + k] * 1000.0f), 0, 1000);
    for (int i = 0; i < 6; ++i) p.track[i].level = clampi ((int) lrintf ((float) b.track[i].level * e.prm[P_LEVEL1 + i]), 0, 1000);
    p.swing = clampi (b.swing + (int) lrintf (e.prm[P_SWING] * 600.0f), 0, 600);
    p.root = e.prm[P_ROOT] >= 1 ? (int) e.prm[P_ROOT] - 1 : b.root;
    p.scale = e.prm[P_SCALE] >= 1 ? (int) e.prm[P_SCALE] - 1 : b.scale;
    p.transpose = clampi (b.transpose + (int) e.prm[P_TRANSPOSE], -24, 24);
    if (e.key.follow) gkOverlay (e, p);                  // [globalkey] the key that plays, over the user's ROOT / SCALE
    p.freeze = e.prm[P_FREEZE] >= 0.5f ? 1 : b.freeze;
    p.fx_level = clampi (b.fx_level + (int) lrintf (e.prm[P_FXLEVEL] * 1000.0f), 0, 1000);
    p.reverb_time = clampi (b.reverb_time + (int) lrintf (e.prm[P_ROOM] * 850.0f), 0, 850);
    p.delay_fb = clampi (b.delay_fb + (int) lrintf (e.prm[P_ECHO] * 800.0f), 0, 800);
    p.grain_size = clampi (b.grain_size + (int) lrintf (e.prm[P_GRAIN] * 1000.0f), 0, 1000);
}
// a part's Tone: 0 = the Biome's own track, else Tone n - 1 (Dreams' tone_preset)
void applyTone (Eng& e, int part)
{
    MdCore& c = e.core;
    if (e.tone[part] > 0) c.tone_preset (part, e.tone[part] - 1);
    else
    {
        md_patch& tmp = e.tmp;                                       // the Biome's own track (a 2.4 KB copy)
        c.biome_into (tmp, e.biome);
        c.patch.track[part] = tmp.track[part];
        c.patch.tone_preset[part] = tmp.tone_preset[part];
    }
    e.base.track[part] = c.patch.track[part];
    e.base.tone_preset[part] = c.patch.tone_preset[part];
    e.dirty = true;
}
// the finishing controls into the core (they are Dreams' preferences there, so a Biome change / load does not keep them)
void applyFinish (Eng& e)
{
    MdCore& c = e.core;
    c.md_set_air ((int) e.prm[P_AIR]); c.md_set_width ((int) e.prm[P_WIDTH]); c.md_set_chorus ((int) e.prm[P_CHORUS]);
    c.md_set_vintage ((int) e.prm[P_VINTAGE]); c.md_set_shimmer2 ((int) e.prm[P_SHIMMER2]); c.md_set_room_hold ((int) e.prm[P_ROOMHOLD]);
    const int q = (int) e.prm[P_QUALITY];
    const int want = q == 0 ? e.base.quality : q == 2 ? 1 : 0;
    if (c.patch.quality != want) c.apply ({ MD_QUALITY, 0, want });
}
void resetPartPhases (MdCore& c) { for (int p = 0; p < 6; ++p) { c.e16_part_phase[p][0] = c.e16_part_phase[p][1] = c.e16_part_phase[p][3] = 0; c.e16_part_phase[p][2] = p * .137f; } }
void loadBiome (Eng& e, int id)
{
    MdCore& c = e.core;
    c.e16_flush_notes (c.e16_pos);                                   // the old Biome's generated notes end now
    c.scene (id);                                                    // the whole project from the Biome (as the BIOME knob)
    e.biome = id;
    e.base = c.patch;
    for (int i = 0; i < 6; ++i) if (e.tone[i] > 0) applyTone (e, i);
    resetPartPhases (c);
    applyLive (e);
    applyFinish (e);
    e.dirty = true;
}
void publish (Eng& e)
{
    if (! e.dirty) return;
    Eng::Pub& w = e.pubs[e.pw];
    w.patch = e.base; w.biome = e.biome; std::memcpy (w.tone, e.tone, sizeof e.tone);
    e.pw = e.pback.exchange (e.pw | 4, std::memory_order_acq_rel) & 3;
    e.dirty = false;
}

// ---- calls --------------------------------------------------------------------------------------------------------
int dInit (void* m, const e16_host* host)
{
    Eng* e = new (m) Eng();
    e->host = host;
    RandomScope rs (&e->rnd);
    MdCore& c = e->core;
    c.md_init();                                                     // Biome 0, as the firmware boots
    c.apply ({ MD_CLOCK_SOURCE, 0, 1 });                             // the host's transport is the clock (USB clock)
    for (int i = 0; i < P_COUNT; ++i) e->prm[i] = kParams[i].def;
    e->base = c.patch; e->biome = c.patch.biome_id >= 0 ? c.patch.biome_id : 0;
    resetPartPhases (c);
    applyLive (*e);
    publish (*e);
    fillView (*e, e->views[e->vw], 0.0, false, 0);                  // (a valid picture before the audio runs)
    e->vw = e->vback.exchange (e->vw | 4, std::memory_order_acq_rel) & 3;
    return 0;
}
void dDestroy (void* m)
{
    Eng* e = E (m);
    for (uint32_t i = 0; i < e->nVoices; ++i) e->core.hv_destroy (*e->voice[i]);
    e->~Eng();
}
void dVoiceInit (void* m, void* v)
{
    Eng* e = E (m);
    auto* h = new (v) MdCore::HV();
    if (e->nVoices < E16_MAX_VOICES) e->voice[e->nVoices++] = h;
}
void dSetParam (void* m, uint32_t id, float v)
{
    Eng* e = E (m);
    if (id >= P_COUNT) return;
    RandomScope rs (&e->rnd);
    MdCore& c = e->core;
    e->prm[id] = v;
    switch (id)
    {
        case P_BIOME: if ((int) v != e->biome) loadBiome (*e, (int) v); break;
        case P_MODEL: c.e16_model = (int) v; break;
        case P_TIMBRE: case P_HARM: case P_SHAPE: case P_DECAY: case P_CUTOFF: case P_ATTACK: c.e16_sound[id - P_TIMBRE] = v; break;
        case P_SEQ:
        {
            const int on = v >= 0.5f;
            if (c.e16_seq_on && ! on) c.e16_flush_notes (c.e16_pos);   // its sounding notes end at the next piece
            c.e16_seq_on = on;
            break;
        }
        case P_FX:
            e->actInternal.store (v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
            if ((v >= 0.5f) != e->fxInternal && v >= 0.5f) { c.reset_fx(); c.tape_valid = 0; c.writehead = c.grainclock = 0; std::memset (c.grains, 0, sizeof c.grains); std::memset (c.echo, 0, sizeof c.echo); }
            // [stop-grain] INTERNAL -> ONBOARD while the grains were heard (the last second): GRAINS turns on, so the switch
            // keeps them (set as a knob turn: kept, saved, shown). A project loaded ONBOARD never sees this switch.
            if (e->fxInternal && v < 0.5f && ! e->grainsOn && e->grainHeard != 0 && e->grainClock - e->grainHeard < 44100u)
            {
                e->grainsOn = true; e->actGrains.store (1, std::memory_order_relaxed);
                if (e->host && e->host->struct_size >= offsetof (e16_host, set_own_param) + sizeof (void*) && e->host->set_own_param)
                    e->host->set_own_param (e->host->host_ctx, P_GRAINS, 1.0f);
            }
            e->fxInternal = v >= 0.5f; e->quietFrames = 0;
            break;
        case P_GRAINS:
        {
            const bool on = v >= 0.5f;
            // turned on in ONBOARD: the tape starts empty (a stale take from long ago never plays; no clearing of the 256 KB:
            // tape_valid = 0 makes a grain wait for fresh tape)
            if (on && ! e->grainsOn && ! e->fxInternal) { c.tape_valid = 0; c.writehead = c.grainclock = 0; std::memset (c.grains, 0, sizeof c.grains); }
            e->grainsOn = on; e->actGrains.store (on ? 1 : 0, std::memory_order_relaxed);
            break;
        }
        case P_OUTPUT: e->gain = std::pow (10.0f, v / 20.0f); break;
        case P_AIR: e->actAir.store (v >= 0.5f ? 1 : 0, std::memory_order_relaxed); applyFinish (*e); break;
        case P_WIDTH: case P_CHORUS: case P_VINTAGE: case P_SHIMMER2: case P_ROOMHOLD: case P_QUALITY: applyFinish (*e); break;
        default:
            if (id >= P_TONE1 && id <= P_TONE6)
            {
                const int part = (int) id - P_TONE1, t = (int) v;
                if (t != e->tone[part]) { e->tone[part] = t; applyTone (*e, part); applyLive (*e); }
            }
            else applyLive (*e);
            break;
    }
}
void dSetKey (void* m, const e16_key* k)                         // [globalkey] the overlay; held notes keep theirs
{
    Eng* e = E (m);
    e16_key x {}; if (k != nullptr) std::memcpy (&x, k, k->struct_size < sizeof x ? k->struct_size : sizeof x);
    e->key = x;
    applyLive (*e);
}
// what the screen shows, from the engine (the writer's thread: the audio thread, or init / load before it runs)
void fillView (Eng& e, DView& v, double tempo, bool playing, uint64_t frames)
{
    MdCore& c = e.core;
    v.valid = 1;
    v.biome = e.biome; v.bpm = tempo > 1.0 ? (int) (tempo + 0.5) : 0;      // EMBER16's tempo; 0 = not known yet: no BPM shown
    v.playing = playing ? 1 : 0; v.freeze = c.patch.freeze ? 1 : 0; v.fill = 0;
    v.fxInternal = e.fxInternal ? 1 : 0;
    v.ms = (uint32_t) (frames / 44u);
    for (int p = 0; p < 6; ++p)
    {
        v.model[p] = c.e16_part_model (p); v.mute[p] = c.patch.track[p].mute ? 1 : 0; v.tone[p] = c.patch.tone_preset[p];
        v.harm[p] = c.patch.track[p].harm * 127 / 1000; v.shape[p] = c.patch.track[p].shape * 127 / 1000;
        v.events[p] = c.e16_part_events[p]; v.peak[p] = e.partPeak[p];
    }
    for (int i = 0; i < P_COUNT; ++i) v.prm[i] = e.prm[i];
}
// the screen's snapshot (audio thread, a sequence count; the screen reads it on the UI thread without waiting): what
// the CLAP port's mc_view gave its six windows. A change asks the host for a frame (an atomic flag), 30 a second at most.
void publishView (Eng& e, const e16_block* b)
{
    MdCore& c = e.core;
    if (! e.scrOpen.load (std::memory_order_relaxed)) return;          // (a closed screen costs nothing)
    for (int p = 0; p < 6; ++p) e.partPeak[p] *= 0.984f;
    for (uint32_t i = 0; i < e.nVoices; ++i)
    {
        auto* h = e.voice[i];
        if (h->stamp == c.e16_piece && h->peak > e.partPeak[h->part]) e.partPeak[h->part] = h->peak;
        h->peak = 0;
    }
    fillView (e, e.views[e.vw], b->tempo, b->playing != 0, b->frame_counter);
    DView& v = e.views[e.vw];
    const DView mine = v;
    e.vw = e.vback.exchange (e.vw | 4, std::memory_order_acq_rel) & 3;
    int lit = 0;                                                        // (a part's soft glow: its level over 0.02)
    for (int p = 0; p < 6; ++p) lit |= (mine.peak[p] > 0.02f ? 1 : 0) << p;
    bool changed = e.viewBiome != e.biome || lit != e.viewLit;
    for (int p = 0; p < 6; ++p) changed |= e.viewEvents[p] != mine.events[p];
    if (changed && e.scrOpen.load (std::memory_order_relaxed) && c.e16_piece - e.redrawPiece >= 22 && e.host && e.host->struct_size >= offsetof (e16_host, suggest_page) + sizeof (void*) && e.host->request_redraw)
    {
        e.viewBiome = e.biome; e.viewLit = lit; for (int p = 0; p < 6; ++p) e.viewEvents[p] = mine.events[p];
        e.redrawPiece = c.e16_piece;
        e.host->request_redraw (e.host->host_ctx);
    }
}
const DView& latestView (Eng* e)                         // UI thread (the one reader)
{
    if (e->vback.load (std::memory_order_acquire) & 4) e->vr = e->vback.exchange (e->vr, std::memory_order_acq_rel) & 3;
    return e->views[e->vr];
}
void dBlockBegin (void* m, const e16_block* b)
{
    Eng* e = E (m);
    RandomScope rs (&e->rnd);
    MdCore& c = e->core;
    for (int p = 0; p < 6; ++p) c.e16_part_active[p] = 0;           // the parts that sounded last piece
    if (c.e16_sounded.load (std::memory_order_relaxed) == (uint32_t) c.e16_piece)
        for (uint32_t i = 0; i < e->nVoices; ++i) { const auto* h = e->voice[i]; if (h->stamp == c.e16_piece && h->v.active) c.e16_part_active[h->part] = 1; }
    c.e16_begin (b);
    publish (*e);
    for (int p = 0; p < 6; ++p) e->partModel[p].store (c.e16_part_model (p), std::memory_order_relaxed);   // [padoct]
    publishView (*e, b);
}
void dVoiceStart (void* m, void* v, const e16_note* n)
{
    Eng* e = E (m);
    RandomScope rs (&e->rnd);
    auto& h = *static_cast<MdCore::HV*> (v);
    if (n->flags & E16_START_LEGATO) { h.v.velocity = n->velocity; return; }   // the pitch follows ctl.pitch
    e->core.hv_start (h, n->channel, n->pitch, n->velocity);
}
void dVoiceRelease (void*, void*) {}                                  // the gate (ctl.gate) ends a held envelope
void dVoiceKill (void* m, void* v)
{
    auto& h = *static_cast<MdCore::HV*> (v);
    E (m)->core.hv_destroy (h);
    h.v.active = 0; h.is_kit = 0;
}
int dVoiceRender (const void* m, void* v, const e16_voice_ctl* ctl, float* L, float* R, uint32_t frames)
{
    // the core is read only here (const_cast: Dreams' functions are not const-qualified; hv_render writes only h)
    MdCore& c = const_cast<Eng*> (E (m))->core;
    return c.hv_render (*static_cast<MdCore::HV*> (v), ctl, L, R, frames);
}
int dSharedRender (void* m, float* L, float* R, uint32_t frames)
{
    Eng* e = E (m);
    MdCore& c = e->core;
    bool any = false;
    RandomScope rs (&e->rnd);
    if (! e->fxInternal && e->grainsOn)
    {
        // [stop-grain] ONBOARD + GRAINS: Dreams' own output path (render_effects) with its room / echo / shimmer stage off
        // (FX LEVEL 0 and the FX latch off for this call: process_fx false), so only the grains (from the voices' grain
        // sends, the tape) join the dry voices; then its output stage and finish_stages as with INTERNAL
        std::memset (e->send, 0, sizeof (float) * frames);
        float gs = 0, gp = 0;
        for (uint32_t i = 0; i < e->nVoices; ++i)
        {
            const auto& h = *e->voice[i];
            if (h.stamp != c.e16_piece) continue;
            any = true;
            for (uint32_t k = 0; k < frames; ++k) e->send[k] += h.send[k];
            gs += h.gsize_mod; gp += h.gpos_mod;
        }
        std::memset (e->dsend, 0, sizeof (float) * frames); std::memset (e->rsend, 0, sizeof (float) * frames);
        for (uint32_t k = 0; k < frames; ++k) { e->lr[2 * k] = L[k]; e->lr[2 * k + 1] = R[k]; }
        const int fl = c.patch.fx_level; const bool fa = c.fx_active;
        c.patch.fx_level = 0; c.fx_active = false;
        for (uint32_t at = 0; at < frames;)
        {
            const uint32_t n = frames - at < 64 ? frames - at : 64;
            c.fx_tail (e->lr + 2 * at, n, e->send + at, e->dsend + at, e->rsend + at, c.e16_duck + at, gs, gp, any || c.playing);
            at += n;
        }
        c.patch.fx_level = fl; c.fx_active = fa;
        float peak = 0;
        for (uint32_t k = 0; k < frames; ++k)
        {
            L[k] = e->lr[2 * k] * e->gain; R[k] = e->lr[2 * k + 1] * e->gain;
            const float al = std::fabs (L[k]), ar = std::fabs (R[k]), mm = ar > al ? ar : al;
            peak = mm > peak ? mm : peak;
        }
        if (any || peak > 1e-5f) e->quietFrames = 0; else e->quietFrames += frames;
        return e->quietFrames < 3u * 44100u;
    }
    if (! e->fxInternal)
    {
        // ONBOARD: the dry voices at Dreams' own output level (its output stage x 1.9 + DC blocker, then finish_stages:
        // WIDTH, CHORUS, AIR (the FINISH page) and the Biome's loudness trim, +6 dB, eased), no grains / echo / room
        // (render_effects' output stage first, without its returns: the DC blocker and clip (x 1.9, the soft knee))
        for (uint32_t k = 0; k < frames; ++k)
        {
            const float in[2] = { L[k], R[k] };
            for (int ch = 0; ch < 2; ++ch)
            {
                const float x = in[ch], y = x - c.dcx[ch] + .9997f * c.dcy[ch];
                c.dcx[ch] = x; c.dcy[ch] = y;
                e->lr[2 * k + ch] = c.clip (y * 1.9f);
            }
        }
        for (int ch = 0; ch < 2; ++ch) { if (std::fabs (c.dcx[ch]) < 1e-18f) c.dcx[ch] = 0; if (std::fabs (c.dcy[ch]) < 1e-18f) c.dcy[ch] = 0; }
        for (uint32_t at = 0; at < frames;)
        {
            const uint32_t n = frames - at < 64 ? frames - at : 64;
            c.finish_stages (e->lr + 2 * at, n, c.trim_target_gain());
            at += n;
        }
        for (uint32_t k = 0; k < frames; ++k) { L[k] = e->lr[2 * k] * e->gain; R[k] = e->lr[2 * k + 1] * e->gain; }
        return 0;
    }
    // the voices' sends, in voice-slot order (bit-identical whichever core rendered them)
    std::memset (e->send, 0, sizeof (float) * frames); std::memset (e->dsend, 0, sizeof (float) * frames); std::memset (e->rsend, 0, sizeof (float) * frames);
    float gs = 0, gp = 0;
    for (uint32_t i = 0; i < e->nVoices; ++i)
    {
        const auto& h = *e->voice[i];
        if (h.stamp != c.e16_piece) continue;
        any = true;
        for (uint32_t k = 0; k < frames; ++k) { e->send[k] += h.send[k]; e->dsend[k] += h.dsend[k]; e->rsend[k] += h.rsend[k]; }
        gs += h.gsize_mod; gp += h.gpos_mod;
    }
    for (uint32_t k = 0; k < frames; ++k) { e->lr[2 * k] = L[k]; e->lr[2 * k + 1] = R[k]; }
    for (uint32_t at = 0; at < frames;)
    {
        const uint32_t n = frames - at < 64 ? frames - at : 64;
        c.fx_tail (e->lr + 2 * at, n, e->send + at, e->dsend + at, e->rsend + at, c.e16_duck + at, gs, gp, any || c.playing);
        at += n;
    }
    {   // [stop-grain] were the grains heard (for FX INTERNAL -> ONBOARD: GRAINS follows)? SPACE (their level) up and a
        // grain alive on a tape with content; reads only
        e->grainClock += frames;
        bool live = false;
        for (unsigned j = 0; j < 4; ++j) live = live || (c.grains[j].life && c.grains[j].age < c.grains[j].life);
        if (live && c.smooth[3] > 0.02f && c.tape_valid > 4096u) e->grainHeard = e->grainClock;
    }
    float peak = 0;
    for (uint32_t k = 0; k < frames; ++k)
    {
        L[k] = e->lr[2 * k] * e->gain; R[k] = e->lr[2 * k + 1] * e->gain;
        // [instsched] compares, not std::fmax: fmaxf is a library call on the A9 (no VFP max; 2 a sample, ~130 calls a
        // piece). A NaN sample is skipped by both (a compare with NaN is false), so the peak is the same.
        const float al = std::fabs (L[k]), ar = std::fabs (R[k]), m = ar > al ? ar : al;
        peak = m > peak ? m : peak;
    }
    // the room / echo ring on after the voices: until 3 s under -100 dBFS (the CLAP port's idle rule)
    if (any || peak > 1e-5f) e->quietFrames = 0; else e->quietFrames += frames;
    return e->quietFrames < 3u * 44100u;
}

// ---- save / load: the project (Dreams' md_patch without the knobs) as hex, the Biome and the Tones -------------------
const char kHex[] = "0123456789abcdef";
void dSaveKv (const void* m, void (*put) (void*, const char*, const char*), void* ctx)
{
    Eng* e = const_cast<Eng*> (E (m));                               // (the reader's own slot index: UI thread)
    if (e->pback.load (std::memory_order_acquire) & 4) e->pr = e->pback.exchange (e->pr, std::memory_order_acq_rel) & 3;
    const md_patch& p = e->pubs[e->pr].patch; const int biome = e->pubs[e->pr].biome; const int* tone = e->pubs[e->pr].tone;
    char b[96];
    std::snprintf (b, sizeof b, "%d", biome); put (ctx, "biome", b);
    std::snprintf (b, sizeof b, "%d,%d,%d,%d,%d,%d", tone[0], tone[1], tone[2], tone[3], tone[4], tone[5]); put (ctx, "tones", b);
    std::snprintf (b, sizeof b, "%u", (unsigned) sizeof (md_patch)); put (ctx, "patch_bytes", b);
    static char hex[2049];
    const auto* bytes = reinterpret_cast<const uint8_t*> (&p);
    for (uint32_t at = 0, part = 0; at < sizeof p; at += 1024, ++part)
    {
        const uint32_t n = (uint32_t) std::min<size_t> (1024, sizeof p - at);
        for (uint32_t i = 0; i < n; ++i) { hex[2 * i] = kHex[bytes[at + i] >> 4]; hex[2 * i + 1] = kHex[bytes[at + i] & 15]; }
        hex[2 * n] = 0;
        std::snprintf (b, sizeof b, "patch%u", part); put (ctx, b, hex);
    }
}
int hexv (char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
void dLoadKv (void* m, const char* key, const char* value)
{
    Eng* e = E (m);
    RandomScope rs (&e->rnd);
    if (! std::strcmp (key, "biome")) { e->biome = std::atoi (value); e->loaded[0] = true; }
    else if (! std::strcmp (key, "tones"))
        std::sscanf (value, "%d,%d,%d,%d,%d,%d", &e->tone[0], &e->tone[1], &e->tone[2], &e->tone[3], &e->tone[4], &e->tone[5]);
    else if (! std::strcmp (key, "patch_bytes")) { if ((size_t) std::atoi (value) != sizeof (md_patch)) e->loaded[1] = false; }
    else if (! std::strncmp (key, "patch", 5))
    {
        const int part = std::atoi (key + 5);
        auto* bytes = reinterpret_cast<uint8_t*> (&e->base);
        const size_t at = (size_t) part * 1024, len = std::strlen (value) / 2;
        if (part < 0 || at + len > sizeof (md_patch)) return;
        for (size_t i = 0; i < len; ++i) { const int hi = hexv (value[2 * i]), lo = hexv (value[2 * i + 1]); if (hi < 0 || lo < 0) return; bytes[at + i] = (uint8_t) (hi * 16 + lo); }
        if (at + len == sizeof (md_patch))                           // the last part: the project comes back
        {
            MdCore& c = e->core;
            c.out_all_off(); c.clear_audio();
            e->grainHeard = 0;                                       // [stop-grain] a loaded project: no GRAINS rule from before
            c.patch = e->base;
            for (int j = 0; j < 4; ++j) c.smooth[j] = c.unit (c.patch.macro[j]);
            resetPartPhases (c);
            applyLive (*e);
            applyFinish (*e);
            e->dirty = true; publish (*e);
            fillView (*e, e->views[e->vw], 0.0, false, 0);          // (load_kv: the instrument is not rendering)
            e->vw = e->vback.exchange (e->vw | 4, std::memory_order_acq_rel) & 3;
        }
    }
}

// ---- the "use the onboard instrument" switch: Mutable Dreams CLAP state (MDC1) -> DREAMS state ----------------------
// MDC1 (mutable-dreams-clap src/md_core.c): head {magic "MDC1", version 1, patch_bytes, nobj, volume 0..127, keys,
// pad_track, clock, track, family, reserved[6] (0: screen, 1: Internal Sequencer off)}, the live md_patch, then the
// store's objects (preferences, user Biomes, user Tones).
const char* const kConvertFrom[] = { "org.ember16.mutable-dreams", nullptr };
int dConvert (const char* clapId, const void* state, uint32_t bytes, void (*put) (void*, const char*, const char*), void* ctx)
{
    if (clapId == nullptr || std::strcmp (clapId, kConvertFrom[0]) != 0 || state == nullptr) return 0;
    struct Head { uint32_t magic, version, patch_bytes, nobj; int32_t volume, keys, pad_track, clock, track, family, reserved[6]; } h;
    if (bytes < sizeof h) return 0;
    std::memcpy (&h, state, sizeof h);
    if (h.magic != 0x3143444du || h.version != 1u || h.patch_bytes != sizeof (md_patch) || bytes < sizeof h + h.patch_bytes) return 0;
    md_patch p;
    std::memcpy (&p, static_cast<const uint8_t*> (state) + sizeof h, sizeof p);
    char b[96], b2[16];
    const int biome = p.biome_id >= 0 && p.biome_id < MD_BIOMES ? p.biome_id : 0;
    std::snprintf (b, sizeof b, "%d", biome); put (ctx, "p.biome", b);
    // the CLAP's MASTER (0..127; the FM-1's APP_GAIN: gain = (v / 127)^2) -> OUTPUT dB
    const float vol = h.volume < 1 ? 1.0f : (float) h.volume;
    std::snprintf (b, sizeof b, "%.6g", std::fmax (-24.0f, std::fmin (12.0f, 40.0f * std::log10 (vol / 127.0f)))); put (ctx, "p.output", b);
    put (ctx, "p.internal_seq", h.reserved[1] == 1 ? "0" : "1");
    put (ctx, "p.fx", "1");                                          // the plug-in's sound: its own room / echo / grains
    // its finishing preferences: the store's object 2 (OBJ_PREFS, app.c md_saved_preferences_22: the 2.1 record, 224
    // bytes, SHIMMER 2 in performance.favorites bit 508 = byte 223 bits 4-5; then the live trailer, whose reserved[0..1]
    // at 394 / 395 hold VINTAGE (r0 bits 5-6), WIDTH (r1 bits 2-3), AIR (r1 bits 5-6), CHORUS (r1 bit 7)). A shorter
    // (older) record leaves them off, as the plug-in does. ROOM HOLD is not saved by the plug-in (a live switch).
    {
        const auto* b = static_cast<const uint8_t*> (state);
        uint32_t at = (uint32_t) sizeof h + h.patch_bytes;
        int32_t len = -1;
        for (uint32_t i = 0; i < h.nobj && i <= 2 && at + 4 <= bytes; ++i)
        {
            std::memcpy (&len, b + at, 4); at += 4;
            if (i == 2) break;
            if (len > 0) at += (uint32_t) len;
        }
        int air = 0, width = 0, chorus = 0, vintage = 0, shimmer2 = 0;
        if (h.nobj > 2 && len > 0 && at + (uint32_t) len <= bytes)
        {
            const uint8_t* pr = b + at;
            if (len >= 224) { const int v = (pr[223] >> 4) & 3; shimmer2 = v <= 2 ? v : 0; }
            if (len >= 396)
            {
                const unsigned r0 = pr[394], r1 = pr[395];
                width = (r1 >> 2) & 3; air = (r1 >> 5) & 3; chorus = (r1 >> 7) & 1;
                vintage = (r0 >> 5) & 3; if (vintage > 2) vintage = 0;
            }
        }
        const int v5[5] = { air, width, chorus, vintage, shimmer2 };
        const char* k5[5] = { "p.air", "p.width", "p.chorus", "p.vintage", "p.shimmer2" };
        for (int i = 0; i < 5; ++i) { std::snprintf (b2, sizeof b2, "%d", v5[i]); put (ctx, k5[i], b2); }
    }
    std::snprintf (b, sizeof b, "%d", biome); put (ctx, "e.biome", b);
    put (ctx, "e.tones", "0,0,0,0,0,0");                             // the Tones are in the project (tracks) already
    std::snprintf (b, sizeof b, "%u", (unsigned) sizeof (md_patch)); put (ctx, "e.patch_bytes", b);
    static char hex[2049];
    const auto* pb = reinterpret_cast<const uint8_t*> (&p);
    for (uint32_t at = 0, part = 0; at < sizeof p; at += 1024, ++part)
    {
        const uint32_t n = (uint32_t) std::min<size_t> (1024, sizeof p - at);
        for (uint32_t i = 0; i < n; ++i) { hex[2 * i] = kHex[pb[at + i] >> 4]; hex[2 * i + 1] = kHex[pb[at + i] & 15]; }
        hex[2 * n] = 0;
        std::snprintf (b, sizeof b, "e.patch%u", part); put (ctx, b, hex);
    }
    return 1;
}

// ---- dreams-screen: long lists, active parameters, the six-window screen ------------------------------------------
// the Biome families in the CLAP's wheel order (md_core.c lists_make), the Tones by model: from Dreams' static tables
int16_t gFamList[32][128]; uint8_t gFamN[32]; int gFamOf[MD_BIOMES], gPosIn[MD_BIOMES];
int16_t gToneList[MD_MODELS][128]; uint8_t gToneN[MD_MODELS];
void makeLists()
{
    const int nf = (int) (sizeof MdCore::biome_families / sizeof *MdCore::biome_families);
    for (int i = 0; i < MD_BIOMES; ++i) gFamOf[i] = gPosIn[i] = -1;
    for (int p = 0; p < MD_BIOMES; ++p)
    {
        const int id = MdCore::biome_browse_order[p], f = MdCore::biome_bank[id].family;
        if (f >= 0 && f < 32 && f < nf && gFamN[f] < 128) { gFamOf[id] = f; gPosIn[id] = gFamN[f]; gFamList[f][gFamN[f]++] = (int16_t) id; }
    }
    for (int t = 0; t < MD_TONE_PRESETS; ++t) { const int m = MdCore::tone_bank[t].identity & 31u; if (m < MD_MODELS && gToneN[m] < 128) gToneList[m][gToneN[m]++] = (int16_t) t; }
}
int familyCount() { return (int) (sizeof MdCore::biome_families / sizeof *MdCore::biome_families); }
const char* biomeName (int id) { return id >= 0 && id < MD_BIOMES ? MdCore::biome_names + MdCore::biome_names_at[id] : ""; }
const char* toneName (int t) { return t >= 0 && t < MD_TONE_PRESETS ? MdCore::tone_names + MdCore::tone_names_at[t] : ""; }
int dValueText (uint32_t id, int v, char* out, uint32_t n)
{
    if (id == P_BIOME && v >= 0 && v < MD_BIOMES) { std::snprintf (out, n, "%s", biomeName (v)); return 1; }
    if (id >= P_TONE1 && id <= P_TONE6) { std::snprintf (out, n, "%s", v <= 0 ? "BIOME VOICE" : toneName (v - 1)); return v >= 0; }
    if (id == P_MODEL && v >= 0 && v < 25) { std::snprintf (out, n, "%s", kModelName[v]); return 1; }
    return 0;
}
// [modelsounds] MODEL m's ready-made sounds: Dreams' own tones of that model on all six parts; START = the Biome's voices
int dModelSound (int m, int index, const char** name, float* values, uint8_t* set, uint32_t count)
{
    if (m < 0 || m > MD_MODELS || index < 0 || count < P_COUNT || (index > 0 && (m == 0 || index > gToneN[m - 1]))) return 0;
    const int t = index == 0 ? -1 : gToneList[m - 1][index - 1];
    if (name != nullptr) *name = t < 0 ? "START" : toneName (t);
    if (values != nullptr && set != nullptr) for (int i = P_TONE1; i <= P_TONE6; ++i) { values[i] = (float) (t + 1); set[i] = 1; }
    return 1;
}
int dListGroups (uint32_t id) { return id == P_BIOME ? familyCount() : id >= P_TONE1 && id <= P_TONE6 ? 1 + MD_MODELS : 0; }
const char* dGroupName (uint32_t id, int g)
{
    if (id == P_BIOME) return g >= 0 && g < familyCount() ? MdCore::biome_families[g] : nullptr;
    if (id >= P_TONE1 && id <= P_TONE6) return g == 0 ? "BIOME VOICE" : g > 0 && g <= MD_MODELS ? kModelName[g] : nullptr;
    return nullptr;
}
int dGroupValues (uint32_t id, int g, int* out, int max)
{
    int n = 0;
    if (id == P_BIOME && g >= 0 && g < 32) for (int i = 0; i < gFamN[g] && n < max; ++i) out[n++] = gFamList[g][i];
    if (id >= P_TONE1 && id <= P_TONE6)
    {
        if (g == 0 && max > 0) out[n++] = 0;
        else if (g > 0 && g <= MD_MODELS) for (int i = 0; i < gToneN[g - 1] && n < max; ++i) out[n++] = gToneList[g - 1][i] + 1;
    }
    return n;
}
// with FX ONBOARD Dreams' room, echo and shimmer do not run: their knobs do nothing; the grains (GRAIN, SPACE, FREEZE) run
// when GRAINS is on
int dParamActive (const void* m, uint32_t id)
{
    const Eng* e = E (m);                                           // (two atomics: any thread, no snapshot reader)
    const bool internal = e->actInternal.load (std::memory_order_relaxed) != 0;
    switch (id)
    {
        case P_FXLEVEL: case P_ROOM: case P_ECHO: case P_ROOMHOLD: return internal;
        // [stop-grain] the grains' knobs: INTERNAL, or ONBOARD with GRAINS on; GRAINS itself only means something ONBOARD
        case P_SPACE: case P_FREEZE: case P_GRAIN: return internal || e->actGrains.load (std::memory_order_relaxed) != 0;
        case P_GRAINS: return ! internal;
        case P_SHIMMER2: return internal && e->actAir.load (std::memory_order_relaxed) != 0;   // (SHIMMER 2 rides on AIR's octave, in the room)
        default: return 1;
    }
}
// [stop-grain] ALL SOUND OFF (e16_engine.reset_fx, audio thread, after every voice_kill): the effects' tails end now -
// the room, echo, shimmer, diffusion (Dreams' reset_fx: ~100 KB cleared), the grains and their tape (marked empty:
// tape_valid = 0, the 256 KB stay as they are and are never read before they are written again), FINISH's chorus line
// and AIR's follower, the output stage's DC blocker, Journey's anti-click carry. Settings stay.
void dResetFx (void* m)
{
    Eng* e = E (m);
    MdCore& c = e->core;
    c.reset_fx();
    c.tape_valid = 0; c.writehead = c.grainclock = 0; std::memset (c.grains, 0, sizeof c.grains);
    c.feedback_lp = c.grain_noise_lp = 0.0f;
    std::memset (c.chorus_buf, 0, sizeof c.chorus_buf); c.chorus_lp[0] = c.chorus_lp[1] = 0.0f;
    c.air_env = 0.0f; c.air_lp1[0] = c.air_lp1[1] = c.air_lp2[0] = c.air_lp2[1] = 0.0f;
    c.dcx[0] = c.dcx[1] = c.dcy[0] = c.dcy[1] = 0.0f;
    c.journey_release[0] = c.journey_release[1] = 0.0f;
    e->quietFrames = 3u * 44100u;                                    // nothing rings: shared_render says so at once
    e->grainHeard = 0;
}
// the screen's view of this instrument (UI thread)
const char* const kModelShortScreen[MD_MODELS] = { "KICK", "SNARE", "HAT", "FM", "VA", "RINGS", "HARMONIC", "CHOIR", "BASS", "ELEMENTS",
    "MELLOW", "SATIN", "KEYS", "SPECTRAL", "BREATH", "CEDAR", "REED", "SKIN", "BOW", "FLUTE", "FELT", "SILK", "COPPER", "VOWEL" };
int dPartName (const void* m, int part, char* out, uint32_t n)      // [padoct] as the window's own label
{
    const int k = part >= 0 && part < 6 ? E (m)->partModel[part].load (std::memory_order_relaxed) : -1;
    if (k < 0 || k >= MD_MODELS) return 0;                          // (nothing played yet)
    std::snprintf (out, n, "%s", kModelShortScreen[k]);
    return 1;
}
void scrView (void* ctx, DView* v) { *v = latestView (static_cast<Eng*> (ctx)); }
bool hostHas (const Eng* e) { return e->host && e->host->struct_size >= offsetof (e16_host, suggest_page) + sizeof (void*); }
void scrSet (void* ctx, uint32_t id, float v) { auto* e = static_cast<Eng*> (ctx); if (hostHas (e) && e->host->ui_set_param) e->host->ui_set_param (e->host->host_ctx, id, v); }
void scrSuggest (void* ctx, uint32_t page) { auto* e = static_cast<Eng*> (ctx); if (hostHas (e) && e->host->suggest_page) e->host->suggest_page (e->host->host_ctx, page); }
bool hostParts (const Eng* e) { return e->host && e->host->struct_size >= offsetof (e16_host, play_part) + sizeof (void*) && e->host->play_part; }
int scrPlayPart (void* ctx, int part) { auto* e = static_cast<Eng*> (ctx); return hostParts (e) ? e->host->play_part (e->host->host_ctx, part) % 6 : 0; }   // channels 7-16 fold
void scrRedraw (void* ctx) { auto* e = static_cast<Eng*> (ctx); if (hostHas (e) && e->host->request_redraw) e->host->request_redraw (e->host->host_ctx); }
int scrBiomeInfo (void* ctx, int id, int* bpm, uint32_t* seed, int models[6])
{
    auto* e = static_cast<Eng*> (ctx);
    if (id < 0 || id >= MD_BIOMES || e->cat == nullptr) return 0;
    *bpm = MdCore::biome_bank[id].tempo; *seed = MdCore::biome_bank[id].seed;
    md_patch p;
    e->cat->factory_scene (p, id);
    for (int i = 0; i < 6; ++i) models[i] = p.track[i].model;
    return 1;
}
int scrPageKnob (void* ctx, int page, int k, char* label, int n, float* norm, int* part)
{
    const DView& v = latestView (static_cast<Eng*> (ctx));
    for (int i = 0; i < P_COUNT; ++i)
    {
        const e16_param& p = kParams[i];
        if (p.page != page || p.slot != k || (p.flags & E16_PARAM_HIDDEN)) continue;
        std::snprintf (label, (size_t) n, "%s", p.name);
        *norm = e16_to_norm (&p, v.prm[i]);
        *part = i >= P_LEVEL1 && i <= P_LEVEL6 ? i - P_LEVEL1 : i >= P_TONE1 && i <= P_TONE6 ? i - P_TONE1 : -1;
        return 1;
    }
    return 0;
}
void sOpen (void* m, uint16_t, uint16_t)
{
    Eng* e = E (m);
    if (e->scr) return;
    void* cm = std::calloc (1, sizeof (MdCore));
    e->cat = cm ? new (cm) MdCore() : nullptr;
    DScreenHost& h = e->sh;
    h.ctx = e; h.view = scrView; h.set_param = scrSet; h.suggest_page = scrSuggest; h.request_redraw = scrRedraw;
    h.family_count = [] (void*) { return familyCount(); };
    h.family_name = [] (void*, int f) -> const char* { return f >= 0 && f < familyCount() ? MdCore::biome_families[f] : ""; };
    h.family_size = [] (void*, int f) { return f >= 0 && f < 32 ? (int) gFamN[f] : 0; };
    h.family_biome = [] (void*, int f, int pos) { return f >= 0 && f < 32 && pos >= 0 && pos < gFamN[f] ? (int) gFamList[f][pos] : -1; };
    h.family_of = [] (void*, int id) { return id >= 0 && id < MD_BIOMES && gFamOf[id] >= 0 ? gFamOf[id] : 0; };
    h.pos_in = [] (void*, int id) { return id >= 0 && id < MD_BIOMES ? gPosIn[id] : -1; };
    h.biome_name = [] (void*, int id) { return biomeName (id); };
    h.biome_info = scrBiomeInfo;
    h.tone_name = [] (void*, int t) { return toneName (t); };
    h.model_short = [] (void*, int m) -> const char* { return m >= 0 && m < MD_MODELS ? kModelShortScreen[m] : ""; };
    h.model_name = [] (void*, int m) -> const char* { return m >= 0 && m < MD_MODELS ? kModelName[m + 1] : ""; };
    h.page_count = [] (void*) { return (int) gEnginePageCount + 1; };
    h.page_knob = scrPageKnob;
    h.biome_param = P_BIOME;
    h.play_part = scrPlayPart;
    e->scr = dscreen_create (&e->sh);
    dscreen_page (e->scr, e->shownPage);
    e->scrOpen.store (1, std::memory_order_release);
    scrRedraw (e);
}
void sClose (void* m)
{
    Eng* e = E (m);
    e->scrOpen.store (0, std::memory_order_release);
    dscreen_destroy (e->scr); e->scr = nullptr;
    if (e->cat) { e->cat->~MdCore(); std::free (e->cat); e->cat = nullptr; }
}
// the screen's clock is the audio's (frames / 44.1, the CLAP port's now_app): the glows follow the music, not the frames
uint32_t sNowMs (Eng* e) { DView v; scrView (e, &v); return v.ms; }
uint32_t sRender (void* m, uint32_t* px, uint16_t w, uint16_t h, uint16_t stride, uint32_t now, int force, e16_rect* d, uint32_t maxd)
{
    Eng* e = E (m);
    if (! e->scr) return 0;
    static_assert (sizeof (e16_rect) == sizeof (DRect), "one rectangle layout");
    (void) now;                                          // (one clock for frames and touches: the audio's)
    return dscreen_render (e->scr, px, w, h, stride, sNowMs (e), force != 0, reinterpret_cast<DRect*> (d), maxd);
}
int sTouch (void* m, int32_t phase, int32_t x, int32_t y) { Eng* e = E (m); return dscreen_touch (e->scr, phase, x, y, sNowMs (e)); }
int sTurn (void* m, int32_t delta) { Eng* e = E (m); return dscreen_turn (e->scr, delta, sNowMs (e)); }
int sPush (void* m) { Eng* e = E (m); return dscreen_push (e->scr, sNowMs (e)); }
void sPage (void* m, uint32_t page) { Eng* e = E (m); e->shownPage = (int) page; if (e->scr) dscreen_page (e->scr, (int) page); }
int sPref (void*, uint16_t* w, uint16_t* h) { *w = 780; *h = 285; return 1; }
const e16_screen kScreen = { sizeof (e16_screen), sPref, sOpen, sClose, sRender, sTouch, sTurn, sPush, sPage };

e16_engine gEngine;
}

extern "C" __attribute__((visibility("default"))) const e16_engine* e16_get_engine (uint32_t api)
{
    if (api != E16_ENGINE_API) return nullptr;
    static bool made = false;
    if (! made)
    {
        made = true;
        auto cut = [] (char* dst, const char* src)
        {
            int n = 0;
            for (; *src && n < 8; ++src) { char ch = *src; if (ch >= 'a' && ch <= 'z') ch = (char) (ch - 32); if ((unsigned char) ch < 32 || (unsigned char) ch > 126) ch = ' '; dst[n++] = ch; }
            while (n > 0 && dst[n - 1] == ' ') --n;
            dst[n] = 0;
        };
        for (int i = 0; i < MD_BIOMES; ++i) { cut (gBiomeNameBuf[i], MdCore::biome_names + MdCore::biome_names_at[i]); gBiomeNames[i] = gBiomeNameBuf[i]; }
        std::strcpy (gToneNameBuf[0], "BIOME"); gToneNames[0] = gToneNameBuf[0];
        for (int i = 0; i < MD_TONE_PRESETS; ++i) { cut (gToneNameBuf[i + 1], MdCore::tone_names + MdCore::tone_names_at[i]); gToneNames[i + 1] = gToneNameBuf[i + 1]; }
        for (int i = 0; i < 25; ++i) kModels[i] = { kModelName[i], kModelShort[i], kModelCost[i] };
        e16_engine& d = gEngine;
        d.api = E16_ENGINE_API; d.struct_size = sizeof (e16_engine);
        d.id = "org.ember16.dreams"; d.name = "DREAMS"; d.version = "2.5.0-e16.1"; d.author = "EMBER16 (port)";
        d.licence = "GPL-3.0-only";
        d.credit = "Mutable Dreams by Kid Bunka; Plaits, Rings and Elements by Emilie Gillet (Mutable Instruments)";
        d.url = "https://github.com/kidbee85-beep/mutable-dreams";
        d.params = kParams; d.param_count = P_COUNT; d.page_names = kPages; d.page_count = 8;
        d.models = kModels; d.model_count = 25;
        d.flags = E16_ENGINE_POLY | E16_ENGINE_MONO | E16_ENGINE_TAIL | E16_ENGINE_STEREO | E16_ENGINE_COST_ESTIMATE;
        d.max_voices = E16_MAX_VOICES; d.voice_state_size = (uint32_t) sizeof (MdCore::HV);
        d.engine_state_size = (uint32_t) sizeof (Eng); d.state_align = 16; d.max_tail_ms = 30000; d.native_rate = 0;
        d.voice_cost = kModelCost[0]; d.shared_cost = kSharedCost;
        d.init = dInit; d.destroy = dDestroy; d.voice_init = dVoiceInit; d.set_param = dSetParam; d.block_begin = dBlockBegin;
        d.set_key = dSetKey;                                             // [globalkey]
        d.voice_start = dVoiceStart; d.voice_release = dVoiceRelease; d.voice_kill = dVoiceKill; d.voice_render = dVoiceRender;
        d.shared_render = dSharedRender; d.save_kv = dSaveKv; d.load_kv = dLoadKv;
        d.convert_from = kConvertFrom; d.convert_state = dConvert;
        makeLists();
        d.value_text = dValueText; d.list_groups = dListGroups; d.group_name = dGroupName; d.group_values = dGroupValues;
        d.param_active = dParamActive; d.screen = &kScreen;
        d.model_sound = dModelSound;                                 // [modelsounds]
        d.reset_fx = dResetFx;                                       // [stop-grain] ALL SOUND OFF
        d.part_count = 6; d.part_name = dPartName;                       // [padoct]
    }
    return &gEngine;
}
