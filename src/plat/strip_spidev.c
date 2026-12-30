/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [strip612] Linux I/O of the 6.12 touch strip backend: /dev/spidev2.0 + GPIO4 lines 28 (xINT) and 25 (cdc_pcon)
 * through gpio-cdev. Stock reference: cdc_spi.c (GPLv2 1.30). See strip_spidev.h.
 *
 * Safety (enforced here, not left to callers):
 *  - only /dev/spidev2.0, as given and after realpath; its sysfs parent must be spi2.0 on the ECSPI3 controller
 *    (2010000.spi) and its of_node must be named "strip" (6.12 DTS strip@0). No other chip select is ever opened;
 *  - the only words sent are AD7147 command words (0xE000 / 0xE400 | 10-bit address), one register per CS frame;
 *    every write passes sc_write_allowed() (setup registers only, PWR_CONTROL only as 0x0270);
 *  - xINT (GPIO4_IO28) is only requested as an INPUT, and refused when in use or configured as an output;
 *  - cdc_pcon (GPIO4_IO25) is never driven low. Default: lineinfo only (no request: requesting it as an input would
 *    drop the drive if stock left it output-high after kexec). SC_PCON_ON requests it as output-high, as stock's
 *    probe does. There is no power cycle / hard reset anywhere in this module. */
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
#include "gpio_uapi_compat.h"            /* [hwpins] old sysroots have no gpio uAPI v2 (as panel_spidev.c) */
#include <linux/spi/spidev.h>
#include "strip_spidev.h"

#define GPIO4_LABEL "20a8000.gpio"     /* i.MX6Q GPIO4 (imx6qdl.dtsi gpio4: gpio@20a8000) */
#define LINE_PCON 25                   /* DISP0_DAT4 = GPIO4_IO25 "iMX_CDC_Pcon" (stock CDC_PCON) */
#define LINE_INT 28                    /* DISP0_DAT7 = GPIO4_IO28 "iMX_CDC_xINT" (stock CDC_INT), active low */
#define ECSPI3_NODE "2010000.spi"      /* i.MX6Q ECSPI3 base 0x02010000 */
#define MAX_WORDS 16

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

/* ---------------- SPI words ---------------- */
static int xfer_words(sc_dev_t *d, const uint32_t *w, uint32_t *rx, int n)
{
    struct spi_ioc_transfer t[MAX_WORDS];
    uint8_t tb[MAX_WORDS][4], rb[MAX_WORDS][4];
    int k;
    if (n < 1 || n > MAX_WORDS) return -1;
    memset(t, 0, sizeof t);
    memset(rb, 0, sizeof rb);
    for (k = 0; k < n; k++) {
        sc_word_bytes(w[k], d->cfg.bpw, tb[k]);
        t[k].tx_buf = (uintptr_t)tb[k];
        t[k].rx_buf = (uintptr_t)rb[k];
        t[k].len = 4;
        t[k].speed_hz = d->cfg.speed_hz;
        t[k].bits_per_word = (uint8_t)d->cfg.bpw;
        t[k].cs_change = k < n - 1;      /* CS negated between words, as stock SS_CTL; released after the last */
    }
    if (ioctl(d->fd, SPI_IOC_MESSAGE(n), t) < 0) { d->xfer_errors++; return -1; }
    d->words += n;
    if (rx) for (k = 0; k < n; k++) rx[k] = sc_bytes_word(rb[k], d->cfg.bpw);
    return 0;
}

static int io_read(void *ctx, uint16_t addr, int n, uint16_t *out)
{
    sc_dev_t *d = ctx;
    uint32_t w[MAX_WORDS], r[MAX_WORDS];
    int k;
    if (n < 1 || n > MAX_WORDS) return -1;
    for (k = 0; k < n; k++) w[k] = sc_word_read((uint16_t)(addr + k));
    if (xfer_words(d, w, r, n)) return -1;
    for (k = 0; k < n; k++) out[k] = (uint16_t)r[k];          /* data half (stock: rev_buf bytes 0, 1 per word) */
    return 0;
}

