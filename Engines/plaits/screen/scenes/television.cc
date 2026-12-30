// SPDX-License-Identifier: MIT
// NOISE: an old television left on at night. HARMONICS = the snow's colour (brown, pink, white), TIMBRE = how many specks, MORPH = bigger blocks.
#include "../scene.h"
namespace nl
{
static const int SX = 104, SY = 24, SW = 50, SH = 34;           // the tube
static void b (Cv& o)
{
    o.P (0x1c1930, 0, 0, W, 72); for (int x = 0; x < W; x += 13) o.P (0x211e38, x, 0, 6, 72);          // a papered wall
    o.P (0x2f2746, 0, 70, W, 2); o.P (0x120f20, 0, 72, W, H - 72); for (int i = 0; i < 9; ++i) o.P (0x1a162c, i * 31 - 6, 78 + (i * 7) % 13, 20, 1);
    o.P (0x3a3258, 18, 12, 46, 40); o.P (0x14183a, 20, 14, 42, 36); o.stars (48, 3, 0xd9cfe6, 0.0f);   // the window
    for (int i = 0; i < 9; ++i) o.P (0xd9cfe6, 23 + (i * 17) % 36, 17 + (i * 11) % 30); o.moon (50, 24, 4); o.P (0x3a3258, 40, 14, 2, 36); o.P (0x3a3258, 20, 31, 42, 2);
    o.P (0x3a3258, 196, 14, 2, 58); o.P (0x57431f, 187, 10, 20, 11); o.P (0x6b5427, 189, 8, 16, 3); o.P (0x3a3258, 190, 71, 14, 2);   // a lamp, off
    o.P (0x7a4a3c, 58, 72, 15, 12); o.P (0x935c49, 57, 70, 17, 3); o.P (0x5a352c, 58, 82, 15, 2);        // a plant in its pot
    for (int i = 0; i < 7; ++i) { const int l = i - 3, h = 20 - (l < 0 ? -l : l) * 4; for (int k = 0; k < h; ++k) o.P (i & 1 ? 0x3f6b5c : 0x2f5249, 65 + l * k * .22f + l, 70 - k, 2, 1); }
    for (int i = 0; i < 24; ++i) { o.P (i & 1 ? 0x4a2f4a : 0x2c3a5e, 98 + i * 3 - 4, 80, 3, 7); o.P (0x6b4a62, 98 + i * 3 - 4, 88, 1, 1); }   // a striped rug
    o.P (0x3d2c2a, 84, 66, 92, 4); o.P (0x2c1f20, 88, 70, 4, 14); o.P (0x2c1f20, 168, 70, 4, 14);     // the table
    o.P (0x6b4a34, 97, 18, 78, 47); o.P (0x84603f, 97, 18, 78, 2); o.P (0x4a3226, 97, 63, 78, 2); o.P (0x2a1d1c, 101, 21, 56, 40);
    o.P (0x141726, SX, SY, SW, SH); for (int y : { 28, 36 }) { o.disc (0x2a1d1c, 166, y, 3.4f, 3.4f); o.P (0xc9a36b, 166, y - 2, 1, 2); } for (int y = 44; y < 58; y += 3) o.P (0x4a3226, 161, y, 10, 1);
    for (int i = 0; i < 11; ++i) { o.P (0x8a8fa8, 134 - i, 17 - i); o.P (0x8a8fa8, 138 + i, 17 - i); } o.P (0xc4c8dc, 123, 6, 2, 2); o.P (0xc4c8dc, 148, 6, 2, 2);
}
static void f (Cv& o, const Pose& p)
{
    o.P (p.e > .05f ? 0x20243c : 0x141726, SX, SY, SW, SH);
    if (p.e > .05f)
    {
        const int s = p.m > .66f ? 4 : p.m > .33f ? 3 : 2; const uint32_t c = p.h < .33f ? 0xb98a5e : p.h < .7f ? 0xe5a5b8 : 0xf4f2ea, q = p.h < .33f ? 0x6d5038 : p.h < .7f ? 0x8d5f78 : 0x8d93b0;
        const uint32_t t = (uint32_t) (p.now * 24.0f) * 7919u; const float many = (.14f + .5f * p.t) * (.35f + .65f * p.e);
        for (int y = 0; y + s <= SH; y += s) for (int x = 0; x + s <= SW; x += s) { const float r = hash01 (t + (uint32_t) (y * 64 + x)); if (r < many) o.P (r < many * .5f ? c : q, SX + x, SY + y, s, s); }
        o.disc (A8 (c, p.e * .10f), SX + SW / 2, 78, 60, 7);                                              // its light on the floor
    }
    else o.P (0x8d93b0, SX + SW / 2, SY + SH / 2, 2, 1);                                                // the last dot
    for (int x : { SX, SX + SW - 1 }) { o.P (0x2a1d1c, x, SY, 1, 2); o.P (0x2a1d1c, x, SY + SH - 2, 1, 2); }
}
static const uint32_t lit[] = { 0xf4f2ea, 0xe5a5b8, 0xb98a5e };
extern const Scene kTelevision = { b, nullptr, f, { 0, .5f, .95f }, .5f, lit, 3, 0 };
}
