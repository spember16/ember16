/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [wavelook] the pyramid and the TWO TONE columns (see wavelook.h for the look). Header-only (static inline) so the
 * C++ pages (juce/app/WaveLook.h) and the Mac tests use it without another object file. Our own code. */
#ifndef WAVEPYR_H
#define WAVEPYR_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "pcmfmt.h"     /* [pcm] samples in their native format: the *_fmt forms; the float forms = PCM_F32 */

/* one column: min / max in -1..1 (mn > mx = no audio there), rms 0..1 (bright band half-height, already faded) */
typedef struct { float mn, mx, rms; uint8_t lo, mi, hi, bands; } wl_col_t;
/* [wavebands] lo / mi / hi: how much bass / middle / treble the column has against its strongest (255), bands = 1 when
 * known (3 BAND, and the bands are built); else the views draw it in the track colour */

/* ---- pyramid: blocks of 64 << k frames, per channel min, max (float) and sum of squares (double) ---- */
#define WPYR_SHIFT 6
#define WPYR_LEVELS 24
typedef struct {
    int nch;
    int64_t n;                               /* frames */
    int nlev;
    int64_t len[WPYR_LEVELS];                /* blocks at level k */
    float *mn[2][WPYR_LEVELS], *mx[2][WPYR_LEVELS];
    double *ss[2][WPYR_LEVELS];
    float *be[3][WPYR_LEVELS];               /* [wavebands] energy of L + R below / between / above the splits (NULL: not built) */
    int bands;
    size_t bytes;
} wpyr_t;
/* build from the sample's channels (ch[1] may equal ch[0]); *cancel != 0 stops it (returns NULL) */
/* min, max, sum of squares of channel c over frames [a, b), exact; p == NULL: a plain scan */

/* the columns of frames [f0, f1) over `cols` columns (1.63's wcolumns). mono: both channels in one lane (out0);
 * else out0 = L, out1 = R. lineh: the minimum half thickness (amplitude units). p == NULL and stride_cap > 0: an
 * approximate scan (at most stride_cap frames a column) while the pyramid is not there yet (or while recording). */

/* ---------------------------------------------------------------- pyramid */
static inline void wpyr_free(wpyr_t *p)
{
    int c, k;
    if (!p) return;
    for (c = 0; c < 2; c++)
        for (k = 0; k < WPYR_LEVELS; k++) { free(p->mn[c][k]); free(p->mx[c][k]); free(p->ss[c][k]); }
    for (c = 0; c < 3; c++) for (k = 0; k < WPYR_LEVELS; k++) free(p->be[c][k]);
    free(p);
}

static inline wpyr_t *wpyr_build_fmt(const void *const *ch, int fmt, int nch, int64_t n, const volatile int *cancel)
{
    wpyr_t *p = (wpyr_t *)calloc(1, sizeof *p);
    int c, k;
    if (!p) return NULL;
    p->nch = nch < 1 ? 1 : nch > 2 ? 2 : nch;
    p->n = n;
    p->bytes = sizeof *p;
    for (k = 0; k < WPYR_LEVELS; k++) {
        const int64_t m = n >> (WPYR_SHIFT + k);
        if (m <= 0) break;
        p->len[k] = m;
        for (c = 0; c < p->nch; c++) {
            p->mn[c][k] = (float *)malloc((size_t)m * sizeof(float));
            p->mx[c][k] = (float *)malloc((size_t)m * sizeof(float));
            p->ss[c][k] = (double *)malloc((size_t)m * sizeof(double));
            if (!p->mn[c][k] || !p->mx[c][k] || !p->ss[c][k]) { wpyr_free(p); return NULL; }
            p->bytes += (size_t)m * (2 * sizeof(float) + sizeof(double));
        }
        p->nlev = k + 1;
    }
    for (c = 0; c < p->nch; c++) {
        const void *s = ch[c];
        int64_t j;
        if (p->nlev < 1) break;
        for (j = 0; j < p->len[0]; j++) {                    /* level 0 from the frames */
            float q[1 << WPYR_SHIFT];
            float lo, hi;
            double sum = 0.0;
            int i;
            pcm_read(s, fmt, j << WPYR_SHIFT, 1 << WPYR_SHIFT, q);   /* [pcm] exact: the same floats */
            lo = q[0]; hi = q[0];
            for (i = 0; i < (1 << WPYR_SHIFT); i++) {
                const float v = q[i];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
                sum += (double)v * v;
            }
            p->mn[c][0][j] = lo; p->mx[c][0][j] = hi; p->ss[c][0][j] = sum;
            if ((j & 4095) == 0 && cancel && *cancel) { wpyr_free(p); return NULL; }
        }
        for (k = 1; k < p->nlev; k++)                         /* each level from the one below, pairwise */
            for (j = 0; j < p->len[k]; j++) {
                const float *a = p->mn[c][k - 1] + 2 * j, *b = p->mx[c][k - 1] + 2 * j;
                p->mn[c][k][j] = a[0] < a[1] ? a[0] : a[1];
                p->mx[c][k][j] = b[0] > b[1] ? b[0] : b[1];
                p->ss[c][k][j] = p->ss[c][k - 1][2 * j] + p->ss[c][k - 1][2 * j + 1];
            }
    }
    return p;
}
/* [wavebands] the three bands of a built pyramid: a 2-pole Butterworth split at 200 Hz (below = bass), what is above it
 * split again at 2.5 kHz (middle / treble), on L + R. 0 = no memory or cancelled (the pyramid stays good without them) */
