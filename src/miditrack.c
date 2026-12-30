/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [tracktypes] MIDI / TORAIZ AS-1 track pages (see miditrack.h). Places from stock LS_L_650 (full CC page); the number
 * popups follow the stock screens tt_bank2 / tt_prog2 (box 110,105 580x269, title bar 36 px, value boxes 192x96,
 * CANCEL / OK 188x50) - drawn here, the popup's own layout file was not identified (UNVERIFIED pixel match). */
#include <stdio.h>
#include <string.h>
#include <math.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "miditrack.h"
#include "project.h"

#define RED_LABEL  0xffb53839u
#define GREY_LABEL 0xff5a6973u
#define TEXT_RGB   0xffced3deu

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}
static void text(emit_fn emit, void *ectx, const char *s, int x, int base, int w, int h, int size, int align, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = base; o.w = w; o.h = h; o.clip_y = base - h + 4;
    o.size = size; o.xscale = 90; o.align = align; o.argb = c; o.ellipsis = 1;
    emit(ectx, &o);
}
/* [midicc34] MIDI CC3 / CC4 (ours: stock has CC1 / CC2 pictures only), drawn as fxpage.c draws FX3: the dock tab =
 * p0526_headcc2 with its "CC2" text painted over by the tab's own flat fill (cc_tab_blank), then "CC3" / "CC4" as text in the picture's grey; breadcrumb = TRACK MENU (off) + joint +
 * "MIDI CC3" as text in p0076_titlemidicc2_on's grey. */
static void blit(emit_fn emit, void *ectx, const image_t *im, int x, int y)
{
    draw_op_t o;
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100;
    emit(ectx, &o);
}
static void text_xs(emit_fn emit, void *ectx, const char *s, int x, int base, int w, int h, int size, uint32_t c)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = base; o.w = w; o.h = h; o.clip_y = base - h + 4;
    o.size = size; o.xscale = 100; o.align = 0; o.argb = c;
    emit(ectx, &o);
}
static const image_t *cc_tab_blank(void)
{
    static image_t im;
    static uint32_t px[160 * 16];
    static unsigned gen;                                /* [assetsday] rebuilt on a live set change */
    const image_t *src;
    int x, y, had = im.px != NULL;
    if (im.px && gen == skin_generation()) return &im;
    gen = skin_generation(); im.px = NULL;
    src = skin_picture("p0526_headcc2");
    if (!src || src->w < 60 || src->w > 160 || src->h > 16) return NULL;
    memcpy(px, src->px, (size_t)src->w * src->h * sizeof *px);
    /* [uxleft] our tab is a flat fill: each row's text-free left column over the whole text run (x 2 .. 129; the slope
     * starts at 143), as fxpage.c head_fx3_tab. The old 24 px copy (x 26 .. 49 from x 2 .. 25) missed our "CC2" (drawn
     * from x 22): the PLUGIN page's empty tab showed two stray "<" marks, MOD / XY / CHORDS / CC tabs a "C" edge. */
    for (y = 0; y < src->h; y++)
        for (x = 2; x < 130 && x < src->w; x++) px[y * src->w + x] = src->px[y * src->w + 1];
    im.w = src->w; im.h = src->h; im.px = px;
    if (had) skin_image_dirty(&im);
    return &im;
}
void midi_walk_cc_tab(int page, emit_fn emit, void *ectx)
{
    char b[16];
    blit(emit, ectx, cc_tab_blank(), 0, 391);
    snprintf(b, sizeof b, "CC%d", page);
    text_xs(emit, ectx, b, 26, 391 + 11, 40, 10, 11, 0xff84868cu);
}
/* [uipolish] a dock tab with any text (the PLUGIN page's knob page): the blank tab as midi_walk_cc_tab, the text in the
 * tab pictures' grey, shortened with "..." before the tab's slanted end */
void midi_walk_dock_tab(const char *s, emit_fn emit, void *ectx)
{
    draw_op_t o;
    if (!s || !s[0]) return;                            /* [uxleft] no text (PLUGIN page, none chosen): no tab, as the FX
                                                         * dock with NONE (stock tm_fx1.png: an empty dock) */
    blit(emit, ectx, cc_tab_blank(), 0, 391);
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = 26; o.y = 391 + 11; o.w = 108; o.h = 10; o.clip_y = 391;
    o.size = 11; o.xscale = 100; o.argb = 0xff84868cu; o.ellipsis = 1;
    emit(ectx, &o);
}
void midi_walk_cc_crumb(int page, emit_fn emit, void *ectx)
{
    char b[24];
    blit(emit, ectx, skin_picture("p0062_titletrackmenu_off"), 74, 10);
    blit(emit, ectx, skin_picture("p0051_titlejoint"), 175, 13);
    snprintf(b, sizeof b, "MIDI CC%d", page);
    text_xs(emit, ectx, b, 184 + 6, 10 + 11, 90, 12, 14, 0xffb5bebdu);
}

