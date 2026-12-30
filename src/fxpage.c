/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [fxframe] FX pages + SELECT FX picker (see fxpage.h). Our own code; geometry from the skin layouts:
 *  LS_L_610 (FX page base: icon 25,112; name l_1_text_061 95,131 255x24; ON/OFF + MASTER|SEND radio (send/master FX
 *  only: hidden for an insert slot, UNVERIFIED); SELECT FX bt_2_p5105_fxglobalbtn 633,115 150x57 + p5161_selectfx),
 *  LS_L_618 knob row (ref_N_L_616 at x 18/157/295/433/571/709, y 278), LS_L_616 knob (base/gauge 2,24 67x66; knob
 *  6,32; indicator 12,35; centre marker 30,10), LS_L_611 SYNC button (bt 17,184 73x71, p5164_sync 21,201, indicator
 *  26,190 54x4), LS_L_121 dock cell (record frame 3,7 81x15 = a step lock is shown; label 6,10 75x9),
 *  LS_L_190 picker (popup frame, 20 cells bt_N_p1064_selectcursor 125x87, icons o_1_p61NN 57x57 at +34,+27,
 *  captions c_N_text_032 at +0,+10 125x24, title c_1_text_011 151,37 498x24).
 * Knobs: [merge] stock's pictures turned / pie-masked with OP_IMAGE_XF (gauge p5144, indicator p5142), see knob(). */
#include "plat/plat_storage.h"                  /* [plat] the data / internal / stick paths */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "fxpage.h"
#include "meshpic.h"                    /* [fxpic] */
#include "fxicons.h"
#include "fxanim.h"   /* [fxpageanim] FXA_* kinds */
#include "project.h"
#include "listwin.h"

extern int VALUE_SIZE, VALUE_BASE, VALUE_XSCALE;              /* home.c */

#define RED_LABEL  0xffb53839u                                /* stock red "parametername" pictures */
#define GREY_LABEL 0xff5a6973u
#define NAME_RGB   0xffced3deu                                /* text_061 FX name */
#define POPUP_RGB  0xffced3deu                                /* text_032 1nrm */
#define POPUP_SLC  0xff427da5u                                /* text_032 2slc */
#define MARK_RGB   0xff5a6973u                                /* [fxvis] c005 scale numbers: our-tile marker, SHIFT text */
#define SHIFT_ON   0xffbdbebdu                                /* [fxvis] p5164_sync text grey: SHIFT held */
/* [modvis] live value marks (see knob_live) */
#define LIVE_SPAN 45
#define LIVE_DIM 55
#define LIVE_TICK 4.0f            /* half width of the tick, degrees */
#define LIVE_RGB 0xffe6e8edu      /* the tick: near white (stock's light marks, c011 / c162 family) */
#define GRAPH_FRAME 0xff474e5du                               /* [fxvis] c083 FX graph frame */
#define GRAPH_BG   0xff000000u                                /* [fxvis] c001 */
#define GRAPH_LINE 0xff293039u                                /* [fxvis] c132 graph centre line */
/* [uipolish] stock's button / box texts, measured on the emulator captures: SELECT FX / SYNC / value pictures 189,190,198
 * (ink 9 rows = size 12, SELECT FX ink rows 137..145), box captions (p5169_type ..) and scale numbers 90,105,115 */
#define BTN_RGB 0xffbdbec6u
#define CAP_RGB 0xff5a6973u
#define DIM_RGB 0xff3b4140u                                   /* disabled text (home.c's dim) */
#define BTN_SIZE 12
#define BTN_XS 100
#define HDR_BASE 146                                          /* header-row button text baseline (SELECT FX ink 137..145) */

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}

static void blit(emit_fn emit, void *ectx, const image_t *im, int x, int y, int opacity, uint32_t tint)
{
    draw_op_t o;
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = opacity; o.tint = tint;
    emit(ectx, &o);
}

static void text(emit_fn emit, void *ectx, const char *s, int x, int base, int w, int h, int size, int xscale, int align, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = base; o.w = w; o.h = h; o.clip_y = base - h + 4;
    o.size = size; o.xscale = xscale; o.align = align; o.argb = c; o.ellipsis = 1;
    emit(ectx, &o);
}

const image_t *fx_own_picture(const char *name)
{
    static struct { char name[48]; image_t *im; int tried; } cache[16];
    char path[128];
    int i;
    if (!name || !name[0]) return NULL;
    for (i = 0; i < 16 && cache[i].tried; i++) if (!strcmp(cache[i].name, name)) return cache[i].im;
    if (i == 16) return NULL;
    snprintf(cache[i].name, sizeof cache[i].name, "%s", name);
    cache[i].tried = 1;
    snprintf(path, sizeof path, PLAT_DATA_DIR "/sp16app_skin/%s.png", name);
    cache[i].im = png_load(path);
    return cache[i].im;
}

/* the 57x57 header / tile icon of a trackmenu FX index (same numbering as trackmenu.c) */
static const char *icon_base(int i)
{
    static char b[32];
    if (i < 0 || i >= TM_FX_TYPES) return NULL;
    snprintf(b, sizeof b, "p%04d_fxicon%d", i < 2 ? 5119 + i : 5121 + i, i + 1);
    return b;
}

static uint32_t track_color(const fxpage_model_t *m) { return m->bus ? 0xffffffffu : m->home->track[m->home->selected].color; }   /* [mixout] bus page: white (stock) */

/* [fxvis] FX3 labels drawn by code: stock has FX1 / FX2 pictures only. Dock tab = p0521_headfx2 with its "FX2" text
 * painted over by the tab's own background texture (period 4 px, copied from 24 px further left), then "FX3" as text
 * (size / place matched to the picture's "FX2"); breadcrumb = "FX3" as text in p0070_titlefx2_on's grey. */
#define HEAD_TX 26
#define HEAD_BASE 11
#define HEAD_SIZE 11
#define HEAD_XS 100
#define HEAD_RGB 0xff84868cu
#define CRUMB_SIZE 14
#define CRUMB_XS 100
#define CRUMB_RGB 0xffb5bebdu
#define CRUMB_TX 6
#define CRUMB_BASE 11

static const image_t *head_fx3_tab(void)
{
    static image_t im;
    static uint32_t *px;
    static unsigned gen;                                /* [assetsday] rebuilt on a live set change */
    const image_t *src;
    int x, y, had = im.px != NULL;
    if (im.px && gen == skin_generation()) return &im;
    gen = skin_generation();
    src = skin_picture("p0521_headfx2");
    if (!src || src->w < 60) return NULL;
    if (!px || src->w * src->h != im.w * im.h) {        /* a new size: a new buffer (the old one stays: a frame in flight) */
        px = malloc((size_t)src->w * src->h * sizeof *px);
        if (!px) { im.px = NULL; return NULL; }
    }
    im.px = NULL;
    memcpy(px, src->px, (size_t)src->w * src->h * sizeof *px);
    /* [uxsweep] our tab is a flat fill (no stock texture): each row's text-free left column over the whole text run
     * (x 2 .. 129; the slope starts at 143). The old 24 px texture copy (x 26 .. 49) missed our "FX2" (drawn from x 22),
     * so MIDI FXn / FX3 showed "FX2" glyphs under their own text. */
    for (y = 0; y < src->h; y++)
        for (x = 2; x < 130 && x < src->w; x++) px[y * src->w + x] = src->px[y * src->w + 1];
    im.w = src->w; im.h = src->h; im.px = px;
    if (had) skin_image_dirty(&im);
    return &im;
}

/* ---- the dock: stock walker for base, head, values, gauges; our labels (picture or text) and lock frames ---- */
static void walk_dock(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    knob_view_t kv[6];
    const char *head = m->slot == 0 ? "p0520_headfx1" : "p0521_headfx2";   /* FX3: no stock tab (own picture below) */
    int i, any = 0;
    memset(kv, 0, sizeof kv);
    for (i = 0; i < 6; i++) any |= m->knob[i].used;
    if (!any) head = NULL;                                     /* NONE: stock shows an empty dock (tm_fx1.png) */
    if (m->bus) head = NULL;                                   /* [mixout] bus page: no tab (stock u_mode.png) */
    for (i = 0; i < 6; i++) {
        const fxknob_t *k = &m->knob[i];
        if (!k->used) continue;
        kv[i].label = k->label_pic[0] && skin_picture(k->label_pic) ? k->label_pic : NULL;   /* [lofidust] own assets lack most grey names (TONE): text */
        snprintf(kv[i].value, sizeof kv[i].value, "%s", k->value);
        kv[i].gauge = m->full && !m->big ? 0 : k->bipolar ? 2 : 1;          /* [merge] stock's full page: no bars */
        kv[i].pos = k->pos;
        kv[i].vcolor = k->vcolor;                              /* [motionrec] */
    }
    trackmenu_walk_dock(kv, head, emit, ectx);
    if (m->own_tab && any) {                                   /* [midifx] MIDI FX: FX3's tab with our text */
        blit(emit, ectx, head_fx3_tab(), 0, 391, 100, 0);
        text(emit, ectx, m->own_tab, HEAD_TX - 14, 391 + HEAD_BASE, 70, 10, HEAD_SIZE, HEAD_XS, 0, HEAD_RGB);
    } else if (m->slot == 2 && any && !m->bus) {               /* [fxvis] own picture, else stock's tab with "FX3" */
        const image_t *own = fx_own_picture("headfx3");
        if (own) blit(emit, ectx, own, 0, 391, 100, 0);
        else {
            blit(emit, ectx, head_fx3_tab(), 0, 391, 100, 0);
            text(emit, ectx, "FX3", HEAD_TX, 391 + HEAD_BASE, 40, 10, HEAD_SIZE, HEAD_XS, 0, HEAD_RGB);
        }
    }
    for (i = 0; i < 6; i++) {
        const fxknob_t *k = &m->knob[i];
        if (!k->used) continue;
        if (k->framed) skin_sliced("p0631_recordframe", NULL, CX[i] + 3, 405 + 7, 81, 15, emit, ectx);
        if (!k->label_pic[0] || !skin_picture(k->label_pic)) dock_text_label(emit, ectx, k->label, i, k->lockable, 0);   /* [uipolish] B4: the pictures' look */
    }
    if (!m->full || m->big)                                    /* [modvis] the live value on the dock's bars */
        for (i = 0; i < 6; i++) {
            const fxknob_t *k = &m->knob[i];
            const int gx = CX[i] + 9, gw = 71, gy = 405 + 49;
            int a, b, base, lx;
            float lp;
            if (!k->used || !k->live_on) continue;
            lp = k->live_pos < 0 ? 0 : k->live_pos > 1 ? 1 : k->live_pos;
            base = gx + (int)(gw * (k->pos < 0 ? 0 : k->pos > 1 ? 1 : k->pos) + 0.5f);
            lx = gx + (int)(gw * lp + 0.5f);
            a = lx < base ? lx : base; b = lx < base ? base : lx;
            if (b > a) {                                       /* muted: lit part darkened, empty part dim accent */
                const uint32_t lit = skin_color(13);
                const int mid = gx + gw / 2;
                int x;
                for (x = a; x < b; x++) {
                    const int on = k->bipolar ? (x >= (base < mid ? base : mid) && x < (base < mid ? mid : base)) : x < base;
                    fill(emit, ectx, x, gy, 1, 3, on ? (uint32_t)LIVE_DIM * 255 / 100 << 24 : (uint32_t)LIVE_SPAN * 255 / 100 << 24 | (lit & 0xffffffu));
                }
            }
            fill(emit, ectx, (lx > gx + gw - 2 ? gx + gw - 2 : lx - 1 < gx ? gx : lx - 1), gy - 2, 2, 7, LIVE_RGB);   /* the tick */
        }
    {   /* [locks] lock end mode tags */
        int mode[6];
        for (i = 0; i < 6; i++) mode[i] = m->knob[i].used && m->knob[i].framed ? m->knob[i].lock_mode : 0;
        trackmenu_lock_tags(mode, emit, ectx);
        for (i = 0; i < 6; i++) mode[i] = m->knob[i].used ? m->knob[i].motion : 0;   /* [motionrec] */
        trackmenu_motion_tags(mode, emit, ectx);
    }
}

/* ---- full page ---- */
typedef struct { fxpage_model_t *m; } walk_ctx;

static int title_xscale(const char *name)
{
    static const struct { const char *n; int xs; } T[] = {
        {"DUCKER", 90}, {"CHORUS", 88}, {"MULTI MODE FILTER", 92}, {"DISTORTION", 92}, {"LO-FI", 87}, {"DELAY", 94},
        {"PHASER", 92}, {"FLANGER", 89}, {"COMPRESSOR", 85}, {"2 BAND EQ", 88}};
    size_t i;
    if (!name) return 90;
    for (i = 0; i < sizeof T / sizeof T[0]; i++) if (!strcmp(T[i].n, name)) return T[i].xs;
    return 90;
}

