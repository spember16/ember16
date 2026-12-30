/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] The analog filter (sp16_hal_dsf.h): the HP CUTOFF DAC (DAC7811) and the board lines the filter path uses
 * (plat_gpio.h: SEL 133, limiter 134). The DAC takes a 12-bit code 4..3276 (the clamp and the glide stay in
 * juce/app/mix/Dsf.h); the backend turns it into the wire word. Handles are ints (-1 = none). Thread: the panel RX
 * thread (one write per 3 ms frame at most). See src/plat/plat.h for the backend switch. */
#ifndef SP16_PLAT_DSF_H
#define SP16_PLAT_DSF_H
#include "plat.h"
#include "plat_gpio.h"

/* open the DAC; handle or -1 (errno) */
static inline int plat_dsf_dac_open(void);
/* write one code (4..3276); < 0 = failed (errno) */
static inline int plat_dsf_dac_write(int h, unsigned code);
static inline void plat_dsf_dac_close(int h);

#if SP16_PLAT_STOCK
#include "stock/plat_dsf_stock.h"
#else
#include "mainline/plat_dsf_mainline.h"
#endif
#endif
