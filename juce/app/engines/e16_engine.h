/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026 the EMBER16 authors
 *
 * e16_engine.h: the EMBER16 Instruments engine interface, version 1 (docs/INSTRUMENTS_DESIGN.md section 3,
 * docs/ENGINES.md). Plain C99, no dependencies. MIT so that an engine built on it keeps its own licence (Plaits: MIT).
 *
 * An ENGINE is a shared library `Engines/<name>/<name>.e16` that makes VOICES. EMBER16 (the host) does everything else:
 * the voice pool, stealing, mono / poly / legato, unison, glide, the CPU budget, the multicore spread, parameters,
 * modulation (MOD matrix, LFO, ENV, step locks, aftertouch, Push 2), saving, and the track's FX chain after the engine.
 *
 * ---- Life cycle (who calls what, on which thread) -------------------------------------------------------------------
 *
 *   load (UI thread, never real time)
 *     e16_get_engine(E16_ENGINE_API)     the one exported symbol; returns the static description (below) or NULL
 *     host allocates engine_state_size bytes (aligned to state_align) and voices x voice_state_size bytes, zeroed,
 *     touched and locked in RAM (mlock on the unit); then
 *     init(engine, host)                 once; may build tables inside its own state memory. No malloc needed.
 *     voice_init(engine, voice)          once per voice slot (e.g. Plaits' Voice::Init with its buffer in the slot)
 *     load_kv(engine, key, value) ...    the saved non-parameter state, if any (parameters are restored by set_param)
 *     set_param(engine, id, value) ...   every parameter, before the first block
 *
 *   every audio block piece (1..E16_MAX_FRAMES frames at the engine rate):
 *     1. AUDIO THREAD, in this order:
 *          set_param(...)                for each parameter whose effective value (knob + lock + modulation) changed
 *          block_begin(engine, blk)      optional; transport + the place to emit generated notes (blk->emit_note)
 *          voice_start / voice_release / voice_kill   the host's note decisions for this piece
 *     2. VOICE PASS, any core, CONCURRENTLY for different voices:
 *          voice_render(engine, voice, ctl, L, R, frames)  for every sounding voice; returns still-sounding
 *        During the voice pass the engine state is READ ONLY: voice_render may read the engine state and must write
 *        only its own voice memory and its own L / R. Two voices are never rendered at the same time on one voice
 *        memory; one voice may run on a different core each piece.
 *     3. AUDIO THREAD (or the track's core):
 *          the host sums the voices in fixed voice-slot order (so 1 core and 3 cores give the same bits), then
 *          shared_render(engine, L, R, frames)   optional; engine-wide FX on the summed bus, in place
 *
 *   save (UI thread): save_kv(engine, put, ctx)      optional; non-parameter state as key / value text
 *   unload (UI thread): destroy(engine)              optional; the host frees the memory afterwards
 *
 * ---- Rules ----------------------------------------------------------------------------------------------------------
 *  - Real-time safe from step 1 to 3: no allocation, no locks, no system calls, no file or log I/O, no unbounded loops.
 *  - The host sets flush-to-zero on every audio core (ARM FPSCR.FZ, x86 FTZ/DAZ). Do not rely on denormals.
 *  - Output is float, nominal full scale +-1.0. A voice writes (not adds) all `frames` samples of L and R; a mono
 *    voice writes the same samples to both.
 *  - Parameter ids are stable and APPEND ONLY: a project stores values by `key`, locks and modulation by `id`.
 *    Never renumber, never reuse an id; a retired parameter keeps its id with E16_PARAM_HIDDEN.
 *  - Names: CAPS. `name` up to 16 characters, `short_name` up to 4 characters (it must fit the 87 px destination box).
 *  - Build: one exported symbol (e16_get_engine), everything else hidden (-fvisibility=hidden), no constructors with
 *    side effects, no _init / _fini, C++ runtime linked statically (-static-libstdc++ -static-libgcc), glibc <= 2.13 for
 *    the stock (softfp) build. Two builds per engine: <name>.e16 (softfp, stock Linux 3.0) and the hard-float build for
 *    Linux 6.12 (same file name inside the hf package). The host refuses a float ABI that is not its own.
 */
#ifndef E16_ENGINE_H
#define E16_ENGINE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E16_ENGINE_API 1           /* bump only for an incompatible change; additions use struct_size */
#define E16_MAX_FRAMES 128         /* the most frames one call ever gets (engine rate; 44.1 kHz pieces are <= 64) */
#define E16_MAX_PARAMS 64          /* the most parameters an engine may declare (host tables are this size) */
#define E16_MAX_VOICES 32          /* the most voice slots an instrument gets (max_voices above this is capped) */
#define E16_ENTRY_SYMBOL "e16_get_engine"

/* ---- parameters ----------------------------------------------------------------------------------------------------
 * ORDER IS PART OF THE CONTRACT: a parameter's MOD destination is 2000 + its POSITION in e16_engine.params (the host's
 * own VOICE parameters sit at 2064..2069), and projects store routings by that number. So params[] is append only too:
 * add new parameters at the end, never reorder, never remove (retire with E16_PARAM_HIDDEN). */
enum e16_unit { E16_UNIT_NONE = 0, E16_UNIT_PERCENT, E16_UNIT_HZ, E16_UNIT_MS, E16_UNIT_DB, E16_UNIT_SEMITONES, E16_UNIT_CENTS };
/* curve = how a knob turn (0..1, `norm`) maps to the value: LINEAR, EXP (min > 0: equal ratios per turn), SQUARED */
enum e16_curve { E16_CURVE_LINEAR = 0, E16_CURVE_EXP, E16_CURVE_SQUARED };
/* smoothing = how the ENGINE treats a new value. BLOCK: taken as is at the block (stepped, or the engine's own
 * interpolation does it, as Plaits does); RAMP: the engine ramps over the block itself. The host never ramps. */
enum e16_smoothing { E16_SMOOTH_BLOCK = 0, E16_SMOOTH_RAMP };
enum e16_param_flags
{
    E16_PARAM_STEPPED    = 1u << 0,   /* integer values min..max (models, modes); value_names may name them */
    E16_PARAM_BIPOLAR    = 1u << 1,   /* 0 is the centre: gauges fill from the middle, "+3" / "-3" display */
    E16_PARAM_HIDDEN     = 1u << 2,   /* retired or internal: kept in saves, never shown, not a MOD destination */
    E16_PARAM_NO_MOD     = 1u << 3,   /* not a MOD destination and not step-lockable (e.g. a voice-count switch) */
    E16_PARAM_VOICE_MOD  = 1u << 4,   /* accepts the per-voice offsets in e16_voice_ctl.param_mod */
    E16_PARAM_MODEL      = 1u << 5,   /* this stepped parameter selects the model (e16_engine.models) */
    E16_PARAM_PRESET     = 1u << 6    /* this stepped parameter picks a whole sound: when the PLAYER changes it (knob, list, MIDI,
                                       * Push; never a load), the host also sets what e16_engine.preset_values gives. Use NO_MOD. */
};

typedef struct e16_param
{
    uint32_t id;                      /* stable, append only (see Rules) */
    const char* key;                  /* save key: [a-z0-9_], unique, stable ("harmonics") */
    const char* name;                 /* CAPS, <= 16 ("HARMONICS") */
    const char* short_name;           /* CAPS, <= 4  ("HARM") */
    float min, max, def;              /* in the parameter's own unit */
    uint8_t unit;                     /* e16_unit */
    uint8_t curve;                    /* e16_curve */
    uint8_t smoothing;                /* e16_smoothing */
    uint8_t page;                     /* page hint: 0 .. page_count-1 (the generated pages and Push 2 banks) */
    uint8_t slot;                     /* knob hint on that page: 0..5 (stock's six dock knobs); 255 = next free */
    uint8_t reserved[3];
    uint32_t flags;                   /* e16_param_flags */
    const char* const* value_names;   /* STEPPED: max-min+1 CAPS names (<= 8 chars: the dock's 87 px value box), or NULL */
} e16_param;

/* ---- models (optional) ------------------------------------------------------------------------------------------- */
typedef struct e16_cost
{
    float avg_us;                     /* microseconds per 64-frame block (44.1 kHz host block) on the SP-16's Cortex-A9 */
    float worst_us;                   /* the worst block seen (note starts, model switches) */
} e16_cost;

typedef struct e16_model
{
    const char* name;                 /* CAPS, <= 16 */
    const char* short_name;           /* CAPS, <= 4 */
    e16_cost voice_cost;              /* this model's per-voice cost; {0,0} = the engine's voice_cost */
} e16_model;

/* ---- what the host gives the engine ---------------------------------------------------------------------------- */
typedef struct e16_host
{
    uint32_t api;                     /* E16_ENGINE_API of the host */
    uint32_t struct_size;             /* sizeof(e16_host) on the host side */
    float sample_rate;                /* the rate the engine runs at: native_rate, or the host rate when that is 0 */
    float host_rate;                  /* the track's rate (44100 on the SP-16) */
    uint32_t max_voices;              /* voice slots the host made (<= e16_engine.max_voices) */
    void* host_ctx;
    void (*log)(void* host_ctx, const char* line);   /* UI thread only (init, load, save): never from audio calls */
    /* ---- appended (dreams-screen); valid when struct_size covers them; may be NULL ---- */
    void (*request_redraw)(void* host_ctx);           /* any thread (an atomic flag): the engine's screen changed */
    void (*ui_set_param)(void* host_ctx, uint32_t param_id, float value);   /* UI thread: as a knob turn (kept, saved) */
    void (*suggest_page)(void* host_ctx, uint32_t page);                     /* UI thread: show this page on the knobs */
    /* ---- appended (instpads) ---- */
    /* an engine whose parts are channels (DREAMS): the part the player's live notes (pads, SCALE, MIDI IN, Push) and new
     * steps go to. part 0..15 = pick it, -1 = back to the track's CHANNEL, -2 = only ask. Returns the channel live notes
     * use now. Any thread. Steps already in a pattern are never moved. */
    int (*play_part)(void* host_ctx, int part);
    /* ---- appended (stop-grain) ---- */
    /* audio thread, from inside set_param: the engine changes one of its OWN parameters as a knob turn would (kept,
     * saved, shown), for a rule between parameters (DREAMS: FX INTERNAL -> ONBOARD turns GRAINS on while they were
     * heard). The host applies it before its next parameter pass; the engine gets set_param for it as usual. */
    void (*set_own_param)(void* host_ctx, uint32_t param_id, float value);
    /* ---- appended (plaits-screen) ---- */
    /* UI thread, from the engine's screen: turn a parameter by delta (its own unit) exactly as its dock knob would: while
     * a step is held the step's lock, else the sound's value (kept, saved). */
    void (*ui_turn_param)(void* host_ctx, uint32_t param_id, float delta);
    /* UI thread: open the parameter's list (one with list_groups) over the page, as a tap on its dock knob */
    void (*open_list)(void* host_ctx, uint32_t param_id);
} e16_host;

/* ---- per piece (audio thread) ---------------------------------------------------------------------------------- */
typedef struct e16_block
{
    uint32_t frames;                  /* frames of this piece at the engine rate (1..E16_MAX_FRAMES) */
    uint32_t playing;                 /* 1 = the transport runs */
    double tempo;                     /* BPM */
    double beat;                      /* song position in quarter notes at frame 0 of the piece */
    uint64_t frame_counter;           /* engine-rate frames since the instrument was made (monotonic) */
    void* host_ctx;
    /* GENERATIVE FRONT ENDS (e.g. Dreams' sequencer). Only valid inside block_begin. A note emitted here is handled
     * exactly like a played one (voice manager, MIDI FX are NOT applied, CAPTURE records it with its channel, NOTE THRU
     * sends it). `at` = frame inside this piece; velocity 0..1; channel 0..15 (one per part: CAPTURE keeps it per note);
     * a note_off ends the oldest sounding emitted note of that key + channel. When the
     * host sequencer already plays captured steps, EMBER16 sets the parameter named "Internal Sequencer" to 0
     * (docs/PLUGIN_GUIDELINES.md): give your generator that parameter. */
    void (*emit_note)(void* host_ctx, uint32_t at, int key, float velocity, int on, int channel);   /* channel 0..15 (a part) */
} e16_block;

/* ---- GLOBAL KEY (optional; docs/GLOBAL_KEY.md "Generators") --------------------------------------------------------
 * The project's GLOBAL KEY drives every note the HOST sends the engine already (the host keys them before voice_start).
 * A GENERATOR (notes made inside block_begin) can follow it too: give the engine set_key (below). The host calls it on
 * the audio thread before block_begin of the piece where the key changes (the host splits the piece at the change, so
 * it is sample exact), and once after load. It is an OVERLAY: never write it into a parameter or the saved state; when
 * `follow` is 0 the engine plays its own root / scale again. Notes the generator already holds keep their key (end them
 * with the key they started with). Major / natural minor keys only (12 roots x 2). */
enum e16_key_mode { E16_KEY_FIT = 0, E16_KEY_TRANSPOSE = 1 };
typedef struct e16_key
{
    uint32_t struct_size;             /* sizeof(e16_key) on the host side */
    int32_t follow;                   /* 1 = play in the key below; 0 = the engine's own root / scale (overlay off) */
    int32_t mode;                     /* E16_KEY_FIT: take the playing key's root and scale (the engine's own scale is
                                       * replaced; keep the material's DEGREE relative to `written`: docs/GLOBAL_KEY.md);
                                       * E16_KEY_TRANSPOSE: keep the engine's own scale, move its root by `shift` */
    int32_t root, minor;              /* the key that plays: root 0 = C .. 11 = B, minor 1 = natural minor, 0 = major */
    int32_t written_root, written_minor;   /* WRITTEN IN: the key the project's material is written in */
    int32_t shift;                    /* the shortest root move written -> playing, -6..+5 semitones */
} e16_key;

/* ---- a voice's controls for one piece (from the host's voice manager) -------------------------------------------- */
enum e16_start_flags
{
    E16_START_LEGATO  = 1u << 0,      /* mono LEGATO: the voice is sounding; change pitch / velocity, do not retrigger */
    E16_START_STOLEN  = 1u << 1,      /* this slot was just taken from another note (the host faded it out first) */
    E16_START_UNISON  = 1u << 2       /* one of several voices of one note (unison_index / unison_count are set) */
};
typedef struct e16_note
{
    float pitch;                      /* MIDI note number, fractional (60.0 = C3/middle C), unison detune included */
    float velocity;                   /* 0..1 (12-bit from the host's note path) */
    uint32_t flags;                   /* e16_start_flags */
    uint32_t unison_index, unison_count;
    int key;                          /* the played key 0..127 (pitch without bend / glide / detune) */
    int channel;                      /* 0..15 */
} e16_note;

typedef struct e16_voice_ctl
{
    float pitch;                      /* current MIDI pitch (glide + bend + unison detune + PITCH modulation) */
    float velocity;                   /* 0..1, from the start */
    float pressure;                   /* 0..1 aftertouch for this voice (poly AT, else the channel's) */
    float gate;                       /* 1 while the key is held, 0 after release */
    const float* param_mod;           /* NULL, or [param_count] per-voice offsets in normalised units (-1..1) for the
                                       * params flagged E16_PARAM_VOICE_MOD (index = position in e16_engine.params) */
    uint32_t start_offset;            /* frames of silence before the voice starts in this piece (sample-accurate note
                                       * starts: write zeros for them, then render frames - start_offset) */
} e16_voice_ctl;

/* ---- the description and the calls ----------------------------------------------------------------------------- */
enum e16_engine_flags
{
    E16_ENGINE_POLY     = 1u << 0,    /* voices may play at once (else the host offers MONO / LEGATO only) */
    E16_ENGINE_MONO     = 1u << 1,    /* makes sense as a mono / legato voice */
    E16_ENGINE_TAIL     = 1u << 2,    /* voices keep sounding after release (resonators): render's return value matters */
    E16_ENGINE_STEREO   = 1u << 3,    /* voices write different L / R (else the host may treat L as mono) */
    E16_ENGINE_COST_ESTIMATE = 1u << 4  /* voice_cost / shared_cost are estimates, not measured on the unit yet */
};

typedef struct e16_engine
{
    uint32_t api;                     /* = E16_ENGINE_API the engine was built for */
    uint32_t struct_size;             /* = sizeof(e16_engine) when built; the host reads only what it knows */

    /* identity (shown on the instrument's ABOUT entry; CAPS not required) */
    const char* id;                   /* reverse DNS, stable: "org.ember16.plaits". Projects store it. */
    const char* name;                 /* CAPS short display name: "PLAITS" */
    const char* version;              /* "1.2.0" */
    const char* author;               /* who made the port: "EMBER16" */
    const char* licence;              /* SPDX: "MIT" */
    const char* credit;               /* the original author(s): "Plaits by Emilie Gillet (Mutable Instruments)" */
    const char* url;                  /* source, may be NULL */

    /* parameters, pages and models */
    const e16_param* params;
    uint32_t param_count;             /* <= E16_MAX_PARAMS; the array order is append only (see the parameters note) */
    const char* const* page_names;    /* CAPS, <= 12 chars; page_count of them */
    uint32_t page_count;
    const e16_model* models;          /* optional (NULL / 0) */
    uint32_t model_count;

    /* voices */
    uint32_t flags;                   /* e16_engine_flags */
    uint32_t max_voices;              /* the engine's own cap (the host may make fewer: budget) */
    uint32_t voice_state_size;        /* bytes per voice slot (host allocates, zeroed, aligned to state_align) */
    uint32_t engine_state_size;       /* bytes for the engine-wide state (params, tables, shared FX buffers) */
    uint32_t state_align;             /* 16 or more; power of two */
    uint32_t max_tail_ms;             /* after release the host kills a voice that still sounds after this (0 = 10 s) */
    float native_rate;                /* 0 = runs at the host rate; else e.g. 48000: the host resamples (lib/dsp) */

    /* cost (A9 us per 64-frame 44.1 kHz block, the resampler excluded): the voice limit comes from these */
    e16_cost voice_cost;              /* one sounding voice (worst model when models don't say) */
    e16_cost shared_cost;             /* block_begin + shared_render, paid once per instrument while it sounds */

    /* ---- calls. Required: init, voice_init, set_param, voice_start, voice_release, voice_kill, voice_render ---- */

    /* UI thread. The engine memory is zeroed; build what you need inside it. 0 = ok, else the instrument is refused. */
    int (*init)(void* engine, const e16_host* host);
    /* UI thread, optional: before the host frees the memory */
    void (*destroy)(void* engine);
    /* UI thread: once per voice slot after init (the slot memory is zeroed) */
    void (*voice_init)(void* engine, void* voice);

    /* audio thread, before the voice pass: a parameter's effective value (in its own unit, clamped to min..max;
     * STEPPED values are whole numbers). Store it in the engine state; voices read it there. */
    void (*set_param)(void* engine, uint32_t id, float value);
    /* audio thread, optional: once per piece after set_param, before the voice starts (transport, generators) */
    void (*block_begin)(void* engine, const e16_block* blk);

    /* audio thread: start a note on this voice slot (after voice_kill when it was sounding, unless LEGATO) */
    void (*voice_start)(void* engine, void* voice, const e16_note* note);
    /* audio thread: the key was let go; the voice fades / rings out by itself (render returns 0 when silent) */
    void (*voice_release)(void* engine, void* voice);
    /* audio thread: stop now, silently (the host has already faded the output); the next start begins clean */
    void (*voice_kill)(void* engine, void* voice);
    /* VOICE PASS, any core, concurrent across voices. Write `frames` samples to L and R. Return 1 while it sounds,
     * 0 once it is silent after release (the host then frees the slot). Must return 1 while ctl->gate is 1. */
    int (*voice_render)(const void* engine, void* voice, const e16_voice_ctl* ctl, float* L, float* R, uint32_t frames);

    /* audio thread, optional: engine-wide FX on the summed voices, in place. Return 1 while it still sounds with no
     * voice playing (a reverb / resonator tail): the host keeps calling it (with silent input) until it returns 0. */
    int (*shared_render)(void* engine, float* L, float* R, uint32_t frames);

    /* UI thread, optional: non-parameter state (a user wavetable, a generator's pattern) as key / value text pairs.
     * NOTE: SAVE runs while the audio thread keeps rendering: read only what a torn read cannot break (or keep a copy
     * that block_begin publishes); never block. load_kv runs while the instrument is not rendering.
     * Keys [a-z0-9_.], values printable UTF-8 without newlines, each <= 4096 bytes. Parameters are saved by the host. */
    void (*save_kv)(const void* engine, void (*put)(void* ctx, const char* key, const char* value), void* ctx);
    /* UI thread, optional: one saved pair; unknown keys are ignored (an older engine reading a newer save) */
    void (*load_kv)(void* engine, const char* key, const char* value);

    /* ---- optional, appended after API 1's first release: read only when struct_size covers them ---------------- */
    /* The one-time "use the onboard instrument" switch (docs/INSTRUMENTS_DESIGN.md 2.2 gate 6): the CLAP plug-in ids
     * whose saved state (clap.state bytes) this engine can take over, NULL-terminated, and the conversion. UI thread.
     * put() receives "p.<param key>" / "e.<engine key>" pairs, as sp16xEngineState stores them. 1 = converted. */
    const char* const* convert_from;
    int (*convert_state)(const char* clap_id, const void* state, uint32_t bytes,
                         void (*put)(void* ctx, const char* key, const char* value), void* ctx);
    /* GLOBAL KEY (see e16_key): audio thread, before block_begin, when the key in force changes. NULL = the engine's
     * generator keeps its own key (the host shows that the track's own notes do not follow). */
    void (*set_key)(void* engine, const e16_key* key);

    /* ---- optional, appended (dreams-screen, 2026-12-21; AFTER global-key-gen's set_key, so both branches agree on
     * every offset): read only when struct_size covers them ----------------- */
    /* LONG LISTS (a stepped parameter with many values, e.g. 312 Biomes, 665 Tones): full value names and groups, so
     * the host can open a grouped list (each group's name a header, then its values) instead of a long knob. Pure: no engine state, any thread.
     * value_text: the value's full name into out (UTF-8, < size), 1 = written (0: value_names / the number).
     * list_groups: how many groups the parameter's list has (0 = not a long list).
     * group_name: group g's name. group_values: group g's values in display order into values[max]; returns the count. */
    int (*value_text)(uint32_t param_id, int value, char* out, uint32_t size);
    int (*list_groups)(uint32_t param_id);
    const char* (*group_name)(uint32_t param_id, int group);
    int (*group_values)(uint32_t param_id, int group, int* values, int max);
    /* ACTIVE OR NOT: 0 = the parameter does nothing with the engine's current settings (e.g. ROOM with the engine's FX
     * off): the host shows it inactive. Any thread (keep it to atomics). NULL = always on. */
    int (*param_active)(const void* engine, uint32_t param_id);
    /* THE ENGINE'S OWN SCREEN (optional): the org.sixteen.screen/2 calls with the engine memory in place of the plug-in
     * (the bridge offers it as the CLAP's screen; juce/app/plugin/Screen.h drives it). UI thread only, never the audio
     * threads: it must read the audio side through a snapshot (no lock, no wait) and change parameters through
     * e16_host.ui_set_param. open / close may allocate / free (UI memory): a closed screen should cost nothing. */
    const struct e16_screen* screen;
    /* PARTS (optional, appended: padoct): an engine whose channels are separate voices (DREAMS' six windows): how many
     * there are (channel c plays part c % part_count; 0 = no parts). The host keeps some of its settings per part (the
     * SCALE pads' OCTAVE). part_name: part 0..part_count-1's short CAPS name now ("BASS") into out, 1 = written (NULL or
     * 0: the host says "VOICE n"). UI thread, any time after init: read only atomics. */
    uint32_t part_count;
    int (*part_name)(const void* engine, int part, char* out, uint32_t size);
    /* ---- optional, appended (stop-grain, 2026-12-22, after part_name) ---- */
    /* ALL SOUND OFF (STOP pressed while stopped): audio thread, after voice_kill of every voice: clear the shared part's
     * tails (effects, delay lines, reverb) so nothing rings on or comes back at the next note. Settings stay. Keep it to
     * about a block's work: a big buffer is better marked empty (a write count) than cleared. NULL = nothing to clear
     * (PLAITS: no shared tail). */
    void (*reset_fx)(void* engine);
    /* ---- optional, appended (elements, 2026-12-24) ---- */
    /* PRESETS (a parameter with E16_PARAM_PRESET): the values of preset `value`, by position in params[]: values[i] and
     * set[i] = 1 for each one it sets. Returns 1 when there is such a preset. Pure: no engine state, any thread, no waiting. */
    int (*preset_values)(int value, float* values, uint8_t* set, uint32_t count);
    /* A SAMPLE FROM THE PROJECT: sample_source = the track (1..16) whose sound the engine wants now, 0 = none (UI thread; read
     * only atomics). set_sample (UI thread, while the audio may run: publish it yourself): that track's sound from its START
     * on, mono, at most sample_max_ms long; frames 0 = none / not there. Called when the track or its sound changes. */
    int (*sample_source)(const void* engine);
    void (*set_sample)(void* engine, const float* mono, uint32_t frames, float rate);
    uint32_t sample_max_ms;
    /* ---- optional, appended (strip-squeeze, 2026-12-24) ---- */
    /* THE TOUCH STRIP AS A HAND ON THE INSTRUMENT (a talking drum's squeeze). strip_param: the position in params[] of the
     * parameter the strip works now and, in *top, its value at the strip's top (the bottom is its min); -1 = the strip is not
     * for this sound. UI thread: read only atomics. set_strip: audio thread, before the voice starts of a piece, when the finger
     * moved: 0..1, or -1 = let go. The engine decides how it meets the parameter's own value (a lock, a knob, pressure). */
    int (*strip_param)(const void* engine, float* top);
    void (*set_strip)(void* engine, float pos);
    /* ---- optional, appended (modelsounds, 2026-12-24) ---- */
    /* THE READY-MADE SOUNDS OF A MODEL (`model` = the value of the E16_PARAM_MODEL parameter): sound `index` by position in params[],
     * values[i] and set[i] = 1 for each one it sets, never the model itself. Returns 1 when there is one. Index 0 is the model's START:
     * what INIT gives, and what the host sets when the player picks the model while the knobs still stand at a ready-made sound of the model
     * before (a sound the player shaped is kept). values / set NULL = the name only (CAPS, static). Pure, as preset_values. */
    int (*model_sound)(int model, int index, const char** name, float* values, uint8_t* set, uint32_t count);
} e16_engine;
#define E16_HAS_MODEL_SOUNDS(d) ((d)->struct_size >= (uint32_t) (__builtin_offsetof(e16_engine, model_sound) + sizeof(void*)) && (d)->model_sound != 0)
#define E16_HAS_STRIP(d) ((d)->struct_size >= (uint32_t) (__builtin_offsetof(e16_engine, set_strip) + sizeof(void*)) && (d)->strip_param != 0 && (d)->set_strip != 0)
#define E16_HAS_PRESETS(d) ((d)->struct_size >= (uint32_t) (__builtin_offsetof(e16_engine, preset_values) + sizeof(void*)) && (d)->preset_values != 0)
#define E16_HAS_SAMPLE(d) ((d)->struct_size >= (uint32_t) (__builtin_offsetof(e16_engine, sample_max_ms) + sizeof(uint32_t)) && (d)->sample_source != 0 && (d)->set_sample != 0)
#define E16_HAS_PARTS(d) ((d)->struct_size >= (uint32_t) (__builtin_offsetof(e16_engine, part_name) + sizeof(void*)) && (d)->part_count > 0)
/* does this description carry set_key (an engine built before it has a smaller struct_size) */
#define E16_HAS_RESET_FX(d) ((d)->struct_size >= (uint32_t) (__builtin_offsetof(e16_engine, reset_fx) + sizeof(void*)) && (d)->reset_fx != 0)
#define E16_HAS_SET_KEY(d) ((d)->struct_size >= (uint32_t) (__builtin_offsetof(e16_engine, set_key) + sizeof(void*)) && (d)->set_key != 0)


typedef struct e16_rect { int16_t x, y; uint16_t width, height; } e16_rect;
/* what the host tells an open screen before a render (appended with host_state; docs/ENGINES.md 5c) */
typedef struct e16_screen_state
{
    uint32_t struct_size;             /* sizeof(e16_screen_state) on the host side */
    int32_t level;                    /* how much may move now, from the app's audio load: 0 FULL, 1 STILL (only the main
                                       * figure), 2 POSES, 3 LIGHTS, 4 PAUSED (draw only what the user changed) */
    int32_t step;                     /* the sequencer step held down (0..), -1 = none */
    int32_t turning;                  /* 1 = a parameter is being turned by hand (knob, MIDI, Push) */
    const float* values;              /* a held step: [value_count] the values THAT STEP plays, by position in
                                       * e16_engine.params (its locks, else the sound's); NULL = none held. Valid in the call. */
    uint32_t value_count;
} e16_screen_state;
typedef struct e16_caption
{
    char text[40];                    /* UTF-8, short: about 24 characters */
    int32_t place;                    /* 0 = bottom left, 1 = bottom right */
    int32_t lit;                      /* 1 = highlighted (it has just changed) */
    int32_t list_param;               /* a tap on it opens this parameter's long list (its id), -1 = just text */
} e16_caption;
typedef struct e16_screen
{
    uint32_t struct_size;             /* sizeof(e16_screen) when built */
    int (*preferred_size)(void* engine, uint16_t* width, uint16_t* height);         /* may be NULL: 780 x 285 */
    void (*open)(void* engine, uint16_t width, uint16_t height);
    void (*close)(void* engine);
    /* the canvas' pixels 0xAARRGGBB (stride in pixels; kept by the host between calls); force_full: paint everything
     * and report one rectangle; else the changed rectangles into dirty[max_dirty]. Returns their count (0 = none). */
    uint32_t (*render)(void* engine, uint32_t* pixels, uint16_t width, uint16_t height, uint16_t stride, uint32_t now_ms,
                       int force_full, e16_rect* dirty, uint32_t max_dirty);
    int (*touch)(void* engine, int32_t phase, int32_t x, int32_t y);                  /* 0 down, 1 move, 2 up; 1 = consumed */
    int (*selector_turn)(void* engine, int32_t delta);
    int (*selector_push)(void* engine);
    /* the host shows engine page `page` (0 .. page_count - 1; page_count = its own VOICE page) on its knobs */
    void (*page_shown)(void* engine, uint32_t page);
    /* ---- appended (plaits-screen): read only when struct_size covers them ---- */
    /* LOW-RESOLUTION CANVAS: n > 1 = every canvas pixel is shown as n x n screen pixels, nearest neighbour (preferred_size
     * x n must fit 780 x 285: 260 x 95 at 3 fills it). The pixels, the dirty rectangles and touch are in CANVAS pixels.
     * On the GPU the small picture is the texture, so a frame uploads little; every reported rectangle is repainted by
     * itself (report up to 16, tight ones: the repainted AREA is what costs audio headroom). 0 / 1 = as before. */
    uint32_t pixel_scale;
    /* before a render when something of it changed (UI thread). A screen with it is also redrawn at the level's rate:
     * 30 / 15 / 10 / 8 / 2 frames a second at most, and only after request_redraw or an input. May be NULL. */
    void (*host_state)(void* engine, const e16_screen_state* state);
    /* CAPTIONS (low-resolution canvas only; appended, plaits-wide): short texts the HOST writes over the picture at full
     * resolution in the app's own font, so an engine draws no letters of its own. Asked after every render; fills
     * out[max], returns the count. The host repaints a caption's box only when it changed. May be NULL. */
    int (*captions)(void* engine, e16_caption* out, int32_t max);
} e16_screen;

/* the one exported symbol: return the description when host_api is one this engine supports, else NULL */
typedef const e16_engine* (*e16_get_engine_fn)(uint32_t host_api);

/* ---- helpers both sides use: knob position (0..1) <-> value -------------------------------------------------------- */
static inline float e16_clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline float e16_to_norm(const e16_param* p, float v)
{
    float n;
    if (p->max <= p->min) return 0.0f;
    v = e16_clampf(v, p->min, p->max);
    if (p->curve == E16_CURVE_EXP && p->min > 0.0f) n = __builtin_logf(v / p->min) / __builtin_logf(p->max / p->min);
    else
    {
        n = (v - p->min) / (p->max - p->min);
        if (p->curve == E16_CURVE_SQUARED) n = __builtin_sqrtf(n);
    }
    return e16_clampf(n, 0.0f, 1.0f);
}
static inline float e16_from_norm(const e16_param* p, float n)
{
    float v;
    n = e16_clampf(n, 0.0f, 1.0f);
    if (p->curve == E16_CURVE_EXP && p->min > 0.0f) v = p->min * __builtin_expf(n * __builtin_logf(p->max / p->min));
    else v = p->min + (p->curve == E16_CURVE_SQUARED ? n * n : n) * (p->max - p->min);
    if (p->flags & E16_PARAM_STEPPED) v = (float) (int) (v + (v >= 0.0f ? 0.5f : -0.5f));
    return e16_clampf(v, p->min, p->max);
}

#ifdef __cplusplus
}
#endif
#endif /* E16_ENGINE_H */
