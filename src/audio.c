/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* Audio out: hw:ak4458audio,0, 16 interleaved S16_LE channels at 44.1 kHz, 64-frame periods, 2 periods
 * (what the stock app asks for); MAIN L/R are slots 12 and 14. Slice 1 plays a test tone.
 * [mixout] + PHONES: hw:ak4452audio,0 playback, 2 ch (stock asks FLOAT_LE first like JUCE 3's ALSA device, which then
 * tries S32 / S24 / S16: the unit's codec takes S24_LE per the freesp16 hardware notes), not linked, non-blocking.
 * + the analog filter loop (opt-in, hardware only): hw:ak4452audio,1 playback (into the filter) and capture (its
 * return), 2 ch each, never linked to the main stream (a linked capture overrun stopped the group on a unit: freesp16
 */
/* [audiopass] glibc declares RUSAGE_THREAD only with _GNU_SOURCE (build_app.sh compiles with -std=gnu99, which does not
 * set it): before this, the per-block fault / context-switch counters fell back to RUSAGE_SELF below = the WHOLE
 * process (UI, GPU, workers), not the audio thread */
#define _GNU_SOURCE
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>                                     /* [rawpcm] (+ the aprof ioctl count) */
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include "sp16.h"
#include "threads.h"                                        /* [pretest] thread roles */
#include "frametime.h"                                      /* [unitfix] the UI's busy tag on an xrun */
#include "loopring.h"                                       /* [unitfix3] the filter return ring + watchdog */
#include "loopwatch.h"                                      /* [audiopass] loop / PHONES restart policy */
#include "dacconv.h"                                        /* [optaudio] float <-> DAC words, block peaks */
#include "auxfill.h"                                        /* [dsffix] PHONES / loop send fill control */
#include "abtap.h"                                          // [abcapture] A/B capture tap (off without the flag file)
#include "plat/plat_audio.h"                                 /* [plat] the PCM device names (and the open / close order) */
#include "auxstill.h"                                      /* [silent] a stream that stands still is reopened */
#if SP16_PLAT_MAINLINE
#include "kmsg_log.h"                                       /* [silent] Linux's own messages in the log */
#endif
#include "xrunlog.h"                                        /* [xrunlog] timestamped trouble bursts + the session summary */
#ifdef SP16_APROF
/* [aprof] profiling builds only: the audio thread's ALSA calls, counted (see the aprof block below) */
enum { APC_WRITEI, APC_WRITEI_ERR, APC_AVAIL, APC_READI, APC_READI_ERR, APC_RUSAGE, APC_N };
static __thread long t_apc[APC_N];
#define APC(k) (t_apc[k]++)
#else
#define APC(k) ((void)0)
#endif

typedef struct _snd_pcm snd_pcm_t;
typedef struct _snd_pcm_hw_params snd_pcm_hw_params_t;
int snd_pcm_open(snd_pcm_t **pcm, const char *name, int stream, int mode);
int snd_pcm_close(snd_pcm_t *pcm);
int snd_pcm_hw_params_malloc(snd_pcm_hw_params_t **p);
void snd_pcm_hw_params_free(snd_pcm_hw_params_t *p);
int snd_pcm_hw_params_any(snd_pcm_t *pcm, snd_pcm_hw_params_t *p);
int snd_pcm_hw_params_set_access(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, int access);
int snd_pcm_hw_params_set_format(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, int fmt);
int snd_pcm_hw_params_set_channels(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, unsigned ch);
int snd_pcm_hw_params_set_rate_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, unsigned *rate, int *dir);
int snd_pcm_hw_params_set_period_size_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, unsigned long *frames, int *dir);
int snd_pcm_hw_params_set_buffer_size_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, unsigned long *frames);
int snd_pcm_hw_params(snd_pcm_t *pcm, snd_pcm_hw_params_t *p);
int snd_pcm_prepare(snd_pcm_t *pcm);
long snd_pcm_avail_update(snd_pcm_t *pcm);                  /* [dsffix] */
long snd_pcm_writei(snd_pcm_t *pcm, const void *buf, unsigned long frames);
int snd_pcm_recover(snd_pcm_t *pcm, int err, int silent);
long snd_pcm_readi(snd_pcm_t *pcm, void *buf, unsigned long frames);
int snd_pcm_start(snd_pcm_t *pcm);
const char *snd_strerror(int err);

/* ---------------------------------------------------------------- [rawpcm] the per-block transfers without alsa-lib
 * On ARM the kernel does not let a process mmap a PCM's status / control records (sound/core/pcm_native.c: only
 * coherent x86 / PPC / Alpha), so alsa-lib keeps its own copy of hw_ptr / appl_ptr and refreshes it with a SYNC_PTR
 * ioctl: after every writei / readi (1.0.24.1 on stock: transfer + SYNC_PTR = 2 ioctls) and, on 6.12's alsa-lib
 * 1.2.11, also BEFORE each one (its state check: 3 ioctls a transfer). Nothing here reads that copy, so for a plain hw
 * PCM (snd_pcm_type HW, one poll fd) the audio thread now makes the kernel calls itself: a transfer = ONE ioctl
 * (SNDRV_PCM_IOCTL_WRITEI / READI_FRAMES, the same call alsa-lib makes, same results and errors).
 * The PHONES / loop-send fill control (src/auxfill.h) still reads the fill before each write, as before: one SYNC_PTR,
 * but READ-ONLY (flags APPL | AVAIL_MIN: the kernel reports appl_ptr / avail_min instead of taking alsa-lib's stale copy -
 * alsa-lib's own avail_update sends ITS appl_ptr to the kernel, which after our writes would move the stream back) and,
 * like 1.0.24.1's avail_update, no HWSYNC (hw_ptr as of the last period interrupt), with its XRUN rule (running and
 * avail >= stop_threshold: XRUN ioctl, -EPIPE). The struct comes from each sysroot's <sound/asound.h> (the 6.12 hf
 * build's 64-bit time_t layout differs). Because alsa-lib's copy goes stale, a raw stream never goes back to alsa-lib
 * calls that send it (avail_update, prepare, recover): prepare / recover are raw too (PREPARE; EPIPE -> PREPARE,
 * ESTRPIPE -> RESUME else PREPARE, EINTR -> ok: snd_pcm_recover's rules); alsa-lib only opens, sets up and closes.
 * SP16_ALSALIB=1 in the environment = every stream through alsa-lib as before (A/B, a fallback). Any other PCM type
 * (a plugin: the emulator's null device) stays on alsa-lib by itself. */
#include <errno.h>
#include <stdlib.h>
typedef struct { int fd; unsigned long bnd, stop; } rawpcm_t;   /* fd -1 = alsa-lib */
#ifdef __linux__                                            /* (Mac tests: a fake alsa-lib, always that path) */
#include <poll.h>
#include <sound/asound.h>
typedef struct _snd_pcm_sw_params snd_pcm_sw_params_t;
int snd_pcm_type(snd_pcm_t *pcm);
int snd_pcm_poll_descriptors_count(snd_pcm_t *pcm);
int snd_pcm_poll_descriptors(snd_pcm_t *pcm, struct pollfd *pfds, unsigned int space);
int snd_pcm_sw_params_malloc(snd_pcm_sw_params_t **p);
void snd_pcm_sw_params_free(snd_pcm_sw_params_t *p);
int snd_pcm_sw_params_current(snd_pcm_t *pcm, snd_pcm_sw_params_t *p);
int snd_pcm_sw_params_get_boundary(const snd_pcm_sw_params_t *p, unsigned long *val);
int snd_pcm_sw_params_get_stop_threshold(const snd_pcm_sw_params_t *p, unsigned long *val);
static int g_raw_off = -1;
/* after the stream's hw_params + prepare: its fd for the raw calls, or -1 (alsa-lib) */
static void raw_attach(rawpcm_t *r, snd_pcm_t *pcm, const char *name)
{
    struct pollfd pf;
    snd_pcm_sw_params_t *sw = NULL;
    unsigned long b = 0, st = 0;
    r->fd = -1;
    if (g_raw_off < 0) { const char *e = getenv("SP16_ALSALIB"); g_raw_off = e && *e == '1'; if (g_raw_off) fprintf(stderr, "[sp16-mod] app: audio: SP16_ALSALIB=1: every stream through alsa-lib\n"); }
    if (g_raw_off || !pcm) return;
    if (snd_pcm_type(pcm) != 0 || snd_pcm_poll_descriptors_count(pcm) != 1 || snd_pcm_poll_descriptors(pcm, &pf, 1) != 1) {
        fprintf(stderr, "[sp16-mod] app: audio: %s: not a plain hw PCM, transfers through alsa-lib\n", name);
        return;
    }
    if (snd_pcm_sw_params_malloc(&sw) < 0) return;
    if (snd_pcm_sw_params_current(pcm, sw) < 0 || snd_pcm_sw_params_get_boundary(sw, &b) < 0 || snd_pcm_sw_params_get_stop_threshold(sw, &st) < 0) b = 0;
    snd_pcm_sw_params_free(sw);
    if (!b) { fprintf(stderr, "[sp16-mod] app: audio: %s: no sw params, transfers through alsa-lib\n", name); return; }
    r->bnd = b; r->stop = st; r->fd = pf.fd;
}
static long raw_xfer(int fd, int rd, void *buf, unsigned long n)
{
    struct snd_xferi x;
    x.result = 0; x.buf = buf; x.frames = n;
    if (ioctl(fd, rd ? SNDRV_PCM_IOCTL_READI_FRAMES : SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) < 0) return -errno;
    return (long)x.result;
}
#else
static void raw_attach(rawpcm_t *r, snd_pcm_t *pcm, const char *name) { (void)pcm; (void)name; r->fd = -1; }
static long raw_xfer(int fd, int rd, void *buf, unsigned long n) { (void)fd; (void)rd; (void)buf; (void)n; return -ENOSYS; }
#endif
static long pcm_write(snd_pcm_t *pcm, const rawpcm_t *r, const void *buf, unsigned long n)
{
    return r->fd >= 0 ? raw_xfer(r->fd, 0, (void *)buf, n) : snd_pcm_writei(pcm, buf, n);
}
static long pcm_read(snd_pcm_t *pcm, const rawpcm_t *r, void *buf, unsigned long n)
{
    return r->fd >= 0 ? raw_xfer(r->fd, 1, buf, n) : snd_pcm_readi(pcm, buf, n);
}
/* playback: frames free (alsa-lib's snd_pcm_avail_update), buf = the buffer in frames */
static long pcm_avail(snd_pcm_t *pcm, const rawpcm_t *r, long buf)
{
#ifdef __linux__
    struct snd_pcm_sync_ptr sp;
    long av;
#endif
    if (r->fd < 0) return snd_pcm_avail_update(pcm);
#ifdef __linux__
    memset(&sp, 0, sizeof sp);
    sp.flags = SNDRV_PCM_SYNC_PTR_APPL | SNDRV_PCM_SYNC_PTR_AVAIL_MIN;   /* read-only: nothing of ours goes in */
    if (ioctl(r->fd, SNDRV_PCM_IOCTL_SYNC_PTR, &sp) < 0) return -errno;
    av = (long)(sp.s.status.hw_ptr + (unsigned long)buf - sp.c.control.appl_ptr);
    if (av < 0) av += (long)r->bnd;
    else if ((unsigned long)av >= r->bnd) av -= (long)r->bnd;
    if (sp.s.status.state == SNDRV_PCM_STATE_XRUN) return -EPIPE;
    if (sp.s.status.state == SNDRV_PCM_STATE_RUNNING && (unsigned long)av >= r->stop) {
        if (ioctl(r->fd, SNDRV_PCM_IOCTL_XRUN) < 0) return -errno;
        return -EPIPE;
    }
    return av;
#else
    (void)buf; return -ENOSYS;
#endif
}
static int pcm_prepare(snd_pcm_t *pcm, const rawpcm_t *r)
{
    if (r->fd < 0) return snd_pcm_prepare(pcm);
#ifdef __linux__
    return ioctl(r->fd, SNDRV_PCM_IOCTL_PREPARE) < 0 ? -errno : 0;
#else
    return -ENOSYS;
#endif
}
static int pcm_recover(snd_pcm_t *pcm, const rawpcm_t *r, int err)
{
    if (r->fd < 0) return snd_pcm_recover(pcm, err, 1);
#ifdef __linux__
    if (err == -EINTR) return 0;
    if (err == -EPIPE) return pcm_prepare(pcm, r);
    if (err == -ESTRPIPE) return ioctl(r->fd, SNDRV_PCM_IOCTL_RESUME) == 0 ? 0 : pcm_prepare(pcm, r);
#endif
    return err;
}

#define CH 16
#define PERIOD 64                         /* the engine's render block (64 frames; [lowlat] the period when smaller) */
#define MAXP 256                          /* [unitfix] largest ALSA period (audioPeriod setting) */
#define RATE 44100
/* [unitfix] ALSA period / periods (settings XML audioPeriod 64 / 128 / 256, audioPeriods 2 / 3 / 4; default 64 x 2 as
 * stock). A period of 128 / 256 = 2 / 4 engine renders of 64 per write.
 * [lowlat] 2026-12-18: also 32 and 48 (UTILITY AUDIO BUFFER): the engine then renders ONE block of the period's size per
 * write (32 = 0.73 ms a block), and LINE IN's capture period follows (SUB_BLOCK). 64 and up: unchanged, bit for bit. */
static int g_period = PERIOD, g_nper = 2;
#define SUB_BLOCK() (g_period < PERIOD ? g_period : PERIOD)   /* [lowlat] the engine's render block */
void audio_set_period(int period, int periods)
{
    g_period = period == 32 || period == 48 || period == 128 || period == 256 ? period : PERIOD;
    g_nper = periods >= 2 && periods <= 4 ? periods : 2;
}
int audio_period(void) { return g_period; }
int audio_periods(void) { return g_nper; }

static snd_pcm_t *g_pcm;
static rawpcm_t g_pcm_raw = { -1, 0, 0 };                    /* [rawpcm] the main out */
static pthread_t g_thr;
static volatile int g_run, g_on;
static volatile float g_freq = 440.0f, g_level = 0.1f;
static volatile long g_xruns, g_blocks;

static audio_render_fn g_render;
static void *g_render_ctx;
/* [mixout] second outputs */
static audio_aux_fn g_aux;
static void *g_aux_ctx;
static int g_loop_wanted;
/* [pretest] + lost / want / reopens (kept by aux_open): a stream whose recovery failed is marked lost by the audio
 * thread (which then never touches it); the audio watch thread closes and reopens it with backoff, then sets ok. */
