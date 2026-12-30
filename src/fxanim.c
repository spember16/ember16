/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [fxanim] TRACK MENU FX row icons + their animation: see fxanim.h. Each kind's frame (S = 22 px, t = clock s):
 * [fxicons3] made for the icons of fxicons.h:
 *   DELAY     the three discs light up one after the other: dry, first echo, the later ones - in real time (TIME, 0.12 ..
 *             1.2 s shown), their strength FEEDBACK^k
 *   TAPE      TAPE ECHO: the spoked reels turn (faster for shorter TIME, FLUTTER wobbles them; at 22 px a glint goes
 *             round), tape and heads light for each echo (FEEDBACK^k)
 *   REVERB    a light travels outwards through the arches: spacing by ROOM SIZE, how far it carries by DECAY
 *   MOD       CHORUS / FLANGER / PHASER: a light sweeps across at the LFO (RATE), its width by WIDTH; PHASE offset =
 *             a second light; FEEDBACK brightens (1.63 sweep)
 *   RINGMOD   the two rings take turns at the wobble RATE by DEPTH; a shimmer whose spacing follows FREQUENCY
 *   TREMOLO   brightness = the LFO's gain as the DSP computes it (live phase, SHAPE, DEPTH)
 *   AUTOPAN   the icon moves left / right with the LFO's pan, the side it leans to is brighter
 *   AUTOWAH   a light at the filter's position: FREQUENCY + RANGE x the track's level x SENS; narrower with RESONANCE
 *   DIST      jitter 12 times a second, stronger with DRIVE; more contrast (1.63)
 *   LOFI      a light hops along the steps: fewer, wider hops by REDUCTION, harder by BIT DEPTH (clean: still)
 *   CURVE     FILTER / 2BAND EQ / CHANNEL EQ / PARAMETRIC EQ: the live response (incl. LFO / lock modulation) drawn
 *             over the dimmed icon, brighter with the track's level (the signal going through), a dot pulsing at the
 *             cutoff (FILTER)
 *   COMP      the press is squashed by the live gain reduction
 *   LIMIT     the bar lights with the live gain reduction, the peaks over it go (a lower CEILING keeps them dimmer)
 *   DUCK      squashed and darkened by the duck envelope (source hits, ATTACK / RELEASE, DEPTH)
 *   TRANSIENT a flash on each hit (ATTACK: + brighter / - dimmer), a tail as long as SUSTAIN says
 * GLUE, TAPE, MAXIMIZER, IMAGER and the AIRWINDOWS effects stand still. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fxanim.h"
#include "fxicons.h"

#define S FXA_S
unsigned fxanim_rasters;
static void (*g_hook)(void *, const image_t *);
static void *g_hook_ctx;
void fxanim_set_dirty_hook(void (*fn)(void *ctx, const image_t *im), void *ctx) { g_hook = fn; g_hook_ctx = ctx; }
void fxanim_dirty(const image_t *im) { if (g_hook && im) g_hook(g_hook_ctx, im); }   /* [fxpageanim] */

/* ---- still pictures, cached per source ---- */
typedef struct { const void *key; int kind; image_t im; uint32_t px[S * S]; } rest_t;
static rest_t g_rest[40];
static int g_nrest;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static uint32_t pack(float r, float g, float b, float a)       /* premultiplied (rgb 0..255 x a, a 0..1) -> ARGB */
{
    unsigned A, R, G, B;
    a = clampf(a, 0, 1);
    if (a < 1.0f / 512) return 0;
    A = (unsigned)(a * 255 + 0.5f);
    R = (unsigned)clampf(r / a + 0.5f, 0, 255); G = (unsigned)clampf(g / a + 0.5f, 0, 255); B = (unsigned)clampf(b / a + 0.5f, 0, 255);
    return A << 24 | R << 16 | G << 8 | B;
}

/* a code-drawn icon's tone (fx::IconFn: 1 front, 2 middle, 3 back) as a colour: fxicons.h's greys, the set's own */
static void fn_rgb(int v, float *r, float *g, float *b)
{
    const uint32_t c = fxicon_tone(v, 0);
    *r += (float)(c >> 16 & 255); *g += (float)(c >> 8 & 255); *b += (float)(c & 255);
}

