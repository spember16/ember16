// SPDX-License-Identifier: MIT
// CHORDS: four towers, a lit row of windows per chord note. HARMONICS = which chord, TIMBRE = the inversion (rows move
// up), MORPH = the window's width.
#include "../scene.h"
namespace nl
{
constexpr int X0 = 45, GAP = 48, FOOT = 82, STEP = 5;                          // four towers 26 wide; a floor is 5 rows
static const uint8_t kTop[4] = { 25, 15, 21, 18 };
static void b (Cv& o)
{
    static const uint32_t B[4] = { 0x17233a, 0x1b2b45, 0x152036, 0x1d2f4b };
    o.sky ({ 0x101c33, 0x1c3350, 0x2f5668, 0x5c8478 }, 80, 0x0c1322);
    o.moon (24, 20, 8, 0xf4efd2, 0xdcd6b4);
    o.cloud (0x21394f, 72, 12, 34); o.cloud (0x21394f, 214, 22, 40); o.cloud (0x39606e, 4, 44, 34);
    // the far city
    for (int i = 0; i < 20; ++i) { const int h = 12 + (int) (rn (i + 4) * 24); o.P (0x274a5c, i * 13.5f - 3, 80 - h, 11, h); if (i % 5 == 2) o.P (0x274a5c, i * 13.5f + 2, 74 - h, 1, 6); for (int k = 0; k < 4; ++k) if (rn (i * 7 + k) > .5f) o.P (0x4f7478, i * 13.5f - 1 + (k % 2) * 4, 83 - h + k * 4, 1, 2); }
    // low houses between and beside the towers, the quay
    for (int x : { 3, 21, 74, 122, 170, 220, 240 }) { const int h = 12 + (x * 7) % 9; o.P (0x122036, x, FOOT - h, 16, h); for (int y = FOOT - h + 2; y < FOOT - 3; y += 4) for (int q = 0; q < 3; ++q) o.P ((x + y + q * 5) % 7 == 0 ? 0x8a7a55 : 0x0e1828, x + 2 + q * 5, y, 2, 2); }
    for (int k = 0; k < 4; ++k)
    {
        const int x = X0 + k * GAP, t = kTop[k];
        o.P (B[k], x, t, 26, FOOT - t); o.P (0x0c1322, x, t, 26, 1); o.P (B[k], x + 4 + k * 4, t - 5, 3, 5); o.P (B[k], x + 20 - k * 3, t - 9, 1, 9); o.P (0xc25b4e, x + 20 - k * 3, t - 10, 1, 1);
        for (int y = FOOT - 5; y > t + 2; y -= STEP) for (int q = 0; q < 4; ++q) o.P ((q * 7 + y * 3 + k * 5) % 9 == 0 ? 0x3f4d63 : 0x101a2d, x + 2 + q * 6, y, 4, 3);
    }
    o.P (0x1c2a42, 0, FOOT, W, 2);
}
static void w (Cv& o, const Pose& p)
{
    if (p.e > .1f) for (int k = 0; k < 4; ++k) for (int j = 0; j < 5; ++j) o.P (A8 (WIN[k], .42f - j * .05f), X0 + 6 + k * GAP + (j * 5 + (int) (p.now * 5)) % 9, FOOT + 3 + j * 2, 9);
    o.water (0x22314d, FOOT + 3, 94, 22, 4, 3, p.now);
}
static void f (Cv& o, const Pose& p)
{
    int c[4]; chordOf (p.h, p.t, c);
    const int w = p.m < .33f ? 2 : p.m < .66f ? 3 : 4;
    for (int k = 0; k < 4; ++k)
    {
        const int x = X0 + k * GAP, up = mini (rnd (c[k] / 2.6f), (FOOT - 5 - kTop[k] - 3) / STEP), yy = FOOT - 5 - up * STEP;
        for (int q = 0; q < 4; ++q)
        {
            if (p.e > .3f) o.P (A8 (WIN[k], .3333f), x + 1 + q * 6, yy - 1, 6, 5);
            o.P (p.e > .08f ? WIN[k] : 0x8a7a55, x + 2 + q * 6, yy, w, 3);
        }
    }
}
extern const Scene kLitWindows = { b, w, f, { 0, .5f, .95f }, .5f, WIN, 4, 0 };
}
