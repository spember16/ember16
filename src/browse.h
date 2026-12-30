/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* TRACK MENU > BROWSE: stock's sample browser (layout LS_L_401: header L_113 with the track frame, left buttons
 * FILTER TYPE / PREVIEW / SETTING / ASSIGNED SAMPLE / UNLOAD, the FOLDER list as a tree with alternating light /
 * dark rows, folder / file icons and tree lines as in LS_L_400). Shared C walker. */
#ifndef BROWSE_H
#define BROWSE_H
#include "home.h"
#include "project.h"                    /* [ui] popup_t: the inline TEXT keyboard state */

#define BR_MAX 16                     /* [files] rows hold only the visible window (base = first row's index) */
#define BR_VISIBLE 11
#define BR_VISIBLE_TEXT 6             /* [ui] TEXT search (LS_L_403): six rows above the keyboard */
#define BR_Y0 143
#define BR_ROW_H 28

enum { BR_FOLDER, BR_FOLDER_OPEN, BR_FILE };
typedef struct {
    char name[96];
    int depth;                        /* 0 = Samples [INTERNAL] / [USB] */
    int kind;                         /* BR_FOLDER, BR_FOLDER_OPEN, BR_FILE */
    int last;                         /* last child of its parent (tree line ends here) */
    unsigned more;                    /* bit d: the ancestor at depth d has siblings below (vertical line) */
    int usb;                          /* [files] a file on the stick: stock's USB icon at the right (p3044_usb) */
} br_row_t;

typedef struct {
    home_model_t *home;
    int track;                        /* 0..15, shown in the header's track frame */
    uint32_t track_color;
    int n, cursor, top;
    int base;                         /* [files] index of rows[0] (= top when filled) */
    br_row_t rows[BR_MAX];
    int flat;                         /* [files] TEXT SEARCH results: no tree lines, file names at depth 0 */
    int sort_desc;                    /* [files] TEXT SEARCH: the title bar's sort button (p0409_sortdesc) */
    const char *list_title;           /* [files] "FOLDER" / the search text; NULL = "FOLDER" */
    int preview;                      /* PREVIEW on (indicator lit) */
    int assigned;                     /* row of the track's assigned sample, -1 none (drawn in text_023 2slc blue) */
    int filter;                       /* [files] 0 FOLDER, 1 TEXT SEARCH (FILTER TYPE picture) */
    popup_t *kbd;                     /* [ui] TEXT: stock's inline search (LS_L_403): field text / caret / layer, the
                                         keyboard under a 6-row list; NULL = the old full list */
} browse_model_t;

void browse_walk(browse_model_t *b, emit_fn emit, void *ectx);
void browse_scroll_to_cursor(browse_model_t *b);
int browse_visible(const browse_model_t *b);                    /* [ui] rows shown: 11, or 6 with the TEXT keyboard */
int browse_go_at(const browse_model_t *b, int x, int y);        /* [ui] TEXT: the GO button (records sp16_hit) */
int browse_row_at(const browse_model_t *b, int x, int y);       /* touch -> row, -1 if none */
/* left buttons: 0 FILTER TYPE, 1 PREVIEW, 2 SETTING, 3 ASSIGNED SAMPLE, 4 UNLOAD, -1 none */
int browse_button_at(int x, int y);
#endif
