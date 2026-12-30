/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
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

static uint32_t mix(uint32_t a, uint32_t b, float t)
{
    const float u = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    return (uint32_t)(int)(ch8(a, 16) + (ch8(b, 16) - ch8(a, 16)) * u + 0.5f) << 16 | (uint32_t)(int)(ch8(a, 8) + (ch8(b, 8) - ch8(a, 8)) * u + 0.5f) << 8
         | (uint32_t)(int)(ch8(a, 0) + (ch8(b, 0) - ch8(a, 0)) * u + 0.5f);
}
/* [wavestyles] 3 BAND: the column's colour from its bands, the strongest leading */
static uint32_t band_colour(const wl_col_t *c)
{
    static const float P[3][3] = { { 38, 104, 255 }, { 255, 150, 28 }, { 240, 244, 255 } };
    static const float D[3] = { 44, 50, 62 };                  /* treble on DAY's light ground */
    float w[3], t, o[3];
    int i;
    w[0] = (float)c->lo / 255.0f; w[1] = (float)c->mi / 255.0f; w[2] = (float)c->hi / 255.0f;
    for (i = 0; i < 3; i++) w[i] *= w[i] * w[i];
    t = w[0] + w[1] + w[2];
    if (t <= 0.0f) t = 1.0f;
    for (i = 0; i < 3; i++) o[i] = (w[0] * P[0][i] + w[1] * P[1][i] + w[2] * (wavelook_light ? D[i] : P[2][i])) / t;
    return (uint32_t)(int)o[0] << 16 | (uint32_t)(int)o[1] << 8 | (uint32_t)(int)o[2];
}
static float col_top(const wl_col_t *c, float g, float hh) { const float v = c->mx * g; return c->mn > c->mx ? hh : (1.0f - (v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v)) * hh; }
static float col_bot(const wl_col_t *c, float g, float hh) { const float v = c->mn * g; return c->mn > c->mx ? hh : (1.0f - (v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v)) * hh; }

