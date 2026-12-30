/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [touch] TRACK MENU > PLAYBACK full page, see pbdetail.h. Our own code; geometry and colours from LS_L_500 and the
 * stock screens (emulator, mastress.prj track 1: st_pb_*.png in the touch audit):
 *  - frame c083 1 px around 146..743 x 108..310; lane label column c083 148..160 with p4013_soundl / p4014_soundr;
 *    lane divider c083 at y 209; zero lines c154 (black 20 %) at the lane centres; mono = one lane 110..309;
 *  - grid lines c093 (GRID SNAP on: c094) across both lanes; loop area (LOOP ON, loop start .. end) white 30 %
 *    drawn over waveform and grid; outside the region c081 (black 60 %) over 162..742;
 *  - region frame c082 (white) 1 px: left line at start - 2, right line at end + 1, y 108..310 (overview 328..381);
 *  - loop line c092 (orange) 1 px at the loop start; handles p4001 (S, x start - 1, y 109), p4002 (E, right edge at
 *    end + 1 - 1, y 270), p4003 (L, x loop + 1, y 189), _2slc while dragged;
 *  - overview 162..742 x 330..379: whole file, region frame, loop area, zoom window (c083 lines + small arrows);
 *  - outer arrows p4011 / p4012 at (148, 372) / (749, 372); zoom guide p0360_guidebase2 (760, 143) + p0358_guideh. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "pbdetail.h"
#include "project.h"

