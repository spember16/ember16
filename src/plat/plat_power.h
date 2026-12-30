/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] Power / standby (sp16_hal_power.h). Standby on the SP-16 is: hard mute (panel TX 0x66 bit 0), then the
 * standby request (TX 0x67 bit 0, after which the panel MCU cuts the power) - both are panel frame bits, built in
 * src/panel.c and the same on every backend - and before that every writable removable / internal file system made
 * read-only (juce/app/Standby.h, mount(2) MS_REMOUNT | MS_RDONLY, also the same call on 6.12). What is board-specific
 * is which mounts those are:
 *   PLAT_POWER_RO_PREFIX  every rw mount under this prefix (the sticks)
 *   PLAT_POWER_RO_DIR     and this one (the internal storage)
 * The app never restarts the unit itself (on stock 3.0.101 reboot can hang: the shared SP-16 boot contract 6.6).
 * Derived from plat_storage.h, so it follows the backend switch (src/plat/plat.h). */
#ifndef SP16_PLAT_POWER_H
#define SP16_PLAT_POWER_H
#include "plat_storage.h"

#define PLAT_POWER_RO_PREFIX PLAT_MEDIA_DIR
#define PLAT_POWER_RO_DIR PLAT_EMMC_DIR

/* [ember16-612] quit to the boot menu (SHIFT + BACK, boot contract 2.3): on 6.12 the app tells the 6.12 init what to
 * start next by writing /run/sp16-next ("menu" or an app id; the init then writes bootmenu.next, syncs and restarts).
 * The init's default is "menu" too, so a failed write changes nothing. Stock: nothing (the menu comes back at once). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef PLAT_NEXT_REQUEST                               /* tests point it elsewhere */
#define PLAT_NEXT_REQUEST "/run/sp16-next"
#endif
static inline int plat_power_quit_request(const char *next)
{
    const char *k = getenv("BOOTMENU_KERNEL");
    FILE *f;
    if (!k || strcmp(k, "6.12") != 0) return 0;
    if (!(f = fopen(PLAT_NEXT_REQUEST, "w"))) return -1;
    fprintf(f, "%s\n", next && *next ? next : "menu");
    return fclose(f) == 0 ? 0 : -1;
}

/* [staymenu] a DELIBERATE quit to the menu (BOOT_SPEC decision 34, user 2026-12-20): the 6.12 init writes
 * bootmenu.next=menu for a quit and for a crash alike, and the menu then counts down back to this app. An empty
 * <session>/bootmenu.stay (ours, not the shared contract), written + fsynced (file and folder) right before the quit
 * request, makes the menu wait instead. 6.12 only (on stock the runner shows the menu without a countdown anyway); no
 * session folder = nothing. The menu deletes it at its next start. 0 = written or nothing to do, -1 = failed (then the
 * menu counts down, as before). */
#include <fcntl.h>
#include <unistd.h>
static inline int plat_power_stay_mark(void)
{
    const char *k = getenv("BOOTMENU_KERNEL"), *d = getenv("BOOTMENU_STICK");
    char p[1024];
    int fd, rc = 0;
    if (!k || strcmp(k, "6.12") != 0 || !d || !*d) return 0;
    if (snprintf(p, sizeof p, "%s/bootmenu.stay", d) >= (int)sizeof p) return -1;
    if ((fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) return -1;
    if (fsync(fd) != 0) rc = -1;
    if (close(fd) != 0) rc = -1;
    if ((fd = open(d, O_RDONLY)) >= 0) { if (fsync(fd) != 0) rc = -1; close(fd); }
    else rc = -1;
    return rc;
}

#endif