/* ---- the full CC page (LS_L_650) ---- */
typedef struct { midicc_model_t *m; } walk_ctx;
static const int PX[6] = {18, 148, 278, 408, 538, 668};
/* [uipolish] B3: the parameter box text as stock tt_cc1_full: grey 203,208,219, 15 px caps, condensed (size 22 at
 * xscale 73: "CC #7" 48 px, "Modulation" 85 px), CC number ink 164..178, names 215..230 at a 26 px pitch; 6 px clear
 * of the box's sides */
#define CCF_XSCALE 73
#define CCF_TEXT 0xffcbd0dbu
/* [uxleft] the CC NAME lines are CAPS (UI_STYLE 3, user 2026-12-20): at 22 px "CONTROLLERS" / "OSCILLATOR 2" ran
 * past the 86 px box, so the names use 18 px (cap height ~ stock's 22 px lower-case ascenders), the "CC #n" line stays 22 */
#define CCF_NAME_SIZE 18
static void ccf_text(emit_fn emit, void *ectx, const char *s, int x, int base, int w, int size)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = base; o.w = w; o.h = 24; o.clip_y = base - 20;
    o.size = size; o.xscale = CCF_XSCALE; o.align = 1; o.argb = CCF_TEXT; o.ellipsis = 1;
    emit(ectx, &o);
}

static void decide650(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    midicc_model_t *m = ((walk_ctx *)vctx)->m;
    const char *k = p->key;
    if (PM_HAS(path, "/ref_1_L_100/")) {
        home_decide(m->home, path, p, ch);
        if (PM_HAS(k, "_title") && !PM_HAS(k, "titlebase") && !PM_HAS(k, "titlehome")) ch->show = 0;
        if (PM_HAS(k, "f_1_p0051_titlejoint")) ch->show = 1;
        return;
    }
    if (PM_HAS(path, "/ref_1_L_110_1/")) {
        home_decide(m->home, path, p, ch);
        if (p->x >= 486 || PM_HAS(k, "p0202_projecticon") || !strcmp(k, "bt_1_p0001_genbtn")) ch->show = 0;
        return;
    }
    if (PM_HAS(path, "/ref_1_L_113/")) {
        const int t = m->home->selected;
        if (p->kind == P_TEXT) {
            static char b[24];
            if (m->midi_ch > 0) snprintf(b, sizeof b, "MIDI CH.%d", m->midi_ch); else snprintf(b, sizeof b, "MIDI CH.OFF");
            if (m->route[0]) snprintf(b, sizeof b, "%s", m->route);          /* [multitrack] */
            /* [uipolish] stock tt_cc1_full / mt_setscale: ink x 558, y 56..70, grey 206,211,222 (was 4 px left, 1 px high, white) */
            ch->text = b; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE; ch->text_base = 19; ch->text_inset = 4;
            ch->text_color = 0xffced3deu;
            return;
        }
        if (PM_HAS(k, "p0223_padno1")) { static char n[24]; snprintf(n, sizeof n, "p%04d_padno%d", 223 + t, t + 1); ch->pic = n; return; }
        if (PM_HAS(k, "p0222_padindicator") || PM_HAS(k, "p0221_trackframe")) { ch->tint = m->home->track[t].color; return; }
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) { ch->show = 0; return; }
    if (p->kind == P_REF) return;
    if (p->kind == P_TEXT || p->kind == P_DF) { ch->show = 0; return; }
    /* CC2 has its own PARAMETER1 / 2 boxes (p5171 / p5172 + parambase 5 / 6 + bt_11 / 12); CC1 frames them (df c004) */
    if (m->page == 1 && (PM_HAS(k, "p5171_") || PM_HAS(k, "p5172_") || (PM_HAS(k, "parambase") && p->index >= 5)
                         || !strcmp(k, "bt_11_p0001_genbtn") || !strcmp(k, "bt_12_p0001_genbtn"))) { ch->show = 0; return; }
    /* [check2] CC2..CC4 keep p5301 / p5302 (PARAMETER1 / 2): the skin has no p5171_parameter1 / p5172_parameter2 pictures,
       and stock 1.60 draws both labels on its CC2 full page (private/ref/stock_pages/check2_cc2_full.png) */
    if (PM_HAS(k, "p0021_indicator")) { ch->state = m->active[p->index - 1] ? "on" : "off"; return; }
}

