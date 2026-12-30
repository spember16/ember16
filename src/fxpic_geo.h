/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [fxpic] The scales of the dynamics / dirt / wah / imager pictures and where their handles sit (fxpage.c includes this once, before fxpage_h_pos).
 * Each picture draws with the same functions, so a handle is always on its line. n = the parameter 0..1 */
#define PG_BOT (FXBIG_Y + FXBIG_H - 1.0f)
static float pg_lim(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
/* COMPRESSOR / GLUE: 60 dB both ways in the left box */
#define COMP_W 226
static float comp_x(float db) { return FXBIG_X + 7.0f + (db + 60.0f) / 60.0f * 212.0f; }
static float comp_y(float db) { return FXBIG_Y + 9.0f - db / 60.0f * 212.0f; }
static float comp_thr(const fxpage_model_t *m, float n) { return m->pic == PIC_GLUE ? -40.0f + 40.0f * n : -52.0f + 52.0f * n; }
static const float GLUE_R[4] = {1.5f, 2.0f, 4.0f, 10.0f};
static float comp_ratio(const fxpage_model_t *m, float n) { return m->pic == PIC_GLUE ? GLUE_R[(int)(pg_lim(n, 0.0f, 1.0f) * 3.0f + 0.5f)] : 1.0f + 29.0f * n; }
static float comp_span(const fxpage_model_t *m) { const float t = comp_thr(m, m->eq_band[0].freq_norm); return t < -12.0f ? t : -12.0f; }   /* dB the RATIO handle has to move in */
/* LIMITER / MAXIMIZER */
#define LIM_W 674
static float lim_y(float db) { return FXBIG_Y + 6.0f + (26.0f - db) / 60.0f * (FXBIG_H - 12.0f); }
static float lim_ceil(const fxpage_model_t *m, float n) { return (m->pic == PIC_MAXI ? -6.0f : -12.0f) * (1.0f - n); }
/* TRANSIENT */
#define TR_X0 (FXBIG_X + 50.0f)
static float tr_env(float t) { return t < 0.0f ? 0.0f : t < 0.03f ? t / 0.03f : 0.25f * expf((0.03f - t) * 14.0f) + 0.75f * expf((0.03f - t) * 3.2f); }
static float tr_tail(const fxpage_model_t *m, float t) { return expf(-(t > 0.03f ? t - 0.03f : 0.0f) / (0.03f + 0.1f * m->pic_a[2])); }
static float tr_out(const fxpage_model_t *m) { return powf(10.0f, (m->pic_a[3] * 30.0f - 15.0f) / 20.0f); }
static float tr_val(const fxpage_model_t *m, float t, float at, float su)          /* the shaped hit; at / su 0..1 */
{
    const float e = tr_env(t), w = tr_tail(m, t), a = e * (1.0f + (at * 2.0f - 1.0f) * 0.75f * w) * (1.0f + (su * 2.0f - 1.0f) * 0.9f * (1.0f - w)) * tr_out(m), v = e + (a - e) * m->pic_a[4];
    return m->pic_a[5] > 0.5f && v > 0.95f ? 0.95f : v;
}
static float tr_after(const fxpage_model_t *m, float t) { return tr_val(m, t, m->pic_a[0], m->pic_a[1]); }
/* DUCKER: ATTACK / RELEASE on a cube-root scale, so 1 ms and 8 s are both to be seen */
#define DUCK_X0 (FXBIG_X + 46.0f)
#define DUCK_Y(v) (FXBIG_Y + 18.0f + (1.0f - (v)) * (FXBIG_H - 32.0f))
static float duck_xa(float n) { return DUCK_X0 + 20.0f + 190.0f * n; }
static float duck_xr(float xa, float n) { return xa + 30.0f + 440.0f * n; }
/* AUTO WAH (as the DSP: 100 Hz * 10^n, Q 0.7 + 9.3 n, up to 5 octaves) */
#define WAH_OCT 5.0f
static float wah_hz(float n) { return 100.0f * powf(10.0f, n); }
static float wah_q(float n) { return 0.7f + 9.3f * n; }
static float wah_y(float db) { return pg_lim(FXBIG_Y + 6.0f + (22.0f - db) / 62.0f * (FXBIG_H - 12.0f), FXBIG_Y + 3.0f, PG_BOT - 1.0f); }
static float wah_topn(const fxpage_model_t *m, float n) { const float f = wah_hz(m->pic_a[1]) * powf(2.0f, WAH_OCT * n); return f < 20000.0f ? f : 20000.0f; }
static float wah_top(const fxpage_model_t *m) { return wah_topn(m, m->pic_a[2]); }
/* DISTORTION */
#define DIST_WY (FXBIG_Y + 63.0f)
#define DIST_BY (FXBIG_Y + 132)
#define DIST_BH 98
static float dist_x(float n) { return 258.0f + 518.0f * n; }
/* LO-FI */
static float lofi_w(const fxpage_model_t *m) { return m->pic_curve ? 500.0f : (float)FXBIG_W; }
static float lofi_fx(const fxpage_model_t *m, float n) { (void)m; return FXBIG_X + 514.0f + 244.0f * n; }
static float lofi_fy(float db) { return pg_lim(FXBIG_Y + 6.0f + (20.0f - db) / 60.0f * (FXBIG_H - 12.0f), FXBIG_Y + 3.0f, PG_BOT - 1.0f); }
/* IMAGER */
#define IMG_HW (FXBIG_W * 0.5f - 20.0f)
static float imager_yf(float n) { return PG_BOT - 43.0f - 90.0f * n; }
static float imager_side(const fxpage_model_t *m, float d) { const float b = (m->pic_a[3] * 2.0f - 1.0f) * d; return b < 0.0f ? 1.0f + b : 1.0f; }     /* BALANCE takes from the other side */
static float imager_x(const fxpage_model_t *m, float y, float d)
{
    const float w = 0.5f * (1.0f + (m->pic_a[0] * 2.0f - 1.0f) * m->pic_a[4]);
    float s = w;
    if (m->pic_a[1] > 0.0f) {                                   /* below the FREQUENCY: untouched, or MONO */
        const float low = m->pic_a[2] > 0.5f ? 0.02f : 0.5f, t = pg_lim((imager_yf(m->pic_a[1]) - y) / 26.0f + 0.5f, 0.0f, 1.0f);
        s = low + (w - low) * t * t * (3.0f - 2.0f * t);
    }
    return FXBIG_X + FXBIG_W * 0.5f + IMG_HW * d * s * imager_side(m, d);
}

static int geo_pos(const fxpage_model_t *m, int b, float n, float g, float *x, float *y)   /* 1 = one of these pictures */
{
    switch (m->pic) {
    case PIC_COMP: case PIC_GLUE:
        if (b == 0) { const float t = comp_thr(m, n); *x = comp_x(t); *y = comp_y(t); }
        else { *x = comp_x(0.0f); *y = comp_y(comp_span(m) * (1.0f - 1.0f / comp_ratio(m, n))); }
        return 1;
    case PIC_LIMIT: case PIC_MAXI: *x = b == 0 ? FXBIG_X + 60.0f : FXBIG_X + LIM_W - 18.0f; *y = b == 0 ? lim_y(24.0f * n) : lim_y(lim_ceil(m, n)); return 1;
    case PIC_TRANS: {
        const float t = b ? 0.34f : 0.03f, v = b ? tr_val(m, t, m->pic_a[0], n) : tr_val(m, t, n, m->pic_a[1]);
        *x = TR_X0 + 660.0f * t; *y = PG_BOT - 11.0f - pg_lim(v, 0.0f, 1.9f) * 108.0f; return 1;
    }
    case PIC_DUCK:
        if (b == 0) { *x = duck_xa(n); *y = DUCK_Y(1.0f - g); } else { *x = duck_xr(duck_xa(m->eq_band[0].freq_norm), n); *y = DUCK_Y(1.0f); }
        return 1;
    case PIC_WAH:
        if (b == 0) { *x = big_x((0.69897f + n) / 3.0f); *y = wah_y(20.0f * log10f(wah_q(g))); } else { *x = big_x(log10f(wah_topn(m, n) / 20.0f) / 3.0f); *y = PG_BOT - 54.0f; }
        return 1;
    case PIC_DIST:
        if (b == 0) { *x = 171.0f - 34.0f * n; *y = FXBIG_Y + FXBIG_H * 0.5f - 4.0f - 88.0f * n; } else { *x = dist_x(n); *y = DIST_BY + (b == 3 ? 25.0f : 64.0f); }
        return 1;
    case PIC_SAT: *x = FXBIG_X + 60.0f + 644.0f * n; *y = FXBIG_Y + 168.0f - 150.0f * g; return 1;
    case PIC_LOFI:
        if (b == 0) { *x = FXBIG_X + 40.0f + (lofi_w(m) - 80.0f) * n; *y = PG_BOT - 24.0f - (FXBIG_H - 48.0f) * g; } else { *x = lofi_fx(m, n); *y = lofi_fy(-14.0f + 32.0f * g); }
        return 1;
    case PIC_IMAGER:
        if (b == 0) { *x = FXBIG_X + FXBIG_W * 0.5f + IMG_HW * 0.5f * (1.0f + (2.0f * n - 1.0f) * m->pic_a[4]) * pg_lim(imager_side(m, 1.0f), 0.15f, 1.0f); *y = FXBIG_Y + 60.0f; } else { *x = FXBIG_X + 60.0f; *y = imager_yf(n); }
        return 1;
    default: return 0;
    }
}
static int geo_from(const fxpage_model_t *m, int b, float x, float y, float *n, float *g)
{
    *g = 0.0f;
    switch (m->pic) {
    case PIC_COMP: case PIC_GLUE:
        if (b == 0) { const float t = 0.5f * ((x - comp_x(0.0f)) + (comp_y(0.0f) - y)) / 212.0f * 60.0f; *n = m->pic == PIC_GLUE ? (t + 40.0f) / 40.0f : (t + 52.0f) / 52.0f; }
        else {
            const float k = pg_lim((comp_y(0.0f) - y) / 212.0f * 60.0f / comp_span(m), 0.0f, 0.9667f), r = 1.0f / (1.0f - k);
            if (m->pic == PIC_COMP) *n = (r - 1.0f) / 29.0f;
            else { int i, j = 0; for (i = 1; i < 4; i++) if (fabsf(1.0f - 1.0f / GLUE_R[i] - k) < fabsf(1.0f - 1.0f / GLUE_R[j] - k)) j = i; *n = j / 3.0f; }
        }
        return 1;
    case PIC_LIMIT: case PIC_MAXI: { const float d = 26.0f - (y - FXBIG_Y - 6.0f) / (FXBIG_H - 12.0f) * 60.0f; *n = b == 0 ? d / 24.0f : 1.0f + d / (m->pic == PIC_MAXI ? 6.0f : 12.0f); return 1; }
    case PIC_TRANS: {
        const float t = b ? 0.34f : 0.03f, e = tr_env(t), w = tr_tail(m, t), mix = m->pic_a[4] > 0.15f ? m->pic_a[4] : 0.15f, a = ((PG_BOT - 11.0f - y) / 108.0f - e) / mix + e;
        if (b == 0) *n = (a / (e * (1.0f + (m->pic_a[1] * 2.0f - 1.0f) * 0.9f * (1.0f - w)) * tr_out(m)) - 1.0f) / (0.75f * w) * 0.5f + 0.5f;
        else *n = (a / (e * (1.0f + (m->pic_a[0] * 2.0f - 1.0f) * 0.75f * w) * tr_out(m)) - 1.0f) / (0.9f * (1.0f - w)) * 0.5f + 0.5f;
        return 1;
    }
    case PIC_DUCK: if (b == 0) { *n = (x - DUCK_X0 - 20.0f) / 190.0f; *g = (y - FXBIG_Y - 18.0f) / (FXBIG_H - 32.0f); } else *n = (x - duck_xa(m->eq_band[0].freq_norm) - 30.0f) / 440.0f; return 1;
    case PIC_WAH: {
        const float d = (x - FXBIG_X - 1.0f) / (FXBIG_W - 2.0f) * 3.0f - 0.69897f;                 /* decades above 100 Hz */
        if (b == 0) { *n = d; *g = (powf(10.0f, (22.0f - (y - FXBIG_Y - 6.0f) / (FXBIG_H - 12.0f) * 62.0f) / 20.0f) - 0.7f) / 9.3f; } else *n = (d - m->pic_a[1]) / 0.30103f / WAH_OCT;
        return 1;
    }
    case PIC_DIST: *n = b == 0 ? (FXBIG_Y + FXBIG_H * 0.5f - 4.0f - y) / 88.0f : (x - 258.0f) / 518.0f; return 1;
    case PIC_SAT: *n = (x - FXBIG_X - 60.0f) / 644.0f; *g = (FXBIG_Y + 168.0f - y) / 150.0f; return 1;
    case PIC_LOFI: if (b == 0) { *n = (x - FXBIG_X - 40.0f) / (lofi_w(m) - 80.0f); *g = (PG_BOT - 24.0f - y) / (FXBIG_H - 48.0f); } else { *n = (x - FXBIG_X - 514.0f) / 244.0f; *g = (lofi_fy(-14.0f) - y) / (lofi_fy(-14.0f) - lofi_fy(18.0f)); } return 1;
    case PIC_IMAGER:
        if (b == 0) *n = ((x - FXBIG_X - FXBIG_W * 0.5f) / IMG_HW / pg_lim(imager_side(m, 1.0f), 0.15f, 1.0f) * 2.0f - 1.0f) / (m->pic_a[4] > 0.1f ? m->pic_a[4] : 0.1f) * 0.5f + 0.5f; else *n = (PG_BOT - 43.0f - y) / 90.0f;
        return 1;
    default: return 0;
    }
}
