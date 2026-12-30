// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// The Night Lab canvas (scene.h): rectangles, ellipses, skies and scenery on a 260 x 95 grid. Integer pixels.
#include "scene.h"

namespace nl
{
float sinTab[1025], rnTab[256], sparkTab[48];
const uint32_t LAN[5] = { 0xff8a5c, 0xffd166, 0x7fd6cc, 0xe58fb4, 0x9db4ff }, WIN[4] = { 0xffd166, 0xff8a5c, 0x7fd6cc, 0xe58fb4 };

void tables()
{
    if (sinTab[256] != 0.0f) return;
    for (int i = 0; i <= 1024; ++i) sinTab[i] = sinf ((float) i * (2.0f * PI / 1024.0f));
    for (int i = 0; i < 256; ++i) { const double x = sin (i * 127.1 + 11.7) * 43758.5453; rnTab[i] = (float) (x - floor (x)); }
    for (int i = 0; i < 48; ++i) { const double x = sin (i * 1.7 * 127.1 + 11.7) * 43758.5453; sparkTab[i] = (float) (x - floor (x)); }
}

void Cv::rect (uint32_t c, int x, int y, int w, int h)
{
    x += ox; y += oy;
    int xe = x + w, ye = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (xe > W) xe = W;
    if (ye > H) ye = H;
    if (x >= xe || y >= ye) return;
    const uint32_t clear = c >> 24;
    if (clear == 255) return;
    c &= 0xffffffu;
    if (lit != nullptr)
        for (int i = 0; i < nLit; ++i)
            if (lit[i] == c)
            {
                c = (((c & 0xff00ffu) * (uint32_t) dim >> 8) & 0xff00ffu) | (((c & 0x00ff00u) * (uint32_t) dim >> 8) & 0x00ff00u);
                break;
            }
    const uint32_t a = 256 - clear - (clear >> 7), ia = 256 - a, rb = (c & 0xff00ffu) * a, g = (c & 0x00ff00u) * a;
    for (int j = y; j < ye; ++j)
    {
        uint32_t* d = px + j * W;
        if (x < x0[j]) x0[j] = (uint16_t) x;
        if (xe > x1[j]) x1[j] = (uint16_t) xe;
        if (clear == 0) for (int i = x; i < xe; ++i) d[i] = 0xff000000u | c;
        else for (int i = x; i < xe; ++i)
            d[i] = 0xff000000u | (((rb + (d[i] & 0xff00ffu) * ia) >> 8) & 0xff00ffu) | (((g + (d[i] & 0x00ff00u) * ia) >> 8) & 0x00ff00u);
    }
}

void Cv::disc (uint32_t c, float x, float y, float rx, float ry)
{
    if (ry <= 0.0f) return;
    const float k = 1.0f / (ry * ry);
    for (int j = -(int) ceilf (ry); (float) j <= ry; ++j)
    {
        const float q = 1.0f - (float) (j * j) * k;
        if (q <= 0.0f) continue;
        const float w = rx * sqrtf (q);
        if (w >= 0.5f) P (c, x - w, y + (float) j, w * 2.0f, 1.0f);
    }
}

void Cv::sky (const uint32_t* cols, int n, float ground, uint32_t gc, bool st)
{
    // bands of about 12 rows: a tall sky gets the colours between as bands of their own
    uint32_t c[16]; int k = 0;
    const int parts = n > 1 && ground / (float) n > 14.0f ? 2 : 1;
    for (int i = 0; i < n && k < 15; ++i) { c[k++] = cols[i]; if (parts == 2 && i < n - 1) c[k++] = mc (cols[i], cols[i + 1], 0.5f); }
    const float b = ground / (float) k;
    for (int i = 0; i < k; ++i)
    {
        P (c[i], 0, (float) i * b, W, b + 1.0f);
        if (i < k - 1)
            for (int y = 0; y < 3; ++y)
                for (int x = y & 1; x < W; x += 2 + (y & 1) * 2) P (c[i + 1], (float) x, (float) (i + 1) * b - 1.0f - (float) (y * 2));
    }
    if (st) stars ((int) (ground * 0.72f), (int) ((cols[0] ^ cols[1] >> 3 ^ cols[n - 1] >> 5) & 0xff));
    P (gc, 0, ground, W, (float) H - ground);
}

void Cv::stars (int bottom, int seed, uint32_t c, float many)
{
    constexpr int CW = 20, CH = 11;
    const int rows = (bottom + CH - 1) / CH;
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i <= W / CW; ++i)
        {
            const int n = seed + j * 31 + i * 7;
            if (rn (n + 90) > many * (1.15f - 0.55f * (float) j / (float) rows)) continue;     // fewer near the horizon
            const float x = (float) (i * CW - (j & 1) * CW / 2) + 3 + rn (n) * 13, y = (float) (j * CH) + 2 + rn (n + 45) * 7;
            if (y >= (float) bottom) continue;
            const float l = rn (n + 170);
            P (A8 (c, l > 0.7f ? 1.0f : 0.4f + l * 0.4f), x, y);
            if (l > 0.93f) { const uint32_t g = A8 (c, 0.35f); P (g, x - 1, y); P (g, x + 1, y); P (g, x, y - 1); P (g, x, y + 1); }
        }
}

