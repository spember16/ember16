/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [abcapture] A/B capture core (see abtap.h). Plain C99 + POSIX, no JUCE, no ALSA: built into our app, into
 * libsp16tap.so (the stock side, LD_PRELOAD) and into the Mac test. */
#define _GNU_SOURCE
#include "plat/plat_storage.h"                  /* [plat] the data / internal / stick paths */
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/resource.h>
#include <sys/syscall.h>
#endif
#include "abtap.h"
#include "plat/plat_audio.h"                       /* [plat] the PCM device names */

#define ABT_VERSION "1"
#define NEV 64                                   /* drop events kept per stream and take */
#define MAXSEC 120

enum { ST_IDLE, ST_ARMED, ST_REC, ST_FIN, ST_WAITSIL, ST_DONE };

typedef struct {
    double peak, sum, sumsq;
    unsigned long long clip, over;
} chstat_t;

typedef struct {
    /* set by abtap_config (open side) */
    volatile int configured, opened, fmt, ch, access;    /* opened: seen by abtap_config; configured: and decodable */
    volatile unsigned rate;
    char dev[40];
    /* ring of stereo frames: MAIN int32 (the DAC word), the others float32; 2 x 32 bits per frame */
    uint32_t *buf;
    unsigned cap;                                /* frames, power of two */
    volatile unsigned w, r;                      /* free-running frame counters (producer: w, writer: r) */
    volatile unsigned drops, ioerr, unsupported;
    struct { unsigned at, n; } ev[NEV];        /* ring of drop events: nev (producer) / evdone (writer) count up */
    volatile unsigned nev, evdone, ev_lost;
    volatile unsigned trig_at;
    /* writer side */
    FILE *f;
    char path[640];
    unsigned long long frames;                   /* written this take (incl. zero-filled gaps) */
    unsigned long long gap_frames;
    unsigned long long target;                   /* frames this take (pre-roll + seconds) */
    unsigned ioerr0, ev0;
    int open_failed;
    unsigned long long write_errors;
    chstat_t st[2];
    double hdr_at;
} stream_t;

static const char *const NAMES[ABT_N] = { "main", "phones", "send", "return", "input" };
static stream_t g_s[ABT_N];
static volatile int g_state = ST_IDLE;
static volatile int g_inited, g_stop_req, g_takes;
static pid_t g_pid;                              /* the process the writer runs in (a forked child has none) */
static volatile unsigned g_sil;                  /* MAIN frames of silence (waiting for silence) */
static pthread_t g_thr;
static pthread_mutex_t g_init_mx = PTHREAD_MUTEX_INITIALIZER;
static char g_who[16] = "app";
static char g_dir[400];                          /* the stick (where the flag file is) */
static char g_take_dir[512];
static int g_take_no;
/* settings (the flag file) */
static int c_seconds = 30, c_takes = 4, c_preroll_ms = 250;
static double c_thr_db = -60.0;
static int32_t g_thr_i = 2147484;                /* -60 dBFS of the int32 full scale */
static time_t g_take_wall;
static double g_take_mono;

