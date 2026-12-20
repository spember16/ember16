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
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include "sp16.h"
#include "threads.h"                                        /* [pretest] thread roles */
#include "frametime.h"                                      /* [unitfix] the UI's busy tag on an xrun */
#include "loopring.h"                                       /* [unitfix3] the filter return ring + watchdog */
#include "loopwatch.h"                                      /* [audiopass] loop / PHONES restart policy */
#include "auxfill.h"                                        /* [dsffix] PHONES / loop send fill control */
#include "abtap.h"                                          // [abcapture] A/B capture tap (off without the flag file)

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

#define CH 16
#define PERIOD 64                         /* the engine's render block (always 64 frames) */
#define MAXP 256                          /* [unitfix] largest ALSA period (audioPeriod setting) */
#define RATE 44100
/* [unitfix] ALSA period / periods (settings XML audioPeriod 64 / 128 / 256, audioPeriods 2 / 3 / 4; default 64 x 2 as
 * stock). A period of 128 / 256 = 2 / 4 engine renders of 64 per write. */
static int g_period = PERIOD, g_nper = 2;
void audio_set_period(int period, int periods)
{
    g_period = period == 128 || period == 256 ? period : PERIOD;
    g_nper = periods >= 2 && periods <= 4 ? periods : 2;
}
int audio_period(void) { return g_period; }
int audio_periods(void) { return g_nper; }

static snd_pcm_t *g_pcm;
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
                 long buf; int prime; volatile long xr, skips, primes; } aux_pcm_t;   /* [dsffix] buf: the buffer (frames) as set; playback:
                 * underruns recovered in place on the audio thread, periods skipped (no room), silence primes; prime: prime before the next write */   /* [audiopass] err: the error that lost it (audio thread, before ok = 0); lw: restart policy */   /* [unitfix3] fresh: (re)opened, the audio thread primes / resets */   /* fmt: ALSA format id actually set */
static aux_pcm_t g_ph, g_lp_out, g_lp_in;
static volatile long g_aux_err;
void audio_set_aux(audio_aux_fn fn, void *ctx) { g_aux_ctx = ctx; __atomic_store_n(&g_aux, fn, __ATOMIC_RELEASE); }
static audio_outs_fn g_outs;                                /* [testerfix] OUT 3-8 */
static volatile long g_outs_blocks;                         /* [testerfix] blocks that wrote slots 0-11 (alive line) */
static volatile float g_outs_pk[3];                         /* [testerfix] peak per pair OUT 3-4 / 5-6 / 7-8 */
static void *g_outs_ctx;
void audio_set_outs(audio_outs_fn fn, void *ctx) { g_outs_ctx = ctx; __atomic_store_n(&g_outs, fn, __ATOMIC_RELEASE); }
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
    a->name = name; a->capture = capture;
    if ((e = snd_pcm_open(&a->pcm, name, capture ? 1 : 0, 1)) < 0) { fprintf(stderr, "[sp16-mod] app: audio: %s open: %s\n", name, snd_strerror(e)); a->pcm = NULL; return -1; }
    for (i = 0; i < 4; i++) {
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
    }
    if (i == 4) { fprintf(stderr, "[sp16-mod] app: audio: %s: no format\n", name); snd_pcm_close(a->pcm); a->pcm = NULL; return -1; }
    snd_pcm_prepare(a->pcm);
    /* [unitfix3] a capture is NOT started here: started at open it overran before the audio thread's first read; the
     * first non-blocking readi on the audio thread starts it (ALSA starts a prepared capture on read) */
    a->fresh = 1;
    a->prime = 1;                                           /* [dsffix] */
    a->want = 1;                                            /* [pretest] opened once: worth reopening if it is lost */
    __atomic_store_n(&a->ok, 1, __ATOMIC_RELEASE);
    fprintf(stderr, "[sp16-mod] app: audio: %s %s fmt %d rate %u period %lu buffer %lu\n", name, capture ? "capture" : "playback", a->fmt, rate, period, buffer);   /* [audiopass] + buffer */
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
    if (a != &g_lp_out && snd_pcm_recover(a->pcm, (int)w, 1) >= 0) return;   /* PHONES: as before */
    a->err = w; a->lost = 1; __atomic_store_n(&a->ok, 0, __ATOMIC_RELEASE);   /* [pretest] the watch thread reopens it */
}

