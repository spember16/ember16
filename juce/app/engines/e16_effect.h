/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026 the EMBER16 authors
 *
 * e16_effect.h: the EMBER16 loadable EFFECT interface, version 1 (docs/AIRWINDOWS.md section 5). The effect-side
 * sibling of e16_engine.h: plain C99, no dependencies, MIT so that an effect built on it keeps its own licence.
 *
 * An EFFECT SET is a shared library `Engines/<name>/<name>.e16fx` holding one or more stereo insert effects. (The
 * instrument loader looks for <name>.e16 only, so an older EMBER16 ignores the folder.) EMBER16 runs each effect as a
 * track insert (FX1..FX3), on the SEND bus or on the MASTER bus, exactly like its own effects: the picker, the pages,
 * step locks, LFO / ENV / MOD matrix / aftertouch, motion recording, Push 2, bypass and type cross-fades are the host's.
 *
 * ---- Life cycle (who calls what, on which thread) -------------------------------------------------------------------
 *   load (UI thread)     e16_get_effect_set(E16_EFFECT_API): the one exported symbol; a static description or NULL
 *   per instance (UI)    the host allocates state_size bytes (aligned to state_align), zeroed, touched and locked in RAM
 *                        init(state, sample_rate, max_frames)   once; build tables inside the state; no malloc
 *   audio thread         set_param(state, index, value)         every parameter before the first block, then on change:
 *                                                               the knob, step lock and modulation combined and clamped
 *                        process(state, L, R, frames)           in place, 1..max_frames frames, any length each call
 *                        reset(state)                           forget the sound (tails, histories); keep the parameters
 *   Instances are independent and may run at the same time on different cores: no mutable globals.
 *
 * ---- Real-time rules -------------------------------------------------------------------------------------------------
 *   set_param / process / reset: no allocation, locks, system calls or I/O, and a bounded time (reset must not clear a
 *   megabyte: mark the buffer empty instead). The host has flush-to-zero on (lib/dsp/e16_denormal.h).
 *   - Neutral defaults: a freshly picked effect at its defaults passes the sound unchanged, bit for bit. (RINGS is the one
 *     exception: it is picked to hear a chord; its MIX starts part of the way up with the dry sound at full level.)
 *   - No clicks: a changed parameter glides or cross-fades inside the effect (step locks and LFOs jump).
 *   - Silence: `process` returns 1 while the effect may still sound without input, 0 once the tail is over. After a 0 the
 *     host writes zeros itself and does not call the effect again until the input is not silent.
 *
 * ---- What must never change once released -----------------------------------------------------------------------------
 *   the effect id and uid (projects, modulation routings), each parameter's INDEX (step-lock lanes, modulation routings),
 *   its key (saves) and its range (locks are stored normalised). Add parameters at the end. */
#ifndef E16_EFFECT_H
#define E16_EFFECT_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E16_EFFECT_API 1              /* bump only for an incompatible change; additions use struct_size */
#define E16_EFFECT_MAX_PARAMS 12      /* 0..5 = the six knobs (step-lockable on FX1 / FX2), 6..11 = with SHIFT held */
#define E16_EFFECT_MAX_FRAMES 256
#define E16_EFFECT_MAX_UID 32
#define E16_EFFECT_ENTRY_SYMBOL "e16_get_effect_set"

enum e16_fx_param_flags
{
    E16_FX_PARAM_NO_MOD = 1u << 0,    /* not an LFO / ENV / aftertouch destination (switches, buffer sizes) */
    E16_FX_PARAM_KNOB = 1u << 1       /* appended 2026-12-23: a value shown as a word (value_names, note names) that stays a knob
                                       * and keeps its step locks; without it such a parameter is a box with a list on the page */
};

typedef struct e16_fx_param
{
    const char* key;                  /* save key: [a-z0-9_], unique in the effect, stable */
    const char* name;                 /* CAPS, <= 12: the dock label */
    const char* short_name;           /* CAPS, <= 4: the MOD destination's short name */
    int32_t min, max, def;            /* whole numbers, as every EMBER16 effect parameter; the effect maps them */
    uint32_t flags;                   /* e16_fx_param_flags */
    const char* const* value_names;   /* max - min + 1 CAPS names (<= 8) for a switch, or NULL */
} e16_fx_param;

typedef struct e16_fx_cost
{
    float avg_us, worst_us;           /* microseconds per 64-frame block at 44.1 kHz on the SP-16's Cortex-A9 */
} e16_fx_cost;

enum e16_effect_flags
{
    E16_EFFECT_TAIL = 1u << 0,        /* sounds on after its input stops */
    E16_EFFECT_COST_ESTIMATE = 1u << 1 /* cost is an estimate, not measured on the unit yet */
};

/* ---- optional parts (appended 2026-12-23, rings-fx; read only when struct_size covers them) ------------------------ */
/* GLOBAL KEY, field for field e16_engine.h's e16_key: follow 0 = the effect's own notes; mode 0 = fit to the playing key's
 * scale, 1 = move by `shift`; root 0 = C .. 11 = B; minor 1 = natural minor. Never write it into a parameter. */
typedef struct e16_fx_key
{
    uint32_t struct_size;
    int32_t follow, mode, root, minor, written_root, written_minor, shift;
} e16_fx_key;

/* what the picture may show of the sound, read by the host after a block (only while the effect's page is on the screen) */
typedef struct e16_fx_monitor
{
    uint32_t hits;                    /* counts the input's hits */
    float hit_level;                  /* the last hit, 0..1 */
    float level;                      /* the sounding part's level now, 0..1 */
    uint32_t note_count;              /* 0..4 sounding notes ... */
    float note[4];                    /* ... as MIDI pitches */
    float held;                       /* 0..1: how much of the sound is being held (a FREEZE) */
} e16_fx_monitor;

