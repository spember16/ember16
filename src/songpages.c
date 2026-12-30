/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [song] LFO full page, SET SCALE, SET SLICE and the list popup (see songpages.h). Our own code; geometry from the
 * skin layouts LS_L_620 / LS_L_502 / LS_L_501 and the stock captures (private/ref/stock_pages/song_*.png). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "songpages.h"
#include "listwin.h"
#include "pbdetail.h"
#include "trackmenu.h"

#define TXT_LIST  0xffcfd3deu      /* text_032_1nrm */
#define TXT_SEL   0xff427da5u      /* text_032_2slc */
#define TXT_WHITE 0xffffffffu
#define TXT_PAD   0xff101010u      /* text_003_1nrm (on a track colour) */

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}
static void frame(emit_fn emit, void *ectx, int x, int y, int w, int h, int t, uint32_t c)
{
    fill(emit, ectx, x, y, w, t, c); fill(emit, ectx, x, y + h - t, w, t, c);
    fill(emit, ectx, x, y, t, h, c); fill(emit, ectx, x + w - t, y, t, h, c);
}
static void pic(emit_fn emit, void *ectx, const char *name, int x, int y, int opacity, uint32_t tint)
{
    draw_op_t o;
    image_t *im = name ? skin_picture(name) : NULL;
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = opacity; o.tint = tint;
    emit(ectx, &o);
}
static void text(emit_fn emit, void *ectx, const char *s, int x, int top, int w, int h, int size, int align, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = top + (h + size * 7 / 10) / 2; o.w = w; o.h = h; o.clip_y = top;
    o.size = size; o.xscale = 90; o.align = align; o.argb = c; o.ellipsis = 1;
    emit(ectx, &o);
}
static uint32_t mix(uint32_t a, uint32_t b, float t)      /* a + (b - a) t, opaque */
{
    int k, out = 0;
    for (k = 0; k < 3; k++) {
        const int ca = (int)((a >> (k * 8)) & 255), cb = (int)((b >> (k * 8)) & 255);
        out |= ((int)(ca + (cb - ca) * t + 0.5f) & 255) << (k * 8);
    }
    return 0xff000000u | (uint32_t)out;
}
static uint32_t track_colour(const home_model_t *h) { return h->track[h->selected & 15].color | 0xff000000u; }

/* ---------------------------------------------------------------- header with three crumbs */
void song_walk_header3(home_model_t *home, const char *crumb3, emit_fn emit, void *ectx)
{
    char b[48];
    pbdetail_walk_header(home, "p0064_titleplayback", emit, ectx);
    if (!crumb3) return;
    statusbar_restore(184, 300, emit, ectx);                  /* PLAYBACK becomes a grey crumb (stock _off) [uipolish] */
    pic(emit, ectx, "p0064_titleplayback_off", 184, 10, 100, 0);
    pic(emit, ectx, "p0051_titlejoint", 266, 13, 100, 0);    /* crumb x + picture width, as title_walk's 74 + 101 */
    snprintf(b, sizeof b, "%s_on", crumb3);
    pic(emit, ectx, b, 275, 10, 100, 0);
}

/* ---------------------------------------------------------------- list popup */
#define POP_X 110
#define POP_W 580
#define POP_ROW 28
void song_popup_walk(const song_popup_t *p, emit_fn emit, void *ectx)
{
    int i;
    const int y0 = p->y0, rows_y = y0 + 39, h = 39 + p->visible * POP_ROW + 4;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0x99000000u);   /* the page behind dimmed (stock) */
    fill(emit, ectx, POP_X, y0, POP_W, h, 0xff31495au);         /* frame + title bar (stock 49,73,90) */
    fill(emit, ectx, POP_X + 2, rows_y - 2, POP_W - 4, p->visible * POP_ROW + 4, 0xff000000u);
    text(emit, ectx, p->title, POP_X + 21, y0 + 6, 400, 28, 20, 0, TXT_WHITE);
    for (i = 0; i < p->visible && p->top + i < p->n; i++) {
        const int r = p->top + i, y = rows_y + i * POP_ROW, sel = r == p->cursor;
        const int hdr = p->header && p->header[r];
        if (hdr) skin_sliced("p0403_listsubtitle", NULL, POP_X + 4, y, POP_W - 18, POP_ROW, emit, ectx);
        else skin_sliced("p0411_genlist", sel ? "3fcs" : "1nrm", POP_X + 4, y, POP_W - 18, POP_ROW, emit, ectx);
        text(emit, ectx, p->rows[r], POP_X + (hdr || !p->header ? 19 : 39), y, POP_W - 60, POP_ROW, 20, 0,
             hdr ? TXT_LIST : p->value1 ? (r + 1 == p->value1 ? TXT_SEL : sel ? 0xff000000u : TXT_LIST) : sel ? TXT_SEL : TXT_LIST);
    }
    {   /* [ui] listwin.h */
        int ty, th;
        if (listwin_thumb(p->n, p->visible, p->top, p->visible * POP_ROW - 8, 12, &ty, &th))
            skin_sliced("p0405_scrollbar", NULL, POP_X + POP_W - 12, rows_y + 2 + ty, 3, th, emit, ectx);
    }
}
int song_popup_inside(const song_popup_t *p, int x, int y)
{
    return x >= POP_X && x < POP_X + POP_W && y >= p->y0 && y < p->y0 + 43 + p->visible * POP_ROW;
}

/* ---------------------------------------------------------------- LFO full page (L_620) */
static void left_button(int i, emit_fn emit, void *ectx)
{
    skin_sliced("p0001_genbtn", "1nrm", 18, 108 + 70 * i, 112, 64, emit, ectx);
}
/* [integrate] a greyed left button: the whole genbtn at 30 % as stock's disabled buttons (scenes_setslice_nosample.png:
 * body 8,16,16 -> 2,4,4), like the greyed popup buttons (project.c) */
typedef struct { emit_fn emit; void *ectx; } dim_ctx;
static void dim_emit(void *v, const draw_op_t *o)
{
    dim_ctx *d = v;
    draw_op_t q = *o;
    q.opacity = (q.opacity ? q.opacity : 100) * 30 / 100;
    d->emit(d->ectx, &q);
}
static void left_button_dim(int i, emit_fn emit, void *ectx)
{
    dim_ctx d = {emit, ectx};
    skin_sliced("p0001_genbtn", "1nrm", 18, 108 + 70 * i, 112, 64, dim_emit, &d);
}
static void value_box(int y, const char *picname, const char *txt, emit_fn emit, void *ectx)
{
    skin_sliced("p0025_parambase", NULL, 26, y, 96, 26, emit, ectx);
    if (picname && skin_picture(picname)) pic(emit, ectx, picname, 27, y + 6, 100, 0);
    else text(emit, ectx, txt, 26, y, 96, 26, 15, 1, TXT_WHITE);
}

void lfofull_walk(lfofull_model_t *m, emit_fn emit, void *ectx)
{
    fill(emit, ectx, 0, 100, SCREEN_W, 291, 0xff000000u);
    pbdetail_walk_header(m->home, "p0071_titlelfo", emit, ectx);
    left_button(0, emit, ectx); left_button(1, emit, ectx); left_button(2, emit, ectx); left_button(3, emit, ectx);
    pic(emit, ectx, "p5091_destination", 26, 118, 100, 0);
    value_box(138, m->dest_pic, m->dest_text, emit, ectx);
    pic(emit, ectx, "p5092_shape", 26, 188, 100, 0);
    value_box(208, m->shape_pic, "", emit, ectx);
    pic(emit, ectx, "p5072_setup", 21, 264, 100, 0);
    pic(emit, ectx, "p5073_sync", 21, 334, 100, 0);
    skin_sliced("p0021_indicator", m->sync ? "on" : "off", 26, 323, 96, 4, emit, ectx);
    lfofull_walk_graph(m, emit, ectx);
}
/* graph: frames c001 (3 px) / c083 (1 px), centre line c132, the wave in the track colour, 2 px. [lfoanim] head
 * (head > 0: playing, UTILITY ANIMATED FX ICONS on): the TRACK MENU LFO tile's look - the wave at 0.3 of the track colour, a trail
 * of one cycle behind the head brightening to full, and a head (6x6, the track colour lifted halfway to white) */
