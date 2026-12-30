/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* UTILITY page drawing. [utilmenu] the front page's buttons and icons are ours; the lists are stock's look: Geometry and colours measured from stock 1.60 in the emulator (2026-11-25):
 * list title p0401_listtitle 18,108 764x28 ("UTILITY", white); outline p0404_listoutline 18,143 764x309;
 * rows 28 px from y 143: section = p0403_listsubtitle 750 wide, text at x 34; setting = p0411_genlist (label half,
 * x 18, 375 wide) + right half x 393 375 wide, label text x 54, value text x 429;
 * selected row: label p0411_genlist_2slc (light) + value p0412_setlist_2slc (grey-blue), black text, cursor
 * p0413_setlistcursor at x 32; editing: label p0412_setlist_2slc + value p0411_genlist_2slc, cursor at x 407;
 * text colour cfd3de, black on selected rows; scrollbar p0405_scrollbar at x 773, track 149..446. */
#include <stdio.h>
#include <string.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "utility.h"
#include "listwin.h"

int UTIL_TEXT_SIZE = 20, UTIL_TEXT_XSCALE = 90, UTIL_TEXT_BASE = 24;

static const uint32_t TEXT = 0xffcfd3de, TEXT_SEL = 0xff000000, TITLE = 0xffffffff;

static void text(emit_fn emit, void *ectx, const char *s, int x, int y, int w, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = y + UTIL_TEXT_BASE; o.w = w; o.h = UTIL_ROW_H; o.clip_y = y;
    o.size = UTIL_TEXT_SIZE; o.xscale = UTIL_TEXT_XSCALE; o.argb = c; o.ellipsis = 1;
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

/* the HOME page's header and status bar only, with the gear lit and the title "HOME > UTILITY" */
static void decide(void *ctx, const char *path, const part_t *p, choice_t *ch)
{
    const int in_bar = PM_HAS(path, "/ref_1_L_100/"), in_head = PM_HAS(path, "/ref_1_L_110_1/");
    if (!in_bar && !in_head) {
        if (p->kind == P_REF && (!strcmp(p->pic, "100") || !strcmp(p->pic, "110_1"))) return;
        ch->show = 0;                                         /* tiles, master meter, dock */
        return;
    }
    home_decide(ctx, path, p, ch);
    if (in_bar && PM_HAS(p->key, "f_1_p0051_titlejoint")) ch->show = 1;
    if (in_head && PM_HAS(p->key, "utilityicon")) ch->state = "on";
    if (in_head && !strcmp(p->key, "bt_5_p0016_trsptbtn")) ch->state = "2slc";   /* the gear's button, lit */
}

static void page_head(home_model_t *home, emit_fn emit, void *ectx)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u;
    emit(ectx, &o);
    skin_walk("200", 0, 0, decide, home, emit, ectx);
    image(emit, ectx, "p0061_titleutility_on", 74, 10);
    home_walk_header(home, emit, ectx);
}

int utility_visible(const utility_model_t *u)
{
    return u->visible > 0 && u->visible < UTIL_VISIBLE ? u->visible : UTIL_VISIBLE;
}

void utility_scroll_to_cursor(utility_model_t *u)
{
    u->top = listwin_follow(u->cursor, u->top, u->n, utility_visible(u));   /* [ui] [uipolish] */
    if (u->cursor == 1 && u->rows[0].header) u->top = 0;      /* keep the first section title in view */
}

int utility_row_at(const utility_model_t *u, int y)
{
    int r;
    if (y < UTIL_Y0 || y >= UTIL_Y0 + utility_visible(u) * UTIL_ROW_H) return -1;
    r = u->top + (y - UTIL_Y0) / UTIL_ROW_H;
    return r < u->n ? r : -1;
}

