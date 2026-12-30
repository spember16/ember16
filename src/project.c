/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* PROJECT pages drawing (see project.h). Geometry from the stock 1.60 screens private/ref/stock_pages/project_button.png
 * and project_open.png (emulator, 2026-11-25) and the skin layouts LS_L_130 / 152 / 153 / 154. Our own code. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define PM_BASE 64                                           /* [optui] partmemo.h: the numbers of this file's questions */
#include "partmemo.h"
#include "sp16.h"
#include "project.h"
#include "listwin.h"

int PJ_TEXT_SIZE = 20, PJ_TEXT_XSCALE = 90, PJ_TEXT_BASE = 24, PJ_ROW_TEXT_X = 35;

static const uint32_t TEXT = 0xffcfd3de, TEXT_FOCUS = 0xff000000, WHITE = 0xffffffff;   /* text_021 1nrm / 3fcs, text_011 */

static void text(emit_fn emit, void *ectx, const char *s, int x, int y, int w, int base, int align, uint32_t c)
{
    draw_op_t o;
    if (!s || !s[0]) return;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = s; o.x = x; o.y = y + base; o.w = w; o.h = PL_ROW_H; o.clip_y = y;
    o.size = PJ_TEXT_SIZE; o.xscale = PJ_TEXT_XSCALE; o.argb = c; o.ellipsis = 1; o.align = align;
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

/* ---------------------------------------------------------------- header */
typedef struct { home_model_t *home; int keep_project; int mixer_lit; } hdr_ctx;   /* [modmatrix] keep_project; [masterpage] mixer_lit */

static void hdr_decide(void *ctx, const char *path, const part_t *p, choice_t *ch)
{
    hdr_ctx *h = ctx;
    const int in_bar = PM_HAS(path, "/ref_1_L_100/"), in_head = PM_HAS(path, "/ref_1_L_110_1/");
    if (!in_bar && !in_head) {
        if (p->kind == P_REF && (!strcmp(p->pic, "100") || !strcmp(p->pic, "110_1"))) return;
        ch->show = 0;                                         /* tiles, master meter, dock */
        return;
    }
    home_decide(h->home, path, p, ch);
    if (in_bar && PM_HAS(p->key, "f_1_p0051_titlejoint")) ch->show = 1;
    if (in_head && PM_HAS(p->key, "p0202_projecticon") && !h->keep_project) ch->pic = "p0201_backicon";   /* stock: back replaces it */
    if (in_head && h->mixer_lit && PM_HAS(p->key, "mixericon")) ch->state = "on";                     /* [masterpage] as the MIXER */
}

void title_walk(const char *crumb1, const char *crumb2, emit_fn emit, void *ectx)
{
    char b[64];
    if (!crumb1) return;
    snprintf(b, sizeof b, "%s_%s", crumb1, crumb2 ? "off" : "on");
    image(emit, ectx, b, 74, 10);
    if (crumb2) {                                             /* stock positions (LS_L_100): joint 175, title 184 */
        /* [tidy3] the joint right after the first crumb's picture (TRACK MENU 101 px wide -> 175 / 184 as before;
         * PROJECT 75 px -> 149 / 158, stock S_r03_set: joint 149..156, RENDER AUDIO from 164) */
        const image_t *c1 = skin_picture(b);
        const int jx = c1 ? 74 + c1->w : 175;
        image(emit, ectx, "p0051_titlejoint", jx, 13);
        snprintf(b, sizeof b, "%s_on", crumb2);
        image(emit, ectx, b, jx + 9, 10);
    }
}

void header_walk(home_model_t *h, const char *crumb, emit_fn emit, void *ectx) { header_walk2(h, crumb, NULL, emit, ectx); }
/* [modmatrix] a header-icon page of ours (HOME > XY): the HOME header as UTILITY / MIXER show it (project icon kept),
 * the crumb as text after HOME */
void header_walk_icon_page(home_model_t *h, const char *crumb_text, emit_fn emit, void *ectx)
{
    hdr_ctx c;
    memset(&c, 0, sizeof c);
    c.home = h; c.keep_project = 1;
    skin_walk("200", 0, 0, hdr_decide, &c, emit, ectx);
    crumb_tail("p0082_titlehome", 13, crumb_text, emit, ectx);   /* LS_L_100 o_1_p0082_titlehome 13,10 */
    home_walk_header(h, emit, ectx);
}
/* [modmatrix] HOME > crumb1 > crumb2, both as text: crumb1 dimmed like a stock "_off" crumb picture */
static void icon_page2(home_model_t *h, const char *crumb1, const char *crumb2, int mixer_lit, emit_fn emit, void *ectx);
void header_walk_icon_page2(home_model_t *h, const char *crumb1, const char *crumb2, emit_fn emit, void *ectx)
{
    icon_page2(h, crumb1, crumb2, 0, emit, ectx);
}
/* [masterpage] HOME > MIXER > MASTER: the same, with the mixer icon lit (the MIXER's header) */
void header_walk_mixer_page2(home_model_t *h, const char *crumb1, const char *crumb2, emit_fn emit, void *ectx)
{
    icon_page2(h, crumb1, crumb2, 1, emit, ectx);
}
static void icon_page2(home_model_t *h, const char *crumb1, const char *crumb2, int mixer_lit, emit_fn emit, void *ectx)
{
    extern int CRUMB_TEXT_SIZE, CRUMB_TEXT_XSCALE;
    hdr_ctx c;
    const image_t *j = skin_picture("p0051_titlejoint");
    draw_op_t o;
    int x, x2;
    memset(&c, 0, sizeof c);
    c.home = h; c.keep_project = 1; c.mixer_lit = mixer_lit;
    skin_walk("200", 0, 0, hdr_decide, &c, emit, ectx);
    x = crumb_tail("p0082_titlehome", 13, "", emit, ectx) - 220;      /* HOME picture + joint; x = where crumb1 starts */
    x2 = x + (text_width(crumb1, CRUMB_TEXT_SIZE) * CRUMB_TEXT_XSCALE + 50) / 100 + 6;
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = crumb1; o.x = x; o.y = 21; o.w = x2 - x; o.h = 14; o.clip_y = 6;
    o.size = CRUMB_TEXT_SIZE; o.xscale = CRUMB_TEXT_XSCALE; o.argb = 0xff5a6973u;   /* p0082_titlehome_off ink */
    emit(ectx, &o);
    if (j) {
        memset(&o, 0, sizeof o);
        o.kind = OP_IMAGE; o.im = j; o.x = x2; o.y = 13; o.w = j->w; o.h = j->h; o.opacity = 100;
        emit(ectx, &o);
    }
    memset(&o, 0, sizeof o);
    o.kind = OP_TEXT; o.text = crumb2; o.x = x2 + 14; o.y = 21; o.w = 200; o.h = 14; o.clip_y = 6;
    o.size = CRUMB_TEXT_SIZE; o.xscale = CRUMB_TEXT_XSCALE; o.argb = 0xffb9bec5u; o.ellipsis = 1;
    emit(ectx, &o);
    home_walk_header(h, emit, ectx);
}
void header_walk2(home_model_t *h, const char *crumb, const char *crumb2, emit_fn emit, void *ectx)   /* [tidy3] */
{
    hdr_ctx c;
    c.home = h; c.keep_project = 0; c.mixer_lit = 0;
    skin_walk("200", 0, 0, hdr_decide, &c, emit, ectx);
    title_walk(crumb, crumb2, emit, ectx);
    home_walk_header(h, emit, ectx);
}

/* ---------------------------------------------------------------- lists */
void plist_scroll_to_cursor(plist_t *l)
{
    l->top = listwin_follow(l->cursor, l->top, l->n, PL_VISIBLE);   /* [ui] */
}

int plist_row_at(const plist_t *l, int y)
{
    int r;
    if (y < PL_Y0 || y >= PL_Y0 + PL_VISIBLE * PL_ROW_H) return -1;
    r = l->top + (y - PL_Y0) / PL_ROW_H;
    return r < l->n ? r : -1;
}

void plist_walk(plist_t *l, emit_fn emit, void *ectx)
{
    draw_op_t o;
    int i;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = 0xff000000u;
    emit(ectx, &o);
    header_walk(l->home, l->crumb, emit, ectx);
    if (l->crumb && l->crumb_tail) crumb_tail(l->crumb, 74, l->crumb_tail, emit, ectx);   /* [uipolish] HOME > PROJECT > OPEN */
    skin_sliced("p0401_listtitle", NULL, 18, 108, 764, 28, emit, ectx);
    text(emit, ectx, l->title, 39, 108, 600, PJ_TEXT_BASE, 0, WHITE);
    for (i = 0; i < PL_VISIBLE; i++) {
        const int r = l->top + i, y = PL_Y0 + i * PL_ROW_H, sel = r == l->cursor && r < l->n;
        skin_sliced("p0411_genlist", sel ? "2slc" : "1nrm", 18, y, 750, PL_ROW_H, emit, ectx);
        if (r >= l->n) continue;
        text(emit, ectx, l->rows[r], PJ_ROW_TEXT_X, y, 680, PJ_TEXT_BASE, 0,
             sel ? TEXT_FOCUS : r + 1 == l->current ? 0xff427da5u : TEXT);   /* [integrate] open project: stock blue (emulator) */
        if (l->icon[r] == 1) image(emit, ectx, sel ? "p3044_usb_3fcs" : "p3044_usb_1nrm", 732, y + 5);
    }
    skin_sliced("p0404_listoutline", NULL, 18, 143, 764, 309, emit, ectx);
    {                                                         /* scrollbar thumb, track 149..446 ([ui] listwin.h) */
        int y, h;
        if (listwin_thumb(l->n, PL_VISIBLE, l->top, 297, 0, &y, &h)) skin_sliced("p0405_scrollbar", NULL, 773, 149 + y, 3, h, emit, ectx);
    }
}

/* ---------------------------------------------------------------- keyboard */
/*
 * 2026-11-28, SAVE AS / BROWSE TEXT, scratchpad ui/cap/st_kb*, st_br8): TWO touch layers, letters (lowercase, the
 * corner key reads "123") and numbers + symbols (the key reads "abc"); capitals only while the panel SHIFT is held
 * (labels follow; SHIFT does nothing on the numbers layer); the numbers layer shows 23 keys: 1..0 / # + - ( ) & @ . ,
 * / ! ' ~ _, the last three keys of row 3 are not drawn and do not act. Every keyboard opens on letters. */
static const char *const KBD[3][26] = {
    {"q","w","e","r","t","y","u","i","o","p", "a","s","d","f","g","h","j","k","l", "z","x","c","v","b","n","m"},
    {"1","2","3","4","5","6","7","8","9","0", "#","+","-","(",")","&","@",".",",", "!","'","~","_","","",""},
    {"Q","W","E","R","T","Y","U","I","O","P", "A","S","D","F","G","H","J","K","L", "Z","X","C","V","B","N","M"}};

const char *kbd_char(int layer, int caps, int n)
{
    if (layer < 0 || layer > 1 || n < 1 || n > 26) return "";
    return KBD[layer == 0 && caps ? 2 : layer][n - 1];
}
int kbd_key_hidden(int layer, int n) { return layer == 1 && n >= 24 && n <= 26; }
const char *kbd_layer_label(int layer) { return layer == 1 ? "abc" : "123"; }

/* a LS_L_130 button key ("bt_n_p0005_padbtn", optionally "130/..." from a popup hit) as a KBD_ code */
int kbd_key_code(const char *key)
{
    const char *b = strstr(key, "bt_");
    int n;
    if (!b || (strchr(key, '/') && strncmp(key, "130/", 4))) return KBD_NONE;
    n = atoi(b + 3);
    if (strstr(b, "p0301_keyboardbtn")) return n == 1 ? KBD_DEL : KBD_LAYER;
    if (!strstr(b, "p0005_padbtn")) return KBD_NONE;
    if (n >= 1 && n <= 26) return n;
    return n == 27 ? KBD_LEFT : n == 28 ? KBD_RIGHT : n == 29 ? KBD_SPACE : KBD_NONE;
}

/* the key of LS_L_130 under x,y with the keyboard drawn at ox,oy (hidden keys never act) */
int kbd_key_at(const popup_t *p, int ox, int oy, int x, int y)
{
    char key[64];
    int k;
    if (!skin_hit("130", ox, oy, x, y, key, sizeof key)) return KBD_NONE;
    k = kbd_key_code(key);
    return k >= 1 && k <= 26 && kbd_key_hidden(p->layer, k) ? KBD_NONE : k;
}

/* the panel SHIFT on a keyboard (stock: capitals while held); 1 when the keys changed (repaint them) */
int kbd_shift(popup_t *p, const char *button, int down)
{
    if (p->kind != POP_NAME || strcmp(button, "shift") || p->caps == (down != 0)) return 0;
    p->caps = down != 0;
    return 1;
}

/* a key's edit of p->text / caret / layer, text at most maxlen bytes; 1 when something changed */
int kbd_apply(popup_t *p, int k, int maxlen)
{
    const int len = (int)strlen(p->text);
    const char *s = k >= 1 && k <= 26 ? kbd_char(p->layer, p->caps, k) : k == KBD_SPACE ? " " : NULL;
    if (maxlen > (int)sizeof p->text - 1) maxlen = (int)sizeof p->text - 1;
    if (p->caret < 0) p->caret = 0;
    if (p->caret > len) p->caret = len;
    if (s && *s) {
        const int add = (int)strlen(s);
        if (len + add > maxlen) return 0;
        memmove(p->text + p->caret + add, p->text + p->caret, (size_t)(len - p->caret + 1));
        memcpy(p->text + p->caret, s, (size_t)add);
        p->caret += add;
        return 1;
    }
    switch (k) {
    case KBD_DEL:
        if (p->caret <= 0) return 0;
        memmove(p->text + p->caret - 1, p->text + p->caret, (size_t)(len - p->caret + 1));
        p->caret--;
        return 1;
    case KBD_LAYER: p->layer = !p->layer; return 1;
    case KBD_LEFT: if (p->caret <= 0) return 0; p->caret--; return 1;
    case KBD_RIGHT: if (p->caret >= len) return 0; p->caret++; return 1;
    default: return 0;
    }
}

/* ---------------------------------------------------------------- popups */
static void pop_text(choice_t *ch, const char *s, int align, uint32_t c);
static int nth(const char *key, const char *tail);
/* LS_L_130's parts for a keyboard state */
static void kbd_decide(void *ctx, const char *path, const part_t *p, choice_t *ch)
{
    const popup_t *pp = ctx;
    const char *k = p->key;
    int i;
    (void)path;
    if (p->kind == P_TEXT) {
        i = nth(k, "_text_001");
        if (i >= 1 && i <= 26) pop_text(ch, kbd_char(pp->layer, pp->caps, i), 1, TEXT);
        else if (i == 27) pop_text(ch, kbd_layer_label(pp->layer), 1, TEXT);
        else if (i == 28) pop_text(ch, "SPACE", 1, TEXT);   /* [tidy2] stock sys_createnew_name.png */
        else ch->show = 0;
        return;
    }
    if (p->kind == P_BT && PM_HAS(k, "p0005_padbtn") && kbd_key_hidden(pp->layer, p->index)) ch->show = 0;   /* [ui] */
}

void kbd_walk(popup_t *p, int ox, int oy, emit_fn emit, void *ectx)   /* [ui] the keyboard alone (BROWSE TEXT) */
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = ox; o.y = oy; o.w = SCREEN_W; o.h = 168; o.argb = 0xff000000u;   /* opaque band (L_130 null_BG) */
    emit(ectx, &o);
    skin_walk("130", ox, oy, kbd_decide, p, emit, ectx);
}
static int nth(const char *key, const char *tail)             /* "c_2_text_031" with tail "_text_031" -> 2 */
{
    const char *u = strchr(key, '_');
    return u && strstr(key, tail) ? atoi(u + 1) : 0;
}