typedef struct { snd_pcm_t *pcm; int fmt; int ok; int lost, want, capture, backoff_ms; long reopens; double next; const char *name; int fresh;
                 long err; int inplace; lw_t lw;
                 long buf; int prime; volatile long xr, skips, primes; rawpcm_t raw; int chk; long still; } aux_pcm_t;   /* [silent] still: src/auxstill.h */   /* [lowlat] chk: blocks until the next fill read */   /* [rawpcm] raw */   /* [dsffix] buf: the buffer (frames) as set; playback:
                 * underruns recovered in place on the audio thread, periods skipped (no room), silence primes; prime: prime before the next write */   /* [audiopass] err: the error that lost it (audio thread, before ok = 0); lw: restart policy */   /* [unitfix3] fresh: (re)opened, the audio thread primes / resets */   /* fmt: ALSA format id actually set */
static aux_pcm_t g_ph, g_lp_out, g_lp_in;
static volatile long g_aux_err;
/*
 * SHIFT+BACK quit. shutdown() unhooks with audio_set_aux(NULL, NULL): the ctx went NULL first while the audio thread still
 * held the old fn (loaded once per block) and re-read the ctx for every 64-frame sub-block -> fn(NULL, ...). Same window in
 * audio_set_outs / audio_set_renderer. Rule now: unhooking (fn NULL) clears only fn and keeps the old ctx (its owner waits
 * for the block in flight before freeing it); hooking stores ctx before fn; the loop snapshots ctx once per block.
 * The stock build has the same race (same shutdown order) but keeps its bytes for now: QUITFIX is mainline-only until
 * the stock change is approved (set it to 1 for both to fix stock too). */
#if SP16_PLAT_MAINLINE
#define QUITFIX 1
#define QUITFIX_CTX(snap, glob) (snap)
#else
#define QUITFIX 0
#define QUITFIX_CTX(snap, glob) (glob)
#endif
void audio_set_aux(audio_aux_fn fn, void *ctx)
{
#if QUITFIX
    if (fn) __atomic_store_n(&g_aux_ctx, ctx, __ATOMIC_RELEASE);
#else
    g_aux_ctx = ctx;
#endif
    __atomic_store_n(&g_aux, fn, __ATOMIC_RELEASE);
}
static audio_outs_fn g_outs;                                /* [testerfix] OUT 3-8 */
static volatile long g_outs_blocks;                         /* [testerfix] blocks that wrote slots 0-11 (alive line) */
static volatile float g_outs_pk[3];                         /* [testerfix] peak per pair OUT 3-4 / 5-6 / 7-8 */
static void *g_outs_ctx;
void audio_set_outs(audio_outs_fn fn, void *ctx)          /* [quitfix] as audio_set_aux */
{
#if QUITFIX
    if (fn) __atomic_store_n(&g_outs_ctx, ctx, __ATOMIC_RELEASE);
#else
    g_outs_ctx = ctx;
#endif
    __atomic_store_n(&g_outs, fn, __ATOMIC_RELEASE);
}
void audio_enable_loop(int on) { g_loop_wanted = on; }
int audio_phones_ok(void) { return __atomic_load_n(&g_ph.ok, __ATOMIC_ACQUIRE); }
int audio_loop_ok(void) { return __atomic_load_n(&g_lp_out.ok, __ATOMIC_ACQUIRE) && __atomic_load_n(&g_lp_in.ok, __ATOMIC_ACQUIRE); }
/* [unitfix3] return ring + watchdog state (audio thread writes; the watch thread reads for its log lines) */
static loopring_t g_lr;
static volatile int g_loop_live;
static volatile long g_loop_falls;                  /* live -> dry transitions */
static volatile float g_loop_send_pk, g_loop_ret_pk; /* peaks since the watch thread's last line */
int audio_loop_live(void) { return __atomic_load_n(&g_loop_live, __ATOMIC_ACQUIRE); }
static volatile float g_over_pk;                    /* [unitfix3] OVER lamp peak (audio thread raises, UI takes) */
/* [dsfprobe] the analog filter diagnostic (UI line every 10 s): peaks of MAIN (after DRIVE), PHONES, the loop send and
 * the loop return since the last take. Audio thread raises, UI takes (plain floats: statistics). */
static volatile float g_dsf_pk[4];
void audio_dsf_peaks(float out[4]) { int i; for (i = 0; i < 4; i++) { out[i] = g_dsf_pk[i]; g_dsf_pk[i] = 0.0f; } }
float audio_over_peak(void) { const float p = g_over_pk; g_over_pk = 0.0f; return p; }
void audio_loop_stats(int *fill, long *under, long *drop, long *dead, long *falls, float *send_pk, float *ret_pk)
{
    *fill = lr_fill(&g_lr); *under = g_lr.under; *drop = g_lr.drop; *dead = g_lr.dead; *falls = g_loop_falls;
    *send_pk = g_loop_send_pk; *ret_pk = g_loop_ret_pk; g_loop_send_pk = g_loop_ret_pk = 0.0f;
}
long audio_aux_errors(void) { return g_aux_err; }

/* open a 2-channel stream at the main rate / period, the first format the device takes (FLOAT_LE, S32_LE, S24_LE,
 * S16_LE: JUCE's order); non-blocking (mode 1 = SND_PCM_NONBLOCK). 0 = ok. */
static int aux_open(aux_pcm_t *a, const char *name, int capture)
{
    static const int fmts[4] = { 14, 10, 6, 2 };   /* FLOAT_LE, S32_LE, S24_LE, S16_LE */
    snd_pcm_hw_params_t *p;
    unsigned rate = RATE;
    unsigned long period = (unsigned long)g_period, buffer = (unsigned long)(g_nper * g_period);   /* [unitfix] as the main out */
    int dir = 0, e, i;
    /* [audiopass] the return capture: 4 periods. It is drained every period (the ring sets the latency), so a bigger
     * buffer adds no delay, only room: with 2 periods two capture interrupts between two reads (read wake-up jitter
     * around a period boundary that sits at the read instants) overran it (src/loopwatch.h) */
    if (capture) buffer = (unsigned long)(4 * g_period);
    else if (buffer < (unsigned long)(AF_PERIODS * g_period)) buffer = (unsigned long)(AF_PERIODS * g_period);   /* [dsffix] playback:
                                                             * src/auxfill.h (2 periods: an underrun storm on the unit) */
    a->pcm = NULL; a->fmt = 0; __atomic_store_n(&a->ok, 0, __ATOMIC_RELEASE);   /* [pretest] lost / want / reopens kept */
    a->raw.fd = -1;                                         /* [rawpcm] */
    a->name = name; a->capture = capture;
    if ((e = snd_pcm_open(&a->pcm, name, capture ? 1 : 0, 1)) < 0) { fprintf(stderr, "[sp16-mod] app: audio: %s open: %s\n", name, snd_strerror(e)); a->pcm = NULL; return -1; }
    for (i = PLAT_AUDIO_AUX_FMT_FIRST; i < 4; i++) {     /* [ember16-612] 6.12: from S24_LE (stock: from FLOAT_LE) */
        snd_pcm_hw_params_malloc(&p);
        snd_pcm_hw_params_any(a->pcm, p);
        snd_pcm_hw_params_set_access(a->pcm, p, 3);
        if (snd_pcm_hw_params_set_format(a->pcm, p, fmts[i]) < 0) { snd_pcm_hw_params_free(p); continue; }
        snd_pcm_hw_params_set_channels(a->pcm, p, 2);
        snd_pcm_hw_params_set_rate_near(a->pcm, p, &rate, &dir);
        snd_pcm_hw_params_set_period_size_near(a->pcm, p, &period, &dir);
        snd_pcm_hw_params_set_buffer_size_near(a->pcm, p, &buffer);
        e = snd_pcm_hw_params(a->pcm, p);
        snd_pcm_hw_params_free(p);
        if (e >= 0) { a->fmt = fmts[i]; a->buf = (long)buffer; break; }   /* [dsffix] buf */
        period = (unsigned long)g_period; rate = RATE; dir = 0;   /* [lowlat] the next format asks the same again */
        buffer = capture ? (unsigned long)(4 * g_period) : (unsigned long)(g_nper * g_period) < (unsigned long)(AF_PERIODS * g_period) ? (unsigned long)(AF_PERIODS * g_period) : (unsigned long)(g_nper * g_period);
    }
    if (i == 4) { fprintf(stderr, "[sp16-mod] app: audio: %s: no format\n", name); snd_pcm_close(a->pcm); a->pcm = NULL; return -1; }
    snd_pcm_prepare(a->pcm);
    raw_attach(&a->raw, a->pcm, name);                      /* [rawpcm] */
    /* [unitfix3] a capture is NOT started here: started at open it overran before the audio thread's first read; the
     * first non-blocking readi on the audio thread starts it (ALSA starts a prepared capture on read) */
    a->fresh = 1;
    a->prime = 1;                                           /* [dsffix] */
    a->still = 0;                                           /* [silent] */
    a->want = 1;                                            /* [pretest] opened once: worth reopening if it is lost */
    __atomic_store_n(&a->ok, 1, __ATOMIC_RELEASE);
    fprintf(stderr, "[sp16-mod] app: audio: %s %s fmt %d rate %u period %lu buffer %lu%s\n", name, capture ? "capture" : "playback", a->fmt, rate, period, buffer,
            a->raw.fd >= 0 ? ", raw transfers" : "");   /* [audiopass] + buffer */   /* [rawpcm] */
    abtap_config(abtap_id(name, capture), a->fmt, 2, 3, rate, name);   // [abcapture]
    return 0;
}
/* interleave + convert 2 float channels into the stream's format, write without blocking; errors counted, recovered.
 * [dsffix] fill control first (src/auxfill.h): silence primes a fresh / recovered stream to AF_TARGET periods, a period
 * that would not fit is skipped (never a short write), an underrun (EPIPE) is recovered in place HERE (one prepare
 * ioctl, as PHONES always did with snd_pcm_recover) and re-primed on the next period - before, the loop send was
 * handed to the watch thread with backoff 100 ms .. 30 s (PARKED), so the filter return was never live on the unit */
static void aux_fail(aux_pcm_t *a, long w)
{
    g_aux_err++;
    if (a != &g_lp_out && pcm_recover(a->pcm, &a->raw, (int)w) >= 0) return;   /* PHONES: as before ([rawpcm]) */
    a->err = w; a->lost = 1; __atomic_store_n(&a->ok, 0, __ATOMIC_RELEASE);   /* [pretest] the watch thread reopens it */
}

/* [silent] it does not move although the main out does: the watch thread closes and reopens it (PHONES too: recover
 * would find nothing wrong) */
static void aux_dead(aux_pcm_t *a)
{
    g_aux_err++;
    a->err = -5; a->lost = 1; __atomic_store_n(&a->ok, 0, __ATOMIC_RELEASE);
}

#define AUX_CHK 15                                          /* [lowlat] blocks between two fill reads (small periods) */
static void aux_write(aux_pcm_t *a, const float *l, const float *r, int n, float sign)
{
    static union { float f[MAXP * 2]; int32_t i[MAXP * 2]; int16_t s[MAXP * 2]; } b;
    static const int32_t z[AF_TARGET * MAXP * 2];            /* [dsffix] silence (all formats: zero bits) */
    const void *out = &b;
    int i, pre;
    long w, av;
    if (!__atomic_load_n(&a->ok, __ATOMIC_ACQUIRE)) return;
    /* [lowlat] the fill read (a SYNC_PTR ioctl) only every AUX_CHK blocks of a small period, after a prime and after
     * anything odd (short write, EAGAIN, error): the streams run on the main out's clock, so a steady stream's fill does
     * not move between two writes. 64 and up: every block, as before. */
    if (n < PERIOD && !a->prime && a->chk > 0) { a->chk--; pre = 0; goto write; }
    av = pcm_avail(a->pcm, &a->raw, a->buf);                /* [rawpcm] */
    APC(APC_AVAIL);                                         /* [aprof] */
    if (av == -32) { a->xr++; if (pcm_prepare(a->pcm, &a->raw) < 0) { aux_fail(a, av); return; } av = a->buf; a->prime = 1; }   /* [dsffix] */
    else if (av < 0) { aux_fail(a, av); return; }
    pre = af_plan(a->buf - av, a->buf, n, a->prime);
    if (aux_still(&a->still, pre >= 0, n)) { aux_dead(a); return; }   /* [silent] */
    if (pre < 0) { a->skips++; a->chk = 0; return; }
    a->prime = 0;
    a->chk = AUX_CHK;
    if (pre > 0) {
        a->primes++;
        if ((w = pcm_write(a->pcm, &a->raw, z, (unsigned long)pre)) < 0 && w != -11) { APC(APC_WRITEI_ERR); aux_fail(a, w); return; }
        if (w >= 0) APC(APC_WRITEI); else APC(APC_WRITEI_ERR);   /* [aprof] */
    }
write:
    if (pair_still(l, r, n)) out = z;                       /* [optaudio] silence: zero bits in every format */
    else if (a->fmt == 10 || a->fmt == 6) dac_pair(b.i, l, r, n, sign, a->fmt == 6);
    else for (i = 0; i < n; i++) {
        float x = l[i] < -1.f ? -1.f : l[i] > 1.f ? 1.f : l[i], y = r[i] < -1.f ? -1.f : r[i] > 1.f ? 1.f : r[i];
        x *= sign; y *= sign;
        if (a->fmt == 14) { b.f[2 * i] = x; b.f[2 * i + 1] = y; }
        else { b.s[2 * i] = (int16_t)(x * 32767.0f); b.s[2 * i + 1] = (int16_t)(y * 32767.0f); }
    }
    w = pcm_write(a->pcm, &a->raw, out, (unsigned long)n);  /* [rawpcm] */
    if (w >= 0) APC(APC_WRITEI); else APC(APC_WRITEI_ERR);   /* [aprof] */
#ifdef SP16_TEST_AUDIO_FAULT
    if (a == &g_ph && g_blocks == SP16_TEST_AUDIO_FAULT + 1000) w = -77;   /* [pretest] test build: PHONES lost once */
#endif
    abtap_feed(abtap_id(a->name, a->capture), out, w);       // [abcapture] the bytes written (w <= 0: ignored)
    if (w >= 0 && w < n) { a->skips++; a->chk = 0; return; }   /* [lowlat] short (only without the fill read): read it next */
    if (w == -11) { a->skips++; a->chk = 0; return; }       /* -EAGAIN: full, drop this period */
    if (w == -32) { a->xr++; if (pcm_prepare(a->pcm, &a->raw) < 0) aux_fail(a, w); else a->prime = 1; return; }   /* [dsffix] re-primed next period */
    if (w < 0) aux_fail(a, w);                              /* [unitfix3] loop: the watch thread reopens it */
}
/* [unitfix3] the loop's playback (always written, silence while the route is off: the stream stays running and
 * primed, so engaging the filter is instant). [dsffix] primed by aux_write (src/auxfill.h) */
static void loop_write(const float *l, const float *r, int n)
{
    if (!__atomic_load_n(&g_lp_out.ok, __ATOMIC_ACQUIRE)) return;
    g_lp_out.fresh = 0;                                     /* [dsffix] the prime is aux_write's fill control now */
    aux_write(&g_lp_out, l, r, n, 1.0f);
}
/* [unitfix3] drain the return capture to EAGAIN into the ring (at most 8 reads), then one period out of the ring.
 * Returns 1 = live (retL / retR valid). An error marks the stream lost (the watch thread reopens it). */
