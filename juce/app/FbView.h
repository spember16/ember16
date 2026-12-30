// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [ember16-612] The Shell drawn by the CPU straight onto the framebuffer, with no X window (Linux 6.12, stage B4 of
// the 6.12 port plan: there is no X server on 6.12). The same damage model as GpuView: Shell::repaint feeds a damage
// list; every UI tick (5 ms) with damage, at most 60 frames/s (30 for 3 s after an audio xrun or >= 80 % audio load),
// Shell::paint (the theme included) runs into one 800x480 ARGB image clipped to the damage, and the changed
// rectangles are converted and copied into the mmapped /dev/fb0 (src/plat/plat_display.h plat_display_sw_*).
// [display-612] Page flipping (src/plat/mainline/plat_display_mainline.h): the changed area goes into the hidden page,
// which is shown at the next vertical blank; while a flip is pending the tick paints nothing and keeps the damage.
// Without a second page (SP16_FB_MODE=single, or an old kernel) it is the single buffer as before (can tear).
// The alive line logs the paint / present times through frametime.
#pragma once
#include <JuceHeader.h>
#include <functional>
#include <cstring>
#include "Log.h"
extern "C" {
#include "../../src/frametime.h"
}
#include "../../src/plat/plat_display.h"

#if SP16_PLAT_STOCK
class FbView
{
public:
    using PaintFn = std::function<void (juce::Graphics&)>;
    juce::String why;

    ~FbView() { stop(); }

    bool start (PaintFn paintFn)
    {
        char err[160] = "";
        if (plat_display_sw_open (&scr, err, sizeof err) != 0) { why = err; return false; }
        paint = std::move (paintFn);
        img = juce::Image (juce::Image::ARGB, scr.w, scr.h, true, juce::SoftwareImageType());
        logLine ("display: CPU drawing straight to " + juce::String (scr.desc));
        ft_backend ("cpu-fb");
        damageAll();
        return true;
    }
    void stop() { plat_display_sw_close (&scr); }
    bool active() const { return scr.mem != nullptr; }

    void damage (juce::Rectangle<int> r) { r = r.getIntersection ({ 0, 0, scr.w, scr.h }); if (! r.isEmpty()) dirty.add (r); }
    void damageAll() { dirty.clear(); dirty.add ({ 0, 0, scr.w, scr.h }); }

    void tick (double now, int loadPct, long xruns)
    {
        if (now >= nextSample)                                               // as GpuView's UiThrottle
        {
            nextSample = now + 0.25;
            if (xruns > lastXruns || loadPct >= 80) throttleUntil = now + 3.0;
            lastXruns = xruns;
        }
        if (dirty.isEmpty() || scr.mem == nullptr) return;
        if (now - lastFrame < (now < throttleUntil ? 1.0 / 30.0 : 1.0 / 60.0) - 0.002) return;
#if ! SP16_PLAT_STOCK
        if (! plat_display_sw_ready (&scr)) return;                          // [display-612] last flip not shown yet
#endif
        lastFrame = now;
        juce::RectangleList<int> d;
        d.swapWith (dirty);
        d.consolidate();
        {
            juce::Graphics g (img);
            g.reduceClipRegion (d);
            g.fillAll (juce::Colours::black);                                // as the theme path: no old pixels under
            paint (g);
        }
        ft_present_begin();
#if ! SP16_PLAT_STOCK
        if (scr.nbuf > 1)                                                    // [display-612] page flip: the hidden page
        {                                                                    // gets this frame's and the last frame's
            int x, y, w, h;                                                  // damage (plat_sw_stale_*), then is shown
            for (const auto& r : d)
                plat_sw_stale_add (&scr, r.getX(), r.getY(), r.getWidth(), r.getHeight());
            if (plat_sw_stale_take (&scr, &x, &y, &w, &h))
            {
                const juce::Image::BitmapData bd (img, x, y, w, h, juce::Image::BitmapData::readOnly);
                plat_display_sw_put (&scr, reinterpret_cast<const uint32_t*> (bd.data), bd.lineStride / 4, x, y, w, h);
            }
            if (plat_display_sw_present (&scr) != 0 && ! presentFailLogged)
            {
                presentFailLogged = true;
                logLine ("display: page flip failed: " + juce::String (strerror (errno)));
            }
        }
        else
#endif
        for (const auto& r : d)
        {
            const juce::Image::BitmapData bd (img, r.getX(), r.getY(), r.getWidth(), r.getHeight(), juce::Image::BitmapData::readOnly);
            plat_display_sw_put (&scr, reinterpret_cast<const uint32_t*> (bd.data), bd.lineStride / 4, r.getX(), r.getY(), r.getWidth(), r.getHeight());
        }
        ft_present_end();
        ++frames;
    }
    long framesShown() const { return frames; }

private:
    plat_sw_screen_t scr { -1, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, nullptr, 0, {} };
    PaintFn paint;
    juce::Image img;
    juce::RectangleList<int> dirty;
    double lastFrame = 0.0, nextSample = 0.0, throttleUntil = 0.0;
    long lastXruns = 0, frames = 0;
#if ! SP16_PLAT_STOCK
    bool presentFailLogged = false;
#endif
};
#else
// [fb612] The 6.12 CPU path, measured and trimmed (2026-12-18, unit report "screen and VU meter laggy"):
// - the damage of a frame stays a list of boxes all the way: painted under that clip (Shell::paint's theme pass and
//   JuceRenderer's op culling follow it through fb612::region()), copied box by box into the page being drawn
//   (plat_sw_stale_take_list: this frame's and the last frame's boxes), never as one bounding box;
// - a screen the splash already opened (fb612::handover(): KMS master, pages, the console in graphics mode) is kept, so
//   there is no close / reopen (closing gives the LCD back to fb0's picture for a moment) between splash and app;
// - every 5 s one "fb:" line: frames, paint / copy / flip-call time (avg/p95/max), damaged and copied pixels, boxes,
//   full-screen paints, ticks that found a flip still pending, lost flip events, the UI tick gap (5 ms expected).
namespace fb612
{
inline plat_sw_screen_t blankScreen() { plat_sw_screen_t s; std::memset (&s, 0, sizeof s); s.fd = s.tty = s.drm = -1; return s; }
// an open screen waiting for FbView (mem != nullptr), left there by the splash
inline plat_sw_screen_t& handover() { static plat_sw_screen_t s = blankScreen(); return s; }
// the damage being painted right now (UI thread; nullptr = not an FbView frame)
inline const juce::RectangleList<int>*& region() { static const juce::RectangleList<int>* r = nullptr; return r; }

// avg / p95 / max over a window, 0.25 ms bins up to 100 ms (above: the last bin, max exact)
struct Stat
{
    double sum = 0.0, max = 0.0; unsigned n = 0; unsigned h[400] {};
    void add (double ms) { sum += ms; if (ms > max) max = ms; ++n; ++h[juce::jlimit (0, 399, (int) (ms * 4.0))]; }
    double p95() const
    {
        if (n == 0) return 0.0;
        const unsigned want = (unsigned) (0.95 * n + 0.999999);
        unsigned c = 0;
        for (int b = 0; b < 400; ++b) { c += h[b]; if (c >= want) return std::min ((b + 1) * 0.25, max); }
        return max;
    }
    juce::String text() const
    {
        return juce::String (n ? sum / n : 0.0, 2) + "/" + juce::String (p95(), 2) + "/" + juce::String (max, 2);
    }
    void clear() { *this = Stat(); }
};
}

