// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// CLOUDS' picture: a whale over a sleeping town, among clouds. Every hit of the track lets it blow; while the sound is held the sky
// falls into pieces that float, and comes together again when it is let go. 254 x 76 pixels, shown 3 x 3 (e16_fx_screen).
//   level 0 all, 20 frames; 1 calmer: whale and clouds stand, 15 frames; 2 only the falling apart, 8 frames; 3 / 4 nothing by itself.
//   Nothing sounds and nothing changes = no frames at all.
// Drawing helpers, the tile comparison and the kept background are the pond's (pond.h).
#pragma once
#include "pond.h"

namespace sky
{
using pond::W; using pond::H; using pond::C;
constexpr int SPOUT = 28;
struct Sky : pond::Pond
{
    struct Spray { float x, y, vx, vy, life; } spray[SPOUT]; int ns;
    float x, fz, blow; C whole[W * H];

    void backdrop()
    {
        seed = 7;
        static const C sky[6] = { 0x141034, 0x2c1d56, 0x553276, 0x8a4a86, 0xc86c86, 0xf0a088 };
        for (int j = 0; j < H; ++j) for (int i = 0; i < W; ++i) { const float q = (float) j / H * 5.0f; const int k = q >= 4.0f ? 4 : (int) q; P (bg, i, j, sky[q - (float) k > bay (i, j) ? k + 1 : k]); }
        for (int i = 0; i < 46; ++i)
        {
            const int px = (int) (rnd() * W), py = (int) (rnd() * 34); const C c = 0xffeaff; P (bg, px, py, rnd() > 0.4f ? c : mix (c, 0x404060, 0.5f));
            if (rnd() > 0.93f) { const C g = mix (c, 0x404060, 0.45f); P (bg, px + 1, py, g); P (bg, px - 1, py, g); P (bg, px, py + 1, g); P (bg, px, py - 1, g); }
        }
        for (int j = -17; j <= 17; ++j) for (int i = -17; i <= 17; ++i) { const float d = std::sqrt ((float) (i * i + j * j)) / 17.0f; if (d < 1 && bay (218 + i, 16 + j) < (1 - d) * 0.55f) P (bg, 218 + i, 16 + j, 0x7a4a84); }
        disc (bg, 218, 16, 8, 8, 0xfff2d6); disc (bg, 215, 14, 1, 1, 0xecd9b4); disc (bg, 220, 19, 2, 2, 0xecd9b4); disc (bg, 219, 12, 1, 1, 0xecd9b4);
        for (int i = 0; i < W; ++i) { const int y = ri (69.0f - 2.5f * (S ((float) i * 0.05f + 1) + 0.5f * S ((float) i * 0.115f + 2))); R (bg, i, y, 1, H - y, 0x3c2352); }
    }
    static int fl (float a) { return (int) std::floor (a); }
    static void cloud (C* p, float cx, int y, float k, C c, C c2)
    {
        cx = cx - 330.0f * std::floor (cx / 330.0f) - 40.0f;
        static const int q[5][3] = { { 0, 0, 8 }, { 10, -3, 10 }, { 23, 0, 8 }, { 34, 2, 5 }, { -9, 2, 5 } };
        for (const auto& b : q) disc (p, ri (cx + (float) b[0] * k), ri ((float) y + (float) b[1] * k), fl ((float) b[2] * k), fl ((float) b[2] * k * 0.62f), c);
        R (p, ri (cx - 14 * k), ri ((float) y + 3 * k), fl (54 * k), fl (3 * k), c); R (p, ri (cx - 10 * k), y + fl (5 * k), fl (44 * k), 1, c2);
    }
    void whale (C* p, int wx, int wy) const
    {
        for (int i = -34; i <= 30; ++i)
        {
            const float u = (float) (i + 34) / 64.0f; const int hh = ri (11.0f * std::pow (std::fmax (0.0f, std::sin (std::pow (u, 0.62f) * 3.14f)), 0.75f)), px = wx - i;
            const float dy = u < 0.3f ? -(0.3f - u) * 22.0f * (1 + 0.3f * S (x * 0.3f)) : 0.0f; const int y = ri ((float) (wy - hh) + dy);
            R (p, px, y, 1, fl ((float) hh * 1.35f) + 1, 0x4a5fa8); R (p, px, y, 1, hh < 3 ? hh : 3, 0x6d84cc);
            const int bl = ri ((float) hh * 0.5f); if (u > 0.42f) R (p, px, ri ((float) wy + (float) hh * 0.35f - (float) bl + 3 + dy), 1, bl + 1, i % 3 ? 0xd8dcf4 : 0xa8b2dc);
        }
        const int fy = wy - 7 - ri (2.5f * S (x * 0.3f)); static const int f[6][2] = { { 0, -3 }, { 1, -4 }, { 2, -5 }, { 3, -6 }, { 4, -6 }, { 5, -7 } };
        for (const auto& q : f) { R (p, wx + 32 + q[0], fy + q[1] + 1, 2, 3, 0x4a5fa8); R (p, wx + 32 + q[0], fy - q[1] - 5, 2, 3, 0x4a5fa8); }
        R (p, wx - 17, wy - 1, 2, 2, 0x0c1030); P (p, wx - 17, wy - 1, 0xffffff);
        const float w = 3 * S (x * 0.3f); for (int i = 0; i < 9; ++i) R (p, wx - 6 + i, ri ((float) wy + 7 + (float) i * 0.5f + w * (float) i / 8), 3, 3, 0x3a4a8c);
    }
    void town (C* p, float now) const
    {
        static const int hs[8] = { 6, 9, 5, 12, 7, 9, 5, 10 };
        for (int i = 0; i < 20; ++i)
        {
            const int px = i * 13 + 1, h = hs[i % 8]; R (p, px, H - h, 11, h, 0x1d1236); for (int q = 0; q < 5; ++q) R (p, px + 5 - q, H - h - 5 + q, 2 * q + 1, 1, 0x1d1236);
            if (i % 3 != 1) R (p, px + 4, H - h + 2, 2, 2, (i * 7 + (int) (now * 0.2f)) % 5 ? 0xffc86b : 0x4a3058);
        }
    }
    static float hash (float a) { a = std::sin (a) * 43758.5f; return a - std::floor (a); }
    // pieces of 4 x 4 leave their place, the more of them and the farther the more is held
    void apart (float f, float now)
    {
        std::memcpy (whole, work, sizeof whole);
        for (int j = 0; j < 16; ++j) for (int i = 0; i < 64; ++i)
        {
            const float u = part[0][j * 64 + i] * (1.0f / 255.0f); if (u >= f * 0.75f) continue;
            const float v = part[1][j * 64 + i] * (1.0f / 255.0f), a = v * 6.28f + now * (0.3f + u), r = f * f * (7 + 22 * v);
            const int px = i * 4, py = j * 4, dx = ri ((float) px + r * Co (a)), dy = ri ((float) py + r * 0.55f * S (a) - f * 6 * u);
            for (int q = 0; q < 4; ++q) for (int k = 0; k < 4; ++k) { const int sx = px + k, tx = dx + k, ty = dy + q; if (sx < W && tx >= 0 && tx < W && ty >= 0 && ty < H) work[ty * W + tx] = whole[(py + q) * W + sx]; }
        }
        for (int i = 0; i < (int) (54 * f); ++i)
        {
            const int px = ((int) ((float) (i * 71) + S (now * 0.7f + (float) i) * 9) + W) % W; const float y = (float) (i * 37) - now * 3 * (float) (1 + i % 3); P (work, px, (int) (y - 70 * std::floor (y / 70)), i % 2 ? 0xffffff : 0xffd0ec);
        }
    }
    uint8_t part[2][16 * 64];

