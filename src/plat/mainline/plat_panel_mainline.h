/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] mainline (Linux 6.12) backend of plat_panel.h: the front panel MCU through spidev (src/plat/panel_spidev.c,
 * the module proven on the unit on 6.12, 2026-12-17: /dev/spidev0.1, SPI mode 1, 32-bit words with the stock word
 * swap, 1.5 MHz, CS per 32-bit word, one 128-byte full-duplex transfer every 3 ms, 300/300 good-CRC frames).
 *
 * Stock's driver ran the 3 ms exchange in the kernel; here the caller's reader thread IS the exchange: every
 * plat_panel_read waits for the next 3 ms tick (clock_nanosleep), clocks out the newest TX frame and returns the RX
 * frame it got back. plat_panel_send only stores the frame for the next tick. So frame building, checking and
 * decoding stay in src/panel.c exactly as on stock (including the raw power-key bit).
 *
 * XREADY: [panelfix] the stock gate, primed (the first tick transfers whatever level XREADY2 has, then a tick
 * transfers only after the line toggled; the 3rd tick in a row without a toggle transfers anyway, the "kick").
 * The old note "never toggles after kexec" was measured with ZERO transfers: the MCU toggles the line once per
 * exchange it answers, so with no exchange nothing toggles. Unit 2026-12-18 (panel612 --soak --xready observe): 1666
 * toggles per 1667 transfers when clean, 0 during a transfer; the run with blocks had 730 toggles / 1667 and 20
 * toggles DURING a transfer (we clocked before the MCU was ready). Plus a minimum idle gap of 1 ms after each exchange
 * (ps_sched_t; the old fixed grid started the next exchange back to back after a late tick).
 * Falls back to a transfer every tick if the line cannot be opened, or never toggles while kicked exchanges get good
 * frames (ps_gate_dead). Under the gate an MCU block shows ~111 exchanges per MCU second (kicks), not 333.
 *
 * [panelstab] Stability rules (2026-12-17 unit run: LEDs flickered, "rx 683 frames (54/s) 3529 bad"):
 *  - TX: a mailbox (ps_txbox_t) holding the newest complete frame that passed the check. Until the app's first frame
 *    it is a VALID all-off frame with HARD MUTE (stock's driver clocks out zeros there; the 6.12 tool runs showed
 *    fewer all-00 blocks with valid frames: 40 % with zeros, 17 % with the valid LED walk). All-zero is refused.
 *  - one exchange per tick, from the reader thread only (panel_tx only fills the mailbox);
 *  - RX: only header 0x01 + good CRC reaches src/panel.c; invalid frames are counted by kind and dropped, so input
 *    state holds; block start / end are logged (the first 40), the counters go in the alive line (plat_panel_diag);
 *  - the reader is SCHED_FIFO on core 0 on this platform (src/threads.h THREADS_PLAT_MAP): with the GPIO chip select
 *    every frame was 32 separate 4-byte transfers, each an IRQ wait plus a thread wake-up in 6.12's spi-imx PIO path
 *    (unit 2026-12-18: sp16-panel_rx 37.5 % of a core, ~10,000 ECSPI1 IRQs/s on CPU 0); as a nice -5 thread on cores
 *    2-3 beside FIFO 79/80 audio threads those wake-ups waited.
 *  - [panelcs] default now: ONE 128-byte transfer per frame with SPI_CS_WORD (ps_cfg_t.cs_mode PS_CS_HW). On the
 *    native-SS1 kernel (newkernel tmp/panel-native-ss: no cs-gpios on ecspi1 + spidev patch 0009) the controller
 *    frames CS per 32-bit word as stock's SBBCTRL did; on an older kernel spidev refuses the bit and the module falls
 *    back to the 32-transfer path by itself (the open line says which: "CS hw ..." / "CS split (kernel refused ...)").
 *  - A/B switches for a unit session: SP16_PANEL_XREADY=off (the 2026-12-17 behaviour: a transfer every tick) or
 *    observe (a transfer every tick, XREADY2 read around each one and its toggles counted), SP16_PANEL_GAP_US=N (minimum
 *    idle gap, 0 = the old fixed grid), SP16_PANEL_CS=hw (default) | split (the old 32 transfers per frame) | frame
 *    (one transfer, no SPI_CS_WORD: GPIO CS held for the frame; never soaked, see docs/PANEL_612.md).
 *  - [panelfix] each block start logs the last 32 ticks (lateness / idle gap / exchange time, RX kind, TX changed).
 *
 * Safety (enforced in the module, not here): only /dev/spidevB.1 whose DT node is "subucom" (chip select 0, the
 * updater MCU, is never opened); every frame passes ps_tx_check_armed right before the ioctl (LED bytes <= 74,
 * dimmer 1..4, sync 0xAA, CRC, unmapped bytes 0, 0x66 only bit 0, 0x67 = 0 unless the app armed standby with the
 * STBY word). A frame that fails is refused at plat_panel_send and the last good frame keeps going out.
 * Stop: the last frames go out all-off with HARD MUTE set (boot contract 7: outputs muted before an app stops).
 *
 * Touch strip (AD7147, /dev/spidev2.0): [hwpins] src/plat/strip_spidev.c + strip_spidev_core.c (branch strip-612:
 * Pioneer's cdc_spi.c moved to userspace; mode 3, 1.5 MHz, 32-bit words, CS per word). Stock's kernel thread did the
 * 3 ms poll and handed the app a 4-byte frame on change; here the app's strip reader thread (src/panel.c cdc_loop,
 * role "strip": core 0, src/threads.h THREADS_PLAT_MAP, never the audio cores) IS that poll: plat_strip_read waits for
 * the next 3 ms tick, runs one TimerCDCProc step and returns the frame when it changed (0 after ~100 ms without a
 * change). So src/panel.c decodes the same 4 bytes as on stock (strip_value, touch strip page, AT / MOD use).
 *  - open: sc_open only (spidev + xINT GPIO4_IO28 as an input; cdc_pcon GPIO4_IO25 looked at, not requested);
 *  - first read (strip thread): sc_app_start: the chip as stock left it (kexec) = InitialiseSlider only (reads, the
 *    path run on the unit 2026-12-17); otherwise the full stock init (ConfigAD7147 + forced calibration). No answer
 *    (DEVID not 0x147x): once more with cdc_pcon requested output HIGH (stock's probe level, 100 ms settle), never low;
 *  - health check failed (stock would power-cycle the strip): logged (first 20), then the register init again (soft),
 *    at most once per 2 s and 5 times in all (then reported only). Nothing here can drive cdc_pcon low or reset the
 *    chip;
 *  - env: SP16_STRIP=off (no strip), SP16_STRIP_INIT=full (always the full init), SP16_STRIP_PCON=on (cdc_pcon high
 *    from the start). */
#ifndef SP16_PLAT_PANEL_MAINLINE_H
#define SP16_PLAT_PANEL_MAINLINE_H
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../panel_spidev.h"

#define PLAT_PANEL_DEV "/dev/spidev0.1"                 /* the devices, for the start-up check (PreTest.h) */
#define PLAT_STRIP_DEV "/dev/spidev2.0"

typedef struct {
    ps_dev_t dev;
    pthread_mutex_t io;                                 /* one exchange at a time: read (the cycle) vs stop */
    pthread_mutex_t txm;                                /* the TX mailbox */
    ps_txbox_t box;                                     /* [panelstab] newest complete valid frame; all-off + HARD MUTE
                                                         * until the app's first frame (never 128 x 0x00) */
    ps_link_t link;                                     /* [panelstab] RX by kind, blocks (reader thread only) */
    long notes;                                         /* block lines logged */
    long skip_run;                                      /* [panelstab] XREADY-gated ticks skipped in a row */
    int open;
} plat_ml_panel_t;

static inline plat_ml_panel_t *plat_ml_panel(void)
{
    static plat_ml_panel_t p = { .io = PTHREAD_MUTEX_INITIALIZER, .txm = PTHREAD_MUTEX_INITIALIZER };
    return &p;
}

#ifdef __linux__
#include <stdlib.h>
#include <time.h>
static inline long long plat_ml_now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}
static inline int plat_ml_xfer(void *ctx, const uint8_t tx[PS_FRAME], uint8_t rx[PS_FRAME]) { return ps_cycle((ps_dev_t *)ctx, tx, rx); }

