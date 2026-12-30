/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* TRACK SETTING page (header grid icon; stock LS_L_200 with tile layout LS_L_201_5,
 * private/ref/stock_pages/icon_tracksetting.png): per tile VELOCITY on/off, CHOKE group, pad COLOR #01..#16;
 * dock VELOCITY CHOKE COLOR for the selected track. The dock cells come from a per-page list (knob[], nknobs) so our
 * 1.63 extras (AT MODE, AT DEST / DEPTH) can be added as cells 4..6 later. */
#ifndef TRACKSETTING_H
#define TRACKSETTING_H
#include "home.h"

typedef struct {
    home_model_t *home;               /* header, tiles (colour, name), selected track, master meter */
    int velocity[16];                 /* AmpEnvelopeData bVelocityEffective */
    int choke[16];                    /* chokeGroup: -1 none ("--"), 0.. group 1.. */
    int colour[16];                   /* colourIndex 0..15 (#01..#16) */
    knob_view_t knob[6];              /* the dock, filled by tracksetting_update_dock (cells 4..6 free) */
    int swap_from, swap_to;           /* [tidy4] track SWAP (stock LS_L_660): -1 = not swapping */
} tracksetting_model_t;

void tracksetting_model_default(tracksetting_model_t *m, home_model_t *home);
void tracksetting_update_dock(tracksetting_model_t *m);
void tracksetting_walk(tracksetting_model_t *m, emit_fn emit, void *ectx);
int tracksetting_tile_at(int x, int y);           /* touch -> track 0..15, -1 */
#define TS_CHOKE_MAX 8                             /* skin: p1201..p1208 = groups 1..8, p1209_chokeno9 = "--" (none) */
#endif
