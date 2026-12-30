/* SPDX-License-Identifier: GPL-3.0-only */
/* mutable-dreams-clap: the six-window screen's scene engine (see md_scene.h). A C port of mock/art.py and
 * mock/scenes.py: ordered-dither skies, noise ridges, mist, a rippled water mirror, props, and A's 17 creatures.
 * Original procedural art; no image assets. Its own PRNG and a sine table, so it is not pixel-equal to the mock. */
#include "md_scene.h"
#include <math.h>
#include <string.h>

typedef struct {
    const char *name;
    uint32_t sky[4], hills[3], ground;
    int has_water;
    uint32_t water, mist;
    int has_mist;
    uint32_t ink, accent, leaf;
    uint8_t creatures[6];
    struct { int has, x, y, r; uint32_t c, glow; } sun;   /* x, y, r: thousandths of the width / height */
    int stars;
    uint32_t props;
    int wl;                                               /* thousandths of the height */
} sc_family_t;
#include "md_scene_table.inc"

static const char *const kCreatureNames[CR_COUNT] = {"heron", "lotus", "dragonfly", "koi", "firefly", "lantern", "bell",
                                                     "mushroom", "kite", "gull", "owl", "frog", "crystal", "flower",
                                                     "moth", "ribbon", "buoy"};

/* ------------------------------------------------------------------ small maths --- */
#define TAU 6.28318530718f
static float s_sin[1025];
static float s_halo[257];                  /* (1 - sqrt(q)) ^ 1.6 for q = d^2 in 0..1 */
static int s_ready;
static void tables(void)
{
    int i;
    if (s_ready)
        return;
    for (i = 0; i <= 1024; i++)
        s_sin[i] = sinf((float)i * TAU / 1024.0f);
    for (i = 0; i <= 256; i++) {
        float d = sqrtf((float)i / 256.0f);
        s_halo[i] = powf(1.0f - (d > 1.0f ? 1.0f : d), 1.6f);
    }
    s_ready = 1;
}
static inline float fsin(float x)
{
    float f = x * (1024.0f / TAU);
    int i;
    float fr;
    f -= 1024.0f * floorf(f * (1.0f / 1024.0f));
    i = (int)f;
    fr = f - (float)i;
    if (i >= 1024) { i = 0; fr = 0; }
    return s_sin[i] + (s_sin[i + 1] - s_sin[i]) * fr;
}
static inline float fcos(float x) { return fsin(x + TAU * 0.25f); }
static inline int rnd_i(float v) { return (int)floorf(v + 0.5f); }

typedef struct { uint32_t s; } rng_t;
static uint32_t rnd(rng_t *r)
{
    uint32_t x = r->s ? r->s : 0x9e3779b9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    r->s = x;
    return x;
}
static void rseed(rng_t *r, uint32_t seed)
{
    int i;
    r->s = seed * 2654435761u + 0x6d2b79f5u;
    if (!r->s) r->s = 1;
    for (i = 0; i < 4; i++) rnd(r);
}
static float rf(rng_t *r) { return (float)(rnd(r) >> 8) * (1.0f / 16777216.0f); }
static int rint_(rng_t *r, int a, int b) { return b <= a ? a : a + (int)(rnd(r) % (uint32_t)(b - a + 1)); }
static int rrange(rng_t *r, int a, int b) { return b <= a ? a : a + (int)(rnd(r) % (uint32_t)(b - a)); }
static float runi(rng_t *r, float a, float b) { return a + (b - a) * rf(r); }

typedef struct { float p[4], w[4], a[4]; } noise_t;
static void noise_make(noise_t *n, uint32_t seed)
{
    rng_t r;
    float tot = 0, amp = 1.0f, fr = 0.013f;
    int k;
    rseed(&r, seed);
    for (k = 0; k < 4; k++) {
        n->p[k] = runi(&r, 0, 6.3f);
        n->w[k] = fr * runi(&r, 0.8f, 1.25f);
        n->a[k] = amp;
        tot += amp;
        amp *= 0.55f;
        fr *= 2.1f;
    }
    for (k = 0; k < 4; k++)
        n->a[k] /= tot;
}
static inline float noise(const noise_t *n, float x)
{
    return n->a[0] * fsin(x * n->w[0] + n->p[0]) + n->a[1] * fsin(x * n->w[1] + n->p[1]) +
           n->a[2] * fsin(x * n->w[2] + n->p[2]) + n->a[3] * fsin(x * n->w[3] + n->p[3]);
}

/* ------------------------------------------------------------------ colour --- */
#define WHITE 0xffffffu
uint32_t sc_mix(uint32_t a, uint32_t b, float t)
{
    int i;
    uint32_t o = 0;
    if (t <= 0) return a;
    if (t >= 1) return b;
    for (i = 0; i < 24; i += 8) {
        float ca = (float)((a >> i) & 255u), cb = (float)((b >> i) & 255u);
        o |= (uint32_t)rnd_i(ca + (cb - ca) * t) << i;
    }
    return o;
}
static inline uint32_t mix8(uint32_t a, uint32_t b, uint32_t t)   /* t 0..256 */
{
    uint32_t it = 256u - t;
    return ((((a & 0xff00ffu) * it + (b & 0xff00ffu) * t + 0x800080u) >> 8) & 0xff00ffu) |
           ((((a & 0x00ff00u) * it + (b & 0x00ff00u) * t + 0x008000u) >> 8) & 0x00ff00u);
}
static const uint8_t B4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
static inline int dith(int x, int y, float t) { return t * 16.0f > (float)B4[y & 3][x & 3] + 0.5f; }

