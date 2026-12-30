/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [fxicons3] EMBER16's 44 effect icons (NONE, every effect we ship, the six AIRWINDOWS ones too, the 13 MIDI FX): one source for every
 * page. Drawn in tools/fx_icons_draw.js, kept as tone maps in fxicon_data.h (tools/fx_icons_gen.py), coloured here in
 * three tones (front / middle / back) for the set in use (dark, DAY) and for the current tile (lit). The own-asset
 * pictures p51xx / p61xx_fxiconN are written from the same maps (tools/assets_build.py). UI thread only. */
#ifndef FXICONS_H
#define FXICONS_H
#include "sp16.h"
int fxicon_find(const char *tree);       /* tree name ("Chorus", "Off", a loaded effect's id) -> icon, -1 = none */
int fxicon_mfx(int uid);                 /* a MIDI effect (mfx::Def::uid 1..13) -> icon, -1 = none */
int fxicon_tm(int tm_index);             /* Track Menu FX table index (0 NONE .. 16 DUCKER) -> icon, -1 = none */
/* the picture at size 57, 22 (Track Menu rows) or 16 (PLUGIN rows); lit = the current tile's blue. Made on first use and
 * kept (a theme switch recolours it in place); NULL for another size / no such icon */
const image_t *fxicon_picture(int icon, int size, int lit);
int fxicon_of(const image_t *im);        /* the icon of a picture fxicon_picture returned, -1 = not ours */
const image_t *fxicon_fresh(const image_t *im);   /* one of ours recoloured if the set changed since; others as they are */
uint32_t fxicon_tone(int tone, int lit); /* 0xRRGGBB of tone 1 front, 2 middle, 3 back (code-drawn icons: sets we do not ship) */
const float *fxicon_fit(int icon);       /* {scale, x, y}: drawing units of fx_icons_draw.js -> the 57 px tile */
#endif