void lfofull_walk_graph(const lfofull_model_t *m, emit_fn emit, void *ectx)
{
    int x;
    const uint32_t col = track_colour(m->home);
    const int trail = LFOG_W / 4, hx = m->head - 1;
    fill(emit, ectx, LFOG_BOX_X, LFOG_BOX_Y, LFOG_BOX_W, LFOG_BOX_H, 0xff000000u);
    frame(emit, ectx, 145, 107, 638, 276, 3, skin_color(1));
    frame(emit, ectx, 146, 108, 636, 274, 1, skin_color(83));
    fill(emit, ectx, 148, 245, 632, 1, skin_color(132));
    for (x = 0; x < LFOG_W; x++) {
        const float v0 = m->wave[x], v1 = x + 1 < LFOG_W ? m->wave[x + 1] : v0;
        int y0 = LFOG_Y + (int)((1.0f - v0) * 0.5f * (LFOG_H - 2) + 0.5f);
        int y1 = LFOG_Y + (int)((1.0f - v1) * 0.5f * (LFOG_H - 2) + 0.5f);
        const int top = y0 < y1 ? y0 : y1, bot = y0 < y1 ? y1 : y0;
        uint32_t c = col;
        if (hx >= 0) {
            const int d = (hx - x + LFOG_W) % LFOG_W;
            const float k = d < trail ? 1.0f - 0.7f * (float)d / trail : 0.3f;
            c = 0xff000000u | (uint32_t)((col >> 16 & 255) * k) << 16 | (uint32_t)((col >> 8 & 255) * k) << 8 | (uint32_t)((col & 255) * k);
        }
        fill(emit, ectx, LFOG_X + x, top, 2, bot - top + 2, c);
    }
    if (hx >= 0 && hx < LFOG_W) {
        const int y = LFOG_Y + (int)((1.0f - m->wave[hx]) * 0.5f * (LFOG_H - 2) + 0.5f);
        const uint32_t r = col >> 16 & 255, g = col >> 8 & 255, b = col & 255;
        fill(emit, ectx, LFOG_X + hx - 2, y - 2, 6, 6, 0xff000000u | (r + (255 - r) / 2) << 16 | (g + (255 - g) / 2) << 8 | (b + (255 - b) / 2));
    }
}
int lfofull_button_at(int x, int y)
{
    int i;
    for (i = 0; i < 4; i++) if (sp16_in(x, y, 18, 108 + 70 * i, 112, 64)) return i + 1;
    return 0;
}

/* ---------------------------------------------------------------- SET SCALE (L_502) */
static uint32_t scale_col(int state, uint32_t tc)
{
    switch (state) {
        case SC_ROOT: return tc;
        case SC_SEL: return 0xffffffffu;
        case SC_PLAY: return mix(0xff8c8c8cu, tc, 0.394f);   /* stock: fitted to track colours 1 and 2 */
        default: return mix(0xff1d1d1du, tc, 0.113f);
    }
}
void setscale_walk(setscale_model_t *m, emit_fn emit, void *ectx)
{
    int i;
    const uint32_t tc = track_colour(m->home);
    fill(emit, ectx, 0, 100, SCREEN_W, 291, 0xff000000u);
    if (m->midi) pbdetail_walk_header(m->home, "p0066_titlesetscale", emit, ectx);   /* [miditracks] HOME > TRACK MENU > SET SCALE */
    else song_walk_header3(m->home, "p0066_titlesetscale", emit, ectx);
    left_button(0, emit, ectx);
    if (m->chords_mode) {                                      /* [chords] PADS = CHORDS: the box opens the CHORDS page;
                                                                  grey label as p4101_scale (ink 90,105,115) */
        text(emit, ectx, "CHORDS", 26, 114, 96, 22, 15, 1, 0xff5a6973u);
        value_box(138, NULL, m->chords_text ? m->chords_text : "", emit, ectx);
    } else {
        pic(emit, ectx, "p4101_scale", 26, 118, 100, 0);
        value_box(138, m->scale_pic, m->scale_text ? m->scale_text : "", emit, ectx);   /* [midiimport] text */
    }
    if (m->drum && m->map_text) {                              /* [drumguides] MAP button: opens the drum map list */
        left_button(1, emit, ectx);
        text(emit, ectx, "MAP", 26, 184, 96, 22, 15, 1, TXT_LIST);
        value_box(208, NULL, m->map_text, emit, ectx);
    }
    if (m->pads_text) {                                        /* [chords] PADS: NOTES / CHORDS (a drop-down), built as SCALE */
        const int s = m->pads_slot >= 1 && m->pads_slot <= 2 ? m->pads_slot : 1;
        left_button(s, emit, ectx);
        text(emit, ectx, "PADS", 26, 114 + 70 * s, 96, 22, 15, 1, 0xff5a6973u);
        value_box(138 + 70 * s, NULL, m->pads_text, emit, ectx);
    }
    for (i = 0; i < 52 && !m->drum && !m->chords_mode; i++) {   /* [chords] no map in CHORDS either */                     /* [midiimport] DRUM MAP: no scale map */                                  /* 4 columns x 13 rows, row 0 at the bottom */
        const int col = i % 4, row = i / 4, x = 149 + col * 44, y = 363 - row * 21;
        fill(emit, ectx, x, y, 40, 17, scale_col(m->cell[i], tc));
        if (m->cell_root_mark[i]) pic(emit, ectx, "p4102_roots", x + 1, y + 1, 100, 0);
    }
    if (!m->drum && !m->chords_mode) skin_sliced("p1151_selectcursor", NULL, 144, 363 - (m->window_row + 3) * 21 - 5, 182, 90, emit, ectx);
    for (i = 0; i < 16; i++) {
        const int col = i % 4, row = i / 4, x = 340 + col * 112, y = 318 - row * 70;
        {   /* [uipolish] stock mt_setscale: the pad is the whole 106 x 64 cell with 2 px rounded corners (corner pixel
             * ~28 %, its two neighbours ~90 % of the colour); ours was 1 px inset with square corners */
            const uint32_t pc = scale_col(m->pad[i], tc), c1 = mix(0xff000000u, pc, 0.28f), c2 = mix(0xff000000u, pc, 0.90f);
            int k;
            fill(emit, ectx, x + 1, y, 104, 64, pc);
            fill(emit, ectx, x, y + 1, 1, 62, pc); fill(emit, ectx, x + 105, y + 1, 1, 62, pc);
            for (k = 0; k < 4; k++) {
                const int cx = k & 1 ? x + 105 : x, cy = k & 2 ? y + 63 : y, dx = k & 1 ? -1 : 1, dy = k & 2 ? -1 : 1;
                fill(emit, ectx, cx, cy, 1, 1, c1);
                fill(emit, ectx, cx + dx, cy, 1, 1, c2); fill(emit, ectx, cx, cy + dy, 1, 1, c2);
            }
        }
        if (m->pad_root_mark[i]) pic(emit, ectx, "p4103_rootm", x + 2, y + 2, 100, 0);
        if (m->label[i][0]) {   /* [uipolish] stock mt_setscale: "C#5" ink 32 x 15 at y +27..+41 (ours was 2 px high, wide) */
            draw_op_t o;
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = m->label[i]; o.x = x + 8; o.y = y + 42; o.w = 90; o.h = 24; o.clip_y = y + 18;
            o.size = 21; o.xscale = 80; o.align = 1; o.argb = TXT_PAD; o.ellipsis = 1;
            emit(ectx, &o);
        }
    }
}
/* 1 = SCALE, 2 = MAP ([drumguides] only drawn in DRUM MAP; the page checks), 0 = none */
int setscale_button_at(int x, int y) { return sp16_in(x, y, 18, 108, 112, 64) ? 1 : sp16_in(x, y, 18, 178, 112, 64) ? 2 : sp16_in(x, y, 18, 248, 112, 64) ? 3 : 0; }
int setscale_pad_at(int x, int y)
{
    int i;
    for (i = 0; i < 16; i++) if (sp16_in(x, y, 340 + (i % 4) * 112, 318 - (i / 4) * 70, 106, 64)) return i;
    return -1;
}