static void decide610(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    fxpage_model_t *m = ((walk_ctx *)vctx)->m;
    const char *k = p->key;
    if (PM_HAS(path, "/ref_1_L_100/")) {                       /* status bar: crumbs drawn by title_walk */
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
    if (PM_HAS(path, "/ref_1_L_113/") && m->bus) { ch->show = 0; return; }   /* [mixout] bus page: normal header */
    if (PM_HAS(path, "/ref_1_L_113/")) {
        const int t = m->home->selected;
        if (p->kind == P_TEXT) {                                /* the track's sample name in the track box */
            ch->text = m->home->track[t].name; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE;
            ch->text_base = 19; ch->text_inset = 4; ch->text_color = 0xffced3deu;   /* [uipolish] stock (song_lfo_full / tt_cc1_full) */
            return;
        }
        if (PM_HAS(k, "p0223_padno1")) { static char n[24]; snprintf(n, sizeof n, "p%04d_padno%d", 223 + t, t + 1); ch->pic = n; return; }
        if (PM_HAS(k, "p0222_padindicator") || PM_HAS(k, "p0221_trackframe")) { ch->tint = track_color(m); return; }
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) { ch->show = 0; return; } /* the dock is drawn by walk_dock */
    if (p->kind == P_REF) return;
    if (m->big) { if (!PM_HAS(k, "p5111_fxbase")) ch->show = 0; return; }   /* [fxpic] the title row is walk_big's */
    if (p->kind == P_TEXT) {
        if (PM_HAS(k, "text_061")) {
            /* [fxstock2] stock's size (G9); [uipolish] stock's title pictures start 1 px further right, and their
             * widths do not follow one xscale (DELAY 52, COMPRESSOR 110, 2 BAND EQ 89 px ...): stock's names get the
             * xscale that matches their picture's ink width (measured on the fx_compare captures), ours 90 */
            ch->text = m->name; ch->text_size = 21; ch->text_xscale = title_xscale(m->name);
            ch->text_base = 19; ch->text_inset = 5; ch->text_color = NAME_RGB;
            return;
        }
        ch->show = 0; return;
    }
    if (PM_HAS(k, "p5119_fxicon1")) {
        const char *b = icon_base(m->fx_index);
        if (!b) { ch->show = 0; return; }
        ch->pic = b; ch->state = "1nrm";
        return;
    }
    if (m->bus) {                                               /* [mixout] MASTER | SEND radio (stock u_mode capture) */
        if (PM_HAS(k, "p0022_indicatorl")) { ch->state = m->bus_master ? "on" : "off"; return; }
        if (PM_HAS(k, "p0024_indicatorr")) { ch->state = m->bus_master ? "off" : "on"; return; }
        if (PM_HAS(k, "fxradiobtn")) { ch->state = "1nrm"; return; }
        if (PM_HAS(k, "p5162_master") || PM_HAS(k, "p5163_send")) { ch->show = 0; return; }   /* drawn on top below */
    }
    /* insert slot: no ON/OFF lever, no MASTER|SEND radio (send/master FX page only) */
    if (PM_HAS(k, "indicator") || PM_HAS(k, "p5187_fxonoff") || PM_HAS(k, "fxradiobtn") || PM_HAS(k, "p5162_master")
        || PM_HAS(k, "p5163_send") || !strcmp(k, "bt_1_p5105_fxglobalbtn")) { ch->show = 0; return; }
}

static void decide616(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    (void)vctx; (void)path;
    if (PM_HAS(p->key, "centermarker") || PM_HAS(p->key, "knobindicator") || PM_HAS(p->key, "fxknobgauge")) ch->show = 0;
}

/* [fxknobs] ONE knob centre for every part (track, value arc, body, pointer pivot): KNOB_CX, KNOB_CY in the knob box
 * (layout 616's ring 2,24 67x66 -> 35.5, 56.5; half-pixel so the 3 px ring and 1 px rims have whole-pixel edges).
 * Until 2026-12-20 the own pictures were centred in stock's picture boxes, so the body sat 6 px low in the ring and the
 * pointer turned about 35.5,60 (neither the ring's 57 nor the body's 63): assets/svg/knob_*.svg now draw on this centre. */
#define KNOB_CX 35.5f
#define KNOB_CY 56.5f

/* [merge] stock's knob: base ring, cap, then the skin's own gauge ring (p5144) shown only from the start angle to the
 * value (pie mask) and the indicator picture (p5142) turned to the value, both in the track colour; 300 degrees of
 * travel (-150 .. +150: fx1_full_delay.png FEEDBACK 70 points at +60, HI CUT 100 fills the ring). Pivots: the gauge
 * picture's centre / the indicator picture's centre. */
static void xf(emit_fn emit, void *ectx, const image_t *im, int x, int y, uint32_t tint, float angle, float px, float py,
               float from, float to)
{
    draw_op_t o;
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE_XF; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100; o.tint = tint;
    o.angle = angle; o.px = px; o.py = py; o.arc_from = from; o.arc_to = to;
    emit(ectx, &o);
}

/* [modvis] the live value on a knob (only while it differs from the set value; nothing changes otherwise): the ring
 * between the set and the live value in a muted accent (the track colour at LIVE_SPAN % over the empty ring; where that
 * stretch lies on the lit gauge, the gauge is darkened by LIVE_DIM % instead), and a short light tick on the ring at the
 * live value. The pointer and the lit gauge keep showing the set value as stock does. */
static void gauge_arc(emit_fn emit, void *ectx, int x0, int y0, uint32_t tint, int opacity, float from, float to)
{
    draw_op_t o;
    const image_t *im = skin_picture("p5144_fxknobgauge");
    if (!im || to - from <= 0.05f) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE_XF; o.im = im; o.x = x0 + 2; o.y = y0 + 24; o.w = im->w; o.h = im->h; o.opacity = opacity; o.tint = tint;
    o.angle = 0; o.px = x0 + KNOB_CX; o.py = y0 + KNOB_CY; o.arc_from = from; o.arc_to = to;
    emit(ectx, &o);
}
static void knob_live(const fxknob_t *k, uint32_t col, float from, float to, float val, int x0, int y0, emit_fn emit, void *ectx)
{
    const float lp = k->live_pos < 0 ? 0 : k->live_pos > 1 ? 1 : k->live_pos;
    const float lv = -150.0f + 300.0f * lp;
    const float a = lv < val ? lv : val, b = lv < val ? val : lv;
    /* [a, b] minus the lit [from, to]: muted accent; [a, b] inside it: darkened */
    const float ia = a > from ? a : from, ib = b < to ? b : to;
    if (ib > ia && to - from > 0.5f) gauge_arc(emit, ectx, x0, y0, 0xff000000u, LIVE_DIM, ia, ib);
    if (a < from) gauge_arc(emit, ectx, x0, y0, col, LIVE_SPAN, a, b < from ? b : from);
    if (b > to) gauge_arc(emit, ectx, x0, y0, col, LIVE_SPAN, a > to ? a : to, b);
    gauge_arc(emit, ectx, x0, y0, LIVE_RGB, 100, lv - LIVE_TICK < -150.0f ? -150.0f : lv - LIVE_TICK, lv + LIVE_TICK > 150.0f ? 150.0f : lv + LIVE_TICK);
}

static void knob(fxpage_model_t *m, const fxknob_t *k, int x0, int y0, emit_fn emit, void *ectx)
{
    const uint32_t col = track_color(m);
    const float pos = k->pos < 0 ? 0 : k->pos > 1 ? 1 : k->pos;
    const float val = -150.0f + 300.0f * pos, start = k->bipolar ? 0.0f : -150.0f;
    const float from = val < start ? val : start, to = val < start ? start : val;
    skin_walk("616", x0, y0, decide616, NULL, emit, ectx);
    if (k->bipolar) blit(emit, ectx, skin_picture("p5141_centermarker"), x0 + 30, y0 + 10, 100, 0);
    if (to - from > 0.5f)
        xf(emit, ectx, skin_picture("p5144_fxknobgauge"), x0 + 2, y0 + 24, col, 0, x0 + KNOB_CX, y0 + KNOB_CY, from, to);
    if (k->live_on) knob_live(k, col, from, to, val, x0, y0, emit, ectx);       /* [modvis] under the pointer */
    xf(emit, ectx, skin_picture("p5142_knobindicator"), x0 + 12, y0 + 35, col, val, x0 + KNOB_CX, y0 + KNOB_CY, 0, 0);
}

/* ---- [fxvis] response picture, SHIFT marker, knob dots ---- */
float fxcurve_hz(int i) { return 20.0f * powf(1000.0f, (float)i / (float)(FXCURVE_N - 1)); }

/* [uipolish] the curve's centre row: +-FXCURVE_DB over the box, clamped so the 2 px line keeps a 2 px inner margin
 * (ink rows Y + 3 .. Y + H - 4: a cut past the cutoff runs as a floor 2 px above the frame, never on it) */
static float curve_y(float db, int Y, int H)
{
    const float mid = Y + H * 0.5f, half = H * 0.5f - 4.0f;
    float y = mid - db / FXCURVE_DB * half;
    if (y < Y + 4.0f) y = Y + 4.0f;
    if (y > Y + H - 4.0f) y = Y + H - 4.0f;
    return y;
}

static float seg_dist(float x, float y, float ax, float ay, float bx, float by)
{
    const float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((x - ax) * dx + (y - ay) * dy) / l2 : 0.0f, px, py;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    px = ax + t * dx - x; py = ay + t * dy - y;
    return sqrtf(px * px + py * py);
}

/* [uipolish] an anti-aliased stroke w px wide along a polyline (xs ascending, pixel coordinates), drawn per column:
 * each pixel's coverage from its distance to the nearest segment (w / 2 + 0.5 - d), so joints never double up and a
 * steep run is as smooth as a flat one (the old per-column spans jogged and missed a 2-column peak). A flat line at
 * y = 264.0 fills rows 263 and 264 solid, as stock's 2 px lines. Rows / columns clipped to the box. */
static void stroke(emit_fn emit, void *ectx, const float *xs, const float *ys, int n, float w, uint32_t rgb,
                   int x0, int x1, int y0, int y1)
{
    const float r = w * 0.5f + 0.5f;
    int c, s0 = 0;
    if (n < 2) return;
    for (c = x0; c <= x1; c++) {
        const float cx = c + 0.5f, lo = cx - r, hi = cx + r;
        float ymin = 1.0e9f, ymax = -1.0e9f;
        int a, y, last = -1, ya0, ya1, run = -1;
        while (s0 < n - 2 && xs[s0 + 1] < lo) s0++;
        for (a = s0; a < n - 1 && xs[a] <= hi; a++) {
            const float ax = xs[a], ay = ys[a], bx = xs[a + 1], by = ys[a + 1];
            float p = ay, q = by;
            if (bx < lo) continue;
            if (bx - ax > 1.0e-6f) {
                float u0 = (lo - ax) / (bx - ax), u1 = (hi - ax) / (bx - ax);
                if (u0 < 0) u0 = 0;
                if (u1 > 1) u1 = 1;
                p = ay + (by - ay) * u0; q = ay + (by - ay) * u1;
            }
            if (p < ymin) ymin = p;
            if (q < ymin) ymin = q;
            if (p > ymax) ymax = p;
            if (q > ymax) ymax = q;
            last = a;
        }
        if (last < 0) continue;
        ya0 = (int)floorf(ymin - r); ya1 = (int)ceilf(ymax + r);
        if (ya0 < y0) ya0 = y0;
        if (ya1 > y1) ya1 = y1;
        for (y = ya0; y <= ya1 + 1; y++) {
            float cov = 0.0f;
            if (y <= ya1) {
                float d = 1.0e9f;
                for (a = s0; a <= last; a++) {
                    const float e = seg_dist(cx, y + 0.5f, xs[a], ys[a], xs[a + 1], ys[a + 1]);
                    if (e < d) d = e;
                }
                cov = w * 0.5f + 0.5f - d;
                cov = cov < 0 ? 0 : cov > 1 ? 1 : cov;
            }
            if (cov >= 0.999f) { if (run < 0) run = y; continue; }
            if (run >= 0) { fill(emit, ectx, c, run, 1, y - run, 0xff000000u | rgb); run = -1; }
            if (cov > 0.004f) fill(emit, ectx, c, y, 1, 1, (uint32_t)(cov * 255.0f + 0.5f) << 24 | rgb);
        }
    }
}

/* ---- [eqtouch] cached anti-aliased circle sprites for draggable EQ band handles (19x19 fill/ring, 21x21 hot ring) ---- */
static const image_t *eq_disc_img(int kind)     /* 0 = fill, 1 = ring, 2 = hot outer ring */
{
    static image_t im[3];
    static uint32_t px0[19 * 19], px1[19 * 19], px2[21 * 21];
    uint32_t *px;
    int sz, x, y, i, j;
    float c, r0, r1;
    if (kind < 0 || kind > 2) return NULL;
    if (im[kind].px) return &im[kind];
    sz = kind == 2 ? 21 : 19;
    px = kind == 0 ? px0 : kind == 1 ? px1 : px2;
    c = sz * 0.5f;
    r0 = kind == 0 ? 0.0f : kind == 1 ? 7.1f : 8.5f;
    r1 = kind == 0 ? 8.6f : kind == 1 ? 9.1f : 10.2f;
    for (y = 0; y < sz; y++)
        for (x = 0; x < sz; x++) {
            int n = 0;
            for (j = 0; j < 4; j++)
                for (i = 0; i < 4; i++) {
                    const float dx = x + (i + 0.5f) / 4.0f - c, dy = y + (j + 0.5f) / 4.0f - c;
                    const float d = sqrtf(dx * dx + dy * dy);
                    if (d >= r0 && d <= r1) n++;
                }
            px[y * sz + x] = n ? ((uint32_t)(n * 255 / 16) << 24 | 0x00ffffffu) : 0;
        }
    im[kind].w = sz; im[kind].h = sz; im[kind].px = px;
    return &im[kind];
}

/* ---- [fxpic] the big picture's scales */
static float big_hi(const fxpage_model_t *m) { return m->curve_hi != m->curve_lo ? m->curve_hi : FXCURVE_DB; }
static float big_lo(const fxpage_model_t *m) { return m->curve_hi != m->curve_lo ? m->curve_lo : -FXCURVE_DB; }
static float big_x(float f) { return FXBIG_X + 1.0f + f * (FXBIG_W - 2.0f); }
static float big_y(const fxpage_model_t *m, float db)
{
    const float y = FXBIG_Y + 4.0f + (big_hi(m) - db) / (big_hi(m) - big_lo(m)) * (FXBIG_H - 8.0f);
    return y < FXBIG_Y + 3.0f ? FXBIG_Y + 3.0f : y > FXBIG_Y + FXBIG_H - 4.0f ? FXBIG_Y + FXBIG_H - 4.0f : y;
}

void fxpage_eq_pos(const fxpage_model_t *m, float freq_norm, float gain_db, float *x, float *y)
{
    const int X = m->curve_w ? m->curve_x : FXCURVE_X, W = m->curve_w ? m->curve_w : FXCURVE_W;
    const int N = m->curve_n > 1 && m->curve_n <= FXCURVE_N ? m->curve_n : W - 2;
    const float mid = FXCURVE_Y + FXCURVE_H * 0.5f, half = FXCURVE_H * 0.5f - 3.0f;
    if (m->big) { *x = big_x(freq_norm); *y = big_y(m, gain_db); return; }      /* [fxpic] */
    *x = (float)(X + 1) + freq_norm * (float)(N - 1);
    *y = mid - gain_db / FXCURVE_DB * half;
}

void fxpage_eq_from_pos(const fxpage_model_t *m, float x, float y, float *freq_norm, float *gain_db)
{
    const int X = m->curve_w ? m->curve_x : FXCURVE_X, W = m->curve_w ? m->curve_w : FXCURVE_W;
    const int N = m->curve_n > 1 && m->curve_n <= FXCURVE_N ? m->curve_n : W - 2;
    const float mid = FXCURVE_Y + FXCURVE_H * 0.5f, half = FXCURVE_H * 0.5f - 3.0f;
    if (m->big) {                                              /* [fxpic] */
        *freq_norm = (x - FXBIG_X - 1.0f) / (FXBIG_W - 2.0f);
        *gain_db = big_hi(m) - (y - FXBIG_Y - 4.0f) * (big_hi(m) - big_lo(m)) / (FXBIG_H - 8.0f);
        return;
    }
    *freq_norm = N > 1 ? (x - (float)(X + 1)) / (float)(N - 1) : 0.0f;
    *gain_db = (mid - y) * FXCURVE_DB / half;
}

/* ---- [fxpic] REVERB: standing in a room (user 2026-12-22). z = depth, 0 at the glass .. 1 at the back wall; everything at z is the front
 * opening scaled by rm3_q(z) around the vanishing point. ROOM SIZE moves the back wall away, DECAY is a mark along the floor. */
#define ROOM_CX (FXBIG_X + FXBIG_W * 0.5f)
#define ROOM_CY (FXBIG_Y + 103.0f)
#define ROOM_W (FXBIG_W * 0.5f - 1.0f)                         /* the opening: half its width, up, down */
#define ROOM_U 102.0f
#define ROOM_D 126.0f
static float room_back(float size) { return 0.66f - 0.5f * (size < 0.0f ? 0.0f : size > 1.0f ? 1.0f : size); }
/* DELAY's hallway: the same opening, depth = time (hall_q), a doorway HALL_DOOR of the width; TAPE ECHO: the REC head's x, the tape's upper run */
#define HALL_BACK 0.07f
#define HALL_DOOR 0.74f
#define TAPE_REC 196.0f
#define TAPE_TOP 184.0f
static float hall_q(float t) { return 1.0f / (1.0f + t * 1.55f); }
static float room_q(float back, float z) { return 1.0f / (1.0f + z * (1.0f / back - 1.0f)); }

#include "fxpic_geo.h"

void fxpage_h_pos(const fxpage_model_t *m, int b, float n, float gain_db, float *x, float *y)
{
    if (geo_pos(m, b, n, gain_db, x, y)) return;
    if (m->pic == PIC_ROOM) {
        const float q = b == 0 ? room_back(n) : room_q(room_back(m->pic_a[1]), 0.08f + 0.8f * n);
        *x = ROOM_CX + (b == 0 ? ROOM_W : -ROOM_W) * q; *y = ROOM_CY + ROOM_D * q;
        return;
    }
    if (m->pic == PIC_HALL) {                                   /* n = the time in s, gain_db = FEEDBACK 0..1 */
        const float q = hall_q(n);
        *x = ROOM_CX + ROOM_W * HALL_DOOR * q; *y = ROOM_CY + ROOM_D * q - (ROOM_U + ROOM_D) * 0.94f * q * gain_db;
        return;
    }
    if (m->pic == PIC_TAPE) { *x = TAPE_REC + 58.0f + 360.0f * n; *y = 328.0f - 92.0f * gain_db; return; }
    /* RATE: the first crest of a wave whose quarter is 190 (slow) .. 24 px (fast) */
    if (m->pic == PIC_TREM) { *x = FXBIG_X + 191.0f - 166.0f * n; *y = FXBIG_Y + 24.0f + 180.0f * gain_db; return; }
    if (m->pic == PIC_PAN) { *x = FXBIG_X + 191.0f - 166.0f * n; *y = FXBIG_Y + FXBIG_H * 0.5f + 92.0f * gain_db; return; }
    if (m->pic == PIC_CHORUS) { *x = FXBIG_X + 191.0f - 166.0f * n; *y = FXBIG_Y + FXBIG_H * 0.5f + 26.0f - 40.0f * m->pic_a[3] - 62.0f * gain_db; return; }
    if (m->pic == PIC_FLANGER || m->pic == PIC_RING) { *x = FXBIG_X + 32.0f + 700.0f * (m->pic == PIC_RING ? n : 1.0f - n); *y = FXBIG_Y + FXBIG_H - 30.0f - (FXBIG_H - 60.0f) * gain_db; return; }
    if (m->pic == PIC_PHASER) { *x = big_x((1.1760913f + 1.7781513f * n) / 3.0f); *y = FXBIG_Y + FXBIG_H - 30.0f - (FXBIG_H - 60.0f) * gain_db; return; }   /* 300 Hz * 60^n */
    if (m->pic == PIC_OWN) { *x = FXBIG_X + 32.0f + 700.0f * n; *y = FXBIG_Y + FXBIG_H - 30.0f - (FXBIG_H - 60.0f) * gain_db; return; }   /* [clouds-fx] */
    fxpage_eq_pos(m, n, gain_db, x, y);
}
void fxpage_h_from_pos(const fxpage_model_t *m, int b, float x, float y, float *n, float *gain_db)
{
    if (geo_from(m, b, x, y, n, gain_db)) return;
    if (m->pic == PIC_ROOM) {
        const float back = room_back(m->pic_a[1]);
        float q = (b == 0 ? x - ROOM_CX : ROOM_CX - x) / ROOM_W;
        *gain_db = 0.0f;
        if (b == 0) { *n = (0.66f - q) / 0.5f; return; }
        if (q < back) q = back;
        *n = ((1.0f / q - 1.0f) / (1.0f / back - 1.0f) - 0.08f) / 0.8f;
        return;
    }
    if (m->pic == PIC_HALL) {
        float q = (x - ROOM_CX) / (ROOM_W * HALL_DOOR);
        q = q < hall_q(1.0f) ? hall_q(1.0f) : q > 1.0f ? 1.0f : q;
        *n = (1.0f / q - 1.0f) / 1.55f; *gain_db = (ROOM_CY + ROOM_D * q - y) / ((ROOM_U + ROOM_D) * 0.94f * q);
        return;
    }
    if (m->pic == PIC_TAPE) { *n = (x - TAPE_REC - 58.0f) / 360.0f; *gain_db = (328.0f - y) / 92.0f; return; }
    if (m->pic == PIC_TREM) { *n = (FXBIG_X + 191.0f - x) / 166.0f; *gain_db = (y - FXBIG_Y - 24.0f) / 180.0f; return; }
    if (m->pic == PIC_PAN) { *n = (FXBIG_X + 191.0f - x) / 166.0f; *gain_db = (y - FXBIG_Y - FXBIG_H * 0.5f) / 92.0f; return; }
    if (m->pic == PIC_CHORUS) { *n = (FXBIG_X + 191.0f - x) / 166.0f; *gain_db = (FXBIG_Y + FXBIG_H * 0.5f + 26.0f - 40.0f * m->pic_a[3] - y) / 62.0f; return; }
    if (m->pic == PIC_FLANGER || m->pic == PIC_RING) { *n = (x - FXBIG_X - 32.0f) / 700.0f; if (m->pic == PIC_FLANGER) *n = 1.0f - *n; *gain_db = (FXBIG_Y + FXBIG_H - 30.0f - y) / (FXBIG_H - 60.0f); return; }
    if (m->pic == PIC_PHASER) { *n = ((x - FXBIG_X - 1.0f) / (FXBIG_W - 2.0f) * 3.0f - 1.1760913f) / 1.7781513f; *gain_db = (FXBIG_Y + FXBIG_H - 30.0f - y) / (FXBIG_H - 60.0f); return; }
    if (m->pic == PIC_OWN) { *n = (x - FXBIG_X - 32.0f) / 700.0f; *gain_db = (FXBIG_Y + FXBIG_H - 30.0f - y) / (FXBIG_H - 60.0f); return; }
    fxpage_eq_from_pos(m, x, y, n, gain_db);
}

void fxpage_eq_handles(const fxpage_model_t *m, float hx[FXEQ_MAX], float hy[FXEQ_MAX])
{
    const int X = m->curve_w ? m->curve_x : FXCURVE_X, W = m->curve_w ? m->curve_w : FXCURVE_W;
    const float xlo = (float)(X + 1 + FXEQ_PAD), xhi = (float)(X + W - 2 - FXEQ_PAD);
    const int Y = m->big ? FXBIG_Y : FXCURVE_Y, H = m->big ? FXBIG_H : FXCURVE_H;
    const float ylo = (float)(Y + 1 + FXEQ_PAD), yhi = (float)(Y + H - 2 - FXEQ_PAD), sep = m->big ? 26.0f : 20.0f;   /* [fxpic] bigger handles */
    const int n = m->eq_nbands < 0 ? 0 : m->eq_nbands < FXEQ_MAX ? m->eq_nbands : FXEQ_MAX;
    int i, j, it;
    for (i = 0; i < n; i++) {
        float x, y;
        fxpage_h_pos(m, i, m->eq_band[i].freq_norm, m->eq_band[i].gain_db, &x, &y);
        hx[i] = x < xlo ? xlo : x > xhi ? xhi : x;
        hy[i] = y < ylo ? ylo : y > yhi ? yhi : y;
    }
    /* At rest, gently separate coinciding bands (e.g. default 2 BAND EQ where B1 & B2 both sit at 566 / 0 dB) so each
     * badge is individually visible and grabbable. Never shift handles while dragging so movement stays 1:1. */
    if (m->eq_drag == 0 && n > 1) {
        int ord[FXEQ_MAX];
        for (i = 0; i < n; i++) ord[i] = i;
        for (i = 0; i < n; i++)
            for (j = i + 1; j < n; j++)
                if (hx[ord[j]] < hx[ord[i]] || (hx[ord[j]] == hx[ord[i]] && ord[j] < ord[i])) {
                    const int t = ord[i]; ord[i] = ord[j]; ord[j] = t;
                }
        for (it = 0; it < 24; it++) {
            int moved = 0;
            for (i = 0; i < n; i++)
                for (j = i + 1; j < n; j++) {
                    const int a = ord[i], b = ord[j];
                    const float dx = hx[b] - hx[a], dy = hy[b] - hy[a];
                    if (dx < sep && fabsf(dy) < sep) {
                        const float need = (sep - dx) * 0.5f;
                        float aa = hx[a] - need, bb = hx[b] + need;
                        if (aa < xlo) { bb += xlo - aa; aa = xlo; }
                        if (bb > xhi) { aa -= bb - xhi; bb = xhi; }
                        hx[a] = aa < xlo ? xlo : aa > xhi ? xhi : aa;
                        hx[b] = bb < xlo ? xlo : bb > xhi ? xhi : bb;
                        moved = 1;
                    }
                }
            if (!moved) break;
        }
    }
}

int fxpage_eq_hit(const fxpage_model_t *m, int x, int y)
{
    float hx[FXEQ_MAX], hy[FXEQ_MAX];
    const int X = m->curve_w ? m->curve_x : FXCURVE_X, W = m->curve_w ? m->curve_w : FXCURVE_W;
    const int n = m->eq_nbands < 0 ? 0 : m->eq_nbands < FXEQ_MAX ? m->eq_nbands : FXEQ_MAX;
    int i, best = -1;
    float bd = 22.0f * 22.0f + 1.0f;
    if (!m->curve_on || n <= 0) return -1;
    if (x < X - 10 || x > X + W + 10 || y < (m->big ? FXBIG_Y : FXCURVE_Y - 10) || y > (m->big ? FXBIG_Y + FXBIG_H : FXCURVE_Y + FXCURVE_H) + 10) return -1;
    fxpage_eq_handles(m, hx, hy);
    for (i = 0; i < n; i++) {
        const float dx = (float)x - hx[i], dy = (float)y - hy[i], d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static void walk_eq_handle(fxpage_model_t *m, int b, float hx, float hy, int hot, emit_fn emit, void *ectx)
{
    static const char *const DIG[FXEQ_MAX] = {"1", "2", "3", "4", "5"};
    const char *lbl = m->eq_band[b].tag[0] ? m->eq_band[b].tag : DIG[b];
    const int two = lbl[0] && lbl[1];
    const int cx = (int)lroundf(hx), cy = (int)lroundf(hy);
    const uint32_t col = track_color(m);
    const int act = m->eq_band[b].active;
    blit(emit, ectx, eq_disc_img(0), cx - 9, cy - 9, hot ? 96 : 90, hot ? 0xff1e242cu : 0xff101419u);
    blit(emit, ectx, eq_disc_img(1), cx - 9, cy - 9, hot ? 100 : (act ? 100 : 75), col);
    if (hot) blit(emit, ectx, eq_disc_img(2), cx - 10, cy - 10, 100, 0xffffffffu);
    text(emit, ectx, lbl, cx - 9, cy + (two ? 4 : 5), 19, 14, two ? 10 : 13, two ? 85 : 100, 1,
         hot ? 0xffffffffu : (act ? LIVE_RGB : 0xffb0b8c2u));
}

static void walk_curve(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static const float DEC[3] = {100.0f, 1000.0f, 10000.0f};
    const uint32_t rgb = track_color(m) & 0x00ffffffu;
    const int X = m->curve_w ? m->curve_x : FXCURVE_X, W = m->curve_w ? m->curve_w : FXCURVE_W;   /* [fxstock2] */
    const int N = m->curve_n > 1 && m->curve_n <= FXCURVE_N ? m->curve_n : W - 2;
    const int Y = m->curve_ht ? m->curve_top : FXCURVE_Y, H = m->curve_ht ? m->curve_ht : FXCURVE_H;     /* [lofidust] */
    const int nb = m->eq_nbands < 0 ? 0 : m->eq_nbands < FXEQ_MAX ? m->eq_nbands : FXEQ_MAX;
    float hx[FXEQ_MAX], hy[FXEQ_MAX];
    int i, drag_b = -1;
    fill(emit, ectx, X, Y, W, H, GRAPH_FRAME);
    fill(emit, ectx, X + 1, Y + 1, W - 2, H - 2, GRAPH_BG);
    for (i = 0; i < 3; i++) {
        const int c = (int)(logf(DEC[i] / 20.0f) / logf(1000.0f) * (N - 1) + 0.5f);
        fill(emit, ectx, X + 1 + c, Y + 1, 1, H - 2, GRAPH_LINE);
    }
    fill(emit, ectx, X + 1, (int)(Y + H * 0.5f), W - 2, 1, GRAPH_LINE);   /* 0 dB */
    if (nb > 0) {
        fxpage_eq_handles(m, hx, hy);
        if (m->eq_drag > 0 && m->eq_drag <= nb) drag_b = m->eq_drag - 1;
        if (drag_b >= 0) {
            const int cx = (int)lroundf(hx[drag_b]), cy = (int)lroundf(hy[drag_b]);
            fill(emit, ectx, cx, Y + 1, 1, H - 2, 0x55000000u | rgb);
            if (m->eq_band[drag_b].has_gain) fill(emit, ectx, X + 1, cy, W - 2, 1, 0x45000000u | rgb);
        }
    }
    {
        static float xs[FXCURVE_N], ys[FXCURVE_N];                 /* [uipolish] one AA stroke (UI thread) */
        for (i = 0; i < N; i++) { xs[i] = X + 1 + i + 0.5f; ys[i] = curve_y(m->curve_db[i], Y, H); }
        stroke(emit, ectx, xs, ys, N, 2.0f, rgb, X + 1, X + W - 2, Y + 1, Y + H - 2);
    }
    if (nb > 0) {
        for (i = 0; i < nb; i++) if (i != drag_b) walk_eq_handle(m, i, hx[i], hy[i], 0, emit, ectx);
        if (drag_b >= 0) {
            walk_eq_handle(m, drag_b, hx[drag_b], hy[drag_b], 1, emit, ectx);
            if (m->eq_drag_text[0]) {
                const int rw = 154, rh = 17, ry = FXCURVE_Y + 3;
                const int rx = hx[drag_b] < X + W * 0.5f ? X + W - rw - 4 : X + 4;
                fill(emit, ectx, rx, ry, rw, rh, 0xcc0a0d11u);
                text(emit, ectx, m->eq_drag_text, rx + 4, ry + 13, rw - 8, 13, 12, 95, 1, LIVE_RGB);
            }
        }
    }
}

/* [unitfix3] TREMOLO / AUTO PAN: one LFO cycle (track colour; TREMOLO's R line at half strength) + the phase dot */
static void walk_lfo(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t rgb = track_color(m) & 0x00ffffffu;
    const uint32_t dim = ((rgb >> 17 & 0x7f) << 16) | ((rgb >> 9 & 0x7f) << 8) | (rgb >> 1 & 0x7f);
    const int X = FXCURVE_X, W = FXCURVE_W, N = W - 2;
    const float top = FXCURVE_Y + 4.0f, h = FXCURVE_H - 8.0f;     /* [uipolish] 2 px inner margin */
    static float xs[FXCURVE_N], ys[FXCURVE_N];
    int i, k;
    fill(emit, ectx, X, FXCURVE_Y, W, FXCURVE_H, GRAPH_FRAME);
    fill(emit, ectx, X + 1, FXCURVE_Y + 1, W - 2, FXCURVE_H - 2, GRAPH_BG);
    for (k = 1; k < 4; k++) fill(emit, ectx, X + 1 + k * N / 4, FXCURVE_Y + 1, 1, FXCURVE_H - 2, GRAPH_LINE);   /* quarters */
    fill(emit, ectx, X + 1, (int)(FXCURVE_Y + FXCURVE_H * 0.5f), W - 2, 1, GRAPH_LINE);
    if (m->lfo_pan) {                                           /* [uipolish] scale grey, as the DUCKER's numbers */
        text(emit, ectx, "L", X - 14, FXCURVE_Y + 13, 12, 14, BTN_SIZE, BTN_XS, 1, CAP_RGB);
        text(emit, ectx, "R", X - 14, FXCURVE_Y + FXCURVE_H - 4, 12, 14, BTN_SIZE, BTN_XS, 1, CAP_RGB);
    }
    for (i = 0; i < N; i++) xs[i] = X + 1 + i + 0.5f;
    if (m->lfo_b[0] >= 0) {
        for (i = 0; i < N; i++) ys[i] = top + m->lfo_b[i] * h;
        stroke(emit, ectx, xs, ys, N, 2.0f, dim, X + 1, X + W - 2, FXCURVE_Y + 1, FXCURVE_Y + FXCURVE_H - 2);
    }
    for (i = 0; i < N; i++) ys[i] = top + m->lfo_a[i] * h;
    stroke(emit, ectx, xs, ys, N, 2.0f, rgb, X + 1, X + W - 2, FXCURVE_Y + 1, FXCURVE_Y + FXCURVE_H - 2);
    if (m->lfo_dot >= 0) {                                     /* the phase: a dot on the line + a faint cursor */
        const int c = (int)(m->lfo_dot * (N - 1) + 0.5f);
        const int cc = c < 0 ? 0 : c > N - 1 ? N - 1 : c;
        const int y = (int)(top + m->lfo_a[cc] * h + 0.5f);
        fill(emit, ectx, X + 1 + cc, FXCURVE_Y + 1, 1, FXCURVE_H - 2, 0x60000000u | rgb);
        fill(emit, ectx, X - 3 + cc, y - 4, 9, 9, 0xffffffffu);
        fill(emit, ectx, X - 2 + cc, y - 3, 7, 7, 0xff000000u | rgb);
        if (m->lfo_b[0] >= 0) {
            const int y2 = (int)(top + m->lfo_b[cc] * h + 0.5f);
            fill(emit, ectx, X - 1 + cc, y2 - 2, 5, 5, 0xff000000u | dim);
        }
    }
}

/* [fxpageanim] the full page's moving picture (docs/FX_PAGE_ANIM.md): stock's graph box (frame c083, fill, grid) in
 * the curve column, the shape from the effect's settings, the motion from the shared icon inputs (anim_*). Track
 * colour lines (2 px AA strokes), a low-alpha track-colour fill under a shape, dim = the track colour at 50 %. Stopped
 * (anim_play 0) = the still frame. UI thread (static scratch). */
#define AN_N FXCURVE_N
static float an_xs[AN_N], an_ys[AN_N];
static float an_clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static int an_cols;                                    /* 0 = the whole box; else only the first an_cols columns */
static void an_box(emit_fn emit, void *ectx, int quarters)
{
    const int X = FXCURVE_X, W = FXCURVE_W, N = W - 2;
    int k;
    fill(emit, ectx, X, FXCURVE_Y, W, FXCURVE_H, GRAPH_FRAME);
    fill(emit, ectx, X + 1, FXCURVE_Y + 1, W - 2, FXCURVE_H - 2, GRAPH_BG);
    for (k = 1; k < quarters; k++) fill(emit, ectx, X + 1 + k * N / quarters, FXCURVE_Y + 1, 1, FXCURVE_H - 2, GRAPH_LINE);
}
/* a line through ys (0 top .. 1 bottom of the inner box) per column */
static void an_line(emit_fn emit, void *ectx, const float *v, uint32_t rgb, float w)
{
    const int X = FXCURVE_X, W = an_cols ? an_cols + 2 : FXCURVE_W, N = W - 2;
    const float top = FXCURVE_Y + 4.0f, h = FXCURVE_H - 8.0f;
    int i;
    for (i = 0; i < N; i++) { an_xs[i] = X + 1 + i + 0.5f; an_ys[i] = top + an_clamp(v[i], 0.0f, 1.0f) * h; }
    stroke(emit, ectx, an_xs, an_ys, N, w, rgb, X + 1, X + W - 2, FXCURVE_Y + 1, FXCURVE_Y + FXCURVE_H - 2);
}
/* the area between the line and the bottom, alpha a (0..255) */
static void an_under(emit_fn emit, void *ectx, const float *v, uint32_t rgb, int a)
{
    const int X = FXCURVE_X, W = an_cols ? an_cols + 2 : FXCURVE_W, N = W - 2, bot = FXCURVE_Y + FXCURVE_H - 1;
    const float top = FXCURVE_Y + 4.0f, h = FXCURVE_H - 8.0f;
    int i;
    for (i = 0; i < N; i++) {
        const int y = (int)(top + an_clamp(v[i], 0.0f, 1.0f) * h + 1.5f);
        if (y < bot) fill(emit, ectx, X + 1 + i, y, 1, bot - y, (uint32_t)a << 24 | rgb);
    }
}

/* [fxpageanim] the REVERB ripples' / DELAY corridor's raster helpers (one picture per frame = one quad on the GPU);
 * originally the floor-plan room (replaced by ripples, user 2026-12-08); kept:
 * still: faint sound paths bouncing off the walls (DAMPING: each bounce dimmer); playing: each hit's wavefront and its
 * mirror images (one per wall + the corners), i.e. the reflections coming back off the walls, starting after PRE DELAY,
 * fading with DECAY, a bounce costs DAMPING, TONE = brightness. Rasterised into one picture (one quad on the GPU). */
#define RM_W (FXCURVE_W - 2)
#define RM_H (FXCURVE_H - 2)
static uint32_t rm_px[RM_W * RM_H];
static image_t rm_img = { RM_W, RM_H, rm_px };
/* [assetsday] the raster's colours in the current set: the dark set as before; DAY = the palette's light graph ground and
 * lines, and light laid on by blending toward the colour (adding light to a light ground would only make white) */
static int rm_day;
static uint32_t RM_BG = GRAPH_BG, RM_LINE = GRAPH_LINE, RM_FRAME = GRAPH_FRAME, RM_TAPE = 0x6b4a36, RM_REEL = 0x2b3038u, RM_HEADTOP = 0xff6b717bu;
static void rm_colours(void)
{
    rm_day = skin_day();
    RM_BG = 0xff000000u | skin_code_rgb(GRAPH_BG, 0);
    RM_LINE = 0xff000000u | skin_code_rgb(GRAPH_LINE, 0);
    RM_FRAME = 0xff000000u | skin_code_rgb(GRAPH_FRAME, 0);
    if (rm_day) {                                       /* faint lines: the light ground a little darker, as the dark set's */
        int k;
        RM_LINE = RM_FRAME = 0xff000000u;
        for (k = 0; k < 3; k++) {
            const int sh = 16 - 8 * k, c = (int)(RM_BG >> sh & 255);
            RM_LINE |= (uint32_t)(c * 90 / 100) << sh;
            RM_FRAME |= (uint32_t)(c * 72 / 100) << sh;
        }
    }
    RM_TAPE = rm_day ? 0x9c7a62u : 0x6b4a36u;
    RM_REEL = skin_code_rgb(0x2b3038u, 0);
    RM_HEADTOP = 0xff000000u | skin_code_rgb(0x6b717bu, 0);
}
static void rm_add(int x, int y, uint32_t rgb, float a)
{
    uint32_t *p, o;
    int k;
    if (x < 0 || y < 0 || x >= RM_W || y >= RM_H || a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    p = &rm_px[y * RM_W + x]; o = *p;
    for (k = 0; k < 3; k++) {                          /* additive light, clamped ([assetsday] DAY: blended toward rgb) */
        const int sh = 16 - 8 * k;
        int c = rm_day ? (int)((float)(o >> sh & 255) * (1.0f - a) + (float)(rgb >> sh & 255) * a + 0.5f)
                       : (int)(o >> sh & 255) + (int)((float)(rgb >> sh & 255) * a);
        if (c > 255) c = 255;
        o = (o & ~(255u << sh)) | (uint32_t)c << sh;
    }
    *p = o | 0xff000000u;
}
/* an AA line (distance to the segment, 1.2 px wide) inside the room rect */
static void rm_line(float ax, float ay, float bx, float by, uint32_t rgb, float a, int rx0, int ry0, int rx1, int ry1)
{
    int x0 = (int)floorf(fminf(ax, bx)) - 1, x1 = (int)ceilf(fmaxf(ax, bx)) + 1, y0 = (int)floorf(fminf(ay, by)) - 1, y1 = (int)ceilf(fmaxf(ay, by)) + 1, x, y;
    if (x0 < rx0) x0 = rx0;
    if (x1 > rx1) x1 = rx1;
    if (y0 < ry0) y0 = ry0;
    if (y1 > ry1) y1 = ry1;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) {
            const float d = seg_dist(x + 0.5f, y + 0.5f, ax, ay, bx, by), c = 1.1f - d;
            if (c > 0.0f) rm_add(x, y, rgb, a * (c > 1.0f ? 1.0f : c));
        }
}
/* a wavefront ring of radius r around (cx, cy), only inside the room */
static void rm_ring(float cx, float cy, float r, uint32_t rgb, float a, int rx0, int ry0, int rx1, int ry1)
{
    int y;
    if (r < 1.0f || a < 0.01f) return;
    for (y = ry0; y <= ry1; y++) {
        const float dy = y + 0.5f - cy, ri = r - 1.3f, ro = r + 1.3f;
        float xo, xi;
        int s, x;
        if (fabsf(dy) > ro) continue;
        xo = sqrtf(ro * ro - dy * dy);
        xi = fabsf(dy) < ri ? sqrtf(ri * ri - dy * dy) : 0.0f;
        for (s = -1; s <= 1; s += 2) {                 /* the left and right arc spans of this row */
            const int xa = (int)floorf(cx + (s < 0 ? -xo : xi)), xb = (int)ceilf(cx + (s < 0 ? -xi : xo));
            for (x = xa < rx0 ? rx0 : xa; x <= (xb > rx1 ? rx1 : xb); x++) {
                const float dx = x + 0.5f - cx, d = fabsf(sqrtf(dx * dx + dy * dy) - r), c = 1.0f - d / 1.3f;
                if (c > 0.0f) rm_add(x, y, rgb, a * c);
            }
        }
    }
}

static float an_buf_a[AN_N], an_buf_b[AN_N];

/* [fxpageanim] DELAY: a corridor seen from above (stock's graph lines); the source at the left, the far wall at the
 * right. Each hit's wavefront runs to the wall and back; every return past the source is one echo (the source
 * flashes), each FEEDBACK times dimmer and (HI CUT) a little softer. TIME = the round trip; times under 0.35 s are
 * shown slowed to 0.35 s (20 frames a second could not follow them). The last three hits, as the REVERB room. */
static void walk_corridor(fxpage_model_t *m, emit_fn emit, void *ectx, uint32_t rgb)
{
    const float *a = m->anim_a;
    const float time = a[0] > 0.35f ? a[0] : 0.35f, fb = an_clamp(a[1], 0.0f, 0.97f), cut = 1.0f - an_clamp(a[2], 0.0f, 1.0f);
    const int ry0 = (RM_H - 50) / 2, ry1 = ry0 + 49, rx0 = 6, rx1 = RM_W - 8;
    const float sx = rx0 + 12.0f, sy = (ry0 + ry1) * 0.5f, L = rx1 - sx;
    const uint32_t line = RM_FRAME & 0x00ffffffu, faint = RM_LINE & 0x00ffffffu;
    float flash = 0.0f;
    int i, k, x, y;
    rm_colours();
    for (i = 0; i < RM_W * RM_H; i++) rm_px[i] = RM_BG;
    for (x = rx0 + 24; x < rx1; x += 24) for (y = ry0 + 1; y < ry1; y++) rm_px[y * RM_W + x] = 0xff000000u | faint;   /* floor grid */
    for (x = rx0; x <= rx1; x++) { rm_px[ry0 * RM_W + x] = 0xff000000u | line; rm_px[ry1 * RM_W + x] = 0xff000000u | line; }   /* side walls */
    for (y = ry0; y <= ry1; y++) { rm_px[y * RM_W + rx1] = 0xff000000u | line; rm_px[y * RM_W + rx1 - 1] = 0xff000000u | line; rm_px[y * RM_W + rx0] = 0xff000000u | line; }
    rm_line(sx + 6, sy, (float)rx1 - 3, sy, rgb, m->anim_play ? 0.25f : 0.5f, rx0 + 1, ry0 + 1, rx1 - 2, ry1 - 1);   /* the path */
    if (m->anim_play)
        for (k = 0; k < 3; k++) {
            const float age = m->anim_tap[k], lv = an_clamp(m->anim_tap[3 + k], 0.0f, 1.0f);
            float d, within, px, br, w;
            int n;
            if (age < 0.0f || lv < 0.02f) continue;
            d = age * 2.0f * L / time;                  /* path travelled */
            n = (int)(d / (2.0f * L));                  /* returns so far = echoes heard */
            br = lv * powf(fb, (float)n);
            if (n > 0 && br < 0.03f) continue;
            within = d - n * 2.0f * L;
            px = within <= L ? sx + within : sx + 2.0f * L - within;
            w = 1.2f + n * 1.6f * cut;                  /* HI CUT: each echo a bit softer */
            if (n > 0 && within < 0.08f * L) flash = fmaxf(flash, br * (1.0f - within / (0.08f * L)));
            for (x = (int)(px - 3 * w); x <= (int)(px + 3 * w); x++) {
                const float e = (x + 0.5f - px) / w, al = br * expf(-e * e);
                if (al < 0.01f) continue;
                for (y = ry0 + 2; y <= ry1 - 2; y++) rm_add(x, y, rgb, al);
            }
        }
    for (y = (int)sy - 3; y <= (int)sy + 3; y++)       /* the source (flashes on each echo) */
        for (x = (int)sx - 3; x <= (int)sx + 3; x++) rm_px[y * RM_W + x] = 0xff000000u | rgb;
    if (flash > 0.02f)
        for (y = (int)sy - 7; y <= (int)sy + 7; y++)
            for (x = (int)sx - 7; x <= (int)sx + 7; x++) {
                const float dd = sqrtf((x - sx) * (x - sx) + (y - sy) * (y - sy));
                if (dd > 3.5f && dd < 7.5f) rm_add(x, y, rm_day ? rgb : 0xffffffu, flash * (1.0f - (dd - 3.5f) / 4.0f));
            }
    fxanim_dirty(&rm_img);
    fill(emit, ectx, FXCURVE_X, FXCURVE_Y, FXCURVE_W, FXCURVE_H, GRAPH_FRAME);
    blit(emit, ectx, &rm_img, FXCURVE_X + 1, FXCURVE_Y + 1, 100, 0);
}


/* [fxpageanim] REVERB: ripples (user 2026-12-08 picked them from three looks): each hit sends a train of rings out from
 * the centre to the grey circle of ROOM SIZE, fading with DECAY, brighter with TONE; several hits overlap. */
static void rm_frame(void)
{
    int i;
    rm_colours();
    for (i = 0; i < RM_W * RM_H; i++) rm_px[i] = RM_BG;
}
static void rm_show(emit_fn emit, void *ectx)
{
    fxanim_dirty(&rm_img);
    fill(emit, ectx, FXCURVE_X, FXCURVE_Y, FXCURVE_W, FXCURVE_H, GRAPH_FRAME);
    blit(emit, ectx, &rm_img, FXCURVE_X + 1, FXCURVE_Y + 1, 100, 0);
}
static void walk_ripples(fxpage_model_t *m, emit_fn emit, void *ectx, uint32_t rgb)
{
    const float *a = m->anim_a;
    const float size = an_clamp(a[0], 0.0f, 1.0f), decay = an_clamp(a[1], 0.0f, 1.0f), tone = an_clamp(a[4], 0.0f, 1.0f);
    const float cx = RM_W * 0.5f, cy = RM_H * 0.5f, maxr = 70.0f + 150.0f * size;
    const float life = 0.4f + 2.6f * decay, speed = maxr / (0.5f + 0.6f * size);
    int k, j;
    rm_frame();
    rm_ring(cx, cy, maxr, RM_LINE & 0x00ffffffu, 1.0f, 0, 0, RM_W - 1, RM_H - 1);   /* how far it reaches */
    if (!m->anim_play)
        for (j = 1; j <= 3; j++) rm_ring(cx, cy, maxr * j / 4.0f, rgb, 0.35f - 0.07f * j, 0, 0, RM_W - 1, RM_H - 1);
    else
        for (k = 0; k < 3; k++) {
            const float age = m->anim_tap[k], lv = an_clamp(m->anim_tap[3 + k], 0.0f, 1.0f);
            if (age < 0.0f || lv < 0.02f) continue;
            for (j = 0; j < 4; j++) {                  /* a train of rings, the later ones fainter (the decay) */
                const float t = age - j * 0.09f, r = t * speed;
                const float fade = expf(-age / life) * (1.0f - 0.2f * j) * (r > maxr ? expf(-(r - maxr) / 25.0f) : 1.0f);
                if (t > 0.0f && fade > 0.02f) rm_ring(cx, cy, r, rgb, lv * (0.5f + 0.5f * tone) * fade, 0, 0, RM_W - 1, RM_H - 1);
            }
        }
    for (j = -3; j <= 3; j++) for (k = -3; k <= 3; k++) rm_px[((int)cy + j) * RM_W + (int)cx + k] = 0xff000000u | rgb;
    rm_show(emit, ectx);
}


/* [fxpageanim] TAPE ECHO: a tape loop (user 2026-12-08 picked it from three looks). Two reels, the tape, REC and PLAY
 * heads. Each hit is written at REC as a mark the tape carries to PLAY (the echo: the PLAY head lights); FEEDBACK
 * writes the next, dimmer copy at REC one TIME later; a heard mark fades on round the loop. FLUTTER wobbles the tape,
 * DRIVE makes the marks fatter and fuzzier, TONE their brightness; the reels turn at the tape speed. Everything
 * anti-aliased (sub-pixel tape, round reels). anim_a: 0 TIME s, 1 FEEDBACK, 2 FLUTTER, 3 DRIVE, 4 TONE;
 * anim_tap[0..2] hit ages (s, < 0 none), [3..5] their levels. */
static void rm_disc(float cx, float cy, float r, uint32_t rgb)
{
    int x, y;
    for (y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++)
        for (x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            const float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy)), c = r + 0.5f - d;
            uint32_t o, n = 0xff000000u;
            int k;
            if (c <= 0.0f || x < 0 || y < 0 || x >= RM_W || y >= RM_H) continue;
            if (c >= 1.0f) { rm_px[y * RM_W + x] = rgb | 0xff000000u; continue; }
            o = rm_px[y * RM_W + x];                   /* the edge: blended over what is there */
            for (k = 0; k < 3; k++) { const int sh = 16 - 8 * k; n |= (uint32_t)((float)(o >> sh & 255) * (1 - c) + (float)(rgb >> sh & 255) * c + 0.5f) << sh; }
            rm_px[y * RM_W + x] = n;
        }
}
static void rm_reel(float cx, float cy, float r, float rot)
{
    int i;
    rm_disc(cx, cy, r, RM_FRAME & 0xffffffu);
    rm_disc(cx, cy, r - 2.0f, RM_REEL);
    for (i = 0; i < 3; i++) {
        const float a = rot + i * 2.0943951f;
        rm_disc(cx + cosf(a) * r * 0.55f, cy + sinf(a) * r * 0.55f, r * 0.21f, RM_BG & 0xffffffu);
    }
    rm_disc(cx, cy, r * 0.17f, RM_FRAME & 0xffffffu);
}
/* a horizontal band centred on y (float), half height h, anti-aliased top and bottom, light added */
static void rm_band(int x, float y, float h, uint32_t rgb, float a)
{
    int yy;
    for (yy = (int)floorf(y - h - 1.0f); yy <= (int)ceilf(y + h + 1.0f); yy++) {
        const float c = h + 0.5f - fabsf(yy + 0.5f - y);
        if (c > 0.0f) rm_add(x, yy, rgb, a * (c > 1.0f ? 1.0f : c));
    }
}
static void walk_tape(fxpage_model_t *m, emit_fn emit, void *ectx, uint32_t rgb)
{
    const float *a = m->anim_a;
    const float time = a[0] > 0.3f ? a[0] : 0.3f, fb = an_clamp(a[1], 0.0f, 0.97f), flut = an_clamp(a[2], 0.0f, 1.0f);
    const float drive = an_clamp(a[3], 0.0f, 1.0f), tone = an_clamp(a[4], 0.0f, 1.0f);
    const float r = 30.0f, lx = 44.0f, rx = RM_W - 44.0f, cy = RM_H * 0.5f + 4.0f, top = cy - r + 1.5f, bot = cy + r - 1.5f;
    const float recx = lx + 70.0f, playx = recx + 170.0f, run = rx - lx;
    const float speed = (playx - recx) / time, t = m->anim_play ? m->anim_t : 0.0f, rot = t * speed / (r - 3.0f);
    const uint32_t tape = RM_TAPE, head = RM_FRAME & 0xffffffu;
    float playGlow = 0.0f;
    int i, k, x, y;
    rm_frame();
    for (x = (int)lx; x <= (int)rx; x++) {             /* the tape: two runs, 3 px, FLUTTER a gentle sub-pixel wobble */
        const float w = flut * 1.6f * sinf(x * 0.08f + t * 8.0f) * (m->anim_play ? 1.0f : 0.0f);
        rm_band(x, top + w, 1.5f, tape, 1.0f);
        rm_band(x, bot - w, 1.5f, tape, 1.0f);
    }
    rm_reel(lx, cy, r - 2.0f, -rot);
    rm_reel(rx, cy, r - 2.0f, -rot);
    for (i = 0; i < 2; i++) {                          /* REC / PLAY heads just under the top run */
        const int hx = (int)(i ? playx : recx);
        for (y = (int)top + 4; y <= (int)top + 11; y++) for (x = hx - 8; x <= hx + 8; x++) rm_px[y * RM_W + x] = 0xff000000u | head;
        for (x = hx - 8; x <= hx + 8; x++) rm_px[((int)top + 4) * RM_W + x] = RM_HEADTOP;   /* a lighter top edge */
    }
    if (m->anim_play)
        for (k = 0; k < 3; k++) {
            const float age = m->anim_tap[k], lv = an_clamp(m->anim_tap[3 + k], 0.0f, 1.0f);
            int e;
            if (age < 0.0f || lv < 0.02f) continue;
            for (e = 0; e < 12; e++) {                 /* copy e: written at REC e TIMEs after the hit (FEEDBACK) */
                const float since = age - e * time, br0 = lv * powf(fb, (float)e) * (0.6f + 0.4f * tone);
                float sl, px, py, br, core, glow;
                int onTop;
                if (since < 0.0f || br0 < 0.03f) continue;
                sl = since * speed;
                br = br0;
                if (sl > playx - recx) br *= 0.6f * (1.0f - (sl - (playx - recx)) / (2.0f * run - (playx - recx)));   /* heard: fading on */
                if (br < 0.02f) continue;
                if (recx + sl <= rx) { px = recx + sl; py = top; onTop = 1; }
                else if (recx + sl <= rx + run) { px = rx - (recx + sl - rx); py = bot; onTop = 0; }   /* round the reel, back along the bottom */
                else continue;
                if (onTop && fabsf(px - playx) < 8.0f) playGlow = fmaxf(playGlow, br0);
                core = 1.6f + drive * 2.4f + e * 0.35f;   /* DRIVE: fatter, fuzzier marks */
                glow = core * 3.0f;
                for (x = (int)(px - glow * 2.0f); x <= (int)(px + glow * 2.0f); x++) {
                    const float ex = x + 0.5f - px;
                    const float w = flut * 1.6f * sinf(x * 0.08f + t * 8.0f) * (onTop ? 1.0f : -1.0f);
                    const float c = expf(-(ex * ex) / (core * core)), g = expf(-(ex * ex) / (glow * glow));
                    if (g * br > 0.01f) rm_band(x, py + w, 6.0f, rgb, 0.35f * g * br);   /* the soft glow around it */
                    if (c * br > 0.01f) rm_band(x, py + w, 2.5f, rgb, c * br);           /* the mark on the tape */
                }
            }
        }
    if (playGlow > 0.02f)                              /* the PLAY head lights as an echo plays */
        for (y = (int)top + 4; y <= (int)top + 11; y++) for (x = (int)playx - 8; x <= (int)playx + 8; x++) rm_add(x, y, rgb, 0.85f * playGlow);
    rm_show(emit, ectx);
    {   /* the head labels under the heads, in stock's caption grey */
        const int ly = FXCURVE_Y + 1 + (int)top + 25;
        text(emit, ectx, "REC", FXCURVE_X + 1 + (int)recx - 20, ly, 40, 14, BTN_SIZE, BTN_XS, 1, CAP_RGB);
        text(emit, ectx, "PLAY", FXCURVE_X + 1 + (int)playx - 20, ly, 40, 14, BTN_SIZE, BTN_XS, 1, CAP_RGB);
    }
}

static void mbar(emit_fn emit, void *ectx, int x, int top, int h, float db, float hold);
static void pic(emit_fn emit, void *ectx, const char *name, int x, int y);
/* [fxpageanim] TRANSIENT: the track's level over the last frames (fill + line, scrolling left), each hit's shaping as
 * a marker over the trace (up, white = attack boosted; down, dim = cut); IN / OUT meters as the COMPRESSOR's */
static void walk_transient(fxpage_model_t *m, emit_fn emit, void *ectx, uint32_t rgb, uint32_t dim)
{
    const int X = FXCURVE_X, W = FXCURVE_W, Y = FXCURVE_Y, H = FXCURVE_H, MW = 74;   /* MW: the meters' strip (right) */
    const int N = W - 2 - MW;
    float *A = an_buf_a;
    int i, k;
    an_box(emit, ectx, 1);
    for (k = 1; k < 4; k++) fill(emit, ectx, X + 1 + k * N / 4, Y + 1, 1, H - 2, GRAPH_LINE);
    fill(emit, ectx, X + 1, Y + H / 2, N, 1, GRAPH_LINE);
    fill(emit, ectx, X + 1 + N, Y + 1, 1, H - 2, GRAPH_FRAME);                 /* the meters' strip */
    an_cols = N;
    if (m->anim_play && m->anim_hn > 1) {
        for (i = 0; i < N; i++) {                      /* the trace: sample k across the box, linear between */
            const float f = (float)i / (N - 1) * (FXANIM_HN - 1);
            const int k0 = (int)f, k1 = k0 + 1 < FXANIM_HN ? k0 + 1 : k0;
            const float u = f - k0, lv = m->anim_hl[k0] * (1 - u) + m->anim_hl[k1] * u;
            A[i] = 0.94f - 0.86f * an_clamp(lv, 0.0f, 1.0f);
        }
        an_under(emit, ectx, A, rgb, 26);
        an_line(emit, ectx, A, rgb, 2.0f);
        for (k = 1; k < FXANIM_HN; k++) {              /* the shaping of each hit */
            const float g = m->anim_hg[k];
            const int cx = X + 1 + (int)((float)k / (FXANIM_HN - 1) * (N - 1));
            const int top = (int)(Y + 4 + (0.94f - 0.86f * an_clamp(m->anim_hl[k], 0.0f, 1.0f)) * (H - 8));
            int hgt;
            if (fabsf(g) < 0.08f || fabsf(m->anim_hg[k - 1]) >= fabsf(g)) continue;   /* the peak of each shaping only */
            hgt = (int)(fabsf(g) * 22.0f);
            if (top + 2 + hgt > Y + H - 3) hgt = Y + H - 3 - top - 2;
            if (hgt <= 0) continue;
            if (g > 0) { fill(emit, ectx, cx - 1, top + 2, 3, hgt, 0xffffffffu); fill(emit, ectx, cx - 3, top + 2, 7, 2, 0xffffffffu); }
            else fill(emit, ectx, cx - 1, top + 2, 3, hgt, 0xff000000u | dim);
        }
    } else {                                           /* stopped: the shape the settings give one hit */
        const float att = an_clamp(m->anim_a[0], -1.0f, 1.0f), sus = an_clamp(m->anim_a[1], -1.0f, 1.0f);
        for (i = 0; i < N; i++) {
            const float x = (float)i / (N - 1);
            const float env = x < 0.04f ? x / 0.04f : expf(-(x - 0.04f) / (0.25f * (1.0f + 0.8f * sus)));
            const float g = x < 0.12f ? 1.0f + 0.5f * att : 1.0f;
            A[i] = 0.94f - 0.86f * an_clamp(env * g / 1.5f, 0.0f, 1.0f);
        }
        an_under(emit, ectx, A, rgb, 26);
        an_line(emit, ectx, A, rgb, 2.0f);
    }
    an_cols = 0;
    {   /* IN / OUT: stock's meter bars (the COMPRESSOR's colours, peak hold), inside the box so they redraw with it */
        const int mx = X + 1 + N + 1, top = Y + 18, h = H - 24;
        text(emit, ectx, "IN", mx + 4, Y + 14, 30, 14, BTN_SIZE, BTN_XS, 1, CAP_RGB);
        text(emit, ectx, "OUT", mx + 36, Y + 14, 34, 14, BTN_SIZE, BTN_XS, 1, CAP_RGB);
        mbar(emit, ectx, mx + 12, top, h, m->anim_play ? m->anim_in_db[0] : -240.0f, m->anim_play ? m->anim_in_hold[0] : -240.0f);
        mbar(emit, ectx, mx + 19, top, h, m->anim_play ? m->anim_in_db[1] : -240.0f, m->anim_play ? m->anim_in_hold[1] : -240.0f);
        mbar(emit, ectx, mx + 46, top, h, m->anim_play ? m->anim_out_db[0] : -240.0f, m->anim_play ? m->anim_out_hold[0] : -240.0f);
        mbar(emit, ectx, mx + 53, top, h, m->anim_play ? m->anim_out_db[1] : -240.0f, m->anim_play ? m->anim_out_hold[1] : -240.0f);
    }
}
static void walk_anim(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t rgb = track_color(m) & 0x00ffffffu;
    const uint32_t dim = ((rgb >> 17 & 0x7f) << 16) | ((rgb >> 9 & 0x7f) << 8) | (rgb >> 1 & 0x7f);
    const int X = FXCURVE_X, W = FXCURVE_W, N = W - 2, Y = FXCURVE_Y, H = FXCURVE_H;
    const float ph = m->anim_play ? m->anim_ph : 0.0f, t = m->anim_play ? m->anim_t : 0.0f;
    const float *a = m->anim_a, level = m->anim_play ? an_clamp(m->anim_a[5], 0.0f, 1.0f) : 0.0f;
    const float TAU = 6.2831853f;
    float *A = an_buf_a, *B = an_buf_b;
    int i, k;
    switch (m->anim_kind) {
    case FXA_MOD:
        if (m->anim_sub == 0) {                        /* CHORUS: two voices wobbling against each other */
            const float depth = 0.08f + 0.34f * an_clamp(a[0], 0.0f, 1.0f), off = a[1] >= 0 ? a[1] : 0.25f;
            an_box(emit, ectx, 4);
            fill(emit, ectx, X + 1, Y + H / 2, W - 2, 1, GRAPH_LINE);
            for (i = 0; i < N; i++) {
                const float x = (float)i / (N - 1);
                A[i] = 0.5f - depth * sinf(TAU * (x * 1.5f + ph));
                B[i] = 0.5f - depth * sinf(TAU * (x * 1.5f + ph + off));
            }
            an_line(emit, ectx, B, dim, 2.0f);
            an_line(emit, ectx, A, rgb, 2.0f);
        } else if (m->anim_sub == 1) {                 /* FLANGER: comb teeth sliding with the LFO */
            const float sweep = 0.5f + 0.5f * sinf(TAU * ph) * an_clamp(a[0], 0.0f, 1.0f);
            const float teeth = 3.0f + 7.0f * sweep, sharp = 1.0f + 5.0f * an_clamp(a[2], 0.0f, 1.0f);
            an_box(emit, ectx, 4);
            for (i = 0; i < N; i++) {
                const float x = (float)i / (N - 1);
                const float c = 0.5f + 0.5f * cosf(TAU * x * teeth);      /* 1 = peak, 0 = notch */
                A[i] = 0.1f + 0.8f * (1.0f - powf(c, 1.0f / sharp));
            }
            an_under(emit, ectx, A, rgb, 22);
            an_line(emit, ectx, A, rgb, 2.0f);
        } else {                                       /* PHASER: notches sweeping across the band */
            const float sweep = 0.5f + 0.5f * sinf(TAU * ph) * an_clamp(a[0], 0.0f, 1.0f);
            const float c0 = 0.15f + 0.5f * sweep, q = 0.035f + 0.02f * (1.0f - an_clamp(a[2], 0.0f, 1.0f));
            an_box(emit, ectx, 4);
            for (i = 0; i < N; i++) {
                const float x = (float)i / (N - 1);
                float d = 0.0f;
                for (k = 0; k < 3; k++) {
                    const float c = c0 + k * 0.18f, e = (x - c) / q;
                    d += expf(-e * e);
                }
                A[i] = 0.12f + 0.76f * an_clamp(d, 0.0f, 1.0f);
            }
            an_under(emit, ectx, A, rgb, 22);
            an_line(emit, ectx, A, rgb, 2.0f);
        }
        break;
    case FXA_DELAY:                                    /* a corridor: the sound to the far wall and back = the echoes */
        walk_corridor(m, emit, ectx, rgb);
        break;
    case FXA_TAPE:                                     /* the tape loop */
        walk_tape(m, emit, ectx, rgb);
        break;
    case FXA_REVERB:                                   /* ripples from the hit */
        walk_ripples(m, emit, ectx, rgb);
        break;
    case FXA_RINGMOD: {                                /* the carrier, swept by the LFO, scrolling */
        const float cyc = 3.0f + 12.0f * an_clamp(a[0], 0.0f, 1.0f);
        const float sw = 1.0f + 0.5f * an_clamp(a[1], 0.0f, 1.0f) * sinf(TAU * ph);
        an_box(emit, ectx, 4);
        fill(emit, ectx, X + 1, Y + H / 2, W - 2, 1, GRAPH_LINE);
        for (i = 0; i < N; i++) {
            const float x = (float)i / (N - 1);
            A[i] = 0.5f - 0.42f * sinf(TAU * (x * cyc * sw - t * 0.7f));
        }
        an_line(emit, ectx, A, rgb, 2.0f);
        break;
    }
    case FXA_DIST: {                                   /* transfer curve in -> out; a dot at the level going in */
        const float drive = 1.0f + 24.0f * an_clamp(a[0], 0.0f, 1.0f), norm = tanhf(drive);
        an_box(emit, ectx, 4);
        fill(emit, ectx, X + 1, Y + H / 2, W - 2, 1, GRAPH_LINE);
        for (i = 0; i < N; i++) {
            const float x = 2.0f * i / (N - 1) - 1.0f;
            B[i] = 0.5f - 0.5f * x;                                      /* clean: the diagonal */
            A[i] = 0.5f - 0.5f * tanhf(drive * x) / norm;
        }
        an_line(emit, ectx, B, GRAPH_LINE & 0x00ffffffu, 1.0f);
        an_line(emit, ectx, A, rgb, 2.0f);
        if (level > 0.005f) {
            const int c = (int)((0.5f + 0.5f * level) * (N - 1));
            const int y = (int)(FXCURVE_Y + 4.0f + A[c] * (FXCURVE_H - 8.0f) + 0.5f);
            fill(emit, ectx, X - 3 + c, y - 4, 9, 9, 0xffffffffu);
            fill(emit, ectx, X - 2 + c, y - 3, 7, 7, 0xff000000u | rgb);
        }
        break;
    }
    case FXA_AUTOWAH: {                                /* the band-pass peak, following the envelope */
        const float c = 0.08f + 0.84f * an_clamp(m->anim_play ? m->anim_live : a[4], 0.0f, 1.0f);
        const float q = 0.03f + 0.09f * (1.0f - an_clamp(a[0], 0.0f, 1.0f));
        an_box(emit, ectx, 4);
        for (i = 0; i < N; i++) {
            const float x = (float)i / (N - 1), e = (x - c) / q;
            A[i] = 0.88f - 0.76f * expf(-e * e);
        }
        an_under(emit, ectx, A, rgb, 22);
        an_line(emit, ectx, A, rgb, 2.0f);
        break;
    }
    case FXA_TRANSIENT:                                /* the level trace + each hit's shaping; IN / OUT meters */
        walk_transient(m, emit, ectx, rgb, dim);
        break;
    default: break;
    }
}

/* SHIFT marker (stock's SYNC idiom without the button body, so it does not look tappable): indicator bar + text.
 * [uipolish] in the header row, right-aligned next to the header's buttons (73 px slot, 4 px gap): left of SELECT FX,
 * or left of FREEZE TO PATTERN / the bus page's MASTER | SEND; the graph column below keeps x 330 .. 782 (C5) */
static int shift_mx(const fxpage_model_t *m) { return m->freeze_btn || m->bus ? 479 - 4 - 73 : 633 - 4 - 73; }
static void walk_shift(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    const int x = shift_mx(m);
    if (!m->shift_layer) return;
    skin_sliced("p0021_indicator", m->shift_layer == 2 ? "on" : "off", x + 9, 121, 54, 4, emit, ectx);
    text(emit, ectx, "SHIFT", x, HDR_BASE, 73, 14, BTN_SIZE, BTN_XS, 1, m->shift_layer == 2 ? SHIFT_ON : MARK_RGB);
}

static void knob_dots(fxpage_model_t *m, const fxknob_t *k, int x0, int y0, emit_fn emit, void *ectx)
{
    if (k->shift_dot)                                          /* under the knob: this position has a SHIFT parameter */
        blit(emit, ectx, skin_picture("p0161_gendot"), x0 + 33, y0 + 92, 100, m->shift_layer == 2 ? 0 : BTN_RGB);   /* [uipolish] was 45 %: invisible */
    if (k->locked) {                                           /* above right of the ring: the held step locks it */
        fill(emit, ectx, x0 + 62, y0 + 23, 3, 5, RED_LABEL);
        fill(emit, ectx, x0 + 61, y0 + 24, 5, 3, RED_LABEL);
    }
}

/* ---- [fxstock2] stock's page controls, list popup, compressor meters, ducker graph ---- */
#define BRACKET_RGB 0xff25292du                               /* LO-FI bracket (stock_lofi.png) */
#define C004 0xff293842u
#define C011 0xffffffffu
#define C034 0xff313842u
#define C162 0xffbdbec6u
#define C132 0xff293039u
#define C083 0xff474e5du
#define LIST_RGB 0xffced3deu                                  /* text_021 1nrm */
#define LIST_SLC 0xff427da5u                                  /* text_021 2slc (the set value) */

static void pic(emit_fn emit, void *ectx, const char *name, int x, int y) { blit(emit, ectx, skin_picture(name), x, y, 100, 0); }

/* a box: button body, its caption picture, the value field and the value picture (or text).
 * [uipolish] value pictures at y 223 (stock's ink rows 225..234; we drew them 2 px high); text stands in for a missing
 * picture with the pictures' look: caption size 12 grey, ink rows 196..204 (p5169_type at 195 + 1); value
 * (size 14) 189,190,198, ink rows 225..234; both centred in the box as stock centres its pictures */
#define BOX_CAP_BASE 205
#define BOX_VAL_BASE 235
#define BOX_VAL_SIZE 14
static void box(emit_fn emit, void *ectx, int bx, int bw, const char *caption, int cx, const char *val, const char *val_text, int vx)
{
    skin_sliced("p5101_fxgenbtn", "1nrm", bx, 184, bw, 71, emit, ectx);
    pic(emit, ectx, caption, cx, 195);
    skin_sliced("p0025_parambase", NULL, bx + 6, 215, 138, 26, emit, ectx);
    if (val && skin_picture(val)) pic(emit, ectx, val, vx, 223);
    else text(emit, ectx, val_text, bx + 6, BOX_VAL_BASE, 138, 16, BOX_VAL_SIZE, BTN_XS, 1, BTN_RGB);
}
static void box_text(emit_fn emit, void *ectx, int bx, const char *caption, const char *value)   /* [uipolish] FXCTL_LIST */
{
    skin_sliced("p5101_fxgenbtn", "1nrm", bx, 184, 150, 71, emit, ectx);
    text(emit, ectx, caption, bx + 6, BOX_CAP_BASE, 138, 14, BTN_SIZE, BTN_XS, 1, CAP_RGB);
    skin_sliced("p0025_parambase", NULL, bx + 6, 215, 138, 26, emit, ectx);
    text(emit, ectx, value, bx + 10, BOX_VAL_BASE, 130, 16, BOX_VAL_SIZE, BTN_XS, 1, BTN_RGB);
}
#define LOFI_TEX_X 633                                          /* [lofidust] */
static int list_x(const fxpage_model_t *m, int i) { return (m->has_sync ? 94 : 17) + i * 154; }

/* a pair of radio buttons (left / right pictures), indicators above, label pictures; y0 = button top, h its height */
static void pair(emit_fn emit, void *ectx, const char *lb, const char *rb, int x, int y0, int h, int iy, int ly,
                 const char *ll, const char *rl, int lon, int ron)
{
    skin_sliced(lb, "1nrm", x, y0, 73, h, emit, ectx);
    skin_sliced(rb, "1nrm", x + 73, y0, 73, h, emit, ectx);
    skin_sliced("p0022_indicatorl", lon ? "on" : "off", x + 9, iy, 61, 4, emit, ectx);
    skin_sliced("p0024_indicatorr", ron ? "on" : "off", x + 76, iy, 61, 4, emit, ectx);
    pic(emit, ectx, ll, x + 2, ly);
    pic(emit, ectx, rl, x + 75, ly);
}

/* COMPRESSOR meter scale (stock, emulator: THRESHOLD 0 / -10 / -52 dB -> marker rows 298 / 310 / 363): 1.25 px a dB,
 * 0 dB at row 298, bars 284 .. 364 */
static int meter_y(float db)
{
    float y = 298.0f - db * 1.25f;
    if (y < 284.0f) y = 284.0f;
    if (y > 365.0f) y = 365.0f;
    return (int)(y + 0.5f);
}

/* one bar: base c034, then the lit part from the bottom to the level, coloured by height (stock: green c031 at the
 * bottom through yellow c032 to orange / red c033 at the top, measured row by row in the emulator) */
static uint32_t meter_rgb(int y)
{
    const float t = (365.0f - (float)y) / 81.0f;                /* 0 bottom .. 1 top */
    float r, g, b;
    if (t < 0.684f) { const float u = t / 0.684f; r = 41 + u * (254 - 41); g = 207 + u * (254 - 207); b = 105 * (1 - u); }   /* 2ccf69 -> fefe00 */
    else { const float u = (t - 0.684f) / 0.316f; r = 255; g = 254 - u * (254 - 120); b = 0; }                                /* -> ff7800 */
    return 0xff000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

static void bar(emit_fn emit, void *ectx, int x, int w, float db, float hold)
{
    int y;
    const int top = db > -200.0f ? meter_y(db) : 366;
    fill(emit, ectx, x, 284, w, 81, C034);
    for (y = top; y < 365; y++) fill(emit, ectx, x, y, w, 1, meter_rgb(y));
    if (hold > -200.0f) { const int hy = meter_y(hold); fill(emit, ectx, x, hy, w, 2, meter_rgb(hy)); }   /* peak hold 2 dot */
}
/* [fxpageanim] a stock meter bar of any height: the 81 px bar's scale (0 dB 14 px down, 1.25 px a dB) and colours,
 * stretched to h; peak hold 2 px; white 0 dB tick */
static void mbar(emit_fn emit, void *ectx, int x, int top, int h, float db, float hold)
{
    const float k = (float)h / 81.0f;
    int y, lvl, hy;
    fill(emit, ectx, x, top, 4, h, C034);
    lvl = db > -200.0f ? (int)(top + (meter_y(db) - 284) * k + 0.5f) : top + h;
    for (y = lvl; y < top + h; y++) fill(emit, ectx, x, y, 4, 1, meter_rgb(284 + (int)((y - top) / k)));
    if (hold > -200.0f) { hy = (int)(top + (meter_y(hold) - 284) * k + 0.5f); fill(emit, ectx, x, hy, 4, 2, meter_rgb(284 + (int)((hy - top) / k))); }
    fill(emit, ectx, x - 2, (int)(top + 14 * k), 8, 1, C004);
}

static void walk_meters(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    int gy, ty, oy;
    pic(emit, ectx, "p5184_in", 447, 264);
    pic(emit, ectx, "p5185_gr", 516, 264);
    pic(emit, ectx, "p5186_out", 584, 264);
    bar(emit, ectx, 463, 4, m->m_in[0], m->m_hold_in[0]);
    bar(emit, ectx, 470, 4, m->m_in[1], m->m_hold_in[1]);
    bar(emit, ectx, 601, 4, m->m_out[0], m->m_hold_out[0]);
    bar(emit, ectx, 608, 4, m->m_out[1], m->m_hold_out[1]);
    fill(emit, ectx, 532, 284, 11, 81, C034);                   /* GR: c162 from the 0 dB row down */
    gy = meter_y(m->m_gr);
    if (gy > 298) fill(emit, ectx, 532, 298, 11, gy - 298, C162);
    fill(emit, ectx, 463, 282, 4, 1, C011); fill(emit, ectx, 470, 282, 4, 1, C011); fill(emit, ectx, 532, 282, 11, 1, C011);
    fill(emit, ectx, 601, 282, 4, 1, C011); fill(emit, ectx, 608, 282, 4, 1, C011);
    fill(emit, ectx, 463, 366, 4, 1, C011); fill(emit, ectx, 470, 366, 4, 1, C011); fill(emit, ectx, 532, 366, 11, 1, C011);
    fill(emit, ectx, 601, 366, 4, 1, C011); fill(emit, ectx, 608, 366, 4, 1, C011);
    fill(emit, ectx, 457, 298, 4, 1, C004); fill(emit, ectx, 476, 298, 4, 1, C004);   /* 0 dB marks */
    fill(emit, ectx, 526, 298, 4, 1, C004); fill(emit, ectx, 545, 298, 4, 1, C004);
    fill(emit, ectx, 595, 298, 4, 1, C004); fill(emit, ectx, 614, 298, 4, 1, C004);
    ty = meter_y(m->thr_db);                                    /* threshold marker on IN: white 2 rows over black */
    fill(emit, ectx, 460, ty + 2, 17, 1, 0xff000000u);
    fill(emit, ectx, 460, ty, 17, 2, C011);
    if (m->ctl == FXCTL_LIM) {                                  /* [unitfix3] LIMITER: the CEILING on OUT, like the threshold */
        oy = meter_y(m->gain_db);
        fill(emit, ectx, 598, oy + 2, 17, 1, 0xff000000u);
        fill(emit, ectx, 598, oy, 17, 2, C011);
        return;
    }
    /* make-up gain marker on OUT (stock, emulator: GAIN 0 / 10 / 50 dB -> centre rows 324 / 316 / 285) */
    oy = (int)(324.0f - m->gain_db * 0.78f + 0.5f);
    pic(emit, ectx, "p1005_guagechecker", 612, oy - 4);
}

/* [uipolish] the scale numbers in stock's grey (c005 90,105,115: the pictures are white, stock tints them) */
static void num(emit_fn emit, void *ectx, const char *name, int x, int y) { blit(emit, ectx, skin_picture(name), x, y, 100, CAP_RGB); }

/* [uipolish] A17: the envelope as one AA polyline (exact attack peak: DEPTH 100 reaches the 100 row), stock's 2 px
 * solid line (level 0 = rows 263-264 as stock_ducker.png, level 1 = rows 367-368: 2 px above the frame) */
static void walk_duck_graph(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static float xs[FXDUCK_PTS], ys[FXDUCK_PTS];
    const uint32_t rgb = track_color(m) & 0x00ffffffu;
    int i, n = m->duck_n < FXDUCK_PTS ? m->duck_n : FXDUCK_PTS;
    fill(emit, ectx, 120, 261, 663, 111, C083);                 /* frame (c083), inside c001 */
    fill(emit, ectx, 121, 262, 661, 109, GRAPH_BG);
    fill(emit, ectx, 121, 316, 661, 1, C132);                   /* the 50 line */
    num(emit, ectx, "p0131_scalenum0", 113, 258);               /* 0, 50, 100 */
    num(emit, ectx, "p0136_scalenum5", 104, 312); num(emit, ectx, "p0131_scalenum0", 110, 312);
    num(emit, ectx, "p0132_scalenum1", 98, 367); num(emit, ectx, "p0131_scalenum0", 104, 367); num(emit, ectx, "p0131_scalenum0", 110, 367);
    for (i = 0; i < n; i++) { xs[i] = FXDUCK_X0 + m->duck_x[i] + 0.5f; ys[i] = 264.0f + m->duck_l[i] * 104.0f; }
    stroke(emit, ectx, xs, ys, n, 2.0f, rgb, 121, 781, 262, 370);
}

static void decide614(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    const fxpage_model_t *m = vctx;
    static char padno[24];
    const char *k = p->key;
    (void)path;
    if (p->kind == P_REF) { ch->show = 0; return; }
    if (PM_HAS(k, "p5171_sourcetrigger") || !strcmp(k, "ds_1_c004")) return;
    if (m->src_track >= 1 && m->src_track <= 16) {
        if (PM_HAS(k, "p0222_padindicator")) { ch->tint = m->src_color; return; }
        if (PM_HAS(k, "p0223_padno1")) { snprintf(padno, sizeof padno, "p%04d_padno%d", 222 + m->src_track, m->src_track); ch->pic = padno; return; }
    }
    ch->show = 0;
}

static void walk_ctl(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    switch (m->ctl) {
    case FXCTL_EQ:
        box(emit, ectx, 17, 150, "p5167_f1type", 26, m->box1, m->box1_text, 24);
        box(emit, ectx, 171, 150, "p5168_f2type", 180, m->box2, m->box2_text, 178);
        break;
    case FXCTL_MMF:
        box(emit, ectx, 17, 150, "p5169_type", 26, m->box1, m->box1_text, 24);
        pic(emit, ectx, "p5176_slope", 222, 180);
        fill(emit, ectx, 172, 185, 50, 1, C004); fill(emit, ectx, 266, 185, 50, 1, C004);
        pair(emit, ectx, "p5108_fxradiobtnml", "p5109_fxradiobtnmr", 171, 194, 61, 200, 208, "p5178_12db", "p5179_24db", m->sel_a, m->sel_b);
        break;
    case FXCTL_LOFI:
        box(emit, ectx, 17, 150, "p5177_filtertype", 26, m->box1, m->box1_text, 24);
        pair(emit, ectx, "p5106_fxradiobtnll", "p5107_fxradiobtnlr", 171, 184, 71, 190, 203, "p5174_pre", "p5175_post", m->sel_a, m->sel_b);
        fill(emit, ectx, 318, 217, 289, 1, BRACKET_RGB);         /* bracket to CUT OFF / RESONANCE (stock_lofi.png) */
        fill(emit, ectx, 468, 218, 1, 63, BRACKET_RGB);
        fill(emit, ectx, 606, 218, 1, 63, BRACKET_RGB);
        box_text(emit, ectx, LOFI_TEX_X, "TEXTURE", m->box2_text);   /* [lofidust] ours: SELECT FX's column */
        break;
    case FXCTL_COMP:
        pair(emit, ectx, "p5106_fxradiobtnll", "p5107_fxradiobtnlr", 94, 184, 71, 190, 203, "p5181_peak", "p5182_rms", m->sel_a, m->sel_b);
        skin_sliced("p5101_fxgenbtn", "1nrm", 244, 184, 73, 71, emit, ectx);
        skin_sliced("p0021_indicator", m->sel_c ? "on" : "off", 253, 190, 54, 4, emit, ectx);
        pic(emit, ectx, "p5183_knee", 246, 203);
        walk_meters(m, emit, ectx);
        break;
    case FXCTL_LIM: walk_meters(m, emit, ectx); break;         /* [unitfix3] */
    case FXCTL_DUCK: {
        box(emit, ectx, 94, 150, "p5170_source", 103, m->box1, m->box1_text, 122);
        skin_walk("614", 0, 0, decide614, m, emit, ectx);       /* SOURCE TRIGGER caption, line, the source's box */
        if (m->src_lit && m->src_track >= 1) {                   /* ours: a trigger of the source (stock shows none) */
            fill(emit, ectx, 37, 298, 34, 2, 0xffffffffu); fill(emit, ectx, 37, 330, 34, 2, 0xffffffffu);
            fill(emit, ectx, 37, 300, 2, 30, 0xffffffffu); fill(emit, ectx, 69, 300, 2, 30, 0xffffffffu);
        }
        walk_duck_graph(m, emit, ectx);
        break;
    }
    case FXCTL_LIST: {                                          /* [uipolish] */
        int i;
        for (i = 0; i < m->n_list && i < FXLIST_MAX; i++) box_text(emit, ectx, list_x(m, i), m->list[i].caption, m->list[i].value);
        break;
    }
    default: break;
    }
}

/* list popup (stock FX TYPE / SOURCE TRACK: emulator 2026-11-26): box 110 .. 690 centred on row 240, title bar
 * c(49,73,90) 36 px, rows of 28 px from x 113 (562 wide, p0411_genlist), 14 rows at most with a scrollbar at 680,
 * the cursor row lit (2slc, black text), the set value in blue (text_021 2slc); the page behind veiled to 20 %. */
void fxpage_pop_walk(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    if (sp16_offscreen) return;                                                  /* [pushpage] Push has its own list browser */
    int i;
    const int vis = m->pop_n < 14 ? m->pop_n : 14, h = 38 + vis * 28 + 2, y0 = 240 - h / 2, ry = y0 + 38;
    if (!m->pop_open) return;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xcc000000u);
    fill(emit, ectx, 110, y0, 580, h, 0xff31495au);
    fill(emit, ectx, 113, ry - 2, 562, vis * 28 + 2, 0xff000000u);
    fill(emit, ectx, 675, ry - 2, 13, vis * 28 + 2, 0xff000000u);
    text(emit, ectx, m->pop_title, 131, y0 + 27, 400, 24, 20, 90, 0, 0xffffffffu);
    for (i = 0; i < vis && m->pop_top + i < m->pop_n; i++) {
        const int r = m->pop_top + i, y = ry + i * 28, cur = r == m->pop_cursor;
        if (m->pop_hdr && m->pop_hdr[r]) skin_sliced("p0403_listsubtitle", NULL, 113, y, 562, 28, emit, ectx);   /* [tidy2] */
        else skin_sliced("p0411_genlist", cur ? "2slc" : "1nrm", 113, y, 562, 28, emit, ectx);
        {   /* [plugintype] the optional right column and disabled / warning rows (NULL arrays = stock's look) */
            const char *rt = m->pop_right ? m->pop_right[r] : NULL;
            const int fl = m->pop_flag ? m->pop_flag[r] : 0, has = rt && rt[0];
            const uint32_t dim = TEXT_DIM_GREY;                 /* [assetsmerge] a disabled row: skin_text_dim() keeps it dim */
            text(emit, ectx, m->pop_items_ext ? m->pop_items_ext[r] : m->pop_items[r], 129, y + 24, has ? 300 : 520, 28, 20, 90, 0,
                 (fl & 1) ? dim : r == m->pop_value ? LIST_SLC : cur ? 0xff000000u : (fl & 2) ? 0xff7d848bu : LIST_RGB);
            if (has)
                text(emit, ectx, rt, 437, y + 22, 228, 24, 14, 90, 2,
                     (fl & 1) ? dim : (fl & 2) ? (cur ? 0xff7a5410u : 0xffc99a2eu) : cur ? 0xff3a4148u : 0xff84868cu);
        }
    }
    {   /* [ui] listwin.h: proportional thumb on the window top */
        int ty, th;
        if (listwin_thumb(m->pop_n, 14, m->pop_top, vis * 28 - 8, 0, &ty, &th))
            skin_sliced("p0405_scrollbar", NULL, 680, ry + 3 + ty, 3, th, emit, ectx);
    }
}

int fxpage_pop_row_at(const fxpage_model_t *m, int x, int y)
{
    const int vis = m->pop_n < 14 ? m->pop_n : 14, h = 38 + vis * 28 + 2, y0 = 240 - h / 2, ry = y0 + 38;
    if (x < 110 || x >= 690 || y < y0 || y >= y0 + h) return -2;
    if (x >= 113 && x < 675 && y >= ry && y < ry + vis * 28 && m->pop_top + (y - ry) / 28 < m->pop_n) return m->pop_top + (y - ry) / 28;
    return -1;
}

/* [mixout] the bus page's header row: HOME's, with the mixer icon lit (as the MIXER page) */
static void decide_bushdr(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    fxpage_model_t *m = ((walk_ctx *)vctx)->m;
    if (!PM_HAS(path, "/ref_1_L_110_1/")) { if (p->kind != P_REF) ch->show = 0; return; }   /* only the header row */
    home_decide(m->home, path, p, ch);
    if (PM_HAS(p->key, "mixericon")) ch->state = "on";
    if (!strcmp(p->key, "bt_3_p0016_trsptbtn")) ch->state = "2slc";
}

/* ---- [fxpic] the big picture page: title row + one graph. Colours: the sound = greys, the result = the track colour, the
 * bands' own four hues (assets/palette.json: the 4th = stock's magenta family), the cuts grey */
#define BIG_SEL_X 640
#define BIG_SEL_W 142
#define BIG_BUS_X 500
#define BIG_BUS_W 66
#define BIG_SHIFT_X 566
#define BIG_BTNS 4
#define BIG_SYNC 100                                          /* the SYNC button's id (fxpage_hit_sync_m, not an FXHIT) */
#define BIG_BASE (FXBIG_ROW + 21)                              /* the row's text baseline */
static const uint32_t BAND_RGB[4] = {0xe8a230, 0x30e898, 0x3098e8, 0xe830b1};
typedef struct { int x, w, id, lit; const char *cap, *val; } bigbtn_t;   /* cap + val: a box that opens a list; val NULL: a button, lit = its lamp */
static int big_buttons(const fxpage_model_t *m, bigbtn_t b[BIG_BTNS])
{
    static const bigbtn_t MMF[3] = {{232, 104, FXHIT_BOX1, 0, "TYPE", ""}, {340, 62, FXHIT_A, 0, "12 dB", NULL}, {402, 62, FXHIT_B, 0, "24 dB", NULL}};
    static const bigbtn_t EQ[2] = {{188, 142, FXHIT_BOX1, 0, "BAND 1", ""}, {334, 142, FXHIT_BOX2, 0, "BAND 2", ""}};
    if (m->ctl == FXCTL_MMF) { memcpy(b, MMF, sizeof MMF); b[0].val = m->box1_text; b[1].lit = m->sel_a; b[2].lit = m->sel_b; return 3; }
    if (m->ctl == FXCTL_EQ) { memcpy(b, EQ, sizeof EQ); b[0].val = m->box1_text; b[1].val = m->box2_text; return 2; }
    if (m->ctl == FXCTL_LOFI) {
        const bigbtn_t s[4] = {{132, 112, FXHIT_BOX1, 0, "FILTER", m->box1_text}, {248, 50, FXHIT_A, m->sel_a, "PRE", NULL}, {298, 50, FXHIT_B, m->sel_b, "POST", NULL}, {352, 188, FXHIT_BOX2, 0, "TEXTURE", m->box2_text}};
        memcpy(b, s, sizeof s); return 4;
    }
    if (m->ctl == FXCTL_COMP) {
        const bigbtn_t s[3] = {{190, 60, FXHIT_A, m->sel_a, "PEAK", NULL}, {250, 60, FXHIT_B, m->sel_b, "RMS", NULL}, {316, 100, FXHIT_C, m->sel_c, "SOFT KNEE", NULL}};
        memcpy(b, s, sizeof s); return 3;
    }
    if (m->ctl == FXCTL_DUCK) {
        const bigbtn_t s[2] = {{150, 72, BIG_SYNC, m->sync_on, "SYNC", NULL}, {226, 160, FXHIT_BOX1, 0, "SOURCE", m->box1_text}};
        memcpy(b, s, sizeof s); return 2;
    }
    if (m->ctl == FXCTL_LIST) {
        int i;
        for (i = 0; i < m->n_list && i < BIG_BTNS; i++) { const bigbtn_t s = {166 + 164 * i, 160, FXHIT_L0 + i, 0, m->list[i].caption, m->list[i].value}; b[i] = s; }
        return i;
    }
    if (m->has_sync) { const bigbtn_t s = {190, 72, BIG_SYNC, m->sync_on, "SYNC", NULL}; b[0] = s; return 1; }   /* the picture pages */
    return 0;
}
static void big_button(const bigbtn_t *b, emit_fn emit, void *ectx)
{
    skin_sliced("p5101_fxgenbtn", "1nrm", b->x, FXBIG_ROW, b->w, FXBIG_RH, emit, ectx);
    if (b->val) {
        text(emit, ectx, b->cap, b->x + 9, BIG_BASE, b->w - 18, 14, 11, BTN_XS, 0, CAP_RGB);
        text(emit, ectx, b->val, b->x + 50, BIG_BASE, b->w - 59, 14, BTN_SIZE, BTN_XS, 2, BTN_RGB);
    } else {
        skin_sliced("p0021_indicator", b->lit ? "on" : "off", b->x + 7, FXBIG_ROW + 3, b->w - 14, 4, emit, ectx);
        text(emit, ectx, b->cap, b->x, BIG_BASE + 1, b->w, 14, BTN_SIZE, BTN_XS, 1, b->lit ? 0xffced3deu : BTN_RGB);
    }
}
static uint32_t big_band_rgb(const fxpage_model_t *m, int b)
{
    const char *t = m->eq_band[b].tag;
    if (t[0]) return !strcmp(t, "LC") || !strcmp(t, "HC") ? 0xa8b0b8u : BAND_RGB[t[0] == 'L' ? 0 : t[0] == 'M' ? 1 : 2];
    if (m->eq_nbands == 1) return track_color(m) & 0xffffffu;   /* FILTER: one handle in the track colour */
    return BAND_RGB[b & 3];
}
static void big_readout(const fxpage_model_t *m, float hx, emit_fn emit, void *ectx)   /* the values under the finger, on the side it is not */
{
    const int rw = m->pic > PIC_ROOM ? 250 : 170, right = m->pic >= PIC_COMP && m->pic <= PIC_MAXI ? LIM_W : FXBIG_W, rx = hx < FXBIG_X + FXBIG_W * 0.5f ? FXBIG_X + right - rw - 6 : FXBIG_X + 40;
    if (!m->eq_drag_text[0]) return;
    fill(emit, ectx, rx, FXBIG_Y + 6, rw, 22, 0xcc0a0d11u);
    text(emit, ectx, m->eq_drag_text, rx + 6, FXBIG_Y + 22, rw - 12, 14, 14, BTN_XS, 1, LIVE_RGB);
}

/* the room's light. A hit crosses the room in `cross` s, bounces (DAMPING takes from it) and each piece of wall it passes glows until DECAY is over */
typedef struct { float cross, decay, pre, damp, mix, base; } room_t;
static room_t room_times(const fxpage_model_t *m)
{
    const float *a = m->pic_a;
    room_t r;
    r.cross = 0.1f + 0.42f * a[1]; r.decay = 0.12f + 2.2f * a[2] * a[2]; r.pre = 0.24f * a[0]; r.damp = a[3]; r.mix = 0.12f + 0.88f * a[5];
    r.base = 3.2f * (1.0f - a[2]);
    return r;
}
static float room_glow(const fxpage_model_t *m, const room_t *r, float z)
{
    float g = 0.12f * expf(-z * r->base);
    int k;
    if (m->anim_play)
        for (k = 0; k < 3; k++) {
            const float lv = m->anim_tap[3 + k], t = m->anim_tap[k] - r->pre, q = r->decay * (1.0f - 0.6f * r->damp * z);
            const float t0 = t - z * r->cross, t1 = t - (2.0f - z) * r->cross;
            if (lv <= 0.0f || t < 0.0f || t > 7.0f * r->decay + 2.0f * r->cross) continue;
            if (t0 > 0.0f) g += lv * 0.55f * expf(-t0 / q);
            if (t1 > 0.0f) g += lv * 0.3f * (1.0f - 0.7f * r->damp) * expf(-t1 / q);
        }
    return (g > 0.8f ? 0.8f : g) * r->mix;
}
int fxpage_pic_lit(const fxpage_model_t *m)
{
    const room_t r = room_times(m);
    int k;
    if (!m->anim_play) return 0;
    if (m->pic >= PIC_TAPE && m->pic <= PIC_RING) return 1;     /* the reels, an LFO: they turn while the song runs */
    if (m->pic == PIC_WAH) return m->pic_env > 0.004f;
    if (m->pic >= PIC_DIST && m->pic <= PIC_IMAGER) return m->anim_a[5] > 0.004f;   /* they move with the sound */
    if (m->pic >= PIC_COMP && m->pic <= PIC_MAXI) return m->dyn_live;
    if (m->pic == PIC_TRANS) return m->pic_hit_lv[0] > 0.02f && m->pic_hit_t[0] < 1.1f;
    if (m->pic == PIC_DUCK) return m->pic_trig >= 0.0f && m->pic_trig < m->pic_t + m->pic_t2 + 0.1f;
    if (m->pic == PIC_HALL) {
        const float fb = m->pic_a[1], end = (fb < 0.03f ? 0.0f : fb > 0.99f ? 8.0f : m->pic_t * logf(0.03f) / logf(fb)), last = (end < 8.0f ? end : 8.0f) + 0.7f;
        for (k = 0; k < PIC_HITS; k++) if (m->pic_hit_lv[k] > 0.02f && m->pic_hit_t[k] < last) return 1;
        return 0;
    }
    if (m->pic != PIC_ROOM) return 0;
    for (k = 0; k < 3; k++)
        if (m->anim_tap[3 + k] > 0.0f && m->anim_tap[k] >= 0.0f && m->anim_tap[k] < r.pre + 2.0f * r.cross + 4.5f * r.decay) return 1;
    return 0;
}
static int room_loop(float q, float o, uint32_t rgb, float a)   /* the opening at scale q, o px further out: four corners */
{
    const int k = mp_nv;
    const float x0 = ROOM_CX - ROOM_W * q - o, x1 = ROOM_CX + ROOM_W * q + o, y0 = ROOM_CY - ROOM_U * q - o, y1 = ROOM_CY + ROOM_D * q + o;
    mp_p(x0, y0, rgb, a); mp_p(x1, y0, rgb, a); mp_p(x1, y1, rgb, a); mp_p(x0, y1, rgb, a);
    return k;
}
static void room_join(int a, int b)                             /* the four walls between two of them */
{
    int i;
    for (i = 0; i < 4; i++) { const int j = (i + 1) & 3; mp_q(a + i, a + j, b + i, b + j); }
}
static void room_frame(float q, float w, uint32_t rgb, float a)   /* the front of a hit: a soft-edged frame w px thick */
{
    const float h = w * 0.5f;
    int k[4], i;
    if (a < 0.02f || !mp_room(16, 72)) return;
    k[0] = room_loop(q, h + 1.0f, rgb, 0.0f); k[1] = room_loop(q, h - 0.3f, rgb, a); k[2] = room_loop(q, 0.3f - h, rgb, a); k[3] = room_loop(q, -h - 1.0f, rgb, 0.0f);
    for (i = 0; i < 3; i++) room_join(k[i], k[i + 1]);
}
static void big_room(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    enum { N = 12 };                                            /* depth steps: the light runs smoothly between them */
    static const char *const DIG[2] = {"1", "2"};
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = skin_code_rgb(GRAPH_BG, 0), fr = skin_code_rgb(GRAPH_FRAME, 0);
    const uint32_t ln = skin_code_rgb(0x26313bu, 0), corner = skin_code_rgb(0x52616du, 0), wall = skin_code_rgb(0x6d7e8bu, 0);
    const float tone = m->pic_a[4], back = room_back(m->pic_a[1]);
    const uint32_t hot = tone < 0.5f ? mp_mix(mp_mix(bg, rgb, 0.6f), rgb, tone * 2.0f) : mp_mix(rgb, skin_day() ? rgb : 0xffffffu, (tone - 0.5f) * 0.5f);   /* TONE: duller .. brighter */
    const uint32_t front = skin_day() ? hot : mp_mix(hot, 0xffffffu, 0.35f);
    const room_t rt = room_times(m);
    const int n = m->eq_nbands < 2 ? m->eq_nbands : 2, hb = m->eq_drag > 0 && m->eq_drag <= n ? m->eq_drag - 1 : -1;
    const int cells = 3 + (int)(m->pic_a[1] * 7.0f + 0.5f);
    float hx[FXEQ_MAX], hy[FXEQ_MAX], x[2], y[2];
    int i, k, j, prev = -1;
    mp_begin();
    mp_box(FXBIG_X, FXBIG_Y, FXBIG_W, 1, fr, 1.0f); mp_box(FXBIG_X, FXBIG_Y + FXBIG_H - 1, FXBIG_W, 1, fr, 1.0f);
    mp_box(FXBIG_X, FXBIG_Y + 1, 1, FXBIG_H - 2, fr, 1.0f); mp_box(FXBIG_X + FXBIG_W - 1, FXBIG_Y + 1, 1, FXBIG_H - 2, fr, 1.0f);
    for (i = 0; i <= N; i++) {                                  /* walls, floor and ceiling: opaque, every pixel once */
        const float z = (float)i / N;
        const int o = room_loop(room_q(back, z), 0.0f, mp_mix(bg, hot, room_glow(m, &rt, z) * 0.8f), 1.0f);
        if (prev >= 0) room_join(prev, o);
        prev = o;
    }
    i = room_loop(back, 0.0f, mp_mix(bg, hot, room_glow(m, &rt, 1.0f)), 1.0f);
    mp_q(i, i + 1, i + 3, i + 2);
    mp_opaque();
    for (i = 1; i < cells; i++) {                               /* the room's size in squares: walls and floor */
        const float q = room_q(back, (float)i / cells), a = 0.75f;
        const float x0 = (float)(int)(ROOM_CX - ROOM_W * q), x1 = (float)(int)(ROOM_CX + ROOM_W * q), y0 = (float)(int)(ROOM_CY - ROOM_U * q), y1 = (float)(int)(ROOM_CY + ROOM_D * q);
        mp_box(x0, y0, 1, y1 - y0, ln, a); mp_box(x1, y0, 1, y1 - y0, ln, a); mp_box(x0, y1, x1 - x0 + 1, 1, ln, a);
    }
    for (i = 1; i < 8; i++) {
        const float u = (-1.0f + 0.25f * i) * ROOM_W;
        x[0] = ROOM_CX + u; y[0] = ROOM_CY + ROOM_D; x[1] = ROOM_CX + u * back; y[1] = ROOM_CY + ROOM_D * back;
        mp_line(x, y, 2, 1.0f, ln, 0.75f);
    }
    for (i = 0; i < 4; i++) {
        const float u = i & 1 ? ROOM_W : -ROOM_W, v = i & 2 ? ROOM_D : -ROOM_U;
        x[0] = ROOM_CX + u; y[0] = ROOM_CY + v; x[1] = ROOM_CX + u * back; y[1] = ROOM_CY + v * back;
        mp_line(x, y, 2, 1.3f, corner, 1.0f);
    }
    room_frame(back, 1.4f, wall, 1.0f);
    if (m->anim_play)
        for (k = 2; k >= 0; k--) {                              /* each hit: out to the back wall, and what comes back */
            const float t = m->anim_tap[k] - rt.pre, lv = m->anim_tap[3 + k];
            const int home = t >= rt.cross;
            if (lv <= 0.0f || t < 0.0f || t >= 2.0f * rt.cross) continue;
            for (j = 2; j >= 0; j--) {
                const float z = home ? 2.0f - t / rt.cross + 0.055f * j : t / rt.cross - 0.055f * j;
                const float q = room_q(back, z < 0.0f ? 0.0f : z);
                if (z < 0.0f || z > 1.0f) continue;
                room_frame(q, (j ? 1.5f : 3.0f) * (q > 0.5f ? q : 0.5f), j ? hot : front, lv * (home ? 0.75f - 0.55f * rt.damp : 1.0f) * (1.0f - 0.3f * j) * (0.2f + 0.8f * m->pic_a[5]));
            }
        }
    fxpage_eq_handles(m, hx, hy);
    for (i = 0; i < n; i++) {
        if (i == hb) mp_ring(hx[i], hy[i], 15.5f, 17.0f, rgb, 0.8f);
        mp_ring(hx[i], hy[i], 0.0f, 12.5f, bg, 1.0f); mp_ring(hx[i], hy[i], 0.0f, 11.0f, i == hb ? 0xffffffu : rgb, 1.0f);
    }
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    for (i = 0; i < n; i++) text(emit, ectx, DIG[i], (int)(hx[i] + 0.5f) - 12, (int)(hy[i] + 0.5f) + 5, 24, 14, 13, BTN_XS, 1, i == hb ? 0xff000000u : 0xffffffffu);
    if (hb >= 0) big_readout(m, hx[hb], emit, ectx);
}

#include "fxpics.h"

static void big_graph(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static float xs[FXBIG_N], ys[FXBIG_N], cv[FXBIG_N], sx[FXSPEC_N], sy[FXSPEC_N], gy[FXSPEC_N];
    static const float LINES[8] = {50, 100, 200, 500, 1000, 2000, 5000, 10000};
    static const char *const DIG[FXEQ_MAX] = {"1", "2", "3", "4", "5"};
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = skin_code_rgb(GRAPH_BG, 0), ln = skin_code_rgb(GRAPH_LINE, 0), fr = skin_code_rgb(GRAPH_FRAME, 0);
    const uint32_t s1 = skin_code_rgb(0x1b232bu, 0), s3 = skin_code_rgb(0x26313bu, 0), s4 = skin_code_rgb(0x5a6b79u, 0);
    const int nb = m->eq_nbands < 0 ? 0 : m->eq_nbands < FXEQ_MAX ? m->eq_nbands : FXEQ_MAX, hot = m->eq_drag > 0 && m->eq_drag <= nb ? m->eq_drag - 1 : -1;
    const float y0 = big_y(m, 0.0f);
    float hx[FXEQ_MAX], hy[FXEQ_MAX];
    char t[8];
    int i, b, d;
    if (sx[1] == 0.0f) {
        for (i = 0; i < FXBIG_N; i++) xs[i] = big_x((float)i / (FXBIG_N - 1));
        for (i = 0; i < FXSPEC_N; i++) sx[i] = big_x((float)i / (FXSPEC_N - 1));
    }
    for (i = 0; i < FXBIG_N; i++) cv[i] = big_y(m, m->curve_db[i]);
    mp_begin();
    /* opaque, each pixel once or twice (memory traffic is what a moving picture costs the audio): frame, ground, FILTER's area under its
     * curve, lines, the sound; the see-through parts after them are small */
    mp_box(FXBIG_X, FXBIG_Y, FXBIG_W, 1, fr, 1.0f); mp_box(FXBIG_X, FXBIG_Y + FXBIG_H - 1, FXBIG_W, 1, fr, 1.0f);
    mp_box(FXBIG_X, FXBIG_Y + 1, 1, FXBIG_H - 2, fr, 1.0f); mp_box(FXBIG_X + FXBIG_W - 1, FXBIG_Y + 1, 1, FXBIG_H - 2, fr, 1.0f);
    mp_box(FXBIG_X + 1, FXBIG_Y + 1, FXBIG_W - 2, FXBIG_H - 2, bg, 1.0f);
    if (nb <= 1) mp_area(xs, cv, FXBIG_N, FXBIG_Y + FXBIG_H - 1.0f, mp_mix(bg, rgb, 0.12f), 1.0f);
    for (i = 0; i < 8; i++) mp_box((float)(int)big_x(log10f(LINES[i] / 20.0f) / 3.0f), FXBIG_Y + 1, 1, FXBIG_H - 2, mp_mix(bg, ln, i == 1 || i == 4 || i == 7 ? 1.0f : 0.45f), 1.0f);
    for (d = -36; d <= 24; d += 12) if (d < big_hi(m) - 1 && d > big_lo(m) + 1) mp_box(FXBIG_X + 1, (float)(int)big_y(m, (float)d), FXBIG_W - 2, 1, mp_mix(bg, d ? ln : fr, d ? 0.55f : 1.0f), 1.0f);
    if (m->spec_on) {                                                   /* what comes out (in + the curve, dB): solid; what is taken away: a faint shadow above it */
        const float bot = FXBIG_Y + FXBIG_H - 1.0f, sc = FXBIG_H * 0.72f;
        for (i = 0; i < FXSPEC_N; i++) {
            const float u = (float)i * (FXBIG_N - 1) / (FXSPEC_N - 1);
            const int k = u >= FXBIG_N - 2 ? FXBIG_N - 2 : (int)u;
            const float db = m->curve_db[k] + (m->curve_db[k + 1] - m->curve_db[k]) * (u - (float)k);
            float v = m->spec[i] > 0.0f ? m->spec[i] + db / FXSPEC_DB : 0.0f;
            v = v < 0.0f ? 0.0f : v > 1.3f ? 1.3f : v;
            sy[i] = bot - 0.5f - v * sc;
            if (nb <= 1) { const float cy = big_y(m, db) + 1.0f; if (sy[i] < cy) sy[i] = cy < bot ? cy : bot - 0.5f; }   /* FILTER: nothing outside its shape (user 2026-12-22) */
            gy[i] = bot - 0.5f - m->spec[i] * sc;
            if (gy[i] > sy[i]) gy[i] = sy[i];
        }
        mp_area(sx, sy, FXSPEC_N, bot, nb <= 1 ? mp_mix(s3, rgb, 0.12f) : s3, 1.0f);
        mp_opaque();
        mp_between(sx, gy, sy, FXSPEC_N, s1, 0.5f);
        mp_line(sx, sy, FXSPEC_N, 1.4f, s4, 1.0f);
    } else mp_opaque();
    if (nb > 1)
        for (b = 0; b < nb; b++) {                                      /* what each band does */
            for (i = 0; i < FXBIG_N; i++) ys[i] = big_y(m, m->band_db[b][i]);
            mp_area(xs, ys, FXBIG_N, y0, big_band_rgb(m, b), b == hot ? 0.36f : m->eq_band[b].active ? 0.2f : 0.1f);
        }
    mp_line(xs, cv, FXBIG_N, 2.2f, rgb, 1.0f);
    fxpage_eq_handles(m, hx, hy);
    if (nb == 1) {                                                      /* FILTER as BPF: RESONANCE is its width, the peak stays at 0 dB: a stem to the curve */
        const int k = (int)((hx[0] - FXBIG_X - 1.0f) / (FXBIG_W - 2.0f) * (FXBIG_N - 1) + 0.5f);
        const float cy = cv[k < 0 ? 0 : k > FXBIG_N - 1 ? FXBIG_N - 1 : k];
        if (fabsf(cy - hy[0]) > 16.0f) mp_box(hx[0] - 0.5f, cy < hy[0] ? cy : hy[0], 1.0f, fabsf(cy - hy[0]), rgb, 0.6f);
    }
    for (i = 0; i <= nb; i++) {                                         /* the dragged one last (on top) */
        uint32_t c;
        b = i < nb ? i : hot;
        if (b < 0 || (i < nb && b == hot)) continue;
        c = big_band_rgb(m, b);
        if (b == hot) mp_ring(hx[b], hy[b], 15.5f, 17.0f, c, 0.7f);
        mp_ring(hx[b], hy[b], 0.0f, 12.0f, b == hot || nb == 1 ? c : bg, 1.0f);
        if (b != hot && nb > 1) mp_ring(hx[b], hy[b], 10.2f, 12.0f, c, m->eq_band[b].active ? 1.0f : 0.55f);
    }
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    text(emit, ectx, "100", (int)big_x(log10f(5.0f) / 3.0f) + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 11, BTN_XS, 0, CAP_RGB);
    text(emit, ectx, "1K", (int)big_x(log10f(50.0f) / 3.0f) + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 11, BTN_XS, 0, CAP_RGB);
    text(emit, ectx, "10K", (int)big_x(log10f(500.0f) / 3.0f) + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 11, BTN_XS, 0, CAP_RGB);
    for (d = -36; d <= 24; d += 12)
        if (d && d < big_hi(m) - 3 && d > big_lo(m) + 6) {
            snprintf(t, sizeof t, d > 0 ? "+%d" : "%d", d);
            text(emit, ectx, t, FXBIG_X + 6, (int)big_y(m, (float)d) - 3, 30, 12, 11, BTN_XS, 0, CAP_RGB);
        }
    if (nb > 1)
        for (b = 0; b < nb; b++) {
            const char *lb = m->eq_band[b].tag[0] ? m->eq_band[b].tag : DIG[b];
            text(emit, ectx, lb, (int)(hx[b] + 0.5f) - 12, (int)(hy[b] + 0.5f) + (lb[1] ? 4 : 5), 24, 14, lb[1] ? 11 : 13, BTN_XS, 1,
                 b == hot ? 0xff000000u : 0xff000000u | big_band_rgb(m, b));
        }
    if (hot >= 0) big_readout(m, hx[hot], emit, ectx);
}
/* [clouds-fx] a handle as pic_handles draws it, as a picture with a clear ground (a mesh must cover its box, this one lies over the app's
 * own picture). One per colour and state, made once and kept: the renderers know a picture by its address */
#define OWNH 38
static const image_t *own_handle(uint32_t rgb, uint32_t bg, int hot)
{
    static struct { uint32_t rgb, bg; int hot; image_t im; } pool[48];
    static int n;
    int i, x, y;
    for (i = 0; i < n; i++) if (pool[i].rgb == rgb && pool[i].bg == bg && pool[i].hot == hot) return &pool[i].im;
    if (n == 48 || !(pool[n].im.px = malloc(OWNH * OWNH * sizeof *pool[n].im.px))) return n ? &pool[0].im : NULL;
    pool[n].rgb = rgb; pool[n].bg = bg; pool[n].hot = hot; pool[n].im.w = pool[n].im.h = OWNH;
    for (y = 0; y < OWNH; y++)
        for (x = 0; x < OWNH; x++) {
            const float dx = (float)x + 0.5f - OWNH * 0.5f, dy = (float)y + 0.5f - OWNH * 0.5f, d = sqrtf(dx * dx + dy * dy);
#define COV(r) ((r) - d + 0.5f < 0.0f ? 0.0f : (r) - d + 0.5f > 1.0f ? 1.0f : (r) - d + 0.5f)
            const float disc = COV(11.0f), rim = COV(12.5f), ring = hot ? (COV(17.0f) - COV(15.5f)) * 0.8f : 0.0f;
#undef COV
            const uint32_t c = rim > 0.0f ? mp_mix(bg, hot ? 0xffffffu : rgb, disc) : rgb;
            pool[n].im.px[y * OWNH + x] = (uint32_t)((rim > ring ? rim : ring) * 255.0f + 0.5f) << 24 | (c & 0xffffffu);
        }
    return &pool[n++].im;
}
void fxpage_own_handles(const fxpage_model_t *m, emit_fn emit, void *ectx)   /* [clouds-fx] */
{
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu);
    float hx[FXEQ_MAX], hy[FXEQ_MAX];
    int i;
    if (m->eq_nbands <= 0) return;
    fxpage_eq_handles(m, hx, hy);
    for (i = 0; i < m->eq_nbands; i++) {
        const image_t *im = own_handle(rgb, bg, i == m->eq_drag - 1);
        if (im) blit(emit, ectx, im, (int)(hx[i] + 0.5f) - OWNH / 2, (int)(hy[i] + 0.5f) - OWNH / 2, 100, 0);
    }
    pic_digits(m, hx, hy, emit, ectx);
}
static void walk_big(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    bigbtn_t b[BIG_BTNS];
    const int n = big_buttons(m, b);
    const image_t *ic = m->fx_index < 0 ? fxanim_rest(m->own_icon, NULL, FXA_STILL) : fxanim_rest(fxanim_stock_pic(m->fx_index), NULL, FXA_STILL);
    int i;
    if (ic) blit(emit, ectx, ic, 26, FXBIG_ROW + (FXBIG_RH - ic->h) / 2, 100, 0);
    text(emit, ectx, m->name, 58, BIG_BASE + 1, 170, 20, 17, 92, 0, NAME_RGB);
    for (i = 0; i < n; i++) big_button(&b[i], emit, ectx);
    if (m->bus) {                                                       /* MASTER | SEND */
        const bigbtn_t s[2] = {{BIG_BUS_X, BIG_BUS_W, 0, m->bus_master, "MASTER", NULL}, {BIG_BUS_X + BIG_BUS_W, BIG_BUS_W, 0, !m->bus_master, "SEND", NULL}};
        big_button(&s[0], emit, ectx); big_button(&s[1], emit, ectx);
    }
    if (m->shift_layer) {
        const int x = m->bus ? BIG_BUS_X - 74 : BIG_SHIFT_X;
        skin_sliced("p0021_indicator", m->shift_layer == 2 ? "on" : "off", x + 9, FXBIG_ROW + 3, 52, 4, emit, ectx);
        text(emit, ectx, "SHIFT", x, BIG_BASE + 1, 70, 14, BTN_SIZE, BTN_XS, 1, m->shift_layer == 2 ? SHIFT_ON : MARK_RGB);
    }
    skin_sliced("p5101_fxgenbtn", "1nrm", BIG_SEL_X, FXBIG_ROW, BIG_SEL_W, FXBIG_RH, emit, ectx);
    text(emit, ectx, "SELECT FX", BIG_SEL_X, BIG_BASE, BIG_SEL_W, 14, BTN_SIZE, BTN_XS, 1, BTN_RGB);
    if (m->pic == PIC_ROOM) big_room(m, emit, ectx);
    else if (m->pic == PIC_HALL) big_hall(m, emit, ectx);
    else if (m->pic == PIC_TAPE) big_tape(m, emit, ectx);
    else if (m->pic == PIC_TREM || m->pic == PIC_PAN) big_lfo(m, emit, ectx);
    else if (m->pic == PIC_CHORUS) big_chorus(m, emit, ectx);
    else if (m->pic == PIC_FLANGER || m->pic == PIC_PHASER) big_comb(m, emit, ectx);
    else if (m->pic == PIC_RING) big_ring(m, emit, ectx);
    else if (m->pic == PIC_WAH) big_wah(m, emit, ectx);
    else if (m->pic == PIC_DIST) big_dist(m, emit, ectx);
    else if (m->pic == PIC_SAT) big_sat(m, emit, ectx);
    else if (m->pic == PIC_LOFI) big_lofi(m, emit, ectx);
    else if (m->pic == PIC_IMAGER) big_imager(m, emit, ectx);
    else if (m->pic == PIC_COMP || m->pic == PIC_GLUE) big_comp(m, emit, ectx);
    else if (m->pic == PIC_LIMIT || m->pic == PIC_MAXI) big_limit(m, emit, ectx);
    else if (m->pic == PIC_TRANS) big_transient(m, emit, ectx);
    else if (m->pic == PIC_DUCK) big_duck(m, emit, ectx);
    else if (m->pic == PIC_OWN) {                                       /* [rings-fx] the frame; the picture itself is painted over it */
        const uint32_t fr = 0xff000000u | skin_code_rgb(GRAPH_FRAME, 0);
        fill(emit, ectx, FXBIG_X, FXBIG_Y, FXBIG_W, 1, fr); fill(emit, ectx, FXBIG_X, FXBIG_Y + FXBIG_H - 1, FXBIG_W, 1, fr);
        fill(emit, ectx, FXBIG_X, FXBIG_Y, 1, FXBIG_H, fr); fill(emit, ectx, FXBIG_X + FXBIG_W - 1, FXBIG_Y, 1, FXBIG_H, fr);
    }
    else if (m->curve_on) big_graph(m, emit, ectx);
}

