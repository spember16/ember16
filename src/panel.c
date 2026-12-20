/* Front panel over /dev/subucom_spi0.1: one 128-byte RX frame per 3 ms tick, TX frames by ioctl.
 * epoll_wait(-1) on the panel fd, the touch-strip fd and a socketpair (EPOLLIN) and reads one frame per wake. On the
 * unit our plain read() did NOT block (run 2026-11-27: sp16-panel_rx and sp16-strip state R, ~100 % CPU each, the
 * FIFO 72 one starved panel_tx / strip / MIDI on core 2). Now both readers wait in poll() (100 ms timeout) and a
 * read that returns sooner than 1.5 ms after the previous one is paced to the 3 ms frame clock (clock_nanosleep), so
 * even a driver whose poll is always ready cannot make a reader spin. Counters: panel_stats_line().
 * Field map = the emulator's measured 1.60 profile (sp16-emulator/emulator/profiles/sp16-1.60.json, panel_map.py).
 * Hardware notes still to confirm on the unit: button polarity and whether encoder words are counters or deltas. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "sp16.h"
#include "encaccel.h"                           /* [tidy3] */
#include "padsense.h"
#include "panelprobe.h"                                  /* [dsfprobe] opt-in RX byte probe */
#include "potfilt.h"                                     /* [phonesknob] output-volume pot, stock input filter */
#include "threads.h"                                     /* [pretest] thread roles */

#ifndef PANEL_DEV                                       /* [unitfix] tools/panel_pace_test points these at /dev/zero */
#define PANEL_DEV "/dev/subucom_spi0.1"
#endif
#ifndef STRIP_DEV
#define STRIP_DEV "/dev/cdc_spi2.0"
#endif
#define IOC_MESSAGE_1  0x40107000UL
#define IOC_WR_TIMER   0x40017001UL
#define IOC_WR_INTERVAL 0x40047002UL
#define IOC_WR_BPW     0x40027003UL
#define IOC_WR_RXBYTES 0x40047004UL
#define IOC_WR_ENDIAN  0x40017009UL

struct spi_msg { uint8_t multi_id, reserved, part_id, part_num; uint32_t bytes; uint64_t tx_buf; };

/* button id -> (byte, bit); ids are ours, names below */
static const struct { const char *name; uint8_t byte, bit; } BTN[] = {
    {"selector", 1, 1}, {"back", 1, 2}, {"home", 1, 3}, {"track", 1, 4}, {"mute", 1, 5}, {"slice", 1, 6}, {"scale", 1, 7},
    {"shift", 2, 0}, {"rec", 2, 1}, {"stop", 2, 2}, {"play", 2, 3}, {"hold", 2, 4}, {"mode", 2, 5}, {"scene", 2, 6},
    {"pattern", 2, 7},
    {"step1", 3, 0}, {"step2", 3, 1}, {"step3", 3, 2}, {"step4", 3, 3}, {"step5", 3, 4}, {"step6", 3, 5}, {"step7", 3, 6},
    {"step8", 3, 7}, {"step9", 4, 0}, {"step10", 4, 1}, {"step11", 4, 2}, {"step12", 4, 3}, {"step13", 4, 4},
    {"step14", 4, 5}, {"step15", 4, 6}, {"step16", 4, 7},
    {"bar1", 5, 0}, {"bar2", 5, 1}, {"bar3", 5, 2}, {"bar4", 5, 3}, {"power", 5, 4}, {"active", 5, 5}, {"usb_stop", 5, 6},
};
#define NBTN ((int)(sizeof BTN / sizeof BTN[0]))

#ifdef SP16_UNIT_DJS1000
/* [djs-test] DJS-1000 smoke-test build (docs/DJS_TEST.md). RX only: no TX frame is ever sent, no driver setting is
 * changed, the touch strip is not opened. The field map is from the DJS-1000 emulator's panel-protocol.md (CONFIRMED in
 * the emulator, NOT yet on a unit): little-endian 16-bit words, buttons in bytes 1-6, encoders 1-6 at 0x08-0x12,
 * SELECT at 0x14, touch at 0x5e / 0x60. Same ids and order as BTN above; byte 0 = this control is not on the DJS.
 * Pads, pots, the tempo slider and the DJ keys are logged raw only (no sound: audio is off in this build). */
