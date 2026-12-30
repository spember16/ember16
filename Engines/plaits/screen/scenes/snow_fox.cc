// SPDX-License-Identifier: MIT
// GRANULAR: a fox looks at the snow. HARMONICS = how far the flakes spread, TIMBRE = where they start, MORPH = how many.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x17233f, 0x2a3d60, 0x48618a, 0x7f9bb8 }, 76, 0xcfdcea);
    o.moon (52, 20, 7, 0xe8eef8, 0xc4d0e2);
    o.cloud (0x324a70, 96, 17, 42); o.cloud (0x3a5480, 190, 28, 50); o.cloud (0x5a749c, 6, 46, 40);
    o.peaks (0x6a86a8, 77, 36, 58, 8, 0xb9cbde); o.peaks (0x5a7598, 77, 20, 37, 33, 0x9ab0c8);
    o.forest (0x3a5376, 78, 8, 14, 8, 5);
    for (int i = 0; i < 13; ++i) if (i != 6 && i != 7) o.tree (0x1c2c49, i * 21 + rn (i + 14) * 8, 80, 16 + (int) (rn (i + 33) * 13));
    o.ridge (0xdbe6f1, 82, 5, 24, 1); o.P (0xdbe6f1, 0, 82, W, 13);
    for (int i = 0; i < 17; ++i) o.P (0xe8f0f8, i * 16 - 6 + rn (i) * 9, 83 + (i * 5) % 11, 14, 1);
    o.disc (0xeef4fa, 122, 91, 58, 7);
    // a snowman, one track of paws
    o.disc (0xeef4fa, 219, 85, 7, 6); o.disc (0xf6fafd, 219, 76, 4.6f, 4.4f); o.P (0x1b1836, 217, 75); o.P (0x1b1836, 220, 75); o.P (0xe2803c, 218, 77, 3, 1); o.P (0x2a2440, 215, 71, 9, 1); o.P (0x2a2440, 217, 67, 5, 4); o.P (0xb0484a, 215, 79, 9, 1);
    o.P (0x5a4038, 226, 80, 5, 1); o.P (0x5a4038, 230, 78, 1, 2);
    for (int i = 0; i < 8; ++i) o.P (0xb4c6da, 62 - i * 8, 90 - (i % 2) * 2 - i / 3, 2, 1);
}
static void w (Cv& o, const Pose& p)
{
    for (int i = 0; i < 24; ++i) o.P (0xdfe9f4, md (i * 97 + S (p.now + i) * 3, W), md (rn (i + 30) * 78 + p.now * (5 + i % 3 * 2), 78));
}
static void f (Cv& o, const Pose& p)
{
    const uint32_t fur = 0xd9713c, white = 0xfdf6dc, ink = 0x1b1836;
    const float e = p.e, hx = 88 + e, hy = 33 - e * 2, wag = S (p.now * 4);
    o.at (46, 37);
    o.disc (fur, 76, 43, 11, 6); o.disc (fur, hx, hy, 6, 5); o.P (fur, hx - 5, hy - 8, 3, 4); o.P (fur, hx + 3, hy - 8, 3, 4);
    o.P (ink, hx - 5, hy - 8); o.P (ink, hx + 5, hy - 8); o.disc (white, hx + 3, hy + 2, 3, 2); o.P (ink, hx + 6, hy + 1, 2, 1);
    o.P (ink, hx, hy - 1, 1, md (p.now, 3) < .12f ? 1 : 2); o.P (fur, 81, 36 - e, 7, 6); o.P (white, 84, 40, 5, 6);
    for (int i = 0; i < 12; ++i) o.disc (i > 8 ? white : fur, 65 - i * 1.3f, 42 - i * .9f + wag * i * .15f, i > 8 ? 2.2f : 3, 3);
    o.P (0xa3522b, 72, 48, 3, 3); o.P (0xa3522b, 83, 48, 3, 3);
    const float sp = 10 + p.h * 62;
    for (int i = 0, n = rnd (6 + p.m * 40); i < n; ++i)
    {
        const float a = md (p.age * 1.4f + rn (i), 1);
        const int s = i % 3 == 0 ? 3 : 2;
        o.P (A8 (i % 3 ? 0xfff6dc : 0xb4c6ff, e * 1.3f * (1 - a * .5f)), hx + 4 + (rn (i + 40) - .5f) * sp * 2, hy - 42 + p.t * 24 + a * 32, s, s);
    }
}
static const uint32_t lit[] = { 0xfff6dc, 0xb4c6ff };
extern const Scene kSnowFox = { b, w, f, { 0, .5f, .95f }, .5f, lit, 2, 0 };
}