/* ---------------------------------------------------------------- SET SLICE (L_501) */
#define SL_L0 110
#define SL_LH 98
#define SL_R0 211
#define SL_OVY 337
#define SL_OVH 36
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }   /* [setslice] */
static void lane(emit_fn emit, void *ectx, const float *mn, const float *mx, int y0, int h, uint32_t c)
{
    int x;
    const int mid = y0 + h / 2;
    for (x = 0; x < SLV_W; x++) {
        int a = mid - (int)(mx[x] * (h / 2 - 1)), b = mid - (int)(mn[x] * (h / 2 - 1));
        if (b < a) { const int t = a; a = b; b = t; }
        fill(emit, ectx, SLV_X + x, a, 1, b - a + 1, c);
    }
    fill(emit, ectx, SLV_X, mid, SLV_W, 1, c);
}
void setslice_walk(setslice_model_t *m, emit_fn emit, void *ectx)
{
    static const char *lbl[4] = {"p4030_addslice", "p4031_deleteslice", "p4032_gridslice", NULL};
    int i;
    const uint32_t tc = track_colour(m->home), sel_fill = 0x6600ff00u;   /* c153 green at 40 % (layout) */
    fill(emit, ectx, 0, 100, SCREEN_W, 291, 0xff000000u);
    song_walk_header3(m->home, "p0065_titlesetslice", emit, ectx);
    for (i = 0; i < 3; i++) {                                   /* DUMP SLICE TO SEQUENCE (bt 4): not shown by stock
                                                                   1.60 on mastress (UNVERIFIED condition) */
        const int act = i == 0 ? m->can_add : i == 1 ? m->can_delete : m->nslice > 0;   /* [scenes] no sample: greyed (stock) */
        if (act) left_button(i, emit, ectx); else left_button_dim(i, emit, ectx);
        pic(emit, ectx, lbl[i], 21, 124 + 70 * i, act ? 100 : 30, 0);
    }
    if (m->nslice <= 0) {                                       /* [integrate] no sample: the empty frame only, as
                                                                   stock scenes_setslice_nosample.png (160..743 x 108..310) */
        frame(emit, ectx, 160, 108, 584, 203, 1, skin_color(83));
        pic(emit, ectx, "p0360_guidebase2", 754, 138, 100, 0);
        pic(emit, ectx, "p0358_guideh", 766, 172, 100, 0);
        return;
    }
    /* detail frame + lane tabs */
    frame(emit, ectx, 145, 107, 600, 205, 3, skin_color(1));
    frame(emit, ectx, 146, 108, 598, 203, 1, skin_color(83));
    /* [setslice] the lane tabs as LS_L_501 (ds_6 / ds_7 c001 15 x 100, ds_1 / ds_2 c083 13 x 98, ds_5 c001 + ds_3 c083
       across at 208..210); was one c083 strip from row 109 (emulator diff vs setslice_ss0) */
    if (m->stereo) {
        fill(emit, ectx, 147, 109, 15, 100, skin_color(1)); fill(emit, ectx, 148, 110, 13, 98, skin_color(83));
        fill(emit, ectx, 147, 210, 15, 100, skin_color(1)); fill(emit, ectx, 148, 211, 13, 98, skin_color(83));
        fill(emit, ectx, 147, 208, 596, 3, skin_color(1)); fill(emit, ectx, 147, 209, 596, 1, skin_color(83));
    } else { fill(emit, ectx, 147, 109, 15, 201, skin_color(1)); fill(emit, ectx, 148, 110, 13, 199, skin_color(83)); }
    pic(emit, ectx, "p4013_soundl", 149, 153, 100, 0);
    if (m->stereo) pic(emit, ectx, "p4014_soundr", 149, 254, 100, 0);
    if (m->wl) {               /* [wavelook] */
        wl_lane_t L[2];
        L[0].y = 0; L[0].h = m->stereo ? SL_LH : SL_LH * 2 + 3; L[0].col = m->tdet[0]; L[0].gain = 1.0f;
        L[1].y = SL_R0 - SL_L0; L[1].h = SL_LH; L[1].col = m->tdet[1]; L[1].gain = 1.0f;
        m->wl(WLS_SL_DETAIL, SLV_X, SL_L0, SLV_W, SL_LH * 2 + 3, L, m->stereo ? 2 : 1, tc, emit, ectx);
    } else
    if (m->stereo) { lane(emit, ectx, m->dmin[0], m->dmax[0], SL_L0, SL_LH, tc); lane(emit, ectx, m->dmin[1], m->dmax[1], SL_R0, SL_LH, tc); }
    else lane(emit, ectx, m->dmin[0], m->dmax[0], SL_L0, SL_LH * 2 + 3, tc);
    /* overview: whole file; its frame is the zoom window box (stock: 160..743 x 328..381 at zoom 0, a box round the
       shown range when zoomed; the small arrows hug it) */
    if (m->wl) {               /* [wavelook] */
        wl_lane_t L; L.y = 0; L.h = SL_OVH; L.col = m->tov; L.gain = 1.0f;
        m->wl(WLS_SL_OVER, SLV_X, SL_OVY, SLV_W, SL_OVH, &L, 1, tc, emit, ectx);
    } else
    for (i = 0; i < SLV_W; i++) {
        const int hh = (int)(m->opk[i] * (SL_OVH / 2 - 1));
        fill(emit, ectx, SLV_X + i, SL_OVY + SL_OVH / 2 - hh, 1, 2 * hh + 1, tc);
    }
    {
        const int w0 = m->win_x1 > m->win_x0 ? m->win_x0 : 160, w1 = m->win_x1 > m->win_x0 ? m->win_x1 : 743;
        frame(emit, ectx, w0, 328, w1 - w0 + 1, 54, 1, skin_color(83));   /* [setslice] rows 328..381 (stock) */
        pic(emit, ectx, "p4011_guidearrowl", w0 - 12, 372, 100, 0);
        pic(emit, ectx, "p4012_guidearrowr", w1 + 6, 372, 100, 0);
    }
    /* [setslice] stock settingDetailParts order: slice lines (c094, every line), the selected slice (c153 veil), the
       16-pad window bar (c082, 2 rows at the lane foot; overview: its last row), then the flags, POSITION and the
       playhead on top. Detail parts only inside the shown range (x = the zoom range's columns). */
    {
        const int xl = SLV_X, xr = SLV_X + SLV_W;               /* detail columns [xl, xr) */
        const uint32_t lc = skin_color(94);
        for (i = 0; i < m->nslice; i++) {                       /* stock: the slice starts (no line at the file end) */
            const int x = m->line_x[i], ox = m->ov_line_x[i];
            if (x >= xl && x < xr) fill(emit, ectx, x, SL_DET_Y, i == m->drag ? 2 : 1, SL_DET_H - 1, lc);
            fill(emit, ectx, ox, SL_OV_Y, 1, SL_OV_H - 1, lc);
        }
        if (m->sel >= 0 && m->sel < m->nslice) {
            const int a = clampi(m->line_x[m->sel], xl, xr), b = clampi(m->line_x[m->sel + 1], xl, xr);
            fill(emit, ectx, a, SL_DET_Y, b - a, SL_DET_H - 1, sel_fill);
            fill(emit, ectx, m->ov_line_x[m->sel], SL_OV_Y, m->ov_line_x[m->sel + 1] - m->ov_line_x[m->sel], SL_OV_H - 1, sel_fill);
        }
        if (m->stereo) {                                        /* stock: the L / R divider stays over lines and veil */
            fill(emit, ectx, 147, 208, 596, 3, skin_color(1)); fill(emit, ectx, 147, 209, 596, 1, skin_color(83));
        }
        for (i = 0; i < m->nslice; i++) {
            /* stock LS_L_501: the number flag = 20 x 20 black box framed c094 on the line, the slice number in the
               p0131..p0140 digits (tinted c094; one digit at +7, two at +4 / +10); the pad flag = p4073 base in the
               track colour + p4072 frame at (x, 288) with the PAD number p10xx_padnoN at (x + 2, 290) */
            char b[24];
            const int x = m->line_x[i], pad = i - m->window, num = i + 1;
            if (pad >= 0 && pad < 16) pic(emit, ectx, "p4071_padmarker", m->ov_line_x[i], 373, 100, 0);
            if (x < xl || x >= xr) continue;                    /* the flags ride on the lines in view */
            if (x + 20 <= SLV_X + SLV_W + 4) {
                fill(emit, ectx, x, 110, 20, 20, 0xff000000u);
                frame(emit, ectx, x, 110, 20, 20, 1, lc);
                if (num >= 10) {
                    snprintf(b, sizeof b, "p%04d_scalenum%d", 131 + num / 10, num / 10); pic(emit, ectx, b, x + 4, 116, 100, lc);
                    snprintf(b, sizeof b, "p%04d_scalenum%d", 131 + num % 10, num % 10); pic(emit, ectx, b, x + 10, 116, 100, lc);
                } else { snprintf(b, sizeof b, "p%04d_scalenum%d", 131 + num, num); pic(emit, ectx, b, x + 7, 116, 100, lc); }
                if (pad >= 0 && pad < 16) {                     /* pads 1..16 on slices window .. window + 15 */
                    pic(emit, ectx, "p4073_padmarkerbase", x, 288, 100, tc);
                    pic(emit, ectx, "p4072_padmarkerflame", x, 288, 100, 0);
                    snprintf(b, sizeof b, "p%04d_padno%d", 1011 + pad, pad + 1); pic(emit, ectx, b, x + 2, 290, 100, 0);
                }
            }
        }
        if (m->nslice > 0 && m->window >= 0 && m->window < m->nslice) {   /* the window bar over the pad flags (stock) */
            const int e = m->window + 16 < m->nslice ? m->window + 16 : m->nslice;
            const int a = clampi(m->line_x[m->window], xl, xr), b = clampi(m->line_x[e], xl, xr);
            fill(emit, ectx, a, SL_DET_Y + SL_DET_H - 3, b - a, 2, skin_color(82));
            fill(emit, ectx, m->ov_line_x[m->window], SL_OV_Y + SL_OV_H - 1, m->ov_line_x[e] - m->ov_line_x[m->window], 1, skin_color(82));
        }
        if (m->pos_x != PH_NONE && m->pos_x >= xl && m->pos_x < xr) {
            fill(emit, ectx, m->pos_x - 1, SL_DET_Y, 4, SL_DET_H, 0xff000000u);
            fill(emit, ectx, m->pos_x, SL_DET_Y, 2, SL_DET_H, lc);
        }
        if (m->ov_pos_x != PH_NONE) {
            fill(emit, ectx, m->ov_pos_x - 1, SL_OV_Y, 4, SL_OV_H, 0xff000000u);
            fill(emit, ectx, m->ov_pos_x, SL_OV_Y, 2, SL_OV_H, lc);
        }
        if (m->play_x != PH_NONE && m->play_x >= xl - 2 && m->play_x <= xr + 1) {   /* the playhead (c001 / c091) */
            fill(emit, ectx, m->play_x - 1, SL_DET_Y, 4, SL_DET_H, 0xff000000u);
            fill(emit, ectx, m->play_x, SL_DET_Y, 2, SL_DET_H, 0xffffffffu);
        }
        if (m->ov_play_x != PH_NONE) {
            fill(emit, ectx, m->ov_play_x - 1, SL_OV_Y, 4, SL_OV_H, 0xff000000u);
            fill(emit, ectx, m->ov_play_x, SL_OV_Y, 2, SL_OV_H, 0xffffffffu);
        }
    }
    pic(emit, ectx, "p0360_guidebase2", 754, 138, 100, 0);      /* zoom guide (picture only) */
    pic(emit, ectx, "p0358_guideh", 766, 172, 100, 0);
}
int setslice_button_at(int x, int y)
{
    int i;
    for (i = 0; i < 3; i++) if (sp16_in(x, y, 18, 108 + 70 * i, 112, 64)) return i + 1;
    return 0;
}
int setslice_line_at(const setslice_model_t *m, int x, int y)
{
    int i, best = -1, bd = 9;
    if (y < 108 || y > 312) return -1;
    for (i = 1; i < m->nslice; i++) {
        const int d = x > m->line_x[i] ? x - m->line_x[i] : m->line_x[i] - x;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}
int setslice_slice_at(const setslice_model_t *m, int x, int y)
{
    int i;
    const int *lx = y >= 327 ? m->ov_line_x : m->line_x;     /* [setslice] the overview has its own (whole file) x */
    if (!((y >= 108 && y < 312) || (y >= 327 && y < 383)) || x < SLV_X || x >= SLV_X + SLV_W) return -1;
    for (i = 0; i < m->nslice; i++) if (x >= lx[i] && x < lx[i + 1]) return i;
    return x < lx[0] ? 0 : m->nslice - 1;
}

/* ---------------------------------------------------------------- GRID SLICE popup */
void gridslice_walk(int count, emit_fn emit, void *ectx)
{
    char b[8];
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0x99000000u);
    fill(emit, ectx, 110, 74, 580, 334, 0xff31495au);
    fill(emit, ectx, 112, 110, 576, 296, 0xff000000u);
    text(emit, ectx, "GRID SLICE", 110, 76, 580, 32, 20, 1, TXT_WHITE);
    text(emit, ectx, "GRID SLICE current SAMPLE to:", 110, 146, 580, 28, 19, 1, TXT_LIST);
    text(emit, ectx, "Previous SLICES will be lost.", 110, 176, 580, 28, 19, 1, TXT_LIST);
    frame(emit, ectx, 205, 211, 390, 98, 1, skin_color(83));
    snprintf(b, sizeof b, "%02d", count);   /* [setslice] stock shows "01" (emulator m_51gridlo) */
    text(emit, ectx, b, 205, 211, 390, 98, 44, 1, TXT_LIST);
    pic(emit, ectx, "p0360_guidebase2", 552, 213, 100, 0);
    pic(emit, ectx, "p0357_guidev", 566, 222, 100, 0);
    skin_sliced("p0001_genbtn", "1nrm", 205, 347, 189, 50, emit, ectx);
    skin_sliced("p0001_genbtn", "1nrm", 406, 347, 189, 50, emit, ectx);
    text(emit, ectx, "CANCEL", 205, 347, 189, 50, 20, 1, TXT_LIST);
    text(emit, ectx, "OK", 406, 347, 189, 50, 20, 1, TXT_LIST);
}
int gridslice_hit(int x, int y)
{
    if (sp16_in(x, y, 205, 347, 189, 50)) return 1;
    if (sp16_in(x, y, 406, 347, 189, 50)) return 2;
    return x >= 110 && x < 690 && y >= 74 && y < 408 ? 3 : 0;
}