static const struct { uint8_t byte, bit; } DJS_BTN[] = {
    {1, 1} /* selector push */, {1, 2} /* back */, {1, 3} /* home */, {0, 0} /* track: none on the DJS */,
    {1, 4} /* mute */, {1, 6} /* slice */, {1, 7} /* scale */,
    {2, 0} /* shift */, {2, 1} /* rec */, {2, 2} /* stop */, {2, 3} /* play */, {2, 4} /* hold */, {2, 5} /* mode */,
    {2, 6} /* scene */, {2, 7} /* pattern */,
    {3, 0}, {3, 1}, {3, 2}, {3, 3}, {3, 4}, {3, 5}, {3, 6}, {3, 7},  /* step 1-8 */
    {4, 0}, {4, 1}, {4, 2}, {4, 3}, {4, 4}, {4, 5}, {4, 6}, {4, 7},  /* step 9-16 */
    {5, 0}, {5, 1}, {5, 2}, {5, 3},                                  /* bar 1-4 */
    {0, 0} /* power: NOT mapped in the test build (standby needs a TX frame) */, {0, 0} /* active */,
    {1, 0} /* usb_stop */,
};
typedef char djs_btn_table_matches[(sizeof DJS_BTN / sizeof DJS_BTN[0]) == NBTN ? 1 : -1];
/* DJS-only keys: logged by name, not bound to anything yet */
static const struct { const char *name; uint8_t byte, bit; } DJS_EXTRA[] = {
    {"hot_slice", 1, 5}, {"power", 5, 4}, {"project", 5, 5}, {"sampling", 5, 6}, {"fx_select", 5, 7},
    {"switch_b6b0", 6, 0}, {"nudge_plus", 6, 1}, {"nudge_minus", 6, 2}, {"tempo_reset", 6, 3}, {"tempo_range", 6, 4},
    {"sync", 6, 5}, {"master", 6, 6}, {"fx_on_off", 6, 7},
};
#define DJS_NEXTRA ((int)(sizeof DJS_EXTRA / sizeof DJS_EXTRA[0]))
#endif

/* mono lamp channel -> (byte, bit) */
static const uint8_t MONO[35][2] = {
    {99, 4}, {99, 1}, {99, 2}, {99, 3}, {99, 7}, {99, 6}, {99, 5}, {100, 4}, {100, 6}, {100, 5}, {99, 0}, {100, 1},
    {100, 0}, {100, 2}, {100, 3}, {0x62, 0}, {0x62, 1}, {0x62, 2}, {0x62, 3}, {0x62, 4}, {0x62, 5}, {0x62, 6},
    {0x62, 7}, {0x65, 3}, {0x65, 2}, {0x65, 0}, {0x61, 4}, {0x61, 5}, {0x61, 6}, {0x61, 7}, {0x61, 0}, {0x61, 1},
    {0x61, 2}, {0x61, 3}, {0x65, 1}};

static int g_fd = -1, g_run;
static pthread_t g_thr, g_txthr;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static panel_state_t g_st;
static uint8_t g_tx[128];
static int g_tx_dirty;
static uint8_t g_level = 4;                              /* [system] PAD/BUTTON BRIGHTNESS 1..4 (TX 0x6e) */
static int16_t g_enc_last[7];
static encaccel_t g_accel[7];                    /* [tidy3] stock knob acceleration */
static int g_enc_have;
/*
 * contact = bit 15). The driver delivers a frame on change only; the RX thread below keeps the newest value. */
static int g_cdc = -1;
static pthread_t g_cdcthr;
static volatile int g_strip_value = 0x40, g_strip_frames;
/* [dsfprobe] opt-in probe (stick flag file, juce/app/PanelProbe.h): the RX thread only records (under g_mx), the UI
 * thread copies + prints (panel_probe_take) */
static int g_probe_on;
static pprobe_t g_probe;
static padsense_t g_ps[16];                              /* [pads] per pad, RX thread */
static potfilt_t g_vf;                                   /* [phonesknob] pot 1 (bytes 40-41), RX thread */
static int g_vlevel = -1;
static void (*volatile g_vol_cb)(void *, int);
static void *volatile g_vol_ctx;
static potfilt_t g_hf;                                   /* [potfeel] pot 2 (bytes 42-43, HP CUTOFF), RX thread */
static void (*volatile g_hp_cb)(void *, int);
static void *volatile g_hp_ctx;
/* [potfeel] HP CUTOFF: every RX frame (3 ms, as stock's panel reader thread drives its glide + DAC write); same locking
 * contract as panel_set_vol_cb */
void panel_set_hp_cb(void (*fn)(void *, int), void *ctx)
{
    pthread_mutex_lock(&g_mx);
    g_hp_ctx = ctx; __atomic_store_n(&g_hp_cb, fn, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_mx);
}
/* under the RX lock: after this returns no old callback runs; the next frame reports its level even if unchanged */
void panel_set_vol_cb(void (*fn)(void *, int), void *ctx)
{
    pthread_mutex_lock(&g_mx);
    g_vol_ctx = ctx; __atomic_store_n(&g_vol_cb, fn, __ATOMIC_RELEASE); g_vlevel = -1;
    pthread_mutex_unlock(&g_mx);
}
static padsense_cfg_t g_pcfg[16] = {
    {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5},
    {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5}, {242, 0, 5, 5},
    {242, 0, 5, 5}, {242, 0, 5, 5}};

