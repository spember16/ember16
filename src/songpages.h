/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [song] Stock full pages reached from the TRACK MENU (shared C drawing; the JUCE pages own the touches / writes):
 *  - LFO full page (stock LfoView, LS_L_620; private/ref/stock_pages/song_lfo_full.png): DESTINATION / SHAPE value
 *    boxes, SETTING, SYNC (indicator), the LFO graph (4 cycles of the shape, depth-scaled, phase-shifted, 2 px line in
 *    the track colour, centre line c132), drawn over y 0..390 (the dock below is the LFO page's)
 *  - SET SCALE (stock L_502; song_setscale*.png): SCALE box, the 52-cell scale map (4 x 13, lowest row at the bottom)
 *    with the 4 x 4 window frame (p1151_selectcursor), the 16 pads with semitone labels, root marks
 *  - SET SLICE (stock L_501; song_setslice*.png): ADD / DELETE / GRID SLICE, the slice waveform with slice lines,
 *    slice numbers, the selected slice in green, pad markers and the overview
 *  - the list popup stock uses for DESTINATION / SHAPE / SELECT SCALE (title bar, section rows, 28 px rows, selected
 *    row light with blue text text_032_2slc, scrollbar) and the GRID SLICE number popup. */
#ifndef SONGPAGES_H
#define SONGPAGES_H
#include "home.h"
#include "wavelook.h"                 /* [wavelook] */
#include "playhead.h"                 /* [setslice] PH_NONE */

/* ---- list popup ---- */
typedef struct {
    const char *title;
    int n;                            /* rows */
    const char *const *rows;          /* row texts */
    const unsigned char *header;      /* 1 = section row (grey, not selectable), NULL = none */
    int cursor, top;                  /* selected row, first shown row */
    int y0, visible;                  /* frame top (title bar), rows shown */
    int value1;                       /* [ui] 1-based row of the set value (blue text, the cursor row black as stock's
                                         LFO DESTINATION, w10ui_lfo1.png); 0 = none: the cursor row blue (as before) */
} song_popup_t;
void song_popup_walk(const song_popup_t *p, emit_fn emit, void *ectx);
int song_popup_inside(const song_popup_t *p, int x, int y);

/* ---- LFO full page ---- */
#define LFOG_X 149
#define LFOG_W 630
#define LFOG_Y 111
#define LFOG_H 268
typedef struct {
    home_model_t *home;
    const char *dest_pic;             /* value picture (p55xx) or NULL: dest_text */
    char dest_text[48];
    const char *shape_pic;            /* p5571_sine .. p5577_random */
    int sync;                         /* SYNC indicator */
    float wave[LFOG_W];               /* -1 .. 1 per column (top = +1) */
    int head;                         /* [lfoanim] live playhead column + 1 (1..LFOG_W; trace + head as the TRACK MENU's LFO
                                         tile, src/fxanim.c); 0 = still: stock's picture (zero-initialised = as before) */
} lfofull_model_t;
void lfofull_walk(lfofull_model_t *m, emit_fn emit, void *ectx);     /* y 0..390 */
/* [lfoanim] the graph box alone (frames, centre line, wave): the animation's repaints draw only this */
#define LFOG_BOX_X 145
#define LFOG_BOX_Y 107
#define LFOG_BOX_W 638
#define LFOG_BOX_H 276
void lfofull_walk_graph(const lfofull_model_t *m, emit_fn emit, void *ectx);
int lfofull_button_at(int x, int y);  /* 1 DESTINATION, 2 SHAPE, 3 SETTING, 4 SYNC, 0 none */

/* ---- SET SCALE ---- */
enum { SC_DARK = 0, SC_PLAY, SC_ROOT, SC_SEL };
typedef struct {
    home_model_t *home;
    const char *scale_pic;            /* p4201_cromatic .. p4222_jpmiyako */
    unsigned char cell[52];           /* the map, index 0 = bottom-left; SC_* */
    unsigned char cell_root_mark[52]; /* the key's root note (small triangle p4102_roots) */
    int window_row;                   /* bottom map row of the 4 x 4 window (0..9) */
    unsigned char pad[16];            /* SC_* per pad (0 = bottom-left pad 1) */
    unsigned char pad_root_mark[16];  /* p4103_rootm on the pad */
    char label[16][12];               /* "+12", "0", "-5"; [chords] chord names ("Abmaj7") */
    int midi;                         /* [miditracks] MIDI / AS-1 track (stock SetScaleMidiView): title TRACK MENU > SET
                                         SCALE, pads named by note ("C5") */
    int drum;                         /* [midiimport] DRUM MAP (ours): no scale map / window, SCALE box = scale_text */
    const char *scale_text;           /* [midiimport] SCALE box text when scale_pic is NULL ("DRUM MAP") */
    const char *map_text;             /* [drumguides] DRUM MAP: the MAP button's value ("GM", "DRUMBRUTE"); NULL = no button */
    const char *chords_text;          /* [chords] PADS = CHORDS: the first box is CHORDS with this value (the track's set) */
    int chords_mode;                  /* [chords] PADS = CHORDS: CHORDS box, no scale map, pads named by chord */
    const char *pads_text;            /* [chords] the PADS selector's value ("NOTES" / "CHORDS"); NULL = no selector */
    int pads_slot;                    /* [chords] its left-button slot: 1 (under SCALE / CHORDS), 2 under DRUM MAP's MAP */
} setscale_model_t;
void setscale_walk(setscale_model_t *m, emit_fn emit, void *ectx);   /* y 0..390 */
int setscale_button_at(int x, int y); /* 1 SCALE / CHORDS, 2 MAP / PADS (slot 1), 3 PADS (slot 2), 0 none */
int setscale_pad_at(int x, int y);    /* 0..15 (bottom-left = 0), -1 none */
void setscale_walk_follow(emit_fn emit, void *ectx);   /* [masterkey] dock knob 4 label "MASTER KEY" (value = the dock's) */
/* [integrate] MASTER KEY status-bar item (every page with the status bar) and its popup (code NULL = OFF) */
void keystatus_walk(const char *code, const char *name, emit_fn emit, void *ectx);
void keypop_walk(const char *code, const char *longname, int focus, emit_fn emit, void *ectx);
int keypop_hit(int x, int y);         /* 1 KEY box, 2 A/B, 3 OFF, 20 close, 0 inside, -1 outside */
/* [lenpop] PATTERN LENGTH popup (tap BAR:BEAT:STEP in the header): len = the pattern length in steps (1..256),
 * argb = the track colour for the bar boxes */
void lenpop_walk(int len, uint32_t argb, emit_fn emit, void *ectx);
int lenpop_hit(int x, int y);         /* 1..16 bar box, 30 BARS box, 31 LAST BAR box, 40 OK, 20 close, 0 inside, -1 outside */

/* ---- SET SLICE ---- */
#define SLV_X 162
#define SLV_W 580
#define SL_MAX 64
typedef struct {
    home_model_t *home;
    int stereo;
    float dmin[2][SLV_W], dmax[2][SLV_W];   /* detail columns per lane (the whole file) */
    float opk[SLV_W];                       /* overview peaks */
    wl_emit_fn wl;                                 /* [wavelook] set (TWO TONE): draw these; TWO TONE columns valid: per lane, overview */
    wl_col_t tdet[2][SLV_W], tov[SLV_W];
    int nslice;
    int line_x[SL_MAX + 1];                 /* slice starts (screen x) + the end: detail (the zoom range; may lie outside) */
    int ov_line_x[SL_MAX + 1];              /* [setslice] the same bounds in the overview (whole file) */
    int sel;                                /* selected slice */
    int window;                             /* first slice on pad 1 (16 pads) */
    int can_add, can_delete;
    int drag;                               /* a slice line held: drawn lit */
    /*
     * playhead while it plays (black 4 px + c091 2 px, over everything), the overview frame = the zoom window box
     * (whole file at zoom 0). x = PH_NONE: not shown. */
    int pos_x, ov_pos_x, play_x, ov_play_x;
    int win_x0, win_x1;                     /* overview box columns (zoom 0: 160 / 743) */
} setslice_model_t;
#define SL_DET_Y 110                         /* [setslice] detail rows 110..309 (lines / veil 110..308) */
#define SL_DET_H 200
#define SL_OV_Y 330                          /* overview rows 330..379 */
#define SL_OV_H 50
void setslice_walk(setslice_model_t *m, emit_fn emit, void *ectx);  /* y 0..390 */
int setslice_button_at(int x, int y);   /* 1 ADD SLICE, 2 DELETE SLICE, 3 GRID SLICE, 0 none */
int setslice_line_at(const setslice_model_t *m, int x, int y);   /* slice line 1..n-1 under the finger, -1 none */
int setslice_slice_at(const setslice_model_t *m, int x, int y);  /* slice under the finger (detail / overview), -1 */

/* GRID SLICE popup (stock: "GRID SLICE current SAMPLE to: / Previous SLICES will be lost.", number box, CANCEL / OK) */
void gridslice_walk(int count, emit_fn emit, void *ectx);
int gridslice_hit(int x, int y);        /* 1 CANCEL, 2 OK, 3 inside, 0 outside */

/* the 3-crumb title "HOME > TRACK MENU > PLAYBACK > <crumb3>" over pbdetail_walk_header */
void song_walk_header3(home_model_t *home, const char *crumb3, emit_fn emit, void *ectx);


/* ---- SCENE MANAGER (stock: HOME SCENE / PATTERN box; layouts LS_L_251_1 / _2 / _3; private/ref/stock_pages/
 * song_scenemgr_*.png, scenes_*.png) [scenes]
 * mode radio buttons PATTERN / SEQ. / TRACK (left); COPY / PASTE / DELETE (99,332 / 231 / 363, 126 x 50; greyed =
 * stock's disabled look); the COPY source carries stock's dotted copy cursor (p0534..p0540).
 *  PATTERN: focused scene's name (99,112), SCENE row (16 tiles 39 x 65 from x 99, pitch 43, y 160) and PATTERN row
 *           (y 256): top bar white = current scene / pattern, else the colour darkened; a used scene (stock isEmpty)
 *           in its colour, else c067 grey; patterns of the focused scene lit when they have steps; focus = white
 *           frame; SCENE BPM box, FILE.
 *  SEQ.:    the shown pattern's 64 x 16 step grid (113,146; 41 px per beat, 11 px per track), header SCENE / PATTERN,
 *           bar / beat labels, the selection frame (p0541, bar x track), its guide arrows (selector moves it by bar,
 *           or by track after a selector press), dock SCENE No. / PATTERN No. / TRACK / TRACK No. / BAR LENGTH.
 *  TRACK:   SCENE tiles 2 x 8 (99,171 / 249, 39 x 73), TRACK tiles 4 x 4 (450 + 84 c, rows from 274 up, 80 x 48),
 *           INCLUDE SEQUENCE (656,332 with an indicator), dock TRACK CURRENT / ALL. */
typedef struct {
    home_model_t *home;
    int mode;                          /* 0 PATTERN, 1 SEQ., 2 TRACK */
    int used[16];                      /* */
    int colour[16];                    /* palette index 0..15 per scene */
    int cur_scene, cur_pattern, focus_scene, focus_pattern;   /* focus_pattern -1: the scene tile is focused */
    int pat_lit[16];                   /* patterns of the focused scene with steps */
    int pat_bars[16];                  /* [polylong] bars per shown pattern (lit tiles over 4 bars show "<n>B") */
    char pat_len[24];                  /* [polylong] the focused pattern's length ("PATTERN 03  12 BARS"), "" = none */
    char name[24];                     /* the focused scene's name (above the SCENE row) */
    int copy_scene, copy_pattern;      /* PATTERN: dotted copy cursor on a scene tile / pattern tile, -1 none */
    int en_copy, en_paste, en_delete, en_file;
    char bpm[12];                      /* SCENE BPM box ("- - -" = none) */
    /* SEQ. */
    int seq_scene, seq_pattern, seq_len;
    unsigned long long steps[16];      /* on steps per track (bit = step) */
    uint32_t tcol[16];                 /* track colours */
    int sel_bar, sel_bars, sel_track, sel_vertical;   /* frame: first bar, 1 / 4 bars, track (-1 = all) */
    int clip_bar, clip_bars, clip_track, clip_shown;  /* dotted copy cursor (clip_shown: the clip is on this pattern) */
    /* TRACK */
    int trk_focus;                     /* -1 none, 0..15, 16 = ALL */
    int trk_copy;                      /* dotted copy cursor on a track tile (-1 none, 16 = all) */
    int include_seq;
    knob_view_t knob[6];               /* SEQ. / TRACK dock */
    /* [songx] banks A-D: cur_scene / cur_pattern / focus_* / copy_* are ABSOLUTE (0..63); the 16 tiles of a row show
     * scene_base / pattern_base + 0..15 (used / colour / pat_lit are per shown tile); focus_colour = the focused
     * scene's palette index; dock_label = text labels (our follow-action knobs, stock look as the MIDI pages);
     * dock_on = a dock in the PATTERN view (stock's is empty) */
    int scene_base, pattern_base, focus_colour, dock_on;
    const char *dock_label[6];
    int dock_red[6];
} scenemgr_model_t;
void scenemgr_walk(scenemgr_model_t *m, emit_fn emit, void *ectx);
/* 1 mode (index 0..2), 2 scene tile, 3 pattern tile, 4 COPY, 5 PASTE, 6 DELETE, 7 SCENE BPM, 8 FILE,
 * 9 track tile (TRACK), 10 INCLUDE SEQUENCE, 0 none */
int scenemgr_hit(const scenemgr_model_t *m, int x, int y, int *index);
/* [tidy2] SET SCENE BPM popup: bpm10 = BPM x 10, -1 none; hit 0 CLEAR, 1 PROJECT BPM, 2 CANCEL, 3 OK, -1 inside, -2 outside */
void scenebpm_walk(int bpm10, emit_fn emit, void *ectx);
int scenebpm_hit(int x, int y);
#endif
