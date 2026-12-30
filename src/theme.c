/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [theme] see theme.h. Our own code. */
#include "theme.h"
#include <math.h>
#include <string.h>

/* stock's steel blue (skin c100 49/73/90, the UTILITY title bar / selected header icon): its luma-free direction */
static const float SB[3] = { -0.6322f, 0.1792f, 0.7539f };
#define ACC0 10.0f
#define ACC_MAX 24.0f

static const theme_params_t P[THEME_COUNT] = {
    /* DARK (was STOCK): the identity, our set as drawn (never used for a pass; kept so theme_map_with is total) */
    { { 1.0f, 1.0f, 1.0f }, 1.0f, 1.0f, 0.0f, { -0.6322f, 0.1792f, 0.7539f }, 0.0f, 1.0f, 1.0f, 1.0f },
    /* EMBER: warm greys, steel blue -> ember (E8622C) */
    { { 1.045f, 1.0f, 0.93f }, 1.0f, 1.0f, 0.0f, { 0.726f, -0.249f, -0.641f }, 2.9f, 3.9f, 0.3f, 1.0f },
    /* NIGHT: everything low and warm, no bright white; steel blue -> dark amber; colours at 62 % */
    { { 0.70f, 0.58f, 0.52f }, 1.0f, 1.0f, 0.0f, { 0.51f, -0.096f, -0.855f }, 0.8f, 2.2f, 0.3f, 0.62f },
    /* CONTRAST: darks to black, lights to white, steel blue -> yellow (FFD23C) */
    { { 1.0f, 1.0f, 1.0f }, 0.25f, 1.45f, -41.3f, { 0.31f, 0.02f, -0.95f }, 4.6f, 5.0f, 0.3f, 1.0f },
    /* OCEAN: teal and cool greys */
    { { 0.93f, 1.0f, 1.045f }, 1.0f, 1.0f, 0.0f, { -0.8229f, 0.3334f, 0.4602f }, 2.6f, 3.2f, 0.3f, 1.0f },
    /* FOREST: moss greys, steel blue -> leaf green */
    { { 0.96f, 1.015f, 0.94f }, 1.0f, 1.0f, 0.0f, { -0.7158f, 0.4677f, -0.5185f }, 2.4f, 3.4f, 0.3f, 1.0f },
    /* ROSE: soft warm greys, steel blue -> pink */
    { { 1.03f, 0.975f, 1.0f }, 1.0f, 1.0f, 0.0f, { 0.8731f, -0.4719f, 0.1228f }, 2.9f, 3.6f, 0.3f, 1.0f },
    /* VIOLET: cool greys, steel blue -> violet */
    { { 0.995f, 0.97f, 1.06f }, 1.0f, 1.0f, 0.0f, { 0.1369f, -0.2553f, 0.9571f }, 2.4f, 4.2f, 0.3f, 1.0f },
    /* MONO: no colour but the tracks': steel blue -> light grey */
    { { 1.0f, 1.0f, 1.0f }, 1.0f, 1.0f, 0.0f, { 0.0f, 0.0f, 0.0f }, 4.2f, 0.0f, 0.0f, 1.0f },
    /* DAY: no pass (the identity, as DARK): our skin's light palette does it ([ownassets]) */
    { { 1.0f, 1.0f, 1.0f }, 1.0f, 1.0f, 0.0f, { -0.6322f, 0.1792f, 0.7539f }, 0.0f, 1.0f, 1.0f, 1.0f },
};
static const char *N[THEME_COUNT] = { "DARK", "EMBER", "NIGHT", "CONTRAST", "OCEAN", "FOREST", "ROSE", "VIOLET", "MONO", "DAY" };   /* [noStock] DARK was "STOCK" */
static volatile int g_theme;
static volatile unsigned g_gen;

