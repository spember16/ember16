// SPDX-License-Identifier: MIT
// PARTICLES: a campfire. TIMBRE (density) = how many sparks, HARMONICS (spread) = how wide they fly, MORPH (the filter) =
// their colour.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x0b1020, 0x141d38, 0x232c4e, 0x3a3a5c }, 80, 0x15131c);
    o.moon (216, 18, 7, 0xe8e6f0, 0xc2c0d4);
    o.cloud (0x1b2644, 26, 22, 40); o.cloud (0x1b2644, 160, 30, 34);
    o.peaks (0x262e50, 80, 32, 50, 2); o.forest (0x141a30, 81, 12, 20, 9, 4);
    for (int i = 0; i < 15; ++i) if (i < 6 || i > 8) o.tree (0x080c18, i * 18.5f + rn (i + 3) * 6, 84, 18 + (int) (rn (i + 22) * 15));
    o.P (0x0c0a10, 0, 86, W, 9); for (int i = 0; i < 40; ++i) o.P (0x1c1a26, i * 6.6f + rn (i) * 3, 83 + (i * 3) % 9, 2, 1);
    // a tent on the right, a log and a guitar on the left
    for (int j = 0; j < 19; ++j) { o.P (0x3a4a5c, 196 - j * .9f, 67 + j, 1 + j * 1.8f, 1); o.P (0x2a3646, 196 + j * .8f, 67 + j, 8, 1); if (j > 6) o.P (0x141a24, 196 - (j - 6) * .4f, 67 + j, (j - 6) * .8f + 1, 1); }
    o.P (0x54343f, 70, 84, 24, 4); o.P (0x7a5038, 70, 84, 24, 1); o.disc (0x9a6a44, 93, 86, 2, 2.4f);
    o.disc (0x8a5a34, 80, 78, 4, 4); o.disc (0x8a5a34, 83, 73, 3, 3); o.P (0x241810, 80, 76, 2, 2); for (int j = 0; j < 12; ++j) o.P (0x5a3a2c, 84 + j * .35f, 71 - j, 2, 1);
    for (int i = 0; i < 7; ++i) o.disc (0x3a3844, 112 + i * 6, 89 + (i % 2), 3, 1.6f);
    o.at (52, 36); o.P (0x5a3a2c, 68, 50, 20, 3); o.P (0x7a5038, 70, 48, 16, 2); o.P (0x54343f, 64, 52, 28, 2);
}
static void w (Cv& o, const Pose& p) { o.disc (A8 (0xff8a5c, .10f + .04f * S (p.now * 9)), 130, 83, 48, 11); }
static void f (Cv& o, const Pose& p)
{
    o.at (52, 36);
    for (int i = 0; i < 9; ++i)
    {
        const float h = (5 + (i * 5) % 5) * (.7f + p.e * .8f) + S (p.now * 12 + i * 2) * 1.6f, x = 71 + i * 1.7f;
        o.P (i % 2 ? 0xff8a5c : 0xe2604f, x, 49 - h, 2, h);
        if (i > 1 && i < 7) o.P (0xffd166, x, 49 - h * .55f, 2, h * .55f);
    }
    o.P (0xfff6dc, 76, 46, 4, 3);
    const uint32_t c = p.m < .35f ? 0xff8a5c : p.m < .7f ? 0xffd166 : 0x9db4ff;
    for (int i = 0, n = rnd (5 + p.t * 40); i < n; ++i)
    {
        const float a = md (p.age * (.5f + sparkTab[i % 48]) + rn (i + 60), 1);
        const int s = i % 3 == 0 ? 3 : 2;
        o.P (A8 (c, (1 - a) * p.e * 1.4f), 78 + (rn (i + 20) - .5f) * (14 + p.h * 130) * a + S (p.now * 3 + i) * 2, 46 - a * 64, s, s);
    }
}
static const uint32_t lit[] = { 0xff8a5c, 0xe2604f, 0xffd166, 0xfff6dc, 0x9db4ff };
extern const Scene kCampfire = { b, w, f, { 0, .5f, .95f }, .5f, lit, 5, 0 };
}
