// SPDX-License-Identifier: MIT
// SPEECH: a frog on a leaf. HARMONICS (the kind of voice) = where it looks, TIMBRE (the size of the speaker) = its
// size, MORPH (the vowel) = the mouth: wide and narrow, open and round.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x0f2a2b, 0x174341, 0x2b6656, 0x6d9464 }, 74, 0x0e2f38);
    o.moon (196, 19, 8, 0xeef0c8, 0xccd2a4);
    o.cloud (0x1f504a, 30, 18, 44); o.cloud (0x1f504a, 116, 13, 30); o.cloud (0x3d7760, 214, 40, 44);
    // the far shore: hills, round trees
    o.ridge (0x4a7a58, 74, 17, 31, 2);
    for (int i = 0; i < 24; ++i) { const float x = i * 11.6f, r = 4 + rn (i + 3) * 4; o.disc (0x285a48, x, 71 - r * .5f, r + 2, r); } o.P (0x285a48, 0, 70, W, 5);
    o.water (0x1c4a55, 75, 95, 48, 5, 2); o.P (0x184049, 0, 75, W, 1);
    for (int j = 0; j < 7; ++j) o.P (A8 (0xeef0c8, .3f - j * .03f), 192 + rn (j + 5) * 5, 76 + j * 2, 5 + rn (j) * 4, 1);
    // cat-tails left, grass right: once each; two small leaves, a flower
    for (int i = 0; i < 6; ++i) { const int x = 20 + i * 5 - (i % 2) * 2, t = 47 + (i * 7) % 13; o.P (0x0b1f1e, x, t, 1, 86 - t); o.P (0x7a5038, x - 1, t + 2, 3, 6); }
    for (int i = 0; i < 5; ++i) { const int x = 14 + i * 9; for (int j = 0; j < 14; ++j) o.P (0x14322c, x + j * (i % 2 ? .4f : -.35f), 86 - j, 1, 1); }
    for (int i = 0; i < 9; ++i) for (int j = 0, h = 14 + (i * 5) % 11; j < h; ++j) o.P (i % 3 ? 0x0b1f1e : 0x14322c, 228 + i * 3 + j * j * (i % 2 ? .02f : -.018f), 90 - j, 1, 1);
    o.disc (0x2f6b46, 60, 90, 11, 2); o.disc (0x3a7d4f, 200, 88, 13, 2); o.P (0xf2b8cc, 203, 84, 5, 2); o.P (0xfdf6dc, 204, 83, 3, 2); o.P (0xffd166, 205, 84);
    o.at (52, 36); o.disc (0x3a7d4f, 78, 50, 34, 4); o.disc (0x58a05e, 78, 49, 31, 3);
}
static void w (Cv& o, const Pose& p)
{
    o.water (0x24606b, 77, 94, 26, 4, 15, p.now);
    if (p.e > .12f) for (int k = 1; k < 5; ++k)
    {
        const float r = 24 + k * 13 + (1 - p.e) * 14;
        o.P (0xe8f3b8, 130 + r, 60 + S (k + p.now * 4) * 4, 2, 2); o.P (0xe8f3b8, 130 - r, 60 + C (k + p.now * 4) * 4, 2, 2);
    }
}
static void f (Cv& o, const Pose& p)
{
    const float s = .8f + p.t * .45f, a = p.e * (2 + p.m * 9), cx = 78, by = 48;
    const bool bl = md (p.now, 3) < .12f;
    o.at (52, 36);
    o.disc (0x7cc46a, cx, by - 9 * s, 19 * s, 11 * s + a * .3f); o.disc (0xa8dd86, cx, by - 5 * s, 12 * s, 7 * s);
    for (int q : { -1, 1 })
    {
        const float x = cx + q * 10 * s, y = by - 20 * s;
        o.disc (0x7cc46a, x, y, 5 * s, 5 * s); o.disc (0xfdf6dc, x, y, 3.2f * s, bl ? .7f : 3.2f * s);
        o.P (0x132322, x - 2 + p.h * 3, y - 1, 2, bl ? 1 : 3);
    }
    const float mw = (13 - p.m * 6) * s, my = by - 11 * s;
    if (a > 1) { o.disc (0x5b1f33, cx, my + a * .3f, mw, maxf (1.2f, a * .55f)); o.disc (0xe2738a, cx, my + a * .6f, mw * .55f, maxf (.8f, a * .22f)); }
    else o.P (0x2f5b3c, cx - mw, my, mw * 2, 1);
    o.P (0x5aa656, cx - 22 * s, by - 3, 9, 4); o.P (0x5aa656, cx + 22 * s - 9, by - 3, 9, 4);
}
static const uint32_t lit[] = { 0xfdf6dc, 0x5b1f33, 0xe2738a, 0xe8f3b8 };
extern const Scene kFrog = { b, w, f, { 0, .5f, .95f }, .5f, lit, 4, 0 };
}
