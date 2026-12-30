/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
#ifndef HOME_H
#define HOME_H
#include "sp16.h"
typedef struct {
    uint32_t color;
    char name[48];                /* sample name shown in the tile ("" = none) */
    int type;                     /* 0 sample, 1 thru, 2 midi */
    int plugin;                   /* [uipolish] A4: a PLUGIN track (type stays 0): "PLUGIN" badge, no sample badges; [instruments] 2 = INSTRUMENT ("INST") */
    int ts;                       /* time stretch: 0 OFF, 1 RSMPL, 2 M.TMP, [grain] 3 GRAIN, [wave] 4 WAVE */
    int loop, gate;               /* trigger icon: loop arrow / gate */
    int muted;                    /* [pads] muted: the tile's header strip is drawn dimmed (stock, mute_track1_screen.png) */
    int motion;                   /* [motionrec] the shown pattern has motion lanes on this track: a cyan "M" badge */
    int name_dim;                 /* [plugintype] the name is a state, not a name ("NO PLUGIN", "NOT FOUND"): drawn dim */
} track_view_t;
typedef struct {
    const char *label;            /* parameter-name picture, e.g. "p0807_parametername" */
    char value[16];               /* value text */
    int gauge;                    /* 0 none, 1 filled from the left, 2 bipolar from the centre */
    float pos;                    /* gauge position 0..1 */
    int dim;                      /* greyed out (e.g. PITCH in RESMPL) */
    uint32_t vcolor;              /* [motionrec] value text + gauge colour (0 = the default; cyan = a motion lane plays) */
} knob_view_t;
typedef struct {
    double bpm;                   /* shown with two decimals */
    int link_sync;                /* following Pro DJ Link: BPM label reads SYNC */
    int sync_icon;                /* status bar, like stock's SYNC SOURCE: 0 none (INTERNAL), 1 MIDI, 2 LINK (Pro DJ Link),
                                     3 A.LINK (Ableton Link, ours) */
    int sync_blink;               /* SYNC label hidden for this frame: flashing because the encoder was turned while locked */
    int bpm_dim;                  /* BPM greyed: tempo comes from outside (stock does this for MIDI / PRO DJ LINK); [sampling2] > 1 = opacity */
    int scene, pattern, bar, beat, step;
    int playing, recording;
    int selected;                 /* selected track 0..15 */
    const char *quantize_pic;     /* [sequencer] header QUANTIZE picture (p0163..p0168), NULL = 1/16 */
    track_view_t track[16];
    knob_view_t knob[6];          /* the parameter dock */
    float meter[2], peak[2];      /* master meter bar / peak marker heights in pixels (0..238), L R */
    const char *key_code, *key_name;  /* [masterkey] status-bar key readout ("8A", "Am"); NULL = no master key */
    int midi_in, midi_out;        /* [midiicons] status-bar MIDI IN / OUT icons lit (recent traffic), 0 = off */
} home_model_t;
#define MIDI_ICONS_X 606          /* [midiicons] LS_L_100 p0104_ccin 606,12 23x10 .. p0105_ccout 645,12 36x10 */
#define MIDI_ICONS_Y 12
#define MIDI_ICONS_W 75
#define MIDI_ICONS_H 13
void home_model_default(home_model_t *m);
void home_draw(canvas_t *c, home_model_t *m);
void home_walk(home_model_t *m, emit_fn emit, void *ectx);
void home_decide(void *ctx, const char *path, const part_t *p, choice_t *ch);    /* HOME's part rules (ctx = home_model_t) */
void home_walk_header(home_model_t *m, emit_fn emit, void *ectx);                  /* BPM digits + sync text over the header */
void home_walk_meter(home_model_t *m, emit_fn emit, void *ectx);
/* [metertheme] level-meter colours: 0 normal, 1 Ableton Link blue, 2 EMBERLINE ember (bar body, peak marker) */
extern int g_meter_body, g_meter_peak;
void meter_theme_set(int body, int peak);
int meter_theme_key(void);                                         /* changes when the theme does (cache keys) */
uint32_t meter_theme_col(int theme, float t);                      /* t 0..1 below 0 dB */                  /* [trackmenu] the master meter alone */
/* [mixermotion] MOTION mark: a filled badge x,y w,h with a dark "M" (text size `size`); st 1 / 2 a lane (cyan; 2 = being
 * recorded: the caller adds the red dot beside it), 3 lane OFF (grey), 4 taken over by the knob (dim teal). Used by the
 * docks, the HOME tile badge and the MIXER / OUTPUT strips. */