/* [dsfprobe] */
void panel_probe_enable(int on)
{
    pthread_mutex_lock(&g_mx);
    if (on && !g_probe_on) pp_init(&g_probe);
    g_probe_on = on ? 1 : 0;
    pthread_mutex_unlock(&g_mx);
}
int panel_probe_take(void *out, int reset)
{
    int have;
    pthread_mutex_lock(&g_mx);
    have = g_probe_on && g_probe.have;
    if (have) { memcpy(out, &g_probe, sizeof g_probe); if (reset) pp_window_reset(&g_probe); }
    pthread_mutex_unlock(&g_mx);
    return have;
}

const char *panel_button_name(int id) { return id >= 0 && id < NBTN ? BTN[id].name : "?"; }

static uint16_t crc16_x25(const uint8_t *b, size_t n)
{
    uint16_t c = 0xffff;
    size_t i;
    int k;
    for (i = 0; i < n; i++) {
        c ^= b[i];
        for (k = 0; k < 8; k++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
    }
    return (uint16_t)~c;
}

static int be16(const uint8_t *p) { return p[0] << 8 | p[1]; }
#ifdef SP16_UNIT_DJS1000
static int le16(const uint8_t *p) { return p[0] | p[1] << 8; }
#endif

/* [unitfix] reader pacing (both readers) */
typedef struct { volatile long reads, frames, bad, timeouts, paced, errors; double last; } rd_stats_t;
static rd_stats_t g_rxs, g_cdcs;
static double mono_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec / 1e9; }
static void sleep_until_s(double at)
{
    struct timespec t;
    t.tv_sec = (time_t)at; t.tv_nsec = (long)((at - (double)t.tv_sec) * 1e9);
    if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; }
#ifdef __APPLE__                                                     /* Mac tests: no clock_nanosleep */
    { const double d = at - mono_s(); if (d > 0) usleep((useconds_t)(d * 1e6)); (void)t; }
#else
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) {}
#endif
}
/* wait for one read on fd: poll (100 ms), read, then pace. Returns the read's result (-1 + errno, or bytes). */
static ssize_t paced_read(int fd, void *buf, size_t len, rd_stats_t *st)
{
    struct pollfd pf;
    ssize_t n;
    int r;
    double now;
    pf.fd = fd; pf.events = POLLIN; pf.revents = 0;
    r = poll(&pf, 1, 100);
    if (r == 0) { st->timeouts++; return 0; }
    if (r < 0) { if (errno != EINTR) { st->errors++; usleep(3000); } return -1; }
    n = read(fd, buf, len);
    st->reads++;
    now = mono_s();
    if (n <= 0) { st->errors++; usleep(3000); now = mono_s(); }          /* error / nothing: never spin */
    else if (now - st->last < 0.0015) { st->paced++; sleep_until_s(st->last + 0.003); now = mono_s(); }
    st->last = now;
    return n;
}

