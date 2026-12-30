// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [instruments] One INSTRUMENT: an engine (E16Registry.h) + its memory + the host's voice manager + parameters +
// modulation + the resampler. No JUCE (Mac tests). docs/ENGINES.md.
//
// Threads: the constructor, load / save and voice-count changes run on the UI thread while the audio side does not
// use the instrument (the CLAP bridge activates / deactivates around them). Everything else (notes, params, process)
// runs on the audio thread; the voice pass inside process() runs voices on mc::Pool cores via hooks().run.
//
// VOICE MANAGER
//  * Presses: every note-on is a PRESS (serial id, key, channel, CLAP note id). A release ends exactly the press it
//    belongs to (the CLAP note id when given, else the OLDEST live press of that key + channel), and only the voices
//    that press started and still owns. A voice taken by another press (stolen) is not released by the old press.
//    This is the stuck-note rule: a release never ends a later press and never leaves an earlier one hanging.
//    [voice-end] The app plays ONE GATE PER KEY (ClapHost: a key hit again takes the gate over, one note-off comes for
//    both), so its note-on (oneGate) first ends the press that key still has. Without it every step hit again before its
//    note-off (neighbour steps, REPEAT) left a press, and its voice, held until STOP.
//    The generator's presses (emit_note) and the host's never end each other.
//  * [voice-end] RESTING: a held voice whose voice_render returned 0 (silent, only a new start can sound) keeps its slot
//    but is stolen first and does not count as sounding.
//  * POLY: each press takes UNISON voices: a free slot (lowest index), else the oldest released voice, else the oldest
//    held one (stealing). A stolen / retriggered voice gets voice_start with E16_START_STOLEN (the engine starts the new
//    note from its current state, as a module gets a new trigger).
//  * MONO / LEGATO: one group of UNISON voices and a note stack of the held presses (last note priority). A new press
//    retriggers (MONO) or glides without retrigger (LEGATO, while a key is held); releasing the sounding press returns to
//    the newest still-held press, or releases the group when none is held.
//  * GLIDE: the pitch moves linearly in semitones to the target over the GLIDE time (constant time), per piece.
//    POLY glides each new note from the last played pitch; MONO / LEGATO from the group's current pitch.
//  * UNISON 1..4 voices per note, DETUNE = total spread in cents, symmetric.
//  * VOICE LIMIT = min(the engine's max_voices, the VOICES parameter, the CPU budget): (budget - shared worst) / voice
//    worst (of the current model when the engine declares per-model costs), at least 1. The budget is
//    e16::budgetUs() (a setting, default 900 us per 64-frame block = 62 % of one A9 core; voices spread over 3 cores); the scene's DSP-blocks cap
//    plugs in through hooks().sceneBudget (future: shared with plug-ins). A lower limit never cuts held, sounding
//    voices; [voice-end] resting, inaudible and then the oldest released ones above it fade out (20 ms), one a piece.
//
// PARAMETERS: the engine's (index 0..N-1, ids as declared) + the host's VOICE page (ids 1000..: MODE, UNISON, DETUNE,
// GLIDE, BEND RANGE, VOICES). Per parameter: base (knob / automation), lock (a step lock, or none) and mod (the MOD
// matrix this block, in normalised units). Effective = from_norm(to_norm(lock or base) + mod), sent to the engine with
// set_param only when it changed.
//
// MULTICORE: voices render into their own buffers (any core, concurrently) and are summed in slot order on the calling
// thread, so 1 core and 3 cores give the same bits. The pass is handed to the pool only when its predicted cost
// (declared avg x voices) is above parallelUs() (120 us), otherwise the caller renders them itself (no hand-off cost).
#pragma once
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#if defined(__linux__)
#include <sys/mman.h>
#endif
#include "e16_engine.h"
#include "E16Registry.h"
#include "../../../lib/dsp/e16_resample.h"
#include "../Simd.h"                                               // [optaudio]

namespace e16
{
// ---- host hooks (set by the app's Engine; the Mac tests set their own) -----------------------------------------------
using JobFn = void (*) (void* ctx, int job);
struct Hooks
{
    // run fn(ctx, 0..n-1) on the audio cores and return when all are done; nullptr = run them inline
    void (*run) (void* poolCtx, int n, JobFn fn, void* ctx) = nullptr;
    void* poolCtx = nullptr;
    // FUTURE: the scene's DSP-blocks cap for this track (us per block), shared with plug-ins; < 0 = not set
    float (*sceneBudget) (void* ctx, int track) = nullptr;
    void* sceneCtx = nullptr;
    // [instsched] the part of this block's period already used (0..1+, any audio core; mc::Pool::blockFraction);
    // nullptr = unknown. Near the deadline the voice pass drops its quietest generated voice (design 9.3) instead of
    // overrunning.
    float (*blockLoad) (void* poolCtx) = nullptr;
};
inline bool& useMeasured() { static bool u = true; return u; }       // [instsched] measured costs may lower the voice limit
inline float& dropAt() { static float f = 0.80f; return f; }            // [instsched] the block fraction that drops a voice
inline Hooks& hooks() { static Hooks h; return h; }
inline float& budgetUs() { static float b = 900.0f; return b; }        // per-instrument budget: 62 % of one A9 core (setting)
inline float& parallelUs() { static float u = 120.0f; return u; }     // a voice pass predicted below this stays on the caller

// ---- the host's own parameters (the VOICE page) --------------------------------------------------------------------
enum HostParam : uint32_t { HP_MODE = 1000, HP_UNISON, HP_DETUNE, HP_GLIDE, HP_BEND, HP_VOICES, HP_END };
enum VoiceMode { Poly = 0, Mono = 1, Legato = 2 };
inline const e16_param* hostParams (uint32_t& n)
{
    static const char* const modes[3] = { "POLY", "MONO", "LEGATO" };
    static e16_param p[6];
    static bool made = false;
    if (! made)
    {
        auto P = [] (uint32_t id, const char* key, const char* nm, const char* sn, float mn, float mx, float df, uint8_t unit, uint8_t slot, uint32_t fl, uint8_t curve = E16_CURVE_LINEAR)
        { e16_param x {}; x.id = id; x.key = key; x.name = nm; x.short_name = sn; x.min = mn; x.max = mx; x.def = df; x.unit = unit; x.curve = curve; x.slot = slot; x.flags = fl; return x; };
        p[0] = P (HP_MODE, "host_mode", "VOICE MODE", "MODE", 0, 2, 0, E16_UNIT_NONE, 0, E16_PARAM_STEPPED | E16_PARAM_NO_MOD); p[0].value_names = modes;
        p[1] = P (HP_UNISON, "host_unison", "UNISON", "UNI", 1, 4, 1, E16_UNIT_NONE, 1, E16_PARAM_STEPPED | E16_PARAM_NO_MOD);
        p[2] = P (HP_DETUNE, "host_detune", "DETUNE", "DTUN", 0, 100, 10, E16_UNIT_CENTS, 2, 0);
        p[3] = P (HP_GLIDE, "host_glide", "GLIDE", "GLID", 0, 2000, 0, E16_UNIT_MS, 3, 0, E16_CURVE_SQUARED);
        p[4] = P (HP_BEND, "host_bend", "BEND RANGE", "BEND", 0, 24, 2, E16_UNIT_SEMITONES, 4, E16_PARAM_STEPPED | E16_PARAM_NO_MOD);
        p[5] = P (HP_VOICES, "host_voices", "VOICES", "VOIC", 1, 64, 64, E16_UNIT_NONE, 5, E16_PARAM_STEPPED | E16_PARAM_NO_MOD);
        made = true;
    }
    n = 6;
    return p;
}

class Instrument
{
public:
    struct ParamRef { const e16_param* p; bool host; };

