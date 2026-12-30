// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// RINGS' picture: rain on a pond. Every hit of the track lets one drop fall per sounding note; each becomes a ring in that
// note's colour, low notes left, high notes right, as bright as the hit. 254 x 76 pixels, shown 3 x 3 (e16_fx_screen).
//   level 0 all; 1 calmer: the pond stands still (fish, lilies, rain), rings at 15 frames; 2 rings in few steps, 8 frames;
//   3 / 4 nothing by itself. Nothing sounds and no ring is left = no frames at all.
// A frame: the kept background + what moves, compared tile by tile with what is shown; only tiles that differ are reported.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include "../../../juce/app/engines/e16_effect.h"

namespace pond
{
constexpr int W = 254, H = 76, Y0 = 30, TW = 8, TH = 4, TC = (W + TW - 1) / TW, TR = (H + TH - 1) / TH, MOST = 10, RINGS = 16;
typedef uint32_t C;
const C kNote[4] = { 0x7be0cf, 0xffd36b, 0xff9ed0, 0xa9b8ff };

struct Drop { float x, y, to, k; int note; };
struct Ring { float x, y, r, k; int note; };
struct Pond
{
    C bg[W * H], work[W * H];
    float sn[257];
    bool made, moving, first;
    uint32_t seed, last, hits, ran; float t, blink;
    Drop drop[RINGS]; Ring ring[RINGS]; int nd, nr;

    float rnd() { seed = seed * 1664525u + 1013904223u; return (float) (seed >> 8) * (1.0f / 16777216.0f); }
    static int ri (float x) { return (int) std::floor (x + 0.5f); }
    float S (float a) const { const float k = a * (256.0f / 6.2831853f), f = std::floor (k); const int i = (int) f & 255; return sn[i] + (sn[i + 1] - sn[i]) * (k - f); }
    float Co (float a) const { return S (a + 1.5707963f); }
    static float bay (int x, int y) { static const uint8_t b[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 }; return ((float) b[(y & 3) * 4 + (x & 3)] + 0.5f) * (1.0f / 16.0f); }
    static C mix (C a, C b, float k) { C o = 0; for (int s = 0; s < 24; s += 8) { const float x = (float) (a >> s & 255), y = (float) (b >> s & 255); o |= (C) ri (x + (y - x) * k) << s; } return o; }
    static void R (C* p, int x, int y, int w, int h, C c)
    {
        int xe = x + w, ye = y + h; if (x < 0) x = 0; if (y < 0) y = 0; if (xe > W) xe = W; if (ye > H) ye = H;
        for (int j = y; j < ye; ++j) for (int i = x; i < xe; ++i) p[j * W + i] = 0xff000000u | c;
    }
    static void P (C* p, int x, int y, C c) { if (x >= 0 && x < W && y >= 0 && y < H) p[y * W + x] = 0xff000000u | c; }
    static void disc (C* p, int cx, int cy, int r, int ry, C c)
    {
        for (int y = -ry; y <= ry; ++y) { const int w = ri ((float) r * std::sqrt (std::fmax (0.0f, 1.0f - (float) (y * y) / ((float) (ry * ry) + 0.01f)))); R (p, cx - w, cy + y, 2 * w + 1, 1, c); }
    }
    static void line (C* p, int x0, int y0, int x1, int y1, C c)
    {
        const int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0, sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1; int e = dx + dy;
        for (int n = 0; n < 300; ++n) { P (p, x0, y0, c); if (x0 == x1 && y0 == y1) break; const int q = 2 * e; if (q >= dy) { e += dy; x0 += sx; } if (q <= dx) { e += dx; y0 += sy; } }
    }
    void loop (C* p, float cx, float cy, float r, C c, float k) const
    {
        const int n = r * 5.0f < 12.0f ? 12 : ri (r * 5.0f); const float ry = r * 0.34f, st = 6.283f / (float) n;
        for (int i = 0; i < n; ++i) { const float a = (float) i * st; const int x = ri (cx + r * Co (a)), y = ri (cy + ry * S (a)); if (y > Y0 && bay (x, y) < k) P (p, x, y, c); }
    }
    static int py (float y) { return Y0 + ri ((y - 38.0f) * (46.0f / 58.0f)); }              // the design's pond (96 rows) -> here

