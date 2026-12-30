/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* TRACK MENU hub (stock LS_L_300 + header LS_L_112): drawing shared by the hub page and its sub-pages
 * (PLAYBACK, AMP ENVELOPE, FX1/FX2, LFO, SEQUENCE). A sub-page draws trackmenu_walk_frame() (black, status bar,
 * TRACK MENU header, the block with its tile focused) and then its own dock (L_120) on top. */
#ifndef TRACKMENU_H
#define TRACKMENU_H
#include "home.h"
#include "wavelook.h"                 /* [wavelook] */
#include "fxanim.h"                   /* [fxanim] */

/* focusable tiles of the block, in stock's bt order (LS_L_300 bt_1..bt_8) */
enum {
    TM_NONE = -1, TM_BROWSE = 0, TM_SAMPLING, TM_PLAYBACK, TM_AMP, TM_FX1, TM_FX2, TM_LFO, TM_SEQUENCE,
    TM_FX3,                            /* [fxframe] our 1.63 third FX row (nfx == 3) */
    TM_MIXER,                          /* [mixtile] the MIXER picture as a tile (stock: a dead picture) */
    TM_MFX1, TM_MFX2, TM_MFX3,         /* [midifx] MIDI / AS-1: the three MIDI FX rows in the empty cell (mfx_rows) */
    TM_PLUGFX,                         /* [plugintype] PLUGIN hub: the fourth row, PLUGIN FX (plugin_track only) */
    TM_MOD,                            /* [modmatrix] the LFO cell's lower half (mod_split): TRACK MENU > MOD */
    TM_FOCUS_COUNT
};

/* [plugintype] PLUGIN hub states (plug_state) and the SCREEN tile's thumbnail size (the 780 x 285 canvas at 1/7) */
enum { TM_PLUG_NONE = 0, TM_PLUG_UP, TM_PLUG_LOADING, TM_PLUG_NOTFOUND, TM_PLUG_BLOCKED, TM_PLUG_FAILED };
#define TM_THUMB_W 111
#define TM_THUMB_H 41
#define TM_MAX_FX 3                    /* stock 2; FX3 (our 1.63 extra) needs code-laid rows: L_300 has 2 slots only */
#define TM_FX_TYPES 17                 /* stock's TrackMenuFxImageParts table: NONE .. DUCKER */
enum { TM_TO_PLAYBACK = 1, TM_TO_AMP = 2, TM_TO_FX1 = 4, TM_TO_FX2 = 8, TM_TO_FX3 = 16, TM_TO_MIXER = 32 };   /* [fix163] lfo_to */
#define TM_WAVE_N 92                   /* PLAYBACK thumbnail columns (LS_L_300 da_1 at 45,229 92x37) */