static inline int plat_panel_open(void)
{
    plat_ml_panel_t *p = plat_ml_panel();
    ps_cfg_t cfg;
    char err[256], info[320];
    const char *ex = getenv("SP16_PANEL_XREADY"), *cs = getenv("SP16_PANEL_CS"), *gap = getenv("SP16_PANEL_GAP_US");
    int r;
    ps_cfg_default(&cfg);                               /* spidev0.1, mode 1, bpw 32 + swap, 1.5 MHz, CS per word, 1 ms gap */
    /* [panelfix] the stock XREADY2 gate is the default (primed: the first tick transfers; kick after 3 given-up ticks).
     * Unit 2026-12-18: the MCU toggles XREADY2 once per answered exchange (1666 / 1667 clean), and the panel612 soak
     * with the gate was CLEAN. A free-running clock that starts an exchange before the MCU toggled lands in its buffer
     * reload: the app's 6.12 runs had a bad-header frame first in every one of 25 blocks. */
    cfg.xready = PS_XREADY_PRIME;
    /* A/B switches for the unit session (environment, read once) */
    if (ex && !strcmp(ex, "observe")) cfg.xready = PS_XREADY_OBSERVE;
    else if (ex && !strcmp(ex, "off")) cfg.xready = PS_XREADY_OFF;
    if (cs && ps_cs_mode_id(cs) >= 0) cfg.cs_mode = ps_cs_mode_id(cs);   /* [panelcs] hw (default) | split | frame */
    if (gap && *gap >= '0' && *gap <= '9') { cfg.min_gap_us = atoi(gap); if (cfg.min_gap_us > 2500) cfg.min_gap_us = 2500; }
    if (!p->open) {                                     /* [panelstab] priority inheritance: the FIFO 90 reader shares txm
                                                         * with panel_tx (SCHED_OTHER) and io with the stop path */
        static int pi_done;
        if (!pi_done) {
            pthread_mutexattr_t a;
            pthread_mutexattr_init(&a);
            pthread_mutexattr_setprotocol(&a, PTHREAD_PRIO_INHERIT);
            pthread_mutex_init(&p->io, &a);
            pthread_mutex_init(&p->txm, &a);
            pthread_mutexattr_destroy(&a);
            pi_done = 1;
        }
    }
    pthread_mutex_lock(&p->io);
    if (p->open) { pthread_mutex_unlock(&p->io); return 0; }
    pthread_mutex_lock(&p->txm);
    ps_txbox_init(&p->box, 4, 1);                       /* valid all-off + HARD MUTE from the first tick */
    pthread_mutex_unlock(&p->txm);
    ps_link_init(&p->link);
    p->notes = 0;
    p->skip_run = 0;
    r = ps_open(&p->dev, &cfg, err, sizeof err);
    if (r != 0 && cfg.xready != PS_XREADY_OFF) {        /* [panelfix] the XREADY2 line refused (in use / output / absent):
                                                         * the panel must still work, so a transfer every tick */
        fprintf(stderr, "[sp16-mod] app: panel (6.12): XREADY2 gate unavailable (%s): gate off\n", err);
        cfg.xready = PS_XREADY_OFF;
        r = ps_open(&p->dev, &cfg, err, sizeof err);
    }
    if (r != 0) {
        pthread_mutex_unlock(&p->io);
        fprintf(stderr, "[sp16-mod] app: open panel (6.12 spidev): %s\n", err);
        errno = ENODEV;
        return -1;
    }
    p->open = 1;
    ps_info_line(&p->dev, info, sizeof info);
    pthread_mutex_unlock(&p->io);
    fprintf(stderr, "[sp16-mod] app: panel (6.12): %s | first frame: valid all-off + hard mute\n", info);
    return 0;
}

