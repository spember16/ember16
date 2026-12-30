// SPDX-License-Identifier: MIT
// The shared scene of a model without its own: a lantern on a post in the night, and four lit glass tubes = HARMONICS, TIMBRE, MORPH, DECAY.
#include "../scene.h"
namespace nl
{
static const int TX[4] = { 42, 72, 180, 210 };
static void b (Cv& o)
{
    o.sky ({ 0x14183a, 0x25285a, 0x453c73, 0x74557f }, 80, 0x12142a);
    o.moon (128, 18, 6, 0xe8e4f2, 0xc4c0da); o.cloud (0x2c2f63, 14, 20, 40); o.cloud (0x2c2f63, 204, 16, 42);
    o.ridge (0x3a3466, 81, 18, 34, 1); o.forest (0x0d1024, 82, 9, 17, 15, 6);
    for (int i = 0; i < 36; ++i) o.P (0x262a50, i * 7.4f, 84 + (i * 5) % 10, 3);
    for (int x : TX) { o.P (0x0d1024, x - 1, 44, 9, 40); o.P (0x1b2040, x, 45, 7, 38); o.P (0x3c4270, x, 83, 7, 1); }
    o.at (52, 36);
    o.P (0x0d1024, 77, 36, 3, 14); o.P (0x0d1024, 73, 49, 11, 2);
    o.P (0x0d1024, 66, 11, 25, 2); o.P (0x0d1024, 72, 8, 13, 3); o.P (0x0d1024, 77, 6, 3, 2); o.P (0x0d1024, 66, 35, 25, 2);
}
static void w (Cv& o, const Pose& p) { o.water (0x3b426e, 86, 94, 20, 4, 9, p.now); }
static void f (Cv& o, const Pose& p)
{
    static const uint32_t K[4] = { 0x9db4ff, 0x7fd6cc, 0xe58fb4, 0xff8a5c };
    const float v[4] = { p.h, p.t, p.m, p.d };
    for (int k = 0; k < 4; ++k)
    {
        const int n = rnd (v[k] * 36);
        o.P (K[k], TX[k] + 1, 82 - n, 5, n < 1 ? 1 : n);
        o.P (0xfff6dc, TX[k] + 1, 82 - n, 5, 1);
    }
    o.at (52, 36);
    if (p.e > .06f) for (int r = 0; r < 3; ++r) o.disc (A8 (0xffd166, p.e * .14f), 78.5f, 24, 17 + r * 5, 14 + r * 4);
    o.P (p.e > .06f ? 0xffd166 : 0x8a7345, 68, 13, 21, 22); o.P (p.e > .3f ? 0xfff0b8 : p.e > .06f ? 0xffdc8a : 0x9a8250, 70, 15, 17, 18);
    o.P (0x0d1024, 68, 13, 1, 22); o.P (0x0d1024, 88, 13, 1, 22);
    const float h = 5 + p.e * 7 + S (p.now * 11) * p.e;                           // its flame
    o.disc (0xff8a5c, 78, 31 - h * .5f, 3, h * .55f); o.disc (0xfff6dc, 78, 32 - h * .35f, 1.5f, h * .3f);
}
static const uint32_t lit[] = { 0xffd166, 0xfff0b8, 0xffdc8a, 0xfff6dc, 0x9db4ff, 0x7fd6cc, 0xe58fb4, 0xff8a5c };
extern const Scene kFallback = { b, w, f, { 0, .5f, .95f }, .5f, lit, 3, 0 };
}
