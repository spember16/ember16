/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [fxpic] Shapes for OP_MESH (sp16.h): boxes, areas under a line, soft-edged lines and discs as triangles. UI thread only: one set
 * of arrays per including file, refilled for each picture (mp_begin .. mp_emit). Nothing is allocated; a shape that does
 * not fit any more is left out. Colours 0xRRGGBB in the set's palette, alpha 0..1. */
#ifndef MESHPIC_H
#define MESHPIC_H
#include <math.h>
#include <string.h>
#include "sp16.h"
#define MP_NV 8000
#define MP_NI 24000
static mesh_vtx_t mp_v[MP_NV];
static uint16_t mp_i[MP_NI];
static mesh_t mp_mesh;
static int mp_nv, mp_ni, mp_no;

static inline void mp_begin(void) { mp_nv = mp_ni = mp_no = 0; }
static inline void mp_opaque(void) { mp_no = mp_ni; }      /* everything so far has alpha 1 and no soft edge */
static inline uint32_t mp_mix(uint32_t a, uint32_t b, float t)   /* b over a at alpha t, as one opaque colour */
{
    int k; uint32_t o = 0;
    for (k = 0; k < 24; k += 8) o |= (uint32_t)((float)(a >> k & 255) * (1.0f - t) + (float)(b >> k & 255) * t + 0.5f) << k;
    return o;
}
static inline int mp_room(int nv, int ni) { return mp_nv + nv <= MP_NV && mp_ni + ni <= MP_NI; }
static inline void mp_p(float x, float y, uint32_t rgb, float a)
{
    mesh_vtx_t *v = &mp_v[mp_nv++];
    v->x = x; v->y = y; v->r = (uint8_t)(rgb >> 16); v->g = (uint8_t)(rgb >> 8); v->b = (uint8_t)rgb;
    v->a = (uint8_t)(a <= 0.0f ? 0 : a >= 1.0f ? 255 : (int)(a * 255.0f + 0.5f));
}
static inline void mp_q(int a, int b, int c, int d)     /* two triangles: a b c, b d c */
{
    uint16_t *i = &mp_i[mp_ni];
    i[0] = (uint16_t)a; i[1] = (uint16_t)b; i[2] = (uint16_t)c; i[3] = (uint16_t)b; i[4] = (uint16_t)d; i[5] = (uint16_t)c;
    mp_ni += 6;
}
static inline void mp_box(float x, float y, float w, float h, uint32_t rgb, float a)
{
    const int k = mp_nv;
    if (!mp_room(4, 6) || w <= 0.0f || h <= 0.0f) return;
    mp_p(x, y, rgb, a); mp_p(x + w, y, rgb, a); mp_p(x, y + h, rgb, a); mp_p(x + w, y + h, rgb, a);
    mp_q(k, k + 1, k + 2, k + 3);
}
/* between the line xs / ys and the level `base` */
static inline void mp_area(const float *xs, const float *ys, int n, float base, uint32_t rgb, float a)
{
    const int k = mp_nv;
    int i;
    if (n < 2 || !mp_room(2 * n, 6 * n)) return;
    for (i = 0; i < n; i++) {
        mp_p(xs[i], ys[i], rgb, a); mp_p(xs[i], base, rgb, a);
        if (i) mp_q(k + 2 * i - 2, k + 2 * i, k + 2 * i - 1, k + 2 * i + 1);
    }
}
/* between two lines over the same xs; nothing where they touch */
static inline void mp_between(const float *xs, const float *y0, const float *y1, int n, uint32_t rgb, float a)
{
    int i, k = -1;
    if (n < 2 || !mp_room(2 * n, 6 * n)) return;
    for (i = 0; i < n; i++) {
        if (y1[i] - y0[i] < 0.5f && (i == 0 || y1[i - 1] - y0[i - 1] < 0.5f) && (i == n - 1 || y1[i + 1] - y0[i + 1] < 0.5f)) { k = -1; continue; }
        mp_p(xs[i], y0[i], rgb, a); mp_p(xs[i], y1[i], rgb, a);
        if (k >= 0) mp_q(k, mp_nv - 2, k + 1, mp_nv - 1);
        k = mp_nv - 2;
    }
}
static inline void mp_cross(float x, float y, float nx, float ny, float in, float out, uint32_t rgb, float a)   /* a line's four points across it */
{
    mp_p(x + nx * out, y + ny * out, rgb, 0.0f); mp_p(x + nx * in, y + ny * in, rgb, a);
    mp_p(x - nx * in, y - ny * in, rgb, a); mp_p(x - nx * out, y - ny * out, rgb, 0.0f);
}
/* a line `w` px wide with a 1 px soft edge on both sides. A joint lies on the half angle, stretched to keep the width; a bend of more
 * than ~100 degrees (a peak) starts the next piece with its own ends instead */