/* a code-drawn 57 px icon (fx::IconFn: effects of a loaded set we do not know) as a picture, once per function and set
 * (2 x 2 supersampled) */
static const image_t *big_icon(fxa_iconfn fn)
{
    static struct { fxa_iconfn fn; unsigned gen; image_t im; uint32_t px[57 * 57]; } c[24];
    static int n;
    int i, x, y, j, k, had;
    if (!fn) return NULL;
    for (i = 0; i < n; i++) if (c[i].fn == fn) break;
    had = i < n;
    if (had && c[i].gen == skin_generation()) return &c[i].im;
    if (!had) { if (n >= 24) return NULL; n++; }
    c[i].fn = fn; c[i].gen = skin_generation(); c[i].im.w = 57; c[i].im.h = 57; c[i].im.px = c[i].px;
    for (y = 0; y < 57; y++)
        for (x = 0; x < 57; x++) {
            float r = 0, g = 0, b = 0, a = 0;
            for (j = 0; j < 2; j++)
                for (k = 0; k < 2; k++) {
                    const int v = fn(x + (k + 0.5f) / 2, y + (j + 0.5f) / 2);
                    if (v > 0) { fn_rgb(v, &r, &g, &b); a++; }
                }
            c[i].px[y * 57 + x] = pack(r / 4, g / 4, b / 4, a / 4);
        }
    if (had) fxanim_dirty(&c[i].im);
    return &c[i].im;
}

/* [fxtiles] the 57 px still of a slot: our icon (fxicons.h), a picture or a code-drawn icon */
const image_t *fxanim_rest57(const image_t *pic57, fxa_iconfn fn, int kind)
{
    if (kind == FXA_TAPE && !pic57) return fxicon_picture(fxicon_find("TapeEcho"), 57, 0);
    if (pic57) return fxicon_fresh(pic57);
    return big_icon(fn);
}

const image_t *fxanim_rest(const image_t *pic, fxa_iconfn fn, int kind)
{
    const void *key = pic ? (const void *)pic : (const void *)fn;
    rest_t *e;
    int i, x, y, k, j;
    static unsigned gen;                                /* [assetsday] a live set change: new source pictures, start over */
    static int used;
    if (kind == FXA_TAPE && !pic) return fxicon_picture(fxicon_find("TapeEcho"), S, 0);
    if (fxicon_of(pic) >= 0) return fxicon_picture(fxicon_of(pic), S, 0);    /* [fxicons3] drawn for 22 px */
    if (key == NULL) return NULL;
    if (gen != skin_generation()) { gen = skin_generation(); g_nrest = 0; }
    for (i = 0; i < g_nrest; i++) if (g_rest[i].key == key) return &g_rest[i].im;
    i = g_nrest < 40 ? g_nrest++ : 39;
    e = &g_rest[i];                                        /* (40 = every type twice over; the last one is reused) */
    if (i < used) fxanim_dirty(&e->im); else used = i + 1;
    e->key = key; e->kind = kind; e->im.w = S; e->im.h = S; e->im.px = e->px;
    for (y = 0; y < S; y++)
        for (x = 0; x < S; x++) {
            float r = 0, g = 0, b = 0, a = 0;
            for (j = 0; j < 4; j++)
                for (k = 0; k < 4; k++) {
                    const float sx = (x + (k + 0.5f) / 4) * 57.0f / S, sy = (y + (j + 0.5f) / 4) * 57.0f / S;
                    if (pic) {
                        const int ix = (int)sx < pic->w ? (int)sx : pic->w - 1, iy = (int)sy < pic->h ? (int)sy : pic->h - 1;
                        const uint32_t p = pic->px[iy * pic->w + ix];
                        const float pa = (p >> 24) / 255.0f;
                        r += (p >> 16 & 255) * pa; g += (p >> 8 & 255) * pa; b += (p & 255) * pa; a += pa;
                    } else {
                        const int v = fn(sx, sy);
                        if (v > 0) { fn_rgb(v, &r, &g, &b); a += 1; }
                    }
                }
            e->px[y * S + x] = pack(r / 16, g / 16, b / 16, a / 16);
        }
    return &e->im;
}

