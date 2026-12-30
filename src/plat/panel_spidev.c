/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [panel612] Linux I/O of the 6.12 panel backend: /dev/spidevB.1 + the XREADY2 line through gpio-cdev.
 * Stock reference: subucom_spi.c (GPLv2 1.30). See panel_spidev.h for the cycle.
 *
 * Safety (all enforced here, not left to callers):
 *  - only /dev/spidevB.1, after realpath, and its sysfs of_node must be named "subucom" (DTS subucom@1);
 *    chip select 0 (updater MCU) is never opened;
 *  - every frame passes ps_tx_check() right before the ioctl (all-zero, or finalized: LEDs <= 74, dimmer 1..4,
 *    byte 0x67 = 0, sync, CRC);
 *  - the GPIO side only ever requests GPIO5 line 31 (XREADY2), as an INPUT, and refuses when lineinfo says the line
 *    is in use or is an output. No other line is touched. */
#ifdef __linux__
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include "gpio_uapi_compat.h"            /* [ember16-612] old sysroots have no gpio uAPI v2 */
#include <linux/spi/spidev.h>
#include "panel_spidev.h"

#ifndef SPI_CS_WORD                    /* [panelcs] older sysroot headers (uapi since 4.19) */
#define SPI_CS_WORD 0x1000
#endif
#ifndef SPI_IOC_WR_MODE32
#define SPI_IOC_RD_MODE32 _IOR(SPI_IOC_MAGIC, 5, __u32)
#define SPI_IOC_WR_MODE32 _IOW(SPI_IOC_MAGIC, 5, __u32)
#endif

#define XREADY_CHIP_LABEL "20ac000.gpio"   /* i.MX6Q GPIO5 (imx6qdl.dtsi gpio5: gpio@20ac000) */
#define XREADY_LINE 31                     /* GPIO5_IO31 = CSI0_DAT13 = XREADY2 (stock LIVE_SAMPLER_XREADY2) */

void ps_cfg_default(ps_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->dev = "/dev/spidev0.1";
    c->mode = 1;
    c->bpw = 32;
    c->swap = -1;
    c->speed_hz = 1500000;
    c->xready = PS_XREADY_OFF;          /* the toggle gate never toggles after kexec (unit 2026-12-17) */
    c->period_us = 3000;
    c->cs_mode = PS_CS_HW;              /* [panelcs] one transfer per frame, CS per word (falls back to split) */
    c->min_gap_us = PS_MIN_GAP_US;      /* [panelfix] never back to back (stock never was) */
    c->kick_after = PS_KICK_AFTER;      /* [panelfix] gated modes only */
}

static long long now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static int read_file_line(const char *path, char *buf, size_t len)
{
    FILE *f = fopen(path, "r");
    size_t n;
    if (!f) return -1;
    n = fread(buf, 1, len - 1, f);
    fclose(f);
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == 0)) buf[--n] = 0;
    return 0;
}

