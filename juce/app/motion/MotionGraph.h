// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixermotion] the MOTION page's lane picture (user 2026-12-01: smooth like the playback). The lane is turned into the
// player's own table (motion::build: a line between points up to 2 steps apart, a hold across longer gaps with the
// jump spread over the slot before the next point, the loop end gliding back to the start), read linearly inside a
// slot = one polyline vertex per slot edge, stroked anti-aliased (switch-like FX parameters: hold, then a step). One
// image per lane, built only when the lane / loop / ON-OFF changes; the page draws the playhead over it.
#pragma once
#include <JuceHeader.h>
#include "Motion.h"
#include "MotionUi.h"
#include "../fx/stock/StockFx.h"

namespace motionui
{
constexpr uint32_t kGraphBg = 0xff0a0d10u, kGraphTick = 0xff3a4248u, kGraphOff = 0xff4a5358u;
// value -> y inside a picture of height h for the range lo..hi (shared with the test)
inline float graphY (float v, float lo, float hi, int h) { return (float) (h - 3) - (v - lo) / (hi - lo) * (float) (h - 6); }

template <typename Stepped>
juce::Image laneImage (const motion::Lane* lane, int loopStart, int loopLen, bool off, int w, int h, Stepped&& stepped,
                       float* rangeLo = nullptr, float* rangeHi = nullptr)
{
    juce::Image im (juce::Image::ARGB, w, h, true);
    juce::Graphics g (im);
    g.fillAll (juce::Colour (kGraphBg));
    const int n = juce::jmax (1, loopLen * motion::kRes);
    g.setColour (juce::Colour (kGraphTick));
    for (int s = 0; s <= n / motion::kRes; s += 4) g.fillRect (s * motion::kRes * w / n, h - 2, 1, 2);   // beat ticks
    if (lane == nullptr) return im;
    motion::Set one;
    one.lanes.push_back (*lane);
    one.lanes.back().off = false;
    int ls[16] {}, ll[16] {};
    ls[lane->track & 15] = loopStart; ll[lane->track & 15] = loopLen;
    std::unique_ptr<const motion::Snap> snap (motion::build (one, ls, ll, stepped));
    if (snap == nullptr || snap->n < 1) return im;
    auto& p = snap->lane[0];
    if (fx::echoTimeDest (p.dest))                          // [echotimes] an added DELAY TIME: drawn at its place in the range
        for (int i = p.lo; i < p.hi; ++i)
            if (p.d[i] >= (float) fx::kEchoAdded) p.d[i] = (float) fx::echoPos (fx::stock::kInsertDelayType.params[0], (int32_t) std::lround (p.d[i]));
    const int L = p.hi - p.lo;
    float lo = 1e9f, hi = -1e9f;
    for (int i = p.lo; i < p.hi; ++i) { lo = std::min (lo, p.d[i]); hi = std::max (hi, p.d[i]); }
    if (hi - lo < 1e-3f) { lo -= 1.0f; hi += 1.0f; }
    if (rangeLo != nullptr) *rangeLo = lo;
    if (rangeHi != nullptr) *rangeHi = hi;
    auto X = [&] (int slot) { return (float) slot * (float) (w - 1) / (float) L; };
    juce::Path path;
    path.startNewSubPath (X (0), graphY (p.d[p.lo], lo, hi, h));
    for (int k = 1; k <= L; ++k)
    {
        const float v = k < L ? p.d[p.lo + k] : p.d[p.lo];                   // the loop end glides to the start
        if (p.stepped) path.lineTo (X (k), graphY (p.d[p.lo + k - 1], lo, hi, h));   // switch-like: hold, then the step
        path.lineTo (X (k), graphY (v, lo, hi, h));
    }
    g.setColour (juce::Colour (off ? kGraphOff : kCyan));
    g.strokePath (path, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    return im;
}
}
