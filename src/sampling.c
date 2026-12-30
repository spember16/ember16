/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [sampling] SAMPLING/EDIT + LIVE SAMPLING walkers, see sampling.h. Our own code; geometry and colours from LS_L_503 /
 * LS_L_700 / LS_ColorList and the stock captures (emulator, stock 1.60):
 *  SAMPLING/EDIT: buttons bt_1 REC (108), bt_3 SOFT LIMITER (178), bt_4 EDIT (248), bt_5 SAVE CHANGES (318) at x 18,
 *  112x64 ([normalize] ours: five of 112x50 at a 56 px pitch, NORMALIZE fourth), indicators p4051 (REC, red) / p0021 (SOFT LIMITER); INPUT label p4061 + scale p1002_masterdiv; meter
 *  columns x 174 / 185, rows 140..377 (stock LevelMeterParts scale = meter_px of home.c), c012 background;
 *  waveform frame c083/c001 at 200..743 x 108..310 (label column 201..213 with p4013 / p4014), lanes x 215..741;
 *  overview 213..743 x 328..381; handles p4001 (S, y 109) / p4002 (E, y 270); zoom guide p0360 + p0358 (766,176);
 *  dock L_120 (labels SOURCE p0660, REC THRESHOLD p0661, REC LENGTH p0756, SELECTION START p0662, SELECTION END p0663,
 *  MONITOR LEVEL p0757). Empty page: only the empty frame (stock: no lanes until there is audio).
 *  LIVE SAMPLING: HOME header (L_110_1), 16 HOME tiles (L_201) with the red RECORDABLE frame p1449 (172x66 at tile
 *  -1,-1), progress bar frame c182 (idle) / c181 (recording) at tile +8,+37 153x14, fill c181, tick picture
 *  p2701..p2704 (10,39); rec frame lines p1434 / p1435 (y 96 / 387); UNLOAD p1446 / SAVE p1447 on genbtn 726,108 /
 *  726,318 56x64; IN / OUT meters x 734 / 768, rows 203..305 (103 px), scale p1009_masterdiv02. */
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "home.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sp16.h"
#include "sampling.h"
#include "project.h"
#include "trackmenu.h"