/* [uipolish] the multi-select check mark (no stock picture): 14 x 12, a 2 px stroke, anti-aliased, white (tinted) */
static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    const float dx = bx - ax, dy = by - ay;
    float t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy), ex, ey;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    ex = px - (ax + t * dx); ey = py - (ay + t * dy);
    return ex * ex + ey * ey;
}
static float root(float v)                                    /* plain C99, no libm: a few Newton steps (v < 400) */
{
    float r = v > 1 ? v / 2 : 1;
    int k;
    if (v <= 0) return 0;
    for (k = 0; k < 12; k++) r = 0.5f * (r + v / r);
    return r;
}
static const image_t *check_image(void)
{
    static image_t im;
    static uint32_t px[14 * 12];
    int x, y;
    if (im.px) return &im;
    for (y = 0; y < 12; y++)
        for (x = 0; x < 14; x++) {
            const float cx = x + 0.5f, cy = y + 0.5f;
            float d = seg_dist(cx, cy, 1.5f, 6.5f, 5.0f, 10.0f), d2 = seg_dist(cx, cy, 5.0f, 10.0f, 12.5f, 1.5f), a;
            if (d2 < d) d = d2;
            d = root(d);
            a = 1.6f - d;                                     /* half stroke 1.1 px + 0.5 px edge ramp */
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            px[y * 14 + x] = (uint32_t)(a * 255.0f + 0.5f) << 24 | 0xffffffu;
        }
    im.w = 14; im.h = 12; im.px = px;
    return &im;
}

const image_t *utility_check_image(void) { return check_image(); }   /* [restracks] */

static void text_right(emit_fn emit, void *ectx, const char *s, int x, int y, int w, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = y + UTIL_TEXT_BASE; o.w = w; o.h = UTIL_ROW_H; o.clip_y = y;
    o.size = UTIL_TEXT_SIZE; o.xscale = UTIL_TEXT_XSCALE; o.argb = c; o.align = 2; o.ellipsis = 1;
    emit(ectx, &o);
}

/* ---- [utilmenu] the front page ---------------------------------------------------------------------------------------
 * Icons: our own shapes, computed here (no picture files): filled forms and strokes of 3 px and more, anti-aliased with
 * 4 x 4 samples per pixel, white, tinted when drawn. */
