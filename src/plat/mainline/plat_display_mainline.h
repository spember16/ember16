/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [plat] mainline (Linux 6.12) backend of plat_display.h.
 * Screen (B4, CPU drawing): /dev/fb0 from the DRM fbdev emulation of imx-drm (LVDS 800x480; 16 bpp seen on the unit
 * on 2026-12-17). No X server on 6.12: the app paints into memory and copies the damaged rectangles into the mmapped
 * framebuffer (juce/app/FbView.h), converting to whatever FBIOGET_VSCREENINFO reports (16 / 24 / 32 bpp, any RGB
 * offsets). The console (fbcon) is put in graphics mode (KDSETMODE KD_GRAPHICS on /dev/tty0) so it does not draw over
 * the app; it is put back (KD_TEXT) on close.
 * [display-612] Page flipping, no tearing: by default the app becomes the DRM master and draws into two RGB565 dumb
 * buffers, shown by page flips at the vertical blank (the splash on fb0 stays until the first one); else fb0 two pages
 * tall (newkernel CONFIG_DRM_FBDEV_OVERALLOC=200) with FBIOPAN_DISPLAY; else one page as before. SP16_FB_MODE picks
 * one. Closing the DRM device gives the LCD back to fb0 (the kernel restores the fbdev picture).
 * Backlight: /sys/class/backlight/<first>/brightness, the stock raw level 0..255 (System.h) scaled to max_brightness
 * (the stock rule "never write backlight sysfs" is about the stock 3.0 kernel only: 6.12 port plan B1).
 * GPU: the hard-float build (SP16_ABI=hf) has it (src/gpufb_gbm.c: GBM + EGL on etnaviv); the softfp build has none and
 * GPU GRAPHICS falls back to the CPU path. */
#ifndef SP16_PLAT_DISPLAY_MAINLINE_H
#define SP16_PLAT_DISPLAY_MAINLINE_H
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/fb.h>
#include <linux/kd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#endif

#if SP16_GPU_GBM        /* [gpu612] the hard-float build (SP16_ABI=hf): src/gpufb_gbm.c, EGL on GBM / KMS (Mesa etnaviv) */
#define PLAT_DISPLAY_GPU_BACKEND 1
#else
#define PLAT_DISPLAY_GPU_BACKEND 0
#endif
#define PLAT_DISPLAY_SW_PRESENT 1
#define PLAT_DISPLAY_X11 0
#define PLAT_GPU_DEV "/dev/dri/renderD128"
#define PLAT_GPU_POOL_PARAM "/sys/module/galcore/parameters/contiguousSize"   /* absent on 6.12: reads as empty */
#define PLAT_BACKLIGHT_DEV "/sys/class/backlight/*/brightness"
#define PLAT_SW_FB "/dev/fb0"

static inline int plat_display_fb_open(int fb, int mode)
{
    char path[32];
    if (fb != 0) { errno = ENODEV; return -1; }        /* no overlay fbdev on 6.12 (the IPU overlay is a DRM plane) */
    snprintf(path, sizeof path, "/dev/fb%d", fb);
    return open(path, mode);
}

/* ---- backlight: handle = index into one static slot (fd of brightness + max) */
typedef struct { int fd, max; } plat_ml_bl_t;
static inline plat_ml_bl_t *plat_ml_bl(void) { static plat_ml_bl_t b = { -1, 0 }; return &b; }
static inline int plat_display_backlight_open(void)
{
    plat_ml_bl_t *b = plat_ml_bl();
    DIR *d = opendir("/sys/class/backlight");
    struct dirent *e;
    if (!d) return -1;
    while ((e = readdir(d)) != NULL) {
        char p[300], v[32];
        FILE *f;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "/sys/class/backlight/%s/max_brightness", e->d_name);
        if (!(f = fopen(p, "r"))) continue;
        b->max = fgets(v, sizeof v, f) ? atoi(v) : 0;
        fclose(f);
        if (b->max <= 0) continue;
        snprintf(p, sizeof p, "/sys/class/backlight/%s/brightness", e->d_name);
        b->fd = open(p, O_WRONLY | O_CLOEXEC);
        if (b->fd >= 0) { fprintf(stderr, "[sp16-mod] app: backlight: %s (max %d)\n", p, b->max); break; }
    }
    closedir(d);
    if (b->fd < 0) { errno = ENODEV; return -1; }
    return 0;
}
/* stock raw level (0..255; 10 = screen saver dark, 0x13..0xf8 = LCD BRIGHTNESS 1..5) -> 0..max, never 0 for raw > 0 */
static inline int plat_backlight_scale(int raw, int max)
{
    int v;
    if (raw <= 0) return 0;
    if (raw > 255) raw = 255;
    v = (raw * max + 127) / 255;
    return v < 1 ? 1 : v;
}
static inline int plat_display_backlight_set(int h, int raw)
{
    plat_ml_bl_t *b = plat_ml_bl();
    char t[16];
    int n;
    (void)h;
    if (b->fd < 0) { errno = ENODEV; return -1; }
    n = snprintf(t, sizeof t, "%d\n", plat_backlight_scale(raw, b->max));
    return pwrite(b->fd, t, (size_t)n, 0) == n ? 0 : -1;
}
static inline void plat_display_backlight_close(int h) { plat_ml_bl_t *b = plat_ml_bl(); (void)h; if (b->fd >= 0) close(b->fd); b->fd = -1; }

