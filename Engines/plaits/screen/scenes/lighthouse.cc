// SPDX-License-Identifier: MIT
// VA VCF: a lighthouse. TIMBRE (cutoff) = how wide the beam is, HARMONICS (resonance) = a bright edge on it, MORPH =
// its colour.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x0d1a33, 0x17305a, 0x275078, 0x3f7690 }, 76, 0x0b1626);
    o.cloud (0x1f4168, 92, 17, 44); o.cloud (0x1b3a60, 204, 25, 34); o.cloud (0x2a5578, 150, 52, 52); o.cloud (0x1b3a60, 4, 28, 26);
    // the far coast: hills, a village at their foot
    for (int x = 142; x < W; ++x) { const float h = minf ((x - 142) * .28f, 9 + S (x * .05f) * 3 + S (x * .13f) * 1.5f); o.P (0x234a68, x, 76 - h, 1, h); }
    for (int i = 0; i < 9; ++i) o.P (i % 3 ? 0xd9a441 : 0xffe0a0, 181 + i * 8 + rn (i) * 4, 73 - (i * 3) % 4, 1, 1);
    o.water (0x16304a, 77, 95, 44, 5, 3); o.water (0x1d3d58, 77, 82, 16, 7, 40);
    // the rock, higher than broad, and stones in the water
    for (int j = 0; j < 19; ++j) { const float l = 44 - j * .9f - (j > 6 ? 3 : 0) - (j > 13 ? 4 : 0), r = 68 + j * .8f + (j > 4 ? 4 : 0) + (j > 11 ? 6 : 0); o.P (0x1a1f2b, l, 62 + j, r - l, 1); if (j == 0 || j == 5 || j == 12) o.P (0x2c3446, l + 1, 62 + j, r - l - 4, 1); }
    o.disc (0x1a1f2b, 12, 82, 7, 3); o.disc (0x1a1f2b, 112, 84, 5, 2); o.P (0x2c3446, 9, 80, 5, 1); o.P (0x2c3446, 110, 83, 4, 1);
    // the keeper's hut
    o.P (0x2b3345, 38, 57, 11, 6); for (int j = 0; j < 4; ++j) o.P (0x7a3f3a, 37 + j, 56 - j, 13 - j * 2, 1); o.P (0xffd166, 41, 59, 2, 2);
    // a boat far out
    o.P (0x101826, 206, 78, 12, 2); o.P (0x101826, 208, 80, 8, 1); o.P (0x101826, 212, 67, 1, 11); for (int j = 0; j < 9; ++j) o.P (0x8fa9b8, 213, 68 + j, 1 + j * .7f, 1); o.P (0xffd166, 208, 77, 1, 1);
    o.at (30, 22);
    for (int j = 0; j < 24; ++j) { const float w = 8 - j * .12f; o.P ((j / 5) % 2 ? 0xd9d4cc : 0xc25b4e, 25 - w / 2, 17 + j, w, 1); }
    o.P (0x1a1f2b, 20, 16, 11, 1); o.P (0x2b3345, 21, 10, 9, 1); o.P (0x2b3345, 23, 8, 5, 2); o.P (0x2b3345, 25, 5, 1, 3); o.P (0x3b2a30, 24, 36, 2, 5);
}
static void w (Cv& o, const Pose& p) { o.water (0x24506b, 78, 94, 30, 4, 11, p.now); }
static void f (Cv& o, const Pose& p)
{
    o.at (30, 22);
    const float w = 2 + p.t * 13, a = S (-.05f + S (p.now * .8f) * .12f);
    const uint32_t beam = p.m > .5f ? 0xffbf52 : 0xffefc4, edge = A8 (0xfff6dc, p.h * p.e);
    for (int i = 0; i < 37; ++i)
    {
        const float x = 32 + i * 5, h = 1 + i / 30.f * w * 2, y = 13 + a * i * 5 - h / 2;
        o.P (A8 (beam, (.12f + p.e * .5f) * (1 - i / 38.f)), x, y, 5, h);
        if (p.h > .15f && i > 2) o.P (edge, x, y, 5, 1);
    }
    o.P (p.e > .1f ? 0xfff6dc : 0xb99a5a, 22, 11, 7, 5); o.P (0x2b3345, 25, 11, 1, 5);
}
static const uint32_t lit[] = { 0xffbf52, 0xffefc4, 0xfff6dc };
extern const Scene kLighthouse = { b, w, f, { 0, .5f, .95f }, .5f, lit, 3, 0 };
}
