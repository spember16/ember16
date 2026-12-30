// SPDX-License-Identifier: MIT
// VIRTUAL ANALOG: two cats on a fence. HARMONICS (detune) = their tails drift apart, TIMBRE = wider notes in the air,
// MORPH = they open their mouths.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x191735, 0x33285a, 0x5b3f78, 0x94608a }, 78, 0x17152a);
    o.moon (206, 26, 11);
    o.cloud (0x3f3068, 24, 18, 40); o.cloud (0x3f3068, 112, 24, 34); o.cloud (0x6e4a84, 222, 48, 40); o.cloud (0x6e4a84, 40, 44, 46);
    // the roofs behind the fence
    for (int i = 0; i < 12; ++i) o.house (0x4a3568, 0x9a6a78, i * 24 - 12 + (int) (rn (i + 2) * 6), 82, 17, 6 + (int) (rn (i + 11) * 9), i * 7 + 2);
    // one bare tree at the left
    o.P (0x221a3c, 25, 38, 4, 50); for (int i = 0; i < 16; ++i) { o.P (0x221a3c, 25 - i * .9f, 52 - i, 2, 2); o.P (0x221a3c, 28 + i * .8f, 46 - i, 2, 2); if (i < 9) { o.P (0x221a3c, 14 - i, 41 - i * .3f, 1, 1); o.P (0x221a3c, 34 + i, 38 - i * .4f, 1, 1); o.P (0x221a3c, 26, 38 - i, 1, 1); } }
    for (int x = -3; x < W; x += 9) { o.P (0x1d1836, x, 72, 6, 23); o.P (0x1d1836, x + 1, 70, 4, 2); }
    o.P (0x262044, 0, 76, W, 2); o.P (0x262044, 0, 86, W, 2);
}
static void cat (Cv& o, const Pose& p, float x, uint32_t c, float d, float ph)
{
    const float h = p.e * 2, hx = x + d * 4;
    const int eye = md (p.now + x, 4) < .12f ? 1 : 2;
    o.disc (c, x, 33, 6, 5); o.P (c, mini ((int) x, (int) hx) - 2, 27 - h, 7, 5); o.disc (c, hx, 25 - h, 4.6f, 4); o.P (c, hx - 4, 20 - h, 2, 3); o.P (c, hx + 3, 20 - h, 2, 3);
    o.P (0xffd166, hx - 2, 24 - h, 1, eye); o.P (0xffd166, hx + 2, 24 - h, 1, eye);
    if (p.e > .35f) o.P (0xe2738a, hx - p.m * 1.4f, 26.6f - h, 1 + p.m * 2, 1 + p.m * 2.4f);
    for (int i = 0; i < 13; ++i) o.P (c, x - d * 6 + S (p.now * 5 * ph + i * .35f) * i * (.18f + p.e * .35f) - d * i * .12f, 36 + i, 2, 1);
}
static void f (Cv& o, const Pose& p)
{
    o.at (52, 34);
    cat (o, p, 50, 0x0a0814, 1, 1); cat (o, p, 106, 0x5c4e84, -1, 1 + p.h * .5f);
    if (p.e > .1f) for (int k = 0; k < 3; ++k)
    {
        const float r = (1 - p.e) * 16 + k * 5, w = 1 + p.t * 3;
        o.P (0xffd166, 64 + r * .6f, 18 - r * .7f, w, 2 + p.t); o.P (0xe58fb4, 91 - r * .6f, 18 - r * .7f, w, 2 + p.t);
    }
}
static const uint32_t lit[] = { 0xffd166, 0xe58fb4, 0xe2738a };
extern const Scene kTwoCats = { b, nullptr, f, { 0, .5f, .95f }, .5f, lit, 3, 0 };
}