static void pop_text(choice_t *ch, const char *s, int align, uint32_t c)
{
    ch->text = s; ch->text_size = PJ_TEXT_SIZE; ch->text_xscale = PJ_TEXT_XSCALE; ch->text_base = 19;
    ch->text_align = align; ch->text_color = c;
}

/* [sys] stock's sizing (see project.h) */
const char *popup_layout(const popup_t *p)
{
    if (p->kind == POP_NAME) return p->button3 ? "154_2" : "154";
    if (p->kind == POP_PROGRESS) return "153";
    return p->kind == POP_CONFIRM && p->buttons[1] ? "152" : "152_2";
}

int popup_shift(const popup_t *p)
{
    int n = 0, i;
    if (p->kind != POP_CONFIRM && p->kind != POP_MESSAGE) return 0;
    for (i = 0; i < 8; i++) if (p->lines[i]) n = i + 1;
    return (8 - (n < 1 ? 1 : n)) * 16;
}

int popup_button_enabled(const popup_t *p, int i)
{
    if (i >= 1 && i <= 3 && (p->disabled >> i & 1)) return 0;   /* [uipolish] greyed by the page */
    return !(p->kind == POP_NAME && i >= 2 && !p->text[0]);
}

int popup_hit(const popup_t *p, int x, int y, char *key, int keylen)
{
    const char *b;
    if (!skin_hit(popup_layout(p), 0, -popup_shift(p), x, y, key, keylen)) return 0;
    if (!strncmp(key, "130/bt_", 7) && strstr(key, "p0005_padbtn") && kbd_key_hidden(p->layer, atoi(key + 7))) { key[0] = 0; return 0; }   /* [ui] */
    b = strstr(key, "bt_");                                   /* a greyed button does not act (stock: disabled) */
    if (b && b == key && strstr(key, "p0001_genbtn") && !popup_button_enabled(p, atoi(key + 3))) { key[0] = 0; return 0; }
    return 1;
}