/* ---- software present (pure parts: tested on the Mac by tools/plat612_test.c) */
#define PLAT_SW_SINGLE 0
#define PLAT_SW_PAN 1
#define PLAT_SW_KMS 2
#define PLAT_SW_FAKE 3                                   /* [fb612] SP16_FB_MODE=fake: two pages in memory (host tests) */
/* 1 = the screen is RGB565 (R 11:5, G 5:6, B 0:5): the common case (KMS dumb buffers, the unit's fb0) */
static inline int plat_sw_is565(const plat_sw_screen_t *s)
{
    return s->bpp == 16 && s->roff == 11 && s->rlen == 5 && s->goff == 5 && s->glen == 6 && s->boff == 0 && s->blen == 5;
}
/* [fb612] RGB565 fast path: constant shifts, two pixels per 32-bit store (the dumb buffers are write-combined memory:
 * fewer, wider writes); same result as the general loop below */
static inline void plat_sw_row565(uint8_t *dst, const uint32_t *src, int n)
{
    int i = 0;
#define PLAT_565(p) ((uint32_t)((((p) >> 8) & 0xf800u) | (((p) >> 5) & 0x07e0u) | (((p) >> 3) & 0x001fu)))
    if (((uintptr_t)dst & 2u) && n > 0) { const uint16_t h = (uint16_t)PLAT_565(src[0]); memcpy(dst, &h, 2); dst += 2; i = 1; }
    for (; i + 1 < n; i += 2, dst += 4) {
        const uint32_t v = PLAT_565(src[i]) | (PLAT_565(src[i + 1]) << 16);   /* little-endian: pixel i first */
        memcpy(dst, &v, 4);
    }
    if (i < n) { const uint16_t h = (uint16_t)PLAT_565(src[i]); memcpy(dst, &h, 2); }
#undef PLAT_565
}
static inline void plat_sw_convert_row(const plat_sw_screen_t *s, uint8_t *dst, const uint32_t *src, int n)
{
    int i;
    if (plat_sw_is565(s)) { plat_sw_row565(dst, src, n); return; }
    for (i = 0; i < n; i++) {
        const uint32_t p = src[i];
        const uint32_t r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff;
        const uint32_t v = ((r >> (8 - s->rlen)) << s->roff) | ((g >> (8 - s->glen)) << s->goff) | ((b >> (8 - s->blen)) << s->boff);
        if (s->bpp == 16) { const uint16_t h = (uint16_t)v; memcpy(dst + 2 * i, &h, 2); }
        else if (s->bpp == 32) memcpy(dst + 4 * i, &v, 4);
        else { dst[3 * i] = (uint8_t)v; dst[3 * i + 1] = (uint8_t)(v >> 8); dst[3 * i + 2] = (uint8_t)(v >> 16); }
    }
}
/* copy into the page being drawn (s->mem) */
static inline void plat_display_sw_put(plat_sw_screen_t *s, const uint32_t *argb, int src_stride, int x, int y, int w, int h)
{
    int row;
    if (!s->mem) return;
    if (x < 0) { argb -= x; w += x; x = 0; }
    if (y < 0) { argb -= (long)y * src_stride; h += y; y = 0; }
    if (x + w > s->w) w = s->w - x;
    if (y + h > s->h) h = s->h - y;
    if (w <= 0 || h <= 0) return;
    for (row = 0; row < h; row++)
        plat_sw_convert_row(s, s->mem + (size_t)(y + row) * (size_t)s->stride + (size_t)x * (size_t)(s->bpp / 8),
                            argb + (size_t)row * (size_t)src_stride, w);
}
/* Page flipping keeps two pages; each frame only the damaged area is painted. A page that is drawn now missed what
 * changed while the other page was being drawn, so a damaged box is owed to BOTH pages (stale_add) and the page being
 * drawn takes everything it is owed (stale_take): this frame's damage plus the last frame's. Copying only this frame's
 * damage would leave the last frame's changes out of every other page: old and new pixels alternating = flicker.
 * [fb612] Each page keeps up to PLAT_SW_STALE_N boxes. A new box joins one it touches when their union is not much
 * bigger than the two apart (close changes = one copy); far-apart boxes stay apart; a full list folds the box into the
 * one whose union grows least. The boxes may overlap (a pixel copied twice is the same pixel). */