void midicc_walk(midicc_model_t *m, emit_fn emit, void *ectx)
{
    walk_ctx w;
    int i, l;
    w.m = m;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    if (m->page == 1) {                                        /* CC1 params 1 / 2: frames only (c004) */
        fill(emit, ectx, 18, 108, 114, 204, skin_color(4)); fill(emit, ectx, 19, 109, 112, 202, 0xff000000u);
        fill(emit, ectx, 148, 108, 114, 204, skin_color(4)); fill(emit, ectx, 149, 109, 112, 202, 0xff000000u);
    }
    skin_walk("650", 0, 0, decide650, &w, emit, ectx);
    if (m->page >= 3) midi_walk_cc_crumb(m->page, emit, ectx);  /* [midicc34] no stock picture for CC3 / CC4 */
    else title_walk("p0062_titletrackmenu", m->page == 1 ? "p0075_titlemidicc1" : "p0076_titlemidicc2", emit, ectx);
    home_walk_header(m->home, emit, ectx);
    for (i = 0; i < 6; i++) {
        const int cx = PX[i] + 8 + 6;                          /* [uipolish] the box 98 px inside, 6 px clear each side */
        ccf_text(emit, ectx, m->top[i], cx, 179, 86, 22);
        for (l = 0; l < 3; l++) ccf_text(emit, ectx, m->name[i][l], cx, 231 + 26 * l, 86, CCF_NAME_SIZE);
    }
}

int midicc_hit_param(int x, int y)
{
    int i;
    for (i = 0; i < 6; i++) if (sp16_in(x, y, PX[i], 108, 114, 204)) return i;
    return -1;
}
int midicc_hit_active(int x, int y)
{
    int i;
    for (i = 0; i < 6; i++) if (sp16_in(x, y, PX[i], 318, 114, 64)) return i;
    return -1;
}
int midicc_hit_back(int x, int y) { return sp16_in(x, y, 18, 36, 71, 50); }