/* GPIO5 line 31 as an input, only if nothing uses it and it is not an output */
static int xready_open(ps_dev_t *d, char *err, size_t len)
{
    int i;
    for (i = 0; i < 16; i++) {
        char p[32];
        struct gpiochip_info ci;
        struct gpio_v2_line_info li;
        struct gpio_v2_line_request rq;
        int fd;
        snprintf(p, sizeof p, "/dev/gpiochip%d", i);
        fd = open(p, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        memset(&ci, 0, sizeof ci);
        if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &ci) < 0 || strcmp(ci.label, XREADY_CHIP_LABEL) != 0) { close(fd); continue; }
        if (ci.lines <= XREADY_LINE) { close(fd); snprintf(err, len, "%s (%s) has only %u lines", p, ci.label, ci.lines); return -1; }
        memset(&li, 0, sizeof li);
        li.offset = XREADY_LINE;
        if (ioctl(fd, GPIO_V2_GET_LINEINFO_IOCTL, &li) < 0) { snprintf(err, len, "%s lineinfo: %s", p, strerror(errno)); close(fd); return -1; }
        if (li.flags & GPIO_V2_LINE_FLAG_USED) {
            snprintf(err, len, "%s line %d is in use by \"%s\": not touched", p, XREADY_LINE, li.consumer);
            close(fd); return -1;
        }
        if (li.flags & GPIO_V2_LINE_FLAG_OUTPUT) {
            snprintf(err, len, "%s line %d is configured as an OUTPUT: not touched (XREADY2 must be an input; check the DTS)", p, XREADY_LINE);
            close(fd); return -1;
        }
        memset(&rq, 0, sizeof rq);
        rq.offsets[0] = XREADY_LINE;
        rq.num_lines = 1;
        rq.config.flags = GPIO_V2_LINE_FLAG_INPUT;
        snprintf(rq.consumer, sizeof rq.consumer, "panel612-xready2");
        if (ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &rq) < 0) { snprintf(err, len, "%s line %d request: %s", p, XREADY_LINE, strerror(errno)); close(fd); return -1; }
        close(fd);
        d->gpio_fd = rq.fd;
        snprintf(d->gpio_desc, sizeof d->gpio_desc, "%s (%s) line %d input, name \"%s\"", p, ci.label, XREADY_LINE, li.name);
        return 0;
    }
    snprintf(err, len, "no gpiochip labelled %s (GPIO5) found", XREADY_CHIP_LABEL);
    return -1;
}

int ps_read_xready(ps_dev_t *d)
{
    struct gpio_v2_line_values v;
    if (d->gpio_fd < 0) return -1;
    v.bits = 0; v.mask = 1;
    if (ioctl(d->gpio_fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &v) < 0) return -1;
    return (int)(v.bits & 1);
}

static int gate_read(void *ctx) { return ps_read_xready(ctx); }
static void gate_delay(void *ctx, int us)
{
    const long long until = now_ns() + us * 1000LL;      /* stock udelay(100): spin, a sleep would overshoot */
    (void)ctx;
    while (now_ns() < until) {}
}

static void cs_setup(ps_dev_t *d, const char *base);   /* [panelcs] below */