    // UI thread. maxSlots caps the voice memory (0 = the engine's max_voices). ok() false = refused (why()).
    Instrument (const Engine& eng, float hostRate = 44100.0f, uint32_t maxSlots = 0) : E (eng), d (eng.d)
    {
        if (d == nullptr) { err = "engine not usable"; return; }
        hostRate_ = hostRate;
        rate = d->native_rate > 0.0f ? d->native_rate : hostRate;
        resample = rate != hostRate;
        from32 = rate == 32000.0f;                                        // [elements]
        if (resample && ! ((rate == 48000.0f || from32) && hostRate == 44100.0f)) { err = "no resampler for this rate"; return; }
        nSlots = std::min<uint32_t> (maxSlots ? maxSlots : d->max_voices, d->max_voices);
        nSlots = std::min<uint32_t> (nSlots, kMaxSlots);                  // E16_MAX_VOICES
        const size_t al = d->state_align, vs = (d->voice_state_size + al - 1) & ~(al - 1), es = (std::max<uint32_t> (d->engine_state_size, 16) + al - 1) & ~(al - 1);
        voiceStride = vs;
        memSize = es + vs * nSlots + al;
        mem.reset (static_cast<uint8_t*> (std::calloc (1, memSize)));
        if (! mem) { err = "out of memory"; return; }
#if defined(__linux__)
        mlock (mem.get(), memSize);                                        // touched by calloc's zeroing, kept resident
        mlock (this, sizeof (*this));                                      // the voice buffers (vbuf) live in this object
#endif
        uint8_t* base = reinterpret_cast<uint8_t*> ((reinterpret_cast<uintptr_t> (mem.get()) + al - 1) & ~(uintptr_t) (al - 1));
        engineMem = base;
        for (uint32_t v = 0; v < nSlots; ++v) slot[v].mem = base + es + vs * v;
        host.api = E16_ENGINE_API; host.struct_size = sizeof host; host.sample_rate = rate; host.host_rate = hostRate; host.max_voices = nSlots;
        host.host_ctx = this; host.log = [] (void*, const char* s) { e16::log (std::string ("engine: ") + s); };
        // [dreams-screen] the engine's screen: redraw requests (any thread), a parameter set from the screen (UI thread,
        // as a knob turn), a page suggested; the CLAP bridge fills the ui* hooks (E16Clap.h)
        host.request_redraw = [] (void* c) { auto* I = static_cast<Instrument*> (c); if (I->uiRedraw) I->uiRedraw (I->uiCtx); };
        host.ui_set_param = [] (void* c, uint32_t id, float v) { auto* I = static_cast<Instrument*> (c); I->setByPlayer (I->indexOf (id), v); if (I->uiParam) I->uiParam (I->uiCtx, id); };
        host.suggest_page = [] (void* c, uint32_t page) { auto* I = static_cast<Instrument*> (c); if (I->uiSuggest) I->uiSuggest (I->uiCtx, page); };
        host.play_part = [] (void* c, int p) { auto* I = static_cast<Instrument*> (c); if (p >= -1) I->playPart.store (p < 0 ? -1 : p & 15, std::memory_order_relaxed); return I->playChannel(); };   // [instpads]
        host.set_own_param = [] (void* c, uint32_t id, float v) { auto* I = static_cast<Instrument*> (c); I->setBase (I->indexOf (id), v); };   // [stop-grain] (audio thread)
        // [plaits-screen] a turn from the engine's screen: the shown page takes it as its dock knob's (a held step: its
        // lock), else the sound's value; a list asked for (the page polls uiList)
        host.ui_turn_param = [] (void* c, uint32_t id, float delta)
        {
            auto* I = static_cast<Instrument*> (c);
            if (I->uiTurn && I->uiTurn (id, (double) delta)) return;
            const int i = I->indexOf (id);
            if (i >= 0) { I->setByPlayer (i, I->base (i) + delta); if (I->uiParam) I->uiParam (I->uiCtx, id); }
        };
        host.open_list = [] (void* c, uint32_t id) { static_cast<Instrument*> (c)->uiList = (int64_t) id; };
        if (d->init (engineMem, &host) != 0) { err = "init refused"; return; }
        for (uint32_t v = 0; v < nSlots; ++v) d->voice_init (engineMem, slot[v].mem);
        // the parameter list: engine's then the host's
        for (uint32_t i = 0; i < d->param_count; ++i) prm.push_back ({ &d->params[i], false });
        uint32_t hn = 0; const e16_param* hp = hostParams (hn);
        for (uint32_t i = 0; i < hn; ++i) prm.push_back ({ &hp[i], true });
        nP = (int) prm.size();
        for (int i = 0; i < nP; ++i) { base_[i] = prm[(size_t) i].p->def; locked[i] = false; mod[i] = 0.0f; }
        base_[indexOf (HP_VOICES)] = (float) nSlots;
        modelIdx = -1;
        for (int i = 0; i < (int) d->param_count; ++i) if (d->params[i].flags & E16_PARAM_MODEL) modelIdx = i;
        hasVoiceMod = false;
        for (uint32_t i = 0; i < d->param_count; ++i) hasVoiceMod |= (d->params[i].flags & E16_PARAM_VOICE_MOD) != 0;
        if (resample) { if (from32) rs32.init(); else rs.init(); }
        sendParams (true);
    }
    ~Instrument()
    {
        if (d != nullptr && d->destroy != nullptr && err.empty()) d->destroy (engineMem);
#if defined(__linux__)
        if (mem) munlock (mem.get(), memSize);
        munlock (this, sizeof (*this));
#endif
    }
    bool ok() const { return err.empty(); }
    const std::string& why() const { return err; }
    const e16_engine& desc() const { return *d; }
    const Engine& engine() const { return E; }
    float engineRate() const { return rate; }
    uint32_t slots() const { return nSlots; }
    size_t memoryBytes() const { return memSize; }

