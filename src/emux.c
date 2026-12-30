/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [emureels] The djs1000-emulator's screen copy, for our JUCE app.
 *
 * The emulator (commit-collective djs1000-emulator, QEMU user mode) copies an app's screen by interposing XPutImage with
 * its LD_PRELOAD shim (/opt/djsemu/libdjsdev.so). JUCE does not reach that hook: it dlopen()s libX11 and takes every X
 * function with dlsym(<libX11 handle>, name), which searches libX11 only, and it presents with XShmPutImage (MIT-SHM),
 * which the shim does not copy. So the deck and the reels showed the boot menu's last picture while our app ran.
 *
 * The link wraps dlsym (-Wl,--wrap=dlsym in juce/build_app.sh). Only when the emulator's shim is preloaded:
 *  - libX11 is put in the global scope (dlopen RTLD_GLOBAL), where the shim looks for libX11's own functions, and
 *    "XPutImage" resolves there (RTLD_DEFAULT), i.e. to the shim's hook, which calls libX11's own;
 *  - "XShmQueryVersion" is a stub answering "no MIT-SHM", so JUCE presents with plain XPutImage.
 * Everywhere else (the unit: no LD_PRELOAD with libdjsdev) every call goes straight to the real dlsym, unchanged. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

void *__real_dlsym(void *handle, const char *name);

static int no_shm(void *display, int *major, int *minor, int *pixmaps)
{
    (void)display; (void)major; (void)minor; (void)pixmaps;
    return 0;                                               /* False: JUCE then draws without MIT-SHM */
}

static int emu_shim(void)
{
    static int state = -1;
    if (state < 0) {
        const char *p = getenv("LD_PRELOAD");
        state = p != NULL && strstr(p, "libdjsdev") != NULL;
    }
    return state;
}

void *__wrap_dlsym(void *handle, const char *name)
{
    if (name != NULL && handle != RTLD_DEFAULT && handle != RTLD_NEXT && emu_shim()) {
        if (strcmp(name, "XPutImage") == 0) {
            /* the shim finds libX11's own XPutImage (dlsym RTLD_NEXT) and XLockDisplay / XSendEvent (for the deck's touches)
             * in the global scope: JUCE opened libX11 RTLD_LOCAL, so it is put there first (else the hook calls NULL) */
            void *f = dlopen("libX11.so.6", RTLD_NOW | RTLD_GLOBAL) ? __real_dlsym(RTLD_DEFAULT, name) : NULL;
            if (f != NULL) return f;
        } else if (strcmp(name, "XShmQueryVersion") == 0) {
            return (void *)no_shm;
        }
    }
    return __real_dlsym(handle, name);
}
