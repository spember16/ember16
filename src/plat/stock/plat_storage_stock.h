/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] stock backend of plat_storage.h: stock's own mounts (/root/data = UBIFS on NAND, or the boot menu's bind of
 * our data folder over it; /mnt/emmc = the eMMC FAT volume; the first stick at /media/usb1/sda1). Moved unchanged from
 * the literals across src/ and juce/app/. */
#ifndef SP16_PLAT_STORAGE_STOCK_H
#define SP16_PLAT_STORAGE_STOCK_H

#define PLAT_DATA_DIR "/root/data"
#define PLAT_EMMC_DIR "/mnt/emmc"
#define PLAT_MEDIA_DIR "/media/"
#ifndef PLAT_STICK_DIR                                 /* (a test may put its own folder here) */
#define PLAT_STICK_DIR "/media/usb1/sda1"
#endif

static inline void plat_storage_finish(void) {}         /* [emmc612] */
static inline void plat_storage_prepare(void) {}        /* [ember16-612] nothing on stock: the mounts are stock's */

#endif
