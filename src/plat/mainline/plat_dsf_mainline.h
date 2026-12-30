/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] mainline (Linux 6.12) backend of plat_dsf.h: the HP CUTOFF DAC (TI DAC7811) on /dev/spidev4.0 (DTS ecspi5
 * dac@0). Proven on the unit on 6.12: SPI mode 1, 16-bit words, 1.5 MHz, wire word 0x1000 | code (the control nibble
 * Pioneer's dac_spi driver added: dac_spi.c:155 tx[1] = 0x10 | (tx[1] & 0x0F) = "load and update").
 * With bits_per_word 16 the controller sends each native u16 MSB first, so the buffer holds the word as a u16.
 * The code is clamped to 4..3276 here as well (Dsf.h clamps too: stock's range).
 * Safety: only spidevB.0 whose DT node is "dac" is opened; any other node is refused. */
#ifndef SP16_PLAT_DSF_MAINLINE_H
#define SP16_PLAT_DSF_MAINLINE_H
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#ifdef __linux__
#include <fcntl.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>
#endif

#define PLAT_DSF_DAC_DEV "/dev/spidev4.0"
#define PLAT_DSF_DAC_HZ 1500000u

/* the 16-bit word on the wire for one code (pure; tools/plat612_test.c) */
static inline uint16_t plat_dsf_word(unsigned code)
{
    if (code < 4) code = 4;
    if (code > 3276) code = 3276;
    return (uint16_t)(0x1000u | (code & 0x0fffu));
}

#ifdef __linux__
static inline int plat_dsf_dac_open(void)
{
    char name[32] = "";
    uint8_t mode = SPI_MODE_1, bpw = 16;
    uint32_t hz = PLAT_DSF_DAC_HZ;
    int fd;
    FILE *f = fopen("/sys/class/spidev/spidev4.0/device/of_node/name", "r");
    if (f) { if (!fgets(name, sizeof name, f)) name[0] = 0; fclose(f); }
    name[strcspn(name, "\n")] = 0;
    if (strcmp(name, "dac") != 0) {
        fprintf(stderr, "[sp16-mod] app: ANALOG FILTER: %s: DT node is \"%s\", not \"dac\": not opened\n", PLAT_DSF_DAC_DEV, name);
        errno = ENODEV; return -1;
    }
    fd = open(PLAT_DSF_DAC_DEV, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    if (ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0 || ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bpw) < 0 ||
        ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz) < 0) {
        const int e = errno;
        fprintf(stderr, "[sp16-mod] app: ANALOG FILTER: %s config: %s\n", PLAT_DSF_DAC_DEV, strerror(e));
        close(fd); errno = e; return -1;
    }
    return fd;
}
static inline int plat_dsf_dac_write(int h, unsigned code)
{
    uint16_t w = plat_dsf_word(code);
    struct spi_ioc_transfer t;
    memset(&t, 0, sizeof t);
    t.tx_buf = (uintptr_t)&w;
    t.len = 2;
    t.speed_hz = PLAT_DSF_DAC_HZ;
    t.bits_per_word = 16;
    return ioctl(h, SPI_IOC_MESSAGE(1), &t) < 0 ? -1 : 2;
}
static inline void plat_dsf_dac_close(int h) { close(h); }
#else
static inline int plat_dsf_dac_open(void) { errno = ENODEV; return -1; }
static inline int plat_dsf_dac_write(int h, unsigned code) { (void)h; (void)plat_dsf_word(code); errno = ENODEV; return -1; }
static inline void plat_dsf_dac_close(int h) { (void)h; }
#endif

#endif