/* ---------------------------------------------------------------- SCENE MANAGER [scenes] */
static void sm_decide(void *ctx, const char *path, const part_t *p, choice_t *ch)
{
    scenemgr_model_t *m = ctx;
    const int in_bar = PM_HAS(path, "/ref_1_L_100/"), in_head = PM_HAS(path, "/ref_1_L_110_1/");
    if (!in_bar && !in_head) {
        if (p->kind == P_REF && (!strcmp(p->pic, "100") || !strcmp(p->pic, "110_1"))) return;
        ch->show = 0;
        return;
    }
    home_decide(m->home, path, p, ch);
    if (in_bar && PM_HAS(p->key, "f_1_p0051_titlejoint")) ch->show = 1;
    if (in_head && !strcmp(p->key, "bt_1_p0016_trsptbtn")) ch->state = "2slc";      /* the SCENE / PATTERN box lit */
    if (in_head && (PM_HAS(p->key, "p0195_scene") || PM_HAS(p->key, "p0196_pattern"))) ch->state = "on";   /* [uipolish]
                                                     * stock (song_scenemgr_pattern.png): the lit box's labels are white */
}
static uint32_t dark(uint32_t c, float k) { return mix(0xff000000u, c, k); }
static void tile(emit_fn emit, void *ectx, int x, int y, int h, uint32_t c, int bar_white, int num, int framed)
{
    char b[4];
    fill(emit, ectx, x, y, 39, h, c);
    fill(emit, ectx, x + 5, y + 4, 29, 5, bar_white ? 0xffffffffu : dark(c, 0.68f));
    snprintf(b, sizeof b, "%d", num);
    text(emit, ectx, b, x, y + h / 2 - 13, 39, 30, 15, 1, TXT_PAD);
    if (framed) { frame(emit, ectx, x - 2, y - 2, 43, h + 4, 2, 0xffffffffu); frame(emit, ectx, x, y, 39, h, 1, 0xff000000u); }
}
static void sm_button(emit_fn emit, void *ectx, int x, int y, const char *label, int enabled)
{
    skin_sliced("p0001_genbtn", "1nrm", x, y, 126, 50, emit, ectx);
    if (!enabled) fill(emit, ectx, x, y, 126, 50, 0xb4000000u);          /* stock disabled look (bg 16 -> 4) */
    text(emit, ectx, label, x, y, 126, 50, 20, 1, enabled ? TXT_LIST : 0xff3b4140u);
}
#define SEQ_X 113
#define SEQ_Y 146
static int seq_x(int step) { return SEQ_X + step * 656 / 64; }
static void sm_seq(scenemgr_model_t *m, emit_fn emit, void *ectx)
{
    int t, j, b;
    char s[24];
    fill(emit, ectx, 99, 122, 683, 200, skin_color(171));
    pic(emit, ectx, "p1401_seqheader", 99, 108, 100, 0);
    snprintf(s, sizeof s, "SCENE:%02d", m->seq_scene + 1);
    text(emit, ectx, s, 103, 107, 70, 14, 11, 0, 0xffa0a6adu);
    snprintf(s, sizeof s, "PATTERN:%02d", m->seq_pattern + 1);
    text(emit, ectx, s, 167, 107, 80, 14, 11, 0, 0xffa0a6adu);
    for (b = 0; b < 4; b++) {                                    /* bar / beat labels and lines */
        const int x0 = SEQ_X + 164 * b;
        for (j = 0; j < 4; j++) {
            fill(emit, ectx, x0 + 41 * j, 122, 2, 24, skin_color(j ? 173 : 172));
            snprintf(s, sizeof s, "%d.%d", b + 1, j + 1);
            text(emit, ectx, s, x0 + 41 * j + 4, 124, 36, 20, j ? 12 : 15, 0, j ? 0xff8a949cu : TXT_WHITE);
        }
    }
    fill(emit, ectx, SEQ_X, SEQ_Y, 656, 175, skin_color(1));
    for (j = 0; j < 64; j++) {                                   /* columns: beat starts shaded, past the length dark */
        const int x = seq_x(j), w = seq_x(j + 1) - x;
        uint32_t c = j >= m->seq_len ? 0xff0a0b0cu : (j % 4 == 0 && j % 16 != 0) ? 0xff2a2d31u : 0xff050606u;
        for (t = 0; t < 16; t++) fill(emit, ectx, x + 1, SEQ_Y + 11 * t + 1, w - 1, 10, c);
    }
    for (b = 1; b < 4; b++) fill(emit, ectx, SEQ_X + 164 * b, SEQ_Y, 1, 175, 0xff7a1a1au);
    fill(emit, ectx, SEQ_X, 122, 2, 200, skin_color(172));
    for (t = 0; t < 16; t++) {
        char pn[32];
        const uint32_t tc = m->tcol[t] | 0xff000000u;
        fill(emit, ectx, 101, SEQ_Y + 11 * t, 12, 10, tc);
        snprintf(pn, sizeof pn, "p%04d_seqtracknum%d", 542 + t, t + 1);
        pic(emit, ectx, pn, 101, SEQ_Y + 11 * t, 100, 0);
        for (j = 0; j < 64; j++)
            if (m->steps[t] >> j & 1ull) fill(emit, ectx, seq_x(j) + 2, SEQ_Y + 11 * t + 2, seq_x(j + 1) - seq_x(j) - 3, 7, tc);
    }
    if (m->clip_shown) {                                         /* dotted copy cursor */
        static const char *cp[4] = {"p0535_copycursor2", "p0536_copycursor3", "p0537_copycursor4", "p0538_copycursor5"};
        pic(emit, ectx, cp[(m->clip_bars > 1 ? 2 : 0) + (m->clip_track < 0)], 112 + 164 * m->clip_bar,
            142 + 11 * (m->clip_track < 0 ? 0 : m->clip_track), 100, 0);
    }
    {   /* selection frame + guide arrows */
        const int fx = 112 + 164 * m->sel_bar, fy = 142 + 11 * (m->sel_track < 0 ? 0 : m->sel_track);
        const int fw = 4 + 164 * m->sel_bars, fh = m->sel_track < 0 ? 183 : 18;
        skin_sliced("p0541_seqselectcursor", NULL, fx, fy, fw, fh, emit, ectx);
        if (m->sel_vertical) {
            pic(emit, ectx, "p0560_seqguidearrowt", fx + fw, fy - 1, 100, 0);
            pic(emit, ectx, "p0561_seqguidearrowb", fx + fw, fy + 10, 100, 0);
        } else {
            pic(emit, ectx, "p0558_seqguidearrowl", fx + fw - 20, fy - 9, 100, 0);
            pic(emit, ectx, "p0559_seqguidearrowr", fx + fw - 9, fy - 9, 100, 0);
        }
    }
}
static const int TRK_SX[8] = {99, 143, 186, 229, 272, 315, 359, 402};
/* [songx] a row label with the bank letter for banks B-D ("SCENE" as stock for bank A) */
static void row_label(emit_fn emit, void *ectx, const char *name, int base, int x, int y)
{
    char b[16];
    if (base >= 16) snprintf(b, sizeof b, "%s %c", name, 'A' + base / 16); else snprintf(b, sizeof b, "%s", name);
    text(emit, ectx, b, x - 8, y, 80, 18, 13, 1, 0xff8a949cu);
}
static void sm_track(scenemgr_model_t *m, emit_fn emit, void *ectx)
{
    int i;
    fill(emit, ectx, 99, 165, 340, 1, 0xff474e5du);
    row_label(emit, ectx, "SCENE", m->scene_base, 237, 156);
    fill(emit, ectx, 450, 113, 332, 1, 0xff474e5du);
    text(emit, ectx, "TRACK", 584, 104, 64, 18, 13, 1, 0xff8a949cu);
    for (i = 0; i < 16; i++) {
        const uint32_t c = m->used[i] ? skin_color(51 + (m->colour[i] & 15)) : skin_color(67);
        const int x = TRK_SX[i & 7], y = i < 8 ? 171 : 249, a = m->scene_base + i;       /* [songx] bank */
        tile(emit, ectx, x, y, 73, c, a == m->cur_scene, a + 1, a == m->focus_scene);
    }
    for (i = 0; i < 16; i++) {
        const int x = 450 + 84 * (i & 3), y = 274 - 51 * (i >> 2);
        char b[4];
        /* user 2026-12-11: the tiles show what is in each track of the current scene, as the pads do: a track with a
         * sample (or a MIDI / THRU / PLUGIN track) is filled in its colour with its name; an empty track stays grey
         * (stock draws all 16 grey) */
        const track_view_t *tv = m->home ? &m->home->track[i] : NULL;
        const int has = tv && (tv->name[0] || tv->type != 0 || tv->plugin);
        uint32_t tc = has ? (tv->color | 0xff000000u) : 0xff5a616bu, ink = TXT_PAD;
        if (has) {
            const int lum = (int)((tc >> 16 & 255) * 299 + (tc >> 8 & 255) * 587 + (tc & 255) * 114) / 1000;
            ink = lum > 150 ? 0xff101418u : 0xffffffffu;
            if (tv->muted) tc = 0xff000000u | ((tc >> 1) & 0x7f7f7fu);              /* muted: dimmed, as HOME's strip */
        }
        fill(emit, ectx, x, y, 80, 48, tc);
        snprintf(b, sizeof b, "%d", i + 1);
        text(emit, ectx, b, x + 4, y + 1, 30, 16, 13, 0, has ? ink : TXT_PAD);
        if (has) text(emit, ectx, tv->name[0] ? tv->name : tv->type == 2 ? "MIDI" : tv->type == 1 ? "THRU" : "PLUGIN", x + 4, y + 26, 73, 16, 11, 0, ink);
        if (m->trk_copy == i) pic(emit, ectx, "p0539_copycursor6", x, y, 100, 0);
        if (m->trk_focus == i) { frame(emit, ectx, x - 2, y - 2, 84, 52, 2, 0xffffffffu); frame(emit, ectx, x, y, 80, 48, 1, 0xff000000u); }
    }
    if (m->trk_copy == 16) pic(emit, ectx, "p0540_copycursor7", 450, 120, 100, 0);
    if (m->trk_focus == 16) frame(emit, ectx, 450, 120, 332, 202, 2, 0xffffffffu);
    skin_sliced("p0001_genbtn", "1nrm", 656, 332, 126, 50, emit, ectx);
    skin_sliced("p0021_indicator", m->include_seq ? "on" : "off", 664, 337, 110, 4, emit, ectx);
    text(emit, ectx, "INCLUDE", 656, 340, 126, 22, 13, 1, TXT_LIST);
    text(emit, ectx, "SEQUENCE", 656, 355, 126, 22, 13, 1, TXT_LIST);
}
void scenemgr_walk(scenemgr_model_t *m, emit_fn emit, void *ectx)
{
    static const char *modes[3] = {"PATTERN", "SEQ.", "TRACK"};
    static const char *lbl[3] = {"COPY", "PASTE", "DELETE"};
    int i;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    skin_walk("200", 0, 0, sm_decide, m, emit, ectx);
    pic(emit, ectx, "p0085_titlescenemanager_on", 74, 10, 100, 0);
    home_walk_header(m->home, emit, ectx);
    for (i = 0; i < 3; i++) {                                    /* mode radio buttons */
        const int y = 108 + 72 * i;
        skin_sliced("p0001_genbtn", "1nrm", 18, y, 71, 69, emit, ectx);
        fill(emit, ectx, 22, y + 6, 3, 57, i == m->mode ? 0xffffffffu : 0xff3a3f45u);
        text(emit, ectx, modes[i], 25, y, 64, 69, 15, 1, TXT_LIST);
    }
    for (i = 0; i < 3; i++)
        sm_button(emit, ectx, 99 + 132 * i, 332, lbl[i], i == 0 ? m->en_copy : i == 1 ? m->en_paste : m->en_delete);
    if (m->mode == 1) sm_seq(m, emit, ectx);
    else if (m->mode == 2) sm_track(m, emit, ectx);
    else {
        text(emit, ectx, m->name, 104, 112, 300, 24, 15, 0, TXT_WHITE);
        if (m->pat_len[0]) text(emit, ectx, m->pat_len, 482, 112, 300, 24, 15, 2, 0xff8a949cu);   /* [polylong] */
        fill(emit, ectx, 99, 147, 683, 1, 0xff474e5du);
        row_label(emit, ectx, "SCENE", m->scene_base, 400, 138);                 /* [songx] */
        fill(emit, ectx, 99, 243, 683, 1, 0xff474e5du);
        row_label(emit, ectx, "PATTERN", m->pattern_base, 400, 234);
        for (i = 0; i < 16; i++) {
            const uint32_t c = m->used[i] ? skin_color(51 + (m->colour[i] & 15)) : skin_color(67);
            const int a = m->scene_base + i;                         /* [songx] bank */
            tile(emit, ectx, 99 + 43 * i, 160, 65, c, a == m->cur_scene, a + 1, a == m->focus_scene && m->focus_pattern < 0);
            if (a == m->copy_scene) pic(emit, ectx, "p0534_copycursor1", 99 + 43 * i, 160, 100, 0);
        }
        for (i = 0; i < 16; i++) {                               /* lit = the pattern has steps (stock isPatternEmpty) */
            const uint32_t c = m->pat_lit[i] ? skin_color(51 + (m->focus_colour & 15)) : skin_color(67);
            const int a = m->pattern_base + i;                       /* [songx] bank */
            tile(emit, ectx, 99 + 43 * i, 256, 65, c, m->focus_scene == m->cur_scene && a == m->cur_pattern, a + 1, a == m->focus_pattern);
            if (m->pat_lit[i] && m->pat_bars[i] > 4) {           /* [polylong] long pattern: its bars at the tile's foot */
                char b[8];
                snprintf(b, sizeof b, "%dB", m->pat_bars[i]);
                text(emit, ectx, b, 99 + 43 * i, 256 + 46, 39, 16, 11, 1, TXT_PAD);
            }
            if (a == m->copy_pattern) pic(emit, ectx, "p0534_copycursor1", 99 + 43 * i, 256, 100, 0);
        }
        skin_sliced("p0001_genbtn", "1nrm", 524, 332, 126, 50, emit, ectx);
        text(emit, ectx, "SCENE BPM", 524, 333, 126, 18, 12, 1, 0xff8a949cu);
        skin_sliced("p0025_parambase", NULL, 529, 353, 116, 24, emit, ectx);
        text(emit, ectx, m->bpm, 529, 353, 116, 24, 18, 1, TXT_WHITE);
        sm_button(emit, ectx, 656, 332, "FILE", m->en_file);
    }
    if (m->mode == 0 && !m->dock_on) {                           /* empty dock (stock PATTERN view) */
        fill(emit, ectx, 0, 404, SCREEN_W, 76, 0xff0d0f10u);
        fill(emit, ectx, 0, 403, SCREEN_W, 1, 0xff22272bu);
    } else {
        trackmenu_walk_dock(m->knob, NULL, emit, ectx);
        for (i = 0; i < 6; i++)                                  /* [songx] text labels (as the MIDI pages' dock) */
            if (m->dock_label[i] && m->dock_label[i][0])
                dock_text_label(emit, ectx, m->dock_label[i], i, m->dock_red[i], 0);   /* [uipolish] as the label pictures */
    }
}
int scenemgr_hit(const scenemgr_model_t *m, int x, int y, int *index)
{
    int i;
    for (i = 0; i < 3; i++) if (sp16_in(x, y, 18, 108 + 72 * i, 71, 69)) { *index = i; return 1; }
    for (i = 0; i < 3; i++) if (sp16_in(x, y, 99 + 132 * i, 332, 126, 50)) { *index = i; return 4 + i; }
    if (m->mode == 0) {
        for (i = 0; i < 16; i++) {
            if (sp16_in(x, y, 99 + 43 * i, 160, 39, 65)) { *index = i; return 2; }
            if (sp16_in(x, y, 99 + 43 * i, 256, 39, 65)) { *index = i; return 3; }
        }
        if (sp16_in(x, y, 524, 332, 126, 50)) return 7;
        if (sp16_in(x, y, 656, 332, 126, 50)) return 8;
    } else if (m->mode == 2) {
        for (i = 0; i < 16; i++) {
            if (sp16_in(x, y, TRK_SX[i & 7], i < 8 ? 171 : 249, 39, 73)) { *index = i; return 2; }
            if (sp16_in(x, y, 450 + 84 * (i & 3), 274 - 51 * (i >> 2), 80, 48)) { *index = i; return 9; }
        }
        if (sp16_in(x, y, 656, 332, 126, 50)) return 10;
    }
    return 0;
}