/* ------------------------------------------------------------------ the canvas --- */
void sc_box_reset(sc_canvas_t *c)
{
    c->bx0 = c->w; c->by0 = c->h; c->bx1 = c->by1 = 0;
}
static inline void grow(sc_canvas_t *c, int x, int y)
{
    if (x < c->bx0) c->bx0 = x;
    if (x >= c->bx1) c->bx1 = x + 1;
    if (y < c->by0) c->by0 = y;
    if (y >= c->by1) c->by1 = y + 1;
}
static inline int in_clip(const sc_canvas_t *c, int x, int y) { return x >= c->cx0 && x < c->cx1 && y >= c->cy0 && y < c->cy1; }
static inline void P(sc_canvas_t *c, int x, int y, uint32_t col)
{
    if (!in_clip(c, x, y)) return;
    c->px[y * c->w + x] = col;
    grow(c, x, y);
}
static inline void Pf(sc_canvas_t *c, float x, float y, uint32_t col) { P(c, (int)x, (int)y, col); }   /* python int() */
static inline void Bl(sc_canvas_t *c, int x, int y, uint32_t col, float t)
{
    uint32_t *d;
    if (!in_clip(c, x, y)) return;
    d = &c->px[y * c->w + x];
    *d = mix8(*d, col, (uint32_t)(t <= 0 ? 0 : t >= 1 ? 256 : (int)(t * 256.0f + 0.5f)));
    grow(c, x, y);
}
static void hline(sc_canvas_t *c, int x0, int x1, int y, uint32_t col)   /* x0..x1 inclusive */
{
    int x;
    if (y < c->cy0 || y >= c->cy1) return;
    if (x0 < c->cx0) x0 = c->cx0;
    if (x1 >= c->cx1) x1 = c->cx1 - 1;
    if (x0 > x1) return;
    for (x = x0; x <= x1; x++) c->px[y * c->w + x] = col;
    grow(c, x0, y);
    grow(c, x1, y);
}
static void rectf(sc_canvas_t *c, float x0, float y0, float x1, float y1, uint32_t col)   /* PIL rectangle: inclusive */
{
    int y, a = rnd_i(y0), b = rnd_i(y1);
    for (y = a; y <= b; y++) hline(c, rnd_i(x0), rnd_i(x1), y, col);
}
static void rect_half(sc_canvas_t *c, int x0, int y0, int x1, int y1, uint32_t col)   /* Canvas.rect: exclusive */
{
    int y;
    for (y = y0; y < y1; y++) hline(c, x0, x1 - 1, y, col);
}
static void ellipse(sc_canvas_t *c, float x0, float y0, float x1, float y1, uint32_t col, int top_only)
{
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f, rx = (x1 - x0) * 0.5f + 0.5f, ry = (y1 - y0) * 0.5f + 0.5f;
    int y, ya = (int)floorf(y0), yb = (int)ceilf(y1);
    if (rx < 0.5f || ry < 0.5f) return;
    if (top_only && yb > (int)floorf(cy)) yb = (int)floorf(cy);
    for (y = ya; y <= yb; y++) {
        float dy = ((float)y - cy) / ry, hw;
        if (dy * dy > 1.0f) continue;
        hw = rx * sqrtf(1.0f - dy * dy);
        hline(c, (int)ceilf(cx - hw - 0.01f), (int)floorf(cx + hw + 0.01f), y, col);
    }
}
static void poly(sc_canvas_t *c, const float *p, int n, uint32_t col)   /* even-odd, pixel centres, edges in */
{
    float ymin = p[1], ymax = p[1];
    int i, y;
    for (i = 1; i < n; i++) {
        if (p[2 * i + 1] < ymin) ymin = p[2 * i + 1];
        if (p[2 * i + 1] > ymax) ymax = p[2 * i + 1];
    }
    for (y = (int)ceilf(ymin - 0.5f); y <= (int)floorf(ymax + 0.5f); y++) {
        float xs[16], fy = (float)y;
        int k = 0, a, b;
        if (fy < ymin) fy = ymin;
        if (fy > ymax) fy = ymax;
        for (i = 0; i < n && k < 16; i++) {
            float ax = p[2 * i], ay = p[2 * i + 1], bx = p[2 * ((i + 1) % n)], by = p[2 * ((i + 1) % n) + 1];
            if ((ay <= fy && by > fy) || (by <= fy && ay > fy) || (ay == by && ay == fy && 0))
                xs[k++] = ax + (fy - ay) * (bx - ax) / (by - ay);
        }
        if (k < 2) {   /* (a vertex row: span the points on it) */
            float lo = 1e9f, hi = -1e9f;
            for (i = 0; i < n; i++)
                if (fabsf(p[2 * i + 1] - fy) < 0.51f) {
                    if (p[2 * i] < lo) lo = p[2 * i];
                    if (p[2 * i] > hi) hi = p[2 * i];
                }
            if (lo <= hi) hline(c, rnd_i(lo), rnd_i(hi), y, col);
            continue;
        }
        for (a = 1; a < k; a++)
            for (b = a; b > 0 && xs[b - 1] > xs[b]; b--) { float t = xs[b]; xs[b] = xs[b - 1]; xs[b - 1] = t; }
        for (a = 0; a + 1 < k; a += 2)
            hline(c, rnd_i(xs[a]), rnd_i(xs[a + 1]), y, col);
    }
}
static void tri(sc_canvas_t *c, float ax, float ay, float bx, float by, float cx, float cy, uint32_t col)
{
    float p[6] = {ax, ay, bx, by, cx, cy};
    poly(c, p, 3, col);
}
static void line(sc_canvas_t *c, float x0, float y0, float x1, float y1, uint32_t col, int width)   /* ImageDraw.line */
{
    float dx = x1 - x0, dy = y1 - y0;
    int n = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy))), k, steep = fabsf(dy) > fabsf(dx);
    if (n < 1) n = 1;
    for (k = 0; k <= n; k++) {
        int x = rnd_i(x0 + dx * (float)k / (float)n), y = rnd_i(y0 + dy * (float)k / (float)n);
        P(c, x, y, col);
        if (width > 1) P(c, x + (steep ? 1 : 0), y + (steep ? 0 : 1), col);
    }
}
static void line_blend(sc_canvas_t *c, float x0, float y0, float x1, float y1, uint32_t col, float t)   /* Canvas.line */
{
    int n = (int)fmaxf(fabsf(x1 - x0), fabsf(y1 - y0)) + 1, k;
    for (k = 0; k <= n; k++) {
        float u = (float)k / (float)n;
        Bl(c, rnd_i(x0 + (x1 - x0) * u), rnd_i(y0 + (y1 - y0) * u), col, t);
    }
}
static float s_glow = 1.0f;                /* > 1 while a creature plays: its glows and ripples stronger */
static void ring(sc_canvas_t *c, float cx, float cy, float rx, float ry, uint32_t col, float t)
{
    int n = (int)(TAU * fmaxf(rx, ry)) + 8, k;
    for (k = 0; k < n; k++) {
        float a = TAU * (float)k / (float)n;
        Bl(c, rnd_i(cx + rx * fcos(a)), rnd_i(cy + ry * fsin(a)), col, t * s_glow);
    }
}
static void halo(sc_canvas_t *c, float cx, float cy, float r, uint32_t col, float t)
{
    int x, y, x0 = (int)(cx - r), x1 = (int)(cx + r), y0 = (int)(cy - r), y1 = (int)(cy + r), i;
    float ir2 = 256.0f / (r * r), k = t * s_glow * 1.8f * 32.0f;
    uint32_t mt = s_glow > 1.0f ? 140u : 115u;
    int16_t thr[257];                         /* dith(x, y, f): f * 32 > 2 * B4 + 1 */
    if (r < 1) return;
    for (i = 0; i <= 256; i++) thr[i] = (int16_t)(s_halo[i] * k);
    if (x0 < c->cx0) x0 = c->cx0;
    if (x1 >= c->cx1) x1 = c->cx1 - 1;
    if (y0 < c->cy0) y0 = c->cy0;
    if (y1 >= c->cy1) y1 = c->cy1 - 1;
    for (y = y0; y <= y1; y++) {
        float dy2 = ((float)y - cy) * ((float)y - cy);
        const uint8_t *b4 = B4[y & 3];
        uint32_t *row = c->px + y * c->w;
        int any = 0;
        for (x = x0; x <= x1; x++) {
            float q = (((float)x - cx) * ((float)x - cx) + dy2) * ir2;
            if (q < 256.0f && thr[(int)q] > 2 * b4[x & 3] + 1) {
                row[x] = mix8(row[x], col, mt);
                if (!any) { grow(c, x, y); any = 1; }
                if (x >= c->bx1) c->bx1 = x + 1;
            }
        }
    }
}