#define C083 0xff474e5du
#define C001 0xff000000u
#define C082 0xffffffffu
#define C081 0x99000000u
#define C154 0x33000000u

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}
static void pic(emit_fn emit, void *ectx, const char *name, int x, int y, int opacity)
{
    draw_op_t o;
    const image_t *im = skin_picture(name);
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = opacity;
    emit(ectx, &o);
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int in(int x, int y, int bx, int by, int bw, int bh) { return sp16_in(x, y, bx, by, bw, bh); }

/* header parts shared by both pages: status bar (crumbs drawn by title_walk) */
static int status_bar(home_model_t *h, const char *path, const part_t *p, choice_t *ch)
{
    const char *k = p->key;
    if (!PM_HAS(path, "/ref_1_L_100/")) return 0;
    home_decide(h, path, p, ch);
    if (PM_HAS(k, "_title") && !PM_HAS(k, "titlebase") && !PM_HAS(k, "titlehome")) ch->show = 0;
    if (PM_HAS(k, "f_1_p0051_titlejoint")) ch->show = 1;
    return 1;
}

/* ---------------------------------------------------------------- SAMPLING/EDIT */
typedef struct { sampedit_model_t *m; } se_ctx;

static void decide503(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    sampedit_model_t *m = ((se_ctx *)vctx)->m;
    const char *k = p->key;
    if (status_bar(m->home, path, p, ch)) return;
    if (PM_HAS(path, "/ref_1_L_113/")) {                       /* back icon, BPM ... BAR:BEAT:STEP, track box */
        const int t = m->home->selected;
        if (PM_HAS(path, "/ref_1_L_110_1/") || PM_HAS(path, "L_110")) {
            home_decide(m->home, path, p, ch);
            if (p->x >= 486 || PM_HAS(k, "p0202_projecticon") || !strcmp(k, "bt_1_p0001_genbtn")) ch->show = 0;
            /* [sampling2] stock (emulator): SCENE / PATTERN always grey here; BPM / QUANTIZE too while recording */
            if (!PM_HAS(k, "parambase") && ((p->x >= 231 && p->x < 380) || (m->recording && p->x < 231))) ch->opacity = 30;
            return;
        }
        if (m->recording && (PM_HAS(k, "p0201_backicon") || !strcmp(k, "bt_1_p0001_genbtn"))) { ch->opacity = 25; return; }   /* [sampling2] */
        if (p->kind == P_TEXT) {
            ch->text = m->track_text && m->track_text[0] ? m->track_text : "";
            ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE; ch->text_base = 18;
            ch->text_color = m->track_text_red ? 0xffff1e1eu : 0xffffffffu;
            return;
        }
        if (PM_HAS(k, "p0223_padno1")) { static char n[24]; snprintf(n, sizeof n, "p%04d_padno%d", 223 + t, t + 1); ch->pic = n; return; }
        if (PM_HAS(k, "p0222_padindicator") || PM_HAS(k, "p0221_trackframe")) { ch->tint = m->home->track[t].color; return; }
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) { ch->show = 0; return; } /* the dock: trackmenu_walk_dock */
    if (p->kind == P_REF) return;
    if (!strncmp(k, "bt_", 3) && PM_HAS(k, "genbtn")) {         /* bt_1 REC, bt_3 SOFT LIMITER, bt_4 EDIT, bt_5 SAVE */
        const int n = p->index == 1 ? 1 : p->index == 3 ? 2 : p->index == 4 ? 3 : p->index == 5 ? 4 : 0;
        if (!n) { ch->show = 0; return; }
        ch->state = m->pressed == n ? "2slc" : "1nrm";
        if ((n == 3 && !m->edit_on) || (n == 4 && !m->save_on)) ch->opacity = 40;
        ch->dy = sampedit_button_y(n) - p->y; ch->dh = SE_BTN_H - p->h;   /* [normalize] the five-button column */
        return;
    }
    /* [normalize] the labels / indicators follow their buttons: indicator 5 px under the top, a label under an
     * indicator 13 px under the top, a label alone centred (9 px) */
    if (PM_HAS(k, "p4051_indicatorrec")) { ch->state = m->rec_lamp ? "on" : "off"; ch->dy = sampedit_button_y(1) + 5 - p->y; return; }
    if (PM_HAS(k, "p0021_indicator")) { ch->state = m->soft_limiter ? "on" : "off"; ch->dy = sampedit_button_y(2) + 5 - p->y; return; }
    if (PM_HAS(k, "p4028_edit")) { if (!m->edit_on) ch->opacity = 30; ch->dy = sampedit_button_y(3) + 9 - p->y; return; }
    if (PM_HAS(k, "p4029_saveselection")) { if (!m->save_on) ch->opacity = 30; ch->dy = sampedit_button_y(4) + 9 - p->y; return; }
    if (PM_HAS(k, "p4025_rec")) { ch->dy = sampedit_button_y(1) + 13 - p->y; return; }
    if (PM_HAS(k, "p4034_softlimiter")) { ch->dy = sampedit_button_y(2) + 13 - p->y; return; }
    if (PM_HAS(k, "p4061_input") || PM_HAS(k, "p1002_masterdiv")) return;
    ch->show = 0;                                               /* waveform, meter, guide: drawn below */
}

static uint32_t meter_colour(float h)                          /* UNVERIFIED stock ramp: c031 green / c032 yellow / c033 red */
{
    if (g_meter_body && h <= 218.0f) return meter_theme_col(g_meter_body, h / 218.0f);   /* [metertheme] */
    return h > 218.0f ? skin_color(33) : h > 168.0f ? skin_color(32) : skin_color(31);
}

static uint32_t meter_row_col(int row, int h, int theme) { (void)h; (void)theme; return skin_op_color(meter_colour((float)row), 0); }   /* [optui] ramp_bar */

void sampedit_walk_meter(sampedit_model_t *m, emit_fn emit, void *ectx)
{
    static const int X[2] = {174, 185};
    int c;
    fill(emit, ectx, 166, 136, 34, 246, C001);
    pic(emit, ectx, "p1002_masterdiv", 146, 136, 100);
    {   /* [uipolish] stock (tm_sampling_edit_defaults.png): a 4 px tick after each scale number and a "=" foot mark at
         * the bottom (the picture has the numbers only) */
        static const int DB[7] = {3, 0, -10, -20, -30, -40, -50};
        const uint32_t tc = 0xff7d858cu;
        int i;
        for (i = 0; i < 7; i++) fill(emit, ectx, 166, 377 - (int)(meter_px(DB[i] * 1000.0f) + 0.5f) + 1, 4, 1, tc);
        fill(emit, ectx, 163, 375, 4, 1, tc); fill(emit, ectx, 163, 377, 4, 1, tc);
    }
    for (c = 0; c < 2; c++) {
        const int h = clampi((int)(m->in_bar[c] + 0.5f), 0, 238), pk = clampi((int)(m->in_peak[c] + 0.5f), 0, 238);
        fill(emit, ectx, X[c], 140, 6, 238, skin_color(12));
        fill(emit, ectx, X[c], 138, 6, 1, skin_color(11)); fill(emit, ectx, X[c], 379, 6, 1, skin_color(11));
        ramp_bar(2, g_meter_body, meter_row_col, X[c], 378, 6, h, 238, emit, ectx);
        if (pk >= 2) fill(emit, ectx, X[c], 378 - pk, 6, 2, meter_colour((float)pk));
    }
    if (m->thr_db >= -60 && m->thr_db <= -20) {                 /* */
        const int y = 378 - (int)(meter_px((float)m->thr_db * 1000.0f) + 0.5f);
        fill(emit, ectx, 171, y - 1, 23, 2, skin_color(95));
    }
}

static void walk_wave(sampedit_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t col = m->home->track[m->home->selected].color | 0xff000000u;
    int y0[2], h[2], n = m->stereo ? 2 : 1, c, x;
    if (m->stereo) { y0[0] = SE_LANE_Y0; y0[1] = SE_LANE_Y1; h[0] = h[1] = SE_LANE_H; } else { y0[0] = SE_LANE_Y0; h[0] = 199; }
    fill(emit, ectx, 198, 107, 547, 205, C001);
    if (!m->has_wave) {                                         /* stock: the empty frame only */
        fill(emit, ectx, 213, 108, 531, 1, C083); fill(emit, ectx, 213, 310, 531, 1, C083);
        fill(emit, ectx, 213, 108, 1, 203, C083); fill(emit, ectx, 743, 108, 1, 203, C083);
        return;
    }
    fill(emit, ectx, 199, 108, 545, 1, C083); fill(emit, ectx, 199, 310, 545, 1, C083);
    fill(emit, ectx, 199, 108, 1, 203, C083); fill(emit, ectx, 743, 108, 1, 203, C083);
    for (c = 0; c < n; c++) {
        fill(emit, ectx, 201, y0[c], 13, h[c], C083);
        pic(emit, ectx, c == 1 ? "p4014_soundr" : "p4013_soundl", 202, y0[c] + 43, 100);
    }
    if (m->stereo) fill(emit, ectx, 200, 209, 543, 1, C083);
    if (m->wl) {               /* [wavelook] */
        wl_lane_t L[2];
        for (c = 0; c < n; c++) { L[c].y = y0[c] - SE_LANE_Y0; L[c].h = h[c]; L[c].col = m->tdet[c]; L[c].gain = 1.0f + 0.5f * (float)clampi(m->vzoom, 0, 4); }
        m->wl(WLS_SE_DETAIL, SE_X, SE_LANE_Y0, SE_W, 199, L, n, col, emit, ectx);
    } else
    for (c = 0; c < n; c++) {   /* [sampling2] vertical zoom: stock x1 / 1.5 / 2 / 2.5 / 3 (emulator, SHIFT + selector) */
        const float mid = y0[c] + h[c] * 0.5f, half = h[c] * 0.5f * (1.0f + 0.5f * (float)clampi(m->vzoom, 0, 4));
        for (x = 0; x < SE_W; x++) {
            int a, b;
            if (!m->dhas[x]) continue;
            a = (int)(mid - m->dmax[c][x] * half); b = (int)(mid - m->dmin[c][x] * half) + 1;
            a = clampi(a, y0[c], y0[c] + h[c] - 1); b = clampi(b, a + 1, y0[c] + h[c]);
            fill(emit, ectx, SE_X + x, a, 1, b - a, col);
        }
        fill(emit, ectx, SE_X, (int)mid, SE_W, 1, col);
        fill(emit, ectx, SE_X, (int)mid, SE_W, 1, C154);
    }
    if (m->handles) {
        const int a = clampi(m->start_x - 1, SE_X, SE_X + SE_W), b = clampi(m->end_x + 1, SE_X, SE_X + SE_W);
        for (c = 0; c < n; c++) {                               /* outside the selection: grey-down (c081) */
            fill(emit, ectx, SE_X, y0[c], a - SE_X, h[c], C081);
            fill(emit, ectx, b, y0[c], SE_X + SE_W - b, h[c], C081);
        }
    }
    if (m->play_x >= SE_X - 2 && m->play_x <= SE_X + SE_W + 1)  /* [pbplay] playhead (stock detail, SAMPLING mode) */
    {   /* rows 110..307, the lane gap drawn over it (as the PLAYBACK page, emulator) */
        playhead_draw(m->play_x, SE_LANE_Y0, 307, 1, emit, ectx);
        if (m->stereo) { fill(emit, ectx, m->play_x - 1, 208, 4, 3, C001); fill(emit, ectx, m->play_x - 1, 209, 4, 1, C083); }
    }
    {                                                           /* selection frame (white) */
        const int l = m->handles ? m->start_x - 2 : 213, r = m->handles ? m->end_x + 1 : 743;
        const int a = clampi(l, 213, 743), b = clampi(r, 213, 743);
        if (l >= 213 && l <= 743) fill(emit, ectx, l, 108, 1, 203, C082);
        if (r >= 213 && r <= 743) fill(emit, ectx, r, 108, 1, 203, C082);
        if (b > a) { fill(emit, ectx, a, 108, b - a + 1, 1, C082); fill(emit, ectx, a, 310, b - a + 1, 1, C082); }
    }
    if (m->handles) {
        if (m->start_x >= SE_X - 40 && m->start_x <= SE_X + SE_W)
            pic(emit, ectx, m->drag == 1 ? "p4001_startbtn_2slc" : "p4001_startbtn_1nrm", m->start_x - 1, 109, 100);
        if (m->end_x >= SE_X && m->end_x <= SE_X + SE_W + 40)
            pic(emit, ectx, m->drag == 2 ? "p4002_endbtn_2slc" : "p4002_endbtn_1nrm", m->end_x - 40, 270, 100);
    }
}

static void walk_overview(sampedit_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t col = m->home->track[m->home->selected].color | 0xff000000u;
    const int mid = SE_OV_Y + SE_OV_H / 2;
    int x;
    fill(emit, ectx, 198, 326, 547, 58, C001);
    if (!m->has_wave) return;
    if (m->wl) {               /* [wavelook] */
        wl_lane_t L; L.y = 0; L.h = SE_OV_H; L.col = m->tov; L.gain = 1.0f;
        m->wl(WLS_SE_OVER, SE_X, SE_OV_Y, SE_W, SE_OV_H, &L, 1, col, emit, ectx);
    } else
    for (x = 0; x < SE_W; x++) {
        const int a = (int)(m->opk[x] * 25.0f);
        if (m->dhas[0] || m->opk[x] > 0.0f || 1) fill(emit, ectx, SE_X + x, mid - a, 1, 2 * a + 1, col);
    }
    if (m->ov_play_x >= SE_X - 2 && m->ov_play_x <= SE_X + SE_W + 1)   /* [pbplay] stock: the detail's drawRect pair, */
        playhead_draw(m->ov_play_x, SE_OV_Y, SE_OV_Y + SE_OV_H - 1, 1, emit, ectx);   /* clipped to the lane 330..379 (emulator) */
    if (m->handles) {                                           /* the selection, white frame */
        const int l = clampi(m->ov_start_x - 2, 213, 743), r = clampi(m->ov_end_x + 1, 213, 743);
        fill(emit, ectx, l, 328, 1, 54, C082); fill(emit, ectx, r, 328, 1, 54, C082);
        fill(emit, ectx, l, 328, r - l + 1, 1, C082); fill(emit, ectx, l, 381, r - l + 1, 1, C082);
        pic(emit, ectx, "p4011_guidearrowl", 200, 350, 100);   /* stock: small arrows beside the overview */
        pic(emit, ectx, "p4012_guidearrowr", 747, 350, 100);
    } else if (m->win_x1 > m->win_x0) {                         /* recording: the shown part (stock: a white box) */
        fill(emit, ectx, m->win_x0, 328, 1, 54, C082); fill(emit, ectx, m->win_x1, 328, 1, 54, C082);
        fill(emit, ectx, m->win_x0, 328, m->win_x1 - m->win_x0, 1, C082);
        fill(emit, ectx, m->win_x0, 381, m->win_x1 - m->win_x0, 1, C082);
    }
}

/* [normalize] NORMALIZE: our button in the column (the stock genbtn, a text label as the CHOP buttons; greyed as
 * EDIT / SAVE CHANGES: frame 40 %, the label in the CHOP buttons' dim grey) */
typedef struct { emit_fn emit; void *ectx; int pct; } op_ctx;
static void op_emit(void *v, const draw_op_t *o)
{
    op_ctx *d = v;
    draw_op_t q = *o;
    q.opacity = (q.opacity ? q.opacity : 100) * d->pct / 100;
    d->emit(d->ectx, &q);
}
static void walk_normalize(sampedit_model_t *m, emit_fn emit, void *ectx)
{
    const int y = sampedit_button_y(5);
    op_ctx d = {emit, ectx, m->norm_on ? 100 : 40};
    draw_op_t o;
    skin_sliced("p0001_genbtn", m->pressed == 5 ? "2slc" : "1nrm", 18, y, 112, SE_BTN_H, op_emit, &d);
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = "NORMALIZE"; o.x = 18; o.w = 112; o.h = SE_BTN_H; o.clip_y = y;
    o.size = 13; o.xscale = 95; o.align = 1; o.y = y + 29;   /* cap rows 20..28 = the label pictures (EDIT) */
    o.argb = m->norm_on ? 0xffcbd0dbu : 0xff3b4140u; o.ellipsis = 1;   /* greyed: the CHOP buttons' dim text */
    emit(ectx, &o);
}
static void walk_status(const sampedit_model_t *m, emit_fn emit, void *ectx)
{
    draw_op_t o;
    /* [restracks] the chosen tracks first (they stay while recording), then what NORMALIZE did */
    static char line[160];
    const char *a = m->source_line && m->source_line[0] ? m->source_line : NULL, *b = m->status && m->status[0] && !m->recording ? m->status : NULL;
    if (!a && !b) return;
    snprintf(line, sizeof line, "%s%s%s", a ? a : "", a && b ? " - " : "", b ? b : "");
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = line; o.x = SE_X; o.w = a ? 420 : 300; o.y = 325; o.h = 16; o.clip_y = 312;
    o.size = 14; o.xscale = 90; o.align = 0; o.argb = 0xffd0d0d0u; o.ellipsis = 1;   /* as ZERO SNAP's line (right) */
    emit(ectx, &o);
}

/* [restracks] RESAMPLE TRACKS: 4 x 4 tiles as the pads, ALL / NONE / DONE. A chosen track: its colour as a tint + frame, the
 * check mark, bright text; not chosen: the plain frame, grey text; MIDI (no audio): dim, not selectable. */
#define PK_X 198
#define PK_Y 107
#define PK_W 547
#define PK_H 277
#define PK_TX 204
#define PK_TW 130
#define PK_TP 135                                              /* pitch: 4 x 130 + 3 x 5 = 535 */
#define PK_TY 134
#define PK_TH 46
#define PK_TPY 51
#define PK_BY 342
#define PK_BH 36
static void pick_rect(int i, int *x, int *y, int *w, int *h)
{
    if (i < 16) { *x = PK_TX + (i & 3) * PK_TP; *y = PK_TY + (3 - (i >> 2)) * PK_TPY; *w = PK_TW; *h = PK_TH; return; }
    *x = PK_TX + (i == SE_PICK_ALL ? 0 : i == SE_PICK_NONE ? 1 : 3) * PK_TP; *y = PK_BY; *w = PK_TW; *h = PK_BH;
}
static void frame1(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t c)
{
    fill(emit, ectx, x, y, w, 1, c); fill(emit, ectx, x, y + h - 1, w, 1, c);
    fill(emit, ectx, x, y + 1, 1, h - 2, c); fill(emit, ectx, x + w - 1, y + 1, 1, h - 2, c);
}
static void pick_text(emit_fn emit, void *ectx, const char *s, int x, int base, int w, int size, int align, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.w = w; o.y = base; o.h = size + 4; o.clip_y = base - size + 1;
    o.size = size; o.xscale = 90; o.align = align; o.argb = c; o.ellipsis = 1;
    emit(ectx, &o);
}
static void walk_picker(sampedit_model_t *m, emit_fn emit, void *ectx)
{
    static const char *const NUM[16] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16"};
    static const char *const BTN[3] = {"ALL", "NONE", "DONE"};
    const uint32_t bright = 0xffced3deu, normal = 0xff8a919bu, dim = 0xff474e5du;
    int i, x, y, w, h;
    fill(emit, ectx, PK_X, PK_Y, PK_W, PK_H, C001);
    frame1(emit, ectx, PK_X, PK_Y + 1, PK_W, PK_H - 2, C083);
    pick_text(emit, ectx, "RESAMPLE TRACKS", PK_TX, 126, 180, 14, 0, bright);
    pick_text(emit, ectx, m->pick_in & m->pick_can ? m->source_line : "NO TRACK CHOSEN", PK_TX + 180, 126, 355, 14, 2, m->pick_in & m->pick_can ? normal : 0xffb53839u);
    for (i = 0; i < 16; i++) {
        const track_view_t *t = &m->home->track[i];
        const int can = m->pick_can >> i & 1u, on = can && (m->pick_in >> i & 1u), muted = can && (m->pick_muted >> i & 1u);
        const uint32_t c = t->color & 0xffffffu;
        pick_rect(i, &x, &y, &w, &h);
        if (on) fill(emit, ectx, x, y, w, h, 0x50000000u | c);
        frame1(emit, ectx, x, y, w, h, on ? 0xff000000u | c : can ? C083 : 0xff23272fu);
        if (can) fill(emit, ectx, x + 1, y + 1, 4, h - 2, 0xff000000u | c);   /* the track's colour, chosen or not */
        pick_text(emit, ectx, NUM[i], x + 11, y + 18, 24, 15, 0, on ? bright : can ? normal : dim);
        pick_text(emit, ectx, can ? (t->name[0] ? t->name : t->type == 1 ? "THRU" : "EMPTY") : "MIDI", x + 11, y + 38, w - 18, 14, 0, on ? bright : can ? normal : dim);
        if (muted) pick_text(emit, ectx, "MUTED", x + 38, y + 18, 60, 13, 0, 0xffb53839u);
        if (on && m->check) {
            draw_op_t o;
            memset(&o, 0, sizeof o);
            o.kind = OP_IMAGE; o.im = m->check; o.x = x + w - 22; o.y = y + 7; o.w = m->check->w; o.h = m->check->h; o.opacity = 100; o.tint = bright;
            emit(ectx, &o);
        }
    }
    for (i = 0; i < 3; i++) {
        pick_rect(16 + i, &x, &y, &w, &h);
        skin_sliced("p0001_genbtn", "1nrm", x, y, w, h, emit, ectx);
        pick_text(emit, ectx, BTN[i], x + 4, y + 23, w - 8, 14, 1, 0xffcbd0dbu);
    }
    if (m->pick_cursor >= 0 && m->pick_cursor <= 18) {         /* the selector's cursor: a white 2 px frame outside the tile */
        pick_rect(m->pick_cursor, &x, &y, &w, &h);
        frame1(emit, ectx, x - 2, y - 2, w + 4, h + 4, C082); frame1(emit, ectx, x - 1, y - 1, w + 2, h + 2, C082);
    }
}
int sampedit_pick_at(int x, int y)
{
    int i, rx, ry, w, h;
    if (x < PK_X || x >= PK_X + PK_W || y < PK_Y || y >= PK_Y + PK_H) return -1;
    for (i = 0; i < 19; i++) { pick_rect(i, &rx, &ry, &w, &h); if (in(x, y, rx, ry, w, h)) return i; }
    return -2;
}
int sampedit_source_at(int x, int y) { return in(x, y, 0, 404, 133, 76) || in(x, y, SE_X, 311, 300, 17); }

void sampedit_walk(sampedit_model_t *m, emit_fn emit, void *ectx)
{
    se_ctx w;
    w.m = m;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, C001);
    skin_walk("503", 0, 0, decide503, &w, emit, ectx);
    walk_normalize(m, emit, ectx);
    title_walk("p0062_titletrackmenu", "p0067_titlesamplingedit", emit, ectx);
    home_walk_header(m->home, emit, ectx);
    sampedit_walk_meter(m, emit, ectx);
    if (m->pick_open) walk_picker(m, emit, ectx);               /* [restracks] in place of the waveform */
    else {
        walk_wave(m, emit, ectx);
        walk_overview(m, emit, ectx);
        walk_status(m, emit, ectx);
    }
    pic(emit, ectx, "p0360_guidebase2", 754, 138, 100);          /* zoom guide */
    pic(emit, ectx, m->guide_v ? "p0357_guidev" : "p0358_guideh", 766, 172, 100);   /* [sampling2] SHIFT: vertical */
    trackmenu_walk_dock(m->knob, NULL, emit, ectx);
}

