/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* TRACK MENU > SEQUENCE (the shared TRACK MENU frame with the SEQUENCE box focused, dock "SEQUENCE": OFFSET, RETRIGGER CNT,
 * RETRIGGER SPD, SHIFT, SHIFT AREA) and the BPM/QUANTIZE popup (L_250_2 over HOME). Shared C walkers. */
#ifndef TMSEQ_H
#define TMSEQ_H
#include "home.h"
#include "trackmenu.h"

typedef struct {
    home_model_t *home;           /* header, status bar, selected track (tile view: type, TS, loop/gate, colour) */
    trackmenu_model_t *tm;        /* [merge] the shared TRACK MENU block (thumbnails, steps, BYPASS); NULL = black */
    knob_view_t knob[6];          /* dock: label picture, value, gauge */
    int step_held;                /* 0 = track values; else step number shown in the dock header (1..64) */
} tmseq_model_t;

void tmseq_walk(tmseq_model_t *m, emit_fn emit, void *ectx);
void tmseq_walk_locks(int lock, emit_fn emit, void *ectx);   /* [tidy3] red frames on the locked knobs 1..3 */

/*
 * capture check2_sequence_full.png): the 16 step pads of the shown bar (track colour / c067 inactive, HALF / PARAM
 * icons), the marks (seqarrow01 / 02 for RETRIGGER CNT >= 2, with the black outline p5042 / p5044) and the track-colour
 * line on the ruler, moved by the step's OFFSET; FULL / HALF / PARAM (step input type), BAR1..BAR4 (enabled up to the
 * pattern's bars), CLEAR TRIGGERS, QUANTIZE; the SEQUENCE dock below. */
typedef struct {
    home_model_t *home;
    int mode;                     /* 0 FULL, 1 HALF, 2 PARAM */
    int bar, nbars;               /* shown bar 0..3, bars in the pattern 1..4 */
    int pressed;                  /* button held (seqfull_hit ids), 0 none */
    unsigned char on[16], shade[16], retrig[16];   /* shade: 0 full (0xf), 1 half (0xb), 2 param (8) */
    short off[16];
    int blink_hide;               /* */
    unsigned char out[16];        /* [polylong] step outside the track's own loop: dimmed */
    const char *readout;          /* [polylong] bar group / track loop line above the BAR buttons (NULL = none) */
    int euclid;                   /* [euclid] MODE button: 0 STANDARD, 1 EUCLID, 2 RHYTHM ([generate]) */
    int no_mode;                  /* [switches] package euclid=off and the track does not use it: stock's three buttons */
} seqfull_model_t;
void seqfull_walk(seqfull_model_t *m, emit_fn emit, void *ectx);
int seqfull_mark_x(int idx, int offset);           /* the mark's centre line x */
/* 1 FULL, 2 HALF, 3 PARAM, 4..7 BAR1..BAR4, 8 CLEAR TRIGGERS, 9 QUANTIZE, 10 back icon, 0 none */
int seqfull_hit(int x, int y);   /* [euclid] 11 = MODE */
int seqfull_boxes(int box[][5], int max);   /* [bigknob] selector walk items, reading order */

typedef struct {
    home_model_t *home;           /* the HOME page drawn underneath */
    double bpm;
    int swing;                    /* 0..100 */
    int focus;                    /* 0 BPM box, 1 SWING box, [bpmkey] 2 KEY box (the big encoder edits it) */
    int quantize;                 /* 0 OFF, 1 1/32, 2 1/16T, 3 1/16, 4 1/8T, 5 1/8 */
    int tap_lit, nudge;           /* TAP pressed flash; NUDGE -1 / 0 / +1 held */
    int nudge_active;             /* RESET available (a nudge is applied) */
    int metronome;                /* [system] metronome switch on (indicator lit) */
    /* [integrate] AUDIO INPUT BPM (stock): the detected tempo of LINE IN (<= 0 = "- - -"), dimmed under an outside
     * tempo source (SET off), SET lit while pressed */
    double ain_bpm;
    int ain_dim, ain_set_lit;
    int ext;                      /* [integrate] sync source: 0 INTERNAL, 1 DIN / USB MIDI (or Ableton Link), 2 PRO DJ LINK */
    int pl_present[4], pl_lit[4], auto_on; /* [tidy2] PRO DJ LINK MASTER PLAYER SELECT */
    int overlay;                  /* [tidy2] over a page that stays (LIVE SAMPLING): no HOME drawn behind */
    /* [bpmkey] MASTER KEY in this popup (user 2026-12-14; was the status-bar KEY item): the top row TAP | BPM | SWING |
     * KEY + A/B / OFF, focus 2 = KEY. [djkey] Under PRO DJ LINK (MASTER PLAYER SELECT column on the left): BPM 313+120 |
     * SWING 441+120 | KEY 569+134x62 over LINK / A/B / OFF. */
    int key_show;
    int key_link;                 /* [djkey] KEY SOURCE = PRO DJ LINK (LINK lit; PRO DJ LINK layout only) */
    int key_link_ok;              /* [switches] the LINK button is there (package djKeyFollow) */
    const char *key_code, *key_name;  /* NULL code = no key (OFF) */
} bpmq_model_t;

