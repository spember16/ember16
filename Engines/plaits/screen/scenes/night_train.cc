// SPDX-License-Identifier: MIT
// 6-OP FM 2: a night train. HARMONICS (the patch) = its paint, TIMBRE = bigger, whiter windows, MORPH = the wheels turn
// faster.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x10182c, 0x1d2b4a, 0x314668, 0x516684 }, 74, 0x141a26);
    o.moon (34, 18, 6, 0xe8ecf4, 0xc2cad8);
    o.cloud (0x243354, 116, 22, 40); o.cloud (0x2a3c5e, 196, 34, 50); o.cloud (0x243354, 226, 14, 26);
    o.peaks (0x3a4f70, 74, 34, 46, 3, 0x8a9bb4); o.peaks (0x2a3a56, 75, 20, 31, 12);
    o.forest (0x18233a, 76, 9, 15, 8, 2); o.forest (0x0d1420, 82, 13, 22, 15, 30);
    // telegraph poles, their wire
    for (int i = 0; i < 4; ++i) { const int x = 24 + i * 72; o.P (0x0a0e18, x, 50, 2, 36); o.P (0x0a0e18, x - 4, 53, 10, 1); for (int k = 0; k < 72; ++k) o.P (0x0a0e18, x + k, 54 + S (k / 72.f * PI) * 5, 1, 1); }
    for (int k = 0; k < 24; ++k) o.P (0x0a0e18, k, 54 + S ((k + 48) / 72.f * PI) * 5, 1, 1);
    o.P (0x2a2230, 0, 85, W, 2); for (int x = 0; x < W; x += 6) o.P (0x3a2f3c, x, 87, 3, 2);
    for (int i = 0; i < 34; ++i) o.P (0x1d2433, i * 8 + rn (i) * 5, 90 + (i * 3) % 5, 3, 1);
}
static void w (Cv& o, const Pose& p)
{
    o.at (22, 38);
    for (int k = 0; k < 6; ++k) { const float a = md (p.now * .5f + k * .1667f, 1); o.disc (A8 (0xaeb8cc, .5f * (1 - a)), 36 + a * 34, 22 - a * 21, 2 + a * 7, 1.5f + a * 4); }
}
static void f (Cv& o, const Pose& p)
{
    static const uint32_t K[4] = { 0x7fd6cc, 0xff8a5c, 0x9db4ff, 0xe58fb4 };
    const uint32_t c = K[mini (3, (int) (p.h * 4))], win = p.e > .06f ? (p.t > .5f ? 0xfff6dc : 0xffd166) : 0x6b5a3f;
    const int bump = p.e > .4f ? rnd (p.now * 12) % 2 : 0;
    o.at (22, 38);
    for (int k = 0; k < 6; ++k)                                                  // six carriages: the train leaves the picture
    {
        const int x = 52 + k * 32, y = 30 - (k % 2 ? bump : 0);
        o.P (0x3b2333, x, y, 29, 14); o.P (0x5e2f3e, x, y, 29, 2); o.P (c, x, y + 11, 29, 1);
        for (int i = 0; i < 4; ++i) o.P (win, x + 2 + i * 7, y + 4, 5, 1 + p.t * 3 + 1);
        o.P (0x7f93ab, x + 29, y + 10, 3, 1);
    }
    o.P (0x26222e, 32, 29 - bump, 20, 15); o.P (0x3b3646, 34, 24, 4, 6); o.P (0x3b3646, 43, 22, 8, 8); o.P (c, 32, 40, 20, 1); o.P (0xfff6dc, 29, 34, 3, 3);
    if (p.e > .1f) for (int i = 0; i < 14; ++i) o.P (A8 (0xffe9b0, p.e * .4f * (1 - i / 14.f)), 28 - i * 3, 34 - i * .3f, 3, 3 + i * .7f);
    for (int i = 0; i < 23; ++i) { const int x = 36 + i * 9; o.disc (0x0b0d14, x, 45, 2.4f, 2.4f); o.P (0x7f93ab, x + (int) (p.now * 9 + i) % 2 - .5f, 45); }
    o.P (0x7f93ab, 36 + S (p.now * (6 + p.m * 9)) * 2, 45, 20, 1);
}
static const uint32_t lit[] = { 0xfff6dc, 0xffd166, 0xffe9b0 };
extern const Scene kNightTrain = { b, w, f, { 0, .5f, .95f }, .5f, lit, 3, 0 };
}
