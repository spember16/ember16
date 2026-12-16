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
typedef struct { float mn, mx, rms; } wl_col_t;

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