const image_t *fxanim_stock_pic(int i)
{
    const int ic = fxicon_tm(i < 0 || i > 16 ? 0 : i);           /* [fxicons3] the same maps as the p51xx pictures */
    return ic >= 0 ? fxicon_picture(ic, 57, 0) : skin_picture("p5138_fxicon18_1nrm");
}

/* ---- the animated frame ---- */
typedef struct { float r, g, b, a; } p4;
static p4 texel(const image_t *im, int x, int y)
{
    p4 o = { 0, 0, 0, 0 };
    uint32_t p;
    if (x < 0 || y < 0 || x >= im->w || y >= im->h) return o;     /* [fxtiles] any size */
    p = im->px[y * im->w + x];
    o.a = (p >> 24) / 255.0f; o.r = (p >> 16 & 255) * o.a; o.g = (p >> 8 & 255) * o.a; o.b = (p & 255) * o.a;
    return o;
}
static p4 samp(const image_t *im, float x, float y)            /* bilinear, pixel centres at +0.5 */
{
    const float k = (float)im->w / (float)S;                      /* [fxtiles] 22-px coordinates on any size picture */
    const float fx = x * k - 0.5f, fy = y * k - 0.5f;
    const int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    const float u = fx - x0, v = fy - y0;
    p4 a, b, c, d, o;
    if (x0 >= 0 && y0 >= 0 && x0 + 1 < im->w && y0 + 1 < im->h) {   /* [optui] nothing here (most of an icon): done */
        const uint32_t *q = im->px + y0 * im->w + x0;
        if (!((q[0] | q[1] | q[im->w] | q[im->w + 1]) >> 24)) { o.r = o.g = o.b = o.a = 0; return o; }
    }
    a = texel(im, x0, y0); b = texel(im, x0 + 1, y0); c = texel(im, x0, y0 + 1); d = texel(im, x0 + 1, y0 + 1);
    o.r = (a.r * (1 - u) + b.r * u) * (1 - v) + (c.r * (1 - u) + d.r * u) * v;
    o.g = (a.g * (1 - u) + b.g * u) * (1 - v) + (c.g * (1 - u) + d.g * u) * v;
    o.b = (a.b * (1 - u) + b.b * u) * (1 - v) + (c.b * (1 - u) + d.b * u) * v;
    o.a = (a.a * (1 - u) + b.a * u) * (1 - v) + (c.a * (1 - u) + d.a * u) * v;
    return o;
}
/* brighter / dimmer. DAY: the icon is dark ink on a light ground, so "brighter" = stronger ink, "dimmer" = paler */
static p4 lit(p4 p, float g)
{
    if (skin_day()) {
        if (g < 1) { g = clampf(g, 0, 1); p.r *= g; p.g *= g; p.b *= g; p.a *= g; }
        else { p.r /= g * g; p.g /= g * g; p.b /= g * g; }
        return p;
    }
    p.r = clampf(p.r * g, 0, 255 * p.a); p.g = clampf(p.g * g, 0, 255 * p.a); p.b = clampf(p.b * g, 0, 255 * p.a); return p;
}
static p4 over(p4 d, float r, float g, float b, float a)       /* straight colour r,g,b with coverage a over d */
{
    d.r = r * a + d.r * (1 - a); d.g = g * a + d.g * (1 - a); d.b = b * a + d.b * (1 - a); d.a = a + d.a * (1 - a);
    return d;
}
static float hash1(float n) { const float s = sinf(n * 12.9898f) * 43758.5453f; return s - floorf(s); }
static float gauss(float e, float sg) { return expf(-e * e / (2 * sg * sg)); }