static void pop_decide(void *ctx, const char *path, const part_t *p, choice_t *ch)
{
    popup_t *pp = ctx;
    const char *k = p->key;
    const int d = popup_shift(pp);                            /* [sys] */
    int i;
    if (PM_HAS(path, "/ref_1_L_130")) { kbd_decide(ctx, path, p, ch); return; }   /* keyboard */
    if (p->kind == P_TEXT) {
        if ((i = nth(k, "_text_011")) == 1 && strncmp(k, "c_", 2) == 0) { pop_text(ch, pp->title, 1, WHITE); ch->dy = d; return; }
        if (i == 2) { pop_text(ch, pp->text, 0, WHITE); ch->text_align = 0; return; }        /* LS_L_154 name field */
        if ((i = nth(k, "_text_031")) >= 1 && i <= 8) { pop_text(ch, pp->lines[i - 1], 1, TEXT); ch->dy = d; return; }
        if ((i = nth(k, "_text_002")) >= 1 && i <= 3) {           /* [sampling] 3: LS_L_154_2 */
            const char *b = pp->kind == POP_MESSAGE ? (i == 1 ? pp->buttons[0] : NULL) : i == 3 ? pp->button3 : pp->buttons[i - 1];
            pop_text(ch, b, 1, popup_button_enabled(pp, i) ? TEXT : 0xff212224u);   /* [sys] greyed: stock 33,34,36 */
            ch->dy = -d;
            return;
        }
        ch->show = 0;
        return;
    }
    if (p->kind == P_BT && PM_HAS(k, "p0001_genbtn")) {
        i = p->index;
        if (pp->kind == POP_PROGRESS && (i != 1 || !pp->buttons[0])) { ch->show = 0; return; }   /* [tidy3] stock RENDERING: CANCEL */
        if (pp->kind == POP_MESSAGE && i != 1) { ch->show = 0; return; }
        if (pp->kind == POP_CONFIRM && i == 2 && !pp->buttons[1]) { ch->show = 0; return; }   /* [system] one-button confirm */
        ch->state = "1nrm";                                   /* the skin has no selected genbtn: stock popups are touched */
        ch->dy = -d;                                          /* [sys] */
        if (!popup_button_enabled(pp, i)) ch->opacity = 30;   /* [sys] greyed: stock body 16 -> 4, edge 41 -> 12 */
        return;
    }
    if (d && PM_HAS(k, "p0352_popupbasetitle")) { ch->dy = d; ch->dh = -2 * d; return; }   /* [sys] the frame */
    if (PM_HAS(k, "p0356_framebase") && pp->kind == POP_MESSAGE) { ch->show = 0; return; }
    if (PM_HAS(k, "p0355_textcaret")) {                       /* after the typed text */
        ch->show = 0;
        return;
    }
}