    // ---- parameters ---------------------------------------------------------------------------------------------
    int paramCount() const { return nP; }
    const e16_param& param (int i) const { return *prm[(size_t) i].p; }
    bool isHostParam (int i) const { return prm[(size_t) i].host; }
    // [instruments] MOD destination offset (dest = 2000 + offset): engine param = its position (0..63), host param =
    // 64 + (id - 1000); fixed whatever the engine appends. -1 = none.
    int destOffset (int i) const { return i < 0 || i >= nP ? -1 : prm[(size_t) i].host ? 64 + (int) (prm[(size_t) i].p->id - 1000) : i; }
    int indexOfDestOffset (int off) const { if (off < 0) return -1; if (off >= 64) return indexOf ((uint32_t) (1000 + off - 64)); return off < (int) d->param_count ? off : -1; }
    int indexOf (uint32_t id) const { for (int i = 0; i < nP; ++i) if (prm[(size_t) i].p->id == id) return i; return -1; }
    int indexOfKey (const std::string& key) const { for (int i = 0; i < nP; ++i) if (key == prm[(size_t) i].p->key) return i; return -1; }
    float base (int i) const { return base_[i]; }
    // [optaudio] every change of a value sets `dirty`: a piece without one has nothing to send to the engine
    void setBase (int i, float v) { if (i >= 0 && i < nP) { base_[i] = clampP (i, v); dirty.store (true, std::memory_order_release); } }   // any time
    // [elements] the PLAYER changes a value (knob, list, MIDI, Push, the engine's screen): one that picks a whole sound
    // (E16_PARAM_PRESET) brings its other values along. A load goes through setBase alone.
    void setByPlayer (int i, float v)
    {
        if (i < 0 || i >= nP) return;
        const float was = base_[i];
        setBase (i, v);
        if (i == modelIdx && base_[i] != was) { followModel ((int) was); return; }
        if ((base_[i] == was && ! atInit()) || prm[(size_t) i].host || ! (prm[(size_t) i].p->flags & E16_PARAM_PRESET) || ! E16_HAS_PRESETS (d)) return;
        float to[E16_MAX_PARAMS]; uint8_t set[E16_MAX_PARAMS] = {};
        if (! d->preset_values ((int) base_[i], to, set, d->param_count)) return;
        named.store (false, std::memory_order_relaxed);
        for (int k = 0; k < (int) d->param_count; ++k) if (set[k] && k != i) setBase (k, to[k]);
    }
    // [modelsounds] the ready-made sounds of a model; sound 0 = its START
    bool modelSound (int model, int index, const char** name = nullptr) const { return modelIdx >= 0 && E16_HAS_MODEL_SOUNDS (d) && d->model_sound (model, index, name, nullptr, nullptr, d->param_count) != 0; }
    bool setModelSound (int index)
    {
        float to[E16_MAX_PARAMS]; uint8_t set[E16_MAX_PARAMS] = {};
        if (modelIdx < 0 || ! E16_HAS_MODEL_SOUNDS (d) || ! d->model_sound ((int) base_[modelIdx], index, nullptr, to, set, d->param_count)) return false;
        for (int k = 0; k < (int) d->param_count; ++k) if (set[k] && k != modelIdx) setBase (k, to[k]);
        return true;
    }
    // the player picked another model: its START, unless the sound was shaped by hand (it is at none of the old model's ready-made ones)
    void followModel (int old)
    {
        if (! E16_HAS_MODEL_SOUNDS (d)) return;
        float v[E16_MAX_PARAMS], to[E16_MAX_PARAMS]; uint8_t set[E16_MAX_PARAMS], sets[E16_MAX_PARAMS] = {};
        for (int n = 0; ; ++n)
        {
            std::memset (set, 0, sizeof set);
            if (! d->model_sound (old, n, nullptr, v, set, d->param_count)) { if (! atInit()) named.store (false, std::memory_order_relaxed); return; }   // shaped by hand: the knobs stay, the old model's name goes
            bool at = true; for (int k = 0; k < (int) d->param_count && at; ++k) at = ! set[k] || k == modelIdx || base_[k] == clampP (k, v[k]);
            if (at) break;
        }
        if (! d->model_sound ((int) base_[modelIdx], 0, nullptr, to, sets, d->param_count)) return;
        if (! atInit()) named.store (false, std::memory_order_relaxed);
        for (int k = 0; k < (int) d->param_count; ++k) if (k != modelIdx && (set[k] || sets[k])) setBase (k, sets[k] ? to[k] : d->params[k].def);
    }
    // [initpage] what the track's sound is called: "INIT", one of the player's, a ready-made one; "" = no name. Saved with the project
    // (h.sound). UI thread; the audio side only takes the name away (another PRESET / model over CLAP)
    const char* soundName() const { return named.load (std::memory_order_relaxed) ? sound : ""; }
    void setSoundName (const char* n) { named.store (false); std::snprintf (sound, sizeof sound, "%s", n != nullptr ? n : ""); named.store (sound[0] != 0); }
    bool atInit() const { return ! std::strcmp (soundName(), "INIT"); }
    static uint32_t nextSerial() { static std::atomic<uint32_t> n { 0 }; return ++n; }
    const uint32_t serial = nextSerial();                                  // [sndfix] this very instance (an address can come back)
    int model() const { return modelIdx >= 0 ? (int) base_[modelIdx] : -1; }
    void setLock (int i, float v) { if (i >= 0 && i < nP) { lock[i] = clampP (i, v); locked[i] = true; dirty.store (true, std::memory_order_relaxed); } }   // audio thread
    void clearLock (int i) { if (i >= 0 && i < nP) { locked[i] = false; dirty.store (true, std::memory_order_relaxed); } }
    void clearLocks() { for (int i = 0; i < nP; ++i) locked[i] = false; dirty.store (true, std::memory_order_relaxed); }
    bool isLocked (int i) const { return i >= 0 && i < nP && locked[i]; }
    void setMod (int i, float normOffset) { if (i >= 0 && i < nP && mod[i] != normOffset) { mod[i] = normOffset; dirty.store (true, std::memory_order_relaxed); } }   // audio thread
    void clearMods() { for (int i = 0; i < nP; ++i) mod[i] = 0.0f; dirty.store (true, std::memory_order_relaxed); }
    float effective (int i) const
    {
        const auto& p = *prm[(size_t) i].p;
        const float b = locked[i] ? lock[i] : base_[i];
        if (mod[i] == 0.0f || (p.flags & E16_PARAM_NO_MOD)) return b;
        return e16_from_norm (&p, e16_to_norm (&p, b) + mod[i]);
    }

