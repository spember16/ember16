/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [audiopass] Restart policy of the analog filter loop streams (hw:ak4452audio,1 playback = send, capture = return)
 * and PHONES, run by the audio watch thread (src/audio.c watch_aux). Pure C, no ALSA: tools/loopwatch_test.c drives it
 * with a fake clock.
 *
 * Why (unit logs 2026-11-29, session 2): the return capture was lost and reopened ~200 times back to back in the first
 * ~50 s ("capture lost (recovery failed): reopening with backoff" + "reopened" every ~250 ms), then held for 2 hours.
 *  - "recovery failed" was wrong for the loop: the audio thread never tried a recovery there (by design: no ALSA
 *    recovery on the FIFO thread); every error but EAGAIN marked the stream lost, the errno was not kept.
 *  - the backoff was not real: a reopen that worked reset it to 100 ms, so open -> lose -> open repeated at the watch
 *    thread's 100 ms tick for as long as the cause lasted.
 *  - the likely cause (UNVERIFIED, the errno was not logged): capture overruns. The return capture had a 2-period
 *    buffer and is started by the audio thread's own first read, so its period interrupts sit right at the read
 *    instants; two interrupts between two reads (the read just early, the next just late: wake-up jitter) fill the
 *    buffer = overrun. Once a start lands at a good phase it holds (both SSIs run on one audio PLL: no drift), which
 *    fits "a storm, then stable". The capture now gets a 4-period buffer (latency is set by the ring, which is drained
 *    every period, not by the ALSA buffer).
 * Policy now:
 *  - an xrun (EPIPE / ESTRPIPE) is restarted IN PLACE (snd_pcm_recover on the watch thread: prepare, no close); any
 *    other error closes and reopens the device;
 *  - a loss within LW_QUICK_S of the last (re)start is a "quick" loss: the wait before the next try doubles from
 *    100 ms (100, 200, 400 ... 5000 ms); LW_STABLE_S of clean running resets it (one log line);
 *  - after LW_PARK quick losses in a row the stream is PARKED: one try every LW_PARK_S = 30 s (the engine plays the dry path
 *    meanwhile, as for any loss); a try that then holds for LW_STABLE_S unparks it;
 *  - log: the first LW_LOGN losses of a burst with the errno, then only park / stable / a burst summary line. */
#ifndef LOOPWATCH_H
#define LOOPWATCH_H

#define LW_QUICK_S 10.0      /* a loss sooner than this after a (re)start counts as quick */
#define LW_STABLE_S 10.0     /* clean running that resets the backoff */
#define LW_FIRST_MS 100
#define LW_MAX_MS 5000
#define LW_PARK 10           /* quick losses in a row before parking */
#define LW_PARK_S 30.0       /* parked: one try per 30 s */
#define LW_LOGN 3            /* losses logged per burst (the rest summed into the stable / park line) */

typedef struct {
    int quick;               /* quick losses in a row (0 = stable) */
    int parked;
    int wait_ms;             /* wait chosen for the pending try */
    double up_at;            /* last time the stream (re)started (< 0: never) */
    double next;             /* pending try time (0 = none pending) */
    long losses, restarts, reopens, parks;   /* totals */
} lw_t;

static inline void lw_init(lw_t *w) { w->quick = 0; w->parked = 0; w->wait_ms = 0; w->up_at = -1.0; w->next = 0.0; w->losses = w->restarts = w->reopens = w->parks = 0; }
/* 1 = an xrun: restart in place (EPIPE -32, ESTRPIPE -86); 0 = close + reopen */
static inline int lw_in_place(long err) { return err == -32 || err == -86; }
/* the stream was lost at `now`: counts it, schedules the try. Returns 1 when this loss should be logged. */
static inline int lw_lost(lw_t *w, double now)
{
    const int was_parked = w->parked;
    w->losses++;
    if (w->up_at >= 0.0 && now - w->up_at < LW_QUICK_S) w->quick++;
    else if (!w->parked) w->quick = 1;
    if (!w->parked && w->quick >= LW_PARK) { w->parked = 1; w->parks++; }
    if (w->parked) { w->wait_ms = (int)(LW_PARK_S * 1000.0); }
    else { int k, ms = LW_FIRST_MS; for (k = 1; k < w->quick && ms < LW_MAX_MS; k++) ms *= 2; w->wait_ms = ms > LW_MAX_MS ? LW_MAX_MS : ms; }
    w->next = now + w->wait_ms / 1000.0;
    return w->quick <= LW_LOGN || (w->parked && !was_parked);
}
/* time for the pending try? */
static inline int lw_due(const lw_t *w, double now) { return w->next != 0.0 && now >= w->next; }
/* the try worked (in_place: restarted, else reopened) at `now` */
static inline void lw_up(lw_t *w, double now, int in_place) { w->next = 0.0; w->up_at = now; if (in_place) w->restarts++; else w->reopens++; }
/* the try failed (a reopen that did not open): wait longer, same rules as a quick loss but not counted as one */
static inline void lw_retry(lw_t *w, double now)
{
    if (w->parked) w->wait_ms = (int)(LW_PARK_S * 1000.0);
    else w->wait_ms = w->wait_ms * 2 > LW_MAX_MS ? LW_MAX_MS : (w->wait_ms < LW_FIRST_MS ? LW_FIRST_MS : w->wait_ms * 2);
    w->next = now + w->wait_ms / 1000.0;
}
/* called every watch tick while the stream runs: 1 (once) when it has run LW_STABLE_S after losses -> backoff reset,
 * unparked; *burst = the quick losses of the burst that just ended (for the log line) */
static inline int lw_stable(lw_t *w, double now, int *burst)
{
    if (w->next != 0.0 || w->quick == 0 || w->up_at < 0.0 || now - w->up_at < LW_STABLE_S) return 0;
    *burst = w->quick;
    w->quick = 0; w->parked = 0;
    return 1;
}
#endif