#define ICON 34
static int in_disc(float x, float y, float cx, float cy, float r) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r; }
static int in_ring(float x, float y, float cx, float cy, float r, float t) { return in_disc(x, y, cx, cy, r) && !in_disc(x, y, cx, cy, r - t); }
static int in_seg(float x, float y, float ax, float ay, float bx, float by, float half) { return seg_dist(x, y, ax, ay, bx, by) <= half * half; }
static int in_box(float x, float y, float x0, float y0, float x1, float y1, float r)      /* rounded corners r */
{
    const float cx = x < x0 + r ? x0 + r : x > x1 - r ? x1 - r : x, cy = y < y0 + r ? y0 + r : y > y1 - r ? y1 - r : y;
    return x >= x0 && x <= x1 && y >= y0 && y <= y1 && in_disc(x, y, cx, cy, r > 0 ? r : 0.001f);
}
static int in_icon(int k, float x, float y)
{
    static const float dot[5][2] = { { 8.5f, 17 }, { 11, 11 }, { 17, 8.5f }, { 23, 11 }, { 25.5f, 17 } };
    static const int bar[6] = { 6, 12, 8, 15, 10, 5 };           /* half heights */
    int i;
    switch (k) {
    case UTIL_ICON_PROJECT:                                   /* a folder */
        return in_box(x, y, 2, 6, 15, 16, 2) || (in_box(x, y, 2, 9, 32, 29, 2) && !in_box(x, y, 2, 13, 32, 14.5f, 0));
    case UTIL_ICON_PLAYING:                                   /* 3 x 3 pads, one hit */
        for (i = 0; i < 9; i++) {
            const float px = 2 + 10.5f * (i % 3), py = 2 + 10.5f * (i / 3);
            if (in_box(x, y, px, py, px + 9, py + 9, 2)) return i != 4 || !in_box(x, y, px + 2.5f, py + 2.5f, px + 6.5f, py + 6.5f, 1);
        }
        return 0;
    case UTIL_ICON_SYNC:                                      /* a DIN socket */
        for (i = 0; i < 5; i++) if (in_disc(x, y, dot[i][0], dot[i][1], 2.3f)) return 1;
        return in_ring(x, y, 17, 17, 15.5f, 3) || in_box(x, y, 14, 27, 20, 32, 1);
    case UTIL_ICON_AUDIO:                                     /* level bars */
        for (i = 0; i < 6; i++) if (in_seg(x, y, 4.0f + 5.2f * i, 17.0f - bar[i] + 1.8f, 4.0f + 5.2f * i, 17.0f + bar[i] - 1.8f, 1.8f)) return 1;
        return 0;
    case UTIL_ICON_NETWORK:                                   /* three linked boxes */
        return in_box(x, y, 11, 3, 23, 13, 2) || in_box(x, y, 1, 21, 13, 31, 2) || in_box(x, y, 21, 21, 33, 31, 2)
            || in_box(x, y, 15.5f, 12, 18.5f, 18, 0) || in_box(x, y, 5.5f, 16, 28.5f, 19, 0)
            || in_box(x, y, 5.5f, 16, 8.5f, 22, 0) || in_box(x, y, 25.5f, 16, 28.5f, 22, 0);
    case UTIL_ICON_SCREEN:                                    /* a screen on its stand */
        return (in_box(x, y, 2, 4, 32, 25, 2.5f) && !in_box(x, y, 5, 7, 29, 22, 0.5f)) || in_box(x, y, 14.5f, 24, 19.5f, 29, 0)
            || in_box(x, y, 9, 28, 25, 31, 1) || in_box(x, y, 8, 10, 17, 19, 0.5f);
    case UTIL_ICON_SYSTEM:                                    /* a chip */
        for (i = 0; i < 3; i++) {
            const float p = 10.0f + 6.0f * i;
            if (in_box(x, y, p - 0.5f, 2, p + 2.5f, 32, 0.5f) || in_box(x, y, 2, p - 0.5f, 32, p + 2.5f, 0.5f)) {
                if (!in_box(x, y, 6, 6, 28, 28, 0)) return 1;
            }
        }
        return in_box(x, y, 7, 7, 27, 27, 2.5f) && !in_box(x, y, 12.5f, 12.5f, 21.5f, 21.5f, 1);
    case UTIL_ICON_RECENT:                                    /* a clock */
        return in_ring(x, y, 17, 17, 15.5f, 3) || in_seg(x, y, 17, 8, 17, 17, 1.6f) || in_seg(x, y, 17, 17, 23, 20.5f, 1.6f);
    }
    return 0;
}
static const image_t *icon_image(int k)
{
    static image_t im[UTIL_TILES];
    static uint32_t px[UTIL_TILES][ICON * ICON];
    int x, y, s;
    if (k < 0 || k >= UTIL_TILES) return NULL;
    if (im[k].px) return &im[k];
    for (y = 0; y < ICON; y++)
        for (x = 0; x < ICON; x++) {
            int n = 0;
            for (s = 0; s < 16; s++) n += in_icon(k, x + 0.125f + 0.25f * (s & 3), y + 0.125f + 0.25f * (s >> 2));
            px[k][y * ICON + x] = (uint32_t)(n * 255 / 16) << 24 | 0xffffffu;
        }
    im[k].w = im[k].h = ICON; im[k].px = px[k];
    return &im[k];
}
static const image_t *back_image(void)                        /* "<", 8 x 13 */
{
    static image_t im;
    static uint32_t px[8 * 13];
    int x, y, s;
    if (im.px) return &im;
    for (y = 0; y < 13; y++)
        for (x = 0; x < 8; x++) {
            int n = 0;
            for (s = 0; s < 16; s++) {
                const float fx = x + 0.125f + 0.25f * (s & 3), fy = y + 0.125f + 0.25f * (s >> 2);
                n += in_seg(fx, fy, 6.5f, 1.5f, 1.5f, 6.5f, 1.2f) || in_seg(fx, fy, 1.5f, 6.5f, 6.5f, 11.5f, 1.2f);
            }
            px[y * 8 + x] = (uint32_t)(n * 255 / 16) << 24 | 0xffffffu;
        }
    im.w = 8; im.h = 13; im.px = px;
    return &im;
}
const image_t *utility_icon_picture(int k) { return k == UTIL_TILES ? back_image() : icon_image(k); }   /* [optui] made ahead (0 .. UTIL_TILES, then NULL) */
static void icon(emit_fn emit, void *ectx, const image_t *im, int x, int y, uint32_t c)
{
    draw_op_t o;
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100;
    o.tint = 0xff000000u | skin_code_rgb(c & 0xffffffu, 1);    /* THEME DAY: the day set's text colour */
    emit(ectx, &o);
}