#ifdef SP16_UNIT_DJS1000
/* [djs-test] one DJS frame: state for the app + a log line per change (the tester sends bootmenu.log back) */
static uint8_t g_djs_prev[128];
static int g_djs_have;
static int g_djs_logged[8];                              /* pots / slider / touch, last logged value */
static double g_djs_enc_log;
static const char *const ENC_NAME[7] = {"knob1", "knob2", "knob3", "knob4", "knob5", "knob6", "select"};
static int g_djs_enc_acc[7];
static void djs_frame(const uint8_t *f)
{
    char msg[512];
    int n = 0, i;
    const double now = mono_s();
    pthread_mutex_lock(&g_mx);
    g_st.ok++;
    if (g_probe_on) pp_frame(&g_probe, f);
    for (i = 0; i < NBTN; i++) g_st.buttons[i] = DJS_BTN[i].byte ? (f[DJS_BTN[i].byte] >> DJS_BTN[i].bit) & 1 : 0;
    for (i = 0; i < 16; i++) { g_st.pad_pressure[i] = le16(f + 0x16 + 2 * i); g_st.pad_contact[i] = le16(f + 0x36 + 2 * i); g_st.pad_on[i] = 0; }
    for (i = 0; i < 3; i++) g_st.pots[i] = 0;            /* no pot is bound in the test build (no volume / filter moves) */
    if (g_st.n_touch < 16) {
        g_st.touch[g_st.n_touch].x = (uint16_t)le16(f + 0x5e);
        g_st.touch[g_st.n_touch].y = (uint16_t)le16(f + 0x60);
        g_st.n_touch++;
    }
    for (i = 0; i < 7; i++) {
        int16_t v = (int16_t)le16(f + 0x08 + 2 * i);
        const int d = g_enc_have ? (int16_t)(v - g_enc_last[i]) : 0;
        g_st.enc_delta[i] += d;
        { const int a = encaccel_frame(&g_accel[i], d); g_st.enc_fast[i] += a; if (a != 0) g_st.enc_fast_n[i]++; }
        g_enc_last[i] = v;
        g_djs_enc_acc[i] += d;
    }
    g_enc_have = 1;
    pthread_mutex_unlock(&g_mx);
    if (!g_djs_have) {
        n += snprintf(msg + n, sizeof msg - n, "[djs] first frame: b1-6 %02x %02x %02x %02x %02x %02x", f[1], f[2], f[3], f[4], f[5], f[6]);
        for (i = 0; i < 4; i++) g_djs_logged[i] = le16(f + 0x56 + 2 * i);
        g_djs_logged[4] = 0;
    } else {
        for (i = 0; i < NBTN; i++) if (DJS_BTN[i].byte) {
            const int a = (g_djs_prev[DJS_BTN[i].byte] >> DJS_BTN[i].bit) & 1, b = (f[DJS_BTN[i].byte] >> DJS_BTN[i].bit) & 1;
            if (a != b && n < (int)sizeof msg - 64) n += snprintf(msg + n, sizeof msg - n, "%s[djs] key %s %s", n ? "\n" : "", BTN[i].name, b ? "down" : "up");
        }
        for (i = 0; i < DJS_NEXTRA; i++) {
            const int a = (g_djs_prev[DJS_EXTRA[i].byte] >> DJS_EXTRA[i].bit) & 1, b = (f[DJS_EXTRA[i].byte] >> DJS_EXTRA[i].bit) & 1;
            if (a != b && n < (int)sizeof msg - 64) n += snprintf(msg + n, sizeof msg - n, "%s[djs] key %s %s (not bound)", n ? "\n" : "", DJS_EXTRA[i].name, b ? "down" : "up");
        }
        for (i = 0; i < 16; i++) {                           /* pad contact word: held above 59 (emulator) */
            const int a = le16(g_djs_prev + 0x36 + 2 * i) > 59, b = le16(f + 0x36 + 2 * i) > 59;
            if (a != b && n < (int)sizeof msg - 64)
                n += snprintf(msg + n, sizeof msg - n, "%s[djs] pad %d %s force %d contact %d (no sound in this build)", n ? "\n" : "", i + 1,
                              b ? "down" : "up", le16(f + 0x16 + 2 * i), le16(f + 0x36 + 2 * i));
        }
        {   static const char *nm[4] = {"tempo_ref", "tempo_wiper", "fx_level", "phones_level"};
            for (i = 0; i < 4; i++) {
                const int v = le16(f + 0x56 + 2 * i);
                if ((v - g_djs_logged[i] > 32 || g_djs_logged[i] - v > 32) && n < (int)sizeof msg - 64) {
                    n += snprintf(msg + n, sizeof msg - n, "%s[djs] %s %d", n ? "\n" : "", nm[i], v);
                    g_djs_logged[i] = v;
                }
            }
        }
        {   const int x = le16(f + 0x5e), y = le16(f + 0x60);
            const int in = x >= 87 && x <= 940 && y >= 72 && y <= 866;
            if (in != g_djs_logged[4] && n < (int)sizeof msg - 64) {
                n += snprintf(msg + n, sizeof msg - n, "%s[djs] touch %s raw x %d y %d", n ? "\n" : "", in ? "down" : "up", x, y);
                g_djs_logged[4] = in;
            }
        }
        if (now - g_djs_enc_log > 0.25) {
            for (i = 0; i < 7; i++) if (g_djs_enc_acc[i] && n < (int)sizeof msg - 64) {
                n += snprintf(msg + n, sizeof msg - n, "%s[djs] %s %+d", n ? "\n" : "", ENC_NAME[i], g_djs_enc_acc[i]);
                g_djs_enc_acc[i] = 0;
            }
            g_djs_enc_log = now;
        }
    }
    memcpy(g_djs_prev, f, 128);
    g_djs_have = 1;
    if (n) fprintf(stderr, "%s\n", msg);
}
#endif