class FbView
{
public:
    using PaintFn = std::function<void (juce::Graphics&)>;
    juce::String why;

    ~FbView() { stop(); }

    bool start (PaintFn paintFn)
    {
        char err[160] = "";
        bool kept = false;
        if (fb612::handover().mem != nullptr) { scr = fb612::handover(); fb612::handover() = fb612::blankScreen(); kept = true; }
        else if (plat_display_sw_open (&scr, err, sizeof err) != 0) { why = err; return false; }
        paint = std::move (paintFn);
        img = juce::Image (juce::Image::ARGB, scr.w, scr.h, true, juce::SoftwareImageType());
        logLine ("display: CPU drawing straight to " + juce::String (scr.desc) + (kept ? " (screen kept from the splash)" : ""));
        // the CPU clock sets the paint budget: 6.12 has no cpufreq (newkernel sp16.config), the clock is whatever the
        // boot chain left (stock: performance governor, top speed); debugfs shows it when mounted
        juce::String clk ("unknown (no cpufreq; mount debugfs for /sys/kernel/debug/clk/arm/clk_rate)");
        for (auto* f : { "/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", "/sys/kernel/debug/clk/arm/clk_rate" })
            if (const auto t = juce::File (f).loadFileAsString().trim(); t.isNotEmpty())
            { clk = t + (juce::String (f).contains ("cpufreq") ? " kHz" : " Hz") + " (" + f + ")"; break; }
        logLine ("display: CPU clock " + clk);
        ft_backend ("cpu-fb");
        damageAll();
        return true;
    }
    void stop() { plat_display_sw_close (&scr); }
    bool active() const { return scr.mem != nullptr; }

    void damage (juce::Rectangle<int> r) { r = r.getIntersection ({ 0, 0, scr.w, scr.h }); if (! r.isEmpty()) dirty.add (r); }
    void damageAll() { dirty.clear(); dirty.add ({ 0, 0, scr.w, scr.h }); }

