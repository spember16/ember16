// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [saver] The EMBER screen saver (UTILITY > SCREEN > SCREEN SAVER: GLOW / PADS ONLY / BLACK = stock / OFF). After the
// stock 5 minutes everything goes dark but pad 16, the ember: it breathes, and every fourth breath runs out from it over
// the pads and the steps and sinks back. GLOW: its light also falls onto the screen, with a few sparks. A touch: the fire
// catches from pad 16 and the page is back (~0.5 s). Pure C++ (no JUCE): tools/saver_test.cpp. UI thread only.
//
// Cheap by construction: a point of the screen only knows how far it is from pad 16, so a picture is a table of 700
// colours (x 16 for the RGB565 dither) looked up per pixel, and that table comes from tables too: no exp / pow while it
// runs. The picture is 400 x 240 and shown twice as big. (User 2026-12-28: it made the unit warmer than it should be: the
// first version, 800 x 480 at 17 a second, took 18 ms a picture there.) every() says how long a picture may stand.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace saver
{
enum Style { Glow = 0, PadsOnly, Black, Off, kStyles };                 // UtilityPage: 4 choices
inline const char* styleName (int s) { static const char* n[kStyles] = { "GLOW", "PADS ONLY", "BLACK", "OFF" }; return n[s < 0 || s >= kStyles ? 0 : s]; }

// what the lamps show: rgb 0..74, keep = how much of the app's own colour stays (255 = all of it); ch 0..15 steps, 16..31 pads
struct Lamps { uint8_t rgb[32][3], keep[32]; bool buttons; };        // buttons: the one-colour lamps as the app has them
inline void (*lampsOut) (const Lamps*) = nullptr;                    // Main: panel_saver (nullptr = the lamps are the app's again)

class Core
{
public:
    static constexpr int W = 400, H = 240, ZOOM = 2;
    static constexpr double kBreath = 4.6, kSleep = 1.2, kWake = 0.62;      // seconds: one breath, falling asleep, waking
    static constexpr int kEvery = 4;                                         // a breath in so many runs out over the machine

    bool on() const { return state != Idle; }
    bool waking() const { return state == Wake; }
    int style() const { return st; }
    double since() const { return t0; }
    // the page under it cannot be seen: it need not be drawn
    bool covers (double now) const { return state == Run && now - t0 >= kSleep; }

    // seconds until the next picture is worth making: a breath running out, waking and falling asleep move, the rest hardly
    double every (double now) const { if (state == Wake) return 0.029; const double t = now - t0, a = waveAt (t); return t < kSleep + 0.4 || (a >= 0 && a < 2.6) ? 0.078 : 0.138; }
    void start (double now, int s)
    {
        st = s; t0 = now; state = Run; burning = false;
        if (st == Glow) prepare();
    }
    void wake (double now) { if (state == Run) { tWake = now; state = Wake; } }
    void stop() { state = Idle; }
    // false once: the wake is over, everything is the app's again
    bool tick (double now) { if (state == Wake && now - tWake >= kWake) { state = Idle; return false; } return on(); }

    // ---- the fire (distances in drawing units of the unit's top view, pad 16 = 0) ----
    static double flicker (double t, int i) { return 0.88 + 0.06 * std::sin (t * 5.1 + i * 1.7) + 0.04 * std::sin (t * 11.3 + i * 2.9); }
    static double breath (double t) { return std::pow (0.5 - 0.5 * std::cos (6.283185307179586 * t / kBreath), 1.6); }
    static double waveAt (double t)                                          // seconds since the last breath that ran out; < 0 = none yet
    {
        const double first = kBreath * 2.4, every = kBreath * kEvery;
        return t < first ? -1.0 : std::fmod (t - first, every);
    }
    static double wave (double d, double a)                                  // on the lamps
    {
        a -= d / kSpeed;
        return a <= 0 ? 0 : (1 - std::exp (-a * 4.5)) * std::exp (-a * 1.35) * std::exp (-d / 1700.0);
    }
    static double padHeat (int i, double t)
    {
        const double d = padDist (i), b = breath (t), a = waveAt (t);
        const double w = a < 0 ? 0 : wave (d, a);
        if (i == 15) return (0.60 + 0.62 * b + 0.45 * w) * flicker (t, 3);
        const double q = (d - 100) / 70, near = 0.20 * b * std::exp (-q * q);          // the light on its neighbours
        return std::max (near, 1.75 * w * flicker (t, i));
    }
    static double stepHeat (int i, double t) { const double a = waveAt (t); return a < 0 ? 0 : 1.35 * wave (stepDist (i), a) * flicker (t, i); }
    // the loading picture's coal: deep red 30 / 4 / 0 .. ember 74 / 21 / 0; hotter = a little lighter, never lemon yellow
    static void lampColour (double h, uint8_t* c)
    {
        h = std::max (0.0, h);
        c[0] = (uint8_t) std::min (74.0, 74 * std::pow (h, 1.3) + 0.5);
        c[1] = (uint8_t) std::min (29.0, h < 1 ? 21 * h * h + 0.5 : 21.5 + 9 * (h - 1));
        c[2] = (uint8_t) std::min (5.0, 6 * std::max (0.0, h - 1) + 0.5);
    }
    void lamps (double now, Lamps& l) const
    {
        const double t = now - t0, in = smooth (t / kSleep), u = now - tWake;
        l.buttons = state == Wake || t < kSleep * 0.5;
        for (int ch = 0; ch < 32; ++ch)
        {
            const bool pad = ch >= 16; const int i = ch & 15;
            const double d = pad ? padDist (i) : stepDist (i);
            double h = pad ? padHeat (i, state == Wake ? tWake - t0 : t) : stepHeat (i, state == Wake ? tWake - t0 : t), keep = 1 - in;
            if (state == Wake)
            {
                const double a = u - 0.02 - d / kFireLamps;                 // the fire arrives, then the app's own colour
                if (a >= 0) h = h * std::max (0.0, 1 - a * 9) + 1.9 * std::exp (-a * 9);
                keep = smooth ((a - 0.10) * 5);
            }
            uint8_t c[3]; lampColour (h * (state == Wake ? 1 : in), c);
            for (int k = 0; k < 3; ++k) l.rgb[ch][k] = (uint8_t) (c[k] * (1 - keep) + 0.5);
            l.keep[ch] = (uint8_t) (255 * keep + 0.5);
        }
    }

    // ---- GLOW: the light on the screen, 0xAARRGGBB straight alpha (alpha < 255 while falling asleep / waking) ----
    const uint32_t* pixels() const { return px.data(); }
    void picture (double now)
    {
        if (px.empty()) return;
        if (state == Wake && burning) { fire (now - tWake); return; }          // the glow stands still under it: drawn once
        const double t = (state == Wake ? tWake : now) - t0;
        const uint32_t alpha = state == Wake ? 255u : (uint32_t) (255 * smooth (t / (kSleep * 0.75)) + 0.5);
        glowTable (t, smooth ((t - 0.3) / kSleep), alpha);
        for (int y = 0; y < H; ++y)
        {
            const uint16_t* s = dist.data() + (size_t) y * W; uint32_t* o = px.data() + (size_t) y * W;
            const uint32_t* b[4]; for (int k = 0; k < 4; ++k) b[k] = table.data() + (size_t) ((y & 3) * 4 + k) * kN;
            for (int x = 0; x < W; x += 4) { o[x] = b[0][s[x]]; o[x + 1] = b[1][s[x + 1]]; o[x + 2] = b[2][s[x + 2]]; o[x + 3] = b[3][s[x + 3]]; }
        }
        sparks (t, alpha);
        if (state == Wake) { burning = true; fire (now - tWake); }
    }

private:
    enum State { Idle, Run, Wake };
    static constexpr double kSpeed = 430, kFire = 2300, kFireLamps = 3300;                       // units / s: the breath, the waking fire
    static constexpr int kN = 700;                                           // units from kNear on
    static constexpr double kNear = 140;
    static double smooth (double x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
    static double padDist (int i) { static const int x[4] = { 294, 441, 588, 736 }, y[4] = { 601, 481, 361, 241 }; return std::hypot (x[i & 3] - 736.0, y[i >> 2] - 241.0); }
    static double stepDist (int i) { return std::hypot (125 + i * 77.9 - 736, 846.0 - 241); }

    int st = Glow; State state = Idle; double t0 = 0, tWake = 0; bool burning = false;
    std::vector<uint32_t> px, table, flame, heat;
    std::vector<float> near, far, run, light;                                // fall-off by distance (short, long); the breath by time (1/200 s); heat -> r g b steps
    std::vector<uint16_t> dist, jag;                                          // distance of a pixel; the same with a flame's edge
    std::vector<uint8_t> tex;                                                // 0..7: how bright the flame is there

    static float hash (int x, int y, int s) { uint32_t h = (uint32_t) x * 374761393u + (uint32_t) y * 668265263u + (uint32_t) s * 1274126177u; h = (h ^ (h >> 13)) * 1274126177u; return (float) ((h ^ (h >> 16)) & 0xffff) / 65535.0f; }
    static float noise (float x, float y, int s)
    {
        const int i = (int) x, j = (int) y; float a = x - (float) i, b = y - (float) j; a = a * a * (3 - 2 * a); b = b * b * (3 - 2 * b);
        const float p = hash (i, j, s) * (1 - a) + hash (i + 1, j, s) * a, q = hash (i, j + 1, s) * (1 - a) + hash (i + 1, j + 1, s) * a;
        return p * (1 - b) + q * b;
    }
    void prepare()                                                           // once, at the first GLOW: nothing else is going on then
    {
        if (! px.empty()) return;
        near.resize (kN); far.resize (kN); run.resize (1200); light.resize (3 * 1024);
        for (int i = 0; i < kN; ++i) { const double e = std::max (0.0, kNear + i - 150); near[(size_t) i] = (float) std::exp (-e / 105); far[(size_t) i] = (float) std::exp (-e / 330); }
        for (int i = 0; i < 1200; ++i) { const double a = i / 200.0; run[(size_t) i] = (float) ((1 - std::exp (-(a * 2.6) * (a * 2.6))) * std::exp (-a * 1.5)); }
        for (int i = 0; i < 1024; ++i) { const double h = i / 800.0 * (i / 800.0); light[(size_t) i * 3] = (float) (show (std::pow (h, 1.25)) * 31); light[(size_t) i * 3 + 1] = (float) (show (0.17 * std::pow (h, 1.9)) * 63); light[(size_t) i * 3 + 2] = (float) (show (0.018 * std::pow (h, 2.4)) * 31); }
        px.resize ((size_t) W * H); table.resize ((size_t) kN * 16); dist.resize (px.size()); jag.resize (px.size()); tex.resize (px.size());
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
            {
                const double d = std::hypot (891 + x * 572.0 / W - 736, 198 + y * 343.0 / H - 241);
                const float n = noise (x / 17.0f, y / 17.0f, 1) * 0.52f + noise (x / 8.0f, y / 8.0f, 2) * 0.27f + noise (x / 3.5f, y / 3.5f, 3) * 0.14f + noise (x / 1.5f, y / 1.5f, 4) * 0.07f;
                const float slow = noise (x / 75.0f, y / 75.0f, 5);
                const size_t k = (size_t) y * W + (size_t) x;
                dist[k] = index (d + (slow - 0.5) * 26); jag[k] = index (d + (n - 0.2) * 190);
                tex[k] = (uint8_t) std::min (7, std::max (0, (int) (n * 12 - 2)));
            }
    }
    static uint16_t index (double d) { return (uint16_t) std::min (kN - 1, std::max (0, (int) (d - kNear))); }
    static double show (double lin) { return std::pow (1 - std::exp (-1.9 * lin), 1 / 2.2); }     // light -> picture value 0..1
    void glowTable (double t, double level, uint32_t alpha)
    {
        static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
        const float glow = (float) ((0.10 + 0.95 * breath (t)) * flicker (t, 3) * 0.55 * level), wa = (float) waveAt (t), lv = (float) level;
        for (int i = 0; i < kN; ++i)
        {
            float h = glow * near[(size_t) i];
            if (wa >= 0) { const float a = (wa - (float) (kNear + i) * (float) (1 / kSpeed)) * 200.0f; if (a > 0 && a < 1199) h += lv * far[(size_t) i] * run[(size_t) (int) a]; }
            const float* const v = light.data() + 3 * (size_t) std::min (1023, (int) (std::sqrt (h) * 800.0f + 0.5f));     // (finer in the dark, where a step would show as a ring)
            for (int k = 0; k < 16; ++k)                                     // the unit's screen is RGB565: dithered here
            {
                const float q = ((float) bayer[k] + 0.5f) * (1 / 16.0f);
                const uint32_t r = std::min (31u, (uint32_t) (v[0] + q)), g = std::min (63u, (uint32_t) (v[1] + q)), l = std::min (31u, (uint32_t) (v[2] + q));
                table[(size_t) k * kN + (size_t) i] = alpha << 24 | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (l << 3 | l >> 2);
            }
        }
    }
    void sparks (double t, uint32_t alpha)
    {
        const double wa = waveAt (t); const int wn = wa < 0 ? 0 : (int) ((t - wa) / kBreath + 0.5);
        for (int i = 0; i < 30; ++i)
        {
            double a, x0; int gen; const bool few = i < 8;                   // a few all the time by the edge, more with a breath
            if (few) { const double c = 5.5 + i * 0.83; const double q = t / c + hash (i, 1, 7); gen = (int) q; a = (q - gen) * c; x0 = -5 + 130 * hash (i, gen, 8); }
            else { if (wa < 0) continue; gen = wn; a = wa - 0.4 - 1.9 * hash (i, gen, 9); x0 = 640 * hash (i, gen, 10); }
            const double life = 1.8 + 1.8 * hash (i, gen, 11);
            if (a < 0 || a >= life) continue;
            const double p = 6.28 * hash (i, gen, 12), x = x0 + (20 + 55 * hash (i, gen, 13)) * a + 10 * std::sin (p + a * 2.6), y = 130 + 300 * hash (i, gen, 14) - (25 + 55 * hash (i, gen, 15)) * a;
            const double q = a / life, s = std::min (1.0, a * 6) * std::pow (1 - q, 0.8);
            for (int dy = -1; dy <= 2; ++dy)
                for (int dx = -1; dx <= 2; ++dx)
                {
                    const int X = (int) std::floor (x * 0.5) + dx, Y = (int) std::floor (y * 0.5) + dy;
                    if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
                    const double r2 = (X - x * 0.5) * (X - x * 0.5) + (Y - y * 0.5) * (Y - y * 0.5), k = s * std::exp (-r2 / 0.55);
                    uint32_t& o = px[(size_t) Y * W + (size_t) X];
                    const uint32_t R = std::min (255u, (o >> 16 & 255) + (uint32_t) (255 * k)), G = std::min (255u, (o >> 8 & 255) + (uint32_t) ((150 - 60 * q) * k)), B = std::min (255u, (o & 255) + (uint32_t) (60 * (1 - q) * k));
                    o = alpha << 24 | R << 16 | G << 8 | B;
                }
        }
    }
    void fire (double u)                                                     // over the glow: the flame's edge runs right, behind it the page
    {
        // colours from a table over the heat: the pads are read on this thread, a touch must not wait for the picture
        if (flame.empty())
        {
            flame.resize ((size_t) kN * 8); heat.resize (512);
            for (int i = 0; i < 512; ++i)
            {
                const double h = i / 256.0, v[3] = { show (1.55 * std::pow (h, 1.5)), show (0.42 * std::pow (h, 2.5)), show (0.055 * std::pow (h, 3.6)) };
                heat[(size_t) i] = (uint32_t) (255 * v[0]) << 16 | (uint32_t) (255 * v[1]) << 8 | (uint32_t) (255 * v[2]);
            }
        }
        const double end = u > 0.36 ? smooth ((kWake - u) / (kWake - 0.36)) : 1;
        for (int i = 0; i < kN; ++i)
        {
            const double a = u - 0.02 - (double) i / kFire;
            uint32_t* o = flame.data() + i;
            if (a < 0) { for (int k = 0; k < 8; ++k) o[(size_t) k * kN] = 0; continue; }
            const double h = 1.7 * std::min (1.0, 0.30 + a * 26) * std::exp (-a * 11), al = std::min (1.0, std::exp (-(a - 0.045) * 13)) * end;
            const uint32_t A = std::max (1u, (uint32_t) (255 * al + 0.5)) << 24;
            for (int k = 0; k < 8; ++k) o[(size_t) k * kN] = A | heat[(size_t) std::min (511, (int) (256 * h * (0.55 + 0.11 * k)))];
        }
        for (size_t p = 0; p < px.size(); ++p) if (const uint32_t c = flame[(size_t) tex[p] * kN + jag[p]]) px[p] = c;
    }
};
} // namespace saver