int sampedit_button_y(int code)                                /* [normalize] slot: REC, SOFT LIMITER, EDIT, NORMALIZE, SAVE */
{
    static const int SLOT[6] = {-1, 0, 1, 2, 4, 3};
    return code >= 1 && code <= 5 ? 108 + SE_BTN_PITCH * SLOT[code] : 0;
}
int sampedit_button_at(int x, int y)
{
    int c;
    for (c = 1; c <= 5; c++) if (in(x, y, 18, sampedit_button_y(c), 112, SE_BTN_H)) return c;
    return 0;
}
int sampedit_handle_at(const sampedit_model_t *m, int x, int y)
{
    if (!m->handles) return 0;
    /* [tidy4] 2 px wider than the flags: stock lights S on a tap 1 px right of the drawn flag (tapcheck, 255,129) */
    if (in(x, y, m->start_x - 2, 109, 44, 40)) return 1;
    if (in(x, y, m->end_x - 41, 270, 44, 40)) return 2;
    return 0;
}
int sampedit_overview_at(int x, int y) { return in(x, y, SE_X, 328, SE_W, 54); }
int sampedit_arrow_at(int x, int y)
{
    if (in(x, y, 175, 330, 40, 50)) return -1;
    if (in(x, y, 741, 330, 59, 50)) return 1;
    return 0;
}

