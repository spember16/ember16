// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// ELEMENTS' scenes, one per material (approved by the user 2026-12-23: ember16-mallets/art) and one for the talking drum (adire cloth, 2026-12-24): a spider on her web harp, a hedgehog
// on tree stumps, icicles and a penguin, a temple bell in the snow, the moon's rabbit on a drum. PLAITS' screen driver
// (Engines/plaits/screen/plaits_screen.cc) runs them: "model" is the PRESET, h = GEOMETRY, t = HARDNESS, m = BRIGHTNESS, d = DAMPING.
#include "draw.h"
int elementsSceneOf (int preset);
float elementsSqueeze();                                  // how tight the shown drum is: 0 .. 12 = all the way (RANGE)

namespace els
{
// ---- STRING: the web is the harp; a note plucks one thread, the dew lights up ---------------------------------------------------
namespace web
{
static Hits hits;
static void b (Cv& o)
{
    hits.reset();
    dithered (o, { 0x0b1026, 0x141a3d, 0x1f2a57, 0x2b4170, 0x3a5c80 }, H); o.stars (56, 11, 0xe9e2ff);
    glow (o, 0x6d86a4, 130, 42, 39, .55f); o.disc (0xe8ecd0, 130, 42, 30, 30); o.disc (0xcdd3b4, 119, 36, 6, 6); o.disc (0xcdd3b4, 139, 52, 8, 8); o.disc (0xcdd3b4, 134, 27, 4, 4);
    ground (o, 0x101830, 81, 3, .05f, 0);
    for (int q = 0; q < 2; ++q)
    {
        const float x = q ? 242.0f : 18.0f, s = q ? -1.0f : 1.0f;
        for (int y = 0; y < H; ++y) { const float w = 4 + (float) rnd (S ((float) y * .13f) + (float) y / 26); o.P (0x080b18, x - w / 2 - s * 2, (float) y, w, 1); }
        static const int at[4][2] = { { 14, 46 }, { 30, 40 }, { 58, 30 }, { 74, 22 } };
        for (int k = 0; k < 4; ++k)
        {
            float px = x, py = (float) at[k][0];
            for (int i = 0; i < at[k][1]; ++i) { px += s; py += (k < 2 ? -.35f : .3f) * S ((float) i * .12f + (float) k); o.P (0x080b18, px, py, 1, i < at[k][1] / 2 ? 2 : 1); if (i % 9 == 5) line (o, 0x080b18, px, py, px + s * 5, py - (k < 2 ? 5 : -5)); }
        }
    }
    ground (o, 0x080b18, 90, 2, .09f, 2);
}
static void f (Cv& o, const Pose& p)
{
    hits.tick (p);
    constexpr int N = 12; const float cx = 130, cy = 42, a = p.e; const int sp = p.key < 0 ? 0 : p.key % N;
    static const uint32_t dew[5] = { 0xffd36b, 0xff8f6b, 0x7be0cf, 0xa9b8ff, 0xff9ed0 };
    float X[N][8], Y[N][8];                                      // radius 0, 8, .. 56
    for (int i = 0; i < N; ++i)
    {
        const float an = (float) i / N * 2 * PI + .1f, c = C (an) * 1.55f, s = S (an) * .92f;
        for (int k = 0; k < 8; ++k) { const float r = (float) k * 8, w = a < .02f ? 0 : a * 4 * S (p.age * 34 - r * .16f + (float) i * .5f) * S (minf (1, r / 46) * 3.14f); X[i][k] = cx + r * c + w * .35f; Y[i][k] = cy + r * s + w; }
    }
    for (int i = 0; i < N; ++i) for (int k = 0; k < 7; ++k) line (o, i == sp && a > .08f ? 0xfff2c0 : 0xb9c7de, X[i][k], Y[i][k], X[i][k + 1], Y[i][k + 1]);
    for (int k = 1; k < 7; ++k) for (int i = 0; i < N; ++i)
    {
        const int j = (i + 1) % N; const float mx = (X[i][k] + X[j][k]) * .5f, my = (Y[i][k] + Y[j][k]) * .5f, qx = mx - (mx - cx) * .06f, qy = my - (my - cy) * .06f; const uint32_t c = k > 3 ? 0x8fa3c4 : 0x7084a8;
        line (o, c, X[i][k], Y[i][k], qx, qy); line (o, c, qx, qy, X[j][k], Y[j][k]);
    }
    const int lit = 2 + (int) (p.m * 3.99f);                      // BRIGHTNESS: how far round the dew lights
    for (int i = 0; i < N; ++i) for (int k = 2; k <= 6; k += 2)
    {
        const int near = mini ((i - sp + N) % N, (sp - i + N) % N); const float g = near > lit ? 0 : maxf (0, a * 1.3f - (float) near * .16f); const uint32_t c = dew[(i + k) % 5];
        glow (o, c, X[i][k], Y[i][k], 5, g); o.P (g > .12f ? 0xfffbe8 : c, X[i][k], Y[i][k], 2, 2);
    }
    const float x = X[sp][4], y = Y[sp][4];                       // the spider sits on the thread that was played
    o.P (0x1a1020, x - 2, y - 2, 5, 4); o.P (0x1a1020, x - 1, y - 4, 3, 2); o.P (0xff6b6b, x - 1, y - 3); o.P (0xff6b6b, x + 1, y - 3);
    for (int q = 0; q < 4; ++q) { const float u = S (p.age * 9 + (float) q) * (a > .1f ? 1 : 0), fq = (float) q; line (o, 0x1a1020, x - 2, y - 1 + fq * .7f, x - 6, y - 4 + fq * 2.4f + u); line (o, 0x1a1020, x + 2, y - 1 + fq * .7f, x + 6, y - 4 + fq * 2.4f - u); }
}
static const uint32_t lit[] = { 0xfff2c0, 0xffd36b, 0xff8f6b, 0x7be0cf, 0xa9b8ff, 0xff9ed0 };
}
// ---- WOOD: eight stumps, eight notes -------------------------------------------------------------------------------------------
namespace wood
{
static Hits hits; static float glowing[8];
static float X (int i) { return 25 + (float) i * 30; }
static float Y (int i) { static const float d[8] = { 8, 2, 5, -3, 4, -1, 6, 0 }; return 61 + d[i]; }
static int stump (int key) { return key < 0 ? 0 : key % 8; }
static void b (Cv& o)
{
    hits.reset(); for (float& g : glowing) g = 0;
    dithered (o, { 0x1c1030, 0x3a1c44, 0x6b2f4c, 0xa84e48, 0xd9824a }, 74); o.stars (32, 23, 0xffe8c8);
    glow (o, 0xa85a50, 206, 20, 18, .55f); o.disc (0xffe9b0, 206, 20, 9, 9); o.disc (0xefcf8c, 203, 18, 2, 2); o.disc (0xefcf8c, 209, 23, 2, 2);
    ground (o, 0x5c2a40, 58, 5, .035f, 0); ground (o, 0x3c1c34, 68, 4, .06f, 2); o.forest (0x24122a, 80, 16, 34, 10, 5);
    o.P (0x1a0d1f, 0, 80, W, 15); for (int i = 0; i < 90; ++i) o.P (rn (i + 40) > .5f ? 0x2c1733 : 0x3a1f36, rn (i) * W, 81 + rn (i + 90) * 13, 1, rn (i + 7) > .6f ? 2 : 1);
    for (int i = 0; i < 8; ++i)
    {
        const float x = X (i), y = Y (i), w = (float) (10 - (i >> 2));
        o.P (0x4a2a2a, x - w, y, 2 * w + 1, 86 - y); for (float q = -w + 2; q < w; q += 4) o.P (0x38201f, x + q, y + 4, 1, 80 - y); o.P (0x38201f, x - w - 2, 84, 2 * w + 5, 3);
        o.disc (0xb9784a, x, y, w, 3); o.disc (0xd29a63, x, y, w - 3, 2); o.disc (0xb9784a, x, y, w - 7, 1);
    }
}
static void f (Cv& o, const Pose& p)
{
    const float dt = hits.tick (p); const int to = stump (hits.key[0]), from = hits.key[1] < 0 ? to : stump (hits.key[1]);
    for (float& g : glowing) g = g < .04f || Hits::calm (p) ? 0 : g * expf (-dt * 2.2f);
    if (p.e > glowing[to]) glowing[to] = p.e;
    if (p.e <= 0) for (float& g : glowing) g = 0;
    for (int i = 0; i < 8; ++i)
    {
        const float k = cl (glowing[i]); if (k <= .04f) continue;
        const float x = X (i), y = Y (i) + (k > .7f ? 2 : 0), w = (float) (10 - (i >> 2));
        glow (o, 0xffb45c, x, y, 18, k * .8f); if (y > Y (i)) o.P (0x4a2a2a, x - w, y - 4, 2 * w + 1, 2);
        o.disc (mc (0xb9784a, 0xffe0a0, k), x, y, w, 3); o.disc (mc (0xd29a63, 0xfff4cf, k), x, y, w - 3, 2); o.disc (mc (0xb9784a, 0xffd27a, k), x, y, w - 7, 1);
    }
    for (int h = 0; h < Hits::N; ++h) if (hits.age[h] < 1.7f && p.e > 0)             // fireflies out of the stump
        for (int q = 0; q < 2 + (int) (p.t * 3.99f); ++q)
        { const float t = hits.age[h], z = rn (q * 7 + hits.key[h]); o.P (t < 1 ? 0xffe07a : 0xc87a4a, X (stump (hits.key[h])) + z * 14 - 7 + 3 * S (z * 6 + t * 3), Y (stump (hits.key[h])) - t * (11 + 10 * rn (q + 31))); }
    static const char* const hog[8] = { "...3.3.3....", ".33232323...", "3232323232..", "32323232311.", "323232321101", "232323211112", ".3232311112.", "..44...44..." };
    static const uint32_t hc[5] = { 0xf0c89a, 0x5d3b34, 0x8a5a44, 0xc98a62, 0x140a14 };
    const float u = minf (1, p.age * 7), x = X (from) + (X (to) - X (from)) * u, y = Y (from) + (Y (to) - Y (from)) * u - 62 * u * (1 - u) - 3 - (from == to && p.age < .3f ? 5 * S (p.age / .3f * PI) : 0);
    sprite (o, rnd (x) - 6, rnd (y) - 5, hog, 8, "12340", hc, to < from);
}
static const uint32_t lit[] = { 0xffb45c, 0xffe07a };
}
// ---- GLASS: icicles ring one by one, a penguin listens ----------------------------------------------------------------------------
namespace glass
{
static Hits hits; static float ringing[11];
static float topOf (int i) { const float e = fabsf (30 + (float) i * 20 - 130) / 130; return 9 + e * e * e * 66; }
static float longOf (int i) { static const float l[11] = { 6, 14, 2, 18, 10, 24, 8, 16, 4, 12, 6 }; const float e = fabsf (30 + (float) i * 20 - 130) / 130; return 20 + l[i] * (1 - e * .55f); }
static void icicle (Cv& o, int i, float k, float sw)
{
    const float x = 30 + (float) i * 20 + sw, top = topOf (i), l = longOf (i); const uint32_t c = mc (0x5fa9c4, 0xe9ffff, k), h = mc (0x8fd0e2, 0xffffff, k);
    for (float y = 0; y < l; ++y) { const float w = (float) rnd (4 * (1 - y / l)); o.P (c, x - w, top + y, 2 * w + 1, 1); o.P (h, x - w, top + y, maxf (1, w), 1); }
    o.P (0xffffff, x, top + l);
}
static void b (Cv& o)
{
    hits.reset(); for (float& g : ringing) g = 0;
    dithered (o, { 0x06142a, 0x0a2440, 0x0e3a56, 0x145468 }, 80); o.stars (54, 37, 0xdffaff, .7f); ground (o, 0x0c2c44, 70, 7, .045f, 1); ground (o, 0x123c54, 78, 4, .08f, 3);
    for (int x = 0; x < W; ++x) { const float e = fabsf ((float) x - 130) / 130, y = 10 + (float) rnd (3 * S ((float) x * .2f) + 2 * S ((float) x * .47f)) + e * e * e * 70; o.P (0x050c1a, (float) x, 0, 1, y); o.P (0x1d4a66, (float) x, y); }
    o.P (0xcfeaf2, 0, 83, W, 12); for (int x = 0; x < W; ++x) o.P (0xe8f8fb, (float) x, 81 + (float) rnd (1.5f * S ((float) x * .07f)), 1, 3); for (int i = 0; i < 70; ++i) o.P (0xa5cfdf, rn (i) * W, 85 + rn (i + 80) * 9);
    for (int i = 0; i < 11; ++i) icicle (o, i, 0, 0);
}
static void w (Cv& o, const Pose& p)                              // the northern light
{
    for (int x = 50; x < 212; ++x)
    {
        const float fx = (float) x, y = 34 + 8 * S (fx * .045f + p.now * .5f) + 4 * S (fx * .11f - p.now * .8f), h = 14 + 7 * S (fx * .07f + p.now * .3f), k = .35f + .4f * minf (1, p.e);
        for (int q = 0; (float) q < h; ++q) { const int yy = rnd (y) - q; if (bay (x, yy) < (1 - (float) q / h) * k) dot (o, (float) q < h * .45f ? 0x5fe8b0 : 0x8a7bf0, x, yy); }
    }
}
static void f (Cv& o, const Pose& p)
{
    const float dt = hits.tick (p); const int at = p.key < 0 ? 5 : (p.key * 5) % 11;
    for (float& g : ringing) g = g < .04f || Hits::calm (p) ? 0 : g * expf (-dt * (2.6f - p.d * 1.8f));
    if (p.e > ringing[at]) ringing[at] = p.e;
    if (p.e <= 0) for (float& g : ringing) g = 0;
    for (int i = 0; i < 11; ++i) { const float k = cl (ringing[i]); if (k > .04f) glow (o, 0x9ff4ff, 30 + (float) i * 20, topOf (i) + longOf (i) * .7f, 17, k * .9f); icicle (o, i, k, k > .05f ? (float) rnd (S (p.now * 40) * k) : 0); }
    for (int h = 0; h < Hits::N; ++h) if (hits.age[h] < 1.6f && p.e > 0)
        for (int q = 0; q < 3 + (int) (p.t * 6.99f); ++q)
        { const float t = hits.age[h], z = rn (q * 5 + hits.key[h]), y = 40 + t * (12 + 24 * t); if (y < 82) o.P (t < .8f ? 0xffffff : 0x8fe6f5, 30 + (float) ((hits.key[h] * 5) % 11) * 20 + z * 8 - 4 + (rn (q + 60) * 20 - 10) * t, y); }
    static const char* const pen[13] = { "...0000000...", "..000000000..", "..011000110..", "..012000210..", "..000333000..", "..441444144..", ".00111111100.", "0001111111000", "0001111111000", "0001111111000", ".00111111100.", "..001111100..", "...33...33..." };
    static const uint32_t pc[5] = { 0x22304f, 0xf4fbff, 0x05070f, 0xffab4a, 0xe2574a };
    sprite (o, 124, 66 - (p.age < .12f && p.e > .5f ? 1 : 0), pen, 13, "01234", pc, at < 5);
}
static const uint32_t lit[] = { 0x9ff4ff, 0xe9ffff };
}
// ---- METAL: a temple bell in the snow; the cat does not care ----------------------------------------------------------------------
namespace metal
{
static Hits hits; static float strength[Hits::N];
static void b (Cv& o)
{
    hits.reset();
    dithered (o, { 0x0c0a22, 0x1b1440, 0x2f2160, 0x4b357c, 0x6b5294 }, H); o.stars (50, 51); glow (o, 0x5c4a88, 42, 22, 20, .55f); o.disc (0xf4eccf, 42, 22, 11, 11); o.disc (0xdcd2ac, 38, 20, 2, 2); o.disc (0xdcd2ac, 45, 26, 3, 3);
    ground (o, 0x2a1f52, 74, 7, .03f, 1); ground (o, 0x1d1540, 82, 4, .05f, 3); o.forest (0x120d2c, 86, 14, 30, 17, 9);
    o.P (0xddd8f0, 0, 86, W, 9); for (int x = 0; x < W; ++x) o.P (0xeeeafa, (float) x, 84 + (float) rnd (S ((float) x * .09f) * 1.4f), 1, 3);
    for (int x : { 84, 171 }) { o.P (0x3a1522, (float) x, 34, 5, 54); o.P (0x5c2432, (float) x, 34, 2, 54); }
    o.P (0x4a1c2a, 80, 40, 100, 4);
    for (int y = 0; y < 16; ++y) { const float w = 30 + (float) y * 2.6f + (y > 11 ? (float) (y - 11) * 3 : 0); o.P (y > 13 ? 0x120d2c : 0x241a44, 130 - w, 20 + (float) y, 2 * w, 1); }
    for (int y = 0; y < 5; ++y) { const float w = 28 + (float) y * 3; o.P (0xeeeafa, 130 - w, 16 + (float) y, 2 * w, 1); }
    o.P (0xeeeafa, 66, 33, 9, 2); o.P (0xeeeafa, 185, 33, 9, 2);
}
static void w (Cv& o, const Pose& p)                              // the sound runs out over the snow and pushes it away
{
    hits.tick (p);
    for (int h = Hits::N - 1; h >= 0; --h)
    {
        const float r = 4 + hits.age[h] * 88; if (r > 150 || p.e <= 0) continue;
        ring (o, 0xffd98a, 130, 62, r, r * .72f, (1 - r / 150) * (.45f + p.m * .5f)); if (r > 8) ring (o, 0xc98a5a, 130, 62, r - 3, (r - 3) * .72f, .5f * (1 - r / 150));
    }
    for (int i = 0; i < 80; ++i)
    {
        const float z = .5f + rn (i + 11), x0 = rn (i) * W + 4 * S (p.now + z * 9), y0 = md (rn (i + 100) * 84 + p.now * 9 * z, 84); float x = x0, y = y0;
        for (int h = 0; h < Hits::N; ++h)
        {
            const float r = 4 + hits.age[h] * 88; if (r > 190 || p.e <= 0) continue;
            const float dx = x0 - 130, dy = (y0 - 62) * 1.39f, d = sqrtf (dx * dx + dy * dy) + 1, k = r - d; if (k < 0) continue;
            const float push = 9 * minf (1, k * .1f) * expf (-k * .012f) * maxf (0, 1 - d / 170); x += dx / d * push; y += dy / d * push * .7f;
        }
        if (y < 85) o.P (z > 1 ? 0xffffff : 0xb8aede, md (x, W), y);
    }
}
static void f (Cv& o, const Pose& p)
{
    const float a = p.e, sw = (float) rnd (2.4f * a * S (p.age * 7)), cx = 130 + sw;
    glow (o, 0xd98f4a, cx, 60, 32, a > .1f ? a * .6f : 0); o.P (0xc9a24a, 130, 44, 1, 3);
    const uint32_t c1 = mc (0x7a5a34, 0xd9a860, minf (1, a)), c2 = mc (0xb98f52, 0xfff0c0, minf (1, a));
    for (int y = 0; y < 29; ++y)
    {
        const float q = (float) y / 28, hw = (float) rnd (y < 5 ? 7 + (float) y * 1.3f : 13 + q * q * 5 + (y > 25 ? 1 : 0)), yy = 46 + (float) y;
        o.P (c1, cx - hw, yy, 2 * hw + 1, 1); o.P (c2, cx - hw + 2, yy, 3, 1); o.P (0x4e3722, cx + hw - 3, yy, 3, 1); if (y == 9 || y == 20) o.P (0x4e3722, cx - hw, yy, 2 * hw + 1, 1);
    }
    o.disc (mc (0xc9a24a, 0xffffff, a), cx, 64, 3, 3);
    const float st = p.age < 2 ? expf (-p.age * 3.6f) : 0, bx = 164 + (float) rnd (14 * (1 - st));          // the beam that strikes it
    o.P (0x8a5a3a, bx - 12, 62, 26, 5); o.P (0xc98a62, bx - 12, 62, 2, 5); line (o, 0x5c4a3a, bx - 4, 62, bx - 1, 44); line (o, 0x5c4a3a, bx + 9, 62, bx + 6, 44);
    static const char* const awake[7] = { "0..0.......", "0000.....0.", "0101......0", "0020000...0", "00000020.00", ".020000000.", "..00.0020.." }; static const char* const asleep[7] = { "...........", "0000.....0.", "0101......0", "0020000...0", "00000020.00", ".020000000.", "..00.0020.." };
    const bool e = a > .45f; const uint32_t cc[3] = { 0xe08a3c, e ? 0xfff6a0u : 0x5a2c10u, 0xf6c08a }; sprite (o, 140, 10, e ? awake : asleep, 7, "012", cc, false);
}
static const uint32_t lit[] = { 0xd98f4a, 0xffd98a };
}
// ---- SKIN: the rabbit from the moon on the big drum --------------------------------------------------------------------------------
namespace skin
{
static Hits hits;
static void b (Cv& o)
{
    hits.reset();
    dithered (o, { 0x1a0714, 0x3a0d1e, 0x661a26, 0x9a3329, 0xc9582f }, H); o.stars (28, 71, 0xffd9b8); glow (o, 0xe0703a, 130, 38, 46, .6f); o.disc (0xf6c25c, 130, 38, 31, 31); o.disc (0xe3a544, 118, 30, 6, 6); o.disc (0xe3a544, 144, 46, 8, 8); o.disc (0xe3a544, 136, 22, 4, 4);
    ground (o, 0x3a0f1c, 82, 3, .05f, 1); ground (o, 0x1d0810, 89, 2, .1f, 3);
    for (int y = 0; y < 22; ++y) { const float w = 40 + (float) rnd (6 * S ((float) y / 21 * 3.14f)), yy = 68 + (float) y; o.P (0x7c2222, 130 - w, yy, 2 * w + 1, 1); o.P (0xa83a2e, 134 - w, yy, 6, 1); o.P (0x4e1418, 122 + w, yy, 8, 1); }
    for (int i = -38; i <= 38; i += 7) { o.P (0xf0c060, 130 + (float) i, 72, 2, 2); o.P (0xf0c060, 130 + (float) i, 86, 2, 2); }
    o.disc (0x3a1014, 130, 68, 41, 6); o.P (0x2a0c12, 96, 90, 5, 5); o.P (0x2a0c12, 159, 90, 5, 5);
}
static void lanterns (Cv& o, const Pose& p)
{
    static const float X[4] = { 20, 52, 208, 240 };
    for (int i = 0; i < 4; ++i)
    {
        const float y = 26 + (float) (i % 2) * 9 + (float) rnd (1.5f * S (p.now * 1.3f + (float) i)), x = X[i], k = minf (1, p.e);
        line (o, 0x1d0810, x, 0, x, y - 6); glow (o, 0xff9a4a, x, y, 14, .45f + .5f * k); o.disc (mc (0xd9452f, 0xffb45c, k), x, y, 6, 7); o.P (0x1d0810, x - 3, y - 8, 7, 1); o.P (0x1d0810, x - 3, y + 8, 7, 1); o.P (0xffe6a0, x - 1, y - 3, 2, 7);
    }
}
static void f (Cv& o, const Pose& p)
{
    hits.tick (p); const float a = minf (1, p.e), sq = (float) rnd (3 * a);
    o.disc (mc (0xe9d6b0, 0xffffff, a), 130, 67 + sq, 39, 5); o.disc (mc (0xc9a27a, 0xffb45c, a), 130, 67 + sq, 12 + p.m * 8, 2);
    for (int h = 0; h < Hits::N; ++h) if (hits.age[h] < .9f && p.e > 0)
        for (int q = 0; q < 6 + (int) (p.t * 9.99f); ++q) { const float t = hits.age[h]; o.P (t < .45f ? 0xffe6a0 : 0xd9824a, 130 + (rn (q + hits.key[h]) - .5f) * 70 + (rn (q + 50) - .5f) * 50 * t, 64 - 22 * t * (1 - t * .5f)); }
    static const char* const up[15] = { "..11...11....", "..12...12....", "..12...12....", "..11...11....", "..1111111....", ".111111111...", ".101111011...", ".113111311...", "..1111111....", "1111111111...", "1111111111.11", "..11111111.11", "..1111111....", "..11...11....", ".11.....11..." };
    static const char* const sit[14] = { "11.......11..", ".12.....12...", "..12...12....", "..11...11....", "..1111111....", ".111111111...", ".101111011...", ".113111311...", "..1111111....", ".111111111...", ".1111111111..", ".11111111111.", ".1111111111..", "..111...111.." };
    static const uint32_t rc[4] = { 0x3a0f1c, 0xfff6ea, 0xffb0a8, 0xff9a9a };
    const float u = minf (1, p.age * 2.6f), jump = u < 1 ? 38 * 4 * u * (1 - u) * (.45f + .55f * a) : 0; const bool air = u < 1;
    sprite (o, 124, rnd (67 + sq - jump) - (air ? 15 : 14), air ? up : sit, air ? 15 : 14, "0123", rc, false);
}
static const uint32_t lit[] = { 0xff9a4a, 0xffb45c, 0xffe6a0 };
}
// ---- TALK: adire, the indigo cloth of the Yoruba dyers: circles tied into the cloth. A hit opens one (its row is the tone: low at the
// bottom, high at the top) and gold runs out of it through the dye; the squeeze pulls every knot together and makes it brighter
namespace talk
{
static Hits hits;
static constexpr int COLS = 7, ROWS = 3; static const uint32_t DYE[5] = { 0x4a62b8, 0x6f88d2, 0x9db2ec, 0xd3defa, 0xffffff };
static int at[Hits::N], seen; static float bend[Hits::N], pull;
static float X (int c) { return (float) (10 + (c % COLS) * 40 + (c / COLS == 1 ? 20 : 0)); }
static float Y (int c) { return (float) (14 + (c / COLS) * 34); }
static void b (Cv& o)
{
    hits.reset(); seen = hits.count; pull = 0; for (int i = 0; i < Hits::N; ++i) { at[i] = 10; bend[i] = 0; }
    dithered (o, { 0x101c58, 0x13215f, 0x182a70 }, H);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) if (((x + y) & 1) == 0 && hash01 ((uint32_t) (y * W + x) + 77) < .10f) dot (o, 0x24388a, x, y);      // the weave
}
static void knot (Cv& o, float x, float y, float r, float k, int n)                 // one tied ring: small stitches, never quite round
{
    const int m = rnd (r * (k > .5f ? 3.6f : 2.5f)) + 4; const uint32_t c = DYE[mini (4, (int) (k * 3.2f) + (n & 1))];
    for (int i = 0; i < m; ++i) { const float a = (float) i / (float) m * 2 * PI + (float) n * .3f, q = r + .35f * S (a * 3 + x); dot (o, c, rnd (x + q * C (a)), rnd (y + q * .95f * S (a))); }
}
static void f (Cv& o, const Pose& p)
{
    const float dt = hits.tick (p), sq = maxf (0, minf (1, elementsSqueeze() / 12.0f)); const bool still = Hits::calm (p);
    pull = still ? sq : pull + (sq - pull) * minf (1, dt * 22);
    if (hits.count != seen)
    {
        seen = hits.count; for (int i = Hits::N - 1; i > 0; --i) { at[i] = at[i - 1]; bend[i] = bend[i - 1]; }
        static const int8_t walk[7] = { 3, 1, 5, 2, 4, 1, 4 }; const int row = sq > .66f ? 0 : sq > .28f ? 1 : 2;
        bend[0] = sq; at[0] = row * COLS + walk[seen % 7]; if (row == 1 && at[0] == COLS + 5) at[0] = COLS + 2;
    }
    float heat[COLS * ROWS]; for (float& h : heat) h = 0;
    for (int h = 0; h < Hits::N; ++h)
    {
        if (hits.key[h] < 0 && hits.age[h] > 50) continue;
        const float life = h == 0 ? maxf (0, p.e) : expf (-hits.age[h] * 3.2f); if (life < .02f) continue;
        const float cx = X (at[h]), cy = Y (at[h]);
        for (int c = 0; c < COLS * ROWS; ++c) { const float dx = X (c) - cx, dy = Y (c) - cy, d = sqrtf (dx * dx + dy * dy); heat[c] = maxf (heat[c], life * maxf (0, c == at[h] ? 1 : .62f - d * .0068f)); }
        const float go = still ? 24 : 10 + (1 - expf (-hits.age[h] * 4.2f)) * 62, gap = 9 - 4 * bend[h];                                          // the gold: three rings
        for (int q = 0; q < 3; ++q) { const float r = go - (float) q * gap, k = life * (1.15f - r / 74) * (1 - .25f * (float) q); if (r > 9 && k > .22f) ring (o, q == 0 ? 0xffd46a : q == 1 ? 0xf09a4e : 0xb0608a, cx, cy, r * 1.35f, r, k); }
    }
    for (int c = 0; c < COLS * ROWS; ++c)
    {
        const float k = minf (1, heat[c] + .30f * pull), open = 1 + .22f * heat[c] * (still ? 1 : S (hits.age[0] * 19 + 1.2f)), step = (4 - 1.5f * pull) * open; const int n = pull > .5f ? 5 : 4;
        for (int q = 1; q <= n; ++q) knot (o, X (c), Y (c), step * (float) q, k, q);
        const int s = heat[c] > .5f ? 2 : 1; o.disc (heat[c] > .3f ? 0xffd46a : DYE[mini (4, 2 + (int) (k * 2.4f))], X (c), Y (c), s, s);
    }
}
static const uint32_t lit[] = { 0xffd46a, 0xf09a4e, 0xffffff, 0xd3defa };
}
static const Scene kScenes[6] = {
    { web::b, nullptr, web::f, { 0, .4f, .9f }, .5f, web::lit, 6, 50 },          // (the whole web trembles: 20 frames a second are enough)
    { wood::b, nullptr, wood::f, { 0, .4f, .95f }, .6f, wood::lit, 2, 0 },
    { glass::b, glass::w, glass::f, { 0, .4f, .95f }, .6f, glass::lit, 2, 50 },
    { metal::b, metal::w, metal::f, { 0, .4f, .95f }, .6f, metal::lit, 2, 50 },
    { skin::b, skin::lanterns, skin::f, { 0, .4f, .95f }, .6f, skin::lit, 3, 0 },
    { talk::b, nullptr, talk::f, { 0, .4f, .95f }, .6f, talk::lit, 4, 40 } };
}
namespace nl { const Scene* sceneOf (int preset) { return &els::kScenes[elementsSceneOf (preset)]; } }