typedef struct e16_fx_rect { int16_t x, y; uint16_t width, height; } e16_fx_rect;
typedef struct e16_fx_view
{
    uint32_t struct_size;
    int32_t level;                    /* how much may move, from the app's audio load: 0 all, 1 calmer, 2 little, 3 / 4 nothing by itself */
    const int32_t* values;            /* [param_count] what the page shows (a held step: that step's) */
    const e16_fx_monitor* sound;
} e16_fx_view;
/* the effect's own moving picture on its full page: a low-resolution canvas, every pixel shown pixel_scale x pixel_scale.
 * Pure drawing code: UI thread only, everything it keeps is in `mem` (state_size bytes, zeroed, given by the host while
 * the page is open), nothing of the audio side is touched. */
typedef struct e16_fx_screen
{
    uint32_t struct_size;
    uint16_t width, height;           /* canvas pixels; x pixel_scale at most 764 x 230 */
    uint32_t pixel_scale;
    uint32_t state_size;
    /* draw into pixels 0xffRRGGBB (kept between calls, stride = width). force_full: everything, one rectangle. Returns the
     * number of changed rectangles in dirty (0 = none). *next_ms = when to call again: 0 = only when something changes */
    uint32_t (*render)(void* mem, const e16_fx_view* view, uint32_t* pixels, uint32_t now_ms, int force_full,
                       e16_fx_rect* dirty, uint32_t max_dirty, uint32_t* next_ms);
} e16_fx_screen;

/* what a finger does on that picture: up to two round handles, each moving one parameter sideways and one up and down (or -1), drawn
 * and dragged by the page as on EMBER16's own pictures; and a tap beside them switches `tap` (a parameter with two values), -1 = nothing.
 * With a step held both write that step's locks, where the parameter takes them */
typedef struct e16_fx_handles
{
    uint32_t struct_size, count;      /* count 0..2 */
    struct { int16_t x, y; } at[2];   /* parameter indices */
    int16_t tap;
} e16_fx_handles;

typedef struct e16_effect
{
    uint32_t struct_size;             /* = sizeof(e16_effect) when built; the host reads only what it knows */
    uint32_t uid;                     /* 1..E16_EFFECT_MAX_UID, unique across ALL effect sets (table: docs/AIRWINDOWS.md) */
    const char* id;                   /* reverse DNS, stable: projects store it */
    const char* name;                 /* CAPS, <= 12 (a picker tile): what the effect does ("DE-ESSER") */
    const char* abbr;                 /* CAPS, <= 3: MOD short names ("DES1 INT") */
    const char* description;          /* CAPS, <= 34 characters: one line in the picker and on the effect's page */
    const char* origin;               /* the original's name, for credit ("DeBess"), or NULL */
    const e16_fx_param* params;
    uint32_t param_count;             /* 1..E16_EFFECT_MAX_PARAMS */
    uint32_t flags;                   /* e16_effect_flags */
    uint32_t state_size, state_align; /* bytes per instance; alignment 16 or more, a power of two */
    e16_fx_cost cost;

    int  (*init)(void* state, float sample_rate, uint32_t max_frames);              /* 0 = ok */
    void (*reset)(void* state);
    void (*set_param)(void* state, uint32_t index, int32_t value);
    int  (*process)(void* state, float* L, float* R, uint32_t frames);
    /* optional (NULL): */
    void (*set_tempo)(void* state, double bpm);                                     /* audio thread, before process */
    /* UI thread: the value as text (<= 8 characters fit the dock) into out[16]; 0 = use the plain number */
    int  (*format)(uint32_t index, int32_t value, char* out);
    /* UI thread: the 57 x 57 picker icon at (x, y): 0 empty, 1 front (light), 2 middle, 3 back
     * (an app before 2026-12-21 leaves 3 empty); ink inside 7.5..49.5 x 12..46. EMBER16 has pictures of its own for the
     * effects it ships (src/fxicons.h, by id): those win */
    int  (*icon)(float x, float y);
    /* ---- appended 2026-12-23 (rings-fx); all optional: use E16_FX_HAS ---- */
    void (*set_key)(void* state, const e16_fx_key* key);                            /* audio thread, before process, when it changed */
    void (*monitor)(const void* state, e16_fx_monitor* out);                        /* audio thread, after process */
    const e16_fx_screen* screen;
    const e16_fx_handles* handles;                                                  /* clouds-fx; needs `screen` */
} e16_effect;
#define E16_EFFECT_SIZE_1 ((uint32_t) __builtin_offsetof(e16_effect, set_key))      /* the size before the optional parts */
#define E16_FX_HAS(d, field) ((d)->struct_size >= (uint32_t) (__builtin_offsetof(e16_effect, field) + sizeof(void*)) && (d)->field != 0)

typedef struct e16_effect_set
{
    uint32_t api;                     /* = E16_EFFECT_API the set was built for */
    uint32_t struct_size;             /* = sizeof(e16_effect_set) when built */
    const char* id;                   /* reverse DNS of the set */
    const char* name;                 /* CAPS, <= 16: the picker's group title ("AIRWINDOWS") */
    const char* version;
    const char* author;               /* who made the port */
    const char* licence;              /* SPDX */
    const char* credit;               /* the original author(s) */
    const char* url;                  /* may be NULL */
    const e16_effect* const* effects; /* in picker order */
    uint32_t effect_count;            /* 1..20 (one picker page) */
} e16_effect_set;

typedef const e16_effect_set* (*e16_get_effect_set_fn)(uint32_t host_api);

#ifdef __cplusplus
}
#endif
#endif /* E16_EFFECT_H */