static int io_write(void *ctx, uint16_t addr, int n, const uint16_t *val)
{
    sc_dev_t *d = ctx;
    uint32_t w[MAX_WORDS];
    int k;
    if (n < 1 || n > MAX_WORDS) return -1;
    for (k = 0; k < n; k++) {
        if (sc_write_allowed((uint16_t)(addr + k), val[k]) != 0) {     /* the write gate: nothing else goes out */
            fprintf(stderr, "strip612: write refused: reg 0x%03x = %04x (not a setup register / value)\n", addr + k, val[k]);
            d->refused++;
            return -1;
        }
        w[k] = sc_word_write((uint16_t)(addr + k), val[k]);
    }
    return xfer_words(d, w, NULL, n);
}

static int io_int(void *ctx)
{
    sc_dev_t *d = ctx;
    struct gpio_v2_line_values v;
    if (d->int_fd < 0) return -1;
    v.bits = 0; v.mask = 1;
    if (ioctl(d->int_fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &v) < 0) return -1;
    return (int)(v.bits & 1);
}

static void io_sleep(void *ctx, int ms) { (void)ctx; usleep((useconds_t)ms * 1000); }

/* ---------------- GPIO ---------------- */
static int gpio4_open(char *p, size_t plen, char *err, size_t len)
{
    int i;
    for (i = 0; i < 16; i++) {
        struct gpiochip_info ci;
        int fd;
        snprintf(p, plen, "/dev/gpiochip%d", i);
        fd = open(p, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        memset(&ci, 0, sizeof ci);
        if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &ci) == 0 && strcmp(ci.label, GPIO4_LABEL) == 0 && ci.lines > LINE_INT) return fd;
        close(fd);
    }
    snprintf(err, len, "no gpiochip labelled %s (GPIO4) found", GPIO4_LABEL);
    return -1;
}

static int lineinfo(int fd, int line, struct gpio_v2_line_info *li)
{
    memset(li, 0, sizeof *li);
    li->offset = (uint32_t)line;
    return ioctl(fd, GPIO_V2_GET_LINEINFO_IOCTL, li);
}