static int loop_read(float *l, float *r, int n, int sendHot)
{
    static union { float f[MAXP * 2]; int32_t i[MAXP * 2]; int16_t s[MAXP * 2]; } b;
    static float tl[MAXP], tr[MAXP];
    aux_pcm_t *a = &g_lp_in;
    int k, i, live;
    float pk = 0.0f;
    if (!__atomic_load_n(&a->ok, __ATOMIC_ACQUIRE)) { lr_reset(&g_lr); memset(l, 0, sizeof(float) * (size_t)n); memset(r, 0, sizeof(float) * (size_t)n); return 0; }
    if (a->fresh) { a->fresh = 0; a->still = 0; lr_reset(&g_lr); }
    for (k = 0; k < 8; k++) {
        long got = pcm_read(a->pcm, &a->raw, &b, (unsigned long)MAXP);   /* [rawpcm] */
        if (got >= 0) APC(APC_READI); else APC(APC_READI_ERR);   /* [aprof] */
        if (got == -11) { if (k == 0 && aux_still(&a->still, 0, n)) aux_dead(a); break; }   /* [silent] */
        if (got < 0) { g_aux_err++; a->err = got; a->lost = 1; __atomic_store_n(&a->ok, 0, __ATOMIC_RELEASE); break; }
        a->still = 0;                                       /* [silent] */
        abtap_feed(ABT_RETURN, &b, got);                    // [abcapture] the filter return as read
        if (a->fmt == 6) adc_s24(tl, tr, b.i, (int)got);    /* [optaudio] */
        else for (i = 0; i < got; i++) {
            if (a->fmt == 14) { tl[i] = b.f[2 * i]; tr[i] = b.f[2 * i + 1]; }
            else if (a->fmt == 10) { tl[i] = b.i[2 * i] / 2147483648.0f; tr[i] = b.i[2 * i + 1] / 2147483648.0f; }
            else { tl[i] = b.s[2 * i] / 32768.0f; tr[i] = b.s[2 * i + 1] / 32768.0f; }
        }
        lr_push(&g_lr, tl, tr, (int)got);
        if (got < MAXP) break;
    }
    live = lr_pop(&g_lr, l, r, n, n, sendHot);
    pk = pair_peak(l, r, n, pk);
    if (pk > g_loop_ret_pk) g_loop_ret_pk = pk;
    if (pk > g_dsf_pk[3]) g_dsf_pk[3] = pk;              /* [dsfprobe] */
    return live;
}
void audio_set_tone(int on, float freq, float level) { g_on = on; g_freq = freq; g_level = level; }
void audio_set_renderer(audio_render_fn fn, void *ctx)  /* [quitfix] as audio_set_aux */
{
#if QUITFIX
    if (fn) __atomic_store_n(&g_render_ctx, ctx, __ATOMIC_RELEASE);
#else
    g_render_ctx = ctx;
#endif
    __atomic_store_n(&g_render, fn, __ATOMIC_RELEASE);
}
long audio_xruns(void) { return g_xruns; }
long audio_blocks(void) { return g_blocks; }

/* ---------------------------------------------------------------- [pretest] device recovery
 * Before: a failed snd_pcm_recover on the main out ended the audio loop for good (audio silent until a restart).
 * Now the audio thread closes the device and reopens it (same format / period / buffer) with backoff (100 ms
 * doubling to 2 s), primes it with two silent periods and carries on; it sleeps between tries (never spins: it is
 * SCHED_FIFO and the unit runs with RT throttling off). The audio watch thread logs it; the alive line counts it.
 * PHONES and the analog filter loop (non-blocking, written from the audio thread) are reopened by the watch thread,
 * never on the audio thread; a stream that never opened at start (the emulator's) is not retried. Capture: its own
 * thread reopens it the same way. Test builds: EXTRA_DEFS=-DSP16_TEST_AUDIO_FAULT=<block> fakes one unrecoverable
 * error on the main out at that block, on PHONES 1000 blocks later and on the capture at the same time. */
static volatile int g_opened;                 /* audio_open succeeded (g_pcm may be NULL during a reopen) */
static volatile int g_main_down;              /* 1 while the main out is being reopened */
static volatile long g_main_lost, g_main_reopens, g_main_tries, g_main_err;
static pthread_t g_watch;
static volatile int g_watch_run;
static long g_cap_reopens;                    /* (capture) */

static void sleep_ms(int ms) { struct timespec t; t.tv_sec = ms / 1000; t.tv_nsec = (long)(ms % 1000) * 1000000L; nanosleep(&t, NULL); }
static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

/* open + configure the main out (16 ch S16, 64 x 2); 0 = ok. quiet: no log (the audio thread) */
static int main_configure(int quiet, unsigned *rate_out, unsigned long *period_out, unsigned long *buffer_out)
{
    snd_pcm_hw_params_t *p;
    unsigned rate = RATE;
    unsigned long period = (unsigned long)g_period, buffer = (unsigned long)(g_nper * g_period);   /* [unitfix] setting */
    int dir = 0, e;
    snd_pcm_t *pcm = NULL;
    if ((e = snd_pcm_open(&pcm, PLAT_PCM_MAIN, 0, 0)) < 0) { if (!quiet) fprintf(stderr, "[sp16-mod] app: pcm open: %s\n", snd_strerror(e)); g_main_err = e; return -1; }
    snd_pcm_hw_params_malloc(&p);
    snd_pcm_hw_params_any(pcm, p);
    snd_pcm_hw_params_set_access(pcm, p, 3);              /* RW_INTERLEAVED */
    snd_pcm_hw_params_set_format(pcm, p, 2);              /* S16_LE */
    snd_pcm_hw_params_set_channels(pcm, p, CH);
    snd_pcm_hw_params_set_rate_near(pcm, p, &rate, &dir);
    snd_pcm_hw_params_set_period_size_near(pcm, p, &period, &dir);
    snd_pcm_hw_params_set_buffer_size_near(pcm, p, &buffer);
    e = snd_pcm_hw_params(pcm, p);
    snd_pcm_hw_params_free(p);
    if (e < 0) { if (!quiet) fprintf(stderr, "[sp16-mod] app: hw_params: %s\n", snd_strerror(e)); g_main_err = e; snd_pcm_close(pcm); return -1; }
    if (period != (unsigned long)g_period || buffer != (unsigned long)(g_nper * g_period)) {
        /* [lowlat] the driver rounded the period / buffer (set_*_near): run at what it granted when the loop can (a
         * period of 32 / 48 / 64 / 128 / 256 and a whole number of them), else say so. Before any other stream opens. */
        const int gp = (int)period, gn = period ? (int)(buffer / period) : 0;
        fprintf(stderr, "[sp16-mod] app: audio: asked period %d x %d, the driver granted %lu / buffer %lu%s\n", g_period, g_nper, period, buffer,
                (gp == 32 || gp == 48 || gp == 64 || gp == 128 || gp == 256) && gn >= 2 && gn <= 4 && buffer % period == 0 ? ": running at that" : ": KEPT the asked period (writes may block)");
        if ((gp == 32 || gp == 48 || gp == 64 || gp == 128 || gp == 256) && gn >= 2 && gn <= 4 && buffer % period == 0) { g_period = gp; g_nper = gn; }
    }
    snd_pcm_prepare(pcm);
    raw_attach(&g_pcm_raw, pcm, PLAT_PCM_MAIN);             /* [rawpcm] */
    g_pcm = pcm;
    if (rate_out) *rate_out = rate;
    if (period_out) *period_out = period;
    if (buffer_out) *buffer_out = buffer;
    return 0;
}

/* audio thread: the main out is gone (recover failed). Close, reopen with backoff, prime. Returns when it runs again
 * or the app stops. */
static void main_reopen(long err)
{
    static int16_t zero[MAXP * CH];
    int wait = 100;
    g_main_err = err;
    g_main_lost++;
    g_main_tries = 0;
    __atomic_store_n(&g_main_down, 1, __ATOMIC_RELEASE);
    if (g_pcm) snd_pcm_close(g_pcm);
    g_pcm = NULL; g_pcm_raw.fd = -1;                        /* [rawpcm] */
    while (g_run) {
        int slept;
        for (slept = 0; slept < wait && g_run; slept += 10) sleep_ms(10);
        if (!g_run) break;
        g_main_tries++;
        if (main_configure(1, NULL, NULL, NULL) == 0) {
            int k;
            for (k = 0; k < g_nper; k++) pcm_write(g_pcm, &g_pcm_raw, zero, (unsigned long)g_period);   /* re-prime: the buffer full of silence */
            g_main_reopens++;
            break;
        }
        wait = wait * 2 > 2000 ? 2000 : wait * 2;
    }
    __atomic_store_n(&g_main_down, 0, __ATOMIC_RELEASE);
}

long audio_reopens(int which)                 /* 0 main, 1 phones, 2 filter loop (out + in), 3 capture */
{
    return which == 0 ? g_main_reopens : which == 1 ? g_ph.reopens : which == 2 ? g_lp_out.reopens + g_lp_in.reopens : g_cap_reopens;
}
long audio_main_lost(void) { return g_main_lost; }

/* the watch thread: logs main-out losses / reopens, reopens lost PHONES / filter-loop streams with backoff.
 * [audiopass] policy in src/loopwatch.h: loop xruns (EPIPE / ESTRPIPE) restart in place (snd_pcm_recover here, no
 * close), other errors close + reopen; quick losses back off 100 ms .. 5 s, park after LW_PARK in a row; the errno is
 * logged; a burst is logged in full for its first LW_LOGN losses, then summed in the stable / park line. */
static void watch_aux(aux_pcm_t *a, double now)
{
    const char *dir = a->capture ? "capture" : "playback";
    if (!a->want) return;
    if (__atomic_load_n(&a->ok, __ATOMIC_ACQUIRE)) {
        int burst;
        if (lw_stable(&a->lw, now, &burst))
            fprintf(stderr, "[sp16-mod] app: audio: %s %s stable again (%.0f s clean) after %d quick loss(es): backoff reset; totals losses %ld, restarts in place %ld, reopens %ld\n",
                    a->name, dir, LW_STABLE_S, burst, a->lw.losses, a->lw.restarts, a->lw.reopens);
        return;
    }
    if (!a->lost) return;
    if (a->lw.next == 0.0) {                               /* just lost: the audio thread no longer touches it */
        const int log = lw_lost(&a->lw, now);
        a->inplace = a != &g_ph && a->pcm && lw_in_place(a->err);   /* PHONES: the audio thread's recover already failed */
        if (!a->inplace) { if (a->pcm) snd_pcm_close(a->pcm); a->pcm = NULL; a->raw.fd = -1; }
        if (log) fprintf(stderr, "[sp16-mod] app: audio: %s %s lost (%s): %s in %d ms%s\n", a->name, dir, snd_strerror((int)a->err),
                         a->inplace ? "xrun, restart in place" : "close + reopen", a->lw.wait_ms,
                         a->lw.parked ? " - PARKED after quick losses in a row: one try per 30 s, the engine plays the dry path meanwhile"
                                      : a->lw.quick > 1 ? " (quick loss in a row, backoff doubling)" : "");
        return;
    }
    if (!lw_due(&a->lw, now)) return;
    if (a->inplace) {
        if (pcm_recover(a->pcm, &a->raw, (int)a->err) >= 0) {   /* [rawpcm] */
            a->reopens++;
            a->lost = 0; a->fresh = 1; a->prime = 1;        /* the audio thread primes (playback) / starts on read (capture) */
            lw_up(&a->lw, now, 1);
            __atomic_store_n(&a->ok, 1, __ATOMIC_RELEASE);
            if (a->lw.quick <= LW_LOGN || a->lw.parked) fprintf(stderr, "[sp16-mod] app: audio: %s %s restarted in place (restarts %ld)\n", a->name, dir, a->lw.restarts);
            return;
        }
        snd_pcm_close(a->pcm); a->pcm = NULL; a->raw.fd = -1; a->inplace = 0;   /* recover refused: reopen now */
    }
    a->lost = 0;                                            /* [audiopass] before aux_open publishes ok = 1: a loss
                                                             * right after it must not be overwritten */
    if (aux_open(a, a->name, a->capture) == 0) {
        a->reopens++;
        lw_up(&a->lw, now, 0);
        if (a->lw.quick <= LW_LOGN || a->lw.parked) fprintf(stderr, "[sp16-mod] app: audio: %s reopened (reopens %ld)\n", a->name, a->lw.reopens);
        return;
    }
    a->lost = 1;
    lw_retry(&a->lw, now);
}

/* ---------------------------------------------------------------- [unitfix] per-block profile + xrun reports
 * The unit (2026-11-27) had xrun bursts (0 -> 579 -> 902 in a minute) while the engine's average load was 5-18 %; every
 * alive window with new xruns had a render peak > 400 % (one block took ~6-12 ms), every window without had < 80 %. So
 * each block records (audio thread, lock-free, a few syscalls): the render time (all engine renders of the period),
 * the time blocked in writei (= waiting for room), the thread's CPU time, minor / major page faults and voluntary /
 * involuntary context switches (getrusage RUSAGE_THREAD), the engine's stage split (audio_stage) and, with the
 * audioProfile setting, the costliest track's voice / FX time. A write error (xrun) copies the last 16 records and the
 * UI's busy tag (frametime: page, painting, present pending) into an event ring; the audio watch thread prints them
 * (at most 8 per 10 s, the rest counted). wall >> cpu in a slow block = preempted / blocked / faulting; wall ~ cpu =
 * real compute. */
#ifndef RUSAGE_THREAD
#ifdef __linux__
#error "RUSAGE_THREAD missing on Linux: the per-block counters would count the whole process ([audiopass])"
#endif
#define RUSAGE_THREAD RUSAGE_SELF                /* Mac tests */
#endif
typedef struct {
    uint32_t blk;                                /* block number (writes) */
    uint16_t render_us, write_us, cpu_us;        /* render (all sub-blocks), blocked in writei, thread CPU of the period */
    uint16_t stage_us[AUDIO_STAGES];
    uint8_t minflt, majflt, nvcsw, nivcsw, playing, worst_track, worst_fx_track, steals;   /* [multicore] steals (was pad) */
    uint16_t worst_voice_us, worst_fx_us;
    uint16_t help_us;                            /* [multicore] the busiest helper's render time in this period */
    uint8_t help_flt;                            /* [multicore] page faults on the helpers in this period */
} blkrec_t;
#define NREC 16
#define NEV 8
typedef struct { uint32_t xrun_no; long err; int ui_tag; blkrec_t rec[NREC]; } xrun_ev_t;
static blkrec_t g_rec[NREC];
static unsigned g_rec_n;                         /* records written (audio thread) */
static xrun_ev_t g_ev[NEV];
static unsigned g_ev_w, g_ev_r;                  /* event ring: audio thread writes, watch thread reads */
static blkrec_t *g_cur;                          /* the record being filled (audio thread) */
static double g_stage_t;
static int g_profile_tracks;
static volatile long g_hist[4], g_hist_n;        /* while playing: render > 50 / 100 / 200 % of the period, blocks */
                                                 /* [lowlat] g_hist[3]: writes that did not wait (< 5 % of the period:
                                                  * the block came late, the margin was used up - the near miss) */
