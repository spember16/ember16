// SPDX-License-Identifier: MIT
// 2-OP FM: a planet and its moon. HARMONICS (ratio) = how fast the moon goes round, TIMBRE (amount) = the size of its orbit,
// MORPH (feedback) = stormy bands.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x080a1c, 0x0f1433, 0x1a2450, 0x2a3a70 }, 95, 0x0f1433, false);
    // a veil of dust across the sky, then the stars
    for (int i = 0; i < 26; ++i) { const float x = i * 10.6f, y = 74 - x * .24f + S (i * .9f) * 5; o.disc (A8 (0x6a62b0, .10f), x, y, 16 + rn (i) * 10, 5 + rn (i + 7) * 5); }
    o.stars (H, 77, 0xc9cdf2, .5f);
    // a ringed planet far off, a small red one
    o.disc (0x4a4a8c, 222, 20, 7, 7); o.P (0x5d5ca4, 216, 17, 11, 1); o.P (0x3c3c78, 217, 23, 11, 2);
    for (int i = -13; i < 14; ++i) if (i < -5 || i > 5 || i % 2 == 0) o.P (0x8f97c9, 222 + i, 20 - i * .28f, 1, 1);
    o.disc (0x7a3f4a, 34, 72, 4, 4); o.P (0x94525a, 32, 70, 3, 1);
}
static void w (Cv& o, const Pose& p)
{
    const float a = md (p.now * .16f, 1);
    for (int i = 0; i < 8; ++i) o.P (A8 (0xfff6dc, (1 - i / 8.f) * .8f), a * 360 - 40 - i * 2, 6 + a * 36 - i * .7f, 2, 1);
}
static void moon (Cv& o, float a, float R)
{
    const float x = 130 + C (a) * R, y = 48 + S (a) * R * .32f;
    o.disc (0xc9d2f2, x, y, 3.2f, 3.2f); o.P (0x8f97c9, x - 1, y, 2, 2);
    for (int k = 1; k < 12; ++k) o.P (A8 (0x9db4ff, .7f - k * .055f), 130 + C (a - k * .1f) * R, 48 + S (a - k * .1f) * R * .32f, k < 6 ? 2 : 1, 1);
}
static void f (Cv& o, const Pose& p)
{
    const float R = 24 + p.t * 46, a = p.now * (1 + rnd (p.h * 5)) * .9f, g = 14 + p.e * 3;
    const bool back = S (a) < 0;
    for (int k = 1; k < 56; k += 2) { const float q = k / 56.f * PI * 2; if (S (q) < 0) o.P (0x4a5a96, 130 + C (q) * R, 48 + S (q) * R * .32f, 2, 1); }
    if (back) moon (o, a, R);
    o.disc (0x7d3f58, 130, 48, g, g);
    for (int j = -4; j <= 4; ++j)
    {
        const float y = 48 + j * 3 + S (p.now * 6 + j) * p.e * p.m * 4, w = sqrtf (maxf (0, g * g - (y - 48) * (y - 48)));
        o.P (j % 2 ? 0xe58fb4 : 0xc25b7a, 130 - w, y, w * 2, 1.8f);
    }
    o.disc (A8 (0xffd166, p.e * .5f), 125, 42, 5, 3.4f);
    for (int k = 1; k < 56; k += 2) { const float q = k / 56.f * PI * 2; if (S (q) >= 0) o.P (0x4a5a96, 130 + C (q) * R, 48 + S (q) * R * .32f, 2, 1); }
    if (! back) moon (o, a, R);
}
static const uint32_t lit[] = { 0xffd166, 0xe58fb4, 0xc25b7a };
extern const Scene kPlanetMoon = { b, w, f, { 0, .5f, .95f }, .5f, lit, 3, 0 };
}
