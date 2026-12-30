/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* TRACK MENU hub drawing (stock 1.60 look: LS_L_300 block + LS_L_112 header, private/ref/stock_pages/track_menu.png).
 *  - LS_L_300 bt_1..bt_8 = BROWSE, SAMPLING/EDIT, PLAYBACK, AMP ENVELOPE, FX1, FX2, LFO, SEQUENCE (onFunction1..8).
 *    A tap on a tile selects it (focus frame p0005_padbtn_3fcs + its parameters in the dock); a tap on the already
 *    selected tile opens its full page. While BYPASS mode is on (per-track flag), a tap toggles that block's bypass
 *    (AmpEnvelopeData / InsertFxN bBypass, LfoData bypass) instead.
 *  - MIXER (f_1_p2520_mixer) is a plain picture, no button and no handler: a signal-flow marker, dim by design.
 *    [mixtile] ours: a tile (TM_MIXER, walk_mixer_tile): tap = this track's mixer dock, again = the MIXER page.
 *  - The FX tile label pictures come from TrackMenuFxImageParts (17 types, p2101.. FX1 / p2118.. FX2). */
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "home.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "sp16.h"
#include "trackmenu.h"
#include "fxicons.h"

extern int NAME_SIZE, NAME_XSCALE, NAME_BASE, NAME_INSET;     /* home.c: tile sample-name text */
void home_walk_grn(int x, int y, emit_fn emit, void *ectx);   /* [grain] home.c: the GRN badge of a GRAIN track */
void home_walk_ts(int ts, int x, int y, emit_fn emit, void *ectx);   /* [wave] home.c: GRN / WAV badges (ts 3 / 4) */

/* ---- insert FX names: tree effectType, name, FX1 / FX2 label pictures (skin names keep Pioneer's typos) ---- */
static const struct { const char *type, *name, *fx1, *fx2, *fx2on; } FX[TM_FX_TYPES] = {
    {"Off", "NONE", "p2101_nonefx1", "p2118_nonefx2", NULL},
    {"Chorus", "CHORUS", "p2102_chorusfx1", "p2119_cohrusfx2", NULL},
    {"Flanger", "FLANGER", "p2103_flangerfx1", "p2120_flangerfx2", NULL},
    {"FxType_Phaser", "PHASER", "p2104_phaserfx1", "p2121_phaserfx2", NULL},
    {"RingMod", "RING MOD", "p2105_ringmodfx1", "p2122_ringmodfx2", NULL},
    {"Tremolo", "TREMOLO", "p2106_tremolofx1", "p2123_tremolofx2", NULL},
    {"AutoPan", "AUTO PAN", "p2107_autopanfx1", "p2124_autopanfx2", NULL},
    {"AutoWah", "AUTO WAH", "p2108_autowahfx1", "p2125_autowahfx2", "p2125_autowahx2_on"},
    {"FxType_Distortion", "DISTORTION", "p2109_distortionfx1", "p2126_distortionfx2", NULL},
    {"FxType_LoFi", "LO-FI", "p2110_lofifx1", "p2127_lofifx2", NULL},
    {"FxType_InsertDelay", "DELAY", "p2111_delayfx1", "p2128_delayfx2", NULL},
    {"Reverb", "REVERB", "p2112_reverbfx1", "p2129_reverbfx2", NULL},
    {"FxType_2BandEQ", "2BAND EQ", "p2113_2poleeqfx1", "p2130_2poleeqfx2", NULL},
    {"FxType_MultiModeFilter", "FILTER", "p2114_filterfx1", "p2131_filterfx2", NULL},
    {"FxType_Compressor", "COMPRESSOR", "p2115_compressorfx1", "p2132_compressorfx2", NULL},
    {"FxType_Limiter", "LIMITER", "p2116_limiterfx1", "p2133_limiterfx2", NULL},
    {"FxType_Ducker", "DUCKER", "p2117_duckerfx1", "p2134_duckerfx2", NULL},
};

int trackmenu_fx_index(const char *t)
{
    int i;
    if (!t || !t[0]) return 0;
    for (i = 0; i < TM_FX_TYPES; i++) if (!strcmp(t, FX[i].type)) return i;
    if (!strcmp(t, "Delay")) return 10;                  /* send-FX spelling */
    if (!strcmp(t, "Sp16Limiter")) return 15;            /* [merge] our LIMITER (not stock's FxType_Limiter name) */
    return 0;
}

const char *trackmenu_fx_name(int i) { return i >= 0 && i < TM_FX_TYPES ? FX[i].name : "NONE"; }

const char *trackmenu_fx_label(int slot, int i, int on)
{
    static char b[4][40];
    static int k;
    char *o = b[k++ & 3];
    if (i < 0 || i >= TM_FX_TYPES) i = 0;
    if (slot == 1 && on && FX[i].fx2on) return FX[i].fx2on;
    /* FX3 has no stock pictures: until our own exist it shows FX2's (the page says which slot in its title) */
    snprintf(o, 40, "%s_%s", slot == 0 ? FX[i].fx1 : FX[i].fx2, on ? "on" : "off");
    return o;
}

/* the tile icon: p5119_fxicon1 (NONE, verified on the stock screen), p5120_fxicon2, then p5123_fxicon3 ..
 * p5137_fxicon17 (p5121 / p5122 are stateless copies of 1 / 2), assumed in the order of the label table
 * (UNVERIFIED for every type but NONE) */
static const char *fx_icon(int i, const char **state)
{
    static char b[4][32];
    static int k;
    char *o = b[k++ & 3];
    if (i < 0 || i >= TM_FX_TYPES) i = 0;
    snprintf(o, 32, "p%04d_fxicon%d", i < 2 ? 5119 + i : 5121 + i, i + 1);
    *state = "1nrm";
    return o;
}

/* ---- geometry (LS_L_300 / LS_L_112 at 18,36) ---- */
static const int TILE[TM_FOCUS_COUNT][4] = {
    {566, 118, 100, 50}, {672, 118, 100, 50}, {28, 188, 126, 96}, {168, 188, 126, 96},
    {308, 188, 126, 96}, {448, 188, 126, 96}, {672, 188, 100, 96}, {28, 310, 744, 62},
    {308, 256, 266, 28},                                    /* [fxframe] TM_FX3: its row (nfx == 3) */
    {588, 188, 52, 96},                                     /* [mixtile] TM_MIXER: LS_L_300 f_1_p2520_mixer's box */
    {448, 188, 126, 28}, {448, 222, 126, 28}, {448, 256, 126, 28},    /* [midifx] TM_MFX1..3: rows in the empty cell */
    {308, 260, 266, 22},                                    /* [plugintype] TM_PLUGFX: the PLUGIN hub's fourth row */
    {672, 238, 100, 46}};                                   /* [modmatrix] TM_MOD: the LFO cell's lower half (mod_split) */
/* [modmatrix] split cell: LFO on top (672,188 100x46), MOD below (TILE[TM_MOD]) */
static const int LFO_HALF[4] = {672, 188, 100, 46};
/* [fxtiles] layout B (user 2026-12-14, mockup B): on a sample track with the LFO / MOD cell, the three FX slots are tall
 * 70 x 96 tiles (308 / 384 / 460), the MIXER moves to 542, and LFO / MOD are 166 wide at 606 (room for an LFO 2 later).
 * g_tiles = the layout of the model last walked / hit / set (functions without a model read it). */
static int g_tiles;
void trackmenu_layout(const trackmenu_model_t *m) { g_tiles = m && m->mod_split && m->kind == 0 && !m->plugin_track; }
int trackmenu_fx_tiles(void) { return g_tiles; }
static const int LFO_B[4] = {606, 188, 166, 46}, MOD_B[4] = {606, 238, 166, 46};
static const int *lfo_half(void) { return g_tiles ? LFO_B : LFO_HALF; }
static const int *mod_tile(void) { static const int A[4] = {672, 238, 100, 46}; return g_tiles ? MOD_B : A; }

/* [midifx] the MIDI FX rows: the FX rows' 28 px at a 34 px pitch, in the MIDI hub's empty 126 x 96 cell */
int trackmenu_mfx_slot(int f) { return f == TM_MFX1 ? 0 : f == TM_MFX2 ? 1 : f == TM_MFX3 ? 2 : -1; }
int trackmenu_mfx_focus(int s) { return s == 0 ? TM_MFX1 : s == 1 ? TM_MFX2 : s == 2 ? TM_MFX3 : TM_NONE; }
int trackmenu_mfx_row_bounds(int s, int *x, int *y, int *w, int *h)
{
    if (s < 0 || s > 2) return 0;
    *x = 448; *y = 188 + 34 * s; *w = 126; *h = 28;
    return 1;
}

/* [fxframe] three FX rows (nfx == 3) */
static const int ROW_X = 308, ROW_Y = 188, ROW_W = 266, ROW_H = 28, ROW_PITCH = 34;
int trackmenu_fx_slot(int f) { return f == TM_FX1 ? 0 : f == TM_FX2 ? 1 : f == TM_FX3 ? 2 : -1; }
int trackmenu_fx_focus(int s) { return s == 0 ? TM_FX1 : s == 1 ? TM_FX2 : s == 2 ? TM_FX3 : TM_NONE; }
int trackmenu_fx_row_bounds(int s, int *x, int *y, int *w, int *h)
{
    if (s < 0 || s > 2) return 0;
    if (g_tiles) { *x = 308 + 76 * s; *y = 188; *w = 70; *h = 96; return 1; }   /* [fxtiles] */
    *x = ROW_X; *y = ROW_Y + s * ROW_PITCH; *w = ROW_W; *h = ROW_H;
    return 1;
}

static int in(int x, int y, int bx, int by, int bw, int bh) { return sp16_in(x, y, bx, by, bw, bh); }   /* [touch2] records the rect */

/* [plugintype] the PLUGIN hub's rows: FX1 / FX2 / FX3 / PLUGIN FX, 22 px at a 24 px pitch (4 x 24 - 2 = the 94 px of the
 * FX block; the CC rows' 21 / 25 look), the 16 px row icon as the CC rows */
static const int PROW_H = 22, PROW_PITCH = 24, PICON_S = 16;
int trackmenu_row_bounds(const trackmenu_model_t *m, int s, int *x, int *y, int *w, int *h)
{
    if (!m || !m->plugin_track) return trackmenu_fx_row_bounds(s, x, y, w, h);
    if (s < 0 || s > 3) return 0;
    *x = ROW_X; *y = ROW_Y + s * PROW_PITCH; *w = ROW_W; *h = PROW_H;
    return 1;
}
static int plug_tile_shown(const trackmenu_model_t *m, int f)    /* [plugintype] what the PLUGIN hub shows / hits */
{
    if (f == TM_BROWSE || f == TM_SAMPLING || trackmenu_mfx_slot(f) >= 0) return 0;
    if (f == TM_MOD) return 0;                                      /* [modmatrix] sample tracks only */
    if ((f == TM_PLAYBACK || f == TM_AMP) && m->plug_inert) return 0;
    if (f == TM_PLUGFX && m->plugfx_hide) return 0;                 /* [package] */
    return 1;
}

/* [ccrows] MIDI / AS-1: four CC rows over the CC1 + CC2 tiles (168..434 x 188..284; 21 px rows at a 25 px pitch: the FX
 * rows' 28 / 34 do not fit four times in the tile height) */
static const int CCROW_X = 168, CCROW_Y = 188, CCROW_W = 266, CCROW_H = 21, CCROW_PITCH = 25;
int trackmenu_cc_focus(int page) { return page == 1 ? TM_AMP : page == 2 ? TM_FX1 : page == 3 ? TM_FX2 : page == 4 ? TM_FX3 : TM_NONE; }
int trackmenu_cc_page(int f) { return f == TM_AMP ? 1 : f == TM_FX1 ? 2 : f == TM_FX2 ? 3 : f == TM_FX3 ? 4 : 0; }
int trackmenu_cc_row_bounds(int page, int *x, int *y, int *w, int *h)
{
    if (page < 1 || page > 4) return 0;
    *x = CCROW_X; *y = CCROW_Y + (page - 1) * CCROW_PITCH; *w = CCROW_W; *h = CCROW_H;
    return 1;
}

int trackmenu_tile_bounds(int f, int *x, int *y, int *w, int *h)
{
    if (f < 0 || f >= TM_FOCUS_COUNT) return 0;
    if (f == TM_FX3) return trackmenu_fx_row_bounds(2, x, y, w, h);     /* [fxframe] */
    if (f == TM_MOD) { const int *r = mod_tile(); *x = r[0]; *y = r[1]; *w = r[2]; *h = r[3]; return 1; }   /* [fxtiles] */
    if (f == TM_MIXER && g_tiles) { *x = 542; *y = 188; *w = 52; *h = 96; return 1; }
    *x = TILE[f][0]; *y = TILE[f][1]; *w = TILE[f][2]; *h = TILE[f][3];
    return 1;
}

int trackmenu_tile_bounds_m(const trackmenu_model_t *m, int f, int *x, int *y, int *w, int *h)
{
    if (f < 0 || f >= TM_FOCUS_COUNT) return 0;
    trackmenu_layout(m);                                              /* [fxtiles] */
    if (m && m->plugin_track) {                                       /* [plugintype] */
        if (!plug_tile_shown(m, f)) return 0;
        if (f == TM_PLUGFX) return trackmenu_row_bounds(m, 3, x, y, w, h);
        if (trackmenu_fx_slot(f) >= 0) return trackmenu_row_bounds(m, trackmenu_fx_slot(f), x, y, w, h);
        return trackmenu_tile_bounds(f, x, y, w, h);
    }
    if (f == TM_PLUGFX) return 0;
    if (f == TM_MOD) { if (!m || !m->mod_split) return 0; return trackmenu_tile_bounds(f, x, y, w, h); }   /* [modmatrix] */
    if (f == TM_LFO && m && m->mod_split) { const int *r = lfo_half(); *x = r[0]; *y = r[1]; *w = r[2]; *h = r[3]; return 1; }
    if (trackmenu_mfx_slot(f) >= 0) return m && m->mfx_rows ? trackmenu_mfx_row_bounds(trackmenu_mfx_slot(f), x, y, w, h) : 0;
    if (m && m->kind >= 2 && trackmenu_cc_page(f)) return trackmenu_cc_row_bounds(trackmenu_cc_page(f), x, y, w, h);
    if (m && m->nfx >= 3 && m->kind < 2 && trackmenu_fx_slot(f) >= 0) return trackmenu_fx_row_bounds(trackmenu_fx_slot(f), x, y, w, h);
    return trackmenu_tile_bounds(f, x, y, w, h);
}

