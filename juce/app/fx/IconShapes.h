// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] Helpers for code-drawn effect icons (fx::Def::icon). An icon is a function of a point in the 57x57 tile
// (x right, y down, pixel centres at +0.5) returning 0 = empty, 1 = front, 2 = middle, 3 = back: flat shapes in our icon tones
// (src/fxicons.h; the current tile in three blues). unknown loaded sets and new effects only: those we ship are
// drawn in tools/fx_icons_draw.js. fx/FxIcon.h
// rasterises it once (4x4 supersampled). Keep icons simple: a few strokes, no text, nothing animated.
#pragma once
#include <cmath>

namespace fx { namespace icon {
// distance from (x, y) to the segment (ax, ay)-(bx, by)
inline float segDist (float x, float y, float ax, float ay, float bx, float by)
{
    const float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((x - ax) * dx + (y - ay) * dy) / l2 : 0.0f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    const float px = ax + t * dx - x, py = ay + t * dy - y;
    return std::sqrt (px * px + py * py);
}
// a stroke of width w along a polyline of n points (xs, ys)
inline bool polyline (float x, float y, const float* xs, const float* ys, int n, float w)
{
    for (int i = 0; i + 1 < n; ++i) if (segDist (x, y, xs[i], ys[i], xs[i + 1], ys[i + 1]) <= w * 0.5f) return true;
    return false;
}
// a stroke of width w along y = f(x) for x in [x0, x1] (sampled every 0.5 px)
template <typename F> bool curve (float x, float y, float x0, float x1, float w, F f)
{
    if (x < x0 - w || x > x1 + w) return false;
    const float lo = x - w - 1.0f > x0 ? x - w - 1.0f : x0, hi = x + w + 1.0f < x1 ? x + w + 1.0f : x1;
    for (float a = lo; a < hi; a += 0.5f)                 // only the part of the curve near x
    {
        const float b = a + 0.5f < x1 ? a + 0.5f : x1;
        if (segDist (x, y, a, f (a), b, f (b)) <= w * 0.5f) return true;
    }
    return false;
}
inline bool disc (float x, float y, float cx, float cy, float r) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r; }
inline bool box (float x, float y, float x0, float y0, float x1, float y1) { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
// [uipolish] filled shapes for the icon box rule (docs/UI_STYLE.md section 6: ink inside stock's 42 x 37 icon box,
// centred in the 57 tile: x 7.5 .. 49.5, y 10 .. 47; flat filled shapes, no thin line art)
constexpr float kBoxX0 = 7.5f, kBoxX1 = 49.5f, kBoxY0 = 10.0f, kBoxY1 = 47.0f;
// a box with rounded corners (radius r)
inline bool rbox (float x, float y, float x0, float y0, float x1, float y1, float r)
{
    if (! box (x, y, x0, y0, x1, y1)) return false;
    const float cx = x < x0 + r ? x0 + r : x > x1 - r ? x1 - r : x, cy = y < y0 + r ? y0 + r : y > y1 - r ? y1 - r : y;
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}
// a filled triangle
inline bool tri (float x, float y, float ax, float ay, float bx, float by, float cx, float cy)
{
    const float d1 = (x - bx) * (ay - by) - (ax - bx) * (y - by);
    const float d2 = (x - cx) * (by - cy) - (bx - cx) * (y - cy);
    const float d3 = (x - ax) * (cy - ay) - (cx - ax) * (y - ay);
    const bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
    return ! (neg && pos);
}
// the area between y = top(x) and y = bottom for x in [x0, x1] (a filled curve)
template <typename F> bool under (float x, float y, float x0, float x1, float bottom, F top)
{
    return x >= x0 && x <= x1 && y <= bottom && y >= top (x);
}
}}