    uint32_t render (const e16_fx_view* v, uint32_t* px, uint32_t now, bool full, e16_fx_rect* dirty, uint32_t most, uint32_t* next)
    {
        const auto& m = *v->sound; const int lv = v->level; const bool sounds = m.level > 0.003f; const float to = sounds ? (m.held > 0.5f ? 1.0f : 0.0f) : (float) (v->values[4] != 0);
        if (! made)
        {
            for (int i = 0; i <= 256; ++i) sn[i] = std::sin ((float) i * (6.2831853f / 256.0f));
            for (int j = 0; j < 16; ++j) for (int i = 0; i < 64; ++i) { part[0][j * 64 + i] = (uint8_t) (255 * hash ((float) (i * 4) * 12.99f + (float) (j * 4) * 78.2f)); part[1][j * 64 + i] = (uint8_t) (255 * hash ((float) (i * 4) * 39.3f + (float) (j * 4) * 11.1f)); }
            backdrop(); made = true; first = true; last = now; t = 3; x = 40; fz = to;
        }
        float dt = (float) (now - last) * 0.001f; last = now; if (dt > 0.15f) dt = 0.15f;
        const bool before = moving; if (first) { hits = m.hits; first = false; }
        if (m.hits != hits)
        {
            hits = m.hits;
            if (lv < 2 && to == 0.0f) { blow = m.hit_level; for (int q = 0; q < 7 && ns < SPOUT; ++q) spray[ns++] = { 0, 0, (rnd() - 0.5f) * 16, -20 - rnd() * 12, 1 }; }
        }
        blow *= std::exp (-dt * 1.5f);
        const float was = fz; if (lv < 3 || full) { fz += (to - fz) * (to > fz ? 1 - std::exp (-dt * 2.2f) : 1 - std::exp (-dt * 7.0f)); if (std::fabs (to - fz) < 0.01f) fz = to; } else fz = to;
        const bool awake = sounds || fz != to || was != fz || ns > 0;
        if (awake && lv < 2) { t += dt; if (t > 3000) t = 3; if (lv == 0) x += dt * (7 + 6 * blow) * (1 - fz); if (x > 33000) x -= 33000; }
        for (int i = 0; i < ns;) { Spray& s = spray[i]; s.life -= dt * 0.8f; if (lv > 2 || s.life <= 0) { std::memmove (spray + i, spray + i + 1, sizeof (Spray) * (size_t) (ns - i - 1)); --ns; continue; } s.x += s.vx * dt; s.y += s.vy * dt; s.vy += 34 * dt; ++i; }
        *next = lv >= 3 || ! awake ? 0 : lv == 0 ? 50 : lv == 1 ? 66 : 125; moving = awake;
        if (! awake && ! before && ! full) return 0;

        std::memcpy (work, bg, sizeof work);
        cloud (work, 60 - x * 0.3f, 20, 0.7f, 0x6a4084, 0x55336f); cloud (work, 230 - x * 0.35f, 30, 0.8f, 0x7c4a88, 0x613a76); cloud (work, 140 - x * 0.4f, 11, 0.6f, 0x5c3878, 0x4a2e68);
        const int wx = ri (118 + 8 * S (x * 0.05f)), wy = ri (37 + 2.5f * S (x * 0.12f)); whale (work, wx, wy);
        for (int i = 0; i < ns; ++i) R (work, ri ((float) (wx - 10) + spray[i].x), ri ((float) (wy - 12) + spray[i].y), 2, 2, spray[i].life > 0.5f ? 0xffffff : 0xbcd0ff);
        cloud (work, 20 - x * 0.8f, 53, 0.95f, 0xb8688c, 0x96547e); cloud (work, 170 - x * 0.9f, 58, 1.05f, 0xd07e8c, 0xa8627c); cloud (work, 290 - x * 0.85f, 48, 0.85f, 0xa65c88, 0x8a4c7a);
        town (work, t);
        if (fz > 0.02f) apart (fz, t);

        if (full) { std::memcpy (px, work, sizeof work); if (most < 1) return 0; dirty[0] = { 0, 0, W, H }; return 1; }
        return diff (px, dirty, most < (uint32_t) pond::MOST ? (int) most : pond::MOST);
    }
};
inline uint32_t render (void* mem, const e16_fx_view* v, uint32_t* px, uint32_t now, int full, e16_fx_rect* d, uint32_t most, uint32_t* next) { return static_cast<Sky*> (mem)->render (v, px, now, full != 0, d, most, next); }
const e16_fx_screen kScreen = { sizeof (e16_fx_screen), W, H, 3, sizeof (Sky), render };
}