/* [masterkey] SET SCALE dock knob 4 label, in code (no skin picture): the stock dock-label grey (90,105,115) and size,
 * centred over the knob 4 column (x 426, w 87) on the labels' baseline (song_setscale.png rows 415..424). */
int SETSCALE_FOLLOW_SIZE = 13;
void setscale_walk_follow(emit_fn emit, void *ectx)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = "MASTER KEY"; o.x = 426; o.y = 425; o.w = 87; o.h = 14;
    o.align = 1; o.size = SETSCALE_FOLLOW_SIZE; o.xscale = 90; o.argb = 0xff5a6973u;
    emit(ectx, &o);
}

/* ---------------------------------------------------------------- [integrate] MASTER KEY: status item + popup
 * User 2026-11-26: the key readout is a status-bar item on every page with the stock status bar (left of the CPU
 * meter, x 401..493, the CPU meter's text style: size 14 / 85 %, baseline 21, grey 90,105,115, value 206,211,222);
 * "KEY --" dimmer while no key is set. Tapping it opens the MASTER KEY popup (mockup stockcheck/mock/A2_key_popup.png):
 * 400 x 260 frame at 200,110, stock title bar 49,73,90, black body, KEY value box (white frame) with the Camelot code
 * and the long name, A/B and OFF stock buttons (p0001_genbtn), close X (p0396_closebtn), three help lines. */
