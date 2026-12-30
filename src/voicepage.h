/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [voice] TRACK MENU > PLAYBACK / AMP ENVELOPE / LFO pages: the shared TRACK MENU frame (src/trackmenu.c,
 * trackmenu_walk_frame) with the chosen block focused and that block's parameters in the bottom dock (L_120,
 * trackmenu_walk_dock), like stock 1.60 (private/ref/stock_pages/tm_playback*.png, tm_ampenv.png, tm_lfo.png).
 * [merge] the former own L_300 walk (voicepage_walk_upper, 20 % veil) was dropped: the shared frame matched the stock
 * screens better (block 92.8 / 93.9 / 92.8 % vs 65.4 / 66.4 / 65.4 %). */
#ifndef VOICEPAGE_H
#define VOICEPAGE_H
#include "sp16.h"
#include "home.h"
#include "trackmenu.h"

enum { VP_PLAYBACK = 0, VP_AMP = 1, VP_LFO = 2 };

typedef struct {
    home_model_t *home;           /* header, status bar, the selected track and its tile view (name, badges, colour) */
    trackmenu_model_t *tm;        /* the shared TRACK MENU block (thumbnails, FX slots, BYPASS); NULL = black */
    int focus;                    /* VP_PLAYBACK / VP_AMP / VP_LFO: focused block, dock content */
    const char *dock_head;        /* dock header picture, e.g. "p0518_headplayback" */
    knob_view_t knob[6];          /* the dock: label picture, value text, gauge */
} voicepage_model_t;

void voicepage_walk(voicepage_model_t *m, emit_fn emit, void *ectx);
#endif