int ps_open(ps_dev_t *d, const ps_cfg_t *cfg, char *err, size_t len)
{
    char real[PATH_MAX], sys[PATH_MAX + 64], name[64], link[PATH_MAX];
    const char *base;
    uint8_t mode;
    uint8_t bpw;
    uint32_t speed;
    ssize_t n;
    memset(d, 0, sizeof *d);
    d->fd = d->gpio_fd = -1;
    d->cfg = *cfg;
    if (cfg->bpw != 8 && cfg->bpw != 32) { snprintf(err, len, "bpw must be 8 or 32"); return -1; }
    if (cfg->mode < 0 || cfg->mode > 3) { snprintf(err, len, "mode must be 0..3"); return -1; }
    if (cfg->speed_hz < 100000 || cfg->speed_hz > 3000000) { snprintf(err, len, "speed must be 100 kHz .. 3 MHz (stock 1.5 MHz)"); return -1; }
    if (ps_path_allowed(cfg->dev, err, len) != 0) return -1;   /* as given, then again resolved (symlinks) */
    if (!realpath(cfg->dev, real)) { snprintf(err, len, "%s: %s", cfg->dev, strerror(errno)); return -1; }
    if (ps_path_allowed(real, err, len) != 0) return -1;
    base = strrchr(real, '/') + 1;
    /* sysfs: the spidev's parent must be spiB.1 and (unless skipped) the DTS node subucom@1 */
    snprintf(sys, sizeof sys, "/sys/class/spidev/%s/device", base);
    n = readlink(sys, link, sizeof link - 1);
    if (n > 0) {
        link[n] = 0;
        {
            const char *lb = strrchr(link, '/');
            unsigned b1, c1, b2, c2;
            lb = lb ? lb + 1 : link;
            if (sscanf(lb, "spi%u.%u", &b1, &c1) != 2 || sscanf(base, "spidev%u.%u", &b2, &c2) != 2 || b1 != b2 || c1 != c2 || c1 != 1) {
                snprintf(err, len, "%s belongs to %s, not chip select 1", real, lb); return -1;
            }
        }
    } else if (!cfg->skip_of_check) { snprintf(err, len, "%s: %s (use --skip-of-check only if sysfs is missing)", sys, strerror(errno)); return -1; }
    if (!cfg->skip_of_check) {
        snprintf(sys, sizeof sys, "/sys/class/spidev/%s/device/of_node/name", base);
        if (read_file_line(sys, name, sizeof name) != 0) { snprintf(err, len, "%s: %s", sys, strerror(errno)); return -1; }
        if (strcmp(name, "subucom") != 0) { snprintf(err, len, "%s: of_node is \"%s\", not \"subucom\"", real, name); return -1; }
    }
    d->fd = open(real, O_RDWR | O_CLOEXEC);
    if (d->fd < 0) { snprintf(err, len, "%s: %s", real, strerror(errno)); return -1; }
    mode = (uint8_t)cfg->mode;
    bpw = (uint8_t)cfg->bpw;
    speed = cfg->speed_hz;
    if (ioctl(d->fd, SPI_IOC_WR_MODE, &mode) < 0) { snprintf(err, len, "SPI_IOC_WR_MODE %d: %s", cfg->mode, strerror(errno)); goto fail; }
    if (ioctl(d->fd, SPI_IOC_WR_BITS_PER_WORD, &bpw) < 0) { snprintf(err, len, "SPI_IOC_WR_BITS_PER_WORD %d: %s", cfg->bpw, strerror(errno)); goto fail; }
    if (ioctl(d->fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) < 0) { snprintf(err, len, "SPI_IOC_WR_MAX_SPEED_HZ: %s", strerror(errno)); goto fail; }
    cs_setup(d, base);                  /* [panelcs] */
    d->swap = cfg->swap >= 0 ? cfg->swap : cfg->bpw == 32;
    ps_gate_init(&d->gate);
    d->gate.kick_after = cfg->kick_after > 0 ? cfg->kick_after : 0;
    ps_sched_init(&d->sched, cfg->period_us, cfg->min_gap_us);
    d->xr_last = d->xr_before = d->xr_after = -1;
    if (cfg->xready == PS_XREADY_TOGGLE || cfg->xready == PS_XREADY_PRIME || cfg->xready == PS_XREADY_OBSERVE) {
        if (xready_open(d, err, len) != 0) goto fail;
        if (cfg->xready == PS_XREADY_PRIME) {
            const int lv = ps_read_xready(d);
            if (lv < 0) { snprintf(err, len, "XREADY2 read failed"); close(d->gpio_fd); d->gpio_fd = -1; goto fail; }
            ps_gate_prime(&d->gate, lv);
        }
    } else snprintf(d->gpio_desc, sizeof d->gpio_desc, "off (every tick, no XREADY read)");
    d->next_ns = 0;
    return 0;
fail:
    if (d->fd >= 0) close(d->fd);
    d->fd = -1;
    return -1;
}

int ps_info_line(ps_dev_t *d, char *out, size_t len)
{
    uint8_t mode = 0xff, bpw = 0;
    uint32_t speed = 0;
    char kick[64] = "";
    if ((d->cfg.xready == PS_XREADY_PRIME || d->cfg.xready == PS_XREADY_TOGGLE) && d->gate.kick_after > 0)
        snprintf(kick, sizeof kick, ", kick: every %d%s tick without a toggle transfers", d->gate.kick_after,
                 d->gate.kick_after == 1 ? "st" : d->gate.kick_after == 2 ? "nd" : d->gate.kick_after == 3 ? "rd" : "th");
    ioctl(d->fd, SPI_IOC_RD_MODE, &mode);
    ioctl(d->fd, SPI_IOC_RD_BITS_PER_WORD, &bpw);
    ioctl(d->fd, SPI_IOC_RD_MAX_SPEED_HZ, &speed);
    return snprintf(out, len, "dev %s: mode %u (read back), bpw %u, %u Hz, word swap %s, CS %s, period %d us, min idle gap %d us%s | XREADY%s: %s%s",
                    d->cfg.dev, mode, bpw, speed, d->swap ? "on (stock)" : "off",
                    d->cs_desc, d->cfg.period_us, d->cfg.min_gap_us,
                    d->cfg.min_gap_us > 0 ? "" : " (old fixed grid: back to back after a late tick)",
                    d->cfg.xready == PS_XREADY_PRIME ? " (primed)" : d->cfg.xready == PS_XREADY_OBSERVE ? " (observe: read only, every tick transfers)" : "",
                    d->gpio_desc, kick);
}