#define PLAT_SW_STALE_N 8
static inline int plat_sw_box_area(const int *b) { return (b[2] - b[0]) * (b[3] - b[1]); }
static inline void plat_sw_box_union(int *u, const int *a, const int *b)
{
    u[0] = a[0] < b[0] ? a[0] : b[0]; u[1] = a[1] < b[1] ? a[1] : b[1];
    u[2] = a[2] > b[2] ? a[2] : b[2]; u[3] = a[3] > b[3] ? a[3] : b[3];
}
static inline void plat_sw_stale_add1(int (*list)[4], const int *nb)
{
    int b[4], i, merged = 1;
    memcpy(b, nb, sizeof b);
    while (merged) {                                     /* join every box that is (nearly) part of b */
        merged = 0;
        for (i = 0; i < PLAT_SW_STALE_N; i++) {
            int *e = list[i], u[4];
            if (e[2] <= e[0] || e[3] <= e[1]) continue;
            plat_sw_box_union(u, e, b);
            /* union at most a quarter bigger than the two apart (+ 256 px): one copy instead of two */
            if (plat_sw_box_area(u) <= (plat_sw_box_area(e) + plat_sw_box_area(b)) * 5 / 4 + 256) {
                memcpy(b, u, sizeof b); e[0] = e[1] = e[2] = e[3] = 0; merged = 1;
            }
        }
    }
    for (i = 0; i < PLAT_SW_STALE_N; i++)
        if (list[i][2] <= list[i][0] || list[i][3] <= list[i][1]) { memcpy(list[i], b, sizeof b); return; }
    {   /* full: fold into the box whose union grows least */
        int best = 0, bestGrow = 0x7fffffff, u[4];
        for (i = 0; i < PLAT_SW_STALE_N; i++) {
            int g;
            plat_sw_box_union(u, list[i], b);
            g = plat_sw_box_area(u) - plat_sw_box_area(list[i]);
            if (g < bestGrow) { bestGrow = g; best = i; }
        }
        plat_sw_box_union(u, list[best], b);
        memcpy(list[best], u, sizeof u);
    }
}
static inline void plat_sw_stale_add(plat_sw_screen_t *s, int x, int y, int w, int h)
{
    int i, b[4];
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s->w) w = s->w - x;
    if (y + h > s->h) h = s->h - y;
    if (w <= 0 || h <= 0) return;
    b[0] = x; b[1] = y; b[2] = x + w; b[3] = y + h;
    for (i = 0; i < 2; i++) plat_sw_stale_add1(s->stale[i], b);
}
/* the boxes the page being drawn (s->back) is owed, as x, y, w, h, cleared; returns how many (0 = nothing owed) */
static inline int plat_sw_stale_take_list(plat_sw_screen_t *s, int (*out)[4], int max)
{
    int (*l)[4] = s->stale[s->back & 1];
    int i, n = 0;
    for (i = 0; i < PLAT_SW_STALE_N; i++) {
        int *b = l[i];
        if (b[2] <= b[0] || b[3] <= b[1]) continue;
        if (n < max) { out[n][0] = b[0]; out[n][1] = b[1]; out[n][2] = b[2] - b[0]; out[n][3] = b[3] - b[1]; n++; }
        b[0] = b[1] = b[2] = b[3] = 0;
    }
    return n;
}
/* the bounding box of everything the page being drawn is owed, cleared; 0 = nothing owed (tools/fbtest612.c) */
static inline int plat_sw_stale_take(plat_sw_screen_t *s, int *x, int *y, int *w, int *h)
{
    int l[PLAT_SW_STALE_N][4], n = plat_sw_stale_take_list(s, l, PLAT_SW_STALE_N), i, x1, y1;
    if (!n) return 0;
    *x = l[0][0]; *y = l[0][1]; x1 = l[0][0] + l[0][2]; y1 = l[0][1] + l[0][3];
    for (i = 1; i < n; i++) {
        if (l[i][0] < *x) *x = l[i][0];
        if (l[i][1] < *y) *y = l[i][1];
        if (l[i][0] + l[i][2] > x1) x1 = l[i][0] + l[i][2];
        if (l[i][1] + l[i][3] > y1) y1 = l[i][1] + l[i][3];
    }
    *w = x1 - *x; *h = y1 - *y;
    return 1;
}

/* after a page is handed to the display: the other page is drawn next */
static inline void plat_sw_flip_done(plat_sw_screen_t *s)
{
    s->shown = 1;
    s->flips++;
    s->back ^= 1;
    s->mem = s->page[s->back];
}

/* ---- DRM / KMS, raw ioctls (no libdrm: the app's eglibc sysroot has none; fbtest612 links static). The structs are
 * the kernel uAPI's (include/uapi/drm/drm.h, drm_mode.h) under our own names; tools/plat612_test.sh checks sizes and
 * ioctl numbers against the real headers. */
#include <stdint.h>
struct pl_drm_modeinfo { uint32_t clock; uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew;
    uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan; uint32_t vrefresh, flags, type; char name[32]; };