static volatile double g_rsum;                   /* [lowlat] render us summed over playing blocks (the window's average) */
static volatile long g_slow_flt, g_nan, g_ev_dropped, g_peak_us;
/* [xrunlog] audio thread writes, watch thread reads: running totals (no reset race) for the load around a burst, the
 * worst render since the watch thread's last look, and the session's worst block (after a 5 s warm-up: the first
 * blocks fault their pages in) overall and while playing. No clock read or syscall of its own ([blockclock]). */
static volatile double g_xl_rsum;
static volatile long g_xl_n, g_xl_peak_us, g_sess_worst_us, g_sess_worst_play_us, g_xl_bursts;
static volatile int g_playing_now;
void audio_set_profile(int on) { g_profile_tracks = on ? 1 : 0; }
int audio_profile_tracks(void) { return g_profile_tracks; }
void audio_set_playing(int on) { g_playing_now = on; }
void audio_count_nan(int n) { g_nan += n; }
static uint16_t us16(double s) { double u = s * 1e6; return (uint16_t)(u < 0 ? 0 : u > 65535 ? 65535 : u); }
#ifdef SP16_TEST_FAULTS
/* [audiopass] test build (EXTRA_DEFS=-DSP16_TEST_FAULTS=1): the audio thread's minor + major faults split by engine stage
 * (getrusage RUSAGE_THREAD at each audio_stage mark: 4 more syscalls a block) and the rest (after the last mark: the
 * render's tail + the main write; the PHONES / loop writes after it and the loop read at the top fall into the next
 * block's prep); summed over playing blocks, shown in the 10 s audio line */
static long g_fl_last, g_fl_stage[AUDIO_STAGES + 1], g_fl_blk;
static long thread_faults(void) { struct rusage r; getrusage(RUSAGE_THREAD, &r); return r.ru_minflt + r.ru_majflt; }
#endif
/* [cpu612] Linux 6.12 (mainline) only: lighter per-block diagnostics. Every syscall costs more there (the clock is
 * not in the vDSO with the i.MX6 GPT clocksource, so each clock read is a real syscall: ~1.7 us of thread CPU against
 * ~1.1 us on stock 3.0.101), and the block record took 10 per block (8 clock reads, the thread CPU clock, getrusage).
 * Now, on 6.12: the engine's four stage marks (and the sub-block start read) only with the audioProfile setting (they
 * only feed the XRUN report's "slowest render" split), and the block's CPU time comes from the getrusage taken anyway
 * (exact on 6.12: utime + stime = the scheduler's runtime; it was jiffy-grained on 3.0, hence thread_cpu there).
 * Unit 2026-12-18, a heavy song playing, aprof A/B in one boot: 5-6 clock syscalls less per block, audio thread
 * 771-772 us per block against 777-779 (about -0.45 % of a core). The stock build is unchanged (g_lean 0 folds away). */
/* [blockclock] 2026-12-18: the lean stage marks on stock too (5 clock reads a block there: the engine's four marks + the
 * sub-block start); the XRUN report's stage split now needs audioProfile on both. The CPU time stays thread_cpu on stock
 * (3.0's rusage times are jiffy-grained), getrusage on 6.12 (CPU_FROM_RUSAGE). */
#ifdef SP16_APROF
static volatile int g_lean = 1;                  /* [aprof] builds: /tmp/sp16-aprof-full = the old full record (A/B in one boot) */
#else
#define g_lean 1
#endif
#if SP16_PLAT_MAINLINE
#define CPU_FROM_RUSAGE g_lean
#else
#define CPU_FROM_RUSAGE 0
#endif
/* [blockclock] ONE clock read per block, shared: the audio loop's block start (the previous block's end, t_a; a sub-block
 * after the first: one read before its render) is the start the engine's CPU meter, the multi-core pool's steal deadline
 * and overrun watch, and Ableton Link's host time use (Engine::render -> audio_block_t0). Before: each read its own
 * (~22 clock reads a block on stock with 3 cores, each a system call: no vDSO clock on 3.0, GPT on 6.12). Only the audio
 * thread gets it (any other caller of Engine::render: -1 = read your own). */
static __thread int t_is_audio;
static double g_blk_t0;
double audio_block_t0(void) { return t_is_audio ? g_blk_t0 : -1.0; }
/* [buffer128] a period above 64 frames is rendered as 64-frame pieces back to back: piece k starts at once after piece
 * k - 1, but its sound comes k x 64 frames later. lead = the time the piece stands for minus the time it really started
 * (0 for the first piece, so nothing changes at 64 and below): MIDI out, the MIDI clock lock, Ableton Link and the voice
 * deadline add it. left = frames of the period still to render after a piece of n (0 = the last one): the CPU meter
 * measures whole periods. Audio thread only; any other caller: 0. */
static int g_sub_at;                             /* this piece's first frame in the period (audio thread) */
static double g_per_t0;                          /* the period's start */
double audio_block_lead(void) { return t_is_audio && g_sub_at > 0 ? g_per_t0 + (double)g_sub_at / RATE - g_blk_t0 : 0.0; }
int audio_period_left(int n) { return t_is_audio && g_sub_at + n < g_period ? g_period - g_sub_at - n : 0; }
static inline double tv_s(const struct timeval *t) { return (double)t->tv_sec + (double)t->tv_usec * 1e-6; }
#ifdef SP16_APROF
#include <stdlib.h>
/* [aprof] PROFILING BUILDS ONLY (EXTRA_DEFS=-DSP16_APROF=1, both platforms; the default builds have none of this) and
 * then only with SP16_APROF=1 in the environment: the audio thread's CPU time (CLOCK_THREAD_CPUTIME_ID: user + kernel,
 * blocked time excluded) split into the stages of one block, summed over playing / idle blocks separately and printed
 * every 10 s by the audio watch thread ("aprof:" line). Each mark is one clock_gettime; its own cost (measured at the
 * start, "mark") falls into the following stage. The engine's own stages (audio_stage 0..3) are marked here too. */