#define WPYR_LOW_HZ 200.0
#define WPYR_HIGH_HZ 2500.0
static inline int wpyr_add_bands(wpyr_t *p, const void *const *ch, int fmt, double rate, const volatile int *cancel)
{
    const double fs = rate > 8000.0 ? rate : 44100.0;
    const float g1 = (float)tan(3.14159265 * WPYR_LOW_HZ / fs), g2 = (float)tan(3.14159265 * WPYR_HIGH_HZ / fs), K = 1.41421356f;
    const float d1 = 1.0f / (1.0f + g1 * (g1 + K)), d2 = 1.0f / (1.0f + g2 * (g2 + K));
    float s1 = 0.0f, s2 = 0.0f, t1 = 0.0f, t2 = 0.0f;         /* the two state-variable filters */
    int64_t j;
    int c, k;
    p->bands = 1;                                             /* (tried: not again for this sample) */
    for (c = 0; c < 3; c++)
        for (k = 0; k < p->nlev; k++) {
            if (!(p->be[c][k] = (float *)malloc((size_t)p->len[k] * sizeof(float)))) goto no;
            p->bytes += (size_t)p->len[k] * sizeof(float);
        }
    for (j = 0; p->nlev > 0 && j < p->len[0]; j++) {
        float q[1 << WPYR_SHIFT], r[1 << WPYR_SHIFT], el = 0.0f, em = 0.0f, eh = 0.0f;
        int i;
        pcm_read(ch[0], fmt, j << WPYR_SHIFT, 1 << WPYR_SHIFT, q);
        if (p->nch > 1) { pcm_read(ch[1], fmt, j << WPYR_SHIFT, 1 << WPYR_SHIFT, r); for (i = 0; i < (1 << WPYR_SHIFT); i++) q[i] = 0.5f * (q[i] + r[i]); }
        for (i = 0; i < (1 << WPYR_SHIFT); i++) {
            const float x = q[i] + 1.0e-20f;                  /* (no denormals) */
            const float h = (x - (g1 + K) * s1 - s2) * d1, b = g1 * h + s1, lo = g1 * b + s2;
            const float t = (h - (g2 + K) * t1 - t2) * d2, u = g2 * t + t1, mi = g2 * u + t2;
            s1 = g1 * h + b; s2 = g1 * b + lo; t1 = g2 * t + u; t2 = g2 * u + mi;
            el += lo * lo; em += mi * mi; eh += t * t;
        }
        p->be[0][0][j] = el; p->be[1][0][j] = em; p->be[2][0][j] = eh;
        if ((j & 4095) == 0 && cancel && *cancel) goto no;
    }
    for (c = 0; c < 3; c++)
        for (k = 1; k < p->nlev; k++)
            for (j = 0; j < p->len[k]; j++) p->be[c][k][j] = p->be[c][k - 1][2 * j] + p->be[c][k - 1][2 * j + 1];
    return 1;
no:
    for (c = 0; c < 3; c++) for (k = 0; k < WPYR_LEVELS; k++) { free(p->be[c][k]); p->be[c][k] = NULL; }
    return 0;
}
/* the bands of the blocks over frames [a, b) into the column; the ear's balance: treble carries far less energy */
static inline void wpyr_bands(const wpyr_t *p, double a, double b, wl_col_t *o)
{
    static const float W[3] = { 1.0f, 1.7f, 3.4f };
    float v[3], top;
    int64_t ja, jb, x;
    int c, k = 0;
    o->lo = o->mi = o->hi = o->bands = 0;
    if (!p || p->nlev < 1 || !p->be[0][0]) return;
    while (k + 1 < p->nlev && (double)((int64_t)2 << (WPYR_SHIFT + k)) <= b - a) k++;      /* 1 .. 3 blocks a column */
    ja = (int64_t)floor(a) >> (WPYR_SHIFT + k); jb = ((int64_t)ceil(b) + ((int64_t)1 << (WPYR_SHIFT + k)) - 1) >> (WPYR_SHIFT + k);
    if (ja < 0) ja = 0;
    if (ja >= p->len[k]) ja = p->len[k] - 1;
    if (jb > p->len[k]) jb = p->len[k];
    if (jb <= ja) jb = ja + 1;
    for (c = 0; c < 3; c++) { float e = 0.0f; for (x = ja; x < jb; x++) e += p->be[c][k][x]; v[c] = sqrtf(e) * W[c]; }
    top = v[0] > v[1] ? v[0] : v[1]; if (v[2] > top) top = v[2];
    if (top < 1.0e-5f) return;
    o->lo = (uint8_t)(v[0] / top * 255.0f); o->mi = (uint8_t)(v[1] / top * 255.0f); o->hi = (uint8_t)(v[2] / top * 255.0f); o->bands = 1;
}
static inline wpyr_t *wpyr_build(const float *const *ch, int nch, int64_t n, const volatile int *cancel)
{
    const void *v[2];
    v[0] = ch[0]; v[1] = nch > 1 ? ch[1] : ch[0];
    return wpyr_build_fmt(v, PCM_F32, nch, n, cancel);
}

