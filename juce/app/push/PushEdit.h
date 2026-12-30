// [push2w2] Push mapping wave 2 (docs/PUSH2_FULL_MAP.md, PUSH2_MAPPING.md 2.14): the pieces Core uses for Push's edit
// buttons, kept out of PushCore.h so the input / navigation work running beside it (push2-flow) and this stay apart.
//  - HoldButton: Live's tap / hold / lock rules for one button (Accent, Repeat, Mute, Solo, Stop Clip, Duplicate ...);
//  - Repeat: note repeat on the DRUMS track pads at the scene buttons' rate (strip::RepeatPad, the strip REPEAT's own
//    stock timing, any division: Live's 8 rates incl. the triplets), pad pressure = the repeat's velocity;
//  - EditPanel: the panels Push's screen shows while a button is held or toggled (SCALE, QUANTIZE, FIXED LENGTH, SETUP):
//    they take the encoders and the upper / lower buttons as STEP DETAIL does.
// Plain C++ (tools/push_test.cpp). UI thread only.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>
#include "PushConfig.h"
#include "PushDisplayModes.h"
#include "PushHost.h"
#include "PushModes.h"
#include "PushProto.h"
#include "PushSurface.h"
#include "PushView.h"
#include "../strip/StripRules.h"

namespace push
{
// ---- Push Setup sysex ([P2] "Pad Parameters" / "LED Brightness" / "Display Brightness"; UNVERIFIED on hardware) ------
inline int setLedBrightness (uint8_t* out, int v) { const uint8_t a = (uint8_t) std::max (0, std::min (127, v)); return sysexCmd (out, 0x06, &a, 1); }
inline int setDisplayBrightness (uint8_t* out, int v) { v = std::max (0, std::min (255, v)); const uint8_t a[2] { (uint8_t) (v & 0x7f), (uint8_t) (v >> 7) }; return sysexCmd (out, 0x08, a, 2); }
// pad velocity curve entry block i (0..7: pressures 16 i .. 16 i + 15 -> velocities), curve 0 SOFT / 1 NORMAL / 2 HARD
inline int setPadCurveBlock (uint8_t* out, int curve, int i)
{
    uint8_t a[17]; a[0] = (uint8_t) (16 * (i & 7));
    for (int k = 0; k < 16; ++k)
    {
        const double x = (16 * (i & 7) + k) / 127.0, y = curve <= 0 ? std::sqrt (x) : curve >= 2 ? x * x : x;
        a[1 + k] = (uint8_t) std::max (1, std::min (127, (int) (y * 127.0 + 0.5)));
    }
    return sysexCmd (out, 0x20, a, 17);
}

// ---- one button, Live's way: a quick press is a tap, a press held past kLock with nothing else done locks it on
// (Mute / Solo / Stop Clip), anything else pressed or turned while it is held makes it a modifier ("used") ----------
struct HoldButton
{
    static constexpr double kTap = 0.5;        // shorter, nothing else used: a tap
    static constexpr double kLock = 1.0;       // Live: "holding the Mute button for a few moments will lock it on"
    bool down = false, used = false, locked = false, unlocking = false, latched = false, latchedAtPress = false;
    double at = 0.0;
    void press (double now) { if (down) return; down = true; used = false; at = now; unlocking = locked; latchedAtPress = latched; }
    // the release: true = it was a tap (a made-up release, now == kCancel, never is)
    bool release (double now)
    {
        if (! down) return false;
        down = false;
        const bool tap = ! used && now != kCancel && now - at < kTap;
        if (unlocking && ! used && now != kCancel) locked = false;
        unlocking = false;
        return tap;
    }
    bool lockDue (double now) const { return down && ! used && ! locked && ! unlocking && now - at >= kLock; }
    bool heldFor (double now, double s) const { return down && now - at >= s; }
    bool active() const { return down || locked; }
    // tap = latch on / off, hold = momentary (Accent, Repeat)
    bool latchOn() const { return down || latched; }
    void reset() { *this = HoldButton(); }
};

// ---- Repeat (Live: "holding a pad retriggers it at the rate of the Scene/Grid buttons; a quick press latches, press
// and hold is momentary; pad pressure sets the volume") --------------------------------------------------------------
struct Repeat
{
    HoldButton btn;
    int rate = 3;                                              // scene button index, 0 = top (1/32t) .. 7 = bottom (1/4)
    static int divOf (int i) { static const int d[8] = { 48, 32, 24, 16, 12, 8, 6, 4 }; return d[i & 7]; }
    static const char* nameOf (int i) { static const char* n[8] = { "1/32T", "1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4T", "1/4" }; return n[i & 7]; }
    bool on() const { return btn.latchOn(); }
    // a track pad (DRUMS) down / up; true = the press is held back (playing: the first hit is the next grid point,
    // as the strip REPEAT does)
    bool padDown (int t, int vel, bool playing)
    {
        t &= 15;
        held[t] = true; velocity[t] = vel; pressure[t] = 0;
        const bool back = on() && playing;
        sounded[t] = ! back;
        return back;
    }
    // the pad let go: true = send the pad's release (false: a held-back press that never sounded, so no release reaches
    // the engine; a sequenced note on that track is not cut)
    bool padUp (int t) { t &= 15; held[t] = false; pressure[t] = 0; const bool s = sounded[t]; sounded[t] = false; return s; }
    void padPressure (int t, int v) { if (held[t & 15]) pressure[t & 15] = v; }
    // one UI tick: re-hit every held pad on the grid
    void tick (Host& h, double now, bool accent)
    {
        const bool playing = h.playing();
        const double bpm = std::max (20.0, h.bpm()), beats = playing ? h.repeatBeats() : 0.0;
        const int swing = h.repeatSwing(), div = divOf (rate);
        for (int t = 0; t < 16; ++t)
        {
            const bool hd = on() && held[t];
            if (pad[t].step (hd, prev[t], playing, beats, now, bpm, div, swing))
            {
                const int v = accent ? 127 : pressure[t] > 0 ? std::max (1, pressure[t]) : velocity[t];
                h.trackPad (t, false, 0);
                h.trackPad (t, true, v);
                sounded[t] = true;
                ++hits;
            }
            prev[t] = hd;
        }
    }
    void reset() { btn.reset(); for (auto& p : pad) p = {}; for (int t = 0; t < 16; ++t) { held[t] = prev[t] = sounded[t] = false; pressure[t] = 0; } }
    int hits = 0;                                              // tests
    bool held[16] {}, prev[16] {}, sounded[16] {};
    int velocity[16] {}, pressure[16] {};
    strip::RepeatPad pad[16];
};

// ---- [push2dec] footswitch 1 = HOLD on SAMPLE tracks (a sustain pedal for the pads): while the pedal is down, a pad
// of a SAMPLE track (Host::canHold) let go keeps sounding; its release goes out when the pedal comes up (or Push
// leaves). A pad pressed again meanwhile is played again; held down at the pedal's release, it stays until let go.
// DRUMS track pads, 16 VELOCITIES pads and NOTES on a SAMPLE track (chromatic pitch) all go through it.
struct PadHold
{
    bool on = false;
    uint16_t pads = 0;                                         // tracks whose pad release waits
    struct Note { int t, n; };
    std::vector<Note> notes;                                   // NOTES (t, note) releases that wait
    // a pad / note let go: true = held back (the pedal is down and the track holds)
    bool padUp (const Host& h, int t) { if (! on || ! h.canHold (t)) return false; pads = (uint16_t) (pads | 1u << (t & 15)); return true; }
    void padDown (int t) { pads = (uint16_t) (pads & ~(1u << (t & 15))); }
    bool noteUp (const Host& h, int t, int n)
    {
        if (! on || ! h.canHold (t)) return false;
        for (auto& x : notes) if (x.t == t && x.n == n) return true;
        notes.push_back ({ t, n });
        return true;
    }
    void noteDown (int t, int n) { for (size_t i = 0; i < notes.size(); ++i) if (notes[i].t == t && notes[i].n == n) { notes.erase (notes.begin() + (long) i); return; } }
    // the pedal up (or Push gone): every held-back release now; how many
    int release (Host& h)
    {
        on = false;
        int n = 0;
        for (int t = 0; t < 16; ++t) if (pads >> t & 1u) { h.trackPad (t, false, 0); ++n; }
        for (auto& x : notes) { h.playNote (x.t, x.n, false, 0); ++n; }
        pads = 0; notes.clear();
        return n;
    }
};

// ---- the panels on Push's screen while a button is held / toggled ------------------------------------------------
class EditPanel
{
public:
    enum class Kind { None, Scale, Quantize, Length, Setup };
    EditPanel (Host& h, Config& c) : host (h), cfg (c) {}
    Kind kind = Kind::None;
    bool active() const { return kind != Kind::None; }
    // NOTES state the SCALE panel edits (Push-only, never saved): In Key / Chromatic, Fixed
    bool* inKey = nullptr;
    bool* fixed = nullptr;
    std::function<void()> setupChanged;                        // Core: send the Push Setup values to Push
    std::function<void()> settingsChanged;                     // [push2dec] Core: a saved value changed (written on close)