typedef struct {
    home_model_t *home;                /* status bar, BPM header, selected track, track colours + tile view */
    int focus;                         /* TM_* tile with the focus frame, TM_NONE = none */
    int mod_split;                     /* [modmatrix] the LFO cell is two halves, LFO over MOD (sample tracks, feature on) */
    int mod_rows, mod_pad;             /* [modmatrix] MOD rows in use / of them listening to the XY pad (the MOD half's picture) */
    int bypass_mode;                   /* BYPASS button on: tile taps toggle that block's bypass */
    int nfx;                           /* insert FX slots shown (2) */
    int fx_type[TM_MAX_FX];            /* 0..TM_FX_TYPES-1, see trackmenu_fx_index() */
    const char *fx_name[TM_MAX_FX];    /* [fxframe] name of a type outside the stock table (e.g. "TAPE ECHO"), else NULL */
    unsigned lfo_to;                   /* [fix163] TM_TO_* bits: the tiles the LFO's destinations act on (the arrows below the tiles) */
    int bypass_play, bypass_amp, bypass_lfo, bypass_fx[TM_MAX_FX];
    float amp_attack, amp_hold, amp_release;   /* AmpEnvelopeData *Norm 0..1 (thumbnail) */
    float amp_decay, amp_sustain;      /* [mod] 1.63 AMP DECAY / SUSTAIN 0..1 (DECAY 0 = OFF): A-H-D-S-R thumbnail */
    int lfo_type;                      /* 0 sine, 1 triangle, 2 saw, 3 square, 4 random (thumbnail) */
    int nwave;                         /* PLAYBACK thumbnail: peaks per column 0..1, 0 = no sample */
    float wave[TM_WAVE_N];             /* (wminmax: the column's max, signed) */
    float wmin[TM_WAVE_N];             /* [pbplay] wminmax = 1: the column's min (stock's AudioThumbnail min / max) */
    int wminmax;
    wl_emit_fn wl;                            /* [wavelook] set (TWO TONE): draw these; TWO TONE thumbnail columns valid */
    wl_col_t twave[TM_WAVE_N];
    float tgain;                       /* [pbplay] TWO TONE thumbnail gain (1 / the region's peak, as the STOCK style); 0 = 1 */
    int steps[256], nsteps;            /* SEQUENCE strip: step on/off of the shown pattern, pattern length ([polylong] 16 bars) */
    /*
     * moved by the step's effective OFFSET (lock id 10, else the track's), the double seqarrow02 for an effective
     * RETRIGGER CNT >= 2 (lock id 0xb, else the track's), coloured by step word 2 (0xf full, 0xb pale, 8 dark).
     * Zero = stock's default look (no offset, single mark, full colour). */
    int strip_bar;                     /* [polylong] 0..15 */
    short step_off[256];
    unsigned char step_retrig[256], step_shade[256];
    unsigned char step_out[256];       /* [polylong] outside the track's own loop: drawn dimmed */
    int seq_lock;                      /* [tidy3] held step's SEQUENCE locks (bit 0 OFFSET, 1 RETRIG CNT, 2 SPD): tile blue */
    unsigned motion_mask;              /* [motionrec] steps 0..15 of the shown bar with motion points: a cyan line under them */
    const char *title_pic;             /* status bar title after "HOME >" (NULL = "TRACK MENU") */
    const char *crumb_text;            /* [sp16conf] HOME > TRACK MENU > <this> (text, the PLUGIN page); NULL = none */
    int hide_tracktype;                /* [plughdr] the header without its TRACK TYPE box (the PLUGIN page's KEY + NOTES sit there) */
    /* [tracktypes] the selected track's TRACK TYPE block: 0 SAMPLE (LS_L_300), 1 THRU (LS_L_301 look: SOFT LIMITER,
     * input meter, SOURCE: LINE IN, empty PLAYBACK / AMP / SEQUENCE boxes), 2 MIDI / 3 TORAIZ AS-1 (LS_L_302: MIDI CH.n,
     * SELECT CH, BANK SELECT, PROG CHANGE, SET SCALE, NOTE / CC1 / CC2 tiles at the PLAYBACK / AMP / FX1 places) */
    int kind;
    int midi_ch;                       /* 1..16, 0 = off */
    int bank_msb, bank_lsb, program;   /* MIDI: shown 000..127; AS-1: bank_msb = bank 0..9 (U1..U5, F1..F5), program 0..98 */
    int soft_limit;                    /* THRU: SOFT LIMITER lamp */
    float in_level[2];                 /* THRU: input meter 0..1 (L / R) */
    /* [fxanim] FX row icons: the still picture's source (a 57x57 picture, else a code-drawn icon, else stock's tile
     * picture of fx_type; fx_kind FXA_TAPE = the reels; a type of ours with neither = no icon), and the animated frame
     * (NULL = the still picture). lfo_trace: the LFO tile's live trace (FXA_LFO_N values), NULL = the static wave. */
    const image_t *fx_src[TM_MAX_FX];
    fxa_iconfn fx_fn[TM_MAX_FX];
    int fx_kind[TM_MAX_FX];
    const image_t *fx_pic[TM_MAX_FX];
    const float *lfo_trace;
    const char *preset;                /* [miditracks] AS-1 F-bank program name after MIDI CH.n (stock), NULL / "" none */
    const char *synth;                 /* [synthpick] MIDI: the picked synth (midi.guide) on the SYNTH button, "NONE"; NULL = no button */
    /* [multitrack] NOTES TO (MIDI tracks, docs/PLUGIN_MULTITRACK_DESIGN.md): the button left of SYNTH (142,118 100x50, SYNTH's
     * look) reads notes_to ("MIDI OUT", "T1 PLUGIN"; NULL = no button), dimmed when the route is dead; route = the strip
     * text instead of MIDI CH.n ("T1 CH.2", dead: "T1 CH.2 --" dim); "" = MIDI CH.n */
    const char *notes_to;
    int notes_to_dead;
    char route[20];
    /* [ccrows] MIDI / AS-1 (kind >= 2): the CC pages CC1..CC4 as four rows over the CC1 + CC2 tiles (ours, styled as
     * the FX rows): row text "CCn : <cc_text>", <cc_active> right ("3/6", none if 0), dimmed when MidiBypassFlg */
    char cc_text[4][40];
    int cc_active[4];
    int cc_bypass[4];
    /* [mixtile] the MIXER tile (ours; stock's f_1_p2520_mixer is a dead picture): a post-fader L / R level meter in the
     * MIXER strip's pixels (0..189, mixer.h MIX_METER_H; set by the FX animation driver, FxAnim.h) and the held step's
     * VOLUME / PAN / SEND AMOUNT locks (bits 0..2: the tile is drawn selected, as SEQUENCE with a lock) */
    float mix_meter[2], mix_peak[2];
    int mix_lock;
    /* [midimixer] a MIDI / AS-1 track's tile meter instead of the L / R level: top bar = the last note's VELOCITY
     * (0..127, shown level), bottom bar = NOTES HELD (segments; mix_stuck = drawn red: notes hang with nothing moving) */
    int mix_midi, mix_held, mix_stuck;
    float mix_vel;
    /* [plugintrack] a PLUGIN track (ours): kind stays 0 (every kind test reads it as the SAMPLE family), TRACK TYPE
     * reads PLUGIN. [plugintype] its own block (walk_plugin): no sample tiles; the strip = track number + PLUGIN badge,
     * the plug-in's name + maker (+ a state badge), SELECT PLUGIN (566,118 206x50); tiles SCREEN (TM_PLAYBACK's place),
     * KNOBS (TM_AMP's), four rows FX1 / FX2 / FX3 / PLUGIN FX (22 px at a 24 px pitch over 308..574 x 188..284),
     * MIXER, LFO, SEQUENCE. */
    int plugin_track;                  /* [instruments] 1 = PLUGIN, 2 = INSTRUMENT (an EMBER16 engine) */
    int plugfx_hide;                   /* [package] PLUGIN FX switched off: the hub shows three rows (FX1-3) */
    int plug_state;                    /* TM_PLUG_*: what the name row / SCREEN tile show */
    int motion_rec;                    /* [motionswitch] MOTION REC above SEQUENCE: 0 not shown, 1 off, 2 on */
    int plug_inert;                    /* SCREEN / KNOBS dimmed and inert (no instance: none / loading / not found ...) */
    int plug_bypass;                   /* [sp16conf] the plug-in is bypassed (BYPASS mode + SCREEN / KNOBS tap): tiles dimmed */
    int plug_anim;                     /* LOADING: running bar phase 0..63 */
    char plug_name[48];                /* the plug-in's name ("" = none chosen: "NO PLUGIN") */
    char plug_maker[32];               /* its vendor, caps, "" = none */
    char plug_page[40];                /* KNOBS tile: the remote-control page name, caps */
    int plug_page_no, plug_pages;      /* 1-based page, pages (n / m shown when pages > 1) */
    int plug_nknobs;                   /* knobs on the page (0..6) */
    float plug_knob[6];                /* their values 0..1 (the small bar picture) */
    const image_t *plug_thumb;         /* SCREEN tile: the canvas thumbnail (TM_THUMB_W x TM_THUMB_H), NULL = stand-in */
    char plugfx_name[40];              /* PLUGIN FX row: the effect plug-in's name, "" = NONE */
    int plugfx_dim;                    /* the PLUGIN FX row is dimmed (chosen but not playing: not found / blocked ...) */
    /* [midifx] MIDI / AS-1 hub: three MIDI FX rows (ours) in the empty cell 448..574 x 188..284, FX rows' look:
     * "FXn : <mfx_text>" ("ARP UP", "ECHO x4", "OFF"), bypassed rows dimmed. 0 = not drawn (stock look) */
    int mfx_rows;
    char mfx_text[3][32];
    int mfx_bypass[3];
    /* [uipolish] the row icon (22x22, rasterised by the walker): [fxicons3] mfx_uid = the effect's icon in
     * fxicons.h; else mfx_fn = its code-drawn one; neither: mfx_none = an empty slot (the NONE icon), else no icon */
    int mfx_uid[3];
    fxa_iconfn mfx_fn[3];
    int mfx_none[3];
} trackmenu_model_t;