static void walk_full(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static const int KX[6] = {18, 157, 295, 433, 571, 709};
    walk_ctx w;
    char crumb[32];
    int i;
    w.m = m;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    skin_walk("610", 0, 0, decide610, &w, emit, ectx);
    if (m->big) { walk_big(m, emit, ectx); goto header; }                       /* [fxpic] */
    if (m->fx_index < 0 && m->own_icon) blit(emit, ectx, fxicon_fresh(m->own_icon), 25, 112, 100, 0);   /* [uipolish] the 57 tile where stock's sits (was +10,+9) */
    for (i = 0; i < 6; i++) if (m->knob[i].used && !(m->knob_hidden >> i & 1)) knob(m, &m->knob[i], KX[i], 278, emit, ectx);
    for (i = 0; i < 6; i++) if (!(m->knob_hidden >> i & 1)) knob_dots(m, &m->knob[i], KX[i], 278, emit, ectx);    /* [fxvis] */
    if (m->curve_on) walk_curve(m, emit, ectx);                                   /* [fxvis] */
    if (m->lfo_on) walk_lfo(m, emit, ectx);                                       /* [unitfix3] */
    if (m->anim_kind && !m->curve_on && !m->lfo_on) walk_anim(m, emit, ectx);    /* [fxpageanim] */
    walk_shift(m, emit, ectx);                                                    /* [fxvis] */
    /* [uipolish] C1: one short caps status line (no prose), in the graph column right of the boxes, box value baseline */
    if (m->info[0]) text(emit, ectx, m->info[0], FXCURVE_X, BOX_VAL_BASE, FXCURVE_W, 16, BOX_VAL_SIZE, BTN_XS, 1, BTN_RGB);
    walk_ctl(m, emit, ectx);                                                      /* [fxstock2] */
    if (m->freeze_btn) {                                        /* [freeze] in the MASTER|SEND radio's place (insert pages hide it) */
        skin_sliced("p5105_fxglobalbtn", "1nrm", 479, 115, 150, 57, emit, ectx);
        if (m->freeze_dim) fill(emit, ectx, 479, 115, 150, 57, 0x99000000u);   /* [uipolish] disabled: dimmed */
        text(emit, ectx, m->freeze_btn, 479, HDR_BASE, 150, 14, BTN_SIZE, BTN_XS, 1, m->freeze_dim ? DIM_RGB : BTN_RGB);   /* SELECT FX's size */
    }
    if (m->has_sync) {                                          /* DUCKER's sits at 16,184 74x71 (LS_L_614) */
        const int dk = m->ctl == FXCTL_DUCK;
        skin_sliced("p5101_fxgenbtn", "1nrm", dk ? 16 : 17, 184, dk ? 74 : 73, 71, emit, ectx);
        skin_sliced("p0021_indicator", m->sync_on ? "on" : "off", 26, 190, 54, 4, emit, ectx);
        if (m->ctl == FXCTL_COMP) pic(emit, ectx, "p5180_ahead", 19, 203);   /* [stockgaps] LS_L_615_1 f_1 (as SOFT KNEE's) */
        else blit(emit, ectx, skin_picture("p5164_sync"), 21, 201, 100, 0);
    }
header:
    snprintf(crumb, sizeof crumb, "%s", m->slot == 0 ? "p0069_titlefx1" : "p0070_titlefx2");
    if (m->bus) {                                              /* [mixout] MIXER's header row + MASTER | SEND texts */
        skin_walk("260", 0, 0, decide_bushdr, &w, emit, ectx);
        if (!m->big) {
            blit(emit, ectx, skin_picture("p5162_master"), 482, 126, 100, 0);
            blit(emit, ectx, skin_picture("p5163_send"), 557, 126, 100, 0);
        }
        blit(emit, ectx, skin_picture("p0054_titlemixer_off"), 74, 10, 100, 0);   /* stock crumbs */
        blit(emit, ectx, skin_picture("p0051_titlejoint"), 127, 13, 100, 0);
        blit(emit, ectx, skin_picture("p0055_titlemastersendfx_on"), 136, 10, 100, 0);
    } else if (m->own_tab) {                                          /* [midifx] TRACK MENU > MIDI FXn (text crumb) */
        blit(emit, ectx, skin_picture("p0062_titletrackmenu_off"), 74, 10, 100, 0);
        blit(emit, ectx, skin_picture("p0051_titlejoint"), 175, 13, 100, 0);
        text(emit, ectx, m->own_tab, 184 + CRUMB_TX, 10 + CRUMB_BASE, 100, 12, CRUMB_SIZE, CRUMB_XS, 0, CRUMB_RGB);
    } else if (m->slot == 2) {                                        /* [fxvis] own picture if present, else code-drawn */
        const image_t *own = fx_own_picture("titlefx3_on");
        blit(emit, ectx, skin_picture("p0062_titletrackmenu_off"), 74, 10, 100, 0);   /* (once: no _on underneath) */
        blit(emit, ectx, skin_picture("p0051_titlejoint"), 175, 13, 100, 0);
        if (own) blit(emit, ectx, own, 184, 10, 100, 0);
        else text(emit, ectx, "FX3", 184 + CRUMB_TX, 10 + CRUMB_BASE, 40, 12, CRUMB_SIZE, CRUMB_XS, 0, CRUMB_RGB);
    } else title_walk("p0062_titletrackmenu", crumb, emit, ectx);
    home_walk_header(m->home, emit, ectx);
    walk_dock(m, emit, ectx);
}