/* [r3fix] DAC words like stock (hardware A/B round 3, E1-E3): round x * 2^31 (exact scale, was trunc x 2147483520),
 * past full scale -> +-0x7fffffff, exactly -1.0 -> -0x80000000 (stock's word). S24 (PHONES): round x * 2^23, clipped
 * to -8388608 / +8388607. The word-domain value goes in (MAIN's negation already applied). */
/* [opt] round to nearest, ties to even = lrint in the default rounding mode, inline (lrint was a libm call per sample
 * per DAC slot: ~4 % of the audio thread). |y| < 2^31. Bit-identical to lrint (tools/dacround_test.c checks every
 * float in range). */
static inline int32_t rne32(double y)
{
    int32_t t = (int32_t)y;                                /* toward zero */
    const double f = y - (double)t;                        /* exact: y has at most 24 significant bits */
    if (f > 0.5) t++;
    else if (f < -0.5) t--;
    else if (f == 0.5) t += t & 1;
    else if (f == -0.5) t -= t & 1;
    return t;
}
static inline int32_t dac_s32(float x)
{
    if (x >= 1.0f) return 0x7fffffff;
    if (x < -1.0f) return -0x7fffffff;
    return rne32((double)x * 2147483648.0);
}
static inline int32_t dac_s24(float x)
{
    double y = (double)x * 8388608.0;
    if (!(y < 8388608.0)) return 8388607;                  /* also +Inf; lrint would clip the same way below */
    if (!(y > -8388609.0)) return -8388608;
    {
        const int32_t v = rne32(y);
        return v > 8388607 ? 8388607 : v < -8388608 ? -8388608 : v;
    }
}