/* ------------------------------------------------------------------ scenery --- */
static void sky(sc_canvas_t *c, const uint32_t *stops, int n, int y0, int y1)
{
    int y, x;
    for (y = y0 < c->cy0 ? c->cy0 : y0; y < y1 && y < c->cy1; y++) {
        float t = (float)(y - y0) / (float)(y1 - y0 - 1 > 1 ? y1 - y0 - 1 : 1), f = fminf(0.9999f, t) * (float)(n - 1), fr;
        int i = (int)f;
        uint32_t a = stops[i], b = stops[i + 1];
        uint32_t *row = c->px + y * c->w;
        fr = f - (float)i;
        for (x = c->cx0; x < c->cx1; x++)
            row[x] = dith(x, y, fr) ? b : a;
    }
}
static void disc(sc_canvas_t *c, float cx, float cy, float r, uint32_t col, uint32_t glow, float gr, float gt)
{
    int x, y;
    for (y = (int)(cy - gr); y <= (int)(cy + gr); y++)
        for (x = (int)(cx - gr); x <= (int)(cx + gr); x++) {
            float d = sqrtf(((float)x - cx) * ((float)x - cx) + ((float)y - cy) * ((float)y - cy));
            if (d > r && d < gr) {
                float f = 1.0f - (d - r) / (gr - r);
                if (dith(x, y, f * f * gt * 1.6f))
                    Bl(c, x, y, glow, 0.35f + 0.3f * f);
            }
        }
    for (y = (int)(cy - r); y <= (int)(cy + r); y++)
        for (x = (int)(cx - r); x <= (int)(cx + r); x++)
            if (((float)x - cx) * ((float)x - cx) + ((float)y - cy) * ((float)y - cy) <= r * r)
                P(c, x, y, col);
}
static void stars(sc_canvas_t *c, uint32_t seed, int n, int y1, const uint32_t *cols)
{
    rng_t r;
    int i;
    rseed(&r, seed);
    for (i = 0; i < n; i++) {
        int x = rrange(&r, 0, c->w), y = rrange(&r, 0, y1 > 1 ? y1 : 1);
        uint32_t col = cols[rnd(&r) % 3u];
        P(c, x, y, col);
        if (rf(&r) < 0.08f) {
            Bl(c, x + 1, y, col, 0.45f); Bl(c, x - 1, y, col, 0.45f);
            Bl(c, x, y + 1, col, 0.45f); Bl(c, x, y - 1, col, 0.45f);
        }
    }
}
static void ridge(sc_canvas_t *c, int base, float amp, uint32_t seed, uint32_t col, uint32_t top_c, float freq, float jag, int x_off)
{
    noise_t f;
    int x, y;
    noise_make(&f, seed);
    for (x = c->cx0; x < c->cx1; x++) {
        float fy = (float)base - amp * (0.5f + 0.5f * noise(&f, (float)(x + x_off) * freq));
        int yy;
        if (jag != 0) {
            float s = fabsf(fsin((float)(x + x_off) * 0.21f * freq + (float)(seed % 1000u)));
            fy -= jag * s * s * s;
        }
        yy = rnd_i(fy);
        for (y = yy < c->cy0 ? c->cy0 : yy; y < c->cy1; y++)
            c->px[y * c->w + x] = col;
        if (yy >= c->cy0 && yy < c->cy1)
            c->px[yy * c->w + x] = top_c;
    }
}
static void mist_band(sc_canvas_t *c, float ymid, float half, uint32_t col, float strength, uint32_t seed)
{
    noise_t f;
    int x, y;
    noise_make(&f, seed + 99u);
    for (y = (int)(ymid - half) < c->cy0 ? c->cy0 : (int)(ymid - half); y < (int)(ymid + half) && y < c->cy1; y++) {
        float d = fabsf((float)y - ymid) / half, base = (1.0f - d * d) * strength;
        for (x = c->cx0; x < c->cx1; x++) {
            float t = base * (0.75f + 0.25f * noise(&f, (float)x * 1.7f + (float)y * 3.0f));
            if (dith(x, y, t)) {
                uint32_t *p = &c->px[y * c->w + x];
                *p = mix8(*p, col, 141u);
            }
        }
    }
}
static void water(sc_canvas_t *c, int y0, uint32_t tint, float amount, uint32_t seed, int shimmer, uint32_t sh_col)
{
    int x, y, y1 = c->h;
    float sd = (float)(seed % 1000u);
    rng_t r;
    for (y = y0 < c->cy0 ? c->cy0 : y0; y < y1 && y < c->cy1; y++) {
        float depth = (float)(y - y0) / (float)(y1 - y0), wa = 0.6f + depth * 1.8f;
        uint32_t t = (uint32_t)((amount + 0.25f * depth) * 256.0f + 0.5f);
        int sy = 2 * y0 - y - 1;
        uint32_t *row = c->px + y * c->w;
        for (x = c->cx0; x < c->cx1; x++) {
            int wob = rnd_i(fsin((float)y * 0.9f + (float)x * 0.05f + sd) * wa), sx = x + wob;
            uint32_t s;
            if (sx < c->cx0) sx = c->cx0;
            if (sx >= c->cx1) sx = c->cx1 - 1;
            s = sy >= 0 ? c->px[sy * c->w + sx] : tint;
            row[x] = mix8(s, tint, t > 256u ? 256u : t);
        }
    }
    if (shimmer) {
        int n = c->w * (y1 - y0) / 60, i, k;
        rseed(&r, seed * 7u + 1u);
        for (i = 0; i < n; i++) {
            int xx = rrange(&r, 0, c->w), yy = rrange(&r, y0 + 1, y1), ln = rint_(&r, 2, 6);
            for (k = 0; k < ln; k++) Bl(c, xx + k, yy, sh_col, 0.5f);
        }
    }
}
static void reeds(sc_canvas_t *c, int x0, int x1, int base, uint32_t seed, uint32_t col, uint32_t tip, float dens, int hmax)
{
    rng_t r;
    int x, k;
    rseed(&r, seed);
    for (x = x0; x < x1; x++)
        if (rf(&r) < dens) {
            int hh = rint_(&r, hmax < 4 ? (hmax < 2 ? 2 : hmax) : 4, hmax < 2 ? 2 : hmax);
            float lean = runi(&r, -0.25f, 0.25f);
            for (k = 0; k < hh; k++) P(c, (int)((float)x + lean * (float)k), base - k, col);
            if (rf(&r) < 0.3f) {
                P(c, (int)((float)x + lean * (float)hh), base - hh, tip);
                P(c, (int)((float)x + lean * (float)hh), base - hh - 1, tip);
            }
        }
}
static void pine(sc_canvas_t *c, int x, int base, int h, uint32_t col, uint32_t light)
{
    int k, dx;
    for (k = 0; k < h; k++) {
        int w = (int)((float)(h - k) * 0.33f) + (k % 3 == 0 ? 1 : 0);
        hline(c, x - w, x + w, base - k, col);
        if (w > 0) P(c, x - w, base - k, light);
    }
    (void)dx;
    P(c, x, base - h, col);
}
static void round_tree(sc_canvas_t *c, int x, int base, int r, uint32_t col, uint32_t dark, uint32_t light, uint32_t seed)
{
    rng_t rr;
    int k, n = r * r * 3;
    rseed(&rr, seed);
    for (k = 0; k < (int)((float)r * 0.9f); k++) P(c, x, base - k, dark);
    for (k = 0; k < n; k++) {
        float a = runi(&rr, 0, 6.3f), d = powf(runi(&rr, 0, (float)r), 0.8f) * powf((float)r, 0.2f);
        int px = x + (int)(d * fcos(a) * 1.2f), py = base - (int)((float)r * 1.4f) + (int)(d * fsin(a));
        uint32_t cc;
        if ((float)py < (float)base - (float)r * 1.4f - d * 0.3f && rf(&rr) < 0.5f) cc = light;
        else cc = rf(&rr) < 0.3f ? dark : col;
        P(c, px, py, cc);
    }
}
static void willow(sc_canvas_t *c, int x, int base, int h, uint32_t col, uint32_t dark, uint32_t seed)
{
    rng_t rr;
    int k, i, top = base - h;
    rseed(&rr, seed);
    for (k = 0; k < h; k++) P(c, x + (k / 5) % 2, base - k, dark);
    for (i = 0; i < 26; i++) {
        int sx = x + rint_(&rr, -10, 10), ln = rint_(&rr, 6, h - 2);
        for (k = 0; k < ln; k++)
            P(c, sx + (int)(fsin((float)k * 0.3f + (float)i) * 0.8f), top + 2 + k + (sx > x ? sx - x : x - sx) / 3, k % 4 ? col : dark);
    }
}
static void monolith(sc_canvas_t *c, int x, int base, int w, int h, uint32_t col, uint32_t edge)
{
    int k;
    for (k = 0; k < h; k++) {
        int ww = w - (k > h - 3 ? 1 : 0);
        hline(c, x, x + ww - 1, base - k, col);
        P(c, x, base - k, edge);
    }
}
static void lantern_string(sc_canvas_t *c, int x0, int x1, int y, float sag, uint32_t col)
{
    int x;
    for (x = x0; x <= x1; x++) {
        float u = (float)(x - x0) / (float)(x1 - x0 > 1 ? x1 - x0 : 1);
        P(c, x, rnd_i((float)y + sag * 4.0f * u * (1.0f - u)), col);
    }
}
static void sprite(sc_canvas_t *c, int x, int y, const char *const *rows, int n, uint32_t k, uint32_t cc, uint32_t d)
{
    int j, i;
    for (j = 0; j < n; j++)
        for (i = 0; rows[j][i]; i++) {
            char ch = rows[j][i];
            if (ch == 'k') P(c, x + i, y + j, k);
            else if (ch == 'c') P(c, x + i, y + j, cc);
            else if (ch == 'd') P(c, x + i, y + j, d);
        }
}

/* ------------------------------------------------------------------ families and variation --- */
int sc_family_by_name(const char *name)
{
    int i;
    for (i = 0; i < SC_FAMILIES; i++) {
        const char *a = kFamilies[i].name, *b = name;
        while (*a && *b && (*a == *b || (*b >= 'a' && *b <= 'z' && *b - 32 == *a))) { a++; b++; }
        if (!*a && !*b) return i;
    }
    return -1;
}
const char *sc_family_name(int fam) { return fam >= 0 && fam < SC_FAMILIES ? kFamilies[fam].name : ""; }
const char *sc_creature_name(int kind) { return kind >= 0 && kind < CR_COUNT ? kCreatureNames[kind] : ""; }

static const uint32_t kExtraProps[8] = {0, PR_PINES, PR_STONES, PR_ROUND_TREES, 0, PR_MONOLITHS, PR_REEDS, PR_BLOSSOM};
static uint32_t lum(uint32_t c) { return (((c >> 16) & 255u) * 30u + ((c >> 8) & 255u) * 59u + (c & 255u) * 11u) / 100u; }
static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}
/* The tonal curve, matched to a reference wide screen (measured: scene mean luma ~50-115 / 255 by day, ~40 at dusk, 5-55
 * at night; colour 0.4-0.65). On luma y 0..1 around the scene's own mean luma m (from its palette): the target mean
 * mt = TONE_M0 + TONE_M1 * m ^ TONE_MG, and f = mt * (y / m) ^ g, so the tones spread apart as they come down (g grows
 * with m: the light pastel scenes need the most). It never brightens, it is floored at TONE_FLOOR * y, and from TONE_K
 * up it eases back to y, so the sun, the moon and the stars keep their brightness. One gain on R, G and B, then more
 * colour (the hue stays): light scenes the most. */