static int gpio_setup(sc_dev_t *d, char *err, size_t len)
{
    char p[32];
    struct gpio_v2_line_info li;
    struct gpio_v2_line_request rq;
    const int fd = gpio4_open(p, sizeof p, err, len);
    if (fd < 0) {
        if (d->cfg.intr != SC_INT_OFF || d->cfg.pcon != SC_PCON_KEEP) return -1;
        snprintf(d->int_desc, sizeof d->int_desc, "off (treated as asserted every tick)");
        snprintf(d->pcon_desc, sizeof d->pcon_desc, "not checked (no GPIO4 chip)");
        return 0;
    }
    /* cdc_pcon: look first */
    if (lineinfo(fd, LINE_PCON, &li) < 0) { snprintf(err, len, "%s line %d lineinfo: %s", p, LINE_PCON, strerror(errno)); close(fd); return -1; }
    snprintf(d->pcon_desc, sizeof d->pcon_desc, "%s line %d \"%s\": %s%s%s", p, LINE_PCON, li.name,
             (li.flags & GPIO_V2_LINE_FLAG_OUTPUT) ? "output" : "input",
             (li.flags & GPIO_V2_LINE_FLAG_USED) ? ", used by " : ", free", (li.flags & GPIO_V2_LINE_FLAG_USED) ? li.consumer : "");
    if (d->cfg.pcon == SC_PCON_ON) {
        if (li.flags & GPIO_V2_LINE_FLAG_USED) { snprintf(err, len, "cdc_pcon %s line %d is in use by \"%s\": not touched", p, LINE_PCON, li.consumer); close(fd); return -1; }
        memset(&rq, 0, sizeof rq);
        rq.offsets[0] = LINE_PCON;
        rq.num_lines = 1;
        rq.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
        rq.config.num_attrs = 1;                                   /* the output value at request time: 1 */
        rq.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
        rq.config.attrs[0].attr.values = 1;
        rq.config.attrs[0].mask = 1;
        snprintf(rq.consumer, sizeof rq.consumer, "strip612-pcon");
        if (ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &rq) < 0) { snprintf(err, len, "cdc_pcon request: %s", strerror(errno)); close(fd); return -1; }
        d->pcon_fd = rq.fd;
        usleep(100000);                  /* stock ResetCDCProc: msleep(100) after cdc_pcon goes high */
        strncat(d->pcon_desc, " -> requested output HIGH (strip power on, 100 ms settle)", sizeof d->pcon_desc - strlen(d->pcon_desc) - 1);
    }
    /* xINT: input only */
    if (d->cfg.intr == SC_INT_GPIO) {
        if (lineinfo(fd, LINE_INT, &li) < 0) { snprintf(err, len, "%s line %d lineinfo: %s", p, LINE_INT, strerror(errno)); close(fd); return -1; }
        if (li.flags & GPIO_V2_LINE_FLAG_USED) { snprintf(err, len, "xINT %s line %d is in use by \"%s\": not touched (--int off to poll without it)", p, LINE_INT, li.consumer); close(fd); return -1; }
        if (li.flags & GPIO_V2_LINE_FLAG_OUTPUT) { snprintf(err, len, "xINT %s line %d is an OUTPUT: not touched (it must be an input; check the DTS)", p, LINE_INT); close(fd); return -1; }
        memset(&rq, 0, sizeof rq);
        rq.offsets[0] = LINE_INT;
        rq.num_lines = 1;
        rq.config.flags = GPIO_V2_LINE_FLAG_INPUT;
        snprintf(rq.consumer, sizeof rq.consumer, "strip612-xint");
        if (ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &rq) < 0) { snprintf(err, len, "xINT request: %s", strerror(errno)); close(fd); return -1; }
        d->int_fd = rq.fd;
        snprintf(d->int_desc, sizeof d->int_desc, "%s line %d \"%s\" input (active low)", p, LINE_INT, li.name);
    } else snprintf(d->int_desc, sizeof d->int_desc, "off (treated as asserted every tick)");
    close(fd);
    return 0;
}

