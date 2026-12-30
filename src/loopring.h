/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [unitfix3] The analog filter loop's return path (hardware: hw:ak4452audio,1 capture = the filter's output), pure C so
 * tools/loopring_test.c drives it with a fake stream (short reads, stalls, overruns, clock drift).
 *
 * Why: run 1-4 kept the loop opt-in OFF because "linking the filter return once stopped the audio group" (freesp16
 * notes: a LINKED capture overrun stopped the whole group, main out included). Our streams are never linked and never
 * block; what was still fragile: a short read was zero-filled (a click every time the capture was a few frames late),
 * the capture was started at open (overrun before the first read), recovery ran on the FIFO thread, and nothing fell
 * back when the return stopped. Now:
 *  - the audio thread drains the capture to EAGAIN into this ring every period and takes one period out;
 *  - the ring primes to `target` frames + one period before it plays (latency ~2 periods = 2.9 ms), an underrun
 *    un-primes it (the engine crossfades to the dry signal meanwhile, no zeros reach the output), a fill above
 *    target + 4 periods (the capture clock running fast) drops the oldest frames down to target + one period;
 *  - health (lr_live): primed, no underrun in the last 64 periods, and the return has carried a non-zero sample since
 *    it (re)opened and not been exactly zero for 1 s while the send had signal (a missing board / the emulator's silent
 *    stream: exact digital zeros; a real ADC always has noise, so a closed LP cutoff is NOT taken for a dead loop).
 * Audio thread only (lr_*); counters read by the watch thread as plain loads (statistics). */
#ifndef LOOPRING_H
#define LOOPRING_H
#define LR_N 4096                                   /* frames, power of two */
typedef struct {
    float l[LR_N], r[LR_N];
    unsigned w, rd;                                 /* write / read counters (frames) */
    int primed, seen, zero_blocks, clean_blocks;
    long under, drop, starve, dead;                 /* underruns, dropped (drift) frames, not-primed periods, dead-return events */
} loopring_t;

static inline int lr_fill(const loopring_t *q) { return (int)(q->w - q->rd); }
static inline void lr_reset(loopring_t *q) { q->w = q->rd = 0; q->primed = 0; q->seen = 0; q->zero_blocks = 0; q->clean_blocks = 0; }

/* frames read from the capture */
static inline void lr_push(loopring_t *q, const float *l, const float *r, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        if (lr_fill(q) >= LR_N) { q->rd++; q->drop++; }            /* full: the oldest goes */
        q->l[q->w & (LR_N - 1)] = l[i]; q->r[q->w & (LR_N - 1)] = r[i];
        if (l[i] != 0.0f || r[i] != 0.0f) q->seen = 1;
        q->w++;
    }
}

/* one period out (n frames) into l / r. sendHot = this period's send carried signal. Returns 1 = the return is live
 * (l / r valid), 0 = not (l / r zeroed; the caller plays the dry signal). target = the extra frames kept queued. */
static inline int lr_pop(loopring_t *q, float *l, float *r, int n, int target, int sendHot)
{
    int i, f = lr_fill(q), zero = 1;
    if (q->primed && f > target + 5 * n) {                         /* capture ahead (drift / a burst): back to target + n */
        const int extra = f - (target + n);
        q->rd += (unsigned)extra; q->drop += extra; f = lr_fill(q);
    }
    if (!q->primed) {
        if (f >= target + n) q->primed = 1;
        else { for (i = 0; i < n; i++) l[i] = r[i] = 0.0f; q->starve++; q->clean_blocks = 0; return 0; }
    }
    if (f < n) {                                                   /* underrun: wait for target + n again */
        q->primed = 0; q->under++; q->clean_blocks = 0;
        for (i = 0; i < n; i++) l[i] = r[i] = 0.0f;
        return 0;
    }
    for (i = 0; i < n; i++) {
        const unsigned k = (q->rd + (unsigned)i) & (LR_N - 1);
        l[i] = q->l[k]; r[i] = q->r[k];
        if (l[i] != 0.0f || r[i] != 0.0f) zero = 0;
    }
    q->rd += (unsigned)n;
    {   /* [lowlat] the limits in time, not periods: 690 / 64 periods of 64 frames (periods below 64: more of them;
         * [buffer128] above 64: fewer - they were 2 s / 186 ms at 128) */
        const int zl = n > 0 ? 690 * 64 / n : 690, cl = n > 0 ? 64 * 64 / n : 64;
        if (zero && sendHot) { if (++q->zero_blocks == zl) q->dead++; } /* ~1 s of exact zeros under signal */
        else if (!zero) q->zero_blocks = 0;
        if (q->clean_blocks < 1 << 20) q->clean_blocks++;
        return q->seen && q->zero_blocks < zl && q->clean_blocks >= cl;
    }
}
#endif
