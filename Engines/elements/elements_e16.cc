// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors. Elements: Copyright 2014-2015 Emilie Gillet (MIT), upstream/.
//
// ELEMENTS as an EMBER16 instrument (juce/app/engines/e16_engine.h): plucks, mallets, bows and breath on strings, wood, glass, metal
// and skin. One Elements voice per EMBER16 voice (el_dsp.h), at the module's 32 kHz in its 16-sample blocks (a small FIFO; the
// host resamples the sum); the module's room is shared by all voices. docs/ELEMENTS.md.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <new>
#include "el_dsp.h"
#include "body.h"
#include "elements/dsp/fx/reverb.h"
#include "stmlib/utils/random.h"
#include "../../juce/app/engines/e16_engine.h"
#include "../plaits/screen/plaits_screen.h"

#define E16_EXPORT extern "C" __attribute__((visibility("default")))

namespace
{
enum Pid : uint32_t
{   // append only
    P_PRESET = 0, P_HARD, P_GEOMETRY, P_BRIGHT, P_DAMP, P_SPACE,
    P_MALLET, P_STRIKE, P_POSITION, P_MODEL, P_VEL_HARD, P_VEL_LEVEL,
    P_BOW, P_BOW_TIMBRE, P_BLOW, P_FLOW, P_BLOW_TIMBRE, P_CONTOUR,
    P_OCTAVE, P_FINE, P_LEVEL, P_RELEASE, P_PRESS, P_SAMPLE,
    P_SQUEEZE, P_MUTE, P_IMPACT, P_GLIDE, P_RANGE, P_SIZE,                          // TALK: a drum whose skin is pulled tighter while it rings
    P_BODY, P_CLICK, P_DROP, P_DROP_TIME, P_DRIVE, P_SUB,                             // MODEL = BODY: what is struck (body.h)
    P_COUNT
};
enum Press { PR_OFF = 0, PR_BRIGHT, PR_BOW, PR_BLOW, PR_MUTE, PR_SQUEEZE };
constexpr float kSmallest = 13.0f, kGangan = 17.0f;   // SIZE: the head in cm (museum pieces: 13 to 28)
// the talking drums' build (fitted by ear with the user, then to real drums playing the same phrases). E16_TUNE: a test build may move them
#ifdef E16_TUNE
#define DRUM(n, v) float n = v;
#else
#define DRUM(n, v) constexpr float n = v;
#endif
DRUM (kHands, 1.0f)
DRUM (kFingerRing, 0.075f)
DRUM (kPalmRing, 0.030f)
DRUM (kHandPat, 0.9f)
DRUM (kHandTone, 0.10f)
DRUM (kChokeFinger, 0.075f)
DRUM (kChokePalm, 0.016f)
DRUM (kDyn, 1.6f)
DRUM (kGhostUp, 1.0f)
DRUM (kHandUp, 1.5f)
DRUM (kFingerPat, 1.8f)
DRUM (kPalmThud, 5.0f)
DRUM (kGhostClick, 0.8665f)
DRUM (kGhostPush, 0.3046f)
DRUM (kGhostBody, 0.4577f)
DRUM (kGhostBright, 0.5968f)
DRUM (kGhostDull, 0.1763f)
DRUM (kKnock, -2.2f)
DRUM (kKnockHz, 215.0f)
DRUM (kKnockFall, 0.011f)
DRUM (kPipe, 0.6f)
DRUM (kPipeHz, 480.0f)
DRUM (kSlapIn, 1.21623f)
DRUM (kSlapOut, 0.36879f)
DRUM (kBelly, 0.09709f)
DRUM (kLooseRing, 0.05f)
DRUM (kHollowHz, 140.02539f)
DRUM (kSkin, 1.39178f)
DRUM (kRound, 0.16531f)
DRUM (kHollow, 2.68858f)
DRUM (kHollowQ, 1.52998f)
DRUM (kSing, 0.54594f)
DRUM (kSingSkin, 0.05f)
DRUM (kHitDrop, 0.02142f)
DRUM (kSlapFall, 147.12407f)
DRUM (kSlapTone, 0.04212f)
DRUM (kBellyUp, 0.01069f)
DRUM (kBellyRing, 0.11778f)
DRUM (kBellyRingD, 0.40403f)
DRUM (kHead, 0.5f)
DRUM (kHeadUp, 1.49f)
#undef DRUM
constexpr float kSqueeze = 24.0f;                        // semitones: the most SQUEEZE and RANGE reach
#include "elements_presets.inc"
#include "elements_cost.inc"
const char* const kGroups[5] = { "STRING", "WOOD", "GLASS", "METAL", "SKIN" };
constexpr int kBodyModel = 3;
const char* const kModelNames[4] = { "MODAL", "STRING", "STRINGS", "BODY" };
const char* gBodyNames[el::kBodyCount];
const char* const kPress[6] = { "OFF", "BRIGHT", "BOW", "BLOW", "MUTE", "SQUEEZE" };
const char* const kSample[17] = { "OFF", "TRACK 1", "TRACK 2", "TRACK 3", "TRACK 4", "TRACK 5", "TRACK 6", "TRACK 7", "TRACK 8", "TRACK 9", "TRACK 10", "TRACK 11", "TRACK 12", "TRACK 13", "TRACK 14", "TRACK 15", "TRACK 16" };
const char* const kPages[6] = { "MACROS", "STRIKE", "BOW + BLOW", "TUNE", "TALK", "BODY" };
const char* gPresetValues[kPresetCount]; const char* gPresetNames[kPresetCount];
constexpr int kSampleMax = 16000;                       // half a second of the player's own mallet

e16_param P (uint32_t id, const char* key, const char* name, const char* sn, float mn, float mx, float df, uint8_t unit, uint32_t flags = 0, const char* const* names = nullptr)
{
    e16_param p {};
    p.id = id; p.key = key; p.name = name; p.short_name = sn; p.min = mn; p.max = mx; p.def = df; p.unit = unit;
    p.curve = E16_CURVE_LINEAR; p.smoothing = E16_SMOOTH_BLOCK; p.page = (uint8_t) (id / 6); p.slot = (uint8_t) (id % 6); p.flags = flags; p.value_names = names;
    return p;
}
e16_param gParams[P_COUNT];

int presetValues (int k, float* v, uint8_t* set, uint32_t count)
{
    if (k < 0 || k >= kPresetCount || count < P_COUNT) return 0;
    const Preset& p = kPresets[k];
    const struct { int id; float v; } to[] = { { P_HARD, p.hard }, { P_GEOMETRY, p.geom }, { P_BRIGHT, p.bright }, { P_DAMP, p.damp }, { P_SPACE, p.space }, { P_MALLET, p.mallet }, { P_STRIKE, p.strike },
        { P_POSITION, p.pos }, { P_MODEL, (float) p.model }, { P_BOW, p.bow }, { P_BOW_TIMBRE, p.bowT }, { P_BLOW, p.blow }, { P_FLOW, p.flow }, { P_BLOW_TIMBRE, p.blowT }, { P_CONTOUR, p.contour },
        { P_OCTAVE, p.oct }, { P_LEVEL, p.level }, { P_PRESS, (float) p.press }, { P_SQUEEZE, p.squeeze }, { P_MUTE, 0.0f }, { P_IMPACT, p.impact }, { P_GLIDE, p.glide }, { P_RANGE, p.range }, { P_SIZE, p.size },
        { P_BODY, (float) p.body }, { P_CLICK, p.click }, { P_DROP, p.drop }, { P_DROP_TIME, p.dropMs }, { P_DRIVE, p.drive }, { P_SUB, p.sub } };
    for (const auto& x : to) { v[x.id] = x.v; set[x.id] = 1; }
    return 1;                                           // VEL, FINE, RELEASE and YOUR SAMPLE stay as the player has them
}
void makeParams()
{
    for (int i = 0; i < el::kBodyCount; ++i) gBodyNames[i] = el::kBodies[i].name;
    for (int i = 0; i < kPresetCount; ++i) { gPresetValues[i] = kPresets[i].value; gPresetNames[i] = kPresets[i].name; }
    const uint32_t V = E16_PARAM_VOICE_MOD, S = E16_PARAM_STEPPED;
    const uint8_t U = E16_UNIT_PERCENT;
    const e16_param p[P_COUNT] = {
        P (P_PRESET, "preset", "PRESET", "PRST", 0, kPresetCount - 1, 0, E16_UNIT_NONE, S | E16_PARAM_PRESET | E16_PARAM_NO_MOD, gPresetValues),
        P (P_HARD, "hardness", "HARDNESS", "HARD", 0, 1, 0, U, V), P (P_GEOMETRY, "geometry", "GEOMETRY", "GEOM", 0, 1, 0, U, V), P (P_BRIGHT, "brightness", "BRIGHTNESS", "BRIT", 0, 1, 0, U, V),
        P (P_DAMP, "damping", "DAMPING", "DAMP", 0, 1, 0, U, V), P (P_SPACE, "space", "SPACE", "SPCE", 0, 1, 0, U),
        P (P_MALLET, "mallet", "MALLET", "MLLT", 0, 1, 0, U, V), P (P_STRIKE, "strike", "STRIKE", "STRK", 0, 1, 0, U, V), P (P_POSITION, "position", "POSITION", "POS", 0, 1, 0, U, V),
        P (P_MODEL, "model", "MODEL", "MODL", 0, 3, 0, E16_UNIT_NONE, S | E16_PARAM_MODEL, kModelNames),
        P (P_VEL_HARD, "vel_hard", "VEL > HARD", "VHRD", 0, 1, 0.3f, U), P (P_VEL_LEVEL, "vel_level", "VEL > LEVEL", "VLEV", 0, 1, 0.8f, U),
        P (P_BOW, "bow", "BOW", "BOW", 0, 1, 0, U, V), P (P_BOW_TIMBRE, "bow_timbre", "BOW TIMBRE", "BOWT", 0, 1, 0, U, V), P (P_BLOW, "blow", "BLOW", "BLOW", 0, 1, 0, U, V),
        P (P_FLOW, "flow", "FLOW", "FLOW", 0, 1, 0, U, V), P (P_BLOW_TIMBRE, "blow_timbre", "BLOW TIMBRE", "BLWT", 0, 1, 0, U, V), P (P_CONTOUR, "contour", "CONTOUR", "CONT", 0, 1, 0, U, V),
        P (P_OCTAVE, "octave", "OCTAVE", "OCT", -3, 3, 0, E16_UNIT_NONE, S | E16_PARAM_BIPOLAR), P (P_FINE, "fine", "FINE", "FINE", -100, 100, 0, E16_UNIT_CENTS, E16_PARAM_BIPOLAR),
        P (P_LEVEL, "level", "LEVEL", "LEVL", 0, 1, 0, U), P (P_RELEASE, "release", "RELEASE", "REL", 20, 10000, 10000, E16_UNIT_MS),
        P (P_PRESS, "press_to", "PRESSURE >", "PRES", 0, 5, 0, E16_UNIT_NONE, S | E16_PARAM_NO_MOD, kPress), P (P_SAMPLE, "sample", "YOUR SAMPLE", "SMPL", 0, 16, 0, E16_UNIT_NONE, S | E16_PARAM_NO_MOD, kSample),
        P (P_SQUEEZE, "squeeze", "SQUEEZE", "SQZE", 0, kSqueeze, 0, E16_UNIT_SEMITONES, V), P (P_MUTE, "mute", "MUTE", "MUTE", 0, 1, 0, U, V), P (P_IMPACT, "impact", "IMPACT", "IMPC", 0, 1, 0, U), P (P_GLIDE, "glide", "GLIDE", "GLID", 5, 500, 40, E16_UNIT_MS), P (P_RANGE, "range", "RANGE", "RNGE", 1, kSqueeze, 12, E16_UNIT_SEMITONES), P (P_SIZE, "size", "SIZE", "SIZE", 11, 30, kSmallest, E16_UNIT_NONE, S),
        P (P_BODY, "body", "BODY", "BODY", 0, el::kBodyCount - 1, 0, E16_UNIT_NONE, S, gBodyNames), P (P_CLICK, "click", "CLICK", "CLCK", 0, 1, 0, U, V), P (P_DROP, "drop", "DROP", "DROP", 0, 24, 0, E16_UNIT_SEMITONES, V),
        P (P_DROP_TIME, "drop_time", "DROP TIME", "DTIM", 5, 300, 40, E16_UNIT_MS), P (P_DRIVE, "drive", "DRIVE", "DRIV", 0, 1, 0, U, V), P (P_SUB, "sub", "SUB", "SUB", 0, 1, 0, U, V),
    };
    float v[P_COUNT] = {}; uint8_t set[P_COUNT] = {}; presetValues (0, v, set, P_COUNT);
    for (int i = 0; i < P_COUNT; ++i) { gParams[i] = p[i]; if (set[i]) gParams[i].def = v[i]; }
    gParams[P_RELEASE].curve = gParams[P_GLIDE].curve = gParams[P_DROP_TIME].curve = E16_CURVE_EXP;
}
e16_model gModels[4];
std::atomic<float> gSqueeze { 0.0f };                    // of the instrument whose screen is open (one at a time)

// [modelsounds] ELEMENTS' ready-made sounds are its PRESETs; a MODEL's START (INIT) = a plain middle: one soft hit, nothing added
int modelSound (int m, int index, const char** name, float* values, uint8_t* set, uint32_t count)
{
    if (m < 0 || m > 3 || index != 0 || count < P_COUNT) return 0;
    if (name != nullptr) *name = "START";
    if (values == nullptr || set == nullptr) return 1;
    for (int i = 0; i < P_COUNT; ++i) if (i != P_PRESET && i != P_MODEL) { values[i] = std::max (0.0f, gParams[i].min); set[i] = 1; }
    const auto put = [&] (int i, float v) { values[i] = v; };
    put (P_HARD, .5f); put (P_GEOMETRY, m == 0 ? .3f : .5f); put (P_BRIGHT, .5f); put (P_DAMP, m == 3 ? .4f : .6f); put (P_MALLET, .6f); put (P_STRIKE, .7f); put (P_POSITION, .3f);
    for (int i : { P_BOW_TIMBRE, P_BLOW_TIMBRE, P_FLOW, P_CONTOUR }) put (i, .5f);
    for (int i : { P_VEL_HARD, P_VEL_LEVEL, P_RELEASE, P_DROP_TIME }) put (i, gParams[i].def);
    put (P_LEVEL, .7f);
    return 1;
}
struct VoiceState;
struct EngineState
{
    float v[P_COUNT];
    alignas (64) Shown shown;
    const e16_host* host; PScreen* scr; uint32_t taps;       // ghost taps since the last real hit
    VoiceState* slot[16]; int slots;
    float strip, stripShown;                             // the touch strip: 0..1 of RANGE, -1 = no finger
    uint32_t notes; int key, piece; float level;        // audio thread: for the screen
    // the room
    elements::Reverb reverb; uint16_t room[32768];
    float amount, fL[el::kBlock], fR[el::kBlock]; bool roomOn; int roomQuiet; bool roomClean;
    // the player's own mallet: two copies, the audio side reads the one named by `which`
    std::atomic<int> which, wanted; std::atomic<int> len[2]; float smp[2][kSampleMax];
};
struct VoiceState
{
    float arm, lean, easing, since;                      // PRESSURE > SQUEEZE: see padArm()
    el::Voice voice; el::Body body; bool struck;
    float fifoL[el::kBlock], fifoR[el::kBlock]; int fifoPos;
    uint32_t rng; float velocity, relEnv, spread, level, shownPeak; float dc[4]; int lowFirst, quiet, rawQuiet, smpAt, smpWhich; float smpLp, bend, pull, drop, hand, headLp, belly, bellyPh, bellyUp, boom, shell[4], pipe[4], knock, knockPh; int headAt, by, choked;
    bool gate, killed, asleep;
};
inline const EngineState& es (const void* e) { return *static_cast<const EngineState*> (e); }
inline VoiceState& vs (void* v) { return *static_cast<VoiceState*> (v); }
float clamp01 (float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

int init (void* engine, const e16_host* host)
{
    auto& s = *new (engine) EngineState();
    for (int i = 0; i < P_COUNT; ++i) { s.v[i] = gParams[i].def; s.shown.v[i].store (gParams[i].def, std::memory_order_relaxed); }
    s.strip = s.stripShown = -1.0f;
    s.host = host; s.shown.key.store (-1, std::memory_order_relaxed);
    s.reverb.Init (s.room); s.roomClean = true;
    return 0;
}
void voiceInit (void* engine, void* voice)
{
    auto& s = *static_cast<EngineState*> (engine); auto* v = new (voice) VoiceState;
    if (s.slots < 16) s.slot[s.slots++] = v;
    v->rng = 0x21u + (uint32_t) s.slots * 7919u; v->voice.init(); v->body.clear(); v->struck = false; v->voice.str[0].seed = v->rng;
    v->fifoPos = el::kBlock; v->killed = true; v->asleep = v->gate = false; v->relEnv = 1.0f; v->spread = v->level = -1.0f; v->smpAt = 1 << 30; v->bend = -1.0f; v->pull = 0.0f; v->drop = 0.0f; v->hand = 1.0f; v->headAt = 1 << 30; v->by = 0; v->choked = 0; v->headLp = 0.0f; v->belly = v->bellyPh = v->bellyUp = v->boom = 0.0f; std::memset (v->shell, 0, sizeof v->shell); std::memset (v->pipe, 0, sizeof v->pipe); v->knock = v->knockPh = 0.0f;
}
void setParam (void* engine, uint32_t id, float value)
{
    if (id >= P_COUNT) return;
    auto& s = *static_cast<EngineState*> (engine);
    s.v[id] = value; s.shown.v[id].store (value, std::memory_order_relaxed);
    if (id == P_SAMPLE) s.wanted.store ((int) value, std::memory_order_relaxed);
}
void blockBegin (void* engine, const e16_block*)          // what the open screen shows (as PLAITS)
{
    auto& s = *static_cast<EngineState*> (engine);
    if (s.shown.open.load (std::memory_order_relaxed) == 0) return;
    const bool note = s.notes != s.shown.notes.load (std::memory_order_relaxed), arm = std::fabs (s.strip - s.stripShown) > 0.015f;   // (the arm moves on the picture before a hit, too)
    if ((++s.piece & 7) != 0 && ! note) return;
    if (arm) { s.stripShown = s.strip; if (s.host->request_redraw) s.host->request_redraw (s.host->host_ctx); }
    float pk = 0.0f; int held = 0;
    for (int i = 0; i < s.slots; ++i) { const auto& v = *s.slot[i]; if (v.killed) continue; held += v.gate && ! v.asleep; pk = std::max (pk, v.shownPeak); }
    { float up = 0.0f, top = -1.0f; for (int i = 0; i < s.slots; ++i) { const auto& v = *s.slot[i]; if (! v.killed && v.shownPeak > top) { top = v.shownPeak; up = v.bend; } } if (s.strip >= 0.0f) up = std::max (up, s.strip * s.v[P_RANGE]); gSqueeze.store (std::min (12.0f, up * 12.0f / std::max (1.0f, s.v[P_RANGE])), std::memory_order_relaxed); }
    s.level = std::max (pk, s.level * 0.8f);
    s.shown.level.store (s.level, std::memory_order_relaxed); s.shown.held.store (s.v[P_BOW] > 0.0f || s.v[P_BLOW] > 0.0f ? held : 0, std::memory_order_relaxed);
    if (note)
    {
        s.shown.key.store (s.key, std::memory_order_relaxed); s.shown.notes.store (s.notes, std::memory_order_relaxed);
        if (s.host->request_redraw) s.host->request_redraw (s.host->host_ctx);
    }
}
void voiceStart (void* engine, void* voice, const e16_note* n)
{
    auto& v = vs (voice); auto& s = *static_cast<EngineState*> (engine);
    ++s.notes; s.key = n->key;
    v.velocity = n->velocity; v.quiet = v.rawQuiet = 0; v.asleep = false; v.relEnv = 1.0f;
    if (v.arm > 0.02f) v.bend = -1.0f;                  // the arm let go between the hits: the new one starts at its own tone
    v.arm = v.lean = v.easing = v.since = 0.0f;
    if (v.killed) v.spread = v.level = v.bend = -1.0f;   // (a new hit on a drum still ringing keeps its squeeze and moves on from there)
    v.killed = false; v.gate = true;
    if (n->flags & E16_START_LEGATO) return;
    // a drummer's ghost taps take turns: fingers, the stick, the palm. The hand also chokes what still rings:
    // fingers cut it short and leave some tone, the palm stops it dead (so does a hit with MUTE over half)
    v.by = 0; v.choked = 0;
    if (kHands > 0.0f && s.v[P_IMPACT] > 0.0f)
    {
        if (n->velocity > 0.55f) s.taps = 0;
        else { static const uint8_t turn[4] = { 1, 0, 2, 1 }; v.by = turn[s.taps++ & 3]; }
        if (v.by != 0 || s.v[P_MUTE] > 0.5f) for (int i = 0; i < s.slots; ++i) if (s.slot[i] != &v && ! s.slot[i]->killed) s.slot[i]->choked = std::max (s.slot[i]->choked, v.by == 1 ? 1 : 2);
    }
    v.hand = 1.0f; v.headAt = 0; v.headLp = 0.0f; if (v.belly < 1.0e-3f) v.bellyPh = v.bellyUp = 0.0f; v.knock = s.v[P_IMPACT] * n->velocity * std::sqrt (n->velocity); v.knockPh = 0.0f; v.boom = 0.0f; v.belly = clamp01 (n->velocity) * clamp01 (n->velocity) * s.v[P_IMPACT]; v.drop = kHitDrop * s.v[P_IMPACT] * clamp01 (n->velocity) * (1.0f + 1.5f * s.v[P_IMPACT] * std::max (0.0f, n->velocity - 0.7f));
    v.struck = true;
    if (v.voice.gateWas) v.lowFirst = 1;                  // one block with the gate down: the exciters want an edge
    v.smpWhich = s.which.load (std::memory_order_acquire); v.smpAt = s.v[P_SAMPLE] > 0.0f ? 0 : 1 << 30; v.smpLp = 0.0f;
}
void voiceRelease (void*, void* voice) { vs (voice).gate = false; vs (voice).quiet = 0; }
void end (VoiceState& v) { v.voice.kill(); v.body.clear(); std::memset (v.shell, 0, sizeof v.shell); std::memset (v.dc, 0, sizeof v.dc); v.killed = true; v.asleep = v.gate = false; v.lowFirst = 0; v.fifoPos = el::kBlock; }
void voiceKill (void*, void* voice) { end (vs (voice)); }

// PRESSURE > SQUEEZE: the pad read as an arm, 0..1. A pad reports the blow itself as pressure, about as strong as the hit, and nothing
// once the finger is off: taken as it comes, every stroke sprang up and fell back (user 2026-12-24: "watery"). So: the blow is not a
// squeeze, leaning on the pad after it is (more than the finger rests with); the tone follows a firmer press at once and an easing one
// only when it is meant (a clear step, longer than a finger takes to lift); let go = the drum rings out at the tone it has.
constexpr float kBlow = 0.09f, kEase = 0.07f, kMeant = 0.12f, kRest = 0.05f;    // s, s, 0..1, 0..1
float padArm (VoiceState& v, float pr)
{
    constexpr float dt = (float) el::kBlock / el::kRate;
    if (! v.gate) return v.arm;
    v.since += dt;                                                              // (a keyboard's pressure comes long after its hit: no blow in it)
    if (pr <= 0.0f) return v.arm;
    if (v.since < kBlow) { v.lean = std::min (pr, 0.6f); return v.arm; }
    v.lean = std::min (v.lean, pr);                                             // the finger settles after the blow
    const float want = clamp01 ((pr - v.lean - kRest) / (0.95f - v.lean - kRest));
    if (want > v.arm + (v.easing < 0.0f ? 0.001f : 0.03f)) { v.easing = -1.0f; v.arm += (want - v.arm) * (1.0f - std::exp (-dt / 0.030f)); }
    else if (want < v.arm - kMeant || (v.easing > kEase && want < v.arm))
    {
        v.easing = std::max (v.easing, 0.0f) + dt; if (v.easing > kEase) v.arm += (want - v.arm) * (1.0f - std::exp (-dt / 0.040f));
    }
    else v.easing = 0.0f;
    return v.arm;
}
void renderChunk (const EngineState& s, VoiceState& v, const e16_voice_ctl* ctl)
{
    const float* m = ctl->param_mod;
    const auto val = [&] (int i) { return m ? clamp01 (s.v[i] + m[i]) : s.v[i]; };
    const int press = (int) s.v[P_PRESS]; const float pr = clamp01 (ctl->pressure);
    el::Patch p;
    p.model = (int) s.v[P_MODEL]; p.contour = val (P_CONTOUR);
    p.bow = val (P_BOW); if (press == PR_BOW) p.bow = clamp01 (p.bow + pr * (1.0f - p.bow));
    p.blow = val (P_BLOW); if (press == PR_BLOW) p.blow = clamp01 (p.blow + pr * (1.0f - p.blow));
    p.bowTimbre = val (P_BOW_TIMBRE); p.flow = val (P_FLOW); p.blowTimbre = val (P_BLOW_TIMBRE);
    p.strike = val (P_STRIKE); p.mallet = std::min (val (P_MALLET), 0.9999f);
    p.strikeTimbre = std::min (clamp01 (val (P_HARD) + s.v[P_VEL_HARD] * (v.velocity - 0.7f)), 0.9999f);
    p.geometry = std::min (val (P_GEOMETRY), 0.9995f); p.brightness = val (P_BRIGHT); if (press == PR_BRIGHT) p.brightness = clamp01 (p.brightness + pr * 0.6f);
    p.damping = val (P_DAMP); if (press == PR_MUTE) p.damping *= 1.0f - pr;
    float hold = 1.0f;                                       // what the hand takes away, per sample
    // IMPACT: the flat head of a stick: a slap that is there at once at every strength (below); a harder hit is brighter and digs deeper.
    // MUTE: the hand on the skin, also while it rings: it stops sooner and the bright part goes first
    const float impact = s.v[P_IMPACT];
    if (const float im = impact * (v.velocity - 0.7f); im != 0.0f) { const float k = im > 0.0f ? 1.0f : 0.3f; p.strikeTimbre = std::min (clamp01 (p.strikeTimbre + im * 0.9f * k), 0.9999f); p.brightness = clamp01 (p.brightness + im * 0.5f * k); p.strike = clamp01 (p.strike * (1.0f + im * k)); }
    // a bigger drum: the same stick is small on it (rounder), its skin rings for longer, its body is louder
    const float ghost = impact > 0.0f ? clamp01 ((0.75f - v.velocity) * 2.5f) : 0.0f, soft = ghost * ghost * (3.0f - 2.0f * ghost);     // 0 = a real hit, 1 = a ghost tap (velocity 0.35 and less)
    if (soft > 0.0f) p.brightness = clamp01 (p.brightness + kGhostBright * soft);
    const float big = impact > 0.0f ? std::log2 (s.v[P_SIZE] / kGangan) : 0.0f;
    if (big != 0.0f) { p.brightness = clamp01 (p.brightness * std::exp (-0.45f * big)); p.strikeTimbre = std::min (clamp01 (p.strikeTimbre - 0.10f * big), 0.9999f); p.damping = clamp01 (p.damping + 0.07f * big); }
    if (const float mu = val (P_MUTE); mu > 0.0f) { p.damping *= 1.0f - 0.92f * mu; p.brightness *= 1.0f - 0.6f * mu; hold = std::exp (-mu * mu * 1.0f / (0.055f * el::kRate)); }
    if (v.by != 0) { p.strikeTimbre *= 0.35f; p.strike *= v.by == 1 ? 0.75f : 0.6f; p.brightness *= 0.55f; hold *= std::exp (-1.0f / ((v.by == 1 ? kFingerRing : kPalmRing) * el::kRate)); }   // flesh, not wood: dull, and it stays on the skin
    if (v.choked) hold *= std::exp (-1.0f / ((v.choked == 1 ? kChokeFinger : kChokePalm) * el::kRate));
    p.position = val (P_POSITION);
    // SPACE: the module's knob from where its dry output ends (0.1): width up to 0.7, the room from the middle
    const float spreadTo = std::min (s.v[P_SPACE] * 0.9f, 0.7f); if (v.spread < 0.0f) v.spread = spreadTo;
    p.wide = p.model != el::MODAL || spreadTo > 0.0f || v.spread > 0.0f;
    // TALK: SQUEEZE (knob, lock, LFO; PRESSURE > SQUEEZE: the pad) pulls the skin tighter: the ringing drum climbs to it over GLIDE.
    // HIT DROP: a hard hit stretches the skin for a moment, the tone falls back in about 30 ms
    float to = s.v[P_SQUEEZE] + (m ? kSqueeze * m[P_SQUEEZE] : 0.0f) + (press == PR_SQUEEZE ? s.v[P_RANGE] * padArm (v, pr) : 0.0f); to = to < 0.0f ? 0.0f : to > kSqueeze ? kSqueeze : to;
    if (s.strip >= 0.0f && s.v[P_IMPACT] > 0.0f) to = std::max (to, s.strip * s.v[P_RANGE]);                        // the other hand on the touch strip: the tighter one wins
    if (v.bend < 0.0f) v.bend = v.pull = to;
    else if (v.bend != to || v.pull != to)
    {   // an arm, not a switch: eases in and out (two equal steps of smoothing); GLIDE = the time from 10 to 90 % of the way
        const float k = 1.0f - std::exp (-(float) el::kBlock * 3.36f / (s.v[P_GLIDE] * 0.001f * el::kRate));
        v.pull += (to - v.pull) * k; v.bend += (v.pull - v.bend) * k; if (std::fabs (to - v.bend) < 1.0e-3f && std::fabs (to - v.pull) < 1.0e-3f) v.bend = v.pull = to;
    }
    if (v.drop > 0.0f) { v.drop *= 0.9835f; if (v.drop < 1.0e-3f) v.drop = 0.0f; }
    // the same skin at the same tension: twice as wide = an octave lower (in whole semitones, so it stays in tune with the song)
    const float size = s.v[P_SIZE], note = ctl->pitch + v.bend + v.drop + std::floor (12.0f * std::log2 (kSmallest / size) + 0.5f) + 12.0f * s.v[P_OCTAVE] + s.v[P_FINE] * 0.01f, f = std::min (440.0f / el::kRate * exp2f ((note - 69.0f) * (1.0f / 12.0f)), 0.4f);
    const float vel = 0.7f + s.v[P_VEL_LEVEL] * (v.velocity - 0.7f);
    bool gate = v.gate; if (v.lowFirst > 0) { gate = false; --v.lowFirst; }

    float own[el::kBlock]; const float* extra = nullptr;     // the player's own mallet; HARDNESS closes a low-pass on it
    if (v.lowFirst == 0 && v.smpAt < (1 << 30))
    {
        const int len = s.len[v.smpWhich].load (std::memory_order_acquire); const float c = 0.03f + 0.97f * p.strikeTimbre * p.strikeTimbre, g = p.strike;
        for (int i = 0; i < el::kBlock; ++i) { const float x = v.smpAt < len ? s.smp[v.smpWhich][v.smpAt] : 0.0f; ++v.smpAt; v.smpLp += c * (x - v.smpLp); own[i] = v.smpLp * g; }
        if (v.smpAt >= len + 256) v.smpAt = 1 << 30;
        extra = own; if (len > 0) p.strike = 0.0f;           // it takes the built-in mallet's place
    }
    // a loose skin booms: below 110 Hz the hollow body of the drum joins in (below), and the skin rings on a little
    const float loose = impact > 0.0f ? clamp01 (110.0f / (f * el::kRate) - 1.0f) : 0.0f;
    if (impact > 0.0f && v.bend > 0.0f) p.damping = clamp01 (p.damping + kSingSkin * clamp01 (v.bend / std::max (4.0f, s.v[P_RANGE])) * (1.0f - val (P_MUTE)));
    if (loose > 0.0f) p.damping = clamp01 (p.damping + kLooseRing * loose * (1.0f - val (P_MUTE)));
    float slap[el::kBlock], head[el::kBlock]; bool slaps = false;
    if (impact > 0.0f && v.lowFirst == 0 && v.headAt < 640)
    {   // 20 ms at most: up in a quarter of a millisecond, gone in a few; leather on skin = a short push and a dull rustle
        slaps = true; const float width = std::exp (-0.5f * big), c = (kSlapTone + 0.45f * v.velocity) * width * (1.0f - kGhostDull * soft), push = kSlapIn * (1.0f + (kGhostPush - 1.0f) * soft), up = v.by ? 0.028f : 0.125f, len = v.by ? 0.45f : 1.0f, dull = v.by ? kHandTone : c;
        for (int i = 0; i < el::kBlock; ++i, ++v.headAt)
        {
            const float t = (float) v.headAt * width, top = 1.0f / up, env = (t < top ? (t + 1.0f) * up : std::exp (-(t - top) * (1.0f / (kSlapFall * len)))) * impact;
            v.headLp += dull * (stmlib::Random::GetFloat() * 2.0f - 1.0f - v.headLp); const float x = (v.headLp * 0.9f + (t < 40.0f ? 0.55f : 0.0f)) * env; slap[i] = x * push + (extra != nullptr ? extra[i] : 0.0f); head[i] = x;
        }
    }
    float raw[el::kBlock], C[el::kBlock], S[el::kBlock];
    if (p.model == kBodyModel)
    {
        const el::BodyPatch b { (int) s.v[P_BODY], p.strikeTimbre, p.geometry, p.brightness, p.damping, p.position, val (P_MALLET), extra != nullptr ? val (P_STRIKE) : p.strike, val (P_CLICK),
            m ? std::max (0.0f, std::min (24.0f, s.v[P_DROP] + 24.0f * m[P_DROP])) : s.v[P_DROP], s.v[P_DROP_TIME] * 0.001f, val (P_DRIVE), val (P_SUB), clamp01 (vel), p.bow, p.blow };
        if (v.struck && v.lowFirst == 0) { v.struck = false; v.body.hit (b, el::kRate); }
        v.body.process (b, f, slaps ? slap : extra, C, S, el::kBlock, el::kRate); (void) raw; (void) gate;
    }
    else v.voice.process (p, f, clamp01 (vel), gate, slaps ? slap : extra, raw, C, S, el::kBlock, false);

    if (p.model == el::STRING || p.model == el::STRINGS)    // a hit leaves a little DC running round a string: taken off (8 Hz)
        for (int c = 0; c < 2; ++c)
        {
            float* const x = c ? S : C; float x1 = v.dc[c * 2], y1 = v.dc[c * 2 + 1];
            for (int i = 0; i < el::kBlock; ++i) { const float y = x[i] - x1 + 0.99843f * y1; x1 = x[i]; y1 = y; x[i] = y; }
            v.dc[c * 2] = x1; v.dc[c * 2 + 1] = y1;
        }
    if (impact > 0.0f && kPipe > 0.0f)
        for (int c = 0; c < 2; ++c)
        {   // one of the skin's upper tones whistles: a broad dip takes it down (not the hit, not the body)
            float* const x = c ? S : C; const float w = 2.0f * std::sin (3.14159265f * kPipeHz * std::sqrt (26.0f / s.v[P_SIZE]) / el::kRate), damp = 1.1f; float lo = v.pipe[c * 2], bp = v.pipe[c * 2 + 1];
            for (int i = 0; i < el::kBlock; ++i) { lo += w * bp; bp += w * (x[i] - lo - damp * bp); x[i] -= kPipe * damp * bp; }
            v.pipe[c * 2] = lo; v.pipe[c * 2 + 1] = bp;
        }
    if (impact > 0.0f) for (int i = 0; i < el::kBlock; ++i) { C[i] *= kSkin; S[i] *= kSkin; }      // the skin's own upper tones ring under the round one (below), not over it
    if (slaps) { const float k = kSlapOut * (1.0f + (kGhostClick - 1.0f) * soft) * (v.by ? 1.0f + 5.0f * kHandPat : 1.0f) * (0.12f + 0.88f * v.velocity * v.velocity); for (int i = 0; i < el::kBlock; ++i) C[i] += head[i] * k; }     // what the ear gets straight from the stick
    const float tight = clamp01 (v.bend / std::max (4.0f, s.v[P_RANGE]));      // a squeezed drum sings on: the bend has time to be heard
    if (v.lowFirst == 0) v.boom = std::max (v.boom, std::max (loose, kRound));    // (it keeps its body while the arm squeezes: the bend is what one listens to)
    if (kKnock != 0.0f && v.knock > 1.0e-4f && v.lowFirst == 0)
    {   // the punch: the stick knocks through the skin into the wood, a dull thump that is over in a hundredth of a second or two
        const float w = kKnockHz * (v.by == 1 ? 1.7f : v.by == 2 ? 0.72f : 1.0f) * std::sqrt (std::sqrt (26.0f / s.v[P_SIZE])) / el::kRate, fall = std::exp (-1.0f / (kKnockFall * el::kRate));
        for (int i = 0; i < el::kBlock; ++i) { C[i] += (v.by == 1 ? kFingerPat : v.by == 2 ? kPalmThud : 1.0f) * kKnock * v.knock * std::sin (6.2831853f * v.knockPh); v.knockPh += w; v.knock *= fall; }
    }
    if (v.belly > 1.0e-4f && v.lowFirst == 0)
    {   // its tone is the skin's own, a round one; the hand stops it as well (v.hand)
        const float fall = std::exp (-1.0f / ((kBellyRing + kBellyRingD * p.damping) * std::exp (0.7f * big + kSing * tight) * el::kRate)), k = kBelly * (1.0f + (kGhostBody - 1.0f) * soft) * std::sqrt (v.boom) * std::exp (0.35f * big);
        for (int i = 0; i < el::kBlock; ++i) { v.belly *= fall; v.bellyUp += (v.belly - v.bellyUp) * kBellyUp; v.bellyPh += f; if (v.bellyPh >= 1.0f) v.bellyPh -= 1.0f; C[i] += k * v.bellyUp * std::sin (6.2831853f * v.bellyPh); }
    }
    if (impact > 0.0f)
    {   // the hollow wood: two resonances of the air in the shell. They belong to the drum's size and stay where they are while the skin bends
        const float at[2] = { kHollowHz * kGangan / s.v[P_SIZE], kHollowHz * 2.3f * kGangan / s.v[P_SIZE] }, much[2] = { kHollow, kHollow * 0.45f };
        for (int h = 0; h < 2; ++h)
        {
            const float w = 2.0f * std::sin (3.14159265f * at[h] / el::kRate), damp = 1.0f / kHollowQ; float lo = v.shell[h * 2], bp = v.shell[h * 2 + 1];
            for (int i = 0; i < el::kBlock; ++i) { lo += w * bp; bp += w * (C[i] - lo - damp * bp); head[i] = (h ? head[i] : 0.0f) + much[h] * damp * bp; }
            v.shell[h * 2] = lo; v.shell[h * 2 + 1] = bp;
        }
        for (int i = 0; i < el::kBlock; ++i) C[i] += head[i];
    }
    const float dyn = impact > 0.0f && kDyn > 0.0f ? std::pow (std::max (0.05f, std::min (1.0f, v.velocity)), kDyn * s.v[P_VEL_LEVEL] * 1.25f) : 1.0f;     // how loud = how hard, as measured on real drums (the drum itself is driven hot)
    const float g = s.v[P_LEVEL] * dyn * (1.0f + ((v.by ? kHandUp : kGhostUp) - 1.0f) * soft), dg = v.level < 0.0f ? 0.0f : (g - v.level) * (1.0f / (float) el::kBlock), rel = v.gate ? 1.0f : std::exp (-10.3616f / (s.v[P_RELEASE] * 0.001f * el::kRate));   // -90 dB over RELEASE
    const float dw = (spreadTo - v.spread) * (1.0f / (float) el::kBlock); float pk = 0.0f;
    if (v.level < 0.0f) v.level = g;
    // the talking drums run hot into the limiter, but they lay FLAT against it 10 to 38 ms a hit (IYA ILU the worst, ghosts most of all): a crackle no
    // meter showed (user 2026-12-24). Half as hot, equally loud. An impact of 0 = every other sound, untouched
    const float head_ = impact > 0.0f ? kHead : 1.0f, up = impact > 0.0f ? kHeadUp : 1.0f;
    for (int i = 0; i < el::kBlock; ++i)
    {
        v.spread += dw; v.level += dg; const float side = S[i] * v.spread; float r = up * el::Voice::softLimit ((C[i] - side) * head_), l = up * el::Voice::softLimit ((C[i] + side) * head_);
        pk = std::max (pk, std::max (std::fabs (l), std::fabs (r)));
        v.relEnv *= rel; v.hand *= hold; const float a = v.level * v.relEnv * v.hand; v.fifoL[i] = l * a; v.fifoR[i] = r * a;
    }
    v.spread = spreadTo; v.level = g;
    v.rawQuiet = pk < 3.2e-5f ? std::min (v.rawQuiet + el::kBlock, 1 << 20) : 0;
    v.fifoPos = 0;
}

int voiceRender (const void* engine, void* voice, const e16_voice_ctl* ctl, float* L, float* R, uint32_t frames)
{
    const auto& s = es (engine); auto& v = vs (voice);
    uint32_t i = 0;
    for (; i < ctl->start_offset && i < frames; ++i) L[i] = R[i] = 0.0f;
    // struck and rung out with its key still down: nothing but a new start (or a bow, a breath) makes sound again
    const bool driven = s.v[P_BOW] > 0.0f || s.v[P_BLOW] > 0.0f || ((int) s.v[P_PRESS] >= PR_BOW && (int) s.v[P_PRESS] <= PR_BLOW && ctl->pressure > 0.0f);
    if (v.asleep) { if (! v.gate) end (v); else if (driven) { v.asleep = false; v.rawQuiet = 0; } }
    if (v.killed || v.asleep) { for (; i < frames; ++i) L[i] = R[i] = 0.0f; v.shownPeak = 0.0f; return 0; }
    stmlib::Random::state_ptr() = &v.rng;
    float peak = 0.0f;
    while (i < frames)
    {
        if (v.fifoPos >= el::kBlock) renderChunk (s, v, ctl);
        const int n = (int) std::min<uint32_t> ((uint32_t) (el::kBlock - v.fifoPos), frames - i);
        for (int k = 0; k < n; ++k) { const float a = v.fifoL[v.fifoPos + k], b = v.fifoR[v.fifoPos + k]; L[i + (uint32_t) k] = a; R[i + (uint32_t) k] = b; peak = std::max (peak, std::max (std::fabs (a), std::fabs (b))); }
        v.fifoPos += n; i += (uint32_t) n;
    }
    stmlib::Random::state_ptr() = nullptr;
    v.shownPeak = peak;
    if (v.gate || ctl->gate > 0.0f)
    {
        v.quiet = 0;
        if (driven || v.lowFirst > 0 || v.rawQuiet < 6400 || v.smpAt < (1 << 30)) return 1;       // 0.2 s: a sampled mallet may start late
        v.asleep = true; return 0;
    }
    v.quiet = peak < 3.2e-5f ? v.quiet + (int) frames : 0;
    if (v.quiet >= 3200 || v.relEnv < 3.0e-5f) { end (v); return 0; }
    return 1;
}

// the module's room on the sum: from the middle of SPACE on. It runs in 16-sample steps from the start of each piece
int sharedRender (void* engine, float* L, float* R, uint32_t frames)
{
    auto& s = *static_cast<EngineState*> (engine);
    const float sp = s.v[P_SPACE] * 0.9f, to = sp >= 0.5f ? sp - 0.5f : 0.0f;
    if (to <= 0.0f && s.amount <= 0.0f && ! s.roomOn) return 0;
    if (! s.roomOn) { s.roomOn = true; if (! s.roomClean) std::memset (s.room, 0, sizeof s.room); s.roomClean = false; s.roomQuiet = 0; }
    s.reverb.set_diffusion (0.625f); s.reverb.set_lp (0.7f); s.reverb.set_input_gain (0.2f);
    float pk = 0.0f;
    for (uint32_t i = 0; i < frames; i += 16)
    {
        const uint32_t n = std::min<uint32_t> (16, frames - i);
        const float d = to - s.amount; s.amount = std::fabs (d) < 1.0e-4f ? to : s.amount + d * 0.06f;
        s.reverb.set_amount (s.amount); s.reverb.set_time (0.35f + 1.2f * to);
        s.reverb.Process (R + i, L + i, n);                    // (the module's main output is the right one)
        for (uint32_t k = i; k < i + n; ++k) pk = std::max (pk, std::max (std::fabs (L[k]), std::fabs (R[k])));
    }
    s.roomQuiet = pk < 4.0e-5f ? s.roomQuiet + (int) frames : 0;     // (the room counts in 16-bit steps: its floor is about there)
    if (s.roomQuiet > 16000) { s.roomOn = false; return 0; }
    return 1;
}
void resetFx (void* engine) { auto& s = *static_cast<EngineState*> (engine); s.roomOn = false; s.reverb.Init (s.room); s.roomClean = true; }

// ---- the player's own mallet (UI thread) ----------------------------------------------------------------------------------
int sampleSource (const void* engine) { return es (engine).wanted.load (std::memory_order_relaxed); }
void setSample (void* engine, const float* x, uint32_t frames, float rate)
{
    auto& s = *static_cast<EngineState*> (engine); const int to = 1 - s.which.load (std::memory_order_relaxed);
    const double step = rate / el::kRate; const int n = (int) std::min<double> (kSampleMax, (double) frames / step); float pk = 1.0e-6f;
    s.len[to].store (0, std::memory_order_release);
    const double cut = step > 1.0 ? 0.9 / step : 0.9;         // a short windowed sinc: 16 taps
    for (int i = 0; i < n; ++i)
    {
        const double at = i * step; const int c = (int) at; double sum = 0, w = 0;
        for (int k = c - 8; k <= c + 8; ++k)
        {
            const double d = (double) k - at, r = d / 9.0, h = std::fabs (r) < 1 ? (std::fabs (d) < 1e-9 ? cut : std::sin (M_PI * cut * d) / (M_PI * d)) * (0.5 + 0.5 * std::cos (M_PI * r)) : 0.0;
            w += h; if (k >= 0 && k < (int) frames) sum += h * (double) x[k];
        }
        s.smp[to][i] = (float) (sum / (w > 0 ? w : 1)); pk = std::max (pk, std::fabs (s.smp[to][i]));
    }
    const int fade = std::min (n, 640); for (int i = 0; i < n; ++i) s.smp[to][i] *= 0.9f / pk * (i >= n - fade ? (float) (n - i) / (float) fade : 1.0f);
    s.len[to].store (n, std::memory_order_release); s.which.store (to, std::memory_order_release);
}

// ---- the screen: UI thread, PLAITS' driver with our scenes (screen/scenes.cc) -------------------------------------------------
int sSize (void*, uint16_t* w, uint16_t* h) { *w = 260; *h = 95; return 1; }
void sOpen (void* m, uint16_t, uint16_t)
{
    auto& s = *static_cast<EngineState*> (m); if (s.scr != nullptr) return;
    const PScreenIds id { P_PRESET, P_GEOMETRY, P_HARD, P_BRIGHT, P_DAMP, gPresetNames, kPresetCount };
    s.scr = pscreen_create (&s.shown, s.host, id); s.shown.open.store (s.scr != nullptr, std::memory_order_relaxed);
}
void sClose (void* m) { auto& s = *static_cast<EngineState*> (m); s.shown.open.store (0, std::memory_order_relaxed); if (s.scr != nullptr) pscreen_destroy (s.scr); s.scr = nullptr; }
PScreen* scr (void* m) { return static_cast<EngineState*> (m)->scr; }
uint32_t sRender (void* m, uint32_t* px, uint16_t w, uint16_t h, uint16_t stride, uint32_t now, int full, e16_rect* d, uint32_t max) { return scr (m) != nullptr && w >= 260 && h >= 95 ? pscreen_render (scr (m), px, stride, now, full != 0, d, max) : 0; }
int sTouch (void* m, int32_t phase, int32_t x, int32_t y) { return scr (m) && pscreen_touch (scr (m), phase, x, y); }
int sTurn (void* m, int32_t d) { return scr (m) && pscreen_turn (scr (m), d); }
int sPush (void* m) { return scr (m) && pscreen_push (scr (m)); }
int sCaptions (void* m, e16_caption* c, int32_t most) { return scr (m) ? pscreen_captions (scr (m), c, most) : 0; }
void sState (void* m, const e16_screen_state* st) { if (scr (m)) pscreen_state (scr (m), st); }
const e16_screen kScreen = { sizeof (e16_screen), sSize, sOpen, sClose, sRender, sTouch, sTurn, sPush, nullptr, 3, sState, sCaptions };
void destroy (void* m) { sClose (m); }
// the touch strip squeezes a drum (IMPACT = it is one)
int stripParam (const void* e, float* top) { const auto& s = es (e); *top = s.shown.v[P_RANGE].load (std::memory_order_relaxed); return s.shown.v[P_IMPACT].load (std::memory_order_relaxed) > 0.0f ? (int) P_SQUEEZE : -1; }
void setStrip (void* e, float pos) { static_cast<EngineState*> (e)->strip = pos < 0.0f ? -1.0f : pos > 1.0f ? 1.0f : pos; }

int valueText (uint32_t id, int v, char* out, uint32_t size) { if (id == P_SIZE) { std::snprintf (out, size, "%d cm", v); return 1; } if (id != P_PRESET || v < 0 || v >= kPresetCount) return 0; std::snprintf (out, size, "%s", kPresets[v].name); return 1; }
int listGroups (uint32_t id) { return id == P_PRESET ? 5 : 0; }
const char* groupName (uint32_t, int g) { return g >= 0 && g < 5 ? kGroups[g] : ""; }
int groupValues (uint32_t id, int g, int* v, int max) { int n = 0; if (id == P_PRESET) for (int i = 0; i < kPresetCount && n < max; ++i) if (kPresets[i].group == g) v[n++] = i; return n; }

struct Desc
{
    e16_engine e {};
    Desc()
    {
        makeParams();
        for (int i = 0; i < 4; ++i) { gModels[i].name = kModelNames[i]; gModels[i].short_name = i == 0 ? "MODL" : i == 1 ? "STRG" : i == 2 ? "STRS" : "BODY"; gModels[i].voice_cost = kModelCost[i]; }
        e.api = E16_ENGINE_API; e.struct_size = sizeof (e16_engine);
        e.id = "org.ember16.elements"; e.name = "ELEMENTS"; e.version = "1.0.0-e16.1"; e.author = "EMBER16"; e.licence = "MIT";
        e.credit = "Elements by Emilie Gillet (Mutable Instruments), MIT licence"; e.url = "https://github.com/pichenettes/eurorack/tree/master/elements";
        e.params = gParams; e.param_count = P_COUNT; e.page_names = kPages; e.page_count = 6; e.models = gModels; e.model_count = 4;
        e.flags = E16_ENGINE_POLY | E16_ENGINE_MONO | E16_ENGINE_TAIL | E16_ENGINE_STEREO | E16_ENGINE_COST_ESTIMATE;
        e.max_voices = 12; e.voice_state_size = (uint32_t) ((sizeof (VoiceState) + 15) & ~(size_t) 15); e.engine_state_size = (uint32_t) sizeof (EngineState); e.state_align = 64;
        e.max_tail_ms = 11000; e.native_rate = el::kRate; e.voice_cost = kModelCost[2]; e.shared_cost = kSharedCost;
        e.init = init; e.voice_init = voiceInit; e.set_param = setParam; e.voice_start = voiceStart; e.voice_release = voiceRelease; e.voice_kill = voiceKill; e.voice_render = voiceRender;
        e.shared_render = sharedRender; e.reset_fx = resetFx; e.destroy = destroy; e.block_begin = blockBegin;
        e.value_text = valueText; e.list_groups = listGroups; e.group_name = groupName; e.group_values = groupValues; e.screen = &kScreen;
        e.preset_values = presetValues; e.model_sound = modelSound; e.sample_source = sampleSource; e.set_sample = setSample; e.sample_max_ms = 550; e.strip_param = stripParam; e.set_strip = setStrip;
    }
};
}

#ifdef E16_TUNE
E16_EXPORT void e16_tune (const char* n, float v)
{
    if (! std::strcmp (n, "kHands")) kHands = v;
    if (! std::strcmp (n, "kFingerRing")) kFingerRing = v;
    if (! std::strcmp (n, "kPalmRing")) kPalmRing = v;
    if (! std::strcmp (n, "kHandPat")) kHandPat = v;
    if (! std::strcmp (n, "kHandTone")) kHandTone = v;
    if (! std::strcmp (n, "kChokeFinger")) kChokeFinger = v;
    if (! std::strcmp (n, "kChokePalm")) kChokePalm = v;
    if (! std::strcmp (n, "kDyn")) kDyn = v;
    if (! std::strcmp (n, "kGhostUp")) kGhostUp = v;
    if (! std::strcmp (n, "kHandUp")) kHandUp = v;
    if (! std::strcmp (n, "kFingerPat")) kFingerPat = v;
    if (! std::strcmp (n, "kPalmThud")) kPalmThud = v;
    if (! std::strcmp (n, "kGhostClick")) kGhostClick = v;
    if (! std::strcmp (n, "kGhostPush")) kGhostPush = v;
    if (! std::strcmp (n, "kGhostBody")) kGhostBody = v;
    if (! std::strcmp (n, "kGhostBright")) kGhostBright = v;
    if (! std::strcmp (n, "kGhostDull")) kGhostDull = v;
    if (! std::strcmp (n, "kKnock")) kKnock = v;
    if (! std::strcmp (n, "kKnockHz")) kKnockHz = v;
    if (! std::strcmp (n, "kKnockFall")) kKnockFall = v;
    if (! std::strcmp (n, "kPipe")) kPipe = v;
    if (! std::strcmp (n, "kPipeHz")) kPipeHz = v;
    if (! std::strcmp (n, "kSlapIn")) kSlapIn = v;
    if (! std::strcmp (n, "kSlapOut")) kSlapOut = v;
    if (! std::strcmp (n, "kBelly")) kBelly = v;
    if (! std::strcmp (n, "kLooseRing")) kLooseRing = v;
    if (! std::strcmp (n, "kHollowHz")) kHollowHz = v;
    if (! std::strcmp (n, "kSkin")) kSkin = v;
    if (! std::strcmp (n, "kRound")) kRound = v;
    if (! std::strcmp (n, "kHollow")) kHollow = v;
    if (! std::strcmp (n, "kHollowQ")) kHollowQ = v;
    if (! std::strcmp (n, "kSing")) kSing = v;
    if (! std::strcmp (n, "kSingSkin")) kSingSkin = v;
    if (! std::strcmp (n, "kHitDrop")) kHitDrop = v;
    if (! std::strcmp (n, "kSlapFall")) kSlapFall = v;
    if (! std::strcmp (n, "kSlapTone")) kSlapTone = v;
    if (! std::strcmp (n, "kBellyUp")) kBellyUp = v;
    if (! std::strcmp (n, "kBellyRing")) kBellyRing = v;
    if (! std::strcmp (n, "kBellyRingD")) kBellyRingD = v;
}
#endif
E16_EXPORT const e16_engine* e16_get_engine (uint32_t host_api)
{
    static Desc d;
    return host_api == E16_ENGINE_API ? &d.e : nullptr;
}
// the picture of a preset (screen/scenes.cc)
int elementsSceneOf (int preset) { return preset < 0 || preset >= kPresetCount ? 0 : kPresets[preset].press == PR_SQUEEZE ? 5 : kPresets[preset].group; }
float elementsSqueeze() { return gSqueeze.load (std::memory_order_relaxed); }