void popup_walk(popup_t *p, emit_fn emit, void *ectx)
{
    const char *lay = popup_layout(p);                        /* [sys] */
    if (p->kind == POP_NONE) return;
    if (p->kind == POP_NAME) {                                /* [tidy2] stock: the keyboard band (L_130 null_BG) is
                                                                 opaque - no page text between the keys */
        draw_op_t o;
        memset(&o, 0, sizeof o);
        o.kind = OP_FILL; o.x = 0; o.y = 312; o.w = SCREEN_W; o.h = 168; o.argb = 0xff000000u;
        emit(ectx, &o);
    }
    skin_walk(lay, 0, 0, pop_decide, p, emit, ectx);
    if (p->kind == POP_PROGRESS) {                            /* the bar: colour c021 inside the frame (LS_L_153) */
        draw_op_t o;
        memset(&o, 0, sizeof o);
        o.kind = OP_FILL; o.x = 153; o.y = 254; o.w = 494 * (p->progress < 0 ? 0 : p->progress > 100 ? 100 : p->progress) / 100;
        o.h = 6; o.argb = skin_color(21);
        if (o.w > 0) emit(ectx, &o);
    }
    if (p->kind == POP_NAME) {                                /* caret: after the text up to it */
        char b[64];
        int w = 0;
        snprintf(b, sizeof b, "%.*s", p->caret, p->text);
        if (p->measure) w = p->measure(b, PJ_TEXT_SIZE, PJ_TEXT_XSCALE);
        image(emit, ectx, "p0355_textcaret", 164 + w + 1, 157);
    }
}