static inline void wpyr_range_fmt(const wpyr_t *p, const void *const *ch, int fmt, int c, int64_t a, int64_t b, float *mn, float *mx, double *ss)
{
    const void *s = ch[c];
    float lo = 2.0f, hi = -2.0f;
    double sum = 0.0;
    const int64_t B = (int64_t)1 << WPYR_SHIFT;
    if (p && c >= p->nch) c = p->nch - 1;
    while (a < b) {
        if (p && p->nlev > 0 && (a & (B - 1)) == 0 && a + B <= b) {
            int k = 0;                                         /* the biggest aligned block that fits */
            while (k + 1 < p->nlev && (a & ((B << (k + 1)) - 1)) == 0 && a + (B << (k + 1)) <= b) k++;
            {
                const int64_t j = a >> (WPYR_SHIFT + k);
                const float x = p->mn[c][k][j], y = p->mx[c][k][j];
                if (x < lo) lo = x;
                if (y > hi) hi = y;
                sum += p->ss[c][k][j];
            }
            a += B << k;
        } else {
            const float v = pcm_at(s, fmt, a);
            if (v < lo) lo = v;
            if (v > hi) hi = v;
            sum += (double)v * v;
            a++;
        }
    }
    *mn = lo; *mx = hi; *ss = sum;
}
static inline void wpyr_range(const wpyr_t *p, const float *const *ch, int c, int64_t a, int64_t b, float *mn, float *mx, double *ss)
{
    const void *v[2];
    v[0] = ch[0]; v[1] = ch[1];
    wpyr_range_fmt(p, v, PCM_F32, c, a, b, mn, mx, ss);
}

/* ---------------------------------------------------------------- columns */
static inline float interp(const void *s, int fmt, int64_t n, double f)
{
    int64_t i;
    float t, x0, x1;
    if (f <= 0) return pcm_at(s, fmt, 0);
    if (f >= (double)(n - 1)) return pcm_at(s, fmt, n - 1);
    i = (int64_t)f; t = (float)(f - (double)i);
    x0 = pcm_at(s, fmt, i); x1 = pcm_at(s, fmt, i + 1);
    return x0 + (x1 - x0) * t;
}

static inline void scan(const void *s, int fmt, int64_t a, int64_t b, int stride_cap, float *mn, float *mx, double *ss, int64_t *cnt)
{
    const int64_t step = stride_cap > 0 && b - a > stride_cap ? (b - a) / stride_cap : 1;
    float lo = 2.0f, hi = -2.0f;
    double sum = 0.0;
    int64_t i, k = 0;
    for (i = a; i < b; i += step, k++) {
        const float v = pcm_at(s, fmt, i);
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        sum += (double)v * v;
    }
    *mn = lo; *mx = hi; *ss = sum; *cnt = k;
}

