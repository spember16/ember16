// SPDX-License-Identifier: MIT
// WAVE TERRAIN: a will-o'-the-wisp circles over hills. HARMONICS = which terrain, TIMBRE = the size of its path, MORPH =
// where the path is.
#include "../scene.h"
namespace nl
{
constexpr int ROWS = 6;
static float surface (float x, float z, float h6, float h4) { return 62 + z * z * 26 + S ((x + z * 65) * .07f + h6) * C (z * 4 + h4) * 5 * (.5f + z * .8f); }
static void b (Cv& o)
{
    o.sky ({ 0x1a1236, 0x38205a, 0x6b3373, 0xc0607a }, 60, 0x1d1730);
    o.moon (218, 19, 8, 0xf4d9c4, 0xdcb49f);
    o.cloud (0x43265f, 28, 20, 42); o.cloud (0x4a2963, 124, 27, 36); o.cloud (0x7d3d76, 206, 42, 50); o.cloud (0x7d3d76, 60, 44, 34);
    o.peaks (0x5a2f66, 61, 22, 40, 7); o.peaks (0x3f2858, 61, 15, 27, 40); o.ridge (0x2f2450, 62, 9, 17, 2);
}
static void f (Cv& o, const Pose& p)
{
    static const uint32_t K[ROWS] = { 0x3a2c62, 0x4a3478, 0x6b3f86, 0x8d4b8c, 0xb85f8c, 0xe58fb4 };
    static uint8_t top_[ROWS][W / 2]; static float made = -1;                      // the terrain: made again when HARMONICS changes
    const float h6 = p.h * 6, h4 = p.h * 4;
    if (p.h != made) { made = p.h; for (int r = 0; r < ROWS; ++r) for (int i = 0; i < W / 2; ++i) top_[r][i] = (uint8_t) rnd (surface (i * 2, r / 5.f, h6, h4)); }
    for (int r = 0; r < ROWS; ++r) for (int i = 0; i < W / 2;)                        // runs of the same height: one line
    {
        int e = i + 1; while (e < W / 2 && top_[r][e] == top_[r][i]) ++e;
        o.rect (K[r], i * 2, top_[r][i], (e - i) * 2, 1); i = e;
    }
    const float R = 7 + p.t * 50, cx = 130 + (p.m - .5f) * 100;
    for (int k = 0; k < 26; ++k)
    {
        const float a = p.now * 5 - k * .13f, z = .5f + S (a) * .42f, x = cx + C (a) * R, y = surface (x, z, h6, h4) - 1;
        if (k == 0)
        {
            const float g = 1.8f + p.e * 2;
            o.disc (A8 (0xffd166, .15f + p.e * .25f), x, y - 2, g + 3, g + 3); o.disc (p.e > .05f ? 0xfff6dc : 0xb9a58a, x, y - 2, g, g);
        }
        else o.P (A8 (0xffd166, (.25f + p.e * .7f) * (1 - k / 26.f)), x, y - (k < 8 ? 1 : 0), k < 12 ? 2 : 1, k < 8 ? 2 : 1);
    }
}
static const uint32_t lit[] = { 0xfff6dc, 0xffd166 };
extern const Scene kWisp = { b, nullptr, f, { 0, .5f, .95f }, .5f, lit, 2, 0 };
}