void trackmenu_model_default(trackmenu_model_t *m, home_model_t *home);
/* [seqmarks] the SEQUENCE strip mark: left x of step idx (0..15 of the shown bar) with OFFSET `offset`, and the mark
 * colour for a track colour + shade (0 full, 1 pale, 2 dark) */
int trackmenu_mark_x(int idx, int offset);
uint32_t trackmenu_step_color(uint32_t col, int shade);
/* the hub: frame + an empty dock base (stock's TRACK MENU shows no parameters until a tile has the focus) */
void trackmenu_walk(trackmenu_model_t *m, emit_fn emit, void *ectx);
/* black + status bar + TRACK MENU header (back icon, TRACK TYPE, BYPASS) + the block; no dock */
void trackmenu_walk_frame(trackmenu_model_t *m, emit_fn emit, void *ectx);
/* the block only (track frame 18,108 764x274: tile strip, BROWSE, SAMPLING/EDIT, chain, SEQUENCE) */
void trackmenu_walk_block(trackmenu_model_t *m, emit_fn emit, void *ectx);
/* the status bar + TRACK MENU header only */
void trackmenu_walk_header(trackmenu_model_t *m, emit_fn emit, void *ectx);

/* the parameter dock (LS_L_120 at 0,391) for any page: head picture (e.g. "p0518_headplayback", "p0502_headt1"
 * for TRACK 1; NULL = none), six knob cells (label picture, value text, gauge) - TRACK MENU sub-pages use this too */
