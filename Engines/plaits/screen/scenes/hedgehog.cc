// SPDX-License-Identifier: MIT
// SNARE DRUM: a hedgehog puts up its spikes. HARMONICS (tone or noise) = more and longer spikes, TIMBRE (drum tone) = more
// of the ring over it, DECAY = how long it takes.
#include "../scene.h"
namespace nl
{
static void b (Cv& o)
{
    o.sky ({ 0x1c1b30, 0x38304c, 0x6a4a56, 0xb97b58 }, 79, 0x2b1f1c);
    o.moon (160, 22, 7, 0xf4dcae, 0xdcb98a);
    o.cloud (0x4a3a52, 92, 18, 36); o.cloud (0x7e5a5a, 104, 46, 44);
    o.ridge (0x7e5648, 80, 20, 40, 2); o.ridge (0x553a38, 80, 11, 22, 6);
    // the wood: big trees at both sides, a clearing in the middle
    for (int i = 0; i < 7; ++i)
    {
        static const uint8_t X[7] = { 6, 34, 66, 196, 222, 246, 252 }, T[7] = { 16, 26, 34, 34, 22, 14, 30 };
        const int x = X[i], t = T[i], far = i == 2 || i == 3; const uint32_t c = far ? 0x2e2028 : 0x1a1218;
        o.P (c, x, t, far ? 3 : 4, 83 - t); o.disc (c, x + 1, t, 15, 8); o.disc (c, x - 8, t + 5, 9, 5); o.disc (c, x + 11, t + 4, 9, 6); o.disc (c, x + 3, t - 6, 10, 6);
        for (int k = 0; k < 9; ++k) o.P (k % 2 ? 0x8a4f34 : 0x6a3c2c, x - 11 + rn (i * 9 + k) * 25, t - 7 + rn (i * 9 + k + 40) * 14, 2, 1);
    }
    for (int i = 0; i < 38; ++i) { o.P (0x43302a, i * 7 + rn (i) * 5, 81 + (i * 5) % 13, 4, 1); o.P (i % 4 ? 0x8a4f34 : 0xb8743c, i * 7 + rn (i + 60) * 6, 82 + (i * 7) % 12, 2, 1); }
    for (int x : { 74, 81, 190 }) { o.P (0xd9c8a8, x, 82, 2, 3); o.P (0xb0504a, x - 2, 80, 6, 2); o.P (0xb0504a, x - 1, 79, 4, 1); o.P (0xf0e0d0, x, 80); }
    o.P (0x5e3b2c, 206, 82, 19, 4); o.P (0x7a5038, 206, 82, 19, 1); o.disc (0xa87a50, 206, 84, 1.6f, 2);
}
static void w (Cv& o, const Pose& p) { for (int i = 0; i < 9; ++i) { const float a = md (p.now * .1f + i * .117f, 1); o.P (0xd98a4a, md (i * 29.5f + 6 + S (a * 9) * 7, W), 14 + a * 66, 2, 1); } }
static void f (Cv& o, const Pose& p)
{
    const float e = p.e, cx = 78, by = 49, L = 3 + e * (7 + p.h * 10);
    const int ns = rnd (10 + p.h * 16);
    o.at (52, 35);
    for (int i = 0; i < ns; ++i)
    {
        const float a = -PI * .98f + (float) i / (ns - 1) * PI * .86f, ca = C (a) * 1.25f, sa = S (a), jt = e > .1f ? S (p.now * 70 + i * 5) * e : 0;
        for (int k = 0; k < L; ++k) o.P (k > L - 3 ? 0xf3e2c4 : 0x7a5038, cx - 3 + ca * (10 + k) + jt, by - 7 + sa * (7.5f + k));
    }
    const int eye = e > .4f ? 2 : 1;
    o.disc (0x5e3b2c, cx - 3, by - 7, 12, 8); o.disc (0xd9a878, cx + 9, by - 5, 6, 5); o.P (0x1b1218, cx + 15, by - 6, 2, 2);
    o.P (0x1b1218, cx + 9, by - 8, eye, e > .4f ? 2 : md (p.now, 3) < .12f ? 1 : 2); o.P (0xd9a878, cx - 8, by, 3, 2); o.P (0xd9a878, cx + 4, by, 3, 2);
    if (e > .25f) for (int k = 0; k < 2 + p.t * 6; ++k) { const float q = k / (1 + p.t * 6); o.P (0xffd166, cx - 40 + q * 78, by - 26 - S (q * PI) * 12 - (1 - e) * 8, 3, 2); }
}
static const uint32_t lit[] = { 0xffd166, 0xf3e2c4 };
extern const Scene kHedgehog = { b, w, f, { 0, .5f, .95f }, 0.3f, lit, 2, 0 };
}