static void *rx_loop(void *arg)
{
    uint8_t f[128];
    (void)arg;
    thread_role("panel_rx");                             /* [pretest] */
    while (g_run) {
        ssize_t n = paced_read(g_fd, f, sizeof f, &g_rxs);   /* [unitfix] poll + pace (was: a blind read()) */
        int i;
        if (n != 128) { if (n > 0) g_rxs.bad++; continue; }
        if (f[0] != 0x01 || crc16_x25(f, 124) != (uint16_t)(f[124] | f[125] << 8)) { g_rxs.bad++; continue; }
        g_rxs.frames++;
#ifdef SP16_UNIT_DJS1000
        djs_frame(f);                                    /* [djs-test] */
        continue;
#endif
        pthread_mutex_lock(&g_mx);
        g_st.ok++;
        if (g_probe_on) pp_frame(&g_probe, f);             /* [dsfprobe] */
        for (i = 0; i < NBTN; i++) g_st.buttons[i] = (f[BTN[i].byte] >> BTN[i].bit) & 1;
        for (i = 0; i < 16; i++) {
            int val;
            g_st.pad_pressure[i] = be16(f + 0x06 + 2 * i); g_st.pad_contact[i] = be16(f + 0x3f + 2 * i);
            if (padsense_frame(&g_ps[i], &g_pcfg[i], g_st.pad_pressure[i], g_st.pad_contact[i], &val)
                && g_st.n_pad_events < 32) {
                g_st.pad_events[g_st.n_pad_events].pad = (uint8_t)i;
                g_st.pad_events[g_st.n_pad_events].down = g_ps[i].on;
                g_st.pad_events[g_st.n_pad_events].value = (uint16_t)val;
                g_st.n_pad_events++;
            }
            g_st.pad_on[i] = g_ps[i].on;
            g_st.pad_value[i] = (uint16_t)val;
        }
        for (i = 0; i < 3; i++) g_st.pots[i] = be16(f + 38 + 2 * i);
        {   /* [phonesknob] every frame as stock (src/potfilt.h); a change goes straight to the engine (no UI-thread delay) */
            const int lv = potfilt_frame(&g_vf, g_st.pots[1]);
            void (*cb)(void *, int) = __atomic_load_n(&g_vol_cb, __ATOMIC_ACQUIRE);
            g_st.vol_level = lv;
            if (lv != g_vlevel && cb) { g_vlevel = lv; cb(g_vol_ctx, lv); }
        }
        {   /* [potfeel] HP CUTOFF: inverted (stock's panel_rx_frame_convert), stock's 5-tap mean, every frame to the glide */
            const int hv = potfilt_hp(&g_hf, 1023 - g_st.pots[2]);
            void (*hcb)(void *, int) = __atomic_load_n(&g_hp_cb, __ATOMIC_ACQUIRE);
            g_st.hp_level = hv;
            if (hcb) hcb(g_hp_ctx, hv);
        }
        if (g_st.n_touch < 16) {                         /* [system] raw touch, every frame */
            g_st.touch[g_st.n_touch].x = (uint16_t)be16(f + 0x2c);
            g_st.touch[g_st.n_touch].y = (uint16_t)be16(f + 0x2e);
            g_st.n_touch++;
        }
        for (i = 0; i < 7; i++) {                       /* int16 counters: report the change since the last frame */
            int16_t v = (int16_t)be16(f + 48 + 2 * i);
            const int d = g_enc_have ? (int16_t)(v - g_enc_last[i]) : 0;
            g_st.enc_delta[i] += d;
            {                                            /* [tidy3] stock's acceleration, every frame */
                const int a = encaccel_frame(&g_accel[i], d);
                g_st.enc_fast[i] += a;
                if (a != 0) g_st.enc_fast_n[i]++;        /* [knobfiles] events: GRID SNAP knobs move one point each */
            }
            g_enc_last[i] = v;
        }
        g_enc_have = 1;
        pthread_mutex_unlock(&g_mx);
    }
    return NULL;
}

static volatile unsigned g_tx_sent;                     /* [grainpower] frames sent (standby waits for the mute frame) */
static volatile int g_standby;                           /* [grainpower] standby asked: a frame every tick until power-off */
static void tx_send_locked(void)
{
    struct spi_msg m;
    uint16_t c;
#ifdef SP16_UNIT_DJS1000
    g_tx_dirty = 0;                                      /* [djs-test] never: the SP-16 lamp layout is wrong for the DJS */
    return;
#endif
    g_tx[0] = 0x02; g_tx[0x6e] = g_level; g_tx[0x77] = 0xaa;   /* [system] 0x6e = brightness */
    c = crc16_x25(g_tx, 124);
    g_tx[124] = (uint8_t)c; g_tx[125] = (uint8_t)(c >> 8);
    memset(&m, 0, sizeof m);
    m.part_num = 1; m.bytes = 128; m.tx_buf = (uint64_t)(uintptr_t)g_tx;
    if (ioctl(g_fd, IOC_MESSAGE_1, &m) < 0) perror("[sp16-mod] app: panel tx");
    else g_tx_sent++;                                    /* [grainpower] */
    g_tx_dirty = 0;
}

static void *tx_loop(void *arg)                          /* send on change, and at least every 100 ms */
{
    int idle = 0;
    (void)arg;
    thread_role("panel_tx");                             /* [pretest] */
    while (g_run) {
        usleep(10000);
        pthread_mutex_lock(&g_mx);
        if (g_tx_dirty || ++idle >= 10 || g_standby) { tx_send_locked(); idle = 0; }   /* [grainpower] standby: every 10 ms */
        pthread_mutex_unlock(&g_mx);
    }
    return NULL;
}

