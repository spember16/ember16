/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [gpu612] Linux 6.12 back end of gpufb.h: EGL + GLES 2 on GBM / KMS, Mesa's open stack. Our own code.
 *
 * Built in place of the Vivante gpufb.c by the hard-float 6.12 build only (SP16_PLAT=mainline SP16_ABI=hf, see
 * juce/build_app.sh). GpuView.h and gles.c are unchanged: the same frame builder, GL thread, kept frame texture and
 * damage copy as on stock; only the surface under them differs.
 *
 *   scan-out  the KMS card that drives the LCD (imx-drm, /dev/dri/card0 on zImage-gpu3: found like the CPU path,
 *             the first card with a connected connector), DRM master; or the splash's open screen (gpufb_gbm_adopt)
 *   drawing   the GC2000 through etnaviv: the GBM device is made on the KMS card and Mesa's kmsro (render-only)
 *             driver opens the etnaviv render node (/dev/dri/renderD128) itself, allocates the window buffers as
 *             scan-out buffers on the KMS card and imports them into etnaviv. Logged: GL_RENDERER and the render
 *             node this process has open after set-up.
 *   present   gpufb_swap = eglSwapBuffers + lock the new front buffer + KMS page flip with event. The first frame
 *             (or a flip the kernel refuses, e.g. another pixel format on the CRTC) sets the CRTC instead.
 *             ASYNC (default since 2026-12-18): the flip is queued and gpufb_swap returns; the NEXT swap waits for
 *             that flip's event (vertical blank; 100 ms timeout = taken as shown) just before its own flip, after
 *             its eglSwapBuffers. So the GL thread no longer sleeps up to a whole frame per swap: the first 6.12 run
 *             spent ~13 ms of every frame in that wait, and the UI builds only after the GL thread is free, so build
 *             9 + GL 6 + swap 13 ms = one frame per ~31 ms. Three GBM buffers in use at most (LCD, flip pending,
 *             drawing; Mesa has four). SP16_GPU_FLIP=sync = the old order (wait right after each flip).
 *             gpufb_gbm_swap_stats: where the swap time goes (eglSwapBuffers / flip ioctl / flip wait).
 *             The waits are on the GL thread, never the UI thread (GpuView.h).
 *
 * No Mesa / libdrm header and no link to them: libgbm.so.1, libEGL.so.1, libGLESv2.so.2 are dlopen()ed (the 6.12
 * package ships them in lib/: tools/package_612gpu.sh), the DRM uAPI comes from plat_display_mainline.h (checked against
 * the kernel headers by tools/plat612_test.sh). Missing libraries / devices = gpufb_open fails = the CPU path. */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <poll.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <linux/kd.h>
#include "gpufb.h"
#include "gpufb_gbm.h"
#include "gles.h"
#include "plat/plat_display.h"                     /* [plat] pl_drm_* uAPI structs + ioctl numbers (mainline) */

#if SP16_PLAT_STOCK
#error "gpufb_gbm.c is the Linux 6.12 back end: build it with SP16_PLAT=mainline (stock uses gpufb.c)"
#endif

/* ---- GBM (gbm.h values) */
#define G_FORMAT_XRGB8888 0x34325258u               /* 'X' 'R' '2' '4' */
#define G_FORMAT_RGB565 0x36314752u                 /* 'R' 'G' '1' '6' */
#define G_BO_USE_SCANOUT (1u << 0)
#define G_BO_USE_RENDERING (1u << 2)
union g_bo_handle { void *ptr; int32_t s32; uint32_t u32; int64_t s64; uint64_t u64; };   /* = union gbm_bo_handle */

/* ---- EGL 1.4 / 1.5 values */
#define E_NONE 0x3038
#define E_RED 0x3024
#define E_GREEN 0x3023
#define E_BLUE 0x3022
#define E_ALPHA 0x3021
#define E_SURFACE_TYPE 0x3033
#define E_RENDERABLE 0x3040
#define E_NATIVE_VISUAL_ID 0x302E
#define E_WINDOW_BIT 0x0004
#define E_ES2_BIT 0x0004
#define E_CONTEXT_CLIENT_VERSION 0x3098
#define E_OPENGL_ES_API 0x30A0
#define E_VENDOR 0x3053
#define E_VERSION 0x3054
#define E_EXTENSIONS 0x3055
#define E_WIDTH 0x3057
#define E_HEIGHT 0x3056
#define E_BUFFER_AGE 0x313D
#define E_PLATFORM_GBM 0x31D7                       /* EGL_PLATFORM_GBM_KHR = _MESA */
#define E_BAD_ALLOC 0x3003
#define E_BAD_SURFACE 0x300D

/* gpufb_swap's own failures (not EGL errors), shown by GpuView as "eglSwapBuffers error 0x...": 0xD0xx = errno xx */
#define SWAP_ERR_LOCK 0xD100                        /* gbm_surface_lock_front_buffer gave nothing */
#define SWAP_ERR_ADDFB 0xD200                       /* + errno: the buffer could not become a KMS framebuffer */
#define SWAP_ERR_SHOW 0xD300                        /* + errno: neither page flip nor SETCRTC */

typedef void *P;
typedef unsigned U;
typedef intptr_t EAttr;