/* ---------------------------------------------------------------- hit test */
static int hit_rec(const char *id, int ox, int oy, int x, int y, char *key, int keylen, int depth)
{
    layout_t *l = skin_layout(id);
    int i;
    if (!l || depth > 6) return 0;
    for (i = 0; i < l->n; i++) {                              /* front to back: the first hit is the front-most */
        const part_t *p = &l->parts[i];
        const int px = ox + p->x, py = oy + p->y;
        if (p->kind == P_REF) {
            char lid[24];
            if (skin_layout(p->pic)) snprintf(lid, sizeof lid, "%s", p->pic); else snprintf(lid, sizeof lid, "%s_1", p->pic);
            if (hit_rec(lid, px, py, x, y, key, keylen, depth + 1)) return 1;
            continue;
        }
        if (strncmp(p->key, "bt_", 3)) continue;
        if (sp16_in(x, y, px, py, p->w, p->h)) {                /* [touch2] records the rect */
            snprintf(key, (size_t)keylen, "%s%s%s", depth ? id : "", depth ? "/" : "", p->key);
            return 1;
        }
    }
    return 0;
}

/* [bigknob] every bt_ part of a layout tree (the boxes skin_hit tests), screen coords, alternate-state duplicates
 * (centres within 4 px) dropped: the selector walk's items on a page drawn from one layout */