/* echo strength k frames after a hit: the train (k = 0 dry, 1.. echoes, FEEDBACK^k) restarted every cycle */
static float echoes(float t, float T, float fb, int k)
{
    int n = 1;
    float lvl = 1, cyc, age, e;
    while (n < 6 && lvl * fb >= 0.08f) { lvl *= fb; n++; }
    if (k >= n) return 0;
    cyc = T * (n + 1.5f);
    age = fmodf(t, cyc);
    e = age - k * T;
    return e < 0 ? 0 : powf(fb, (float)k) * expf(-e * 5.0f);
}

/* the response's row: 0 dB at the icon's middle, +-18 dB = +-6.6 (22-px units), kept inside the icon's box */
static float curve_y(float db) { return clampf(11.2f - db * (6.6f / 18.0f), 4.6f, 17.4f); }

static uint32_t g_px[3][S * S];
static image_t g_pic[3] = { { S, S, g_px[0] }, { S, S, g_px[1] }, { S, S, g_px[2] } };
static int raster_into(uint32_t *out, int n, const image_t *rest, const fxa_state_t *st);
/* [fxtiles] the Track Menu's tall FX tiles: the same frames at 57 px */
static uint32_t g_bpx[3][57 * 57];
static image_t g_bpic[3] = { { 57, 57, g_bpx[0] }, { 57, 57, g_bpx[1] }, { 57, 57, g_bpx[2] } };
static fxa_state_t g_bpend[3];
static const image_t *g_bpend_rest[3];
static int g_bpending[3];

/* [fxanim] the driver prepares a frame (UI tick); the walker draws it (inside the page's paint, where the dirty hook
 * reaches the GPU atlas: GpuView sets the renderer's GPU sink only around paint) */
static fxa_state_t g_pend[3];
static const image_t *g_pend_rest[3];
static int g_pending[3];
const image_t *fxanim_prepare(int s, const image_t *rest, const fxa_state_t *st)
{
    if (s < 0 || s > 2) return NULL;
    g_pend[s] = *st; g_pend_rest[s] = rest; g_pending[s] = 1;
    return &g_pic[s];
}
const image_t *fxanim_prepare_big(int s, const image_t *rest57, const fxa_state_t *st)
{
    if (s < 0 || s > 2) return NULL;
    g_bpend[s] = *st; g_bpend_rest[s] = rest57; g_bpending[s] = 1;
    return &g_bpic[s];
}
const image_t *fxanim_flush(const image_t *pic)
{
    int s;
    for (s = 0; s < 3; s++)
        if (pic == &g_bpic[s]) {                                 /* [fxtiles] */
            if (g_bpending[s]) { g_bpending[s] = 0; if (raster_into(g_bpx[s], 57, g_bpend_rest[s], &g_bpend[s]) && g_hook) g_hook(g_hook_ctx, &g_bpic[s]); }
            return pic;
        }
    for (s = 0; s < 3; s++)
        if (pic == &g_pic[s]) { if (g_pending[s]) { g_pending[s] = 0; fxanim_raster(s, g_pend_rest[s], &g_pend[s]); } return pic; }
    return pic;
}

/* [optui] the still picture sampled at the frame's own pixels: the same for every frame of an effect whose pixels do not move, so
 * kept (the last four pictures); set[i] = 0: nothing there */
typedef struct { const uint32_t *px; int n; unsigned gen, used; unsigned char set[57 * 57]; p4 p[57 * 57]; } still_t;
static const still_t *still(const image_t *rest, int n)
{
    static still_t c[4];
    static unsigned clock;
    int i, k = 0, x, y;
    for (i = 0; i < 4; i++) {
        if (c[i].px == rest->px && c[i].n == n && c[i].gen == skin_generation()) { c[i].used = ++clock; return &c[i]; }
        if (c[i].used < c[k].used) k = i;
    }
    c[k].px = rest->px; c[k].n = n; c[k].gen = skin_generation(); c[k].used = ++clock;
    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++) {
            const p4 p = samp(rest, (x + 0.5f) * (float)S / (float)n, (y + 0.5f) * (float)S / (float)n);
            c[k].p[y * n + x] = p; c[k].set[y * n + x] = p.a != 0;
        }
    return &c[k];
}

