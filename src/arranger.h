/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [song] ARRANGER page (header song icon; stock ArrangerView, layout LS_L_270_1 + header LS_L_110_1 + dock LS_L_120,
 * private/ref/stock_pages/icon_song.png): left buttons ARRANGEMENT (on/off indicator) / COPY / PASTE / DELETE, the
 * arrangement list (No. POSITION LENGTH SCENE PATTERN REPEAT BPM, 8 rows of 30 px from y 141, play mark on the playing
 * section, "--- END OF ARRANGEMENT ---" after the last), scrollbar, master meter; dock SCENE PATTERN REPEAT BPM |
 * HEADPHONES MASTER. Text styles (LS_TextList): text_025 (88,105,116) = values that cannot be edited (No., POSITION,
 * LENGTH), text_021 1nrm (206,211,222) / 2slc (66,125,165) / 3fcs (0,0,0) = SCENE PATTERN REPEAT BPM. */
#ifndef ARRANGER_H
#define ARRANGER_H
#include "home.h"

#define ARR_ROWS 8
#define ARR_Y0 141
#define ARR_ROW_H 30

typedef struct {
    int used;                         /* 0 = empty row */
    int end;                          /* the END OF ARRANGEMENT row */
    char no[8], pos[12], len[12], scene[8], pattern[8], repeat[8], bpm[12];
} arr_row_t;

typedef struct {
    home_model_t *home;
    int n;                            /* sections */
    int top;                          /* first shown index (0..n) */
    int cursor;                       /* 0..n (n = END row) */
    int playing;                      /* section playing in arrangement mode, -1 none */
    int arrangement_on;               /* ARRANGEMENT indicator (ProjectData bPlayArrangement) */
    int can_paste;                    /* COPY buffer holds a section (PASTE drawn active) */
    int locked;                       /* the arrangement plays: COPY / PASTE / DELETE and dock knobs 1-4 greyed (stock) */
    int pressed;                      /* left button held 1..4, 0 none (pressed look drawn by the shell) */
    arr_row_t row[ARR_ROWS];
    knob_view_t knob[6];
} arranger_model_t;

void arranger_walk(arranger_model_t *m, emit_fn emit, void *ectx);
int arranger_button_at(int x, int y);              /* 1 ARRANGEMENT, 2 COPY, 3 PASTE, 4 DELETE, 0 none */
int arranger_row_at(const arranger_model_t *m, int x, int y);   /* list row index (top + r), -1 none */
#endif