static inline void wavelook_columns_fmt(const wpyr_t *p, const void *const *ch, int fmt, int nch, int64_t n, double f0, double f1, int cols,
                      int mono, float lineh, int stride_cap, wl_col_t *out0, wl_col_t *out1)
{
    const void *cc[2];
    const double spp = cols > 0 ? (f1 - f0) / cols : 1.0;
    const int lanes = mono ? 1 : 2;
    int x, l;
    cc[0] = ch[0]; cc[1] = nch > 1 ? ch[1] : ch[0];
    for (l = 0; l < lanes; l++) {
        wl_col_t *out = l ? out1 : out0;
        if (!out) continue;
        for (x = 0; x < cols; x++) {
            const double a = f0 + spp * x, b = a + spp;
            float mn, mx, rms;
            wpyr_bands(p, a, b, &out[x]);                      /* [wavebands] */
            if (n <= 0 || a >= (double)n || b <= 0.0) { out[x].mn = 1.0f; out[x].mx = -1.0f; out[x].rms = 0.0f; continue; }
            if (spp >= 4.0) {                                  /* the peak envelope + loudness */
                int64_t ia = (int64_t)floor(a), ib = (int64_t)b + 2;
                if (ia < 0) ia = 0;
                if (ib > n) ib = n;
                if (ib <= ia) { mn = mx = 0.0f; rms = 0.0f; }
                else {
                    double ss = 0.0, s2;
                    int64_t cnt = ib - ia, c2;
                    float m2, x2;
                    const int c0 = mono ? 0 : l;
                    if (p || stride_cap <= 0) wpyr_range_fmt(p, cc, fmt, c0, ia, ib, &mn, &mx, &ss);
                    else scan(cc[c0], fmt, ia, ib, stride_cap, &mn, &mx, &ss, &cnt);
                    if (mono) {
                        if (p || stride_cap <= 0) { wpyr_range_fmt(p, cc, fmt, 1, ia, ib, &m2, &x2, &s2); c2 = ib - ia; }
                        else scan(cc[1], fmt, ia, ib, stride_cap, &m2, &x2, &s2, &c2);
                        if (m2 < mn) mn = m2;
                        if (x2 > mx) mx = x2;
                        ss += s2; cnt += c2;
                    }
                    {
                        const double fade = (spp - 4.0) / 12.0;   /* the loudness band fades in from 4 to 16 frames */
                        rms = (float)sqrt(ss / (double)(cnt > 0 ? cnt : 1)) * (float)(fade > 1.0 ? 1.0 : fade);
                    }
                }
            } else {                                           /* deep zoom: the curve through the column */
                const int c0 = mono ? 0 : l;
                float va = interp(cc[c0], fmt, n, a), vb = interp(cc[c0], fmt, n, b);
                int64_t k;
                if (mono) { va = (va + interp(cc[1], fmt, n, a)) * 0.5f; vb = (vb + interp(cc[1], fmt, n, b)) * 0.5f; }
                mn = va < vb ? va : vb; mx = va > vb ? va : vb;
                for (k = (int64_t)a + 1; k <= (int64_t)b && k < n; k++) {
                    const float v = mono ? (pcm_at(cc[0], fmt, k) + pcm_at(cc[1], fmt, k)) * 0.5f : pcm_at(cc[c0], fmt, k);
                    if (v < mn) mn = v;
                    if (v > mx) mx = v;
                }
                rms = 1.0f;                                    /* a single line: all in the bright tone */
            }
            if ((mx - mn) * 0.5f < lineh) { const float m = (mx + mn) * 0.5f; mn = m - lineh; mx = m + lineh; }
            if (mx > 1.0f) mx = 1.0f;
            if (mn < -1.0f) mn = -1.0f;
            out[x].mn = mn; out[x].mx = mx; out[x].rms = rms > 1.0f ? 1.0f : rms;
        }
    }
}
static inline void wavelook_columns(const wpyr_t *p, const float *const *ch, int nch, int64_t n, double f0, double f1, int cols,
                      int mono, float lineh, int stride_cap, wl_col_t *out0, wl_col_t *out1)
{
    const void *v[2];
    v[0] = ch[0]; v[1] = nch > 1 ? ch[1] : ch[0];
    wavelook_columns_fmt(p, v, PCM_F32, nch, n, f0, f1, cols, mono, lineh, stride_cap, out0, out1);
}

#endif