static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static int ld(volatile int *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static unsigned ldu(volatile unsigned *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void stu(volatile unsigned *p, unsigned v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static void sti(volatile int *p, int v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

int abtap_state(void) { return ld(&g_state); }
int abtap_takes_done(void) { return ld(&g_takes); }

int abtap_id(const char *name, int capture)
{
    if (!name) return -1;
    if (!strcmp(name, PLAT_PCM_MAIN)) return capture ? -1 : ABT_MAIN;
    if (!strcmp(name, PLAT_PCM_PHONES)) return capture ? ABT_INPUT : ABT_PHONES;   /* = PLAT_PCM_LINE_IN */
    if (!strcmp(name, PLAT_PCM_LOOP)) return capture ? ABT_RETURN : ABT_SEND;
    return -1;
}

static int fmt_width(int fmt) { return fmt == 2 ? 2 : (fmt == 6 || fmt == 10 || fmt == 14) ? 4 : 0; }

void abtap_config(int id, int fmt, int channels, int access, unsigned rate, const char *device)
{
    stream_t *s;
    if (id < 0 || id >= ABT_N) return;
    s = &g_s[id];
    s->fmt = fmt; s->ch = channels; s->access = access; s->rate = rate ? rate : 44100;
    snprintf(s->dev, sizeof s->dev, "%s", device ? device : "?");
    sti(&s->opened, 1);
    sti(&s->configured, fmt_width(fmt) != 0 && channels > 0);
}

void abtap_io_error(int id) { if (id >= 0 && id < ABT_N) g_s[id].ioerr++; }

/* ---------------------------------------------------------------- decode (audio thread) */
static uint32_t u16le(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
void abtap_decode_main(const unsigned char *f, int *l, int *r)
{
    *l = (int32_t)(u16le(f + 24) << 16 | u16le(f + 26));
    *r = (int32_t)(u16le(f + 28) << 16 | u16le(f + 30));
}
static float aux_sample(const unsigned char *p, int fmt)
{
    int32_t v;
    switch (fmt) {
    case 14: { float x; memcpy(&x, p, 4); return x; }
    case 10: memcpy(&v, p, 4); return (float)v / 2147483648.0f;
    case 6: memcpy(&v, p, 4); v = (int32_t)((uint32_t)v << 8) >> 8; return (float)v / 8388608.0f;
    default: return (float)(int16_t)u16le(p) / 32768.0f;
    }
}
static int32_t iabs(int32_t v) { return v < 0 ? (v == INT32_MIN ? INT32_MAX : -v) : v; }

/* one period into the ring (decoded: MAIN = the two int32 DAC words, the others float) */
static void push(stream_t *s, int id, const void *buf, void *const *bufs, long frames)
{
    const int fmt = s->fmt, ch = s->ch, wd = fmt_width(fmt);
    const unsigned w = s->w, r = ldu(&s->r), mask = s->cap - 1;
    long i;
    if (!s->buf || frames <= 0) return;
    if ((unsigned long)(w - r) + (unsigned long)frames > s->cap) {       /* full: drop the period, remember where */
        const unsigned k = s->nev, done = ldu(&s->evdone);
        s->drops += (unsigned)frames;
        if (k != done && s->ev[(k - 1) % NEV].at == w) s->ev[(k - 1) % NEV].n += (unsigned)frames;   /* the same gap grows */
        else if (k - done < NEV) { s->ev[k % NEV].at = w; s->ev[k % NEV].n = (unsigned)frames; stu(&s->nev, k + 1); }
        else s->ev_lost++;
        return;
    }
    if (id == ABT_MAIN) {
        for (i = 0; i < frames; i++) {
            int32_t l, rr;
            if (buf) {
                if (ch * wd != 32) { s->unsupported++; return; }
                abtap_decode_main((const unsigned char *)buf + i * 32, &l, &rr);
            } else if (wd == 2 && ch >= 16) {   /* non-interleaved 16 x S16: slots 12..15 */
                l = (int32_t)((uint32_t)(uint16_t)((int16_t *)bufs[12])[i] << 16 | (uint16_t)((int16_t *)bufs[13])[i]);
                rr = (int32_t)((uint32_t)(uint16_t)((int16_t *)bufs[14])[i] << 16 | (uint16_t)((int16_t *)bufs[15])[i]);
            } else if (wd == 4 && ch == 8) {    /* non-interleaved 8 x 32 bit: channel 6 / 7, native (UNVERIFIED) */
                l = ((int32_t *)bufs[6])[i]; rr = ((int32_t *)bufs[7])[i];
            } else { s->unsupported++; return; }
            s->buf[((w + (unsigned)i) & mask) * 2] = (uint32_t)l;
            s->buf[((w + (unsigned)i) & mask) * 2 + 1] = (uint32_t)rr;
        }
    } else {
        const int c1 = ch >= 2 ? 1 : 0;
        for (i = 0; i < frames; i++) {
            float a, b;
            if (buf) {
                const unsigned char *p = (const unsigned char *)buf + (size_t)i * (size_t)(ch * wd);
                a = aux_sample(p, fmt); b = aux_sample(p + c1 * wd, fmt);
            } else {
                a = aux_sample((const unsigned char *)bufs[0] + i * wd, fmt);
                b = aux_sample((const unsigned char *)bufs[c1] + i * wd, fmt);
            }
            memcpy(&s->buf[((w + (unsigned)i) & mask) * 2], &a, 4);
            memcpy(&s->buf[((w + (unsigned)i) & mask) * 2 + 1], &b, 4);
        }
    }
    stu(&s->w, w + (unsigned)frames);
}

/* MAIN's peak (int32 scale) of one period, interleaved 32-byte frames only (else 0) */
static int32_t main_peak(const stream_t *s, const void *buf, long frames)
{
    long i;
    int32_t pk = 0;
    if (!buf || s->ch * fmt_width(s->fmt) != 32) return 0;
    for (i = 0; i < frames; i++) {
        int32_t l, r;
        abtap_decode_main((const unsigned char *)buf + i * 32, &l, &r);
        if (iabs(l) > pk) pk = iabs(l);
        if (iabs(r) > pk) pk = iabs(r);
    }
    return pk;
}

static void feed(int id, const void *buf, void *const *bufs, long frames)
{
    stream_t *s;
    int st;
    if (id < 0 || id >= ABT_N || frames <= 0) return;
    st = ld(&g_state);
    if (st != ST_ARMED && st != ST_REC && st != ST_WAITSIL) return;   /* idle: one load, nothing else */
    s = &g_s[id];
    if (!ld(&s->configured)) return;
    if (st == ST_WAITSIL) {                      /* after a take: 2 s of MAIN silence re-arms */
        if (id == ABT_MAIN) {
            if (main_peak(s, buf, frames) > g_thr_i) g_sil = 0;
            else if ((g_sil += (unsigned)frames) >= 2 * s->rate) { int e = ST_WAITSIL; __atomic_compare_exchange_n(&g_state, &e, ST_ARMED, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE); }
        }
        return;
    }
    {
        const unsigned w0 = s->w;
        const int trig = id == ABT_MAIN && st == ST_ARMED && main_peak(s, buf, frames) > g_thr_i;
        push(s, id, buf, bufs, frames);
        if (trig) {                                  /* the take starts at this period: mark every stream */
            int k, e = ST_ARMED;
            for (k = 0; k < ABT_N; k++) stu(&g_s[k].trig_at, k == ABT_MAIN ? w0 : ldu(&g_s[k].w));
            __atomic_compare_exchange_n(&g_state, &e, ST_REC, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
        }
    }
}
void abtap_feed(int id, const void *buf, long frames) { if (buf) feed(id, buf, NULL, frames); }
void abtap_feed_n(int id, void *const *bufs, long frames) { if (bufs) feed(id, NULL, bufs, frames); }

/* ---------------------------------------------------------------- writer thread */
static void logline(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logline(const char *fmt, ...)
{
    char p[512];
    FILE *f;
    va_list ap;
    snprintf(p, sizeof p, "%s/sp16capture", g_dir);
    mkdir(p, 0777);
    snprintf(p, sizeof p, "%s/sp16capture/capture.log", g_dir);
    if (!(f = fopen(p, "a"))) return;
    fprintf(f, "%ld %s: ", (long)time(NULL), g_who);
    va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void put32(unsigned char *p, uint32_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
static void wav_header(unsigned char h[44], int is_float, unsigned rate, unsigned long long frames)
{
    const unsigned long long data = frames * 8ULL;
    const uint32_t d = data > 0xffffffd0ULL ? 0xffffffd0u : (uint32_t)data;
    memcpy(h, "RIFF", 4); put32(h + 4, 36 + d); memcpy(h + 8, "WAVEfmt ", 8); put32(h + 16, 16);
    h[20] = (unsigned char)(is_float ? 3 : 1); h[21] = 0; h[22] = 2; h[23] = 0;
    put32(h + 24, rate); put32(h + 28, rate * 8); h[32] = 8; h[33] = 0; h[34] = 32; h[35] = 0;
    memcpy(h + 36, "data", 4); put32(h + 40, d);
}
static void patch_header(stream_t *s, int id)
{
    unsigned char h[44];
    long pos;
    if (!s->f) return;
    fflush(s->f);
    pos = ftell(s->f);
    wav_header(h, id != ABT_MAIN, s->rate, s->frames);
    fseek(s->f, 0, SEEK_SET); fwrite(h, 1, 44, s->f); fseek(s->f, pos, SEEK_SET);
    fflush(s->f);
}

static void stat_add(stream_t *s, int id, const uint32_t *fr, unsigned n)
{
    unsigned i;
    int c;
    for (i = 0; i < n; i++)
        for (c = 0; c < 2; c++) {
            double x;
            chstat_t *t = &s->st[c];
            if (id == ABT_MAIN) x = (double)(int32_t)fr[2 * i + c] / 2147483648.0;
            else { float f; memcpy(&f, &fr[2 * i + c], 4); x = f; }
            const double a = fabs(x);
            if (a > t->peak) t->peak = a;
            t->sum += x; t->sumsq += x * x;
            if (a >= 0.99997) t->clip++;
            if (a > 1.0) t->over++;
        }
}

static void wr(stream_t *s, int id, const uint32_t *fr, unsigned n)
{
    if (!n) return;
    if (!s->f && !s->open_failed) {
        unsigned char h[44];
        snprintf(s->path, sizeof s->path, "%s/%s.wav", g_take_dir, NAMES[id]);
        if (!(s->f = fopen(s->path, "wb"))) { s->open_failed = 1; logline("cannot write %s: %s", s->path, strerror(errno)); return; }
        setvbuf(s->f, NULL, _IOFBF, 64 * 1024);
        wav_header(h, id != ABT_MAIN, s->rate, 0);
        fwrite(h, 1, 44, s->f);
        s->hdr_at = mono();
    }
    if (s->f && fwrite(fr, 8, n, s->f) != n) {
        if (!s->write_errors) logline("write error on %s: %s (stick full?)", s->path, strerror(errno));
        s->write_errors += n;
    }
    stat_add(s, id, fr, n);
    s->frames += n;
}

/* write [r, upto) of the ring, zero frames for each drop gap inside it, until the take's target. A gap at upto may still
 * grow (the producer merges consecutive drops) and is left for later, unless final. */
static void drain(stream_t *s, int id, unsigned upto, int final)
{
    static const uint32_t zeros[2 * 1024];
    const unsigned mask = s->cap - 1;
    unsigned r = s->r;
    while (s->frames < s->target) {
        const unsigned nev = ldu(&s->nev), left = (unsigned)(s->target - s->frames);
        unsigned stop = upto, n;
        if (s->evdone != nev) {
            const unsigned at = s->ev[s->evdone % NEV].at;
            if ((int)(at - r) < 0) { stu(&s->evdone, s->evdone + 1); continue; }   /* before this take */
            if (at == r) {
                unsigned z;
                if (!final && at == upto) break;
                z = s->ev[s->evdone % NEV].n;
                if (z > left) z = left;
                s->gap_frames += z;
                while (z) { const unsigned k = z > 1024 ? 1024 : z; wr(s, id, zeros, k); z -= k; }
                stu(&s->evdone, s->evdone + 1);
                continue;
            }
            if ((int)(at - stop) < 0) stop = at;
        }
        n = stop - r;
        if ((int)n <= 0) break;
        if ((r & mask) + n > s->cap) n = s->cap - (r & mask);
        if (n > left) n = left;
        wr(s, id, s->buf + (size_t)(r & mask) * 2, n);
        r += n;
        stu(&s->r, r);
    }
}

static void json_stream(FILE *f, stream_t *s, int id, int *first)
{
    int c;
    if (!s->frames && !s->opened) return;
    fprintf(f, "%s\n    \"%s\": {\"device\": \"%s\", \"alsa_format\": %d, \"alsa_channels\": %d, \"alsa_access\": %d, \"rate\": %u,"
            " \"file\": \"%s\", \"sample\": \"%s\", \"frames\": %llu, \"seconds\": %.3f, \"dropped_frames\": %llu,"
            " \"drop_events\": %u, \"drop_events_lost\": %u, \"io_errors\": %u, \"unsupported_periods\": %u, \"decodable\": %s,"
            " \"write_errors_frames\": %llu, \"channels\": [",
            *first ? "" : ",", NAMES[id], s->dev, s->fmt, s->ch, s->access, s->rate, s->frames ? strrchr(s->path, '/') + 1 : "",
            id == ABT_MAIN ? "int32 (the DAC word: slots 12+13 / 14+15, high word first)" : "float32",
            s->frames, (double)s->frames / (double)(s->rate ? s->rate : 44100), s->gap_frames,
            s->evdone - s->ev0, s->ev_lost, s->ioerr - s->ioerr0, s->unsupported, s->configured ? "true" : "false", s->write_errors);
    for (c = 0; c < 2; c++) {
        const chstat_t *t = &s->st[c];
        const double n = s->frames ? (double)s->frames : 1.0, rms = sqrt(t->sumsq / n);
        fprintf(f, "%s{\"peak\": %.9f, \"peak_dbfs\": %.2f, \"rms_dbfs\": %.2f, \"dc\": %.9f, \"clipped\": %llu, \"over_1\": %llu}",
                c ? ", " : "", t->peak, t->peak > 0 ? 20 * log10(t->peak) : -999.0, rms > 0 ? 20 * log10(rms) : -999.0,
                t->sum / n, t->clip, t->over);
    }
    fprintf(f, "]}");
    *first = 0;
}

static void write_json(int final)
{
    char p[600], exe[256] = "";
    FILE *f;
    struct tm tm;
    int id, first = 1;
    const char *app = getenv("BOOTMENU_APP_ID");
    ssize_t n;
#ifdef __linux__
    n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) exe[n] = 0;
#else
    (void)n;
#endif
    unsigned long long werr = 0;
    for (id = 0; id < ABT_N; id++) werr += g_s[id].write_errors + (unsigned long long)g_s[id].open_failed;
    snprintf(p, sizeof p, "%s/info.json", g_take_dir);
    if (!(f = fopen(p, "w"))) return;
    localtime_r(&g_take_wall, &tm);
    fprintf(f, "{\n  \"tool\": \"sp16 abtap\", \"version\": \"%s\", \"app\": \"%s\", \"exe\": \"%s\", \"bootmenu_app_id\": \"%s\",\n"
            "  \"complete\": %s, \"take\": %d, \"start_local\": \"%04d-%02d-%02d %02d:%02d:%02d\", \"start_epoch\": %ld,"
            " \"start_uptime_s\": %.3f,\n  \"seconds_requested\": %d, \"preroll_ms\": %d, \"threshold_dbfs\": %.1f,"
            " \"rate\": %u,\n  \"button_presses\": \"not recorded\",\n  \"streams\": {",
            ABT_VERSION, g_who, exe, app ? app : "", final && !werr ? "true" : "false", g_take_no,
            tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (long)g_take_wall, g_take_mono,
            c_seconds, c_preroll_ms, c_thr_db, g_s[ABT_MAIN].rate);
    for (id = 0; id < ABT_N; id++) json_stream(f, &g_s[id], id, &first);
    fprintf(f, "\n  }\n}\n");
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}

static int flag_present(void)
{
    char p[512];
    struct stat st;
    snprintf(p, sizeof p, "%s/sp16_capture", g_dir);
    if (stat(p, &st) == 0) return 1;
    snprintf(p, sizeof p, "%s/sp16_capture.txt", g_dir);
    return stat(p, &st) == 0 ? 2 : 0;
}
static void read_settings(int which)
{
    char p[512], line[160];
    FILE *f;
    snprintf(p, sizeof p, "%s/sp16_capture%s", g_dir, which == 2 ? ".txt" : "");
    c_seconds = 30; c_takes = 4; c_preroll_ms = 250; c_thr_db = -60.0;
    if ((f = fopen(p, "r"))) {
        while (fgets(line, sizeof line, f)) {
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            if (!strcmp(line, "seconds")) c_seconds = atoi(eq + 1);
            else if (!strcmp(line, "takes")) c_takes = atoi(eq + 1);
            else if (!strcmp(line, "preroll_ms")) c_preroll_ms = atoi(eq + 1);
            else if (!strcmp(line, "threshold_db")) c_thr_db = atof(eq + 1);
        }
        fclose(f);
    }
    if (c_seconds < 1) c_seconds = 1;
    if (c_seconds > MAXSEC) c_seconds = MAXSEC;
    if (c_takes < 1) c_takes = 1;
    if (c_takes > 99) c_takes = 99;
    if (c_preroll_ms < 0) c_preroll_ms = 0;
    if (c_preroll_ms > 1000) c_preroll_ms = 1000;
    if (c_thr_db > -1) c_thr_db = -1;
    if (c_thr_db < -120) c_thr_db = -120;
    g_thr_i = (int32_t)(2147483647.0 * pow(10.0, c_thr_db / 20.0));
}

static int alloc_rings(void)
{
    int id;
    const char *e = getenv("SP16TAP_RING_FRAMES");                  /* tests: a small ring forces drops */
    unsigned want = e ? (unsigned)atoi(e) : 0;
    for (id = 0; id < ABT_N; id++) {
        stream_t *s = &g_s[id];
        unsigned cap = want ? want : (id == ABT_MAIN ? 1u << 18 : 1u << 17);   /* 5.9 s / 3.0 s at 44.1 kHz */
        unsigned p2 = 64;
        while (p2 < cap) p2 <<= 1;
        if (s->buf) continue;
        s->buf = (uint32_t *)malloc((size_t)p2 * 8);
        if (!s->buf) return -1;
        memset(s->buf, 0, (size_t)p2 * 8);                          /* prefault: no page fault on the audio thread */
        s->cap = p2;
    }
    return 0;
}

static void start_take(void)
{
    char p[512];
    struct stat st;
    int id, n;
    const unsigned pre = (unsigned)((double)c_preroll_ms * g_s[ABT_MAIN].rate / 1000.0);
    snprintf(p, sizeof p, "%s/sp16capture", g_dir);
    mkdir(p, 0777);
    for (n = 1; n < 1000; n++) {
        snprintf(g_take_dir, sizeof g_take_dir, "%s/sp16capture/%s_%02d", g_dir, g_who, n);
        if (stat(g_take_dir, &st) != 0) break;
    }
    mkdir(g_take_dir, 0777);
    g_take_no = n;
    g_take_wall = time(NULL);
    g_take_mono = mono();
    for (id = 0; id < ABT_N; id++) {
        stream_t *s = &g_s[id];
        const unsigned trig = ldu(&s->trig_at), r = s->r;
        unsigned start = trig - pre;
        if ((int)(start - r) < 0) start = r;                         /* not that much pre-roll buffered */
        s->r = start;
        stu(&s->r, start);
        s->target = s->rate ? (unsigned long long)(trig - start) + (unsigned long long)c_seconds * s->rate : 0;
        s->f = NULL; s->frames = 0; s->gap_frames = 0; s->open_failed = 0; s->write_errors = 0;
        memset(s->st, 0, sizeof s->st);
        s->ioerr0 = s->ioerr;
        while (s->evdone != ldu(&s->nev) && (int)(s->ev[s->evdone % NEV].at - start) < 0) stu(&s->evdone, s->evdone + 1);
        s->ev0 = s->evdone;
    }
    write_json(0);
    logline("take %d started: %s (%d s, pre-roll %d ms, threshold %.1f dBFS)", n, g_take_dir, c_seconds, c_preroll_ms, c_thr_db);
}

static void finish_take(void)
{
    int id;
    for (id = 0; id < ABT_N; id++) {
        stream_t *s = &g_s[id];
        const unsigned w = ldu(&s->w);
        drain(s, id, w, 1);
        if (s->f) { patch_header(s, id); fsync(fileno(s->f)); fclose(s->f); s->f = NULL; }
    }
    write_json(1);
    logline("take %d done: main %.2f s, dropped %llu frames", g_take_no, (double)g_s[ABT_MAIN].frames / g_s[ABT_MAIN].rate, g_s[ABT_MAIN].gap_frames);
    for (id = 0; id < ABT_N; id++) g_s[id].target = 0;
    __atomic_add_fetch(&g_takes, 1, __ATOMIC_ACQ_REL);
}

static void *writer(void *arg)
{
    double next_flag = 0;
    int id, in_take = 0;
    (void)arg;
#ifdef __linux__
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);       /* below every app thread */
#endif
    for (;;) {
        const double now = mono();
        int st = ld(&g_state);
        if (st == ST_IDLE || st == ST_DONE) {
            if (now >= next_flag) {
                const int fl = flag_present();
                next_flag = now + 0.5;
                if (st == ST_DONE && !fl) sti(&g_state, ST_IDLE);   /* flag removed: a new flag starts over */
                else if (st == ST_IDLE && fl) {
                    read_settings(fl);
                    if (alloc_rings() == 0) {
                        for (id = 0; id < ABT_N; id++) { stream_t *s = &g_s[id]; stu(&s->r, ldu(&s->w)); stu(&s->evdone, ldu(&s->nev)); }
                        g_takes = 0;
                        sti(&g_state, ST_ARMED);
                        logline("armed: waiting for sound on MAIN (%d s per take, %d takes)", c_seconds, c_takes);
                        for (id = 0; id < ABT_N; id++)
                            if (g_s[id].opened)
                                logline("  %s: %s ALSA format %d, %d ch, access %d, %u Hz%s", NAMES[id], g_s[id].dev, g_s[id].fmt, g_s[id].ch,
                                        g_s[id].access, g_s[id].rate, g_s[id].configured ? "" : " - NOT RECORDED (format not decoded)");
                    }
                }
            }
        } else if (st == ST_ARMED || st == ST_WAITSIL) {
            if (now >= next_flag) {
                next_flag = now + 0.5;
                if (!flag_present()) { sti(&g_state, ST_IDLE); logline("flag removed: idle"); continue; }
            }
            {   /* keep only the pre-roll in the rings */
                const unsigned pre = (unsigned)((double)c_preroll_ms * g_s[ABT_MAIN].rate / 1000.0) + 4096;
                unsigned w[ABT_N];
                for (id = 0; id < ABT_N; id++) w[id] = ldu(&g_s[id].w);
                if (ld(&g_state) == ST_ARMED || ld(&g_state) == ST_WAITSIL)
                    for (id = 0; id < ABT_N; id++) {
                        stream_t *s = &g_s[id];
                        if (w[id] - s->r > pre) stu(&s->r, w[id] - pre);
                        while (s->evdone != ldu(&s->nev) && (int)(s->ev[s->evdone % NEV].at - s->r) < 0) stu(&s->evdone, s->evdone + 1);
                    }
            }
        } else if (st == ST_REC) {
            stream_t *m = &g_s[ABT_MAIN];
            int done;
            if (!in_take) { start_take(); in_take = 1; }
            for (id = 0; id < ABT_N; id++) {
                stream_t *s = &g_s[id];
                const unsigned w = ldu(&s->w);
                drain(s, id, w, 0);
                if (s->f && now - s->hdr_at > 1.0) { patch_header(s, id); s->hdr_at = now; }
            }
            done = m->frames >= m->target || ld(&g_stop_req) || now - g_take_mono > c_seconds + 10.0;   /* + MAIN stopped */
            if (!done && now >= next_flag) { next_flag = now + 0.5; if (!flag_present()) done = 1; }
            if (done) {
                int fl;
                sti(&g_state, ST_FIN);
                finish_take();
                in_take = 0;
                g_sil = 0;
                fl = flag_present();
                if (ld(&g_stop_req)) { sti(&g_state, ST_DONE); sti(&g_stop_req, 2); }
                else if (!fl) sti(&g_state, ST_IDLE);
                else if (ld(&g_takes) >= c_takes) { sti(&g_state, ST_DONE); logline("%d takes done: remove the flag file to record more", c_takes); }
                else sti(&g_state, ST_WAITSIL);
                continue;
            }
        }
        if (ld(&g_stop_req) == 1 && ld(&g_state) != ST_REC) sti(&g_stop_req, 2);
        {
            struct timespec t = { 0, 20 * 1000000L };
            nanosleep(&t, NULL);
        }
    }
    return NULL;
}

void abtap_init(const char *who)
{
    const char *d;
    pthread_attr_t at;
    struct sched_param sp;
    pthread_mutex_lock(&g_init_mx);
    if (g_inited) { pthread_mutex_unlock(&g_init_mx); return; }
    snprintf(g_who, sizeof g_who, "%s", who ? who : "app");
    d = getenv("SP16TAP_DIR");
    if (!d || !*d) d = getenv("BOOTMENU_STICK");
    if (!d || !*d) d = PLAT_STICK_DIR;
    snprintf(g_dir, sizeof g_dir, "%s", d);
    pthread_attr_init(&at);
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);       /* never inherit a real-time policy */
    pthread_attr_setschedpolicy(&at, SCHED_OTHER);
    memset(&sp, 0, sizeof sp);
    pthread_attr_setschedparam(&at, &sp);
    pthread_attr_setstacksize(&at, 128 * 1024);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    g_pid = getpid();
    if (pthread_create(&g_thr, &at, writer, NULL) == 0) g_inited = 1;
    pthread_attr_destroy(&at);
    pthread_mutex_unlock(&g_init_mx);
}

void abtap_stop(void)
{
    int i;
    if (!g_inited || getpid() != g_pid) return;
    if (ld(&g_state) != ST_REC) { if (ld(&g_state) != ST_IDLE) sti(&g_state, ST_DONE); return; }
    sti(&g_stop_req, 1);
    for (i = 0; i < 200 && ld(&g_stop_req) != 2; i++) { struct timespec t = { 0, 10 * 1000000L }; nanosleep(&t, NULL); }
}