    // ---- notes (audio thread) ---------------------------------------------------------------------------------------
    // at = frame inside the coming process() call (host rate); velocity 0..1; noteId = CLAP note id or -1
    void noteOn (int key, int ch, float velocity, uint32_t at = 0, int32_t noteId = -1, bool oneGate = false)
    {
        const bool poly = (int) base_[indexOf (HP_MODE)] == Poly || ! (d->flags & E16_ENGINE_MONO);
        if (oneGate && poly) endKey (key, ch, nPress);                    // [voice-end] off, then on
        if (nPress >= kMaxPress) dropOldestPress();
        Press& pr = press[nPress++];
        pr = {};
        pr.id = ++pressSerial; pr.key = key; pr.ch = ch; pr.noteId = noteId; pr.vel = velocity; pr.at = at; pr.gen = emitting;
        if (poly) startPoly (pr);
        else
        {
            startMono (pr, (int) base_[indexOf (HP_MODE)] == Legato);
            if (oneGate) endKey (key, ch, nPress - 1);                     // [voice-end] after it: LEGATO stays tied
        }
        lastPitch = (float) key;
    }
    // ends exactly the press it belongs to (stuck-note rule); returns false when no live press matched
    bool noteOff (int key, int ch, int32_t noteId = -1)
    {
        int k = -1;
        for (int i = 0; i < nPress; ++i)                                  // oldest first
            if (press[i].key == key && press[i].ch == ch && press[i].gen == emitting && (noteId < 0 || press[i].noteId < 0 || press[i].noteId == noteId)) { k = i; break; }
        if (k < 0) return false;
        endPress (k);
        return true;
    }
private:
    void endKey (int key, int ch, int n)                                  // [voice-end] the host's presses of a key, of the first n
    {
        for (int i = 0; i < n;) if (press[i].key == key && press[i].ch == ch && ! press[i].gen) { endPress (i); --n; } else ++i;
    }
    void endPress (int k)
    {
        const Press pr = press[k];
        removePress (k);
        const int mode = (int) base_[indexOf (HP_MODE)];
        const bool monoNow = mode != Poly && (d->flags & E16_ENGINE_MONO);
        // every voice this press started and still owns ends here, whatever VOICE MODE is now (a press made in POLY and
        // released after a switch to MONO, or the other way round); the mono group's hand-back to a held key is below
        for (uint32_t v = 0; v < nSlots; ++v)
            if (slot[v].press == pr.id && slot[v].st == Held && ! (monoNow && slot[v].group && monoPress == pr.id && nPress > 0)) release (v);
        if (! monoNow) return;
        // MONO / LEGATO: only the sounding press matters; back to the newest held press, if any
        if (monoPress != pr.id) return;
        if (nPress > 0)
        {
            const Press& back = press[nPress - 1];
            monoPress = back.id;
            for (uint32_t v = 0; v < nSlots; ++v)
                if (slot[v].st != Free && slot[v].group)
                {
                    slot[v].press = back.id; slot[v].key = back.key; slot[v].ch = back.ch;
                    slot[v].target = (float) back.key + slot[v].detune;
                    if (glideFrames() <= 0.0f) slot[v].pitch = slot[v].target;
                    if (mode == Mono) start (v, back, E16_START_STOLEN);
                }
            return;
        }
        monoPress = 0;
    }
public:
    void allNotesOff() { while (nPress > 0) endPress (0); }
    void killAll()
    {
        for (uint32_t v = 0; v < nSlots; ++v) if (slot[v].st != Free) { d->voice_kill (engineMem, slot[v].mem); slot[v].st = Free; slot[v].press = 0; slot[v].group = false; }
        nPress = 0; monoPress = 0;
        // [stopkill] (the CLAP reset: ALL SOUND OFF, a plug-in stop) the engine's shared tails too, and ours
        if (E16_HAS_RESET_FX (d)) d->reset_fx (engineMem);
        sharedTail = false;
    }
    void pressure (int ch, float v, int key = -1)                         // key -1 = channel pressure
    {
        for (uint32_t s = 0; s < nSlots; ++s) if (slot[s].st != Free && (ch < 0 || slot[s].ch == ch) && (key < 0 || slot[s].key == key)) slot[s].pressure = v;
    }
    float topPressure() const { float p = 0; for (uint32_t s = 0; s < nSlots; ++s) if (slot[s].st != Free) p = std::max (p, slot[s].pressure); return p; }   // tests
    // [stripsq] the touch strip as a hand on the instrument (e16_engine.strip_param / set_strip): UI thread posts, the next piece takes it
    int stripParam (float& top) const { top = 0.0f; return E16_HAS_STRIP (d) ? d->strip_param (engineMem, &top) : -1; }
    void setStrip (float pos) { stripPos.store (pos, std::memory_order_release); }      // 0..1, -1 = let go
    void bend (int ch, float v) { if (ch >= 0 && ch < 16) bendV[ch] = v; }   // -1..1