/* [bugfix] was tracks::tileBox (TrackShared.h): it fell through to trackmenu_tile_bounds for TM_LFO, the unsplit 96 px
 * tile, whose centre is the 4 px gap between the LFO and MOD halves, so a selector push hit nothing */
int trackmenu_focus_box(const trackmenu_model_t *m, int f, int *x, int *y, int *w, int *h)
{
    *x = *y = *w = *h = 0;
    if (m->plugin_track) return trackmenu_tile_bounds_m(m, f, x, y, w, h);                                   /* [plugintype] */
    if (trackmenu_mfx_slot(f) >= 0) return trackmenu_mfx_row_bounds(trackmenu_mfx_slot(f), x, y, w, h);      /* [midifx] */
    if (m->kind >= 2 && trackmenu_cc_page(f)) return trackmenu_cc_row_bounds(trackmenu_cc_page(f), x, y, w, h);
    if (m->nfx >= 3 && m->kind < 2 && trackmenu_fx_slot(f) >= 0) return trackmenu_fx_row_bounds(trackmenu_fx_slot(f), x, y, w, h);
    if (f == TM_LFO && m->mod_split) return trackmenu_tile_bounds_m(m, f, x, y, w, h);                       /* [modmatrix] */
    return trackmenu_tile_bounds(f, x, y, w, h);
}

int trackmenu_hit(const trackmenu_model_t *m, int x, int y)
{
    int f;
    trackmenu_layout(m);                                              /* [fxtiles] */
    if (m->plugin_track) {                                             /* [plugintype] the PLUGIN hub's own tiles */
        for (f = 0; f < TM_FOCUS_COUNT; f++) {
            int bx, by, bw, bh;
            if (trackmenu_tile_bounds_m(m, f, &bx, &by, &bw, &bh) && in(x, y, bx, by, bw, bh)) return f;
        }
        return TM_NONE;
    }
    for (f = 0; f < TM_FOCUS_COUNT; f++) {
        if (f == TM_PLUGFX) continue;                                  /* [plugintype] PLUGIN hub only */
        if (f == TM_FX2 && m->nfx < 2) continue;
        if (trackmenu_mfx_slot(f) >= 0 && !m->mfx_rows) continue;             /* [midifx] */
        if (m->kind >= 2 && f == TM_BROWSE) continue;                    /* [tracktypes] MIDI hub */
        if (m->kind >= 2 && trackmenu_cc_page(f)) {                       /* [ccrows] CC1..CC4 rows */
            int rx, ry, rw, rh;
            trackmenu_cc_row_bounds(trackmenu_cc_page(f), &rx, &ry, &rw, &rh);
            if (in(x, y, rx, ry, rw, rh)) return f;
            continue;
        }
        if (m->kind == 1 && (f == TM_BROWSE || f == TM_PLAYBACK || f == TM_AMP || f == TM_SEQUENCE)) continue;   /* THRU */
        if (m->nfx >= 3 && trackmenu_fx_slot(f) >= 0) {             /* [fxframe] rows */
            int rx, ry, rw, rh;
            trackmenu_fx_row_bounds(trackmenu_fx_slot(f), &rx, &ry, &rw, &rh);
            if (in(x, y, rx, ry, rw, rh)) return f;
            continue;
        }
        if (f == TM_FX3) continue;
        if (f == TM_MOD && !m->mod_split) continue;                          /* [modmatrix] */
        if (f == TM_LFO && m->mod_split) { const int *r = lfo_half(); if (in(x, y, r[0], r[1], r[2], r[3])) return f; continue; }
        if (f == TM_MOD || f == TM_MIXER) { int bx, by, bw, bh; trackmenu_tile_bounds(f, &bx, &by, &bw, &bh); if (in(x, y, bx, by, bw, bh)) return f; continue; }   /* [fxtiles] */
        if (in(x, y, TILE[f][0], TILE[f][1], TILE[f][2], TILE[f][3])) return f;
    }
    return TM_NONE;
}
int trackmenu_hit_back(int x, int y) { return in(x, y, 18, 36, 71, 50); }
int trackmenu_hit_tracktype(int x, int y) { return in(x, y, 18 + 486, 36, 136, 50); }
/* [motionswitch] the free strip between the tiles and SEQUENCE, the same place on every track type; the touch zone takes
 * the right end of SEQUENCE's title too (a finger is wider than the button; the tile's picture stays the tile's) */
int trackmenu_hit_motionrec(const trackmenu_model_t *m, int x, int y) { return m->motion_rec && x >= 622 && x < 790 && y >= 284 && y < 324; }
int trackmenu_hit_bypass(int x, int y) { return in(x, y, 18 + 628, 36, 136, 50); }
int trackmenu_hit_typebtn(const trackmenu_model_t *m, int x, int y)      /* [tracktypes] */
{
    if (m->kind >= 2) {
        if (in(x, y, 354, 118, 100, 50)) return 1;
        if (in(x, y, 460, 118, 100, 50)) return 2;
        if (in(x, y, 566, 118, 100, 50)) return 3;
        if (in(x, y, 672, 118, 100, 50)) return 5;          /* [miditracks] SET SCALE (stock: opens the MIDI SET SCALE) */
        if (m->kind == 2 && m->synth && in(x, y, 248, 118, 100, 50)) return 7;   /* [synthpick] SYNTH */
        if (m->kind == 2 && m->notes_to && in(x, y, 142, 118, 100, 50)) return 8;   /* [multitrack] NOTES TO */
    }
    if (m->kind == 1 && in(x, y, 566, 118, 100, 50)) return 4;
    if (m->plugin_track && in(x, y, TM_SELPLUG_X, TM_SELPLUG_Y, TM_SELPLUG_W, TM_SELPLUG_H)) return 6;   /* [plugintype] */
    return 0;
}

/* ---- draw helpers ---- */
static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}

static void image(emit_fn emit, void *ectx, const char *name, int x, int y)
{
    draw_op_t o;
    image_t *im = skin_picture(name);
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100;
    emit(ectx, &o);
}

static uint32_t scale(uint32_t c, int pct)
{
    return 0xff000000u | ((c >> 16 & 255) * pct / 100) << 16 | ((c >> 8 & 255) * pct / 100) << 8 | (c & 255) * pct / 100;
}

typedef struct { trackmenu_model_t *m; int header, block, dock, pass; } walk_ctx;   /* pass 0 backgrounds, 1 the rest */

static uint32_t track_color(const trackmenu_model_t *m) { return m->home->track[m->home->selected].color; }

/* [tracktypes] LS_L_300 parts a THRU / MIDI block does not show (and the strip text: MIDI CH.n / THRU source) */
static int hide_for_kind(trackmenu_model_t *m, const part_t *p, choice_t *ch)
{
    const char *k = p->key;
    if (PM_HAS(k, "p1038_tsoff") || PM_HAS(k, "p1034_trigger") || PM_HAS(k, "padindicatorc") || PM_HAS(k, "padindicatorr"))
        return 1;
    if (PM_HAS(k, "tmbrowse") || PM_HAS(k, "lfoarrow") || !strcmp(k, "bt_1_p0005_padbtn")) return 1;
    if (p->kind == P_TEXT) {
        static char b[64];
        if (m->kind >= 2) {
            if (m->midi_ch > 0) snprintf(b, sizeof b, "MIDI CH.%d", m->midi_ch); else snprintf(b, sizeof b, "MIDI CH.OFF");
            if (m->kind == 3 && m->preset && m->preset[0])                  /* [miditracks] "MIDI CH.2 LD JustifiedAncient" */
                snprintf(b + strlen(b), sizeof b - strlen(b), " %s", m->preset);
            if (m->kind == 2 && m->route[0]) snprintf(b, sizeof b, "%s", m->route);   /* [multitrack] "T1 CH.2" */
            /* [uipolish] stock tt_midi / tt_as1: ink 148..162 (was 3 px low at 20 / base 21) */
            ch->text = b; ch->text_size = 21; ch->text_xscale = 86; ch->text_base = 19; ch->text_inset = 5;
            ch->text_align = 0; ch->text_color = m->kind == 2 && m->route[0] && m->notes_to_dead ? 0xff5a6973u : 0xffced3deu;
            return 0;
        }
        return 1;                                         /* THRU: walk_thru draws SOURCE : LINE IN */
    }
    if (m->kind == 1) {
        if (PM_HAS(k, "tmplayback") || PM_HAS(k, "tmampenvelope") || PM_HAS(k, "tmsequence") || PM_HAS(k, "scalenum")
            || PM_HAS(k, "seqarrow")) return 1;
        if (PM_HAS(k, "p0025_parambase") && (p->index == 1 || p->index == 2 || p->index == 6)) return 1;
        if (p->kind == P_DS && (p->color == 111 || p->color == 112)) return 1;
        return 0;
    }
    /* MIDI / AS-1 */
    if (PM_HAS(k, "tmsamplingedit") || PM_HAS(k, "tmplayback") || PM_HAS(k, "tmampenvelope") || PM_HAS(k, "chorusfx1")
        || PM_HAS(k, "cohrusfx2") || PM_HAS(k, "fxicon1")) return 1;
    if (PM_HAS(k, "p0025_parambase") && (p->index == 2 || p->index == 3 || p->index == 4)) return 1;   /* [ccrows] 2 / 3 */
    if (!strcmp(k, "bt_4_p0005_padbtn") || !strcmp(k, "bt_5_p0005_padbtn")) return 1;   /* [ccrows] CC1 / CC2 tiles: rows */
    if (p->kind == P_DS && p->color == 41 && p->x == 435) return 1;
    return 0;
}