/* ---------------------------------------------------------------- LIVE SAMPLING */
typedef struct { livesamp_model_t *m; } ls_ctx;
static const int TILE_X[4] = {18, 194, 370, 546}, TILE_Y[4] = {318, 248, 178, 108};   /* tile t: column t%4, row t/4 */

static int tile_of(const char *path)
{
    const char *r = strstr(path, "/ref_");
    if (!r || !strstr(r, "_L_201")) return 0;
    return atoi(r + 5);
}

static void decide700(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    livesamp_model_t *m = ((ls_ctx *)vctx)->m;
    const char *k = p->key;
    if (status_bar(m->home, path, p, ch)) return;
    if (PM_HAS(path, "/ref_1_L_110_1/")) {
        home_decide(m->home, path, p, ch);
        /* [sampling2] stock (emulator): while a take runs SCENE, PATTERN and the song icon are greyed */
        if (m->recording && ((p->x >= 231 && p->x < 380) || (p->x >= 628 && p->x < 693))) ch->opacity = 30;
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) { ch->show = 0; return; }
    if (tile_of(path)) {
        const int t = tile_of(path) - 1;
        if (p->kind == P_REF) return;
        home_decide(m->home, path, p, ch);
        if (p->kind == P_TEXT && (m->temp >> t & 1u)) ch->text_color = 0xffff1e1eu;   /* unsaved take: red name */
        if (PM_HAS(k, "padbtn") && (m->multi >> t & 1u) && t != m->home->selected) ch->state = "1nrm";   /* select frame below */
        return;
    }
    if (p->kind == P_REF) return;
    if (!strncmp(k, "bt_", 3) && PM_HAS(k, "genbtn")) {
        ch->state = m->pressed == p->index ? "2slc" : "1nrm";
        if ((p->index == 1 && !m->clear_on) || (p->index == 2 && !m->save_on)) ch->opacity = 40;
        return;
    }
    if (PM_HAS(k, "p1446_unload")) { if (!m->clear_on) ch->opacity = 30; return; }
    if (PM_HAS(k, "p1447_save")) { if (!m->save_on) ch->opacity = 30; return; }
    if (PM_HAS(k, "p1434_recframetop") || PM_HAS(k, "p1435_recframebottom") || PM_HAS(k, "p1009_masterdiv02")
        || PM_HAS(k, "p1502_out") || PM_HAS(k, "p1501_in")) return;
    ch->show = 0;                                               /* frames, cursors, meters: drawn below */
}