void bpmq_walk(bpmq_model_t *m, emit_fn emit, void *ectx);
/* touch targets: returns 1 TAP, 2 BPM box, 3 SWING box, 4 NUDGE <, 5 RESET, 6 NUDGE >, 7 metronome, 10..15 QUANTIZE,
 * 20 close, [integrate] 9 AUDIO INPUT BPM SET, [bpmkey] 16 KEY box, 17 A/B, 18 OFF, [djkey] 19 LINK, 0 none (inside the popup), -1 outside */
int bpmq_hit(int x, int y);

/* [generate] TRACK MENU > SEQUENCE > GENERATE (ours): the generated tracks as nested turning rings (outer = lowest
 * track), a fixed ember strike line at 12 o'clock, the selected track in ember; right: SOURCE (EUCLID / RHYTHM +
 * the rhythm picker), the hits as type, the cycle laid flat, four value boxes, REPLACE / ADD / MASK, LIVE, WRITE STEPS. */
#define GEN_RINGS 8
#define GEN_MAXN 64
typedef struct {
    int track;                    /* 0..15 */
    uint32_t color;               /* the track colour (0xffRRGGBB) */
    int n;                        /* steps in its cycle (<= GEN_MAXN drawn) */
    unsigned char cyc[GEN_MAXN];  /* 0 rest, 1 hit, 2 accent, 3 ghost (SeqCore kGen*) */
    unsigned char roll[GEN_MAXN]; /* the hit rolls (first cycle) */
    float pos;                    /* steps into the cycle now (fraction) */
} gen_ring_t;
typedef struct {
    home_model_t *home;
    int nrings, sel;              /* sel = ring of the selected track, -1 = it has none */
    gen_ring_t ring[GEN_RINGS];
    int source, combine, live;    /* 0 EUCLID / 1 RHYTHM; 0 REPLACE 1 ADD 2 MASK; LIVE */
    int big_k, big_n;             /* "4 in 16" */
    const char *rhythm;           /* the picker's text (RHYTHM) */
    const char *note;             /* one line, top right of the panel */
    const char *track_line;       /* "Track 1, outer ring" / the empty hint */
    const char *val_label[4];
    char val[4][16];
    int pressed;                  /* button held (gen_hit ids), 0 none */
    unsigned char own[GEN_MAXN];  /* MASK / ADD: the track's own steps in the cycle (outlines) */
    int quiet;                    /* a popup is open: the panel's text and buttons are not drawn */
    int sq_on, sq_open;           /* [eucsq] the euclidean squeeze plays / its settings are on the knobs and boxes */
    unsigned char sq[GEN_MAXN];   /* [eucsq] the level (0..100) a hit on that step takes, in the cycle playing now */
} gen_model_t;
void gen_walk(gen_model_t *m, emit_fn emit, void *ectx);
void gen_walk_rings(gen_model_t *m, emit_fn emit, void *ectx);   /* the ring area only (animation repaints) */
/* touch: 1 EUCLID, 2 RHYTHM, 3 rhythm picker, 4 REPLACE, 5 ADD, 6 MASK, 7 LIVE, 8 WRITE STEPS, 9 SQUEEZE, 10 back icon,
 * 11 the squeeze's TO box (sq_open),
 * 20 + i = ring i, 0 none */
int gen_hit(const gen_model_t *m, int x, int y);
int gen_boxes(const gen_model_t *m, int box[][5], int max);     /* selector walk: back icon, then the buttons */
#define GEN_RING_X 18
#define GEN_RING_Y 104
#define GEN_RING_W 392
#define GEN_RING_H 286
#endif
