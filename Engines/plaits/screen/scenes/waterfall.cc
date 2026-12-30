// SPDX-License-Identifier: MIT
// FILTERED NOISE: a waterfall. HARMONICS (the filter) = where the water falls, TIMBRE (the clock) = blocky and slow or fine
// and fast, MORPH (resonance) = longer streaks.
#include "../scene.h"
namespace nl
{
constexpr int L = 99, FW = 62, TOP = 27, POOL = 84;                           // the fall: left edge, width, lip, pool
static void b (Cv& o)
{
    o.sky ({ 0x0f1c33, 0x1a3552, 0x2b5a72, 0x4a8090 }, 58, 0x16283d);
    o.moon (119, 11, 6, 0xe4ecf0, 0xbccad4);
    o.cloud (0x1d3f5c, 34, 8, 36); o.cloud (0x1d3f5c, 184, 9, 34);
    o.peaks (0x274e66, 50, 34, 47, 6, 0x6f97a8);
    for (int x = 0; x < W; ++x)                                                     // the plateau falls away to both sides
    {
        const float d = x < L ? L - x : x > L + FW ? x - L - FW : 0, t = TOP - 4 + d * .1f + S (x * .21f) * 1.2f;
        o.P (0x101a2b, x, t, 1, H - t); o.P (0x1b2c45, x, t, 1, 1);
    }
    // the plateau the river comes from; both cliffs step down to the pool
    for (int j = 38; j < H; ++j)
    {
        const float s = S (j * .35f) * 3, q = S (j * .3f) * 3;
        const int st = j < 36 ? 0 : j < 52 ? 1 : j < 68 ? 2 : 3; static const uint8_t IN[4] = { 0, 3, 7, 12 };
        if (j < POOL) o.P (0x101a2b, 0, j, W, 1);
        o.P (st % 2 ? 0x132033 : 0x101a2b, 0, j, L - IN[st] * .2f - s * .5f, 1); o.P (st % 2 ? 0x132033 : 0x101a2b, L + FW + IN[st] * .2f + q * .5f, j, W, 1);
    }
    for (int i = 0; i < 22; ++i) { const float y = 32 + rn (i) * 46, x = i % 2 ? 4 + rn (i + 40) * 78 : 168 + rn (i + 40) * 80; o.P (0x1d2c44, x, y, 8 + rn (i + 9) * 9, 1); o.P (0x0b1320, x + 2, y + 1, 6, 1); }
    // ledges with trees
    for (int i = 0; i < 5; ++i) { o.tree (0x0b1320, 8 + i * 17 + rn (i) * 5, TOP - 3 + (L - 8 - i * 17) * .1f, 11 + (i * 5) % 8); o.tree (0x0b1320, 176 + i * 17 + rn (i + 6) * 5, TOP - 3 + (15 + i * 17) * .1f, 12 + (i * 7) % 8); }
    o.P (0x1b2c45, 40, 52, 34, 2); o.tree (0x0b1320, 48, 51, 11); o.tree (0x0b1320, 62, 51, 8); o.P (0x1b2c45, 190, 60, 38, 2); o.tree (0x0b1320, 214, 59, 12); o.tree (0x0b1320, 200, 59, 7);
    for (int j = TOP; j < POOL; ++j) { const float s = S (j * .4f) * 1.5f; o.P (mc (0x1f4560, 0x17334a, (j - TOP) / 57.f), L - 2 + s, j, FW + 4 - s * .5f, 1); }
    for (int i = 0; i < 26; ++i) o.P (0x152c40, L + rn (i) * 52, TOP + 4 + rn (i + 30) * 48, 4 + rn (i + 60) * 6, 1);
    o.P (0x2f5f7c, L - 2, TOP - 4, FW + 4, 4); o.P (0x6aa6c0, L + 2, TOP - 2, FW - 4, 1);
    o.P (0x28465f, 0, POOL, W, H - POOL); o.P (0x35597a, 0, POOL, W, 1);
    for (int k = 0; k < 6; ++k) { const int x = k < 3 ? 60 + k * 14 : 166 + (k - 3) * 15; o.disc (0x0f1928, x, POOL + 1 + k % 2, 7, 3 + k % 3); o.P (0x22344e, x - 3, POOL - 2 - k % 2, 5, 1); }
}
static void w (Cv& o, const Pose& p)
{
    o.water (0x4f86a3, POOL + 1, 94, 30, 5, 8, p.now * 1.5f);
    // a thin second fall at each side
    for (int q : { 0, 1 }) { const int x = q ? 236 : 24, y0 = q ? 36 : 37; o.P (0x35597a, x, y0, 3, POOL - y0); for (int k = 0; k < 5; ++k) o.P (0x6aa6c0, x + k % 3, y0 + md (p.now * 14 + k * 9.7f, POOL - y0 - 4), 1, 4); }
}
static void f (Cv& o, const Pose& p)
{
    const int q = rnd (5 - p.t * 4) < 1 ? 1 : rnd (5 - p.t * 4), fr = (int) (p.now * (6 + p.t * 22));
    const float lum = .25f + p.e * .75f, len = 9 * (1 + p.m);
    for (int x = L; x < L + FW; x += q)
    {
        const float u = (x - L) / (float) FW, v = (u - .5f) * 3, a = lum * (p.h < .4f ? 1 - u * .5f : p.h < .7f ? expf (-v * v) : .5f + u * .5f);
        const uint32_t c[3] = { A8 (0xffffff, a), A8 (0xa9dcf0, a), A8 (0x5fa3c4, a) };
        for (int k = 0; k < 6; ++k)
        {
            const float s = hash01 ((uint32_t) x * 7919u + (uint32_t) k * 104729u + (uint32_t) fr * 1299709u), y = TOP + md (s * 54 + fr * 3 + k * 9.3f, 56);
            o.P (c[s > .72f ? 0 : s > .4f ? 1 : 2], x, y, q > 2 ? q - 1 : 1, minf (3 + s * len, POOL + 4 - y));
        }
    }
    const uint32_t spray = A8 (0xdff3fb, .3f + p.e * .6f);
    for (int i = 0; i < 18; ++i) { const float s = hash01 ((uint32_t) i * 7919u + (uint32_t) fr * 15485863u); o.P (spray, L - 4 + s * (FW + 6), POOL - 1 - rn (i) * 4 * (1 + p.e * 2), 3, 1 + i % 2); }
}
static const uint32_t lit[] = { 0xffffff, 0xa9dcf0, 0x5fa3c4, 0xdff3fb };
extern const Scene kWaterfall = { b, w, f, { 0, .5f, .95f }, .5f, lit, 4, 0 };
}