void theme_set(int id)
{
    if (id < 0 || id >= THEME_COUNT) id = THEME_DARK;
    if (id != g_theme) { g_theme = id; g_gen++; }
}
int theme_get(void) { return g_theme; }
unsigned theme_generation(void) { return g_gen; }
const char *theme_name(int id) { return id >= 0 && id < THEME_COUNT ? N[id] : N[0]; }
int theme_find(const char *name)
{
    int i;
    for (i = 0; name && i < THEME_COUNT; i++) if (!strcmp(name, N[i])) return i;
    if (name && !strcmp(name, "STOCK")) return THEME_DARK;  /* [noStock] saved before the rename (settings, package.ini) */
    return -1;
}
const theme_params_t *theme_params(int id) { return &P[id >= 0 && id < THEME_COUNT ? id : 0]; }

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

uint32_t theme_map_with(const theme_params_t *p, uint32_t rgb)
{
    const float c[3] = { (float)(rgb >> 16 & 255), (float)(rgb >> 8 & 255), (float)(rgb & 255) };
    const float L = c[0] * 0.30078125f + c[1] * 0.5859375f + c[2] * 0.11328125f;   /* 77 / 150 / 29 */
    const float d[3] = { c[0] - L, c[1] - L, c[2] - L };
    const float mx = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
    const float mn = c[0] < c[1] ? (c[0] < c[2] ? c[0] : c[2]) : (c[1] < c[2] ? c[1] : c[2]);
    const float ch = mx - mn;
    const float s = d[0] * SB[0] + d[1] * SB[1] + d[2] * SB[2];
    const float dn2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    float cosv = 0.0f, al, lo, hi, w, sp, Lp, Lq, out[3];
    int k;
    if (dn2 > 0.25f) cosv = s / sqrtf(dn2);
    al = clampf((cosv - 0.80f) / 0.12f, 0.0f, 1.0f);
    lo = 40.0f + 32.0f * al; hi = 72.0f + 48.0f * al;
    w = ch <= lo ? 1.0f : ch >= hi ? 0.0f : (hi - ch) / (hi - lo);
    if (mx > 0.0f) {                                     /* saturated (a track colour's dark edge): keep, except */
        float slim = 0.62f;                              /* stock's selection blue (315D7B, hue 204; track blues 211+) */
        if (ch > 0.0f && c[2] >= c[0] && c[2] >= c[1]) {
            const float h = 240.0f + 60.0f * (c[0] - c[1]) / ch;
            if (h >= 199.0f && h <= 209.0f) slim = 0.72f;
        }
        w *= clampf((slim - ch / mx) / 0.10f, 0.0f, 1.0f);
    }
    sp = clampf(s - ACC0, 0.0f, ACC_MAX);           /* capped: stock's brighter selection blue lands near c100 */                    /* a faint blue cast (stock's text, dark greys) is not the accent */
    Lp = L + sp * p->lift;
    Lq = Lp * p->mul + p->add;
    if (Lp * p->low > Lq) Lq = Lp * p->low;
    Lq = clampf(Lq, 0.0f, 255.0f);
    for (k = 0; k < 3; k++) {
        const float rem = d[k] - sp * SB[k];
        const float themed = Lq * p->ramp[k] + sp * p->gain * p->acc[k] + rem * p->keep;
        const float v = c[k] * p->dim * (1.0f - w) + themed * w;
        out[k] = clampf(v + 0.5f, 0.0f, 255.0f);
    }
    return (uint32_t)out[0] << 16 | (uint32_t)out[1] << 8 | (uint32_t)out[2];
}

uint32_t theme_map(uint32_t rgb)
{
    const int t = g_theme;
    return !theme_frame_pass(t) ? (rgb & 0xffffffu) : theme_map_with(&P[t], rgb);
}

int theme_frame_pass(int id) { return id != THEME_DARK && id != THEME_DAY && id > 0 && id < THEME_COUNT; }

void theme_map_row(uint32_t *px, int n)
{
    const int t = g_theme;
    uint32_t last_in = 0x01000000u, last_out = 0;      /* runs of one colour (most of a frame) map once */
    int i;
    if (!theme_frame_pass(t)) return;
    for (i = 0; i < n; i++) {
        const uint32_t v = px[i] & 0xffffffu;
        if (v != last_in) { last_in = v; last_out = theme_map_with(&P[t], v); }
        px[i] = (px[i] & 0xff000000u) | last_out;
    }
}
