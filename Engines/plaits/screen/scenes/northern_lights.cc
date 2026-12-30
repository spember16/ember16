// SPDX-License-Identifier: MIT
// STRING MACHINE: northern lights, a curtain per chord note. HARMONICS = which chord, TIMBRE (filter, chorus) = longer
// curtains, MORPH = they ripple faster.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x070d1f, 0x0c1a35, 0x12304a, 0x1d4a58 }, 78, 0x0d2230);
    o.peaks (0x143442, 78, 20, 52, 5, 0x3f6a76); o.peaks (0x0e2735, 78, 13, 33, 60);
    // the lake: the sky's last light, the hills' shadow
    for (int j = 0; j < 9; ++j) o.P (mc (0x17404e, 0x0d2230, j / 8.f), 0, 78 + j, W, 1);
    o.water (0x1f5562, 79, 87, 26, 9, 4); o.P (0x050a14, 0, 90, W, 5);
    for (int i = 0; i < 19; ++i) if (i < 11 || i > 13) o.tree (0x050a14, i * 14.5f + rn (i) * 5, 91, 10 + (int) (rn (i + 60) * 11));
    // a hut on the shore, smoke from its chimney
    o.P (0x0a1220, 170, 82, 17, 9); for (int j = 0; j < 6; ++j) o.P (0x1b2c3c, 168 + j, 82 - j, 21 - j * 2, 1);
    o.P (0x0a1220, 181, 73, 3, 6); o.P (0xffd166, 174, 85, 3, 3); o.P (0xc98a4a, 180, 85, 3, 6); o.P (A8 (0xffd166, .25f), 172, 91, 8, 1);
    for (int i = 0; i < 4; ++i) o.P (A8 (0x9fb4c0, .32f - i * .07f), 182 + (i % 2) * 2 + i, 70 - i * 3, 2 + i / 2, 2);
}
static void f (Cv& o, const Pose& p)
{
    static const uint32_t K[4] = { 0x7fd6cc, 0x8ee59a, 0x9db4ff, 0xe58fb4 };
    int c[4]; chordOf (p.h, 0, c);
    const float len = 7 + p.e * 17 + p.t * 9;
    for (int k = 0; k < 4; ++k)
    {
        const uint32_t veil = A8 (K[k], .16f + p.e * .34f), hem = A8 (K[k], .35f + p.e * .65f);
        const float s1 = p.now * (.5f + k * .13f) + c[k], s2 = k - p.now * .7f, s3 = k * 2 + p.now * (1 + p.m * 2);
        for (int x = 0; x < W; x += 4)
        {
            const float y = 9 + k * 8 + S (x * .034f + s1) * 6 + S (x * .08f + s2) * 2.5f, h = len * (.55f + .45f * S (x * .13f + s3));
            if (h > 1) { o.P (veil, x, y, 4, h); o.P (hem, x, y + h, 4, 1); }
        }
    }
}
static const uint32_t lit[] = { 0x7fd6cc, 0x8ee59a, 0x9db4ff, 0xe58fb4 };
extern const Scene kNorthernLights = { b, nullptr, f, { 0, .5f, .95f }, .5f, lit, 4, 0 };
}
