/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* PROJECT pages (header project icon): the PROJECT menu, OPEN / DELETE lists, stock's popups (confirm, message,
 * progress) and the name entry with stock's on-screen keyboard. Shared C walker, like home.c / utility.c.
 * Skin: lists drawn like stock's (list title p0401 18,108 764x28, rows 28 px from y 143, p0411_genlist 1nrm/2slc full
 * width 750, text x 35, USB icon p3044_usb at x 733); popups = layouts LS_L_152 (title, lines, 2 buttons),
 * LS_L_153 (title, 2 lines, progress bar / 1 button), LS_L_154 (name entry) + LS_L_130 (keyboard at 0,312).
 * [sys] confirms LS_L_152, one-button confirms / OK messages LS_L_152_2, both sized to their lines: stock's
 * LS_L_153 is the ProgressBarWindowPopupWidget (sys_usb_reload.png). */
#ifndef PROJECT_H
#define PROJECT_H
#include "home.h"
#include "listwin.h"                    /* [ui] list window maths */

#define PL_MAX 256
#define PL_VISIBLE 11
#define PL_Y0 143
#define PL_ROW_H 28

typedef struct {
    home_model_t *home;               /* header: BPM, scene, pattern, status bar */
    const char *crumb;                /* status bar title picture after "HOME >", e.g. "p0058_titleproject" */
    const char *crumb_tail;           /* [uipolish] a last crumb as text after it ("OPEN", "DELETE"); NULL = none */
    const char *title;                /* list title text: "PROJECT", "OPEN PROJECT", "DELETE PROJECT" */
    int n, cursor, top;
    char rows[PL_MAX][80];
    int icon[PL_MAX];                 /* 0 none, 1 USB, 2 internal (no picture in stock's skin: none drawn) */
    int current;                      /* [integrate] 1-based row of the open project (its name blue), 0 = none */
} plist_t;

enum { POP_NONE, POP_CONFIRM, POP_MESSAGE, POP_PROGRESS, POP_NAME };
typedef struct {
    int kind;
    const char *title;
    const char *lines[8];             /* [sys] up to stock's 8 (LS_L_152); NULL ends them, "" = an empty line */
    const char *buttons[2];           /* CONFIRM: [0] left (CANCEL), [1] right (OK); MESSAGE: [0] */
    int focus;                        /* the button the big encoder points at (drawn selected) */
    int progress;                     /* 0..100 (POP_PROGRESS) */
    char text[64];                    /* POP_NAME: the name being typed */
    int caret;                        /* byte index of the caret */
    int layer;                        /* [ui] keyboard layer 0 letters, 1 numbers + symbols (stock: two layers) */
    int caps;                         /* [ui] the panel SHIFT is held: capital letters (stock) */
    int (*measure)(const char *s, int size, int xscale);   /* text width in px (back end), for the caret */
    const char *button3;              /* [sampling] POP_NAME with a third button (stock LS_L_154_2: CANCEL /
                                         SAVE&REPLACE / SAVE): buttons[0], buttons[1], button3 left to right */
    int disabled;                     /* [uipolish] bit i (1..3) = button i greyed and inert (SAVE TO USB with no stick);
                                         0 = all as popup_button_enabled's own rule */
} popup_t;

void plist_walk(plist_t *l, emit_fn emit, void *ectx);
void plist_scroll_to_cursor(plist_t *l);
int plist_row_at(const plist_t *l, int y);                       /* touch y -> row, -1 if none */
void popup_walk(popup_t *p, emit_fn emit, void *ectx);
/*
 * moves down by d and loses 2d, title and lines move down by d, the buttons up by d): the layout id, that shift, the
 * hit test with it (0 on a greyed button), and whether button i (1-based) acts: a name popup's buttons after CANCEL
 * are greyed while the name is empty (InputStringPopupWidgetController 0x1f6948 / 0x1f69dc, flag 1 in every caller) */
const char *popup_layout(const popup_t *p);
int popup_shift(const popup_t *p);
int popup_hit(const popup_t *p, int x, int y, char *key, int keylen);
int popup_button_enabled(const popup_t *p, int i);

/* the HOME header and status bar with the back icon instead of the project icon and "HOME > <crumb>" */
void header_walk(home_model_t *h, const char *crumb, emit_fn emit, void *ectx);
void header_walk_icon_page(home_model_t *h, const char *crumb_text, emit_fn emit, void *ectx);   /* [modmatrix] HOME > XY */
void header_walk_icon_page2(home_model_t *h, const char *crumb1, const char *crumb2, emit_fn emit, void *ectx);   /* HOME > XY > MOD */
void header_walk_mixer_page2(home_model_t *h, const char *crumb1, const char *crumb2, emit_fn emit, void *ectx);   /* [masterpage] HOME > MIXER > MASTER */
void header_walk2(home_model_t *h, const char *crumb, const char *crumb2, emit_fn emit, void *ectx);   /* [tidy3] HOME > crumb > crumb2 */
/* status bar title "HOME > crumb1 [> crumb2]" (crumbs = title picture bases, the last one lit) */
void title_walk(const char *crumb1, const char *crumb2, emit_fn emit, void *ectx);

/* hit test on a skin layout drawn at ox,oy: copies the key of the front-most "bt_" part under x,y into key; 1 if hit */
int skin_hit(const char *layout_id, int ox, int oy, int x, int y, char *key, int keylen);
int skin_buttons(const char *layout_id, int ox, int oy, int box[][4], int max);   /* [bigknob] its bt_ boxes (walk items) */

/* keyboard (LS_L_130): the character of key bt_n (1..26) in a layer (caps: SHIFT held); "" for none / hidden */
const char *kbd_char(int layer, int caps, int n);
int kbd_key_hidden(int layer, int n);                            /* [ui] numbers layer: keys 24..26 not shown */
const char *kbd_layer_label(int layer);                          /* the layer key's label (the other layer) */
enum { KBD_NONE = 0, KBD_LEFT = 101, KBD_RIGHT, KBD_SPACE, KBD_DEL, KBD_LAYER };   /* [ui] 1..26 = character keys */
int kbd_key_code(const char *key);                               /* [ui] "130/bt_n_..." -> KBD_ code */
int kbd_key_at(const popup_t *p, int ox, int oy, int x, int y);  /* [ui] key under x,y (keyboard at ox,oy) */
int kbd_apply(popup_t *p, int key, int maxlen);
int kbd_shift(popup_t *p, const char *button, int down);         /* [ui] SHIFT edge -> caps; 1 = repaint the keys */                   /* [ui] edit text / caret / layer; 1 = changed */
void kbd_walk(popup_t *p, int ox, int oy, emit_fn emit, void *ectx);   /* [ui] the keyboard band alone */

extern int PJ_TEXT_SIZE, PJ_TEXT_XSCALE, PJ_TEXT_BASE, PJ_ROW_TEXT_X;   /* tuned against the stock screens */
#endif
