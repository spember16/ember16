// [push2anim] The Push screen's motion (the profile's PUSH SCREEN ANIMATION, PushConfig.h): between the page the modes
// build (the target View) and the pixels. Driven only by the `now` it is given, so the Mac renders (push_test --anim)
// are the unit's frames. UI thread, no allocation per frame.
//  FULL     gauges, faders and the list browser's rows ease to a new value (100 ms, ease-out); meters fall back (1.5 / s); page / block /
//           bank changes slide in the direction of travel (180 ms); while the transport runs queued items blink in tempo.
//  REDUCED  none of the motion; queued items blink; the pictures update.
//  OFF      the View as built (the static screen; push_test checks it is byte-for-byte the pre-animation look).
// `moving` = something changes with time alone: the Core then looks again at the cap (30 / 10 fps); otherwise only a
// changed page sends a frame (PushCore.h tick).
#pragma once
#include <cmath>
#include <cstring>
#include <vector>
#include "PushCanvas.h"
#include "PushConfig.h"
#include "PushView.h"

namespace push
{
class Animator
{
public:
    static constexpr double kEase = 0.10, kSlide = 0.18, kChipWipe = 0.12,
                            kChipFade = 0.25, kPopWipe = 0.09, kPeakHold = 1.0;
    static constexpr double kMeterFall = 1500.0, kPeakFall = 900.0;      // gauge units (0..1000) a second
    static int level (const Config& c) { return c.screenAnim == Config::ScreenAnim::Full ? 2 : c.screenAnim == Config::ScreenAnim::Reduced ? 1 : 0; }

    // what the screen is "on": a change = no easing across it, maybe a slide (Core::animKey)
    struct Key
    {
        const void* display = nullptr; const void* mode = nullptr;
        int style = 0, block = -1, depth = 0, tbank = 0, mbank = 0, mtab = 0, sw = 0, step = 0;
        unsigned serial = 0;
        bool operator== (const Key& o) const { return std::memcmp (this, &o, sizeof *this) == 0; }
    };
    static Key blankKey() { Key k; std::memset (&k, 0, sizeof k); k.block = -1; return k; }

    // a new key: snap the easing; FULL + a known shown frame: start a slide from it. Returns the slide direction.
    int keyChange (const Key& k, int lvl, const Canvas& shown, bool haveShown, double now)
    {
        if (k == key) return 0;
        const Key o = key;
        key = k;
        snap = true;
        if (lvl < 2 || ! haveShown || ! keyed) { keyed = true; return 0; }
        int dir = 0; bool lowerToo = false;
        if (o.display != k.display || o.mode != k.mode || o.step != k.step || o.style != k.style) dir = 0;
        else if (o.block != k.block && o.block >= 0 && k.block >= 0) dir = k.block > o.block ? 1 : -1;
        else if (o.depth != k.depth) dir = k.depth > o.depth ? 1 : -1;
        else if (o.tbank != k.tbank) { dir = k.tbank > o.tbank ? 1 : -1; lowerToo = true; }
        else if (o.mbank != k.mbank) { dir = k.mbank > o.mbank ? 1 : -1; lowerToo = true; }
        else if (o.sw != k.sw) { dir = k.sw > o.sw ? 1 : -1; lowerToo = true; }
        else if (o.mtab != k.mtab) dir = k.mtab > o.mtab ? 1 : -1;
        if (dir == 0) return 0;
        prev = shown.px;
        slideDir = dir; slideLower = lowerToo; slideAt = now;
        return dir;
    }
    bool sliding (double now) const { return slideDir != 0 && now - slideAt < kSlide; }

