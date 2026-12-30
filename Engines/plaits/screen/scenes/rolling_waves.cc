// SPDX-License-Identifier: MIT
// WAVETABLE: seven rows of waves, back to front, a boat on the row that plays. HARMONICS = which bank (family of waves),
// TIMBRE = which row, MORPH = the shape of the wave. One period per row is kept and only scrolled.
#include "../scene.h"
namespace nl
{
constexpr int R = 7, N = 256, CW = 3, COLS = (W + CW - 1) / CW;               // rows; samples a period; columns of 3 pixels
static int8_t shape[R][N];                                                      // F x 60: made again when the bank or MORPH changes
static int shapeKey = -1;
static float F (int bank, float u, float q)
{
    const float s = S (u * 2 * PI);
    switch (bank)
    {
        case 0: return mix (s, 1 - 2 * u, q);
        case 1: return (s + q * S (u * 6 * PI) * .7f + q * S (u * 10 * PI) * .35f) / (1 + q * .6f);
        case 2: return mix (s, u < .5f - q * .3f ? 1 : -.7f, .35f + q * .65f);
        default: return S (u * 2 * PI * (1 + rnd (q * 5))) * powf (1 - u, 1.2f) * 1.3f;
    }
}
static void makeShapes (int bank, float m)
{
    const int key = bank * 1024 + rnd (m * 1000);
    if (key == shapeKey) return;
    shapeKey = key;
    for (int r = 0; r < R; ++r) for (int i = 0; i < N; ++i) shape[r][i] = (int8_t) rnd (F (bank, (float) i / N, cl (m * .85f + r / 6.f * .15f)) * 90);
}
static void b (Cv& o)
{
    o.sky ({ 0x0e1433, 0x1d2758, 0x3a3f7d, 0x7a5a92 }, 46, 0x232f63);
    o.moon (202, 15, 8, 0xf4e3b4, 0xdcc795);
    // an island with two palms on the horizon, a far sail
    for (int x = 22; x < 74; ++x) { const float h = (1 - (x - 48.f) * (x - 48.f) / 676) * 7 + S (x * .6f) * .6f; if (h > 0) o.P (0x2c2f62, x, 40 - h, 1, h + 6); }
    for (int q : { 0, 1 }) { const int x = 42 + q * 11, t = 22 + q * 4; for (int j = t; j < 36; ++j) o.P (0x2c2f62, x + (j - t) * (q ? -.15f : .15f), j, 1, 1); for (int i = 0; i < 5; ++i) { o.P (0x2c2f62, x - i, t - 1 + i * i * .2f); o.P (0x2c2f62, x + i, t - 1 + i * i * .2f); if (i < 4) { o.P (0x2c2f62, x - i, t - i * .5f); o.P (0x2c2f62, x + i, t - i * .5f); } } }
    o.P (0x2c2f62, 156, 38, 8, 3); for (int j = 0; j < 7; ++j) o.P (0x9a86ac, 160, 31 + j, 1 + j * .6f, 1);
}
static void w (Cv& o, const Pose& p)
{
    static const uint8_t Y[5] = { 9, 17, 5, 20, 13 };
    for (int i = 0; i < 5; ++i) { const float x = md (i * 61 + p.now * (1.5f + i % 2), W + 40) - 36; o.P (0x2b3560, x, Y[i], 24, 2); o.P (0x2b3560, x + 5, Y[i] - 1, 12, 1); }
}
static void f (Cv& o, const Pose& p)
{
    static const uint32_t deep[R] = { 0x232f63, 0x22386f, 0x20437a, 0x1c4d82, 0x175686, 0x125a84, 0x0d5a7c },
                         crest[R] = { 0x4a578f, 0x4a669c, 0x4a78aa, 0x4a8bb5, 0x4c9dbd, 0x55b0c4, 0x66c4cc };
    const float sel = p.t * (R - 1); const int pick = rnd (sel);
    makeShapes (mini (3, (int) (p.h * 4)), p.m);
    static uint8_t top_[R][COLS], end_[R][COLS];                                // each row's surface, and where a nearer row hides it
    static float boatY;
    for (int r = 0; r < R; ++r)
    {
        const float z = r / 6.f, base = 43 + r * 6.2f + z * 4, k = N / (26 + z * 28), d = (r - sel) * 1.1f;
        // (the surfaces first: a column is then painted once, not seven times over)
        const float A = (1.3f + z * 2.7f) * (1 + expf (-d * d) * p.e * 1.5f) / 90, off = p.now * (3 + z * 7) + r * 9;
        auto Y = [&] (float x) { return base - shape[r][(int) ((x + off) * k) & (N - 1)] * A; };
        for (int i = 0; i < COLS; ++i) top_[r][i] = (uint8_t) mini (H, rnd (Y (i * CW)));
        if (r == pick) boatY = Y (125);
    }
    for (int i = 0; i < COLS; ++i) for (int r = R - 1, m = H; r >= 0; --r) { end_[r][i] = (uint8_t) m; m = mini (m, top_[r][i]); }
    for (int r = 0; r < R; ++r)
    {
        const float z = r / 6.f;
        const bool hi = r == pick;
        const uint32_t top = hi ? (p.e > .08f ? 0xfff6dc : 0xc9b98f) : crest[r];
        for (int i = 0; i < COLS; ++i)
        {
            const int x = i * CW, y = top_[r][i], n = end_[r][i] - y;
            if (n <= 0) continue;
            o.rect (deep[r], x, y, CW, n);
            o.rect (top, x, y, CW, 1);
            if (hi && p.e > .08f) o.rect (p.e > .4f ? 0x7fd6cc : 0x58a8b0, x, y + 1, CW, mini (n - 1, 1 + rnd (p.e * 2)));
        }
        if (hi)
        {
            const float y = boatY; const int bx = 122, s = z > .45f ? 1 : 0;
            o.P (0x7a5038, bx - 1, y - 2 - s, 9 + s * 3, 2 + s); o.P (0xc25b4e, bx - 1, y - 3 - s, 9 + s * 3, 1); o.P (0xe9dcc3, bx + 3 + s, y - 10 - s * 3, 1, 7 + s * 2);
            for (int j = 0; j < 5 + s * 2; ++j) o.P (0xfdf6dc, bx + 4 + s, y - 9 - s * 3 + j, 1 + j * .8f, 1);
            o.P (p.e > .08f ? 0xffd166 : 0x8a6a45, bx + 1, y - 5 - s, 2, 2);
        }
    }
}
static const uint32_t lit[] = { 0xfff6dc, 0x7fd6cc, 0x58a8b0, 0xffd166 };
extern const Scene kRollingWaves = { b, w, f, { 0, .5f, .95f }, .5f, lit, 4, 0 };
}