float livesamp_meter_px(float l)                                /* 3 dB = 103, 0 dB = 88, -25 = 48, -50 = 9 (scale) */
{
    float p;
    if (l > 3000) return 103.0f;
    if (l > 0) p = 88.0f + l / 200.0f;
    else if (l > -50000) p = 88.0f + l / 632.9f;
    else if (l > -56000) p = 9.0f + (l + 50000) / 666.7f;
    else p = 0.0f;
    return p < 0.0f ? 0.0f : p;
}

static void text_at(emit_fn emit, void *ectx, const char *s, int x, int y, int w, int size, int xscale, uint32_t argb)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = y; o.w = w; o.h = size + 4; o.clip_y = y - size;
    o.align = 0; o.size = size; o.xscale = xscale; o.argb = argb; o.ellipsis = 1;
    emit(ectx, &o);
}

/* [sampling2] stock IN / OUT meter colour (emulator, OUT after a pad hit): a gradient row by row, c031 green (row 0) ->
 * c032 yellow (row 69, about -12 dB) -> c033 red (row 102, about +3 dB); the peak hold is 2 rows in the colour of its row */
static uint32_t ls_meter_colour(int row)
{
    if (g_meter_body && row < 102) return meter_theme_col(g_meter_body, (float)row / 102.0f);   /* [metertheme] */
    const uint32_t a = row <= 69 ? skin_color(31) : skin_color(32), b = row <= 69 ? skin_color(32) : skin_color(33);
    const float t = row <= 69 ? (float)row / 69.0f : (float)(row - 69) / 33.0f;
    const float u = t < 0 ? 0 : t > 1 ? 1 : t;
    int c, out = 0;
    for (c = 0; c < 3; c++) {
        const int sa = (int)(a >> (16 - 8 * c) & 255), sb = (int)(b >> (16 - 8 * c) & 255);
        out |= (int)(sa + (sb - sa) * u + 0.5f) << (16 - 8 * c);
    }
    return 0xff000000u | (uint32_t)out;
}

