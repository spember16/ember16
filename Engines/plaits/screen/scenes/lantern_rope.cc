// SPDX-License-Identifier: MIT
// STRING: a rope of lanterns over water, a bird on it. HARMONICS (stiffness) = more ripples, TIMBRE = bigger flames,
// MORPH (how long it rings) = the rope hangs deeper; a note shakes it.
#include "../scene.h"
namespace nl
{
constexpr int XA = 48, XB = 212, TOP = 40, WATER = 78;                          // the posts, the rope's height, the shore
static void b (Cv& o)
{
    o.sky ({ 0x1b1836, 0x322650, 0x56386a, 0x8a5072 }, WATER, 0x15172b);
    o.disc (0xf1dca6, 196, 17, 7, 7); o.disc (0x261f43, 200, 15, 6, 6);         // a thin moon
    o.cloud (0x3f2d5b, 26, 21, 42); o.cloud (0x3f2d5b, 116, 14, 32); o.cloud (0x6a4470, 200, 46, 52);
    o.ridge (0x5e3d66, WATER, 17, 36, 1); o.ridge (0x3f2b52, WATER, 9, 21, 5);
    for (int i = 0; i < 13; ++i) if (i != 5 && i != 9) o.house (0x2a2040, 0x9a6a58, i * 21 - 7 + (int) (rn (i) * 6), WATER, 11, 4 + (int) (rn (i + 9) * 5), i * 5 + 3);
    o.water (0x2b3157, WATER + 1, 95, 46, 5, 6);
    for (int x : { XA, XB }) { o.P (0x0d0f1e, x - 1, TOP - 4, 3, 50); o.P (0x3c3154, x - 2, TOP - 4, 5, 1); o.P (0x0d0f1e, x - 3, 84, 7, 2); }
    for (int i = 0; i < XA; ++i) { o.P (0x8a7078, i, TOP + S (i / (float) XA * PI) * 5 - (XA - i) * .1f); o.P (0x8a7078, XB + i, TOP + S (i / (float) XA * PI) * 5 - i * .1f); }
}
static void w (Cv& o, const Pose& p)
{
    for (int i = 0; i < 5; ++i) for (int k = 0; k < 4; ++k) o.P (LAN[i], XA + (XB - XA) / 6.f * (i + 1) - 3 + (k * 3 + (int) (p.now * 6)) % 5, WATER + 4 + k * 3, 4);
    o.water (0x3b426e, WATER + 2, 94, 28, 4, 12, p.now);
}
static void f (Cv& o, const Pose& p)
{
    const float n = 1 + rnd (p.h * 3), sag = 5 + 7 * p.m, shake = S (p.now * 34) * p.e * 8, D = XB - XA;
    auto y = [&] (float u) { return TOP + S (u * PI) * sag + S (u * PI * n) * shake; };
    const uint32_t rope = p.e > .25f ? 0xffe9b0 : 0xc9a27e;
    for (int x = XA + 1; x < XB;)                                                // runs of the same height: one line
    {
        const int yy = rnd (y ((x - XA) / D)); int e = x + 1;
        while (e < XB && e < x + 12 && rnd (y ((e - XA) / D)) == yy) ++e;
        o.rect (rope, x, yy, e - x, 1); x = e;
    }
    for (int i = 0; i < 5; ++i)
    {
        const float u = (i + 1) / 6.f, x = XA + D * u, yy = y (u) + 1;
        o.P (0x0d0f1e, x, yy, 1, 2); if (p.e > .1f) o.disc (A8 (LAN[i], p.e * .25f), x, yy + 5, 6, 6);
        o.disc (LAN[i], x, yy + 5, 3.4f, 3.4f);
        if (p.e > .1f) o.P (0xfff6dc, x - 1, yy + 3 + (1 - p.t) * 2, 2, 1 + p.t * 4);
        o.P (0x0d0f1e, x - 1, yy + 9, 3, 1);
    }
    const float bx = XA + D * .417f, by = y (.417f) - 5;                          // the bird, between two lanterns
    o.P (0xf3f0ff, bx - 2, by, 5, 4); o.P (0xf3f0ff, bx + 2, by - 2, 3, 3); o.P (0xff8a5c, bx + 5, by - 1); o.P (0x1b1836, bx + 3, by - 1);
    o.P (0xc9c2e6, bx - 4, by + (p.e > .3f ? -1 : 1), 3, 2);
}
static const uint32_t lit[] = { 0xff8a5c, 0xffd166, 0x7fd6cc, 0xe58fb4, 0x9db4ff, 0xfff6dc, 0xffe9b0 };
extern const Scene kLanternRope = { b, w, f, { 0, .5f, .95f }, .3f, lit, 7, 0 };
}
