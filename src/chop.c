/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [chop] UTILITY > SYSTEM > APPS > CHOP page drawing (see chop.h). Our own code; geometry from SET SLICE (songpages.c). */
#include <stdio.h>
#include <string.h>
#include "sp16.h"
#include "chop.h"
#include "project.h"
#include "trackmenu.h"

#define TXT_LIST  0xffcfd3deu
#define TXT_WHITE 0xffffffffu
#define TXT_PAD   0xff101010u
#define TXT_GREY  0xff5a6973u
#define TXT_RED   0xffb53839u
#define L0 110
#define LH 98
#define R0 211
#define OVY 337
#define OVH 36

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
static void pic(emit_fn emit, void *ectx, const char *name, int x, int y, int opacity)
{
    draw_op_t o;
    image_t *im = name ? skin_picture(name) : NULL;
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = opacity;
    emit(ectx, &o);
}
static void tpic(emit_fn emit, void *ectx, const char *name, int x, int y, uint32_t tint)   /* [chopslicer] tinted */
{
    draw_op_t o;
    image_t *im = name ? skin_picture(name) : NULL;
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100; o.tint = tint;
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
typedef struct { emit_fn emit; void *ectx; } dim_ctx;
static void dim_emit(void *v, const draw_op_t *o)
{
    dim_ctx *d = v;
    draw_op_t q = *o;
    q.opacity = (q.opacity ? q.opacity : 100) * 30 / 100;
    d->emit(d->ectx, &q);
}
static void button(int x, int y, int w, int h, int on, const char *pic_name, const char *label, emit_fn emit, void *ectx)
{
    if (on) skin_sliced("p0001_genbtn", "1nrm", x, y, w, h, emit, ectx);
    else { dim_ctx d = {emit, ectx}; skin_sliced("p0001_genbtn", "1nrm", x, y, w, h, dim_emit, &d); }
    if (pic_name && skin_picture(pic_name)) pic(emit, ectx, pic_name, x + 3, y + 16, on ? 100 : 30);
    else text(emit, ectx, label, x, y, w, h, 15, 1, on ? TXT_LIST : 0xff3b4140u);
}

static const int TOP_X[3] = {96, 230, 364};
#define TOP_W 128

void chop_hit_rect(int code, int *x, int *y, int *w, int *h)
{
    *x = *y = *w = *h = 0;
    if (code >= 1 && code <= 4) { *x = 18; *y = 108 + 70 * (code - 1); *w = 112; *h = 64; }
    else if (code >= 5 && code <= 7) { *x = TOP_X[code - 5]; *y = 36; *w = TOP_W; *h = 50; }
    else if (code == 8) { *x = 18; *y = 36; *w = 71; *h = 50; }
    else if (code == 9) { *x = 504; *y = 36; *w = 278; *h = 50; }
    else if (code == 10) { *x = CHV_X; *y = 108; *w = CHV_W; *h = 204; }
    else if (code == 11) { *x = CHV_X - 14; *y = 327; *w = CHV_W + 28; *h = 58; }
}
int chop_hit(int x, int y)
{
    int c;
    for (c = 1; c <= 11; c++) {
        int rx, ry, rw, rh;
        chop_hit_rect(c, &rx, &ry, &rw, &rh);
        if (sp16_in(x, y, rx, ry, rw, rh)) { sp16_hit[0] = rx; sp16_hit[1] = ry; sp16_hit[2] = rw; sp16_hit[3] = rh; return c; }
    }
    return 0;
}
int chop_line_at(const chop_model_t *m, int x, int y)
{
    int i, best = -1, bd = 9;
    if (y < 108 || y > 312) return -1;
    for (i = 0; i < m->nlines; i++) {
        const int d = x > m->line_x[i] ? x - m->line_x[i] : m->line_x[i] - x;
        if (m->line_k[i] < 0) continue;                        /* [slice1] slice 1's start moves too */
        if (d < bd) { bd = d; best = m->line_k[i]; }
    }
    return best;
}

void chop_walk(chop_model_t *m, emit_fn emit, void *ectx)
{
    static const char *lpic[4] = {"p4030_addslice", "p4031_deleteslice", NULL, NULL};
    static const char *top[3] = {"OPEN", "PROCESS", "EXPORT"};
    const uint32_t tc = m->home->track[m->home->selected & 15].color | 0xff000000u;
    int i;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    header_walk2(m->home, "p0061_titleutility", NULL, emit, ectx);
    statusbar_restore(74, 420, emit, ectx);                    /* crumbs: UTILITY > SYSTEM > APPS > CHOP ([uipolish] the bar's base,
                                                                * not a #000 box) */
    pic(emit, ectx, "p0061_titleutility_off", 74, 10, 100);
    {
        const image_t *u = skin_picture("p0061_titleutility_off");
        const int jx = u ? 74 + u->w : 150;
        draw_op_t o;
        pic(emit, ectx, "p0051_titlejoint", jx, 13, 100);
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = "SYSTEM > APPS > CHOP"; o.x = jx + 13; o.y = 22; o.w = 300; o.h = 18; o.size = 15; o.xscale = 90;
        o.argb = TXT_WHITE;
        emit(ectx, &o);
    }
    fill(emit, ectx, 92, 32, 410, 58, 0xff000000u);             /* the top row is ours (no BPM / SCENE boxes) */
    for (i = 0; i < 3; i++) button(TOP_X[i], 36, TOP_W, 50, i == 0 || m->have, NULL, top[i], emit, ectx);
    /* file box */
    fill(emit, ectx, 504, 36, 278, 50, 0xff000000u);
    frame(emit, ectx, 504, 36, 278, 50, 1, skin_color(83));
    text(emit, ectx, m->have ? m->name : "No file: OPEN a WAV / AIFF / FLAC / MP3", 514, 38, 260, 26, m->have ? 18 : 13, 0, m->have ? TXT_WHITE : TXT_LIST);
    if (m->info) text(emit, ectx, m->info, 514, 62, 260, 20, 12, 0, m->info_warn ? TXT_RED : TXT_LIST);
    /* left buttons */
    for (i = 0; i < 4; i++) {
        const int on = m->have && (i == 0 ? m->can_add : i == 1 ? m->can_delete : 1);
        button(18, 108 + 70 * i, 112, 64, on, lpic[i], m->left_text[i], emit, ectx);
        if (m->left_on[i]) fill(emit, ectx, 28, 112 + 70 * i, 92, 3, skin_color(153));   /* lit bar (as stock's REC) */
    }
    if (!m->have) {
        frame(emit, ectx, 160, 108, 584, 203, 1, skin_color(83));
        frame(emit, ectx, 160, 327, 584, 56, 1, skin_color(83));
    } else {
        int c;
        frame(emit, ectx, 145, 107, 600, 205, 3, skin_color(1));
        frame(emit, ectx, 146, 108, 598, 203, 1, skin_color(83));
        if (m->stereo) {                                        /* [chopslicer] SET SLICE's lane tabs (LS_L_501) */
            fill(emit, ectx, 147, 109, 15, 100, skin_color(1)); fill(emit, ectx, 148, 110, 13, 98, skin_color(83));
            fill(emit, ectx, 147, 210, 15, 100, skin_color(1)); fill(emit, ectx, 148, 211, 13, 98, skin_color(83));
            fill(emit, ectx, 147, 208, 596, 3, skin_color(1)); fill(emit, ectx, 147, 209, 596, 1, skin_color(83));
        } else { fill(emit, ectx, 147, 109, 15, 201, skin_color(1)); fill(emit, ectx, 148, 110, 13, 199, skin_color(83)); }
        pic(emit, ectx, "p4013_soundl", 149, 153, 100);
        if (m->stereo) pic(emit, ectx, "p4014_soundr", 149, 254, 100);
        {
            wl_lane_t L[2];
            L[0].y = 0; L[0].h = m->stereo ? LH : LH * 2 + 3; L[0].col = m->det[0]; L[0].gain = 1.0f;
            L[1].y = R0 - L0; L[1].h = LH; L[1].col = m->det[1]; L[1].gain = 1.0f;
            wavelook_emit(WLS_SL_DETAIL, CHV_X, L0, CHV_W, LH * 2 + 3, L, m->stereo ? 2 : 1, tc, emit, ectx);
        }
        {
            wl_lane_t L; L.y = 0; L.h = OVH; L.col = m->ov; L.gain = 1.0f;
            wavelook_emit(WLS_SL_OVER, CHV_X, OVY, CHV_W, OVH, &L, 1, tc, emit, ectx);
        }
        {   /* [chopslicer] the overview frame = the zoom window box, rows 328..381, the small arrows hug it (stock) */
            const int w0 = m->ov_box_x1 > m->ov_box_x0 ? m->ov_box_x0 : 160, w1 = m->ov_box_x1 > m->ov_box_x0 ? m->ov_box_x1 : 743;
            frame(emit, ectx, w0, 328, w1 - w0 + 1, 54, 1, skin_color(83));
            pic(emit, ectx, "p4011_guidearrowl", w0 - 12, 372, 100);
            pic(emit, ectx, "p4012_guidearrowr", w1 + 6, 372, 100);
        }
        /* [chopslicer] SET SLICE's order (settingDetailParts): slice starts c094, the selected slice veil c153, the
           L / R divider, the flags, the pad window bar c082, POSITION, the playhead on top */
        {
            const int xl = CHV_X, xr = CHV_X + CHV_W;
            const uint32_t lc = skin_color(94), sel_fill = 0x6600ff00u;
            for (c = 0; c < CHV_W; c++) if (m->ov_mark[c]) fill(emit, ectx, CHV_X + c, 330, 1, 49, lc);
            for (i = 0; i < m->nlines; i++) fill(emit, ectx, m->line_x[i], 110, m->line_k[i] == m->drag ? 2 : 1, 199, lc);
            if (m->sel_x1 > m->sel_x0) fill(emit, ectx, m->sel_x0, 110, m->sel_x1 - m->sel_x0, 199, sel_fill);
            if (m->ov_sel_x1 > m->ov_sel_x0) fill(emit, ectx, m->ov_sel_x0, 330, m->ov_sel_x1 - m->ov_sel_x0, 49, sel_fill);
            if (m->stereo) { fill(emit, ectx, 147, 208, 596, 3, skin_color(1)); fill(emit, ectx, 147, 209, 596, 1, skin_color(83)); }
            for (i = 0; i < m->ov_pad_n; i++) pic(emit, ectx, "p4071_padmarker", m->ov_pad_x[i], 373, 100);
            for (i = 0; i < m->nlines; i++) {
                const int x = m->line_x[i], k = m->line_k[i], num = k + 1;
                const int nx = i + 1 < m->nlines ? m->line_x[i + 1] : xr;   /* room to the next line */
                const int bw = num >= 100 ? 26 : 20, room = nx - x >= bw + 2 || k == m->sel;
                const int pad = k - m->window, mk = m->marked && m->marked[k];
                char b[24];
                if (k >= m->nslices) continue;
                if (room && x + bw <= xr + 4) {             /* stock flag: black box framed c094, p0131.. digits tinted c094 */
                    int d, nd = num >= 100 ? 3 : num >= 10 ? 2 : 1, dx = nd == 1 ? 7 : 4;
                    const int dg[3] = {num >= 100 ? num / 100 : num >= 10 ? num / 10 : num, num >= 100 ? (num / 10) % 10 : num % 10, num % 10};
                    fill(emit, ectx, x, 110, bw, 20, 0xff000000u);
                    frame(emit, ectx, x, 110, bw, 20, 1, lc);
                    for (d = 0; d < nd; d++) { snprintf(b, sizeof b, "p%04d_scalenum%d", 131 + dg[d], dg[d]); tpic(emit, ectx, b, x + dx + 6 * d, 116, lc); }
                    if (mk) fill(emit, ectx, x + 1, 131, bw - 1, 3, lc);                  /* ours: marked */
                    if (m->processed && m->processed[k]) fill(emit, ectx, x + 3, 136, 4, 4, TXT_WHITE);   /* ours: processing on */
                } else {
                    if (mk) fill(emit, ectx, x + 1, 110, nx - x - 1 > 1 ? nx - x - 1 : 1, 4, lc);
                    if (m->processed && m->processed[k]) fill(emit, ectx, x + 1, 116, 3, 3, TXT_WHITE);
                }
                if (pad >= 0 && pad < 16) {
                    if (room && x + 20 <= xr + 4) {             /* stock pad flag: p4073 in the track colour + p4072 + PAD number */
                        tpic(emit, ectx, "p4073_padmarkerbase", x, 288, tc);
                        pic(emit, ectx, "p4072_padmarkerflame", x, 288, 100);
                        snprintf(b, sizeof b, "p%04d_padno%d", 1011 + pad, pad + 1); pic(emit, ectx, b, x + 2, 290, 100);
                    } else fill(emit, ectx, x + 1, 300, nx - x - 1 > 1 ? nx - x - 1 : 1, 4, tc);   /* crowded: a bar */
                }
            }
            if (m->win_x1 > m->win_x0) fill(emit, ectx, m->win_x0, 307, m->win_x1 - m->win_x0, 2, skin_color(82));
            if (m->ov_win_x1 > m->ov_win_x0) fill(emit, ectx, m->ov_win_x0, 379, m->ov_win_x1 - m->ov_win_x0, 1, skin_color(82));
            if (m->cursor_x >= xl && m->cursor_x < xr) { fill(emit, ectx, m->cursor_x - 1, 110, 4, 200, 0xff000000u); fill(emit, ectx, m->cursor_x, 110, 2, 200, lc); }
            if (m->ov_cursor_x >= 0) { fill(emit, ectx, m->ov_cursor_x - 1, 330, 4, 50, 0xff000000u); fill(emit, ectx, m->ov_cursor_x, 330, 2, 50, lc); }
            if (m->play_x >= xl - 2 && m->play_x <= xr + 1) { fill(emit, ectx, m->play_x - 1, 110, 4, 200, 0xff000000u); fill(emit, ectx, m->play_x, 110, 2, 200, 0xffffffffu); }
            if (m->ov_play_x >= 0) { fill(emit, ectx, m->ov_play_x - 1, 330, 4, 50, 0xff000000u); fill(emit, ectx, m->ov_play_x, 330, 2, 50, 0xffffffffu); }
        }
    }
    pic(emit, ectx, "p0360_guidebase2", 754, 138, 100);
    pic(emit, ectx, "p0358_guideh", 766, 172, 100);
    /* dock */
    trackmenu_walk_dock(m->knob, NULL, emit, ectx);
    {
        static const int CX[6] = {11, 150, 288, 426, 564, 702};
        for (i = 0; i < 6; i++)
            if (m->knob_label[i]) {
                draw_op_t o;
                memset(&o, 0, sizeof o);
                o.kind = OP_TEXT; o.text = m->knob_label[i]; o.x = CX[i] + 6; o.y = 405 + 19; o.w = 75; o.h = 12;
                o.clip_y = 405 + 19 - 12 + 4; o.size = 11; o.xscale = 90; o.align = 1; o.ellipsis = 1;
                o.argb = m->knob[i].dim ? 0xff3b4140u : TXT_GREY;
                emit(ectx, &o);
            }
    }
}