    // ---- render (audio thread) -------------------------------------------------------------------------------------
    // [optaudio] n host frames of silence without process(): true when no voice is on, no engine tail rings, the
    // resampler is empty and the engine's block_begin (its generator, clock, screen: always run) started nothing. false:
    // process() for the same n must follow at once (it goes on where this stopped: block_begin is not run twice).
    bool idlePiece (uint32_t n, bool play, double bpm, double beatPos)
    {
        if (begun || live || sharedTail || nPress > 0 || (resample && quietPieces < 4) || n > 64) return false;
        setTransport (play, bpm, beatPos);
        const uint32_t k = beginPiece (n);
        begunK = k; begunN = n; begun = true;
        if (live || nPress > 0 || nOut > 0 || k > E16_MAX_FRAMES) return false;
        begun = false;
        st.pieces.fetch_add (1, std::memory_order_relaxed);
        frames += k;
        return true;
    }
private:
    uint32_t begunK = 0, begunN = 0;
    bool begun = false, live = false;                                      // live: a slot may be in use (set by start())
    std::atomic<bool> dirty { true };
    std::atomic<float> stripPos { -1.0f }; float stripSent = -1.0f;        // [stripsq]
    uint32_t beginPiece (uint32_t n)
    {
        sendParams (false);
        if (const float sp = stripPos.load (std::memory_order_acquire); sp != stripSent) { stripSent = sp; if (E16_HAS_STRIP (d)) d->set_strip (engineMem, sp); }   // [stripsq] before the voices this piece starts
        const uint32_t k = ! resample ? n : (uint32_t) (from32 ? rs32.inputNeeded ((int) n) : rs.inputNeeded ((int) n));
        if (k > E16_MAX_FRAMES) return k;
        if (keyDirty && E16_HAS_SET_KEY (d)) { keyDirty = false; d->set_key (engineMem, &keyNow); }   // [globalkey] before the generator
        if (d->block_begin != nullptr)
        {
            e16_block b {};
            b.frames = k; b.playing = playing; b.tempo = tempo; b.beat = beat; b.frame_counter = frames; b.host_ctx = this;
            b.emit_note = [] (void* c, uint32_t at, int key, float vel, int on, int ch) { static_cast<Instrument*> (c)->emit (at, key, vel, on, ch); };
            d->block_begin (engineMem, &b);
        }
        return k;
    }
public:
    // n host frames (1..64) into L / R (written, not added). Returns true when something sounded.
    bool process (float* L, float* R, uint32_t n)
    {
        const uint32_t k = begun && begunN == n ? begunK : beginPiece (n);                       // engine-rate frames this piece
        begun = false;
        if (k > E16_MAX_FRAMES) { std::memset (L, 0, n * 4); std::memset (R, 0, n * 4); return false; }
        // the voices this piece: pitch (glide, bend, detune), controls
        nJobs = 0;
        const float gf = glideFrames();
        for (uint32_t v = 0; v < nSlots; ++v)
        {
            auto& s = slot[v];
            if (s.st == Free) continue;
            if (s.pitch != s.target)
            {
                if (gf <= 0.0f) s.pitch = s.target;
                else
                {
                    const float step = s.glideRate * (float) k;
                    s.pitch = s.pitch < s.target ? std::min (s.target, s.pitch + step) : std::max (s.target, s.pitch - step);
                }
            }
            s.ctl.pitch = s.pitch + bendV[s.ch & 15] * base_[hostIndex (HP_BEND)] + pitchMod + handSemis;
            s.ctl.velocity = s.vel;
            s.ctl.pressure = s.pressure;
            s.ctl.gate = s.st == Held ? 1.0f : 0.0f;
            s.ctl.param_mod = nullptr;
            const uint32_t off = s.startAt;
            s.ctl.start_offset = resample ? std::min<uint32_t> ((uint32_t) (from32 ? (uint64_t) off * 320u / 441u : (uint64_t) off * 160u / 147u), k ? k - 1 : 0) : std::min<uint32_t> (off, k ? k - 1 : 0);
            s.startAt = 0;
            job[nJobs++] = (int) v;
        }
        live = nJobs > 0;                                                  // [optaudio]
        if (nJobs > 1) overLimit();                                        // [voice-end]
        // [instsched] near the block's deadline: the quietest generated voice (else the quietest released one) fades out
        // over 6 ms and ends, instead of the block running over (design 9.3; in one piece, 1.45 ms, it clicked). One a piece.
        if (nJobs > 1 && hooks().blockLoad != nullptr && dropAt() > 0.0f && hooks().blockLoad (hooks().poolCtx) > dropAt())
        {
            int best = -1;
            for (int pass = 0; pass < 2 && best < 0; ++pass)
                for (int j = 0; j < nJobs; ++j)
                {
                    const auto& s = slot[job[j]];
                    if (s.fade > 0 || (pass == 0 ? ! s.gen : s.st != Released)) continue;
                    if (best < 0 || s.peak < slot[job[best]].peak) best = j;
                }
            if (best >= 0) { slot[job[best]].fade = slot[job[best]].fadeLen = (uint32_t) (0.006f * rate); st.dropped.fetch_add (1, std::memory_order_relaxed); ++dropTotal; }
        }
        // the voice pass: on the pool when it is worth it, else here; summed in slot order (bit-identical either way)
        curK = k;
        int awake = 0;
        for (int j = 0; j < nJobs; ++j) awake += ! slot[job[j]].resting;
        const float predicted = voiceAvgUs() * (float) awake;
        jobBase = 0;
        const bool timed = (++statPiece & 15u) == 0;                     // [instsched] 1 piece in 16 timed (clock reads)
        timingNow = timed;
        const auto tv0 = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
        if (nJobs > 1 && hooks().run != nullptr && predicted >= parallelUs())
            for (jobBase = 0; jobBase < nJobs; jobBase += 16)              // the pool takes up to 16 jobs a pass
                hooks().run (hooks().poolCtx, std::min (16, nJobs - jobBase), &Instrument::voiceJob, this);
        else for (int j = 0; j < nJobs; ++j) voiceJob (this, j);
        jobBase = 0;
        float* sl = resample ? bufL : L;
        float* sr = resample ? bufR : R;
        std::memset (sl, 0, sizeof (float) * k); std::memset (sr, 0, sizeof (float) * k);
        const auto tv1 = timed ? std::chrono::steady_clock::now() : tv0;
        for (int j = 0; j < nJobs; ++j)
        {
            const int v = job[j];
            float* a = vbuf[v][0]; float* b = vbuf[v][1];
            if (slot[v].fade > 0)                                          // [voice-end] over the limit: its fade, over some pieces
            {
                const float w = 3.14159265f / (float) std::max<uint32_t> (1, slot[v].fadeLen);
                uint32_t& left = slot[v].fade;
                for (uint32_t i = 0; i < k; ++i) { const float g = left > 0 ? 0.5f - 0.5f * std::cos (w * (float) --left) : 0.0f; a[i] *= g; b[i] *= g; }
                if (left == 0 && alive[v]) { alive[v] = false; d->voice_kill (engineMem, slot[v].mem); }
            }
            simd::add (sl, a, (int) k); simd::add (sr, b, (int) k);                 // [optaudio] NEON
            const float pk = simd::peak (a, b, (int) k);
            slot[v].peak = pk;
            slot[v].low = pk < 1.0e-4f ? std::min<uint32_t> (slot[v].low + k, 1u << 24) : 0;   // [voice-end]
            if (! alive[v]) { slot[v].st = Free; slot[v].press = 0; slot[v].group = false; slot[v].fade = 0; }
        }
        bool tail = false;
        if (d->shared_render != nullptr && (nJobs > 0 || sharedTail)) { tail = d->shared_render (engineMem, sl, sr, k) != 0; sharedTail = tail; }
        if (timed)                                                          // [instsched] the log's detail
        {
            const auto tv2 = std::chrono::steady_clock::now();
            const float vu = std::chrono::duration<float, std::micro> (tv1 - tv0).count(), su = std::chrono::duration<float, std::micro> (tv2 - tv1).count();
            st.add (st.voiceUs, st.voiceMax, vu); st.add (st.sharedUs, st.sharedMax, su); st.timed.fetch_add (1, std::memory_order_relaxed);
            float vmax = 0.0f;
            for (int j = 0; j < nJobs; ++j) vmax = std::max (vmax, vUs[job[j]]);
            const float sc = 64.0f / (float) (k ? k : 64);                // per 64 frames, as the costs are declared
            measFeed (nJobs > 0 ? vmax * sc : -1.0f, nJobs > 0 || tail ? su * sc : -1.0f);
            st.limit.store (voiceLimit(), std::memory_order_relaxed);
        }
        st.pieces.fetch_add (1, std::memory_order_relaxed);
        st.voices.fetch_add ((uint32_t) awake, std::memory_order_relaxed);   // [voice-end] resting ones cost nothing
        if ((uint32_t) awake > st.voicesMax.load (std::memory_order_relaxed)) st.voicesMax.store ((uint32_t) awake, std::memory_order_relaxed);
        // voices that rang past the engine's max tail: killed
        for (int j = 0; j < nJobs; ++j)
        {
            auto& s = slot[job[j]];
            if (s.st == Released && (s.releasedFor += k) > tailLimitFrames()) { d->voice_kill (engineMem, s.mem); s.st = Free; s.press = 0; s.group = false; }
        }
        frames += k;
        const bool sounding = nJobs > 0 || tail;
        if (resample)
        {
            if (sounding) quietPieces = 0; else if (quietPieces < 4) ++quietPieces;
            if (quietPieces >= 4) { if (from32) rs32.reset(); else rs.reset(); std::memset (L, 0, n * 4); std::memset (R, 0, n * 4); return false; }
            if (from32) { rs32.push (bufL, bufR, (int) k); rs32.pull (L, R, (int) n); }
            else { rs.push (bufL, bufR, (int) k); rs.pull (L, R, (int) n); }
            return true;
        }
        return sounding;
    }
    void setTransport (bool play, double bpm, double beatPos) { playing = play ? 1 : 0; tempo = bpm; beat = beatPos; }
    // [globalkey] the GLOBAL KEY overlay for the engine's generator (audio thread, before process of the piece where it
    // takes effect; e16_engine.h set_key). Only a change reaches the engine.
    bool followsKey() const { return E16_HAS_SET_KEY (d); }
    void setKey (const e16_key& k)
    {
        e16_key x = k; x.struct_size = sizeof (e16_key);
        if (! x.follow) { x.mode = x.root = x.minor = x.written_root = x.written_minor = x.shift = 0; }
        if (keySet && std::memcmp (&x, &keyNow, sizeof x) == 0) return;
        keyNow = x; keySet = true; keyDirty = true;
    }
    void setHandBend (float semis) { handSemis = semis; } float handBend() const { return handSemis; }                   // [handbend] touch strip PITCH, MIDI IN bend
    void setPitchMod (float semis) { pitchMod = semis; }                    // MOD matrix PITCH (whole instrument)

    e16_key keyNow {};
    bool keySet = false, keyDirty = false;
    // generated notes (block_begin's emit_note): the CLAP bridge reads them out after process (CAPTURE / NOTE THRU)
    struct OutNote { uint32_t at; int key; float vel; int on; int ch; };
    int takeOutNotes (OutNote* dst, int max) { const int n = std::min (nOut, max); std::memcpy (dst, outNotes, sizeof (OutNote) * (size_t) n); nOut = 0; return n; }

