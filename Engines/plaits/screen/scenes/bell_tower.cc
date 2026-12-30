// SPDX-License-Identifier: MIT
// 6-OP FM 1: two bells in a tower. HARMONICS (the patch) = how many sparks ring out, TIMBRE = brighter bells, MORPH =
// they swing further.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x1b1836, 0x3a2756, 0x6a3b63, 0xb0605c }, 80, 0x17131f);
    o.moon (42, 22, 8, 0xf4dcb4, 0xdcb78f);
    o.cloud (0x4b3060, 176, 20, 46); o.cloud (0x5c3764, 8, 45, 40); o.cloud (0x7a4468, 206, 50, 44);
    o.ridge (0x5a3350, 82, 20, 34, 1);
    // the town, two rows of gables
    for (int i = 0; i < 13; ++i) o.house (0x3a2238, 0x9a5a48, i * 21 - 6 + (int) (rn (i) * 5), 84, 13, 10 + (int) (rn (i + 20) * 8), i * 11);
    for (int i = 0; i < 11; ++i) if (i < 4 || i > 5) o.house (0x241a2e, 0x4a3038, i * 25 - 8 + (int) (rn (i + 5) * 6), 95, 17, 9 + (int) (rn (i + 40) * 8), i * 13 + 5);
    // the tower
    o.at (52, 31);
    o.P (0x120f1a, 54, 6, 48, 64); for (int j = 0; j < 8; ++j) o.P (0x120f1a, 54 + j * 3, 6 - j, 48 - j * 6, 1);
    o.P (0x120f1a, 77, -13, 2, 13); o.P (0x120f1a, 74, -10, 8, 1); o.P (0x120f1a, 76, -4, 4, 4);
    o.P (0x120f1a, 51, 6, 54, 2); o.P (0x120f1a, 51, 38, 54, 2); o.P (0x2a2136, 54, 40, 48, 1);
    o.P (0x5a3550, 59, 12, 38, 24); o.P (0x8a5072, 59, 24, 38, 12); o.P (0x120f1a, 77, 12, 2, 24);
    for (int i = 0; i < 9; ++i) o.P (0x1e1828, 57 + (i * 17) % 40, 43 + i * 2, 5, 1);
    o.P (0x2a2136, 73, 50, 10, 14); o.P (0x2a2136, 75, 48, 6, 2);
}
static void w (Cv& o, const Pose&)                                              // the windows glow
{
    for (int i = 0; i < 16; ++i) { const int x = 5 + i * 16 + (int) (rn (i + 3) * 5); if (x < 100 || x > 156) o.P (A8 (0xffd166, .5333f), x, 77 + (i * 5) % 13, 2, 2); }
}
static void f (Cv& o, const Pose& p)
{
    o.at (52, 31);
    for (int q : { -1, 1 })
    {
        const float a = S (S (p.now * 9) * p.e * (.5f + p.m * .5f) * q), x = 78 + q * 9.5f;
        for (int j = 0; j < 13; ++j) { const float w = 3 + j * .55f + (j > 10 ? 2 : 0); o.P (j < 2 ? 0xf7e3a1 : p.t > .5f ? 0xffd166 : 0xd9a441, x + a * j - w / 2, 14 + j, w, 1); }
        o.P (0x7a5038, x + a * 15 - 1, 27, 3, 3);
    }
    if (p.e > .08f) for (int i = 0, n = 2 * (1 + rnd (p.h * 4)); i < n; ++i)
    {
        const float r = (1 - p.e) * 62 + 30 + (i >> 1) * 6;
        o.P (LAN[(i >> 1) % 5], 78 + (i % 2 ? r : -r), 10 + (i >> 1) * 6 + S (p.now * 5 + i) * 2, 3, 2);
    }
}
static const uint32_t lit[] = { 0xff8a5c, 0xffd166, 0x7fd6cc, 0xe58fb4, 0x9db4ff, 0xf7e3a1, 0xd9a441 };
extern const Scene kBellTower = { b, w, f, { 0, .5f, .95f }, .5f, lit, 7, 0 };
}