/* ---- number popup ---- */
static const int NP_X = 110, NP_Y = 105, NP_W = 580, NP_H = 269;
static void box_xy(const numpop_model_t *m, int i, int *x, int *y)
{
    *y = 177;
    *x = m->nbox == 1 ? 205 : (i == 0 ? 205 : 403);
}
void numpop_walk(numpop_model_t *m, emit_fn emit, void *ectx)
{
    int i;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xcc000000u);
    fill(emit, ectx, NP_X, NP_Y, NP_W, NP_H, 0xff31495au);
    fill(emit, ectx, NP_X + 2, NP_Y + 36, NP_W - 4, NP_H - 38, 0xff000000u);
    text(emit, ectx, m->title, NP_X, NP_Y + 27, NP_W, 24, 20, 1, 0xffffffffu);
    for (i = 0; i < m->nbox; i++) {
        int x, y;
        const int w = m->nbox == 1 ? 390 : 192;
        const uint32_t frame = i == m->focus ? 0xffd8dde3u : 0xff3b4140u;
        box_xy(m, i, &x, &y);
        if (m->label[i]) {
            fill(emit, ectx, x, y - 12, w, 1, 0xff3b4140u);
            fill(emit, ectx, x + w / 2 - 16, y - 18, 32, 12, 0xff000000u);   /* [uipolish] stock's gap: 5 px each side of "MSB" */
            /* [uipolish] stock tt_bank2: the label in the dock labels' size and grey (90,105,115), ink y 161..169 */
            {
                draw_op_t o;
                memset(&o, 0, sizeof o);
                o.kind = OP_TEXT; o.text = m->label[i]; o.x = x; o.y = y - 8; o.w = w; o.h = 13; o.clip_y = y - 20;
                o.size = DOCK_LABEL_SIZE; o.xscale = 100; o.align = 1; o.argb = 0xff5a6973u;
                emit(ectx, &o);
            }
        }
        fill(emit, ectx, x, y, w, 96, frame);
        fill(emit, ectx, x + 1, y + 1, w - 2, 94, 0xff000000u);
        {   /* [uipolish] stock: the value at full width (71 px "000"), 189,190,198, centred 7 px left of the box centre
             * (the turn mark takes the right side) */
            draw_op_t o;
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = m->value[i]; o.x = x - 7; o.y = y + 64; o.w = w; o.h = 48; o.clip_y = y + 20;
            o.size = 44; o.xscale = 100; o.align = 1; o.argb = 0xffbdbec6u; o.ellipsis = 1;
            emit(ectx, &o);
        }
        if (i == m->focus) {   /* [uipolish] stock's turn mark (tt_bank2 / tt_prog2): an arc (circle r 81 centred 42 px right
                                * of the box, y +48) with "+", an up / down arrow and "-" beside it, all 49,73,90 */
            const uint32_t mc = 0xff31495au;
            const int r = x + w, cx = r - 15;
            int yy, k;
            int pax = -1;
            for (yy = 1; yy < 95; yy++) {
                const float d = (float)(yy - 48), q = 81.0f * 81.0f - d * d;
                const int ax = r + 42 - (int)(sqrtf(q > 0 ? q : 0) + 0.5f);
                int a0 = ax, a1 = ax;                    /* a run to the last row's x: no gaps where the arc is flat */
                if (pax >= 0 && pax > ax + 1) a1 = pax - 1;
                if (pax >= 0 && pax < ax - 1) a0 = pax + 1;
                if (a1 > r - 2) a1 = r - 2;
                if (a0 > x && a0 <= a1) fill(emit, ectx, a0, y + yy, a1 - a0 + 1, 1, mc);
                pax = ax;
            }
            fill(emit, ectx, cx - 5, y + 19, 12, 2, mc); fill(emit, ectx, cx, y + 14, 2, 12, mc);          /* + */
            fill(emit, ectx, cx, y + 40, 2, 16, mc);                                                         /* up / down */
            for (k = 0; k < 6; k++) {
                const int hw = 2 + 2 * ((k + 1) / 2), hx = cx - (k + 1) / 2;   /* the heads, 2 .. 8 px */
                fill(emit, ectx, hx, y + 35 + k, hw, 1, mc);
                fill(emit, ectx, hx, y + 60 - k, hw, 1, mc);
            }
            fill(emit, ectx, cx - 5, y + 75, 12, 2, mc);                                                     /* - */
        }
    }
    skin_sliced("p0001_genbtn", "1nrm", 205, 310, 188, 50, emit, ectx);
    skin_sliced("p0001_genbtn", "1nrm", 406, 310, 188, 50, emit, ectx);
    text(emit, ectx, "CANCEL", 205, 345, 188, 24, 19, 1, 0xffffffffu);
    text(emit, ectx, "OK", 406, 345, 188, 24, 19, 1, 0xffffffffu);
}
int numpop_hit(const numpop_model_t *m, int x, int y)
{
    int i;
    if (!sp16_in(x, y, NP_X, NP_Y, NP_W, NP_H)) return -2;
    if (sp16_in(x, y, 205, 310, 188, 50)) return 10;
    if (sp16_in(x, y, 406, 310, 188, 50)) return 11;
    for (i = 0; i < m->nbox; i++) {
        int bx, by;
        box_xy(m, i, &bx, &by);
        if (sp16_in(x, y, bx, by, m->nbox == 1 ? 390 : 192, 96)) return i;
    }
    return -1;
}

/* ---- dock with text labels ---- */
void midi_walk_dock(const char *const labels[6], const int red[6], const knob_view_t knob[6], const char *head_pic,
                    emit_fn emit, void *ectx)
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    knob_view_t kv[6];
    int i;
    memcpy(kv, knob, sizeof kv);
    for (i = 0; i < 6; i++) kv[i].label = NULL;
    trackmenu_walk_dock(kv, head_pic, emit, ectx);
    for (i = 0; i < 6; i++) {
        /* [integrate] red 2 = a held step's lock: the label boxed in the record frame (stock mt_note_locks.png, HOME) */
        if (red[i] == 2) skin_sliced("p0631_recordframe", NULL, CX[i] + 3, 405 + 7, 81, 15, emit, ectx);
        /* [uipolish] B2: the shared dock text label (home.c dock_text_label: stock label pictures' 9 px caps, was size 11
         * and ~25 % narrow); [tidy3] 3 = greyed (35 % of the grey = stock 32,39,39) */
        if (labels[i] && labels[i][0]) dock_text_label_x(emit, ectx, labels[i], i, red[i] == 1 || red[i] == 2, red[i] == 3, DOCK_LABEL_XSCALE_MIDI);
    }
}

