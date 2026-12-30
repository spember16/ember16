// SPDX-License-Identifier: MIT
// HI-HAT: a clam opens. HARMONICS (metal or noise) = the pearl, TIMBRE (highpass) = more spray, further out, DECAY = how
// wide it opens and for how long.
#include "../scene.h"
namespace nl
{
static const uint32_t K[2] = { 0xe58fb4, 0xb85f8c };
static void b (Cv& o)
{
    o.sky ({ 0x2f8a8c, 0x1f6c78, 0x155468, 0x0f3f58 }, 82, 0xc8a872, false);
    // light from above, the rocks behind, a school of fish
    for (int i = 0; i < 6; ++i) for (int j = 0; j < 58; ++j) o.P (A8 (0xbff0e8, .10f * (1 - j / 58.f)), 16 + i * 44 + j * .5f, j, 9 + j * .15f, 1);
    o.ridge (0x12495e, 83, 24, 33, 0); o.ridge (0x0f3c50, 83, 15, 19, 3);
    for (int i = 0; i < 9; ++i) { const float x = 170 + (i % 3) * 13 + i * 2, y = 22 + (i / 3) * 7 + (i % 3) * 2; o.P (0x4fa0a4, x, y, 5, 2); o.P (0x4fa0a4, x + 5, y - 1, 1, 1); o.P (0x4fa0a4, x + 5, y + 2, 1, 1); }
    o.ridge (0xc8a872, 84, 4, 26, 2); o.P (0xc8a872, 0, 84, W, 11);
    for (int i = 0; i < 44; ++i) o.P (i % 2 ? 0xb18f5c : 0xe0c592, i * 6 + rn (i) * 4, 84 + (i * 5) % 11, 3, 1);
    // weed in two groups, a fan of coral, an amphora, a starfish
    static const uint8_t X[8] = { 10, 18, 25, 47, 212, 220, 238, 251 }, HH[8] = { 34, 45, 24, 18, 22, 38, 48, 30 };
    for (int i = 0; i < 8; ++i) for (int j = 0; j < HH[i]; ++j) { o.P (i % 2 ? 0x1e6b5c : 0x2a7f66, X[i] + S (j * .3f + i) * 2.4f, 84 - j, 2, 1); if (j % 6 == 3) o.P (0x2a7f66, X[i] + S (j * .3f + i) * 2.4f + (j % 12 == 3 ? 2 : -2), 84 - j, 2, 1); }
    for (int i = 0; i < 7; ++i) for (int j = 0; j < 15; ++j) o.P (0xc8586a, 68 + (i - 3) * j * .17f, 84 - j, 1, 1); o.P (0xc8586a, 67, 83, 3, 3); for (int i = 0; i < 7; ++i) o.P (0xe88a8a, 67.5f + (i - 3) * 2.4f, 69 + abs (i - 3) * .6f, 2, 2);
    o.disc (0x9a5a3c, 192, 85, 9, 4); o.P (0x9a5a3c, 199, 83, 7, 3); o.P (0x7a4430, 205, 82, 2, 5); o.P (0xb8744e, 186, 82, 9, 1);
    o.P (0xe8804c, 172, 90, 7, 1); o.P (0xe8804c, 175, 87, 1, 3); o.P (0xe8804c, 173, 91, 2, 2); o.P (0xe8804c, 176, 91, 2, 2);
}
static void w (Cv& o, const Pose& p)
{
    for (int i = 0; i < 13; ++i) { const float a = md (p.now * .22f + rn (i), 1); o.P (0x9fe0e0, i * 20 + rn (i + 70) * 11 + S (a * 8) * 2, 80 - a * 80, 1 + i % 2, 1 + i % 2); }
}
static void f (Cv& o, const Pose& p)
{
    const float gap = (p.age < .06f ? p.age / .06f : 1) * p.e * (5 + p.d * 11), y = 43;
    o.at (52, 39);
    for (int j = 0; j < 8; ++j) { const float w = 20 * sqrtf (1 - (j / 8.5f) * (j / 8.5f)); o.P (K[j % 2], 78 - w, y + j * .8f, w * 2, 1); }
    if (gap > 1)
    {
        const float s = 2 + p.h * 3;
        o.P (0x3a1f33, 62, y - gap, 32, gap + 1); o.disc (0xfff6dc, 78, y - 1 - minf (3, gap * .3f), s, s); o.disc (A8 (0xffffff, p.e * .5f), 78, y - 3, s + 4, s + 3);
    }
    for (int j = 0; j < 11; ++j)                                              // (2 high: a wide open lid has no slits)
    {
        const float w = 20 * sqrtf (1 - (j / 11.5f) * (j / 11.5f)), yy = y - 1 - gap - j - j * .024f * gap;
        for (float q = -w; q < w; q += 1) o.P (K[rnd (q + 40) % 5 < 2 ? 1 : 0], 78 + q, yy, 1, 2);
    }
    const int eye = md (p.now, 3) < .1f ? 1 : 2;
    o.P (0x1b1218, 71, y - 5 - gap, 2, eye); o.P (0x1b1218, 83, y - 5 - gap, 2, eye);
    if (p.e > .15f) for (int i = 0; i < 4 + p.t * 12; ++i)
    {
        const float a = -PI * (.12f + .76f * rn (i)), r = 26 + (1 - p.e) * (24 + p.t * 34) + rn (i + 5) * 8;
        o.P (i % 2 ? 0xfff6dc : 0x9fe0e0, 78 + C (a) * r * 1.5f, y - 6 + S (a) * r * .9f, p.m > .5f ? 4 : 2, p.m > .5f ? 2 : 1);
    }
}
static const uint32_t lit[] = { 0xfff6dc, 0x9fe0e0, 0xffffff };
extern const Scene kClam = { b, w, f, { 0, .5f, .95f }, .5f, lit, 3, 0 };
}
