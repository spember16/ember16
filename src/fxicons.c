/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [fxicons3] see fxicons.h. Included by skin.c (every build that draws links it). */
#include "fxicons.h"
#include "fxicon_data.h"

static const int FXI_SIZE[3] = { 57, 22, 16 };
static struct { image_t im; unsigned gen; } g_fxi[FXI_N][3][2];

int fxicon_find(const char *tree)
{
    int i;
    for (i = 0; tree && i < FXI_N; i++) if (!strcmp(FXI[i].tree, tree)) return i;
    return -1;
}
int fxicon_mfx(int uid)
{
    char k[16];
    snprintf(k, sizeof k, "mfx:%d", uid);
    return fxicon_find(k);
}
int fxicon_tm(int tm)
{
    int i;
    for (i = 0; tm >= 0 && i < FXI_N; i++) if (FXI[i].tm == tm) return i;
    return -1;
}
const float *fxicon_fit(int icon) { return FXI[icon < 0 || icon >= FXI_N ? 0 : icon].fit; }
int fxicon_of(const image_t *im)
{
    const char *p = (const char *)im, *a = (const char *)g_fxi;
    return p >= a && p < a + sizeof g_fxi ? (int)((size_t)(p - a) / sizeof g_fxi[0]) : -1;
}

uint32_t fxicon_tone(int tone, int lit) { return FXI_TONE[skin_day() ? 1 : 0][lit ? 1 : 0][tone < 2 ? 0 : tone > 2 ? 2 : 1]; }
const image_t *fxicon_fresh(const image_t *im)
{
    const int i = fxicon_of(im);
    size_t off;
    if (i < 0) return im;
    off = ((size_t)((const char *)im - (const char *)g_fxi) % sizeof g_fxi[0]) / sizeof g_fxi[0][0][0];
    return fxicon_picture(i, FXI_SIZE[off / 2], (int)(off & 1));
}

const image_t *fxicon_picture(int icon, int size, int lit)
{
    int z = 0, i = 0, k, t;
    uint32_t mix[9], *px;
    const unsigned char *m;
    const uint32_t *c;
    if (icon < 0 || icon >= FXI_N) return NULL;
    while (z < 3 && FXI_SIZE[z] != size) z++;
    if (z == 3) return NULL;
    lit = lit ? 1 : 0;
    {
        image_t *im = &g_fxi[icon][z][lit].im;
        if (im->px && g_fxi[icon][z][lit].gen == skin_generation()) return im;
        if (!im->px) {
            if (!(px = (uint32_t *)malloc((size_t)(size * size) * sizeof *px))) return NULL;
        } else px = im->px;
        c = FXI_TONE[skin_day() ? 1 : 0][lit];
        for (t = 0; t < 9; t++) {                            /* tone 0 front .. 4 middle .. 8 back, edges between */
            const uint32_t a = c[t < 4 ? 0 : 1], b = c[t < 4 ? 1 : 2];
            const unsigned u = (unsigned)(t < 4 ? t : t - 4);
            mix[t] = 0;
            for (k = 0; k < 24; k += 8) mix[t] |= (((a >> k & 255) * (4 - u) + (b >> k & 255) * u + 2) / 4) << k;
        }
        for (m = FXI[icon].map[z]; i < size * size; m += 3)
            for (k = m[0]; k > 0 && i < size * size; k--) px[i++] = m[1] ? (uint32_t)m[1] << 24 | mix[m[2]] : 0u;
        g_fxi[icon][z][lit].gen = skin_generation();
        if (im->px) skin_image_dirty(im);                    /* recoloured in place: the renderers drop their copy */
        im->w = size; im->h = size; im->px = px;
        return im;
    }
}
