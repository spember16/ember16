/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [sampling] TRACK MENU > SAMPLING/EDIT (stock LS_L_503) and LIVE SAMPLING (stock LS_L_700, SHIFT + TRACK): shared C
 * walkers. Geometry from the layouts + stock captures (private/ref/stock_pages/tm_sampling_edit*.png, live_sampling*.png);
 * behaviour notes in docs/SAMPLING.md. The pages (juce/app/pages/SamplingPages.h) own state and input. */
#ifndef SAMPLING_H
#define SAMPLING_H
#include "sp16.h"
#include "home.h"
#include "wavelook.h"                 /* [wavelook] */
#include "playhead.h"                 /* [pbplay] */

/* ---- SAMPLING/EDIT (L_503) ---- */
#define SE_X 215                  /* detail / overview waveform x (L_503 da_*) */
#define SE_W 527
#define SE_LANE_Y0 110            /* L lane (mono: one lane 110..308) */
#define SE_LANE_Y1 211            /* R lane */
#define SE_LANE_H 98
#define SE_OV_Y 330               /* overview lane */
#define SE_OV_H 50

typedef struct {
    home_model_t *home;           /* header + the selected track */
    const char *track_text;       /* header track box text ("" none); red when track_text_red */
    int track_text_red;
    int recording;                /* dims the dock (except MONITOR LEVEL) */
    int rec_lamp;                 /* REC indicator lit */
    int soft_limiter;             /* SOFT LIMITER indicator lit */
    int edit_on, save_on;         /* EDIT / SAVE CHANGES enabled (else greyed) */
    int pressed;                  /* button held: 1 REC, 2 SOFT LIMITER, 3 EDIT, 4 SAVE CHANGES, 5 NORMALIZE, 0 none */
    int norm_on;                  /* [normalize] NORMALIZE enabled (else greyed) */
    const char *status;           /* [normalize] one short CAPS status line under the waveform ("NORMALIZED +29.4 dB"), NULL none */
    int has_wave, stereo, handles;/* waveform shown; two lanes; S / E handles shown */
    float dmin[2][SE_W], dmax[2][SE_W];
    unsigned char dhas[SE_W];
    float opk[SE_W];              /* overview peak 0..1 */
    wl_emit_fn wl;                       /* [wavelook] set (TWO TONE): draw these; TWO TONE columns valid: detail per lane, overview */
    wl_col_t tdet[2][SE_W], tov[SE_W];
    int start_x, end_x;           /* selection in the detail (screen x) */
    int ov_start_x, ov_end_x;     /* selection in the overview */
    int win_x0, win_x1;           /* zoom window in the overview (0, 0 = whole) */
    int drag;                     /* 1 S, 2 E: drawn pressed */
    float in_bar[2], in_peak[2];  /* input meter heights (px, 0..238) */
    int thr_db;                   /* REC THRESHOLD marker (-60..-20), else none */
    knob_view_t knob[6];
    int vzoom;                    /* [sampling2] vertical zoom index 0..4 (stock x1 .. x3, +0.5 per step) */
    int play_x, ov_play_x;        /* [pbplay] the selection preview's playhead (stock SimplePlayInfo), screen x; PH_NONE */
    int guide_v;                  /* [sampling2] SHIFT held: the zoom guide shows the vertical arrows (p0357) */
    /* [restracks] SOURCE = TRACKS */
    const char *source_line;      /* "TRACKS 1 2 10" under the waveform (left), also while recording; NULL none */
    int pick_open;                /* the track picker shows in place of the waveform */
    unsigned pick_in, pick_can, pick_muted;   /* bit per track: chosen / has audio (not MIDI) / muted now */
    int pick_cursor;              /* selector cursor: 0..15 tiles, 16 ALL, 17 NONE, 18 DONE; -1 not used yet */
    const image_t *check;         /* the check mark (utility_check_image) */
} sampedit_model_t;