#define NFB 8                                       /* GBM window buffers seen (Mesa uses 2..4) */
struct gpufb {
    int fb, stub;
    void *lib[3];
    /* GBM */
    P (*gbm_create_device)(int);
    void (*gbm_device_destroy)(P);
    const char *(*gbm_device_get_backend_name)(P);
    P (*gbm_surface_create)(P, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*gbm_surface_destroy)(P);
    P (*gbm_surface_lock_front_buffer)(P);
    void (*gbm_surface_release_buffer)(P, P);
    union g_bo_handle (*gbm_bo_get_handle)(P);
    uint32_t (*gbm_bo_get_stride)(P);
    uint32_t (*gbm_bo_get_width)(P);
    uint32_t (*gbm_bo_get_height)(P);
    P (*gbm_bo_map)(P, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *, void **);
    void (*gbm_bo_unmap)(P, P);
    /* EGL */
    P (*eglGetProcAddress)(const char *);
    P (*eglGetPlatformDisplay)(U, P, const EAttr *);          /* EGL 1.5 */
    P (*eglGetPlatformDisplayEXT)(U, P, const int *);         /* EGL_EXT_platform_base */
    P (*eglGetDisplay)(P);
    U (*eglInitialize)(P, int *, int *);
    U (*eglBindAPI)(U);
    U (*eglChooseConfig)(P, const int *, P *, int, int *);
    U (*eglGetConfigAttrib)(P, P, int, int *);
    P (*eglCreatePlatformWindowSurface)(P, P, P, const EAttr *);
    P (*eglCreateWindowSurface)(P, P, P, const int *);
    P (*eglCreateContext)(P, P, P, const int *);
    U (*eglMakeCurrent)(P, P, P, P);
    U (*eglSwapBuffers)(P, P);
    U (*eglQuerySurface)(P, P, int, int *);
    const char *(*eglQueryString)(P, int);
    U (*eglDestroySurface)(P, P);
    U (*eglDestroyContext)(P, P);
    U (*eglTerminate)(P);
    int (*eglGetError)(void);
    P dpy, surf, ctx;
    int age_ext;
    /* KMS */
    int drm, adopted, tty;
    uint32_t crtc, conn, format;
    struct pl_drm_modeinfo mode;
    int lit;                                        /* 1 = the CRTC shows a picture with this mode: flips may work */
    P gbm, gsurf;
    struct { P bo; uint32_t fb, handle, stride; } fbs[NFB];
    P shown, pending_release;                      /* the front buffer on the LCD; the one before it */
    P inflight;                                     /* ASYNC: flipped, event not read yet (not on the LCD for sure) */
    unsigned long long flip_seq, inflight_seq;
    unsigned long flips, setcrtcs, lost;
    int async;                                      /* 1 = queue the flip, wait for it at the next swap */
    double t_egl, t_flip, t_wait;                   /* ms since the last gpufb_gbm_swap_stats */
    unsigned long t_n;
    char desc[200];
};

static gpufb_t *g_cur;                              /* the open one (probe readback, gpufb_fb_info) */
static int g_own_drm = -1;                          /* a KMS fd we opened (not adopted): signal-safe drop master */
static int g_adopt_fd = -1;
static uint32_t g_adopt_crtc, g_adopt_conn;
static struct pl_drm_modeinfo g_adopt_mode;

void gpufb_gbm_adopt(int drm_fd, uint32_t crtc, uint32_t conn, const void *mode68)
{
    if (g_adopt_fd >= 0) close(g_adopt_fd);
    g_adopt_fd = -1;
    if (drm_fd < 0 || !mode68) return;
    g_adopt_fd = fcntl(drm_fd, F_DUPFD_CLOEXEC, 3);
    g_adopt_crtc = crtc; g_adopt_conn = conn;
    memcpy(&g_adopt_mode, mode68, sizeof g_adopt_mode);
}

/* ---------------------------------------------------------------- small helpers */
static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static int xioctl(int fd, unsigned long req, void *arg)
{
    int r;
    do r = ioctl(fd, req, arg); while (r < 0 && (errno == EINTR || errno == EAGAIN));
    return r;
}

int gpufb_temp_mc(void)
{
    /* user 2026-12-18: watch the SoC temperature whenever the GPU runs: thermal_zone0 (imx_thermal) first */
    FILE *f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    int t = -1;
    if (f) { if (fscanf(f, "%d", &t) != 1) t = -1; fclose(f); }
    if (t < 0) {
        glob_t gl;
        size_t i;
        if (glob("/sys/class/thermal/thermal_zone*/temp", 0, NULL, &gl) == 0) {
            for (i = 0; i < gl.gl_pathc && t < 0; i++)
                if ((f = fopen(gl.gl_pathv[i], "r"))) { if (fscanf(f, "%d", &t) != 1) t = -1; fclose(f); }
            globfree(&gl);
        }
    }
    return t;
}

/* the DRM render node(s) this process has open: proof that drawing goes through etnaviv's node */
static void open_render_nodes(char *out, size_t n)
{
    DIR *d = opendir("/proc/self/fd");
    struct dirent *e;
    size_t l = 0;
    out[0] = 0;
    if (!d) return;
    while ((e = readdir(d)) != NULL) {
        char p[300], t[PATH_MAX];
        ssize_t k;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "/proc/self/fd/%s", e->d_name);
        k = readlink(p, t, sizeof t - 1);
        if (k <= 0) continue;
        t[k] = 0;
        if (strncmp(t, "/dev/dri/renderD", 16) == 0 && !strstr(out, t) && l + strlen(t) + 2 < n)
            l += (size_t)snprintf(out + l, n - l, "%s%s", l ? " " : "", t);
    }
    closedir(d);
}