static uint32_t ls_row_col(int row, int h, int theme) { (void)h; (void)theme; return skin_op_color(ls_meter_colour(row), 0); }   /* [optui] ramp_bar */

static void walk_meters(livesamp_model_t *m, emit_fn emit, void *ectx)
{
    int c;
    for (c = 0; c < 2; c++) {                                   /* IN / OUT: [0] bar, [1] peak hold (px 0..103) */
        const int x = c ? 768 : 734;
        const float *v = c ? m->out_bar : m->in_bar;
        const int h = clampi((int)(v[0] + 0.5f), 0, 103), pk = clampi((int)(v[1] + 0.5f), 0, 103);
        fill(emit, ectx, x, 203, 6, 103, skin_color(12));
        fill(emit, ectx, x, 201, 6, 1, skin_color(11)); fill(emit, ectx, x, 307, 6, 1, skin_color(11));
        ramp_bar(3, g_meter_body, ls_row_col, x, 306, 6, h, 103, emit, ectx);
        if (pk >= 2) fill(emit, ectx, x, 305 - pk, 6, 2, ls_meter_colour(pk));
    }
}

/* [sampling2] the waveform view (LS_L_700_1, stock LiveSamplingWaveFormView; emulator captures live_wave_*.png):
 * track box + name (red while unsaved), TRACK prev / next buttons, the stereo take over 671 px in the track colour,
 * 16 c093 grid lines, label columns L / R. Layout parts drawn by the skin walk; lanes / grid / text here. */
