/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [chop] UTILITY > SYSTEM > APPS > CHOP main page (juce/app/apps/ChopApp.h owns the state and the input). Built from stock's
 * SET SLICE look (songpages.c, LS_L_501; private/ref/stock_pages/song_setslice.png): left buttons, the L / R lanes
 * (TWO TONE, src/wavelook.c) with slice lines, numbered flags and the green selected slice, pad flags under the slices
 * on the current pad page, the overview with the zoom window, and the dock with six text-labelled knobs. Ours on top:
 * a top row OPEN / PROCESS / EXPORT, a file box (name + format / length / status), mark / processing flags, up to 999
 * slices. [chopslicer] view, zoom, POSITION, playhead and pad window as SET SLICE. Plain C; drawn as ops (tools/render_chop.c renders it). */
#ifndef CHOP_H
#define CHOP_H
#include "home.h"
#include "wavelook.h"

#define CHV_X 162
#define CHV_W 580
#define CH_MAXL 580                    /* boundary lines drawn in the detail view */

typedef struct {
    home_model_t *home;
    const char *name;                  /* file name */
    const char *info;                  /* second line: "6:00.0  WAV 24-bit 44.1 kHz  STEREO" or a status */
    int info_warn;                     /* info in red (a warning) */
    int stereo;
    int have;                          /* a file is open (else the empty frame) */
    wl_col_t det[2][CHV_W];            /* detail columns (L, R; mono: det[0] only) */
    wl_col_t ov[CHV_W];                /* overview columns */
    int nlines;                        /* slice starts in the detail view (no line at the file end) */
    int line_x[CH_MAXL], line_k[CH_MAXL];   /* their screen x and slice index (boundary k = start of slice k) */
    int nslices, sel, window;          /* slices, selected slice, pad window (pads 1..16 = slices window .. window + 15) */
    const unsigned char *marked;       /* per slice: marked for export / process (may be NULL) */
    const unsigned char *processed;    /* per slice: has processing (may be NULL) */
    int sel_x0, sel_x1;                /* selected slice in the detail view (clipped), x1 <= x0 = none */
    int drag;                          /* the boundary (slice index) held, -1 none */
    /* [chopslicer] SET SLICE's overlays (songpages.c setslice_walk, docs/SET_SLICE.md): every slice start c094 (detail
     * 110..308, overview 330..378), the selected slice veil c153 (overview too), the pad window bar c082 (detail rows
     * 307..308, overview row 379), POSITION black 4 px + c094 2 px, the playhead black 4 px + white 2 px on top, the
     * overview frame = the zoom window box with the small arrows hugging it */
    unsigned char ov_mark[CHV_W];      /* overview columns with a slice start */
    int ov_sel_x0, ov_sel_x1;          /* overview: selected slice */
    int ov_box_x0, ov_box_x1;          /* overview frame columns (zoom 0: 160 .. 743) */
    int win_x0, win_x1;                /* the pad window bar in the detail view (clipped), x1 <= x0 = none */
    int ov_win_x0, ov_win_x1;          /* the pad window bar in the overview */
    int ov_pad_n, ov_pad_x[16];        /* overview pad markers (p4071) */
    int cursor_x, ov_cursor_x;         /* POSITION, -1 none */
    int play_x, ov_play_x;             /* -1 none */
    int can_add, can_delete;
    int left_on[4];                    /* left button 3 / 4 lit (AUTO SLICE / MARK state) */
    const char *left_text[4];          /* label texts for buttons without a stock picture */
    knob_view_t knob[6];
    const char *knob_label[6];
} chop_model_t;

void chop_walk(chop_model_t *m, emit_fn emit, void *ectx);
/* 1..4 left buttons, 5 OPEN, 6 PROCESS, 7 EXPORT, 8 back icon, 9 file box, 10 detail, 11 overview, 0 none */
int chop_hit(int x, int y);
int chop_line_at(const chop_model_t *m, int x, int y);   /* slice index of the boundary under the finger, -1 */
void chop_hit_rect(int code, int *x, int *y, int *w, int *h);
#endif
