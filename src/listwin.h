/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [ui] the scroll window of every list (popups, BROWSE, PROJECT, UTILITY ...): one rule set, C and C++.
 * Stock (emulator 2026-11-28, LFO DESTINATION 145 rows / SELECT CH / BROWSE TEXT): a knob turn moves the cursor and the
 * window follows it by the least amount (cursor on the last row going down, on the first row going up); a list opens
 * with the current value shown one row above the bottom when the window has to move (tidy4 crawl, SELECT CH; UNVERIFIED
 * as a general rule: stock's LFO DESTINATION reopened on its previous window, w10ui_lfo4.png); the
 * scrollbar thumb is proportional (LFO DESTINATION: 38 px of a 392 px track for 14 of 145 rows) and moves with the
 * window top, end to end. Pure maths: tools/popup_test.c checks it. */
#ifndef LISTWIN_H
#define LISTWIN_H

/* the window top clamped to 0 .. n - vis */
static inline int listwin_clamp(int top, int n, int vis)
{
    const int max = n > vis ? n - vis : 0;
    return top < 0 ? 0 : top > max ? max : top;
}

/* the window top that keeps `cursor` visible, moving `top` as little as possible */
static inline int listwin_follow(int cursor, int top, int n, int vis)
{
    if (vis <= 0) return 0;
    if (cursor < top) top = cursor;
    if (cursor >= top + vis) top = cursor - vis + 1;
    return listwin_clamp(top, n, vis);
}

/* the window top a list opens with: top 0 when the cursor fits there, else the cursor one row above the bottom */
static inline int listwin_open(int cursor, int n, int vis)
{
    if (vis <= 0 || cursor < vis - 1) return 0;
    return listwin_follow(cursor, listwin_clamp(cursor - vis + 2, n, vis), n, vis);
}

/* cursor moved by d rows (clamped), window following; returns the new cursor and updates *top */
static inline int listwin_step(int cursor, int d, int *top, int n, int vis)
{
    int c = cursor + d;
    if (n <= 0) { *top = 0; return 0; }
    c = c < 0 ? 0 : c >= n ? n - 1 : c;
    *top = listwin_follow(c, *top, n, vis);
    return c;
}

/* scrollbar thumb on a track of `track` px for rows top .. top + vis - 1 of n: *y (offset in the track) and *h; 0 = no
 * bar (everything fits). min_h: the shortest thumb (0 = none). */
static inline int listwin_thumb(int n, int vis, int top, int track, int min_h, int *y, int *h)
{
    int th;
    if (n <= vis || vis <= 0 || track <= 0) { *y = 0; *h = 0; return 0; }
    th = track * vis / n;
    if (th < min_h) th = min_h;
    if (th > track) th = track;
    top = listwin_clamp(top, n, vis);
    *h = th;
    *y = (track - th) * top / (n - vis);
    return 1;
}
#endif