static inline void mp_line(const float *xs, const float *ys, int n, float w, uint32_t rgb, float a)
{
    const float in = w * 0.5f > 0.5f ? w * 0.5f - 0.5f : 0.0f, out = w * 0.5f + 0.5f, a1 = w < 1.0f ? a * w : a;
    float ax = 0, ay = 0;                                           /* the direction of the piece before */
    int i;
    if (n < 2 || !mp_room(8 * n, 18 * n)) return;
    for (i = 0; i < n; i++) {
        float bx = ax, by = ay, nx, ny, l;
        int split = 0;
        if (i < n - 1) {
            bx = xs[i + 1] - xs[i]; by = ys[i + 1] - ys[i];
            l = bx * bx + by * by;
            if (l < 1e-8f) { bx = i ? ax : 1.0f; by = ay; } else { l = 1.0f / sqrtf(l); bx *= l; by *= l; }
        }
        if (i == 0) { nx = by; ny = -bx; }
        else {
            const float c2 = 1.0f + ax * bx + ay * by;              /* 2 cos^2 of half the bend */
            if (c2 < 0.8f) { nx = ay; ny = -ax; split = 1; } else { nx = (ay + by) / c2; ny = -(ax + bx) / c2; }
        }
        mp_cross(xs[i], ys[i], nx, ny, in, out, rgb, a1);
        if (i) { const int b = mp_nv - 4, o = b - 4; mp_q(o, b, o + 1, b + 1); mp_q(o + 1, b + 1, o + 2, b + 2); mp_q(o + 2, b + 2, o + 3, b + 3); }
        if (split) mp_cross(xs[i], ys[i], by, -bx, in, out, rgb, a1);
        ax = bx; ay = by;
    }
}
/* a ring from radius r0 to r1 (r0 <= 0: a disc), soft edges */
#define MP_SEG 32
static inline void mp_ring(float cx, float cy, float r0, float r1, uint32_t rgb, float a)
{
    static float cs[MP_SEG + 1], sn[MP_SEG + 1];
    const int k = mp_nv, disc = r0 <= 0.0f;
    int i;
    if (cs[0] == 0.0f) for (i = 0; i <= MP_SEG; i++) { cs[i] = cosf((float)i * 6.2831853f / MP_SEG); sn[i] = sinf((float)i * 6.2831853f / MP_SEG); }
    if (!mp_room(4 * (MP_SEG + 1), 18 * MP_SEG)) return;
    for (i = 0; i <= MP_SEG; i++) {
        const float c = cs[i], s = sn[i], r[4] = {disc ? 0.0f : r0 - 0.5f, disc ? 0.0f : r0 + 0.5f, r1 - 0.5f, r1 + 0.5f};
        mp_p(cx + c * r[0], cy + s * r[0], rgb, disc ? a : 0.0f); mp_p(cx + c * r[1], cy + s * r[1], rgb, a);
        mp_p(cx + c * r[2], cy + s * r[2], rgb, a); mp_p(cx + c * r[3], cy + s * r[3], rgb, 0.0f);
        if (i) { const int b = k + 4 * i, o = b - 4; if (!disc) mp_q(o, b, o + 1, b + 1); mp_q(o + 1, b + 1, o + 2, b + 2); mp_q(o + 2, b + 2, o + 3, b + 3); }
    }
}
/* the picture so far as one op; x, y, w, h = the box its first mp_box covered */
static inline void mp_emit(int x, int y, int w, int h, emit_fn emit, void *ectx)
{
    draw_op_t o;
    if (mp_ni == 0) return;
    mp_mesh.v = mp_v; mp_mesh.i = mp_i; mp_mesh.nv = mp_nv; mp_mesh.ni = mp_ni; mp_mesh.no = mp_no;
    memset(&o, 0, sizeof o);
    o.kind = OP_MESH; o.x = x; o.y = y; o.w = w; o.h = h; o.mesh = &mp_mesh;
    emit(ectx, &o);
}
#endif
