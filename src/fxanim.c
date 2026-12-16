/* [fxanim] TRACK MENU FX row icons + their animation: see fxanim.h. Each kind's frame (S = 22 px, t = clock s):
 *   DELAY     the stock icon's circles light up one after the other from the left: echo k at k x TIME (real time,
 *             0.12 .. 1.2 s shown), its strength FEEDBACK^k, the spacing grows with TIME
 *   TAPE      our reels (TAPE ECHO has no stock picture): the hubs turn (faster for shorter TIME, FLUTTER wobbles
 *             them), the head lights for each echo (FEEDBACK^k)
 *   REVERB    rings travel outwards (1.63): spacing by ROOM SIZE, how far they carry by DECAY
 *   MOD       CHORUS / FLANGER / PHASER: a light sweeps across at the LFO (RATE), its width by WIDTH; PHASE offset =
 *             a second light; FEEDBACK brightens (1.63 sweep)
 *   RINGMOD   the bell swings at the wobble RATE by DEPTH; a shimmer whose spacing follows FREQUENCY
 *   TREMOLO   brightness = the LFO's gain as the DSP computes it (live phase, SHAPE, DEPTH)
 *   AUTOPAN   the icon moves left / right with the LFO's pan, the side it leans to is brighter
 *   AUTOWAH   a light at the filter's position: FREQUENCY + RANGE x the track's level x SENS; narrower with RESONANCE
 *   DIST      jitter 12 times a second, stronger with DRIVE; more contrast (1.63)
 *   LOFI      held across in wider steps by REDUCTION, coarser steps down by BIT DEPTH, the steps breathing (1.63)
 *   CURVE     FILTER / 2BAND EQ / CHANNEL EQ / PARAMETRIC EQ: the live response (incl. LFO / lock modulation) drawn
 *             over the dimmed icon, brighter with the track's level (the signal going through), a dot pulsing at the
 *             cutoff (FILTER)
 *   COMP      squashed from the top by the live gain reduction
 *   LIMIT     a ceiling line (CEILING) that drops with the live gain reduction, the peaks above it dimmed
 *   DUCK      squashed and darkened by the duck envelope (source hits, ATTACK / RELEASE, DEPTH)
 *   TRANSIENT a flash on each hit (ATTACK: + brighter / - dimmer), a tail as long as SUSTAIN says */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fxanim.h"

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

/* TAPE ECHO art: two reels (rim, hub, three holes turned by `ang`), the tape, the head (lit by `head`) */
static void tape_scene(float x, float y, float ang, float head, float *c, float *al)
{
    static const float cx[2] = { 6.0f, 16.0f };
    int r;
    *al = 0;
    for (r = 0; r < 2; r++) {
        const float dx = x - cx[r], dy = y - 8.5f, d = sqrtf(dx * dx + dy * dy);
        if (d > 4.9f) continue;
        *al = 1;
        if (d > 3.8f || d < 1.0f) { c[0] = 189; c[1] = 190; c[2] = 198; return; }      /* rim / hub: light */
        {
            const float a = atan2f(dy, dx) - ang - r * 0.6f, k = floorf(a / 2.0944f + 0.5f) * 2.0944f + ang + r * 0.6f;
            const float hx = cx[r] + cosf(k) * 2.3f, hy = 8.5f + sinf(k) * 2.3f;
            if ((x - hx) * (x - hx) + (y - hy) * (y - hy) < 0.95f) { c[0] = 40; c[1] = 44; c[2] = 46; return; }   /* hole */
        }
        c[0] = 140; c[1] = 146; c[2] = 148; return;                                      /* reel face: dark */
    }
    if (y >= 17.0f && y <= 20.0f && x >= 8.5f && x <= 13.5f) {                           /* head */
        const float l = 1.0f + 0.55f * head;
        *al = 1; c[0] = clampf(189 * l, 0, 255); c[1] = clampf(190 * l, 0, 255); c[2] = clampf(198 * l, 0, 255); return;
    }
    {   /* tape: left reel bottom -> head -> right reel bottom */
        const float ax[3] = { 3.0f, 11.0f, 19.0f }, ay[3] = { 11.5f, 16.6f, 11.5f };
        int i;
        for (i = 0; i < 2; i++) {
            const float ex = ax[i + 1] - ax[i], ey = ay[i + 1] - ay[i], l2 = ex * ex + ey * ey;
            float u = ((x - ax[i]) * ex + (y - ay[i]) * ey) / l2, px, py;
            u = clampf(u, 0, 1); px = ax[i] + u * ex - x; py = ay[i] + u * ey - y;
            if (px * px + py * py <= 0.36f) { *al = 1; c[0] = 140; c[1] = 146; c[2] = 148; return; }
        }
    }
}
#define TAPE_FIT 0.82f
static void tape_draw_n(uint32_t *px, int n, float ang, float head)   /* [fxtiles] n x n, the scene in 22-px units */
{
    int x, y, i, j;
    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++) {
            float r = 0, g = 0, b = 0, a = 0, c[3], al;
            for (j = 0; j < 3; j++)
                for (i = 0; i < 3; i++) {
                    /* [uipolish] drawn at 82 % about its centre: the reels kept 1 px from the icon edge and touched
                     * the row frame; now 3 px clear like stock's downscaled icons */
                    const float sx = (x + (i + 0.5f) / 3) * (float)S / (float)n, sy = (y + (j + 0.5f) / 3) * (float)S / (float)n;
                    tape_scene(11.0f + (sx - 11.0f) / TAPE_FIT, 11.8f + (sy - 11.8f) / TAPE_FIT, ang, head, c, &al);
                    if (al > 0) { r += c[0]; g += c[1]; b += c[2]; a += 1; }
                }
            px[y * n + x] = pack(r / 9, g / 9, b / 9, a / 9);
        }
}
static void tape_draw(uint32_t *px, float ang, float head) { tape_draw_n(px, S, ang, head); }