void fxpage_walk(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    if (sp16_offscreen) { walk_dock(m, emit, ectx); return; }                    /* [pushpage] */
    if (m->full) { walk_full(m, emit, ectx); return; }
    if (m->tm) {
        m->tm->home = m->home;
        m->tm->focus = m->tm_focus ? m->tm_focus : m->slot == 0 ? TM_FX1 : m->slot == 1 ? TM_FX2 : TM_FX3;   /* [midifx] */
        trackmenu_walk_frame(m->tm, emit, ectx);
    }
    walk_dock(m, emit, ectx);
}

/* [modvis] repaint boxes (see fxpage.h) */
void fxpage_knob_box(const fxpage_model_t *m, int k, int r[4])
{
    static const int KX[6] = {18, 157, 295, 433, 571, 709};
    (void)m;
    r[0] = KX[k < 0 ? 0 : k > 5 ? 5 : k]; r[1] = 278 + 20; r[2] = 74; r[3] = 74;
}
void fxpage_knob_full_box(int k, int r[4])
{
    static const int KX[6] = {18, 157, 295, 433, 571, 709};
    r[0] = KX[k < 0 ? 0 : k > 5 ? 5 : k]; r[1] = 278; r[2] = 74; r[3] = 100;
}
void fxpage_dockbar_box(int k, int r[4])
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    r[0] = CX[k < 0 ? 0 : k > 5 ? 5 : k] + 8; r[1] = 405 + 49 - 2; r[2] = 74; r[3] = 7;
}
void fxpage_dock_cell_box(int k, int r[4])
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    r[0] = CX[k < 0 ? 0 : k > 5 ? 5 : k]; r[1] = 405; r[2] = 88; r[3] = 75;
}
void fxpage_curve_box(const fxpage_model_t *m, int r[4])
{
    r[0] = m->curve_w ? m->curve_x : FXCURVE_X; r[1] = m->curve_ht ? m->curve_top : FXCURVE_Y; r[2] = m->curve_w ? m->curve_w : FXCURVE_W; r[3] = m->curve_ht ? m->curve_ht : FXCURVE_H;
}

