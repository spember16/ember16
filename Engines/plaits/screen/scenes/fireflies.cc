// SPDX-License-Identifier: MIT
// SWARM: fireflies round a tree. TIMBRE (density) = how many, HARMONICS (pitch spread) = how far out they fly, MORPH
// (overlap) = longer trails.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x0c1a1c, 0x14302e, 0x1f4d42, 0x3a6e50 }, 82, 0x0c1614);
    o.moon (30, 19, 7, 0xe4ecc4, 0xbfcaa0);
    o.cloud (0x1a3f39, 188, 14, 44); o.cloud (0x1a3f39, 62, 24, 26); o.cloud (0x2f6049, 210, 44, 44);
    o.ridge (0x2c5a48, 83, 22, 38, 3); o.ridge (0x1d4238, 83, 13, 23, 1);
    for (int i = 0; i < 12; ++i) if (i < 5 || i > 6) { const float x = i * 23 + rn (i) * 8, r = 6 + rn (i + 8) * 4; o.P (0x122a26, x - 1, 76, 2, 8); o.disc (0x122a26, x, 74 - r * .4f, r + 1, r); }
    // the tree; a swing on its branch; a fence on the right
    o.at (52, 36);
    o.P (0x07100f, 74, 20, 7, 40); for (int j = 0; j < 6; ++j) o.P (0x07100f, 74 - j * j * .3f, 48 + j, 7 + j * j * .6f, 1);
    for (int i = 0; i < 16; ++i) { o.P (0x07100f, 76 - i, 30 - i * .5f, 2, 2); o.P (0x07100f, 79 + i, 28 - i * .5f, 2, 2); }
    o.disc (0x07100f, 78, 12, 25, 12); o.disc (0x07100f, 58, 19, 13, 8); o.disc (0x07100f, 99, 18, 14, 8); o.disc (0x07100f, 70, 4, 13, 8); o.disc (0x07100f, 88, 5, 12, 7);
    o.P (0x07100f, 98, 24, 1, 20); o.P (0x07100f, 105, 24, 1, 20); o.P (0x07100f, 97, 44, 10, 1);
    o.at (0, 0);
    for (int i = 0; i < 9; ++i) o.P (0x0a1513, 196 + i * 8, 75, 2, 10); o.P (0x0a1513, 194, 77, 70, 1); o.P (0x0a1513, 194, 81, 70, 1);
    for (int i = 0; i < 52; ++i) o.P (i % 3 ? 0x1b3a30 : 0x24483a, i * 5 + rn (i) * 4, 82 + (i * 5) % 11, 1, 3);
    for (int x : { 58, 66, 168 }) { o.P (0xb8a68c, x, 86, 2, 3); o.P (0xb0504a, x - 2, 84, 6, 2); o.P (0xb0504a, x - 1, 83, 4, 1); o.P (0xf0e0d0, x, 84); }
}
static void w (Cv& o, const Pose& p) { for (int i = 0; i < 18; ++i) o.P (0x2c5646, i * 14.6f + rn (i + 50) * 6 + S (p.now + i), 81 + (i * 3) % 9, 1, 4); }
static void f (Cv& o, const Pose& p)
{
    const float sp = 8 + p.h * 66;
    const uint32_t trail = A8 (0xffd166, .28f * p.e), glow = A8 (0xffd166, .2667f);
    for (int i = 0, n = rnd (8 + p.t * 34); i < n; ++i)
    {
        const float a = p.now * (.8f + rn (i) * 1.6f) + i * 2.4f, r = sp * (.3f + rn (i + 9) * .8f), rx = r * 1.35f, ry = r * .45f;
        if (p.m > .3f) for (int k = 1; k < 1 + p.m * 4; ++k) { const float q = a - k * .09f; o.P (trail, 130 + C (q) * rx, 58 + S (q * 1.3f + i) * ry); }
        if (S (p.now * (3 + rn (i) * 5) + i) <= -.2f - p.e) continue;
        const float x = 130 + C (a) * rx, y = 58 + S (a * 1.3f + i) * ry;
        if (p.e > .3f) { o.P (glow, x - 1, y - 1, 4, 4); o.P (0xfff0a8, x, y, 2, 2); }
        else o.P (p.e > .05f ? 0xfff0a8 : 0x8a7d45, x, y, 2, 1);
    }
}
static const uint32_t lit[] = { 0xffd166, 0xfff0a8 };
extern const Scene kFireflies = { b, w, f, { 0, .5f, .95f }, .5f, lit, 2, 0 };
}