/* [panelstab] one tick: snapshot the newest TX frame, one full-duplex exchange (this reader thread is the ONLY one that
 * transfers), hand only VALID frames to src/panel.c. Invalid frames: counted (st->bad, and by kind in the link), never
 * decoded, so buttons / pads / knobs keep their last good state. Block start / end go to the log. */
static inline ssize_t plat_panel_read(int h, uint8_t *buf, size_t len, plat_rd_stats_t *st)
{
    plat_ml_panel_t *p = plat_ml_panel();
    uint8_t tx[PS_FRAME];
    ps_link_note_t note;
    int r, armed;
    (void)h;
    if (len < PS_FRAME) { errno = EINVAL; return -1; }
    pthread_mutex_lock(&p->txm);
    memcpy(tx, p->box.f, PS_FRAME);
    armed = p->box.armed;
    pthread_mutex_unlock(&p->txm);
    memset(&note, 0, sizeof note);
    pthread_mutex_lock(&p->io);
    if (p->open) {
        const long bad0 = p->link.zero + p->link.ff + p->link.hdr + p->link.crc, sk0 = p->link.skipped;
        r = ps_link_step(&p->link, tx, armed, 0, plat_ml_xfer, &p->dev, plat_ml_now_ns(), buf, &note);
        st->bad += p->link.zero + p->link.ff + p->link.hdr + p->link.crc - bad0;
        if (p->link.skipped != sk0) {
            st->timeouts++;
            /* [panelstab] a dead gate must not leave the app without a panel (no SHIFT + BACK quit) nor spin 1.1 ms of
             * XREADY reads per tick at FIFO 90: after 100 skipped ticks in a row (0.3 s) back to a transfer every tick.
             * With the kick (default) a skip run never gets that long; the dead-line rule below covers it. */
            if (++p->skip_run >= 100 && p->dev.cfg.xready != PS_XREADY_OFF) {
                p->dev.cfg.xready = PS_XREADY_OFF;
                fprintf(stderr, "[sp16-mod] app: panel (6.12): XREADY2 did not toggle for 100 ticks: gate off (a transfer every tick)\n");
            }
        } else p->skip_run = 0;
        /* [panelfix] a line that has NEVER toggled while >= 20 kicked exchanges got good frames back is not wired /
         * not driven on this boot: gate off for good (ps_gate_dead). A silent MCU (kicks get all-00, e.g. a block at
         * start-up) does not count; a line that toggles and then pauses keeps the gate (the kick sends a frame every
         * 3rd tick meanwhile). */
        if ((p->dev.cfg.xready == PS_XREADY_PRIME || p->dev.cfg.xready == PS_XREADY_TOGGLE) && ps_gate_dead(&p->dev.gate, p->dev.kick_good)) {
            p->dev.cfg.xready = PS_XREADY_OFF;
            fprintf(stderr, "[sp16-mod] app: panel (6.12): XREADY2 never toggled in %ld ticks (%ld kicks, %ld good): gate off (a transfer every tick)\n",
                    p->dev.gate.ticks, p->dev.gate.kicks, p->dev.kick_good);
        }
    } else r = -1;
    pthread_mutex_unlock(&p->io);
    st->reads++;
    if (p->notes < 40 && (note.started || note.ended)) {   /* block lines: the first 40, then only the counters */
        if (note.started) {
            fprintf(stderr, "[sp16-mod] app: panel (6.12): rx block start (%s): input held at the last good frame\n",
                    ps_rx_check_str(note.kind));
            if (p->notes < 12) {                        /* [panelfix] what the host did in the ticks before it */
                static char rl[1400];
                pthread_mutex_lock(&p->io);
                ps_ring_str(&p->dev.ring, PS_RING, rl, sizeof rl);
                pthread_mutex_unlock(&p->io);
                fprintf(stderr, "[sp16-mod] app: panel (6.12): last %d ticks (late/idle gap/exchange ms, RX kind, * = TX changed, ! = kick): %s\n",
                        PS_RING, rl);
            }
        }
        else if (++p->notes)
            fprintf(stderr, "[sp16-mod] app: panel (6.12): rx block end: %.3f s, %ld frames (%ld all-00)%s\n", note.len_ns / 1e9,
                    note.frames, note.zero, p->notes == 40 ? "; no more block lines (counts go on in the alive line)" : "");
    }
    if (r == 1) return PS_FRAME;
    if (r == 0) return 0;
    st->errors++;
    usleep(3000);                                       /* an error must never make the reader spin */
    errno = EIO;
    return -1;
}

