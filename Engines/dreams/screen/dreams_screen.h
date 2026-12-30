/* SPDX-License-Identifier: GPL-3.0-only
 * DREAMS screen: Mutable Dreams' six-window scene (the CLAP port's md_windows.inc + md_scene.c) for the DREAMS engine.
 * UI thread only. It reads the instrument through DScreenHost (a snapshot the audio thread publishes, the Biome
 * catalogue, the generated pages) and acts through it (a parameter set as a knob would, a page suggested): it never
 * touches the audio state. Memory: allocated by dscreen_create (the screen opens), freed by dscreen_destroy (closes). */
#pragma once
#include <stdint.h>

struct DView
{
    int biome, bpm, playing, freeze, fill, fxInternal;
    int valid;                                          /* 0: nothing published yet (draw nothing) */
    uint32_t ms;                                        /* the audio clock (frames / 44.1): the screen's time, as the CLAP's */
    int model[6], mute[6], tone[6];                     /* tone: the part's Tone id, -1 the Biome's own voice */
    int harm[6], shape[6];                              /* 0..127 (the plate's strike, as the CLAP's) */
    uint32_t events[6];                                 /* notes started per part (a counter) */
    float peak[6];                                      /* each part's level now */
    float prm[64];                                      /* the engine's parameter values (the strip's knobs) */
};
struct DScreenHost
{
    void* ctx;
    void (*view) (void* ctx, DView* v);
    void (*set_param) (void* ctx, uint32_t id, float value);   /* as a knob turn (the host keeps it, saves it) */
    void (*suggest_page) (void* ctx, uint32_t page);
    void (*request_redraw) (void* ctx);
    /* the Biome catalogue (the CLAP's families, its wheel order) */
    int (*family_count) (void* ctx);
    const char* (*family_name) (void* ctx, int f);
    int (*family_size) (void* ctx, int f);
    int (*family_biome) (void* ctx, int f, int pos);
    int (*family_of) (void* ctx, int biome);
    int (*pos_in) (void* ctx, int biome);
    const char* (*biome_name) (void* ctx, int id);
    int (*biome_info) (void* ctx, int id, int* bpm, uint32_t* seed, int models[6]);
    const char* (*tone_name) (void* ctx, int tone);
    const char* (*model_short) (void* ctx, int model);
    const char* (*model_name) (void* ctx, int model);
    /* the strip: the generated page's six knobs (label, position 0..1, the part it belongs to or -1); 0 = no knob */
    int (*page_count) (void* ctx);
    int (*page_knob) (void* ctx, int page, int k, char* label, int n, float* norm, int* part);
    uint32_t biome_param;                               /* the BIOME parameter's id */
    int (*play_part) (void* ctx, int part);             /* the part the pads play: 0..5 = pick, -2 = ask; returns it */
};
struct DScreen;
struct DRect { int16_t x, y; uint16_t w, h; };
DScreen* dscreen_create (const DScreenHost* host);
void dscreen_destroy (DScreen* s);
void dscreen_page (DScreen* s, int page);               /* the generated page the host shows */
uint32_t dscreen_render (DScreen* s, uint32_t* px, int w, int h, int stride, uint32_t now_ms, bool force, DRect* dirty, uint32_t max_dirty);
bool dscreen_touch (DScreen* s, int phase, int x, int y, uint32_t now_ms);   /* phase 0 down, 1 move, 2 up */
bool dscreen_turn (DScreen* s, int delta, uint32_t now_ms);
bool dscreen_push (DScreen* s, uint32_t now_ms);