struct pl_drm_card_res { uint64_t fb_id_ptr, crtc_id_ptr, connector_id_ptr, encoder_id_ptr;
    uint32_t count_fbs, count_crtcs, count_connectors, count_encoders, min_width, max_width, min_height, max_height; };
struct pl_drm_crtc { uint64_t set_connectors_ptr; uint32_t count_connectors, crtc_id, fb_id, x, y, gamma_size, mode_valid;
    struct pl_drm_modeinfo mode; };
struct pl_drm_get_encoder { uint32_t encoder_id, encoder_type, crtc_id, possible_crtcs, possible_clones; };
struct pl_drm_get_connector { uint64_t encoders_ptr, modes_ptr, props_ptr, prop_values_ptr;
    uint32_t count_modes, count_props, count_encoders, encoder_id, connector_id, connector_type, connector_type_id,
             connection, mm_width, mm_height, subpixel, pad; };
struct pl_drm_fb_cmd { uint32_t fb_id, width, height, pitch, bpp, depth, handle; };
struct pl_drm_page_flip { uint32_t crtc_id, fb_id, flags, reserved; uint64_t user_data; };
struct pl_drm_create_dumb { uint32_t height, width, bpp, flags, handle, pitch; uint64_t size; };
struct pl_drm_map_dumb { uint32_t handle, pad; uint64_t offset; };
struct pl_drm_destroy_dumb { uint32_t handle; };
struct pl_drm_event { uint32_t type, length; };
#define PL_DRM_IOWR(nr, t) _IOWR('d', nr, t)
#define PL_DRM_IOCTL_SET_MASTER _IO('d', 0x1e)
#define PL_DRM_IOCTL_MODE_GETRESOURCES PL_DRM_IOWR(0xA0, struct pl_drm_card_res)
#define PL_DRM_IOCTL_MODE_GETCRTC PL_DRM_IOWR(0xA1, struct pl_drm_crtc)
#define PL_DRM_IOCTL_MODE_SETCRTC PL_DRM_IOWR(0xA2, struct pl_drm_crtc)
#define PL_DRM_IOCTL_MODE_GETENCODER PL_DRM_IOWR(0xA6, struct pl_drm_get_encoder)
#define PL_DRM_IOCTL_MODE_GETCONNECTOR PL_DRM_IOWR(0xA7, struct pl_drm_get_connector)
#define PL_DRM_IOCTL_MODE_ADDFB PL_DRM_IOWR(0xAE, struct pl_drm_fb_cmd)
#define PL_DRM_IOCTL_MODE_RMFB PL_DRM_IOWR(0xAF, unsigned int)
#define PL_DRM_IOCTL_MODE_PAGE_FLIP PL_DRM_IOWR(0xB0, struct pl_drm_page_flip)
#define PL_DRM_IOCTL_MODE_CREATE_DUMB PL_DRM_IOWR(0xB2, struct pl_drm_create_dumb)
#define PL_DRM_IOCTL_MODE_MAP_DUMB PL_DRM_IOWR(0xB3, struct pl_drm_map_dumb)
#define PL_DRM_IOCTL_MODE_DESTROY_DUMB PL_DRM_IOWR(0xB4, struct pl_drm_destroy_dumb)
#define PL_DRM_MODE_PAGE_FLIP_EVENT 0x01
#define PL_DRM_EVENT_FLIP_COMPLETE 0x02
#define PL_DRM_MODE_CONNECTED 1

/* [fb612] SP16_FB_MODE=fake: an 800x480 RGB565 screen of two pages in memory, "shown" by swapping (host tests of the
 * splash -> app hand-over and of FbView; nothing is displayed). Any OS. */
static inline int plat_ml_fake_open(plat_sw_screen_t *s, char *err, size_t len)
{
    s->w = 800; s->h = 480; s->bpp = 16; s->stride = 1600;
    s->roff = 11; s->rlen = 5; s->goff = 5; s->glen = 6; s->boff = 0; s->blen = 5;
    s->len = (size_t)s->stride * (size_t)s->h;
    s->page[0] = (uint8_t *)calloc(2, s->len);
    if (!s->page[0]) { snprintf(err, len, "fake screen: no memory"); return -1; }
    s->page[1] = s->page[0] + s->len;
    s->kind = PLAT_SW_FAKE; s->nbuf = 2; s->back = 0; s->mem = s->page[0];
    snprintf(s->desc, sizeof s->desc, "fake 800x480 16 bpp, 2 pages in memory (SP16_FB_MODE=fake)");
    return 0;
}
static inline int plat_ml_want_fake(void) { const char *w = getenv("SP16_FB_MODE"); return w && !strcmp(w, "fake"); }