void trackmenu_walk_dock(const knob_view_t knob[6], const char *head_pic, emit_fn emit, void *ectx);

/* touch -> TM_* tile (TM_NONE if none); header hits: */
void trackmenu_layout(const trackmenu_model_t *m);   /* [fxtiles] layout B on a sample track with the LFO / MOD cell */
int trackmenu_fx_tiles(void);
int trackmenu_hit(const trackmenu_model_t *m, int x, int y);
int trackmenu_hit_back(int x, int y);         /* the back icon (18,36 71x50) */
int trackmenu_hit_tracktype(int x, int y);    /* TRACK TYPE box (504,36 136x50) */
int trackmenu_hit_motionrec(const trackmenu_model_t *m, int x, int y);   /* [motionswitch] */
#define TM_MREC_X 634
#define TM_MREC_Y 287
#define TM_MREC_W 138
#define TM_MREC_H 21
int trackmenu_hit_bypass(int x, int y);       /* BYPASS (646,36 136x50) */
/* [tracktypes] MIDI / AS-1 hub buttons: 1 SELECT CH (354,118), 2 BANK SELECT (460,118), 3 PROG CHANGE (566,118);
 * THRU: 4 SOFT LIMITER (566,118); [plugintype] PLUGIN: 6 SELECT PLUGIN (566,118 206x50); [synthpick] MIDI: 7 SYNTH
 * (248,118 100x50, left of SELECT CH); [multitrack] MIDI: 8 NOTES TO (142,118 100x50, left of SYNTH); 0 none.
 * SET SCALE / SAMPLING-EDIT stay the TM_SAMPLING tile. */
int trackmenu_hit_typebtn(const trackmenu_model_t *m, int x, int y);
int trackmenu_tile_bounds(int focus, int *x, int *y, int *w, int *h);   /* screen box of a tile, 0 if none */
/* [fxframe] FX slot of a focus (TM_FX1 -> 0, TM_FX2 -> 1, TM_FX3 -> 2), -1 = not an FX tile; and back */
int trackmenu_fx_slot(int focus);
int trackmenu_fx_focus(int slot);
/* [fxframe] with nfx == 3 (our 1.63, SAMPLE/THRU tracks) the FX1/FX2 tiles become three rows FX1 / FX2 / FX3 over the
 * same area (308,188 266x96; row height 28 as 1.63; row y/w UNVERIFIED): */
int trackmenu_fx_row_bounds(int slot, int *x, int *y, int *w, int *h);
/* [plugintype] the same for a model: a PLUGIN hub has four 22 px rows at a 24 px pitch (slot 3 = PLUGIN FX), else as above */
int trackmenu_row_bounds(const trackmenu_model_t *m, int slot, int *x, int *y, int *w, int *h);
/* [plugintype] the screen box of a focus id on this model's hub (rows, CC / MIDI FX rows, tiles), 0 if not shown */
int trackmenu_tile_bounds_m(const trackmenu_model_t *m, int focus, int *x, int *y, int *w, int *h);
/* [bugfix] the box the selector focus uses for a TRACK MENU tile (tracks::tileBox): the split LFO tile = its top half */
int trackmenu_focus_box(const trackmenu_model_t *m, int focus, int *x, int *y, int *w, int *h);
#define TM_SELPLUG_X 566                /* [plugintype] SELECT PLUGIN (trackmenu_hit_typebtn 6) */
#define TM_SELPLUG_Y 118
#define TM_SELPLUG_W 206
#define TM_SELPLUG_H 50
int trackmenu_mfx_slot(int f);              /* [midifx] TM_MFX1..3 -> 0..2, else -1 */
int trackmenu_mfx_focus(int s);
int trackmenu_mfx_row_bounds(int s, int *x, int *y, int *w, int *h);
/* [fxanim] the icon box of an FX row (22x22) and the LFO tile's thumbnail box (the trace) */
int trackmenu_fx_icon_bounds(int slot, int *x, int *y, int *w, int *h);
void trackmenu_lfo_box(int *x, int *y, int *w, int *h);
/* [ccrows] MIDI / AS-1 CC rows: page 1..4 -> its row box (168,188 + 25 (page - 1), 266x21: the CC1 + CC2 tiles' area,
 * FX rows' width), its focus id (CC1 TM_AMP, CC2 TM_FX1, CC3 TM_FX2, CC4 TM_FX3: stock's CC1 / CC2 tile ids kept) and back
 * (0 = not a CC row) */
