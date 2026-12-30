// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [xyout] XY OUT (user 2026-12-21, backlog): the ONE global XY pad (mod/ModMatrix.h mx::Pad) sends its position as two
// MIDI CCs on one channel, out of DIN and USB, with no MOD rows needed. [modmidi] A MOD row (source X / Y / DIST /
// CIRCLE -> a MIDI / AS-1 track's CC slot) is the other way; both can run at once.
//  - What is sent: where the pad IS (the glided point the engine uses: finger, knobs 1 / 2, the RELEASE glide home,
//    Push pads, Push snapshot recall and the snapshot MORPH glide all move it), X 0 left .. 127 right, Y 0 bottom ..
//    127 top (centre = 64). DEPTH (Push pressure) does not scale it: XY OUT is the position.
//  - Only on change, rate-limited: the engine calls Sender::tick every 256 frames (~5.8 ms); a CC goes out at most once
//    per kMinGapSec (10 ms -> with the tick ~11.6 ms, ~86 per second per CC, X + Y ~17 % of DIN's bandwidth at full
//    speed) and the newest value wins; the value the pad comes to rest on always goes out (a trailing send).
//    While the point moves a value must pass the half step by kHyst (no 63 / 64 / 63 stream from a point that sits
//    on a step boundary); once it rests, the exact rounded value is sent.
//  - Nothing is sent on a project load, on turning XY OUT on, or on a channel / CC change: the current values are
//    taken as already sent (a synth's sound does not jump to 64 / 64 when a project opens). The next move sends.
//    (A pad that is touched at that moment does send TOUCH 127 on the next tick: the touch is real.)
//  - TOUCH CC (optional, OFF by default): 127 when a finger / Push pad / held or latched Push snapshot touches the pad
//    (mx::Pad::touch), 0 when it lets go; 127 goes out before that tick's X / Y, 0 after (X / Y then follow the glide
//    home). HOLD alone (knobs 1 / 2) is not a touch. A settings change while 127 is out sends the 0 on the old
//    channel / CC first (no stuck "touch").
//  - Ports: an own message (OutCore Own): DIN and USB as MIDI OUT MODE and PROJECT SETTING (MIDI OUT) NOTE/CC say
//    (nothing on DIN in the THRU modes, nothing at all with NOTE/CC OUT off) - the same rule as every own CC.
// Plain C++ (no JUCE): Settings packs into one word for the audio thread; the project property lives in XyOut.h.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace xyout
{
// CCs never offered: 0 / 32 BANK SELECT, 6 / 38 DATA ENTRY and 96..101 DATA INC / DEC, NRPN / RPN numbers (a stream of
// them would retune a synth's RPN state), 120..127 channel mode messages (ALL NOTES OFF, RESET ALL CONTROLLERS ...)
constexpr int kMaxCc = 119;
inline bool ccOk (int cc) { return cc >= 1 && cc <= kMaxCc && cc != 6 && cc != 32 && cc != 38 && ! (cc >= 96 && cc <= 101); }
constexpr double kMinGapSec = 0.010;
constexpr float kHyst = 0.75f;               // a moving value must be this far (in CC steps) from the last one sent

struct Settings
{
    bool on = false;
    int ch = 0;                              // 0..15 (CH.1..CH.16)
    int ccX = 85, ccY = 86;                  // undefined in the MIDI spec: free on most synths
    int ccTouch = -1;                        // -1 = OFF
    bool operator== (const Settings& o) const { return on == o.on && ch == o.ch && ccX == o.ccX && ccY == o.ccY && ccTouch == o.ccTouch; }
    bool operator!= (const Settings& o) const { return ! (*this == o); }
    Settings clamped() const
    {
        Settings s = *this;
        s.ch = s.ch < 0 ? 0 : s.ch > 15 ? 15 : s.ch;
        if (! ccOk (s.ccX)) s.ccX = Settings().ccX;
        if (! ccOk (s.ccY)) s.ccY = Settings().ccY;
        if (s.ccTouch != -1 && ! ccOk (s.ccTouch)) s.ccTouch = -1;
        return s;
    }
    // one word for the audio thread: on bit 0, ch 1..4, x 5..11, y 12..18, touch 19..26 (0 = OFF, cc + 1)
    uint32_t pack() const
    {
        const Settings s = clamped();
        return (s.on ? 1u : 0u) | (uint32_t) s.ch << 1 | (uint32_t) s.ccX << 5 | (uint32_t) s.ccY << 12 | (uint32_t) (s.ccTouch + 1) << 19;
    }
    static Settings unpack (uint32_t w)
    {
        Settings s;
        s.on = (w & 1u) != 0; s.ch = (int) (w >> 1 & 15u); s.ccX = (int) (w >> 5 & 127u); s.ccY = (int) (w >> 12 & 127u);
        s.ccTouch = (int) (w >> 19 & 255u) - 1;
        return s;
    }
    // the saved form "on=1;ch=0;x=85;y=86;t=-1" (unknown keys ignored, bad values = the default)
    void text (char* out, int cap) const
    {
        const Settings s = clamped();
        std::snprintf (out, (size_t) cap, "on=%d;ch=%d;x=%d;y=%d;t=%d", s.on ? 1 : 0, s.ch, s.ccX, s.ccY, s.ccTouch);
    }
    static Settings parse (const char* p)
    {
        Settings s;
        while (p != nullptr && *p)
        {
            char k[8] {}; int n = 0;
            while (*p && *p != '=' && *p != ';' && n < 7) k[n++] = *p++;
            while (*p && *p != '=' && *p != ';') ++p;
            if (*p != '=') { if (*p) ++p; continue; }
            ++p;
            const int v = (int) std::strtol (p, nullptr, 10);
            while (*p && *p != ';') ++p;
            if (*p) ++p;
            if (! std::strcmp (k, "on")) s.on = v != 0;
            else if (! std::strcmp (k, "ch")) s.ch = v;
            else if (! std::strcmp (k, "x")) s.ccX = v;
            else if (! std::strcmp (k, "y")) s.ccY = v;
            else if (! std::strcmp (k, "t")) s.ccTouch = v;
        }
        return s.clamped();
    }
};

// UI thread writes, audio thread reads (one word: never half a setting)
struct Live
{
    std::atomic<uint32_t> word { Settings().pack() };
    void set (const Settings& s) { word.store (s.pack(), std::memory_order_relaxed); }
    Settings get() const { return Settings::unpack (word.load (std::memory_order_relaxed)); }
};

inline int toCc (float f)                        // 0..1 -> 0..127 (0.5 -> 64)
{
    if (! std::isfinite (f)) f = 0.5f;
    f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
    return (int) std::lround (f * 127.0f);
}

// The rate limiter + change detector (audio thread only). emit (ch, cc, value) sends one CC.
class Sender
{
public:
    uint32_t sent = 0;                           // CCs sent (tests, log)
    template <typename Emit>
    void tick (double now, float x, float y, bool touch, uint32_t word, Emit&& emit)
    {
        const Settings s = Settings::unpack (word);
        if (word != lastWord || ! primed)
        {   // first tick / settings changed: a held touch ends on the old CC; the current values count as sent
            if (primed && touchOut && cur.on && cur.ccTouch >= 0) { emit (cur.ch, cur.ccTouch, 0); ++sent; }
            lastWord = word; cur = s; primed = true;
            ax.reset (x); ay.reset (y);
            touchOut = false;                    // a pad already touched: its 127 goes out on the next tick
            return;
        }
        if (! s.on) { ax.reset (x); ay.reset (y); touchOut = false; return; }
        const bool tOn = s.ccTouch >= 0 && touch;
        if (s.ccTouch >= 0 && tOn && ! touchOut) { emit (s.ch, s.ccTouch, 127); ++sent; touchOut = true; }
        if (ax.step (now, x)) { emit (s.ch, s.ccX, ax.last); ++sent; }
        if (ay.step (now, y)) { emit (s.ch, s.ccY, ay.last); ++sent; }
        if (s.ccTouch >= 0 && ! tOn && touchOut) { emit (s.ch, s.ccTouch, 0); ++sent; touchOut = false; }
    }
private:
    struct Axis
    {
        int last = 64;                           // the value out there
        float prev = 0.5f;                       // the point at the last tick (moving or resting)
        double at = -1.0e9;                      // when `last` went out
        void reset (float f) { last = toCc (f); prev = std::isfinite (f) ? f : 0.5f; at = -1.0e9; }
        bool step (double now, float f)
        {
            if (! std::isfinite (f)) f = 0.5f;
            const bool resting = std::fabs (f - prev) < 1.0e-5f;
            prev = f;
            const int v = toCc (f);
            if (v == last) return false;
            if (! resting && std::fabs (f * 127.0f - (float) last) < kHyst) return false;   // a jitter on a step boundary
            if (now - at < kMinGapSec - 1.0e-9) return false;                              // too soon: the newest wins later
            last = v; at = now;
            return true;
        }
    };
    Axis ax, ay;
    Settings cur;
    uint32_t lastWord = 0;
    bool primed = false, touchOut = false;
};
}