#ifdef __linux__
#include <poll.h>
#include <time.h>
static inline long long plat_ml_now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static inline int plat_ml_ioctl(int fd, unsigned long req, void *arg)
{
    int r;
    do r = ioctl(fd, req, arg); while (r < 0 && (errno == EINTR || errno == EAGAIN));
    return r;
}
static inline void plat_ml_kms_free(plat_sw_screen_t *s)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (s->page[i] && s->klen[i]) munmap(s->page[i], s->klen[i]);
        s->page[i] = NULL; s->klen[i] = 0;
        if (s->kfb[i]) { unsigned int id = s->kfb[i]; (void)ioctl(s->drm, PL_DRM_IOCTL_MODE_RMFB, &id); s->kfb[i] = 0; }
        if (s->khandle[i]) { struct pl_drm_destroy_dumb d = { s->khandle[i] }; (void)ioctl(s->drm, PL_DRM_IOCTL_MODE_DESTROY_DUMB, &d); s->khandle[i] = 0; }
    }
    if (s->drm >= 0) close(s->drm);
    s->drm = -1;
}
/* KMS: the connected connector, its CRTC (the one the fbdev emulation lit, or the first it may use), the mode on the
 * LCD, two RGB565 dumb buffers. Nothing is shown until the first plat_display_sw_present(): the splash stays. */
static inline int plat_ml_kms_open_dev(plat_sw_screen_t *s, const char *dev, char *err, size_t len)
{
    struct pl_drm_card_res res;
    uint32_t crtcs[8], conns[8];
    struct pl_drm_get_connector gc;
    struct pl_drm_modeinfo *modes = NULL;
    struct pl_drm_crtc cr;
    unsigned i, k;
    int found = 0;
    s->drm = open(dev, O_RDWR | O_CLOEXEC);
    if (s->drm < 0) { snprintf(err, len, "%s: %s", dev, strerror(errno)); return -1; }
    (void)ioctl(s->drm, PL_DRM_IOCTL_SET_MASTER, 0);          /* the first opener is master anyway; fbdev is not one */
    memset(&res, 0, sizeof res);
    if (plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) { snprintf(err, len, "GETRESOURCES: %s", strerror(errno)); goto fail; }
    if (res.count_crtcs > 8 || res.count_connectors > 8) { snprintf(err, len, "too many CRTCs / connectors"); goto fail; }
    res.count_fbs = res.count_encoders = 0; res.fb_id_ptr = res.encoder_id_ptr = 0;
    res.crtc_id_ptr = (uint64_t)(uintptr_t)crtcs; res.connector_id_ptr = (uint64_t)(uintptr_t)conns;
    if (plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) { snprintf(err, len, "GETRESOURCES: %s", strerror(errno)); goto fail; }
    if (res.count_crtcs > 8) res.count_crtcs = 8;
    if (res.count_connectors > 8) res.count_connectors = 8;
    for (i = 0; i < res.count_connectors && !found; i++) {
        struct pl_drm_get_encoder enc;
        uint32_t encs[16];
        unsigned nm;
        memset(&gc, 0, sizeof gc);
        gc.connector_id = conns[i];
        if (plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_GETCONNECTOR, &gc) < 0) continue;
        if (gc.connection != PL_DRM_MODE_CONNECTED || gc.count_modes == 0) continue;
        /* the kernel fills the arrays only when they hold all entries: room for every mode, encoders capped */
        if (gc.count_encoders > 16) continue;
        nm = gc.count_modes + 4;                                   /* a hotplug in between may add some */
        free(modes);
        if (!(modes = (struct pl_drm_modeinfo *)calloc(nm, sizeof *modes))) continue;
        gc.count_modes = nm;
        gc.count_props = 0; gc.props_ptr = gc.prop_values_ptr = 0;
        gc.modes_ptr = (uint64_t)(uintptr_t)modes; gc.encoders_ptr = (uint64_t)(uintptr_t)encs;
        if (plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_GETCONNECTOR, &gc) < 0 || gc.count_modes == 0 || gc.count_modes > nm) continue;
        if (modes[0].hdisplay == 0) continue;                      /* not filled */
        s->conn = conns[i];
        memset(&enc, 0, sizeof enc);
        enc.encoder_id = gc.encoder_id ? gc.encoder_id : (gc.count_encoders ? encs[0] : 0);
        if (!enc.encoder_id || plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_GETENCODER, &enc) < 0) continue;
        s->crtc = enc.crtc_id;                                   /* lit by the fbdev emulation (splash / band) */
        for (k = 0; !s->crtc && k < res.count_crtcs; k++)
            if (enc.possible_crtcs & (1u << k)) s->crtc = crtcs[k];
        if (!s->crtc) continue;
        memset(&cr, 0, sizeof cr);
        cr.crtc_id = s->crtc;
        if (plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_GETCRTC, &cr) == 0 && cr.mode_valid && cr.fb_id) {
            memcpy(s->kmode, &cr.mode, sizeof cr.mode); s->kmodeset = 0;       /* keep the mode on the LCD: no modeset */
        } else {
            unsigned m = 0;                                       /* the panel's preferred mode (type bit 3) */
            for (k = 0; k < gc.count_modes; k++) if (modes[k].type & 8u) { m = k; break; }
            if (k == gc.count_modes)
                for (k = 0; k < gc.count_modes; k++) if (modes[k].hdisplay <= 1920 && modes[k].vdisplay <= 1080) { m = k; break; }
            memcpy(s->kmode, &modes[m], sizeof modes[m]); s->kmodeset = 1;
        }
        found = 1;
    }
    free(modes); modes = NULL;
    if (!found) { snprintf(err, len, "no connected display with a CRTC"); goto fail; }
    {
        const struct pl_drm_modeinfo *m = (const struct pl_drm_modeinfo *)(const void *)s->kmode;
        s->w = m->hdisplay; s->h = m->vdisplay;
    }
    s->bpp = 16; s->roff = 11; s->rlen = 5; s->goff = 5; s->glen = 6; s->boff = 0; s->blen = 5;
    for (i = 0; i < 2; i++) {
        struct pl_drm_create_dumb cd;
        struct pl_drm_fb_cmd fc;
        struct pl_drm_map_dumb md;
        void *p;
        memset(&cd, 0, sizeof cd);
        cd.width = (uint32_t)s->w; cd.height = (uint32_t)s->h; cd.bpp = 16;
        if (plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_CREATE_DUMB, &cd) < 0) { snprintf(err, len, "CREATE_DUMB %dx%d: %s", s->w, s->h, strerror(errno)); goto fail; }
        s->khandle[i] = cd.handle;
        if (i == 0) s->stride = (int)cd.pitch;
        else if ((int)cd.pitch != s->stride) { snprintf(err, len, "dumb buffers differ in pitch"); goto fail; }
        memset(&fc, 0, sizeof fc);
        fc.width = cd.width; fc.height = cd.height; fc.pitch = cd.pitch; fc.bpp = 16; fc.depth = 16; fc.handle = cd.handle;
        if (plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_ADDFB, &fc) < 0) { snprintf(err, len, "ADDFB: %s", strerror(errno)); goto fail; }
        s->kfb[i] = fc.fb_id;
        memset(&md, 0, sizeof md);
        md.handle = cd.handle;
        if (plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_MAP_DUMB, &md) < 0) { snprintf(err, len, "MAP_DUMB: %s", strerror(errno)); goto fail; }
        p = mmap(NULL, (size_t)cd.size, PROT_READ | PROT_WRITE, MAP_SHARED, s->drm, (off_t)md.offset);
        if (p == MAP_FAILED) { snprintf(err, len, "dumb mmap: %s", strerror(errno)); goto fail; }
        s->page[i] = (uint8_t *)p; s->klen[i] = (size_t)cd.size;
        memset(p, 0, (size_t)cd.size);
    }
    s->kind = PLAT_SW_KMS; s->nbuf = 2; s->back = 0; s->mem = s->page[0]; s->len = (size_t)s->stride * (size_t)s->h;
    snprintf(s->desc, sizeof s->desc, "%s", dev);               /* named in the log line (plat_display_sw_open) */
    return 0;
