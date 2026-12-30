/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* TRACK MENU > BROWSE drawing (see browse.h). Geometry: skin layouts LS_L_401 (page) and LS_L_400 (tree: icon x
 * 166 + 20 * depth, text x 189 + 20 * depth, tree lines x 156 + 20 * depth), stock screen
 * private/ref/stock_pages/tm_browse.png (emulator, 2026-11-25). Our own code. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "browse.h"
#include "project.h"

static const uint32_t TEXT = 0xffcfd3de, TEXT_FOCUS = 0xff000000, TEXT_ASSIGNED = 0xff427da5;   /* text_023 1nrm/3fcs/2slc */

static void image(emit_fn emit, void *ectx, const char *name, int x, int y)
{
    draw_op_t o;
    image_t *im = skin_picture(name);
    if (!im) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.opacity = 100;
    emit(ectx, &o);
}

static void text(emit_fn emit, void *ectx, const char *s, int x, int y, int w, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = y + PJ_TEXT_BASE; o.w = w; o.h = BR_ROW_H; o.clip_y = y;
    o.size = PJ_TEXT_SIZE; o.xscale = PJ_TEXT_XSCALE; o.argb = c; o.ellipsis = 1;
    emit(ectx, &o);
}

static void decide(void *ctx, const char *path, const part_t *p, choice_t *ch)
{
    browse_model_t *b = ctx;
    const char *k = p->key;
    if (PM_HAS(path, "/ref_1_L_100/")) {                      /* status bar: titles drawn by title_walk */
        home_decide(b->home, path, p, ch);
        if (PM_HAS(k, "_title") && !PM_HAS(k, "titlebase") && !PM_HAS(k, "titlehome")) ch->show = 0;
        if (PM_HAS(k, "f_1_p0051_titlejoint")) ch->show = 1;
        return;
    }
    if (PM_HAS(path, "/ref_1_L_110_1/")) {                    /* BPM .. BAR:BEAT:STEP; the track frame covers the rest */
        home_decide(b->home, path, p, ch);
        if (p->x >= 486 || PM_HAS(k, "p0202_projecticon") || !strcmp(k, "bt_1_p0001_genbtn")) ch->show = 0;
        return;
    }
    if (PM_HAS(path, "/ref_1_L_113/")) {
        if (p->kind == P_TEXT) {                               /* [tidy3] stock: the track's sample name (S_b04_browse) */
            if (!b->home || !b->home->track[b->track & 15].name[0]) { ch->show = 0; return; }
            ch->text = b->home->track[b->track & 15].name; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE;
            ch->text_base = 19; ch->text_inset = 4; ch->text_color = 0xffced3deu;   /* [uipolish] B5: stock track box text */
            return;
        }
        if (PM_HAS(k, "p0223_padno1")) { static char n[24]; snprintf(n, sizeof n, "p%04d_padno%d", 223 + b->track, b->track + 1); ch->pic = n; return; }
        if (PM_HAS(k, "p0222_padindicator")) { ch->tint = b->track_color; return; }
        if (PM_HAS(k, "p0221_trackframe")) { ch->tint = b->track_color; return; }
        return;
    }
    if (p->kind == P_REF) return;
    if (p->kind == P_TEXT) {
        if (PM_HAS(k, "l_1_text_011")) {                      /* list title */
            if (b->kbd && b->filter) { ch->show = 0; return; }   /* [ui] TEXT: the search field instead */
            ch->text = b->list_title ? b->list_title : "FOLDER"; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE; ch->text_base = 19;
            ch->text_inset = 28; ch->text_color = 0xffffffff;
            return;
        }
        ch->show = 0;                                         /* the sample rows: drawn below */
        return;
    }
    if (PM_HAS(k, "p3001_listlightcolor") || PM_HAS(k, "p3002_listdarkcolor") || PM_HAS(k, "p0405_scrollbar")) { ch->show = 0; return; }
    if (PM_HAS(k, "p3022_") || PM_HAS(k, "p3023_") || PM_HAS(k, "p3024_") || PM_HAS(k, "p3025_")) { ch->show = 0; return; }
    if (PM_HAS(k, "p0021_indicator")) { ch->state = b->preview ? "on" : "off"; return; }
    if (PM_HAS(k, "p0409_sortdesc") || PM_HAS(k, "p3021_folder")) { ch->show = 0; return; }   /* drawn after the walk */
    if (PM_HAS(k, "ft_1_p0401_listtitle")) { ch->show = 0; return; }
    if (b->kbd && b->filter && PM_HAS(k, "p0404_listoutline")) { ch->show = 0; return; }   /* [ui] drawn 6 rows tall */
}

int browse_visible(const browse_model_t *b) { return b->kbd && b->filter ? BR_VISIBLE_TEXT : BR_VISIBLE; }

int browse_go_at(const browse_model_t *b, int x, int y)          /* LS_L_403 bt_1_p0005_padbtn */
{
    return b->kbd && b->filter && sp16_in(x, y, 634, 108, 71, 28);
}

void browse_scroll_to_cursor(browse_model_t *b)
{
    b->top = listwin_follow(b->cursor, b->top, b->n, browse_visible(b));   /* [ui] */
}

int browse_row_at(const browse_model_t *b, int x, int y)
{
    int r;
    if (x < 146 || x >= 768 || y < BR_Y0 || y >= BR_Y0 + browse_visible(b) * BR_ROW_H) return -1;
    r = b->top + (y - BR_Y0) / BR_ROW_H;
    return r < b->n ? r : -1;
}

