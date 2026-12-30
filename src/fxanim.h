/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [fxanim] TRACK MENU FX row icons + their animation (our 1.63 line's "animated FX icons", gfxd_fxanim_v1.c, ported
 * to the shared draw ops): every FX row (FX1 / FX2 / FX3) shows a 22x22 icon left of its "FXn : NAME" text, the tall
 * tiles a 57x57 one: our icon (fxicons.h: drawn for both sizes), or for an effect without one there its code-drawn
 * icon (fx::Def::icon), sampled. While the slot animates, the icon is redrawn per frame from the effect's CURRENT
 * settings and live state into a per-slot 22x22 picture (CPU), shown as one OP_IMAGE: the CPU canvas / JUCE and the
 * GPU (gles_dynamic through the dirty hook) draw the same pixels. The LFO tile can show the live LFO output as a
 * scrolling trace (OP_FILLs). The driver (juce/app/FxAnim.h) decides when (playing, load < 70 %, <= 20 fps, the
 * UTILITY setting) and fills fxa_state_t; this file only draws. UI thread. */
#ifndef FXANIM_H
#define FXANIM_H
#include "sp16.h"

#define FXA_S 22                       /* icon size (px) */
#define FXA_LFO_N 76                   /* LFO trace columns (the thumbnail's 684..760) */

enum fxa_kind {
    FXA_NONE = 0, FXA_STILL,           /* no animation (NONE, unknown types) */
    FXA_DELAY, FXA_TAPE, FXA_REVERB, FXA_MOD, FXA_RINGMOD, FXA_TREMOLO, FXA_AUTOPAN, FXA_AUTOWAH,
    FXA_DIST, FXA_LOFI, FXA_CURVE, FXA_COMP, FXA_LIMIT, FXA_DUCK, FXA_TRANSIENT,
    FXA_KINDS
};

/* one slot's animation inputs (kind-specific, see fxanim.c's table) */
typedef struct {
    int kind;
    float t;                           /* animation clock, s */
    float ph;                          /* a cycle phase 0..1 (LFO effects, live or advanced by the driver) */
    float live;                        /* live amount (GR, level, LFO gain / pan, duck, flash) */
    float a[6];                        /* normalised settings */
    float curve[FXA_S];                /* FXA_CURVE: response per column in dB (+-18 shown, 0 dB mid) */
} fxa_state_t;

typedef int (*fxa_iconfn)(float x, float y);   /* = fx::IconFn: 57x57 code-drawn icon, 0 empty / 1 front / 2 middle / 3 back */

/* the still 22 px picture of an icon: one of fxicons.h's 57 px pictures -> its 22 px drawing; another 57x57 picture
 * downscaled (box 4x4 supersampled), a code-drawn icon sampled; cached per source (pointer); NULL source -> NULL (kind
 * FXA_TAPE: TAPE ECHO's icon, no source needed). */
const image_t *fxanim_rest(const image_t *pic57, fxa_iconfn fn, int kind);
const image_t *fxanim_rest57(const image_t *pic57, fxa_iconfn fn, int kind);   /* [fxtiles] a slot's 57 px still */
const image_t *fxanim_prepare_big(int s, const image_t *rest57, const fxa_state_t *st);   /* [fxtiles] frames at 57 px */
/* redraw slot s's (0..2) picture for this state over the still picture `rest`; calls the dirty hook; returns it */
const image_t *fxanim_raster(int s, const image_t *rest, const fxa_state_t *st);
/* the app's way: the driver (UI tick) prepares slot s's next frame and gets the slot picture to put in the model; the
 * walker calls fxanim_flush on it, which rasterises a prepared frame there (inside paint: the dirty hook then reaches
 * the GPU atlas too) and returns it */
const image_t *fxanim_prepare(int s, const image_t *rest, const fxa_state_t *st);
const image_t *fxanim_flush(const image_t *pic);
/* called with a picture after its pixels changed in place (JUCE cache / GPU atlas re-read it) */
void fxanim_set_dirty_hook(void (*fn)(void *ctx, const image_t *im), void *ctx);
/* [fxpageanim] a picture of someone else's changed in place (the FX page's REVERB room): the same hook */
void fxanim_dirty(const image_t *im);
/* the 57 px icon of a Track Menu FX table index (0 NONE .. 16 DUCKER) */
const image_t *fxanim_stock_pic(int index);

/* the LFO tile trace: v[0..FXA_LFO_N-1] = -1..1 (oldest left), drawn over the thumbnail box in colour c */
void fxanim_lfo_trace(const float *v, uint32_t colour, emit_fn emit, void *ectx);

extern unsigned fxanim_rasters;        /* pictures redrawn (log / tests) */
#endif