/* ---- [tidy2] MIDI NOTE full page (LS_L_640). Keys at 18 + 55 k (white 49 px, black at +39), labels "C<n>" over each C;
 * range bar: octave o at 51 + 70 o, white key j at +10 j; the frame (141 px = 2 octaves) on the window, c081 dims the rest.
 * Stock snaps the window to a white key (table 0x588: bar white key under the finger - 7, 0..96). */
static const signed char WN[7] = {0, 2, 4, 5, 7, 9, 11};
static int wnote(int w) { return 12 * (w / 7) + WN[w % 7]; }
static int widx(int n) { int j = 0; while (j < 6 && WN[j + 1] <= n % 12) j++; return 7 * (n / 12) + j; }
static int has_black(int n) { n %= 12; return n == 0 || n == 2 || n == 5 || n == 7 || n == 9; }
static void pic(emit_fn emit, void *ectx, const char *name, int x, int y, uint32_t tint)
{
    draw_op_t o;
    image_t *im = skin_picture(name);
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100; o.tint = tint;
    emit(ectx, &o);
}
static const char *wpic(int n, int small)
{
    static const char *const big[3] = {"p5382_whitekeyl", "p5383_whitekeyc", "p5384_whitekeyr"};
    static const char *const sm[3] = {"p5386_whitekeysl", "p5387_whitekeysc", "p5388_whitekeysr"};
    n %= 12;
    return (small ? sm : big)[n == 0 || n == 5 ? 0 : n == 4 || n == 11 ? 2 : 1];
}
static void decide640(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    if (PM_HAS(path, "/ref_1_L_1")) { decide650(vctx, path, p, ch); return; }
    if (p->kind == P_REF) return;
    if (!PM_HAS(p->key, "p0144_") && !PM_HAS(p->key, "_scalenum")) ch->show = 0;
}
/* stock S12: NOTE = the track colour, NOTE2..4 = colour / 2 + (60, 80, 80) (red 231,52,41 -> 176,106,100), 0 = unlit */
static uint32_t kcol(const midikbd_model_t *m, int n, uint32_t hi)
{
    if (n == m->note) return hi | 0xff000000u;
    if (n == m->chord[0] || n == m->chord[1] || n == m->chord[2])
        return 0xff000000u | (((hi >> 17 & 0x7f) + 60) << 16) | (((hi >> 9 & 0x7f) + 80) << 8) | ((hi >> 1 & 0x7f) + 80);
    return 0;
}
int midikbd_frame_cx(int low) { return 51 + 10 * widx(low) + 70; }
/* [unitfix3] the root below / at NOTE, one octave down, snapped to the white key at / below it (D# -> D), 0..96 */
int midikbd_root_low(int note, int root_pc)
{
    int r = note - (((note - root_pc) % 12) + 12) % 12 - 12;
    while (r < 0) r += 12;
    if (r > 96) r -= 12 * ((r - 96 + 11) / 12);
    if (r % 12 == 1 || r % 12 == 3 || r % 12 == 6 || r % 12 == 8 || r % 12 == 10) r--;
    return r < 0 ? 0 : r > 96 ? 96 : r;
}
/* [unitfix3] root marker: a 4 px bar at the key's foot (track colour; white on the lit NOTE key) */
static void root_mark(const midikbd_model_t *m, int n, int x, int y, int w, uint32_t hi, emit_fn emit, void *ectx)
{
    if (!m->root1 || n % 12 != m->root1 - 1) return;
    fill(emit, ectx, x, y, w, 4, n == m->note ? 0xffffffffu : hi | 0xff000000u);
}
void midikbd_walk(midikbd_model_t *m, emit_fn emit, void *ectx)
{
    walk_ctx w;
    const int wl = widx(m->low), fx = 51 + 10 * widx(m->low) - 1;
    const uint32_t hi = m->cc.home->track[m->cc.home->selected].color;
    int k, o;
    char b[24];
    w.m = &m->cc;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    skin_walk("640", 0, 0, decide640, &w, emit, ectx);
    title_walk("p0062_titletrackmenu", "p0074_titlemidinote", emit, ectx);
    home_walk_header(m->cc.home, emit, ectx);
    /* stock (emulator S12..S17): one c042 strip per octave C..B (a partial one before the first C), "C<n>" at its C;
     * NOTE = the key in the track colour, NOTE2..4 = the track colour at half strength */
    for (k = 0; k < 14; k++) {
        const int n = wnote(wl + k), x = 18 + 55 * k, c = kcol(m, n, hi);
        if (k == 0 || n % 12 == 0) {
            int e = k; while (e < 13 && wnote(wl + e + 1) % 12) e++;
            fill(emit, ectx, x, 108, 55 * (e - k) + 49, 28, skin_color(42));
        }
        if (n % 12 == 0 && n / 12 <= 9) { snprintf(b, sizeof b, "p%04d_notec%d", 5351 + n / 12, n / 12); pic(emit, ectx, b, x + 8, 116, 0); }
        pic(emit, ectx, wpic(n, 0), x, 142, 0);
        if (c) {                                              /* the key's shape: full width below the black keys */
            const int l = n % 12 == 0 || n % 12 == 5 ? 0 : 10, r = has_black(n) ? 10 : 0;
            fill(emit, ectx, x, 234, 49, 78, c); fill(emit, ectx, x + l, 142, 49 - l - r, 92, c);
        }
        root_mark(m, n, x + 8, 302, 33, hi, emit, ectx);       /* [unitfix3] */
    }
    for (k = 0; k < 13; k++) {
        const int n = wnote(wl + k) + 1;
        if (!has_black(n - 1)) continue;
        pic(emit, ectx, "p5381_blackkey", 57 + 55 * k, 142, 0);
        if (kcol(m, n, hi)) fill(emit, ectx, 57 + 55 * k, 142, 26, 92, kcol(m, n, hi));
        root_mark(m, n, 57 + 55 * k + 4, 224, 18, hi, emit, ectx);   /* [unitfix3] */
    }
    fill(emit, ectx, 51, 342, 700, 1, skin_color(42));
    for (o = 0; o < 10; o++)
        for (k = 0; k < 7; k++) {
            const int x = 51 + 70 * o + 10 * k;
            pic(emit, ectx, wpic(WN[k], 1), x, 344, 0);
            const int nn = 12 * o + WN[k];
            if (kcol(m, nn, hi)) fill(emit, ectx, x, 344, 9, 27, kcol(m, nn, hi));
            if (has_black(WN[k]) && k < 6) {
                pic(emit, ectx, "p5385_blackkeys", x + 7, 344, 0);
                if (kcol(m, nn + 1, hi)) fill(emit, ectx, x + 7, 344, 5, 14, kcol(m, nn + 1, hi));
            }
        }
    fill(emit, ectx, 51, 344, fx + 1 - 51, 27, 0x99000000u);
    fill(emit, ectx, fx + 141, 344, 751 - fx - 141, 27, 0x99000000u);
    fill(emit, ectx, fx - 1, 327, 143, 3, 0xff000000u); fill(emit, ectx, fx - 1, 381, 143, 3, 0xff000000u);
    fill(emit, ectx, fx, 328, 141, 1, skin_color(83)); fill(emit, ectx, fx, 381, 141, 1, skin_color(83));
    fill(emit, ectx, fx, 328, 1, 54, skin_color(83)); fill(emit, ectx, fx + 140, 328, 1, 54, skin_color(83));
    pic(emit, ectx, "p4011_guidearrowl", fx - 13, 372, 0);
    pic(emit, ectx, "p4012_guidearrowr", fx + 144, 372, 0);
}
int midikbd_hit_key(const midikbd_model_t *m, int x, int y)
{
    const int wl = widx(m->low);
    int k;
    if (y >= 142 && y < 234)
        for (k = 0; k < 13; k++)
            if (has_black(wnote(wl + k)) && x >= 57 + 55 * k && x < 83 + 55 * k) return wnote(wl + k) + 1;
    if (y >= 234 && y < 312 && x >= 18 && x < 18 + 55 * 14) return wnote(wl + (x - 18) / 55);   /* stock S14: the white
                                                     key part between the black keys does not react */
    return -1;
}
int midikbd_in_bar(int x, int y) { return sp16_in(x, y, 51, 328, 700, 54); }
int midikbd_low_at(int x)
{
    const int i = (x - 51) / 10;
    return i < 7 ? 0 : i >= 63 ? 96 : wnote(i - 7);
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
