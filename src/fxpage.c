/* [fxframe] FX pages + SELECT FX picker (see fxpage.h). Our own code; geometry from the skin layouts:
 *  LS_L_610 (FX page base: icon 25,112; name l_1_text_061 95,131 255x24; ON/OFF + MASTER|SEND radio (send/master FX
 *  only: hidden for an insert slot, UNVERIFIED); SELECT FX bt_2_p5105_fxglobalbtn 633,115 150x57 + p5161_selectfx),
 *  LS_L_618 knob row (ref_N_L_616 at x 18/157/295/433/571/709, y 278), LS_L_616 knob (base/gauge 2,24 67x66; knob
 *  6,32; indicator 12,35; centre marker 30,10), LS_L_611 SYNC button (bt 17,184 73x71, p5164_sync 21,201, indicator
 *  26,190 54x4), LS_L_121 dock cell (record frame 3,7 81x15 = a step lock is shown; label 6,10 75x9),
 *  LS_L_190 picker (popup frame, 20 cells bt_N_p1064_selectcursor 125x87, icons o_1_p61NN 57x57 at +34,+27,
 *  captions c_N_text_032 at +0,+10 125x24, title c_1_text_011 151,37 498x24).
 * Knobs: [merge] stock's pictures turned / pie-masked with OP_IMAGE_XF (gauge p5144, indicator p5142), see knob(). */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "sp16.h"
#include "fxpage.h"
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

/* [merge] TAPE ECHO picker / page icon when /root/data/sp16app_skin/fx_tapeecho.png is absent: two tape reels and the
 * tape over a head, flat, in stock's icon greys (p61xx_off: 189,190,198 / 140,146,148), 57x57, 4x4 supersampled. */
/* [uipolish] scaled into stock's 42 x 37 icon box (x 7.5 .. 49.5, y 10 .. 47; it was 48 px wide): ink x 9 .. 48,
 * y 12 .. 46 */
static int tape_shape(float x, float y)                 /* 0 none, 1 light, 2 dark */
{
    static const float RX[2] = {18.5f, 38.5f};
    int k;
    for (k = 0; k < 2; k++) {
        const float dx = x - RX[k], dy = y - 22.0f, d = sqrtf(dx * dx + dy * dy);
        if (d <= 9.8f) {
            float a = atan2f(dy, dx) * 180.0f / 3.14159265f + 90.0f;
            if (a < 0) a += 360.0f;
            a = fmodf(a, 120.0f);
            if (d >= 3.8f && d <= 7.4f && a > 25.0f && a < 95.0f) return 0;   /* three windows */
            if (d > 1.7f && d < 2.7f) return 0;                                /* hub ring */
            return 1;
        }
    }
    if (y >= 33.0f && y <= 35.5f && x >= 18.5f && x <= 38.5f) return 2;      /* tape between the reels */
    if (x >= 23.0f && x <= 34.0f && y >= 38.0f && y <= 46.0f) return 2;      /* head */
    if (x >= 26.0f && x <= 31.0f && y > 35.5f && y < 38.0f) return 2;
    return 0;
}

