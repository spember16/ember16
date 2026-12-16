/* [wavelook] WAVEFORM STYLE TWO TONE: pyramid, columns, lane pictures. See wavelook.h. Our own code; the look is our
 * 1.63 line's gfxd.c style A (peak envelope dark, RMS band bright, deep zoom = the interpolated curve). */
#include "wavelook.h"
#include <stdlib.h>
#include <string.h>

unsigned wavelook_rasters, wavelook_emits;

/* ---------------------------------------------------------------- lane pictures */
typedef struct { image_t im; int cap; uint32_t key; int used; } strip_t;
static strip_t g_strip[WLS_N];
static void (*g_hook)(void *, const image_t *);
static void *g_hook_ctx;

void wavelook_set_dirty_hook(void (*fn)(void *ctx, const image_t *im), void *ctx) { g_hook = fn; g_hook_ctx = ctx; }
const image_t *wavelook_strip(int slot) { return slot >= 0 && slot < WLS_N ? &g_strip[slot].im : NULL; }

static int ch8(uint32_t c, int sh) { return (int)(c >> sh & 255); }
uint32_t wavelook_body(uint32_t c)
{
    return (uint32_t)((ch8(c, 16) * 55 + 50) / 100) << 16 | (uint32_t)((ch8(c, 8) * 55 + 50) / 100) << 8 | (uint32_t)((ch8(c, 0) * 55 + 50) / 100);
}
uint32_t wavelook_core(uint32_t c)
{
    int r = (ch8(c, 16) * 125 + 3060 + 50) / 100, g = (ch8(c, 8) * 125 + 3060 + 50) / 100, b = (ch8(c, 0) * 125 + 3060 + 50) / 100;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

static uint32_t fnv(uint32_t h, const void *d, size_t n)
{
    const unsigned char *p = d;
    size_t i;
    for (i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static void raster(strip_t *s, const wl_lane_t *lanes, int nl, uint32_t colour)
{
    const uint32_t B = wavelook_body(colour), C = wavelook_core(colour);
    const int br = ch8(B, 16), bg = ch8(B, 8), bb = ch8(B, 0), cr = ch8(C, 16), cg = ch8(C, 8), cb = ch8(C, 0);
    const int w = s->im.w, h = s->im.h;
    int l, x, r;
    memset(s->im.px, 0, (size_t)w * (size_t)h * sizeof(uint32_t));
    for (l = 0; l < nl; l++) {
        const wl_lane_t *L = &lanes[l];
        const float hh = (float)L->h * 0.5f, g = L->gain > 0.0f ? L->gain : 1.0f;
        if (L->h <= 0 || !L->col) continue;
        for (x = 0; x < w; x++) {
            const wl_col_t c = L->col[x];
            float mx, mn, top, bot, rh, ct, cbt;
            int r0, r1;
            if (c.mn > c.mx) continue;
            mx = c.mx * g; mn = c.mn * g;
            if (mx > 1.0f) mx = 1.0f;
            if (mn < -1.0f) mn = -1.0f;
            if (mx < -1.0f) mx = -1.0f;
            if (mn > 1.0f) mn = 1.0f;
            top = (1.0f - mx) * hh; bot = (1.0f - mn) * hh;
            rh = c.rms * g; if (rh > 1.0f) rh = 1.0f; rh *= hh;
            ct = hh - rh > top ? hh - rh : top; cbt = hh + rh < bot ? hh + rh : bot;
            r0 = (int)floorf(top); r1 = (int)ceilf(bot);
            if (r0 < 0) r0 = 0;
            if (r1 > L->h) r1 = L->h;
            for (r = r0; r < r1; r++) {
                const float fr = (float)r;
                float cov = (fr + 1.0f < bot ? fr + 1.0f : bot) - (fr > top ? fr : top), cvr = 0.0f;
                int a, y = L->y + r;
                uint32_t rgb;
                if (y < 0 || y >= h) continue;
                if (cov <= 0.0f) continue;
                if (cov > 1.0f) cov = 1.0f;
                if (cbt > ct) {
                    cvr = (fr + 1.0f < cbt ? fr + 1.0f : cbt) - (fr > ct ? fr : ct);
                    if (cvr < 0.0f) cvr = 0.0f;
                    if (cvr > cov) cvr = cov;
                }
                a = (int)(cov * 255.0f + 0.5f);
                if (a <= 0) continue;
                if (cvr <= 0.0f) rgb = B;
                else if (cvr >= cov) rgb = C;
                else {
                    const float t = cvr / cov;
                    rgb = (uint32_t)(int)(br + (cr - br) * t + 0.5f) << 16 | (uint32_t)(int)(bg + (cg - bg) * t + 0.5f) << 8
                        | (uint32_t)(int)(bb + (cb - bb) * t + 0.5f);
                }
                s->im.px[(size_t)y * (size_t)w + (size_t)x] = (uint32_t)a << 24 | rgb;
            }
        }
    }
}

void wavelook_emit(int slot, int x, int y, int w, int h, const wl_lane_t *lanes, int nlanes, uint32_t colour,
                   emit_fn emit, void *ectx)
{
    strip_t *s;
    uint32_t key = 2166136261u;
    int l;
    draw_op_t o;
    if (slot < 0 || slot >= WLS_N || w <= 0 || h <= 0) return;
    s = &g_strip[slot];
    if (s->im.w != w || s->im.h != h) {                       /* (fixed per slot: the first use sizes it) */
        if (w * h > s->cap) {
            uint32_t *px = realloc(s->im.px, (size_t)w * (size_t)h * sizeof(uint32_t));
            if (!px) return;
            s->im.px = px; s->cap = w * h;
        }
        s->im.w = w; s->im.h = h; s->used = 0;
    }
    colour &= 0xffffffu;
    key = fnv(key, &colour, sizeof colour);
    key = fnv(key, &nlanes, sizeof nlanes);
    for (l = 0; l < nlanes; l++) {
        key = fnv(key, &lanes[l].y, sizeof lanes[l].y); key = fnv(key, &lanes[l].h, sizeof lanes[l].h);
        key = fnv(key, &lanes[l].gain, sizeof lanes[l].gain);
        if (lanes[l].col) key = fnv(key, lanes[l].col, (size_t)w * sizeof(wl_col_t));
    }
    if (!s->used || key != s->key) {                          /* the repaint gate: draw the picture only on change */
        raster(s, lanes, nlanes, colour);
        s->key = key; s->used = 1;
        wavelook_rasters++;
        if (g_hook) g_hook(g_hook_ctx, &s->im);
    }
    wavelook_emits++;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = &s->im; o.x = x; o.y = y; o.w = w; o.h = h; o.opacity = 100;
    emit(ectx, &o);
}