enum { AP_LOOPRD, AP_PREP, AP_SEQ, AP_MIX, AP_POST, AP_RTAIL, AP_AUX, AP_OUTS, AP_CONV, AP_WRITE, AP_BOOK, AP_PHONES, AP_LOOPWR, AP_PEAKS, AP_N };
static const char *const kApName[AP_N] = { "loopread", "prep", "seq", "mix", "post", "rtail", "aux", "outs", "conv", "mainwrite", "book", "phones", "loopwrite", "peaks" };
static int g_ap_on;                              /* SP16_APROF=1 */
static double g_ap_last, g_ap_blk[AP_N];         /* audio thread */
static volatile double g_ap_sum[2][AP_N];        /* [idle, playing] summed us */
static volatile long g_ap_n[2];
static double g_ap_mark_us;
static inline double ap_cpu(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static inline void ap_mark(int s) { if (g_ap_on) { const double c = ap_cpu(); g_ap_blk[s] += c - g_ap_last; g_ap_last = c; } }
/* [aprof] syscall counts of the audio thread: every clock_gettime of the program (ours, JUCE, Link, the engine) goes
 * through this wrapper (a per-thread counter, then libc's own; under 64-bit time_t the header maps the name to
 * __clock_gettime64, so this defines that); the ALSA calls are counted where audio.c makes them (alsa-lib on ARM: no
 * status mmap, so writei / readi = the transfer ioctl + SYNC_PTR, avail_update = SYNC_PTR, a failed transfer = 1). */
#include <dlfcn.h>
static __thread long t_ap_clk;
/* [aprof] where the audio thread's clock reads come from: the caller's return address, counted (32 sites; the watch
 * thread prints the busiest per block with the address of ap_print, to resolve them against the build's .sym) */
static __thread int t_ap_audio;
#define AP_SITES 32
static void *g_ap_site[AP_SITES];
static volatile long g_ap_site_n[AP_SITES];
static void ap_site(void *ra)
{
    int i;
    for (i = 0; i < AP_SITES; i++) {
        if (g_ap_site[i] == ra) { g_ap_site_n[i]++; return; }
        if (!g_ap_site[i]) { g_ap_site[i] = ra; g_ap_site_n[i] = 1; return; }
    }
}
int clock_gettime(clockid_t c, struct timespec *t)
{
    typedef int (*fn_t)(clockid_t, struct timespec *);
    static fn_t f;
    if (!f) {
#ifdef __USE_TIME_BITS64
        f = (fn_t)dlsym(RTLD_NEXT, "__clock_gettime64");
#else
        f = (fn_t)dlsym(RTLD_NEXT, "clock_gettime");
#endif
    }
    t_ap_clk++;
    if (t_ap_audio) ap_site(__builtin_return_address(0));
    return f(c, t);
}
/* [aprof] REAL ioctl counts (the formula above is only an estimate): alsa-lib's ioctls and ours, per audio-thread block,
 * split into SYNC_PTR ('A' 0x23) and the rest; futex system calls (syscall(SYS_futex / futex_time64)) the same way.
 * Under 64-bit time_t the header maps ioctl to __ioctl_time64 (what the hf libasound imports), so this defines that. */
#include <stdarg.h>
#include <sys/syscall.h>
static __thread long t_ap_ioc, t_ap_sync, t_ap_futex;
int ioctl(int fd, unsigned long req, ...)
{
    typedef int (*fn_t)(int, unsigned long, void *);
    static fn_t f;
    va_list ap;
    void *arg;
    va_start(ap, req); arg = va_arg(ap, void *); va_end(ap);
    if (!f) {
#ifdef __USE_TIME_BITS64
        f = (fn_t)dlsym(RTLD_NEXT, "__ioctl_time64");
#else
        f = (fn_t)dlsym(RTLD_NEXT, "ioctl");
#endif
    }
    t_ap_ioc++;
    if (((req >> 8) & 0xff) == 'A' && (req & 0xff) == 0x23) t_ap_sync++;
    return f(fd, req, arg);
}
long syscall(long nr, ...)
{
    typedef long (*fn_t)(long, ...);
    static fn_t f;
    va_list ap;
    long a[6];
    int i;
    va_start(ap, nr); for (i = 0; i < 6; i++) a[i] = va_arg(ap, long); va_end(ap);
    if (!f) f = (fn_t)dlsym(RTLD_NEXT, "syscall");
#ifdef SYS_futex_time64
    if (nr == SYS_futex_time64) t_ap_futex++;
#endif
#ifdef SYS_futex
    if (nr == SYS_futex) t_ap_futex++;
#endif
    return f(nr, a[0], a[1], a[2], a[3], a[4], a[5]);
}
static volatile double g_ap_cnt[2][APC_N + 1];   /* [idle, playing]: the APC counters + clock reads, summed */
static volatile double g_ap_ioc[2][3];           /* [idle, playing]: ioctls, of them SYNC_PTR, futex calls (summed) */
static void ap_init(void)
{
    const char *e = getenv("SP16_APROF");
    int i; double a, b;
    g_ap_on = e && *e == '1';
    if (!g_ap_on) return;
    a = ap_cpu(); for (i = 0; i < 2000; i++) (void)ap_cpu(); b = ap_cpu();
    g_ap_mark_us = (b - a) * 1e6 / 2001.0;
    g_ap_last = ap_cpu();
    fprintf(stderr, "[sp16-mod] app: aprof: on, %d stages, one mark %.3f us (CLOCK_THREAD_CPUTIME_ID)\n", AP_N, g_ap_mark_us);
}
static void ap_block_end(int playing)
{
    int i;
    if (!g_ap_on) return;
    for (i = 0; i < AP_N; i++) { g_ap_sum[playing ? 1 : 0][i] += g_ap_blk[i] * 1e6; g_ap_blk[i] = 0.0; }
    for (i = 0; i < APC_N; i++) { g_ap_cnt[playing ? 1 : 0][i] += (double)t_apc[i]; t_apc[i] = 0; }
    g_ap_cnt[playing ? 1 : 0][APC_N] += (double)t_ap_clk; t_ap_clk = 0;
    g_ap_ioc[playing ? 1 : 0][0] += (double)t_ap_ioc; g_ap_ioc[playing ? 1 : 0][1] += (double)t_ap_sync; g_ap_ioc[playing ? 1 : 0][2] += (double)t_ap_futex;
    t_ap_ioc = t_ap_sync = t_ap_futex = 0;
    g_ap_n[playing ? 1 : 0]++;
}
static void ap_print(void)                       /* audio watch thread, every 10 s */
{
    static double last;
    static double ps[2][AP_N], pc[2][APC_N + 1], pio[2][3];
    static long pn[2];
    char b[1024];
    const double now = mono();
    int k, i, n;
    if (!g_ap_on || now - last < 10.0) return;
    last = now;
    for (k = 1; k >= 0; k--) {
        const long nb = g_ap_n[k] - pn[k];
        double tot = 0.0;
        if (nb <= 0) continue;
        n = snprintf(b, sizeof b, "aprof %s blocks %ld, cpu us per block:", k ? "PLAYING" : "idle", nb);
        for (i = 0; i < AP_N; i++) {
            const double v = (g_ap_sum[k][i] - ps[k][i]) / (double)nb;
            tot += v;
            n += snprintf(b + n, sizeof b - (size_t)n, " %s %.1f", kApName[i], v);
        }
        n += snprintf(b + n, sizeof b - (size_t)n, " | total %.1f (%.1f %% of a %.0f us period; %d marks of %.3f us inside)", tot,
                      tot * 100.0 / (g_period * 1e6 / RATE), g_period * 1e6 / RATE, AP_N, g_ap_mark_us);
        {   /* per block: clock reads (minus the marks), getrusage, ALSA calls and the ioctls they make */
            double c[APC_N + 1];
            for (i = 0; i <= APC_N; i++) c[i] = (g_ap_cnt[k][i] - pc[k][i]) / (double)nb;
            n += snprintf(b + n, sizeof b - (size_t)n, " | syscalls per block: clock %.2f (+%d marks), getrusage %.2f, ALSA writei %.2f (failed %.2f) avail %.2f readi %.2f (EAGAIN/err %.2f) = ~%.2f ioctls; record %s",
                     c[APC_N] - AP_N, AP_N, c[APC_RUSAGE], c[APC_WRITEI], c[APC_WRITEI_ERR], c[APC_AVAIL], c[APC_READI], c[APC_READI_ERR],
                     2.0 * c[APC_WRITEI] + c[APC_WRITEI_ERR] + c[APC_AVAIL] + 2.0 * c[APC_READI] + c[APC_READI_ERR], g_lean ? "LEAN" : "FULL");
            snprintf(b + n, sizeof b - (size_t)n, " | counted: ioctl %.2f (SYNC_PTR %.2f), futex %.2f",
                     (g_ap_ioc[k][0] - pio[k][0]) / (double)nb, (g_ap_ioc[k][1] - pio[k][1]) / (double)nb, (g_ap_ioc[k][2] - pio[k][2]) / (double)nb);
        }
        fprintf(stderr, "[sp16-mod] app: %s\n", b);
    }
    {   /* [aprof] clock-read sites of the audio thread in this window, per block (idle + playing) */
        const long nb = (g_ap_n[0] - pn[0]) + (g_ap_n[1] - pn[1]);
        if (nb > 0) {
            n = snprintf(b, sizeof b, "aprof clock sites per block (ap_print at %p):", (void *)ap_print);
            for (i = 0; i < AP_SITES && g_ap_site[i]; i++) {
                const long c = g_ap_site_n[i];
                g_ap_site_n[i] = 0;
                if (c * 100 >= nb && n < (int)sizeof b - 40) n += snprintf(b + n, sizeof b - (size_t)n, " %p:%.2f", g_ap_site[i], (double)c / (double)nb);
            }
            fprintf(stderr, "[sp16-mod] app: %s\n", b);
        }
    }
    for (k = 0; k < 2; k++) { for (i = 0; i < AP_N; i++) ps[k][i] = g_ap_sum[k][i]; for (i = 0; i <= APC_N; i++) pc[k][i] = g_ap_cnt[k][i]; pn[k] = g_ap_n[k];
                              for (i = 0; i < 3; i++) pio[k][i] = g_ap_ioc[k][i]; }
}
#define AP_MARK(s) ap_mark(s)
#else
#define AP_MARK(s) ((void)0)
#endif
void audio_stage(int st)                         /* audio thread: the time since the last mark belongs to stage st */
{
    double now;
    if (!g_cur || st < 0 || st >= AUDIO_STAGES) return;
    AP_MARK(AP_PREP + st);                       /* [aprof] (nothing in the default builds) */
    if (g_lean && !g_profile_tracks) return;     /* [cpu612] 6.12: stage split only with audioProfile */
#ifdef SP16_TEST_FAULTS
    { const long f = thread_faults(); if (g_cur->playing) { g_fl_stage[st] += f - g_fl_last; g_fl_blk += f - g_fl_last; } g_fl_last = f; }
#endif
    now = mono();
    { unsigned v = (unsigned)g_cur->stage_us[st] + us16(now - g_stage_t); g_cur->stage_us[st] = (uint16_t)(v > 65535 ? 65535 : v); }
    g_stage_t = now;
}
/* [unitfix3] per-track totals for the periodic top-5 (audioProfile only): microseconds summed over playing blocks */
static volatile double g_tr_v[16], g_tr_f[16];
static volatile float g_tr_max[16];
static volatile long g_all_flt;                  /* minor + major faults in every playing block (not only slow ones) */
void audio_track_cost(int t, double voice_s, double fx_s)   /* audio thread, audioProfile only */
{
    if (!g_cur || t < 0 || t > 15) return;
    if (g_cur->playing) {
        const float us = (float)((voice_s + fx_s) * 1e6);
        g_tr_v[t] += voice_s * 1e6; g_tr_f[t] += fx_s * 1e6;
        if (us > g_tr_max[t]) g_tr_max[t] = us;
    }
    if (us16(voice_s) > g_cur->worst_voice_us) { g_cur->worst_voice_us = us16(voice_s); g_cur->worst_track = (uint8_t)t; }
    if (us16(fx_s) > g_cur->worst_fx_us) { g_cur->worst_fx_us = us16(fx_s); g_cur->worst_fx_track = (uint8_t)t; }
}
static void rec_xrun(long err)
{
    unsigned w = __atomic_load_n(&g_ev_w, __ATOMIC_RELAXED), r = __atomic_load_n(&g_ev_r, __ATOMIC_ACQUIRE), i;
    xrun_ev_t *e;
    if (w - r >= NEV) { g_ev_dropped++; return; }
    e = &g_ev[w % NEV];
    e->xrun_no = (uint32_t)g_xruns; e->err = err; e->ui_tag = ft_busy_tag();
    for (i = 0; i < NREC; i++) e->rec[i] = g_rec[(g_rec_n + i) % NREC];   /* oldest first */
    __atomic_store_n(&g_ev_w, w + 1, __ATOMIC_RELEASE);
}
/* [multicore] the engine's pool (juce/app/MultiCore.h) reports each block: cores in use, the audio thread's own share,
 * each helper's busy time, tracks stolen back from a late helper, late waits (a helper still on a track past the steal
 * deadline), the slowest helper wake-up (publish -> start) and the pieces handed out. Summed here for the alive line. */
static volatile int g_mc_cores = 1, g_mc_helpers;
static volatile long g_mc_blocks, g_mc_steals, g_mc_lates, g_mc_forked, g_mc_fblocks, g_mc_faults;
static volatile long g_mc_ovf, g_mc_off_sum, g_mc_wakes;   /* [overflow] blocks that offloaded, tracks offloaded, helper wakes */
static volatile int g_mc_off_max;
static volatile long g_mc_arms, g_mc_disarms;              /* [overflow] hysteresis */
static volatile double g_mc_main, g_mc_help[2], g_mc_wake_sum;
static volatile float g_mc_wake_max, g_mc_help_max[2], g_mc_main_max;
void audio_mc_block(int cores, double main_us, const double *help_us, int helpers, int steals, int late, double wake_us, int forked, long help_faults,
                    int offloaded, int wakes, int arms, int disarms)
{
    int i;
    double hmax = 0.0;
    g_mc_cores = cores; g_mc_helpers = helpers > 2 ? 2 : helpers;
    g_mc_blocks++;
    if (forked) g_mc_fblocks++;
    g_mc_faults += help_faults;
    if (offloaded > 0) { g_mc_ovf++; g_mc_off_sum += offloaded; if (offloaded > g_mc_off_max) g_mc_off_max = offloaded; }
    g_mc_wakes += wakes;
    g_mc_arms += arms; g_mc_disarms += disarms;
    g_mc_main += main_us; if (main_us > g_mc_main_max) g_mc_main_max = (float)main_us;
    for (i = 0; i < g_mc_helpers; i++) {
        g_mc_help[i] += help_us[i];
        if (help_us[i] > g_mc_help_max[i]) g_mc_help_max[i] = (float)help_us[i];
        if (help_us[i] > hmax) hmax = help_us[i];
    }
    g_mc_steals += steals; g_mc_lates += late; g_mc_forked += forked;
    if (forked) { g_mc_wake_sum += wake_us; if (wake_us > g_mc_wake_max) g_mc_wake_max = (float)wake_us; }
    if (g_cur) {
        /* [buffer128] summed over the period's pieces, as render_us (the record starts at 0: one piece = as before) */
        const long hu = (long)g_cur->help_us + us16(hmax * 1e-6), st = (long)g_cur->steals + steals, hf = (long)g_cur->help_flt + (help_faults < 0 ? 0 : help_faults);
        g_cur->help_us = (uint16_t)(hu > 65535 ? 65535 : hu); g_cur->steals = (uint8_t)(st > 255 ? 255 : st);
        g_cur->help_flt = (uint8_t)(hf > 255 ? 255 : hf);
    }
}
static const char *const kStageName[AUDIO_STAGES] = { "prep", "seq", "mix", "post" };
static void print_ev(const xrun_ev_t *e)
{
    char b[1600];
    int n = 0, i, k;
    const double per_us = g_period * 1e6 / RATE;
    n += snprintf(b + n, sizeof b - (size_t)n, "[sp16-mod] app: audio: XRUN %u (%s): ui page %d%s%s; last %d blocks (oldest first) render/write/cpu us, faults min/maj, csw vol/invol:",
                  e->xrun_no, snd_strerror((int)e->err), e->ui_tag & 0xff, e->ui_tag & 0x100 ? " painting" : "", e->ui_tag & 0x200 ? " present-pending" : "", NREC);
    for (i = 0; i < NREC && n < (int)sizeof b - 80; i++) {
        const blkrec_t *r = &e->rec[i];
        if (!r->blk) continue;
        n += snprintf(b + n, sizeof b - (size_t)n, " %u/%u/%u%s", r->render_us, r->write_us, r->cpu_us, r->render_us > per_us * 0.8 ? "!" : "");
        if (r->minflt || r->majflt) n += snprintf(b + n, sizeof b - (size_t)n, " f%u/%u", r->minflt, r->majflt);
        if (r->nvcsw > 1 || r->nivcsw) n += snprintf(b + n, sizeof b - (size_t)n, " c%u/%u", r->nvcsw, r->nivcsw);
        if (r->help_us || r->steals || r->help_flt) n += snprintf(b + n, sizeof b - (size_t)n, " h%u/s%u/f%u", r->help_us, r->steals, r->help_flt);   /* [multicore] */
    }
    {   /* the slowest block's split */
        const blkrec_t *w = NULL;
        for (i = 0; i < NREC; i++) if (e->rec[i].blk && (!w || e->rec[i].render_us > w->render_us)) w = &e->rec[i];
        if (w && n < (int)sizeof b - 200) {
            n += snprintf(b + n, sizeof b - (size_t)n, " | slowest render %u us (%.0f %% of %.0f us):", w->render_us, 100.0 * w->render_us / per_us, per_us);
            if (g_lean && !g_profile_tracks) n += snprintf(b + n, sizeof b - (size_t)n, " (stage split: audioProfile)");   /* [cpu612] */
            else for (k = 0; k < AUDIO_STAGES; k++) n += snprintf(b + n, sizeof b - (size_t)n, " %s %u", kStageName[k], w->stage_us[k]);
            if (w->worst_voice_us || w->worst_fx_us)
                n += snprintf(b + n, sizeof b - (size_t)n, "; costliest voice track %d %u us, FX track %d %u us", w->worst_track + 1, w->worst_voice_us, w->worst_fx_track + 1, w->worst_fx_us);
            n += snprintf(b + n, sizeof b - (size_t)n, "%s", w->playing ? " (playing)" : " (stopped)");
        }
    }
    fprintf(stderr, "%s\n", b);
}
/* [xrunlog] one line per burst of trouble (watch thread): when, how long, how many, the render load around it */
static void print_burst(const xl_burst_out_t *o, double per_us)
{
    char st[64];
    xl_stamp(st, (int)sizeof st, o->t_start);
    fprintf(stderr, "[sp16-mod] app: [xrunlog] audio: trouble at %s for %.1f s: xruns %ld (total %ld), capture xruns %ld (%ld), glitches %ld (%ld);"
            " worst block render %.0f us (%.0f %% of %.0f us), load %.0f %% at the start, max %.0f %%; cores %d, period %d x %d, %s\n",
            st, o->len_s, o->n[0], o->total[0], o->n[1], o->total[1], o->n[2], o->total[2],
            o->worst_us, per_us > 0 ? 100.0 * o->worst_us / per_us : 0.0, per_us, o->load_start, o->load_max,
            g_mc_cores, g_period, g_nper, g_playing_now ? "playing" : "stopped");
}
/* [xrunlog] the session's totals (quit / standby summary, any thread) */
int audio_session_line(char *buf, int len)
{
    const double per_us = g_period * 1e6 / RATE;
    return snprintf(buf, (size_t)len, "audio blocks %ld, xruns %ld, capture xruns %ld, glitches %ld, trouble bursts %ld; worst block render %ld us (%.0f %% of %.0f us), while playing %ld us",
                    (long)g_blocks, (long)g_xruns, audio_capture_xruns(), audio_capture_glitches(), (long)g_xl_bursts,
                    (long)g_sess_worst_us, per_us > 0 ? 100.0 * (double)g_sess_worst_us / per_us : 0.0, per_us, (long)g_sess_worst_play_us);
}
/* the 'audio:' line of the alive log (UI thread), counters since the last call */
int audio_stats_line(char *buf, int len)
{
    static long ph[4], pn, pf, pnan, pdrop;
    static double prs;                                       /* [lowlat] */
    long h[4], hn = g_hist_n, f = g_slow_flt, nn = g_nan, dr = g_ev_dropped, pk = g_peak_us;
    const double rs = g_rsum;
    int i;
    for (i = 0; i < 4; i++) h[i] = g_hist[i];
    g_peak_us = 0;
    i = snprintf(buf, (size_t)len, "audio: period %d x %d, playing blocks %ld: render > 50 %% %ld, > 100 %% %ld, > 200 %% %ld, worst %ld us, avg %.0f us, writes without wait %ld; faults in slow blocks %ld, NaN/Inf flushed %ld, xrun reports dropped %ld",
                 g_period, g_nper, hn - pn, h[0] - ph[0], h[1] - ph[1], h[2] - ph[2], pk, hn > pn ? (rs - prs) / (double)(hn - pn) : 0.0, h[3] - ph[3], f - pf, nn - pnan, dr - pdrop);
    prs = rs;
    {   /* [unitfix3] faults in all playing blocks; with audioProfile the 5 costliest tracks (avg / max us per block,
         * voice + insert FX) over this window */
        static long pa;
        const long a = g_all_flt;
        int n = (int)strlen(buf), k, t;
        n += snprintf(buf + n, (size_t)(len > n ? len - n : 0), ", faults all playing blocks %ld", a - pa);
        pa = a;
#ifdef SP16_TEST_FAULTS
        {   /* [audiopass] test build: where in the block they happened */
            static long pst[AUDIO_STAGES + 1];
            n += snprintf(buf + n, (size_t)(len > n ? len - n : 0), " (TEST by stage prep+loop I/O %ld seq %ld mix %ld post %ld, tail+write %ld)",
                          g_fl_stage[0] - pst[0], g_fl_stage[1] - pst[1], g_fl_stage[2] - pst[2], g_fl_stage[3] - pst[3], g_fl_stage[4] - pst[4]);
            for (k = 0; k <= AUDIO_STAGES; k++) pst[k] = g_fl_stage[k];
        }
#endif
        if (g_profile_tracks && hn - pn > 0) {
            double v[16], fx[16]; float mx[16]; int used[16] = {0};
            for (t = 0; t < 16; t++) { v[t] = g_tr_v[t]; fx[t] = g_tr_f[t]; mx[t] = g_tr_max[t]; g_tr_v[t] = g_tr_f[t] = 0; g_tr_max[t] = 0; }
            n += snprintf(buf + n, (size_t)(len > n ? len - n : 0), "; top tracks avg/max us per block (voice + FX):");
            for (k = 0; k < 5; k++) {
                int best = -1;
                for (t = 0; t < 16; t++) if (!used[t] && (best < 0 || v[t] + fx[t] > v[best] + fx[best])) best = t;
                if (best < 0 || v[best] + fx[best] <= 0.0) break;
                used[best] = 1;
                n += snprintf(buf + n, (size_t)(len > n ? len - n : 0), " T%d %.0f/%.0f (v %.0f fx %.0f)", best + 1,
                              (v[best] + fx[best]) / (double)(hn - pn), mx[best], v[best] / (double)(hn - pn), fx[best] / (double)(hn - pn));
            }
        }
    }
    {   /* [testerfix] OUT 3-8 activity this window (slots 0-11 written; peaks per pair) */
        static long pob;
        const long ob = g_outs_blocks;
        int n = (int)strlen(buf);
        if (ob != pob)
            snprintf(buf + n, (size_t)(len > n ? len - n : 0), ", OUT3-8 blocks %ld peak 3-4 %.3f 5-6 %.3f 7-8 %.3f",
                     ob - pob, g_outs_pk[0], g_outs_pk[1], g_outs_pk[2]);
        g_outs_pk[0] = g_outs_pk[1] = g_outs_pk[2] = 0.0f;
        pob = ob;
    }
    {   /* [multicore] per-core render time, steals, wake-ups over this window */
        static long pb, ps, pl, pfk, pfb, pft, pov, pos, pwk, par, pdr;
        static double pm, ph2[2], pw;
        const long b2 = g_mc_blocks, s2 = g_mc_steals, l2 = g_mc_lates, fk = g_mc_forked, fb = g_mc_fblocks, ft = g_mc_faults;
        const long ov = g_mc_ovf, os2 = g_mc_off_sum, wk = g_mc_wakes, ar = g_mc_arms, dr2 = g_mc_disarms;
        const double m2 = g_mc_main, w2 = g_mc_wake_sum;
        int n = (int)strlen(buf), k;
        if (g_mc_cores > 1 && b2 > pb) {
            const double db = fb > pfb ? (double)(fb - pfb) : 1.0;   /* helper averages: over the blocks that handed work out */
            /* [overflowfix] the audio thread's track work is timed in every block now: averaged over all blocks */
            n += snprintf(buf + n, (size_t)(len > n ? len - n : 0), "; multicore %d cores, %ld of %ld blocks handed out; audio-thread track work avg %.0f max %.0f us per block; per handed-out block:",
                          g_mc_cores, fb - pfb, b2 - pb, (m2 - pm) / (double)(b2 - pb), g_mc_main_max);
            for (k = 0; k < g_mc_helpers; k++)
                n += snprintf(buf + n, (size_t)(len > n ? len - n : 0), "%s helper %d busy avg %.0f max %.0f us", k ? "," : "", k + 1, (g_mc_help[k] - ph2[k]) / db, g_mc_help_max[k]);
            n += snprintf(buf + n, (size_t)(len > n ? len - n : 0), ", pieces %ld, wake avg %.0f max %.0f us, steals %ld, late waits %ld, helper faults %ld",
                          fk - pfk, fk > pfk ? (w2 - pw) / (double)(fk - pfk) : 0.0, g_mc_wake_max, s2 - ps, l2 - pl, ft - pft);
            n += snprintf(buf + n, (size_t)(len > n ? len - n : 0), "; blocks overflowed %ld of %ld, tracks offloaded avg %.1f max %d, helper wakes %ld, arms %ld disarms %ld",
                          ov - pov, b2 - pb, ov > pov ? (double)(os2 - pos) / (double)(ov - pov) : 0.0, g_mc_off_max, wk - pwk, ar - par, dr2 - pdr);   /* [overflow] */
        } else if (g_mc_cores <= 1) n += snprintf(buf + n, (size_t)(len > n ? len - n : 0), "; multicore off (1 core)");
        pb = b2; ps = s2; pl = l2; pfk = fk; pfb = fb; pft = ft; pm = m2; pov = ov; pos = os2; pwk = wk; par = ar; pdr = dr2; g_mc_off_max = 0; pw = w2; ph2[0] = g_mc_help[0]; ph2[1] = g_mc_help[1];
        g_mc_wake_max = 0; g_mc_main_max = 0; g_mc_help_max[0] = g_mc_help_max[1] = 0;
    }
    for (i = 0; i < 4; i++) ph[i] = h[i];
    pn = hn; pf = f; pnan = nn; pdrop = dr;
    return (int)strlen(buf);
}

static double thread_cpu(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) != 0) return 0.0;
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static void set_ftz(void)                    /* flush denormals to zero on this thread (VFP / NEON scalar) */
{
#if defined(__arm__) && !defined(__SOFTFP__) || (defined(__arm__) && defined(__ARM_NEON__))
    unsigned x;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(x));
    x |= 1u << 24;                           /* FZ */
    __asm__ volatile("vmsr fpscr, %0" : : "r"(x));
