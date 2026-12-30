/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* UTILITY page: stock's look (HOME header with the gear lit, "HOME > UTILITY", a list of sections and settings).
 * Workflow as stock: the big encoder moves the row cursor; pressing it on a setting edits the value in place
 * (cursor jumps to the value column, turning cycles the choices); pressing again sets it. */
#ifndef UTILITY_H
#define UTILITY_H
#include "home.h"

#define UTIL_MAX_ROWS 96                /* [fxapps] room for UTILITY > SYSTEM > APPS rows; [system] 64: the full stock list + ours; [lead] 96 (rows kept growing) */
#define UTIL_VISIBLE 11                 /* rows shown at once (143..451) */
#define UTIL_Y0 143
#define UTIL_ROW_H 28

typedef struct {
    const char *label;
    char value[40];
    int header;                         /* section title row (PROJECT SETTING, MACHINE SETTING, ...) */
    /* [uipolish] FILES (0 = UTILITY's look): */
    int dim;                            /* a note row (empty folder, disabled tool): plain row, dim text, not selectable */
    int check;                          /* multi-selected: a check mark at the right end of the label cell */
    const char *aux;                    /* dim text right-aligned in the value cell (item count, size, free space) */
    int wide;                           /* [protect] a text row across both cells (ABOUT's prose): label only, x 34 .. 764 */
} util_row_t;

typedef struct {
    home_model_t *home;                 /* header: BPM, status bar, transport */
    util_row_t rows[UTIL_MAX_ROWS];
    int n;
    int cursor;                         /* selected row (never a header) */
    int editing;                        /* value being changed in place */
    int top;                            /* first row shown */
    int visible;                        /* [uipolish] rows shown (0 = UTIL_VISIBLE): FILES keeps 9 for its dock */
    const char *title;                  /* [uipolish] list title text (NULL = "UTILITY", "" = none: the page draws its own) */
    int back;                           /* [utilmenu] the title bar goes back: a "<" before the title */
} utility_model_t;

/* [utilmenu] UTILITY's front page: up to 8 buttons, 2 columns (icon, name, one line of what is inside) */
#define UTIL_TILES 8
enum { UTIL_ICON_PROJECT, UTIL_ICON_PLAYING, UTIL_ICON_SYNC, UTIL_ICON_AUDIO, UTIL_ICON_NETWORK, UTIL_ICON_SCREEN,
       UTIL_ICON_SYSTEM, UTIL_ICON_RECENT };
typedef struct { int icon; const char *name; char line[80]; } util_tile_t;
typedef struct { home_model_t *home; util_tile_t tile[UTIL_TILES]; int n, cursor; } utility_front_t;
const image_t *utility_icon_picture(int k);
void utility_front_walk(utility_front_t *f, emit_fn emit, void *ectx);
void utility_front_rect(int i, int *x, int *y, int *w, int *h);
int utility_front_at(int n, int x, int y);                  /* touch -> button, -1 = none */
int utility_title_at(int x, int y);                         /* the list's title bar */

void utility_walk(utility_model_t *u, emit_fn emit, void *ectx);
void utility_scroll_to_cursor(utility_model_t *u);
int utility_row_at(const utility_model_t *u, int y);        /* touch y -> row index, -1 if none */
int utility_visible(const utility_model_t *u);
void utility_walk_crumb(const char *rest, emit_fn emit, void *ectx);   /* [uipolish] "HOME > UTILITY > rest" (apps) */              /* [uipolish] rows shown (u->visible or UTIL_VISIBLE) */
#define UTIL_TEXT_DIM 0xff5a6973u                           /* [uipolish] dim list text (counts, notes, disabled) */

/* [touch2] a small SETTING popup in stock's look (AMP ENVELOPE SETTING: box 110,192 580x97, title bar c(49,73,90),
 * close X p0396 at 656,192, rows of 28 px from y 229: label cell x 113 / value cell x 394, 281 wide, the UTILITY row
 * pictures and cursor). Measured on stock in the emulator (Attack Curve / Release Curve). */
#define UPOP_X 110
#define UPOP_Y 192
#define UPOP_ROW_Y 229
void utility_popup_walk(const char *title, const char *const *labels, const char *const *values, int n, int cursor,
                        int editing, emit_fn emit, void *ectx);
void utility_popup_walk_at(const char *title, const char *const *labels, const char *const *values, int n, int cursor,
                           int editing, int y0, int top, int vis, emit_fn emit, void *ectx);   /* [tidy2] */
int utility_popup_row_at(int n, int x, int y);              /* row 0..n-1, -1 = elsewhere in the popup, -2 = outside */
int utility_popup_close_at(int x, int y);                   /* the close X (records sp16_hit) */

extern int UTIL_TEXT_SIZE, UTIL_TEXT_XSCALE, UTIL_TEXT_BASE;  /* tuned against the stock screen */
const image_t *utility_check_image(void);        /* [restracks] the multi-select check mark, 14 x 12, white (tint it) */
#endif