int trackmenu_cc_row_bounds(int page, int *x, int *y, int *w, int *h);
int trackmenu_cc_focus(int page);
int trackmenu_cc_page(int focus);
/* [mixtile] the MIXER tile's meter box (two 3 px bars inside the tile's picture box) and what it shows (equal keys =
 * equal pixels: the animation driver repaints the box only when the key changes) */
void trackmenu_mixer_meter_box(int *x, int *y, int *w, int *h);
int trackmenu_mixer_meter_key(const trackmenu_model_t *m);
/*
 * selectNext): the next shown tile after f in dir (+1 / -1), wrapping at the ends as stock [bigknob]; order BROWSE, SAMPLING/EDIT, PLAYBACK,
 * AMP, FX1, FX2, FX3, MIXER, LFO, SEQUENCE minus the tiles the track type hides (TM_NONE start = the first / last) */
int trackmenu_focus_step(const trackmenu_model_t *m, int f, int dir);
/* [mixtile] the MIXER tile's dock (stock dock look, head = the track's p05xx_headtN as stock's MIXER dock): VOLUME PAN
 * SEND AMOUNT (stock's red lockable labels p0807..p0809, values as the MIXER page) | PRE/POST (code label, stock grey)
 * OUT ASSIGN (p0733) MUTE/SOLO (code label): mute + solo = "M+S". locked: bits 0..2 = knobs 1..3 show a held step's
 * lock (stock's p0631 record frame) */
void trackmenu_mixer_dock(knob_view_t knob[6], int vol, int pan, int send, int post, const char *assign, int mute, int solo);
void trackmenu_mixer_dock_walk(const knob_view_t knob[6], int track, int locked, emit_fn emit, void *ectx);
/* [midimixer] locked bit 8 = a MIDI / AS-1 track's dock: no PRE/POST label (no audio send, no OUT ASSIGN) */
#define TM_MIXDOCK_MIDI 0x100
/* [midimixer] a code label (text) over dock cell i (0..5): drawn in the stock label box, colour argb */
void trackmenu_dock_label(int i, const char *text, uint32_t argb, emit_fn emit, void *ectx);
/* [midimixer] MIDI MIXER meter colour of a velocity 0..127: green, amber from 100, red from 120 (the audio meters' order) */
uint32_t trackmenu_vel_color(int vel);
/* [locks] lock end mode tags under the dock cells (mode[i]: 0 STEP = nothing, 1 "LATCH", 2 "RING"; stock grey-red text,
 * small, at the cell's bottom: the held step's lock modes; docs/STEP_LOCKS.md) */
void trackmenu_lock_tags(const int mode[6], emit_fn emit, void *ectx);
/* [motionrec] MOTION RECORD marks on the dock cells: st[i] 0 none, 1 a lane (cyan "M" badge right under the gauge),
 * 2 being recorded (+ a red dot left of it), 3 lane OFF (grey badge), 4 taken over by the knob (dim badge) */
#define TM_MOTION_CYAN 0xff38c8e8u
#define TM_MOTION_BADGE_X 66      /* [mixermotion] the dock badge (16x12) relative to the cell's x (CX) and 405 */
#define TM_MOTION_BADGE_Y 56
void trackmenu_motion_tags(const int st[6], emit_fn emit, void *ectx);
extern unsigned trackmenu_block_draws;   /* times the block was drawn (a page shows it: the animation driver's gate) */

/* insert FX type names: tree effectType string -> table index (0 = NONE) and the tile label picture for a slot */
int trackmenu_fx_index(const char *effect_type);
const char *trackmenu_fx_label(int slot, int index, int on);
const char *trackmenu_fx_name(int index);     /* "NONE", "CHORUS", ... (for logs / later pages) */
#endif