static int in(int x, int y, int bx, int by, int bw, int bh) { return sp16_in(x, y, bx, by, bw, bh); }   /* [touch2] records the rect */
int fxpage_hit_busmode(int x, int y) { return in(x, y, 479, 115, 75, 57) ? 1 : in(x, y, 554, 115, 75, 57) ? 2 : 0; }   /* [mixout] */
int fxpage_hit_back(int x, int y) { return in(x, y, 18, 36, 71, 50); }
int fxpage_hit_selectfx(int x, int y) { return in(x, y, 633, 115, 150, 57); }
int fxpage_hit_selectfx_m(const fxpage_model_t *m, int x, int y) { return m->big ? in(x, y, BIG_SEL_X, FXBIG_ROW, BIG_SEL_W, FXBIG_RH) : fxpage_hit_selectfx(x, y); }
int fxpage_hit_busmode_m(const fxpage_model_t *m, int x, int y)
{
    if (!m->big) return fxpage_hit_busmode(x, y);
    return in(x, y, BIG_BUS_X, FXBIG_ROW, BIG_BUS_W, FXBIG_RH) ? 1 : in(x, y, BIG_BUS_X + BIG_BUS_W, FXBIG_ROW, BIG_BUS_W, FXBIG_RH) ? 2 : 0;
}
int fxpage_hit_freeze(int x, int y) { return in(x, y, 479, 115, 150, 57); }   /* [freeze] */
int fxpage_hit_sync(int x, int y) { return in(x, y, 17, 184, 73, 71); }
int fxpage_hit_sync_m(const fxpage_model_t *m, int x, int y)
{
    if (m->big) {
        bigbtn_t b[BIG_BTNS];
        int i;
        const int n = big_buttons(m, b);
        for (i = 0; i < n; i++) if (b[i].id == BIG_SYNC && in(x, y, b[i].x, FXBIG_ROW, b[i].w, FXBIG_RH)) return 1;
        return 0;
    }
    return m->ctl == FXCTL_DUCK ? in(x, y, 16, 184, 74, 71) : in(x, y, 17, 184, 73, 71);
}
int fxpage_ctl_hit(const fxpage_model_t *m, int x, int y)    /* [fxstock2] */
{
    if (m->big) {                                              /* [fxpic] */
        bigbtn_t b[BIG_BTNS];
        int i;
        const int n = big_buttons(m, b);
        for (i = 0; i < n; i++) if (b[i].id != BIG_SYNC && in(x, y, b[i].x, FXBIG_ROW, b[i].w, FXBIG_RH)) return b[i].id;
        return FXHIT_NONE;
    }
    switch (m->ctl) {
    case FXCTL_EQ: return in(x, y, 17, 184, 150, 71) ? FXHIT_BOX1 : in(x, y, 171, 184, 150, 71) ? FXHIT_BOX2 : FXHIT_NONE;
    case FXCTL_MMF: return in(x, y, 17, 184, 150, 71) ? FXHIT_BOX1 : in(x, y, 171, 194, 73, 61) ? FXHIT_A : in(x, y, 244, 194, 73, 61) ? FXHIT_B : FXHIT_NONE;
    case FXCTL_LOFI: return in(x, y, 17, 184, 150, 71) ? FXHIT_BOX1 : in(x, y, 171, 184, 73, 71) ? FXHIT_A : in(x, y, 244, 184, 73, 71) ? FXHIT_B
                          : in(x, y, LOFI_TEX_X, 184, 150, 71) ? FXHIT_BOX2 : FXHIT_NONE;
    case FXCTL_COMP: return in(x, y, 94, 184, 73, 71) ? FXHIT_A : in(x, y, 167, 184, 73, 71) ? FXHIT_B : in(x, y, 244, 184, 73, 71) ? FXHIT_C : FXHIT_NONE;
    case FXCTL_DUCK: return in(x, y, 94, 184, 150, 71) ? FXHIT_BOX1 : FXHIT_NONE;
    case FXCTL_LIST: {                                          /* [uipolish] */
        int i;
        for (i = 0; i < m->n_list && i < FXLIST_MAX; i++) if (in(x, y, list_x(m, i), 184, 150, 71)) return FXHIT_L0 + i;
        return FXHIT_NONE;
    }
    default: return FXHIT_NONE;
    }
}

