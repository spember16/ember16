/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] Board GPIO lines (sp16_hal_gpio.h): OUTPUT ONLY. There is deliberately no read call: the newkernel project's
 * H-05 rule (docs/DEV-GROUP-ROADMAP.md, newkernel bde5823: "NEVER read() pins {5, 93, 126, 133, 134, 159}", pin 93
 * cuts the unit's power) is kept by construction. Which lines the app may drive is plat_gpio_may_write(): exactly the
 * two the app drives today (the analog filter's SEL line 133 and the soft limiter line 134, src/plat/plat_dsf.h).
 * Handles are ints (-1 = none). See src/plat/plat.h for the backend switch. */
#ifndef SP16_PLAT_GPIO_H
#define SP16_PLAT_GPIO_H
#include "plat.h"

#define PLAT_GPIO_LINE_DSF_SEL 133          /* GPIO5_IO05: SEL_xDSF / THRU, the filter in the MAIN path or on the loop */
#define PLAT_GPIO_LINE_LIMITER 134          /* GPIO5_IO06: soft limiter */

/* 1 = the app may drive this line (anything else is refused by plat_gpio_write, errno EPERM) */
static inline int plat_gpio_may_write(int line) { return line == PLAT_GPIO_LINE_DSF_SEL || line == PLAT_GPIO_LINE_LIMITER; }

/* open the line writer; handle or -1 (errno) */
static inline int plat_gpio_open(void);
/* set one line to level 0 / 1; < 0 = failed (errno) */
static inline int plat_gpio_write(int h, int line, unsigned char level);
static inline void plat_gpio_close(int h);

#if SP16_PLAT_STOCK
#include "stock/plat_gpio_stock.h"
#else
#include "mainline/plat_gpio_mainline.h"
#endif
#endif