/* ---- part rules ---- */
static void decide(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    walk_ctx *w = vctx;
    trackmenu_model_t *m = w->m;
    home_model_t *h = m->home;
    const track_view_t *tv = &h->track[h->selected];
    const char *k = p->key;
    const int t = h->selected + 1;

    /* status bar: HOME > TRACK MENU */
    if (PM_HAS(path, "/ref_1_L_100/")) {
        if (!w->header) { ch->show = 0; return; }
        if (PM_HAS(k, "titlehome")) { ch->state = "off"; return; }
        if (!strcmp(k, "f_1_p0051_titlejoint")) return;
        if (PM_HAS(k, "titletrackmenu")) { if (m->title_pic) ch->show = 0; else ch->state = m->crumb_text ? "off" : "on"; return; }
        if (PM_HAS(k, "_title") && !PM_HAS(k, "titlebase")) { ch->show = 0; return; }
        home_decide(h, path, p, ch);
        return;
    }
    if (PM_HAS(path, "/ref_1_L_112/")) {
        if (!w->header) { ch->show = 0; return; }
        if (PM_HAS(path, "/ref_1_L_110_1/")) {                 /* the BPM .. BAR:BEAT:STEP part of the HOME header */
            if (PM_HAS(k, "projecticon") || PM_HAS(k, "tracksettingicon") || PM_HAS(k, "mixericon") || PM_HAS(k, "songicon")
                || PM_HAS(k, "utilityicon") || (PM_HAS(k, "p0016_trsptbtn") && strncmp(k, "bt_1_", 5))) { ch->show = 0; return; }
            home_decide(h, path, p, ch);
            return;
        }
        if (m->hide_tracktype && (!strcmp(k, "bt_2_p0001_genbtn") || PM_HAS(k, "p0025_parambase") || PM_HAS(k, "p0187_tracktype"))) { ch->show = 0; return; }   /* [plughdr] */
        if (PM_HAS(k, "p0169_sample")) { ch->show = 0; return; }   /* [tracktypes] walk_typename (centred, + AS-1) */
        if (PM_HAS(k, "p0021_indicator")) { ch->state = m->bypass_mode ? "on" : "off"; return; }
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) {                       /* hub dock: the empty base only */
        if (!w->dock) { ch->show = 0; return; }
        if (!PM_HAS(k, "parameterbase_2")) ch->show = 0;
        return;
    }
    if (p->kind == P_REF) {
        if (w->pass == 0) { ch->show = 0; return; }
        if (!strcmp(p->pic, "100") || !strcmp(p->pic, "112")) { if (!w->header) ch->show = 0; return; }
        if (!strcmp(p->pic, "120")) { if (!w->dock) ch->show = 0; return; }
        return;
    }
    if (!w->block) { ch->show = 0; return; }
    /* stock draws the button / box backgrounds first, everything else over them (list order alone would hide the
     * FX icons and the SEQUENCE numbers under their boxes); the 描画 lines are drawn by walk_lines() */
    {
        const int bg = p->kind == P_BT || PM_HAS(k, "p0025_parambase");
        if (bg != (w->pass == 0)) { ch->show = 0; return; }
        if (p->kind == P_DS || p->kind == P_DF) { ch->show = 0; return; }
    }
    if (PM_HAS(k, "p0221_trackframe")) { ch->tint = track_color(m); return; }
    if (PM_HAS(k, "p2520_mixer")) { ch->show = 0; return; }       /* [mixtile] walk_mixer_tile draws the tile */
    if (m->kind && hide_for_kind(m, p, ch)) { ch->show = 0; return; }       /* [tracktypes] THRU / MIDI blocks */
    if (m->plugin_track) {                       /* [plugintype] no sample tiles: walk_plugin draws the name row and tiles */
        if (p->kind == P_TEXT || PM_HAS(k, "tmbrowse") || PM_HAS(k, "tmsamplingedit") || PM_HAS(k, "tmplayback")
            || PM_HAS(k, "tmampenvelope") || !strcmp(k, "bt_1_p0005_padbtn") || !strcmp(k, "bt_2_p0005_padbtn")) { ch->show = 0; return; }
    }
    if (m->kind >= 2 && p->kind == P_TEXT) return;     /* [miditracks] hide_for_kind's "MIDI CH.n [AS-1 program]" stays */

    /* the track's tile strip (same rules as a HOME tile) */
    if (p->kind == P_TEXT) {
        ch->text = tv->name; ch->text_size = NAME_SIZE; ch->text_xscale = NAME_XSCALE; ch->text_base = NAME_BASE;
        ch->text_inset = NAME_INSET; ch->text_align = 0; ch->text_color = 0xffffffffu;
        return;
    }
    if (PM_HAS(k, "_p1011_padno1")) { static char b[24]; snprintf(b, sizeof b, "p%04d_padno%d", 1010 + t, t); ch->pic = b; return; }
    if (m->plugin_track && (PM_HAS(k, "_p1031_smpl") || PM_HAS(k, "p1038_tsoff") || PM_HAS(k, "p1034_trigger")
                            || PM_HAS(k, "padindicatorc") || PM_HAS(k, "padindicatorr"))) {
        ch->show = 0; return;                    /* [uipolish] A4: a PLUGIN track has no sample badges (walk_plugin_badge) */
    }
    if (PM_HAS(k, "_p1031_smpl")) { ch->pic = tv->type == 1 ? "p1032_thru" : tv->type == 2 ? "p1033_midi" : "p1031_smpl"; return; }
    if (PM_HAS(k, "_p1038_tsoff")) {
        if (tv->ts >= 3) { ch->show = 0; return; }            /* [grain] GRN / [wave] WAV: home_walk_ts after the walk */
        ch->pic = tv->ts == 1 ? "p1039_tsrsmpl" : tv->ts == 2 ? "p1040_tsmtmp" : "p1038_tsoff"; return;
    }
    if (PM_HAS(k, "_p1034_trigger")) {
        ch->pic = tv->gate ? (tv->loop ? "p1037_gateloop" : "p1035_gate") : (tv->loop ? "p1036_triggerloop" : "p1034_trigger");
        return;
    }
    if (PM_HAS(k, "padindicatorc")) { ch->tint = tv->ts ? tv->color : 0xff818181; return; }   /* stock screen: 102 grey */
    if (PM_HAS(k, "padindicator")) { ch->tint = tv->color; return; }
    if (PM_HAS(k, "p0242_trackborder")) { ch->tint = scale(tv->color, 50); return; }   /* [uipolish] stock: half (91,20,15 red, after the veil) */
    if (PM_HAS(k, "scalenum")) { ch->tint = 0xff738592; return; }  /* measured grey-blue */

    /* [modmatrix] split LFO cell: its stock tile, label and picture box are drawn by walk_mod_split */
    if (m->mod_split && (!strcmp(k, "bt_7_p0005_padbtn") || PM_HAS(k, "o_1_p2005_tmlfo") || !strcmp(k, "ft_5_p0025_parambase"))) {
        ch->show = 0; return;
    }
    /* chain tiles */
    if (PM_HAS(k, "p0005_padbtn")) {
        const int f = p->index - 1;
        if (f == TM_FX2 && m->nfx < 2) { ch->show = 0; return; }
        if (m->nfx >= 3 && (f == TM_FX1 || f == TM_FX2)) { ch->show = 0; return; }   /* [fxframe] rows instead */
        ch->state = f == TM_SEQUENCE && m->seq_lock ? "2slc" : f == m->focus ? "3fcs" : "1nrm";   /* [tidy3] */
        if (m->kind >= 2 && f == TM_FX2) ch->state = "1nrm";       /* [ccrows] the empty cell; TM_FX2 = the CC3 row */
        if (m->kind >= 2 && f == TM_FX2 && m->mfx_rows) ch->show = 0;   /* [midifx] the MIDI FX rows instead */
        return;
    }
    if (m->nfx >= 3 && (PM_HAS(k, "p2102_chorusfx1") || PM_HAS(k, "p2119_cohrusfx2") || PM_HAS(k, "p5119_fxicon1"))) { ch->show = 0; return; }   /* [fxframe] */
    if (PM_HAS(k, "p2102_chorusfx1")) { ch->pic = trackmenu_fx_label(0, m->fx_type[0], 1); ch->state = NULL; return; }
    if (PM_HAS(k, "p2119_cohrusfx2")) {
        if (m->nfx < 2) { ch->show = 0; return; }
        ch->pic = trackmenu_fx_label(1, m->fx_type[1], 1); ch->state = NULL; return;
    }
    if (PM_HAS(k, "p5119_fxicon1")) {
        const int s = p->index - 1;
        if (s >= m->nfx) { ch->show = 0; return; }
        ch->pic = fx_icon(m->fx_type[s], &ch->state);
        if (m->bypass_fx[s]) ch->opacity = 35;
        return;
    }
    if (p->kind == P_O && (PM_HAS(k, "p2001_") || PM_HAS(k, "p2002_") || PM_HAS(k, "p2005_") || PM_HAS(k, "p2007_")
                           || PM_HAS(k, "p2008_") || PM_HAS(k, "p2012_"))) { ch->state = "on"; return; }
    /* not in stock's idle screen: LFO routing lines/arrows (shown when the LFO has a destination: walk_lfo_arrows), sequence
     * shift arrows and the step-number boxes */
    if (PM_HAS(k, "p2051_lfoarrow") || (p->kind == P_DS && p->color == 42) || PM_HAS(k, "seqarrow")
        || (p->kind == P_DF && p->color == 131)) { ch->show = 0; return; }
}

/* ---- thumbnails (LS_L_300 da_1 parts: "c051~c066 overlay") ---- */
static void walk_thumbs(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t col = track_color(m), base = skin_color(131);
    int x, i;
    /* PLAYBACK: the sample's peaks around a centre line, 45,229 92x37 */
    if (m->kind == 0 && m->nwave > 0 && m->wl) {   /* [wavelook] */
        wl_lane_t L; L.y = 0; L.h = 37; L.col = m->twave; L.gain = m->tgain > 0.0f ? m->tgain : 1.0f;   /* [pbplay] */
        m->wl(WLS_TM_THUMB, 45, 229, TM_WAVE_N, 37, &L, 1, m->bypass_play ? scale(col, 40) : col, emit, ectx);
    } else
    if (m->kind == 0 && m->nwave > 0 && m->wminmax) {
        /*
         * one column = min .. max of the right channel (stereo) / the channel (mono), int8 levels x 37 / 256 per step,
         * +-0.3 px; ours fills whole pixels (JUCE's fractional edges UNVERIFIED) */
        const float mid = 229.0f + 18.5f, k = 37.0f * 127.0f / 256.0f;
        for (x = 0; x < TM_WAVE_N && x < m->nwave; x++) {
            int a = (int)floorf(mid - m->wave[x] * k - 0.3f + 0.5f), b = (int)floorf(mid - m->wmin[x] * k + 0.3f + 0.5f);
            if (a < 229) a = 229;
            if (b > 229 + 37) b = 229 + 37;
            if (b <= a) b = a + 1;
            fill(emit, ectx, 45 + x, a, 1, b - a, m->bypass_play ? scale(col, 40) : col);
        }
    } else
    if (m->kind == 0 && m->nwave > 0) {
        const int cy = 229 + 18;
        for (x = 0; x < TM_WAVE_N && x < m->nwave; x++) {
            int a = (int)(m->wave[x] * 18.0f + 0.5f);
            if (a < 1) a = 1;
            fill(emit, ectx, 45 + x, cy - a, 1, 2 * a, m->bypass_play ? scale(col, 40) : col);
        }
    }
    /* AMP ENVELOPE: attack / hold / release over the c131 area, 185,229; full hold = 42 px wide (stock screen)
     * segment widths are our guess (UNVERIFIED) */
    if (m->kind == 0 && !m->plugin_track) {                   /* [tracktypes] SAMPLE only ([plugintype] not PLUGIN: KNOBS) */
        const int x0 = 185, y0 = 229, hgt = 37;
        const int wa = (int)(m->amp_attack * 24.0f + 0.5f), wh = (int)(m->amp_hold * 40.0f + 0.5f), wr = (int)(m->amp_release * 26.0f + 0.5f);
        const int wt = wa + wh + wr + 2;
        const uint32_t c = m->bypass_amp ? scale(col, 40) : col;
        /* [mod] DECAY as the engine plays it (option C, the default): after the attack ONE curve over hold + release =
         * the release fade x the decay curve (-60 dB toward SUSTAIN^2 over 41 px per full DECAY, index-linear like
         * 1.63's thumbnail k = 0.45 w), computed per column (1.63 drew 8 straight pieces); steep columns are joined so
         * the curve stays continuous at small widths */
        const float wd = m->amp_decay * 41.0f, sl = m->amp_sustain * m->amp_sustain;
        int ptop = 0;
        for (x = 0; x < wt; x++) {
            int top;
            const float dm = (wd > 0.0f && x > wa) ? sl + (1.0f - sl) * powf(0.001f, (float)(x - wa) / wd) : 1.0f;
            if (x < wa) top = hgt - 1 - (hgt - 1) * x / (wa ? wa : 1);
            else if (x < wa + wh + 1) top = wd > 0.0f ? (int)((hgt - 1) * (1.0f - dm) + 0.5f) : 0;
            else if (wd > 0.0f) top = (int)((hgt - 1) - (hgt - 1) * dm * (1.0f - (float)(x - wa - wh - 1) / (wr ? wr : 1)) + 0.5f);
            else top = (hgt - 1) * (x - wa - wh - 1) / (wr ? wr : 1);
            if (top > hgt - 1) top = hgt - 1;
            fill(emit, ectx, x0 + x, y0 + top, 1, hgt - top, base);
            if (wd > 0.0f && x > wa && x > 0 && top > ptop + 1)      /* [mod] steep decay: join the columns */
                fill(emit, ectx, x0 + x, y0 + ptop + 1, 1, top - ptop - 1, c);
            fill(emit, ectx, x0 + x, y0 + top, 1, 1, c);
            ptop = top;
        }
        fill(emit, ectx, x0, y0 + (wa ? hgt - 1 : 0), 1, wa ? 1 : hgt, c);            /* attack edge */
        if (!wr) fill(emit, ectx, x0 + wt - 2, y0, 2, hgt, c);                        /* release edge */
    }
    /* LFO: two periods of the wave over 684..760, centre y 248, amplitude 19, stock's sine peaks at x 693 / 731 */
    if (m->mod_split) { }                                     /* [modmatrix] walk_mod_split draws the half-size picture */
    else if (m->lfo_trace && !m->bypass_lfo) fxanim_lfo_trace(m->lfo_trace, col, emit, ectx);   /* [fxanim] live trace */
    else {
        const uint32_t c = m->bypass_lfo ? scale(col, 40) : col;
        int prev = 0;
        for (x = 0; x < 76; x++) {
            const float ph = (float)(x + 684) - 683.5f;           /* sine zero crossing (rising) */
            const float u = ph / 38.0f - (float)(int)(ph / 38.0f); /* 0..1 within a period */
            float v;
            int y;
            switch (m->lfo_type) {
            case 1: v = u < 0.25f ? 4 * u : u < 0.75f ? 2 - 4 * u : 4 * u - 4; break;
            case 2: v = u < 0.5f ? 2 * u : 2 * u - 2; break;
            case 3: v = u < 0.5f ? 1.0f : -1.0f; break;
            default: v = sinf(6.2831853f * u); break;
            }
            y = 248 - (int)lroundf(v * 19.0f);
            if (x && abs(y - prev) > 1) fill(emit, ectx, 684 + x, y < prev ? y : prev, 2, abs(y - prev) + 1, c);
            else fill(emit, ectx, 684 + x, y - 1, 2, 2, c);
            prev = y;
        }
    }
    /* SEQUENCE: [integrate] stock (tm_playback_sample.png, mt_note_locks.png): an "on" step is the LS_L_300 seqarrow01
     * triangle (15x18) in the track colour. [seqmarks] top y as the parts stock builds them: f_1_p5041 at 346 (stock
     * a fixed 40 px pitch (left x 93 + 40 i), the double seqarrow02 when RETRIGGER CNT >= 2, shifted by OFFSET */
    if (m->nsteps > 0 && m->kind != 1) {
        image_t *tri = skin_picture("p5041_seqarrow01"), *tri2 = skin_picture("p5043_seqarrow02");
        const int bar = m->strip_bar >= 0 && m->strip_bar < 16 ? m->strip_bar : 0;   /* [polylong] 16 bars */
        for (i = 0; i < 16; i++) {
            const int s = bar * 16 + i;
            image_t *im;
            uint32_t c;
            if (!m->steps[s]) continue;                                 /* [tidy3] past the length too (stock) */
            im = m->step_retrig[s] && tri2 ? tri2 : tri;
            c = trackmenu_step_color(col, m->step_shade[s]);
            if (m->step_out[s]) c = (c >> 2 & 0x3f3f3fu);                 /* [polylong] outside the track's loop */
            x = trackmenu_mark_x(i, m->step_off[s]);
            if (im) {
                draw_op_t o;
                memset(&o, 0, sizeof o);
                o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = im == tri2 ? 345 : 346; o.w = im->w; o.h = im->h; o.opacity = 100;
                o.tint = 0xff000000u | (c & 0xffffffu);
                emit(ectx, &o);
            } else fill(emit, ectx, x + 6, 343, 3, 19, c);
        }
        for (i = 0; i < 16; i++)                                        /* [motionrec] motion points under these steps */
            if (m->motion_mask >> i & 1u) fill(emit, ectx, trackmenu_mark_x(i, 0) - 12, 366, 40, 2, TM_MOTION_CYAN);
    }
}

/*
 * (OFFSET > 47: +39.1667, < -47 ... -39.1667, else OFFSET x 5/6 px; 48 OFFSET units = one step, the stepTriggerTime
 */
int trackmenu_mark_x(int idx, int offset)
{
    const float off = (float)offset;
    const float t = off > 47.0f ? 39.166664f : off > -47.0f ? off * 0.8333333f : -39.166664f;
    const float px = 58.0f + (float)idx * 40.0f + t;
    return 35 + (px > 910.0f ? 910 : px > 18.0f ? (int)px : 18);
}

/*
 */
uint32_t trackmenu_step_color(uint32_t col, int shade)
{
    static const uint32_t tab[16][3] = {
        { 0xe73429, 0xb06a64, 0x95211a }, { 0xe75921, 0xb07861, 0x953915 }, { 0xef7929, 0xb38564, 0x9a4e1a },
        { 0xef9221, 0xb38f61, 0x9a5e15 }, { 0xf7c329, 0xb6a364, 0xa07e1a }, { 0xdee742, 0xacb16e, 0x8f952a },
        { 0x9ce739, 0x92b16a, 0x659524 }, { 0x42e74a, 0x6eb171, 0x2a952f }, { 0x18e38c, 0x5daf8c, 0x0f935a },
        { 0x18cbd6, 0x5da6a9, 0x0f838a }, { 0x188ee7, 0x5d8eb0, 0x0f5c95 }, { 0x5265de, 0x747dac, 0x35418f },
        { 0x8455ef, 0x8877b3, 0x55379a }, { 0xce38ff, 0xa66bb9, 0x8524a5 }, { 0xef3cad, 0xb36d99, 0x9a2670 },
        { 0xef306b, 0xb3687e, 0x9a1f45 } };
    int k;
    if (shade <= 0 || shade > 2) return col;
    for (k = 0; k < 16; k++)
        if (tab[k][0] == (col & 0xffffffu)) return (col & 0xff000000u) | tab[k][shade];
    return col;                                          /* not a track colour: full */
}