    // ---- state ----------------------------------------------------------------------------------------------------
    int activeVoices() const { int n = 0; for (uint32_t v = 0; v < nSlots; ++v) n += slot[v].st != Free; return n; }
    int heldPresses() const { return nPress; }
    int restingVoices() const { int n = 0; for (uint32_t v = 0; v < nSlots; ++v) n += slot[v].st != Free && slot[v].resting; return n; }   // tests
    int heldOn (int ch) const { int n = 0; for (int k = 0; k < nPress; ++k) n += press[k].ch == ch; return n; }   // tests
    int heldKey (int ch) const { for (int k = 0; k < nPress; ++k) if (press[k].ch == ch) return press[k].key; return -1; }   // tests
    int voiceLimit() const
    {
        const e16_cost c = modelCost();
        float budget = budgetUs();
        if (hooks().sceneBudget != nullptr) { const float s = hooks().sceneBudget (hooks().sceneCtx, track); if (s >= 0.0f) budget = std::min (budget, s); }
        // [instsched] the declared worst costs, or the measured ones where this unit measured more (after 8 timed pieces)
        float vw = c.worst_us, sw = d->shared_cost.worst_us;
        if (measN >= 8 && useMeasured()) { vw = std::max (vw, measVoice.load (std::memory_order_relaxed)); sw = std::max (sw, measShared.load (std::memory_order_relaxed)); }
        int byBudget = vw > 0.0f ? (int) ((budget - sw) / vw) : (int) nSlots;
        byBudget = std::max (1, byBudget);
        const int user = (int) base_[hostIndex (HP_VOICES)];
        return std::max (1, std::min ({ (int) nSlots, byBudget, user }));
    }
    e16_cost modelCost() const
    {
        if (modelIdx >= 0 && d->models != nullptr)
        {
            const int m = (int) effective (modelIdx) - (int) d->params[modelIdx].min;
            if (m >= 0 && m < (int) d->model_count && d->models[m].voice_cost.worst_us > 0.0f) return d->models[m].voice_cost;
        }
        return d->voice_cost;
    }
    int track = 0;                                                         // for the scene budget hook
    // [instsched] per-instrument figures for the log (audio side adds, the UI takes them): voices sounding, the voice
    // pass and the shared part (engine FX + sum) in us (1 piece in 16 timed), the voice limit in force, voices dropped
    struct Stats
    {
        std::atomic<uint64_t> pieces { 0 }, voices { 0 }, timed { 0 };
        std::atomic<uint32_t> voicesMax { 0 }, dropped { 0 };
        std::atomic<int> limit { 0 };
        std::atomic<float> voiceUs { 0 }, voiceMax { 0 }, sharedUs { 0 }, sharedMax { 0 };
        static void add (std::atomic<float>& sum, std::atomic<float>& mx, float v)
        {
            sum.store (sum.load (std::memory_order_relaxed) + v, std::memory_order_relaxed);
            if (v > mx.load (std::memory_order_relaxed)) mx.store (v, std::memory_order_relaxed);
        }
    } st;
    std::string takeStatsLine()                                            // UI: one line, then reset
    {
        const uint64_t p = st.pieces.exchange (0), v = st.voices.exchange (0), t = st.timed.exchange (0);
        const uint32_t vm = st.voicesMax.exchange (0), dr = st.dropped.exchange (0);
        const float vs = st.voiceUs.exchange (0), vx = st.voiceMax.exchange (0), ss = st.sharedUs.exchange (0), sx = st.sharedMax.exchange (0);
        char b[384];
        std::snprintf (b, sizeof b, "voices avg %.1f max %u, limit %d; voice pass avg %.1f / max %.1f us, shared part avg %.1f / max %.1f us (%llu of %llu pieces timed); dropped near the deadline %u; cost worst voice %.0f / shared %.0f us (declared %.0f / %.0f, measured %.0f / %.0f)",
                       p ? (double) v / (double) p : 0.0, vm, st.limit.load(), t ? vs / (float) t : 0.0f, vx, t ? ss / (float) t : 0.0f, sx,
                       (unsigned long long) t, (unsigned long long) p, dr,
                       std::max (modelCost().worst_us, measVoice.load()), std::max (d->shared_cost.worst_us, measShared.load()),
                       modelCost().worst_us, d->shared_cost.worst_us, measVoice.load(), measShared.load());
        return b;
    }

    // key = value text: "p.<key>=<value>" for every parameter + "e.<key>=<value>" for the engine's own (save_kv). UI
    // thread, while the audio side does not run this instrument (the bridge: inside its state calls).
    std::string saveText() const
    {
        std::string s = "e16=1\nengine=" + std::string (d->id) + "\nversion=" + d->version + "\n";
        char b[64];
        for (int i = 0; i < nP; ++i) { std::snprintf (b, sizeof b, "%.9g", (double) base_[i]); s += std::string ("p.") + prm[(size_t) i].p->key + "=" + b + "\n"; }
        if (const int part = playPart.load(); part >= 0) s += "h.part=" + std::to_string (part) + "\n";   // [instpads]
        if (*soundName()) s += std::string ("h.sound=") + soundName() + "\n";                              // [initpage]
        if (d->save_kv != nullptr)
            d->save_kv (engineMem, [] (void* c, const char* k, const char* v)
            {
                auto& o = *static_cast<std::string*> (c);
                if (k == nullptr || v == nullptr || std::strchr (v, '\n') != nullptr) return;
                o += std::string ("e.") + k + "=" + v + "\n";
            }, &s);
        return s;
    }
    // unknown keys are kept aside (an older engine reading a newer save: written back unchanged on the next save)
    bool loadText (const std::string& text)
    {
        size_t pos = 0;
        bool any = false;
        playPart.store (-1);                                               // [instpads] none saved = the track's CHANNEL
        named.store (false);
        while (pos < text.size())
        {
            size_t e = text.find ('\n', pos); if (e == std::string::npos) e = text.size();
            const std::string line = text.substr (pos, e - pos); pos = e + 1;
            const size_t eq = line.find ('=');
            if (eq == std::string::npos) continue;
            const std::string k = line.substr (0, eq), v = line.substr (eq + 1);
            if (k.rfind ("p.", 0) == 0)
            {
                const int i = indexOfKey (k.substr (2));
                if (i >= 0) { setBase (i, (float) std::strtod (v.c_str(), nullptr)); any = true; }
                else unknown += line + "\n";
            }
            else if (k == "h.sound") setSoundName (v.c_str());
            else if (k == "h.part") playPart.store (std::max (-1, std::min (15, std::atoi (v.c_str()))));   // [instpads]
            else if (k.rfind ("e.", 0) == 0 && d->load_kv != nullptr) { d->load_kv (engineMem, k.substr (2).c_str(), v.c_str()); any = true; }
        }
        sendParams (true);
        return any;
    }