/* [panelcs] chip select: does the controller have cs-gpios (GPIO CS) or not (native SS)? Then, for PS_CS_HW, set
 * SPI_CS_WORD through SPI_IOC_WR_MODE32; a kernel without the spidev patch refuses it (-EINVAL): PS_CS_SPLIT. */
static void cs_setup(ps_dev_t *d, const char *base)
{
    static const char *const ctl[] = { "device/../of_node", "device/../../of_node", "device/../../../of_node" };
    char p[PATH_MAX], q[PATH_MAX + 16];
    const char *how;
    int i;
    d->cs_native = -1;
    for (i = 0; i < 3; i++) {           /* spiB.1 -> spi_master/spiB -> 2008000.spi: the first of_node with "compatible"
                                         * that is not the subucom node itself */
        char nm[64];
        snprintf(p, sizeof p, "/sys/class/spidev/%s/%s", base, ctl[i]);
        snprintf(q, sizeof q, "%s/name", p);
        if (read_file_line(q, nm, sizeof nm) != 0 || !strcmp(nm, "subucom")) continue;
        snprintf(q, sizeof q, "%s/cs-gpios", p);
        d->cs_native = access(q, F_OK) != 0;
        break;
    }
    d->cs_eff = d->cfg.cs_mode;
    how = "";
    if (d->cfg.cs_mode == PS_CS_HW) {
        uint32_t m = (uint32_t)d->cfg.mode | SPI_CS_WORD, rb = 0;
        if (ioctl(d->fd, SPI_IOC_WR_MODE32, &m) < 0 || ioctl(d->fd, SPI_IOC_RD_MODE32, &rb) < 0 || !(rb & SPI_CS_WORD)) {
            const uint8_t m8 = (uint8_t)d->cfg.mode;
            ioctl(d->fd, SPI_IOC_WR_MODE, &m8);   /* as before */
            d->cs_eff = PS_CS_SPLIT;
            how = " (kernel refused SPI_CS_WORD: no spidev patch 0009; fell back to split)";
        }
    }
    snprintf(d->cs_desc, sizeof d->cs_desc, "%s%s, %s", ps_cs_mode_name(d->cs_eff), how,
             d->cs_eff == PS_CS_HW ? (d->cs_native == 1 ? "one transfer per frame, SS per 32-bit word in hardware (native SS1)"
                                      : d->cs_native == 0 ? "one ioctl per frame, the SPI core splits it per word (GPIO CS)"
                                                          : "one transfer per frame, SPI_CS_WORD (CS kind unknown)")
             : d->cs_eff == PS_CS_SPLIT ? (d->cs_native == 1 ? "32 transfers per frame (native SS1)" : "32 transfers per frame (GPIO CS)")
             : "one transfer, CS held for the frame (native SS1 with DMA: per word anyway)");
}

static void spin_until(long long t) { while (now_ns() < t) {} }

