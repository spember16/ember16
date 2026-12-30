// SPDX-License-Identifier: MIT
// CHIPTUNE: a little invader hops over four blocks. HARMONICS = which chord (the heights), TIMBRE (the arpeggio) = up, down
// or crossing, MORPH (pulse shape) = it waves its arms.
#include "../scene.h"
namespace nl
{
static const uint8_t B[6] = { 0x36, 0x7f, 0x5d, 0x7f, 0x22, 0x63 };              // the far fleet's, 7 columns
static const uint16_t HERO[2][8] = {                                            // the hopper, 11 columns: arms down, arms up
    { 0x104, 0x088, 0x1fc, 0x376, 0x7ff, 0x5fd, 0x505, 0x0d8 }, { 0x104, 0x489, 0x5fd, 0x777, 0x7ff, 0x3fe, 0x104, 0x202 } };
static void b (Cv& o)
{
    o.P (0x0a0a18, 0, 0, W, H);
    o.stars (74, 40, 0x9db4ff, .6f);
    // a far fleet, two stepped hills of blocks, a ladder and a flag at the sides
    for (int r = 0; r < 3; ++r) for (int i = 0; i < 9; ++i) for (int j = 0; j < 6; ++j) for (int q = 0; q < 7; ++q)
        if (B[j] >> (6 - q) & 1) o.P (r == 0 ? 0x2a2456 : r == 1 ? 0x241f4b : 0x1f1b40, 55 + i * 17 + q, 8 + r * 10 + j);
    for (int k = 0; k < 5; ++k) { o.P (0x1c1840, 0, 84 - k * 7, 44 - k * 9, 7); o.P (0x2a2458, 0, 84 - k * 7, 44 - k * 9, 1); o.P (0x1c1840, 216 + k * 9, 84 - k * 7, 44 - k * 9, 7); o.P (0x2a2458, 216 + k * 9, 84 - k * 7, 44 - k * 9, 1); }
    for (int k = 0; k < 5; ++k) for (int x = 4 + (k % 2) * 4; x < 42 - k * 9; x += 8) { o.P (0x141130, x, 85 - k * 7, 1, 6); o.P (0x141130, W - 1 - x, 85 - k * 7, 1, 6); }
    o.P (0x57409c, 251, 36, 1, 20); for (int j = 0; j < 5; ++j) o.P (0xc25b7a, 244 + j, 37 + j, 7 - j, 1);
    for (int x = 0; x < W; x += 8) { o.P (0x3b2a6b, x, 86, 7, 2); o.P (0x57409c, x, 86, 7, 1); o.P (0x2a1d50, x - 4, 89, 7, 3); o.P (0x221843, x, 93, 7, 2); }
}
static void f (Cv& o, const Pose& p)
{
    static const uint8_t ORD[3][4] = { { 0, 1, 2, 3 }, { 3, 2, 1, 0 }, { 0, 2, 1, 3 } };
    int c[4]; chordOf (p.h, 0, c);
    const int st = (int) (p.age * 9), n = p.e > .06f ? ORD[mini (2, (int) (p.t * 3))][st % 4] : -1;
    for (int k = 0; k < 4; ++k)
    {
        const float x = 64 + k * 38, y = 80 - c[k] * 1.6f;
        o.P (n == k ? WIN[k] : 0x33335c, x, y, 18, 3); o.P (n == k ? 0xfff6dc : 0x44447a, x, y, 18, 1);
    }
    const int k = n < 0 ? 0 : n;
    const float x = 67.5f + k * 38, y = 80 - c[k] * 1.6f - 8 - (n < 0 ? 0 : S (md (p.age * 9, 1) * PI) * 3);
    const uint16_t* hero = HERO[n >= 0 && p.m > .5f && (p.m < .8f ? st % 2 == 1 : true) ? 1 : 0];
    for (int j = 0; j < 8; ++j) for (int i = 0; i < 11; ++i) if (hero[j] >> (10 - i) & 1) o.P (0x8ee59a, x + i, y + j);
    for (int i = 0; i < 5; ++i) o.P (i / 5.f < p.e ? 0xff8a5c : 0x33335c, 6 + i * 5, 6, 4, 3);
}
static const uint32_t lit[] = { 0xffd166, 0xff8a5c, 0x7fd6cc, 0xe58fb4, 0xfff6dc, 0x8ee59a };
extern const Scene kBlockHopper = { b, nullptr, f, { 0, .5f, .95f }, .5f, lit, 6, 0 };
}
