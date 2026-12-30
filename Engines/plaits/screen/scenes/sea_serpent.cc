// SPDX-License-Identifier: MIT
// PHASE DIST: a sea serpent. HARMONICS (distortion speed) = how many humps, TIMBRE (amount) = they lean, MORPH
// (asymmetry) = every second one is lower.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x141433, 0x26285a, 0x3d4583, 0x5a6fa3 }, 73, 0x0f1f3a);
    o.moon (208, 21, 8, 0xf1dca6, 0xdcc48a);
    o.cloud (0x30346c, 30, 24, 44); o.cloud (0x2b2e62, 118, 15, 36); o.cloud (0x4a5591, 226, 44, 40); o.cloud (0x4a5591, 74, 50, 48);
    // islands on the horizon
    for (int x = 0; x < W; ++x)
    {
        const float a = 13 - fabsf (x - 44.f) * .34f + S (x * .5f) * .8f, c = 9 - fabsf (x - 236.f) * .3f + S (x * .7f) * .7f, d = 19 - fabsf (x - 30.f) * .9f;
        const float h = maxf (maxf (a, c), d); if (h > 0) o.P (0x35407a, x, 73 - h, 1, h);
    }
    o.P (0xffd166, 52, 70); o.P (0xffd166, 57, 71); o.P (0xffd166, 233, 70);
    o.water (0x1b3357, 74, 94, 44, 6, 5); o.water (0x27457a, 74, 79, 20, 8, 60);
    for (int j = 0; j < 9; ++j) o.P (A8 (0xf1dca6, .55f - j * .05f), 208 - 5 + rn (j + 7) * 6 - j * .4f, 74 + j * 2, 5 + rn (j) * 5, 1);   // the moon on the water
    // a rock with a gull
    o.disc (0x16203a, 246, 88, 14, 5); o.disc (0x16203a, 251, 84, 7, 5); o.P (0x24345c, 246, 80, 7, 1); o.P (0xe8e4f2, 249, 77, 3, 2); o.P (0xe8e4f2, 251, 76, 2, 1); o.P (0xff8a5c, 253, 76);
}
static void w (Cv& o, const Pose& p) { o.water (0x2c4a78, 75, 94, 34, 4, 21, p.now); }
static void f (Cv& o, const Pose& p)
{
    o.at (50, 36);
    const int n = 2 + rnd (p.h * 3);
    const float sk = .5f - p.t * .38f, w = 88.f / n;
    for (int k = 0; k < n; ++k)
    {
        const float x0 = 34 + k * (92.f / n), amp = (9 + p.e * 9) * (1 - k * .1f) * (p.m > .5f && k % 2 ? .6f : 1);
        for (int i = 0; i < w; ++i)
        {
            float u = i / w; u = u < sk ? u / sk * .5f : .5f + (u - sk) / (1 - sk) * .5f;
            const float h = maxf (0, S (u * PI)) * amp;
            if (h <= 1) continue;
            o.P (0x3f9e8c, x0 + i, 42 - h, 1, minf (h, 6)); o.P (0x7fd6cc, x0 + i, 42 - h);
            if (i % 4 == 0) o.P (0xffd166, x0 + i, 42 - h - 1);
        }
    }
    const float hx = 24, hy = 26 - p.e * 4;
    o.P (0x3f9e8c, hx + 2, hy + 4, 5, 14); o.disc (0x3f9e8c, hx + 3, hy + 2, 6, 4); o.P (0x7fd6cc, hx - 1, hy - 1, 7, 1);
    o.P (0xfdf6dc, hx, hy, 2, 2); o.P (0x132322, hx, hy + 1); o.P (0xff8a5c, hx + 7, hy - 3, 2, 4);
    if (p.e > .4f) o.P (0xff8a5c, hx - 6, hy + 3, 3, 1);
}
static const uint32_t lit[] = { 0x7fd6cc, 0xffd166, 0xfdf6dc, 0xff8a5c };
extern const Scene kSeaSerpent = { b, w, f, { 0, .5f, .95f }, .5f, lit, 4, 0 };
}