#define HOME_MOTION_REC 0xffe6413cu
#define HOME_TILE_BADGE_X 153     /* [mixermotion] the tile badge (15x12) relative to its tile (170x64): right of the name, above the corner */
#define HOME_TILE_BADGE_Y 37
#define HOME_TILE_BADGE_W 15
#define HOME_TILE_BADGE_H 12
#define HOME_TILE_NAME_TRIM 18   /* [mixermotion] with the badge the tile name's box ends 18 px earlier (ellipsis) */
void home_motion_badge(int x, int y, int w, int h, int size, int st, emit_fn emit, void *ectx);
float meter_px(float mdb);                                     /* stock level (milli-dB) -> meter pixels 0..238 */
void meter_step(float *bar, float *peak, float target_px, float dt);   /* the meter's movement, one frame */
/* [optui] the lower n rows of an h-row colour ramp (a level bar) as one picture op, w (<= 8) wide, its foot at `bottom` (exclusive).
 * col(row, h, theme): row 0 = the foot. `kind`: 0 the master meter, 1 the strip meters, 2 / 3 SAMPLING / LIVE SAMPLING (one picture per kind and theme, made once) */
const image_t *ramp_picture(int kind, int theme, uint32_t (*col)(int row, int h, int theme), int w, int h);
const image_t *home_meter_picture(int theme);          /* the master meter's, theme 0..2: for the GPU's start-up atlas */
void ramp_bar(int kind, int theme, uint32_t (*col)(int row, int h, int theme), int x, int bottom, int w, int n, int h, emit_fn emit, void *ectx);
#define METER_X0 759
#define METER_X1 770
#define METER_W 6
#define METER_BOTTOM 378                                       /* rows 140..377 */
#define METER_H 238
/* [uipolish] a dock label drawn as text (no stock label picture for it) that matches the stock label pictures
 * (p07xx_parametername, 75x9: 9 px caps, ink y 415..423 in the dock, centred on the knob column, red 181,56,57 for
 * step-lockable, stock dock grey 90,105,115 for the rest). col 0..5 = dock column; dim = 35 % as the pictures. Use it for every text label in
 * the dock so text and picture labels read as one row. */
void dock_text_label(emit_fn emit, void *ectx, const char *text, int col, int lockable, int dim);
extern int DOCK_LABEL_SIZE, DOCK_LABEL_XSCALE, DOCK_LABEL_XSCALE_MIDI, DOCK_LABEL_BASE;
/* the same with its own width: the MIDI docks' stock label pictures (tt_midinote.png) are ~20 % wider than p07xx */
void dock_text_label_x(emit_fn emit, void *ectx, const char *text, int col, int lockable, int dim, int xscale);
/* [uipolish] status bar: restore the bar's own (dithered) base over x .. x+w, y 0..26 (instead of a #000 box), and the
 * dimmed "HOME" crumb of every page below HOME (stock: only the last crumb is bright) */
void statusbar_restore(int x, int w, emit_fn emit, void *ectx);
void crumb_home_dim(emit_fn emit, void *ectx);
/* [uipolish] one more crumb after a stock title picture: the previous crumb (prev_pic + "_on" drawn at prev_x by the
 * page's header) is redrawn dimmed ("_off"), then the joint and `text` as the last, lit crumb in the title pictures'
 * size / colour (caps ink rows 11..20, 185,190,197). Returns the x after the text. */
int crumb_tail(const char *prev_pic, int prev_x, const char *text, emit_fn emit, void *ectx);
#endif