    // [instsched] MEASURED costs for the voice limit: the dearest voice and the shared part of a timed piece (1 in 16),
    // as a slow average (1/16 a sample: ~1 s to follow a real change) of samples clamped to 2x the declared worst, so one
    // preempted or faulting piece (the unit's 0.5-1 ms hits) moves it by at most an eighth of the declared figure and
    // never collapses the limit; < 0 = no sample
    void measFeed (float voiceUs, float sharedUs)
    {
        const auto feed = [] (std::atomic<float>& m, float x, float declared)
        {
            if (x < 0.0f) return;
            x = std::min (x, 2.0f * declared);
            const float o = m.load (std::memory_order_relaxed);
            m.store (o == 0.0f ? x : o + (x - o) * (1.0f / 16.0f), std::memory_order_relaxed);
        };
        feed (measVoice, voiceUs, modelCost().worst_us);
        feed (measShared, sharedUs, d->shared_cost.worst_us);
        if (measN < 1000000) ++measN;
    }
    // [instsched] tests: the measured costs as if this unit had measured them, voices dropped near the deadline so far
    void testMeasured (float voiceUs, float sharedUs) { measVoice.store (voiceUs); measShared.store (sharedUs); measN = 8; }
    uint64_t droppedTotal() const { return dropTotal; }
    // tests: one voice's memory (the null test compares against upstream directly)
    void* voiceMemory (int v) const { return slot[v].mem; }
    void* engineMemory() const { return engineMem; }

private:
    static constexpr uint32_t kMaxSlots = E16_MAX_VOICES;
    static constexpr int kMaxPress = 64;
    enum St : uint8_t { Free = 0, Held, Released };
    struct Slot
    {
        void* mem = nullptr;
        St st = Free;
        uint32_t press = 0, startAt = 0, releasedFor = 0;
        uint64_t order = 0;                                                // start order (stealing: oldest first)
        int key = 0, ch = 0;
        float vel = 0, pressure = 0, pitch = 60, target = 60, detune = 0, glideRate = 0;
        bool group = false;                                                // MONO / LEGATO group member
        bool taken = false;                                                // picked for this press (unison)
        uint32_t uIndex = 0, uCount = 1;
        e16_voice_ctl ctl {};
        float peak = 0.0f;                                                 // [instsched] its last piece's level
        bool gen = false;                                // started by the generator / fading out (deadline)
        bool resting = false;                                              // [voice-end] held, but its engine has nothing left to play
        uint32_t low = 0;                                                  // [voice-end] frames under -80 dBFS so far
        uint32_t fade = 0, fadeLen = 1;                                                 // [voice-end] frames left of its fade (over the voice limit)
    };
    struct Press { uint32_t id; int key, ch; int32_t noteId; float vel; uint32_t at; bool gen; };   // gen = the generator's (emit_note)

    const Engine& E;
    const e16_engine* d;
    std::string err, unknown;
    e16_host host {};
public:
    // [dreams-screen] set by the CLAP bridge (E16Clap.h) for the engine's screen; null = nothing to tell
    void* uiCtx = nullptr;
    void (*uiRedraw) (void*) = nullptr;
    void (*uiParam) (void*, uint32_t) = nullptr;
    void (*uiSuggest) (void*, uint32_t) = nullptr;
    std::function<bool (uint32_t, double)> uiTurn;                          // [plaits-screen] UI thread: set while a page shows the screen
    int64_t uiList = -1;                                                    // [plaits-screen] UI thread: the list the screen asked for
    const e16_engine* description() const { return d; }
    // [instpads] the part picked on the engine's screen (-1 = none: the track's CHANNEL); hostCh = that CHANNEL (Engine)
    std::atomic<int> playPart { -1 }, hostCh { 0 };
    // [padoct] the voice the pads play: 1.. = that part, 0 = the engine has no parts (one that does not say how many has
    // them once its screen picked one)
    int playSlot() const { return E16_HAS_PARTS (d) ? playChannel() % (int) d->part_count + 1 : playPart.load (std::memory_order_relaxed) >= 0 ? playChannel() + 1 : 0; }
    std::string partName (int slot) const
    {
        char b[32] = {};
        if (! E16_HAS_PARTS (d) || d->part_name == nullptr || slot < 1 || slot > (int) d->part_count || ! d->part_name (engineMem, slot - 1, b, sizeof b)) return {};
        return b;
    }
    int playChannel() const { const int p = playPart.load (std::memory_order_relaxed); return p >= 0 ? p & 15 : hostCh.load (std::memory_order_relaxed) & 15; }
private:
    float hostRate_ = 44100.0f, rate = 44100.0f;
    bool resample = false;
    bool from32 = false;
    E16Resampler48to441 rs;
    E16Resampler32to441 rs32;                                              // [elements]
    struct FreeDel { void operator() (uint8_t* p) const { std::free (p); } };
    std::unique_ptr<uint8_t, FreeDel> mem;
    size_t memSize = 0, voiceStride = 0;
    void* engineMem = nullptr;
    uint32_t nSlots = 0;
    Slot slot[kMaxSlots];
    std::vector<ParamRef> prm;
    int nP = 0, modelIdx = -1;
    bool hasVoiceMod = false;
    float base_[E16_MAX_PARAMS + 8] {}, lock[E16_MAX_PARAMS + 8] {}, mod[E16_MAX_PARAMS + 8] {}, sent[E16_MAX_PARAMS + 8] {};
    bool locked[E16_MAX_PARAMS + 8] {};
    Press press[kMaxPress];
    int nPress = 0;
    uint32_t pressSerial = 0, monoPress = 0;
    uint64_t startSerial = 0, frames = 0;
    float lastPitch = 60.0f, bendV[16] {}, pitchMod = 0.0f, handSemis = 0.0f;
    int job[kMaxSlots] {}, nJobs = 0, jobBase = 0, quietPieces = 4;
    bool alive[kMaxSlots] {};
    bool sharedTail = false;
    uint32_t playing = 0;
    double tempo = 120.0, beat = 0.0;
    alignas(16) float vbuf[kMaxSlots][2][E16_MAX_FRAMES];
    alignas(16) float bufL[E16_MAX_FRAMES], bufR[E16_MAX_FRAMES];
    OutNote outNotes[64];
    int nOut = 0;

    char sound[40] {}; std::atomic<bool> named { false };                  // [initpage]
    float clampP (int i, float v) const
    {
        const auto& p = *prm[(size_t) i].p;
        v = v < p.min ? p.min : v > p.max ? p.max : v;
        if (p.flags & E16_PARAM_STEPPED) v = std::floor (v + 0.5f);
        return v;
    }
    int hostIndex (uint32_t id) const { return (int) d->param_count + (int) (id - HP_MODE); }   // [optaudio] indexOf of a host parameter
    void sendParams (bool all)
    {
        if (! dirty.exchange (false, std::memory_order_acquire) && ! all) return;   // [optaudio]
        for (int i = 0; i < (int) d->param_count; ++i)
        {
            const float v = effective (i);
            if (all || v != sent[i]) { d->set_param (engineMem, d->params[i].id, v); sent[i] = v; }
        }
    }
    float voiceAvgUs() const { return modelCost().avg_us; }
    float glideFrames() const { return effective (hostIndex (HP_GLIDE)) * 0.001f * rate; }
    uint32_t tailLimitFrames() const { return (uint32_t) ((d->max_tail_ms ? d->max_tail_ms : 10000) * 0.001f * rate); }

