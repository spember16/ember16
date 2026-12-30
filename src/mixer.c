/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* MIXER drawing (stock 1.60 look, LS_L_260 / LS_L_261). Geometry from the layouts; stock behaviour notes:
 *  - fader marker p1005_guagechecker sits at bottom - height * value / 127 on the meter scale (MASTER 100 -> y 190.6,
 *    volume 0 -> meter bottom: stock screen icon_mixer.png)
 *  - strip meters: c031 green / c032 yellow / c033 red gradient, 2-dot peak hold (layout comment); SEND meter c013;
 *    MASTER meter = the HOME master meter (same scale, same look as our HOME)
 *  - S / P dial values need rotation in stock (p1072 / p1071 rotated); we draw the arc and the marker as dots. */
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "home.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "sp16.h"
#include "mixer.h"
#include "project.h"                                  /* [mixout] title_walk */
#include "trackmenu.h"

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    if (w <= 0 || h <= 0) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}

static void image_tint(emit_fn emit, void *ectx, const char *name, int x, int y, uint32_t tint)
{
    draw_op_t o;
    image_t *im = skin_picture(name);
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100; o.tint = tint;
    emit(ectx, &o);
}
static void image(emit_fn emit, void *ectx, const char *name, int x, int y) { image_tint(emit, ectx, name, x, y, 0); }

/* send / master FX types and their TYPE pictures (p1311 .. p1329) */
static const struct { const char *type, *pic; } FXT[] = {
    {"Off", "p1311_none"}, {"Chorus", "p1312_chorus"}, {"Flanger", "p1313_flanger"}, {"FxType_Phaser", "p1314_phaser"},
    {"RingMod", "p1315_ringmod"}, {"Tremolo", "p1316_tremolo"}, {"AutoPan", "p1317_autopan"}, {"AutoWah", "p1318_autowah"},
    {"FxType_Distortion", "p1319_ditortion"}, {"FxType_LoFi", "p1320_lofi"}, {"Delay", "p1321_delay"},
    {"Reverb", "p1322_reverb"}, {"FxType_2BandEQ", "p1323_2peq"}, {"FxType_MultiModeFilter", "p1324_multomodefilter"},
    {"FxType_Compressor", "p1325_compressor"}, {"FxType_Limiter", "p1326_limiter"}, {"FxType_Ducker", "p1327_ducker"},
    {"VinylBrake", "p1328_vinylbrake"}, {"Trans", "p1329_trans"}};
#define NFXT ((int)(sizeof FXT / sizeof FXT[0]))

int mixer_fx_index(const char *t)
{
    int i;
    if (!t || !t[0]) return 0;
    for (i = 0; i < NFXT; i++) if (!strcmp(t, FXT[i].type)) return i;
    if (!strcmp(t, "FxType_InsertDelay")) return 10;
    if (!strcmp(t, "Sp16Limiter")) return 15;                       /* [busfx] our LIMITER: stock's LIMITER picture */
    return 0;
}

int mixer_strip_at(int x, int y)
{
    if (y < MIX_STRIP_Y || y >= MIX_STRIP_Y + MIX_STRIP_H || x < MIX_STRIP_X0 || x >= MIX_STRIP_X0 + 16 * MIX_STRIP_W) return -1;
    return (x - MIX_STRIP_X0) / MIX_STRIP_W;
}
static int in(int x, int y, int bx, int by, int bw, int bh) { return sp16_in(x, y, bx, by, bw, bh); }   /* [touch2] records the rect */
int mixer_hit_filter(int x, int y) { return in(x, y, 18, 108, 112, 64); }
int mixer_hit_fx(int x, int y) { return in(x, y, 18, 179, 112, 134); }
int mixer_hit_output(int x, int y) { return in(x, y, 18, 318, 112, 64); }

/* level -> strip meter pixels: the HOME meter scale (meter_px, 238 px) squeezed into the strip's 189 px */
float mixer_meter_px(float pk)
{
    const float mdb = pk > 1.0e-6f ? 20000.0f * log10f(pk) : -100000.0f;
    return meter_px(mdb) * (float)MIX_METER_H / 238.0f;
}