static void raster_style(strip_t *s, const wl_lane_t *lanes, int nl, uint32_t colour, int style)
{
    const int day = wavelook_light;
    const uint32_t TOP = day ? 0x101418u : 0xffffffu, LOW = day ? 0xdfe2e6u : 0u;   /* loud goes there, quiet comes from there */
    const uint32_t B0 = day ? mix(LOW, colour, 0.62f) : wavelook_body(colour), C0 = day ? colour : wavelook_core(colour);
    const int w = s->im.w, h = s->im.h;
    int l, x, r;
    memset(s->im.px, 0, (size_t)w * (size_t)h * sizeof(uint32_t));
    for (l = 0; l < nl; l++) {
        const wl_lane_t *L = &lanes[l];
        const float hh = (float)L->h * 0.5f, g = L->gain > 0.0f ? L->gain : 1.0f;
        if (L->h <= 0 || !L->col) continue;
        for (x = 0; x < w; x++) {
            wl_col_t c = L->col[x];
            uint32_t B = B0, C = C0;
            float top, bot, rh, ct, cbt, e0 = 0.0f, e1 = 0.0f;
            int r0, r1;
            if (style == WL_BARS && c.rms < 1.0f) {
                const int b0 = x & ~3;
                int i, any = 0;
                if ((x & 3) == 3) continue;                    /* the gap */
                for (i = b0; i < b0 + 4 && i < w; i++) {
                    const wl_col_t *q = &L->col[i];
                    if (q->mn > q->mx) continue;
                    if (!any) { c = *q; any = 1; continue; }
                    if (q->mn < c.mn) c.mn = q->mn;
                    if (q->mx > c.mx) c.mx = q->mx;
                    if (q->rms > c.rms) c.rms = q->rms;
                }
            }
            if (c.mn > c.mx) continue;
            top = col_top(&c, g, hh); bot = col_bot(&c, g, hh);
            rh = c.rms * g; if (rh > 1.0f) rh = 1.0f;
            if (style == WL_3BAND && c.bands) { C = band_colour(&c); B = mix(LOW, C, 0.60f); }
            else if (style == WL_HEAT && c.rms < 1.0f) {
                const float t = rh / 0.45f;                    /* a loud, compressed part is about 0.35 .. 0.5 */
                C = t < 0.5f ? mix(mix(LOW, colour, 0.42f), colour, t * 2.0f) : mix(colour, TOP, (t - 0.5f) * 1.7f);
                B = C;
            }
            rh *= hh;
            ct = hh - rh > top ? hh - rh : top; cbt = hh + rh < bot ? hh + rh : bot;
            if (style == WL_OUTLINE) {                         /* the line reaches half way to lower neighbours: no gaps */
                const wl_col_t *a = &L->col[x > 0 ? x - 1 : x], *b = &L->col[x + 1 < w ? x + 1 : x];
                const float ta = col_top(a, g, hh), tb = col_top(b, g, hh), ba = col_bot(a, g, hh), bb = col_bot(b, g, hh);
                e0 = ta > tb ? ta : tb; e0 = (top + e0) * 0.5f; if (e0 < top + 1.6f) e0 = top + 1.6f;
                e1 = ba < bb ? ba : bb; e1 = (bot + e1) * 0.5f; if (e1 > bot - 1.6f) e1 = bot - 1.6f;
            }
            r0 = (int)floorf(top); r1 = (int)ceilf(bot);
            if (r0 < 0) r0 = 0;
            if (r1 > L->h) r1 = L->h;
            for (r = r0; r < r1; r++) {
                const float fr = (float)r, mid = fr + 0.5f;
                float cov = (fr + 1.0f < bot ? fr + 1.0f : bot) - (fr > top ? fr : top);
                const int y = L->y + r;
                uint32_t rgb;
                if (y < 0 || y >= h || cov <= 0.0f) continue;
                if (cov > 1.0f) cov = 1.0f;
                if (style == WL_OUTLINE) {
                    const int line = mid < e0 || mid > e1 || c.rms >= 1.0f;
                    rgb = line ? C : B; if (!line) cov *= 0.38f;
                } else if (style == WL_GLOW) {
                    const float ext = mid < hh ? hh - top : bot - hh, t = ext > 0.5f ? (mid < hh ? hh - mid : mid - hh) / ext : 0.0f;
                    rgb = c.rms >= 1.0f ? C : t < 0.45f ? mix(mix(C, TOP, 0.45f), C, t / 0.45f) : mix(C, mix(LOW, colour, 0.40f), (t - 0.45f) / 0.55f);
                } else rgb = mid > ct && mid < cbt ? C : B;
                {
                    const int a = (int)(cov * 255.0f + 0.5f);
                    if (a > 0) s->im.px[(size_t)y * (size_t)w + (size_t)x] = (uint32_t)a << 24 | rgb;
                }
            }
        }
    }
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
    if (slot < 0 || slot >= WLS_N || w <= 0 || h <= 0 || sp16_offscreen) return;   /* [pushpage] the strip picture is the SP-16 page's */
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
    key = fnv(key, &wavelook_look, sizeof wavelook_look);     /* [wavestyles] */
    key = fnv(key, &wavelook_light, sizeof wavelook_light);
    for (l = 0; l < nlanes; l++) {
        key = fnv(key, &lanes[l].y, sizeof lanes[l].y); key = fnv(key, &lanes[l].h, sizeof lanes[l].h);
        key = fnv(key, &lanes[l].gain, sizeof lanes[l].gain);
        if (lanes[l].col) key = fnv(key, lanes[l].col, (size_t)w * sizeof(wl_col_t));
    }
    if (!s->used || key != s->key) {                          /* the repaint gate: draw the picture only on change */
        if (wavelook_look <= WL_TWO_TONE) raster(s, lanes, nlanes, colour);
        else raster_style(s, lanes, nlanes, colour, wavelook_look);
        s->key = key; s->used = 1;
        wavelook_rasters++;
        if (g_hook) g_hook(g_hook_ctx, &s->im);
    }
    wavelook_emits++;
    memset(&o, 0, sizeof o);
    o.kind = OP_IMAGE; o.im = &s->im; o.x = x; o.y = y; o.w = w; o.h = h; o.opacity = 100;
    emit(ectx, &o);
}