#endif
}
static void prefault_stack(void)             /* touch the stack once: its pages exist before the first block */
{
    volatile char pad[96 * 1024];
    size_t i;
    for (i = 0; i < sizeof pad; i += 1024) pad[i] = 0;
}

static void *watch_loop(void *arg)
{
    long lost = 0, reopened = 0;
    int down = 0;
    (void)arg;
    thread_role("audio_watch");
    while (g_watch_run) {
        const double now = mono();
        const int d = __atomic_load_n(&g_main_down, __ATOMIC_ACQUIRE);
        if (g_main_lost != lost && d && !down)
            fprintf(stderr, "[sp16-mod] app: audio: main out " PLAT_PCM_MAIN " lost (%s): reopening with backoff 0.1..2 s\n", snd_strerror((int)g_main_err));
        if (g_main_reopens != reopened)
            fprintf(stderr, "[sp16-mod] app: audio: main out reopened after %ld tries (reopens %ld)\n", g_main_tries, g_main_reopens);
        lost = g_main_lost; reopened = g_main_reopens; down = d;
#if SP16_PLAT_MAINLINE
        { static double k; if (now - k >= 1.0) { k = now; kmsg_step(); } }   /* [silent] */
#endif
        watch_aux(&g_ph, now);
        watch_aux(&g_lp_out, now);
        watch_aux(&g_lp_in, now);
        if (g_lp_in.want || g_lp_out.want) {   /* [unitfix3] the loop watchdog's log: every change + a line every 10 s */
            static int was = -1;
            static double line;
            const int live = __atomic_load_n(&g_loop_live, __ATOMIC_ACQUIRE);
            int fill; long under, drop, dead, falls; float spk, rpk;
            if (live != was || now - line >= 10.0) {
                audio_loop_stats(&fill, &under, &drop, &dead, &falls, &spk, &rpk);
                fprintf(stderr, "[sp16-mod] app: ANALOG FILTER loop: %s; out %s in %s, ring %d, underruns %ld, drift drops %ld, dead-return %ld, falls %ld, reopens %ld, send peak %.4f return peak %.6f; restarts in place %ld%s"
                        " | send stream: underruns fixed in place %ld, skipped %ld, primes %ld, buffer %ld; PHONES stream: underruns %ld, skipped %ld, primes %ld, errors all %ld\n",
                        live ? "return LIVE" : "DIRECT (dry path)", g_lp_out.ok ? "ok" : "lost", g_lp_in.ok ? "ok" : "lost", fill, under, drop, dead, falls,
                        g_lp_out.reopens + g_lp_in.reopens, spk, rpk, g_lp_out.lw.restarts + g_lp_in.lw.restarts,
                        g_lp_out.lw.parked || g_lp_in.lw.parked ? ", PARKED (one try per 30 s)" : "",   /* [audiopass] */
                        g_lp_out.xr, g_lp_out.skips, g_lp_out.primes, g_lp_out.buf, g_ph.xr, g_ph.skips, g_ph.primes, g_aux_err);   /* [dsffix] */
                was = live; line = now;
            }
        }
        {   /* [unitfix] xrun reports: at most 8 per 10 s, the rest counted */
            static double win;
            static int shown;
            unsigned r = __atomic_load_n(&g_ev_r, __ATOMIC_RELAXED), w = __atomic_load_n(&g_ev_w, __ATOMIC_ACQUIRE);
            if (now - win > 10.0) { win = now; shown = 0; }
            for (; r != w; r++) { if (shown < 8) { print_ev(&g_ev[r % NEV]); shown++; } else g_ev_dropped++; }
            __atomic_store_n(&g_ev_r, r, __ATOMIC_RELEASE);
        }
        {   /* [xrunlog] one timestamped line per burst of xruns / capture glitches (rule in src/xrunlog.h: written after
             * 2 s quiet or 10 s long, at most one line per 10 s, nothing lost); load = render time / period over this
             * 100 ms tick */
            static xl_burst_t xb;
            static int xb_init;
            static long pn;
            static double ps;
            const long n = g_xl_n;
            const double sum = g_xl_rsum, per_us = g_period * 1e6 / RATE;
            const long pk = g_xl_peak_us;
            long tot[XL_NCOUNT];
            xl_burst_out_t o;
            g_xl_peak_us = 0;                                /* (a peak written between the read and here is lost: logging only) */
            if (!xb_init) { xl_burst_init(&xb, 2.0, 10.0, 10.0); xb_init = 1; }
            tot[0] = g_xruns; tot[1] = audio_capture_xruns(); tot[2] = audio_capture_glitches();
            if (xl_burst_feed(&xb, now, tot, (double)pk, n > pn && per_us > 0 ? 100.0 * (sum - ps) / ((double)(n - pn) * per_us) : 0.0, &o)) {
                g_xl_bursts++;
                print_burst(&o, per_us);
            }
            pn = n; ps = sum;
        }
#ifdef SP16_APROF
        ap_print();                                         /* [aprof] */
        {   /* [aprof] the lean record's A/B switch (one check per second; [blockclock] both platforms) */
            static int tick;
            if (++tick >= 10) {
                const int lean = access("/tmp/sp16-aprof-full", F_OK) != 0;
                tick = 0;
                if (lean != g_lean) { g_lean = lean; fprintf(stderr, "[sp16-mod] app: aprof: block record %s\n", lean ? "LEAN (the default)" : "FULL (stage marks as before)"); }
            }
        }
#endif
        sleep_ms(100);
    }
    return NULL;
}

/* [grainpower] standby: the outputs (MAIN, PHONES, the filter send) ramp to silence over ~25 ms, then stay at zero while
 * the stream keeps running (stopping or closing the PCM could click). UI: audio_fade_out waits for it, bounded. */
#define FADE_FRAMES 1102                                     /* ~25 ms at 44.1 kHz */
static volatile int g_fade_req, g_faded;
static float g_fade_g = 1.0f;                                /* audio thread only */
static void fade_block(float *a, float *b, float *c, float *d, float *e, float *f, int n)
{
    int i;
    const float step = 1.0f / FADE_FRAMES;
    for (i = 0; i < n; i++) {
        const float g = g_fade_g;
        a[i] *= g; b[i] *= g; c[i] *= g; d[i] *= g; e[i] *= g; f[i] *= g;
        g_fade_g = g > step ? g - step : 0.0f;
    }
    if (g_fade_g <= 0.0f) __atomic_store_n(&g_faded, 1, __ATOMIC_RELEASE);
}
int audio_fade_out(int timeout_ms)
{
    int waited = 0;
    if (!g_opened || !g_run) return 1;                       /* no stream: nothing sounds */
    __atomic_store_n(&g_fade_req, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&g_faded, __ATOMIC_ACQUIRE) && waited < timeout_ms) { usleep(1000); waited++; }
    return __atomic_load_n(&g_faded, __ATOMIC_ACQUIRE);
}