/* ---------------------------------------------------------------- KMS: connector, CRTC, mode */
static int kms_find(gpufb_t *f, char *err, int errn)
{
    struct pl_drm_card_res res;
    uint32_t crtcs[8], conns[8];
    struct pl_drm_modeinfo *modes = NULL;
    unsigned i, k;
    memset(&res, 0, sizeof res);
    if (xioctl(f->drm, PL_DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) { snprintf(err, (size_t)errn, "GETRESOURCES: %s", strerror(errno)); return -1; }
    if (res.count_crtcs > 8 || res.count_connectors > 8) { snprintf(err, (size_t)errn, "too many CRTCs / connectors"); return -1; }
    if (res.count_connectors == 0) { snprintf(err, (size_t)errn, "no connectors (not a display card)"); return -1; }
    res.count_fbs = res.count_encoders = 0; res.fb_id_ptr = res.encoder_id_ptr = 0;
    res.crtc_id_ptr = (uint64_t)(uintptr_t)crtcs; res.connector_id_ptr = (uint64_t)(uintptr_t)conns;
    if (xioctl(f->drm, PL_DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) { snprintf(err, (size_t)errn, "GETRESOURCES: %s", strerror(errno)); return -1; }
    if (res.count_crtcs > 8) res.count_crtcs = 8;
    if (res.count_connectors > 8) res.count_connectors = 8;
    for (i = 0; i < res.count_connectors; i++) {
        struct pl_drm_get_connector gc;
        struct pl_drm_get_encoder enc;
        struct pl_drm_crtc cr;
        uint32_t encs[16];
        unsigned nm;
        memset(&gc, 0, sizeof gc);
        gc.connector_id = conns[i];
        if (xioctl(f->drm, PL_DRM_IOCTL_MODE_GETCONNECTOR, &gc) < 0) continue;
        if (gc.connection != PL_DRM_MODE_CONNECTED || gc.count_modes == 0 || gc.count_encoders > 16) continue;
        nm = gc.count_modes + 4;
        free(modes);
        if (!(modes = calloc(nm, sizeof *modes))) continue;
        gc.count_modes = nm; gc.count_props = 0; gc.props_ptr = gc.prop_values_ptr = 0;
        gc.modes_ptr = (uint64_t)(uintptr_t)modes; gc.encoders_ptr = (uint64_t)(uintptr_t)encs;
        if (xioctl(f->drm, PL_DRM_IOCTL_MODE_GETCONNECTOR, &gc) < 0 || gc.count_modes == 0 || gc.count_modes > nm || modes[0].hdisplay == 0) continue;
        memset(&enc, 0, sizeof enc);
        enc.encoder_id = gc.encoder_id ? gc.encoder_id : (gc.count_encoders ? encs[0] : 0);
        if (!enc.encoder_id || xioctl(f->drm, PL_DRM_IOCTL_MODE_GETENCODER, &enc) < 0) continue;
        f->crtc = enc.crtc_id;
        for (k = 0; !f->crtc && k < res.count_crtcs; k++) if (enc.possible_crtcs & (1u << k)) f->crtc = crtcs[k];
        if (!f->crtc) continue;
        f->conn = conns[i];
        memset(&cr, 0, sizeof cr);
        cr.crtc_id = f->crtc;
        if (xioctl(f->drm, PL_DRM_IOCTL_MODE_GETCRTC, &cr) == 0 && cr.mode_valid && cr.fb_id) {
            f->mode = cr.mode; f->lit = 1;                          /* keep the mode on the LCD (fbdev / boot splash) */
        } else {
            unsigned m = 0;
            for (k = 0; k < gc.count_modes; k++) if (modes[k].type & 8u) { m = k; break; }   /* preferred */
            f->mode = modes[m]; f->lit = 0;
        }
        free(modes);
        return 0;
    }
    free(modes);
    snprintf(err, (size_t)errn, "no connected display with a CRTC");
    return -1;
}

/* the LCD's card: SP16_DRM_DEV, else the first of card0..card7 with a connected display (etnaviv is a card too) */
static int kms_open(gpufb_t *f, char *err, int errn)
{
    const char *dev = getenv("SP16_DRM_DEV");
    char path[32], e1[200] = "";
    int i;
    for (i = (dev && *dev) ? -1 : 0; i < 8; i++) {
        const char *p = path;
        if (i < 0) p = dev; else snprintf(path, sizeof path, "/dev/dri/card%d", i);
        if (i >= 0 && access(p, F_OK) != 0) continue;
        f->drm = open(p, O_RDWR | O_CLOEXEC);
        if (f->drm < 0) { snprintf(e1, sizeof e1, "%s: %s", p, strerror(errno)); if (i < 0) break; continue; }
        if (kms_find(f, e1, sizeof e1) == 0) {
            if (xioctl(f->drm, PL_DRM_IOCTL_SET_MASTER, NULL) < 0) {
                snprintf(err, (size_t)errn, "%s: not DRM master (%s): another program holds the screen", p, strerror(errno));
                close(f->drm); f->drm = -1;
                return -1;
            }
            g_own_drm = f->drm;
            snprintf(f->desc, sizeof f->desc, "%s", p);
            return 0;
        }
        close(f->drm); f->drm = -1;
        if (i < 0) break;
    }
    snprintf(err, (size_t)errn, "KMS: %s", *e1 ? e1 : "no /dev/dri/card*");
    return -1;
}

/* read DRM events until our flip `seq` completes or `ms` pass; 1 = done, 0 = timed out */
static int wait_flip(gpufb_t *f, unsigned long long seq, int ms)
{
    const long long end = now_ms() + ms;
    for (;;) {
        struct pollfd pf = { f->drm, POLLIN, 0 };
        const long long left = end - now_ms();
        char buf[512];
        ssize_t n, o = 0;
        if (left <= 0) return 0;
        if (poll(&pf, 1, (int)left) <= 0) continue;
        n = read(f->drm, buf, sizeof buf);
        if (n <= 0) continue;
        while (o + 16 <= n) {                        /* struct drm_event_vblank: type, length, user_data u64, ... */
            struct pl_drm_event ev;
            uint64_t ud;
            memcpy(&ev, buf + o, sizeof ev);
            memcpy(&ud, buf + o + 8, sizeof ud);
            if (ev.type == PL_DRM_EVENT_FLIP_COMPLETE && ud == seq) return 1;   /* others (the splash's) dropped */
            if (ev.length < sizeof ev) break;
            o += (ssize_t)ev.length;
        }
    }
}
static void drain_events(gpufb_t *f, int ms) { (void)wait_flip(f, ~0ull, ms); }

/* ASYNC: the queued flip is done (or 100 ms passed: taken as shown): it is the LCD's buffer now, the one before is free */
static void settle(gpufb_t *f)
{
    if (!f->inflight) return;
    if (!wait_flip(f, f->inflight_seq, 100)) f->lost++;
    if (f->shown) f->gbm_surface_release_buffer(f->gsurf, f->shown);
    f->shown = f->inflight;
    f->inflight = NULL;
}
static double ms_now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6; }

void gpufb_gbm_swap_stats(char *out, int n)
{
    gpufb_t *f = g_cur;
    if (!f || f->stub || !f->t_n) { snprintf(out, (size_t)n, "-"); return; }
    snprintf(out, (size_t)n, "%s egl %.2f flip %.2f wait %.2f ms/frame, lost %lu", f->async ? "async" : "sync",
             f->t_egl / f->t_n, f->t_flip / f->t_n, f->t_wait / f->t_n, f->lost);
    f->t_egl = f->t_flip = f->t_wait = 0; f->t_n = 0;
}

static int fb_for(gpufb_t *f, P bo, uint32_t *fb_id)
{
    int i, freei = -1;
    struct pl_drm_fb_cmd fc;
    for (i = 0; i < NFB; i++) {
        if (f->fbs[i].bo == bo) { *fb_id = f->fbs[i].fb; return 0; }
        if (!f->fbs[i].bo && freei < 0) freei = i;
    }
    if (freei < 0) { errno = ENOSPC; return -1; }
    memset(&fc, 0, sizeof fc);
    fc.width = f->gbm_bo_get_width(bo); fc.height = f->gbm_bo_get_height(bo);
    fc.pitch = f->gbm_bo_get_stride(bo); fc.handle = f->gbm_bo_get_handle(bo).u32;
    fc.bpp = f->format == G_FORMAT_RGB565 ? 16 : 32; fc.depth = f->format == G_FORMAT_RGB565 ? 16 : 24;
    if (xioctl(f->drm, PL_DRM_IOCTL_MODE_ADDFB, &fc) < 0) return -1;
    f->fbs[freei].bo = bo; f->fbs[freei].fb = fc.fb_id; f->fbs[freei].handle = fc.handle; f->fbs[freei].stride = fc.pitch;
    *fb_id = fc.fb_id;
    return 0;
}

static int set_crtc(gpufb_t *f, uint32_t fb_id)
{
    struct pl_drm_crtc cr;
    uint32_t conn = f->conn;
    memset(&cr, 0, sizeof cr);
    cr.crtc_id = f->crtc; cr.fb_id = fb_id; cr.set_connectors_ptr = (uint64_t)(uintptr_t)&conn;
    cr.count_connectors = 1; cr.mode_valid = 1; cr.mode = f->mode;
    return xioctl(f->drm, PL_DRM_IOCTL_MODE_SETCRTC, &cr);
}

/* ---------------------------------------------------------------- the screen outside EGL */
/* signal-safe (crash / SIGTERM handlers, GpuView::stop): give up the LCD so the CPU path (or fbdev) can have it.
 * An adopted fd shares master with the splash's screen, which the CPU path may still take over: left as it is. */
int gpufb_restore_screen(int fb)
{
    (void)fb;
    if (g_own_drm >= 0) (void)ioctl(g_own_drm, _IO('d', 0x1f), 0);   /* DRM_IOCTL_DROP_MASTER */
    return 0;
}

static int bo_pixel(gpufb_t *f, P bo, int x, int y)
{
    int i, ok = 0;
    uint32_t stride = 0, h, v = 0;                  /* v: the raw pixel (XRGB8888's X byte may be 0xff: never an int) */
    const int bpp = f->format == G_FORMAT_RGB565 ? 2 : 4;
    for (i = 0; i < NFB; i++) if (f->fbs[i].bo == bo) break;
    h = f->gbm_bo_get_height(bo);
    if (i < NFB) {                                   /* the scan-out buffer itself, mapped through the KMS card */
        struct pl_drm_map_dumb md;
        size_t len;
        void *m;
        memset(&md, 0, sizeof md);
        md.handle = f->fbs[i].handle;
        stride = f->fbs[i].stride; len = (size_t)stride * h;
        if (xioctl(f->drm, PL_DRM_IOCTL_MODE_MAP_DUMB, &md) == 0
            && (m = mmap(NULL, len, PROT_READ, MAP_SHARED, f->drm, (off_t)md.offset)) != MAP_FAILED) {
            memcpy(&v, (const uint8_t *)m + (size_t)y * stride + (size_t)x * (size_t)bpp, (size_t)bpp);
            ok = 1;
            munmap(m, len);
        }
    }
    if (!ok && f->gbm_bo_map) {                      /* else through GBM (a GPU read-back) */
        void *md = NULL;
        P m = f->gbm_bo_map(bo, (uint32_t)x, (uint32_t)y, 1, 1, 1 /* GBM_BO_TRANSFER_READ */, &stride, &md);
        if (m) { memcpy(&v, m, (size_t)bpp); ok = 1; f->gbm_bo_unmap(bo, md); }
    }
    if (!ok) return -1;
    if (bpp == 4) v = ((v >> 8) & 0xf800u) | ((v >> 5) & 0x07e0u) | ((v >> 3) & 0x001fu);   /* XRGB8888 -> RGB565 */
    return (int)(v & 0xffffu);
}
int gpufb_read_visible(int fb, int x, int y)
{
    (void)fb;
    if (g_cur && !g_cur->stub) settle(g_cur);       /* ASYNC: what the LCD shows once the last flip is done */
    if (!g_cur || g_cur->stub || !g_cur->shown || x < 0 || y < 0 || x >= (int)g_cur->mode.hdisplay || y >= (int)g_cur->mode.vdisplay) return -1;
    return bo_pixel(g_cur, g_cur->shown, x, y);
}

void gpufb_fb_info(int fb, char *out, int n)
{
    (void)fb;
    if (g_cur && !g_cur->stub) snprintf(out, (size_t)n, "%s", g_cur->desc);
    else snprintf(out, (size_t)n, "no KMS screen open");
}

/* [splash] stock's fb1 overlay splash: 6.12 has no fb1 (the splash goes through the plat display, Splash.h) */
int gpufb_splash_open(uint16_t **px, int *stride_px, int *buffers, char *err, int errn)
{
    *px = NULL; *stride_px = 0; *buffers = 1;
    snprintf(err, (size_t)errn, "6.12: no fb1 overlay");
    return -1;
}
void gpufb_splash_close(int fd, uint16_t *px, int stride_px, int buffers)
{
    (void)px; (void)stride_px; (void)buffers;
    if (fd >= 0) close(fd);
}
void (*gpufb_after_open)(int fb) = NULL;

/* ---------------------------------------------------------------- open */
#define SYM(lib, name) do { *(void **)&f->name = dlsym(lib, #name); if (!f->name) { snprintf(err, (size_t)errn, "missing %s", #name); goto fail; } } while (0)
#define OPT(lib, name) do { *(void **)&f->name = dlsym(lib, #name); } while (0)
#define GLS(field, name) do { *(void **)&api->field = dlsym(f->lib[2], name); if (!api->field) { snprintf(err, (size_t)errn, "missing %s", name); goto fail; } } while (0)

static void *open_lib(const char *name, char *libs, size_t n)
{
    void *h = dlopen(name, RTLD_NOW | RTLD_GLOBAL);
    if (h) { size_t l = strlen(libs); snprintf(libs + l, n - l, "%s%s", l ? " " : "", name); }
    return h;
}

static const char *fmt_name(uint32_t f) { return f == G_FORMAT_RGB565 ? "RGB565" : f == G_FORMAT_XRGB8888 ? "XRGB8888" : "?"; }

/* [gpu612] The GL thread runs at nice -10 (SP16_GPU_NICE = another value): it shares core 0 with the UI thread, which
 * builds the next frame while the GL thread draws this one; at equal nice the UI thread's time slices landed inside the
 * GL calls (measured on the unit: GL 1.31-1.35 -> 1.00 ms/frame, swap 0.7-0.8 -> 0.6 ms at -10, CPU time unchanged).
 * The audio threads are real-time, so a nice value does not touch them. Set on the GL thread by gpufb_open. */
#include <sys/resource.h>
#include <sys/syscall.h>
static int gl_nice_default(void)
{
    const char *e = getenv("SP16_GPU_NICE");
    return e && *e ? atoi(e) : -10;
}
static int g_gl_nice;
static void gl_nice_set(int v)
{
    if (setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), v) == 0) g_gl_nice = v;
}
#if SP16_APROF
/* profiling builds: the nice value from the file /tmp/sp16_gpu_nice (looked at once a second; no file = the default) */
static void aprof_gl_nice(void)
{
    static time_t t0;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_COARSE, &ts);
    if (ts.tv_sec == t0) return;
    t0 = ts.tv_sec;
    int want = gl_nice_default();
    FILE *fp = fopen("/tmp/sp16_gpu_nice", "r");
    if (fp) { if (fscanf(fp, "%d", &want) != 1) want = gl_nice_default(); fclose(fp); }
    if (want != g_gl_nice) gl_nice_set(want);
}
#endif

