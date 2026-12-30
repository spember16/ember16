/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] stock backend of plat_gpio.h: Pioneer's /dev/gpiodrv, opened O_WRONLY; a line is set by lseek(line) + a
 * 1-byte write of the level (moved unchanged from juce/app/mix/Dsf.h). */
#ifndef SP16_PLAT_GPIO_STOCK_H
#define SP16_PLAT_GPIO_STOCK_H
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#define PLAT_GPIO_DEV "/dev/gpiodrv"

static inline int plat_gpio_open(void) { return open(PLAT_GPIO_DEV, O_WRONLY); }
static inline int plat_gpio_write(int h, int line, unsigned char level)
{
    if (!plat_gpio_may_write(line)) { errno = EPERM; return -1; }
    if (lseek(h, line, SEEK_SET) < 0 || write(h, &level, 1) < 0) return -1;
    return 0;
}
static inline void plat_gpio_close(int h) { close(h); }

#endif