#define C083 0xff474e5du
#define C082 0xffffffffu
#define C092 0xffffa300u
#define C093 0xff187d18u
#define C094 0xff00ff00u
#define C081 0x99000000u          /* black 60 % */
#define C154 0x33000000u          /* black 20 % */
#define LOOPFILL 0x4dffffffu      /* white 30 % (c152) */

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}
static void pic(emit_fn emit, void *ectx, const char *name, int x, int y)
{
    draw_op_t o;
    const image_t *im = skin_picture(name);
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100;
    emit(ectx, &o);
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

typedef struct { pbdetail_model_t *m; } walk_ctx;

static void decide500(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    pbdetail_model_t *m = ((walk_ctx *)vctx)->m;
    const char *k = p->key;
    if (PM_HAS(path, "/ref_1_L_100/")) {                       /* status bar: crumbs drawn by title_walk */
        home_decide(m->home, path, p, ch);
        if (PM_HAS(k, "_title") && !PM_HAS(k, "titlebase") && !PM_HAS(k, "titlehome")) ch->show = 0;
        if (PM_HAS(k, "f_1_p0051_titlejoint")) ch->show = 1;
        return;
    }
    if (PM_HAS(path, "/ref_1_L_110_1/")) {                     /* HOME header values (icons right of 486 hidden) */
        home_decide(m->home, path, p, ch);
        if (p->x >= 486 || PM_HAS(k, "p0202_projecticon") || !strcmp(k, "bt_1_p0001_genbtn")) ch->show = 0;
        return;
    }
    if (PM_HAS(path, "/ref_1_L_113/")) {                       /* header: back icon, track box */
        const int t = m->home->selected;
        if (p->kind == P_TEXT) {
            ch->text = m->home->track[t].name; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE;
            ch->text_base = 19; ch->text_inset = 4; ch->text_color = 0xffced3deu;   /* [uipolish] B5: stock ink x 558, y 56..70,
                                                                                     * grey 206,211,222 (song_lfo_full.png) */
            return;
        }
        if (PM_HAS(k, "p0223_padno1")) { static char n[24]; snprintf(n, sizeof n, "p%04d_padno%d", 223 + t, t + 1); ch->pic = n; return; }
        if (PM_HAS(k, "p0222_padindicator") || PM_HAS(k, "p0221_trackframe")) { ch->tint = m->home->track[t].color; return; }
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) { ch->show = 0; return; } /* the dock: trackmenu_walk_dock */
    if (p->kind == P_REF) return;
    if (!strncmp(k, "bt_", 3) && PM_HAS(k, "genbtn")) {         /* bt_1 SET SLICE, bt_2 SET SCALE, bt_4 REVERSE, bt_3 GRID SNAP */
        const int n = p->index == 1 ? 1 : p->index == 2 ? 2 : p->index == 4 ? 3 : 4;
        ch->state = m->pressed == n ? "2slc" : "1nrm";
        return;
    }
    if (PM_HAS(k, "p0021_indicator")) {                         /* ot_1 REVERSE (y 253), ot_2 GRID SNAP (y 323) */
        ch->state = (p->index == 1 ? m->reverse : m->grid_snap) ? "on" : "off";
        return;
    }
    if (PM_HAS(k, "p4021_setslice") || PM_HAS(k, "p4022_setscale") || PM_HAS(k, "p4023_reverse") || PM_HAS(k, "p4024_gridsnap")) return;
    ch->show = 0;                                               /* everything else is drawn below */
}

static void lanes(pbdetail_model_t *m, int *y0, int *h, int *n)
{
    if (m->stereo) { y0[0] = PBD_LANE_Y0; y0[1] = PBD_LANE_Y1; h[0] = h[1] = PBD_LANE_H; *n = 2; }
    else { y0[0] = PBD_LANE_Y0; h[0] = 199; *n = 1; }
}

static void walk_detail(pbdetail_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t col = m->home->track[m->home->selected].color | 0xff000000u;
    int y0[2], h[2], n, c, x, i;
    lanes(m, y0, h, &n);
    fill(emit, ectx, 145, 107, 600, 205, 0xff000000u);
    fill(emit, ectx, 146, 108, 598, 1, C083); fill(emit, ectx, 146, 310, 598, 1, C083);       /* frame */
    fill(emit, ectx, 146, 108, 1, 203, C083); fill(emit, ectx, 743, 108, 1, 203, C083);
    for (c = 0; c < n; c++) {
        fill(emit, ectx, 148, y0[c], 13, h[c], C083);                                            /* lane label column */
        pic(emit, ectx, c == 0 && m->stereo ? "p4013_soundl" : c == 1 ? "p4014_soundr" : "p4013_soundl", 149, y0[c] + 43);
    }
    if (m->stereo) fill(emit, ectx, 147, 209, 596, 1, C083);                                     /* lane divider */
    if (m->wl) {                                                 /* [wavelook] */
        wl_lane_t L[2];
        for (c = 0; c < n; c++) { L[c].y = y0[c] - PBD_LANE_Y0; L[c].h = h[c]; L[c].col = m->tdet[c]; L[c].gain = 1.0f + 0.5f * (float)clampi(m->vzoom, 0, 4); }   /* [vzoom] */
        m->wl(WLS_PB_DETAIL, PBD_X, PBD_LANE_Y0, PBD_W, 199, L, n, col, emit, ectx);
    } else
    for (c = 0; c < n; c++) {                                                                     /* waveform */
        const float mid = y0[c] + h[c] * 0.5f, half = h[c] * 0.5f * (1.0f + 0.5f * (float)clampi(m->vzoom, 0, 4));   /* [vzoom] */
        for (x = 0; x < PBD_W; x++) {
            int a, b;
            if (!m->dhas[x]) continue;
            a = (int)(mid - m->dmax[c][x] * half); b = (int)(mid - m->dmin[c][x] * half) + 1;
            a = clampi(a, y0[c], y0[c] + h[c] - 1); b = clampi(b, a + 1, y0[c] + h[c]);
            fill(emit, ectx, PBD_X + x, a, 1, b - a, col);
        }
        fill(emit, ectx, PBD_X, (int)mid, PBD_W, 1, col);                                         /* zero line: track colour */
        fill(emit, ectx, PBD_X, (int)mid, PBD_W, 1, C154);
    }
    for (i = 0; i < m->ngrid; i++)                                                                /* grid */
        if (m->grid_x[i] >= PBD_X && m->grid_x[i] < PBD_X + PBD_W) {
            fill(emit, ectx, m->grid_x[i], PBD_LANE_Y0, 1, m->stereo ? PBD_LANE_H : 199, m->grid_snap ? C094 : C093);
            if (m->stereo) fill(emit, ectx, m->grid_x[i], PBD_LANE_Y1, 1, PBD_LANE_H, m->grid_snap ? C094 : C093);
        }
    if (m->loop_on && m->loop_x >= -1000) {                                                       /* loop area */
        /* [tidy4] REVERSE: loop_x is the mirrored loop point (the page's); the loop runs from it back to S */
        const int a = m->reverse ? clampi(m->start_x - 1, PBD_X, PBD_X + PBD_W) : clampi(m->loop_x + 2, PBD_X, PBD_X + PBD_W);
        const int b = m->reverse ? clampi(m->loop_x, PBD_X, PBD_X + PBD_W) : clampi(m->end_x + 1, PBD_X, PBD_X + PBD_W);
        for (c = 0; c < n; c++) fill(emit, ectx, a, y0[c], b - a, h[c], LOOPFILL);
    }
    {                                                                                             /* grey-down */
        const int a = clampi(m->start_x - 1, PBD_X, PBD_X + PBD_W), b = clampi(m->end_x + 1, PBD_X, PBD_X + PBD_W);
        for (c = 0; c < n; c++) {
            fill(emit, ectx, PBD_X, y0[c], a - PBD_X, h[c], C081);
            fill(emit, ectx, b, y0[c], PBD_X + PBD_W - b, h[c], C081);
        }
    }
    if (m->play_x >= PBD_X - 2 && m->play_x <= PBD_X + PBD_W + 1)                                  /* [pbplay] playhead */
    {   /* stock (emulator): rows 110..307; the lane gap (208 / 210 black, 209 c083) and the zero lines (c154) are drawn
         * over it */
        playhead_draw(m->play_x, PBD_LANE_Y0, 307, 1, emit, ectx);
        if (m->stereo) { fill(emit, ectx, m->play_x - 1, 208, 4, 3, 0xff000000u); fill(emit, ectx, m->play_x - 1, 209, 4, 1, C083); }
        if (!m->wl) for (c = 0; c < n; c++) fill(emit, ectx, m->play_x - 1, (int)(y0[c] + h[c] * 0.5f), 4, 1, C154);
    }
    {                                                                                             /* region frame */
        const int l = m->start_x - 2, r = m->end_x + 1;
        const int a = clampi(l, 147, 743), b = clampi(r, 147, 743);
        if (l >= 147 && l <= 742) fill(emit, ectx, l, 108, 1, 203, C082);
        if (r >= 147 && r <= 742) fill(emit, ectx, r, 108, 1, 203, C082);
        if (b > a) { fill(emit, ectx, a, 108, b - a + 1, 1, C082); fill(emit, ectx, a, 310, b - a + 1, 1, C082); }
    }
    if (m->loop_on && m->loop_x >= PBD_X && m->loop_x < PBD_X + PBD_W) {                          /* loop line + L */
        fill(emit, ectx, m->loop_x, 109, 1, 201, C092);
    }
    if (m->reverse) {   /* [tidy4] stock REVERSE (emulator): S = p4004 at the region end (x end - 40, y 109), E = p4005 at
                         * the start (x start - 1, y 270); L = p4006 left of the mirrored loop line (UNVERIFIED place) */
        if (m->end_x >= PBD_X && m->end_x <= PBD_X + PBD_W + 40)
            pic(emit, ectx, m->drag == 1 ? "p4004_startbtnrev_2slc" : "p4004_startbtnrev_1nrm", m->end_x - 40, 109);
        if (m->start_x >= PBD_X - 40 && m->start_x <= PBD_X + PBD_W)
            pic(emit, ectx, m->drag == 2 ? "p4005_endbtnrev_2slc" : "p4005_endbtnrev_1nrm", m->start_x - 1, 270);
        if (m->loop_on && m->loop_x >= PBD_X && m->loop_x <= PBD_X + PBD_W + 40)
            pic(emit, ectx, m->drag == 3 ? "p4006_loopbtnrev_2slc" : "p4006_loopbtnrev_1nrm", m->loop_x - 41, 189);
        return;
    }
    if (m->start_x >= PBD_X - 40 && m->start_x <= PBD_X + PBD_W)
        pic(emit, ectx, m->drag == 1 ? "p4001_startbtn_2slc" : "p4001_startbtn_1nrm", m->start_x - 1, 109);
    if (m->end_x >= PBD_X && m->end_x <= PBD_X + PBD_W + 40)
        pic(emit, ectx, m->drag == 2 ? "p4002_endbtn_2slc" : "p4002_endbtn_1nrm", m->end_x - 40, 270);
    if (m->loop_on && m->loop_x >= PBD_X - 40 && m->loop_x <= PBD_X + PBD_W)
        pic(emit, ectx, m->drag == 3 ? "p4003_loopbtn_2slc" : "p4003_loopbtn_1nrm", m->loop_x + 1, 189);
}

static void walk_overview(pbdetail_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t col = m->home->track[m->home->selected].color | 0xff000000u;
    const int mid = PBD_OV_Y + PBD_OV_H / 2;
    int x;
    fill(emit, ectx, 161, 328, 583, 54, 0xff000000u);
    fill(emit, ectx, 161, 328, 583, 1, C083); fill(emit, ectx, 161, 381, 583, 1, C083);
    fill(emit, ectx, 743, 328, 1, 54, C083);
    if (m->wl) {                                                 /* [wavelook] */
        wl_lane_t L; L.y = 0; L.h = PBD_OV_H; L.col = m->tov; L.gain = 1.0f;
        m->wl(WLS_PB_OVER, PBD_X, PBD_OV_Y, PBD_W, PBD_OV_H, &L, 1, col, emit, ectx);
    } else if (m->ov_minmax) {                                   /* [pbplay] JUCE drawChannel, zoom 1.0, +-0.3 px */
        const float my = PBD_OV_Y + PBD_OV_H * 0.5f, k = PBD_OV_H * 127.0f / 256.0f;
        for (x = 0; x < PBD_W; x++) {
            int a = (int)floorf(my - m->omax[x] * k - 0.3f + 0.5f), b = (int)floorf(my - m->omin[x] * k + 0.3f + 0.5f);
            a = clampi(a, PBD_OV_Y, PBD_OV_Y + PBD_OV_H - 1); b = clampi(b, a + 1, PBD_OV_Y + PBD_OV_H);
            fill(emit, ectx, PBD_X + x, a, 1, b - a, col);
        }
    } else
    for (x = 0; x < PBD_W; x++) {
        const int a = (int)(m->opk[x] * 25.0f);
        fill(emit, ectx, PBD_X + x, mid - a, 1, 2 * a + 1, col);
    }
    if (m->ov_play_x >= PBD_X - 2 && m->ov_play_x <= PBD_X + PBD_W + 1)                          /* [pbplay] playhead, */
        playhead_draw(m->ov_play_x, PBD_OV_Y, 378, 0, emit, ectx);   /* under the loop fill (stock); rows 330..378 (emulator) */
    if (m->loop_on) {
        const int a = m->reverse ? clampi(m->ov_start_x - 1, PBD_X, PBD_X + PBD_W) : clampi(m->ov_loop_x + 2, PBD_X, PBD_X + PBD_W);
        const int b = m->reverse ? clampi(m->ov_loop_x, PBD_X, PBD_X + PBD_W) : clampi(m->ov_end_x + 1, PBD_X, PBD_X + PBD_W);
        fill(emit, ectx, a, 329, b - a, 52, LOOPFILL);
        fill(emit, ectx, clampi(m->ov_loop_x, PBD_X, PBD_X + PBD_W - 1), 329, 1, 52, C092);
    }
    {
        const int l = clampi(m->ov_start_x - 2, 161, 743), r = clampi(m->ov_end_x + 1, 161, 743);
        fill(emit, ectx, l, 328, 1, 54, C082); fill(emit, ectx, r, 328, 1, 54, C082);
        fill(emit, ectx, l, 328, r - l + 1, 1, C082); fill(emit, ectx, l, 381, r - l + 1, 1, C082);
    }
    if (m->win_x1 > m->win_x0) {                                                                  /* zoom window */
        fill(emit, ectx, m->win_x0, 329, 1, 52, C083);
        fill(emit, ectx, m->win_x1, 329, 1, 52, C083);
        pic(emit, ectx, "p4011_guidearrowl", m->win_x0 - 12, 372);
        pic(emit, ectx, "p4012_guidearrowr", m->win_x1 + 3, 372);
    }
    pic(emit, ectx, "p4011_guidearrowl", 148, 372);
    pic(emit, ectx, "p4012_guidearrowr", 749, 372);
}

/* [touch2] the same header for another TRACK MENU full page (stock L_600 AMP ENVELOPE: status bar crumbs
 * HOME > TRACK MENU > <crumb2>, back icon, BPM ... BAR:BEAT:STEP, the track box): y 0..99 only */
static void decide_head(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    if (!PM_HAS(path, "/ref_1_L_100/") && !PM_HAS(path, "/ref_1_L_110_1/") && !PM_HAS(path, "/ref_1_L_113/")) {
        if (p->kind != P_REF) ch->show = 0;
        return;
    }
    decide500(vctx, path, p, ch);
}
void pbdetail_walk_header(home_model_t *home, const char *crumb2, emit_fn emit, void *ectx)
{
    static pbdetail_model_t m;                                  /* UI thread; only .home is read by the header */
    walk_ctx w;
    m.home = home;
    w.m = &m;
    fill(emit, ectx, 0, 0, SCREEN_W, 100, 0xff000000u);
    skin_walk("500", 0, 0, decide_head, &w, emit, ectx);
    title_walk("p0062_titletrackmenu", crumb2, emit, ectx);
    home_walk_header(home, emit, ectx);
}

void pbdetail_walk(pbdetail_model_t *m, emit_fn emit, void *ectx)
{
    walk_ctx w;
    w.m = m;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    skin_walk("500", 0, 0, decide500, &w, emit, ectx);
    title_walk("p0062_titletrackmenu", "p0064_titleplayback", emit, ectx);
    home_walk_header(m->home, emit, ectx);
    if (m->nosample) {                                          /* [integrate] stock (emulator, scenes_pb_nosample.png):
                                                                   the empty frame 160..743 x 108..310, no lanes /
                                                                   handles / overview */
        fill(emit, ectx, 160, 108, 584, 1, C083); fill(emit, ectx, 160, 310, 584, 1, C083);
        fill(emit, ectx, 160, 108, 1, 203, C083); fill(emit, ectx, 743, 108, 1, 203, C083);
    } else {
        walk_detail(m, emit, ectx);
        walk_overview(m, emit, ectx);
    }
    pic(emit, ectx, "p0360_guidebase2", 754, 138);                                                /* zoom guide */
    pic(emit, ectx, m->guide_v ? "p0357_guidev" : "p0358_guideh", 766, 172);                         /* [vzoom] SHIFT: vertical */
}

static int in(int x, int y, int bx, int by, int bw, int bh) { return sp16_in(x, y, bx, by, bw, bh); }   /* [touch2] records the rect */
int pbdetail_button_at(int x, int y)
{
    int i;
    for (i = 0; i < 4; i++) if (in(x, y, 18, 108 + 70 * i, 112, 64)) return i + 1;
    return 0;
}
int pbdetail_handle_at(const pbdetail_model_t *m, int x, int y)
{
    if (m->reverse) {                                           /* [tidy4] REVERSE: S right, E left, L left of its line */
        if (in(x, y, m->end_x - 40, 109, 41, 40)) return 1;
        if (in(x, y, m->start_x - 1, 270, 41, 40)) return 2;
        if (m->loop_on && in(x, y, m->loop_x - 41, 189, 41, 42)) return 3;
        return 0;
    }
    if (in(x, y, m->start_x - 1, 109, 41, 40)) return 1;
    if (in(x, y, m->end_x - 40, 270, 41, 40)) return 2;
    if (m->loop_on && in(x, y, m->loop_x + 1, 189, 41, 42)) return 3;
    return 0;
}
int pbdetail_overview_at(int x, int y) { return in(x, y, PBD_X, 328, PBD_W, 54); }
int pbdetail_arrow_at(int x, int y)
{
    if (in(x, y, 145, 330, 19, 50)) return -1;                  /* */
    if (in(x, y, 741, 330, 59, 50)) return 1;
    return 0;
}
int pbdetail_hit_back(int x, int y) { return in(x, y, 18, 36, 71, 50); }
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