/* 2 columns x 4 rows in the list's place (18..782 x 108..452), 8 px apart */
void utility_front_rect(int i, int *x, int *y, int *w, int *h)
{
    *w = 378; *h = 80;
    *x = 18 + (i & 1) * 386; *y = 108 + (i >> 1) * 88;
}
int utility_front_at(int n, int x, int y)
{
    int i, bx, by, bw, bh;
    for (i = 0; i < n; i++) { utility_front_rect(i, &bx, &by, &bw, &bh); if (sp16_in(x, y, bx, by, bw, bh)) return i; }
    return -1;
}
int utility_title_at(int x, int y) { return x >= 18 && x < 782 && y >= 108 && y < 136; }

void utility_front_walk(utility_front_t *f, emit_fn emit, void *ectx)
{
    int i, x, y, w, h;
    page_head(f->home, emit, ectx);
    for (i = 0; i < f->n && i < UTIL_TILES; i++) {
        const util_tile_t *t = &f->tile[i];
        const int sel = i == f->cursor;
        draw_op_t o;
        utility_front_rect(i, &x, &y, &w, &h);
        skin_sliced(sel ? "p0412_setlist" : "p0001_genbtn", sel ? "2slc" : "1nrm", x, y, w, h, emit, ectx);   /* selected = the lists' cursor bar, dark text: readable in every theme (white on the lit button is not in CONTRAST) */
        icon(emit, ectx, icon_image(t->icon), x + 20, y + (h - ICON) / 2, sel ? TEXT_SEL : TEXT);
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.x = x + 74; o.w = w - 74 - 12; o.xscale = UTIL_TEXT_XSCALE; o.ellipsis = 1;
        o.text = t->name; o.size = 22; o.y = y + 36; o.h = 28; o.clip_y = y + 10; o.argb = sel ? TEXT_SEL : TEXT;
        emit(ectx, &o);
        o.text = t->line; o.size = 15; o.y = y + 60; o.h = 22; o.clip_y = y + 42; o.argb = sel ? TEXT_SEL : 0xff9aa3b0u;
        if (t->line[0]) emit(ectx, &o);
    }
}