static inline int plat_panel_send(int h, uint8_t *frame)
{
    plat_ml_panel_t *p = plat_ml_panel();
    int c;
    (void)h;
    pthread_mutex_lock(&p->txm);
    c = ps_txbox_offer(&p->box, frame);                 /* refused: the last good frame keeps going out */
    pthread_mutex_unlock(&p->txm);
    if (c != 0) {
        if (p->box.refused <= 5)
            fprintf(stderr, "[sp16-mod] app: panel (6.12): TX frame refused: %s\n", c < 0 ? "all-zero" : ps_tx_check_str(c));
        errno = EINVAL;
        return -1;
    }
    return 0;
}

static inline void plat_panel_arm_standby(int h, unsigned magic)
{
    plat_ml_panel_t *p = plat_ml_panel();
    (void)h;
    if (magic != PS_STANDBY_MAGIC || !p->open) return;
    pthread_mutex_lock(&p->txm);                        /* the mailbox check and the reader's re-check both use it */
    p->box.armed = 1;
    pthread_mutex_unlock(&p->txm);
    __atomic_store_n(&p->dev.standby_armed, 1, __ATOMIC_RELEASE);
    fprintf(stderr, "[sp16-mod] app: panel (6.12): standby armed\n");
}

/* [panelstab] the extra counters for src/panel.c's alive line (mainline only; read without the io lock: plain longs,
 * a torn read only skews one log line) */