/* [fxtiles] the TAPE ECHO reels as a 57 px still (the Track Menu's tall FX tiles): the same scene, sampled 3 x 3 */
/* our code-drawn 57 px icon (fx::IconFn) as a picture, once per function (2 x 2 supersampled, fx/FxIcon.h's greys).
 * Entries are never rewritten: the renderers cache pictures by address. */
static const image_t *big_icon(fxa_iconfn fn)
{
    static struct { fxa_iconfn fn; image_t im; uint32_t px[57 * 57]; } c[24];
    static int n;
    int i, x, y, j, k;
    if (!fn) return NULL;
    for (i = 0; i < n; i++) if (c[i].fn == fn) return &c[i].im;
    if (n >= 24) return NULL;
    i = n++;
    c[i].fn = fn; c[i].im.w = 57; c[i].im.h = 57; c[i].im.px = c[i].px;
    for (y = 0; y < 57; y++)
        for (x = 0; x < 57; x++) {
            int r = 0, g = 0, b = 0, a = 0;
            for (j = 0; j < 2; j++)
                for (k = 0; k < 2; k++) {
                    const int v = fn(x + (k + 0.5f) / 2, y + (j + 0.5f) / 2);
                    if (v == 1) { r += 189; g += 190; b += 198; a++; }
                    else if (v == 2) { r += 140; g += 146; b += 148; a++; }
                }
            c[i].px[y * 57 + x] = a ? (uint32_t)(a * 255 / 4) << 24 | (uint32_t)(r / a) << 16 | (uint32_t)(g / a) << 8 | (uint32_t)(b / a) : 0;
        }
    return &c[i].im;
}

/* [fxtiles] the 57 px still of a slot: the stock / our picture, our code-drawn icon, or the TAPE ECHO reels */
const image_t *fxanim_rest57(const image_t *pic57, fxa_iconfn fn, int kind)
{
    if (kind == FXA_TAPE) return fxanim_tape_big();
    if (pic57) return pic57;
    return big_icon(fn);
}
const image_t *fxanim_tape_big(void)
{
    static image_t im;
    static uint32_t px[57 * 57];
    if (im.px) return &im;
    tape_draw_n(px, 57, 0.0f, 0.0f);
    im.w = 57; im.h = 57; im.px = px;
    return &im;
}

const image_t *fxanim_rest(const image_t *pic, fxa_iconfn fn, int kind)
{
    const void *key = kind == FXA_TAPE ? (const void *)&g_rest : pic ? (const void *)pic : (const void *)fn;
    rest_t *e;
    int i, x, y, k, j;
    if (key == NULL) return NULL;
    for (i = 0; i < g_nrest; i++) if (g_rest[i].key == key) return &g_rest[i].im;
    e = &g_rest[g_nrest < 40 ? g_nrest++ : 39];            /* (40 = every type twice over; the last one is reused) */
    e->key = key; e->kind = kind; e->im.w = S; e->im.h = S; e->im.px = e->px;
    if (kind == FXA_TAPE) { tape_draw(e->px, 0, 0); return &e->im; }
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
                        const int v = fn(sx, sy);                         /* fx/FxIcon.h's greys */
                        if (v == 1) { r += 189; g += 190; b += 198; a += 1; }
                        else if (v == 2) { r += 140; g += 146; b += 148; a += 1; }
                    }
                }
            e->px[y * S + x] = pack(r / 16, g / 16, b / 16, a / 16);
        }
    return &e->im;
}

