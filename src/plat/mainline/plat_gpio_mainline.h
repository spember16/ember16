/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] mainline (Linux 6.12) backend of plat_gpio.h: gpio-cdev (uAPI v2), OUTPUT ONLY, exactly the two lines the
 * app drives:
 *   133 = GPIO5_IO05 SEL_xDSF/THRU (where the analog filter sits; stock writes 1 in filter MASTER + ACTIVE, else 0)
 *   134 = GPIO5_IO06 LMT_xOFF/ON (input limiter, 1 = on)
 * [hwpins] Found by their DT line names ("SEL_xDSF_THRU" / "LMT_xOFF_ON", newkernel gpio-line-names), else as offsets
 * 5 / 6 of the chip labelled "20ac000.gpio" (GPIO5), never by gpiochip number. Both lines are requested in ONE
 * GPIO_V2_GET_LINE_IOCTL on the first write of either, as outputs, with the initial levels in the request: the written
 * line at its level, the other at 0 (the kernel's boot level). The line fd is kept; later writes are
 * GPIO_V2_LINE_SET_VALUES_IOCTL on that one line (mask by position). The writes come from juce/app/mix/Dsf.h at the
 * same levels and moments as on stock (/dev/gpiodrv): nothing here decides a level.
 * Nothing here ever reads a line value (H-05): the request is output-only and no GET_VALUES call exists.
 * Clean exit: plat_gpio_close (dsf::Writer's destructor, a static destroyed at exit) and an atexit hook write 0 to both
 * lines, then release them (the pads stay outputs at 0: gpio-mxc keeps the level on release).
 *
 * Kernel side: the lines must not be permanent hogs. newkernel patch 0010 ("pioneer,release-after-init") sets the boot
 * level 0 and frees them. A kernel without it: lineinfo says "used", nothing is requested (EBUSY), that is logged ONCE
 * and every later write returns 0 quietly (the filter path then only computes, as when /dev/gpiodrv is missing on
 * stock). */
#ifndef SP16_PLAT_GPIO_MAINLINE_H
#define SP16_PLAT_GPIO_MAINLINE_H
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat_gpiocdev_mainline.h"

#define PLAT_GPIO_DEV "gpio-cdev (SEL_xDSF_THRU / LMT_xOFF_ON)"
#define PLAT_GPIO_CHIP_LABEL "20ac000.gpio"            /* i.MX6Q GPIO5 */

typedef struct { int fd; int failed; int level[2]; } plat_ml_gpio_t;   /* level [0] = 133, [1] = 134; -1 = unknown */
static inline plat_ml_gpio_t *plat_ml_gpio(void)
{
    static plat_ml_gpio_t g = { -1, 0, { -1, -1 } };
    return &g;
}

/* write 0 to both lines and release them (clean exit). Safe to call twice. */
static inline void plat_ml_gpio_release(void)
{
    plat_ml_gpio_t *g = plat_ml_gpio();
#if PLAT_GCD_HAVE
    if (g->fd < 0) return;
    if (plat_gcd_set(g->fd, 0, 3) < 0)
        fprintf(stderr, "[sp16-mod] app: gpio: lines 133 / 134 <- 0 at exit: %s\n", strerror(errno));
    else
        fprintf(stderr, "[sp16-mod] app: gpio: lines 133 / 134 <- 0 at exit, released\n");
    PLAT_GCD_CLOSE(g->fd);
#endif
    g->fd = -1;
    g->level[0] = g->level[1] = -1;
}
static inline void plat_ml_gpio_atexit(void) { plat_ml_gpio_release(); }

static inline int plat_gpio_open(void) { return 0; }  /* nothing to open: both lines are requested on the first write */

static inline int plat_gpio_write(int h, int line, unsigned char level)
{
    plat_ml_gpio_t *g = plat_ml_gpio();
    const int i = line == PLAT_GPIO_LINE_DSF_SEL ? 0 : 1;
    (void)h;
    if (!plat_gpio_may_write(line)) { errno = EPERM; return -1; }
    level = level ? 1 : 0;
#if PLAT_GCD_HAVE
    if (g->fd < 0) {
        static const char *const names[2] = { "SEL_xDSF_THRU", "LMT_xOFF_ON" };
        static const int fallback[2] = { 5, 6 };
        char chip[32], why[192];
        unsigned off[2];
        const unsigned bits = (unsigned)level << i;          /* the other line: 0, the kernel's boot level */
        if (g->failed) return 0;                             /* logged once; carry on (see the top) */
        if (plat_gcd_find(names, fallback, 2, PLAT_GPIO_CHIP_LABEL, chip, sizeof chip, off) != 0) {
            fprintf(stderr, "[sp16-mod] app: gpio: lines 133 / 134: no gpiochip has them (by name or %s lines 5 / 6): not driven\n",
                    PLAT_GPIO_CHIP_LABEL);
            g->failed = 1; errno = ENODEV; return -1;
        }
        g->fd = plat_gcd_request(chip, off, 2, bits, "ember16", why, sizeof why);
        if (g->fd < 0) {
            const int e = errno;
            fprintf(stderr, "[sp16-mod] app: gpio: lines 133 / 134: %s%s: not driven\n", why,
                    e == EBUSY ? " (old kernel)" : "");
            g->failed = 1; errno = e; return -1;
        }
        g->level[0] = i == 0 ? level : 0;
        g->level[1] = i == 1 ? level : 0;
        atexit(plat_ml_gpio_atexit);
        fprintf(stderr, "[sp16-mod] app: gpio: lines 133 = SEL_xDSF_THRU (%s line %u), 134 = LMT_xOFF_ON (%s line %u): "
                "outputs, first levels %d / %d\n", chip, off[0], chip, off[1], g->level[0], g->level[1]);
        return 0;
    }
    if (g->level[i] == level) return 0;
    if (plat_gcd_set(g->fd, (unsigned)level << i, 1u << i) < 0) return -1;
    g->level[i] = level;
    return 0;
#else
    (void)g; (void)i; errno = ENODEV; return -1;
#endif
}

/* clean exit: both lines to 0, then released */
static inline void plat_gpio_close(int h) { (void)h; plat_ml_gpio_release(); }

#endif