static inline int plat_panel_diag(char *buf, int len)
{
    plat_ml_panel_t *p = plat_ml_panel();
    const ps_dev_t *d = &p->dev;
    const ps_link_t *L = &p->link;
    int n = snprintf(buf, (size_t)len, " | 6.12: all-00 %ld, all-FF %ld, hdr %ld, crc %ld, blocks %ld (longest %.2f s), glitches %ld, "
                     "xfer p99 %.1f max %.1f ms, late p99 %.1f max %.1f ms",
                     L->zero, L->ff, L->hdr, L->crc, L->blocks, L->block_ns_max / 1e9, L->glitches,
                     ps_timing_pct(&d->xfer_t, 99) / 1e6, d->xfer_t.max_ns / 1e6, ps_timing_pct(&d->late_t, 99) / 1e6, d->late_t.max_ns / 1e6);
    if (n > 0 && n < len)                               /* [panelfix] idle gap the MCU got, slips, kicks, TX changes */
        n += snprintf(buf + n, (size_t)(len - n), ", gap min %.2f p1 %.1f ms, slips %ld, TX changes %ld, gate %s skips %ld kicks %ld",
                      d->gap_t.n ? d->gap_t.min_ns / 1e6 : -1.0, ps_timing_pct(&d->gap_t, 1) / 1e6, d->sched.slips, d->tx_changes,
                      d->cfg.xready == PS_XREADY_OFF ? "off" : d->cfg.xready == PS_XREADY_OBSERVE ? "observe" : "on",
                      d->gate.skips, d->gate.kicks);
    if (n > 0 && n < len && d->cfg.xready == PS_XREADY_OBSERVE)
        n += snprintf(buf + n, (size_t)(len - n), ", XREADY2 reads %ld (at 1: %ld) toggles %ld (during a transfer %ld)",
                      d->xr_reads, d->xr_ones, d->xr_toggles, d->xr_toggles_in_xfer);
    return n;
}