void Cv::moon (float x, float y, float r, uint32_t c, uint32_t spot)
{
    disc (A8 (c, 0.07f), x, y, r * 1.75f, r * 1.75f); disc (A8 (c, 0.08f), x, y, r * 1.35f, r * 1.35f);
    disc (c, x, y, r, r);
    disc (spot, x - r * 0.35f, y - r * 0.3f, r * 0.24f, r * 0.2f); disc (spot, x + r * 0.35f, y + r * 0.35f, r * 0.28f, r * 0.2f);
    if (r > 7) P (spot, x + r * 0.3f, y - r * 0.45f, 2, 1);
}

void Cv::cloud (uint32_t c, float x, float y, float w)
{
    P (c, x, y, w, 2); P (c, x + w * 0.08f, y - 1, w * 0.8f, 1); P (c, x + w * 0.2f, y - 3, w * 0.34f, 2); P (c, x + w * 0.6f, y - 2, w * 0.2f, 1);
    P (c, x + w * 0.12f, y + 2, w * 0.6f, 1);
}

void Cv::ridge (uint32_t c, float base, float h, float len, float seed)
{
    for (int x = 0; x < W; ++x)
    {
        const float u = (float) x / len, y = h * (0.55f + 0.3f * S (u + seed) + 0.15f * S (u * 2.3f + seed * 3));
        P (c, (float) x, base - y, 1, y + 1);
    }
}

void Cv::peaks (uint32_t c, float base, float h, float gap, int seed, uint32_t snow)
{
    for (int i = -1; (float) i * gap < W + gap; ++i)
    {
        const float x = ((float) i + 0.5f + (rn (seed + i * 3 + 9) - 0.5f) * 0.5f) * gap, ph = h * (0.6f + 0.4f * rn (seed + i * 5 + 21)), k = gap * 0.85f / h;
        for (int j = 0; (float) j < ph; ++j)
        {
            const float w = ((float) j + 0.6f) * k;
            P (c, x - w, base - ph + (float) j, w * 2, 1);
            if (snow && (float) j < ph * 0.28f + (float) (j & 1)) P (snow, x - w, base - ph + (float) j, w * 1.2f, 1);
        }
    }
}

void Cv::forest (uint32_t c, float base, int least, int most, float gap, int seed)
{
    for (int i = 0; (float) i * gap < W + gap; ++i)
        tree (c, ((float) i + (rn (seed + i) - 0.5f) * 0.7f) * gap, base, least + (int) (rn (seed + i * 3 + 50) * (float) (most - least + 1)));
}

void Cv::house (uint32_t c, uint32_t win, int x, int base, int w, int h, int seed)
{
    rect (c, x, base - h, w, h);
    for (int j = 0; j * 2 < w + 1; ++j) rect (c, x - 1 + j, base - h - 1 - j, w + 2 - 2 * j, 1);
    rect (c, x + w - 4, base - h - w / 2, 2, w / 2);
    for (int y = base - h + 2; y + 3 < base; y += 5)
        for (int q = x + 2; q + 2 < x + w; q += 4) if (rn (seed + q * 3 + y * 7) > 0.55f) rect (win, q, y, 2, 2);
}

void Cv::water (uint32_t c, int y0, int y1, int n, int len, int seed, float t)
{
    const float span = (float) (W + 2 * len), step = span / (float) n;
    for (int i = 0; i < n; ++i)
    {
        const float z = (float) ((i * 5 + seed) % 7) / 7.0f + rn (seed + i) * 0.14f;     // the rows in turn: neighbours never side by side
        P (c, md (((float) i + rn (seed + i + 77) * 0.6f) * step + t * (3 + z * 4), span) - (float) len, (float) y0 + z * (float) (y1 - y0), (float) len * (0.6f + z * 0.7f), 1);
    }
}

void Cv::tree (uint32_t c, float x, float y, int h)
{
    for (int j = 0; j < h; ++j)
    {
        const float w = 1.0f + (float) (j % 5) + (float) j * 0.35f;
        P (c, x - w * 0.5f, y - (float) (h - j), w, 1);
    }
    P (c, x - 0.5f, y, 2, 3);
}

void chordOf (float h, float t, int c[4])
{
    static const uint8_t CH[5][4] = { { 0, 7, 12, 19 }, { 0, 3, 7, 10 }, { 0, 5, 7, 12 }, { 0, 4, 7, 11 }, { 0, 4, 7, 14 } };
    const int k = mini (4, (int) (h * 5.0f)), v = mini (3, (int) (t * 4.0f));
    for (int i = 0; i < 4; ++i) c[i] = CH[k][i] + (i < v ? 12 : 0);
}
}
