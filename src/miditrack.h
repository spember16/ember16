/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [tracktypes] MIDI / TORAIZ AS-1 track pages: the MIDI CC1 / CC2 full page (stock LS_L_650: six PARAMETER boxes with
 * the CC number and name, ACTIVE buttons, the track tile in the header) and the BANK SELECT / PROGRAM CHANGE number
 * popups (stock screens tt_bank*.png / tt_prog*.png, 2026-11-26). Text dock labels for the MIDI pages. */
#ifndef MIDITRACK_H
#define MIDITRACK_H
#include "home.h"
#include "trackmenu.h"

typedef struct {
    home_model_t *home;
    int page;                          /* 1 CC1, 2 CC2, [midicc34] 3 CC3, 4 CC4 (ours: CC2's layout) */
    int midi_ch;                       /* header tile "MIDI CH.n" */
    char route[20];                    /* [multitrack] NOTES TO: "T1 CH.2" instead of MIDI CH.n ("" = none) */
    char top[6][16];                   /* "CC #7" ("" for PITCH BEND / AFTER TOUCH) */
    char name[6][3][24];               /* up to 3 lines of the name ("Channel", "Volume") */
    int active[6];
} midicc_model_t;

void midicc_walk(midicc_model_t *m, emit_fn emit, void *ectx);
int midicc_hit_param(int x, int y);    /* PARAMETER box 0..5, -1 */
int midicc_hit_active(int x, int y);   /* ACTIVE button 0..5, -1 */
int midicc_hit_back(int x, int y);

/*
 * white key `low` (0..96) and the range bar below it (10 octaves C0..B9); `note` = the key drawn in the track colour */
typedef struct { midicc_model_t cc; int note, low; int chord[3]; int root1; } midikbd_model_t;   /* chord: NOTE2..4 notes, -1 none;
 * [unitfix3] root1 = SET SCALE root pitch class + 1 (0 = none): those keys get a marker bar */
int midikbd_root_low(int note, int root_pc);                   /* [unitfix3] window start on the root, NOTE in the 2nd octave */
void midikbd_walk(midikbd_model_t *m, emit_fn emit, void *ectx);
int midikbd_hit_key(const midikbd_model_t *m, int x, int y);   /* note under x,y, -1 */
int midikbd_in_bar(int x, int y);                              /* the range bar */
int midikbd_low_at(int x);                                     /* window start for a bar x (frame centred there) */
int midikbd_frame_cx(int low);

/* number popup: BANK SELECT (two boxes MSB / LSB) or PROGRAM CHANGE (one box); text values; focus = edited box */
typedef struct {
    const char *title;
    int nbox, focus;
    char value[2][8];
    const char *label[2];              /* "MSB", "LSB" (NULL = none) */
} numpop_model_t;
void numpop_walk(numpop_model_t *m, emit_fn emit, void *ectx);
int numpop_hit(const numpop_model_t *m, int x, int y);   /* 0 / 1 box, 10 CANCEL, 11 OK, -1 inside, -2 outside */

/* the dock with text labels (red = step-lockable look, grey otherwise), values and gauges, head picture */
void midi_walk_dock(const char *const labels[6], const int red[6], const knob_view_t knob[6], const char *head_pic,
                    emit_fn emit, void *ectx);
/* [midicc34] CC3 / CC4: the dock tab (draw after midi_walk_dock with head NULL) and the full page's breadcrumb */
void midi_walk_cc_tab(int page, emit_fn emit, void *ectx);
void midi_walk_cc_crumb(int page, emit_fn emit, void *ectx);
void midi_walk_dock_tab(const char *text, emit_fn emit, void *ectx);   /* [uipolish] a dock tab with any text */
#endif
