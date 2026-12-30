/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [song] ARRANGER drawing (stock 1.60 look; geometry LS_L_270_1, see arranger.h). Our own code. */
#include <stdio.h>
#include <string.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "arranger.h"
#include "trackmenu.h"

#define TXT_FIXED 0xff586974u          /* text_025 */
#define TXT_NRM   0xffcfd3deu          /* text_021_1nrm */
#define TXT_FCS   0xff000000u          /* text_021_3fcs */

static void image(emit_fn emit, void *ectx, const char *name, int x, int y, int opacity)
{
    draw_op_t o;
    image_t *im = skin_picture(name);
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = opacity;
    emit(ectx, &o);
}

static void fill(emit_fn emit, void *ectx, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    emit(ectx, &o);
}

static void text(emit_fn emit, void *ectx, const char *s, int x, int y, int w, int align, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = y + 20; o.w = w; o.h = 24; o.clip_y = y;
    o.size = 20; o.xscale = 90; o.align = align; o.argb = c; o.ellipsis = 0;
    emit(ectx, &o);
}

/* status bar + HOME header, the song icon lit (stock: the icon's button 2slc + p0273 on) */
static void decide(void *ctx, const char *path, const part_t *p, choice_t *ch)
{
    arranger_model_t *m = ctx;
    const int in_bar = PM_HAS(path, "/ref_1_L_100/"), in_head = PM_HAS(path, "/ref_1_L_110_1/");
    if (!in_bar && !in_head) {
        if (p->kind == P_REF && (!strcmp(p->pic, "100") || !strcmp(p->pic, "110_1"))) return;
        if (PM_HAS(p->key, "p1001_master") || PM_HAS(p->key, "p1002_masterdiv")) return;   /* MASTER meter scale */
        if (p->kind == P_DS && (p->color == 4 || p->color == 11 || p->color == 12)) return;
        ch->show = 0;
        return;
    }
    home_decide(m->home, path, p, ch);
    if (in_bar && PM_HAS(p->key, "f_1_p0051_titlejoint")) ch->show = 1;
    if (in_head && PM_HAS(p->key, "songicon")) ch->state = "on";
    if (in_head && !strcmp(p->key, "bt_4_p0016_trsptbtn")) ch->state = "2slc";
}

/* column boxes (LS_L_270_1 genlist cells and text boxes) */
static const int CELL_X[7] = {146, 225, 304, 383, 462, 541, 620};
static const int CELL_W[7] = {79, 79, 79, 79, 79, 79, 81};

int arranger_button_at(int x, int y)
{
    int i;
    for (i = 0; i < 4; i++) if (sp16_in(x, y, 18, 108 + 70 * i, 112, 64)) return i + 1;
    return 0;
}

int arranger_row_at(const arranger_model_t *m, int x, int y)
{
    int r;
    if (x < 146 || x >= 701 || y < ARR_Y0 || y >= ARR_Y0 + ARR_ROWS * ARR_ROW_H) return -1;
    r = (y - ARR_Y0) / ARR_ROW_H;
    return m->top + r <= m->n ? m->top + r : -1;
}