void sampedit_walk(sampedit_model_t *m, emit_fn emit, void *ectx);
void sampedit_walk_meter(sampedit_model_t *m, emit_fn emit, void *ectx);   /* the input meter alone (146..200 x 108..382) */
/* [normalize] the left column holds five buttons of 112 x 50 (y 108 + 56 * slot): REC, SOFT LIMITER, EDIT, NORMALIZE,
 * SAVE CHANGES (stock: four of 112 x 64 at a 70 px pitch). The codes stay: 1 REC, 2 SOFT LIMITER, 3 EDIT, 4 SAVE
 * CHANGES, 5 NORMALIZE. */
#define SE_BTN_H 50
#define SE_BTN_PITCH 56
int sampedit_button_at(int x, int y);              /* 1 REC, 2 SOFT LIMITER, 3 EDIT, 4 SAVE CHANGES, 5 NORMALIZE, 0 none */
int sampedit_button_y(int code);                   /* [normalize] the button's top y (0 = no such button) */
int sampedit_handle_at(const sampedit_model_t *m, int x, int y);   /* 1 S, 2 E */
int sampedit_overview_at(int x, int y);
int sampedit_arrow_at(int x, int y);               /* */

/* [restracks] the picker, laid out as the pads (track 1 bottom left): 0..15 = that track's tile, 16 ALL, 17 NONE, 18 DONE,
 * -2 elsewhere on the picker, -1 outside */
#define SE_PICK_ALL 16
#define SE_PICK_NONE 17
#define SE_PICK_DONE 18
int sampedit_pick_at(int x, int y);
int sampedit_source_at(int x, int y);              /* the SOURCE dock cell or the "TRACKS ..." line (opens the picker again) */

/* ---- LIVE SAMPLING (L_700) ---- */
#define LS_WAVE_X 35              /* [sampling2] waveform view lanes (L_700_1 da_1 / da_2 inner part) */
#define LS_WAVE_W 671
typedef struct {
    home_model_t *home;           /* header, tiles (names, colours, selected) */
    unsigned recordable;          /* bit per track: red RECORDABLE frame */
    unsigned temp;                /* bit per track: unsaved take (name drawn red) */
    int rec_track;                /* recording track, -1 none */
    int progress;                 /* 0..100 of the recording track; -1 = MANUAL (bar full, no ticks) */
    int ticks;                    /* progress bar segments: 2, 4, 8 or 16 (p2701..p2704), 0 none */
    int clear_on, save_on;        /* UNLOAD / SAVE enabled */
    int pressed;                  /* 1 UNLOAD, 2 SAVE held */
    float in_bar[2], out_bar[2];  /* IN / OUT meters (px 0..103): [0] bar, [1] peak hold ([sampling2]) */
    knob_view_t knob[6];
    /* [sampling2] */
    int text_mode;                /* 1/4, 1/2 Beat and MANUAL: "RECORDABLE" / "RECORDING" text instead of the bar */
    unsigned multi;               /* SHIFT + tile multi-selection: white select frames (p1431) */
    int waiting;                  /* [qrec] the recording track is armed, its bar / pattern has not come yet: WAITING */
    int recording;                /* a take runs: SCENE / PATTERN / song icon greyed (stock) */
    /* the waveform view (LS_L_700_1) */
    int wave;                     /* 1: the waveform view of the selected track */
    const char *wave_name;        /* its sample / take name */
    int wave_red;                 /* unsaved take: the name in red */
    int wave_has;                 /* waveform columns valid */
    float wmin[2][LS_WAVE_W], wmax[2][LS_WAVE_W];
    wl_emit_fn wl;                       /* [wavelook] set (TWO TONE): draw these; TWO TONE columns valid */
    wl_col_t twave[2][LS_WAVE_W];
} livesamp_model_t;

void livesamp_walk(livesamp_model_t *m, emit_fn emit, void *ectx);
int livesamp_tile_at(int x, int y);                /* 0..15, -1 none */
int livesamp_button_at(int x, int y);              /* 1 UNLOAD, 2 SAVE, 0 none */
int livesamp_track_button_at(int x, int y);        /* [sampling2] waveform view TRACK buttons: -1 prev, +1 next, 0 none */
float livesamp_meter_px(float milli_db);           /* level -> 0..103 px (scale 3 / 0 / -25 / -50) */
#endif