int gpufb_open(gpufb_t **out, int fbi, gpufb_info_t *info, gl_api_t *api, char *err, int errn)
{
    gpufb_t *f = calloc(1, sizeof *f);
    static const int ctx_attr[] = {E_CONTEXT_CLIENT_VERSION, 2, E_NONE};
    uint32_t formats[2] = {G_FORMAT_RGB565, G_FORMAT_XRGB8888};
    const char *fe = getenv("SP16_GPU_FORMAT");
    const char *fl = getenv("SP16_GPU_FLIP");
    P cfg[64], best = NULL;
    int ncfg = 0, i, k;
    const char *rn;
    char nodes[96];
    *out = NULL;
    memset(info, 0, sizeof *info);
    memset(api, 0, sizeof *api);
    if (!f) { snprintf(err, (size_t)errn, "out of memory"); return -1; }
    f->fb = info->fb = fbi; f->drm = -1; f->tty = -1;
    if (fe && !strcmp(fe, "8888")) { formats[0] = G_FORMAT_XRGB8888; formats[1] = G_FORMAT_RGB565; }

    /* the libraries first: a package without them fails here, before any device is touched */
    f->lib[0] = open_lib("libgbm.so.1", info->libs, sizeof info->libs);
    f->lib[1] = open_lib("libEGL.so.1", info->libs, sizeof info->libs);
    f->lib[2] = open_lib("libGLESv2.so.2", info->libs, sizeof info->libs);
    if (!f->lib[0] || !f->lib[1] || !f->lib[2]) { snprintf(err, (size_t)errn, "dlopen: %s", dlerror()); goto fail; }
    SYM(f->lib[0], gbm_create_device); SYM(f->lib[0], gbm_device_destroy); SYM(f->lib[0], gbm_surface_create);
    SYM(f->lib[0], gbm_surface_destroy); SYM(f->lib[0], gbm_surface_lock_front_buffer); SYM(f->lib[0], gbm_surface_release_buffer);
    SYM(f->lib[0], gbm_bo_get_handle); SYM(f->lib[0], gbm_bo_get_stride); SYM(f->lib[0], gbm_bo_get_width);
    SYM(f->lib[0], gbm_bo_get_height);
    OPT(f->lib[0], gbm_device_get_backend_name); OPT(f->lib[0], gbm_bo_map); OPT(f->lib[0], gbm_bo_unmap);
    if (!f->gbm_bo_unmap) f->gbm_bo_map = NULL;
    SYM(f->lib[1], eglGetProcAddress); SYM(f->lib[1], eglGetDisplay); SYM(f->lib[1], eglInitialize);
    SYM(f->lib[1], eglBindAPI); SYM(f->lib[1], eglChooseConfig); SYM(f->lib[1], eglGetConfigAttrib);
    SYM(f->lib[1], eglCreateWindowSurface); SYM(f->lib[1], eglCreateContext); SYM(f->lib[1], eglMakeCurrent);
    SYM(f->lib[1], eglSwapBuffers); SYM(f->lib[1], eglQuerySurface); SYM(f->lib[1], eglQueryString);
    SYM(f->lib[1], eglDestroySurface); SYM(f->lib[1], eglDestroyContext); SYM(f->lib[1], eglTerminate);
    SYM(f->lib[1], eglGetError);
    OPT(f->lib[1], eglGetPlatformDisplay); OPT(f->lib[1], eglCreatePlatformWindowSurface);
    if (!f->eglGetPlatformDisplay) *(void **)&f->eglGetPlatformDisplayEXT = f->eglGetProcAddress("eglGetPlatformDisplayEXT");
    GLS(ActiveTexture, "glActiveTexture"); GLS(AttachShader, "glAttachShader"); GLS(BindAttribLocation, "glBindAttribLocation");
    GLS(BindBuffer, "glBindBuffer"); GLS(BindFramebuffer, "glBindFramebuffer"); GLS(BindTexture, "glBindTexture");
    GLS(BlendFunc, "glBlendFunc"); GLS(BufferData, "glBufferData"); GLS(CheckFramebufferStatus, "glCheckFramebufferStatus");
    GLS(Clear, "glClear"); GLS(ClearColor, "glClearColor"); GLS(CompileShader, "glCompileShader");
    GLS(CreateProgram, "glCreateProgram"); GLS(CreateShader, "glCreateShader"); GLS(DeleteBuffers, "glDeleteBuffers");
    GLS(DeleteFramebuffers, "glDeleteFramebuffers"); GLS(DeleteProgram, "glDeleteProgram"); GLS(DeleteShader, "glDeleteShader");
    GLS(DeleteTextures, "glDeleteTextures"); GLS(Disable, "glDisable"); GLS(DrawElements, "glDrawElements");
    GLS(Enable, "glEnable"); GLS(EnableVertexAttribArray, "glEnableVertexAttribArray"); GLS(Finish, "glFinish");
    GLS(FramebufferTexture2D, "glFramebufferTexture2D"); GLS(GenBuffers, "glGenBuffers"); GLS(GenFramebuffers, "glGenFramebuffers");
    GLS(GenTextures, "glGenTextures"); GLS(GetError, "glGetError"); GLS(GetIntegerv, "glGetIntegerv");
    GLS(GetProgramInfoLog, "glGetProgramInfoLog"); GLS(GetProgramiv, "glGetProgramiv"); GLS(GetShaderInfoLog, "glGetShaderInfoLog");
    GLS(GetShaderiv, "glGetShaderiv"); GLS(GetString, "glGetString"); GLS(GetUniformLocation, "glGetUniformLocation");
    GLS(LinkProgram, "glLinkProgram"); GLS(PixelStorei, "glPixelStorei"); GLS(ReadPixels, "glReadPixels");
    GLS(Scissor, "glScissor"); GLS(ShaderSource, "glShaderSource"); GLS(TexImage2D, "glTexImage2D");
    GLS(TexParameteri, "glTexParameteri"); GLS(TexSubImage2D, "glTexSubImage2D"); GLS(Uniform1f, "glUniform1f");
    GLS(Uniform1i, "glUniform1i"); GLS(Uniform2f, "glUniform2f"); GLS(Uniform3f, "glUniform3f"); GLS(Uniform4f, "glUniform4f"); GLS(UseProgram, "glUseProgram");
    GLS(VertexAttribPointer, "glVertexAttribPointer"); GLS(Viewport, "glViewport");
    *(void **)&api->BufferSubData = dlsym(f->lib[2], "glBufferSubData");   /* optional: gles.c falls back to BufferData */
    *(void **)&api->GetShaderPrecisionFormat = dlsym(f->lib[2], "glGetShaderPrecisionFormat");   /* optional */
    api->desktop = 0;
    if (getenv("SP16_GPU_LIBS_ONLY")) { snprintf(err, (size_t)errn, "libraries and symbols ok (SP16_GPU_LIBS_ONLY: no device opened)"); goto fail; }

    /* the LCD: the splash's open screen, else our own */
    if (g_adopt_fd >= 0) {
        f->drm = g_adopt_fd; g_adopt_fd = -1; f->adopted = 1;
        f->crtc = g_adopt_crtc; f->conn = g_adopt_conn; f->mode = g_adopt_mode; f->lit = 1;
        snprintf(f->desc, sizeof f->desc, "the splash's KMS screen");
        drain_events(f, 40);                         /* the splash's last flip event (same open file) */
    } else if (kms_open(f, err, errn)) goto fail;
    if (!f->adopted) {                               /* no console text over the app (the splash did it otherwise) */
        f->tty = open("/dev/tty0", O_RDWR | O_CLOEXEC | O_NOCTTY);
        if (f->tty >= 0 && ioctl(f->tty, KDSETMODE, KD_GRAPHICS) < 0) { close(f->tty); f->tty = -1; }
    }
    if (!(f->gbm = f->gbm_create_device(f->drm))) { snprintf(err, (size_t)errn, "gbm_create_device failed (%s)", strerror(errno)); goto fail; }

    /* EGL on GBM */
    if (f->eglGetPlatformDisplay) f->dpy = f->eglGetPlatformDisplay(E_PLATFORM_GBM, f->gbm, NULL);
    else if (f->eglGetPlatformDisplayEXT) f->dpy = f->eglGetPlatformDisplayEXT(E_PLATFORM_GBM, f->gbm, NULL);
    else f->dpy = f->eglGetDisplay(f->gbm);
    if (!f->dpy || !f->eglInitialize(f->dpy, &info->egl_major, &info->egl_minor)) {
        snprintf(err, (size_t)errn, "eglInitialize on GBM failed (0x%x)", f->eglGetError()); goto fail;
    }
    f->eglBindAPI(E_OPENGL_ES_API);
    snprintf(info->egl_vendor, sizeof info->egl_vendor, "%s", f->eglQueryString(f->dpy, E_VENDOR) ? f->eglQueryString(f->dpy, E_VENDOR) : "?");
    snprintf(info->egl_version, sizeof info->egl_version, "%s", f->eglQueryString(f->dpy, E_VERSION) ? f->eglQueryString(f->dpy, E_VERSION) : "?");
    snprintf(info->egl_ext, sizeof info->egl_ext, "%s", f->eglQueryString(f->dpy, E_EXTENSIONS) ? f->eglQueryString(f->dpy, E_EXTENSIONS) : "");
    f->age_ext = info->ext_buffer_age = strstr(info->egl_ext, "EGL_EXT_buffer_age") != NULL;
    {   /* every ES2 window config; the one whose EGL_NATIVE_VISUAL_ID is the GBM format (RGB565 first, as the CPU path
         * and the splash: a flip from their screen then needs no format change), no alpha */
        static const int any[] = {E_SURFACE_TYPE, E_WINDOW_BIT, E_RENDERABLE, E_ES2_BIT, E_NONE};
        if (!f->eglChooseConfig(f->dpy, any, cfg, 64, &ncfg) || ncfg < 1) { snprintf(err, (size_t)errn, "no ES2 window config (0x%x)", f->eglGetError()); goto fail; }
        for (k = 0; k < 2 && !best; k++)
            for (i = 0; i < ncfg && !best; i++) {
                int vid = 0, a = 0;
                f->eglGetConfigAttrib(f->dpy, cfg[i], E_NATIVE_VISUAL_ID, &vid);
                f->eglGetConfigAttrib(f->dpy, cfg[i], E_ALPHA, &a);
                if ((uint32_t)vid == formats[k] && a == 0) { best = cfg[i]; f->format = formats[k]; }
            }
        if (!best) { snprintf(err, (size_t)errn, "no EGL config for GBM %s / %s (%d configs)", fmt_name(formats[0]), fmt_name(formats[1]), ncfg); goto fail; }
    }
    f->eglGetConfigAttrib(f->dpy, best, E_RED, &info->r); f->eglGetConfigAttrib(f->dpy, best, E_GREEN, &info->g);
    f->eglGetConfigAttrib(f->dpy, best, E_BLUE, &info->b); f->eglGetConfigAttrib(f->dpy, best, E_ALPHA, &info->a);
    f->gsurf = f->gbm_surface_create(f->gbm, f->mode.hdisplay, f->mode.vdisplay, f->format, G_BO_USE_SCANOUT | G_BO_USE_RENDERING);
    if (!f->gsurf) { snprintf(err, (size_t)errn, "gbm_surface_create %ux%u %s failed (%s)", f->mode.hdisplay, f->mode.vdisplay, fmt_name(f->format), strerror(errno)); goto fail; }
    f->surf = f->eglCreatePlatformWindowSurface ? f->eglCreatePlatformWindowSurface(f->dpy, best, f->gsurf, NULL)
                                                : f->eglCreateWindowSurface(f->dpy, best, f->gsurf, NULL);
    if (!f->surf) { snprintf(err, (size_t)errn, "eglCreateWindowSurface on GBM failed (0x%x)", f->eglGetError()); goto fail; }
    f->ctx = f->eglCreateContext(f->dpy, best, NULL, ctx_attr);
    if (!f->ctx) { snprintf(err, (size_t)errn, "eglCreateContext failed (0x%x)", f->eglGetError()); goto fail; }
    if (!f->eglMakeCurrent(f->dpy, f->surf, f->surf, f->ctx)) { snprintf(err, (size_t)errn, "eglMakeCurrent failed (0x%x)", f->eglGetError()); goto fail; }
    rn = (const char *)api->GetString(GLV_RENDERER);
    if (!rn || strstr(rn, "llvmpipe") || strstr(rn, "softpipe") || strstr(rn, "Software")) {   /* never draw on the CPU here */
        snprintf(err, (size_t)errn, "GL renderer is '%s', not the GPU", rn ? rn : "?"); goto fail;
    }
    f->eglQuerySurface(f->dpy, f->surf, E_WIDTH, &info->w);
    f->eglQuerySurface(f->dpy, f->surf, E_HEIGHT, &info->h);
    info->multi = 2;                                 /* page flipping */
    info->swap_interval_ok = 1;                      /* our own flip wait: one frame per vertical blank at most */
    f->async = !(fl && !strcmp(fl, "sync"));
    open_render_nodes(nodes, sizeof nodes);
    {
        char d[200];
        const struct pl_drm_modeinfo *m = &f->mode;
        const double hz = m->htotal && m->vtotal ? (double)m->clock * 1000.0 / ((double)m->htotal * m->vtotal) : 0.0;
        snprintf(d, sizeof d, "%.40s crtc %u conn %u %ux%u@%.1f %s, gbm %.16s, render %.60s", f->desc, f->crtc, f->conn,
                 m->hdisplay, m->vdisplay, hz, fmt_name(f->format),
                 f->gbm_device_get_backend_name ? f->gbm_device_get_backend_name(f->gbm) : "?", *nodes ? nodes : "none open");
        snprintf(f->desc, sizeof f->desc, "%s", d);
        snprintf(info->fbvar, sizeof info->fbvar, "%s", d);
    }
    g_cur = f;
    gl_nice_set(gl_nice_default());                  /* gpufb_open runs on the GL thread */
    if (gpufb_after_open) gpufb_after_open(fbi);
    *out = f;
    return 0;
fail:
    gpufb_close(f);
    return -1;
}