/* [bigknob] the full page's controls in reading order for the selector walk (juce/app/Focus.h): back icon, SELECT FX,
 * SYNC, the control boxes left to right (the rects fxpage_hit_* / fxpage_ctl_hit test). box[i] = x, y, w, h, id:
 * 1 back, 2 SELECT FX, 3 SYNC, 10 + FXHIT_* */
int fxpage_focus_boxes(const fxpage_model_t *m, int box[][5], int max)
{
    static const int CTL[][6] = {       /* ctl, x, y, w, h, FXHIT id */
        {FXCTL_EQ, 17, 184, 150, 71, FXHIT_BOX1}, {FXCTL_EQ, 171, 184, 150, 71, FXHIT_BOX2},
        {FXCTL_MMF, 17, 184, 150, 71, FXHIT_BOX1}, {FXCTL_MMF, 171, 194, 73, 61, FXHIT_A}, {FXCTL_MMF, 244, 194, 73, 61, FXHIT_B},
        {FXCTL_LOFI, 17, 184, 150, 71, FXHIT_BOX1}, {FXCTL_LOFI, 171, 184, 73, 71, FXHIT_A}, {FXCTL_LOFI, 244, 184, 73, 71, FXHIT_B},
        {FXCTL_LOFI, LOFI_TEX_X, 184, 150, 71, FXHIT_BOX2},
        {FXCTL_COMP, 94, 184, 73, 71, FXHIT_A}, {FXCTL_COMP, 167, 184, 73, 71, FXHIT_B}, {FXCTL_COMP, 244, 184, 73, 71, FXHIT_C},
        {FXCTL_DUCK, 94, 184, 150, 71, FXHIT_BOX1}};
    int n = 0, i;
#define FBOX(X, Y, W, H, ID) do { if (n < max) { box[n][0] = X; box[n][1] = Y; box[n][2] = W; box[n][3] = H; box[n][4] = ID; n++; } } while (0)
    FBOX(18, 36, 71, 50, 1);
    if (m->big) {                                              /* [fxpic] the title row, left to right */
        bigbtn_t b[BIG_BTNS];
        const int nb = big_buttons(m, b);
        FBOX(BIG_SEL_X, FXBIG_ROW, BIG_SEL_W, FXBIG_RH, 2);
        for (i = 0; i < nb; i++) FBOX(b[i].x, FXBIG_ROW, b[i].w, FXBIG_RH, b[i].id == BIG_SYNC ? 3 : 10 + b[i].id);
        return n;
    }
    FBOX(633, 115, 150, 57, 2);
    if (m->has_sync) { if (m->ctl == FXCTL_DUCK) FBOX(16, 184, 74, 71, 3); else FBOX(17, 184, 73, 71, 3); }
    for (i = 0; i < (int)(sizeof CTL / sizeof CTL[0]); i++)
        if (CTL[i][0] == m->ctl) FBOX(CTL[i][1], CTL[i][2], CTL[i][3], CTL[i][4], 10 + CTL[i][5]);
    if (m->ctl == FXCTL_LIST)                                   /* [uipolish] */
        for (i = 0; i < m->n_list && i < FXLIST_MAX; i++) FBOX(list_x(m, i), 184, 150, 71, 10 + FXHIT_L0 + i);
    if (m->freeze_btn && !m->freeze_dim) FBOX(479, 115, 150, 57, 4);   /* [uipolish] FREEZE TO PATTERN (id 4) */
#undef FBOX
    return n;
}