static void decide700w(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    livesamp_model_t *m = ((ls_ctx *)vctx)->m;
    const char *k = p->key;
    const int t = m->home->selected;
    if (status_bar(m->home, path, p, ch)) return;
    if (PM_HAS(path, "/ref_1_L_110_1/")) {
        home_decide(m->home, path, p, ch);
        if (m->recording && ((p->x >= 231 && p->x < 380) || (p->x >= 628 && p->x < 693))) ch->opacity = 30;
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) { ch->show = 0; return; }
    if (p->kind == P_REF) return;
    if (!strncmp(k, "bt_", 3) && PM_HAS(k, "genbtn")) {
        ch->state = m->pressed == p->index ? "2slc" : "1nrm";
        if ((p->index == 1 && !m->clear_on) || (p->index == 2 && !m->save_on)) ch->opacity = 40;
        return;
    }
    if (PM_HAS(k, "p1446_unload")) { if (!m->clear_on) ch->opacity = 30; return; }
    if (PM_HAS(k, "p1447_save")) { if (!m->save_on) ch->opacity = 30; return; }
    if (PM_HAS(k, "p0035_titletrack1")) { static char n[24]; snprintf(n, sizeof n, "p%04d_titletrack%d", 35 + t, t + 1); ch->pic = n; return; }
    if (PM_HAS(k, "p0222_padindicator")) { ch->tint = m->home->track[t].color; return; }
    if (PM_HAS(k, "p1434_recframetop") || PM_HAS(k, "p1435_recframebottom") || PM_HAS(k, "p1009_masterdiv02")
        || PM_HAS(k, "p1502_out") || PM_HAS(k, "p1501_in") || PM_HAS(k, "p0275_prevtrack") || PM_HAS(k, "p0276_nexttrack")
        || PM_HAS(k, "p0530_track")) return;
    ch->show = 0;
}

static void walk_wave_view(livesamp_model_t *m, emit_fn emit, void *ectx)
{
    static const int Y0[2] = {170, 276};
    const int t = m->home->selected;
    const uint32_t col = m->home->track[t].color | 0xff000000u;
    ls_ctx w;
    int c, x, g;
    w.m = m;
    skin_walk("700_1", 0, 0, decide700w, &w, emit, ectx);
    title_walk("p0086_livesampling_home", NULL, emit, ectx);
    {   /* "> LIVESAMPLING_WAVEFORM" after the first crumb (as title_walk: joint 9 px after it) */
        const image_t *a = skin_picture("p0086_livesampling_home_off"), *j = skin_picture("p0051_titlejoint"), *b = skin_picture("p0087_livesampling_waveForm_on");
        draw_op_t o;
        if (a) {
            memset(&o, 0, sizeof o); o.kind = OP_IMAGE; o.im = a; o.x = 74; o.y = 10; o.w = a->w; o.h = a->h; o.opacity = 100; emit(ectx, &o);
        }
        if (a && j) { memset(&o, 0, sizeof o); o.kind = OP_IMAGE; o.im = j; o.x = 74 + a->w; o.y = 13; o.w = j->w; o.h = j->h; o.opacity = 100; emit(ectx, &o); }
        if (a && b) { memset(&o, 0, sizeof o); o.kind = OP_IMAGE; o.im = b; o.x = 74 + a->w + 9; o.y = 10; o.w = b->w; o.h = b->h; o.opacity = 100; emit(ectx, &o); }
    }
    home_walk_header(m->home, emit, ectx);
    if (m->wave_name) text_at(emit, ectx, m->wave_name, 56, 145, 380, 20, 85, m->wave_red ? 0xffff1e1eu : 0xffffffffu);
    /* frame (df c001 t3 + c083 t1), label columns (c001 / c083), lane separator, L / R pictures */
    fill(emit, ectx, 18, 167, 691, 215, C001);
    fill(emit, ectx, 19, 168, 689, 1, C083); fill(emit, ectx, 19, 380, 689, 1, C083);
    fill(emit, ectx, 19, 168, 1, 213, C083); fill(emit, ectx, 707, 168, 1, 213, C083);
    fill(emit, ectx, 20, 274, 687, 1, C083);
    for (c = 0; c < 2; c++) {
        fill(emit, ectx, 21, Y0[c], 13, 103, C083);
        pic(emit, ectx, c ? "p4014_soundr" : "p4013_soundl", 22, c ? 322 : 216, 100);
    }
    if (m->wl && m->wave_has) {   /* [wavelook] grid under the picture */
        wl_lane_t L[2];
        for (c = 0; c < 2; c++) {
            for (g = 0; g < 16; g++) fill(emit, ectx, LS_WAVE_X + (g * LS_WAVE_W + 8) / 16, Y0[c], 1, 103, skin_color(93));
            L[c].y = Y0[c] - Y0[0]; L[c].h = 103; L[c].col = m->twave[c]; L[c].gain = 1.0f;
        }
        m->wl(WLS_LS_WAVE, LS_WAVE_X, Y0[0], LS_WAVE_W, Y0[1] + 103 - Y0[0], L, 2, col, emit, ectx);
    } else
    for (c = 0; c < 2; c++) {
        const float mid = Y0[c] + 51.0f, half = 51.0f;
        for (g = 0; g < 16; g++) fill(emit, ectx, LS_WAVE_X + (g * LS_WAVE_W + 8) / 16, Y0[c], 1, 103, skin_color(93));
        if (m->wave_has)
            for (x = 0; x < LS_WAVE_W; x++) {
                int a = (int)(mid - m->wmax[c][x] * half), b = (int)(mid - m->wmin[c][x] * half) + 1;
                a = clampi(a, Y0[c], Y0[c] + 102); b = clampi(b, a + 1, Y0[c] + 103);
                if (b - a > 1) fill(emit, ectx, LS_WAVE_X + x, a, 1, b - a, col);
            }
        fill(emit, ectx, LS_WAVE_X, (int)mid, LS_WAVE_W, 1, col);
        fill(emit, ectx, LS_WAVE_X, (int)mid, LS_WAVE_W, 1, C154);
    }
    walk_meters(m, emit, ectx);
    trackmenu_walk_dock(m->knob, NULL, emit, ectx);
    trackmenu_dock_label(3, "START", m->recording ? 0xff3b4140u : 0xff6b7278u, emit, ectx);   /* [qrec] */
}