const image_t *fxanim_stock_pic(int i)
{
    char b[40];
    if (i < 0 || i > 16) i = 0;
    snprintf(b, sizeof b, "p%04d_fxicon%d_1nrm", i < 2 ? 5119 + i : 5121 + i, i + 1);
    return skin_picture(b);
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
    const p4 a = texel(im, x0, y0), b = texel(im, x0 + 1, y0), c = texel(im, x0, y0 + 1), d = texel(im, x0 + 1, y0 + 1);
    p4 o;
    o.r = (a.r * (1 - u) + b.r * u) * (1 - v) + (c.r * (1 - u) + d.r * u) * v;
    o.g = (a.g * (1 - u) + b.g * u) * (1 - v) + (c.g * (1 - u) + d.g * u) * v;
    o.b = (a.b * (1 - u) + b.b * u) * (1 - v) + (c.b * (1 - u) + d.b * u) * v;
    o.a = (a.a * (1 - u) + b.a * u) * (1 - v) + (c.a * (1 - u) + d.a * u) * v;
    return o;
}
static p4 lit(p4 p, float g) { p.r = clampf(p.r * g, 0, 255 * p.a); p.g = clampf(p.g * g, 0, 255 * p.a); p.b = clampf(p.b * g, 0, 255 * p.a); return p; }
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

/* the response's row: 0 dB at the middle, +-18 dB = +-8 px, cuts clipped at the bottom */
static float curve_y(float db) { return clampf(11.0f - db * (8.0f / 18.0f), 2.0f, 20.5f); }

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

