// SPDX-License-Identifier: MIT
// BASS DRUM: a slime that is squashed by the kick, hops and wobbles back. HARMONICS (attack, drive) = its horns, TIMBRE
// (brightness) = its colour, DECAY = how long it takes.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x2a1430, 0x4a1f43, 0x7d3350, 0xc25b4e }, 78, 0x1d1226);
    o.moon (212, 24, 9, 0xf7d3a4, 0xe0ae82);
    o.cloud (0x5c2848, 22, 22, 46); o.cloud (0x5c2848, 132, 16, 34); o.cloud (0x934052, 8, 50, 40); o.cloud (0x934052, 214, 48, 44);
    o.peaks (0x6a2c4a, 79, 30, 44, 4); o.peaks (0x381a3a, 80, 17, 27, 17);
    o.P (0x2a1a33, 0, 84, W, 1); for (int i = 0; i < 30; ++i) o.P (0x2a1a33, i * 9 + rn (i) * 4, 87 + (i * 3) % 7, 4, 1);
    // stones and a tall cactus at the left, a small one at the right
    o.P (0x140c1a, 36, 58, 5, 24); o.P (0x140c1a, 29, 63, 3, 9); o.P (0x140c1a, 31, 70, 6, 3); o.P (0x140c1a, 45, 60, 3, 8); o.P (0x140c1a, 40, 66, 7, 3);
    o.P (0x140c1a, 226, 68, 4, 14); o.P (0x140c1a, 231, 71, 3, 5); o.P (0x140c1a, 229, 75, 4, 2);
    o.disc (0x140c1a, 58, 82, 6, 3); o.disc (0x140c1a, 246, 83, 8, 4); o.disc (0x140c1a, 206, 83, 4, 2);
}
static void w (Cv& o, const Pose& p)
{
    const float e = p.e;
    if (e > .08f)
    {
        const float r = (1 - e) * 84 + 24 + e * 16;
        for (int q : { -1, 1 }) for (int k = 0; k < 3; ++k) o.P (0xffb38a, 130 + q * (r - k * 7), 81 - k - e * 5, 5 - k, e > .5f ? 2 : 1);
    }
    for (int i = 0; i < 15; ++i) o.P (0xd98a66, md (i * 17.4f + rn (i) * 8 + p.now * (5 + i % 3 * 2), W), 12 + rn (i + 20) * 52, 2);
}
static void f (Cv& o, const Pose& p)
{
    static const uint32_t K[3][2] = { { 0x5a8fe0, 0x86b4f5 }, { 0xe0a83c, 0xf7cf6c }, { 0xe2604f, 0xff9079 } };
    const auto& c = K[p.t < .34f ? 0 : p.t < .67f ? 1 : 2];
    const float e = p.e, cx = 78, w = 22 + e * 16, h = 20 - e * 11, j = e < .55f && e > .12f ? S ((.55f - e) / .43f * PI) * 8 : 0, by = 47 - j;
    o.at (52, 36);
    o.disc (0x120a19, cx, 48, w * 1.05f - j, 2.5f);
    o.disc (c[0], cx, by - h * .5f, w, h * .62f + 3); o.P (c[0], cx - w, by - h * .35f, w * 2, h * .35f);
    o.disc (c[1], cx - w * .4f, by - h * .8f, w * .25f, maxf (1, h * .16f));
    const int n = rnd (p.h * 6);
    for (int i = 0; i < n; ++i)
    {
        const float x = cx - w * .6f + i * (w * 1.2f / (n > 2 ? n - 1 : 1)), yy = by - h * 1.08f + fabsf (x - cx) * .15f;
        o.P (c[0], x - 2, yy - 1, 5, 3); o.P (c[0], x - 1, yy - 4, 3, 3); o.P (c[1], x, yy - 6, 1, 4);
    }
    const int eye = e > .5f ? 1 : 3;
    o.P (0x1d1226, cx - 6, by - h * .6f, 2, eye); o.P (0x1d1226, cx + 5, by - h * .6f, 2, eye); o.P (0x1d1226, cx - 2, by - h * .35f, 5, 1);
}
static const uint32_t lit[] = { 0x86b4f5, 0xf7cf6c, 0xff9079, 0x5a8fe0, 0xe0a83c, 0xe2604f, 0xffb38a };
extern const Scene kSlime = { b, w, f, { 0, .4f, .95f }, 0, lit, 7, 0 };
}
