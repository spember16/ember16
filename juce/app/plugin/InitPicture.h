// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [initpage] The PLUGIN page's picture while an instrument stands at INIT: the same plain page on every instrument (user 2026-12-24,
// "a combination of a and b"): the empty night of the pictures with nobody there, and the sound as a glowing line on its horizon. It
// grows with what the track plays and takes its shape from the first four knobs. 260 x 95, shown x 3. UI thread; no allocation.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

struct InitPicture
{
    static constexpr int W = 260, H = 95, Z = 3, Y = 64;                    // Y = the horizon
    static constexpr int kTop = 24, kBottom = H;                            // the rows that move
    uint32_t px[W * H];
    bool built = false;
    float level = 0.0f, shown = -1.0f, turn = 0.0f, at[4] { -1, -1, -1, -1 };

    // true = the picture changed. peak = the track's output now (linear), v = four values 0..1, dt = seconds since the last call
    bool update (float peak, const float (&v)[4], float dt)
    {
        const float want = std::min (1.0f, std::sqrt (std::max (0.0f, peak)) * 1.25f);
        level = want > level ? want : std::max (want, level - dt * 1.8f); if (level < 0.02f) level = 0.0f;
        bool same = built && level == 0.0f && shown == 0.0f; for (int i = 0; i < 4; ++i) same = same && std::fabs (v[i] - at[i]) < 0.002f;
        if (same) return false;
        if (! built) back();
        if (level > 0.0f) turn += dt * 5.0f;
        for (int i = 0; i < 4; ++i) at[i] = v[i];
        shown = level; draw(); built = true;
        return true;
    }

private:
    uint32_t still[W * H];
    static uint32_t mix (uint32_t a, uint32_t b, float t)
    {
        uint32_t r = 0xff000000u; for (int s = 0; s < 24; s += 8) { const float x = (float) (a >> s & 255), y = (float) (b >> s & 255); r |= (uint32_t) (x + (y - x) * t + 0.5f) << s; }
        return r;
    }
    static float rnd (int i) { uint32_t n = (uint32_t) i * 0x9e3779b1u; n = (n ^ (n >> 15)) * 0x2c1b3c6du; n ^= n >> 13; return (float) (n & 0xffffu) / 65535.0f; }
    void back()
    {
        static const uint32_t sky[5] = { 0xff10142e, 0xff171c40, 0xff252a5c, 0xff40386e, 0xff634b7c };
        static const int bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
        {
            uint32_t c;
            if (y <= Y) { const float f = (float) y / (float) Y * 4.0f; const int i = std::min (3, (int) f); c = sky[f - (float) i > ((float) bayer[y & 3][x & 3] + 0.5f) / 16.0f ? i + 1 : i]; }
            else c = y < Y + 9 ? 0xff171a35u : y < Y + 19 ? 0xff121429u : 0xff0d0f20u;
            still[y * W + x] = c;
        }
        for (int i = 0; i < 40; ++i) { const int x = (i % 10) * 26 + (int) (rnd (i) * 22.0f), y = 2 + (i / 10) * 9 + (int) (rnd (i + 77) * 7.0f); still[y * W + x] = i % 5 == 0 ? 0xffd9cfe6u : 0xff7d7aa6u; }
        for (int y = -5; y <= 5; ++y) for (int x = -5; x <= 5; ++x) if (x * x + y * y <= 27) still[(15 + y) * W + 212 + x] = (x + 2) * (x + 2) + (y + 1) * (y + 1) <= 2 ? 0xffdcc795u : 0xfff4e3b4u;   // the moon
        for (int i = 0; i < 26; ++i) { const int x = (int) (rnd (i + 200) * 244.0f), y = Y + 8 + (int) (rnd (i + 300) * 20.0f); for (int k = 0; k < 5 + i % 7; ++k) still[y * W + x + k] = mix (still[y * W + x + k], 0xff4a4f86u, 0.35f); }
    }
    void draw()
    {
        std::memcpy (px, still, sizeof px);
        // at rest: a small wave, waiting. Knob 1 = how tight, 2 = how wide, 3 = its edge (round .. sharp), 4 = how high
        const float amp = 5.0f + at[3] * 3.0f + level * 24.0f, wide = 16.0f + at[1] * 52.0f, tight = 0.10f + at[0] * 0.38f, edge = at[2];
        const auto glow = [this] (int x, int y, uint32_t c, float t) { if (x >= 0 && x < W && y >= 0 && y < H) px[y * W + x] = mix (px[y * W + x], c, t); };
        int before = Y;
        for (int x = 0; x < W; ++x)
        {
            const float d = (float) (x - W / 2), env = std::exp (-(d / wide) * (d / wide)); const float s = std::sin (d * tight - turn);
            const float w = s * (1.0f - edge * 0.5f) + (s > 0.0f ? 1.0f : -1.0f) * std::pow (std::fabs (s), 0.25f) * edge * 0.5f;
            const int y = std::max (kTop, std::min (H - 4, Y - (int) std::lround (w * env * amp)));
            const float hot = std::min (1.0f, env * 1.6f); const uint32_t c = mix (0xff6b70b4u, mix (0xffff8a5cu, 0xffffd166u, level), hot);
            const int a = std::min (y, before), b = std::max (y, before);
            for (int q = a; q <= b; ++q) { px[q * W + x] = c; glow (x - 1, q, c, 0.12f + 0.22f * hot); glow (x + 1, q, c, 0.12f + 0.22f * hot); }
            for (int k = 1; k <= 3; ++k) { glow (x, a - k, c, (0.30f - 0.08f * (float) k) * hot * (0.5f + level * 0.5f)); glow (x, b + k, c, (0.30f - 0.08f * (float) k) * hot * (0.5f + level * 0.5f)); }
            const int m = Y + 10 + (Y - y) / 3; if ((x & 1) == 0 && hot > 0.25f) glow (x, std::max (Y + 3, std::min (H - 1, m + 4)), c, 0.16f * hot);     // its reflection
            before = y;
        }
    }
};