/* the block's drawn lines (LS_L_300 "画像枠_描画": tile connectors c041, SEQUENCE ruler c111 / c112); LFO routing lines (c042) and step boxes (c131) only appear with an LFO destination / steps */
static void walk_lines(const trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    layout_t *l = skin_layout("300");
    int i;
    if (!l) return;
    for (i = l->n - 1; i >= 0; i--) {
        const part_t *p = &l->parts[i];
        if (p->kind != P_DS || (p->color != 41 && p->color != 111 && p->color != 112)) continue;
        if (m->kind == 1 && p->color != 41) continue;                       /* [tracktypes] THRU: no ruler */
        if (m->kind == 1 && (p->x == 155 || p->x == 295)) continue;          /* [uipolish] THRU: the empty boxes are not in the chain (tt_thru) */
        if (m->kind >= 2 && p->color == 41 && p->x == 295) continue;      /* [ccrows] rows */
        if (m->kind >= 2 && p->color == 41 && p->x == 435 && !m->mfx_rows) continue;   /* MIDI: no FX2 tile; [uipolish] the CC rows -> MIDI FX rows connector */
        if (m->nfx >= 3 && p->color == 41 && p->x == 435) continue;        /* [fxframe] FX1-FX2 connector: one row block */
        fill(emit, ectx, p->x, p->y, p->w, p->h, skin_color(p->color));
    }
    if (g_tiles) {                                                      /* [fxtiles] the chain FX1 - FX2 - FX3 - MIXER */
        fill(emit, ectx, 378, 235, 6, 2, skin_color(41));
        fill(emit, ectx, 454, 235, 6, 2, skin_color(41));
        fill(emit, ectx, 530, 235, 12, 2, skin_color(41));
    }
}

/* [fix163] LFO destination -> tile: a line from the LFO tile, along y 299 between the tiles and SEQUENCE, up to an arrow
 * under every tile a destination acts on (LS_L_300 ds c042 + p2051_lfoarrow; stock has one target, ours DEST 2 as well).
 * With the split LFO / MOD cell the line leaves the LFO half on its left, so it does not seem to come from MOD. Where FX1 -
 * FX3 are rows (THRU, MOD MATRIX off) only the lowest has free space below: the line goes up the gap beside the rows and
 * the arrow points at the row from the right. */
static void walk_lfo_arrows(const trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    const int cx[6] = {90, 230, g_tiles ? 343 : 370, g_tiles ? 419 : 510, g_tiles ? 495 : 0, g_tiles ? 568 : 614};
    const int rows = m->nfx >= 3 && !g_tiles, from = g_tiles ? 600 : 722, gap = 581, y = 299;
    const uint32_t col = skin_color(42);
    int i, x0 = from, top = y;
    if (!m->lfo_to || m->kind >= 2 || m->plugin_track) return;
    if (g_tiles) { fill(emit, ectx, from, 211, 6, 1, col); fill(emit, ectx, from, 211, 1, y - 211, col); }
    else fill(emit, ectx, from, 285, 1, y - 285, col);
    for (i = 0; i < 6; i++) {
        if (!(m->lfo_to >> i & 1)) continue;
        if (rows && i >= 2 && i <= 4) {
            int k, x, ry, w, h;
            trackmenu_fx_row_bounds(i - 2, &x, &ry, &w, &h);
            ry += h / 2;
            for (k = 0; k < 4; k++) fill(emit, ectx, x + w + 1 + k, ry - k, 1, 2 * k + 1, 0xffbec5cau);   /* p2051's grey */
            fill(emit, ectx, x + w + 5, ry, gap - (x + w + 5), 1, col);
            if (ry < top) top = ry;
            if (gap < x0) x0 = gap;
            continue;
        }
        if (!cx[i]) continue;
        fill(emit, ectx, cx[i], 295, 1, y - 295, col);
        image(emit, ectx, "p2051_lfoarrow", cx[i] - 4, 285);
        if (cx[i] < x0) x0 = cx[i];
    }
    if (top < y) fill(emit, ectx, gap, top, 1, y - top, col);
    fill(emit, ectx, x0, y, from - x0 + 1, 1, col);
}

/* [fxframe] the three FX rows: tile frame (focus = 3fcs), "FXn : NAME" label, bypassed rows dimmed (stock dims a
 * bypassed FX tile to ~30 %).
 * [fxanim] each row has its 22x22 icon left of the label (our 1.63 rows: icon at x 314, label from 344), and the label
 * is left-aligned text for every slot as 1.63 drew it: stock's FX1 / FX2 label pictures are centred in 112 px and
 * the long ones (DISTORTION from x +4, COMPRESSOR +6) would run into the icon. */
int trackmenu_fx_icon_bounds(int s, int *x, int *y, int *w, int *h)
{
    int rx, ry, rw, rh;
    if (!trackmenu_fx_row_bounds(s, &rx, &ry, &rw, &rh)) return 0;
    if (g_tiles) { *x = rx + (rw - 57) / 2; *y = ry + 23; *w = 57; *h = 57; return 1; }   /* [fxtiles] the 57 px icon */
    *x = rx + 6; *y = ry + (rh - FXA_S) / 2; *w = FXA_S; *h = FXA_S;
    return 1;
}
void trackmenu_lfo_box(int *x, int *y, int *w, int *h) { *x = 606; *y = 188; *w = 166; *h = 83; }   /* [modmatrix] [fxtiles] covers every LFO layout */

static const image_t *row_icon(const trackmenu_model_t *m, int s)
{
    if (m->fx_pic[s]) return fxanim_flush(m->fx_pic[s]);           /* [fxanim] rasterised here, inside paint */
    if (m->fx_kind[s] == FXA_TAPE || m->fx_src[s] || m->fx_fn[s]) return fxanim_rest(m->fx_src[s], m->fx_fn[s], m->fx_kind[s]);
    if (m->fx_name[s] && m->fx_name[s][0]) return NULL;           /* ours without an icon */
    return fxanim_rest(fxanim_stock_pic(m->fx_type[s]), NULL, FXA_STILL);
}

/* [fxtiles] layout B: the slot as a tall tile: "FX1" on top, the effect's own 57 px stock icon (as stock's FX tiles), or
 * for ours (no stock picture) the 22 px row icon (animated) centred, the name at the bottom; bypassed = dimmed */
static void walk_fx_tiles(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    int s;
    for (s = 0; s < m->nfx && s < 3; s++) {
        int x, y, w, h;
        const int f = trackmenu_fx_focus(s), ours = m->fx_name[s] && m->fx_name[s][0];
        char lab[8];
        draw_op_t o;
        trackmenu_fx_row_bounds(s, &x, &y, &w, &h);
        skin_sliced("p0005_padbtn", f == m->focus ? "3fcs" : "1nrm", x, y, w, h, emit, ectx);
        snprintf(lab, sizeof lab, "FX%d", s + 1);
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = lab; o.x = x; o.y = y + 19; o.w = w; o.h = 16; o.clip_y = y + 2; o.align = 1;
        o.size = 14; o.xscale = 92; o.argb = m->bypass_fx[s] ? 0xff5a6066u : 0xffffffffu;
        emit(ectx, &o);
        if (m->fx_pic[s] && !ours) {                                 /* [fxtiles] animating: the 57 px frame */
            const image_t *im = fxanim_flush(m->fx_pic[s]);
            memset(&o, 0, sizeof o);
            o.kind = OP_IMAGE; o.im = im; o.w = im->w; o.h = im->h; o.x = x + (w - im->w) / 2; o.y = y + 23; o.opacity = 100;
            emit(ectx, &o);
        } else if (!ours) {
            const char *st = NULL;
            const char *pn = fx_icon(m->fx_type[s], &st);
            char b[48];
            const image_t *im;
            snprintf(b, sizeof b, "%s_%s", pn, st ? st : "1nrm");
            im = skin_picture(b);
            if (!im) im = skin_picture(pn);
            if (im) {
                memset(&o, 0, sizeof o);
                o.kind = OP_IMAGE; o.im = im; o.w = im->w; o.h = im->h; o.x = x + (w - im->w) / 2; o.y = y + 23;
                o.opacity = m->bypass_fx[s] ? 35 : 100;
                emit(ectx, &o);
            }
        } else if (m->fx_src[s] || m->fx_fn[s] || m->fx_kind[s] == FXA_TAPE) {   /* ours, full size */
            const image_t *im = m->fx_pic[s] ? fxanim_flush(m->fx_pic[s]) : fxanim_rest57(m->fx_src[s], m->fx_fn[s], m->fx_kind[s]);
            if (im) {
                memset(&o, 0, sizeof o);
                o.kind = OP_IMAGE; o.im = im; o.w = im->w; o.h = im->h; o.x = x + (w - im->w) / 2; o.y = y + 23;
                o.opacity = m->bypass_fx[s] ? 35 : 100;
                emit(ectx, &o);
            }
        } else {
            const image_t *ic = row_icon(m, s);
            if (ic) {
                memset(&o, 0, sizeof o);
                o.kind = OP_IMAGE; o.im = ic; o.w = ic->w; o.h = ic->h; o.opacity = m->bypass_fx[s] ? 35 : 100;
                { int iw, ih; trackmenu_fx_icon_bounds(s, &o.x, &o.y, &iw, &ih); }
                emit(ectx, &o);
            }
        }
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = ours ? m->fx_name[s] : trackmenu_fx_name(m->fx_type[s]); o.x = x + 3; o.y = y + h - 8; o.w = w - 6; o.h = 12;
        o.clip_y = y + h - 20; o.align = 1; o.size = 10; o.xscale = 88; o.ellipsis = 1;
        o.argb = m->bypass_fx[s] ? 0xff3b4140u : 0xffaeb5bbu;
        emit(ectx, &o);
    }
}

static void walk_fx_rows(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    int s;
    if (g_tiles) { walk_fx_tiles(m, emit, ectx); return; }            /* [fxtiles] */
    for (s = 0; s < 3; s++) {
        int x, y, w, h;
        const int f = trackmenu_fx_focus(s);
        const image_t *ic = row_icon(m, s);
        char b[48];
        draw_op_t o;
        trackmenu_fx_row_bounds(s, &x, &y, &w, &h);
        skin_sliced("p0005_padbtn", f == m->focus ? "3fcs" : "1nrm", x, y, w, h, emit, ectx);
        memset(&o, 0, sizeof o);
        if (ic) {
            o.kind = OP_IMAGE; o.im = ic; o.w = ic->w; o.h = ic->h; o.opacity = m->bypass_fx[s] ? 35 : 100;
            { int iw, ih; trackmenu_fx_icon_bounds(s, &o.x, &o.y, &iw, &ih); }
            emit(ectx, &o);
            memset(&o, 0, sizeof o);
        }
        snprintf(b, sizeof b, "FX%d : %s", s + 1, m->fx_name[s] && m->fx_name[s][0] ? m->fx_name[s] : trackmenu_fx_name(m->fx_type[s]));
        o.kind = OP_TEXT; o.text = b; o.x = x + 31; o.y = y + 18; o.w = w - 40; o.h = h; o.clip_y = y;
        o.size = 12; o.xscale = 90; o.argb = m->bypass_fx[s] ? 0xff3b4140u : 0xffced3deu; o.ellipsis = 1;
        emit(ectx, &o);
    }
}

/* [uipolish] A4: a PLUGIN track's type badge: "PLUGIN" over the type box (51,119 42x15, tinted by the walk), in the
 * badge pictures' dark text; the TS / trigger badges are hidden (no sample) */
/* [assetsday] a colour as it ends up under the block's 21 % veil (below): the ground the OWN skins' contrast check needs
 * for text inside the block (the veil comes after it). DAY: the veil and the colour in the light palette. */
static uint32_t tm_veiled(uint32_t c)
{
    const uint32_t v = skin_day() ? skin_op_color(0x36000000u, 0) : 0x36000000u, a = v >> 24;
    int k;
    uint32_t o = 0xff000000u;
    if (skin_day()) c = skin_op_color(c, 0);
    for (k = 0; k < 3; k++) {
        const int sh = 16 - 8 * k;
        o |= (((c >> sh & 255) * (255 - a) + (v >> sh & 255) * a + 127) / 255) << sh;
    }
    return o;
}
static void walk_plugin_badge(emit_fn emit, void *ectx, uint32_t tint, int inst)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = inst ? "INST" : "PLUGIN"; o.x = 51; o.y = 132; o.w = 42;   /* [instruments] INST */ o.h = 15; o.clip_y = 119; o.size = 13; o.xscale = 74;
    o.align = 1; o.argb = 0xff101010u;
    if (tint) o.on = tm_veiled(tint);                  /* [assetsday] the tinted type box, veiled */
    emit(ectx, &o);
}

/* ---- [plugintype] the PLUGIN hub (see trackmenu.h plugin_track). Text sizes are the stock pictures': tile titles
 * 9 px caps (p2001_tmplayback_on ink rows 200..208), the name row as the MIDI hub's "MIDI CH.n" (21 px, ink 148..162). ---- */