/* ---------------------------------------------------------------- the test stand-in (see gpufb.h; as gpufb.c) */
static int s_err_at = -1, s_hang_at = -1, s_draws, s_swaps;
static void s_v(void) {}
static unsigned s_u(void) { return 1; }
static unsigned s_geterror(void) { return s_err_at >= 0 && s_draws >= s_err_at ? GLV_OUT_OF_MEMORY : GLV_NO_ERROR; }
static void s_draw(unsigned a, int b, unsigned c, const void *d) { (void)a; (void)b; (void)c; (void)d; s_draws++; }
static void s_iv(unsigned what, int *v) { *v = what == GLV_MAX_TEXTURE_SIZE ? 4096 : 0; }
static void s_shiv(unsigned a, unsigned b, int *v) { (void)a; (void)b; *v = 1; }
static unsigned s_fbstatus(unsigned a) { (void)a; return GLV_FRAMEBUFFER_COMPLETE; }
static const unsigned char *s_str(unsigned a) { (void)a; return (const unsigned char *)"stub"; }
static void s_gen(int n, unsigned *ids) { static unsigned next = 1; int i; for (i = 0; i < n; i++) ids[i] = next++; }
static int s_loc(unsigned a, const char *b) { (void)a; (void)b; return 0; }

int gpufb_open_stub(gpufb_t **out, const char *mode, gpufb_info_t *info, gl_api_t *api)
{
    void **slot = (void **)api;
    size_t i;
    gpufb_t *f = calloc(1, sizeof *f);
    *out = NULL;
    if (!f) return -1;
    memset(info, 0, sizeof *info);
    for (i = 0; i < offsetof(gl_api_t, desktop) / sizeof(void *); i++) slot[i] = (void *)s_v;
    *(void **)&api->CreateShader = (void *)s_u; *(void **)&api->CreateProgram = (void *)s_u;
    *(void **)&api->GetError = (void *)s_geterror; *(void **)&api->DrawElements = (void *)s_draw;
    *(void **)&api->GetIntegerv = (void *)s_iv; *(void **)&api->GetShaderiv = (void *)s_shiv; *(void **)&api->GetProgramiv = (void *)s_shiv;
    *(void **)&api->CheckFramebufferStatus = (void *)s_fbstatus; *(void **)&api->GetString = (void *)s_str;
    *(void **)&api->GenTextures = (void *)s_gen; *(void **)&api->GenBuffers = (void *)s_gen; *(void **)&api->GenFramebuffers = (void *)s_gen;
    *(void **)&api->GetUniformLocation = (void *)s_loc;
    api->GetShaderPrecisionFormat = NULL;
    api->desktop = 0;
    s_err_at = s_hang_at = -1; s_draws = s_swaps = 0;
    if (mode && !strncmp(mode, "error", 5)) s_err_at = atoi(mode + 5);
    if (mode && !strncmp(mode, "hang", 4)) s_hang_at = atoi(mode + 4);
    f->stub = 1; f->fb = info->fb = -1; f->drm = -1; f->tty = -1;
    info->w = 800; info->h = 480; info->multi = 1; info->egl_major = 1; info->egl_minor = 4;
    snprintf(info->libs, sizeof info->libs, "STUB (%s)", mode ? mode : "ok");
    snprintf(info->fbvar, sizeof info->fbvar, "no screen (stub)");
    *out = f;
    return 0;
}

