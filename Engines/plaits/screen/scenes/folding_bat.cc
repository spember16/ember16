// SPDX-License-Identifier: MIT
// WAVESHAPING: a bat before the moon. TIMBRE = folds in its wings, HARMONICS (which shape) = where they are, MORPH = one
// wing heavier than the other.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x160f28, 0x2e1a47, 0x54305f, 0x8a5067 }, 84, 0x150f1e);
    o.moon (130, 46, 19, 0xf1dca6, 0xe3c98c);
    o.cloud (0x3a2150, 14, 26, 48); o.cloud (0x3a2150, 196, 20, 40); o.cloud (0x663b66, 176, 60, 52); o.cloud (0x663b66, 28, 56, 44);
    o.ridge (0x4a2a52, 85, 16, 30, 4); o.ridge (0x2c1a38, 88, 13, 21, 0);
    // a castle on the right cliff, a dead tree on the left one
    for (int j = 0; j < 24; ++j) o.P (0x0f0a18, 0, 71 + j, 44 + j * 1.2f - (j < 4 ? 6 : 0), 1);
    for (int j = 0; j < 26; ++j) o.P (0x0f0a18, 204 - j * 1.3f + (j < 5 ? 7 : 0), 69 + j, 100, 1);
    o.P (0x0f0a18, 218, 52, 32, 18); for (int i = 0; i < 6; ++i) o.P (0x0f0a18, 218 + i * 6, 50, 3, 2);
    for (int x : { 214, 232, 247 }) { const int t = x == 232 ? 34 : 43; o.P (0x0f0a18, x, t, 8, 72 - t); for (int j = 0; j < 8; ++j) o.P (0x0f0a18, x - 1 + j * .6f, t - 1 - j, 10 - j * 1.2f, 1); }
    o.P (0xffb15c, 235, 40, 2, 3); o.P (0xc97a4a, 217, 49, 2, 2); o.P (0xc97a4a, 250, 50, 2, 2); o.P (0xc97a4a, 226, 58, 2, 3);
    o.P (0x0f0a18, 22, 46, 3, 26); for (int i = 0; i < 13; ++i) { o.P (0x0f0a18, 22 - i, 57 - i * .8f, 2, 2); o.P (0x0f0a18, 24 + i, 53 - i * .9f, 2, 2); if (i < 8) { o.P (0x0f0a18, 22 + i * .4f, 46 - i, 1, 1); o.P (0x0f0a18, 31 + i, 46 + i * .3f); } }
    for (int i = 0; i < 4; ++i) { const float x = 60 + i * 9 + (i > 1 ? 104 : 0), y = 26 + (i * 7) % 12; for (int q : { -1, 1 }) { o.P (0x1a1226, x + q, y, 1, 1); o.P (0x1a1226, x + q * 2, y - 1, 1, 1); o.P (0x1a1226, x + q * 3, y, 1, 1); } o.P (0x1a1226, x, y, 1, 2); }
}
static void f (Cv& o, const Pose& p)
{
    const uint32_t c = 0x1a1226, eye = p.e > .05f ? 0xff8a5c : 0x7a4436;
    const int n = 1 + rnd (p.t * 5);
    const float fl = S (p.now * (3 + p.e * 14)) * (2 + p.e * 6);
    o.at (52, 27);
    for (int i = 0; i < 34; ++i)
    {
        const float u = i / 34.f, tri = fabsf (md (u * n + p.h * .5f, 1) * 2 - 1), y0 = 20 + fl * u - S (u * PI) * 8, k = tri * 5 * (.4f + u);
        for (int q : { -1, 1 })
        {
            const float y = y0 + k * (1 + q * (p.m - .5f));
            o.P (c, 78 + q * (3 + i), y - 4 * (1 - u), 1, 8 * (1 - u) + tri * 4 + 2);
            if (p.e > .2f && tri > .9f) o.P (0xe58fb4, 78 + q * (3 + i), y + 6, 1, 2);
        }
    }
    const float d = fl * .3f;
    o.disc (c, 78, 21 + d, 4, 6); o.P (c, 75, 12 + d, 2, 4); o.P (c, 80, 12 + d, 2, 4); o.P (eye, 76, 18 + d, 1, 2); o.P (eye, 79, 18 + d, 1, 2);
}
static const uint32_t lit[] = { 0xff8a5c, 0xe58fb4 };
extern const Scene kFoldingBat = { b, nullptr, f, { 0, .5f, .95f }, .5f, lit, 2, 0 };
}