int ps_cycle(ps_dev_t *d, const uint8_t tx[PS_FRAME], uint8_t rx[PS_FRAME])
{
    struct spi_ioc_transfer t[PS_FRAME / 4];
    struct timespec ts;
    ps_tickrec_t rec;
    long long start, wake, t0, t1;
    const long tickno = d->gate.ticks + 1;
    const int inject = d->cfg.inject_every > 0 && tickno % d->cfg.inject_every == 0;
    int g, c;
    if (d->fd < 0) return -1;
    c = ps_tx_check_armed(tx, d->standby_armed);
    if (c != 0) { fprintf(stderr, "panel612: frame refused: %s\n", ps_tx_check_str(c)); return -3; }
    memset(&rec, 0, sizeof rec);
    /* [panelfix] when: the 3 ms grid, but never sooner than min_gap after the previous exchange ended (ps_sched_t) */
    start = ps_sched_start(&d->sched, now_ns());
    if (inject && d->cfg.inject_gap_us > 0 && d->sched.last_end_ns) {   /* tool A/B: a deliberately short idle gap */
        start = d->sched.last_end_ns + d->cfg.inject_gap_us * 1000LL;
        d->sched.next_ns = start;
        d->injected++;
    }
    d->next_ns = start;
    d->overruns = d->sched.resyncs;
    ts.tv_sec = (time_t)(start / 1000000000LL);
    ts.tv_nsec = (long)(start % 1000000000LL);
    if (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) return -2;
    wake = now_ns();
    ps_timing_add(&d->late_t, wake - start);           /* [panelstab] wake-up lateness */
    rec.late_us = (int)((wake - start) / 1000);
    if (inject && d->cfg.inject_late_us > 0) {         /* tool A/B: a late tick (as a preempted reader would be) */
        spin_until(wake + d->cfg.inject_late_us * 1000LL);
        d->injected++;
    }
    if (d->cfg.xready == PS_XREADY_OBSERVE) {           /* [panelstab] read only: the transfer happens regardless */
        const int v = ps_read_xready(d);
        d->xr_before = v;
        if (v >= 0) {
            d->xr_reads++;
            if (v) d->xr_ones++;
            if (d->xr_last >= 0 && v != d->xr_last) d->xr_toggles++;
            d->xr_last = v;
        }
        d->gate.ticks++; d->gate.xfers++;
    } else if (d->cfg.xready != PS_XREADY_OFF) {
        g = ps_gate_tick(&d->gate, gate_read, gate_delay, d);
        if (g < 0) return -4;
        if (g == 0) {
            rec.kind = -1; rec.gap_us = -1; rec.wait_us = (int)((now_ns() - wake) / 1000);
            ps_ring_add(&d->ring, &rec);
            return 0;
        }
        rec.kicked = g == 2;
    } else { d->gate.ticks++; d->gate.xfers++; }
    if (d->swap) ps_swab32_buf(d->wire_tx, tx, PS_FRAME); else memcpy(d->wire_tx, tx, PS_FRAME);
    memset(t, 0, sizeof t);
    {   /* [panelcs] split: 32 transfers of 4 bytes, CS released between them (cs_change; the core waits its default
         * 10 us); hw (SPI_CS_WORD set at open) / frame: one 128-byte transfer */
        const int nt = d->cs_eff == PS_CS_SPLIT ? PS_FRAME / 4 : 1, tl = PS_FRAME / nt;
        int k;
        for (k = 0; k < nt; k++) {
            t[k].tx_buf = (uintptr_t)(d->wire_tx + k * tl);
            t[k].rx_buf = (uintptr_t)(d->wire_rx + k * tl);
            t[k].len = (uint32_t)tl;
            t[k].speed_hz = d->cfg.speed_hz;
            t[k].bits_per_word = (uint8_t)d->cfg.bpw;
            t[k].cs_change = k < nt - 1;
        }
        {
            int ir;
            t0 = now_ns();
            rec.wait_us = (int)((t0 - wake) / 1000);
            if (d->sched.last_end_ns) {                 /* [panelfix] the idle time the MCU got since the last frame */
                ps_timing_add(&d->gap_t, t0 - d->sched.last_end_ns);
                rec.gap_us = (int)((t0 - d->sched.last_end_ns) / 1000);
            } else rec.gap_us = -1;
            if (inject && d->cfg.inject_stretch_us > 0 && nt > 1) {   /* tool A/B: a stretched exchange */
                ir = ioctl(d->fd, SPI_IOC_MESSAGE(nt / 2), t);
                if (ir >= 0) {
                    spin_until(now_ns() + d->cfg.inject_stretch_us * 1000LL);
                    ir = ioctl(d->fd, SPI_IOC_MESSAGE(nt - nt / 2), t + nt / 2);
                }
                d->injected++;
            } else if (inject && d->cfg.inject_stretch_us > 0) {     /* [panelcs] one transfer: two halves of 16 words */
                struct spi_ioc_transfer h = t[0];
                h.len = PS_FRAME / 2;
                ir = ioctl(d->fd, SPI_IOC_MESSAGE(1), &h);
                if (ir >= 0) {
                    spin_until(now_ns() + d->cfg.inject_stretch_us * 1000LL);
                    h.tx_buf += PS_FRAME / 2;
                    h.rx_buf += PS_FRAME / 2;
                    ir = ioctl(d->fd, SPI_IOC_MESSAGE(1), &h);
                }
                d->injected++;
            } else
            ir = ioctl(d->fd, SPI_IOC_MESSAGE(nt), t);
            t1 = now_ns();
            ps_sched_done(&d->sched, t1);
            ps_timing_add(&d->xfer_t, t1 - t0);         /* [panelstab] the whole frame (split: 32 IRQ waits) */
            rec.xfer_us = (int)((t1 - t0) / 1000);
            if (ir < 0) { d->xfer_errors++; rec.kind = -1; ps_ring_add(&d->ring, &rec); return -5; }
        }
    }
    if (d->cfg.xready == PS_XREADY_OBSERVE) {           /* [panelstab] did the line move during this transfer? */
        const int v = ps_read_xready(d);
        d->xr_after = v;
        if (v >= 0) {
            d->xr_reads++;
            if (v) d->xr_ones++;
            if (d->xr_before >= 0 && v != d->xr_before) d->xr_toggles_in_xfer++;
            if (d->xr_last >= 0 && v != d->xr_last) d->xr_toggles++;
            d->xr_last = v;
        }
    }
    if (tx[0] == 0x02) d->sent_valid = 1;
    if (d->have_prev_tx && memcmp(d->prev_tx, tx, PS_FRAME)) { d->tx_changes++; rec.tx_changed = 1; }
    memcpy(d->prev_tx, tx, PS_FRAME);
    d->have_prev_tx = 1;
    if (d->swap) ps_swab32_buf(rx, d->wire_rx, PS_FRAME); else memcpy(rx, d->wire_rx, PS_FRAME);
    rec.kind = (signed char)ps_rx_check(rx);
    if (rec.kicked && rec.kind == PS_RX_OK) d->kick_good++;
    ps_ring_add(&d->ring, &rec);
    return 1;
}

int ps_arm_standby(ps_dev_t *d, unsigned magic)
{
    if (magic != PS_STANDBY_MAGIC) return -1;
    d->standby_armed = 1;
    return 0;
}

void ps_close(ps_dev_t *d, int hard_mute)
{
    if (d->fd < 0) return;
    if (d->sent_valid) {               /* only if we ever sent a valid frame: else the MCU's LEDs stay untouched */
        ps_leds_t l;
        uint8_t f[PS_FRAME], rx[PS_FRAME];
        int sent = 0, ticks;
        ps_leds_init(&l, 4, hard_mute);
        ps_tx_build(&l, f);
        for (ticks = 0; ticks < 60 && sent < 8; ticks++) {
            const int r = ps_cycle(d, f, rx);
            if (r == 1) sent++;
            else if (r < 0 && r != -2) break;
        }
        fprintf(stderr, "panel612: close: all-off frame sent %d times\n", sent);
    }
    if (d->gpio_fd >= 0) close(d->gpio_fd);
    close(d->fd);
    d->fd = d->gpio_fd = -1;
}
#endif