#define TONE_M0 0.06f
#define TONE_M1 0.36f
#define TONE_MG 1.3f
#define TONE_G0 1.30f                          /* g on dark scenes .. */
#define TONE_G1 2.80f                          /* .. on light ones */
#define TONE_FLOOR 0.30f
#define TONE_K 0.90f
#define TONE_SAT0 0.15f                        /* more colour: dark scenes .. */
#define TONE_SAT1 0.75f                        /* .. light ones */
static float smooth01(float a, float b, float v) { float t = (v - a) / (b - a); t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3 - 2 * t); }
static void tone_make(sc_scene_t *s)
{
    int i;
    float sky_y = 0, land_y = 0, sky_f = (float)s->wl_y / (float)SC_AH, m, mt, g;
    for (i = 0; i < 4; i++) sky_y += (float)lum(s->sky[i]) / (4.0f * 255.0f);
    for (i = 0; i < 3; i++) land_y += (float)lum(s->hills[i]) / (4.0f * 255.0f);
    land_y += (float)lum(s->has_water ? s->water : s->ground) / (4.0f * 255.0f);
    m = sky_f * sky_y + (1.0f - sky_f) * land_y;
    if (m < 0.05f) m = 0.05f;
    mt = TONE_M0 + TONE_M1 * powf(m, TONE_MG);
    if (mt > m) mt = m;
    g = TONE_G0 + (TONE_G1 - TONE_G0) * smooth01(0.2f, 0.7f, m);
    s->tone_sat = (int)(256.0f * (1.0f + TONE_SAT0 + (TONE_SAT1 - TONE_SAT0) * smooth01(0.3f, 0.7f, m)) + 0.5f);
    s->tone[0] = 256;
    for (i = 1; i < 256; i++) {
        float y = (float)i / 255.0f, f = mt * powf(y / m, g);
        if (f < TONE_FLOOR * y) f = TONE_FLOOR * y;
        if (f > y) f = y;
        f += (y - f) * smooth01(TONE_K, 1.0f, y);
        s->tone[i] = (uint16_t)(f / y * 256.0f + 0.5f);
    }
}
static inline uint32_t tone_px(const sc_scene_t *s, uint32_t c)
{
    int r = (int)(c >> 16 & 255u), g = (int)(c >> 8 & 255u), b = (int)(c & 255u), y = (r * 77 + g * 150 + b * 29) >> 8;
    int k = s->tone[y], q = s->tone_sat, yk = (y * k + 128) >> 8;
    r = yk + ((((r - y) * k) >> 8) * q >> 8);
    g = yk + ((((g - y) * k) >> 8) * q >> 8);
    b = yk + ((((b - y) * k) >> 8) * q >> 8);
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint32_t)(r << 16 | g << 8 | b);
}
uint32_t sc_tone(const sc_scene_t *s, uint32_t c) { return tone_px(s, c); }
void sc_scene_make(sc_scene_t *s, int fam, int biome, int pos, uint32_t seed)
{
    const sc_family_t *F;
    uint32_t h;
    int i, dark;
    float sky_t = 0, hill_t = 0, low_t = 0;
    uint32_t sky_top = 0, sky_low = 0, land = 0;
    tables();
    if (fam < 0 || fam >= SC_FAMILIES) fam = 0;
    F = &kFamilies[fam];
    memset(s, 0, sizeof *s);
    h = hash32((uint32_t)biome * 2654435761u ^ seed ^ 0x51ed27u);
    s->fam = fam;
    s->seed = (h & 0xfffffu) + 1u;
    /* neighbours on the wheel never share a time of day; weather walks another way round, season by the hash */
    s->tod = (pos + fam) % 5;
    s->weather = (pos * 2 + fam + (int)((h >> 8) % 3u)) % 5;
    if (s->weather == (s->tod == SC_TOD_NIGHT ? SC_WX_CLEAR : -1)) s->weather = SC_WX_SPARKLE;
    s->season = (int)((h >> 12) & 3u);
    memcpy(s->sky, F->sky, sizeof s->sky);
    memcpy(s->hills, F->hills, sizeof s->hills);
    s->ground = F->ground; s->water = F->water; s->mist = F->mist; s->ink = F->ink; s->accent = F->accent; s->leaf = F->leaf;
    s->has_water = F->has_water; s->has_mist = F->has_mist;
    memcpy(s->creatures, F->creatures, sizeof s->creatures);
    s->stars = F->stars;
    s->props = F->props;
    s->has_sun = F->sun.has;
    s->sun_c = F->sun.c; s->sun_glow = F->sun.glow;
    {
        int wl = F->wl + ((int)((h >> 16) % 5u) - 2) * 25;   /* the horizon a little up or down */
        if (wl < 600) wl = 600;
        if (wl > 880) wl = 880;
        s->wl_y = SC_AH * wl / 1000;
    }
    s->ridge_amp = 60 + (int)((h >> 20) % 90u);
    s->props |= kExtraProps[(h >> 24) % 8u] & (s->has_water ? ~0u : ~(uint32_t)PR_REEDS);
    if (s->has_sun) {
        s->sun_x = SC_AW * (150 + (int)((h >> 4) % 700u)) / 1000;
        s->sun_y = SC_AH * F->sun.y / 1000;
        s->sun_r = SC_AH * F->sun.r / 1000;
    }
    /* time of day: the family's palette pulled toward dawn, dusk or night (its identity stays) */
    dark = lum(F->sky[0]) < 32;
    switch (s->tod) {
    case SC_TOD_DAY: sky_top = 0x7fb0dcu; sky_low = 0xeef3e6u; sky_t = dark ? 0.42f : 0.5f; land = 0xb8cfb0u; hill_t = 0.22f; low_t = 0.12f;
        if (s->has_sun) { s->sun_y = SC_AH / 6; s->sun_c = 0xfffbe8u; s->sun_glow = 0xfff0c0u; }
        break;
    case SC_TOD_DAWN: sky_top = 0xf6d8e6u; sky_low = 0xffd8a8u; sky_t = dark ? 0.45f : 0.52f; land = 0xe8b8a8u; hill_t = 0.12f; low_t = 0.06f;
        if (s->has_sun) { s->sun_y = s->wl_y - SC_AH / 8; s->sun_c = sc_mix(s->sun_c, 0xfff0d8u, 0.5f); s->sun_glow = sc_mix(s->sun_glow, 0xffc8a8u, 0.5f); }
        break;
    case SC_TOD_DUSK: sky_top = 0x3a2650u; sky_low = 0xff8a50u; sky_t = 0.55f; land = 0x3a2234u; hill_t = 0.3f; low_t = 0.15f;
        if (s->has_sun) { s->sun_y = s->wl_y - SC_AH / 14; s->sun_c = 0xffc890u; s->sun_glow = 0xff7a5au; }
        else { s->has_sun = 1; s->sun_x = SC_AW * (200 + (int)((h >> 3) % 600u)) / 1000; s->sun_y = s->wl_y - SC_AH / 12; s->sun_r = SC_AH / 12; s->sun_c = 0xffc890u; s->sun_glow = 0xff7a5au; }
        break;
    case SC_TOD_NIGHT: sky_top = 0x050a22u; sky_low = 0x1a2650u; sky_t = dark ? 0.35f : 0.66f; land = 0x080c1cu; hill_t = dark ? 0.2f : 0.5f; low_t = dark ? 0.1f : 0.38f;
        s->stars += 70;
        s->has_sun = 1; s->sun_x = SC_AW * (120 + (int)((h >> 5) % 760u)) / 1000; s->sun_y = SC_AH * (14 + (int)((h >> 9) % 14u)) / 100;
        s->sun_r = SC_AH * 6 / 100; s->sun_c = 0xf4f0dcu; s->sun_glow = 0x9fb0d8u;
        break;
    default: break;
    }
    if (sky_t > 0) {
        for (i = 0; i < 4; i++)
            s->sky[i] = sc_mix(s->sky[i], sc_mix(sky_top, sky_low, (float)i / 3.0f), sky_t);
        for (i = 0; i < 3; i++)
            s->hills[i] = sc_mix(s->hills[i], land, hill_t + 0.05f * (float)i);
        s->ground = sc_mix(s->ground, land, low_t);
        s->water = sc_mix(s->water, sky_low, low_t);
        s->mist = sc_mix(s->mist, s->sky[3], 0.3f);
    }
    /* season: the leaves */
    switch (s->season) {
    case SC_SEASON_SPRING: s->leaf = sc_mix(s->leaf, 0x8fd47au, 0.35f); break;
    case SC_SEASON_AUTUMN: s->leaf = sc_mix(s->leaf, 0xd9822bu, 0.5f); break;
    case SC_SEASON_WINTER: s->leaf = sc_mix(s->leaf, 0xe6ecefu, 0.45f); if (!s->has_water) s->ground = sc_mix(s->ground, 0xdfe6eau, 0.25f); break;
    default: break;
    }
    tone_make(s);
}