static void ptext(emit_fn emit, void *ectx, const char *t, int x, int base, int w, int size, int xs, int align, uint32_t c)
{
    draw_op_t o;
    if (!t || !t[0] || w <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = t; o.x = x; o.y = base; o.w = w; o.h = size + 4; o.clip_y = base - size - 2;
    o.size = size; o.xscale = xs; o.align = align; o.argb = c; o.ellipsis = 1;
    emit(ectx, &o);
}
static int pwidth(const char *t, int size, int xs)          /* the text's width as the renderers set it (text.c) */
{
    int w;
    if (!t || !t[0]) return 0;
    text_set_xscale(xs);
    w = text_width(t, size);
    text_set_xscale(100);
    return w;
}
/* a 22 px row icon shrunk to 16 px (box filter, straight alpha), cached per source picture: the rows are 22 px high.
 * An entry is never rewritten (the renderers cache pictures by address): a full cache draws no icon. */
static const image_t *small_icon(const image_t *src)
{
    static struct { const image_t *src; image_t im; uint32_t px[16 * 16]; } c[64];
    static int n, used;
    static unsigned gen;                                /* [assetsday] a live set change: new source pictures, start over */
    int i, x, y;
    if (!src || !src->px || src->w <= 0 || src->h <= 0) return NULL;
    if (fxicon_of(src) >= 0) return fxicon_picture(fxicon_of(src), PICON_S, 0);   /* [fxicons3] drawn for 16 px */
    if (gen != skin_generation()) { gen = skin_generation(); n = 0; }
    for (i = 0; i < n; i++) if (c[i].src == src) return &c[i].im;
    if (n >= 64) return NULL;
    i = n++;
    if (i < used) skin_image_dirty(&c[i].im);           /* an entry rewritten: the renderers drop their copy */
    else used = i + 1;
    c[i].src = src; c[i].im.w = PICON_S; c[i].im.h = PICON_S; c[i].im.px = c[i].px;
    for (y = 0; y < PICON_S; y++)
        for (x = 0; x < PICON_S; x++) {
            float r = 0, g = 0, b = 0, a = 0, k = 0;
            int sx, sy;
            const int x0 = x * src->w / PICON_S, x1 = (x + 1) * src->w / PICON_S, y0 = y * src->h / PICON_S, y1 = (y + 1) * src->h / PICON_S;
            for (sy = y0; sy < (y1 > y0 ? y1 : y0 + 1); sy++)
                for (sx = x0; sx < (x1 > x0 ? x1 : x0 + 1); sx++) {
                    const uint32_t p = src->px[sy * src->w + sx];
                    const float pa = (p >> 24) / 255.0f;
                    r += (p >> 16 & 255) * pa; g += (p >> 8 & 255) * pa; b += (p & 255) * pa; a += pa; k += 1;
                }
            c[i].px[y * PICON_S + x] = a > 0 ? (uint32_t)(a / k * 255 + 0.5f) << 24 | (uint32_t)(r / a) << 16 | (uint32_t)(g / a) << 8 | (uint32_t)(b / a) : 0;
        }
    return &c[i].im;
}
/* the PLUGIN FX row icon: a plug (body, two prongs, cable) in stock's icon grey, 16 px, 4 x 4 supersampled */
static const image_t *plug_icon(void)
{
    static image_t im;
    static uint32_t px[16 * 16];
    static unsigned gen;                                /* [assetsday] the set's icon grey; rebuilt on a live set change */
    const uint32_t ic = skin_code_rgb(0xbdbec6u, 1);
    int x, y, had = im.px != NULL;
    if (im.px && gen == skin_generation()) return &im;
    gen = skin_generation();
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            int n = 0, i, j;
            for (j = 0; j < 4; j++)
                for (i = 0; i < 4; i++) {
                    const float sx = x + (i + 0.5f) / 4, sy = y + (j + 0.5f) / 4;
                    const int body = sx >= 3.5f && sx <= 12.5f && sy >= 5.0f && sy <= 11.0f;
                    const int prong = sy >= 1.0f && sy < 5.0f && ((sx >= 5.0f && sx <= 6.5f) || (sx >= 9.5f && sx <= 11.0f));
                    const int cable = sy > 11.0f && sy <= 15.0f && sx >= 7.0f && sx <= 9.0f;
                    if (body || prong || cable) n++;
                }
            px[y * 16 + x] = n ? (uint32_t)(n * 255 / 16) << 24 | ic : 0;
        }
    im.w = 16; im.h = 16; im.px = px;
    if (had) skin_image_dirty(&im);
    return &im;
}
static void walk_plugin(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    static const char *const BADGE[] = {NULL, NULL, "LOADING", "NOT FOUND", "BLOCKED", "FAILED"};
    const int inst = m->plugin_track == 2;                   /* [instruments] an INSTRUMENT track: engine words */
    const uint32_t col = track_color(m), BRIGHT = 0xffced3deu, GREY = 0xff84868cu, DIM = 0xff5a6973u;
    const int st = m->plug_state >= 0 && m->plug_state <= TM_PLUG_FAILED ? m->plug_state : TM_PLUG_NONE;
    const char *badge = inst && st == TM_PLUG_NOTFOUND ? "ENGINE MISSING" : BADGE[st];
    const int none = !m->plug_name[0];
    int s;
    /* name row: name, maker (small grey), state badge; all left of SELECT PLUGIN (x 556) */
    {
        const char *nm = none ? (inst ? "NO INSTRUMENT" : "NO PLUGIN") : m->plug_name;
        const int bw = badge ? pwidth(badge, 12, 90) + 12 : 0, mw = m->plug_maker[0] ? pwidth(m->plug_maker, 13, 90) : 0;
        int room = 556 - 33 - (mw ? mw + 10 : 0) - (bw ? bw + 10 : 0), nw = pwidth(nm, 21, 86), x;
        if (room < 120) room = 120;
        if (nw > room) nw = room;
        ptext(emit, ectx, nm, 33, 163, room, 21, 86, 0, none ? DIM : BRIGHT);   /* NOT FOUND / BLOCKED: the name kept (what to bring) */
        x = 33 + nw + 10;
        if (mw) { ptext(emit, ectx, m->plug_maker, x, 163, 556 - x, 13, 90, 0, GREY); x += mw + 10; }
        if (bw && x + bw <= 556) {
            fill(emit, ectx, x, 149, bw, 16, st == TM_PLUG_LOADING ? 0xff3a8fd9u : 0xffc99a2eu);
            {                                                /* [assetsday] its ground for the contrast check: veiled */
                draw_op_t o;
                memset(&o, 0, sizeof o);
                o.kind = OP_TEXT; o.text = badge; o.x = x; o.y = 162; o.w = bw; o.h = 16; o.clip_y = 162 - 14;
                o.size = 12; o.xscale = 90; o.align = 1; o.argb = 0xff101010u; o.ellipsis = 1;
                o.on = tm_veiled(st == TM_PLUG_LOADING ? 0xff3a8fd9u : 0xffc99a2eu);
                emit(ectx, &o);
            }
        }
    }
    /* SELECT PLUGIN: the skin's button, lamp lit while nothing is chosen (the next thing to do) */
    skin_sliced("p0001_genbtn", "1nrm", TM_SELPLUG_X, TM_SELPLUG_Y, TM_SELPLUG_W, TM_SELPLUG_H, emit, ectx);
    if (none) skin_sliced("p0021_indicator", "on", TM_SELPLUG_X + 6, TM_SELPLUG_Y + 5, TM_SELPLUG_W - 12, 4, emit, ectx);
    ptext(emit, ectx, inst ? "SELECT INSTRUMENT" : "SELECT PLUGIN", TM_SELPLUG_X, 147, TM_SELPLUG_W, 13, 100, 1, 0xffffffffu);
    /* SCREEN / KNOBS titles (the tile title pictures' 9 px caps, white: the block veil dims them as stock's) */
    ptext(emit, ectx, "SCREEN", 35, 209, 112, 13, 100, 1, 0xffffffffu);
    ptext(emit, ectx, "KNOBS", 175, 209, 112, 13, 100, 1, 0xffffffffu);
    /* SCREEN picture box 35,219 112x57 */
    if (st == TM_PLUG_UP && m->plug_thumb) {
        draw_op_t o;
        memset(&o, 0, sizeof o);
        o.kind = OP_IMAGE; o.im = m->plug_thumb; o.w = m->plug_thumb->w; o.h = m->plug_thumb->h; o.opacity = 100;
        o.x = 35 + (112 - o.w) / 2; o.y = 219 + (57 - o.h) / 2;
        emit(ectx, &o);
    } else if (st == TM_PLUG_UP) {                           /* stand-in: a screen outline with a track-colour line */
        const int x = 56, y = 231, w = 70, h = 33;
        const uint32_t fr = skin_color(83);
        fill(emit, ectx, x, y, w, 1, fr); fill(emit, ectx, x, y + h - 1, w, 1, fr);
        fill(emit, ectx, x, y, 1, h, fr); fill(emit, ectx, x + w - 1, y, 1, h, fr);
        fill(emit, ectx, x + 8, y + h / 2, w - 16, 2, col);
    } else if (st >= TM_PLUG_NOTFOUND)
        ptext(emit, ectx, st == TM_PLUG_NOTFOUND ? "NOT ON STICK" : "NOT LOADED", 35, 252, 112, 12, 90, 1, DIM);
    /* KNOBS picture box 175,219 112x57: the page name (+ n/m) and the six values as bars */
    if (st == TM_PLUG_UP) {
        char b[56];
        int k;
        if (m->plug_pages > 1) snprintf(b, sizeof b, "%s %d/%d", m->plug_page, m->plug_page_no, m->plug_pages);
        else snprintf(b, sizeof b, "%s", m->plug_page);
        ptext(emit, ectx, b, 179, 233, 104, 12, 90, 1, GREY);
        for (k = 0; k < 6; k++) {
            const int x = 182 + 17 * k, hh = 30;
            const float v = k < m->plug_nknobs ? (m->plug_knob[k] < 0 ? 0 : m->plug_knob[k] > 1 ? 1 : m->plug_knob[k]) : 0;
            const int vh = (int)(v * hh + 0.5f);
            if (k >= m->plug_nknobs) continue;
            fill(emit, ectx, x, 240, 12, hh, skin_color(12));
            if (vh > 0) fill(emit, ectx, x, 240 + hh - vh, 12, vh, skin_color(13));
        }
    }
    if (m->plug_inert) {                                      /* dimmed + inert: THRU's 70 % veil over the two tiles */
        fill(emit, ectx, TILE[TM_PLAYBACK][0], TILE[TM_PLAYBACK][1], TILE[TM_PLAYBACK][2], TILE[TM_PLAYBACK][3], 0xb3000000u);
        fill(emit, ectx, TILE[TM_AMP][0], TILE[TM_AMP][1], TILE[TM_AMP][2], TILE[TM_AMP][3], 0xb3000000u);
    } else if (m->plug_bypass) {                              /* [sp16conf] bypassed: dimmed as a bypassed FX row (~35 %) */
        fill(emit, ectx, TILE[TM_PLAYBACK][0], TILE[TM_PLAYBACK][1], TILE[TM_PLAYBACK][2], TILE[TM_PLAYBACK][3], 0xa6000000u);
        fill(emit, ectx, TILE[TM_AMP][0], TILE[TM_AMP][1], TILE[TM_AMP][2], TILE[TM_AMP][3], 0xa6000000u);
    }
    if (st == TM_PLUG_LOADING) {                              /* over the veil: a running bar, 30 px sliding across 97 */
        const int x0 = 42, w0 = 97, seg = 30, p = ((m->plug_anim + 24) & 63) * (w0 + seg) / 64 - seg;
        const int a = p < 0 ? 0 : p, b = p + seg > w0 ? w0 : p + seg;
        fill(emit, ectx, x0, 246, w0, 3, skin_color(12));
        if (b > a) fill(emit, ectx, x0 + a, 246, b - a, 3, 0xff3a8fd9u);
    }
    /* four rows: FX1 .. FX3 (the slots' still icons at 16 px) + PLUGIN FX */
    for (s = 0; s < (m->plugfx_hide ? 3 : 4); s++) {               /* [package] */
        int x, y, w, h;
        const int f = s < 3 ? trackmenu_fx_focus(s) : TM_PLUGFX, dim = s < 3 ? m->bypass_fx[s] : m->plugfx_dim;
        const image_t *ic;
        char b[64];
        draw_op_t o;
        trackmenu_row_bounds(m, s, &x, &y, &w, &h);
        skin_sliced("p0005_padbtn", f == m->focus ? "3fcs" : "1nrm", x, y, w, h, emit, ectx);
        if (s < 3) {
            const image_t *big = (m->fx_kind[s] == FXA_TAPE || m->fx_src[s] || m->fx_fn[s]) ? fxanim_rest(m->fx_src[s], m->fx_fn[s], m->fx_kind[s])
                               : (m->fx_name[s] && m->fx_name[s][0]) ? NULL : fxanim_rest(fxanim_stock_pic(m->fx_type[s]), NULL, FXA_STILL);
            ic = small_icon(big);
            snprintf(b, sizeof b, "FX%d : %s", s + 1, m->fx_name[s] && m->fx_name[s][0] ? m->fx_name[s] : trackmenu_fx_name(m->fx_type[s]));
        } else {
            ic = m->plugfx_name[0] ? plug_icon() : small_icon(fxanim_rest(fxanim_stock_pic(0), NULL, FXA_STILL));
            snprintf(b, sizeof b, "PLUGIN FX : %s", m->plugfx_name[0] ? m->plugfx_name : "NONE");
        }
        if (ic) {
            memset(&o, 0, sizeof o);
            o.kind = OP_IMAGE; o.im = ic; o.w = ic->w; o.h = ic->h; o.x = x + 8; o.y = y + (h - ic->h) / 2; o.opacity = dim ? 35 : 100;
            emit(ectx, &o);
        }
        ptext(emit, ectx, b, x + 31, y + 16, w - 40, 12, 90, 0, dim ? 0xff3b4140u : 0xffced3deu);
    }
}

/* ---- [tracktypes] TRACK TYPE value (LS_L_112 frame 516,64 112x11; stock centres each picture: SAMPLE 527 / 54 px,
 * MIDI 559 / 27, TORAIZ AS-1 531 / 80 per LS_L_112 / LS_L_302) ---- */
static void walk_typename(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    static const char *pic[4] = {"p0169_sample", "p0170_thru", "p0171_midi", "p0175_toraizas1"};
    image_t *im = skin_picture(pic[m->kind & 3]);
    draw_op_t o;
    if (m->plugin_track) {                                    /* [plugintrack] no stock picture: text in its place */
        memset(&o, 0, sizeof o);
        /* [uipolish] the type pictures' grey (189,190,198) and cap height (ink y 65..74) */
        o.kind = OP_TEXT; o.text = m->plugin_track == 2 ? "INSTRUMENT" : "PLUGIN"; o.x = 516; o.y = 75; o.w = 112;   /* [instruments] */ o.h = 16; o.size = 14; o.xscale = 90;
        o.align = 1; o.argb = 0xffbdbec6u;
        emit(ectx, &o);
        return;
    }
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = 516 + (112 - im->w) / 2; o.y = 64; o.w = im->w; o.h = im->h; o.opacity = 100;
    emit(ectx, &o);
}