static void *loop(void *arg)
{
    static int16_t buf[MAXP * CH];
    static float L[MAXP], R[MAXP];
    static float phL[MAXP], phR[MAXP], sdL[MAXP], sdR[MAXP], rtL[MAXP], rtR[MAXP];   /* [mixout] */
    static float oc[6][MAXP];                               /* [testerfix] OUT 3-8 */
    int outs_on = 0;
    double ph = 0;
    float lvl = 0;
    int send_hot = 0;                                       /* [unitfix3] */
    int buf_still = 0;                                      /* [optaudio] buf holds a whole period of zeros */
    float main_pk = 0.0f;                                   /* [dsfprobe] this period's MAIN peak (the dead-return check) */
    struct rusage ru0, ru1;
    double t_a, t_r, t_w, c0, c1;
    (void)arg;
    thread_role("audio");                                   /* [pretest] SCHED_FIFO on its cores (role map) */
    set_ftz();                                              /* [unitfix] */
    prefault_stack();
    threads_lock_stack();                                   /* [multicore] and locked (the maps scan skips stacks) */
    memset(&ru0, 0, sizeof ru0);
    getrusage(RUSAGE_THREAD, &ru0);
    t_is_audio = 1;                                         /* [blockclock] */
    t_a = mono(); c0 = CPU_FROM_RUSAGE ? 0.0 : thread_cpu();   /* [cpu612] */
#ifdef SP16_APROF
    ap_init();                                              /* [aprof] */
    t_ap_audio = g_ap_on;                                   /* [aprof] clock-read sites: this thread only */
#endif
    while (g_run) {
        int i, sub;
        long r;
        const int np = g_period, sb = SUB_BLOCK();             /* [lowlat] sb = np below 64 */
        float target = g_on ? g_level : 0.0f, inc = (float)(2 * M_PI * g_freq / RATE);
        audio_render_fn render = __atomic_load_n(&g_render, __ATOMIC_ACQUIRE);
#if QUITFIX
        void *const render_ctx = __atomic_load_n(&g_render_ctx, __ATOMIC_ACQUIRE);   /* [quitfix] one ctx per block, with its fn */
#endif
        blkrec_t *rec = &g_rec[g_rec_n % NREC];
        memset(rec, 0, sizeof *rec);
        rec->playing = (uint8_t)g_playing_now;
        g_cur = rec;
#ifdef SP16_TEST_FAULTS
        g_fl_last = ru0.ru_minflt + ru0.ru_majflt; g_fl_blk = 0;   /* [audiopass] ru0 = the end of the last block */
#endif
        if (!buf_still || !render) memset(buf, 0, sizeof(int16_t) * (size_t)(np * CH));   /* [optaudio] else: still the zeros of the last period */
        buf_still = 0;
        if (render) {                                           /* the engine renders main L/R as floats, 64 at a time */
            audio_aux_fn aux = __atomic_load_n(&g_aux, __ATOMIC_ACQUIRE);
#if QUITFIX
            void *const aux_ctx = __atomic_load_n(&g_aux_ctx, __ATOMIC_ACQUIRE);       /* [quitfix] */
#endif
            if (g_lp_in.want || g_lp_out.want) {                /* [unitfix3] filter return through the ring + watchdog */
                const int live = loop_read(rtL, rtR, np, send_hot) && __atomic_load_n(&g_lp_out.ok, __ATOMIC_ACQUIRE);
                if (g_loop_live && !live) g_loop_falls++;
                __atomic_store_n(&g_loop_live, live, __ATOMIC_RELEASE);
            }
            else { memset(rtL, 0, sizeof rtL); memset(rtR, 0, sizeof rtR); }
            audio_outs_fn ofn = __atomic_load_n(&g_outs, __ATOMIC_ACQUIRE);   /* [testerfix] */
#if QUITFIX
            void *const outs_ctx = __atomic_load_n(&g_outs_ctx, __ATOMIC_ACQUIRE);    /* [quitfix] */
#endif
            outs_on = 0;
            AP_MARK(AP_LOOPRD);                                 /* [aprof] block setup + the loop return read */
            for (sub = 0; sub < np; sub += sb) {
                g_blk_t0 = sub == 0 ? t_a : mono();             /* [blockclock] the shared block start */
                g_sub_at = sub; g_per_t0 = t_a;                 /* [buffer128] */
                if (!g_lean || g_profile_tracks) g_stage_t = g_blk_t0;   /* [cpu612] */
                render(QUITFIX_CTX(render_ctx, g_render_ctx), L + sub, R + sub, sb);
                AP_MARK(AP_RTAIL);                              /* [aprof] */
                if (aux) aux(QUITFIX_CTX(aux_ctx, g_aux_ctx), L + sub, R + sub, rtL + sub, rtR + sub, phL + sub, phR + sub, sdL + sub, sdR + sub, sb);
                AP_MARK(AP_AUX);                                /* [aprof] */
                if (ofn) {
                    float *const op[6] = { oc[0] + sub, oc[1] + sub, oc[2] + sub, oc[3] + sub, oc[4] + sub, oc[5] + sub };
                    if (ofn(QUITFIX_CTX(outs_ctx, g_outs_ctx), op, sb)) outs_on = 1;
                    else { int c; for (c = 0; c < 6; c++) memset(op[c], 0, sizeof(float) * (size_t)sb); }
                }
                AP_MARK(AP_OUTS);                               /* [aprof] */
            }
            if (__atomic_load_n(&g_fade_req, __ATOMIC_ACQUIRE)) {   /* [grainpower] standby ramp, then zeros */
                fade_block(L, R, phL, phR, sdL, sdR, np);
                outs_on = 0;                                    /* [testerfix] OUT 3-8 cut (standby only) */
            }
            {   /* [unitfix3] OVER lamp: the main out's peak (before the clip) */
                float pk = 0.0f;
                pk = pair_peak(L, R, np, pk);
                if (pk > g_over_pk) g_over_pk = pk;
                if (pk > g_dsf_pk[0]) g_dsf_pk[0] = pk;          /* [dsfprobe] */
                main_pk = pk;
            }
            /* [unitfix] NaN / Inf never reach the DAC (they would also stick in the int conversion): flushed, counted */
            if (main_pk == 0.0f && !outs_on && pair_still(L, R, np)) buf_still = 1;   /* [optaudio] silence: the words are the zeros already there */
            else {
            if (pair_wild(L, R, np))
                for (i = 0; i < np; i++) {
                    if (!(L[i] > -1e30f && L[i] < 1e30f)) { L[i] = 0.0f; g_nan++; }
                    if (!(R[i] > -1e30f && R[i] < 1e30f)) { R[i] = 0.0f; g_nan++; }
                }
            /* like stock: one 32-bit sample per side over two 16-bit slots, high word first.
             * [fixes] negated like stock: stock's MAIN carries the sample inverted (emulator 2026-11-26, mastress
             * track 2 = RS Tonal Hit 009, no pitch / stretch: stock vs source -0.998, ours before +0.998, ours now vs
             * by a per-channel float before the hi/lo word split; whether the other DAC slots are inverted too is
             * UNVERIFIED (the capture only had the hit on MAIN). Our engine stays +sample (exports, resampling). */
            dac_main(buf, CH, 12, L, R, np);
            }
            if (outs_on) {   /* [testerfix] OUT 3-8: logical output c -> slots 2c (hi) / 2c+1 (lo), negated as MAIN */
                int c;
                g_outs_blocks++;
                for (i = 0; i < np; i++)
                    for (c = 0; c < 6; c++) {
                        float v = oc[c][i];
                        int32_t a2;
                        if (!(v > -1e30f && v < 1e30f)) { v = 0.0f; g_nan++; }
                        if ((v < 0 ? -v : v) > g_outs_pk[c >> 1]) g_outs_pk[c >> 1] = v < 0 ? -v : v;
                        a2 = dac_s32(-v);
                        /* [outmap] unit 2026-12-01 (headphones on each jack): the PAIRS are mirrored - logical
                         * 3-4 came out of jacks 7-8, 7-8 out of 3-4, 5-6 stayed; mono 3 came out of jack 7, so
                         * left/right inside a pair is NOT swapped. Jack for logical c: pair 2 - c/2, same side. */
                        {
                            const int s = 2 * ((2 - (c >> 1)) * 2 + (c & 1));
                            buf[i * CH + s] = (int16_t)(a2 >> 16); buf[i * CH + s + 1] = (int16_t)(a2 & 0xffff);
                        }
                    }
            }
        } else if (__atomic_load_n(&g_fade_req, __ATOMIC_ACQUIRE)) {   /* [grainpower] no renderer: the tone fades */
            g_on = 0;
            if (lvl < 1e-4f) __atomic_store_n(&g_faded, 1, __ATOMIC_RELEASE);
        }
        if (!render) for (i = 0; i < np; i++) {
            int16_t s;
            lvl += (target - lvl) * 0.002f;                  /* no clicks on start/stop */
            s = (int16_t)(sinf((float)ph) * lvl * 32767.0f);
            ph += inc;
            if (ph > 2 * M_PI) ph -= 2 * M_PI;
            buf[i * CH + 12] = s;
            buf[i * CH + 14] = s;
        }
        g_cur = NULL;
        AP_MARK(AP_CONV);                                   /* [aprof] fade, peaks, MAIN + OUT 3-8 conversion */
        t_r = mono();
        r = pcm_write(g_pcm, &g_pcm_raw, buf, (unsigned long)np);   /* [rawpcm] one ioctl */
        if (r >= 0) APC(APC_WRITEI); else APC(APC_WRITEI_ERR);   /* [aprof] */
#ifdef SP16_TEST_AUDIO_FAULT
        if (g_blocks == SP16_TEST_AUDIO_FAULT && g_main_lost == 0) r = -77;   /* [pretest] test build: -EBADFD once */
#endif
        abtap_feed(ABT_MAIN, buf, r);                       // [abcapture] the exact 16-slot frames written (r <= 0: ignored)
        AP_MARK(AP_WRITE);                                  /* [aprof] */
        t_w = mono();
        getrusage(RUSAGE_THREAD, &ru1);
        APC(APC_RUSAGE);                                    /* [aprof] */
        rec->blk = (uint32_t)(g_blocks + 1);
        rec->render_us = us16(t_r - t_a);
        rec->write_us = us16(t_w - t_r);
        if (CPU_FROM_RUSAGE)                         /* [cpu612] 6.12: getrusage is exact (see g_lean) */
            rec->cpu_us = us16(tv_s(&ru1.ru_utime) + tv_s(&ru1.ru_stime) - tv_s(&ru0.ru_utime) - tv_s(&ru0.ru_stime));
        else {
            c1 = thread_cpu();                       /* rusage times can be jiffy-grained on the unit's 3.0 kernel */
            rec->cpu_us = us16(c1 - c0);
            c0 = c1;
        }
        { long d;
          d = ru1.ru_minflt - ru0.ru_minflt; rec->minflt = (uint8_t)(d > 255 ? 255 : d < 0 ? 0 : d);
          d = ru1.ru_majflt - ru0.ru_majflt; rec->majflt = (uint8_t)(d > 255 ? 255 : d < 0 ? 0 : d);
          d = ru1.ru_nvcsw - ru0.ru_nvcsw; rec->nvcsw = (uint8_t)(d > 255 ? 255 : d < 0 ? 0 : d);
          d = ru1.ru_nivcsw - ru0.ru_nivcsw; rec->nivcsw = (uint8_t)(d > 255 ? 255 : d < 0 ? 0 : d); }
        ru0 = ru1;
        g_rec_n++;
#ifdef SP16_TEST_FAULTS
        if (render && rec->playing) g_fl_stage[AUDIO_STAGES] += (long)rec->minflt + rec->majflt - g_fl_blk;   /* [audiopass] after the marks */
#endif
        if (render && rec->playing) {
            const double per = np * 1e6 / RATE;
            g_hist_n++;
            if (rec->render_us > per * 0.5) { g_hist[0]++; g_slow_flt += rec->minflt + rec->majflt; }
            g_all_flt += rec->minflt + rec->majflt;                 /* [unitfix3] */
            if (rec->render_us > per) g_hist[1]++;
            if (rec->render_us > per * 2) g_hist[2]++;
            if (rec->write_us < per * 0.05) g_hist[3]++;    /* [lowlat] */
            g_rsum += rec->render_us;                       /* [lowlat] */
        }
        if (rec->render_us > g_peak_us) g_peak_us = rec->render_us;
        if (render) {                                       /* [xrunlog] */
            g_xl_rsum += rec->render_us; g_xl_n++;
            if (rec->render_us > g_xl_peak_us) g_xl_peak_us = rec->render_us;
            if ((long)g_blocks * np > 5L * RATE) {
                if (rec->render_us > g_sess_worst_us) g_sess_worst_us = rec->render_us;
                if (rec->playing && rec->render_us > g_sess_worst_play_us) g_sess_worst_play_us = rec->render_us;
            }
        }
        AP_MARK(AP_BOOK);                                   /* [aprof] the per-block record (clocks, getrusage) */
        if (r < 0) {
            g_xruns++;
            rec_xrun(r);                                     /* [unitfix] the last 16 blocks to the watch thread */
            if (pcm_recover(g_pcm, &g_pcm_raw, (int)r) < 0) main_reopen(r);   /* [pretest] was: log + break (audio gone) */
            else {
                /* [unitfix2] the unit (run 3): one 6 ms block was followed by 4-5 more XRUNs two blocks apart. After
                 * recover the stream restarts on the first write (no sw params: start threshold 1) with ONE period
                 * queued, so every later block had no margin. Re-prime: silence for the other period(s), then this block again
                 * (it was dropped), so the buffer holds both periods as in normal running. */
                static int16_t zero[MAXP * CH];
                int k, ok = 1;
                for (k = 1; k < g_nper && ok; k++) ok = pcm_write(g_pcm, &g_pcm_raw, zero, (unsigned long)np) >= 0;
                if (ok && pcm_write(g_pcm, &g_pcm_raw, buf, (unsigned long)np) >= 0) { g_blocks++; abtap_feed(ABT_MAIN, buf, np); }   // [abcapture]
            }
        } else g_blocks++;
        if (render && __atomic_load_n(&g_aux, __ATOMIC_ACQUIRE)) {  /* [mixout] after main: never delays it */
            aux_write(&g_ph, phL, phR, np, -1.0f);   /* [integrate] PHONES inverted like MAIN (fixes 7cbf000): same sign
                                                      * on both (stock's PHONES stream is silent in the emulator: its
                                                      * own sign UNVERIFIED, unit test) */
            AP_MARK(AP_PHONES);                              /* [aprof] (+ an xrun's recovery, rare) */
            loop_write(sdL, sdR, np);                        /* [unitfix3] primed after a (re)open */
            AP_MARK(AP_LOOPWR);                              /* [aprof] */
            {   /* [unitfix3] did this period's send carry signal (the dead-return check of the next period). [dsfprobe] or
                 * MAIN: in MASTER the filter is fed by the MAIN DAC and the loop playback stays silent (mix/Dsf.h) */
                float pk = 0.0f, hp = 0.0f;
                pk = pair_peak(sdL, sdR, np, pk);
                hp = pair_peak(phL, phR, np, hp);
                if (pk > g_dsf_pk[2]) g_dsf_pk[2] = pk;
                if (hp > g_dsf_pk[1]) g_dsf_pk[1] = hp;
                send_hot = pk > 1.0e-4f || main_pk > 1.0e-4f;
                if (pk > g_loop_send_pk) g_loop_send_pk = pk;
                if (pk > g_over_pk) g_over_pk = pk;      /* the level into the filter (after DRIVE) lights OVER too */
            }
        }
        t_a = mono();
#ifdef SP16_APROF
        AP_MARK(AP_PEAKS);                                  /* [aprof] the send / PHONES peaks, the end of the block */
        ap_block_end(render && rec->playing);
#endif
    }
    return NULL;
}

/* [lowlat] 6.12: the SDMA interrupt (the period interrupt of every stream: 20ec000.dma-controller) to core 2. It sat
 * on core 0 (the UI / GL core; the 6.12 default), stock 3.0 has it on core 1. Unit 2026-12-18, 32 x 2, ALL CORES,
 * a heavy song, 10 min each: core 0 = 2 xruns, each after a block that took only 415 us (58 %) and then found no
 * room to wait for - a late wake-up, not compute; core 2 = 0 xruns, 15 blocks over the period. Core 2 runs the capture
 * thread and helper 1 (FIFO); the hard IRQ and its tasklet preempt them briefly. Best effort, logged. */
static void sdma_irq_to_core2(void)
{
#if SP16_PLAT_MAINLINE
    FILE *f = fopen("/proc/interrupts", "r");
    char line[256], path[64];
    int irq = -1;
    if (!f) return;
    while (fgets(line, sizeof line, f))
        if (strstr(line, "dma-controller")) { irq = atoi(line); break; }
    fclose(f);
    if (irq <= 0) { fprintf(stderr, "[sp16-mod] app: audio: SDMA irq not found (affinity unchanged)\n"); return; }
    snprintf(path, sizeof path, "/proc/irq/%d/smp_affinity", irq);
    if ((f = fopen(path, "w")) != NULL) {
        const int ok = fputs("4\n", f) >= 0;
        fclose(f);
        fprintf(stderr, "[sp16-mod] app: audio: SDMA irq %d -> core 2%s\n", irq, ok ? "" : " FAILED");
    }
#endif
}

int audio_open(void)
{
    unsigned rate = RATE;
    unsigned long period = PERIOD, buffer = 2 * PERIOD;
    pthread_attr_t at;
    sdma_irq_to_core2();                                    /* [lowlat] 6.12 only */
    if (main_configure(0, &rate, &period, &buffer) != 0) return -1;   /* [pretest] shared with the reopen */
    fprintf(stderr, "[sp16-mod] app: audio: rate %u period %lu buffer %lu\n", rate, period, buffer);
    abtap_init("ours"); abtap_config(ABT_MAIN, 2, CH, 3, rate, PLAT_PCM_MAIN);   // [abcapture] (S16_LE, interleaved)
    lw_init(&g_ph.lw); lw_init(&g_lp_out.lw); lw_init(&g_lp_in.lw);   /* [audiopass] */
    aux_open(&g_ph, PLAT_PCM_PHONES, 0);                 /* [mixout] PHONES (opened before the loop: its clock) */
    if (g_loop_wanted) { aux_open(&g_lp_out, PLAT_PCM_LOOP, 0); aux_open(&g_lp_in, PLAT_PCM_LOOP, 1); }
    { const double t = mono(); g_ph.lw.up_at = g_lp_out.lw.up_at = g_lp_in.lw.up_at = t; }   /* [audiopass] a loss soon after start is quick */
    g_run = 1;
    g_opened = 1;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 * 1024);
    pthread_create(&g_thr, &at, loop, NULL);                /* [pretest] policy / cores: thread_role("audio") inside */
    g_watch_run = 1;
    pthread_attr_setstacksize(&at, 64 * 1024);
    pthread_create(&g_watch, &at, watch_loop, NULL);
    pthread_attr_destroy(&at);
    return 0;
}