void livesamp_walk(livesamp_model_t *m, emit_fn emit, void *ectx)
{
    static const char *const TICKS[3] = {"p2701_rec2", "p2702_rec4", "p2703_rec8"};
    ls_ctx w;
    int t;
    w.m = m;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, C001);
    if (m->wave) { walk_wave_view(m, emit, ectx); return; }
    skin_walk("700", 0, 0, decide700, &w, emit, ectx);
    title_walk("p0086_livesampling_home", NULL, emit, ectx);
    home_walk_header(m->home, emit, ectx);
    for (t = 0; t < 16; t++) {
        const int x = TILE_X[t % 4], y = TILE_Y[t / 4];
        const int rec = t == m->rec_track;
        if (m->multi >> t & 1u) skin_sliced(t == m->home->selected ? "p1448_cursor" : "p1431_selectcursor", NULL, x, y, 170, 64, emit, ectx);
        if ((m->recordable >> t & 1u) || rec) {
            if (t != m->home->selected && !(m->multi >> t & 1u))
                skin_sliced("p1449_recordable", NULL, x - 1, y - 1, 172, 66, emit, ectx);   /* selected: the white focus */
            if (rec && m->waiting) {                            /* [qrec] ours */
                text_at(emit, ectx, "WAITING", x + 14, y + 54, 150, 20, 85, m->waiting == 1 ? 0xffff0000u : 0xff7e1a1eu);
                continue;
            }
            if (m->text_mode) {                                 /* stock: 1/4, 1/2 Beat, MANUAL (emulator) */
                text_at(emit, ectx, rec ? "RECORDING" : "RECORDABLE", x + 14, y + 54, 150, 20, 85, rec ? 0xffff0000u : 0xff7e1a1eu);
                continue;
            }
            if (!rec && m->home->track[t].name[0]) continue;   /* [uipolish] stock (live_sampling_saved.png): a tile that
                                                                 * shows its sample name has no idle progress bar */
            fill(emit, ectx, x + 8, y + 37, 153, 1, rec ? skin_color(181) : skin_color(182));   /* progress frame */
            fill(emit, ectx, x + 8, y + 50, 153, 1, rec ? skin_color(181) : skin_color(182));
            fill(emit, ectx, x + 8, y + 37, 1, 14, rec ? skin_color(181) : skin_color(182));
            fill(emit, ectx, x + 160, y + 37, 1, 14, rec ? skin_color(181) : skin_color(182));
            if (rec) fill(emit, ectx, x + 10, y + 39, 149 * clampi(m->progress, 0, 100) / 100, 10, skin_color(181));
            if (m->ticks == 2 || m->ticks == 4 || m->ticks == 8)
                pic(emit, ectx, TICKS[m->ticks == 2 ? 0 : m->ticks == 4 ? 1 : 2], x + 10, y + 39, 100);
        }
    }
    walk_meters(m, emit, ectx);
    trackmenu_walk_dock(m->knob, NULL, emit, ectx);
    trackmenu_dock_label(3, "START", m->recording ? 0xff3b4140u : 0xff6b7278u, emit, ectx);   /* [qrec] ours */
}

int livesamp_tile_at(int x, int y)

{
    int t;
    for (t = 0; t < 16; t++) if (in(x, y, TILE_X[t % 4], TILE_Y[t / 4], 170, 64)) return t;
    return -1;
}
int livesamp_button_at(int x, int y)
{
    if (in(x, y, 726, 108, 56, 64)) return 1;
    if (in(x, y, 726, 318, 56, 64)) return 2;
    return 0;
}
int livesamp_track_button_at(int x, int y)                   /* [sampling2] L_700_1 bt_3 / bt_4 */
{
    if (in(x, y, 506, 108, 65, 50)) return -1;
    if (in(x, y, 644, 108, 65, 50)) return 1;
    return 0;
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