    static void voiceJob (void* self, int j)
    {
        auto& I = *static_cast<Instrument*> (self);
        const int v = I.job[I.jobBase + j];
        auto& s = I.slot[v];
        // VOICE_MOD offsets: the matrix's block offsets apply to the whole instrument through set_param; per-voice
        // sources (poly aftertouch routing) are the next step: param_mod stays NULL until the MOD matrix has them
        const auto render = [&]
        {
            const bool more = I.d->voice_render (I.engineMem, s.mem, &s.ctl, I.vbuf[v][0], I.vbuf[v][1], I.framesThisPiece()) != 0;
            s.resting = ! more && s.st == Held;                          // [voice-end] (this job's own slot)
            I.alive[v] = more || s.st == Held;
        };
        if (! I.timingNow) { render(); return; }
        const auto t0 = std::chrono::steady_clock::now();               // [instsched] a timed piece: this voice's cost
        render();
        I.vUs[v] = std::chrono::duration<float, std::micro> (std::chrono::steady_clock::now() - t0).count();
    }
    uint32_t framesThisPiece() const { return curK; }
    uint32_t curK = 0;
    uint32_t statPiece = 0;                                                // [instsched]
    bool timingNow = false;
    uint64_t dropTotal = 0;
    float vUs[kMaxSlots] {};                                               // this timed piece's cost per voice (us)
    std::atomic<float> measVoice { 0.0f }, measShared { 0.0f };            // measured per 64 frames (measFeed)
    int measN = 0;
    bool emitting = false;

    void dropOldestPress() { if (nPress > 0) endPress (0); }   // its voices end too
    void removePress (int k) { for (int i = k; i + 1 < nPress; ++i) press[i] = press[i + 1]; --nPress; }
    int unison() const { return std::max (1, std::min (4, (int) base_[indexOf (HP_UNISON)])); }
    float detuneOf (int u, int n) const
    {
        if (n <= 1) return 0.0f;
        const float spread = effective (indexOf (HP_DETUNE)) * 0.01f;      // cents -> semitones (total spread)
        return spread * ((float) u / (float) (n - 1) - 0.5f);
    }
    uint32_t fadeFrames() const { return (uint32_t) (0.02f * rate); }
    // [voice-end] more voices than the limit (it fell: another MODEL, VOICES, a dearer measured cost): one a piece goes,
    // a resting one, else the quietest released one of those 50 ms under -80 dBFS, else the oldest released one. Held, sounding ones stay.
    void overLimit()
    {
        int n = nJobs;
        for (int j = 0; j < nJobs; ++j) n -= slot[job[j]].fade > 0;
        if (n <= 1 || n <= voiceLimit()) return;
        int best = -1, bestRank = 3;
        for (int j = 0; j < nJobs; ++j)
        {
            const auto& s = slot[job[j]];
            if (s.fade > 0) continue;
            const int rank = s.resting ? 0 : s.st != Released ? 3 : s.low > rate * 0.05f ? 1 : 2;
            if (rank == 3 || rank > bestRank) continue;
            if (rank < bestRank || (rank == 1 ? s.peak < slot[job[best]].peak : s.order < slot[job[best]].order)) { best = j; bestRank = rank; }
        }
        if (best >= 0) slot[job[best]].fade = slot[job[best]].fadeLen = fadeFrames();
    }
    int pickSlot (int limit)
    {
        int used = 0;
        for (uint32_t v = 0; v < nSlots; ++v) used += slot[v].st != Free;
        if (used < limit) for (uint32_t v = 0; v < nSlots; ++v) if (slot[v].st == Free) return (int) v;
        int best = -1;
        for (int pass = 0; pass < 3 && best < 0; ++pass)                   // [voice-end] resting, then oldest released, then oldest held
            for (uint32_t v = 0; v < nSlots; ++v)
                if ((pass == 0 ? slot[v].st == Held && slot[v].resting : slot[v].st == (pass == 1 ? Released : Held)) && ! slot[v].taken && (best < 0 || slot[v].order < slot[best].order)) best = (int) v;
        return best;
    }
    void start (uint32_t v, const Press& pr, uint32_t flags)
    {
        auto& s = slot[v];
        e16_note n {};
        n.pitch = s.target; n.velocity = pr.vel; n.flags = flags; n.key = pr.key; n.channel = pr.ch;
        n.unison_index = s.uIndex; n.unison_count = s.uCount; if (s.uCount > 1) n.flags |= E16_START_UNISON;
        d->voice_start (engineMem, s.mem, &n);
        live = true;                                                       // [optaudio]
        s.st = Held; s.vel = pr.vel; s.press = pr.id; s.key = pr.key; s.ch = pr.ch; s.pressure = 0.0f; s.order = ++startSerial; s.releasedFor = 0;
        s.startAt = pr.at;
        s.gen = emitting; s.peak = 0.0f;               // [instsched]
        s.resting = false; s.fade = 0; s.low = 0;                                   // [voice-end]
    }
    void release (uint32_t v) { d->voice_release (engineMem, slot[v].mem); slot[v].st = Released; slot[v].resting = false; slot[v].releasedFor = 0; }
    void startPoly (const Press& pr)
    {
        const int U = unison(), limit = voiceLimit();
        for (uint32_t v = 0; v < nSlots; ++v) slot[v].taken = false;
        const float from = lastPitch;
        for (int u = 0; u < U; ++u)
        {
            const int v = pickSlot (limit);
            if (v < 0) break;
            auto& s = slot[v];
            const bool stolen = s.st != Free;
            s.taken = true; s.group = false;
            s.detune = detuneOf (u, U); s.uIndex = (uint32_t) u; s.uCount = (uint32_t) U;
            s.target = (float) pr.key + s.detune;
            const float gf = glideFrames();
            s.pitch = gf > 0.0f ? from + s.detune : s.target;
            s.glideRate = gf > 0.0f ? std::fabs (s.target - s.pitch) / gf : 0.0f;
            start ((uint32_t) v, pr, stolen ? E16_START_STOLEN : 0);
        }
    }
    void startMono (const Press& pr, bool legato)
    {
        const int U = unison();
        bool sounding = false;                                             // a group voice still held (a key is down)
        for (uint32_t v = 0; v < nSlots; ++v) sounding |= slot[v].group && slot[v].st == Held;
        const bool glideOn = glideFrames() > 0.0f;
        int have = 0;
        for (uint32_t v = 0; v < nSlots; ++v) if (slot[v].group && slot[v].st != Free) ++have;
        for (uint32_t v = 0; v < nSlots && have < U; ++v)                // the group: the first U slots
            if (! slot[v].group || slot[v].st == Free) { slot[v].group = true; slot[v].st = Free; ++have; }
        int u = 0;
        for (uint32_t v = 0; v < nSlots && u < U; ++v)
        {
            if (! slot[v].group) continue;
            auto& s = slot[v];
            s.detune = detuneOf (u, U); s.uIndex = (uint32_t) u; s.uCount = (uint32_t) U;
            s.target = (float) pr.key + s.detune;
            const bool was = s.st != Free;
            if (! was || ! glideOn) s.pitch = s.target;
            s.glideRate = glideOn ? std::fabs (s.target - s.pitch) / glideFrames() : 0.0f;
            if (was && legato && sounding && s.st == Held) { e16_note n {}; n.pitch = s.target; n.velocity = pr.vel; n.flags = E16_START_LEGATO; n.key = pr.key; n.channel = pr.ch; d->voice_start (engineMem, s.mem, &n); s.press = pr.id; s.key = pr.key; s.ch = pr.ch; }
            else start (v, pr, was ? E16_START_STOLEN : 0);
            ++u;
        }
        monoPress = pr.id;
    }
    void emit (uint32_t at, int key, float vel, int on, int ch)
    {
        ch &= 15;
        if (nOut < 64) outNotes[nOut++] = { at, key, vel, on, ch };
        emitting = true;                                                   // [instsched] a generated note's voice
        if (on) noteOn (key, ch, vel, at); else noteOff (key, ch);
        emitting = false;
    }
};
}
