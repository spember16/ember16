/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [pretest] Frame timing (see frametime.h). Histograms of 0.1 ms bins up to 51.2 ms (beyond: the last bin; max
 * is exact), up to 8 pages per window (more: folded into the 8th slot, named "other"). */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "frametime.h"

#define BINS 512
#define SLOTS 8
typedef struct { unsigned short h[BINS]; unsigned n; double sum, max; } hist_t;
typedef struct { int page; hist_t paint, present; } slot_t;

static slot_t g_slot[SLOTS];
static int g_nslot;
static const char *g_name[256];
static const char *g_backend = "cpu";
static double g_win0 = -1.0, g_p0, g_pe;
static int g_page = -1, g_pend_page = -1, g_pending;
static double g_last_paint_ms;
static volatile int g_painting;                 /* [unitfix] */

double ft_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

void ft_backend(const char *name) { g_backend = name ? name : "cpu"; }
void ft_page_name(int page, const char *name) { if (page >= 0 && page < 256) g_name[page] = name; }

static void add(hist_t *h, double ms)
{
    int b = (int)(ms * 10.0);
    if (b < 0) b = 0;
    if (b >= BINS) b = BINS - 1;
    if (h->h[b] < 65535) h->h[b]++;
    h->n++; h->sum += ms;
    if (ms > h->max) h->max = ms;
}

static slot_t *slot(int page)
{
    int i;
    for (i = 0; i < g_nslot; i++) if (g_slot[i].page == page) return &g_slot[i];
    if (g_nslot < SLOTS) { memset(&g_slot[g_nslot], 0, sizeof g_slot[0]); g_slot[g_nslot].page = page; return &g_slot[g_nslot++]; }
    g_slot[SLOTS - 1].page = -2;                                    /* "other" */
    return &g_slot[SLOTS - 1];
}

void ft_record(int page, double paint_ms, double present_ms)
{
    slot_t *s = slot(page);
    add(&s->paint, paint_ms);
    if (present_ms >= 0.0) add(&s->present, present_ms);
}

void ft_paint_begin(int page) { g_page = page; g_p0 = ft_now(); g_painting = 1; }
void ft_paint_end(void)
{
    const double t = ft_now();
    g_painting = 0;
    if (g_pending) ft_record(g_pend_page, g_last_paint_ms, -1.0); /* the previous paint was never presented */
    g_pend_page = g_page;
    g_last_paint_ms = (t - g_p0) * 1000.0;
    g_pe = t;
    g_pending = 1;
}
void ft_present_begin(void) { g_pe = ft_now(); }
int ft_present_pending(void) { return g_pending; }
void ft_present_end(void)
{
    if (!g_pending) return;
    ft_record(g_pend_page, g_last_paint_ms, (ft_now() - g_pe) * 1000.0);
    g_pending = 0;
}

static double pct(const hist_t *h, double q)
{
    unsigned want = (unsigned)(q * h->n + 0.999999), c = 0;
    int b;
    if (!h->n) return 0.0;
    if (want < 1) want = 1;
    for (b = 0; b < BINS; b++) { c += h->h[b]; if (c >= want) { double v = (b + 1) * 0.1; return v > h->max ? h->max : v; } }
    return h->max;
}

int ft_report(double now, char *buf, int len)
{
    int i, n;
    if (g_win0 < 0) { g_win0 = now; return 0; }
    if (now - g_win0 < 5.0) return 0;
    n = snprintf(buf, (size_t)len, "frame %s %.1fs:", g_backend, now - g_win0);
    if (!g_nslot) n += snprintf(buf + n, n < len ? (size_t)(len - n) : 0, " idle (no paints)");
    for (i = 0; i < g_nslot; i++) {
        const slot_t *s = &g_slot[i];
        const char *nm = s->page == -2 ? "other" : s->page >= 0 && s->page < 256 && g_name[s->page] ? g_name[s->page] : "?";
        char pg[16];
        if (nm[0] == '?') { snprintf(pg, sizeof pg, "page %d", s->page); nm = pg; }
        n += snprintf(buf + n, n < len ? (size_t)(len - n) : 0, "%s %s n %u paint %.2f/%.2f/%.2f", i ? ";" : "", nm, s->paint.n,
                      s->paint.n ? s->paint.sum / s->paint.n : 0.0, pct(&s->paint, 0.95), s->paint.max);
        if (s->present.n) n += snprintf(buf + n, n < len ? (size_t)(len - n) : 0, " present %.2f/%.2f/%.2f", s->present.sum / s->present.n, pct(&s->present, 0.95), s->present.max);
        else n += snprintf(buf + n, n < len ? (size_t)(len - n) : 0, " present n/a");
    }
    if (g_nslot) n += snprintf(buf + n, n < len ? (size_t)(len - n) : 0, " ms (avg/p95/max)");
    g_nslot = 0;
    g_win0 = now;
    return 1;
}

/* [unitfix] what the UI does right now (read by the audio thread on an xrun; plain ints, a torn read is harmless) */
int ft_busy_tag(void) { return (g_page & 0xff) | (g_painting ? 0x100 : 0) | (g_pending ? 0x200 : 0); }