static uint32_t strip_col_plain(int row, int h);
static uint32_t strip_col_theme(int row, int h, int theme)      /* [metertheme] themed below the red top 8 % */
{
    if (theme && (float)row / (float)h < 0.92f) return meter_theme_col(theme, (float)row / (float)h / 0.92f);
    return strip_col_plain(row, h);
}
static uint32_t strip_col_plain(int row, int h)                /* c031 green -> c032 yellow -> c033 red */
{
    const uint32_t g = skin_color(31), y = skin_color(32), r = skin_color(33);
    const float t = (float)row / (float)h;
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

static uint32_t strip_row(int row, int h, int theme) { return skin_op_color(strip_col_theme(row, h, theme), 0); }   /* as the renderer maps a fill (DAY) */

const image_t *mixer_meter_picture(int theme) { return ramp_picture(1, theme, strip_row, 4, MIX_METER_H); }

static void bar(emit_fn emit, void *ectx, int x, int bottom, int h, float v, float pk, int solid)
{
    int n = (int)(v + 0.5f), p = (int)(pk + 0.5f);
    if (n > h) n = h;
    if (p > h) p = h;
    if (solid) fill(emit, ectx, x, bottom - n, 4, n, skin_color(13));
    else ramp_bar(1, g_meter_body, strip_row, x, bottom, 4, n, h, emit, ectx);
    if (p >= 2) fill(emit, ectx, x, bottom - p, 4, 2, solid ? skin_color(13) : strip_col_theme(p - 1, h, g_meter_peak));
}

/* [opt A5] what bar() draws for one strip meter channel, packed: bar rows and peak row (0 = no peak drawn). Two
 * equal keys draw identical pixels in the strip's meter band. */
static int bar_key(int h, float v, float pk)
{
    int n = (int)(v + 0.5f), p = (int)(pk + 0.5f);
    if (n > h) n = h;
    if (p > h) p = h;
    if (n < 0) n = 0;
    return n | (p >= 2 ? p : 0) << 8;
}
#define MIXH_SEG 12                                   /* [midimixer] a held note = 10 px + 2 px gap: 15 fit */
static int mvel_px(float v) { int n = (int)(v * MIX_METER_H / 127.0f + 0.5f); return n < 0 ? 0 : n > MIX_METER_H ? MIX_METER_H : n; }
static int mheld_n(int h) { const int mx = MIX_METER_H / MIXH_SEG; return h < 0 ? 0 : h > mx + 1 ? mx + 1 : h; }
void mixer_strip_keys(const mixer_model_t *m, int keys[16])
{
    int t;
    for (t = 0; t < 16; t++)
        if (m->midi[t]) keys[t] = 1 << 30 | mvel_px(m->mvel[t]) | mheld_n(m->mheld[t]) << 8 | (m->mstuck[t] ? 1 : 0) << 14;   /* [midimixer] */
        else keys[t] = (bar_key(MIX_METER_H, m->meter[t][0], m->peak[t][0]) | bar_key(MIX_METER_H, m->meter[t][1], m->peak[t][1]) << 16)
                       ^ meter_theme_key() * 0x2545F491;                                  /* [metertheme] a new theme redraws */
}

/* a dial value as dots on its ring: 270 degrees from 7:30 to 4:30; centre cx,cy */
static void dial(emit_fn emit, void *ectx, int cx, int cy, float from, float to, int marker, uint32_t col)   /* [mixermotion] col: 0 = stock */
{
    const float PI = 3.14159265f;
    float a, a0 = from < to ? from : to, a1 = from < to ? to : from;
    for (a = a0; a1 - a0 > 0.01f && a <= a1 + 1e-4f; a += 0.04f) {
        const float ang = (-135.0f + 270.0f * a) * PI / 180.0f;
        fill(emit, ectx, cx + (int)lroundf(9.0f * sinf(ang)) - 1, cy - (int)lroundf(9.0f * cosf(ang)) - 1, 2, 2, col ? col : skin_color(13));
    }
    if (marker) {
        const float ang = (-135.0f + 270.0f * to) * PI / 180.0f;
        const int mx = cx + (int)lroundf(8.0f * sinf(ang)), my = cy - (int)lroundf(8.0f * cosf(ang));
        if (fabsf(to - 0.5f) < 0.01f) fill(emit, ectx, cx, cy - 10, 1, 3, col ? col : skin_color(11));   /* stock's centre tick */
        else fill(emit, ectx, mx - 1, my - 1, 2, 2, col ? col : skin_color(11));
    }
}

static int strip_of(const char *path)                           /* "…/ref_7_L_261/…" -> 7 */
{
    const char *r = strstr(path, "/ref_");
    if (!r || !strstr(r, "_L_261")) return 0;
    return atoi(r + 5);
}

static void decide(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    mixer_model_t *m = vctx;
    const char *k = p->key;
    const int s = PM_NUM(1, strip_of(path));
    if (PM_HAS(path, "/ref_1_L_100/")) {
        if (PM_HAS(k, "titlehome")) { ch->state = "off"; return; }
        if (!strcmp(k, "f_1_p0051_titlejoint")) return;
        home_decide(m->home, path, p, ch);
        return;
    }
    if (PM_HAS(path, "/ref_1_L_110_1/")) {
        home_decide(m->home, path, p, ch);
        if (PM_HAS(k, "mixericon")) ch->state = "on";
        if (!strcmp(k, "bt_3_p0016_trsptbtn")) ch->state = "2slc";
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) { ch->show = 0; return; }   /* the dock: trackmenu_walk_dock */
    if (s) {
        const int t = s - 1;
        if (p->kind == P_REF) return;
        if (PM_HAS(k, "_p1011_padno1")) { static char b[24]; snprintf(b, sizeof b, "p%04d_padno%d", 1010 + s, s); ch->pic = b; return; }
        if (PM_HAS(k, "p1006_sendmark") || PM_HAS(k, "p1007_panmark")) { ch->state = t == m->home->selected ? "on" : "off";
            if (m->fx_mode && !m->fx_both && PM_HAS(k, "p1006_sendmark")) ch->opacity = 40;   /* [testerfix] MODE MASTER: send off (stock greys) */
            return; }
        if (PM_HAS(k, "p1072_knobguage") && !PM_HAS(k, "base")) { ch->show = 0; return; }
        if (PM_HAS(k, "p1071_knobguagepeak") || PM_HAS(k, "p1005_guagechecker")) { ch->show = 0; return; }
        if (PM_HAS(k, "padindicator")) {   /* [uipolish] stock (mixout/u_output.png): the track colour when the track has
                                             * something loaded, c067 grey when empty (icon_mixer.png: empty project) */
            ch->tint = m->home->track[t].name[0] ? (m->home->track[t].color | 0xff000000u) : 0xff5a616b;
            if (m->mute[t]) ch->opacity = 40;
            return; }
        return;
    }
    if (p->kind == P_REF) return;
    if (PM_HAS(k, "p1064_selectcursor")) { if (p->index != m->home->selected + 1) ch->show = 0; return; }
    if (PM_HAS(k, "p5801_track1")) {
        static char b[24];
        if (m->filter < 0) ch->pic = "p5817_master";
        else { snprintf(b, sizeof b, "p%04d_track%d", 5801 + m->filter, m->filter + 1); ch->pic = b; }
        return;
    }
    if (PM_HAS(k, "p1301_send")) { ch->pic = m->fx_mode ? "p1302_master" : "p1301_send"; return; }
    if (PM_HAS(k, "p1325_compressor")) {
        if (m->fx_text || m->fx_both) { ch->show = 0; return; }     /* [busfx] drawn as text in mixer_walk; [busboth] */
        ch->pic = FXT[m->fx_type >= 0 && m->fx_type < NFXT ? m->fx_type : 0].pic; return; }
    if (PM_HAS(k, "p1005_guagechecker")) { ch->show = 0; return; }   /* drawn at the value below */
}

void mixer_update_dock(mixer_model_t *m)
{
    static const char *labels[6] = {"p0807_parametername", "p0808_parametername", "p0809_parametername",
                                    "p0665_parametername", "p0666_parametername", "p0667_parametername"};
    const int t = m->home->selected;
    int i;
    for (i = 0; i < 6; i++) { m->knob[i].label = labels[i]; m->knob[i].gauge = 1; m->knob[i].dim = 0; }
    snprintf(m->knob[0].value, sizeof m->knob[0].value, "%d", m->vol[t]);
    m->knob[0].pos = m->vol[t] / 127.0f;
    if (m->pan[t] == 0) snprintf(m->knob[1].value, sizeof m->knob[1].value, "C");
    else snprintf(m->knob[1].value, sizeof m->knob[1].value, "%c%d", m->pan[t] < 0 ? 'L' : 'R', abs(m->pan[t]));
    m->knob[1].gauge = 2; m->knob[1].pos = 0.5f + m->pan[t] / 128.0f;
    snprintf(m->knob[2].value, sizeof m->knob[2].value, "%d", m->send[t]);
    if (m->shift_send) snprintf(m->knob[2].value, sizeof m->knob[2].value, "%s", m->send_pre[t] ? "PRE" : "POST");   /* [mixout] */
    m->knob[2].pos = m->send[t] / 127.0f;
    snprintf(m->knob[3].value, sizeof m->knob[3].value, "%d", m->headphones);
    m->knob[3].pos = m->headphones / 127.0f;
    snprintf(m->knob[4].value, sizeof m->knob[4].value, "%d", m->sendvol);
    m->knob[4].pos = m->sendvol / 127.0f;
    snprintf(m->knob[5].value, sizeof m->knob[5].value, m->master_max > 0 && m->master_max < 127 && m->master >= m->master_max ? "%d MAX" : "%d", m->master);   /* [masterpage] */
    m->knob[5].pos = m->master / 127.0f;
    if (m->fx_mode && !m->fx_both) m->knob[2].dim = m->knob[4].dim = 1;   /* [testerfix] stock: SEND AMOUNT / SEND greyed in MODE MASTER ([busboth] not with BOTH) */
}

/* [mixermotion] strip marks (see mixer.h). Measured on the stock screen (icon_mixer.png) and our FULL / MIDI renders:
 * rows y+23..31 under the S ring and y+50..58 under the P ring are empty across the strip (x+4..31 inside the select
 * frame), and x+4..9 left of the meter is empty from y+61 to the meter's foot at y+251. Badges: SEND / PAN 13x7 centred
 * under the dial with the recording dot right of it; VOLUME 6x11 in the left column with the dot above it. */
void mixer_motion_rects(int t, int k, int *x, int *y, int *w, int *h)
{
    const int sx = MIX_STRIP_X0 + t * MIX_STRIP_W, sy = MIX_STRIP_Y;
    if (k == 0) { *x = sx + 4; *y = sy + 232; *w = 6; *h = 17; }          /* dot y+232..235, badge y+238..248 */
    else { *x = sx + 10; *y = sy + (k == 2 ? 23 : 50); *w = 19; *h = 7; } /* badge x+10..22, dot x+25..28 (the fader's
                                                                           * top at VOLUME 127 reaches x+28, y+57) */
}
static void strip_tags(const mixer_model_t *m, int t, int kinds, emit_fn emit, void *ectx)
{
    int k;
    for (k = 0; k < kinds; k++) {
        const int st = m->mtag[t][k];
        int x, y, w, h;
        if (st <= 0) continue;
        mixer_motion_rects(t, k, &x, &y, &w, &h);
        if (k == 0) {
            home_motion_badge(x, y + 6, 6, 11, 9, st, emit, ectx);
            if (st == 2) fill(emit, ectx, x + 1, y, 4, 4, HOME_MOTION_REC);
        } else {
            home_motion_badge(x, y, 13, 7, 9, st, emit, ectx);
            if (st == 2) fill(emit, ectx, x + 15, y + 1, 4, 4, HOME_MOTION_REC);
        }
    }
}

void mixer_walk(mixer_model_t *m, emit_fn emit, void *ectx)
{
    char head[24];
    int t, c;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    skin_walk("260", 0, 0, decide, m, emit, ectx);
    if (m->fx_both) {                         /* [busboth] BOTH badge + both effects in the TYPE box */
        static const char *const tag[2] = {"S: ", "M: "};
        int i;
        mixer_both_badge(94, 214, NULL, emit, ectx);
        for (i = 0; i < 2; i++) {
            static char line[2][40];
            draw_op_t o;
            const char *nm = i ? m->fx_master_name : m->fx_send_name;
            snprintf(line[i], sizeof line[i], "%s%s", tag[i], nm ? nm : "NONE");
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = line[i]; o.x = 30; o.y = 283 + 12 * i + 9; o.w = 90; o.h = 12; o.clip_y = 283 + 12 * i;
            o.size = 11; o.xscale = 90; o.argb = (i == m->fx_mode) ? 0xffffffffu : 0xff8a8c94u; o.align = 0; o.ellipsis = 1;
            emit(ectx, &o);
        }
    }
    else if (m->fx_text) {                    /* [busfx] TYPE of an effect without a stock picture: its name, the
                                               * picture's place (28,289 94x14) and grey (189,190,198), centred caps */
        draw_op_t o;
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = m->fx_text; o.x = 28; o.y = 289 + 11; o.w = 94; o.h = 14; o.clip_y = 289;
        o.size = 13; o.xscale = 90; o.argb = 0xffbdbec6u; o.align = 1; o.ellipsis = 1;
        emit(ectx, &o);
    }
    image(emit, ectx, "p0054_titlemixer_on", 74, 10);   /* [uipolish] at 74 as every crumb (was +5) */
    home_walk_header(m->home, emit, ectx);
    for (t = 0; t < 16; t++) {
        const int x = MIX_STRIP_X0 + t * MIX_STRIP_W, y = MIX_STRIP_Y;
        const int fl = m->mfollow[t];                                        /* [mixermotion] lane values in cyan */
        const int fy = y + 250 - (int)(189.0f * (fl & 1 ? m->lane[t][0] : m->vol[t]) / 127.0f + 0.5f);
        const int sv = fl & 4 ? m->lane[t][2] : m->send[t], pv = fl & 2 ? m->lane[t][1] : m->pan[t];
        if (m->midi[t]) {                         /* [midimixer] VELOCITY (left) + NOTES HELD (right) */
            const int n = mvel_px(m->mvel[t]), h = mheld_n(m->mheld[t]), mx = MIX_METER_H / MIXH_SEG;
            int row;
            for (row = 0; row < n; row++) fill(emit, ectx, x + 10, y + 250 - 1 - row, 4, 1, trackmenu_vel_color((row + 1) * 127 / MIX_METER_H));
            for (row = 0; row < h && row < mx; row++)
                fill(emit, ectx, x + 19, y + 250 - (row + 1) * MIXH_SEG + 2, 4, MIXH_SEG - 2, m->mstuck[t] ? skin_color(33) : skin_color(31));
            if (h > mx) fill(emit, ectx, x + 19, y + 250 - MIX_METER_H, 4, 2, 0xffffffffu);
        }
        else
        for (c = 0; c < 2; c++) bar(emit, ectx, x + (c ? 19 : 10), y + 250, MIX_METER_H, m->meter[t][c], m->peak[t][c], 0);
        image_tint(emit, ectx, "p1005_guagechecker", x + 23, fy - 4, fl & 1 ? TM_MOTION_CYAN : 0);
        if (sv > 0 && (!m->fx_mode || m->fx_both)) dial(emit, ectx, x + 16, y + 15, 0.0f, sv / 127.0f, 1, fl & 4 ? TM_MOTION_CYAN : 0);   /* [testerfix] */
        if (!m->send_pre[t]) fill(emit, ectx, x + 2, y + 13, 3, 3, skin_color(13));  /* [mixout] POST send marker */
        dial(emit, ectx, x + 16, y + 42, 0.5f, 0.5f + pv / 128.0f, 1, fl & 2 ? TM_MOTION_CYAN : 0);
        strip_tags(m, t, 3, emit, ectx);                                     /* [mixermotion] */
    }
    for (c = 0; c < 2; c++) bar(emit, ectx, c ? 712 : 701, 378, 238, m->send_meter[c], m->send_peak[c], 1);
    image(emit, ectx, "p1005_guagechecker", 718, 378 - (int)(238.0f * m->sendvol / 127.0f + 0.5f) - 5);
    image(emit, ectx, "p1005_guagechecker", 776, 378 - (int)(238.0f * m->master / 127.0f + 0.5f) - 5);
    home_walk_meter(m->home, emit, ectx);
    snprintf(head, sizeof head, "p%04d_headt%d", 502 + m->home->selected, m->home->selected + 1);
    trackmenu_walk_dock(m->knob, head, emit, ectx);
    image(emit, ectx, "p1065_separateline", 399, 404);
}

/* [busboth] amber badge with black "BOTH" (ours; marks BUS FX = BOTH on the MIXER and the MASTER/SEND FX page) */
void mixer_both_badge(int x, int y, const char *other, emit_fn emit, void *ectx)
{
    draw_op_t o;
    if (other) {                              /* the effect the page is not editing, right-aligned under the badge */
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = other; o.x = x + 30 - 200; o.y = y + 14 + 13; o.w = 200; o.h = 14; o.clip_y = y + 16;
        o.size = 11; o.xscale = 90; o.argb = 0xff8a8c94u; o.align = 2; o.ellipsis = 1;
        emit(ectx, &o);
    }
    fill(emit, ectx, x, y, 30, 14, 0xffe8962au);
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = "BOTH"; o.x = x; o.y = y + 11; o.w = 30; o.h = 14; o.clip_y = y;
    o.size = 11; o.xscale = 90; o.argb = 0xff000000u; o.align = 1;
    emit(ectx, &o);
}

void mixer_model_default(mixer_model_t *m, home_model_t *home)
{
    int i;
    memset(m, 0, sizeof *m);
    m->home = home;
    m->master = 100; m->master_max = 127; m->headphones = 127; m->sendvol = 100;
    m->filter = -1;
    for (i = 0; i < 16; i++) m->send_pre[i] = 1;                      /* [mixout] PRE = stock default */
    mixer_update_dock(m);
}

/* ---- [mixout] OUTPUT SETTING (stock LS_L_264 + strips LS_L_265): per strip the OUT ASSIGN picture (p1121.. chnum) on
 * top, P dial, fader marker, meter, number; ASSIGN MODE (p1091_m6ch / p1092_8ch) and HP CUE boxes on the left;
 * HEADPHONES and MASTER meters on the right; dock VOLUME PAN OUT ASSIGN | HEADPHONES (empty) MASTER. ---- */
static int strip265(const char *path)
{
    const char *r = strstr(path, "/ref_");
    if (!r || !strstr(r, "_L_265")) return 0;
    return atoi(r + 5);
}
static void decide_out(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    mixer_model_t *m = vctx;
    const char *k = p->key;
    const int s = strip265(path);
    if (PM_HAS(path, "/ref_1_L_100/")) {
        if (PM_HAS(k, "titlehome")) { ch->state = "off"; return; }
        if (!strcmp(k, "f_1_p0051_titlejoint")) return;
        home_decide(m->home, path, p, ch);
        return;
    }
    if (PM_HAS(path, "/ref_1_L_110_1/")) {
        home_decide(m->home, path, p, ch);
        if (PM_HAS(k, "mixericon")) ch->state = "on";
        if (!strcmp(k, "bt_3_p0016_trsptbtn")) ch->state = "2slc";
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) { ch->show = 0; return; }
    if (s) {
        const int t = s - 1;
        static char b[24];
        if (p->kind == P_REF) return;
        if (PM_HAS(k, "p1123_chnum3")) { const int a = m->assign[t] < 1 || m->assign[t] > 13 ? 13 : m->assign[t];
                                         /* [testerfix] stock tints the label per output pair (emulator 2026-11-30):
                                          * 1-2 c123, 3-4 c121, 5-6 c124, 7-8 c122; mono = its pair (UNVERIFIED) */
                                         static const int pc[4] = {123, 121, 124, 122};
                                         snprintf(b, sizeof b, "p%04d_chnum%d", 1120 + a, a); ch->pic = b;
                                         if (a < 13) ch->tint = skin_color(pc[(a - 1) / 3]);
                                         return; }
        if (PM_HAS(k, "_p1011_padno1")) { snprintf(b, sizeof b, "p%04d_padno%d", 1010 + s, s); ch->pic = b; return; }
        if (PM_HAS(k, "p1007_panmark")) { ch->state = t == m->home->selected ? "on" : "off"; return; }
        if (PM_HAS(k, "p1072_knobguage") && !PM_HAS(k, "base")) { ch->show = 0; return; }
        if (PM_HAS(k, "p1071_knobguagepeak") || PM_HAS(k, "p1005_guagechecker")) { ch->show = 0; return; }
        if (PM_HAS(k, "padindicator")) { ch->tint = 0xff5a616b; if (m->mute[t]) ch->opacity = 40; return; }
        return;
    }
    if (p->kind == P_REF) return;
    if (PM_HAS(k, "p1064_selectcursor")) { if (p->index != m->home->selected + 1) ch->show = 0; return; }
    if (PM_HAS(k, "p1091_m6ch")) { if (m->assign_8ch) ch->show = 0; return; }
    if (PM_HAS(k, "p1092_8ch")) { if (!m->assign_8ch) ch->show = 0; return; }
    if (PM_HAS(k, "p1106_chnum6")) { ch->show = 0; return; }       /* HP CUE value: text below */
    if (PM_HAS(k, "p1005_guagechecker")) { ch->show = 0; return; }
}
int mixer_out_hit_mode(int x, int y) { return in(x, y, 18, 248, 112, 64); }
int mixer_out_hit_cue(int x, int y) { return in(x, y, 18, 318, 112, 64); }
void mixer_out_update_dock(mixer_model_t *m)
{
    static const char *chn[14] = {"--", "1", "2", "1-2", "3", "4", "3-4", "5", "6", "5-6", "7", "8", "7-8", "--"};
    const int t = m->home->selected;
    mixer_update_dock(m);
    m->knob[2].label = "p0733_parametername";                          /* OUT ASSIGN (grey) */
    snprintf(m->knob[2].value, sizeof m->knob[2].value, "%s", chn[m->assign[t] >= 1 && m->assign[t] <= 13 ? m->assign[t] : 13]);
    m->knob[2].gauge = 0;
    m->knob[4].label = NULL; m->knob[4].value[0] = 0; m->knob[4].gauge = 0;
}
void mixer_out_walk(mixer_model_t *m, emit_fn emit, void *ectx)
{
    char head[24];
    int t, c;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    skin_walk("264", 0, 0, decide_out, m, emit, ectx);
    image(emit, ectx, "p0054_titlemixer_off", 74, 10);                /* stock crumbs: joint after "MIXER" */
    image(emit, ectx, "p0051_titlejoint", 127, 13);
    image(emit, ectx, "p0056_titleoutputsetting_on", 136, 10);
    home_walk_header(m->home, emit, ectx);
    for (t = 0; t < 16; t++) {
        const int x = MIX_STRIP_X0 + t * MIX_STRIP_W, y = MIX_STRIP_Y;
        const int fl = m->mfollow[t];                                        /* [mixermotion] */
        const int fy = y + 250 - (int)(189.0f * (fl & 1 ? m->lane[t][0] : m->vol[t]) / 127.0f + 0.5f);
        for (c = 0; c < 2; c++) bar(emit, ectx, x + (c ? 19 : 10), y + 250, MIX_METER_H, m->meter[t][c], m->peak[t][c], 0);
        image_tint(emit, ectx, "p1005_guagechecker", x + 23, fy - 4, fl & 1 ? TM_MOTION_CYAN : 0);
        dial(emit, ectx, x + 16, y + 42, 0.5f, 0.5f + (fl & 2 ? m->lane[t][1] : m->pan[t]) / 128.0f, 1, fl & 2 ? TM_MOTION_CYAN : 0);
        strip_tags(m, t, 2, emit, ectx);                                     /* [mixermotion] VOLUME / PAN (no SEND here) */
    }
    for (c = 0; c < 2; c++) bar(emit, ectx, c ? 712 : 701, 378, 238, m->hp_meter[c], m->hp_peak[c], 1);
    image(emit, ectx, "p1005_guagechecker", 718, 378 - (int)(238.0f * m->headphones / 127.0f + 0.5f) - 5);
    image(emit, ectx, "p1005_guagechecker", 776, 378 - (int)(238.0f * m->master / 127.0f + 0.5f) - 5);
    home_walk_meter(m->home, emit, ectx);
    if (m->hp_cue) {                                                /* HP CUE value (stock: text in the box) */
        draw_op_t o; memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.x = 26; o.y = 348 + 20; o.w = 96; o.h = 26; o.text = m->hp_cue; o.size = 17; o.xscale = 90;
        o.align = 1; o.argb = 0xffffffffu; o.clip_y = 348;
        emit(ectx, &o);
    }
    snprintf(head, sizeof head, "p%04d_headt%d", 502 + m->home->selected, m->home->selected + 1);
    trackmenu_walk_dock(m->knob, head, emit, ectx);
    image(emit, ectx, "p1065_separateline", 399, 404);
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