/* ---------------------------------------------------------------- present */
int gpufb_swap(gpufb_t *f)
{
#if SP16_APROF
    aprof_gl_nice();
#endif
    P bo;
    uint32_t fb_id;
    int shown = 0;
    if (f->stub) {
        if (s_hang_at >= 0 && ++s_swaps >= s_hang_at) for (;;) pause();
        usleep(16000);
        return 0;
    }
    double t0 = ms_now(), t1, t2;
    if (!f->eglSwapBuffers(f->dpy, f->surf)) { const int e = f->eglGetError(); return e ? e : -1; }
    t1 = ms_now();
    if (!(bo = f->gbm_surface_lock_front_buffer(f->gsurf))) return SWAP_ERR_LOCK;
    if (fb_for(f, bo, &fb_id) < 0) { const int e = errno; f->gbm_surface_release_buffer(f->gsurf, bo); return SWAP_ERR_ADDFB | (e & 0xff); }
    settle(f);                                       /* ASYNC: the last frame's flip, waited for only now */
    t2 = ms_now();
    f->t_egl += t1 - t0; f->t_wait += t2 - t1;
    if (f->lit && f->flips + f->setcrtcs > 0) {      /* our own picture is up: flip at the vertical blank */
        struct pl_drm_page_flip pf;
        int r, tries;
        for (tries = 0; tries < 2; tries++) {
            memset(&pf, 0, sizeof pf);
            pf.crtc_id = f->crtc; pf.fb_id = fb_id; pf.flags = PL_DRM_MODE_PAGE_FLIP_EVENT; pf.user_data = ++f->flip_seq;
            r = xioctl(f->drm, PL_DRM_IOCTL_MODE_PAGE_FLIP, &pf);
            if (r == 0 || errno != EBUSY) break;
            drain_events(f, 20);                     /* a flip still pending (not ours): let it finish */
        }
        if (r == 0) {
            const double t3 = ms_now();
            f->t_flip += t3 - t2;
            f->flips++;
            f->t_n++;
            if (f->async) {                          /* on the LCD from the next vertical blank: settled next swap */
                f->inflight = bo; f->inflight_seq = pf.user_data;
                return 0;
            }
            if (!wait_flip(f, pf.user_data, 100)) f->lost++;   /* no event in 100 ms (no vblank IRQ?): go on */
            f->t_wait += ms_now() - t3;
            shown = 1;
        }
    }
    if (!shown) {                                    /* the first frame, or a refused flip: set the CRTC */
        if (set_crtc(f, fb_id) < 0) { const int e = errno; f->gbm_surface_release_buffer(f->gsurf, bo); return SWAP_ERR_SHOW | (e & 0xff); }
        f->setcrtcs++;
        f->lit = 1;
    }
    if (f->shown) f->gbm_surface_release_buffer(f->gsurf, f->shown);   /* the one before is off the LCD now */
    f->shown = bo;
    return 0;
}