static void aux_write(aux_pcm_t *a, const float *l, const float *r, int n, float sign)
{
    static union { float f[MAXP * 2]; int32_t i[MAXP * 2]; int16_t s[MAXP * 2]; } b;
    static const int32_t z[AF_TARGET * MAXP * 2];            /* [dsffix] silence (all formats: zero bits) */
    int i, pre;
    long w, av;
    if (!__atomic_load_n(&a->ok, __ATOMIC_ACQUIRE)) return;
    av = snd_pcm_avail_update(a->pcm);
    if (av == -32) { a->xr++; if (snd_pcm_prepare(a->pcm) < 0) { aux_fail(a, av); return; } av = a->buf; a->prime = 1; }   /* [dsffix] */
    else if (av < 0) { aux_fail(a, av); return; }
    pre = af_plan(a->buf - av, a->buf, n, a->prime);
    if (pre < 0) { a->skips++; return; }
    a->prime = 0;
    if (pre > 0) {
        a->primes++;
        if ((w = snd_pcm_writei(a->pcm, z, (unsigned long)pre)) < 0 && w != -11) { aux_fail(a, w); return; }
    }
    for (i = 0; i < n; i++) {
        float x = l[i] < -1.f ? -1.f : l[i] > 1.f ? 1.f : l[i], y = r[i] < -1.f ? -1.f : r[i] > 1.f ? 1.f : r[i];
        x *= sign; y *= sign;
        if (a->fmt == 14) { b.f[2 * i] = x; b.f[2 * i + 1] = y; }
        else if (a->fmt == 10) { b.i[2 * i] = dac_s32(x); b.i[2 * i + 1] = dac_s32(y); }
        else if (a->fmt == 6) { b.i[2 * i] = dac_s24(x); b.i[2 * i + 1] = dac_s24(y); }
        else { b.s[2 * i] = (int16_t)(x * 32767.0f); b.s[2 * i + 1] = (int16_t)(y * 32767.0f); }
    }
    w = snd_pcm_writei(a->pcm, &b, (unsigned long)n);
#ifdef SP16_TEST_AUDIO_FAULT
    if (a == &g_ph && g_blocks == SP16_TEST_AUDIO_FAULT + 1000) w = -77;   /* [pretest] test build: PHONES lost once */
#endif
    abtap_feed(abtap_id(a->name, a->capture), &b, w);       // [abcapture] the bytes written (w <= 0: ignored)
    if (w == -11) { a->skips++; return; }                   /* -EAGAIN: full, drop this period */
    if (w == -32) { a->xr++; if (snd_pcm_prepare(a->pcm) < 0) aux_fail(a, w); else a->prime = 1; return; }   /* [dsffix] re-primed next period */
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
    if (a->fresh) { a->fresh = 0; lr_reset(&g_lr); }
    for (k = 0; k < 8; k++) {
        long got = snd_pcm_readi(a->pcm, &b, (unsigned long)MAXP);
        if (got == -11) break;
        if (got < 0) { g_aux_err++; a->err = got; a->lost = 1; __atomic_store_n(&a->ok, 0, __ATOMIC_RELEASE); break; }
        abtap_feed(ABT_RETURN, &b, got);                    // [abcapture] the filter return as read
        for (i = 0; i < got; i++) {
            if (a->fmt == 14) { tl[i] = b.f[2 * i]; tr[i] = b.f[2 * i + 1]; }
            else if (a->fmt == 10) { tl[i] = b.i[2 * i] / 2147483648.0f; tr[i] = b.i[2 * i + 1] / 2147483648.0f; }
            else if (a->fmt == 6) { tl[i] = (float)((int32_t)((uint32_t)b.i[2 * i] << 8) >> 8) / 8388608.0f; tr[i] = (float)((int32_t)((uint32_t)b.i[2 * i + 1] << 8) >> 8) / 8388608.0f; }
            else { tl[i] = b.s[2 * i] / 32768.0f; tr[i] = b.s[2 * i + 1] / 32768.0f; }
        }
        lr_push(&g_lr, tl, tr, (int)got);
        if (got < MAXP) break;
    }
    live = lr_pop(&g_lr, l, r, n, n, sendHot);
    for (i = 0; i < n; i++) { const float x = l[i] < 0 ? -l[i] : l[i], y = r[i] < 0 ? -r[i] : r[i]; if (x > pk) pk = x; if (y > pk) pk = y; }
    if (pk > g_loop_ret_pk) g_loop_ret_pk = pk;
    if (pk > g_dsf_pk[3]) g_dsf_pk[3] = pk;              /* [dsfprobe] */
    return live;
}
void audio_set_tone(int on, float freq, float level) { g_on = on; g_freq = freq; g_level = level; }
void audio_set_renderer(audio_render_fn fn, void *ctx) { g_render_ctx = ctx; __atomic_store_n(&g_render, fn, __ATOMIC_RELEASE); }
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
    if ((e = snd_pcm_open(&pcm, "hw:ak4458audio,0", 0, 0)) < 0) { if (!quiet) fprintf(stderr, "[sp16-mod] app: pcm open: %s\n", snd_strerror(e)); g_main_err = e; return -1; }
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
    snd_pcm_prepare(pcm);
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
    g_pcm = NULL;
    while (g_run) {
        int slept;
        for (slept = 0; slept < wait && g_run; slept += 10) sleep_ms(10);
        if (!g_run) break;
        g_main_tries++;
        if (main_configure(1, NULL, NULL, NULL) == 0) {
            int k;
            for (k = 0; k < g_nper; k++) snd_pcm_writei(g_pcm, zero, (unsigned long)g_period);   /* re-prime: the buffer full of silence */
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
        if (!a->inplace) { if (a->pcm) snd_pcm_close(a->pcm); a->pcm = NULL; }
        if (log) fprintf(stderr, "[sp16-mod] app: audio: %s %s lost (%s): %s in %d ms%s\n", a->name, dir, snd_strerror((int)a->err),
                         a->inplace ? "xrun, restart in place" : "close + reopen", a->lw.wait_ms,
                         a->lw.parked ? " - PARKED after quick losses in a row: one try per 30 s, the engine plays the dry path meanwhile"
                                      : a->lw.quick > 1 ? " (quick loss in a row, backoff doubling)" : "");
        return;
    }
    if (!lw_due(&a->lw, now)) return;
    if (a->inplace) {
        if (snd_pcm_recover(a->pcm, (int)a->err, 1) >= 0) {
            a->reopens++;
            a->lost = 0; a->fresh = 1; a->prime = 1;        /* the audio thread primes (playback) / starts on read (capture) */
            lw_up(&a->lw, now, 1);
            __atomic_store_n(&a->ok, 1, __ATOMIC_RELEASE);
            if (a->lw.quick <= LW_LOGN || a->lw.parked) fprintf(stderr, "[sp16-mod] app: audio: %s %s restarted in place (restarts %ld)\n", a->name, dir, a->lw.restarts);
            return;
        }
        snd_pcm_close(a->pcm); a->pcm = NULL; a->inplace = 0;   /* recover refused: reopen now */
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
static volatile long g_slow_flt, g_nan, g_ev_dropped, g_peak_us;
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
void audio_stage(int st)                         /* audio thread: the time since the last mark belongs to stage st */
{
    double now;
    if (!g_cur || st < 0 || st >= AUDIO_STAGES) return;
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
        g_cur->help_us = us16(hmax * 1e-6); g_cur->steals = (uint8_t)(steals > 255 ? 255 : steals);
        g_cur->help_flt = (uint8_t)(help_faults > 255 ? 255 : help_faults < 0 ? 0 : help_faults);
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
            for (k = 0; k < AUDIO_STAGES; k++) n += snprintf(b + n, sizeof b - (size_t)n, " %s %u", kStageName[k], w->stage_us[k]);
            if (w->worst_voice_us || w->worst_fx_us)
                n += snprintf(b + n, sizeof b - (size_t)n, "; costliest voice track %d %u us, FX track %d %u us", w->worst_track + 1, w->worst_voice_us, w->worst_fx_track + 1, w->worst_fx_us);
            n += snprintf(b + n, sizeof b - (size_t)n, "%s", w->playing ? " (playing)" : " (stopped)");
        }
    }
    fprintf(stderr, "%s\n", b);
}
/* the 'audio:' line of the alive log (UI thread), counters since the last call */
int audio_stats_line(char *buf, int len)
{
    static long ph[4], pn, pf, pnan, pdrop;
    long h[4], hn = g_hist_n, f = g_slow_flt, nn = g_nan, dr = g_ev_dropped, pk = g_peak_us;
    int i;
    for (i = 0; i < 4; i++) h[i] = g_hist[i];
    g_peak_us = 0;
    i = snprintf(buf, (size_t)len, "audio: period %d x %d, playing blocks %ld: render > 50 %% %ld, > 100 %% %ld, > 200 %% %ld, worst %ld us; faults in slow blocks %ld, NaN/Inf flushed %ld, xrun reports dropped %ld",
                 g_period, g_nper, hn - pn, h[0] - ph[0], h[1] - ph[1], h[2] - ph[2], pk, f - pf, nn - pnan, dr - pdrop);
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
            fprintf(stderr, "[sp16-mod] app: audio: main out hw:ak4458audio,0 lost (%s): reopening with backoff 0.1..2 s\n", snd_strerror((int)g_main_err));
        if (g_main_reopens != reopened)
            fprintf(stderr, "[sp16-mod] app: audio: main out reopened after %ld tries (reopens %ld)\n", g_main_tries, g_main_reopens);
        lost = g_main_lost; reopened = g_main_reopens; down = d;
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
    t_a = mono(); c0 = thread_cpu();
    while (g_run) {
        int i, sub;
        long r;
        const int np = g_period;
        float target = g_on ? g_level : 0.0f, inc = (float)(2 * M_PI * g_freq / RATE);
        audio_render_fn render = __atomic_load_n(&g_render, __ATOMIC_ACQUIRE);
        blkrec_t *rec = &g_rec[g_rec_n % NREC];
        memset(rec, 0, sizeof *rec);
        rec->playing = (uint8_t)g_playing_now;
        g_cur = rec;
#ifdef SP16_TEST_FAULTS
        g_fl_last = ru0.ru_minflt + ru0.ru_majflt; g_fl_blk = 0;   /* [audiopass] ru0 = the end of the last block */
#endif
        memset(buf, 0, sizeof(int16_t) * (size_t)(np * CH));
        if (render) {                                           /* the engine renders main L/R as floats, 64 at a time */
            audio_aux_fn aux = __atomic_load_n(&g_aux, __ATOMIC_ACQUIRE);
            if (g_lp_in.want || g_lp_out.want) {                /* [unitfix3] filter return through the ring + watchdog */
                const int live = loop_read(rtL, rtR, np, send_hot) && __atomic_load_n(&g_lp_out.ok, __ATOMIC_ACQUIRE);
                if (g_loop_live && !live) g_loop_falls++;
                __atomic_store_n(&g_loop_live, live, __ATOMIC_RELEASE);
            }
            else { memset(rtL, 0, sizeof rtL); memset(rtR, 0, sizeof rtR); }
            audio_outs_fn ofn = __atomic_load_n(&g_outs, __ATOMIC_ACQUIRE);   /* [testerfix] */
            outs_on = 0;
            for (sub = 0; sub < np; sub += PERIOD) {
                g_stage_t = mono();
                render(g_render_ctx, L + sub, R + sub, PERIOD);
                if (aux) aux(g_aux_ctx, L + sub, R + sub, rtL + sub, rtR + sub, phL + sub, phR + sub, sdL + sub, sdR + sub, PERIOD);
                if (ofn) {
                    float *const op[6] = { oc[0] + sub, oc[1] + sub, oc[2] + sub, oc[3] + sub, oc[4] + sub, oc[5] + sub };
                    if (ofn(g_outs_ctx, op, PERIOD)) outs_on = 1;
                    else { int c; for (c = 0; c < 6; c++) memset(op[c], 0, sizeof(float) * PERIOD); }
                }
            }
            if (__atomic_load_n(&g_fade_req, __ATOMIC_ACQUIRE)) {   /* [grainpower] standby ramp, then zeros */
                fade_block(L, R, phL, phR, sdL, sdR, np);
                outs_on = 0;                                    /* [testerfix] OUT 3-8 cut (standby only) */
            }
            {   /* [unitfix3] OVER lamp: the main out's peak (before the clip) */
                float pk = 0.0f;
                for (i = 0; i < np; i++) { const float x = L[i] < 0 ? -L[i] : L[i], y = R[i] < 0 ? -R[i] : R[i]; if (x > pk) pk = x; if (y > pk) pk = y; }
                if (pk > g_over_pk) g_over_pk = pk;
                if (pk > g_dsf_pk[0]) g_dsf_pk[0] = pk;          /* [dsfprobe] */
                main_pk = pk;
            }
            for (i = 0; i < np; i++) {   /* like stock: one 32-bit sample per side over two 16-bit slots, high word first */
                float l = L[i], r2 = R[i];
                int32_t a, b;
                /* [unitfix] NaN / Inf never reach the DAC (they would also stick in the int conversion): flushed, counted */
                if (!(l > -1e30f && l < 1e30f)) { l = 0.0f; g_nan++; }
                if (!(r2 > -1e30f && r2 < 1e30f)) { r2 = 0.0f; g_nan++; }
                /* [fixes] negated like stock: stock's MAIN carries the sample inverted (emulator 2026-11-26, mastress
                 * track 2 = RS Tonal Hit 009, no pitch / stretch: stock vs source -0.998, ours before +0.998, ours now vs
                 * by a per-channel float before the hi/lo word split; whether the other DAC slots are inverted too is
                 * UNVERIFIED (the capture only had the hit on MAIN). Our engine stays +sample (exports, resampling). */
                a = dac_s32(-l); b = dac_s32(-r2);
                buf[i * CH + 12] = (int16_t)(a >> 16); buf[i * CH + 13] = (int16_t)(a & 0xffff);
                buf[i * CH + 14] = (int16_t)(b >> 16); buf[i * CH + 15] = (int16_t)(b & 0xffff);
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
        t_r = mono();
        r = snd_pcm_writei(g_pcm, buf, (unsigned long)np);
#ifdef SP16_TEST_AUDIO_FAULT
        if (g_blocks == SP16_TEST_AUDIO_FAULT && g_main_lost == 0) r = -77;   /* [pretest] test build: -EBADFD once */
#endif
        abtap_feed(ABT_MAIN, buf, r);                       // [abcapture] the exact 16-slot frames written (r <= 0: ignored)
        t_w = mono();
        getrusage(RUSAGE_THREAD, &ru1);
        rec->blk = (uint32_t)(g_blocks + 1);
        rec->render_us = us16(t_r - t_a);
        rec->write_us = us16(t_w - t_r);
        c1 = thread_cpu();                           /* rusage times can be jiffy-grained on the unit's 3.0 kernel */
        rec->cpu_us = us16(c1 - c0);
        c0 = c1;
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
        }
        if (rec->render_us > g_peak_us) g_peak_us = rec->render_us;
        if (r < 0) {
            g_xruns++;
            rec_xrun(r);                                     /* [unitfix] the last 16 blocks to the watch thread */
            if (snd_pcm_recover(g_pcm, (int)r, 1) < 0) main_reopen(r);   /* [pretest] was: log + break (audio gone) */
            else {
                /* [unitfix2] the unit (run 3): one 6 ms block was followed by 4-5 more XRUNs two blocks apart. After
                 * recover the stream restarts on the first write (no sw params: start threshold 1) with ONE period
                 * queued, so every later block had no margin. Re-prime: silence for the other period(s), then this block again
                 * (it was dropped), so the buffer holds both periods as in normal running. */
                static int16_t zero[MAXP * CH];
                int k, ok = 1;
                for (k = 1; k < g_nper && ok; k++) ok = snd_pcm_writei(g_pcm, zero, (unsigned long)np) >= 0;
                if (ok && snd_pcm_writei(g_pcm, buf, (unsigned long)np) >= 0) { g_blocks++; abtap_feed(ABT_MAIN, buf, np); }   // [abcapture]
            }
        } else g_blocks++;
        if (render && __atomic_load_n(&g_aux, __ATOMIC_ACQUIRE)) {  /* [mixout] after main: never delays it */
            aux_write(&g_ph, phL, phR, np, -1.0f);   /* [integrate] PHONES inverted like MAIN (fixes 7cbf000): same sign
                                                      * on both (stock's PHONES stream is silent in the emulator: its
                                                      * own sign UNVERIFIED, unit test) */
            loop_write(sdL, sdR, np);                        /* [unitfix3] primed after a (re)open */
            {   /* [unitfix3] did this period's send carry signal (the dead-return check of the next period). [dsfprobe] or
                 * MAIN: in MASTER the filter is fed by the MAIN DAC and the loop playback stays silent (mix/Dsf.h) */
                float pk = 0.0f, hp = 0.0f;
                for (i = 0; i < np; i++) { const float x = sdL[i] < 0 ? -sdL[i] : sdL[i], y = sdR[i] < 0 ? -sdR[i] : sdR[i]; if (x > pk) pk = x; if (y > pk) pk = y; }
                for (i = 0; i < np; i++) { const float x = phL[i] < 0 ? -phL[i] : phL[i], y = phR[i] < 0 ? -phR[i] : phR[i]; if (x > hp) hp = x; if (y > hp) hp = y; }
                if (pk > g_dsf_pk[2]) g_dsf_pk[2] = pk;
                if (hp > g_dsf_pk[1]) g_dsf_pk[1] = hp;
                send_hot = pk > 1.0e-4f || main_pk > 1.0e-4f;
                if (pk > g_loop_send_pk) g_loop_send_pk = pk;
                if (pk > g_over_pk) g_over_pk = pk;      /* the level into the filter (after DRIVE) lights OVER too */
            }
        }
        t_a = mono();
    }
    return NULL;
}

int audio_open(void)
{
    unsigned rate = RATE;
    unsigned long period = PERIOD, buffer = 2 * PERIOD;
    pthread_attr_t at;
#ifdef SP16_UNIT_DJS1000
    /* [djs-test] no sound device is opened in the DJS test build: the DJS has no ak4458audio, and its
     * hw:ak4452audio,1 is the MAIN output (on the SP-16 it is the filter loop). The boot menu's mute stays on. */
    (void)rate; (void)period; (void)buffer; (void)at;
    fprintf(stderr, "[djs] audio: off in the DJS test build (no PCM opened; outputs stay muted)\n");
    return -1;
#endif
    if (main_configure(0, &rate, &period, &buffer) != 0) return -1;   /* [pretest] shared with the reopen */
    fprintf(stderr, "[sp16-mod] app: audio: rate %u period %lu buffer %lu\n", rate, period, buffer);
    abtap_init("ours"); abtap_config(ABT_MAIN, 2, CH, 3, rate, "hw:ak4458audio,0");   // [abcapture] (S16_LE, interleaved)
    lw_init(&g_ph.lw); lw_init(&g_lp_out.lw); lw_init(&g_lp_in.lw);   /* [audiopass] */
    aux_open(&g_ph, "hw:ak4452audio,0", 0);                 /* [mixout] PHONES (opened before the loop: its clock) */
    if (g_loop_wanted) { aux_open(&g_lp_out, "hw:ak4452audio,1", 0); aux_open(&g_lp_in, "hw:ak4452audio,1", 1); }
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
#define CAP_RING 8192                        /* frames, power of two */
#define CAP_LATENCY 256                      /* frames kept at most between capture and the audio thread */
static snd_pcm_t *g_cap;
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
#ifdef SP16_TEST_FAKE_INPUT
    unsigned long t = 0;
#endif
    (void)arg;
    thread_role("capture");                                 /* [pretest] */
    while (g_cap_run) {
        long r = snd_pcm_readi(g_cap, &raw, PERIOD);
        unsigned w, rd, i;
#ifdef SP16_TEST_AUDIO_FAULT
        if (g_cap_reopens == 0 && g_cap_frames >= (long)SP16_TEST_AUDIO_FAULT * PERIOD && g_cap_frames < (long)SP16_TEST_AUDIO_FAULT * PERIOD + PERIOD) r = -77;   /* [pretest] test build */
#endif
        if (r < 0) {
            g_cap_xruns++;
            if (snd_pcm_recover(g_cap, (int)r, 1) < 0) {    /* [pretest] was: log + break (capture gone): reopen */
                int wait = 100, tries = 0, slept;
                fprintf(stderr, "[sp16-mod] app: capture: %s: reopening with backoff 0.1..2 s\n", snd_strerror((int)r));
                snd_pcm_close(g_cap);
                g_cap = NULL;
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
    if ((e = snd_pcm_open(&pcm, "hw:ak4452audio,0", 1, 0)) < 0) { if (!quiet) fprintf(stderr, "[sp16-mod] app: capture open: %s\n", snd_strerror(e)); return -1; }
    {   /* [integrate] FLOAT_LE first as stock, then S32 / S24 / S16 like the PHONES stream (the unit's codec: S24_LE) */
        static const int fmts[4] = { 14, 10, 6, 2 };
        int k;
        e = -1;
        for (k = 0; k < 4 && e < 0; k++) {
            rate = RATE; period = PERIOD; buffer = 2 * PERIOD; dir = 0;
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
            if (e >= 0) { g_cap_fmt = fmts[k]; abtap_config(ABT_INPUT, g_cap_fmt, 2, 3, rate, "hw:ak4452audio,0"); }   // [abcapture]
        }
    }
    if (e < 0) { if (!quiet) fprintf(stderr, "[sp16-mod] app: capture hw_params: %s\n", snd_strerror(e)); snd_pcm_close(pcm); return -1; }
    snd_pcm_prepare(pcm);
    snd_pcm_start(pcm);
    g_cap = pcm;
    if (rate_out) *rate_out = rate;
    if (period_out) *period_out = period;
    if (buffer_out) *buffer_out = buffer;
    return 0;
}

static volatile int g_cap_opened;            /* [pretest] g_cap is NULL while the capture thread reopens it */
int audio_capture_open(void)
{
#ifdef SP16_UNIT_DJS1000
    fprintf(stderr, "[djs] audio: LINE IN capture off in the DJS test build\n");
    return -1;
#endif
    unsigned rate = RATE;
    unsigned long period = PERIOD, buffer = 2 * PERIOD;
    pthread_attr_t at;
    if (g_cap_opened) return 0;
    if (cap_configure(0, &rate, &period, &buffer) != 0) return -1;
    fprintf(stderr, "[sp16-mod] app: capture: hw:ak4452audio,0 fmt %d rate %u period %lu buffer %lu%s\n", g_cap_fmt, rate, period, buffer,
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
        if (w - rd < (unsigned)(g_period + PERIOD)) { for (i = 0; i < n; i++) l[i] = r[i] = 0.0f; return 0; }   /* [unitfix] a larger period pulls in bursts */
        g_primed = 1;
    }
    { const unsigned lat = CAP_LATENCY > 2 * g_period + PERIOD ? CAP_LATENCY : (unsigned)(2 * g_period + PERIOD);   /* [unitfix] */
      if (w - rd > lat + (unsigned)n) { g_cap_drops++; rd = w - lat; } }   /* stale input: bound the latency */
    for (i = 0; i < n; i++) {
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
    g_cap = NULL;
    g_cap_opened = 0;
}