void utility_walk(utility_model_t *u, emit_fn emit, void *ectx)
{
    draw_op_t o;
    int i;
    const int vis = utility_visible(u);
    page_head(u->home, emit, ectx);

    skin_sliced("p0401_listtitle", NULL, 18, 108, 764, 28, emit, ectx);
    if (u->back) icon(emit, ectx, back_image(), 23, 116, TITLE);              /* [utilmenu] */
    text(emit, ectx, u->title ? u->title : "UTILITY", 39, 108, 500, TITLE);
    for (i = 0; i < vis && u->top + i < u->n; i++) {
        const util_row_t *r = &u->rows[u->top + i];
        const int y = UTIL_Y0 + i * UTIL_ROW_H, sel = u->top + i == u->cursor && !r->dim;
        if (r->header) {
            skin_sliced("p0403_listsubtitle", NULL, 18, y, 750, UTIL_ROW_H, emit, ectx);
            text(emit, ectx, r->label, 34, y, r->aux ? 350 : 720, TEXT);
            text_right(emit, ectx, r->aux, 429, y, 324, UTIL_TEXT_DIM);     /* [uipolish] e.g. free space */
            continue;
        }
        if (r->wide) {                                        /* [protect] prose row: one cell 750 wide, never selected */
            skin_sliced("p0411_genlist", "1nrm", 18, y, 750, UTIL_ROW_H, emit, ectx);
            text(emit, ectx, r->label, 34, y, 730, r->dim ? UTIL_TEXT_DIM : TEXT);
            continue;
        }
        if (sel && u->editing) {
            skin_sliced("p0412_setlist", "2slc", 18, y, 375, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0411_genlist", "2slc", 393, y, 375, UTIL_ROW_H, emit, ectx);
            image(emit, ectx, "p0413_setlistcursor", 407, y + 5);
        } else if (sel) {
            skin_sliced("p0411_genlist", "2slc", 18, y, 375, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0412_setlist", "2slc", 393, y, 375, UTIL_ROW_H, emit, ectx);
            image(emit, ectx, "p0413_setlistcursor", 32, y + 5);
        } else {
            skin_sliced("p0411_genlist", "1nrm", 18, y, 375, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0411_genlist", "1nrm", 393, y, 375, UTIL_ROW_H, emit, ectx);
        }
        {
            const uint32_t c = r->dim ? UTIL_TEXT_DIM : sel ? TEXT_SEL : TEXT;
            text(emit, ectx, r->label, 54, y, r->check ? 309 : 335, c);
            text(emit, ectx, r->value, 429, y, 335, c);
            text_right(emit, ectx, r->aux, 429, y, 324, UTIL_TEXT_DIM);
        }
        if (r->check) {                                       /* [uipolish] multi-selected: check mark, label cell's end */
            const image_t *ck = check_image();
            memset(&o, 0, sizeof o);
            o.kind = OP_IMAGE; o.im = ck; o.x = 369; o.y = y + 8; o.w = ck->w; o.h = ck->h; o.opacity = 100;
            o.tint = sel ? 0xff000000u : TEXT;
            emit(ectx, &o);
        }
    }
    skin_sliced("p0404_listoutline", NULL, 18, 143, 764, vis * UTIL_ROW_H + 1, emit, ectx);
    {                                                         /* scrollbar thumb, track 149..446 ([ui] listwin.h) */
        int y, h;
        if (listwin_thumb(u->n, vis, u->top, vis * UTIL_ROW_H - 11, 0, &y, &h)) skin_sliced("p0405_scrollbar", NULL, 773, 149 + y, 3, h, emit, ectx);
    }
}

/* [uipolish] F6: an app's breadcrumb "HOME > UTILITY > <rest>" over utility_walk's "HOME > UTILITY", drawn as CHOP's
 * (chop.c): the bar's own base over the old crumb, UTILITY off, the joint, the rest as text */
void utility_walk_crumb(const char *rest, emit_fn emit, void *ectx)
{
    const image_t *u = skin_picture("p0061_titleutility_off");
    const int jx = u ? 74 + u->w : 150;
    draw_op_t o;
    statusbar_restore(74, 320, emit, ectx);                   /* up to x 394: KEY (from ~400) is the Shell's */
    image(emit, ectx, "p0061_titleutility_off", 74, 10);
    image(emit, ectx, "p0051_titlejoint", jx, 13);
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = rest; o.x = jx + 13; o.y = 22; o.w = 300; o.h = 18; o.size = 15;
    o.xscale = strlen(rest) > 30 ? 80 : 90;                    /* [utilmenu] "PROJECT > TOUCH STRIP SETTING (USER1)" ends before KEY */
    o.argb = 0xffffffffu;
    emit(ectx, &o);
}

/* ---- [touch2] small SETTING popup (stock AMP ENVELOPE SETTING) ---- */
static void fillr(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}

void utility_popup_walk(const char *title, const char *const *labels, const char *const *values, int n, int cursor,
                        int editing, emit_fn emit, void *ectx)
{
    utility_popup_walk_at(title, labels, values, n, cursor, editing, UPOP_Y, 0, n, emit, ectx);
}
/* [tidy2] the same popup at y0 showing rows top..top+vis-1 of n (CH MAPPING SETTING: y0 25, 14 of 16, scrollbar) */
void utility_popup_walk_at(const char *title, const char *const *labels, const char *const *values, int n, int cursor,
                           int editing, int y0, int top, int vis, emit_fn emit, void *ectx)
{
    int i;
    const int ry = y0 + UPOP_ROW_Y - UPOP_Y, h = ry - y0 + vis * UTIL_ROW_H + 4;
    /* [tidy4] stock popups darken the page behind to 20 % (tapcheck: k = 0.200 on all 17 stock popups = black 80 %) */
    fillr(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, y0 != UPOP_Y ? 0x99000000u : 0xcc000000u);
    fillr(emit, ectx, UPOP_X, y0, 580, h, 0xff31495au);                      /* frame + title bar (stock 49,73,90) */
    fillr(emit, ectx, UPOP_X + 2, ry - 1, 576, vis * UTIL_ROW_H + 2, 0xff000000u);
    text(emit, ectx, title, UPOP_X + 21, y0 + 4, 300, TITLE);
    image(emit, ectx, "p0396_closebtn", 656, y0);
    {   /* [ui] listwin.h */
        int ty, th;
        top = listwin_clamp(top, n, vis);
        if (listwin_thumb(n, vis, top, vis * UTIL_ROW_H - 8, 0, &ty, &th)) skin_sliced("p0405_scrollbar", NULL, 680, ry + 3 + ty, 3, th, emit, ectx);
    }
    labels += top; values += top; cursor -= top; n = vis;
    for (i = 0; i < n; i++) {
        const int y = ry + i * UTIL_ROW_H, sel = i == cursor;
        if (sel && editing) {
            skin_sliced("p0412_setlist", "2slc", 113, y, 281, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0411_genlist", "2slc", 394, y, 281, UTIL_ROW_H, emit, ectx);
            image(emit, ectx, "p0413_setlistcursor", 405, y + 5);
        } else if (sel) {
            skin_sliced("p0411_genlist", "2slc", 113, y, 281, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0412_setlist", "2slc", 394, y, 281, UTIL_ROW_H, emit, ectx);
            image(emit, ectx, "p0413_setlistcursor", 124, y + 5);
        } else {
            skin_sliced("p0411_genlist", "1nrm", 113, y, 281, UTIL_ROW_H, emit, ectx);
            skin_sliced("p0412_setlist", "1nrm", 394, y, 281, UTIL_ROW_H, emit, ectx);
        }
        text(emit, ectx, labels[i], 149, y, 240, sel ? TEXT_SEL : TEXT);
        text(emit, ectx, values[i], 430, y, 240, sel ? TEXT_SEL : TEXT);
    }
}

int utility_popup_row_at(int n, int x, int y)
{
    if (x < UPOP_X || x >= UPOP_X + 580 || y < UPOP_Y || y >= UPOP_ROW_Y + n * UTIL_ROW_H + 4) return -2;
    if (x >= 113 && x < 675 && y >= UPOP_ROW_Y && y < UPOP_ROW_Y + n * UTIL_ROW_H) return (y - UPOP_ROW_Y) / UTIL_ROW_H;
    return -1;
}

int utility_popup_close_at(int x, int y) { return sp16_in(x, y, 650, UPOP_Y, 40, 36); }
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