static void *cdc_loop(void *arg)
{
    uint8_t b[4];
    (void)arg;
    thread_role("strip");                                /* [pretest] */
    while (g_run) {
        ssize_t n = paced_read(g_cdc, b, sizeof b, &g_cdcs); /* [unitfix] poll + pace (stock: epoll on the same fd) */
        if (n < 2) { if (n > 0) g_cdcs.bad++; continue; }
        g_strip_value = ((0x7f - b[0]) & 0x7f) | b[1] << 8;
        g_strip_frames++;
        g_cdcs.frames++;
    }
    return NULL;
}

/*
 * read each setting (_IOR twin of the _IOW code) and write it only when it differs - the driver refuses writes with
 * EBUSY while its timer runs (the unit logged "strip bpw / rx bytes: Device or resource busy": the timer was still on
 * from the previous app). Returns 0 = as wanted. */
static int cfg_get_set(int fd, unsigned long wr, uint32_t want, int size, const char *what)
{
    const unsigned long rd = (wr & ~0xc0000000UL) | 0x80000000UL;
    uint32_t cur = 0;
    union { uint8_t b; uint16_t h; uint32_t w; } v;
    if (ioctl(fd, rd, &cur) == 0) {
        const uint32_t c = size == 1 ? (cur & 0xff) : size == 2 ? (cur & 0xffff) : cur;
        if (c == want) return 0;
    }
    memset(&v, 0, sizeof v);
    if (size == 1) v.b = (uint8_t)want; else if (size == 2) v.h = (uint16_t)want; else v.w = want;
    if (ioctl(fd, wr, &v) < 0) { fprintf(stderr, "[sp16-mod] app: %s: %s\n", what, strerror(errno)); return -1; }
    return 0;
}

static void cdc_open(void)
{
    g_cdc = open(STRIP_DEV, O_RDWR);
    if (g_cdc < 0) { perror("[sp16-mod] app: open touch strip"); return; }
    cfg_get_set(g_cdc, IOC_WR_BPW, 32, 2, "strip bpw");
    cfg_get_set(g_cdc, IOC_WR_RXBYTES, 4, 4, "strip rx bytes");
    cfg_get_set(g_cdc, IOC_WR_INTERVAL, 3, 4, "strip interval");
    if (cfg_get_set(g_cdc, IOC_WR_TIMER, 1, 1, "strip timer") < 0) { close(g_cdc); g_cdc = -1; return; }
    pthread_create(&g_cdcthr, NULL, cdc_loop, NULL);
}

/* [unitfix] one log line: reads / frames per reader since the last call (the 'alive' cadence) */
int panel_stats_line(char *buf, int len)
{
    static rd_stats_t prx, pcdc;
    static double pt;
    const double now = mono_s(), dt = pt > 0 ? now - pt : 0;
    rd_stats_t a = g_rxs, c = g_cdcs;
    int r;
    if (!buf || len <= 0) return 0;
    r = snprintf(buf, (size_t)len, "panel: rx %ld frames (%.0f/s) %ld bad %ld paced %ld timeouts %ld errors | strip %ld frames %ld paced %ld timeouts %ld errors%s",
                 a.frames - prx.frames, dt > 0 ? (a.frames - prx.frames) / dt : 0.0, a.bad - prx.bad, a.paced - prx.paced,
                 a.timeouts - prx.timeouts, a.errors - prx.errors, c.frames - pcdc.frames, c.paced - pcdc.paced,
                 c.timeouts - pcdc.timeouts, c.errors - pcdc.errors, g_cdc < 0 ? " (no strip)" : "");
    prx = a; pcdc = c; pt = now;
    return r;
}

#ifdef SP16_UNIT_DJS1000
/* [djs-test] take over the link the boot menu left running, as it is: read-only open, the driver's settings are only
 * read (the _IOR twins of the config ioctls) and logged. No timer, interval, word size or endian change, no TX frame:
 * the boot menu's last frame (all lamps off, outputs MUTED) stays what the panel MCU gets. */