int gpufb_age(gpufb_t *f)
{
    int age = 0;
    if (f->stub) return 0;
    if (!f->age_ext || !f->eglQuerySurface(f->dpy, f->surf, E_BUFFER_AGE, &age)) return 0;
    return age;
}

void gpufb_close(gpufb_t *f)
{
    int i;
    if (!f) return;
    if (g_cur == f) g_cur = NULL;
    if (f->stub) { free(f); return; }
    settle(f);                                       /* ASYNC: no flip left in flight on buffers about to go */
    if (f->dpy) {
        if (f->eglMakeCurrent) f->eglMakeCurrent(f->dpy, NULL, NULL, NULL);
        if (f->ctx) f->eglDestroyContext(f->dpy, f->ctx);
        if (f->surf) f->eglDestroySurface(f->dpy, f->surf);
        f->eglTerminate(f->dpy);
    }
    /* our framebuffers off the card, except the one on the LCD (removing it would switch the CRTC off: the last GPU
     * frame stays until the CPU path's first frame, or until the fd closes and fbdev takes the LCD back) */
    for (i = 0; i < NFB; i++)
        if (f->fbs[i].bo && f->fbs[i].bo != f->shown && f->drm >= 0) { unsigned id = f->fbs[i].fb; (void)ioctl(f->drm, PL_DRM_IOCTL_MODE_RMFB, &id); }
    if (f->shown && f->gsurf) f->gbm_surface_release_buffer(f->gsurf, f->shown);
    if (f->gsurf) f->gbm_surface_destroy(f->gsurf);
    if (f->gbm) f->gbm_device_destroy(f->gbm);
    if (f->drm >= 0) { if (f->drm == g_own_drm) g_own_drm = -1; close(f->drm); }
    if (f->tty >= 0) { (void)ioctl(f->tty, KDSETMODE, KD_TEXT); close(f->tty); }
    /* the libraries stay loaded (unloading a GPU driver mid-process is not worth the risk) */
    free(f);
}

