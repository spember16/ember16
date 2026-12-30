// SPDX-License-Identifier: MIT
// MODAL: seven crystals ring. HARMONICS (the material) = the small ones fade sooner, TIMBRE = how many ring, MORPH = how
// long.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.P (0x0d1020, 0, 0, W, H);
    // the cave's depth: an opening of paler rock, pillars
    o.disc (0x11162a, 130, 52, 122, 40); o.disc (0x161c34, 130, 56, 88, 30); o.disc (0x1b2340, 130, 60, 54, 20);
    for (int i = 0; i < 5; ++i) { const int x = 20 + i * 54 + (int) (rn (i) * 10); for (int j = 0; j < 84; ++j) { const float w = 3 + (j - 42) * (j - 42) * .006f; o.P (0x121830, x - w, j, w * 2, 1); } }
    for (int i = 0; i < 24; ++i) for (int j = 0, h = 7 + (int) (rn (i + 5) * 27); j < h; ++j) o.P (i % 2 ? 0x1c2038 : 0x171b31, i * 11.3f - 3 + j * .2f, j, (1 - j / (float) h) * 9 + 1, 1);
    o.P (0x1c2038, 0, 83, W, 12); for (int i = 0; i < 22; ++i) o.P (0x282d4e, i * 12 + rn (i) * 5, 85 + (i * 3) % 9, 7, 1);
    // small dull crystals in the corners, a pool
    for (int i = 0; i < 18; ++i) { const int x = i * 15 + (int) (rn (i + 13) * 6), h = 4 + (i * 5) % 6; if ((x + 14) % 32 < 11) continue; for (int j = 0; j < h; ++j) { const float w = minf (4, 1 + j * .7f); o.P (0x2c3358, x - w / 2, 84 - h + j, w, 1); } o.P (0x4a5488, x, 84 - h, 1, 2); }
    o.disc (0x20385a, 178, 91, 22, 2.4f); o.P (0x3a5c86, 166, 90, 12, 1); o.P (0x3a5c86, 184, 92, 8, 1);
}
static void w (Cv& o, const Pose& p) { for (int i = 0; i < 6; ++i) { const float a = md (p.now * .5f + i * .27f, 1); o.P (0x5b86b2, 19 + i * 45 + (i % 2) * 5, 22 + a * a * 60, 1, 2); } }
static void f (Cv& o, const Pose& p)
{
    static const uint32_t K[7] = { 0x7fd6cc, 0x9db4ff, 0xe58fb4, 0xffd166, 0x8ee59a, 0xff8a5c, 0xb79cf2 };
    static const uint8_t HT[7] = { 24, 35, 28, 45, 30, 37, 25 };
    for (int i = 0; i < 7; ++i)
    {
        const int x = 34 + i * 32, h = HT[i], base = 84;
        const float on = p.e > .03f ? expf (-p.age * (1.2f + i * p.h * 1.3f) / (.3f + p.m)) * (i < 2 + p.t * 6 ? 1 : .25f) : 0, jx = S (p.now * 50 + i) * on * .8f;
        const uint32_t body = on > .12f ? K[i] : 0x3a4270, edge = on > .5f ? 0xffffff : 0x5a649c;
        for (int j = 0; j < h; ++j)
        {
            const float w = minf (10, 2 + j * .9f);
            if (j >= 9) { o.P (body, x - w / 2 + jx, base - h + j, w, h - j); o.P (edge, x - w / 2 + 1 + jx, base - h + j, 1, h - j); break; }
            o.P (body, x - w / 2 + jx, base - h + j, w, 1); o.P (edge, x - w / 2 + 1 + jx, base - h + j);
        }
        if (on > .1f) { o.disc (A8 (K[i], on * .22f), x, base - 2 - h * .5f, 11, h * .7f); o.P (A8 (0xffffff, on), x - 2, base - 4 - h, 5, 1); o.P (A8 (0xffffff, on), x, base - 6 - h, 1, 5); }
    }
}
static const uint32_t lit[] = { 0x7fd6cc, 0x9db4ff, 0xe58fb4, 0xffd166, 0x8ee59a, 0xff8a5c, 0xb79cf2, 0xffffff };
extern const Scene kCrystalCave = { b, w, f, { 0, .5f, .95f }, .5f, lit, 8, 0 };
}