static void digit(emit_fn emit, void *ectx, int d, int x, int y)
{
    char b[32];
    snprintf(b, sizeof b, "p%04d_trackmenunum%d", 2541 + d, d);
    image(emit, ectx, b, x, y);
}

/* [uipolish] the CC row icon, drawn at 16 px (the 57 px socket picture shrunk to 15 px left its digit unreadable): a
 * MIDI DIN socket in stock's icon grey (189,190,198) - the disc with the key notch at the bottom and the two outer pin
 * dots - and the page number cut out of it in a 5 x 7 pixel digit (dark, the socket's hole colour), centred. Built
 * once per page, 4 x 4 supersampled edge. */
#define CCICON_S 16
static const image_t *cc_icon(int page)
{
    static const unsigned char DIG[4][7] = {           /* 5 x 7, bit 4 = left column */
        {0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e}, {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f},
        {0x1e, 0x01, 0x01, 0x0e, 0x01, 0x01, 0x1e}, {0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02}};
    static image_t im[4];
    static uint32_t px[4][CCICON_S * CCICON_S];
    static unsigned gen[4];                             /* [assetsday] the set's colours; rebuilt on a live set change */
    const uint32_t light = skin_code_rgb(0xbdbec6u, 1), hole = skin_code_rgb(0x1d2223u, 0);
    int x, y, k, had;
    if (page < 1 || page > 4) return NULL;
    k = page - 1;
    if (im[k].px && gen[k] == skin_generation()) return &im[k];
    had = im[k].px != NULL; gen[k] = skin_generation();
    for (y = 0; y < CCICON_S; y++)
        for (x = 0; x < CCICON_S; x++) {
            int n = 0, i, j;
            for (j = 0; j < 4; j++)
                for (i = 0; i < 4; i++) {
                    const float sx = x + (i + 0.5f) / 4 - 8.0f, sy = y + (j + 0.5f) / 4 - 8.0f;
                    if (sx * sx + sy * sy <= 7.9f * 7.9f && !(sy > 6.0f && sx > -1.5f && sx < 1.5f)) n++;   /* disc, key notch */
                }
            px[k][y * CCICON_S + x] = n ? (uint32_t)(n * 255 / 16) << 24 | light : 0;
        }
    for (y = 0; y < 7; y++)                               /* the digit: x 6..10, y 4..10 */
        for (x = 0; x < 5; x++)
            if (DIG[k][y] >> (4 - x) & 1) px[k][(4 + y) * CCICON_S + 6 + x] = 0xff000000u | hole;
    px[k][7 * CCICON_S + 2] = px[k][7 * CCICON_S + 13] = 0xff000000u | hole;   /* the outer pins */
    im[k].w = CCICON_S; im[k].h = CCICON_S; im[k].px = px[k];
    if (had) skin_image_dirty(&im[k]);
    return &im[k];
}

/* [ccrows] the four CC rows, drawn as walk_fx_rows draws the FX rows (padbtn frame, focus = 3fcs, icon left, label
 * text in the FX rows' font / colour, bypassed rows dimmed) */
static void walk_cc_rows(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    int pg;
    for (pg = 1; pg <= 4; pg++) {
        int x, y, w, h;
        const int s = pg - 1, dim = m->cc_bypass[s];
        char b[64], n[12];
        draw_op_t o;
        const image_t *ic = cc_icon(pg);
        trackmenu_cc_row_bounds(pg, &x, &y, &w, &h);
        skin_sliced("p0005_padbtn", trackmenu_cc_focus(pg) == m->focus ? "3fcs" : "1nrm", x, y, w, h, emit, ectx);
        memset(&o, 0, sizeof o);
        if (ic) {
            o.kind = OP_IMAGE; o.im = ic; o.x = x + 8; o.y = y + (h - ic->h) / 2; o.w = ic->w; o.h = ic->h;
            o.opacity = dim ? 35 : 100;
            emit(ectx, &o);
            memset(&o, 0, sizeof o);
        }
        snprintf(b, sizeof b, "CC%d : %s", pg, m->cc_text[s][0] ? m->cc_text[s] : "OFF");
        n[0] = 0;
        if (m->cc_active[s] > 0) snprintf(n, sizeof n, "%d/6", m->cc_active[s]);
        o.kind = OP_TEXT; o.text = b; o.x = x + 31; o.y = y + 15; o.w = w - 40 - (n[0] ? 22 : 0); o.h = h; o.clip_y = y;
        o.size = 12; o.xscale = 90; o.argb = dim ? 0xff3b4140u : 0xffced3deu; o.ellipsis = 1;
        emit(ectx, &o);
        if (n[0]) {
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = n; o.x = x + w - 50; o.y = y + 15; o.w = 32; o.h = h; o.clip_y = y; o.align = 2;
            o.size = 12; o.xscale = 90; o.argb = dim ? 0xff3b4140u : 0xff84868cu;
            emit(ectx, &o);
        }
    }
}

/* MIDI / AS-1 block over the LS_L_300 base (LS_L_302 places; stock screens tt_midi / tt_as1, 2026-11-26) */
static void walk_midi(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    static const int BX[3] = {354, 460, 566};
    int i;
    for (i = 0; i < 3; i++) skin_sliced("p0001_genbtn", "1nrm", BX[i], 118, 100, 50, emit, ectx);
    {   /* SELECT CH label, BANK SELECT / PROG CHANGE titles + value boxes */
        image_t *sc = skin_picture("p2013_selectch_on");
        if (sc) image(emit, ectx, "p2013_selectch_on", 354 + (100 - sc->w) / 2, 138);
    }
    image(emit, ectx, "p2531_bankselect", 465, 125);     /* [uipolish] stock ink 471 / 576 (was 5 px right) */
    image(emit, ectx, "p2532_progchange", 571, 125);
    image(emit, ectx, "p2014_setscale_on", 673, 138);
    if (m->kind == 2 && m->synth) {                       /* [synthpick] SYNTH: the BANK SELECT button's look, our title */
        draw_op_t o;
        skin_sliced("p0001_genbtn", "1nrm", 248, 118, 100, 50, emit, ectx);
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = "SYNTH"; o.x = 248; o.y = 135; o.w = 100; o.h = 16; o.clip_y = 122; o.align = 1;
        o.size = 12; o.xscale = 90; o.argb = 0xff84868cu;
        emit(ectx, &o);
        skin_sliced("p0025_parambase", NULL, 253, 140, 90, 24, emit, ectx);
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = m->synth[0] ? m->synth : "NONE"; o.x = 257; o.y = 157; o.w = 82; o.h = 20; o.clip_y = 141; o.align = 1;
        o.size = 13; o.xscale = 85; o.argb = 0xffced3deu; o.ellipsis = 1;
        emit(ectx, &o);
    }
    if (m->kind == 2 && m->notes_to) {                    /* [multitrack] NOTES TO: SYNTH's look, left of it */
        draw_op_t o;
        skin_sliced("p0001_genbtn", "1nrm", 142, 118, 100, 50, emit, ectx);
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = "NOTES TO"; o.x = 142; o.y = 135; o.w = 100; o.h = 16; o.clip_y = 122; o.align = 1;
        o.size = 12; o.xscale = 90; o.argb = 0xff84868cu;
        emit(ectx, &o);
        skin_sliced("p0025_parambase", NULL, 147, 140, 90, 24, emit, ectx);
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = m->notes_to; o.x = 151; o.y = 157; o.w = 82; o.h = 20; o.clip_y = 141; o.align = 1;
        o.size = 13; o.xscale = 85; o.argb = m->notes_to_dead ? 0xff5a6973u : 0xffced3deu; o.ellipsis = 1;
        emit(ectx, &o);
    }
    if (m->kind == 3) {                                   /* AS-1: U1..U5 / F1..F5, P01..P99 */
        skin_sliced("p0025_parambase", NULL, 465, 140, 90, 24, emit, ectx);
        skin_sliced("p0025_parambase", NULL, 571, 140, 90, 24, emit, ectx);
        /* [uipolish] stock tt_as1: values 1 px up / left of ours */
        image(emit, ectx, m->bank_msb >= 5 ? "p2552_trackmenunumf" : "p2551_trackmenunumu", 501, 146);
        digit(emit, ectx, (m->bank_msb % 5) + 1, 510, 146);
        image(emit, ectx, "p2553_trackmenunump", 602, 146);
        digit(emit, ectx, (m->program + 1) / 10 % 10, 611, 146);
        digit(emit, ectx, (m->program + 1) % 10, 620, 146);
    } else {
        skin_sliced("p0025_parambase", NULL, 465, 140, 44, 24, emit, ectx);
        skin_sliced("p0025_parambase", NULL, 511, 140, 44, 24, emit, ectx);
        skin_sliced("p0025_parambase", NULL, 571, 140, 90, 24, emit, ectx);
        image(emit, ectx, "p2533_bankselectm", 469, 146);    /* [uipolish] stock tt_midi: M / L ink 470 / 517 at y 148, */
        image(emit, ectx, "p2534_bankselectl", 515, 146);    /* digits 1 px up / left of ours */
        for (i = 0; i < 3; i++) {
            static const int div[3] = {100, 10, 1};
            digit(emit, ectx, m->bank_msb / div[i] % 10, 479 + 9 * i, 146);
            digit(emit, ectx, m->bank_lsb / div[i] % 10, 525 + 9 * i, 146);
            digit(emit, ectx, m->program / div[i] % 10, 602 + 9 * i, 146);
        }
    }
    /* tiles: titles + pictures at PLAYBACK / AMP / FX1 */
    image(emit, ectx, "p2009_tmnote_on", 35, 200);      /* LS_L_302 frames o_1 35 / 175 / 315 (pictures are 112 wide) */
    image(emit, ectx, "p2061_note", 42, 219);           /* f_1 frames 42 / 182 / 322, 98x57 */
    walk_cc_rows(m, emit, ectx);                         /* [ccrows] was: p2010_tmcc1 / p2011_tmcc2 + p2062_cc1 / p2063_cc2 */
    if (m->mfx_rows) {                                   /* [midifx] three MIDI FX rows, drawn as the FX / CC rows */
        int s;
        for (s = 0; s < 3; s++) {
            int x, y, w, h;
            char b[48];
            draw_op_t o;
            trackmenu_mfx_row_bounds(s, &x, &y, &w, &h);
            skin_sliced("p0005_padbtn", trackmenu_mfx_focus(s) == m->focus ? "3fcs" : "1nrm", x, y, w, h, emit, ectx);
            const int known = fxicon_mfx(m->mfx_uid[s]);
            const image_t *ic = known >= 0 ? fxicon_picture(known, 22, 0) : m->mfx_fn[s] ? fxanim_rest(NULL, m->mfx_fn[s], FXA_STILL)
                              : m->mfx_none[s] ? fxanim_rest(fxanim_stock_pic(0), NULL, FXA_STILL) : NULL;
            memset(&o, 0, sizeof o);
            if (ic) {                                    /* [uipolish] icon left, as the FX rows (22x22 at +6) */
                o.kind = OP_IMAGE; o.im = ic; o.w = o.im->w; o.h = o.im->h; o.x = x + 6; o.y = y + (h - o.h) / 2;
                o.opacity = m->mfx_bypass[s] ? 35 : 100;
                emit(ectx, &o);
                memset(&o, 0, sizeof o);
            }
            /* [uipolish] stock's FX word for an empty slot: NONE (as the MIDI FX page) */
            snprintf(b, sizeof b, "FX%d : %s", s + 1, m->mfx_text[s][0] ? m->mfx_text[s] : "NONE");
            o.kind = OP_TEXT; o.text = b; o.x = x + (ic ? 31 : 9); o.y = y + 18; o.w = w - (ic ? 36 : 14); o.h = h; o.clip_y = y;
            o.size = 12; o.xscale = 90; o.argb = m->mfx_bypass[s] ? 0xff3b4140u : 0xffced3deu; o.ellipsis = 1;
            emit(ectx, &o);
        }
    }
}

/* THRU block (LS_L_301 look; stock screen tt_thru): SOFT LIMITER button + lamp, input meter, SOURCE : LINE IN */
static void walk_thru(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    int c;
    skin_sliced("p0001_genbtn", "1nrm", 566, 118, 100, 50, emit, ectx);
    skin_sliced("p0021_indicator", m->soft_limit ? "on" : "off", 572, 123, 88, 4, emit, ectx);
    {
        image_t *sl = skin_picture("p2052_tmsoftlimit");
        if (sl) image(emit, ectx, "p2052_tmsoftlimit", 566 + (100 - sl->w) / 2, 138);
    }
    image(emit, ectx, "p1041_source", 28, 152);
    {   /* [uipolish] stock tt_thru: ink 148..162, as the MIDI hub's "MIDI CH.n" (was 3 px low) */
        draw_op_t o;
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = "LINE IN"; o.x = 93; o.y = 163; o.w = 200; o.h = 25; o.size = 21; o.xscale = 86; o.argb = 0xffced3deu;
        emit(ectx, &o);
    }
    for (c = 0; c < 2; c++) {                              /* meter: c011 ends, c012 base, level in c031 green */
        const int y = 119 + 9 * c, w = (int)(238.0f * (m->in_level[c] < 0 ? 0 : m->in_level[c] > 1 ? 1 : m->in_level[c]) + 0.5f);
        fill(emit, ectx, 100, y, 1, 6, skin_color(11));
        fill(emit, ectx, 341, y, 1, 6, skin_color(11));
        fill(emit, ectx, 102, y, 238, 6, skin_color(34));
        if (w > 0) fill(emit, ectx, 102, y, w, 6, skin_color(31));
    }
}

/* ---- [mixtile] the MIXER tile: stock's picture is a dim, dead signal-flow marker (52x96: outline, "MIXER", a three-fader
 * glyph). Ours draws it as a live tile in the other tiles' style: the padbtn frame (1nrm / 3fcs focus / 2slc while a held
 * step has a VOLUME / PAN / SEND lock, as SEQUENCE), stock's title + glyph recoloured to the live tiles' title colour
 * (p2005_tmlfo_on's), the 7 px inset picture box (p0025_parambase, as the other tiles) and an L / R level meter under
 * the glyph: post-fader peaks in the MIXER strip's law (mixer_meter_px + meter_step) scaled to 30 px, its colours. ---- */