fail:
    free(modes);
    plat_ml_kms_free(s);
    return -1;
}
/* the DRM device that drives the LCD: SP16_DRM_DEV (tests), else the first of card0..card7 with a connected display
 * (etnaviv, the GPU, is a card too, without connectors: the numbering is not fixed) */
static inline int plat_ml_kms_open(plat_sw_screen_t *s, char *err, size_t len)
{
    const char *dev = getenv("SP16_DRM_DEV");
    char path[32];
    int i;
    if (dev && *dev) return plat_ml_kms_open_dev(s, dev, err, len);
    for (i = 0; i < 8; i++) {
        snprintf(path, sizeof path, "/dev/dri/card%d", i);
        if (access(path, F_OK) != 0) continue;
        memset(s, 0, sizeof *s); s->fd = s->tty = s->drm = -1;
        if (plat_ml_kms_open_dev(s, path, err, len) == 0) return 0;
    }
    if (!*err) snprintf(err, len, "no /dev/dri/card*");
    return -1;
}
/* fbdev: fb0 of the DRM fbdev emulation; two pages when it is at least twice as tall as the screen
 * (CONFIG_DRM_FBDEV_OVERALLOC=200 in newkernel's sp16.config) */
static inline int plat_ml_fb_open(plat_sw_screen_t *s, int want_pan, char *err, size_t len)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo fx;
    size_t maplen;
    s->fd = open(PLAT_SW_FB, O_RDWR | O_CLOEXEC);
    if (s->fd < 0) { snprintf(err, len, "%s: %s", PLAT_SW_FB, strerror(errno)); return -1; }
    if (ioctl(s->fd, FBIOGET_VSCREENINFO, &v) < 0 || ioctl(s->fd, FBIOGET_FSCREENINFO, &fx) < 0) {
        snprintf(err, len, "%s is not a framebuffer", PLAT_SW_FB); close(s->fd); s->fd = -1; return -1;
    }
    s->w = (int)v.xres; s->h = (int)v.yres; s->bpp = (int)v.bits_per_pixel; s->stride = (int)fx.line_length;
    s->roff = v.red.offset; s->rlen = v.red.length; s->goff = v.green.offset; s->glen = v.green.length;
    s->boff = v.blue.offset; s->blen = v.blue.length;
    if ((s->bpp != 16 && s->bpp != 24 && s->bpp != 32) || !s->rlen || s->rlen > 8 || !s->glen || s->glen > 8 ||
        !s->blen || s->blen > 8 || s->w <= 0 || s->h <= 0 || s->stride < s->w * (s->bpp / 8) ||
        (size_t)s->stride * (size_t)s->h > (size_t)fx.smem_len) {
        snprintf(err, len, "%s: unsupported format %dx%d %d bpp", PLAT_SW_FB, s->w, s->h, s->bpp); close(s->fd); s->fd = -1; return -1;
    }
    s->len = (size_t)s->stride * (size_t)s->h;
    s->nbuf = (want_pan && v.yres_virtual >= 2 * v.yres && (size_t)fx.smem_len >= 2 * s->len) ? 2 : 1;
    maplen = s->len * (size_t)s->nbuf;
    s->page[0] = (uint8_t *)mmap(NULL, maplen, PROT_READ | PROT_WRITE, MAP_SHARED, s->fd, 0);
    if (s->page[0] == MAP_FAILED) { s->page[0] = NULL; snprintf(err, len, "%s mmap: %s", PLAT_SW_FB, strerror(errno)); close(s->fd); s->fd = -1; return -1; }
    s->page[1] = s->nbuf == 2 ? s->page[0] + s->len : NULL;
    s->klen[0] = maplen;
    if (s->nbuf == 2) {
        s->kind = PLAT_SW_PAN;
        s->back = (v.yoffset >= v.yres) ? 0 : 1;               /* draw the page not on the LCD (the splash's is 0) */
    } else {
        s->kind = PLAT_SW_SINGLE; s->back = 0;
        v.xoffset = 0; v.yoffset = 0;                           /* we draw at offset 0; this also lights the display */
        (void)ioctl(s->fd, FBIOPAN_DISPLAY, &v);                /* (no fbcon on 6.12: nothing has set the mode yet) */
        (void)ioctl(s->fd, FBIOBLANK, FB_BLANK_UNBLANK);
        s->shown = 1;
    }
    s->mem = s->page[s->back];
    return 0;
}
/* SP16_FB_MODE=kms|pan|single picks one (tests, A/B on the unit); default: kms, else pan, else single */
static inline int plat_display_sw_open(plat_sw_screen_t *s, char *err, size_t len)
{
    const char *want = getenv("SP16_FB_MODE");
    char e1[96] = "";
    memset(s, 0, sizeof *s);
    s->fd = s->tty = s->drm = -1;
    if (plat_ml_want_fake()) return plat_ml_fake_open(s, err, len);
    if (!want || !*want) want = "auto";
    if (strcmp(want, "kms") == 0 || strcmp(want, "auto") == 0) {
        if (plat_ml_kms_open(s, e1, sizeof e1) != 0) {
            if (strcmp(want, "kms") == 0) { snprintf(err, len, "kms: %s", e1); return -1; }
            memset(s, 0, sizeof *s); s->fd = s->tty = s->drm = -1;
        }
    }
    if (s->kind != PLAT_SW_KMS && plat_ml_fb_open(s, strcmp(want, "single") != 0, err, len) != 0) return -1;
    char kdev[48];
    snprintf(kdev, sizeof kdev, "%.40s", s->kind == PLAT_SW_KMS ? s->desc : PLAT_SW_FB);
    s->tty = open("/dev/tty0", O_RDWR | O_CLOEXEC | O_NOCTTY);   /* NOCTTY: we run under setsid */  /* no console text over the app */
    if (s->tty >= 0 && ioctl(s->tty, KDSETMODE, KD_GRAPHICS) < 0) { close(s->tty); s->tty = -1; }
    snprintf(s->desc, sizeof s->desc, "%s %dx%d %d bpp (R%u:%u G%u:%u B%u:%u), stride %d, %s%s%s%s",
             kdev, s->w, s->h, s->bpp, s->roff, s->rlen, s->goff, s->glen,
             s->boff, s->blen, s->stride,
             s->kind == PLAT_SW_KMS ? "2 pages, page flip at vblank" : s->kind == PLAT_SW_PAN ? "2 pages, pan at vblank" : "1 page (can tear)",
             s->tty >= 0 ? ", console in graphics mode" : "", *e1 ? ", kms: " : "", e1);
    return 0;
}
/* 1 = s->mem may be drawn now; 0 = the last flip has not happened yet (KMS): keep the damage, try next tick */
static inline int plat_display_sw_ready(plat_sw_screen_t *s)
{
    struct pollfd pf;
    char buf[256];
    if (s->kind != PLAT_SW_KMS || !s->pending) return 1;
    pf.fd = s->drm; pf.events = POLLIN; pf.revents = 0;
    while (poll(&pf, 1, 0) > 0 && (pf.revents & POLLIN)) {
        ssize_t n = read(s->drm, buf, sizeof buf), o = 0;
        if (n <= 0) break;
        while (o + (ssize_t)sizeof(struct pl_drm_event) <= n) {
            struct pl_drm_event ev;
            memcpy(&ev, buf + o, sizeof ev);
            if (ev.type == PL_DRM_EVENT_FLIP_COMPLETE) s->pending = 0;
            if (ev.length < sizeof ev) break;
            o += (ssize_t)ev.length;
        }
        pf.revents = 0;
    }
    if (s->pending) {
        if (plat_ml_now_ms() - s->flip_ms > 100) { s->pending = 0; s->lost++; return 1; }   /* no vblank IRQ: go on */
        s->busy++;
    }
    return !s->pending;
}
/* show the page just drawn (nbuf 2) at the next vertical blank; the other page becomes s->mem. 0 = ok */
static inline int plat_display_sw_present(plat_sw_screen_t *s)
{
    if (s->nbuf < 2) return 0;
    if (s->kind == PLAT_SW_FAKE) { plat_sw_flip_done(s); return 0; }
    if (s->kind == PLAT_SW_KMS) {
        int r = -1;
        if (!s->kmodeset) {                                     /* CRTC lit (fbdev): flip, no modeset, no blank */
            struct pl_drm_page_flip pf;
            memset(&pf, 0, sizeof pf);
            pf.crtc_id = s->crtc; pf.fb_id = s->kfb[s->back]; pf.flags = PL_DRM_MODE_PAGE_FLIP_EVENT;
            r = plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_PAGE_FLIP, &pf);
            if (r == 0) { s->pending = 1; s->flip_ms = plat_ml_now_ms(); }
        }
        if (r != 0) {                                           /* first picture (or a flip refused): set the CRTC */
            struct pl_drm_crtc cr;
            uint32_t conn = s->conn;
            memset(&cr, 0, sizeof cr);
            cr.crtc_id = s->crtc; cr.fb_id = s->kfb[s->back]; cr.set_connectors_ptr = (uint64_t)(uintptr_t)&conn;
            cr.count_connectors = 1; cr.mode_valid = 1; memcpy(&cr.mode, s->kmode, sizeof cr.mode);
            if (plat_ml_ioctl(s->drm, PL_DRM_IOCTL_MODE_SETCRTC, &cr) < 0) return -1;
            s->kmodeset = 0;                                    /* SETCRTC returns once the page is on the LCD */
        }
    } else {
        struct fb_var_screeninfo v;
        if (ioctl(s->fd, FBIOGET_VSCREENINFO, &v) < 0) return -1;
        v.xoffset = 0; v.yoffset = (unsigned)(s->back * s->h);
        if (ioctl(s->fd, FBIOPAN_DISPLAY, &v) < 0) return -1;   /* returns after the vertical blank (atomic commit) */
        if (!s->shown) (void)ioctl(s->fd, FBIOBLANK, FB_BLANK_UNBLANK);
    }
    plat_sw_flip_done(s);
    return 0;
}
static inline void plat_display_sw_close(plat_sw_screen_t *s)
{
    if (s->kind == PLAT_SW_KMS) plat_ml_kms_free(s);            /* closing the DRM device gives the LCD back to fb0 */
    else if (s->kind == PLAT_SW_FAKE) free(s->page[0]);
    else if (s->page[0]) munmap(s->page[0], s->klen[0]);
    s->page[0] = s->page[1] = s->mem = NULL;
    if (s->fd >= 0) { close(s->fd); s->fd = -1; }
    if (s->tty >= 0) { (void)ioctl(s->tty, KDSETMODE, KD_TEXT); close(s->tty); s->tty = -1; }
}
#else
static inline int plat_display_sw_open(plat_sw_screen_t *s, char *err, size_t len)
{
    memset(s, 0, sizeof *s); s->fd = s->tty = s->drm = -1;
    if (plat_ml_want_fake()) return plat_ml_fake_open(s, err, len);
    snprintf(err, len, "not Linux"); return -1;
}
static inline int plat_display_sw_ready(plat_sw_screen_t *s) { (void)s; return 1; }
static inline int plat_display_sw_present(plat_sw_screen_t *s) { if (s->kind == PLAT_SW_FAKE && s->nbuf > 1) plat_sw_flip_done(s); return 0; }
static inline void plat_display_sw_close(plat_sw_screen_t *s) { if (s->kind == PLAT_SW_FAKE) free(s->page[0]); s->page[0] = s->page[1] = s->mem = NULL; }
#endif

#endif