/* ---- SELECT FX picker ---- */
/* [fxvis] page 1 = stock's 11 tiles (page1), every later page 20 */
static int page1_n(const fxpicker_model_t *m) { return m->page1 > 0 && m->page1 < FXPICK_PAGE ? m->page1 : FXPICK_PAGE; }
/* [airwindows] tiles before the own-page group (ext), and the pages they take; without a group: all of them */
static int plain_n(const fxpicker_model_t *m) { return m->ext > 0 && m->ext < m->n ? m->ext : m->n; }
static int plain_pages(const fxpicker_model_t *m)
{
    const int p1 = page1_n(m), n = plain_n(m);
    return n <= p1 ? 1 : 1 + (n - p1 + FXPICK_PAGE - 1) / FXPICK_PAGE;
}
static int page_start(const fxpicker_model_t *m, int p)
{
    const int pp = plain_pages(m);
    if (p >= pp && plain_n(m) < m->n) return m->ext + (p - pp) * FXPICK_PAGE;
    return p <= 0 ? 0 : page1_n(m) + (p - 1) * FXPICK_PAGE;
}
static int page_end(const fxpicker_model_t *m, int p)
{
    const int e = p <= 0 ? page1_n(m) : page_start(m, p) + FXPICK_PAGE;
    const int n = p >= plain_pages(m) ? m->n : plain_n(m);
    return e < n ? e : n;
}
static int ext_page(const fxpicker_model_t *m) { return plain_n(m) < m->n && m->page >= plain_pages(m); }
static const int CELL_X[5] = {39, 188, 338, 487, 636}, CELL_Y[4] = {82, 172, 262, 352};