/* ---------------- open / close ---------------- */
int sc_open(sc_dev_t *d, const sc_cfg_t *cfg, char *err, size_t len)
{
    char real[PATH_MAX], sys[PATH_MAX + 64], name[64], link[PATH_MAX];
    uint8_t mode, bpw;
    uint32_t speed;
    memset(d, 0, sizeof *d);
    d->fd = d->int_fd = d->pcon_fd = -1;
    d->cfg = *cfg;
    if (cfg->bpw != 8 && cfg->bpw != 32) { snprintf(err, len, "bpw must be 8 or 32"); return -1; }
    if (cfg->mode < 0 || cfg->mode > 3) { snprintf(err, len, "mode must be 0..3"); return -1; }
    if (cfg->speed_hz < 100000 || cfg->speed_hz > 5000000) { snprintf(err, len, "speed must be 100 kHz .. 5 MHz (stock 1.5 MHz)"); return -1; }
    if (sc_path_allowed(cfg->dev, err, len) != 0) return -1;
    if (!realpath(cfg->dev, real)) { snprintf(err, len, "%s: %s", cfg->dev, strerror(errno)); return -1; }
    if (sc_path_allowed(real, err, len) != 0) return -1;
    /* sysfs: spidev2.0's device must be spi2.0 under the ECSPI3 controller, DTS node strip@0 */
    snprintf(sys, sizeof sys, "/sys/class/spidev/spidev2.0/device");
    if (realpath(sys, link)) {
        const char *lb = strrchr(link, '/');
        lb = lb ? lb + 1 : link;
        if (strcmp(lb, "spi2.0") != 0) { snprintf(err, len, "%s is %s, not spi2.0", sys, lb); return -1; }
        if (!strstr(link, "/" ECSPI3_NODE "/")) { snprintf(err, len, "%s -> %s: not under the ECSPI3 controller %s", sys, link, ECSPI3_NODE); return -1; }
    } else if (!cfg->skip_of_check) { snprintf(err, len, "%s: %s (use --skip-of-check only if sysfs is missing)", sys, strerror(errno)); return -1; }
    if (!cfg->skip_of_check) {
        snprintf(sys, sizeof sys, "/sys/class/spidev/spidev2.0/device/of_node/name");
        if (read_file_line(sys, name, sizeof name) != 0) { snprintf(err, len, "%s: %s", sys, strerror(errno)); return -1; }
        if (strcmp(name, "strip") != 0) { snprintf(err, len, "%s: of_node is \"%s\", not \"strip\"", real, name); return -1; }
    }
    d->fd = open(real, O_RDWR | O_CLOEXEC);
    if (d->fd < 0) { snprintf(err, len, "%s: %s", real, strerror(errno)); return -1; }
    mode = (uint8_t)cfg->mode; bpw = (uint8_t)cfg->bpw; speed = cfg->speed_hz;
    if (ioctl(d->fd, SPI_IOC_WR_MODE, &mode) < 0) { snprintf(err, len, "SPI_IOC_WR_MODE %d: %s", cfg->mode, strerror(errno)); goto fail; }
    if (ioctl(d->fd, SPI_IOC_WR_BITS_PER_WORD, &bpw) < 0) { snprintf(err, len, "SPI_IOC_WR_BITS_PER_WORD %d: %s", cfg->bpw, strerror(errno)); goto fail; }
    if (ioctl(d->fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) < 0) { snprintf(err, len, "SPI_IOC_WR_MAX_SPEED_HZ: %s", strerror(errno)); goto fail; }
    if (gpio_setup(d, err, len) != 0) goto fail;
    d->io.read = io_read; d->io.write = io_write; d->io.int_level = io_int; d->io.sleep_ms = io_sleep; d->io.ctx = d;
    d->next_ns = 0;
    return 0;
fail:
    if (d->int_fd >= 0) close(d->int_fd);
    if (d->pcon_fd >= 0) close(d->pcon_fd);
    if (d->fd >= 0) close(d->fd);
    d->fd = d->int_fd = d->pcon_fd = -1;
    return -1;
}

int sc_info_line(sc_dev_t *d, char *out, size_t len)
{
    uint8_t mode = 0xff, bpw = 0;
    uint32_t speed = 0;
    ioctl(d->fd, SPI_IOC_RD_MODE, &mode);
    ioctl(d->fd, SPI_IOC_RD_BITS_PER_WORD, &bpw);
    ioctl(d->fd, SPI_IOC_RD_MAX_SPEED_HZ, &speed);
    return snprintf(out, len, "dev %s: mode %u (read back), bpw %u, %u Hz, CS per 32-bit word, period %d us\n  xINT: %s\n  cdc_pcon: %s",
                    d->cfg.dev, mode, bpw, speed, d->cfg.period_us, d->int_desc, d->pcon_desc);
}

int sc_wait_tick(sc_dev_t *d)
{
    struct timespec ts;
    const long long per = (long long)d->cfg.period_us * 1000LL;
    if (!d->next_ns) d->next_ns = now_ns();
    d->next_ns += per;
    {
        const long long now = now_ns();
        if (now > d->next_ns + per) { d->overruns++; d->next_ns = now; }
    }
    ts.tv_sec = (time_t)(d->next_ns / 1000000000LL);
    ts.tv_nsec = (long)(d->next_ns % 1000000000LL);
    return clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR ? -1 : 0;
}

void sc_close(sc_dev_t *d)
{
    if (d->int_fd >= 0) close(d->int_fd);
    if (d->pcon_fd >= 0) close(d->pcon_fd);
    if (d->fd >= 0) close(d->fd);
    d->fd = d->int_fd = d->pcon_fd = -1;
}
#endif