#define MIXT_X (g_tiles ? 542 : 588)                /* [fxtiles] layout B moves it left */
#define MIXT_Y 188
#define MIXT_MW 30
static const image_t *mixer_live_pic(void)
{
    static image_t im;
    static uint32_t px[52 * 96];
    static int tried;
    const image_t *src, *ref;
    uint32_t tr = 0xffced3deu, sm = 1;
    static unsigned gen;                                /* [assetsday] rebuilt on a live set change (DAY / dark) */
    int i, x, y, had = im.px != NULL;
    if (gen == skin_generation() && (im.px || tried)) return im.px ? &im : NULL;
    gen = skin_generation(); tried = 1; im.px = NULL;
    src = skin_picture("p2520_mixer");
    if (!src || src->w != 52 || src->h != 96) return NULL;
    ref = skin_picture("p2005_tmlfo_on");
    if (ref) {                                          /* the brightest pixel of a live title */
        uint32_t best = 0;
        for (i = 0; i < ref->w * ref->h; i++) {
            const uint32_t c = ref->px[i], v = (c >> 16 & 255) + (c >> 8 & 255) + (c & 255);
            if ((c >> 24) > 200 && v > best) { best = v; tr = c | 0xff000000u; }
        }
    }
    for (i = 0; i < 52 * 96; i++) { const uint32_t c = src->px[i]; if ((c >> 24) && (c & 255) > sm) sm = c & 255; }
    for (y = 0; y < 96; y++)
        for (x = 0; x < 52; x++) {
            const uint32_t c = src->px[y * 52 + x];
            uint32_t a = c >> 24, k = (c & 255) * 255 / sm;     /* the glyph's own shading, 0..255 */
            if (x < 2 || x > 49 || y < 2 || y > 93) a = 0;      /* the outline: the padbtn frame instead */
            if (k > 255) k = 255;
            px[y * 52 + x] = a << 24 | ((tr >> 16 & 255) * k / 255) << 16 | ((tr >> 8 & 255) * k / 255) << 8 | (tr & 255) * k / 255;
        }
    im.w = 52; im.h = 96; im.px = px;
    if (had) skin_image_dirty(&im);
    return &im;
}
void trackmenu_mixer_meter_box(int *x, int *y, int *w, int *h) { *x = MIXT_X + 11; *y = MIXT_Y + 74; *w = MIXT_MW; *h = 8; }
static int mixt_px(float v)                              /* strip pixels 0..189 -> tile pixels 0..30 */
{
    int n = (int)(v * MIXT_MW / 189.0f + 0.5f);
    return n < 0 ? 0 : n > MIXT_MW ? MIXT_MW : n;
}
static int mixv_px(float v)                              /* [midimixer] velocity 0..127 -> tile pixels 0..30 */
{
    int n = (int)(v * MIXT_MW / 127.0f + 0.5f);
    return n < 0 ? 0 : n > MIXT_MW ? MIXT_MW : n;
}
#define MIXH_MAX 7                                       /* [midimixer] held-note segments: 3 px + 1 px gap */
int trackmenu_mixer_meter_key(const trackmenu_model_t *m)
{
    int c, k = 0;
    if (m->mix_midi) {                                   /* [midimixer] what the two MIDI bars draw */
        const int h = m->mix_held < 0 ? 0 : m->mix_held > MIXH_MAX + 1 ? MIXH_MAX + 1 : m->mix_held;
        return 1 << 30 | mixv_px(m->mix_vel) | h << 6 | (m->mix_stuck ? 1 : 0) << 10;
    }
    for (c = 0; c < 2; c++) {
        const int n = mixt_px(m->mix_meter[c]), p = mixt_px(m->mix_peak[c]);
        k |= (n | (p > n ? p : 0) << 5) << (10 * c);
    }
    return k;
}
static uint32_t mixt_col(int col)                        /* the MIXER strip's colours (mixer.c strip_col's law) */
{
    const uint32_t g = skin_color(31), y = skin_color(32), r = skin_color(33);
    const float t = (float)col / (float)MIXT_MW;
    if (g_meter_body && t < 0.92f) return meter_theme_col(g_meter_body, t / 0.92f);   /* [metertheme] */
    uint32_t a, b;
    float f;
    if (t < 0.6f) return g;
    if (t < 0.85f) { a = g; b = y; f = (t - 0.6f) / 0.25f; }
    else if (t < 0.92f) return y;
    else { a = y; b = r; f = (t - 0.92f) / 0.08f; if (f > 1) f = 1; }
#define MIXC(s) ((uint32_t)((float)(a >> s & 255) + ((float)(b >> s & 255) - (float)(a >> s & 255)) * f) & 255) << s
    return 0xff000000u | MIXC(16) | MIXC(8) | MIXC(0);
#undef MIXC
}
static void walk_mixer_tile(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    const image_t *pic = mixer_live_pic();
    int c, mx, my, mw, mh;
    skin_sliced("p0005_padbtn", m->mix_lock && (m->kind == 0 || m->mix_midi) ? "2slc" : m->focus == TM_MIXER ? "3fcs" : "1nrm", MIXT_X, MIXT_Y, 52, 96, emit, ectx);
    skin_sliced("p0025_parambase", NULL, MIXT_X + 7, MIXT_Y + 31, 38, 57, emit, ectx);
    if (pic) {
        draw_op_t o;
        memset(&o, 0, sizeof o);
        o.kind = OP_IMAGE; o.im = pic; o.x = MIXT_X; o.y = MIXT_Y; o.w = pic->w; o.h = pic->h; o.opacity = 100;
        emit(ectx, &o);
    }
    trackmenu_mixer_meter_box(&mx, &my, &mw, &mh);
    if (m->mix_midi) {                                   /* [midimixer] VELOCITY over NOTES HELD */
        const int n = mixv_px(m->mix_vel), h = m->mix_held < 0 ? 0 : m->mix_held;
        int i;
        fill(emit, ectx, mx, my, mw, 3, skin_color(34));
        for (i = 0; i < n; i++) fill(emit, ectx, mx + i, my, 1, 3, trackmenu_vel_color((i + 1) * 127 / MIXT_MW));
        fill(emit, ectx, mx, my + 5, mw, 3, skin_color(34));
        for (i = 0; i < h && i < MIXH_MAX; i++) fill(emit, ectx, mx + 4 * i, my + 5, 3, 3, m->mix_stuck ? skin_color(33) : skin_color(31));
        if (h > MIXH_MAX) fill(emit, ectx, mx + mw - 1, my + 5, 1, 3, 0xffffffffu);   /* more than fit: a white end mark */
    }
    else
    for (c = 0; c < 2; c++) {                            /* two 3 px bars, 2 px apart: L over R */
        const int y = my + 5 * c, n = mixt_px(m->mix_meter[c]), p = mixt_px(m->mix_peak[c]);
        int i;
        fill(emit, ectx, mx, y, mw, 3, skin_color(34));
        for (i = 0; i < n; i++) fill(emit, ectx, mx + i, y, 1, 3, mixt_col(i));
        if (p > n && p >= 2) fill(emit, ectx, mx + p - 2, y, 2, 3, mixt_col(p - 1));
    }
    if (m->mix_lock && (m->kind == 0 || m->mix_midi) && m->focus == TM_MIXER) {   /* [midimixer] MIDI too; the selected look keeps the 2 px focus edge */
        fill(emit, ectx, MIXT_X, MIXT_Y, 52, 2, 0xffffffffu); fill(emit, ectx, MIXT_X, MIXT_Y + 94, 52, 2, 0xffffffffu);
        fill(emit, ectx, MIXT_X, MIXT_Y + 2, 2, 92, 0xffffffffu); fill(emit, ectx, MIXT_X + 50, MIXT_Y + 2, 2, 92, 0xffffffffu);
    }
}

/* [mixtile] the tile's dock (see trackmenu.h) */
void trackmenu_mixer_dock(knob_view_t k[6], int vol, int pan, int send, int post, const char *assign, int mute, int solo)
{
    static const char *labels[6] = {"p0807_parametername", "p0808_parametername", "p0809_parametername", NULL,
                                    "p0733_parametername", NULL};
    int i;
    memset(k, 0, 6 * sizeof *k);
    for (i = 0; i < 6; i++) { k[i].label = labels[i]; k[i].gauge = i < 3 ? 1 : 0; }
    vol = vol < 0 ? 0 : vol > 127 ? 127 : vol;
    pan = pan < -64 ? -64 : pan > 64 ? 64 : pan;
    send = send < 0 ? 0 : send > 127 ? 127 : send;
    snprintf(k[0].value, sizeof k[0].value, "%d", vol);
    k[0].pos = vol / 127.0f;
    if (pan == 0) snprintf(k[1].value, sizeof k[1].value, "C");
    else snprintf(k[1].value, sizeof k[1].value, "%c%d", pan < 0 ? 'L' : 'R', abs(pan));
    k[1].gauge = 2; k[1].pos = 0.5f + pan / 128.0f;
    snprintf(k[2].value, sizeof k[2].value, "%d", send);
    k[2].pos = send / 127.0f;
    snprintf(k[3].value, sizeof k[3].value, "%s", post ? "POST" : "PRE");
    snprintf(k[4].value, sizeof k[4].value, "%s", assign ? assign : "--");
    snprintf(k[5].value, sizeof k[5].value, "%s", mute && solo ? "M+S" : mute ? "MUTE" : solo ? "SOLO" : "OFF");
}
void trackmenu_mixer_dock_walk(const knob_view_t knob[6], int track, int locked, emit_fn emit, void *ectx)
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    static const char *code[2] = {"PRE/POST", "MUTE/SOLO"};
    char head[24];
    int i;
    track = track < 0 ? 0 : track > 15 ? 15 : track;
    snprintf(head, sizeof head, "p%04d_headt%d", 502 + track, track + 1);
    trackmenu_walk_dock(knob, head, emit, ectx);
    for (i = 0; i < 2; i++) {                            /* [uipolish] the shared dock text label (home.c): stock grey, centred */
        if (i == 0 && (locked & TM_MIXDOCK_MIDI)) continue;   /* [midimixer] no PRE/POST on MIDI tracks */
        dock_text_label(emit, ectx, code[i], i ? 5 : 3, 0, 0);
    }
    for (i = 0; i < 3; i++)
        if (locked >> i & 1) skin_sliced("p0631_recordframe", NULL, CX[i] + 3, 405 + 7, 81, 15, emit, ectx);
}

/* [midimixer] see trackmenu.h */
void trackmenu_dock_label(int i, const char *text, uint32_t argb, emit_fn emit, void *ectx)
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    draw_op_t o;
    if (i < 0 || i > 5 || !text || !text[0]) return;
    memset(&o, 0, sizeof o);
    /* [uipolish] the shared dock text label look (home.c dock_text_label: 9 px caps at ink y 415..423) */
    o.kind = OP_TEXT; o.text = text; o.x = CX[i] - 6; o.y = DOCK_LABEL_BASE; o.w = 99; o.h = 13; o.clip_y = 405;
    o.align = 1; o.size = DOCK_LABEL_SIZE; o.xscale = DOCK_LABEL_XSCALE; o.argb = argb; o.ellipsis = 1;
    emit(ectx, &o);
}
uint32_t trackmenu_vel_color(int vel)
{
    return vel >= 120 ? skin_color(33) : vel >= 100 ? skin_color(32) : skin_color(31);
}

/* [locks] see trackmenu.h */
void trackmenu_lock_tags(const int mode[6], emit_fn emit, void *ectx)
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    int i;
    for (i = 0; i < 6; i++) {
        draw_op_t o;
        if (mode[i] != 1 && mode[i] != 2) continue;
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = mode[i] == 1 ? "LATCH" : "RING"; o.x = CX[i] + 3; o.y = 405 + 67; o.w = 81; o.h = 11;
        o.align = 1; o.size = 11; o.xscale = 92; o.argb = 0xffe6413cu;
        emit(ectx, &o);
    }
}

/* [motionrec] see trackmenu.h */
void trackmenu_motion_tags(const int st[6], emit_fn emit, void *ectx)
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    int i;
    for (i = 0; i < 6; i++) {
        draw_op_t o;
        if (st[i] <= 0) continue;
        /* [mixermotion] a filled badge (bigger, user 2026-12-01), the recording dot beside it (left) */
        home_motion_badge(CX[i] + TM_MOTION_BADGE_X, 405 + TM_MOTION_BADGE_Y, 16, 12, 11, st[i], emit, ectx);
        if (st[i] == 2) {
            memset(&o, 0, sizeof o);
            o.kind = OP_FILL; o.x = CX[i] + TM_MOTION_BADGE_X - 9; o.y = 405 + TM_MOTION_BADGE_Y + 3; o.w = 6; o.h = 6; o.argb = HOME_MOTION_REC;
            emit(ectx, &o);
        }
    }
}

/* [mixtile] big-knob walk order (see trackmenu.h) */
static int tile_shown(const trackmenu_model_t *m, int f)
{
    if (m->plugin_track) return plug_tile_shown(m, f);            /* [plugintype] */
    if (f == TM_PLUGFX) return 0;
    if (f == TM_BROWSE && m->kind >= 1) return 0;
    /* [bigknob] MIDI / AS-1: TM_SAMPLING = the SET SCALE button, in stock's walk (emulator sel_TM_MIDI: SET SCALE ->
     * NOTE -> CC1 ..., push = the SET SCALE page) */
    if (m->kind == 1 && (f == TM_PLAYBACK || f == TM_AMP || f == TM_SEQUENCE)) return 0;
    if (f == TM_FX3 && m->nfx < 3 && m->kind < 2) return 0;
    if (f == TM_FX2 && m->nfx < 2 && m->kind < 2) return 0;
    if (trackmenu_mfx_slot(f) >= 0 && !m->mfx_rows) return 0;          /* [midifx] */
    if (f == TM_MOD && !m->mod_split) return 0;                         /* [modmatrix] */
    return 1;
}
int trackmenu_focus_step(const trackmenu_model_t *m, int f, int dir)
{
    static const int ORDER[] = {TM_BROWSE, TM_SAMPLING, TM_PLAYBACK, TM_AMP, TM_FX1, TM_FX2, TM_FX3, TM_PLUGFX,   /* [plugintype] */
                                TM_MFX1, TM_MFX2, TM_MFX3,   /* [midifx] */
                                TM_MIXER, TM_LFO, TM_MOD, TM_SEQUENCE};   /* [modmatrix] MOD under LFO */
    const int n = (int)(sizeof ORDER / sizeof ORDER[0]);
    int i, at = -1;
    for (i = 0; i < n; i++) if (ORDER[i] == f) at = i;
    if (at < 0) at = dir > 0 ? -1 : n;
    for (i = 1; i <= n; i++) {           /* */
        const int k = ((at + (dir > 0 ? i : -i)) % n + n) % n;
        if (tile_shown(m, ORDER[k])) return ORDER[k];
    }
    return TM_NONE;
}