    // the target View -> the View shown at `now`. ages: since the chip appeared (-1 none). rateSpb = the strip track's
    // steps per beat; beats = the transport. True while something still moves with time alone.
    bool apply (View& v, double now, int lvl, bool playing, double beats, double chipAge, double chipSec, double rateSpb)
    {
        v.anim = (uint8_t) lvl;
        const double dt = lastNow < 0.0 ? 0.0 : std::fmax (0.0, std::fmin (0.1, now - lastNow));
        lastNow = now;
        const bool snapNow = snap;
        snap = false;
        if (lvl == 0) return false;
        bool moving = false;
        for (int i = 0; i < 8; ++i)
        {
            auto& c = v.col[i];
            auto& s = col[i];
            // gauges ease to a new value (FULL)
            if (lvl == 2 && c.pos >= 0 && s.to >= 0 && ! snapNow)
            {
                if (c.pos != s.to) { s.from = s.shown (now); s.to = c.pos; s.t0 = now; }
                const double cur = s.shown (now);
                if (now - s.t0 < kEase) moving = true;
                c.pos = (int) std::lround (cur);
            }
            else { s.from = s.to = c.pos; s.t0 = -1e9; }
            // meters: fall back with a peak hold (FULL); a peak mark only (REDUCED)
            if (c.meter >= 0)
            {
                const double m = c.meter;
                if (snapNow || s.meter < 0.0) { s.meter = m; s.peak = m; s.peakAt = now; }
                if (lvl == 2) s.meter = std::fmax (m, s.meter - kMeterFall * dt); else s.meter = m;
                if (m >= s.peak) { s.peak = m; s.peakAt = now; }
                else if (now - s.peakAt > kPeakHold) s.peak = std::fmax (s.meter, s.peak - (lvl == 2 ? kPeakFall * dt : 1e9));
                c.meter = (int) std::lround (s.meter);
                c.meter = c.meter / 11 * 11;                              // [pushlook2] a pixel; no peak line any more
                if (lvl == 2 && s.meter > m + 0.5) moving = true;
            }
            else s.meter = -1.0;
        }
        // the list's rows glide to the cursor (FULL)
        if (v.list.on)
        {
            auto& L = v.list;
            if (lvl == 2 && listTo >= 0 && ! snapNow)
            {
                if (L.scroll != listTo) { listFrom = listShown (now); listTo = L.scroll; listAt = now; }
                L.scroll = (int) std::lround (listShown (now));
                if (now - listAt < kEase) moving = true;
            }
            else { listFrom = listTo = L.scroll; listAt = -1e9; }
        }
        else listTo = -1;
                // the transport: beat pulse (FULL), queued items blink (both), the strip's playhead sweeps (FULL)
        if (playing)
        {
            const double ph = beats - std::floor (beats);
            bool queued = false; for (const auto& c : v.col) queued |= v.style == View::Style::Session && c.next >= 0;
            v.blinkOff = queued && ph >= 0.5;                             // [pushlook2] only what is on the page moves it
            if (lvl == 2 && (v.graphic.kind == View::Graphic::Reverb || v.graphic.kind == View::Graphic::Delay || v.graphic.kind == View::Graphic::Euclid) && v.fx.kind == FxPic::None)
            {
                const double k = 1.0 - ph;
                v.pulse = (int) std::lround (32.0 * k * k * k);
                if (v.strip.on && v.strip.play >= 0 && rateSpb > 0.0)
                {
                    const double f = beats * rateSpb;
                    v.strip.playFrac = (int) ((f - std::floor (f)) * 1000.0);
                }
            }
            moving = true;
        }
        // the chip opens as a wipe and fades out; popups open from the middle (FULL)
        if (lvl == 2 && v.chip[0] && chipAge >= 0.0)
        {
            v.chipWipe = chipAge < kChipWipe ? (int) (1000.0 * easeOut (chipAge / kChipWipe)) : 1000;
            const double left = chipSec - chipAge;
            v.chipFade = left < kChipFade ? (int) std::lround (32.0 * std::fmax (0.0, left) / kChipFade) : 32;
            moving = true;
        }
        const bool pop = v.popName[0] || (v.message[0] && ! v.list.on);
        if (pop && ! popWas) popAt = now;
        popWas = pop;
        if (lvl == 2 && pop && now - popAt < kPopWipe) { v.popWipe = (int) (1000.0 * easeOut ((now - popAt) / kPopWipe)); moving = true; }
        if (sliding (now)) moving = true;
        return moving;
    }

    // after drawView: the slide's two frames side by side (the old one leaving, the new one arriving)
    void compose (Canvas& cv, double now)
    {
        if (! sliding (now) || prev.size() != cv.px.size()) { if (slideDir != 0 && ! sliding (now)) { slideDir = 0; prev.clear(); prev.shrink_to_fit(); } return; }
        const int off = (int) std::lround (kDispW * easeOut ((now - slideAt) / kSlide));
        uint16_t row[kDispW];
        const uint16_t seam = cv.theme->guide;
        for (int y = kBodyTop; y < kDispH; ++y)
        {   // the body slides (the upper buttons and the status line stay: they never move on Push); a bank change: the
            // lower track row too
            if (y >= kBodyBottom && ! (slideLower && y >= kLowerTop)) continue;
            const uint16_t* o = prev.data() + y * kDispW;
            uint16_t* n = cv.px.data() + y * kDispW;
            if (slideDir > 0)
            {   // the new page comes in from the right
                const int cut = kDispW - off;
                for (int x = 0; x < cut; ++x) row[x] = o[x + off];
                for (int x = cut; x < kDispW; ++x) row[x] = n[x - cut];
                if (cut > 0 && cut < kDispW) row[cut] = seam;
            }
            else
            {   // from the left
                for (int x = 0; x < off; ++x) row[x] = n[x + kDispW - off];
                for (int x = off; x < kDispW; ++x) row[x] = o[x - off];
                if (off > 0 && off < kDispW) row[off - 1] = seam;
            }
            std::memcpy (n, row, sizeof row);
        }
    }
    void reset() { key = blankKey(); keyed = false; snap = true; slideDir = 0; prev.clear(); lastNow = -1.0; popWas = false; for (auto& c : col) c = {}; }

private:
    static constexpr int kBodyTop = 22, kBodyBottom = look::kPicEnd + 1, kLowerTop = 139;
    static double easeOut (double t) { t = std::fmin (1.0, std::fmax (0.0, t)); const double u = 1.0 - t; return 1.0 - u * u * u; }
    struct Col
    {
        double from = -1, t0 = -1e9; int to = -1;
        double meter = -1.0, peak = 0.0, peakAt = 0.0;
        double shown (double now) const { return to < 0 ? -1.0 : from + (to - from) * easeOut ((now - t0) / kEase); }
    };
    double listShown (double now) const { return listFrom + (listTo - listFrom) * easeOut ((now - listAt) / kEase); }
    double listFrom = 0.0, listAt = -1e9; int listTo = -1;
    Col col[8];
    Key key = blankKey();
    bool keyed = false, snap = true, popWas = false;
    double lastNow = -1.0, popAt = -1e9, slideAt = -1e9;
    int slideDir = 0; bool slideLower = false;
    std::vector<uint16_t> prev;                                       // the frame leaving (only while a slide runs)
};
} // namespace push
