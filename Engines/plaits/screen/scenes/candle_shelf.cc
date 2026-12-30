// SPDX-License-Identifier: MIT
// ADDITIVE: sixteen candles, one per partial. HARMONICS = how many groups burn, TIMBRE = which candles, MORPH = how narrow a
// group is.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.P (0x120d18, 0, 0, W, H);
    for (int y = 0, r = 0; y < 82; y += 6, ++r) for (int x = r % 2 ? -7 : 0; x < W; x += 14) o.P (rn (r * 19 + x) > .8f ? 0x211930 : 0x1b1422, x, y, 12, 4);
    // a round-topped window, the night in it
    for (int q : { 0, 1 }) for (int j = 0; j < 38; ++j)
    {
        const float w = j < 15 ? 15 * sqrtf (1 - (15 - j) * (15 - j) / 225.f) + 1 : 16;
        if (q == 0) o.P (0x33232e, 130 - w - 2, 3 + j, w * 2 + 4, 2); else o.P (j < 14 ? 0x141c3a : j < 26 ? 0x1a2446 : 0x222d58, 130 - w, 6 + j, w * 2, 1);
    }
    o.disc (0xe9dcb4, 137, 17, 4, 4); o.disc (0x141c3a, 139, 16, 3.4f, 3.4f); o.P (0x9aa4d0, 121, 14); o.P (0x9aa4d0, 125, 25); o.P (0x7a84b0, 118, 31); o.P (0x9aa4d0, 141, 30);
    for (int x : { 114, 129, 144 }) o.P (0x33232e, x, x == 129 ? 5 : 18, 2, x == 129 ? 38 : 25); o.P (0x33232e, 114, 27, 32, 2); o.P (0x3a2430, 110, 43, 40, 2);
    // two boards: books, jars, a plant, a skull
    static const uint32_t BK[5] = { 0x3c2438, 0x26304a, 0x3f2d2a, 0x243a38, 0x33284a };
    for (int s : { 0, 1 })
    {
        const int x0 = s ? 172 : 18; o.P (0x2e1d28, x0, 36, 70, 2); o.P (0x3e2836, x0, 36, 70, 1); o.P (0x24161f, x0 + 5, 38, 2, 4); o.P (0x24161f, x0 + 63, 38, 2, 4);
        for (int i = 0, x = x0 + (s ? 24 : 3); i < 9; ++i) { const int w = 3 + (int) (rn (i + s * 9) * 2.9f), h = 11 + (int) (rn (i + 30 + s * 9) * 8); o.P (BK[(i * 3 + s) % 5], x, 36 - h, w, h); o.P (0x57404a, x + 1, 38 - h, w - 2, 1); x += w + (i == 5 ? 2 : 0); }
    }
    o.P (0x2a4a4c, 58, 26, 8, 10); o.P (0x3a6064, 59, 28, 1, 6); o.P (0x54343f, 60, 24, 4, 2);                          // a jar
    o.P (0x4a3440, 74, 31, 8, 5); for (int i = 0; i < 7; ++i) o.P (0x2c4a34, 72 + i * 2, 26 - (i * 5) % 6 + abs (i - 3), 2, 5);           // a plant
    o.disc (0x6a5c58, 181, 30, 5, 5); o.P (0x6a5c58, 178, 33, 7, 3); o.P (0x120d18, 178, 30, 2, 2); o.P (0x120d18, 182, 30, 2, 2);        // a skull
    o.P (0x2a4a4c, 233, 28, 6, 8); o.P (0x54343f, 234, 26, 4, 2);
    // the long shelf
    o.P (0x3a2430, 0, 81, W, 4); o.P (0x54343f, 0, 81, W, 1); o.P (0x24161f, 0, 85, W, 10); for (int i = 0; i < 14; ++i) o.P (0x2e1c26, i * 19 + rn (i) * 6, 87 + (i * 3) % 6, 11, 1);
}
static void f (Cv& o, const Pose& p)
{
    const int n = 1 + rnd (p.h * 3);
    for (int i = 0; i < 16; ++i)
    {
        float g = 0;
        for (int k = 0; k < n; ++k) { const float q = (i / 15.f - md (p.t + (float) k / n, 1.001f)) * (3 + p.m * 9); if (q > -4 && q < 4) g = maxf (g, expf (-q * q) * (1 - k * .18f)); }
        const float x = 14 + i * 15.4f; const int h = 10 + (i * 7) % 11, y = 81 - h;
        o.P (i % 3 ? 0xe9dcc3 : 0xcdb99a, x - 1.5f, y, 4, h); o.P (0xb8a283, x + 1.5f, y, 1, h); o.P (0x2b1d22, x, y - 2, 1, 2); o.P (0x6b4a3c, x - 3, 80, 7, 1);
        const float f = g * (.25f + p.e * .95f), fl = S (p.now * 13 + i * 2.1f) * .7f;
        if (f > .08f)
        {
            const float H = 2 + f * 11 + fl;
            o.disc (A8 (0xff8a5c, .22f * f), x + .5f, y - 2 - H * .5f, 3 + f * 6, 3 + f * 7);
            o.disc (0xff8a5c, x + .5f, y - 2 - H * .4f, 1.5f + f, H * .5f); o.disc (0xffd166, x + .5f, y - 2 - H * .3f, 1 + f * .5f, H * .32f);
            o.P (0xfff6dc, x, y - 4, 1, 2);
        }
        else o.P (0x6b5a5a, x + i % 2, y - 4 - md (p.now * 4 + i, 4));
    }
}
static const uint32_t lit[] = { 0xff8a5c, 0xffd166, 0xfff6dc };
extern const Scene kCandleShelf = { b, nullptr, f, { 0, .5f, .95f }, .5f, lit, 3, 0 };
}
