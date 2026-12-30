/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [grainpower] Overlays on a waveform (GRAIN grains + cloud, WAVE table frame / position): one frame -> screen column
 * rule for every view, the exact inverse of wavelook_columns' column edges (src/wavepyr.h: column x covers frames
 * [f0 + spp * x, f0 + spp * (x + 1)), spp = (f1 - f0) / w). The STOCK style's columns use the same edges (floored),
 * so a mark sits on the column that draws its frame in both WAVEFORM STYLEs. Plain C, no state (Mac test:
 * tools/wavelook_test.c "grain marks").
 * Views: Track Menu PLAYBACK thumbnail (45,229 92x37, frames START .. START + LENGTH clamped to the file), PLAYBACK
 * full page detail (PBD_X, lanes 110..309, the shown zoom range v0 .. v1) and overview (PBD_X, 330 50, the whole file). */
#ifndef WAVEMARKS_H
#define WAVEMARKS_H
#include <math.h>
#include <stdint.h>

typedef struct {
    int x, y, w, h;               /* screen rectangle of the waveform (w = its column count) */
    double f0, f1;                /* the frames it shows, [f0, f1) (as handed to wavelook_columns) */
} wm_view_t;

typedef struct { int x, y, w, h; uint32_t argb; } wm_mark_t;

#define WM_HEAD_ARGB 0xc840e0ffu  /* the cloud's position / the WAVE exact position: cyan */
#define WM_GRAIN_RGB 0xffb030u    /* a grain: amber, alpha = its window */
#define WM_BAND_ARGB 0x60ffb030u  /* the WAVE table frame being played */

/* the column (0 .. w - 1) showing frame t, -1 when t is outside the view */
static inline int wm_col(const wm_view_t *v, double t)
{
    double spp, c;
    if (!v || v->w <= 0 || !(v->f1 > v->f0)) return -1;
    spp = (v->f1 - v->f0) / v->w;
    c = floor((t - v->f0) / spp);
    if (!(c >= 0.0) || c >= (double)v->w) return -1;
    return (int)c;
}

/* GRAIN: one cyan line at the cloud's head, one amber line per live grain (brightness = its window 0..1), absolute
 * file frames. Returns the marks written (at most max). */
static inline int wm_grains(const wm_view_t *v, float head, const float *pos, const float *alpha, int ng, wm_mark_t *out, int max)
{
    int n = 0, i, c;
    if ((c = wm_col(v, head)) >= 0 && n < max) { out[n].x = v->x + c; out[n].y = v->y; out[n].w = 1; out[n].h = v->h; out[n].argb = WM_HEAD_ARGB; n++; }
    for (i = 0; i < ng && n < max; i++) {
        float a = alpha[i];
        if ((c = wm_col(v, pos[i])) < 0) continue;
        a = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
        out[n].x = v->x + c; out[n].y = v->y; out[n].w = 1; out[n].h = v->h;
        out[n].argb = (uint32_t)(40.0f + 215.0f * a) << 24 | WM_GRAIN_RGB;
        n++;
    }
    return n;
}

/* WAVE: frame f of a table of `frames` frames (frame length fl, `all` = len / fl frames available, picked evenly as
 * Wave.h build does) starts at source frame start + (all * f / frames) * fl */
static inline double wm_wave_src(int64_t start, int64_t fl, int64_t all, int frames, int f)
{
    return (double)(start + (all * (int64_t)f / (frames > 0 ? frames : 1)) * fl);
}
/* WAVE: the amber band over the played frame's source span and a cyan line at the exact position (pos 0..1 across
 * the frames; between two picked frames it moves linearly over the source). */
static inline int wm_wave(const wm_view_t *v, int64_t start, int64_t fl, int64_t all, int frames, float pos, wm_mark_t *out, int max)
{
    int n = 0, f, c0, c1, ch;
    double fp, s0, s1, xs;
    if (frames <= 0 || fl <= 0 || max <= 0) return 0;
    pos = pos < 0.0f ? 0.0f : pos > 1.0f ? 1.0f : pos;
    fp = (double)pos * (frames - 1);
    f = (int)floor(fp + 0.5);
    if (f > frames - 1) f = frames - 1;
    s0 = wm_wave_src(start, fl, all, frames, f); s1 = s0 + (double)fl;
    c0 = wm_col(v, s0); c1 = wm_col(v, s1 - 1.0);
    if (c0 < 0 && s0 < v->f0) c0 = 0;
    if (c1 < 0 && s1 > v->f1) c1 = v->w - 1;
    if (c0 >= 0 && c1 >= c0) { out[n].x = v->x + c0; out[n].y = v->y; out[n].w = c1 - c0 + 1; out[n].h = v->h; out[n].argb = WM_BAND_ARGB; n++; }
    {   /* exact: between the picked frames' centres */
        const int a = (int)floor(fp), b = a + 1 < frames ? a + 1 : a;
        const double ca = wm_wave_src(start, fl, all, frames, a) + fl * 0.5, cb = wm_wave_src(start, fl, all, frames, b) + fl * 0.5;
        xs = ca + (cb - ca) * (fp - a);
    }
    if ((ch = wm_col(v, xs)) >= 0 && n < max) { out[n].x = v->x + ch; out[n].y = v->y; out[n].w = 1; out[n].h = v->h; out[n].argb = WM_HEAD_ARGB; n++; }
    return n;
}
#endif