void sc_paint(sc_canvas_t *c, const sc_scene_t *s, int x0, int x1)
{
    const int w = c->w, h = c->h, wl = s->wl_y;
    const uint32_t ink = s->ink, top = s->sky[3];
    uint32_t seed = s->seed;
    rng_t r;
    int i, k;
    tables();
    c->cx0 = x0 < 0 ? 0 : x0;
    c->cx1 = x1 > w ? w : x1;
    c->cy0 = 0;
    c->cy1 = h;
    sky(c, s->sky, 4, 0, wl);
    if (s->stars) {
        uint32_t cols[3] = {WHITE, sc_mix(top, WHITE, 0.6f), s->accent};
        stars(c, seed, s->stars * w * h / 50000, (int)((float)wl * 0.75f), cols);
    }
    if (s->has_sun)
        disc(c, (float)s->sun_x, (float)s->sun_y, fmaxf(2.0f, (float)s->sun_r * 0.55f), s->sun_c, s->sun_glow, (float)s->sun_r * 2.6f, 0.6f);
    for (i = 0; i < 3; i++) {
        float base = (float)wl - (float)(2 - i) * (float)h * 0.035f, amp = (float)h * (0.24f - (float)i * 0.06f) * (float)s->ridge_amp / 100.0f;
        float jag = (i == 0 && (s->fam == 1 || s->fam == 2 || s->fam == 20)) ? (float)h * 0.06f : 0;
        ridge(c, (int)base, amp, seed * 10u + (uint32_t)i, s->hills[i], sc_mix(s->hills[i], top, 0.35f), 1.0f + (float)i * 0.6f, jag, i * 97);
        if (i == 0 && s->has_mist)
            mist_band(c, base - amp * 0.3f, (float)h * 0.07f, s->mist, 0.55f, seed);
    }
    rseed(&r, seed * 31u);
    if (s->props & PR_PINES)
        for (k = 0; k < w / 9; k++) {
            int x = rrange(&r, 0, w);
            pine(c, x, wl - 1, rint_(&r, (int)((float)h * 0.10f), (int)((float)h * 0.22f)), sc_mix(s->hills[2], ink, 0.4f), sc_mix(s->hills[2], top, 0.2f));
        }
    if (s->props & PR_ROUND_TREES)
        for (k = 0; k < w / 40; k++) {
            int x = rrange(&r, 0, w);
            round_tree(c, x, wl - 1, rint_(&r, 5, 9), s->leaf, sc_mix(s->leaf, ink, 0.5f), sc_mix(s->leaf, WHITE, 0.35f), seed + (uint32_t)k);
        }
    if (s->props & PR_COPPER_TREES) {
        uint32_t a = s->season == SC_SEASON_WINTER ? 0xd8b8a0u : 0xc8662fu;
        for (k = 0; k < w / 30; k++) {
            int x = rrange(&r, 0, w);
            round_tree(c, x, wl - 1, rint_(&r, 6, 11), a, 0x6e2f18u, 0xf0a35au, seed + (uint32_t)k);
        }
    }
    if (s->props & PR_BLOSSOM)
        for (k = 0; k < w / 45; k++) {
            int x = rrange(&r, 0, w);
            round_tree(c, x, wl - 1, rint_(&r, 6, 10), s->season == SC_SEASON_AUTUMN ? 0xe8a070u : 0xf4b3c2u, 0x6a4a44u, 0xfff0f2u, seed + (uint32_t)k);
        }
    if (s->props & PR_WILLOW) {
        int n = w / 140 > 1 ? w / 140 : 1;
        for (k = 0; k < n; k++)
            willow(c, (int)((float)w * (0.12f + 0.7f * (float)k / (float)n)) + (int)(seed % 23u) - 11, wl + 1, (int)((float)h * 0.42f),
                   sc_mix(s->leaf, top, 0.15f), ink, seed + (uint32_t)k);
    }
    if (s->props & PR_MONOLITHS)
        for (k = 0; k < w / 70; k++) {
            int x = rrange(&r, 0, w);
            monolith(c, x, wl, rint_(&r, 4, 7), rint_(&r, (int)((float)h * 0.15f), (int)((float)h * 0.30f)), sc_mix(s->hills[2], ink, 0.5f),
                     sc_mix(s->accent, s->hills[2], 0.6f));
        }
    if (s->props & PR_PYLONS) {
        int n = w / 90 + 1, y;
        for (k = 0; k < n; k++) {
            int x = (int)(((float)k + 0.5f) * (float)w / (float)n) + (int)(seed % 17u) - 8, yt = (int)((float)h * 0.30f);
            for (y = yt; y < wl; y++) P(c, x, y, ink);
            rect_half(c, x - 4, yt, x + 5, yt + 1, ink);
            P(c, x, yt - 1, s->accent);
        }
    }
    if (s->props & PR_LIGHTHOUSE) {
        int x = (int)((float)w * 0.12f), lh = (int)((float)h * 0.30f), dx;
        for (k = 0; k < lh; k++) {
            int ww = 3 - k / 12;
            for (dx = -ww; dx <= ww; dx++) P(c, x + dx, wl - k, (k / 6) % 2 ? 0xe9e2d0u : 0xb84a3au);
        }
        halo(c, (float)x, (float)(wl - lh - 2), 10, 0xffe2a0u, 0.8f);
        rect_half(c, x - 2, wl - lh - 3, x + 3, wl - lh, 0xfff2c8u);
    }
    if (s->props & PR_POTS) {
        static const char *const pot[6] = {"..kk..", ".cccc.", "cccccc", "cdcccc", ".cccc.", "..cc.."};
        static const uint32_t pc[3] = {0xa85a3au, 0xc98a5au, 0x7a4a32u};
        for (k = 0; k < w / 60; k++) {
            int x = rrange(&r, 0, w);
            uint32_t col = pc[rnd(&r) % 3u];
            sprite(c, x, wl - 6, pot, 6, ink, col, sc_mix(col, WHITE, 0.4f));
        }
    }
    if (s->props & PR_WIRES) {
        lantern_string(c, 0, w - 1, (int)((float)h * 0.18f), (float)h * 0.08f, sc_mix(ink, s->sky[1], 0.3f));
        lantern_string(c, 0, w - 1, (int)((float)h * 0.24f), (float)h * 0.06f, sc_mix(ink, s->sky[1], 0.4f));
    }
    if (s->props & PR_LANTERN_LINE)
        lantern_string(c, (int)((float)w * 0.05f), (int)((float)w * 0.95f), (int)((float)h * 0.16f), (float)h * 0.10f, sc_mix(ink, s->sky[1], 0.15f));
    /* water or ground */
    if (s->has_water) {
        water(c, wl, s->water, 0.42f, seed, 1, sc_mix(top, WHITE, 0.4f));
    } else {
        uint32_t g[3] = {s->hills[2], s->ground, sc_mix(s->ground, ink, 0.4f)};
        sky(c, g, 3, wl, h);
        for (k = 0; k < w * h / 400; k++) {
            int x = rrange(&r, 0, w), y = rrange(&r, wl + 1, h);
            P(c, x, y, rf(&r) < 0.5f ? sc_mix(s->ground, s->leaf, 0.5f) : sc_mix(s->ground, WHITE, 0.12f));
        }
    }
    if ((s->props & PR_REEDS) && s->has_water) {
        reeds(c, 0, (int)((float)w * 0.18f), wl + 3, seed, sc_mix(s->leaf, ink, 0.4f), s->accent, 0.35f, (int)((float)h * 0.12f));
        reeds(c, (int)((float)w * 0.86f), w, wl + 3, seed + 1u, sc_mix(s->leaf, ink, 0.4f), s->accent, 0.35f, (int)((float)h * 0.12f));
    }
    if (s->props & (PR_FERN | PR_CANOPY))
        for (k = 0; k < w / 12; k++) {
            int x = rrange(&r, 0, w), n = rint_(&r, 3, 7), j;
            for (j = 0; j < n; j++) {
                P(c, x + (j % 2), h - 1 - j, sc_mix(s->leaf, ink, 0.25f));
                P(c, x + 1 + j / 2, h - 2 - j, s->leaf);
            }
        }
    if (s->props & PR_CANOPY) {
        uint32_t dk = sc_mix(s->leaf, ink, 0.6f), md = sc_mix(s->leaf, ink, 0.3f);
        int x, y;
        for (k = 0; k < w / 7; k++) {
            int xx = rrange(&r, 0, w), ln = rint_(&r, (int)((float)h * 0.05f), (int)((float)h * 0.28f));
            for (y = 0; y < ln; y++) {
                int wx = (int)(fsin((float)y * 0.2f + (float)k) * 1.2f);
                P(c, xx + wx, y, dk);
                if (y % 4 == 2) P(c, xx + 1 + wx, y, md);
            }
        }
        for (x = c->cx0; x < c->cx1; x++) {
            int hh = (int)((float)h * 0.05f + (float)h * 0.04f * (0.5f + 0.5f * fsin((float)x * 0.11f) * fsin((float)x * 0.037f)));
            for (y = 0; y < hh; y++) P(c, x, y, dk);
        }
    }
    if (s->props & PR_DUNES) {
        int x;
        uint32_t dc = sc_mix(s->ground, WHITE, 0.25f);
        for (k = 0; k < 3; k++) {
            int y0 = wl + 4 + k * (h - wl) / 3;
            for (x = c->cx0; x < c->cx1; x++)
                if ((x + k * 5) % 9 < 4)
                    Bl(c, x, y0 + (int)(2.0f * fsin((float)x * 0.05f + (float)k)), dc, 0.5f);
        }
    }
    if (s->props & PR_STONES)
        for (k = 0; k < w / 50; k++) {
            int x = rrange(&r, 0, w), y = rrange(&r, wl + 3, h - 3);
            rect_half(c, x, y, x + 5, y + 2, sc_mix(s->hills[2], ink, 0.3f));
            rect_half(c, x + 1, y - 1, x + 4, y, sc_mix(s->hills[0], WHITE, 0.2f));
        }
    /* the Biome's weather */
    switch (s->weather) {
    case SC_WX_MIST:
        mist_band(c, (float)wl - 2.0f, (float)h * 0.075f, sc_mix(s->has_mist ? s->mist : top, WHITE, 0.35f), 0.75f, seed + 5u);
        break;
    case SC_WX_RAIN: {
        uint32_t rc = sc_mix(top, WHITE, 0.55f);
        int j;
        for (k = 0; k < w * h / 170; k++) {
            int x = rrange(&r, 0, w), y = rrange(&r, 0, h - 4), ln = rint_(&r, 3, 5);
            for (j = 0; j < ln; j++) Bl(c, x + j / 2, y + j, rc, 0.3f);
        }
        break;
    }
    case SC_WX_SNOW: {
        uint32_t sc = sc_mix(WHITE, top, 0.1f);
        for (k = 0; k < w * h / 75; k++) {
            int x = rrange(&r, 0, w), y = rrange(&r, 0, h);
            Bl(c, x, y, sc, 0.75f);
        }
        break;
    }
    case SC_WX_SPARKLE: {
        uint32_t a = sc_mix(s->accent, WHITE, 0.4f);
        for (k = 0; k < w * h / 260; k++) {
            int x = rrange(&r, 0, w), y = rrange(&r, h / 10, h - 6);
            Bl(c, x, y, a, 0.8f);
            if (rf(&r) < 0.25f) { Bl(c, x + 1, y, a, 0.35f); Bl(c, x - 1, y, a, 0.35f); Bl(c, x, y - 1, a, 0.35f); Bl(c, x, y + 1, a, 0.35f); }
        }
        break;
    }
    default: break;
    }
    /* the foreground grass at both edges */
    {
        uint32_t fg = sc_mix(ink, s->hills[2], 0.25f), tip = sc_mix(fg, s->accent, 0.3f);
        int side, j, ew = (int)((float)w * 0.07f), lm = (int)((float)h * 0.16f);
        for (side = 0; side < 2; side++)
            for (k = 0; k < (int)((float)h * 0.5f); k++) {
                int bx = side == 0 ? (k * 3) % ew : w - 1 - (k * 3) % ew, ln = (int)((float)h * 0.12f) + (k * 7) % lm;
                float lean = (side == 0 ? 0.25f : -0.25f) * ((float)(k % 3) - 0.5f);
                for (j = 0; j < ln; j++) P(c, (int)((float)bx + lean * (float)j), h - 1 - j, j < ln - 2 ? fg : tip);
            }
    }
    {                                          /* the tonal curve over what was painted */
        int x, y;
        for (y = c->cy0; y < c->cy1; y++) {
            uint32_t *row = c->px + y * w;
            for (x = c->cx0; x < c->cx1; x++) row[x] = tone_px(s, row[x]);
        }
    }
}