    // SCALE: Live's key buttons, circle of fifths (upper 2-7 C G D A E B, lower 2-7 F Bb Eb Ab Db Gb), upper 1 = IN KEY
    // / CHROMATIC, lower 1 = FIXED; encoders 2-7 = scale type
    static int keyOf (int c)
    {
        static const int up[8] = { -1, 0, 7, 2, 9, 4, 11, -1 }, lo[8] = { -1, 5, 10, 3, 8, 1, 6, -1 };
        if (c >= cc::UpperFirst && c <= cc::UpperLast) return up[c - cc::UpperFirst];
        if (c >= cc::LowerFirst && c <= cc::LowerLast) return lo[c - cc::LowerFirst];
        return -1;
    }
    static const char* keyName (int k) { static const char* n[12] = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" }; return n[(k % 12 + 12) % 12]; }
    static const char* scaleShort (int i)
    {
        static const char* n[22] = { "CHROMATIC", "MAJOR", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYDIAN", "MINOR", "LOCRIAN", "MAJ PENTA",
            "MIN PENTA", "WHOLE TONE", "DIMINISH", "COMB DIM", "ALTERED", "MAJ BLUES", "MIN BLUES", "BHAIRAV", "GAMANASRAMA", "TODI",
            "HAWAIIAN", "RYUKYU", "MIYAKOBUSHI" };
        return n[std::max (0, std::min (21, i))];
    }
    // FIXED LENGTH: Live's lower-button lengths that fit EMBER16 (1 beat .. 16 bars; Live's 32 bars has no EMBER16 match)
    static int lengthSteps (int i) { static const int s[8] = { 4, 8, 16, 32, 64, 128, 256, -1 }; return s[i & 7]; }
    static const char* lengthName (int i) { static const char* n[8] = { "1 BEAT", "2 BEATS", "1 BAR", "2 BARS", "4 BARS", "8 BARS", "16 BARS", "" }; return n[i & 7]; }
    static const char* quantName (int q) { static const char* n[6] = { "OFF", "1/32", "1/16T", "1/16", "1/8T", "1/8" }; return q >= 0 && q < 6 ? n[q] : "--"; }
    static const char* speedName (int t) { return t >= 10 ? "SLOW" : t <= 4 ? "FAST" : "NORMAL"; }

    bool encoder (int i, int ticks)
    {
        if (! active() || i < 0 || i > 7) return false;
        const int n = acc[i].take (ticks, 7);
        if (n == 0) return true;
        switch (kind)
        {
            case Kind::Scale:
                if (i >= 1 && i <= 6 && host.scaleEditable()) { host.setScaleType (std::max (0, std::min (21, host.scaleType() + n))); act ("scale %s", scaleShort (host.scaleType())); }
                break;
            case Kind::Quantize:
                if (i == 0 && host.recQuantize() >= 0) { host.setRecQuantize (std::max (0, std::min (5, host.recQuantize() + n))); act ("record quantize %s", quantName (host.recQuantize())); }
                if (i == 1 && host.swingPercent() >= 0) { host.setSwingPercent (std::max (0, std::min (100, host.swingPercent() + n))); act ("swing %d %%", host.swingPercent()); }
                if (i == 2) { cfg.quantGrid = std::max (0, std::min (kQuantGrids - 1, cfg.quantGrid + n)); act ("quantize to %s", quantGridName (cfg.quantGrid)); saved(); }   // [push2dec]
                if (i == 3) { cfg.quantAmount = std::max (0, std::min (100, cfg.quantAmount + n)); act ("quantize amount %d %%", cfg.quantAmount); saved(); }
                break;
            case Kind::Setup:
                if (i == 0) { cfg.padCurve = std::max (0, std::min (2, cfg.padCurve + n)); changed(); }
                if (i == 1) { cfg.ledBrightness = std::max (8, std::min (127, cfg.ledBrightness + 8 * n)); changed(); }
                if (i == 2) { cfg.displayBrightness = std::max (16, std::min (255, cfg.displayBrightness + 16 * n)); changed(); }
                if (i == 3) { const int sp[3] = { 10, 7, 4 }; int k = cfg.ticksPerDetent >= 10 ? 0 : cfg.ticksPerDetent <= 4 ? 2 : 1; k = std::max (0, std::min (2, k + n)); cfg.ticksPerDetent = sp[k]; act ("knob speed %s", speedName (cfg.ticksPerDetent)); saved(); }
                if (i == 4) { cfg.sessionLaunch = n > 0 ? Config::SessionLaunch::WholePattern : Config::SessionLaunch::OneTrack; act ("workflow %s", cfg.sessionLaunch == Config::SessionLaunch::OneTrack ? "TRACK" : "ROW"); saved(); }
                break;
            default: break;
        }
        return true;
    }
    // upper / lower buttons while a panel is shown (all of them: nothing reaches the display mode under it)
    bool button (int c, bool down)
    {
        if (! active()) return false;
        const bool row = (c >= cc::UpperFirst && c <= cc::UpperLast) || (c >= cc::LowerFirst && c <= cc::LowerLast);
        if (! row) return false;
        if (! down) return true;
        if (kind == Kind::Scale)
        {
            if (c == cc::UpperFirst) { if (inKey) { *inKey = ! *inKey; act ("%s", *inKey ? "IN KEY" : "CHROMATIC"); } return true; }
            if (c == cc::LowerFirst) { if (fixed) { *fixed = ! *fixed; act ("layout %s", *fixed ? "FIXED" : "MOVING (root at the bottom left)"); } return true; }
            const int k = keyOf (c);
            if (k >= 0 && host.scaleRootEditable()) { host.setScaleRoot (k); act ("root %s", keyName (k)); }
            else act ("not used (root = the sample's own pitch)");
            return true;
        }
        if (kind == Kind::Length && c >= cc::LowerFirst && c <= cc::LowerLast)
        {
            const int i = c - cc::LowerFirst, n = lengthSteps (i);
            if (n > 0) { host.setPatternSteps (n); act ("pattern length %s", lengthName (i)); }
            else act ("not used");
            return true;
        }
        if (kind == Kind::Setup && c == cc::UpperFirst + 7 && openAt) { close(); openAt(); return true; }   // [pushlook2]
        act ("not used");
        return true;
    }
    void paint (Surface& s)
    {
        for (int i = 0; i < 8; ++i) { s.setCc (cc::UpperFirst + i, col::Off); s.setCc (cc::LowerFirst + i, col::Off); }
        if (kind == Kind::Scale)
        {
            const bool ed = host.scaleRootEditable();
            for (int i = 0; i < 16; ++i)
            {
                const int c = i < 8 ? cc::UpperFirst + i : cc::LowerFirst + i - 8, k = keyOf (c);
                if (k >= 0) s.setCc (c, ! ed ? col::Off : k == host.scaleRoot() ? col::White : col::WhiteDim);
            }
            s.setCc (cc::UpperFirst, inKey != nullptr && *inKey ? col::White : col::WhiteDim);
            s.setCc (cc::LowerFirst, fixed != nullptr && *fixed ? col::White : col::WhiteDim);
        }
        else if (kind == Kind::Length)
        {
            for (int i = 0; i < 7; ++i) s.setCc (cc::LowerFirst + i, lengthSteps (i) == host.patternLength() ? col::White : col::WhiteDim);
        }
    }
    void view (View& v) { page (v); if (kind != Kind::None) look::prettify (v.context, v.note, sizeof v.note); }   // [pushlook2] what the panel is about, under it
    void page (View& v)
    {
        v.style = View::Style::Bars;
        if (kind == Kind::Scale)
        {
            PUSH_SET (v.mode, "EMBER16 . SCALE");
            char tn[24]; host.trackName (host.selectedTrack(), tn, sizeof tn);
            std::snprintf (v.context, sizeof v.context, "TRACK %02d . %s . %s %s%s", host.selectedTrack() + 1, tn, keyName (host.scaleRoot()),
                           scaleShort (host.scaleType()), host.scaleFollowsKey() ? " . MASTER KEY" : "");
            PUSH_SET (v.upper[0].label, inKey != nullptr && *inKey ? "IN KEY" : "CHROMATIC"); v.upper[0].lit = true;
            PUSH_SET (v.lower[0].label, fixed != nullptr && *fixed ? "FIXED" : "MOVING"); v.lower[0].lit = fixed != nullptr && *fixed;
            for (int i = 0; i < 16; ++i)
            {
                const int c = i < 8 ? cc::UpperFirst + i : cc::LowerFirst + i - 8, k = keyOf (c);
                if (k < 0) continue;
                auto& b = c >= cc::UpperFirst ? v.upper[c - cc::UpperFirst] : v.lower[c - cc::LowerFirst];
                PUSH_SET (b.label, keyName (k)); b.lit = k == host.scaleRoot(); b.dim = ! host.scaleRootEditable();
            }
            PUSH_SET (v.col[0].name, "ROOT"); PUSH_SET (v.col[0].value, keyName (host.scaleRoot()));
            const int st = host.scaleType();
            for (int i = 1; i <= 6; ++i)
            {
                const int j = st - 3 + i;                      // the list window: the current scale on column 4
                auto& c = v.col[i];
                if (j < 0 || j > 21) continue;
                PUSH_SET (c.name, j == st ? "SCALE" : "");
                PUSH_SET (c.value, scaleShort (j));
                c.valueColour = j == st ? ink::Text : ink::Dim;
                c.touched = j == st;                              // (the accent)
            }
            return;
        }
        if (kind == Kind::Quantize)
        {
            PUSH_SET (v.mode, "EMBER16 . QUANTIZE");
            PUSH_SET (v.context, "QUANTIZE = THE SELECTED CLIP . QUANTIZE + PAD / CLIP = THAT ONE");
            PUSH_SET (v.col[0].name, "REC QUANTIZE"); PUSH_SET (v.col[0].value, quantName (host.recQuantize()));
            PUSH_SET (v.col[1].name, "SWING");
            if (host.swingPercent() >= 0) std::snprintf (v.col[1].value, sizeof v.col[1].value, "%d %%", host.swingPercent()); else PUSH_SET (v.col[1].value, "--");
            v.col[1].pos = std::max (0, host.swingPercent()) * 10;
            PUSH_SET (v.col[2].name, "QUANTIZE TO"); PUSH_SET (v.col[2].value, quantGridName (cfg.quantGrid));   // [push2dec]
            PUSH_SET (v.col[3].name, "AMOUNT"); std::snprintf (v.col[3].value, sizeof v.col[3].value, "%d %%", cfg.quantAmount);
            v.col[3].pos = cfg.quantAmount * 10;
            return;
        }
        if (kind == Kind::Length)
        {
            PUSH_SET (v.mode, "EMBER16 . FIXED LENGTH");
            std::snprintf (v.context, sizeof v.context, "PATTERN P%02d . LENGTH %d STEPS", host.currentPattern() + 1, host.patternLength());
            for (int i = 0; i < 7; ++i) { PUSH_SET (v.lower[i].label, lengthName (i)); v.lower[i].lit = lengthSteps (i) == host.patternLength(); }
            PUSH_SET (v.col[0].name, "LENGTH");
            const int n = host.patternLength();
            if (n % 16 == 0) std::snprintf (v.col[0].value, sizeof v.col[0].value, "%d BAR%s", n / 16, n == 16 ? "" : "S");
            else std::snprintf (v.col[0].value, sizeof v.col[0].value, "%d STEPS", n);
            return;
        }
        if (kind == Kind::Setup)
        {
            static const char* curve[3] = { "SOFT", "NORMAL", "HARD" };
            PUSH_SET (v.mode, "EMBER16 . PUSH SETUP");
            PUSH_SET (v.upper[7].label, "AFTERTOUCH");
            PUSH_SET (v.context, "PUSH 2 SETTINGS (SAVED ON THIS SP-16, NOT IN THE PROJECT)");
            const char* names[5] = { "PAD CURVE", "LED BRIGHT", "DISPLAY", "KNOB SPEED", "WORKFLOW" };
            for (int i = 0; i < 5; ++i) PUSH_SET (v.col[i].name, names[i]);
            PUSH_SET (v.col[0].value, curve[std::max (0, std::min (2, cfg.padCurve))]);
            std::snprintf (v.col[1].value, sizeof v.col[1].value, "%d", cfg.ledBrightness); v.col[1].pos = cfg.ledBrightness * 1000 / 127;
            std::snprintf (v.col[2].value, sizeof v.col[2].value, "%d", cfg.displayBrightness); v.col[2].pos = cfg.displayBrightness * 1000 / 255;
            PUSH_SET (v.col[3].value, speedName (cfg.ticksPerDetent));
            PUSH_SET (v.col[4].value, cfg.sessionLaunch == Config::SessionLaunch::OneTrack ? "TRACK" : "ROW");
        }
    }
    std::function<void()> openAt;                              // [pushlook2] AFTERTOUCH (Core)
    void close() { kind = Kind::None; for (auto& a : acc) a = {}; }
private:
    void changed() { act ("setup: curve %d led %d display %d", cfg.padCurve, cfg.ledBrightness, cfg.displayBrightness); cfg.hwSet = true; if (setupChanged) setupChanged(); saved(); }
    void saved() { if (settingsChanged) settingsChanged(); }
    Host& host;
    Config& cfg;
    TickAcc acc[8];
};
} // namespace push
