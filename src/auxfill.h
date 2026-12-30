/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [dsffix] Fill control of the non-blocking second playback streams (hw:ak4452audio,0 PHONES and hw:ak4452audio,1 the
 * analog filter send), run by the audio thread before each write (src/audio.c aux_write). Pure C, no ALSA:
 * tools/auxfill_test.c drives it with a period-granular device model.
 *
 * Why (unit log 2026-11-30, dsfprobe build, Live Set Meadow playing): the loop playback was lost with EPIPE (underrun)
 * again and again from the first second ("restart in place" 100 / 200 / 400 ms ... PARKED, one try per 30 s), so the
 * filter return was never live. MAIN had 0 xruns, so the audio thread was never a period late. What is special about
 * these streams: a 2-period buffer, written once per main period without blocking, and STARTED BY THEIR OWN FIRST
 * WRITE - so the device's period boundaries sit exactly on our write instants. Every period is then a race: a write
 * just before the device's period interrupt finds the buffer full (-EAGAIN: the period was dropped, one period of
 * margin left), the next write just after it is already late = underrun. Render load (later windows: render > 50 % of
 * the period in most blocks) moves the write instant by a fraction of a period, enough to lose the race. The old
 * build's 49 restarts at boot fit the same fault (its boot is not in the logs).
 * Now: a 4-period buffer, AF_TARGET periods queued after each write (one full period of jitter either way is harmless),
 * primed with silence after each (re)open / prepare, an underrun prepared + re-primed at once, a period skipped only
 * when it would not fit (the device clock slower than the main one). */
#ifndef AUXFILL_H
#define AUXFILL_H

#define AF_PERIODS 4         /* the stream's buffer, in periods */
#define AF_TARGET 3          /* periods queued right after a write */

/* fill = frames queued before this period's write, buf = the stream's buffer (frames), n = this period's frames,
 * fresh = the stream was just (re)opened / prepared (not started). Returns the frames of silence to write first (0 =
 * none), or -1 = skip this period (it would not fit). Primes ONLY a fresh stream: a running stream that underruns is
 * prepared (EPIPE) and primed then - never on the fill alone (the emulator's null PCM reports an empty buffer forever:
 * priming on the fill wrote 3 periods per period there). */
static inline int af_plan(long fill, long buf, int n, int fresh)
{
    long pre;
    if (fill < 0) fill = 0;
    if (fill + n > buf) return -1;
    if (!fresh) return 0;
    pre = (long)(AF_TARGET - 1) * n - fill;          /* prime: after this write AF_TARGET periods are queued */
    if (fill + pre + n > buf) pre = buf - fill - n;
    return pre > 0 ? (int)pre : 0;
}
#endif
