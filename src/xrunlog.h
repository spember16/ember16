/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [xrunlog] Timestamped, rate-limited trouble lines (pure C, header only: src/audio.c's watch thread and the VBAN sender
 * juce/app/Vban.h use it; tools/xrunlog_test.c tests it with injected times).
 *
 * Why: the 2026-12-21 dropout check had 227 xruns + 213 glitches counted in the "alive:" lines, but no line said WHEN
 * (logLine has no time) and the early part of the session had rotated away. Now each burst of trouble gets ONE compact
 * line with its start time, length, counts and the render load around it, and a session summary at quit / standby.
 *
 * Time: "2026-12-21 14:02:33Z mono 3712.4": UTC wall time (the app sets the clock from NTP / its saved time,
 * juce/app/NetTime.h; "estimated" until NTP answers) + CLOCK_MONOTONIC seconds (comparable across every stamped line
 * of the boot, also when the wall clock steps).
 *
 * Burst rule (xl_burst_feed, called ~10 times a second with the running totals): a burst opens on the first new
 * event and stays open while events keep coming; it is written when it has been quiet for `quiet` s, or has run
 * `maxlen` s, and never sooner than `gap` s after the previous line. Nothing is lost by the limit: a burst that may not
 * be written yet keeps counting into the same line. So continuous trouble = one line per `gap` s (~250 bytes). */
#ifndef SP16_XRUNLOG_H
#define SP16_XRUNLOG_H
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

static inline double xl_mono(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
/* "2026-12-21 14:02:33Z mono 3712.4" for monotonic time `mono` (the wall time is taken now and moved back by the
 * difference, so a stamp of a burst that started 5 s ago shows its start). wall < 0: read the clock. */
static inline int xl_stamp_at(char *buf, int len, double mono, double mono_now, double wall_now)
{
    struct tm g;
    time_t w;
    if (wall_now < 0) { struct timeval tv; gettimeofday(&tv, NULL); wall_now = (double)tv.tv_sec + (double)tv.tv_usec * 1e-6; }
    w = (time_t)(wall_now - (mono_now - mono));
    if (!gmtime_r(&w, &g)) memset(&g, 0, sizeof g);
    return snprintf(buf, (size_t)len, "%04d-%02d-%02d %02d:%02d:%02dZ mono %.1f", g.tm_year + 1900, g.tm_mon + 1, g.tm_mday,
                    g.tm_hour, g.tm_min, g.tm_sec, mono);
}
static inline int xl_stamp(char *buf, int len, double mono) { return xl_stamp_at(buf, len, mono, xl_mono(), -1.0); }

/* ---- a plain rate limit: at most one line per `gap` s; what was held back is counted for the next line */
typedef struct { double gap, last; long held; } xl_rate_t;
static inline void xl_rate_init(xl_rate_t *r, double gap) { r->gap = gap; r->last = -1e18; r->held = 0; }
/* 1 = write now (*held = lines held back since the last one), 0 = hold (counted) */
static inline int xl_rate_ok(xl_rate_t *r, double now, long *held)
{
    if (now - r->last < r->gap) { r->held++; return 0; }
    if (held) *held = r->held;
    r->held = 0;
    r->last = now;
    return 1;
}

/* ---- bursts of xruns / glitches */
#define XL_NCOUNT 3                   /* counters tracked together (audio: main xruns, capture xruns, capture glitches) */
typedef struct {
    double quiet, maxlen, gap;        /* rule (s) */
    int open;
    double t_start, t_new, t_emit;    /* burst start, last new event, last line written */
    long base[XL_NCOUNT];             /* totals when the burst opened */
    long last[XL_NCOUNT];             /* totals at the last feed */
    double worst_us, load_start, load_max;   /* worst block render, load (% of the period) at the start / max in the burst */
    int primed;
    long lines;                       /* bursts written */
} xl_burst_t;
/* what one written burst holds */
typedef struct {
    double t_start, len_s;
    long n[XL_NCOUNT], total[XL_NCOUNT];
    double worst_us, load_start, load_max;
} xl_burst_out_t;
static inline void xl_burst_init(xl_burst_t *b, double quiet, double maxlen, double gap)
{
    memset(b, 0, sizeof *b);
    b->quiet = quiet; b->maxlen = maxlen; b->gap = gap; b->t_emit = -1e18;
}
/* feed the running totals at time now with this moment's worst render (us) and load (%); 1 = a burst line is due
 * (filled into *o) */
static inline int xl_burst_feed(xl_burst_t *b, double now, const long *total, double worst_us, double load_pct, xl_burst_out_t *o)
{
    int i, fresh = 0;
    if (!b->primed) { for (i = 0; i < XL_NCOUNT; i++) b->last[i] = total[i]; b->primed = 1; return 0; }
    for (i = 0; i < XL_NCOUNT; i++) if (total[i] != b->last[i]) fresh = 1;
    if (fresh) {
        if (!b->open) {
            b->open = 1; b->t_start = now;
            for (i = 0; i < XL_NCOUNT; i++) b->base[i] = b->last[i];
            b->worst_us = 0; b->load_start = load_pct; b->load_max = 0;
        }
        b->t_new = now;
    }
    for (i = 0; i < XL_NCOUNT; i++) b->last[i] = total[i];
    if (!b->open) return 0;
    if (worst_us > b->worst_us) b->worst_us = worst_us;
    if (load_pct > b->load_max) b->load_max = load_pct;
    if (!(now - b->t_new >= b->quiet || now - b->t_start >= b->maxlen)) return 0;
    if (now - b->t_emit < b->gap) return 0;               /* rate limit: keeps counting into this burst */
    o->t_start = b->t_start; o->len_s = b->t_new - b->t_start;
    for (i = 0; i < XL_NCOUNT; i++) { o->n[i] = total[i] - b->base[i]; o->total[i] = total[i]; }
    o->worst_us = b->worst_us; o->load_start = b->load_start; o->load_max = b->load_max;
    b->open = 0; b->t_emit = now; b->lines++;
    return 1;
}
#endif
