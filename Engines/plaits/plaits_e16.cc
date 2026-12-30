// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors. Plaits DSP: Copyright 2016-2021 Emilie Gillet (MIT), upstream/.
//
// PLAITS as an EMBER16 engine (juce/app/engines/e16_engine.h, API 1). One Plaits voice per EMBER16 voice; all 24
// models, HARMONICS / TIMBRE / MORPH, DECAY + LPG COLOUR, the internal-envelope modulation amounts, three LPG modes.
//
// Sample rate: Plaits runs at its native 48 kHz in 12-frame blocks (kBlockSize: its envelopes, LPG and trigger delay
// are timed in those blocks), exactly as the module does; each voice keeps a 12-frame FIFO so the host's pieces can
// be any length. The host resamples the summed voices to 44.1 kHz once per instrument (lib/dsp/e16_resample.h).
// Why: adapting Plaits to 44.1 kHz means editing every engine's rate constants and tables (kSampleRate is a constant
// in dsp.h used by ~40 files, plus resources computed for 48 kHz), and would break the null test against upstream.
// The resampler costs one stereo 32-tap filter per instrument (A9 ~6-9 us/block), far below one voice.
//
// Voices and cores: Plaits' only mutable global (stmlib::Random's state) is made per voice (upstream/stmlib/utils/
// random.h, patched: a thread-local pointer to the rendering voice's own word), so voices on different cores neither
// race nor depend on render order.
#include <cstddef>
#include <cstring>
#include <cmath>
#include <new>
#include "plaits/dsp/voice.h"
#include "stmlib/utils/random.h"
#include "../../juce/app/engines/e16_engine.h"
#include "screen/plaits_screen.h"

#define E16_EXPORT extern "C" __attribute__((visibility("default")))

