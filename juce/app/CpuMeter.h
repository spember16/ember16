// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pads] Header CPU meter (1.63, CPU_METER_SPEC.md): audio-engine load = time the engine took for a block / the
// block's duration, measured in Engine::render. "CPU nn%" + a 10-segment bar in the status bar left of MIDI IN
// (label x 501, number right-aligned to x 557, bar x 560-599, y 12, h 10; MIDI IN starts at 606), on every page. Average over 50 ms with fast attack / ~200 ms
// release; any single block >= 100 % turns the whole bar red for 1 s (overload latch). Colours: label grey
// (90,105,115), white below 60 %, amber 60-79 %, red from 80 %. Drawn in code (1.63 used 113 palette PNGs; none
// copied). UTILITY > SCREEN > CPU METER (ENABLE / DISABLE) shows / hides it; kept in our settings XML.
#pragma once
#include "Engine.h"
#include "JuceRenderer.h"
#include "PadCore.h"

class CpuMeter
{
public:
    static juce::Rectangle<int> area() { return { 498, 6, 100, 16 }; }

    // every 5 ms; true when the shown value changed (repaint area())
    bool tick (Engine& e, double now)
    {
        if (now < next) return false;
        next = now + 0.05;
        double sum, peak; long n;
        e.cpuTake (sum, n, peak);
        const long dn = n - lastN; const double ds = sum - lastSum;
        lastN = n; lastSum = sum;
        const double avg = dn > 0 ? ds / (double) dn : 0.0;
        logSum += avg; ++logN; logPeak = std::max (logPeak, peak);
        shown.update (avg, peak, now);
        // [unitfix] the number repaints at most once a second (it jittered 3 <-> 4 % at idle: up to 20 HOME repaints
        // a second on the unit); a bar segment or the overload latch still repaints at once
        const bool bar = shown.lastSeg != paintedSeg || shown.lastOver != paintedOver;
        if (! bar && (shown.lastPct == paintedPct || now - paintedAt < 1.0)) return false;
        paintedPct = shown.lastPct; paintedSeg = shown.lastSeg; paintedOver = shown.lastOver; paintedAt = now;
        return true;
    }

    int loadPct() const { return shown.lastPct; }                    // [gpu] the shown load (UiThrottle)

    // for the "alive" log line: average and worst block load since the last call (percent)
    juce::String takeLog()
    {
        const auto s = "cpu avg " + juce::String (logN ? 100.0 * logSum / logN : 0.0, 1) + "% peak " + juce::String (100.0 * logPeak, 1) + "%";
        logSum = logPeak = 0.0; logN = 0;
        return s;
    }

    void paint (JuceRenderer& r, juce::Graphics& g)
    {
        if (! g.getClipBounds().intersects (area())) return;
        r.run (g, [this] (emit_fn emit, void* c) { walk (emit, c); });
    }

private:
    pads::CpuShown shown;
    int paintedPct = -2, paintedSeg = -2; bool paintedOver = false; double paintedAt = -10.0;   // [unitfix]
    double next = 0.0, lastSum = 0.0;
    long lastN = 0;
    double logSum = 0.0, logPeak = 0.0; long logN = 0;
    char text[16] {};

    static void fill (emit_fn emit, void* c, int x, int y, int w, int h, uint32_t argb)
    {
        draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; emit (c, &o);
    }
    void walk (emit_fn emit, void* c)
    {
        const int pct = shown.lastPct < 0 ? 0 : shown.lastPct, seg = shown.lastSeg < 0 ? 0 : shown.lastSeg;
        draw_op_t o {};
        o.kind = OP_TEXT; o.text = "CPU"; o.x = 501; o.y = 21; o.w = 26; o.h = 17; o.clip_y = 6; o.align = 0; o.size = 14;
        o.xscale = 85; o.argb = 0xff5a6973; emit (c, &o);
        std::snprintf (text, sizeof text, "%d%%", juce::jmin (999, pct));
        o.text = text; o.x = 526; o.w = 31; o.align = 2; o.argb = 0xffced3de; emit (c, &o);   // "CPU" = 22 px, "100%" = 31 px at 14 / 85 % (Mac text_width) [lead] the draw call had slipped into this comment: digits never drawn
        for (int k = 0; k < 10; ++k)
        {
            uint32_t col = 0xff2a2f33;                                         // unlit segment
            if (shown.lastOver) col = 0xffe0302a;
            else if (k < seg) col = k >= 8 ? 0xffe0302a : k >= 6 ? 0xffe8a020 : 0xffced3de;
            fill (emit, c, 560 + k * 4, 12, 3, 10, col);
        }
    }
};
