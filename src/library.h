/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [library] TRACK MENU > BROWSE = the LIBRARY (user 2026-12-22, mock-up "i love this"): five tabs over one list, groups, the pad that gets the
 * sound in the top right corner, the filters on the six knobs. Drawing only (library_draw.h, part of browse.c); juce/app/pages/LibraryPage.h. */
#ifndef LIBRARY_H
#define LIBRARY_H
#include "home.h"
#include "project.h"
#define LIB_ROWS 7
#define LIB_ROWS_KBD 4                /* above the keyboard */
#define LIB_Y0 170
#define LIB_ROW_H 31
#define LIB_GROUPS 13
#define LIB_WAVE 48
enum { LIB_SOUNDS, LIB_FAVORITES, LIB_RECENT, LIB_SEARCH, LIB_FOLDERS, LIB_TABS };
enum { LIBB_PREVIEW, LIBB_STAR, LIBB_GROUP, LIBB_ASSIGNED, LIBB_UNLOAD, LIBB_SETTING, LIBB_N };   /* the right column */
typedef struct { char name[112]; int folder, star, bpm_fits, key_fits, assigned; char bpm[8], key[8], where[12]; } lib_row_t;
typedef struct {
    home_model_t *home;
    int track; uint32_t track_color;
    int loaded;                       /* the corner lights up: a sound just went on this pad */
    int tab, group, n, cursor, top;
    lib_row_t rows[LIB_ROWS];         /* top .. */
    const char *bar;                  /* the line above the list (not SOUNDS); FOLDERS: the open folder */
    int up;                           /* FOLDERS: inside a folder, UP shown */
    const char *empty;                /* what an empty list says */
    int preview, star;                /* lamps */
    int teach; int teach_group; const char *teach_name; int teach_folder;   /* the SET GROUP window; its lit group (-1 none) */
    int wave_on; unsigned char wave[LIB_WAVE];   /* the cursor's sound, 0..255 */
    knob_view_t knob[6];
    const char *count;                /* right end of the dock's tab line */
    popup_t *kbd;                     /* SEARCH: the keyboard is up; the field's text is always kbd_text */
    popup_t *field;
} library_model_t;
void library_walk(library_model_t *m, emit_fn emit, void *ectx);
int library_visible(const library_model_t *m);
/* touch: each records sp16_hit; -1 none */
int library_tab_at(int x, int y);
int library_group_at(const library_model_t *m, int x, int y);
int library_row_at(const library_model_t *m, int x, int y);
int library_star_at(const library_model_t *m, int x, int y);   /* the row whose star is there */
int library_button_at(const library_model_t *m, int x, int y);
int library_teach_at(int x, int y);  /* 1 .. 12, 0 in the window elsewhere, -1 outside */
int library_field_at(const library_model_t *m, int x, int y);  /* SEARCH: 1 the field, 2 its button (DONE / KEYS), 3 clear */
int library_up_at(const library_model_t *m, int x, int y);
int library_knob_at(int x, int y);
extern const char *const LIB_GROUP_NAME[LIB_GROUPS];
#endif