/* ---------------------------------------------------------------- probe (as gpufb.c: four colours, read back) */
static void fill(gles_t *g, int x, int y, int w, int h, uint32_t argb)
{
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb;
    gles_emit(g, &o);
}

static uint16_t to565(uint32_t rgb) { return (uint16_t)((rgb >> 8 & 0xf800) | (rgb >> 5 & 0x07e0) | (rgb >> 3 & 0x001f)); }

int gpufb_probe(int fbi, char *line, int n)
{
    static const uint32_t col[2][4] = {{0xff0000, 0x00ff00, 0x0000ff, 0xffffff}, {0x00ffff, 0xff00ff, 0xffff00, 0x808080}};
    static const int at[4][2] = {{200, 120}, {600, 120}, {200, 360}, {600, 360}};
    gl_api_t api;
    gpufb_info_t info;
    gles_caps_t caps;
    gpufb_t *f = NULL;
    gles_t *g = NULL;
    gles_frame_t *fr = NULL;
    char err[600];
    int frame, k, bad = 0, rc;
    if (gpufb_open(&f, fbi, &info, &api, err, sizeof err)) { snprintf(line, (size_t)n, "PROBE fail gbm open: %s", err); return 1; }
    g = gles_new(1024, 2);
    fr = gles_frame_new();
    if (!g || !fr || gles_gl_init(g, &api, info.w, info.h, GLES_FBO, &caps, err, sizeof err)) {
        snprintf(line, (size_t)n, "PROBE fail gbm gl init: %s", err);
        bad = 2; goto out;
    }
    for (frame = 0; frame < 2 && !bad; frame++) {
        gles_begin(g, fr, NULL, 0);
        for (k = 0; k < 4; k++) fill(g, (k & 1) * 400, (k >> 1) * 240, 400, 240, 0xff000000u | col[frame][k]);
        gles_end(g);
        if ((rc = gles_gl_draw(g, fr, gpufb_age(f)))) { snprintf(line, (size_t)n, "PROBE fail gbm draw GL 0x%x", rc); bad = 3; break; }
        if ((rc = gpufb_swap(f))) { snprintf(line, (size_t)n, "PROBE fail gbm swap 0x%x", rc); bad = 4; break; }
        api.Finish();
        usleep(40000);
        for (k = 0; k < 4; k++) {
            /* 8888 scan-out: compared after the same 565 rounding; 565: the GPU may dither, so +-1 per channel */
            const int px = gpufb_read_visible(fbi, at[k][0], at[k][1]), want = to565(col[frame][k]);
            const int dr = ((px >> 11) & 31) - ((want >> 11) & 31), dg = ((px >> 5) & 63) - ((want >> 5) & 63), db = (px & 31) - (want & 31);
            if (px < 0 || dr < -1 || dr > 1 || dg < -1 || dg > 1 || db < -1 || db > 1) {
                snprintf(line, (size_t)n, "PROBE fail gbm frame %d: the LCD buffer has %04x at %d,%d, drew %04x (%s)", frame, px & 0xffff,
                         at[k][0], at[k][1], want, info.fbvar);
                bad = 5; break;
            }
        }
    }
    if (!bad)
        snprintf(line, (size_t)n, "PROBE ok gbm %dx%d EGL %d.%d age %d max_tex %d fbo %d highp %d/%d GL %s | %s | %s | %s",
                 info.w, info.h, info.egl_major, info.egl_minor, info.ext_buffer_age, caps.max_tex,
                 caps.fbo, caps.highp, caps.highp_bits, caps.vendor, caps.renderer, caps.version, info.fbvar);
out:
    if (g) { gles_gl_release(g); gles_free(g); }
    gles_frame_free(fr);
    gpufb_close(f);
    return bad;
}