static const image_t *tape_icon(void)
{
    static image_t im;
    static uint32_t px[57 * 57];
    int x, y, i, j;
    if (im.px) return &im;
    for (y = 0; y < 57; y++)
        for (x = 0; x < 57; x++) {
            int n1 = 0, n2 = 0;
            for (j = 0; j < 4; j++)
                for (i = 0; i < 4; i++) {
                    const int s = tape_shape(x + (i + 0.5f) / 4.0f, y + (j + 0.5f) / 4.0f);
                    n1 += s == 1; n2 += s == 2;
                }
            if (!n1 && !n2) { px[y * 57 + x] = 0; continue; }
            px[y * 57 + x] = (uint32_t)((n1 + n2) * 255 / 16) << 24 | (n1 >= n2 ? 0xbdbec6u : 0x8c9294u);
        }
    im.w = 57; im.h = 57; im.px = px;
    return &im;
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
    snprintf(path, sizeof path, "/root/data/sp16app_skin/%s.png", name);
    cache[i].im = png_load(path);
    /* [merge] code-drawn fallback; [fxapps] cached too (it was returned once, then NULL: the TAPE ECHO icon vanished) */
    if (!cache[i].im && !strcmp(name, "fx_tapeecho")) cache[i].im = (image_t *)tape_icon();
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
    const image_t *src;
    int x, y;
    if (im.px) return &im;
    src = skin_picture("p0521_headfx2");
    if (!src || src->w < 60) return NULL;
    px = malloc((size_t)src->w * src->h * sizeof *px);
    if (!px) return NULL;
    memcpy(px, src->px, (size_t)src->w * src->h * sizeof *px);
    for (y = 0; y < src->h; y++)
        for (x = 26; x < 50; x++) px[y * src->w + x] = src->px[y * src->w + x - 24];
    im.w = src->w; im.h = src->h; im.px = px;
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
        kv[i].label = k->label_pic[0] ? k->label_pic : NULL;
        snprintf(kv[i].value, sizeof kv[i].value, "%s", k->value);
        kv[i].gauge = m->full ? 0 : k->bipolar ? 2 : 1;          /* [merge] stock's full page: no bars */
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
        if (!k->label_pic[0]) dock_text_label(emit, ectx, k->label, i, k->lockable, 0);   /* [uipolish] B4: the pictures' look */
    }
    if (!m->full)                                              /* [modvis] the live value on the dock's bars */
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
    if (strstr(path, "/ref_1_L_100/")) {                       /* status bar: crumbs drawn by title_walk */
        home_decide(m->home, path, p, ch);
        if (strstr(k, "_title") && !strstr(k, "titlebase") && !strstr(k, "titlehome")) ch->show = 0;
        if (strstr(k, "f_1_p0051_titlejoint")) ch->show = 1;
        return;
    }
    if (strstr(path, "/ref_1_L_110_1/")) {
        home_decide(m->home, path, p, ch);
        if (p->x >= 486 || strstr(k, "p0202_projecticon") || !strcmp(k, "bt_1_p0001_genbtn")) ch->show = 0;
        return;
    }
    if (strstr(path, "/ref_1_L_113/") && m->bus) { ch->show = 0; return; }   /* [mixout] bus page: normal header */
    if (strstr(path, "/ref_1_L_113/")) {
        const int t = m->home->selected;
        if (p->kind == P_TEXT) {                                /* the track's sample name in the track box */
            ch->text = m->home->track[t].name; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE;
            ch->text_base = 19; ch->text_inset = 4; ch->text_color = 0xffced3deu;   /* [uipolish] stock (song_lfo_full / tt_cc1_full) */
            return;
        }
        if (strstr(k, "p0223_padno1")) { static char n[24]; snprintf(n, sizeof n, "p%04d_padno%d", 223 + t, t + 1); ch->pic = n; return; }
        if (strstr(k, "p0222_padindicator") || strstr(k, "p0221_trackframe")) { ch->tint = track_color(m); return; }
        return;
    }
    if (strstr(path, "/ref_1_L_120/")) { ch->show = 0; return; } /* the dock is drawn by walk_dock */
    if (p->kind == P_REF) return;
    if (p->kind == P_TEXT) {
        if (strstr(k, "text_061")) {
            /* [fxstock2] stock's size (G9); [uipolish] stock's title pictures start 1 px further right, and their
             * widths do not follow one xscale (DELAY 52, COMPRESSOR 110, 2 BAND EQ 89 px ...): stock's names get the
             * xscale that matches their picture's ink width (measured on the fx_compare captures), ours 90 */
            ch->text = m->name; ch->text_size = 21; ch->text_xscale = title_xscale(m->name);
            ch->text_base = 19; ch->text_inset = 5; ch->text_color = NAME_RGB;
            return;
        }
        ch->show = 0; return;
    }
    if (strstr(k, "p5119_fxicon1")) {
        const char *b = icon_base(m->fx_index);
        if (!b) { ch->show = 0; return; }
        ch->pic = b; ch->state = "1nrm";
        return;
    }
    if (m->bus) {                                               /* [mixout] MASTER | SEND radio (stock u_mode capture) */
        if (strstr(k, "p0022_indicatorl")) { ch->state = m->bus_master ? "on" : "off"; return; }
        if (strstr(k, "p0024_indicatorr")) { ch->state = m->bus_master ? "off" : "on"; return; }
        if (strstr(k, "fxradiobtn")) { ch->state = "1nrm"; return; }
        if (strstr(k, "p5162_master") || strstr(k, "p5163_send")) { ch->show = 0; return; }   /* drawn on top below */
    }
    /* insert slot: no ON/OFF lever, no MASTER|SEND radio (send/master FX page only) */
    if (strstr(k, "indicator") || strstr(k, "p5187_fxonoff") || strstr(k, "fxradiobtn") || strstr(k, "p5162_master")
        || strstr(k, "p5163_send") || !strcmp(k, "bt_1_p5105_fxglobalbtn")) { ch->show = 0; return; }
}

