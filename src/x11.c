/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* Display through the X server (the emulator's Xvfb and, like the stock app, the unit's X): one 800x480
 * override-redirect window; only the damaged box is sent. Touch arrives as pointer events. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sp16.h"

typedef struct _XDisplay Display;
typedef struct _Visual Visual;
typedef struct _XGC *GC;
typedef unsigned long XID, Window;
typedef struct {
    int width, height, xoffset, format;
    char *data;
    int byte_order, bitmap_unit, bitmap_bit_order, bitmap_pad, depth, bytes_per_line, bits_per_pixel;
    unsigned long red_mask, green_mask, blue_mask;
} XImageHead;                                                    /* the leading fields of XImage */
typedef struct {
    XID background_pixmap; unsigned long background_pixel; XID border_pixmap; unsigned long border_pixel;
    int bit_gravity, win_gravity, backing_store; unsigned long backing_planes, backing_pixel; int save_under;
    long event_mask, do_not_propagate_mask; int override_redirect; XID colormap, cursor;
} XSetWindowAttributes;
typedef struct {
    int type; unsigned long serial; int send_event; Display *display; Window window, root, subwindow;
    unsigned long time; int x, y, x_root, y_root; unsigned state, button; int same_screen;
} XButtonEvent;
typedef union { int type; XButtonEvent b; long pad[24]; } XEvent;

Display *XOpenDisplay(const char *);
int XDefaultScreen(Display *);
Window XRootWindow(Display *, int);
Visual *XDefaultVisual(Display *, int);
int XDefaultDepth(Display *, int);
GC XDefaultGC(Display *, int);
Window XCreateWindow(Display *, Window, int, int, unsigned, unsigned, unsigned, int, unsigned, Visual *, unsigned long,
                     XSetWindowAttributes *);
int XMapRaised(Display *, Window);
void *XCreateImage(Display *, Visual *, unsigned, int, int, char *, unsigned, unsigned, int, int);
int XPutImage(Display *, Window, GC, void *, int, int, int, int, unsigned, unsigned);
int XFlush(Display *);
int XPending(Display *);
int XNextEvent(Display *, XEvent *);
int XConnectionNumber(Display *);
int XCloseDisplay(Display *);

static Display *g_d;
static Window g_w;
static GC g_gc;
static XImageHead *g_img;
static void *g_buf;
static int g_bpp, g_down;

int display_open(void)
{
    XSetWindowAttributes a;
    int s, depth;
    Visual *v;
    g_d = XOpenDisplay(NULL);
    if (!g_d) { fprintf(stderr, "[sp16-mod] app: no X display\n"); return -1; }
    s = XDefaultScreen(g_d);
    v = XDefaultVisual(g_d, s);
    depth = XDefaultDepth(g_d, s);
    memset(&a, 0, sizeof a);
    a.override_redirect = 1;
    a.event_mask = (1L << 2) | (1L << 3) | (1L << 6) | (1L << 15);   /* button press/release, motion, expose */
    g_w = XCreateWindow(g_d, XRootWindow(g_d, s), 0, 0, SCREEN_W, SCREEN_H, 0, depth, 1, v,
                        (1UL << 1) | (1UL << 9) | (1UL << 11), &a);   /* CWBackPixel, CWOverrideRedirect, CWEventMask */
    g_gc = XDefaultGC(g_d, s);
    g_bpp = depth > 16 ? 4 : 2;
    g_buf = malloc((size_t)SCREEN_W * SCREEN_H * g_bpp);
    g_img = XCreateImage(g_d, v, (unsigned)depth, 2, 0, g_buf, SCREEN_W, SCREEN_H, g_bpp * 8, SCREEN_W * g_bpp);
    if (!g_img || !g_buf) return -1;
    XMapRaised(g_d, g_w);
    XFlush(g_d);
    fprintf(stderr, "[sp16-mod] app: display: depth %d, %d bits per pixel\n", depth, g_img->bits_per_pixel);
    return 0;
}

int display_fd(void) { return g_d ? XConnectionNumber(g_d) : -1; }

void display_present(canvas_t *c)
{
    rect_t r = c->dirty;
    int x, y;
    if (!g_d || r.x0 >= r.x1) return;
    for (y = r.y0; y < r.y1; y++) {
        const uint32_t *s = c->px + y * c->w;
        if (g_bpp == 4) memcpy((uint32_t *)g_buf + y * SCREEN_W + r.x0, s + r.x0, (size_t)(r.x1 - r.x0) * 4);
        else {
            uint16_t *d = (uint16_t *)g_buf + y * SCREEN_W;
            for (x = r.x0; x < r.x1; x++)
                d[x] = (uint16_t)((s[x] >> 8 & 0xf800) | (s[x] >> 5 & 0x07e0) | (s[x] >> 3 & 0x001f));
        }
    }
    XPutImage(g_d, g_w, g_gc, g_img, r.x0, r.y0, r.x0, r.y0, (unsigned)(r.x1 - r.x0), (unsigned)(r.y1 - r.y0));
    XFlush(g_d);
    c->dirty.x0 = c->dirty.x1 = 0;
}

int display_poll_touch(int *x, int *y, int *action)
{
    XEvent e;
    while (g_d && XPending(g_d)) {
        XNextEvent(g_d, &e);
        if (e.type == 4 || e.type == 5) {                           /* ButtonPress / ButtonRelease */
            g_down = e.type == 4;
            *x = e.b.x; *y = e.b.y; *action = g_down ? 1 : 2;
            return 1;
        }
        if (e.type == 6 && g_down) { *x = e.b.x; *y = e.b.y; *action = 0; return 1; }
        if (e.type == 12) { *action = -1; return 1; }               /* Expose: the caller repaints */
    }
    return 0;
}

void display_close(void)
{
    if (g_d) XCloseDisplay(g_d);
    g_d = NULL;
}