void audio_close(void)
{
    if (!g_opened) return;                                  /* [pretest] g_pcm is NULL while a reopen waits */
    abtap_stop();                                           // [abcapture] a running take closes its files
    g_on = 0;
    g_run = 0;
    pthread_join(g_thr, NULL);
    g_watch_run = 0;
    pthread_join(g_watch, NULL);
    if (g_pcm) snd_pcm_close(g_pcm);
    g_pcm_raw.fd = -1;                                      /* [rawpcm] */
    if (g_ph.pcm) snd_pcm_close(g_ph.pcm);                  /* [mixout] */
    if (g_lp_out.pcm) snd_pcm_close(g_lp_out.pcm);
    if (g_lp_in.pcm) snd_pcm_close(g_lp_in.pcm);
    memset(&g_ph, 0, sizeof g_ph); memset(&g_lp_out, 0, sizeof g_lp_out); memset(&g_lp_in, 0, sizeof g_lp_in);
    g_pcm = NULL;
    g_opened = 0;
}

/* ---------------------------------------------------------------- [sampling] audio input
 * Stock (emulator shim log of the stock app, 1.60): LINE IN = capture on hw:ak4452audio,0, 2 ch FLOAT_LE, 44.1 kHz,
 * period 64, buffer 128. Stock links both capture PCMs to the main out (snd_pcm_link) and reads them on helper threads
 * thread, and hw:ak4452audio,0 = LINE IN is UNVERIFIED on the unit (stock routes it to input ch 0/1; unit test step).
 * (hw:ak4452audio,1 = the analog filter return: never opened here.) Our capture thread reads 64-frame periods into a
 * single-producer / single-consumer ring of stereo frames; the engine's audio thread pulls one block per period
 * (audio_capture_pull). Both PCMs run on the codec clock, so the ring only holds the start-up offset; the reader
 * drops what exceeds CAP_LATENCY frames (stale input) and pads an underrun with silence.
 * Test builds (EXTRA_DEFS=-DSP16_TEST_FAKE_INPUT=1): the emulator's capture PCM is ALSA "null" (silence), so the
 * thread replaces what it read with a synthetic input (120 BPM: a decaying 55 Hz "kick" on every beat + a 440 Hz tone
 * on the off-beat, -12 dBFS peaks) to exercise metering, threshold, monitoring and recording. */
#define CAP_RING 2048                        /* frames, power of two ([optaudio] was 8192: it runs through 64 KB of the L2;
                                              * at most CAP_LATENCY .. 2 periods + a block = 576 frames are ever kept) */
#define CAP_LATENCY 256                      /* frames kept at most between capture and the audio thread */
static snd_pcm_t *g_cap;
static rawpcm_t g_cap_raw = { -1, 0, 0 };                    /* [rawpcm] */
static pthread_t g_cap_thr;
static volatile int g_cap_run;
static float g_ring[CAP_RING * 2];
static unsigned g_wr, g_rd;                  /* free-running frame counters (atomics) */
static volatile long g_cap_xruns, g_cap_frames;

static int g_cap_fmt = 14;                   /* [integrate] ALSA format the capture took (FLOAT_LE, S32, S24, S16) */
static int cap_configure(int quiet, unsigned *rate_out, unsigned long *period_out, unsigned long *buffer_out);   /* [pretest] */
static void *cap_loop(void *arg)
{
    static float buf[PERIOD * 2];
    static union { float f[PERIOD * 2]; int32_t i[PERIOD * 2]; int16_t s[PERIOD * 2]; } raw;
    const int cp = SUB_BLOCK();                             /* [lowlat] the capture period (64; 32 / 48 in low latency) */
#ifdef SP16_TEST_FAKE_INPUT
    unsigned long t = 0;
#endif
    (void)arg;
    thread_role("capture");                                 /* [pretest] */
    while (g_cap_run) {
        long r = pcm_read(g_cap, &g_cap_raw, &raw, (unsigned long)cp);  /* [rawpcm] one ioctl */
        unsigned w, rd, i;
#ifdef SP16_TEST_AUDIO_FAULT
        if (g_cap_reopens == 0 && g_cap_frames >= (long)SP16_TEST_AUDIO_FAULT * PERIOD && g_cap_frames < (long)SP16_TEST_AUDIO_FAULT * PERIOD + PERIOD) r = -77;   /* [pretest] test build */
#endif
        if (r < 0) {
            g_cap_xruns++;
            if (pcm_recover(g_cap, &g_cap_raw, (int)r) < 0) {   /* [pretest] was: log + break (capture gone): reopen */
                int wait = 100, tries = 0, slept;
                fprintf(stderr, "[sp16-mod] app: capture: %s: reopening with backoff 0.1..2 s\n", snd_strerror((int)r));
                snd_pcm_close(g_cap);
                g_cap = NULL; g_cap_raw.fd = -1;            /* [rawpcm] */
                while (g_cap_run) {
                    for (slept = 0; slept < wait && g_cap_run; slept += 10) sleep_ms(10);
                    if (!g_cap_run) break;
                    tries++;
                    if (cap_configure(1, NULL, NULL, NULL) == 0) break;
                    wait = wait * 2 > 2000 ? 2000 : wait * 2;
                }
                if (!g_cap) break;
                g_cap_reopens++;
                g_cap_frames += PERIOD;                     /* (moves the test fault past its window) */
                fprintf(stderr, "[sp16-mod] app: capture: reopened after %d tries (reopens %ld)\n", tries, g_cap_reopens);
            }
            continue;
        }
        abtap_feed(ABT_INPUT, &raw, r);                     // [abcapture] LINE IN as read
        for (i = 0; i < 2 * (unsigned)r; i++) {   /* [integrate] the device's format -> float (as aux_read) */
            if (g_cap_fmt == 14) buf[i] = raw.f[i];
            else if (g_cap_fmt == 10) buf[i] = (float)raw.i[i] / 2147483648.0f;
            else if (g_cap_fmt == 6) buf[i] = (float)((int32_t)((uint32_t)raw.i[i] << 8) >> 8) / 8388608.0f;
            else buf[i] = (float)raw.s[i] / 32768.0f;
        }
#ifdef SP16_TEST_FAKE_INPUT
        for (i = 0; i < (unsigned)r; i++, t++) {
            const unsigned long beat = 22050, k = t % beat;          /* 120 BPM at 44.1 kHz */
            const float kick = (float)k < 6000.f ? sinf(2.f * (float)M_PI * 55.f * (float)k / RATE) * expf(-(float)k / 2500.f) : 0.f;
            const unsigned long h = (t + beat / 2) % beat;
            const float tone = (float)h < 5000.f ? sinf(2.f * (float)M_PI * 440.f * (float)h / RATE) * expf(-(float)h / 1800.f) : 0.f;
            buf[2 * i] = 0.25f * kick + 0.12f * tone;
            buf[2 * i + 1] = 0.25f * kick - 0.12f * tone;
        }
#endif
        w = __atomic_load_n(&g_wr, __ATOMIC_RELAXED);
        rd = __atomic_load_n(&g_rd, __ATOMIC_ACQUIRE);
        for (i = 0; i < (unsigned)r && w - rd < CAP_RING; i++, w++) {   /* full: the newest frames are dropped */
            g_ring[(w & (CAP_RING - 1)) * 2] = buf[2 * i];
            g_ring[(w & (CAP_RING - 1)) * 2 + 1] = buf[2 * i + 1];
        }
        __atomic_store_n(&g_wr, w, __ATOMIC_RELEASE);
        g_cap_frames += r;
    }
    return NULL;
}

/* [pretest] open + configure the capture (FLOAT_LE first as stock, then S32 / S24 / S16); 0 = ok. quiet: no log */
static int cap_configure(int quiet, unsigned *rate_out, unsigned long *period_out, unsigned long *buffer_out)
{
    snd_pcm_hw_params_t *p;
    unsigned rate = RATE;
    unsigned long period = PERIOD, buffer = 2 * PERIOD;
    int dir = 0, e;
    snd_pcm_t *pcm = NULL;
    if ((e = snd_pcm_open(&pcm, PLAT_PCM_LINE_IN, 1, 0)) < 0) { if (!quiet) fprintf(stderr, "[sp16-mod] app: capture open: %s\n", snd_strerror(e)); return -1; }
    {   /* [integrate] FLOAT_LE first as stock, then S32 / S24 / S16 like the PHONES stream (the unit's codec: S24_LE) */
        static const int fmts[4] = { 14, 10, 6, 2 };
        int k;
        e = -1;
        for (k = PLAT_AUDIO_AUX_FMT_FIRST; k < 4 && e < 0; k++) {   /* [ember16-612] 6.12: from S24_LE */
            rate = RATE; period = (unsigned long)SUB_BLOCK(); dir = 0;
            buffer = period < PERIOD ? 4 * period : 2 * period;   /* [lowlat] a small period: 4 of them (room, not delay: the
                                                                 * thread drains each period; 2 x 32 = one late wake-up away from an overrun) */
            snd_pcm_hw_params_malloc(&p);
            snd_pcm_hw_params_any(pcm, p);
            snd_pcm_hw_params_set_access(pcm, p, 3);              /* RW_INTERLEAVED */
            if (snd_pcm_hw_params_set_format(pcm, p, fmts[k]) < 0) { snd_pcm_hw_params_free(p); continue; }
            snd_pcm_hw_params_set_channels(pcm, p, 2);
            snd_pcm_hw_params_set_rate_near(pcm, p, &rate, &dir);
            snd_pcm_hw_params_set_period_size_near(pcm, p, &period, &dir);
            snd_pcm_hw_params_set_buffer_size_near(pcm, p, &buffer);
            e = snd_pcm_hw_params(pcm, p);
            snd_pcm_hw_params_free(p);
            if (e >= 0) { g_cap_fmt = fmts[k]; abtap_config(ABT_INPUT, g_cap_fmt, 2, 3, rate, PLAT_PCM_LINE_IN); }   // [abcapture]
        }
    }
    if (e < 0) { if (!quiet) fprintf(stderr, "[sp16-mod] app: capture hw_params: %s\n", snd_strerror(e)); snd_pcm_close(pcm); return -1; }
    snd_pcm_prepare(pcm);
    snd_pcm_start(pcm);
    raw_attach(&g_cap_raw, pcm, PLAT_PCM_LINE_IN);          /* [rawpcm] */
    g_cap = pcm;
    if (rate_out) *rate_out = rate;
    if (period_out) *period_out = period;
    if (buffer_out) *buffer_out = buffer;
    return 0;
}

static volatile int g_cap_opened;            /* [pretest] g_cap is NULL while the capture thread reopens it */
int audio_capture_open(void)
{
    unsigned rate = RATE;
    unsigned long period = PERIOD, buffer = 2 * PERIOD;
    pthread_attr_t at;
    if (g_cap_opened) return 0;
    if (cap_configure(0, &rate, &period, &buffer) != 0) return -1;
    fprintf(stderr, "[sp16-mod] app: capture: " PLAT_PCM_LINE_IN " fmt %d rate %u period %lu buffer %lu%s\n", g_cap_fmt, rate, period, buffer,
#ifdef SP16_TEST_FAKE_INPUT
            " (TEST BUILD: synthetic input)"
#else
            ""
#endif
            );
    g_cap_run = 1;
    g_cap_opened = 1;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 128 * 1024);
    pthread_create(&g_cap_thr, &at, cap_loop, NULL);        /* [pretest] policy / cores: thread_role("capture") inside */
    pthread_attr_destroy(&at);
    return 0;
}

int audio_capture_ok(void) { return g_cap_opened; }
long audio_capture_xruns(void) { return g_cap_xruns; }

static int g_primed;                         /* audio thread only */
static volatile long g_cap_pads, g_cap_drops;
long audio_capture_glitches(void) { return g_cap_pads + g_cap_drops; }

int audio_capture_pull(float *l, float *r, int n)
{
    unsigned w = __atomic_load_n(&g_wr, __ATOMIC_ACQUIRE), rd = __atomic_load_n(&g_rd, __ATOMIC_RELAXED);
    int i, got = 0;
    if (!g_primed) {                         /* wait for 2 periods queued: thread jitter must not punch holes */
        /* [buffer128] only at a period's first piece: primed at a later one the ring kept 64 frames more than
         * roundTripFrames counts (LIVE SAMPLING 1.5 ms late, or not, by luck of the start) */
        if (g_sub_at != 0 || w - rd < (unsigned)(g_period + SUB_BLOCK())) {     /* [lowlat] one capture period over the pull */ for (i = 0; i < n; i++) l[i] = r[i] = 0.0f; return 0; }   /* [unitfix] a larger period pulls in bursts */
        g_primed = 1;
    }
    { const unsigned lat = CAP_LATENCY > 2 * g_period + SUB_BLOCK() ? CAP_LATENCY : (unsigned)(2 * g_period + SUB_BLOCK());   /* [unitfix] */
      if (w - rd > lat + (unsigned)n) { g_cap_drops++; rd = w - lat; } }   /* stale input: bound the latency */
#if DACCONV_NEON
    for (i = 0; i + 4 <= n && w - rd >= 4 && (rd & (CAP_RING - 1)) + 4 <= CAP_RING; i += 4, rd += 4, got += 4) {   /* [optaudio] */
        const float32x4x2_t v = vld2q_f32(g_ring + (rd & (CAP_RING - 1)) * 2);
        vst1q_f32(l + i, v.val[0]); vst1q_f32(r + i, v.val[1]);
    }
#else
    i = 0;
#endif
    for (; i < n; i++) {
        if (rd != w) { l[i] = g_ring[(rd & (CAP_RING - 1)) * 2]; r[i] = g_ring[(rd & (CAP_RING - 1)) * 2 + 1]; rd++; got++; }
        else l[i] = r[i] = 0.0f;
    }
    if (got < n) { g_cap_pads++; g_primed = 0; }   /* underrun: silence-padded, re-prime */
    __atomic_store_n(&g_rd, rd, __ATOMIC_RELEASE);
    return got;
}

void audio_capture_close(void)
{
    if (!g_cap_opened) return;                               /* [pretest] */
    g_cap_run = 0;
    pthread_join(g_cap_thr, NULL);
    if (g_cap) snd_pcm_close(g_cap);
    g_cap = NULL; g_cap_raw.fd = -1;                        /* [rawpcm] */
    g_cap_opened = 0;
}