static inline void plat_panel_stop(int h)
{
    plat_ml_panel_t *p = plat_ml_panel();
    char l[400];
    (void)h;
    pthread_mutex_lock(&p->io);
    if (p->open) {
        ps_link_str(&p->link, l, sizeof l);
        fprintf(stderr, "[sp16-mod] app: panel (6.12): stop: %s\n", l);
        ps_close(&p->dev, 1);                           /* all-off frames with HARD MUTE set, then close */
        p->open = 0;
    }
    pthread_mutex_unlock(&p->io);
}
#else   /* Mac tests: the mainline backend only compiles */
static inline int plat_panel_open(void) { errno = ENODEV; return -1; }
static inline ssize_t plat_panel_read(int h, uint8_t *buf, size_t len, plat_rd_stats_t *st) { (void)h; (void)buf; (void)len; st->errors++; errno = ENODEV; return -1; }
static inline int plat_panel_send(int h, uint8_t *frame) { (void)h; (void)frame; errno = ENODEV; return -1; }
static inline void plat_panel_arm_standby(int h, unsigned magic) { (void)h; (void)magic; }
static inline int plat_panel_diag(char *buf, int len) { if (len > 0) buf[0] = 0; return 0; }
static inline void plat_panel_stop(int h) { (void)h; }
#endif

/* touch strip (see the top) */
#ifdef __linux__
#include <time.h>
#include "../strip_spidev.h"
typedef struct {
    pthread_mutex_t io;                                 /* one tick at a time: read (the strip thread) vs stop */
    sc_dev_t dev;
    sc_state_t st;
    sc_cfg_t cfg;
    int open, started, dead, force_full;
    long health, reinits;
    long long last_reinit_ns;
} plat_ml_strip_t;
static inline plat_ml_strip_t *plat_ml_strip(void) { static plat_ml_strip_t s = { .io = PTHREAD_MUTEX_INITIALIZER }; return &s; }
static inline long long plat_ml_strip_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static inline int plat_strip_open(void)
{
    plat_ml_strip_t *s = plat_ml_strip();
    const char *e = getenv("SP16_STRIP");
    char err[200], info[400];
    if (e && !strcmp(e, "off")) { fprintf(stderr, "[sp16-mod] app: touch strip: off (SP16_STRIP=off)\n"); errno = ENODEV; return -1; }
    memset(&s->dev, 0, sizeof s->dev);
    s->dev.fd = s->dev.int_fd = s->dev.pcon_fd = -1;
    s->open = s->started = s->dead = 0;
    s->health = s->reinits = 0;
    s->last_reinit_ns = 0;
    sc_cfg_default(&s->cfg);
    e = getenv("SP16_STRIP_PCON");
    if (e && !strcmp(e, "on")) s->cfg.pcon = SC_PCON_ON;
    e = getenv("SP16_STRIP_INIT");
    s->force_full = e && !strcmp(e, "full");
    if (sc_open(&s->dev, &s->cfg, err, sizeof err) != 0) {
        fprintf(stderr, "[sp16-mod] app: touch strip: %s: not used\n", err);
        errno = ENODEV;
        return -1;
    }
    s->open = 1;
    sc_info_line(&s->dev, info, sizeof info);
    fprintf(stderr, "[sp16-mod] app: touch strip: %s\n", info);
    return 0;
}

/* first read, on the strip thread: start the chip (see the top). 0 = running. */
static inline int plat_ml_strip_start(plat_ml_strip_t *s)
{
    uint16_t id = 0;
    char err[200];
    int r = sc_app_start(&s->st, &s->dev.io, s->force_full, &id);
    if (r == SC_START_NO_CHIP && s->cfg.pcon == SC_PCON_KEEP) {
        fprintf(stderr, "[sp16-mod] app: touch strip: no answer (DEVID %04x): cdc_pcon output HIGH (stock's probe level), once more\n", id);
        sc_close(&s->dev);
        s->cfg.pcon = SC_PCON_ON;
        if (sc_open(&s->dev, &s->cfg, err, sizeof err) != 0) {
            fprintf(stderr, "[sp16-mod] app: touch strip: %s: not used\n", err);
            s->open = 0;
            return -1;
        }
        r = sc_app_start(&s->st, &s->dev.io, s->force_full, &id);
    }
    if (r == SC_START_NO_CHIP) { fprintf(stderr, "[sp16-mod] app: touch strip: no AD7147 (DEVID %04x): not used\n", id); return -1; }
    fprintf(stderr, "[sp16-mod] app: touch strip: AD7147 DEVID %04x, %s\n", id,
            r == SC_START_AS_CONFIGURED ? "as configured (stock's setup kept, reads only)" : "stock init written (ConfigAD7147 + calibration)");
    s->dev.next_ns = 0;
    return 0;
}

