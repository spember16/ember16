// SPDX-License-Identifier: MIT
// 6-OP FM 3: a robot. HARMONICS (the patch) = which chest lights are on, TIMBRE = sparks from its antenna, MORPH = bigger
// eyes.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x0e1f2c, 0x173a4a, 0x27606a, 0x4b8c83 }, 82, 0x101820);
    o.moon (214, 20, 7, 0xdff0e4, 0xb4d2c4);
    o.cloud (0x1f4c58, 20, 22, 42); o.cloud (0x1f4c58, 142, 14, 30); o.cloud (0x347478, 196, 47, 46);
    // the far city, then the near one with its lit windows; the middle stays low, behind the robot
    for (int i = 0; i < 18; ++i) { const int h = 18 + (int) (rn (i + 9) * 22); o.P (0x1f4a54, i * 15 - 4, 82 - h, 12, h); if (i % 4 == 1) o.P (0x1f4a54, i * 15 + 1, 76 - h, 1, 6); }
    for (int i = 0; i < 11; ++i)
    {
        const int x = i * 25 - 7, h = (i == 5 ? 12 : i == 4 || i == 6 ? 20 : 26 + (int) (rn (i + 31) * 17));
        o.P (0x0d1720, x, 84 - h, 18, h + 4); if (i % 3 == 0) o.P (0x0d1720, x + 4, 81 - h, 5, 3);
        for (int y = 87 - h; y < 80; y += 5) for (int q = 0; q < 4; ++q) if (rn (i * 17 + y + q * 5) > .62f) o.P (A8 (0xffd166, .3333f), x + 2 + q * 4, y, 2, 2);
    }
    o.P (0x18242e, 0, 84, W, 1); for (int i = 0; i < 16; ++i) o.P (0x1c2b36, i * 17 + 3, 89, 8, 1);
    for (int x : { 40, 216 }) { o.P (0x0a1118, x, 62, 2, 25); o.P (0x0a1118, x - 3, 61, 8, 1); o.P (0xffe9b0, x - 3, 62, 2, 1); o.P (0xffe9b0, x + 3, 62, 2, 1); o.disc (A8 (0xffe9b0, .1f), x + 1, 63, 8, 5); o.P (0x0a1118, x - 1, 86, 4, 2); }
}
static void w (Cv& o, const Pose& p) { for (int i = 0; i < 9; ++i) o.P (0xdfe7f2, md (p.now * .15f + i / 9.f, 1) * 264 - 4, 8 + rn (i + 12) * 36, 2, 1); }
static void f (Cv& o, const Pose& p)
{
    const float y = 16 - p.e * 3;
    const bool bl = md (p.now, 3) < .1f;
    o.at (52, 34);
    o.P (0x46566b, 62, y + 4, 32, 18); o.P (0x6d8199, 62, y + 4, 32, 2); o.P (0x101820, 66, y + 8, 24, 9);
    for (int q : { -1, 1 }) o.P (p.e > .05f ? 0x7fd6cc : 0x3c6f6c, 77 + q * 7 - 2 - (p.m > .5f ? 1 : 0), y + 10 + (bl ? 2 : 0) - (p.m > .75f && ! bl ? 1 : 0), 4 + (p.m > .5f ? 2 : 0), bl ? 1 : 3 + p.m * 3);
    o.P (0x7f93ab, 77, y - 3, 2, 7); o.disc (p.e > .2f ? 0xff8a5c : 0x7a4436, 78, y - 4, 2.4f, 2.4f);
    o.P (0x38465a, 66, 38, 24, 15); o.P (0x4f6178, 58, y + 26, 6, 3); o.P (0x4f6178, 92, y + 26, 6, 3); o.P (0x38465a, 74, y + 22, 8, 18);
    const int pat = (int) (p.h * 31.9f) + 1;
    for (int i = 0; i < 6; ++i) o.disc ((pat * 7 >> i & 1) && p.e > i * .09f ? LAN[i % 5] : 0x1d2835, 69.5f + (i % 3) * 8, 42 + (i > 2 ? 6 : 0), 2.3f, 2.3f);
    o.P (0x26303f, 68, 53, 8, 4); o.P (0x26303f, 80, 53, 8, 4);
    if (p.t > .05f && p.e > .1f) for (int k = 0; k < 1 + p.t * 5; ++k)
    {
        const float r = 8 + k * 7 + (1 - p.e) * 12, d = S (p.now * 8 + k) * 2;
        o.P (0xff8a5c, 78 + r, y - 5 + d, 3, 2); o.P (0xff8a5c, 76 - r, y - 5 - d, 3, 2);
    }
}
static const uint32_t lit[] = { 0xff8a5c, 0xffd166, 0x7fd6cc, 0xe58fb4, 0x9db4ff };
extern const Scene kRobot = { b, w, f, { 0, .5f, .95f }, .5f, lit, 5, 0 };
}