static int buttons_rec(const char *id, int ox, int oy, int box[][4], int n, int max, int depth)
{
    layout_t *l = skin_layout(id);
    int i, k;
    if (!l || depth > 6) return n;
    for (i = 0; i < l->n && n < max; i++) {
        const part_t *p = &l->parts[i];
        const int px = ox + p->x, py = oy + p->y;
        if (p->kind == P_REF) {
            char lid[24];
            if (skin_layout(p->pic)) snprintf(lid, sizeof lid, "%s", p->pic); else snprintf(lid, sizeof lid, "%s_1", p->pic);
            n = buttons_rec(lid, px, py, box, n, max, depth + 1);
            continue;
        }
        if (strncmp(p->key, "bt_", 3) || p->w < 6 || p->h < 6) continue;
        for (k = 0; k < n; k++) {
            const int dx = (box[k][0] + box[k][2] / 2) - (px + p->w / 2), dy = (box[k][1] + box[k][3] / 2) - (py + p->h / 2);
            if (dx > -4 && dx < 4 && dy > -4 && dy < 4) break;
        }
        if (k < n) continue;
        box[n][0] = px; box[n][1] = py; box[n][2] = p->w; box[n][3] = p->h;
        n++;
    }
    return n;
}
int skin_buttons(const char *layout_id, int ox, int oy, int box[][4], int max)
{
    return buttons_rec(layout_id, ox, oy, box, 0, max, 0);
}

int skin_hit(const char *layout_id, int ox, int oy, int x, int y, char *key, int keylen)
{
    if (keylen > 0) key[0] = 0;
    return hit_rec(layout_id, ox, oy, x, y, key, keylen, 0);
}
PM_CHECK(PM_WORDS * 32);                                              /* [optui] */
