/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [touch] TRACK MENU > PLAYBACK full page (stock 1.60 LS_L_500, WaveFormDetailWidget + WaveFormTotalWidget): the
 * detail waveform with the S / L / E handles, the whole-file overview with the region and the zoom window, the left
 * buttons SET SLICE / SET SCALE / REVERSE / GRID SNAP, the zoom guide; the dock is the PLAYBACK dock (trackmenu_walk_dock).
 * Geometry and colours from LS_L_500 / LS_ColorList (c081 grey-down, c082 region frame, c083 frame, c092 loop line,
 * c093 / c094 grid normal / GRID SNAP, c154 zero line) and the stock screens (docs/TOUCH_AUDIT.md B4).
 * The waveform columns (peak min/max per pixel) are computed by the page (C++) and handed in. */
#ifndef PBDETAIL_H
#define PBDETAIL_H
#include "sp16.h"
#include "home.h"
#include "wavelook.h"                 /* [wavelook] */
#include "playhead.h"                 /* [pbplay] */

#define PBD_X 162                 /* detail / overview waveform x */
#define PBD_W 580
#define PBD_LANE_Y0 110           /* L lane (mono: whole 110..309) */
#define PBD_LANE_Y1 211           /* R lane */
#define PBD_LANE_H 98
#define PBD_OV_Y 330              /* overview lane */
#define PBD_OV_H 50
#define PBD_MAX_GRID 64

typedef struct {
    home_model_t *home;           /* header + the selected track (colour, name) */
    int stereo;
    /* detail columns: per channel min/max in -1..1 (index 0 = L / mono, 1 = R); has[x] = 0: no audio there */
    float dmin[2][PBD_W], dmax[2][PBD_W];
    unsigned char dhas[PBD_W];
    float opk[PBD_W];             /* overview: peak 0..1 per column */
    float omax[PBD_W], omin[PBD_W];   /* [pbplay] ov_minmax = 1 (STOCK style): stock's overview columns: min / max of the
                                       */
    int ov_minmax;
    /* [wavelook] TWO TONE columns, drawn when wl is set (the app sets it in that style): detail per lane, overview */
    wl_emit_fn wl;
    wl_col_t tdet[2][PBD_W], tov[PBD_W];
    /* positions in px (screen x), -1 = off the shown range */
    int start_x, end_x, loop_x;   /* detail; end_x = the drawn region end (clamped to the file) */
    int ov_start_x, ov_end_x, ov_loop_x;
    int loop_on;
    int win_x0, win_x1;           /* overview: the zoom window (both 0 = not zoomed) */
    int ngrid, grid_x[PBD_MAX_GRID];   /* detail grid lines (screen x) */
    int grid_snap, reverse;
    int drag;                     /* 0 none, 1 S, 2 E, 3 L: that handle drawn pressed */
    int pressed;                  /* left button held (1..4 = SET SLICE, SET SCALE, REVERSE, GRID SNAP), 0 none */
    int nosample;                 /* [integrate] no sample: only the empty frame (stock scenes_pb_nosample.png) */
    int play_x, ov_play_x;        /* [pbplay] playhead screen x (detail, overview); PBD_NO_PLAY = not playing */
    int vzoom;                    /* [vzoom] detail amplitude zoom index 0..4: x1 .. x3, +0.5 a step (stock: SHIFT +
                                     selector, kept per track, as SAMPLING/EDIT's); the overview is not scaled */
    int guide_v;                  /* [vzoom] SHIFT held: the zoom guide shows the vertical arrows (p0357_guidev) */
} pbdetail_model_t;
#define PBD_NO_PLAY PH_NONE

void pbdetail_walk(pbdetail_model_t *m, emit_fn emit, void *ectx);
/* hit tests (stock geometry) */
int pbdetail_button_at(int x, int y);           /* 1 SET SLICE, 2 SET SCALE, 3 REVERSE, 4 GRID SNAP, 0 none */
int pbdetail_handle_at(const pbdetail_model_t *m, int x, int y);   /* 1 S, 2 E, 3 L (LOOP ON), 0 none */
int pbdetail_overview_at(int x, int y);         /* 1 inside the overview strip */
int pbdetail_arrow_at(int x, int y);            /* -1 the left arrow, +1 the right arrow, 0 none */
int pbdetail_hit_back(int x, int y);
void pbdetail_walk_header(home_model_t *home, const char *crumb2, emit_fn emit, void *ectx);   /* [touch2] AMP page */
#endif