static void decide190(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    fxpicker_model_t *m = vctx;
    const char *k = p->key;
    (void)path;
    if (p->kind == P_TEXT) {
        if (PM_HAS(k, "text_011")) {                            /* title (stock wording UNVERIFIED) */
            static char title[48];                              /* [airwindows] "SELECT FX : AIRWINDOWS" */
            snprintf(title, sizeof title, "SELECT FX : %s", m->ext_title ? m->ext_title : "");
            ch->text = ext_page(m) ? title : "SELECT FX"; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE; ch->text_base = 18;
            ch->text_align = 1; ch->text_color = POPUP_RGB;
            return;
        }
        if (p->index >= 1 && p->index <= FXPICK_PAGE && page_start(m, m->page) + p->index <= page_end(m, m->page)) {
            const int t = page_start(m, m->page) + p->index - 1;    /* [fxapps] tile on the shown page */
            ch->text = m->caption[t]; ch->text_size = 20; ch->text_xscale = 90; ch->text_base = 19;   /* [merge] fx_picker.png */
            ch->text_align = 1; ch->text_color = t == m->current ? POPUP_SLC : POPUP_RGB;
            return;
        }
        ch->show = 0; return;
    }
    if (PM_HAS(k, "p1064_selectcursor")) { ch->show = 0; return; }   /* drawn below (stateless 9-slice) */
    if (PM_HAS(k, "_fxicon")) { ch->show = 0; return; }        /* drawn per cell below (tile order != stock codes) */
}

int fxpicker_pages(const fxpicker_model_t *m)
{
    return plain_pages(m) + (m->n - plain_n(m) + FXPICK_PAGE - 1) / FXPICK_PAGE;
}
int fxpicker_page_of(const fxpicker_model_t *m, int tile)
{
    const int p1 = page1_n(m);
    if (plain_n(m) < m->n && tile >= m->ext) return plain_pages(m) + (tile - m->ext) / FXPICK_PAGE;   /* [airwindows] */
    return tile < p1 ? 0 : 1 + (tile - p1) / FXPICK_PAGE;
}

/* [fxapps] page arrows (stock p0371_arrowl / p0372_arrowr, 18x16) in the title bar, only with more than one page */
#define ARROW_L_X 44
#define ARROW_R_X 738
#define ARROW_Y 39

void fxpicker_walk(fxpicker_model_t *m, emit_fn emit, void *ectx)
{
    if (sp16_offscreen) return;
    int i;
    const int pages = fxpicker_pages(m), first = page_start(m, m->page), last = page_end(m, m->page);
    skin_walk("190", 0, 0, decide190, m, emit, ectx);
    /* [merge] stock (fx_picker.png) marks the current tile only by its blue caption and icon: no cursor frame */
    for (i = first; i < last && i < FXPICK_MAX; i++) {
        const int c = i - first, x = CELL_X[c % 5] + 34, y = CELL_Y[c / 5] + 27;
        /* [uipolish] A22: no marker on our tiles any more (stray "+" pixels under the tiles); the pages tell them apart */
        if (m->code[i] >= 0) {
            char b[48];
            snprintf(b, sizeof b, "p%04d_fxicon%d_%s", 6101 + m->code[i], m->code[i] + 1, i == m->current ? "on" : "off");
            blit(emit, ectx, skin_picture(b), x, y, 100, 0);
        } else {                            /* [fxicons3] blue = current: three blues, not a tint (the depth stays) */
            const int ic = fxicon_of(m->own_icon[i]);
            blit(emit, ectx, ic >= 0 ? fxicon_picture(ic, 57, i == m->current) : m->own_icon[i], x, y, 100, 0);
        }
        if (m->push_cursor == i + 1) {      /* [push2flow] the Push list cursor: a 2 px white frame round the cell */
            const int fx = CELL_X[c % 5], fy = CELL_Y[c / 5];
            fill(emit, ectx, fx, fy, 125, 2, 0xffffffffu); fill(emit, ectx, fx, fy + 85, 125, 2, 0xffffffffu);
            fill(emit, ectx, fx, fy, 2, 87, 0xffffffffu); fill(emit, ectx, fx + 123, fy, 2, 87, 0xffffffffu);
        }
    }
    if (pages > 1) {
        char b[16];
        blit(emit, ectx, skin_picture("p0371_arrowl"), ARROW_L_X, ARROW_Y, m->page > 0 ? 100 : 30, 0);
        blit(emit, ectx, skin_picture("p0372_arrowr"), ARROW_R_X, ARROW_Y, m->page < pages - 1 ? 100 : 30, 0);
        snprintf(b, sizeof b, "%d/%d", m->page + 1, pages);
        text(emit, ectx, b, ARROW_R_X - 56, 54, 50, 24, 16, 90, 2, POPUP_RGB);
    }
}

int fxpicker_hit(const fxpicker_model_t *m, int x, int y)
{
    int i;
    const int first = page_start(m, m->page), last = page_end(m, m->page);
    if (!in(x, y, 27, 28, 746, 425)) return -2;
    if (fxpicker_pages(m) > 1 && y < 70) {                     /* title bar: generous arrow touch areas */
        if (x < ARROW_L_X + 60) return FXPICK_PREV;
        if (x >= ARROW_R_X - 42) return FXPICK_NEXT;
    }
    for (i = first; i < last && i < FXPICK_MAX; i++)
        if (in(x, y, CELL_X[(i - first) % 5], CELL_Y[(i - first) / 5], 125, 87)) return i;
    return -1;
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