    void background()
    {
        seed = 7;
        static const C sky[4] = { 0x071a24, 0x0b2a34, 0x123e44, 0x1c5450 };
        for (int y = 0; y < Y0; ++y) for (int x = 0; x < W; ++x) { const float t = (float) y / Y0 * 3.0f; const int i = t >= 2.0f ? 2 : (int) t; P (bg, x, y, sky[t - (float) i > bay (x, y) ? i + 1 : i]); }
        for (int i = 0; i < 24; ++i)
        {
            const int x = (int) (rnd() * W), y = (int) (rnd() * 17); const C c = 0xd6fff2; P (bg, x, y, rnd() > 0.4f ? c : mix (c, 0x404060, 0.5f));
            if (rnd() > 0.93f) { const C g = mix (c, 0x404060, 0.45f); P (bg, x + 1, y, g); P (bg, x - 1, y, g); P (bg, x, y + 1, g); P (bg, x, y - 1, g); }
        }
        for (int x = 0; x < W; ++x) { const int y = ri (28.0f - 4.0f * (S ((float) x * 0.05f + 1) + 0.5f * S ((float) x * 0.115f + 2))); R (bg, x, y, 1, H - y, 0x0c2e34); }
        for (int i = 0; i < 30; ++i)
        {
            const int x = (int) (rnd() * W), h = 7 + (int) (rnd() * 10);
            for (int j = 0; j < h; ++j) { const int w = (j % 6) / 2 + j / 4; R (bg, x - w, Y0 + 1 - h + j, 2 * w + 1, 1, 0x08222a); }
        }
        R (bg, 0, Y0, W, H - Y0, 0x0a2a38);
        for (int y = Y0; y < H; ++y) for (int x = 0; x < W; ++x) if (bay (x, y) < (float) (y - Y0) / (H - Y0) * 0.8f) P (bg, x, y, 0x0e3848);
        R (bg, 0, Y0, W, 1, 0x2a7a78);
    }
    void waves (C* p, float now)
    {
        for (int i = 0; i < 34; ++i)
        {
            const int y = Y0 + 2 + (i * 7) % (H - Y0 - 2), x = ((i * 61 + (int) (now * (1.5f + (float) (i % 3))) * (i % 2 ? 1 : -1)) % W + W) % W; R (p, x, y, 2 + i % 5, 1, 0x16505c);
        }
    }
    void koi (C* p, float now)
    {
        for (int q = 0; q < 2; ++q)
        {
            const float u = now * (0.22f + (float) q * 0.05f) + (q ? 2.6f : 0.0f), x = 127 + 76 * Co (u), y = (float) py (70) + 9 * S (u * 1.7f); const int f = S (u) < 0 ? 1 : -1;
            static const int w[13] = { 1, 2, 3, 3, 3, 3, 2, 2, 1, 1, 1, 2, 3 };
            const C a = q ? 0xfff0e0 : 0xff7a4a, b = q ? 0xff7a4a : 0xfff0e0;
            for (int i = 0; i < 13; ++i) { const float yy = y + S (now * 5 - (float) i * 0.5f) * 0.9f; R (p, ri (x - (float) (f * i)), ri (yy - (float) w[i] * 0.5f), 1, w[i], i % 5 < 3 ? a : b); }
        }
    }
    void lilies (C* p, float now)
    {
        static const int l[4][3] = { { 40, 60, 13 }, { 210, 54, 11 }, { 174, 86, 15 }, { 84, 88, 12 } };
        for (int i = 0; i < 4; ++i)
        {
            const int x = l[i][0], r = l[i][2], y = py ((float) l[i][1]) + ri (S (now * 1.2f + (float) i) * 0.7f);
            disc (p, x, y, r, ri ((float) r * 0.32f), 0x1f6b4a); disc (p, x - 1, y - 1, r - 2, ri ((float) r * 0.27f), 0x3a9a62); line (p, x, y, x + r, y - 2, 0x0e3848);
            if (i == 2) { R (p, x, y - 5, 5, 3, 0xffc2dc); R (p, x + 1, y - 7, 3, 3, 0xfff0f6); }
        }
    }
    void frog (C* p, float now)
    {
        static const char* const s[6] = { ".00.00.", "0110110", "0000000", "0222220", ".00000.", "00...00" };
        const int y0 = py (60) - 9 + ri (S (now * 1.2f) * 0.7f) - (blink > 0.6f ? 1 : 0);
        for (int j = 0; j < 6; ++j) for (int i = 0; i < 7; ++i) if (s[j][i] != '.') P (p, 34 + i, y0 + j, s[j][i] == '0' ? 0x6fce5a : s[j][i] == '1' ? 0x0c1a14 : blink > 0.4f ? 0xff7a8a : 0x4a9a3e);
    }