static int raster_into(uint32_t *out, int n, const image_t *rest, const fxa_state_t *st)   /* [fxtiles] n x n */
{
    int x, y;
    const float t = st->t, *a = st->a;
    const int day = skin_day();
    if (rest == NULL && st->kind == FXA_TAPE) rest = fxicon_picture(fxicon_find("TapeEcho"), n == 57 ? 57 : S, 0);
    float li[3] = { 0, 0, 0 }, ca = 1, sa = 0, rx[2] = { 7.0f, 15.0f }, ry = 8.4f, rr = 3.5f;   /* once per frame */
    const float z = n == 57 ? 1.0f : 1.12f;                      /* the 22 px drawings fill more of their tile */
    fxanim_rasters++;
    if (rest == NULL) return 0;
    if (st->kind == FXA_DELAY || st->kind == FXA_TAPE) {
        const float T = clampf(a[0], 0.12f, 1.2f), fb = clampf(a[1], 0, 0.95f);
        int k;
        if (st->kind == FXA_DELAY) for (k = 0; k < 6; k++) li[k < 2 ? k : 2] += (k ? 0.75f : 0.6f) * echoes(t, T, fb, k);
        else {
            /* the reels in fx_icons_draw.js: the 57 px drawing's (17.6 / 39.4, 20.5, r 10); 22 px: as set above */
            const float ang = t * 6.2832f * (0.35f + 1.6f * (1 - clampf(a[0], 0, 1))) + a[2] * 0.35f * sinf(t * 9.0f);
            for (k = 0; k < 6; k++) li[0] += (k ? 1.0f : 0.6f) * echoes(t, T, fb, k);
            li[0] = 0.6f * clampf(li[0], 0, 1);
            ca = cosf(ang); sa = sinf(ang);
            if (n == 57) {
                const float *f = fxicon_fit(fxicon_find("TapeEcho")), q = (float)S / 57.0f;
                rx[0] = (17.6f * f[0] + f[1]) * q; rx[1] = (39.4f * f[0] + f[1]) * q; ry = (20.5f * f[0] + f[2]) * q; rr = 10.0f * f[0] * q;
            }
        }
    }
    {
        /* [optui] what depends on the column (or row) only, once; and where the still picture is empty the frame is, whatever
         * the light: no exp / sin there. The same pixels as before (tools/fxanim_same.sh) */
        float col[57], row[57], sy1[57];
        for (x = 0; x < n; x++) {
            const float fx = (x + 0.5f) * (float)S / (float)n;
            col[x] = 0; sy1[x] = 0; row[x] = 0;
            if (st->kind == FXA_MOD) {
                const float sg = 1.6f + 3.0f * a[0], amp = 0.55f + 0.3f * a[2];
                const float bx = (sinf(6.2832f * st->ph) * 0.5f + 0.5f) * (S - 1) + 0.5f;
                float g = 0.75f + amp * gauss(fx - bx, sg);
                if (a[1] >= 0) g += 0.75f * amp * gauss(fx - ((sinf(6.2832f * (st->ph + a[1])) * 0.5f + 0.5f) * (S - 1) + 0.5f), sg);
                col[x] = g;
            } else if (st->kind == FXA_AUTOWAH) {
                const float bx = clampf(st->live, 0, 1) * (S - 1) + 0.5f;
                col[x] = 0.72f + (0.5f + 0.4f * a[0]) * gauss(fx - bx, 2.4f - 1.1f * a[0]);
            } else if (st->kind == FXA_RINGMOD) row[x] = 0.12f * sinf(fx * (0.6f + 1.8f * a[0]) - t * 14.0f);      /* (rows: fy) */
            else if (st->kind == FXA_CURVE) {               /* the rows the curve can reach in this column */
                const float x0 = n == 57 ? 3.0f : 2.0f, w = 22.0f - 2 * x0, u0 = (fx - x0) / w * S;
                const int c = (int)floorf(u0 - 0.5f);
                int k;
                col[x] = 1e9f; sy1[x] = -1e9f;
                for (k = c - 1; k <= c + 2; k++) {
                    float yy;
                    if (k < 0 || k >= S) continue;
                    yy = curve_y(st->curve[k]);
                    if (yy < col[x]) col[x] = yy;
                    if (yy > sy1[x]) sy1[x] = yy;
                }
            }
        }
        const float ring_ph = st->kind == FXA_RINGMOD ? sinf(6.2832f * st->ph) : 0;
        const float dist_x = st->kind == FXA_DIST ? (hash1(floorf(t * 12.0f)) - 0.5f) * (0.6f + 1.6f * a[0]) : 0;
        const float dist_y = st->kind == FXA_DIST ? (hash1(floorf(t * 12.0f) + 71.3f) - 0.5f) * (0.6f + 1.6f * a[0]) : 0;
        const int fixed = st->kind == FXA_DELAY || st->kind == FXA_REVERB || st->kind == FXA_MOD || st->kind == FXA_RINGMOD || st->kind == FXA_TREMOLO
                          || st->kind == FXA_AUTOWAH || st->kind == FXA_LOFI || st->kind == FXA_LIMIT;
        const still_t *base = fixed || st->kind == FXA_CURVE ? still(rest, n) : NULL;
        /* CURVE: the cutoff dot, and per frame what its pixels need (was worked out in every pixel) */
        float dot_x = 1e9f, dot_y = 1e9f, dot_r = 0;
        const float line_k = 0.5f + 0.25f * clampf(a[1], 0, 1) + 0.25f * clampf(st->live, 0, 1);
        if (st->kind == FXA_CURVE && a[0] >= 0) {
            const float x0 = n == 57 ? 3.0f : 2.0f, w = 22.0f - 2 * x0, cc = clampf(a[0], 0, 1) * (S - 1);
            const int ci = (int)cc, cn = ci + 1 < S ? ci + 1 : ci;
            dot_x = x0 + (cc + 0.5f) * w / S;
            dot_y = curve_y(st->curve[ci] + (st->curve[cn] - st->curve[ci]) * (cc - ci));
            dot_r = (n == 57 ? 1.5f : 1.9f) + 0.4f * sinf(t * 4.0f);
        }
        for (y = 0; y < n; y++)
            for (x = 0; x < n; x++) {
                float fx, fy;
                p4 p;
                if (fixed) {
                    if (!base->set[y * n + x]) { out[y * n + x] = 0; continue; }
                    p = base->p[y * n + x];
                }
                fx = (x + 0.5f) * (float)S / (float)n; fy = (y + 0.5f) * (float)S / (float)n;
                if (st->kind == FXA_CURVE && !base->set[y * n + x] && !(fy > col[x] - 1.3f && fy < sy1[x] + 1.3f)
                    && !(fabsf(fx - dot_x) < 2.4f && fabsf(fy - dot_y) < 2.4f)) { out[y * n + x] = 0; continue; }     /* no icon, no line, no dot */
                float g = 1;
                switch (st->kind) {
                case FXA_DELAY: {                                    /* the three discs: dry, echo 1, the later echoes */
                    const float e = 11 + (fx - 11) / z, dy = (fy - 11.2f) / z;
                    g = 0.78f + ((e - 8.2f) * (e - 8.2f) + dy * dy < 5.6f * 5.6f ? li[0]
                                 : (e - 12.9f) * (e - 12.9f) + dy * dy < 4.3f * 4.3f ? li[1] : li[2]);
                    p = lit(p, g);
                    break;
                }
                case FXA_TAPE: {                                     /* the reels turn, tape and heads light up per echo */
                    float sx = fx, sy = fy;
                    const float cx = fx < 0.5f * (rx[0] + rx[1]) ? rx[0] : rx[1], dx = fx - cx, dy = fy - ry;
                    if (dx * dx + dy * dy <= rr * rr) {
                        if (n == 57) { sx = cx + ca * dx + sa * dy; sy = ry - sa * dx + ca * dy; }    /* the spokes */
                        else {                                                                        /* 22 px: a glint goes round */
                            const float u = dx * ca + dy * sa;
                            g = 0.7f + 0.55f * u * u / fmaxf(dx * dx + dy * dy, 0.1f);
                        }
                    } else if (fy > ry + rr) g = 0.9f + li[0];
                    p = lit(samp(rest, sx, sy), g);
                    break;
                }
                case FXA_REVERB: {                                   /* outwards through the arches */
                    const float d = fy < 12.0f ? sqrtf((fx - 11) * (fx - 11) + (fy - 12) * (fy - 12)) : fabsf(fx - 11);
                    const float kk = 1.5f - 0.8f * a[0], L = 3.0f + 14.0f * a[1];
                    g = 0.74f + 0.55f * fmaxf(0, sinf(d * kk - t * 5.0f)) * expf(-d / L);
                    p = lit(p, g);
                    break;
                }
                case FXA_MOD: p = lit(p, col[x]); break;
                case FXA_RINGMOD: {                                  /* the two rings take turns at the wobble */
                    g = 0.92f + row[y] + 0.42f * a[1] * ring_ph * clampf((11 - fx) / 4.0f, -1, 1);
                    p = lit(p, g);
                    break;
                }
                case FXA_TREMOLO: p = lit(p, 0.42f + 0.68f * clampf(st->live, 0, 1)); break;
                case FXA_AUTOPAN: {
                    const float pan = clampf(st->live, -1, 1);
                    p = lit(samp(rest, fx - pan * (n == 57 ? 2.2f : 1.4f), fy), 0.85f + 0.4f * pan * (fx - 11) / 11);
                    break;
                }
                case FXA_AUTOWAH: p = lit(p, col[x]); break;
                case FXA_DIST: p = lit(samp(rest, fx + dist_x, fy + dist_y), 1.0f + 0.35f * a[0]); break;
                case FXA_LOFI: {   /* a light hops along the steps: REDUCTION = fewer, wider hops, BIT DEPTH = harder light */
                    if (a[0] + a[1] > 0.02f) {
                        const float nn = floorf(9.5f - 6.0f * a[0]), w = 17.0f / nn, amp = 0.35f + 0.55f * fmaxf(a[0], a[1]);
                        const float at = floorf(fmodf(t * 1.2f, 1.0f) * nn), c = floorf((fx - 2.5f) / w);
                        g = 1.0f - 0.3f * amp + amp * (c == at ? 1.0f : 0.0f);
                    }
                    p = lit(p, g);
                    break;
                }
                case FXA_CURVE: {                                    /* the response across the icon's own box */
                    const float x0 = n == 57 ? 3.0f : 2.0f, w = 22.0f - 2 * x0, u0 = (fx - x0) / w * S;   /* curve columns 0..22 */
                    float d = 9, cov;
                    int k, c = (int)floorf(u0 - 0.5f);
                    p = base->p[y * n + x];
                    const float reach = p.a > 0 && st->live > 0.02f ? 3.0f : 1.3f;    /* further from the curve: no light, no line */
                    if (fy > col[x] - reach && fy < sy1[x] + reach) for (k = c - 1; k <= c + 1; k++) {                               /* the segments near fx */
                        float ax, ay, bx2, by, ex, ey, u;
                        if (k < 0 || k + 1 >= S) continue;
                        ax = x0 + (k + 0.5f) * w / S; ay = curve_y(st->curve[k]);
                        bx2 = ax + w / S; by = curve_y(st->curve[k + 1]);
                        ex = bx2 - ax; ey = by - ay; u = clampf(((fx - ax) * ex + (fy - ay) * ey) / (ex * ex + ey * ey), 0, 1);
                        d = fminf(d, sqrtf((ax + u * ex - fx) * (ax + u * ex - fx) + (ay + u * ey - fy) * (ay + u * ey - fy)));
                    }
                    p = lit(p, 0.55f);
                    cov = clampf((n == 57 ? 1.0f : 1.25f) - d, 0, 1) * (n == 57 ? 1.6f : 1.0f);
                    cov = clampf(cov, 0, 1) * line_k;
                    if (st->live > 0.02f && d < 3.0f) p = lit(p, 1.0f + 0.5f * clampf(st->live, 0, 1) * (1.0f - d / 3.0f));
                    if (cov > 0) p = day ? over(p, 13, 15, 17, cov) : over(p, 232, 236, 240, cov);
                    if (fabsf(fx - dot_x) < 2.4f && fabsf(fy - dot_y) < 2.4f) {
                        const float dd = sqrtf((fx - dot_x) * (fx - dot_x) + (fy - dot_y) * (fy - dot_y));
                        const float c2 = clampf(dot_r - dd, 0, 1);
                        if (c2 > 0) p = day ? over(p, 0, 0, 0, c2) : over(p, 255, 255, 255, c2);
                    }
                    break;
                }
                case FXA_COMP: case FXA_DUCK: {
                    const float base = n == 57 ? 17.75f : 18.5f;                    /* the icons' base line */
                    const float k = st->kind == FXA_COMP ? 0.38f : 0.5f, sq = 1.0f - k * clampf(st->live, 0, 1);
                    p = samp(rest, fx, base - (base - fy) / sq);
                    p = lit(p, st->kind == FXA_COMP ? 1.0f + 0.25f * clampf(st->live, 0, 1) : 1.0f - 0.35f * clampf(st->live, 0, 1));
                    break;
                }
                case FXA_LIMIT: {                                    /* the bar is the limiter: it lights, the peaks over it go */
                    const float gr = clampf(st->live, 0, 1);
                    g = fy < 7.9f ? 0.75f - 0.55f * gr + 0.25f * clampf(a[0], 0, 1) : fy < 10.0f ? 1.0f + 0.65f * gr : 1.0f;
                    p = lit(p, g);
                    break;
                }
                case FXA_TRANSIENT: {
                    const float f = clampf(st->live, -1, 1), sc = 1.0f + 0.1f * fmaxf(f, 0);
                    p = lit(samp(rest, 11 + (fx - 11) / sc, 11 + (fy - 11) / sc), 1.0f + 0.65f * fmaxf(f, 0) - 0.4f * fmaxf(-f, 0));
                    break;
                }
                default: p = samp(rest, fx, fy); break;
                }
                out[y * n + x] = pack(p.r, p.g, p.b, p.a);
            }
    }
    return 1;
}
const image_t *fxanim_raster(int s, const image_t *rest, const fxa_state_t *st)
{
    if (s < 0 || s > 2) return rest;
    if (!raster_into(g_px[s], S, rest, st)) return NULL;
    if (g_hook) g_hook(g_hook_ctx, &g_pic[s]);
    return &g_pic[s];
}