/* ------------------------------------------------------------------ creatures --- */
/* the roles of the firmware's 24 sound models (MD_KICK ..): 0 percussion, 1 bass, 2 pad / air, 3 bell / pluck, 4 lead */
static const uint8_t kRole[24] = {0, 0, 0, 4, 4, 3, 3, 2, 1, 3, 2, 2, 3, 2, 2, 3, 4, 0, 4, 2, 3, 2, 3, 2};
static const uint8_t kPool[5][8] = {
    {CR_BELL, CR_FROG, CR_MUSHROOM, CR_CRYSTAL, CR_FIREFLY, 255},
    {CR_KOI, CR_BUOY, CR_OWL, CR_HERON, CR_FROG, 255},
    {CR_RIBBON, CR_MOTH, CR_KITE, CR_GULL, CR_DRAGONFLY, CR_LOTUS, 255},
    {CR_LOTUS, CR_FLOWER, CR_LANTERN, CR_CRYSTAL, CR_BELL, CR_MUSHROOM, 255},
    {CR_HERON, CR_DRAGONFLY, CR_FIREFLY, CR_LANTERN, CR_OWL, CR_GULL, CR_KITE, 255},
};
static int wet(int k) { return k == CR_KOI || k == CR_BUOY || k == CR_LOTUS; }
static int in_pool(const uint8_t *p, int k)
{
    int i;
    for (i = 0; p[i] != 255; i++)
        if (p[i] == k) return 1;
    return 0;
}
int sc_creature_kind(const sc_scene_t *s, int track, int model, uint32_t used)
{
    const uint8_t *pool;
    int own = s->creatures[track], d, n, pass;
    if (model < 0 || model >= 24)
        return own;
    pool = kPool[kRole[model]];
    if (in_pool(pool, own))
        return own;
    for (n = 0; pool[n] != 255; n++) {}
    for (pass = 0; pass < 2; pass++) {
        for (d = 1; d < 6; d++) {             /* the family's own creature of that role, the nearest track first */
            int a = track - d, b = track + d;
            if (a >= 0 && in_pool(pool, s->creatures[a]) && (pass || !(used >> s->creatures[a] & 1u))) return s->creatures[a];
            if (b < 6 && in_pool(pool, s->creatures[b]) && (pass || !(used >> s->creatures[b] & 1u))) return s->creatures[b];
        }
        for (d = 0; d < n; d++) {             /* else one of the role's, by the Biome (no fish on dry land), a new one first */
            int k = pool[(s->seed + (uint32_t)track * 3u + (uint32_t)d) % (uint32_t)n];
            if ((!wet(k) || s->has_water) && (pass || !(used >> k & 1u))) return k;
        }
    }
    return own;
}
void sc_creature_place(const sc_scene_t *s, int track, int kind, int x, int *y)
{
    static const struct { uint8_t kind; uint8_t pct; } air[] = {{CR_DRAGONFLY, 45}, {CR_KITE, 28}, {CR_GULL, 30}, {CR_MOTH, 50},
        {CR_FIREFLY, 55}, {CR_LANTERN, 22}, {CR_BELL, 25}, {CR_RIBBON, 38}, {CR_OWL, 58}};
    rng_t r;
    unsigned i;
    (void)x;
    rseed(&r, s->seed * 7u + 3u + (uint32_t)track * 101u);
    for (i = 0; i < sizeof air / sizeof air[0]; i++)
        if (air[i].kind == kind) {
            *y = SC_AH * air[i].pct / 100 + rint_(&r, -3, 3);
            return;
        }
    if ((kind == CR_KOI || kind == CR_LOTUS || kind == CR_BUOY || kind == CR_FROG) && s->has_water) {
        *y = (int)((float)s->wl_y + (float)(SC_AH - s->wl_y) * 0.45f) + rint_(&r, -2, 3);
        return;
    }
    *y = kind == CR_HERON ? s->wl_y + 2 : s->wl_y - 1;
}