void arranger_walk(arranger_model_t *m, emit_fn emit, void *ectx)
{
    static const char *LBL[4] = {"p1182_arrangement", "p1183_copy", "p1184_paste", "p1185_delete"};
    static const char *HEAD[7] = {"p1141_number", "p1142_position", "p1143_length", "p1144_scene", "p1145_pattern",
                                  "p1146_repeat", "p1147_bpm"};
    static const int HEAD_X[7] = {149, 228, 307, 386, 465, 544, 623}, HEAD_Y[7] = {115, 111, 111, 115, 115, 115, 115};
    int i, c;
    fill(emit, ectx, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
    skin_walk("200", 0, 0, decide, m, emit, ectx);
    {   /* title "HOME > ARRANGER" (stock draws ARRANGER; no title picture of that name in skin16) */
        draw_op_t o;
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = "ARRANGER"; o.x = 80; o.y = 22; o.w = 200; o.h = 20; o.clip_y = 4;
        o.size = 17; o.xscale = 92; o.argb = 0xffffffffu;
        emit(ectx, &o);
    }
    home_walk_header(m->home, emit, ectx);
    home_walk_meter(m->home, emit, ectx);

    /* left buttons: genbtn, label (COPY / PASTE / DELETE greyed when they cannot act) */
    for (i = 0; i < 4; i++) {
        const int y = 108 + 70 * i;
        int active = 1;
        skin_sliced("p0001_genbtn", "1nrm", 18, y, 112, 64, emit, ectx);
        if (i == 1 || i == 3) active = m->cursor < m->n && !m->locked;
        if (i == 2) active = m->can_paste && !m->locked;
        image(emit, ectx, LBL[i], 21, y + 16, active ? 100 : 30);
    }
    skin_sliced("p0021_indicator", m->arrangement_on ? "on" : "off", 26, 113, 96, 4, emit, ectx);

    /* list title cells */
    for (c = 0; c < 7; c++) {
        const int w = c == 6 ? 95 : 78;
        skin_sliced("p0401_listtitle", NULL, 146 + 79 * c, 108, w, 28, emit, ectx);
        image(emit, ectx, HEAD[c], HEAD_X[c], HEAD_Y[c], 100);
    }
    image(emit, ectx, "p1148_barstep", 228, 124, 100);
    image(emit, ectx, "p1148_barstep", 307, 124, 100);

    for (i = 0; i < ARR_ROWS; i++) {
        const arr_row_t *r = &m->row[i];
        const int y = ARR_Y0 + i * ARR_ROW_H, sel = m->top + i == m->cursor;
        if (!r->used && !r->end) continue;
        if (r->end) {
            skin_sliced("p0411_genlist", sel ? "3fcs" : "1nrm", 146, y, 555, ARR_ROW_H, emit, ectx);
            text(emit, ectx, "--- END OF ARRANGEMENT ---", 146, y + 4, 555, 1, sel ? TXT_FCS : TXT_NRM);
            continue;
        }
        for (c = 0; c < 7; c++) skin_sliced("p0411_genlist", sel ? "3fcs" : "1nrm", CELL_X[c], y, CELL_W[c], ARR_ROW_H, emit, ectx);
        if (m->playing == m->top + i) image(emit, ectx, sel ? "p1186_play_3fcs" : "p1186_play_1nrm", 153, y + 5, 100);   /* green mark */
        text(emit, ectx, r->no, 178, y + 6, 46, 1, TXT_FIXED);           /* stock: grey also on the cursor row */
        text(emit, ectx, r->pos, 228, y + 6, 73, 1, TXT_FIXED);
        text(emit, ectx, r->len, 307, y + 6, 73, 1, TXT_FIXED);
        text(emit, ectx, r->scene, 386, y + 6, 73, 1, sel ? TXT_FCS : TXT_NRM);
        text(emit, ectx, r->pattern, 465, y + 6, 73, 1, sel ? TXT_FCS : TXT_NRM);
        text(emit, ectx, r->repeat, 544, y + 6, 73, 1, sel ? TXT_FCS : TXT_NRM);
        text(emit, ectx, r->bpm, 623, y + 6, 75, 1, sel ? TXT_FCS : TXT_NRM);
    }
    skin_sliced("p0404_listoutline", NULL, 146, 141, 569, 241, emit, ectx);
    {   /* scrollbar thumb (track 147..376) over n + 1 rows (sections + END) */
        const int rows = m->n + 1, track = 229;
        int h = rows > ARR_ROWS ? track * ARR_ROWS / rows : track, y = 147;
        if (h < 12) h = 12;
        if (rows > ARR_ROWS) y += (track - h) * m->top / (rows - ARR_ROWS);
        skin_sliced("p0405_scrollbar", NULL, 706, y, 3, h, emit, ectx);
    }
    trackmenu_walk_dock(m->knob, NULL, emit, ectx);
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