    uint32_t render (const e16_fx_view* v, uint32_t* px, uint32_t now, bool full, e16_fx_rect* dirty, uint32_t most, uint32_t* next)
    {
        if (! made) { for (int i = 0; i <= 256; ++i) sn[i] = std::sin ((float) i * (6.2831853f / 256.0f)); background(); made = true; first = true; last = now; seed = 99; t = 3.0f; }
        const auto& m = *v->sound; const int lv = v->level;
        float dt = (float) (now - last) * 0.001f; last = now; if (dt > 0.15f) dt = 0.15f;
        const bool quietBefore = nd == 0 && nr == 0 && blink <= 0.35f && ! moving;
        if (first) { hits = m.hits; first = false; }
        const float life = 26.0f + 0.3f * (float) v->values[2];           // DAMPING: how far a ring gets
        if (m.hits != hits)
        {
            hits = m.hits; if (lv < 3) blink = m.hit_level;
            const int n = (int) (m.note_count > 4 ? 4 : m.note_count);
            if (lv < 3) for (int i = 0; i < n; ++i)
            {
                int rank = 0; for (int j = 0; j < n; ++j) rank += m.note[j] < m.note[i] || (m.note[j] == m.note[i] && j < i);
                if (nd == RINGS) { std::memmove (drop, drop + 1, sizeof (Drop) * (RINGS - 1)); --nd; }
                const float lane = (float) (W - 40) / (float) n, y = (float) (Y0 + 9) + rnd() * (float) (H - Y0 - 17);
                drop[nd++] = { 20 + lane * ((float) rank + 0.15f + 0.7f * rnd()), y - 14.0f - 5.0f * (float) rank, y, m.hit_level, i };
            }
        }
        if (! quietBefore || nd > 0 || blink > 0.35f || m.level > 0.003f) t += dt;                 // at rest the pond's clock stands
        if (t > 3000.0f) t = 3.0f;
        blink *= std::exp (-dt * 1.2f);
        for (int i = 0; i < nd;)
        {
            Drop& d = drop[i]; d.y += dt * 230.0f;
            if (d.y < d.to) { ++i; continue; }
            if (nr == RINGS) { std::memmove (ring, ring + 1, sizeof (Ring) * (RINGS - 1)); --nr; }
            ring[nr++] = { d.x, d.to, 1.0f, d.k, d.note }; std::memmove (drop + i, drop + i + 1, sizeof (Drop) * (size_t) (nd - i - 1)); --nd;
        }
        for (int i = 0; i < nr;) { ring[i].r += dt * 27.0f; if (ring[i].r < life) ++i; else { std::memmove (ring + i, ring + i + 1, sizeof (Ring) * (size_t) (nr - i - 1)); --nr; } }
        const bool awake = nd > 0 || nr > 0 || blink > 0.35f || m.level > 0.003f;
        *next = lv >= 3 ? 0 : awake ? (lv == 0 ? 50 : lv == 1 ? 66 : 125) : 0;
        moving = awake;
        if (! awake && quietBefore && ! full) return 0;

        std::memcpy (work, bg, sizeof work);
        const float amb = lv == 0 ? t : 3.0f;                             // calmer: the pond stands
        waves (work, amb); koi (work, amb); lilies (work, amb);
        if (lv == 0 && awake) for (int i = 0; i < 18; ++i) { const float f = t * 150.0f + (float) (i * 37); const int y = (int) (f - 90.0f * std::floor (f / 90.0f)), x = (i * 47 + (int) (f / 90.0f) * 31) % W; if (y < Y0 + 4 + i * 2) R (work, x, y, 1, 3, 0x2f6a78); }
        for (int i = 0; i < nr; ++i)
        {
            const Ring& r = ring[i]; const float k = r.k * 1.5f * (1.0f - r.r / life), rr = lv == 2 ? 6.0f * std::floor (r.r / 6.0f) + 3.0f : r.r;
            for (int q = 0; q < (lv == 0 ? 3 : 2); ++q) { const float z = rr - (float) (q * 6); if (z > 1) loop (work, r.x, r.y, z, q ? kNote[r.note] : mix (kNote[r.note], 0xffffff, 0.4f), k * (1.0f - (float) q * 0.25f)); }
            if (r.r < 7) R (work, ri (r.x), ri (r.y - 5 + r.r * 0.5f), 1, 3, 0xffffff);
        }
        for (int i = 0; i < nd; ++i) for (int q = 0; q < 7; ++q) P (work, ri (drop[i].x + (float) q * 0.25f), ri (drop[i].y) - q, q < 3 ? 0xffffff : kNote[drop[i].note]);
        frog (work, amb);

        if (full) { std::memcpy (px, work, sizeof work); if (most < 1) return 0; dirty[0] = { 0, 0, W, H }; return 1; }
        return diff (px, dirty, most < (uint32_t) MOST ? (int) most : MOST);
    }
    uint32_t diff (uint32_t* px, e16_fx_rect* dirty, int most)
    {
        struct B { int x0, y0, x1, y1; } r[TR * (TC / 2 + 1)]; int n = 0;
        for (int j = 0; j < TR; ++j)
        {
            uint32_t map = 0; const int ye = (j + 1) * TH < H ? (j + 1) * TH : H;
            for (int y = j * TH; y < ye; ++y)
            {
                const C* s = work + y * W; C* d = px + y * W;
                for (int c = 0; c < TC; ++c) { const int x = c * TW, w = W - x < TW ? W - x : TW; if (std::memcmp (s + x, d + x, (size_t) w * 4) != 0) { std::memcpy (d + x, s + x, (size_t) w * 4); map |= 1u << c; } }
            }
            for (int c = 0; c < TC; ++c)
            {
                if (! (map >> c & 1)) continue;
                int e = c; while (e < TC && (map >> e & 1)) ++e;
                int k = 0; for (; k < n; ++k) if (r[k].x0 == c && r[k].x1 == e && r[k].y1 == j) { r[k].y1 = j + 1; break; }
                if (k == n) r[n++] = { c, j, e, j + 1 };
                c = e;
            }
        }
        const auto lo = [] (int a, int b) { return a < b ? a : b; }; const auto hi = [] (int a, int b) { return a > b ? a : b; };
        const auto grow = [&] (int i, int j) { return (hi (r[i].x1, r[j].x1) - lo (r[i].x0, r[j].x0)) * (hi (r[i].y1, r[j].y1) - lo (r[i].y0, r[j].y0)) - (r[i].x1 - r[i].x0) * (r[i].y1 - r[i].y0) - (r[j].x1 - r[j].x0) * (r[j].y1 - r[j].y0); };
        const auto join = [&] (int i, int j) { r[i] = { lo (r[i].x0, r[j].x0), lo (r[i].y0, r[j].y0), hi (r[i].x1, r[j].x1), hi (r[i].y1, r[j].y1) }; for (--n; j < n; ++j) r[j] = r[j + 1]; };
        while (n > 20) { int b = 0, g = 1 << 30; for (int i = 0; i + 1 < n; ++i) { const int q = grow (i, i + 1); if (q < g) { g = q; b = i; } } join (b, b + 1); }
        while (n > most) { int a = 0, b = 1, g = 1 << 30; for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) { const int q = grow (i, j); if (q < g) { g = q; a = i; b = j; } } join (a, b); }
        for (int i = 0; i < n; ++i) { const int x = r[i].x0 * TW, y = r[i].y0 * TH; dirty[i] = { (int16_t) x, (int16_t) y, (uint16_t) (lo (W, r[i].x1 * TW) - x), (uint16_t) (lo (H, r[i].y1 * TH) - y) }; }
        return (uint32_t) n;
    }
};
inline uint32_t render (void* mem, const e16_fx_view* v, uint32_t* px, uint32_t now, int full, e16_fx_rect* d, uint32_t most, uint32_t* next) { return static_cast<Pond*> (mem)->render (v, px, now, full != 0, d, most, next); }
const e16_fx_screen kScreen = { sizeof (e16_fx_screen), W, H, 3, sizeof (Pond), render };
}
