/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [hwpins] mainline (Linux 6.12): the gpio-cdev (uAPI v2) helper shared by plat_gpio_mainline.h (SEL_xDSF_THRU /
 * LMT_xOFF_ON) and plat_midi_mainline.h (MIDI_PASS). OUTPUT ONLY: a request here never carries the INPUT flag and no
 * GET_VALUES call exists (H-05: never read these board lines).
 *
 *   plat_gcd_find     the chip + offsets of n lines: by DT line name (gpio-line-names) when ONE chip has all of them,
 *                     else the chip whose label is `label` at the fallback offsets. Never by gpiochip number.
 *   plat_gcd_request  ONE GPIO_V2_GET_LINE_IOCTL for the n lines as outputs, the initial levels in the request (bit i
 *                     = offsets[i]). A line already in use (a permanent DTS hog: a kernel without newkernel patch 0010
 *                     "pioneer,release-after-init") fails with errno EBUSY before anything is requested.
 *   plat_gcd_set      GPIO_V2_LINE_SET_VALUES_IOCTL: bits / mask by position in the request.
 *
 * The system calls go through PLAT_GCD_OPEN / PLAT_GCD_IOCTL / PLAT_GCD_CLOSE so tools/gpio612_test.c can run this on
 * the Mac against a fake gpiochip (PLAT_GCD_FAKE). */
#ifndef SP16_PLAT_GPIOCDEV_MAINLINE_H
#define SP16_PLAT_GPIOCDEV_MAINLINE_H
#include <errno.h>
#include <stdio.h>
#include <string.h>
#if defined(__linux__) || defined(PLAT_GCD_FAKE)
#define PLAT_GCD_HAVE 1
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "../gpio_uapi_compat.h"
#ifndef PLAT_GCD_OPEN
#define PLAT_GCD_OPEN(p) open((p), O_RDWR | O_CLOEXEC)
#define PLAT_GCD_IOCTL(fd, req, arg) ioctl((fd), (req), (arg))
#define PLAT_GCD_CLOSE(fd) close(fd)
#endif

#define PLAT_GCD_MAX 4

/* 0 = found: chip path in `chip`, offsets in `off` */
static inline int plat_gcd_find(const char *const *names, const int *fallback, int n, const char *label,
                                char *chip, size_t clen, unsigned *off)
{
    int pass, i, j;
    if (n < 1 || n > PLAT_GCD_MAX) { errno = EINVAL; return -1; }
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < 16; i++) {
            char p[32];
            struct gpiochip_info ci;
            int fd, found = 0;
            unsigned k, got[PLAT_GCD_MAX];
            snprintf(p, sizeof p, "/dev/gpiochip%d", i);
            fd = PLAT_GCD_OPEN(p);
            if (fd < 0) continue;
            memset(&ci, 0, sizeof ci);
            if (PLAT_GCD_IOCTL(fd, GPIO_GET_CHIPINFO_IOCTL, &ci) < 0) { PLAT_GCD_CLOSE(fd); continue; }
            if (pass == 0) {
                for (j = 0; j < n; j++) got[j] = ~0u;
                for (k = 0; k < ci.lines; k++) {
                    struct gpio_v2_line_info li;
                    memset(&li, 0, sizeof li);
                    li.offset = k;
                    if (PLAT_GCD_IOCTL(fd, GPIO_V2_GET_LINEINFO_IOCTL, &li) < 0) continue;
                    for (j = 0; j < n; j++)
                        if (got[j] == ~0u && li.name[0] && !strcmp(li.name, names[j])) { got[j] = k; found++; }
                }
                if (found == n) {
                    PLAT_GCD_CLOSE(fd); snprintf(chip, clen, "%s", p);
                    for (j = 0; j < n; j++) off[j] = got[j];
                    return 0;
                }
            } else if (!strcmp(ci.label, label)) {
                for (j = 0; j < n; j++) if ((unsigned)fallback[j] >= ci.lines) break;
                if (j == n) {
                    PLAT_GCD_CLOSE(fd); snprintf(chip, clen, "%s", p);
                    for (j = 0; j < n; j++) off[j] = (unsigned)fallback[j];
                    return 0;
                }
            }
            PLAT_GCD_CLOSE(fd);
        }
    errno = ENODEV;
    return -1;
}

/* one request for n lines as outputs, initial level of line i = bit i of `bits`; line fd or -1 (errno; EBUSY = a line
 * is held, e.g. a permanent DTS hog). why gets a one-line reason on failure. */
static inline int plat_gcd_request(const char *chip, const unsigned *off, int n, unsigned bits, const char *consumer,
                                   char *why, size_t wlen)
{
    struct gpio_v2_line_request rq;
    int fd, i;
    if (n < 1 || n > PLAT_GCD_MAX) { errno = EINVAL; return -1; }
    fd = PLAT_GCD_OPEN(chip);
    if (fd < 0) { const int e = errno; snprintf(why, wlen, "%s: %s", chip, strerror(e)); errno = e; return -1; }
    for (i = 0; i < n; i++) {
        struct gpio_v2_line_info li;
        memset(&li, 0, sizeof li);
        li.offset = off[i];
        if (PLAT_GCD_IOCTL(fd, GPIO_V2_GET_LINEINFO_IOCTL, &li) == 0 && (li.flags & GPIO_V2_LINE_FLAG_USED)) {
            snprintf(why, wlen, "%s line %u is held by \"%s\" (a permanent DTS hog: this kernel has no "
                     "release-after-init, newkernel patch 0010)", chip, off[i], li.consumer);
            PLAT_GCD_CLOSE(fd); errno = EBUSY; return -1;
        }
    }
    memset(&rq, 0, sizeof rq);
    for (i = 0; i < n; i++) rq.offsets[i] = off[i];
    rq.num_lines = (unsigned)n;
    rq.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;          /* output only: never an input request on these (H-05) */
    rq.config.num_attrs = 1;
    rq.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
    rq.config.attrs[0].attr.values = bits & ((1u << n) - 1);
    rq.config.attrs[0].mask = (1u << n) - 1;
    snprintf(rq.consumer, sizeof rq.consumer, "%s", consumer);
    if (PLAT_GCD_IOCTL(fd, GPIO_V2_GET_LINE_IOCTL, &rq) < 0) {
        const int e = errno;
        snprintf(why, wlen, "%s request: %s", chip, strerror(e));
        PLAT_GCD_CLOSE(fd); errno = e; return -1;
    }
    PLAT_GCD_CLOSE(fd);
    return rq.fd;
}

static inline int plat_gcd_set(int fd, unsigned bits, unsigned mask)
{
    struct gpio_v2_line_values v;
    memset(&v, 0, sizeof v);
    v.bits = bits & mask; v.mask = mask;
    return PLAT_GCD_IOCTL(fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &v) < 0 ? -1 : 0;
}
#else
#define PLAT_GCD_HAVE 0
#endif

#endif