namespace
{
enum Pid : uint32_t
{
    P_MODEL = 0, P_HARMONICS, P_TIMBRE, P_MORPH, P_DECAY, P_LPG_COLOUR,
    P_FM_ENV, P_TIMBRE_ENV, P_MORPH_ENV, P_LPG_MODE, P_AUX_MIX, P_LEVEL,
    P_OCTAVE, P_FINE, P_VEL_TIMBRE, P_VEL_LEVEL, P_RELEASE,
    P_COUNT
};
enum LpgMode { PLUCK = 0, GATE = 1, DRONE = 2 };

const char* const kModelNames[25] = {
    "VA VCF", "PHASE DIST", "6-OP FM 1", "6-OP FM 2", "6-OP FM 3", "WAVE TERRAIN", "STRING MACHINE", "CHIPTUNE",
    "VIRTUAL ANALOG", "WAVESHAPING", "2-OP FM", "GRANULAR", "ADDITIVE", "WAVETABLE", "CHORDS", "SPEECH",
    "SWARM", "FILTERED NOISE", "PARTICLES", "STRING", "MODAL", "BASS DRUM", "SNARE DRUM", "HI-HAT", "NOISE" };
const char* const kModelShort[25] = {
    "VCF", "PD", "FM1", "FM2", "FM3", "TERR", "STRM", "CHIP", "VA", "WSHP", "FM", "GRAN", "ADD", "WTBL", "CHRD", "SPCH",
    "SWRM", "FNOI", "PART", "STRG", "MODL", "BD", "SD", "HH", "NOIS" };
// the MODEL knob's value: <= 8 characters (the dock's 87 px value box); kModelNames are the full names (ABOUT, lists)
const char* const kModelValues[25] = {
    "VA VCF", "PHASE D", "6OP FM 1", "6OP FM 2", "6OP FM 3", "TERRAIN", "STRINGS", "CHIPTUNE",
    "VA", "WAVESHP", "2OP FM", "GRANULAR", "ADDITIVE", "WAVETBL", "CHORDS", "SPEECH",
    "SWARM", "FLT NOIS", "PARTICLE", "STRING", "MODAL", "KICK", "SNARE", "HI-HAT", "NOISE" };
constexpr int kNoise = 24;                               // [noise] ours, not one of Plaits' 24: plain noise (renderNoise)
const char* const kLpgModes[3] = { "PLUCK", "GATE", "DRONE" };
const char* const kPages[3] = { "MACROS", "ENV", "TUNE" };

// Per-model cost, us per 64-frame 44.1 kHz block on the Cortex-A9, ESTIMATED from the Mac bench (tools/e16_bench):
// Mac us x 21 (the A9 / Mac factor of Mutable Dreams: unit 260 / 647 us avg / worst vs its Mac bench). Filled by
// Engines/plaits/COST.md; re-measure on the unit.
#include "plaits_cost.inc"

e16_param P (uint32_t id, const char* key, const char* name, const char* sn, float mn, float mx, float df, uint8_t unit,
             uint8_t page, uint8_t slot, uint32_t flags = 0, const char* const* names = nullptr)
{
    e16_param p {};
    p.id = id; p.key = key; p.name = name; p.short_name = sn; p.min = mn; p.max = mx; p.def = df; p.unit = unit;
    p.curve = E16_CURVE_LINEAR; p.smoothing = E16_SMOOTH_BLOCK; p.page = page; p.slot = slot; p.flags = flags;
    p.value_names = names;
    return p;
}
const e16_param kParams[P_COUNT] = {
    P (P_MODEL,      "model",      "MODEL",          "MODL", 0, 24, 8,    E16_UNIT_NONE,      0, 0, E16_PARAM_STEPPED | E16_PARAM_MODEL, kModelValues),
    P (P_HARMONICS,  "harmonics",  "HARMONICS",      "HARM", 0, 1, 0.5f,  E16_UNIT_PERCENT,   0, 1, E16_PARAM_VOICE_MOD),
    P (P_TIMBRE,     "timbre",     "TIMBRE",         "TIMB", 0, 1, 0.5f,  E16_UNIT_PERCENT,   0, 2, E16_PARAM_VOICE_MOD),
    P (P_MORPH,      "morph",      "MORPH",          "MRPH", 0, 1, 0.5f,  E16_UNIT_PERCENT,   0, 3, E16_PARAM_VOICE_MOD),
    P (P_DECAY,      "decay",      "DECAY",          "DCAY", 0, 1, 0.5f,  E16_UNIT_PERCENT,   0, 4),
    P (P_LPG_COLOUR, "lpg_colour", "LPG COLOUR",     "LPGC", 0, 1, 0.5f,  E16_UNIT_PERCENT,   0, 5),
    P (P_FM_ENV,     "fm_env",     "FM ENV",         "FMEN", -1, 1, 0,    E16_UNIT_PERCENT,   1, 0, E16_PARAM_BIPOLAR),
    P (P_TIMBRE_ENV, "timbre_env", "TIMBRE ENV",     "TMEN", -1, 1, 0,    E16_UNIT_PERCENT,   1, 1, E16_PARAM_BIPOLAR),
    P (P_MORPH_ENV,  "morph_env",  "MORPH ENV",      "MREN", -1, 1, 0,    E16_UNIT_PERCENT,   1, 2, E16_PARAM_BIPOLAR),
    P (P_LPG_MODE,   "lpg_mode",   "LPG MODE",       "LPGM", 0, 2, 0,     E16_UNIT_NONE,      1, 3, E16_PARAM_STEPPED, kLpgModes),
    P (P_AUX_MIX,    "aux_mix",    "AUX MIX",        "AUX",  0, 1, 0,     E16_UNIT_PERCENT,   1, 4),
    P (P_LEVEL,      "level",      "LEVEL",          "LVL",  0, 1, 0.8f,  E16_UNIT_PERCENT,   1, 5),
    P (P_OCTAVE,     "octave",     "OCTAVE",         "OCT",  -4, 4, 0,    E16_UNIT_NONE,      2, 0, E16_PARAM_STEPPED | E16_PARAM_BIPOLAR),
    P (P_FINE,       "fine",       "FINE TUNE",      "FINE", -100, 100, 0, E16_UNIT_CENTS,    2, 1, E16_PARAM_BIPOLAR),
    P (P_VEL_TIMBRE, "vel_timbre", "VEL > TIMBRE",   "VTIM", -1, 1, 0,    E16_UNIT_PERCENT,   2, 2, E16_PARAM_BIPOLAR),
    P (P_VEL_LEVEL,  "vel_level",  "VEL > LEVEL",    "VLVL", 0, 1, 1,     E16_UNIT_PERCENT,   2, 3),
    // after the key is let go, the voice fades to -90 dB over RELEASE (some models never end by themselves: CHIPTUNE
    // with TIMBRE ENV at 0, the 6-op FM and drum models in DRONE); 10 s = the natural tail in practice
    P (P_RELEASE,    "release",    "RELEASE",        "REL",  5, 10000, 10000, E16_UNIT_MS,    2, 4),
};

#include "plaits_sounds.inc"           // [modelsounds]

e16_model kModels[25];

struct VoiceState;
struct EngineState
{
    float v[P_COUNT];
    // ---- the screen (screen/plaits_screen.h) ----
    alignas(64) Shown shown;                            // what it reads: the audio thread stores, relaxed
    const e16_host* host;
    PScreen* scr;                                       // UI thread; nullptr = closed
    VoiceState* slot[16]; int slots;                    // the voices (set once at init, before the audio)
    uint32_t notes; int key, piece; float level;        // audio thread
};

constexpr size_t kPlaitsRam = 16384;                    // the module's shared_buffer (plaits.cc)
constexpr int kChunk = (int) plaits::kBlockSize;        // 12

struct VoiceState
{
    plaits::Voice voice;
    alignas(16) char ram[kPlaitsRam];
    float fifoL[kChunk], fifoR[kChunk];
    int fifoPos;                                        // kChunk = empty
    uint32_t rng;                                       // this voice's stmlib::Random word
    float velocity;
    bool trigHigh;                                      // the last block's TRIGGER input (= the gate, as a sequencer's)
    int lowFirst;                                       // low blocks to send first (a retrigger needs an edge)
    bool gate, legatoNote;
    int quiet;                                          // consecutive quiet samples after release
    float relEnv;                                       // the RELEASE fade (1 while held)
    bool killed;
    bool asleep; int sleepMode, sleepModel;             // [voice-end] held but over: not rendered (mayRest)
    float nEnv, nPink[3], nBrown, nLp, nHp, nHeld, nCount; bool nHigh;      // [noise]
    int rawQuiet;                                       // [voice-end] samples Plaits' own output stayed under -84 dBFS
    float shownPeak;                                    // the last piece's peak, for the screen (read after the voice pass)
};

inline const EngineState& es (const void* e) { return *static_cast<const EngineState*> (e); }
inline VoiceState& vs (void* v) { return *static_cast<VoiceState*> (v); }

float clamp01 (float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

int init (void* engine, const e16_host* host)
{
    auto& s = *new (engine) EngineState();
    for (int i = 0; i < P_COUNT; ++i) { s.v[i] = kParams[i].def; s.shown.v[i].store (kParams[i].def, std::memory_order_relaxed); }
    s.host = host;
    s.shown.key.store (-1, std::memory_order_relaxed);
    return 0;
}
void voiceInit (void* engine, void* voice)
{
    auto* v = new (voice) VoiceState;                   // the slot is zeroed; Voice() does nothing
    auto& s = *static_cast<EngineState*> (engine);
    if (s.slots < 16) s.slot[s.slots++] = v;
    stmlib::BufferAllocator a (v->ram, kPlaitsRam);
    v->rng = 0x21;                                      // = upstream's global seed (the null test)
    stmlib::Random::state_ptr() = &v->rng;
    v->voice.Init (&a);
    stmlib::Random::state_ptr() = nullptr;
    v->fifoPos = kChunk;
    v->killed = true;
    v->asleep = false; v->rawQuiet = 0;
}
void setParam (void* engine, uint32_t id, float value)
{
    if (id >= P_COUNT) return;
    auto& s = *static_cast<EngineState*> (engine);
    s.v[id] = value;
    s.shown.v[id].store (value, std::memory_order_relaxed);
}
// audio thread, once a piece before the voices: what the open screen shows. Closed: one flag read. A new note at once,
// the level and the held keys every 8th piece (~12 ms)
void blockBegin (void* engine, const e16_block*)
{
    auto& s = *static_cast<EngineState*> (engine);
    if (s.shown.open.load (std::memory_order_relaxed) == 0) return;
    const bool note = s.notes != s.shown.notes.load (std::memory_order_relaxed);
    if ((++s.piece & 7) != 0 && ! note) return;
    float pk = 0.0f; int held = 0;
    for (int i = 0; i < s.slots; ++i)
    {
        const auto& v = *s.slot[i];
        if (v.killed) continue;
        held += v.gate; pk = v.shownPeak > pk ? v.shownPeak : pk;
    }
    s.level = pk > s.level * 0.8f ? pk : s.level * 0.8f;
    s.shown.level.store (s.level, std::memory_order_relaxed);
    s.shown.held.store (held, std::memory_order_relaxed);
    if (note)
    {
        s.shown.key.store (s.key, std::memory_order_relaxed);
        s.shown.notes.store (s.notes, std::memory_order_relaxed);
        if (s.host->request_redraw) s.host->request_redraw (s.host->host_ctx);   // an atomic flag
    }
}
void voiceStart (void* engine, void* voice, const e16_note* n)
{
    auto& v = vs (voice);
    { auto& s = *static_cast<EngineState*> (engine); ++s.notes; s.key = n->key; }   // for the screen
    v.velocity = n->velocity;
    v.quiet = 0;
    v.killed = false;
    v.asleep = false; v.rawQuiet = 0;
    if (n->flags & E16_START_LEGATO) { v.legatoNote = true; v.gate = true; v.relEnv = 1.0f; return; }
    v.legatoNote = false;
    if (v.trigHigh) v.lowFirst = 1;                     // the trigger is high (a retrigger / steal): one low block first
    v.gate = true;                                      // (Plaits sees a rising edge only after a low block)
    v.relEnv = 1.0f;
}
void voiceRelease (void*, void* voice) { vs (voice).gate = false; vs (voice).quiet = 0; }
void voiceKill (void*, void* voice)
{
    auto& v = vs (voice);
    v.gate = false; v.lowFirst = 0; v.killed = true;     // trigHigh stays: Plaits' own trigger is still where it was. Cleared, the next hit had
                                                        // no edge and was nearly silent (a kick after SHIFT + pad: 0.40 -> 0.02)
    v.fifoPos = kChunk;                                 // what was rendered ahead is dropped
    v.asleep = false;
}

// [voice-end] A HELD voice that is over: a kick rings under a second, its key (a long LENGTH, a pad) may stay down for
// bars. True only when nothing but a new trigger can bring sound back, whatever the knobs / LFOs do:
//  * PLUCK: the LPG has closed (it opens on a trigger only). A model with its own envelope (6-OP FM, CHIPTUNE, SPEECH's
//    words) bypasses the LPG, lpg_gain() is then 1: never.
//  * STRING, MODAL, KICK, SNARE, HI-HAT in PLUCK or GATE: struck by the trigger, then they only decay.
//  * DRONE, and GATE with the other models (the level input holds them open): never.
// Its level is Plaits' own output, before LEVEL / velocity / AUX MIX (LEVEL at 0 is not the end of a note).
bool mayRest (const EngineState& s, const VoiceState& v)
{
    const int mode = (int) s.v[P_LPG_MODE], model = (int) s.v[P_MODEL];
    if (! v.gate || v.lowFirst > 0 || v.rawQuiet < 4800 || mode == DRONE) return false;
    return model >= 19 || (mode == PLUCK && v.voice.lpg_gain() < 6.0e-5f);
}
// a resting voice renders again when LPG MODE changes, or MODEL to one that could sound without a new trigger
bool mustWake (const EngineState& s, const VoiceState& v)
{
    const int mode = (int) s.v[P_LPG_MODE], model = (int) s.v[P_MODEL];
    if (mode != v.sleepMode) return true;
    if (model == v.sleepModel) return false;
    return mode != PLUCK || (model >= 2 && model <= 4) || model == 7 || model == 15;
}

// [noise] NOISE: plain noise, no pitch. HARMONICS = its colour (0 brown, 50 pink, 100 white), TIMBRE = the filter (50 open, down = darker,
// up = thinner), MORPH = grit (steps, 0 = clean); DECAY / LPG COLOUR / LPG MODE as on the other models; AUX = the brown one
void renderNoise (VoiceState& v, const plaits::Patch& p, const plaits::Modulations& mo, int mode, plaits::Voice::Frame* f)
{
    const bool high = mo.trigger > 0.3f;
    if (mode == DRONE) v.nEnv = 1.0f;
    else if (high && ! v.nHigh) v.nEnv = 1.0f;
    v.nHigh = high;
    const float dt = 1.0f / plaits::kSampleRate, t60 = 0.05f * std::pow (2.0f, p.decay * 8.0f);
    const float fall = mode == DRONE ? 1.0f : std::pow (0.001f, dt / (mode == GATE ? 0.03f : t60)), target = mode == GATE ? mo.level : 0.0f;
    const float amp0 = v.nEnv, tone = clamp01 (p.timbre + p.timbre_modulation_amount * amp0), grit = clamp01 (p.morph + p.morph_modulation_amount * amp0);
    // the LPG: as it closes the sound gets darker, COLOUR 100 = not at all
    const float open = std::pow (amp0 < 1.0e-6f ? 1.0e-6f : amp0, (1.0f - p.lpg_colour) * 1.5f);
    const float lpHz = 20000.0f * open * (tone < 0.5f ? std::pow (2.0f, (tone - 0.5f) * 16.0f) : 1.0f), hpHz = tone > 0.5f ? 20.0f * std::pow (2.0f, (tone - 0.5f) * 17.0f) : 5.0f;
    const auto pole = [dt] (float hz) { const float x = 6.2831853f * hz * dt; return x > 2.0f ? 1.0f : x / (1.0f + x * 0.5f); };
    const float lp = pole (lpHz), hp = pole (hpHz), step = grit <= 0.0f ? 1.0f : std::pow (2.0f, -grit * 8.0f);
    const float white = p.harmonics > 0.5f ? (p.harmonics - 0.5f) * 2.0f : 0.0f, brown = p.harmonics < 0.5f ? 1.0f - p.harmonics * 2.0f : 0.0f, pink = 1.0f - white - brown;
    for (int i = 0; i < kChunk; ++i)
    {
        v.nEnv = mode == GATE ? target + (v.nEnv - target) * fall : v.nEnv * fall;
        const float w = stmlib::Random::GetFloat() * 2.0f - 1.0f;
        v.nPink[0] = 0.99765f * v.nPink[0] + w * 0.0990460f; v.nPink[1] = 0.96300f * v.nPink[1] + w * 0.2965164f; v.nPink[2] = 0.57000f * v.nPink[2] + w * 1.0526913f;
        v.nBrown = 0.995f * v.nBrown + w * 0.1f;
        const float dark = v.nBrown * 0.95f; float x = w * 0.55f * white + (v.nPink[0] + v.nPink[1] + v.nPink[2] + w * 0.1848f) * 0.20f * pink + dark * brown;
        v.nCount += step; if (v.nCount >= 1.0f) { v.nCount -= 1.0f; v.nHeld = x; }
        v.nLp += lp * (v.nHeld - v.nLp); v.nHp += hp * (v.nLp - v.nHp);
        const auto out = [&] (float y) { y *= v.nEnv * 32767.0f; return (short) (y > 32767.0f ? 32767.0f : y < -32767.0f ? -32767.0f : y); };
        f[i].out = out (v.nLp - v.nHp); f[i].aux = out (dark);
    }
    if (v.nEnv < 1.0e-6f && target == 0.0f) { v.nEnv = 0.0f; v.nLp = v.nHp = 0.0f; }     // no denormals in the filters
}
// one 12-frame Plaits block into the FIFO
void renderChunk (const EngineState& s, VoiceState& v, const e16_voice_ctl* ctl)
{
    const float* m = ctl->param_mod;
    const int mode = (int) s.v[P_LPG_MODE];
    plaits::Patch p {};
    plaits::Modulations mo {};
    p.note = ctl->pitch + 12.0f * s.v[P_OCTAVE] + s.v[P_FINE] * 0.01f;
    p.harmonics = clamp01 (s.v[P_HARMONICS] + (m ? m[P_HARMONICS] : 0.0f));
    p.timbre = clamp01 (s.v[P_TIMBRE] + (m ? m[P_TIMBRE] : 0.0f) + s.v[P_VEL_TIMBRE] * (v.velocity - 0.5f));
    p.morph = clamp01 (s.v[P_MORPH] + (m ? m[P_MORPH] : 0.0f));
    p.frequency_modulation_amount = s.v[P_FM_ENV];
    p.timbre_modulation_amount = s.v[P_TIMBRE_ENV];
    p.morph_modulation_amount = s.v[P_MORPH_ENV];
    p.engine = (int) s.v[P_MODEL];
    p.decay = s.v[P_DECAY];
    p.lpg_colour = s.v[P_LPG_COLOUR];
    const float velGain = 1.0f - s.v[P_VEL_LEVEL] + s.v[P_VEL_LEVEL] * v.velocity;
    mo.trigger_patched = mode != DRONE;
    mo.level_patched = mode != PLUCK;
    // TRIGGER = the gate (the module's TRIG input driven by a sequencer gate: the 6-op FM and chiptune envelopes hold
    // while it is high; the LPG / decay envelope fire on its rising edge)
    float trig = v.gate ? 1.0f : 0.0f;
    if (v.lowFirst > 0) { trig = 0.0f; --v.lowFirst; }
    v.trigHigh = trig > 0.0f;
    mo.trigger = trig;
    mo.level = mode == PLUCK ? 0.0f : (v.gate ? velGain : 0.0f);

    plaits::Voice::Frame f[kChunk];
    if (p.engine == kNoise) renderNoise (v, p, mo, mode, f); else v.voice.Render (p, mo, f, (size_t) kChunk);
    const float aux = s.v[P_AUX_MIX];
    const float g = s.v[P_LEVEL] * (mode == PLUCK ? velGain : 1.0f) / 32768.0f;
    // RELEASE: -90 dB over the RELEASE time once the key is up (4.5 decades of amplitude)
    const float relMul = v.gate ? 1.0f : std::pow (10.0f, -4.5f / (s.v[P_RELEASE] * 0.001f * plaits::kSampleRate));
    int raw = 0;                                        // [voice-end] (silence is 1 LSB of DC: ChannelPostProcessor's "1 +")
    for (int i = 0; i < kChunk; ++i) raw = std::max (raw, std::max (std::abs ((int) f[i].out), std::abs ((int) f[i].aux)));
    v.rawQuiet = raw <= 2 ? std::min (v.rawQuiet + kChunk, 1 << 20) : 0;
    for (int i = 0; i < kChunk; ++i)
    {
        v.relEnv *= relMul;
        const float x = ((1.0f - aux) * (float) f[i].out + aux * (float) f[i].aux) * g * v.relEnv;
        v.fifoL[i] = x; v.fifoR[i] = x;
    }
    v.fifoPos = 0;
}

int voiceRender (const void* engine, void* voice, const e16_voice_ctl* ctl, float* L, float* R, uint32_t frames)
{
    const auto& s = es (engine);
    auto& v = vs (voice);
    uint32_t i = 0;
    for (; i < ctl->start_offset && i < frames; ++i) { L[i] = 0.0f; R[i] = 0.0f; }
    if (v.asleep)                                       // [voice-end]
    {
        if (! v.gate) v.killed = true;                  // its key is up: the end
        else if (mustWake (s, v)) { v.asleep = false; v.rawQuiet = 0; }
    }
    if (v.killed || v.asleep) { for (; i < frames; ++i) { L[i] = 0.0f; R[i] = 0.0f; } v.shownPeak = 0.0f; return 0; }
    stmlib::Random::state_ptr() = &v.rng;
    float peak = 0.0f;
    while (i < frames)
    {
        if (v.fifoPos >= kChunk) renderChunk (s, v, ctl);
        const int n = (int) std::min<uint32_t> ((uint32_t) (kChunk - v.fifoPos), frames - i);
        for (int k = 0; k < n; ++k)
        {
            const float x = v.fifoL[v.fifoPos + k];
            L[i + k] = x; R[i + k] = v.fifoR[v.fifoPos + k];
            const float a = x < 0.0f ? -x : x;
            peak = a > peak ? a : peak;
        }
        v.fifoPos += n; i += (uint32_t) n;
    }
    stmlib::Random::state_ptr() = nullptr;
    v.shownPeak = peak;
    if (v.gate || ctl->gate > 0.0f)
    {
        v.quiet = 0;
        if (! mayRest (s, v)) return 1;
        v.asleep = true; v.sleepMode = (int) s.v[P_LPG_MODE]; v.sleepModel = (int) s.v[P_MODEL];
        return 0;                                       // held and silent: the host keeps the slot, we stop rendering
    }
    // after release: silent once 100 ms stayed under -90 dBFS
    v.quiet = peak < 3.2e-5f ? v.quiet + (int) frames : 0;
    if (v.quiet >= 4800) { v.killed = true; return 0; }
    return 1;
}

// ---- the screen: UI thread (docs/ENGINES.md 5c) -------------------------------------------------------------------
int sSize (void*, uint16_t* w, uint16_t* h) { *w = 260; *h = 95; return 1; }
void sOpen (void* m, uint16_t, uint16_t)
{
    auto& s = *static_cast<EngineState*> (m);
    if (s.scr != nullptr) return;
    const PScreenIds id { P_MODEL, P_HARMONICS, P_TIMBRE, P_MORPH, P_DECAY, kModelNames, 25 };
    s.scr = pscreen_create (&s.shown, s.host, id);
    s.shown.open.store (s.scr != nullptr, std::memory_order_relaxed);
}
void sClose (void* m)
{
    auto& s = *static_cast<EngineState*> (m);
    s.shown.open.store (0, std::memory_order_relaxed);
    if (s.scr != nullptr) pscreen_destroy (s.scr);
    s.scr = nullptr;
}
PScreen* scr (void* m) { return static_cast<EngineState*> (m)->scr; }
uint32_t sRender (void* m, uint32_t* px, uint16_t w, uint16_t h, uint16_t stride, uint32_t now, int full, e16_rect* d, uint32_t max)
{
    return scr (m) != nullptr && w >= 260 && h >= 95 ? pscreen_render (scr (m), px, stride, now, full != 0, d, max) : 0;
}
int sTouch (void* m, int32_t phase, int32_t x, int32_t y) { return scr (m) && pscreen_touch (scr (m), phase, x, y); }
int sTurn (void* m, int32_t d) { return scr (m) && pscreen_turn (scr (m), d); }
int sPush (void* m) { return scr (m) && pscreen_push (scr (m)); }
int sCaptions (void* m, e16_caption* c, int32_t most) { return scr (m) ? pscreen_captions (scr (m), c, most) : 0; }
void sState (void* m, const e16_screen_state* st) { if (scr (m)) pscreen_state (scr (m), st); }
const e16_screen kScreen = { sizeof (e16_screen), sSize, sOpen, sClose, sRender, sTouch, sTurn, sPush, nullptr, 3, sState, sCaptions };
void destroy (void* m) { sClose (m); }

// MODEL as a list with the full names (a tap on its knob, on the name in the picture, or the selector's push)
int valueText (uint32_t id, int v, char* out, uint32_t size)
{
    if (id != P_MODEL || v < 0 || v > 24) return 0;
    std::snprintf (out, size, "%s", kModelNames[v]); return 1;
}
int listGroups (uint32_t id) { return id == P_MODEL ? 3 : 0; }
const char* groupName (uint32_t, int g) { return g == 0 ? "ADDED IN PLAITS 1.2" : g == 1 ? "PITCHED" : "NOISE, STRINGS, DRUMS"; }
int groupValues (uint32_t id, int g, int* v, int max)
{
    int n = 0;
    static const int third[9] = { 16, 17, kNoise, 18, 19, 20, 21, 22, 23 };    // NOISE beside FILTERED NOISE
    if (id == P_MODEL) for (; n < (g == 2 ? 9 : 8) && n < max; ++n) v[n] = g == 2 ? third[n] : g * 8 + n;
    return n;
}

struct Desc
{
    e16_engine e {};
    Desc()
    {
        for (int i = 0; i < 25; ++i) { kModels[i].name = kModelNames[i]; kModels[i].short_name = kModelShort[i]; kModels[i].voice_cost = kModelCost[i]; }
        e.api = E16_ENGINE_API;
        e.struct_size = sizeof (e16_engine);
        e.id = "org.ember16.plaits";
        e.name = "PLAITS";
        e.version = "1.2.0-e16.1";
        e.author = "EMBER16";
        e.licence = "MIT";
        e.credit = "Plaits by Emilie Gillet (Mutable Instruments), MIT licence";
        e.url = "https://github.com/pichenettes/eurorack/tree/master/plaits";
        e.params = kParams; e.param_count = P_COUNT;
        e.page_names = kPages; e.page_count = 3;
        e.models = kModels; e.model_count = 25;
        e.flags = E16_ENGINE_POLY | E16_ENGINE_MONO | E16_ENGINE_TAIL | E16_ENGINE_COST_ESTIMATE;
        e.max_voices = 16;
        e.voice_state_size = (uint32_t) ((sizeof (VoiceState) + 15) & ~(size_t) 15);
        e.engine_state_size = (uint32_t) sizeof (EngineState);
        e.state_align = 16;
        e.max_tail_ms = 11000;
        e.native_rate = 48000.0f;
        e.voice_cost = kWorstCost;
        e.shared_cost = { 0.0f, 0.0f };
        e.init = init;
        e.voice_init = voiceInit;
        e.set_param = setParam;
        e.voice_start = voiceStart;
        e.voice_release = voiceRelease;
        e.voice_kill = voiceKill;
        e.voice_render = voiceRender;
        e.destroy = destroy;
        e.block_begin = blockBegin;
        e.value_text = valueText; e.list_groups = listGroups; e.group_name = groupName; e.group_values = groupValues;
        e.screen = &kScreen;
        e.model_sound = modelSound;
    }
};
}

E16_EXPORT const e16_engine* e16_get_engine (uint32_t host_api)
{
    static Desc d;                                      // built on first call (the loader's, UI thread)
    return host_api == E16_ENGINE_API ? &d.e : nullptr;
}