int panel_open(void)
{
    uint32_t timer = 0, interval = 0, bits = 0, bytes = 0;
    int a, b, c, d;
    g_fd = open(PANEL_DEV, O_RDONLY);
    if (g_fd < 0) { perror("[sp16-mod] app: open panel"); return -1; }
    a = ioctl(g_fd, (IOC_WR_TIMER & ~0xc0000000UL) | 0x80000000UL, &timer);
    b = ioctl(g_fd, (IOC_WR_INTERVAL & ~0xc0000000UL) | 0x80000000UL, &interval);
    c = ioctl(g_fd, (IOC_WR_BPW & ~0xc0000000UL) | 0x80000000UL, &bits);
    d = ioctl(g_fd, (IOC_WR_RXBYTES & ~0xc0000000UL) | 0x80000000UL, &bytes);
    fprintf(stderr, "[djs] panel: read-only take-over, driver timer=%u%s interval=%u ms%s bits=%u%s rx bytes=%u%s; no TX, strip not opened\n",
            timer & 0xff, a ? "(?)" : "", interval, b ? "(?)" : "", bits & 0xffff, c ? "(?)" : "", bytes, d ? "(?)" : "");
    memset(g_tx, 0, sizeof g_tx);
    g_run = 1;
    pthread_create(&g_thr, NULL, rx_loop, NULL);
    return 0;
}
#else
int panel_open(void)
{
    uint8_t off = 0, on = 1, endian = 1;
    uint16_t bpw = 32;
    uint32_t rx = 128, interval = 3;
    g_fd = open(PANEL_DEV, O_RDWR);
    if (g_fd < 0) { perror("[sp16-mod] app: open panel"); return -1; }
    ioctl(g_fd, IOC_WR_TIMER, &off);                     /* config ioctls fail with EBUSY while the timer runs */
    if (ioctl(g_fd, IOC_WR_BPW, &bpw) < 0) perror("[sp16-mod] app: panel bpw");
    ioctl(g_fd, IOC_WR_ENDIAN, &endian);
    if (ioctl(g_fd, IOC_WR_RXBYTES, &rx) < 0) perror("[sp16-mod] app: panel rx bytes");
    if (ioctl(g_fd, IOC_WR_INTERVAL, &interval) < 0) perror("[sp16-mod] app: panel interval");
    ioctl(g_fd, IOC_WR_TIMER, &on);                      /* timer first: starting it clears the TX buffers */
    memset(g_tx, 0, sizeof g_tx);
    g_tx_dirty = 1;
    g_run = 1;
    pthread_create(&g_thr, NULL, rx_loop, NULL);
    pthread_create(&g_txthr, NULL, tx_loop, NULL);
    cdc_open();                                          /* [tracktypes] touch strip (optional: the panel works without) */
    return 0;
}
#endif

void panel_take(panel_state_t *out)
{
    pthread_mutex_lock(&g_mx);
    *out = g_st;
    out->strip_value = g_strip_value;                    /* [tracktypes] */
    out->strip_frames = g_strip_frames;
    out->strip_ok = g_cdc >= 0;
    memset(g_st.enc_delta, 0, sizeof g_st.enc_delta);
    memset(g_st.enc_fast, 0, sizeof g_st.enc_fast);        /* [tidy3] */
    memset(g_st.enc_fast_n, 0, sizeof g_st.enc_fast_n);    /* [knobfiles] */
    g_st.n_pad_events = 0;
    g_st.n_touch = 0;                                    /* [system] */
    pthread_mutex_unlock(&g_mx);
}

void panel_set_pad_sense(int curve, int threshold, int sensitivity, const int calib[16])
{
    int i;
    pthread_mutex_lock(&g_mx);
    for (i = 0; i < 16; i++) {
        g_pcfg[i].curve = curve; g_pcfg[i].threshold = threshold; g_pcfg[i].sensitivity = sensitivity;
        g_pcfg[i].calib = calib ? calib[i] : 242;
    }
    pthread_mutex_unlock(&g_mx);
}

void panel_set_rgb(int ch, int r, int g, int b)
{
    int o;
    if (ch < 0 || ch > 31) return;
    /* [review] panel bytes are 0..74 (stock's full level, sp16.h); callers that compute colours can go past it */
    r = r < 0 ? 0 : r > 74 ? 74 : r;
    g = g < 0 ? 0 : g > 74 ? 74 : g;
    b = b < 0 ? 0 : b > 74 ? 74 : b;
    o = ch >= 16 ? 1 + 3 * (ch - 16) : 0x31 + 3 * ch;   /* pads 16..31 at 1.., steps 0..15 at 0x31.. */
    pthread_mutex_lock(&g_mx);
    if (g_tx[o] != r || g_tx[o + 1] != g || g_tx[o + 2] != b) {
        g_tx[o] = (uint8_t)r; g_tx[o + 1] = (uint8_t)g; g_tx[o + 2] = (uint8_t)b; g_tx_dirty = 1;
    }
    pthread_mutex_unlock(&g_mx);
}

void panel_set_mono(int ch, int on)
{
    uint8_t *b, bit;
    if (ch < 0 || ch > 34) return;
    pthread_mutex_lock(&g_mx);
    b = &g_tx[MONO[ch][0]]; bit = (uint8_t)(1 << MONO[ch][1]);
    if (!!(*b & bit) != !!on) { *b = on ? (uint8_t)(*b | bit) : (uint8_t)(*b & ~bit); g_tx_dirty = 1; }
    pthread_mutex_unlock(&g_mx);
}

/* [pads] mono lamp with the stock dim flag (panel_map.py E7: a second flag byte per lamp group, same bit;
 * flag set = dim, clear = full). level 0 off, 1 dim, 2 full. Lamps without a flag byte: dim = on. */