/* [modmatrix] the split LFO cell (mod_split): two half tiles (p0005_padbtn as every tile, focus = 3fcs), each with its
 * name on the left and a small picture box (p0025_parambase) on the right: LFO = two periods of its wave (as the full
 * tile's thumbnail, dimmed when bypassed), MOD = the 8 rows as bars (in use = track colour, listening to the XY pad =
 * ember, empty = base). The full tile's live LFO trace is not drawn in the half tile. */
static void walk_mod_split(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t col = track_color(m), base = skin_color(131);
    const int *lh = lfo_half(), *mt = mod_tile();
    const int bx[2] = {lh[0], mt[0]}, by[2] = {lh[1], mt[1]}, tw = lh[2];   /* [fxtiles] 100 or 166 wide */
    int h, x;
    for (h = 0; h < 2; h++) {
        const int f = h ? TM_MOD : TM_LFO, px = bx[h] + 46, py = by[h] + 7, pw = tw - 53, ph = 32;
        draw_op_t o;
        skin_sliced("p0005_padbtn", f == m->focus ? "3fcs" : "1nrm", bx[h], by[h], tw, 46, emit, ectx);
        skin_sliced("p0025_parambase", NULL, px, py, pw, ph, emit, ectx);
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = h ? "MOD" : "LFO"; o.x = bx[h] + 8; o.y = by[h] + 28; o.w = 38; o.h = 16;
        o.size = 13; o.xscale = 95; o.argb = 0xffffffffu; o.clip_y = by[h] + 12;
        if (!h && m->bypass_lfo) o.argb = 0xff6a6f74u;
        emit(ectx, &o);
        if (!h && m->lfo_trace && !m->bypass_lfo) {                 /* [fxanim] the live trace, squeezed into the half tile */
            const int cy = py + ph / 2, n = pw - 6;
            int prev = 0;
            for (x = 0; x < n; x++) {
                const float v = m->lfo_trace[(x * (FXA_LFO_N - 1)) / (n - 1)];
                const float k = 0.3f + 0.7f * (float)x / (float)n;
                const int y = cy - (int)lroundf((v < -1 ? -1 : v > 1 ? 1 : v) * 10.0f);
                const uint32_t c = 0xff000000u | (uint32_t)((col >> 16 & 255) * k) << 16 | (uint32_t)((col >> 8 & 255) * k) << 8 | (uint32_t)((col & 255) * k);
                if (x && abs(y - prev) > 1) fill(emit, ectx, px + 3 + x, y < prev ? y : prev, 2, abs(y - prev) + 1, c);
                else fill(emit, ectx, px + 3 + x, y - 1, 2, 2, c);
                prev = y;
            }
            {   /* the head, lifted towards white */
                const uint32_t r = col >> 16 & 255, g = col >> 8 & 255, b = col & 255;
                fill(emit, ectx, px + 3 + n - 3, prev - 2, 4, 4, 0xff000000u | (r + (255 - r) / 2) << 16 | (g + (255 - g) / 2) << 8 | (b + (255 - b) / 2));
            }
        } else if (!h) {
            const uint32_t c = m->bypass_lfo ? scale(col, 40) : col;
            const int cy = py + ph / 2;
            int prev = 0;
            for (x = 0; x < pw - 6; x++) {
                const float u = (float)x / ((pw - 6) * 0.5f) - (float)(int)((float)x / ((pw - 6) * 0.5f));
                float v; int y;
                switch (m->lfo_type) {
                case 1: v = u < 0.25f ? 4 * u : u < 0.75f ? 2 - 4 * u : 4 * u - 4; break;
                case 2: v = u < 0.5f ? 2 * u : 2 * u - 2; break;
                case 3: v = u < 0.5f ? 1.0f : -1.0f; break;
                default: v = sinf(6.2831853f * u); break;
                }
                y = cy - (int)lroundf(v * 10.0f);
                if (x && abs(y - prev) > 1) fill(emit, ectx, px + 3 + x, y < prev ? y : prev, 2, abs(y - prev) + 1, c);
                else fill(emit, ectx, px + 3 + x, y - 1, 2, 2, c);
                prev = y;
            }
        } else {
            int r;
            for (r = 0; r < 4; r++) {                             /* 8 rows as 2 columns x 4 lines */
                int k;
                for (k = 0; k < 2; k++) {
                    const int i = r + 4 * k, used = i < m->mod_rows, pad = i < m->mod_pad;
                    const int bw = (pw - 11) / 2;                          /* [fxtiles] bars follow the box */
                    fill(emit, ectx, px + 4 + k * (bw + 3), py + 5 + r * 6, bw, 3, pad ? 0xffff7a1au : used ? col : base);
                }
            }
        }
    }
}

unsigned trackmenu_block_draws;     /* [fxanim] */
static void walk(trackmenu_model_t *m, int header, int block, int dock, emit_fn emit, void *ectx)
{
    if (block) trackmenu_block_draws++;                     /* [fxanim] the block is on screen (FxAnim.h) */
    trackmenu_layout(m);                                    /* [fxtiles] */
    walk_ctx w;
    w.m = m; w.header = header; w.block = block; w.dock = dock; w.pass = 0;
    if (block) skin_walk("300", 0, 0, decide, &w, emit, ectx);
    w.pass = 1;
    if (!block) w.block = 0;
    skin_walk("300", 0, 0, decide, &w, emit, ectx);
    if (block) {
        walk_lines(m, emit, ectx);
        walk_lfo_arrows(m, emit, ectx);                                /* [fix163] */
        walk_thumbs(m, emit, ectx);
        if (m->mod_split) walk_mod_split(m, emit, ectx);               /* [modmatrix] LFO over MOD */
        if (m->plugin_track) walk_plugin(m, emit, ectx);               /* [plugintype] the PLUGIN block */
        else if (m->nfx >= 3 && m->kind < 2) walk_fx_rows(m, emit, ectx);   /* [fxframe] */
        if (m->kind >= 2) walk_midi(m, emit, ectx);                    /* [tracktypes] */
        if (m->kind == 1) walk_thru(m, emit, ectx);
        if (m->kind == 1) {          /* [uipolish] A14: stock tt_thru draws the empty PLAYBACK / AMP / SEQUENCE boxes at ~30 %
                                      * (a 70 % black veil over them = 30 % opacity on the black block; tiled slices ignore opacity) */
            static const int B[3] = {TM_PLAYBACK, TM_AMP, TM_SEQUENCE};
            int b;
            for (b = 0; b < 3; b++) fill(emit, ectx, TILE[B[b]][0], TILE[B[b]][1], TILE[B[b]][2], TILE[B[b]][3], 0xb3000000u);
        }
        walk_mixer_tile(m, emit, ectx);                                /* [mixtile] */
        if (m->plugin_track) walk_plugin_badge(emit, ectx, m->home ? m->home->track[m->home->selected].color : 0, m->plugin_track == 2);   /* [uipolish] A4 */
        if (m->seq_lock && m->focus == TM_SEQUENCE && m->kind == 0) {   /* [tidy3] blue tile keeps stock's 2 px focus edge */
            fill(emit, ectx, 28, 310, 744, 2, 0xffffffffu); fill(emit, ectx, 28, 370, 744, 2, 0xffffffffu);
            fill(emit, ectx, 28, 312, 2, 58, 0xffffffffu); fill(emit, ectx, 770, 312, 2, 58, 0xffffffffu);
        }
        if (m->home && m->home->track[m->home->selected].ts >= 3) home_walk_ts(m->home->track[m->home->selected].ts, 95, 119, emit, ectx);   /* [grain] [wave] */
        /* stock shows the whole block at ~79 % brightness on every TRACK MENU screen (measured: frame 184/231,
         * labels, icons, rulers all x0.79): one black 21 % veil over the track frame */
        fill(emit, ectx, 18, 108, 764, 274, 0x36000000u);
    }
    if (header) {
        if (!m->hide_tracktype) walk_typename(m, emit, ectx);           /* [tracktypes] */
        home_walk_header(m->home, emit, ectx);
        if (m->title_pic) image(emit, ectx, m->title_pic, 74 + 5, 10);
        else if (m->crumb_text) {                                       /* [sp16conf] > NAME as the FX pages' text crumbs */
            image(emit, ectx, "p0051_titlejoint", 175, 13);
            ptext(emit, ectx, m->crumb_text, 190, 21, 205, 14, 100, 0, 0xffb5bebdu);   /* ends at 395: KEY / clock / CPU meter from 399 */
        }
    }
}

static void motionrec_button(const trackmenu_model_t *m, emit_fn emit, void *ectx)      /* [motionswitch] */
{
    draw_op_t o;
    const int on = m->motion_rec == 2, x = TM_MREC_X, y = TM_MREC_Y;
    if (!m->motion_rec) return;
    fill(emit, ectx, x, y, TM_MREC_W, TM_MREC_H, on ? 0xffb53839u : 0xff2c363cu);
    fill(emit, ectx, x + 1, y + 1, TM_MREC_W - 2, TM_MREC_H - 2, on ? 0xff3a1416u : 0xff10161au);
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.x = x + 10; o.y = y + 15; o.w = 84; o.h = 16; o.clip_y = y; o.size = 13; o.xscale = 85;
    o.text = "MOTION REC"; o.argb = on ? 0xffced3deu : 0xff8a949cu;
    emit(ectx, &o);
    o.text = on ? "ON" : "OFF"; o.x = x + 94; o.w = TM_MREC_W - 104; o.align = 2; o.argb = on ? 0xffff5a50u : 0xffced3deu;
    emit(ectx, &o);
}
void trackmenu_walk_header(trackmenu_model_t *m, emit_fn emit, void *ectx) { if (!sp16_offscreen) walk(m, 1, 0, 0, emit, ectx); }
void trackmenu_walk_block(trackmenu_model_t *m, emit_fn emit, void *ectx) { if (!sp16_offscreen) { walk(m, 0, 1, 0, emit, ectx); motionrec_button(m, emit, ectx); } }

void trackmenu_walk_frame(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    if (sp16_offscreen) return;                                                 /* [pushpage] */
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    walk(m, 1, 1, 0, emit, ectx);
    motionrec_button(m, emit, ectx);
}

void trackmenu_walk(trackmenu_model_t *m, emit_fn emit, void *ectx)
{
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    walk(m, !sp16_offscreen, !sp16_offscreen, 1, emit, ectx);
    if (!sp16_offscreen) motionrec_button(m, emit, ectx);                   /* [pushpage] */
}

void trackmenu_model_default(trackmenu_model_t *m, home_model_t *home)
{
    memset(m, 0, sizeof *m);
    m->home = home;
    m->focus = TM_SAMPLING;                      /* stock's first TRACK MENU of a fresh project */
    m->nfx = 2;
    m->amp_hold = 1.0f;
    m->nsteps = 16;
}

/* ---- the parameter dock (LS_L_120 at 0,391) for any page: head picture, six knob names, values, gauges ---- */
extern int VALUE_SIZE, VALUE_BASE, VALUE_XSCALE;              /* home.c */
typedef struct { const knob_view_t *k; const char *head; int sep; } dock_ctx;

static void dock_decide(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    dock_ctx *d = vctx;
    const char *k = p->key;
    if (p->kind == P_DS && p->color == 4) { ch->show = 0; return; }
    if (PM_HAS(k, "parametername")) {
        const int n = PM_NUM(1, ref_num(path, 1));
        if (n >= 1 && n <= 6 && d->k[n - 1].label) {
            const image_t *lp = skin_picture(d->k[n - 1].label);
            ch->pic = d->k[n - 1].label;
            if (lp && lp->w > p->w) ch->dx = (p->w - lp->w) / 2;   /* [uipolish] a wider label picture (LFO DESTINATION,
                                                                   * 96 px in a 75 px frame) centred on its column, not
                                                                   * run off the screen's right edge */
            if (d->k[n - 1].dim) ch->opacity = 35;
            return;
        }
        ch->show = 0; return;
    }
    if (PM_HAS(k, "p0502_headt1")) { if (d->head) ch->pic = d->head; else ch->show = 0; return; }
    if (PM_HAS(k, "parameterbase_2") || PM_HAS(k, "recordframe")) ch->show = 0;
}

void trackmenu_walk_dock(const knob_view_t knob[6], const char *head_pic, emit_fn emit, void *ectx)
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    dock_ctx d;
    int i;
    d.k = knob; d.head = head_pic; d.sep = 0;
    skin_walk("120", 0, 391, dock_decide, &d, emit, ectx);
    for (i = 0; i < 6; i++) {
        const knob_view_t *k = &knob[i];
        const int x = CX[i], y = 405;
        if (k->value[0]) {
            draw_op_t o;
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = k->value; o.x = x; o.y = y + VALUE_BASE; o.w = 87; o.h = 24;
            o.align = 1; o.size = VALUE_SIZE; o.xscale = VALUE_XSCALE; o.argb = k->dim ? 0xff3b4140 : k->vcolor ? k->vcolor : 0xffb5bec6;   /* [motionrec] */
            emit(ectx, &o);
        }
        if (k->gauge) {
            const int gx = x + 9, gw = 71, gy = y + 49;
            const uint32_t gc = k->vcolor ? k->vcolor : skin_color(13);                                          /* [motionrec] */
            fill(emit, ectx, gx, gy, gw, 3, skin_color(12));
            if (k->gauge == 1) fill(emit, ectx, gx, gy, (int)(gw * k->pos + 0.5f), 3, gc);
            else {
                const int mid = gx + gw / 2, to = gx + (int)(gw * k->pos + 0.5f);
                fill(emit, ectx, to < mid ? to : mid, gy, to < mid ? mid - to : to - mid, 3, gc);
                fill(emit, ectx, mid, gy, 1, 3, skin_color(11));
            }
            fill(emit, ectx, x + 8, gy, 1, 3, skin_color(11));
            fill(emit, ectx, x + 80, gy, 1, 3, skin_color(11));
        }
    }
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