void keystatus_walk(const char *code, const char *name, emit_fn emit, void *ectx)
{
    draw_op_t o;
    const int on = code && name;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.y = 21; o.h = 17; o.clip_y = 6; o.size = 14; o.xscale = 85;
    o.text = "KEY"; o.x = 401; o.w = 26; o.align = 0; o.argb = on ? 0xff5a6973u : 0xff3a444bu; emit(ectx, &o);
    if (!on) { o.text = "--"; o.x = 425; o.w = 27; o.align = 2; emit(ectx, &o); return; }
    o.text = code; o.x = 425; o.w = 27; o.align = 2; o.argb = 0xffced3deu; emit(ectx, &o);
    o.text = name; o.x = 459; o.w = 34; o.align = 0; emit(ectx, &o);
    fill(emit, ectx, 454, 15, 2, 2, 0xffced3deu);
}

int KEYPOP_CODE_SIZE = 40, KEYPOP_NAME_SIZE = 26;
/* [uipolish] stock's popup look (p0352_popupbasetitle, as BPM/QUANTIZE), sized to its content (no help lines: the
 * encoder / selector use is in the manual; stock popups carry no instructions) */
void keypop_walk(const char *code, const char *longname, int focus, emit_fn emit, void *ectx)
{
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0x99000000u);          /* the page behind dimmed (stock) */
    skin_sliced("p0352_popupbasetitle", NULL, 200, 110, 400, 184, emit, ectx);
    text(emit, ectx, "MASTER KEY", 200, 110, 400, 38, 20, 1, TXT_WHITE);
    pic(emit, ectx, "p0396_closebtn", 561, 111, 100, 0);
    text(emit, ectx, "KEY", 222, 155, 231, 16, 12, 1, 0xff5a6973u);
    skin_sliced("p0356_framebase", "1nrm", 222, 175, 231, 99, emit, ectx);
    if (focus) frame(emit, ectx, 222, 175, 231, 99, 2, TXT_WHITE);
    if (code) {
        text(emit, ectx, code, 230, 175, 100, 99, KEYPOP_CODE_SIZE, 0, TXT_WHITE);
        text(emit, ectx, longname, 312, 175, 133, 99, KEYPOP_NAME_SIZE, 2, TXT_WHITE);
    } else text(emit, ectx, "OFF", 222, 175, 231, 99, KEYPOP_CODE_SIZE, 1, 0xff8a9095u);
    skin_sliced("p0001_genbtn", "1nrm", 466, 175, 112, 47, emit, ectx);
    skin_sliced("p0001_genbtn", "1nrm", 466, 228, 112, 47, emit, ectx);
    text(emit, ectx, "A/B", 466, 175, 112, 47, 18, 1, code ? TXT_WHITE : 0xff4a5055u);
    text(emit, ectx, "OFF", 466, 228, 112, 47, 18, 1, code ? TXT_WHITE : 0xff4a5055u);
}
int keypop_hit(int x, int y)
{
    if (sp16_in(x, y, 561, 111, 38, 36)) return 20;
    if (sp16_in(x, y, 466, 175, 112, 47)) return 2;
    if (sp16_in(x, y, 466, 228, 112, 47)) return 3;
    if (sp16_in(x, y, 222, 175, 231, 99)) return 1;
    return x >= 200 && x < 600 && y >= 110 && y < 294 ? 0 : -1;   /* [uipolish] the shorter popup */
}