static void decide616(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    (void)vctx; (void)path;
    if (strstr(p->key, "centermarker") || strstr(p->key, "knobindicator") || strstr(p->key, "fxknobgauge")) ch->show = 0;
}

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
    o.angle = 0; o.px = x0 + 2 + 33.5f; o.py = y0 + 24 + 33.0f; o.arc_from = from; o.arc_to = to;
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
        xf(emit, ectx, skin_picture("p5144_fxknobgauge"), x0 + 2, y0 + 24, col, 0, x0 + 2 + 33.5f, y0 + 24 + 33.0f, from, to);
    if (k->live_on) knob_live(k, col, from, to, val, x0, y0, emit, ectx);       /* [modvis] under the pointer */
    xf(emit, ectx, skin_picture("p5142_knobindicator"), x0 + 12, y0 + 35, col, val, x0 + 12 + 23.5f, y0 + 35 + 25.0f, 0, 0);
}

/* ---- [fxvis] response picture, SHIFT marker, knob dots ---- */
float fxcurve_hz(int i) { return 20.0f * powf(1000.0f, (float)i / (float)(FXCURVE_N - 1)); }

/* [uipolish] the curve's centre row: +-FXCURVE_DB over the box, clamped so the 2 px line keeps a 2 px inner margin
 * (ink rows Y + 3 .. Y + H - 4: a cut past the cutoff runs as a floor 2 px above the frame, never on it) */