/* ---- LFO tile trace: newest sample at the right, faded towards the left (1.63), a bright head ---- */
void fxanim_lfo_trace(const float *v, uint32_t col, emit_fn emit, void *ectx)
{
    int x, prev = 0;
    draw_op_t o;
    memset(&o, 0, sizeof o);
    o.kind = OP_FILL;
    for (x = 0; x < FXA_LFO_N; x++) {
        const float k = 0.3f + 0.7f * (float)x / FXA_LFO_N;
        const int y = 248 - (int)lroundf(clampf(v[x], -1, 1) * 19.0f);
        o.argb = 0xff000000u | (uint32_t)((col >> 16 & 255) * k) << 16 | (uint32_t)((col >> 8 & 255) * k) << 8 | (uint32_t)((col & 255) * k);
        o.x = 684 + x; o.w = x == FXA_LFO_N - 1 ? 1 : 2;
        if (x && abs(y - prev) > 1) { o.y = y < prev ? y : prev; o.h = abs(y - prev) + 1; }
        else { o.y = y - 1; o.h = 2; }
        emit(ectx, &o);
        prev = y;
    }
    {   /* the head: 4x4, the track colour lifted towards white */
        const int y = 248 - (int)lroundf(clampf(v[FXA_LFO_N - 1], -1, 1) * 19.0f);
        const uint32_t r = col >> 16 & 255, g = col >> 8 & 255, b = col & 255;
        o.argb = 0xff000000u | (r + (255 - r) / 2) << 16 | (g + (255 - g) / 2) << 8 | (b + (255 - b) / 2);
        o.x = 684 + FXA_LFO_N - 3; o.y = y - 2; o.w = 4; o.h = 4;
        emit(ectx, &o);
    }
}