/* ---------------------------------------------------------------- [lenpop] PATTERN LENGTH popup
 * User 2026-12-09: an easy, visible way to set a pattern's length, opened by tapping the header's BAR:BEAT:STEP
 * readout (stock: no touch action there). Stock popup look (p0352_popupbasetitle, as MASTER KEY), 764 x 284 at 18,100
 * (above the dock: knob 1 / 2 are BARS / LAST BAR while it is open, their boxes sit above those knobs). The readout
 * ("8 BARS", "3 BARS, LAST BAR 12 STEPS"), 16 bar boxes (tap = that many whole bars: whole bars in the track colour, a part
 * bar filled by its share, the rest framed), BARS and LAST BAR value boxes, OK. */
#define LENPOP_X 18
#define LENPOP_Y 100
#define LENPOP_W 764
#define LENPOP_H 284
#define LENPOP_BX 35                     /* bar boxes: 16 x 40, gap 6 = 730, centred */
#define LENPOP_BY 196
#define LENPOP_BW 40
#define LENPOP_BH 54
int LENPOP_READ_SIZE = 30;
void lenpop_walk(int len, uint32_t argb, emit_fn emit, void *ectx)
{
    char buf[40], num[8];
    const int full = len / 16, part = len % 16, bars = (len + 15) / 16, last = len - (len - 1) / 16 * 16;
    int i;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0x99000000u);          /* the page behind dimmed (stock) */
    skin_sliced("p0352_popupbasetitle", NULL, LENPOP_X, LENPOP_Y, LENPOP_W, LENPOP_H, emit, ectx);
    text(emit, ectx, "PATTERN LENGTH", LENPOP_X, LENPOP_Y, LENPOP_W, 38, 20, 1, TXT_WHITE);
    pic(emit, ectx, "p0396_closebtn", LENPOP_X + LENPOP_W - 39, LENPOP_Y + 1, 100, 0);
    if (full == 0) snprintf(buf, sizeof buf, "%d STEPS", len);
    else if (part == 0) snprintf(buf, sizeof buf, "%d %s", full, full == 1 ? "BAR" : "BARS");
    else snprintf(buf, sizeof buf, "%d BARS, LAST BAR %d STEPS", bars, part);   /* as the BARS / LAST BAR boxes */
    text(emit, ectx, buf, LENPOP_X, 146, LENPOP_W, 40, LENPOP_READ_SIZE, 1, TXT_WHITE);
    for (i = 0; i < 16; i++) {
        const int x = LENPOP_BX + 46 * i;
        uint32_t tc = 0xff5a6973u;
        if (i < full) { fill(emit, ectx, x, LENPOP_BY, LENPOP_BW, LENPOP_BH, argb); tc = TXT_WHITE; }
        else if (i == full && part) {
            const int w = LENPOP_BW * part / 16;
            fill(emit, ectx, x, LENPOP_BY, w, LENPOP_BH, argb);
            frame(emit, ectx, x, LENPOP_BY, LENPOP_BW, LENPOP_BH, 1, argb);
            tc = TXT_WHITE;
        } else frame(emit, ectx, x, LENPOP_BY, LENPOP_BW, LENPOP_BH, 1, 0xff3a444bu);
        snprintf(num, sizeof num, "%d", i + 1);
        text(emit, ectx, num, x, LENPOP_BY, LENPOP_BW, LENPOP_BH, 16, 1, tc);
    }
    /* over dock knobs 1 / 2 (value centres x 54 / 193; box 1 kept 6 px inside the popup frame) */
    text(emit, ectx, "BARS", 24, 266, 96, 16, 12, 1, 0xff5a6973u);
    text(emit, ectx, "LAST BAR", 145, 266, 96, 16, 12, 1, 0xff5a6973u);
    skin_sliced("p0356_framebase", "1nrm", 24, 284, 96, 86, emit, ectx);
    skin_sliced("p0356_framebase", "1nrm", 145, 284, 96, 86, emit, ectx);
    snprintf(num, sizeof num, "%d", bars);
    text(emit, ectx, num, 24, 284, 96, 86, LENPOP_READ_SIZE, 1, TXT_WHITE);
    snprintf(num, sizeof num, "%d", last);
    text(emit, ectx, num, 145, 284, 96, 86, LENPOP_READ_SIZE, 1, TXT_WHITE);
    skin_sliced("p0001_genbtn", "1nrm", 652, 304, 112, 47, emit, ectx);
    text(emit, ectx, "OK", 652, 304, 112, 47, 18, 1, TXT_WHITE);
}
int lenpop_hit(int x, int y)
{
    int i;
    if (sp16_in(x, y, LENPOP_X + LENPOP_W - 39, LENPOP_Y + 1, 38, 36)) return 20;
    for (i = 0; i < 16; i++) if (sp16_in(x, y, LENPOP_BX + 46 * i - 3, LENPOP_BY, LENPOP_BW + 6, LENPOP_BH)) return 1 + i;
    if (sp16_in(x, y, 24, 284, 96, 86)) return 30;
    if (sp16_in(x, y, 145, 284, 96, 86)) return 31;
    if (sp16_in(x, y, 652, 304, 112, 47)) return 40;
    return x >= LENPOP_X && x < LENPOP_X + LENPOP_W && y >= LENPOP_Y && y < LENPOP_Y + LENPOP_H ? 0 : -1;
}