int browse_button_at(int x, int y)
{
    static const int ys[5] = {108, 178, 248, 318, 388};      /* LS_L_401 bt_1, bt_2, bt_4, bt_3, bt_5 */
    int i;
    if (x < 18 || x >= 130) return -1;
    for (i = 0; i < 5; i++) if (sp16_in(x, y, 18, ys[i], 112, 64)) return i;   /* [touch2] records the rect */
    return -1;
}

void browse_walk(browse_model_t *b, emit_fn emit, void *ectx)
{
    draw_op_t o;
    int i, d;
    const int search = b->kbd && b->filter, vis = browse_visible(b);   /* [ui] stock's inline TEXT search (LS_L_403) */
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u;
    emit(ectx, &o);
    skin_sliced("p0401_listtitle", NULL, 146, 108, search ? 486 : b->filter ? 561 : 636, 28, emit, ectx);   /* FOLDER: one bar, no sort button */
    skin_walk("401", 0, 0, decide, b, emit, ectx);
    image(emit, ectx, b->filter ? "p3025_textsearch" : "p3021_folder", 27, 144);   /* FILTER TYPE value (in front of its base) */
    if (b->filter) skin_sliced(b->sort_desc ? "p0409_sortdesc" : "p0408_sortasc", "1nrm", 711, 108, 71, 28, emit, ectx);   /* [files] LS_L_401 b_1 */
    title_walk("p0062_titletrackmenu", "p0063_titlebrowse", emit, ectx);
    home_walk_header(b->home, emit, ectx);
    if (search) {                                             /* [ui] field: magnifier, text, caret; GO */
        int w = 0;
        image(emit, ectx, "p0407_searchicon", 162, 113);
        if (b->kbd->text[0]) {
            memset(&o, 0, sizeof o);
            o.kind = OP_TEXT; o.text = b->kbd->text; o.x = 185; o.y = 108 + PJ_TEXT_BASE; o.w = 440; o.h = 28; o.clip_y = 108;
            o.size = PJ_TEXT_SIZE; o.xscale = PJ_TEXT_XSCALE; o.argb = 0xffffffffu;
            emit(ectx, &o);
        }
        if (b->kbd->measure) {
            char t[64];
            snprintf(t, sizeof t, "%.*s", b->kbd->caret, b->kbd->text);
            w = b->kbd->measure(t, PJ_TEXT_SIZE, PJ_TEXT_XSCALE);
        }
        if (185 + w + 1 < 630) image(emit, ectx, "p0355_textcaret", 185 + w + 1, 113);
        skin_sliced("p0005_padbtn", "1nrm", 634, 108, 71, 28, emit, ectx);
        memset(&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = "GO"; o.x = 634; o.y = 108 + PJ_TEXT_BASE; o.w = 71; o.h = 28; o.clip_y = 108;
        o.size = PJ_TEXT_SIZE; o.xscale = PJ_TEXT_XSCALE; o.argb = 0xffffffffu; o.align = 1;
        emit(ectx, &o);
    }
    for (i = 0; i < vis; i++) {
        const int r = b->top + i, y = BR_Y0 + i * BR_ROW_H;
        const int focus = r == b->cursor && (r < b->n || (search && r == 0));   /* [ui] stock: an empty TEXT list lights row 1 */
        const char *bg = (r & 1) ? "p3002_listdarkcolor" : "p3001_listlightcolor";
        const br_row_t *w;
        const char *st;
        char ic[40];
        skin_sliced(bg, focus ? "3fcs" : "1nrm", 146, y, 622, BR_ROW_H, emit, ectx);
        if (r >= b->n) continue;
        if (r - b->base < 0 || r - b->base >= BR_MAX) continue;
        w = &b->rows[r - b->base];
        st = focus ? "3fcs" : r == b->assigned ? "2slc" : "1nrm";
        for (d = 0; d < w->depth && !b->flat; d++)            /* ancestors with more below: vertical lines */
            if (w->more >> d & 1) image(emit, ectx, "p3031_treeline1", 156 + 20 * d, y);
        if (!b->flat) image(emit, ectx, w->last ? "p3033_treeline3" : "p3032_treeline2", 156 + 20 * w->depth, y);
        snprintf(ic, sizeof ic, "%s_%s", w->kind == BR_FILE ? "p3043_song" : w->kind == BR_FOLDER_OPEN ? "p3042_folderopen" : "p3041_folderclose", st);
        if (!b->flat) image(emit, ectx, ic, 166 + 20 * w->depth, y + 5);   /* [files] TEXT results: no icon (stock) */
        if (w->usb) image(emit, ectx, focus ? "p3044_usb_3fcs" : r == b->assigned ? "p3044_usb_2slc" : "p3044_usb_1nrm", 732, y + 5);   /* [files] stock (emulator) */
        text(emit, ectx, w->name, (b->flat ? 162 : 189 + 20 * w->depth), y, (w->usb ? 540 : 563) - 20 * w->depth,
             focus ? TEXT_FOCUS : r == b->assigned ? TEXT_ASSIGNED : TEXT);
    }
    skin_sliced("p0404_listoutline", NULL, 146, 143, 636, search ? 169 : 309, emit, ectx);
    {   /* scrollbar thumb: track 149..446, TEXT 149..305 (LS_L_403 ft_1_p0405_scrollbar 156 tall) ([ui] listwin.h) */
        int y, h;
        if (listwin_thumb(b->n, vis, b->top, search ? 156 : 297, 0, &y, &h)) skin_sliced("p0405_scrollbar", NULL, 773, 149 + y, 3, h, emit, ectx);
    }
    if (search) kbd_walk(b->kbd, 0, 312, emit, ectx);
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
#include "library_draw.h"                                             /* [library] */
