// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// PLAITS' "Night Lab" screen: the pixel canvas and what a SCENE is. How to add one: docs/ENGINES.md 5c.
// A scene is one small file in scenes/ with three functions on the 260 x 95 grid (the host shows a pixel as 3 x 3):
//   b(o)     the still background. Drawn once when the scene comes up, then kept.
//   w(o, p)  water, reflections, drifting things. Drawn over b on every frame at FULL; once, frozen, below FULL.
//   f(o, p)  the creature. Drawn over both on every frame.
// The figure is drawn in its own small coordinates round (78, ..): o.at (dx, dy) puts it on the canvas (each function starts
// at 0, 0). Draw only with o.P / o.disc / o.sky and the scenery helpers: they clip, and they note the touched rows, so the screen finds out by
// itself what changed. UI thread only. Floats are for positions (one per shape); pixels are integer. No allocation.
#pragma once
#include <stdint.h>
#include <math.h>
#include <initializer_list>

namespace nl
{
constexpr int W = 260, H = 95;
constexpr float PI = 3.14159265f;

// what the picture is drawn from. h t m d = HARMONICS TIMBRE MORPH DECAY 0..1 (locks, LFO included), e = the note's
// envelope 0..1, age = seconds since the note started, now = a clock in seconds, key = the last MIDI note (-1 = none yet)
struct Pose { float h, t, m, d, e, age, now; int key; };

extern float sinTab[1025], rnTab[256], sparkTab[48];                  // built once by tables() (the screen's first open)
void tables();
inline float S (float x)                                // sin, from the table
{
    const float k = x * (1024.0f / (2.0f * PI));
    const float fl = floorf (k);
    const int i = (int) fl & 1023;
    return sinTab[i] + (sinTab[i + 1] - sinTab[i]) * (k - fl);
}
inline float C (float x) { return S (x + PI * 0.5f); }
inline float rn (int i) { return rnTab[i & 255]; }      // a fixed "random" number 0..1 for index i
inline float hash01 (uint32_t n)                         // a cheap "random" 0..1 that changes with every n (spray, falling water)
{
    n = (n ^ (n >> 15)) * 0x2c1b3c6du; n = (n ^ (n >> 12)) * 0x297a2d39u; n ^= n >> 15;
    return (float) (n & 0xffffffu) * (1.0f / 16777216.0f);
}
inline float cl (float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
inline float maxf (float a, float b) { return a > b ? a : b; }
inline float minf (float a, float b) { return a < b ? a : b; }
inline int mini (int a, int b) { return a < b ? a : b; }
inline int rnd (float x) { return (int) (x + 4096.5f) - 4096; }          // as JavaScript's Math.round
inline float mix (float a, float b, float t) { return a + (b - a) * t; }
inline float md (float x, float n) { return x - n * floorf (x / n); }

inline uint32_t mc (uint32_t a, uint32_t b, float t)     // a colour between two: distance, haze (backgrounds)
{
    uint32_t c = 0;
    for (int s = 0; s < 24; s += 8) c |= (uint32_t) rnd (mix ((float) (a >> s & 255), (float) (b >> s & 255), t)) << s;
    return c;
}

// a colour is 0xRRGGBB; A8 (c, a) = the same at opacity a (0..1), kept as "how transparent" in the top byte
inline uint32_t A8 (uint32_t c, float a) { return c | (uint32_t) (255 - rnd (cl (a) * 255.0f)) << 24; }

extern const uint32_t LAN[5], WIN[4];                   // the lantern and the window colours

struct Cv
{
    uint32_t* px;                                       // W x H, 0xffRRGGBB
    uint16_t x0[H], x1[H];                              // the touched span of each row (x0 >= x1: none)
    int ox = 0, oy = 0;                                 // where local (0, 0) lies: at()
    const uint32_t* lit = nullptr; int nLit = 0; int dim = 256;           // LIGHTS level: these colours at dim / 256

    void clearSpans() { for (int y = 0; y < H; ++y) { x0[y] = W; x1[y] = 0; } }
    void at (int dx, int dy) { ox = dx; oy = dy; }
    void rect (uint32_t c, int x, int y, int w, int h);
    void P (uint32_t c, float x, float y, float w = 1.0f, float h = 1.0f)
    {
        const int iw = rnd (w), ih = rnd (h);
        rect (c, rnd (x), rnd (y), iw < 1 ? 1 : iw, ih < 1 ? 1 : ih);
    }
    void disc (uint32_t c, float x, float y, float rx, float ry);         // an ellipse
    void tree (uint32_t c, float x, float y, int h);
    // ---- scenery, for b() (whole canvas width; dear ones only there)
    void sky (const uint32_t* cols, int n, float ground, uint32_t gc, bool stars = true);   // dithered bands, stars, ground
    template <int N> void sky (const uint32_t (&cols)[N], float ground, uint32_t gc, bool stars = true) { sky (cols, N, ground, gc, stars); }
    void stars (int bottom, int seed, uint32_t c = 0xd9cfe6, float many = 0.62f);  // one at most per cell of a jittered grid: no runs, no clumps
    void moon (float x, float y, float r, uint32_t c = 0xf4e3b4, uint32_t spot = 0xdcc795);
    void cloud (uint32_t c, float x, float y, float w);                    // flat below, two humps
    void ridge (uint32_t c, float base, float h, float len, float seed);   // rolling hills
    void peaks (uint32_t c, float base, float h, float gap, int seed, uint32_t snow = 0);      // mountains
    void forest (uint32_t c, float base, int least, int most, float gap, int seed);
    void house (uint32_t c, uint32_t win, int x, int base, int w, int h, int seed);            // a gable, a chimney, some lit windows
    // n dashes, evenly mixed over rows y0..y1; time t moves them (nearer = faster). Also for w().
    void water (uint32_t c, int y0, int y1, int n, int len, int seed, float t = 0.0f);
};

struct Scene
{
    void (*b) (Cv&);
    void (*w) (Cv&, const Pose&);                       // may be nullptr
    void (*f) (Cv&, const Pose&);
    float poses[3];                                     // level POSES: e jumps between these (quiet, half, loud)
    float lightsE;                                      // level LIGHTS: the creature stands still as at this e ...
    const uint32_t* lit; int nLit;                      // ... and only these colours come on and fade with the note
    uint16_t frameMs;                                   // at least this long between frames (0 = the level's rate); for
};                                                      // scenes that change most of the picture on every frame

void chordOf (float h, float t, int c[4]);              // the four notes of PLAITS' CHORDS / STRING MACHINE in the pictures
const Scene* sceneOf (int model);                       // scenes.cc: the table; never nullptr (the shared lantern)
extern const Scene kFallback;
}
