// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// What ELEMENTS' five scenes share: PLAITS' canvas (Engines/plaits/screen/scene.h) plus lines, dithered light and small sprites, and
// the last few notes. UI thread only; one screen is open at a time, so a scene may keep its memory in statics.
#pragma once
#include "../../plaits/screen/scene.h"
namespace els
{
using namespace nl;
inline float bay (int x, int y) { static const uint8_t b[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 }; return ((float) b[(y & 3) * 4 + (x & 3)] + .5f) / 16.0f; }
inline void dot (Cv& o, uint32_t c, int x, int y) { o.rect (c, x, y, 1, 1); }
inline void line (Cv& o, uint32_t c, float ax, float ay, float bx, float by)
{
    int x0 = rnd (ax), y0 = rnd (ay); const int x1 = rnd (bx), y1 = rnd (by), dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = -(y1 > y0 ? y1 - y0 : y0 - y1), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int e = dx + dy;
    for (int n = 0; n < 400; ++n) { dot (o, c, x0, y0); if (x0 == x1 && y0 == y1) break; const int q = 2 * e; if (q >= dy) { e += dy; x0 += sx; } if (q <= dx) { e += dx; y0 += sy; } }
}
inline void glow (Cv& o, uint32_t c, float cx, float cy, int r, float k)        // dithered light, stronger in the middle
{
    if (k <= .03f) return;
    const int x0 = rnd (cx), y0 = rnd (cy); const float ir = 1.0f / (float) r;
    for (int y = -r; y <= r; ++y) for (int x = -r; x <= r; ++x) { const float d2 = (float) (x * x + y * y) * ir * ir; if (d2 < 1.0f && bay (x0 + x, y0 + y) < (1.0f - sqrtf (d2)) * k) dot (o, c, x0 + x, y0 + y); }
}
inline void ring (Cv& o, uint32_t c, float cx, float cy, float r, float ry, float k)
{
    if (k <= .03f) return;
    const int n = (int) maxf (12, r * 4);
    for (int i = 0; i < n; ++i) { const float a = (float) i / (float) n * 2 * PI; const int x = rnd (cx + r * C (a)), y = rnd (cy + ry * S (a)); if (bay (x, y) < k) dot (o, c, x, y); }
}
inline void ground (Cv& o, uint32_t c, float y0, float a, float f, float seed)  // soft hills
{
    for (int x = 0; x < W; ++x) { const float y = y0 - a * (S ((float) x * f + seed) + .5f * S ((float) x * f * 2.3f + seed * 2)); o.P (c, (float) x, y, 1, (float) H - y); }
}
inline void sprite (Cv& o, int x, int y, const char* const* rows, int n, const char* keys, const uint32_t* cols, bool flip)
{
    int w = 0; for (int j = 0; j < n; ++j) { int k = 0; while (rows[j][k]) ++k; w = k > w ? k : w; }
    for (int j = 0; j < n; ++j) for (int i = 0; rows[j][i]; ++i) for (int q = 0; keys[q]; ++q) if (rows[j][i] == keys[q]) { dot (o, cols[q], x + (flip ? w - 1 - i : i), y + j); break; }
}
template <int N> void dithered (Cv& o, const uint32_t (&c)[N], int h)            // the sky of the approved pictures: ordered dither
{
    for (int y = 0; y < h; ++y) for (int x = 0; x < W; ++x) { const float t = (float) y / (float) h * (float) (N - 1); const int i = mini (N - 2, (int) t); dot (o, c[t - (float) i > bay (x, y) ? i + 1 : i], x, y); }
}
// the last notes a scene has seen: how long ago, which key. tick() once a frame
struct Hits
{
    static constexpr int N = 4;
    float age[N], last = 60, now = 0; int key[N]; int count = 0;
    static bool calm (const Pose& p) { return p.now == 1.013f && p.age == .1f; }      // the driver's LIGHTS level
    void reset() { for (int i = 0; i < N; ++i) { age[i] = 60; key[i] = -1; } last = 60; now = 0; }
    float tick (const Pose& p)                                   // returns the time since the last frame
    {
        const float dt = p.now > now && p.now - now < 1.0f ? p.now - now : 0.0f; now = p.now;
        for (float& a : age) a = minf (60, a + dt);
        const bool stands = calm (p) && p.key != key[0];           // (LIGHTS: the clock stands, only the key tells)
        if ((p.age + .0005f < last && p.age < 50) || stands) { for (int i = N - 1; i > 0; --i) { age[i] = age[i - 1]; key[i] = key[i - 1]; } key[0] = p.key; ++count; }
        last = p.age; age[0] = p.age; return dt;
    }
};
}
