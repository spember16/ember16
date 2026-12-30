/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] stock backend of plat_dsf.h: Pioneer's /dev/dac_spi4.0, opened O_WRONLY; one code = a 2-byte write, u16
 * little-endian (the stock driver ORs in the DAC7811 control nibble itself: dac_spi.c:155 tx[1] = 0x10 | (tx[1] & 0x0F)).
 * Moved unchanged from juce/app/mix/Dsf.h (dsf::frame there is the same byte order, kept for tools/mixbus_test). */
#ifndef SP16_PLAT_DSF_STOCK_H
#define SP16_PLAT_DSF_STOCK_H
#include <fcntl.h>
#include <unistd.h>

#define PLAT_DSF_DAC_DEV "/dev/dac_spi4.0"

static inline int plat_dsf_dac_open(void) { return open(PLAT_DSF_DAC_DEV, O_WRONLY); }
static inline int plat_dsf_dac_write(int h, unsigned code)
{
    unsigned char f[2];
    f[0] = (unsigned char)(code & 0xff); f[1] = (unsigned char)(code >> 8 & 0xff);
    return (int)write(h, f, 2);
}
static inline void plat_dsf_dac_close(int h) { close(h); }

#endif