static int raster_into(uint32_t *out, int n, const image_t *rest, const fxa_state_t *st)   /* [fxtiles] n x n */
{
    int x, y;
    const float t = st->t, *a = st->a;
    fxanim_rasters++;
    if (st->kind == FXA_TAPE) {
        const float T = clampf(a[0], 0.12f, 1.2f);
        float head = 0;
        int k;
        for (k = 1; k < 6; k++) head += echoes(t, T, clampf(a[1], 0, 0.95f), k);
        head += echoes(t, T, clampf(a[1], 0, 0.95f), 0) * 0.6f;
        tape_draw_n(out, n, t * 6.2832f * (0.35f + 1.6f * (1 - clampf(a[0], 0, 1))) + a[2] * 0.35f * sinf(t * 9.0f), clampf(head, 0, 1));
    } else {
        if (rest == NULL) return 0;
        for (y = 0; y < n; y++)
            for (x = 0; x < n; x++) {
                const float fx = (x + 0.5f) * (float)S / (float)n, fy = (y + 0.5f) * (float)S / (float)n;
                p4 p;
                float g = 1;
                switch (st->kind) {
                case FXA_DELAY: {
                    const float T = clampf(a[0], 0.12f, 1.2f), dx = 2.5f + 4.5f * clampf(a[0], 0, 1);
                    int k;
                    g = 0.78f;
                    for (k = 0; k < 6; k++) g += 0.75f * echoes(t, T, clampf(a[1], 0, 0.95f), k) * gauss(fx - (3.0f + k * dx), 1.7f);
                    p = lit(samp(rest, fx, fy), g);
                    break;
                }
                case FXA_REVERB: {
                    const float d = sqrtf((fx - 11) * (fx - 11) + (fy - 11) * (fy - 11));
                    const float kk = 1.5f - 0.8f * a[0], L = 3.0f + 14.0f * a[1];
                    g = 0.74f + 0.55f * fmaxf(0, sinf(d * kk - t * 5.0f)) * expf(-d / L);
                    p = lit(samp(rest, fx, fy), g);
                    break;
                }
                case FXA_MOD: {
                    const float sg = 1.6f + 3.0f * a[0], amp = 0.55f + 0.3f * a[2];
                    const float bx = (sinf(6.2832f * st->ph) * 0.5f + 0.5f) * (S - 1) + 0.5f;
                    g = 0.75f + amp * gauss(fx - bx, sg);
                    if (a[1] >= 0) g += 0.75f * amp * gauss(fx - ((sinf(6.2832f * (st->ph + a[1])) * 0.5f + 0.5f) * (S - 1) + 0.5f), sg);
                    p = lit(samp(rest, fx, fy), g);
                    break;
                }
                case FXA_RINGMOD: {
                    const float ang = a[1] * 0.38f * sinf(6.2832f * st->ph), c = cosf(ang), sn = sinf(ang);
                    const float ux = fx - 11, uy = fy - 2.5f;                       /* swing about the bell's top */
                    p = samp(rest, 11 + c * ux + sn * uy, 2.5f - sn * ux + c * uy);
                    p = lit(p, 1.0f + 0.12f * sinf(fy * (0.6f + 1.8f * a[0]) - t * 14.0f));
                    break;
                }
                case FXA_TREMOLO: p = lit(samp(rest, fx, fy), 0.42f + 0.68f * clampf(st->live, 0, 1)); break;
                case FXA_AUTOPAN: {
                    const float pan = clampf(st->live, -1, 1);
                    p = lit(samp(rest, fx - pan * 2.2f, fy), 0.85f + 0.4f * pan * (fx - 11) / 11);
                    break;
                }
                case FXA_AUTOWAH: {
                    const float bx = clampf(st->live, 0, 1) * (S - 1) + 0.5f;
                    p = lit(samp(rest, fx, fy), 0.72f + (0.5f + 0.4f * a[0]) * gauss(fx - bx, 2.4f - 1.1f * a[0]));
                    break;
                }
                case FXA_DIST: {
                    const float stp = floorf(t * 12.0f), j = 0.6f + 1.6f * a[0];
                    p = lit(samp(rest, fx + (hash1(stp) - 0.5f) * j, fy + (hash1(stp + 71.3f) - 0.5f) * j), 1.0f + 0.35f * a[0]);
                    break;
                }
                case FXA_LOFI: {   /* REDUCTION = columns held (sample-and-hold), BIT DEPTH = fewer grey levels */
                    const float br = a[0] + a[1] > 0.02f ? 0.7f * (0.5f + 0.5f * sinf(t * 3.0f)) : 0;
                    const float kx = 1.0f + 1.8f * a[0] + br;
                    p = samp(rest, floorf(fx / kx) * kx + 0.5f, fy);
                    if (a[1] > 0.02f && p.a > 0.01f) {
                        const float lev = 2.0f + (1.0f - a[1]) * 10.0f, l = (p.r + p.g + p.b) / (3 * 255 * p.a);
                        p = lit(p, (floorf(l * lev + 0.5f) / lev + 0.08f) / (l > 0.01f ? l : 0.01f));
                    }
                    break;
                }
                case FXA_CURVE: {
                    const float yc = curve_y(st->curve[x]);
                    float d = 9, cov;
                    int n;
                    for (n = x - 1; n <= x; n++) {                                   /* the two segments touching x */
                        float ax, ay, bx2, by, ex, ey, u;
                        if (n < 0 || n + 1 >= S) continue;
                        ax = n + 0.5f; ay = curve_y(st->curve[n]);
                        bx2 = n + 1.5f; by = curve_y(st->curve[n + 1]);
                        ex = bx2 - ax; ey = by - ay; u = clampf(((fx - ax) * ex + (fy - ay) * ey) / (ex * ex + ey * ey), 0, 1);
                        d = fminf(d, sqrtf((ax + u * ex - fx) * (ax + u * ex - fx) + (ay + u * ey - fy) * (ay + u * ey - fy)));
                    }
                    p = lit(samp(rest, fx, fy), 0.55f);
                    cov = clampf(1.25f - d, 0, 1) * (0.5f + 0.25f * clampf(a[1], 0, 1) + 0.25f * clampf(st->live, 0, 1));
                    if (st->live > 0.02f && d < 3.0f) p = lit(p, 1.0f + 0.5f * clampf(st->live, 0, 1) * (1.0f - d / 3.0f));
                    if (cov > 0) p = over(p, 232, 236, 240, cov);
                    if (a[0] >= 0) {
                        const float cx = a[0] * (S - 1) + 0.5f, dd = sqrtf((fx - cx) * (fx - cx) + (fy - yc) * (fy - yc));
                        const float c2 = clampf(1.9f + 0.5f * sinf(t * 4.0f) - dd, 0, 1);
                        if (c2 > 0) p = over(p, 255, 255, 255, c2);
                    }
                    break;
                }
                case FXA_COMP: case FXA_DUCK: {
                    const float k = st->kind == FXA_COMP ? 0.38f : 0.5f, sq = 1.0f - k * clampf(st->live, 0, 1);
                    p = samp(rest, fx, 20.5f - (20.5f - fy) / sq);
                    p = lit(p, st->kind == FXA_COMP ? 1.0f + 0.25f * clampf(st->live, 0, 1) : 1.0f - 0.35f * clampf(st->live, 0, 1));
                    break;
                }
                case FXA_LIMIT: {
                    const float yl = 3.0f + (1.0f - clampf(a[0], 0, 1)) * 8.0f + clampf(st->live, 0, 1) * 6.0f;
                    const float cov = clampf(0.85f - fabsf(fy - yl), 0, 1);
                    p = lit(samp(rest, fx, fy), fy < yl ? 0.5f : 1.0f);
                    if (cov > 0) p = over(p, 232, 236, 240, cov * (0.55f + 0.45f * clampf(st->live, 0, 1)));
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
