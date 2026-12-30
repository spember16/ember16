// [pushlook2] The effects' pictures on Push: the same values and the same maths as the SP-16's big pages (src/fxpic_geo.h, src/fxpics.h,
// src/fxpage.c), drawn for Push's wide, low screen. View::fx (PushPicData.h FxPic) is filled by pages/PushFx.h from the project.
// Almost all of them move only when a value moves; the echoes, the room, the hit and the duck also run with the track's hits.
#pragma once
#include <cmath>
#include "PushView.h"

namespace push
{
namespace fxp
{
constexpr int kX = 0, kY = 58, kW = 960, kH = 78, kBot = kY + kH;
inline float a (const FxPic& p, int i) { return p.a[i] / 1000.0f; }
inline float lim (float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float yOf (float v) { return kBot - 1.0f - lim (v, 0.0f, 1.0f) * (kH - 3); }       // 0 bottom .. 1 top
// a line over the width, f (0..1) -> 0..1; area = filled down to `zero`, k = how strongly
template <typename F> inline void plot (Canvas& cv, F&& f, uint16_t c, int area = 0, float zero = 0.0f, bool thin = false, int step = 4)
{
    const uint16_t fc = blend565 (cv.theme->ground, c, area);
    float px = 0, py = yOf (f (0.0f));
    const float yz = yOf (zero);
    for (int x = step; x <= kW; x += step)
    {
        const float y = yOf (f ((float) x / kW));
        if (area) { const int t = (int) std::fmin (y, yz), b = (int) std::fmax (y, yz) + 1; cv.fill (x - step, t, step, b - t, fc); }
        if (thin) cv.line (px, py, (float) x, y, c); else cv.line2 (px, py, (float) x, y, c);
        px = (float) x; py = y;
    }
}
inline void dot (Canvas& cv, float x, float v, uint16_t c, float r = 5.0f) { cv.disc (lim (x, r, kW - r - 1), lim (yOf (v), kY + r, kBot - r), r, c); }
inline float curveAt (const FxPic& p, float u) { const float q = u * (FxPic::kCurve - 1); const int i = std::min (FxPic::kCurve - 2, (int) q); return (p.curve[i] + (p.curve[i + 1] - p.curve[i]) * (q - i)) / 1000.0f; }
inline float hz01 (float hz) { return std::log10 (std::fmax (20.0f, hz) / 20.0f) / 3.0f; }

// EQ, FILTER: the response, the sound that goes in behind it (dark: what is taken away, in colour: what comes out), a handle per band
inline void curve (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx; const Theme& T = *cv.theme;
    for (float f : { 100.0f, 1000.0f, 10000.0f }) cv.fill ((int) (kW * hz01 (f)), kY, 1, kH, look::line (cv));
    bool snd = false; for (uint8_t s : p.spec) snd |= s != 0;
    if (snd)
        for (int i = 0; i < FxPic::kSpec; ++i)
        {
            const float g = curveAt (p, (i + 0.5f) / FxPic::kSpec) - p.zero / 1000.0f, in = p.spec[i] / 255.0f;
            const int x = kW * i / FxPic::kSpec + 2, w = kW / FxPic::kSpec - 4, hi = (int) (in * kH * 0.85f), ho = std::max (0, std::min (kH, (int) (lim (in + (g < 0 ? g * 1.4f : g * 0.5f), 0.0f, 1.0f) * kH * 0.85f)));
            if (p.spec[i] == 0) continue;
            if (hi > ho) cv.fill (x, kBot - hi, w, hi - ho, look::line (cv));
            cv.fill (x, kBot - ho, w, ho, blend565 (T.ground, c, 12));
        }
    cv.fill (0, (int) yOf (p.zero / 1000.0f), kW, 1, look::line (cv));
    plot (cv, [&] (float u) { return curveAt (p, u); }, c, snd ? 0 : 5, p.bands > 1 ? p.zero / 1000.0f : 0.0f);
    float px = -99.0f;
    for (int i = 0; i < p.bands; ++i)
    {
        float x = lim (p.band[i].x * kW / 1000.0f, 10.0f, kW - 11.0f);
        if (x > px - 19.0f && x < px + 19.0f) x = px < kW - 40 ? px + 19.0f : px - 19.0f;       // two bands at one frequency: side by side
        px = x;
        const float y = lim (yOf (p.band[i].y / 1000.0f), kY + 8.0f, kBot - 8.0f);
        if (p.bands == 1) { cv.disc (x, y, 6.0f, T.max); continue; }
        cv.disc (x, y, 8.5f, p.band[i].on ? T.max : look::gray (cv));
        char t[4]; if (p.band[i].tag[0]) std::snprintf (t, sizeof t, "%.2s", p.band[i].tag); else std::snprintf (t, sizeof t, "%d", i + 1);
        look::text (cv, t, (int) x - 9, (int) y + 5, 19, 1, look::S, cv.day() ? kDark.max : T.ink);
    }
}
// REVERB: the room, as deep as ROOM SIZE; a hit runs to the back and home again, what it lit glows for DECAY
inline void room (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx; const Theme& T = *cv.theme;
    enum { N = 8 };
    const float size = a (p, 1), dec = a (p, 2), damp = a (p, 3), tone = a (p, 4), mix = 0.12f + 0.88f * a (p, 5), pre = 0.24f * a (p, 0);
    const float back = 0.62f - 0.5f * size, cross = 0.1f + 0.42f * size, fade = 0.12f + 2.2f * dec * dec;
    const uint16_t hot = tone < 0.5f ? blend565 (T.ground, c, 20 + (int) (24 * tone)) : blend565 (c, T.max, (int) (16 * (tone - 0.5f)));
    float glow[N + 1];
    for (int i = 0; i <= N; ++i)
    {
        const float z = (float) i / N, q = fade * (1.0f - 0.6f * damp * z);
        float g = 0.14f * std::exp (-z * 3.2f * (1.0f - dec));
        for (int k = 0; k < FxPic::kHits; ++k)
        {
            if (p.hit[k] == 0) continue;
            const float t = p.hitMs[k] * 0.001f - pre, lv = p.hit[k] / 127.0f, t0 = t - z * cross, t1 = t - (2.0f - z) * cross;
            if (t0 > 0.0f) g += lv * 0.55f * std::exp (-t0 / q);
            if (t1 > 0.0f) g += lv * 0.3f * (1.0f - 0.7f * damp) * std::exp (-t1 / q);
        }
        glow[i] = lim (g, 0.0f, 0.8f) * mix;
    }
    const float cx = kW * 0.5f, cy = kY + kH * 0.5f;
    const auto q = [&] (int i) { const float z = (float) i / N; return 1.0f / (1.0f + z * (1.0f / back - 1.0f)); };   // the depth, seen from the front
    for (int i = 0; i <= N; ++i)
    {
        const int w = (int) (kW * q (i)), h = (int) (kH * q (i));
        cv.fill ((int) cx - w / 2, (int) cy - h / 2, w, h, blend565 (T.ground, hot, 1 + (int) (glow[i] * 26)));
        cv.frame ((int) cx - w / 2, (int) cy - h / 2, w, h, blend565 (T.ground, hot, 6 + (int) (glow[i] * 26)));
    }
    for (int k = 0; k < 4; ++k)
    {
        const float sx = k & 1 ? 1.0f : -1.0f, sy = k & 2 ? 1.0f : -1.0f;
        cv.line (cx + sx * (kW * 0.5f - 1), cy + sy * (kH * 0.5f - 1), cx + sx * kW * 0.5f * back, cy + sy * kH * 0.5f * back, blend565 (T.ground, hot, 12));
    }
}
// DELAY, TAPE ECHO: the echoes going away: how far = TIME, how high = FEEDBACK; HI CUT / TONE dulls them; each lights as it sounds
inline void echo (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx; const Theme& T = *cv.theme;
    const bool tape = p.kind == FxPic::Tape;
    const float tau = std::fmax (0.01f, p.ms * 0.001f), fb = std::fmin (0.97f, a (p, 1) * (tape ? 1.1f : 1.0f)), dull = tape ? 1.0f - a (p, 2) : 1.0f - a (p, 2), mix = 0.3f + 0.7f * a (p, 5);
    const auto xAt = [] (float s) { return 10.0f + 940.0f * (1.0f - std::exp (-s / 1.4f)); };        // seconds, closer together the farther
    for (int s = 1; s <= 8; ++s) cv.fill ((int) xAt (0.5f * s), kY, 1, kH, s & 1 ? look::well (cv) : look::line (cv));
    if (tape)
    {   // the tape: FLUTTER shakes it
        const float fl = a (p, 4) * 5.0f; float py = kY + 8.0f;
        for (int x = 4; x <= kW; x += 4) { const float y = kY + 8.0f + fl * std::sin (x * 0.09f); cv.line2 ((float) x - 4, py, (float) x, y, look::gray (cv)); py = y; }
    }
    float amp = 1.0f;
    for (int k = 0; k < 40; ++k)
    {
        if (k > 0) amp *= fb;
        if (k > 0 && amp < 0.03f) break;
        const float x = xAt (k * tau); if (x > 946.0f) break;
        float lit = 0.0f;
        for (int h = 0; h < FxPic::kHits; ++h) if (p.hit[h]) { const float s = p.hitMs[h] * 0.001f - k * tau; if (s >= 0.0f && s < 0.8f) lit = std::fmax (lit, p.hit[h] / 127.0f * std::exp (-5.0f * s)); }
        const int h = std::max (3, (int) ((kH - 14) * amp * (k ? mix : 1.0f))), w = std::max (3, (int) ((xAt (k * tau + 0.03f) - x) * 1.4f));
        const uint16_t base = k == 0 ? look::gray (cv) : blend565 (c, look::faint (cv), std::min (26, (int) (32 * dull * (0.3f + 0.22f * k))));
        cv.fill ((int) x, kBot - h, w, h, blend565 (blend565 (T.ground, base, 22), T.max, (int) (lit * 26)));
        if (k > 0 && k <= 6 && w >= 12) { char t[4]; std::snprintf (t, sizeof t, "%d", k); look::text (cv, t, (int) x + w + 4, kBot - 2, 14, 0, look::S, look::gray (cv)); }
    }
    cv.fill (0, kBot, kW, 1, look::line (cv));
}
inline float lfo (float p, float shape) { const float s = std::sin (p * 6.2831853f), w = p - std::floor (p); return s + ((w < 0.5f ? 1.0f : -1.0f) - s) * shape; }
// TREMOLO: the level, AUTO PAN: the place between L and R, CHORUS: two voices over your sound. As fast as RATE, as far as DEPTH
inline void wave (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx;
    const float cyc = 762.0f / (4.0f * (190.0f - 166.0f * (p.bands ? p.band[0].x / 1000.0f : a (p, 0)))), dep = a (p, 1), mix = a (p, 5);
    for (int i = 1; i < 8; ++i) cv.fill (kW * i / 8, kY, 1, kH, i & 1 ? look::well (cv) : look::line (cv));
    if (p.kind == FxPic::Chorus)
    {
        const float mid = 0.42f + 0.18f * a (p, 3), off = a (p, 2) * 0.5f;
        cv.fill (0, (int) yOf (0.06f), kW, 2, look::gray (cv));
        if (off > 0.0f) plot (cv, [&] (float u) { return mid + 0.36f * dep * lfo (cyc * u + off, 0.0f); }, blend565 (cv.theme->ground, blend565 (c, cv.theme->max, 12), 12 + (int) (16 * mix)));
        plot (cv, [&] (float u) { return mid + 0.36f * dep * lfo (cyc * u, 0.0f); }, blend565 (cv.theme->ground, c, 14 + (int) (18 * mix)));
        look::text (cv, "YOUR SOUND", 10, kBot - 10, 120, 0, look::S, look::gray (cv));
        return;
    }
    const bool pan = p.kind == FxPic::Pan;
    const float sh = a (p, 2), off = pan ? 0.0f : a (p, 3) * 0.5f;
    const auto f = [&] (float q) { return pan ? 0.5f - 0.46f * dep * lfo (q, sh) : 0.97f - 0.9f * dep * 0.5f * (1.0f + lfo (q, sh)); };
    if (pan) cv.fill (0, kY + kH / 2, kW, 1, look::line (cv));
    if (off > 0.0f) plot (cv, [&] (float u) { return f (cyc * u + off); }, blend565 (cv.theme->ground, c, 14), 0, 0, true);
    plot (cv, [&] (float u) { return f (cyc * u); }, c, 6, pan ? 0.5f : 0.0f);
    if (pan) { look::text (cv, "L", 8, kY + 13, 20, 0, look::S, look::gray (cv)); look::text (cv, "R", 8, kBot - 4, 20, 0, look::S, look::gray (cv)); }
}
// FLANGER: the comb's teeth, PHASER: its dips (at the middle of the sweep; the range it sweeps is tinted)
inline void comb (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx;
    const bool ph = p.kind == FxPic::Phaser;
    const float w = a (p, 5) * 0.5f, fb = (ph ? 0.85f : 0.92f) * a (p, 4), width = a (p, 1);
    const float top = 300.0f * std::pow (60.0f, a (p, 3)), low = std::fmax (20.0f, top * std::pow (0.01f, width)), d = (0.1f + 6.9f * a (p, 3)) * 0.001f * (1.0f - 0.45f * width), mid = low + (top - low) * 0.125f;
    if (ph) { const int x0 = (int) (kW * hz01 (low)), x1 = (int) (kW * lim (hz01 (top), 0.0f, 1.0f)); cv.fill (x0, kY, x1 - x0, kH, blend565 (cv.theme->ground, c, 3)); for (float f : { 100.0f, 1000.0f, 10000.0f }) cv.fill ((int) (kW * hz01 (f)), kY, 1, kH, look::line (cv)); }
    else for (int i = 1; i < 5; ++i) cv.fill (kW * i / 5, kY, 1, kH, look::line (cv));
    plot (cv, [&] (float u)
    {
        const float an = ph ? -12.0f * std::atan (20.0f * std::pow (1000.0f, u) / mid) : -6.2831853f * 5000.0f * u * d, z = std::cos (an), s = std::sin (an);
        const float dr = 1.0f - fb * z, di = -fb * s, q = 1.0f / (dr * dr + di * di), re = 1.0f - w + w * (z * dr + s * di) * q, im = w * (s * dr - z * di) * q;
        return (10.0f * std::log10 (re * re + im * im + 1.5e-4f) + 30.0f) / 48.0f;
    }, c, 6, 0.0f, false, 3);
}
// RING MOD: your sound (its outline) and what the tone makes of it
inline void ringMod (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx;
    const float cyc = (2.0f + 38.0f * a (p, 0)) * 1.2f, mix = a (p, 5), dep = a (p, 1);
    const auto env = [] (float u) { return 0.44f * std::fabs (std::sin (u * 9.0f + 0.6f)) * (0.75f + 0.25f * std::sin (u * 17.0f)); };
    plot (cv, [&] (float u) { return 0.5f + env (u); }, look::gray (cv), 0, 0.5f, true); plot (cv, [&] (float u) { return 0.5f - env (u); }, look::gray (cv), 0, 0.5f, true);
    plot (cv, [&] (float u) { return 0.5f + env (u) * (1.0f - mix + mix * std::sin (6.2831853f * cyc * u * (1.0f + 0.3f * dep * std::sin (u * 6.28f)))); }, c, 8, 0.5f, false, 2);
}
// AUTO WAH: the peak where it rests, and how far the sound can push it (tinted; the far end as a second curve)
inline void wah (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx;
    const float f0 = 100.0f * std::pow (10.0f, a (p, 1)), q = 0.7f + 9.3f * a (p, 3), f1 = std::fmin (20000.0f, f0 * std::pow (2.0f, 5.0f * a (p, 2))), mix = a (p, 5);
    const int x0 = (int) (kW * hz01 (f0)), x1 = (int) (kW * hz01 (f1));
    cv.fill (x0, kY, std::max (1, x1 - x0), kH, blend565 (cv.theme->ground, c, 4));
    for (float f : { 100.0f, 1000.0f, 10000.0f }) cv.fill ((int) (kW * hz01 (f)), kY, 1, kH, look::line (cv));
    const auto at = [&] (float f, float u) { const float r = 20.0f * std::pow (1000.0f, u) / f, A = 1.0f - r * r, b = r / q, d = 1.0f / (A * A + b * b), re = r * b * d * mix + 1.0f - mix, im = r * A * d * mix; return (10.0f * std::log10 (re * re + im * im + 1e-6f) + 40.0f) / 62.0f; };
    plot (cv, [&] (float u) { return at (f1, u); }, blend565 (cv.theme->ground, c, 14), 0, 0, true);
    plot (cv, [&] (float u) { return at (f0, u); }, c, 6);
}
inline float satBend (int c, float x)
{
    if (c == 0) return x > 3.0f ? 1.0f : x < -3.0f ? -1.0f : x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
    if (c == 1) { const float y = x + 0.3f; return ((y > 3.0f ? 1.0f : y < -3.0f ? -1.0f : y * (27.0f + y * y) / (27.0f + 9.0f * y * y)) - 0.29126f) / 0.9151f; }
    const float u = lim (2.0f * x / 3.0f, -1.0f, 1.0f); return 1.5f * (u - u * u * u / 3.0f);
}
// DISTORTION, TAPE, LO-FI: gray = a wave going in, in colour = what comes out of these settings
inline void bend (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx;
    const auto in = [] (float u) { return 0.8f * (0.74f * std::sin (u * 37.7f) + 0.22f * std::sin (u * 113.1f)) * (0.72f + 0.28f * std::sin (u * 6.3f)); };
    cv.fill (0, kY + kH / 2, kW, 1, look::line (cv));
    if (p.kind == FxPic::Dist)
    {   // + the part of the sound it takes (LO .. HI)
        const float k = 1.0f + 24.0f * a (p, 0) * a (p, 0), nk = 1.0f / std::tanh (std::fmax (1.0f, k * 0.6f)), mix = a (p, 5);
        const int x0 = (int) (kW * std::fmin (a (p, 2), a (p, 3))), x1 = (int) (kW * std::fmax (a (p, 2), a (p, 3)));
        cv.fill (0, kBot - 5, kW, 5, look::line (cv)); cv.fill (x0, kBot - 5, std::max (2, x1 - x0), 5, blend565 (cv.theme->ground, c, 20));
        plot (cv, [&] (float u) { return 0.54f + 0.42f * in (u); }, look::gray (cv), 0, 0, true);
        plot (cv, [&] (float u) { const float x = in (u); return 0.54f + 0.42f * lim (x * (1.0f - mix) + std::tanh (x * k) * nk * mix, -1.0f, 1.0f); }, c, 0, 0, false, 3);
        return;
    }
    if (p.kind == FxPic::Sat)
    {
        const float dr = a (p, 1), pre = std::pow (10.0f, dr * 1.2f), mix = a (p, 4), tone = a (p, 3); const int ch = (int) (a (p, 0) * 2.0f + 0.5f);
        plot (cv, [&] (float u) { return 0.5f + 0.44f * in (u); }, look::gray (cv), 0, 0, true);
        plot (cv, [&] (float u) { const float x = in (u); const float y = dr < 0.005f ? x : satBend (ch, x * pre); return 0.5f + 0.44f * lim (x + (y - x) * mix, -1.0f, 1.0f); }, blend565 (blend565 (c, look::gray (cv), (int) (12 * std::fmax (0.0f, 0.5f - tone))), cv.theme->max, (int) (12 * std::fmax (0.0f, tone - 0.5f))), 0, 0, false, 3);
        return;
    }
    // LO-FI: steps as wide as REDUCTION, as high as BIT DEPTH; with a filter on, its curve over the right third
    static const int bits[17] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 24 };
    const int bi = (int) (a (p, 2) * 17.0f + 0.5f); const float lv = bi >= 17 || bi >= 12 ? 0.0f : (float) (1 << bits[bi]) * 0.5f, pre = std::pow (10.0f, a (p, 0) * 2.1f), mix = a (p, 5), hold = std::fmin (240.0f, 24.0f * std::pow (1000.0f, a (p, 1)) * 0.02f * 24.0f);
    const auto low = [&] (float u) { float x = lim (in (u) * pre, -1.0f, 1.0f); if (lv > 0.0f) x = lv <= 1.0f ? (x >= 0.0f ? 0.6f : -0.6f) : std::floor (x * lv + 0.5f) / lv; return in (u) * (1.0f - mix) + x * mix; };
    const float w = p.filter ? 0.66f : 1.0f;
    plot (cv, [&] (float u) { return u > w ? 0.5f : 0.5f + 0.44f * in (u); }, look::gray (cv), 0, 0, true);
    float px = 0, py = yOf (0.5f + 0.44f * low (0.0f)); const float st = std::fmax (3.0f, kW / std::fmax (4.0f, hold));
    for (float x = st; x <= kW * w; x += st) { const float y = yOf (0.5f + 0.44f * low (x / kW)); cv.fill ((int) px, (int) py, std::max (1, (int) (x - px) + 1), 2, c); cv.fill ((int) x, (int) std::fmin (py, y), 2, (int) std::fabs (y - py) + 2, c); px = x; py = y; }
    if (p.filter)
    {
        const int x0 = (int) (kW * 0.68f);
        cv.fill (x0, kY, kW - x0, kH, look::well (cv));
        float qy = yOf (curveAt (p, 0.0f));
        for (int x = x0 + 4; x <= kW; x += 4) { const float y = yOf (curveAt (p, (float) (x - x0) / (kW - x0))); cv.line2 ((float) x - 4, qy, (float) x, y, c); qy = y; }
    }
}
// COMPRESSOR, GLUE, LIMITER, MAXIMIZER: what goes in (sideways) against what comes out; the track's level now along the bottom and as a dot on the line
inline void comp (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx; const Theme& T = *cv.theme;
    const bool limit = p.kind == FxPic::Limit;
    static const float glueR[4] = { 1.5f, 2.0f, 4.0f, 10.0f };
    const float n0 = p.band[0].x / 1000.0f, n1 = p.band[1].x / 1000.0f;
    const float gain = limit ? 24.0f * n0 : 0.0f, ceil = limit ? (p.maxi ? -6.0f : -12.0f) * (1.0f - n1) : 0.0f;
    const float thr = limit ? ceil - gain : p.glue ? -40.0f + 40.0f * n0 : -52.0f + 52.0f * n0;
    const float ratio = p.glue ? glueR[(int) (lim (n1, 0.0f, 1.0f) * 3.0f + 0.5f)] : 1.0f + 29.0f * n1, k1 = 1.0f - 1.0f / ratio, kn = p.glue ? 6.0f : p.soft ? 9.0f : 0.0f;
    const auto out = [&] (float db) { if (limit) return std::fmin (db + gain, ceil); const float e = db - thr, o = kn > 0.0f && std::fabs (e) < kn ? (e + kn) * (e + kn) / (4.0f * kn) : e > 0.0f ? e : 0.0f; return db - o * k1; };
    const auto y01 = [&] (float db) { return (db + 60.0f) / 63.0f; };
    for (int i = 1; i < 5; ++i) { cv.fill (kW * i / 5, kY, 1, kH, look::line (cv)); char t[8]; std::snprintf (t, sizeof t, "%d", -60 + 12 * i); look::text (cv, t, kW * i / 5 + 5, kBot - 12, 40, 0, look::S, look::faint (cv)); }
    if (v.level > 0)
    {
        const int e = kW * v.level / 1000;
        cv.fill (0, kBot - 8, kW, 8, look::well (cv)); cv.fill (0, kBot - 8, e, 8, blend565 (T.ground, c, 22));      // (low: every line of it goes over the wire 30 times a second)
        dot (cv, (float) e, y01 (out (-60.0f + 60.0f * e / kW)), c, 4.0f);
    }
    cv.line (0, yOf (y01 (-60.0f)), kW - 1, yOf (y01 (0.0f)), look::gray (cv));
    plot (cv, [&] (float u) { return y01 (out (-60.0f + 60.0f * u)); }, c);
    dot (cv, kW * (thr + 60.0f) / 60.0f, y01 (out (thr)), T.max);
}
// IMAGER: how wide the sound is, low notes at the bottom, high at the top
inline void imager (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx;
    const float w = 0.5f * (1.0f + (a (p, 0) * 2.0f - 1.0f) * a (p, 4)), bal = a (p, 3) * 2.0f - 1.0f, f = a (p, 1), low = a (p, 2) > 0.5f ? 0.02f : 0.5f;
    for (int i = -2; i <= 2; ++i) cv.fill (kW / 2 + i * 230, kY, 1, kH, i == 0 ? look::gray (cv) : look::line (cv));
    for (int r = 0; r < 13; ++r)
    {
        const float h = 1.0f - (r + 0.5f) / 13.0f; float s = w;
        if (f > 0.0f) { const float t = lim ((h - (0.1f + 0.5f * f)) / 0.16f + 0.5f, 0.0f, 1.0f); s = low + (w - low) * t * t * (3.0f - 2.0f * t); }
        const int l = (int) (460 * s * (bal > 0.0f ? 1.0f - bal : 1.0f)), q = (int) (460 * s * (bal < 0.0f ? 1.0f + bal : 1.0f));
        cv.fill (kW / 2 - l, kY + r * 6, l + q + 1, 4, blend565 (cv.theme->ground, c, 20)); cv.fill (kW / 2 - l, kY + r * 6, 3, 4, cv.theme->max); cv.fill (kW / 2 + q - 2, kY + r * 6, 3, 4, cv.theme->max);
    }
    look::text (cv, "L", 6, kY + 13, 20, 0, look::S, look::gray (cv)); look::text (cv, "R", kW - 26, kY + 13, 20, 2, look::S, look::gray (cv));
}
// TRANSIENT: one hit close up: gray = before, in colour = after; a dot runs with each hit of the track
inline void transient (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx;
    const auto env = [] (float t) { return t < 0.0f ? 0.0f : t < 0.03f ? t / 0.03f : 0.25f * std::exp ((0.03f - t) * 14.0f) + 0.75f * std::exp ((0.03f - t) * 3.2f); };
    const float o = std::pow (10.0f, (a (p, 3) * 30.0f - 15.0f) / 20.0f);
    const auto after = [&] (float t) { const float e = env (t), w = std::exp (-(t > 0.03f ? t - 0.03f : 0.0f) / (0.03f + 0.1f * a (p, 2))), x = e * (1.0f + (a (p, 0) * 2.0f - 1.0f) * 0.75f * w) * (1.0f + (a (p, 1) * 2.0f - 1.0f) * 0.9f * (1.0f - w)) * o, q = e + (x - e) * a (p, 4); return a (p, 5) > 0.5f && q > 0.95f ? 0.95f : q; };
    const auto t = [] (float u) { return 1.05f * (u * 1.02f - 0.02f); };
    plot (cv, [&] (float u) { return env (t (u)) / 1.9f; }, look::gray (cv), 7);
    plot (cv, [&] (float u) { return after (t (u)) / 1.9f; }, c, 8, 0, false, 3);
    if (p.hit[0] && p.hitMs[0] < 1000) { const float s = p.hitMs[0] * 0.001f, x = (s / 1.05f + 0.02f) / 1.02f * kW; cv.fill ((int) x, kY, 1, kH, look::line (cv)); dot (cv, x, after (s) / 1.9f, cv.theme->max); }
}
// DUCKER: how far and how long the source pushes this track down; the dot runs with each of its hits
inline void duck (Canvas& cv, const View& v, uint16_t c)
{
    const auto& p = v.fx;
    const float dep = a (p, 5), x0 = 40.0f, xa = x0 + 26.0f + 250.0f * p.band[0].x / 1000.0f, xr = xa + 38.0f + 560.0f * p.band[1].x / 1000.0f;
    const auto shape = [] (float u, float n) { const float k = std::pow (100.0f, 2.0f * n - 1.0f); return std::fabs (k - 1.0f) < 0.02f ? u : (std::pow (k, u) - 1.0f) / (k - 1.0f); };
    const auto g = [&] (float x) { return x < x0 || x >= xr ? 1.0f : x < xa ? 1.0f - dep * shape ((x - x0) / (xa - x0), a (p, 1)) : 1.0f - dep * (1.0f - shape ((x - xa) / (xr - xa), a (p, 3))); };
    plot (cv, [&] (float u) { return g (u * kW) * 0.95f; }, c, 8, 0, false, 3);
    cv.fill ((int) x0, kY, 2, kH, p.source >= 0 ? cv.theme->max : look::faint (cv));
    char t[24]; if (p.source >= 0) std::snprintf (t, sizeof t, "TRACK %d HITS", p.source + 1); else PUSH_SET (t, "NO SOURCE");
    look::text (cv, t, (int) xr + 8 < 800 ? (int) xr + 12 : 800, kBot - 6, 150, 0, look::S, look::gray (cv));
    if (p.hit[0] && p.ms + p.ms2 > 0 && p.hitMs[0] < p.ms + p.ms2) { const float s = (float) p.hitMs[0], x = s < p.ms ? x0 + (xa - x0) * s / std::max (1, (int) p.ms) : xa + (xr - xa) * (s - p.ms) / std::max (1, (int) p.ms2); dot (cv, x, g (x) * 0.95f, cv.theme->max); }
}
} // namespace fxp

inline void drawFx (Canvas& cv, const View& v, uint16_t c)
{
    using namespace fxp;
    switch (v.fx.kind)
    {
        case FxPic::Curve: curve (cv, v, c); break;
        case FxPic::Room: room (cv, v, c); break;
        case FxPic::Echo: case FxPic::Tape: echo (cv, v, c); break;
        case FxPic::Trem: case FxPic::Pan: case FxPic::Chorus: wave (cv, v, c); break;
        case FxPic::Flanger: case FxPic::Phaser: comb (cv, v, c); break;
        case FxPic::Ring: ringMod (cv, v, c); break;
        case FxPic::Wah: wah (cv, v, c); break;
        case FxPic::Dist: case FxPic::Sat: case FxPic::Lofi: bend (cv, v, c); break;
        case FxPic::Comp: case FxPic::Limit: comp (cv, v, c); break;
        case FxPic::Imager: imager (cv, v, c); break;
        case FxPic::Trans: transient (cv, v, c); break;
        case FxPic::Duck: duck (cv, v, c); break;
        default: break;
    }
}
} // namespace push
