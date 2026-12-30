/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* TRACK SETTING drawing (stock 1.60 look, LS_L_200 + LS_L_201_5). The selected tile gets the white frame
 * p1064_selectcursor (stock screen); badges: velocity p1191 OFF / p1192 VEL, choke p1201..p1208 (p1209 = "--"
 * none), colour p1211_padclrno1..p1226 (#01..#16) on the track colour. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "tracksetting.h"
#include "trackmenu.h"

extern int NAME_SIZE, NAME_XSCALE, NAME_BASE, NAME_INSET;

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

static void tile_pos(int t, int *x, int *y) { *x = 18 + (t % 4) * 176; *y = 318 - (t / 4) * 70; }

int tracksetting_tile_at(int x, int y)
{
    int t, tx, ty;
    for (t = 0; t < 16; t++) { tile_pos(t, &tx, &ty); if (x >= tx && x < tx + 170 && y >= ty && y < ty + 64) return t; }
    return -1;
}

static int track_of(const char *path)
{
    const char *r = strstr(path, "/ref_");
    if (!r || !strstr(r, "_L_201")) return 0;
    return atoi(r + 5);
}

static void decide(void *vctx, const char *path, const part_t *p, choice_t *ch)
{
    tracksetting_model_t *m = vctx;
    home_model_t *h = m->home;
    const char *k = p->key;
    const int t = PM_NUM(1, track_of(path));
    if (PM_HAS(path, "/ref_1_L_100/")) {
        if (PM_HAS(k, "titlehome")) { ch->state = "off"; return; }
        if (!strcmp(k, "f_1_p0051_titlejoint")) return;
        home_decide(h, path, p, ch);
        return;
    }
    if (PM_HAS(path, "/ref_1_L_110_1/")) {
        home_decide(h, path, p, ch);
        if (PM_HAS(k, "tracksettingicon")) ch->state = "on";
        if (!strcmp(k, "bt_2_p0016_trsptbtn")) ch->state = "2slc";
        return;
    }
    if (p->kind == P_REF && !strcmp(p->pic, "201")) { ch->layout = "201_5"; return; }
    if (t) {
        const track_view_t *tv = &h->track[t - 1];
        const int i = t - 1;
        static char b[3][16][24];
        if (p->kind == P_TEXT) {
            ch->text = tv->name; ch->text_size = NAME_SIZE; ch->text_xscale = NAME_XSCALE; ch->text_base = NAME_BASE;
            ch->text_inset = NAME_INSET; ch->text_align = 0; ch->text_color = h->selected == i ? 0xffffffffu : 0xffcfd3de;
            return;
        }
        if (PM_HAS(k, "_p1011_padno1")) { snprintf(b[0][i], 24, "p%04d_padno%d", 1010 + t, t); ch->pic = b[0][i]; return; }
        if (PM_HAS(k, "p1192_velocityon")) { ch->pic = m->velocity[i] ? "p1192_velocityon" : "p1191_velocityoff"; return; }
        if (PM_HAS(k, "p1201_chokeno1")) {
            if (m->choke[i] < 0 || m->choke[i] >= TS_CHOKE_MAX) { ch->pic = "p1209_chokeno9"; return; }   /* "--" */
            snprintf(b[1][i], 24, "p%04d_chokeno%d", 1201 + m->choke[i], m->choke[i] + 1); ch->pic = b[1][i]; return;
        }
        if (PM_HAS(k, "p1211_padclrno1")) {
            const int c = m->colour[i] >= 0 && m->colour[i] < 16 ? m->colour[i] : i;
            snprintf(b[2][i], 24, "p%04d_padclrno%d", 1211 + c, c + 1); ch->pic = b[2][i]; return;
        }
        if (PM_HAS(k, "padindicatorl")) { ch->tint = m->velocity[i] ? tv->color : 0xff5a616b; return; }
        if (PM_HAS(k, "padindicatorc")) { ch->tint = m->choke[i] >= 0 ? tv->color : 0xff5a616b; return; }
        if (PM_HAS(k, "padindicator")) { ch->tint = tv->color; return; }
        return;
    }
    if (PM_HAS(path, "/ref_1_L_120/")) { ch->show = 0; return; }
    if (p->kind == P_DS && p->color == 7) { ch->show = 0; return; }
}

void tracksetting_update_dock(tracksetting_model_t *m)
{
    const int t = m->home->selected;
    knob_view_t *k = m->knob;
    k[0].label = "p0681_parametername"; k[1].label = "p0682_parametername"; k[2].label = "p0683_parametername";
    k[0].gauge = k[1].gauge = k[2].gauge = 0;
    snprintf(k[0].value, sizeof k[0].value, "%s", m->velocity[t] ? "ON" : "OFF");
    if (m->choke[t] < 0) snprintf(k[1].value, sizeof k[1].value, "--");
    else snprintf(k[1].value, sizeof k[1].value, "%d", m->choke[t] + 1);
    snprintf(k[2].value, sizeof k[2].value, "#%02d", (m->colour[t] >= 0 ? m->colour[t] : t) + 1);
}

void tracksetting_walk(tracksetting_model_t *m, emit_fn emit, void *ectx)
{
    char head[24];
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    skin_walk("200", 0, 0, decide, m, emit, ectx);
    image(emit, ectx, "p0073_titletracksetting_on", 74, 10);   /* [uipolish] at 74 as every crumb (was +5: a 5 px gap after HOME >) */
    home_walk_header(m->home, emit, ectx);
    home_walk_meter(m->home, emit, ectx);
    { int x, y; tile_pos(m->home->selected, &x, &y); skin_sliced("p1064_selectcursor", NULL, x, y, 170, 64, emit, ectx); }
    if (m->swap_from >= 0) {   /*
                                * (text_091 = 0,255,255) centred in the tile's c_N box (x + 3, y + 22, 164 x 24) */
        int i;
        for (i = 0; i < 2; i++) {
            const int t = i ? m->swap_to : m->swap_from;
            int x, y;
            draw_op_t o;
            if (t < 0 || t > 15 || (i && t == m->swap_from)) continue;
            tile_pos(t, &x, &y);
            skin_sliced("p1228_swapcursor", NULL, x, y, 170, 64, emit, ectx);
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = i ? "SWAP TO" : "SWAP FROM"; o.x = x + 3; o.y = y + 22 + NAME_BASE; o.w = 164; o.h = 24;
            o.clip_y = y + 22; o.align = 1; o.size = NAME_SIZE; o.xscale = NAME_XSCALE; o.argb = 0xff00ffffu;
            emit(ectx, &o);
        }
    }
    snprintf(head, sizeof head, "p%04d_headt%d", 502 + m->home->selected, m->home->selected + 1);
    trackmenu_walk_dock(m->knob, head, emit, ectx);
}

void tracksetting_model_default(tracksetting_model_t *m, home_model_t *home)
{
    int t;
    memset(m, 0, sizeof *m);
    m->home = home;
    for (t = 0; t < 16; t++) { m->choke[t] = -1; m->colour[t] = t; }
    m->swap_from = m->swap_to = -1;
    tracksetting_update_dock(m);
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
