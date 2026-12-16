// [system] Touch panel calibration and the hardware touch path. Plain C++ (Mac-testable: tools/touchcal_test.cpp).
//
// Stock (behaviour read from EP085_Main_R 1.60; no code taken):
// - Calibration files: /root/data/touchcalibration.xml (factory) then /root/data/userTouchCalibration.xml (user; wins
//   1023 are dropped. A set is used only when it has the expected corners: point 0 = top-left (raw X high, raw Y low),
//   1 = top-right (X low, Y low), 2 = bottom-left (X high, Y high), 3 = bottom-right (X low, Y high), each side of 0x200.
//   bottom = mean of 2 and 3; screen = linear between the calibration targets' screen positions (raw X runs right to
//   left). A touch counts once 4 frames in a row are inside the calibrated box widened by 22 px and within the jitter
//   limit of the frame before; it ends on the first frame that is not. Untouched, the panel reads near 0,0 but not
//   always exactly 0,0: the 2026-11-29 unit log shows a steady ~4,3 between touches (outside every box / window).
//   a reading only inside that target's raw window (X 651..989 on the left / 11..399 on the right, Y 11..399 at the
//   top / 651..959 at the bottom); anything else (idle, the middle, the wrong corner) is ignored. After a take the
//   (Capture below) and a lift between targets.
// Ours keeps the user's calibration in /root/data/sp16app_touchcal.xml (same attributes) and never writes stock's file;
// without ours, stock's user file, then the factory file, then the unit's values below are used.
#pragma once
#ifndef TCAL_NO_JUCE
#include <JuceHeader.h>
#include "PreTestCore.h"   // [pretest] unit-data fallback
#endif
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace tcal
{
struct Point { int x = 0, y = 0; };

struct Calibration
{
    Point raw[4];                                     // raw readings at targets 0..3
    Point target[4];                                  // the targets' screen positions
    bool valid = false;
    const char* from = "built-in unit values";      // [touchcal] which file it came from (start-up log)

    // stock's corner check (each raw value on its side of 0x200)
    static bool cornersOk (const Point r[4])
    {
        return r[0].x > 0x200 && r[0].y < 0x200 && r[1].x < 0x200 && r[1].y < 0x200
            && r[2].x > 0x200 && r[2].y > 0x200 && r[3].x < 0x200 && r[3].y > 0x200;
    }
    // [calcheck] the four points must make a rectangle: the two left points share an X, the two top points a Y, and
    // so on, within kEdge raw units, and the box must cover most of the panel. Stock only checks each point's side of
    // 0x200, so a stray reading (a palm resting on the panel makes a 4-wire panel read a point between the two
    // contacts) passed and was saved: 2026-12-07 tester log, top-right taken at 315,237 instead of ~50,90, then every
    // start used it and the screen's right side and top were unreachable. Real sets: our unit's edges differ by
    // <= 44, the tester's three good points by <= 63.
    static constexpr int kEdge = 120, kMinSpanX = 600, kMinSpanY = 500;
    static bool linesUp (const Point r[4])
    {
        auto near = [] (int a, int b) { return std::abs (a - b) <= kEdge; };
        if (! (near (r[0].x, r[2].x) && near (r[1].x, r[3].x) && near (r[0].y, r[1].y) && near (r[2].y, r[3].y))) return false;
        const double l = (r[0].x + r[2].x) / 2.0, rt = (r[1].x + r[3].x) / 2.0, t = (r[0].y + r[1].y) / 2.0, b = (r[2].y + r[3].y) / 2.0;
        return l - rt >= kMinSpanX && b - t >= kMinSpanY;
    }
    static bool usable (const Point r[4]) { return cornersOk (r) && linesUp (r); }
    double left() const   { return (raw[0].x + raw[2].x) / 2.0; }
    double right() const  { return (raw[1].x + raw[3].x) / 2.0; }
    double top() const    { return (raw[0].y + raw[1].y) / 2.0; }
    double bottom() const { return (raw[2].y + raw[3].y) / 2.0; }

    // raw -> screen (clamped to 0..799 / 0..479)
    Point map (int rx, int ry) const
    {
        const double tl = (target[0].x + target[2].x) / 2.0, tr = (target[1].x + target[3].x) / 2.0;
        const double tt = (target[0].y + target[1].y) / 2.0, tb = (target[2].y + target[3].y) / 2.0;
        const double sx = (tr - tl) / (right() - left()), sy = (tb - tt) / (bottom() - top());
        Point p;
        p.x = std::clamp ((int) std::lround (tl + (rx - left()) * sx), 0, 799);
        p.y = std::clamp ((int) std::lround (tt + (ry - top()) * sy), 0, 479);
        return p;
    }
    // the raw box a touch must be in: the calibrated corners widened by 22 screen px on every side
    bool inBox (int rx, int ry) const
    {
        const double tl = (target[0].x + target[2].x) / 2.0, tr = (target[1].x + target[3].x) / 2.0;
        const double tt = (target[0].y + target[1].y) / 2.0, tb = (target[2].y + target[3].y) / 2.0;
        const double mx = 22.0 * std::abs ((right() - left()) / (tr - tl)), my = 22.0 * std::abs ((bottom() - top()) / (tb - tt));
        const double x0 = std::min (left(), right()) - mx, x1 = std::max (left(), right()) + mx;
        const double y0 = std::min (top(), bottom()) - my, y1 = std::max (top(), bottom()) + my;
        return rx >= x0 && rx <= x1 && ry >= y0 && ry <= y1;
    }

#ifndef TCAL_NO_JUCE
    bool load (const juce::File& f)
    {
        auto xml = juce::XmlDocument::parse (f);
        if (xml == nullptr || ! xml->hasTagName ("TouchCalibrationData")) return false;
        Point r[4];
        for (int i = 0; i < 4; ++i)
        {
            r[i].x = xml->getIntAttribute ("CALIB_VALUE_TOUCH_X" + juce::String (i), -1);
            r[i].y = xml->getIntAttribute ("CALIB_VALUE_TOUCH_Y" + juce::String (i), -1);
            if (r[i].x < 0 || r[i].x > 1023 || r[i].y < 0 || r[i].y > 1023) return false;
        }
        if (! usable (r)) return false;                // [calcheck] a bad saved set is ignored, not used forever
        for (int i = 0; i < 4; ++i) raw[i] = r[i];
        return valid = true;
    }
    bool save (const juce::File& f) const
    {
        juce::XmlElement x ("TouchCalibrationData");
        for (int i = 0; i < 4; ++i)
        {
            x.setAttribute ("CALIB_VALUE_TOUCH_X" + juce::String (i), raw[i].x);
            x.setAttribute ("CALIB_VALUE_TOUCH_Y" + juce::String (i), raw[i].y);
        }
        return x.writeTo (f);
    }
#endif
};

// the calibration screen's targets (screen px), in stock's order: top-left, top-right, bottom-left, bottom-right
inline void defaultTargets (Point t[4])
{
    t[0] = { 40, 29 }; t[1] = { 760, 29 }; t[2] = { 40, 434 }; t[3] = { 760, 434 };
}

#ifndef TCAL_NO_JUCE
inline Calibration loadBest()
{
    Calibration c;
    defaultTargets (c.target);
    // [pretest] stock's two from the stick folder, else (boot-menu session) the unit's own, read only (PreTestCore.h)
    // [touchcal] the unit's: a read-only copy of its NAND /root/data when the menu's bind mount covers it
    pretest::unitdata::Source su, sf;
    const std::string user = pretest::unitdata::path ("userTouchCalibration.xml", &su), fac = pretest::unitdata::path ("touchcalibration.xml", &sf);
    static std::string names[3];
    names[0] = "ours (sp16app_touchcal.xml)";
    names[1] = std::string ("stock user, ") + pretest::unitdata::sourceName (su);
    names[2] = std::string ("stock factory, ") + pretest::unitdata::sourceName (sf);
    const std::string files[3] = { "/root/data/sp16app_touchcal.xml", user, fac };
    for (int i = 0; i < 3; ++i)
        if (c.load (juce::File (files[i].c_str()))) { c.from = names[i].c_str(); return c; }
    // the unit's own user calibration (private/unitdata/userTouchCalibration.xml, read 2026-11-25)
    const Point unit[4] = { { 937, 103 }, { 47, 88 }, { 937, 876 }, { 57, 832 } };
    for (int i = 0; i < 4; ++i) c.raw[i] = unit[i];
    c.valid = true;
    return c;
}
#endif

// [touchcal] a pressed reading: stock's calibration timer counts a sample valid at raw X 10..1000 (Y likewise); idle
// frames (0,0 or the ~4,3 seen on the unit) are not
inline bool plausible (int rx, int ry) { return rx >= 10 && rx <= 1000 && ry >= 10 && ry <= 1000; }

// [touchcal] The calibration screen's capture (Mac test: tools/system_test.cpp). Stock's window gate per target, then
// ours: kSettle frames after the finger lands are skipped (a 4-wire panel's first readings after pen-down move), the
// next kSamples frames that stay within kJitter of each other give the point (median per axis); a reading that leaves
// the window or jumps restarts the run. After a take, the next target arms only once the finger is lifted (kLift
// frames outside every window), so a held or sliding finger never gives two points.
struct Capture
{
    static constexpr int kSettle = 2, kSamples = 5, kLift = 8, kJitter = 16;
    static bool inWindow (int target, int rx, int ry)
    {
        const bool right = (target & 1) != 0, bottom = target >= 2;
        const bool xs = right ? (rx >= 11 && rx <= 399) : (rx >= 651 && rx <= 989);
        const bool ys = bottom ? (ry >= 651 && ry <= 959) : (ry >= 11 && ry <= 399);
        return xs && ys;
    }
    static bool inAnyWindow (int rx, int ry) { for (int t = 0; t < 4; ++t) if (inWindow (t, rx, ry)) return true; return false; }

    bool needLift = true;       // also at the start: the tap that opened the screen may still be down
    int lift = 0, n = 0;
    int bx[kSettle + kSamples] {}, by[kSettle + kSamples] {};
    Point got;
    void reset() { needLift = true; lift = 0; n = 0; }
    // one raw frame; true = a point for `target` is in `got`
    bool feed (int target, int rx, int ry)
    {
        if (needLift)
        {
            if (inAnyWindow (rx, ry)) { lift = 0; return false; }
            if (++lift >= kLift) { needLift = false; n = 0; }
            return false;
        }
        if (! inWindow (target, rx, ry)) { n = 0; return false; }
        if (n > 0 && (std::abs (rx - bx[n - 1]) > kJitter || std::abs (ry - by[n - 1]) > kJitter)) n = 0;   // jumped
        bx[n] = rx; by[n] = ry;
        if (++n < kSettle + kSamples) return false;
        int sx[kSamples], sy[kSamples];
        for (int i = 0; i < kSamples; ++i) { sx[i] = bx[kSettle + i]; sy[i] = by[kSettle + i]; }
        std::sort (sx, sx + kSamples); std::sort (sy, sy + kSamples);
        got = { sx[kSamples / 2], sy[kSamples / 2] };
        n = 0; needLift = true; lift = 0;
        return true;
    }
};

// Raw frames (every 3 ms RX frame) -> down / move / up. Down: stock's rule, 4 stable in-box frames in a row.
// [touchfeel] Held: every in-box reading is a move (no steadiness test, so a fast drag or a noisy light press never
// drops the touch); one wild jump (> kJumpMax raw from the last accepted reading) is skipped, a second in a row is
// taken as a real move; up only after kReleaseFrames frames in a row with no contact (~6 ms). Before, one jittery
// frame (> kJitter in 3 ms, easy when dragging) ended the touch and the next 4 frames brought it down again: broken
// drags, double taps, short drop-outs. Design learnt from freesp16's v2 touch decoder (GPL: rule only, no code).
struct Filter
{
    static constexpr int kJitter = 16;                // raw units between frames for the DOWN test (UNVERIFIED vs stock)
    static constexpr int kJumpMax = 48;               // [touchfeel] held: a one-frame spike larger than this is skipped
    static constexpr int kReleaseFrames = 2;          // [touchfeel] held: no-contact frames in a row before UP
    enum Event { None, Down, Move, Up };
    unsigned history = 0;
    int lastX = 0, lastY = 0;
    int goodX = 0, goodY = 0, outside = 0;            // [touchfeel] last accepted held reading, no-contact run
    bool touching = false, skipped = false;
    Point at;
    Event feed (const Calibration& c, int rx, int ry)
    {
        const bool contact = plausible (rx, ry) && c.inBox (rx, ry);   // [touchcal] plausible: never an idle frame
        const bool stable = std::abs (rx - lastX) <= kJitter && std::abs (ry - lastY) <= kJitter;
        lastX = rx; lastY = ry;
        history = (history << 1) | (stable && contact ? 1u : 0u);
        if (! touching)
        {
            if ((history & 0xf) != 0xf) return None;
            touching = true; outside = 0; skipped = false; goodX = rx; goodY = ry;
            at = c.map (rx, ry);
            return Down;
        }
        if (! contact)
        {
            if (++outside < kReleaseFrames) return None;
            touching = false; history = 0; outside = 0;
            return Up;
        }
        outside = 0;
        if (! skipped && (std::abs (rx - goodX) > kJumpMax || std::abs (ry - goodY) > kJumpMax)) { skipped = true; return None; }
        skipped = false; goodX = rx; goodY = ry;
        const Point p = c.map (rx, ry);
        if (p.x == at.x && p.y == at.y) return None;
        at = p;
        return Move;
    }
};
} // namespace tcal