static inline ssize_t plat_strip_read(int h, uint8_t *buf, size_t len, plat_rd_stats_t *st)
{
    plat_ml_strip_t *s = plat_ml_strip();
    int k;
    (void)h;
    if (s->dead) { st->errors++; usleep(1000000); errno = ENODEV; return -1; }
    for (k = 0; k < 33; k++) {                                   /* ~100 ms, as plat_panel_read */
        sc_health_t hc;
        int bad, got = 0;
        if (s->started && sc_wait_tick(&s->dev) < 0) continue;  /* the wait touches no device: outside the lock */
        pthread_mutex_lock(&s->io);                              /* vs plat_strip_stop (the app's exit) */
        if (!s->open) { pthread_mutex_unlock(&s->io); st->errors++; errno = ENODEV; return -1; }
        if (!s->started) {
            if (plat_ml_strip_start(s) != 0) { s->dead = 1; pthread_mutex_unlock(&s->io); st->errors++; errno = ENODEV; return -1; }
            s->started = 1;
            pthread_mutex_unlock(&s->io);
            continue;
        }
        bad = sc_tick(&s->st, &s->dev.io, &hc);              /* (no st->paced: every tick waits by design) */
        if (bad) {
            const long long now = plat_ml_strip_now();
            const int again = s->reinits < 5 && now - s->last_reinit_ns >= 2000000000LL;   /* then reported only */
            if (++s->health <= 20)
                fprintf(stderr, "[sp16-mod] app: touch strip: health check: %s (stage %d, value %04x)%s\n", sc_health_str(hc.code),
                        hc.stage, hc.value, again ? ": register init again (soft)" : s->reinits >= 5 ? " (5 re-inits done: reported only)" : "");
            if (again) {
                s->last_reinit_ns = now;
                s->reinits++;
                if (sc_app_start(&s->st, &s->dev.io, 1, NULL) == SC_START_NO_CHIP) st->errors++;
                s->dev.next_ns = 0;
            }
        }
        if (s->st.frame_new && len >= SC_FRAME) { memcpy(buf, s->st.frame, SC_FRAME); got = 1; }
        pthread_mutex_unlock(&s->io);
        if (got) { st->reads++; return SC_FRAME; }
    }
    st->timeouts++;
    return 0;
}

static inline void plat_strip_stop(int h)
{
    plat_ml_strip_t *s = plat_ml_strip();
    (void)h;
    pthread_mutex_lock(&s->io);                                  /* waits for a tick (or the start) in progress */
    if (s->open) {
        fprintf(stderr, "[sp16-mod] app: touch strip: stop: %ld ticks, %ld frames, %ld health failures, %ld re-inits, %ld SPI errors, %ld overruns\n",
                s->st.ticks, s->st.published, s->health, s->reinits, s->dev.xfer_errors, s->dev.overruns);
        sc_close(&s->dev);                                       /* no chip writes (stock's app only stops the timer) */
        s->open = 0;
    }
    pthread_mutex_unlock(&s->io);
}
#else   /* Mac tests: compiles only */
static inline int plat_strip_open(void) { errno = ENODEV; return -1; }
static inline ssize_t plat_strip_read(int h, uint8_t *buf, size_t len, plat_rd_stats_t *st)
{
    (void)h; (void)buf; (void)len; st->errors++; errno = ENODEV; return -1;
}
static inline void plat_strip_stop(int h) { (void)h; }
#endif

#endif