    void tick (double now, int loadPct, long xruns)
    {
        if (lastTick > 0.0) gap.add ((now - lastTick) * 1000.0);
        lastTick = now;
        if (now >= nextSample)                                               // as GpuView's UiThrottle
        {
            nextSample = now + 0.25;
            if (xruns > lastXruns || loadPct >= 80) throttleUntil = now + 3.0;
            lastXruns = xruns;
            if (now < throttleUntil) ++throttledSamples;
        }
        logStats (now);
        if (dirty.isEmpty() || scr.mem == nullptr) return;
        if (now - lastFrame < (now < throttleUntil ? 1.0 / 30.0 : 1.0 / 60.0) - 0.002) return;
        if (! plat_display_sw_ready (&scr)) return;                          // [display-612] last flip not shown yet
        lastFrame = now;
        juce::RectangleList<int> d;
        d.swapWith (dirty);
        d.consolidate();
        const double t0 = ft_now();
        {
            juce::Graphics g (img);
            g.reduceClipRegion (d);
            g.fillAll (juce::Colours::black);                                // as the theme path: no old pixels under
            fb612::region() = &d;                                            // Shell::paint / JuceRenderer follow the boxes
            paint (g);
            fb612::region() = nullptr;
        }
        const double t1 = ft_now();
        ft_present_begin();
        long copied = 0;
        double t2 = t1, t3 = t1;
        if (scr.nbuf > 1)                                                    // [display-612] page flip: the hidden page
        {                                                                    // gets this frame's and the last frame's
            for (const auto& r : d)                                          // boxes (plat_sw_stale_*), then is shown
                plat_sw_stale_add (&scr, r.getX(), r.getY(), r.getWidth(), r.getHeight());
            int l[PLAT_SW_STALE_N][4];
            const int n = plat_sw_stale_take_list (&scr, l, PLAT_SW_STALE_N);
            for (int k = 0; k < n; ++k) put (l[k][0], l[k][1], l[k][2], l[k][3], copied);
            t2 = ft_now();
            if (plat_display_sw_present (&scr) != 0 && ! presentFailLogged)
            {
                presentFailLogged = true;
                logLine ("display: page flip failed: " + juce::String (strerror (errno)));
            }
            t3 = ft_now();
        }
        else
        {
            for (const auto& r : d) put (r.getX(), r.getY(), r.getWidth(), r.getHeight(), copied);
            t2 = t3 = ft_now();
        }
        ft_present_end();
        ++frames;
        long px = 0;
        for (const auto& r : d) px += (long) r.getWidth() * r.getHeight();
        sPaint.add ((t1 - t0) * 1000.0); sCopy.add ((t2 - t1) * 1000.0); sFlip.add ((t3 - t2) * 1000.0); sAll.add ((t3 - t0) * 1000.0);
        ++wFrames; wDamage += px; wCopied += copied; wRects += d.getNumRectangles();
        if (px * 10 >= (long) scr.w * scr.h * 9) ++wFull;
    }
    long framesShown() const { return frames; }
    const plat_sw_screen_t& screen() const { return scr; }                // tests (tools/uisweep_test.cpp splash612)

private:
    plat_sw_screen_t scr = fb612::blankScreen();
    PaintFn paint;
    juce::Image img;
    juce::RectangleList<int> dirty;
    double lastFrame = 0.0, nextSample = 0.0, throttleUntil = 0.0;
    long lastXruns = 0, frames = 0;
    bool presentFailLogged = false;
    // [fb612] the 5 s window
    fb612::Stat sPaint, sCopy, sFlip, sAll, gap;
    double lastTick = 0.0, nextLog = 0.0;
    long wFrames = 0, wDamage = 0, wCopied = 0, wRects = 0, wFull = 0, throttledSamples = 0;
    unsigned long busy0 = 0, lost0 = 0;

    void put (int x, int y, int w, int h, long& copied)
    {
        const juce::Image::BitmapData bd (img, x, y, w, h, juce::Image::BitmapData::readOnly);
        plat_display_sw_put (&scr, reinterpret_cast<const uint32_t*> (bd.data), bd.lineStride / 4, x, y, w, h);
        copied += (long) w * h;
    }
    void logStats (double now)
    {
        if (nextLog == 0.0) { nextLog = now + 5.0; return; }
        if (now < nextLog) return;
        const double secs = 5.0 + (now - nextLog);
        const double screenPx = (double) juce::jmax (1, scr.w * scr.h);
        const auto f = juce::jmax (1L, wFrames);
        logLine ("fb: " + juce::String (secs, 1) + " s, " + juce::String (wFrames) + " frames (" + juce::String (wFrames / secs, 1)
                 + "/s), ms avg/p95/max: paint " + sPaint.text() + " copy " + sCopy.text() + " flip call " + sFlip.text()
                 + " frame " + sAll.text() + "; damage " + juce::String ((juce::int64) (wDamage / f)) + " px ("
                 + juce::String (100.0 * (double) wDamage / f / screenPx, 1) + " %) in " + juce::String ((double) wRects / f, 1)
                 + " boxes, copied " + juce::String ((juce::int64) (wCopied / f)) + " px, full-screen paints " + juce::String (wFull)
                 + "; flip pending ticks " + juce::String ((juce::int64) (scr.busy - busy0)) + " lost flips " + juce::String ((juce::int64) (scr.lost - lost0))
                 + "; UI tick gap avg/p95/max " + gap.text() + " ms" + (throttledSamples > 0 ? ", throttled to 30/s part of the time" : ""));
        sPaint.clear(); sCopy.clear(); sFlip.clear(); sAll.clear(); gap.clear();
        wFrames = wDamage = wCopied = wRects = wFull = throttledSamples = 0;
        busy0 = scr.busy; lost0 = scr.lost;
        nextLog = now + 5.0;
    }
};
#endif