void panel_set_mono_level(int ch, int level)
{
    static const uint8_t FLAG[35] = {0x6a, 0x6a, 0x6a, 0x6a, 0, 0x6a, 0x6a, 0x6b, 0x6b, 0x6b, 0x6a, 0, 0, 0, 0,
                                     0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x69, 0x69, 0x69, 0x69, 0x69, 0x69, 0x69, 0x69, 0};
    uint8_t bit, *f;
    if (ch < 0 || ch > 34) return;
    panel_set_mono(ch, level > 0);
    if (!FLAG[ch]) return;
    pthread_mutex_lock(&g_mx);
    f = &g_tx[FLAG[ch]]; bit = (uint8_t)(1 << MONO[ch][1]);
    if (!!(*f & bit) != (level == 1)) { *f = level == 1 ? (uint8_t)(*f | bit) : (uint8_t)(*f & ~bit); g_tx_dirty = 1; }
    pthread_mutex_unlock(&g_mx);
}

void panel_close(void)
{
    if (g_fd < 0) return;
#ifdef SP16_UNIT_DJS1000
    g_run = 0;                                           /* [djs-test] nothing sent, the link is left running as found */
    fprintf(stderr, "[djs] panel: closed (no TX sent, link left as found)\n");
    return;
#endif
    if (g_standby) { fprintf(stderr, "[sp16-mod] app: panel: close skipped (standby asked: frames go on until the power goes)\n"); return; }   /* [grainpower] */
    pthread_mutex_lock(&g_mx);
    memset(g_tx, 0, sizeof g_tx);                        /* all lamps off */
    tx_send_locked();
    pthread_mutex_unlock(&g_mx);
    usleep(10000);                                       /* let the 3 ms tick clock it out */
    g_run = 0;
    /* [review] timers off, so the next app or launcher finds the drivers as a fresh boot does (a running timer made
     * config writes fail with EBUSY; ours and stock's open cope, others may not). Not in standby (above). The threads
     * are not joined: a reader blocked in a read could hold up the exit, and the process ends right after this. */
    usleep(10000);                                       /* the loops see g_run = 0 */
    {
        uint8_t off = 0;
        if (g_cdc >= 0) ioctl(g_cdc, IOC_WR_TIMER, &off);
        ioctl(g_fd, IOC_WR_TIMER, &off);
    }
}

/* [system] UTILITY > PAD/BUTTON BRIGHTNESS: the sub-MCU dims every pad and button lamp itself; stock sends the level
 */
void panel_set_brightness(int level)
{
    if (level < 1 || level > 4) level = 4;
    pthread_mutex_lock(&g_mx);
    if (g_level != (uint8_t)level) { g_level = (uint8_t)level; g_tx_dirty = 1; }
    pthread_mutex_unlock(&g_mx);
}

/* [system] the standby hand-off: TX byte 0x67 bit 0 = "go to standby", after which the sub-MCU cuts the power
 * fixed confirmation word so no stray call can set it. Nothing clears it again (the power goes). */
#define PANEL_STANDBY_MAGIC 0x53544259   /* "STBY" */
/*
 * sets it when there is none; sp16-atlas, OBSERVED on a unit: stock asserts it before the standby bit). Only bit 0 is
 * touched; set once at standby and never cleared (the power goes). Same confirmation word as the standby request. */
void panel_request_hard_mute(unsigned magic)
{
    if (magic != PANEL_STANDBY_MAGIC || g_fd < 0) return;
#ifdef SP16_UNIT_DJS1000
    fprintf(stderr, "[djs] panel: panel_request_hard_mute ignored (the DJS bits differ; not in the test build)\n");
    return;
#endif
    pthread_mutex_lock(&g_mx);
    g_tx[0x66] |= 1;
    g_tx_dirty = 1;
    pthread_mutex_unlock(&g_mx);
    fprintf(stderr, "[sp16-mod] app: panel: hard mute (TX 0x66 bit 0)\n");
}
unsigned panel_tx_frames(void) { return __atomic_load_n(&g_tx_sent, __ATOMIC_ACQUIRE); }
void panel_request_standby(unsigned magic)
{
    if (magic != PANEL_STANDBY_MAGIC || g_fd < 0) return;
#ifdef SP16_UNIT_DJS1000
    fprintf(stderr, "[djs] panel: panel_request_standby ignored (the DJS bits differ; not in the test build)\n");
    return;
#endif
    pthread_mutex_lock(&g_mx);
    g_tx[0x67] |= 1;
    g_tx_dirty = 1;
    g_standby = 1;                                       /* [grainpower] keep frames going (>= 8 ms; stock's timer runs on) */
    pthread_mutex_unlock(&g_mx);
    fprintf(stderr, "[sp16-mod] app: panel: standby requested (TX 0x67 bit 0)\n");
}