/*
 */
static int sbpm10;
static const char *const SBPM_BT[4] = {"CLEAR", "PROJECT BPM", "CANCEL", "OK"};
static void sbpm_decide(void *ctx, const char *path, const part_t *p, choice_t *ch)
{
    const char *k = p->key;
    static char d[4][24];
    (void)ctx; (void)path;
    if (p->kind == P_TEXT) {
        const char *u = strchr(k, '_');
        const int i = u ? atoi(u + 1) : 0;
        ch->text = PM_HAS(k, "text_011") ? "SET SCENE BPM" : i >= 1 && i <= 4 ? SBPM_BT[i - 1] : NULL;
        ch->text_size = 20; ch->text_xscale = 90; ch->text_base = 19; ch->text_align = 1; ch->text_color = 0xffced3deu;
        if (PM_HAS(k, "text_011")) ch->text_color = 0xffffffffu;
        return;
    }
    if (PM_HAS(k, "p0370_bpmnumbar")) { ch->show = sbpm10 < 0; return; }
    if (PM_HAS(k, "p0395_bpmdot")) { ch->show = sbpm10 >= 0; return; }
    if (PM_HAS(k, "p0385_bpmnums")) {
        if (sbpm10 < 0) { ch->show = 0; return; }
        snprintf(d[3], 24, "p%04d_bpmnums%d", 385 + sbpm10 % 10, sbpm10 % 10); ch->pic = d[3]; return;
    }
    if (PM_HAS(k, "p0375_bpmnum")) {
        const int i = p->index - 1, v = i == 0 ? sbpm10 / 1000 % 10 : i == 1 ? sbpm10 / 100 % 10 : sbpm10 / 10 % 10;
        if (sbpm10 < 0) { ch->show = 0; return; }       /* stock: "060.0" (leading zero kept) */
        snprintf(d[i], 24, "p%04d_bpmnum%d", 375 + v, v); ch->pic = d[i]; return;
    }
}
void scenebpm_walk(int bpm10, emit_fn emit, void *ectx)
{
    sbpm10 = bpm10;
    skin_walk("158", 0, 0, sbpm_decide, NULL, emit, ectx);
}
int scenebpm_hit(int x, int y)
{
    int i;
    for (i = 0; i < 4; i++) if (sp16_in(x, y, i < 2 ? 128 + 136 * i : 406 + 136 * (i - 2), 310, 130, 50)) return i;
    return sp16_in(x, y, 109, 104, 582, 272) ? -1 : -2;
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
