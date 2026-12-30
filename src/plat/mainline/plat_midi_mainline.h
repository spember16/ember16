/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] mainline (Linux 6.12) backend of plat_midi.h. The 6.12 kernel has no ALSA sequencer (CONFIG_SND_SEQUENCER off,
 * no /proc/asound/seq on the unit 2026-12-17), so MIDI is raw MIDI (src/midi_raw.c): the DIN port is the
 * serial-generic card with id "SerialMIDI0" (driver SerialMIDI, "Serial MIDI device at serial0"), device 0, opened by
 * card id because card numbers change between boots.
 *   PLAT_MIDI_CLIENT_DIN: the fixed source id src/midi_raw.c gives DIN events (the stock seq number, so logs and
 *                         midi_kind_of read the same); USB-B: none yet (configfs f_midi, stage B6)
 *   THRU: [hwpins] the MIDI_PASS line (GPIO1_IO05, stock pin 5; 1 = DIN IN passed to DIN OUT in hardware, 0 = DIN
 *         OUT carries UART2 TX). Found by its DT line name "MIDI_PASS" (newkernel gpio-line-names), else offset 5 of
 *         the chip labelled "209c000.gpio" (GPIO1). Requested on the first set, as an OUTPUT with that level in the
 *         request (never an input, never read: H-05); the fd is kept, later sets are SET_VALUES. Clean exit
 *         (midi_out_close in src/midi_raw.c, and an atexit hook): 0 = THRU off, the stock boot level, then released.
 *         The kernel must release the line (newkernel patch 0010 "pioneer,release-after-init", midi-pass-init); an
 *         older kernel hogs it: EBUSY, logged once, THRU reported as unavailable.
 *         NOT done here (stock does it): stock's midi_thru.ko THRU ON also re-muxes the GPIO_7 pad (UART2 TX) to a
 *         mode 5 / 4, GPIO1 bit 7). On 6.12 that pad stays UART2 TX (idle high) during THRU.
 *   Gadget switch: none (the UTILITY row runs it only on the unit, and these commands do nothing). */
#ifndef SP16_PLAT_MIDI_MAINLINE_H
#define SP16_PLAT_MIDI_MAINLINE_H

#define PLAT_MIDI_RAWMIDI 1
#define PLAT_MIDI_DIN_RAWMIDI "hw:SerialMIDI0,0"
#define PLAT_MIDI_READY_PATH "/proc/asound/SerialMIDI0"
#define PLAT_MIDI_READY_WHAT "DIN MIDI card SerialMIDI0"
#define PLAT_MIDI_CLIENT_USB 24                     /* [usbaudio] the USB-B gadget (stock's seq number, as on stock) */
#define PLAT_MIDI_USB_RAWMIDI "hw:gmidi,0"           /* [usbaudio] configfs f_midi, card id "gmidi" (juce/app/UsbAudio.h) */
#define PLAT_MIDI_USB_READY_PATH "/proc/asound/gmidi"
#define PLAT_MIDI_CLIENT_DIN 28
#define PLAT_MIDI_THROUGH_NAME "MIDI_PASS gpio line"
#define PLAT_MIDI_PASS_CHIP_LABEL "209c000.gpio"       /* i.MX6Q GPIO1 */
#define PLAT_USB_GADGET_MASS_STORAGE "false"
#define PLAT_USB_GADGET_MIDI "false"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat_gpiocdev_mainline.h"

typedef struct { int fd; int failed; int level; } plat_ml_pass_t;
static inline plat_ml_pass_t *plat_ml_pass(void)
{
    static plat_ml_pass_t p = { -1, 0, -1 };
    return &p;
}

/* [hwpins] THRU off (0) and release the line: clean exit. Safe to call twice. */
static inline void plat_midi_through_release(void)
{
    plat_ml_pass_t *p = plat_ml_pass();
#if PLAT_GCD_HAVE
    if (p->fd < 0) return;
    if (plat_gcd_set(p->fd, 0, 1) < 0) fprintf(stderr, "[sp16-mod] app: midi: MIDI_PASS <- 0 at exit: %s\n", strerror(errno));
    else fprintf(stderr, "[sp16-mod] app: midi: MIDI_PASS <- 0 at exit (DIN THRU off), released\n");
    PLAT_GCD_CLOSE(p->fd);
#endif
    p->fd = -1;
    p->level = -1;
}
static inline void plat_ml_pass_atexit(void) { plat_midi_through_release(); }

static inline int plat_midi_set_through(int on)
{
    plat_ml_pass_t *p = plat_ml_pass();
    const int lv = on ? 1 : 0;
#if PLAT_GCD_HAVE
    if (p->fd < 0) {
        static const char *const names[1] = { "MIDI_PASS" };
        static const int fallback[1] = { 5 };
        char chip[32], why[192];
        unsigned off[1];
        if (p->failed) { errno = ENODEV; return -1; }
        if (plat_gcd_find(names, fallback, 1, PLAT_MIDI_PASS_CHIP_LABEL, chip, sizeof chip, off) != 0) {
            fprintf(stderr, "[sp16-mod] app: midi: MIDI_PASS: no gpiochip has it (by name or %s line 5): DIN THRU not available\n",
                    PLAT_MIDI_PASS_CHIP_LABEL);
            p->failed = 1; errno = ENODEV; return -1;
        }
        p->fd = plat_gcd_request(chip, off, 1, (unsigned)lv, "ember16-midi", why, sizeof why);
        if (p->fd < 0) {
            const int e = errno;
            fprintf(stderr, "[sp16-mod] app: midi: MIDI_PASS: %s%s: DIN THRU not available\n", why, e == EBUSY ? " (old kernel)" : "");
            p->failed = 1; errno = e; return -1;
        }
        p->level = lv;
        atexit(plat_ml_pass_atexit);
        fprintf(stderr, "[sp16-mod] app: midi: MIDI_PASS = %s line %u, output, first level %d\n", chip, off[0], lv);
        return 0;
    }
    if (p->level == lv) return 0;
    if (plat_gcd_set(p->fd, (unsigned)lv, 1) < 0) return -1;
    p->level = lv;
    return 0;
#else
    (void)p; (void)lv; errno = ENODEV; return -1;
#endif
}

#endif