static float curve_y(float db)
{
    const float mid = FXCURVE_Y + FXCURVE_H * 0.5f, half = FXCURVE_H * 0.5f - 4.0f;
    float y = mid - db / FXCURVE_DB * half;
    if (y < FXCURVE_Y + 4.0f) y = FXCURVE_Y + 4.0f;
    if (y > FXCURVE_Y + FXCURVE_H - 4.0f) y = FXCURVE_Y + FXCURVE_H - 4.0f;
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

static void walk_curve(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static const float DEC[3] = {100.0f, 1000.0f, 10000.0f};
    const uint32_t rgb = track_color(m) & 0x00ffffffu;
    const int X = m->curve_w ? m->curve_x : FXCURVE_X, W = m->curve_w ? m->curve_w : FXCURVE_W;   /* [fxstock2] */
    const int N = m->curve_n > 1 && m->curve_n <= FXCURVE_N ? m->curve_n : W - 2;
    int i;
    fill(emit, ectx, X, FXCURVE_Y, W, FXCURVE_H, GRAPH_FRAME);
    fill(emit, ectx, X + 1, FXCURVE_Y + 1, W - 2, FXCURVE_H - 2, GRAPH_BG);
    for (i = 0; i < 3; i++) {
        const int c = (int)(logf(DEC[i] / 20.0f) / logf(1000.0f) * (N - 1) + 0.5f);
        fill(emit, ectx, X + 1 + c, FXCURVE_Y + 1, 1, FXCURVE_H - 2, GRAPH_LINE);
    }
    fill(emit, ectx, X + 1, (int)(FXCURVE_Y + FXCURVE_H * 0.5f), W - 2, 1, GRAPH_LINE);   /* 0 dB */
    {
        static float xs[FXCURVE_N], ys[FXCURVE_N];                 /* [uipolish] one AA stroke (UI thread) */
        for (i = 0; i < N; i++) { xs[i] = X + 1 + i + 0.5f; ys[i] = curve_y(m->curve_db[i]); }
        stroke(emit, ectx, xs, ys, N, 2.0f, rgb, X + 1, X + W - 2, FXCURVE_Y + 1, FXCURVE_Y + FXCURVE_H - 2);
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
static void rm_add(int x, int y, uint32_t rgb, float a)
{
    uint32_t *p, o;
    int k;
    if (x < 0 || y < 0 || x >= RM_W || y >= RM_H || a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    p = &rm_px[y * RM_W + x]; o = *p;
    for (k = 0; k < 3; k++) {                          /* additive light, clamped */
        const int sh = 16 - 8 * k;
        int c = (int)(o >> sh & 255) + (int)((float)(rgb >> sh & 255) * a);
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
    const uint32_t line = GRAPH_FRAME & 0x00ffffffu, faint = GRAPH_LINE & 0x00ffffffu;
    float flash = 0.0f;
    int i, k, x, y;
    for (i = 0; i < RM_W * RM_H; i++) rm_px[i] = GRAPH_BG;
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
                if (dd > 3.5f && dd < 7.5f) rm_add(x, y, 0xffffff, flash * (1.0f - (dd - 3.5f) / 4.0f));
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
    for (i = 0; i < RM_W * RM_H; i++) rm_px[i] = GRAPH_BG;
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
    rm_ring(cx, cy, maxr, GRAPH_LINE & 0x00ffffffu, 1.0f, 0, 0, RM_W - 1, RM_H - 1);   /* how far it reaches */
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
    rm_disc(cx, cy, r, GRAPH_FRAME & 0xffffffu);
    rm_disc(cx, cy, r - 2.0f, 0x2b3038u);
    for (i = 0; i < 3; i++) {
        const float a = rot + i * 2.0943951f;
        rm_disc(cx + cosf(a) * r * 0.55f, cy + sinf(a) * r * 0.55f, r * 0.21f, GRAPH_BG & 0xffffffu);
    }
    rm_disc(cx, cy, r * 0.17f, GRAPH_FRAME & 0xffffffu);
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
    const uint32_t tape = 0x6b4a36, head = GRAPH_FRAME & 0xffffffu;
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
        for (x = hx - 8; x <= hx + 8; x++) rm_px[((int)top + 4) * RM_W + x] = 0xff6b717bu;   /* a lighter top edge */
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
    if (strstr(k, "p5171_sourcetrigger") || !strcmp(k, "ds_1_c004")) return;
    if (m->src_track >= 1 && m->src_track <= 16) {
        if (strstr(k, "p0222_padindicator")) { ch->tint = m->src_color; return; }
        if (strstr(k, "p0223_padno1")) { snprintf(padno, sizeof padno, "p%04d_padno%d", 222 + m->src_track, m->src_track); ch->pic = padno; return; }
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
            const uint32_t dim = 0xff5a6973u;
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
    if (!strstr(path, "/ref_1_L_110_1/")) { if (p->kind != P_REF) ch->show = 0; return; }   /* only the header row */
    home_decide(m->home, path, p, ch);
    if (strstr(p->key, "mixericon")) ch->state = "on";
    if (!strcmp(p->key, "bt_3_p0016_trsptbtn")) ch->state = "2slc";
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
    if (m->fx_index < 0 && m->own_icon) blit(emit, ectx, m->own_icon, 25, 112, 100, 0);   /* [uipolish] the 57 tile where stock's sits (was +10,+9) */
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
    snprintf(crumb, sizeof crumb, "%s", m->slot == 0 ? "p0069_titlefx1" : "p0070_titlefx2");
    if (m->bus) {                                              /* [mixout] MIXER's header row + MASTER | SEND texts */
        skin_walk("260", 0, 0, decide_bushdr, &w, emit, ectx);
        blit(emit, ectx, skin_picture("p5162_master"), 482, 126, 100, 0);
        blit(emit, ectx, skin_picture("p5163_send"), 557, 126, 100, 0);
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
void fxpage_dockbar_box(int k, int r[4])
{
    static const int CX[6] = {11, 150, 288, 426, 564, 702};
    r[0] = CX[k < 0 ? 0 : k > 5 ? 5 : k] + 8; r[1] = 405 + 49 - 2; r[2] = 74; r[3] = 7;
}
void fxpage_curve_box(const fxpage_model_t *m, int r[4])
{
    r[0] = m->curve_w ? m->curve_x : FXCURVE_X; r[1] = FXCURVE_Y; r[2] = m->curve_w ? m->curve_w : FXCURVE_W; r[3] = FXCURVE_H;
}

static int in(int x, int y, int bx, int by, int bw, int bh) { return sp16_in(x, y, bx, by, bw, bh); }   /* [touch2] records the rect */
int fxpage_hit_busmode(int x, int y) { return in(x, y, 479, 115, 75, 57) ? 1 : in(x, y, 554, 115, 75, 57) ? 2 : 0; }   /* [mixout] */
int fxpage_hit_back(int x, int y) { return in(x, y, 18, 36, 71, 50); }
int fxpage_hit_selectfx(int x, int y) { return in(x, y, 633, 115, 150, 57); }
int fxpage_hit_freeze(int x, int y) { return in(x, y, 479, 115, 150, 57); }   /* [freeze] */
int fxpage_hit_sync(int x, int y) { return in(x, y, 17, 184, 73, 71); }
int fxpage_hit_sync_m(const fxpage_model_t *m, int x, int y)
{
    return m->ctl == FXCTL_DUCK ? in(x, y, 16, 184, 74, 71) : in(x, y, 17, 184, 73, 71);
}
int fxpage_ctl_hit(const fxpage_model_t *m, int x, int y)    /* [fxstock2] */
{
    switch (m->ctl) {
    case FXCTL_EQ: return in(x, y, 17, 184, 150, 71) ? FXHIT_BOX1 : in(x, y, 171, 184, 150, 71) ? FXHIT_BOX2 : FXHIT_NONE;
    case FXCTL_MMF: return in(x, y, 17, 184, 150, 71) ? FXHIT_BOX1 : in(x, y, 171, 194, 73, 61) ? FXHIT_A : in(x, y, 244, 194, 73, 61) ? FXHIT_B : FXHIT_NONE;
    case FXCTL_LOFI: return in(x, y, 17, 184, 150, 71) ? FXHIT_BOX1 : in(x, y, 171, 184, 73, 71) ? FXHIT_A : in(x, y, 244, 184, 73, 71) ? FXHIT_B : FXHIT_NONE;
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
        {FXCTL_COMP, 94, 184, 73, 71, FXHIT_A}, {FXCTL_COMP, 167, 184, 73, 71, FXHIT_B}, {FXCTL_COMP, 244, 184, 73, 71, FXHIT_C},
        {FXCTL_DUCK, 94, 184, 150, 71, FXHIT_BOX1}};
    int n = 0, i;
#define FBOX(X, Y, W, H, ID) do { if (n < max) { box[n][0] = X; box[n][1] = Y; box[n][2] = W; box[n][3] = H; box[n][4] = ID; n++; } } while (0)
    FBOX(18, 36, 71, 50, 1);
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
static int page_start(const fxpicker_model_t *m, int p) { return p <= 0 ? 0 : page1_n(m) + (p - 1) * FXPICK_PAGE; }
static int page_end(const fxpicker_model_t *m, int p)
{
    const int e = p <= 0 ? page1_n(m) : page_start(m, p) + FXPICK_PAGE;
    return e < m->n ? e : m->n;
}
static const int CELL_X[5] = {39, 188, 338, 487, 636}, CELL_Y[4] = {82, 172, 262, 352};

static void decide190(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    fxpicker_model_t *m = vctx;
    const char *k = p->key;
    (void)path;
    if (p->kind == P_TEXT) {
        if (strstr(k, "text_011")) {                            /* title (stock wording UNVERIFIED) */
            ch->text = "SELECT FX"; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE; ch->text_base = 18;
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
    if (strstr(k, "p1064_selectcursor")) { ch->show = 0; return; }   /* drawn below (stateless 9-slice) */
    if (strstr(k, "_fxicon")) { ch->show = 0; return; }        /* drawn per cell below (tile order != stock codes) */
}

int fxpicker_pages(const fxpicker_model_t *m)
{
    const int p1 = page1_n(m);
    return m->n <= p1 ? 1 : 1 + (m->n - p1 + FXPICK_PAGE - 1) / FXPICK_PAGE;
}
int fxpicker_page_of(const fxpicker_model_t *m, int tile)
{
    const int p1 = page1_n(m);
    return tile < p1 ? 0 : 1 + (tile - p1) / FXPICK_PAGE;
}

/* [fxapps] page arrows (stock p0371_arrowl / p0372_arrowr, 18x16) in the title bar, only with more than one page */
#define ARROW_L_X 44
#define ARROW_R_X 738
#define ARROW_Y 39

void fxpicker_walk(fxpicker_model_t *m, emit_fn emit, void *ectx)
{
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
        } else blit(emit, ectx, m->own_icon[i], x, y, 100, i == m->current ? 0xff59a8d5u : 0);   /* blue = current */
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