void sc_creature(sc_canvas_t *c, const sc_scene_t *S, int kind, int xi, int yi, uint32_t tc, float on, float s, int seed)
{
    const float x = (float)xi, y = (float)yi;
    const uint32_t ink = S->ink, accent = S->accent, leaf = S->leaf;
    const int lit = on > 0.0f;
    tables();
    s_glow = lit ? 1.3f : 1.0f;
    switch (kind) {
    case CR_HERON: {
        uint32_t body = sc_mix(tc, WHITE, 0.35f), sh = sc_mix(tc, ink, 0.45f);
        float nx = x + s * 0.25f + (lit ? s * 0.1f : 0);
        line(c, x - 1, y - s * 0.35f, x - 1, y, ink, 1);
        line(c, x + 2, y - s * 0.35f, x + 2, y, ink, 1);
        ellipse(c, x - s * 0.35f, y - s * 0.75f, x + s * 0.45f, y - s * 0.3f, body, 0);
        tri(c, x - s * 0.35f, y - s * 0.55f, x - s * 0.7f, y - s * 0.38f, x - s * 0.2f, y - s * 0.4f, sh);
        line(c, x + s * 0.2f, y - s * 0.65f, nx, y - s * 1.05f, body, 2);
        ellipse(c, nx - 2, y - s * 1.15f, nx + 2, y - s * 1.0f, body, 0);
        line(c, nx + 2, y - s * 1.08f, nx + s * 0.35f, y - s * 1.02f, accent, 1);
        Pf(c, nx, y - s * 1.1f, ink);
        ring(c, x, y + 1, s * 0.5f + s * 0.4f * on, 1.5f + on, sc_mix(tc, WHITE, 0.3f), 0.35f + 0.35f * on);
        if (lit) ring(c, x, y + 1, s * 1.1f + 4 * on, 2.5f + on, tc, 0.35f);
        break;
    }
    case CR_LOTUS: {
        uint32_t petal = sc_mix(tc, WHITE, 0.25f), deep = sc_mix(tc, ink, 0.15f);
        static const float ab[3][2] = {{-0.55f, -0.15f}, {0.15f, 0.55f}, {-0.3f, 0.3f}};
        int k;
        ellipse(c, x - s * 0.75f, y - s * 0.12f, x + s * 0.75f, y + s * 0.2f, leaf, 0);
        ellipse(c, x - s * 0.7f, y - s * 0.05f, x + s * 0.7f, y + s * 0.2f, sc_mix(leaf, ink, 0.25f), 0);
        if (lit) halo(c, x, y - s * 0.3f, s * 1.1f, tc, 0.6f * on);
        for (k = 0; k < 3; k++)
            tri(c, x + ab[k][0] * s, y, x + ab[k][1] * s, y, x + (ab[k][0] + ab[k][1]) * 0.5f * s, y - s * (k == 2 ? 0.55f : 0.4f), k == 2 ? petal : deep);
        Pf(c, x, y - s * 0.25f, WHITE);
        ring(c, x, y + 2, s * 0.9f + s * 0.4f * on, 2 + on, tc, 0.25f + 0.3f * on);
        break;
    }
    case CR_DRAGONFLY: {
        uint32_t wing = sc_mix(tc, WHITE, 0.55f);
        float sp = s * (lit ? 0.55f : 0.45f);
        int dy, k;
        for (dy = -1; dy <= 1; dy += 2) {
            ellipse(c, x - sp, y + (float)dy * 2 - 1, x - 1, y + (float)dy * 2 + 1, wing, 0);
            ellipse(c, x + 1, y + (float)dy * 2 - 1, x + sp, y + (float)dy * 2 + 1, wing, 0);
        }
        line(c, x, y - 2, x, y + s * 0.6f, tc, 1);
        Pf(c, x, y - 3, ink);
        if (lit) {
            halo(c, x, y, s * 0.8f, tc, 0.5f);
            for (k = 1; k < 7; k++) Bl(c, (int)(x - s * 0.5f - (float)k * 3), (int)(y + (float)(int)(fsin((float)k) * 2)), tc, 0.6f - (float)k * 0.07f);
        }
        break;
    }
    case CR_KOI: {
        uint32_t body = sc_mix(tc, WHITE, 0.1f);
        float rr = s * 0.5f + s * 0.6f * on;
        ring(c, x, y, rr, rr * 0.35f, sc_mix(tc, WHITE, 0.4f), 0.3f + 0.3f * on);
        if (lit) ring(c, x, y, rr * 1.7f, rr * 0.55f, tc, 0.25f);
        ellipse(c, x - s * 0.45f, y - s * 0.16f, x + s * 0.45f, y + s * 0.16f, body, 0);
        tri(c, x - s * 0.4f, y, x - s * 0.75f, y - s * 0.22f, x - s * 0.7f, y + s * 0.2f, sc_mix(tc, ink, 0.2f));
        ellipse(c, x - s * 0.1f, y - s * 0.12f, x + s * 0.15f, y + s * 0.05f, WHITE, 0);
        Pf(c, x + s * 0.32f, y - 1, ink);
        break;
    }
    case CR_FIREFLY: {
        rng_t r;
        int i, si = (int)s;
        rseed(&r, (uint32_t)seed * 977u + 5u);
        for (i = 0; i < 9; i++) {
            int fx = xi + rint_(&r, -si, si), fy = yi + rint_(&r, -(int)(s * 0.7f), (int)(s * 0.7f));
            if (on > 0.3f || i % 2 == 0) {
                halo(c, (float)fx, (float)fy, 3 + 3 * on, tc, 0.75f);
                P(c, fx, fy, sc_mix(tc, WHITE, 0.6f));
                P(c, fx + 1, fy, sc_mix(tc, WHITE, 0.3f));
            } else {
                P(c, fx, fy, sc_mix(tc, ink, 0.4f));
            }
        }
        break;
    }
    case CR_LANTERN: {
        float w = s * 0.32f, hh = s * 0.45f, k;
        uint32_t litc = lit ? sc_mix(tc, 0xfff7e0u, 0.45f) : sc_mix(tc, ink, 0.4f);
        line(c, x, y - s * 0.9f, x, y - hh, ink, 1);
        if (lit) halo(c, x, y, s * 1.3f, tc, 0.7f * on);
        ellipse(c, x - w, y - hh, x + w, y + hh, litc, 0);
        for (k = -0.5f; k <= 0.51f; k += 0.5f)
            line(c, x + k * w, y - hh + 1, x + k * w, y + hh - 1, sc_mix(litc, tc, 0.6f), 1);
        rectf(c, x - w * 0.6f, y - hh - 1, x + w * 0.6f, y - hh, ink);
        rectf(c, x - w * 0.6f, y + hh, x + w * 0.6f, y + hh + 1, ink);
        line(c, x, y + hh + 2, x, y + hh + 4, accent, 1);
        break;
    }
    case CR_BELL: {
        float sw = lit ? 1.0f : 0.0f, bx;
        float p[12];
        line(c, x, y - s * 0.9f, x + sw, y - s * 0.45f, ink, 1);
        bx = x + sw;
        if (lit) { ring(c, bx, y, s * 0.7f, s * 0.56f, tc, 0.35f); ring(c, bx, y, s * 1.1f, s * 0.88f, tc, 0.35f); }
        p[0] = bx - s * 0.15f; p[1] = y - s * 0.45f; p[2] = bx + s * 0.15f; p[3] = y - s * 0.45f; p[4] = bx + s * 0.25f; p[5] = y;
        p[6] = bx + s * 0.4f; p[7] = y + s * 0.2f; p[8] = bx - s * 0.4f; p[9] = y + s * 0.2f; p[10] = bx - s * 0.25f; p[11] = y;
        poly(c, p, 6, tc);
        line(c, bx - s * 0.4f, y + s * 0.2f, bx + s * 0.4f, y + s * 0.2f, sc_mix(tc, ink, 0.45f), 1);
        line(c, bx - s * 0.1f, y - s * 0.35f, bx - s * 0.18f, y + s * 0.05f, WHITE, 1);
        Pf(c, bx, y + s * 0.3f, ink);
        break;
    }
    case CR_MUSHROOM: {
        uint32_t cap = lit ? tc : sc_mix(tc, ink, 0.35f);
        static const float ks[3] = {-0.25f, 0.1f, 0.3f};
        int k;
        if (lit) halo(c, x, y - s * 0.6f, s * 1.2f, tc, 0.7f * on);
        rectf(c, x - s * 0.1f, y - s * 0.55f, x + s * 0.1f, y, sc_mix(0xefe4ccu, ink, 0.25f));
        ellipse(c, x - s * 0.5f, y - s * 1.0f, x + s * 0.5f, y - s * 0.2f, cap, 1);
        for (k = 0; k < 3; k++) Pf(c, x + ks[k] * s, y - s * 0.7f + fabsf(ks[k]) * 4, WHITE);
        if (lit)
            for (k = 0; k < 4; k++) Pf(c, x - s * 0.5f + (float)k * s * 0.35f, y - s * 1.1f - (float)((k % 2) * 3), sc_mix(tc, WHITE, 0.5f));
        break;
    }
    case CR_KITE: {
        int tail = (int)(s * (lit ? 1.3f : 0.9f)), k;
        line_blend(c, x, y + s * 0.5f, x - s * 2.2f, (float)S->wl_y, sc_tone(S, sc_mix(ink, S->sky[0], 0.6f)), 0.35f);
        for (k = 0; k < tail; k++) {
            int tx = xi + (int)(fsin((float)k * 0.5f + on * 3) * 2), ty = (int)(y + s * 0.5f + (float)k);
            P(c, tx, ty, sc_mix(tc, sc_tone(S, S->sky[0]), (float)k / (float)tail));
            if (k % 5 == 3) P(c, tx + 1, ty, tc);
        }
        {
            float p[8] = {x, y - s * 0.5f, x + s * 0.35f, y, x, y + s * 0.5f, x - s * 0.35f, y};
            poly(c, p, 4, tc);
        }
        tri(c, x, y - s * 0.5f, x + s * 0.35f, y, x, y, sc_mix(tc, WHITE, 0.4f));
        if (lit) halo(c, x, y, s * 0.9f, tc, 0.4f);
        break;
    }
    case CR_GULL: {
        uint32_t col = sc_mix(tc, WHITE, 0.3f);
        float wy = on > 0.4f ? -s * 0.35f : -s * 0.1f;
        line(c, x - s * 0.5f, y + wy, x - s * 0.15f, y - s * 0.05f, col, 2);
        line(c, x - s * 0.15f, y - s * 0.05f, x, y, col, 2);
        line(c, x + s * 0.5f, y + wy, x + s * 0.15f, y - s * 0.05f, col, 2);
        line(c, x + s * 0.15f, y - s * 0.05f, x, y, col, 2);
        if (lit) halo(c, x, y, s * 0.7f, tc, 0.35f);
        break;
    }
    case CR_OWL: {
        uint32_t body = sc_mix(tc, ink, 0.5f), eye = lit ? 0xfff2b8u : sc_mix(tc, ink, 0.1f);
        int k;
        line(c, x - s * 0.6f, y + 1, x + s * 0.6f, y + 1, ink, 2);
        if (lit) halo(c, x, y - s * 0.4f, s * 0.9f, tc, 0.5f);
        ellipse(c, x - s * 0.3f, y - s * 0.75f, x + s * 0.3f, y, body, 0);
        tri(c, x - s * 0.3f, y - s * 0.6f, x - s * 0.25f, y - s * 0.85f, x - s * 0.1f, y - s * 0.65f, body);
        tri(c, x + s * 0.3f, y - s * 0.6f, x + s * 0.25f, y - s * 0.85f, x + s * 0.1f, y - s * 0.65f, body);
        for (k = -1; k <= 1; k += 2) {
            float ex = (float)k * 0.13f * s;
            ellipse(c, x + ex - 1.5f, y - s * 0.6f, x + ex + 1.5f, y - s * 0.6f + 3, eye, 0);
        }
        ellipse(c, x - s * 0.15f, y - s * 0.35f, x + s * 0.15f, y - s * 0.05f, sc_mix(tc, WHITE, 0.2f), 0);
        break;
    }
    case CR_FROG: {
        int k;
        ellipse(c, x - s * 0.7f, y - s * 0.05f, x + s * 0.7f, y + s * 0.22f, leaf, 0);
        if (lit) ring(c, x, y + 2, s * 0.9f + s * 0.4f * on, 2 + on, tc, 0.4f);
        ellipse(c, x - s * 0.32f, y - s * 0.4f, x + s * 0.32f, y + s * 0.05f, tc, 0);
        for (k = -1; k <= 1; k += 2) {
            float ex = (float)k * 0.2f * s;
            ellipse(c, x + ex - 2, y - s * 0.5f, x + ex + 2, y - s * 0.32f, tc, 0);
            Pf(c, x + ex, y - s * 0.42f, ink);
        }
        if (lit) ellipse(c, x - s * 0.18f, y - s * 0.2f, x + s * 0.18f, y + s * 0.08f, sc_mix(tc, WHITE, 0.6f), 0);
        break;
    }
    case CR_CRYSTAL: {
        static const float sh[3][3] = {{-0.3f, 0.6f, 0.18f}, {0.25f, 0.7f, 0.2f}, {0, 1.0f, 0.24f}};
        uint32_t dk = sc_mix(tc, ink, 0.4f);
        int k;
        if (lit) halo(c, x, y - s * 0.4f, s * 1.2f, tc, 0.6f);
        for (k = 0; k < 3; k++) {
            float cx = x + sh[k][0] * s, hh = sh[k][1], ww = sh[k][2];
            float p[10] = {cx - ww * s, y, cx - ww * s, y - hh * s * 0.7f, cx, y - hh * s, cx + ww * s, y - hh * s * 0.7f, cx + ww * s, y};
            float q[8] = {cx, y, cx, y - hh * s, cx + ww * s, y - hh * s * 0.7f, cx + ww * s, y};
            poly(c, p, 5, tc);
            poly(c, q, 4, dk);
            Pf(c, cx - 1, y - hh * s * 0.8f, WHITE);
        }
        break;
    }
    case CR_FLOWER: {
        float r = s * (lit ? 0.28f : 0.2f), fy = y - s * 0.85f;
        int a;
        line(c, x, y, x + 1, y - s * 0.8f, leaf, 1);
        ellipse(c, x + 1, y - s * 0.45f, x + s * 0.3f, y - s * 0.35f, leaf, 0);
        if (lit) halo(c, x, fy, s * 0.8f, tc, 0.5f);
        for (a = 0; a < 6; a++) {
            float px = x + r * fcos((float)a * TAU / 6.0f), py = fy + r * fsin((float)a * TAU / 6.0f);
            ellipse(c, px - 2, py - 2, px + 2, py + 2, tc, 0);
        }
        ellipse(c, x - 1.5f, fy - 1.5f, x + 1.5f, fy + 1.5f, accent, 0);
        if (lit) { Pf(c, x + s * 0.5f, y - s * 1.2f, accent); Pf(c, x + s * 0.5f + 1, y - s * 1.2f, ink); }
        break;
    }
    case CR_MOTH: {
        uint32_t w = sc_mix(tc, WHITE, 0.25f), lo = sc_mix(tc, ink, 0.25f);
        float sp = s * (lit ? 0.5f : 0.3f);
        if (lit) halo(c, x, y, s * 0.8f, tc, 0.45f);
        ellipse(c, x - sp, y - s * 0.3f, x, y + s * 0.1f, w, 0);
        ellipse(c, x, y - s * 0.3f, x + sp, y + s * 0.1f, w, 0);
        ellipse(c, x - sp * 0.7f, y, x, y + s * 0.3f, lo, 0);
        ellipse(c, x, y, x + sp * 0.7f, y + s * 0.3f, lo, 0);
        line(c, x, y - s * 0.3f, x, y + s * 0.25f, ink, 1);
        break;
    }
    case CR_RIBBON: {
        float amp = s * (0.2f + 0.2f * on);
        int n = (int)(s * 2.4f), k;
        uint32_t lo = sc_mix(tc, ink, 0.4f);
        if (lit) halo(c, x, y, s * 0.9f, tc, 0.3f);
        for (k = 0; k < n; k++) {
            int xx = xi - n / 2 + k, yy = yi + (int)(fsin((float)k * 0.3f + x) * amp);
            Bl(c, xx, yy, tc, 0.9f); Bl(c, xx, yy + 1, tc, 0.7f); Bl(c, xx, yy + 2, lo, 0.6f);
        }
        break;
    }
    case CR_BUOY: {
        float yy = y - (lit ? 1.0f : 0.0f);
        ring(c, x, y + 1, s * 0.5f + s * 0.5f * on, 1.5f + on, sc_mix(tc, WHITE, 0.4f), 0.45f);
        if (lit) halo(c, x, yy - s * 0.75f, s * 0.8f, 0xfff4c8u, 0.7f);
        ellipse(c, x - s * 0.35f, yy - s * 0.35f, x + s * 0.35f, yy + s * 0.35f, tc, 1);
        rectf(c, x - s * 0.35f, yy - 1, x + s * 0.35f, yy, ink);
        line(c, x, yy - s * 0.35f, x, yy - s * 0.65f, ink, 1);
        ellipse(c, x - 1.5f, yy - s * 0.8f, x + 1.5f, yy - s * 0.6f, lit ? 0xfff4c8u : ink, 0);
        break;
    }
    default: break;
    }
    s_glow = 1.0f;
}
