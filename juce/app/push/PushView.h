// [push2] The Push display page model and its one renderer (spec 3.0 "Display conventions"): 8 columns of 120 px, one
// above each encoder, with the upper / lower button labels at the edges. Every mode fills a View; drawView() turns it
// into pixels on a Canvas. Plain C++.
// [pushlook2] The look (user, 2026-12-23): the selected track's colour is the one accent; white = a value you can change, gray = its
// name; three text sizes (13 / 21 / 29 px, Barlow Semi Condensed) and one large number for a turned control. No status line.
//
//  y   0..20  the upper buttons' labels; the one shown = white over a line of the accent; a list button = name + value
//  y  22..57  name and value above their encoders (pages with a picture)
//  y  58..137 the page's picture over the whole width: effect, waveform, steps, notes, faders ... (no picture: each value as a wide bar)
//  y 139..159 the lower buttons: tracks with their colour as a line, the selected one filled
// Over it: the turned control (TEMPO ..), a question, the mode just chosen, the list, and with Shift held where you are and what
// Shift does (what the old status line said).
#pragma once
#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>
#include "PushCanvas.h"
#include "PushPicData.h"                 // [push2xy]

namespace push
{
struct View
{
    enum class Style : uint8_t { Knobs, Bars, Mixer, Session };
    struct Button
    {
        char label[16] {};
        bool lit = false;
        uint16_t colour = 0;              // 0 = the theme's (select.fill when lit, text.label when not)
        bool dim = false;                 // unavailable (bypassed block ...)
        bool track = false;               // a track button: lit = a box in `colour`, text.ink; name after the number
        char name[16] {};                 // [push2look] the track's name, drawn after the label
        char chip[6] {};                  // "M" / "S" / "STOP": a small box at the right
        uint16_t chipColour = 0;
        bool hit = false;                 // [push2anim] HOME tile: the track plays a step now
        int16_t level = 0;                // [pushlook2] HOME tile: the sound it makes now, 0..1000
    };
    struct Column
    {
        char name[16] {};
        char value[16] {};
        int pos = -1;                     // gauge 0..1000, -1 none
        bool centred = false, lock = false, dim = false, touched = false;
        int meter = -1;                   // 0..1000 vertical meter, -1 none
        uint16_t valueColour = ink::Text, gaugeColour = 0;   // gaugeColour 0 = gauge.fill
        bool bar = false; uint16_t barColour = 0;
        bool fx = false;                  // [push2look] DEVICE: a dock knob name (text.fx, the SP-16 dock's orange)
        bool fader = false;               // MIXER: a vertical fader (VOLUMES / SENDS), else the value alone / an arc (PANS)
        char chip[20] {};                 // KNOBS: a box in chipColour under the value (DEVICE: the track under SELECTOR)
        uint16_t chipColour = 0;
        // SESSION: the track's pattern
        int play = -2;                    // -2 none, -1 stopped, >= 0 the pattern playing (P = play + 1)
        bool running = false;             // the transport runs (else the pattern is shown grey, no play mark)
        int next = -1;                    // >= 0 the pattern queued, kNextStop = a stop queued
        int progress = -1;                // 0..1000 through the pattern
        uint16_t steps = 0;               // 16 steps of the bar playing, bit s = step s on
        int head = -1;                    // the playhead step 0..15
        int8_t barNow = 0, bars = 0;      // [pushlook2] bar barNow + 1 of bars
        bool muted = false;
        // [push2anim] (defaults = the static look)
        int peak = -1;                    // a meter's peak-hold mark 0..1000, -1 none
        // [modsize] > 0: the value is one of a list (DEVICE: a destination knob) drawn at ONE size for the whole list,
        // never above this (Canvas::listPx), never shrunk per name; 0 = the usual per-value fit
        int listPx = 0;
        // [push2plug] a plug-in parameter (DEVICE on a plug-in, PushPlug.h): the longer name / value below, each at ONE
        // fixed size (name 12 px, value 18 px, touched 22 px), cut with U+2026, never shrunk per name
        bool plug = false;
        char pname[48] {};
        char pvalue[32] {};
    };
    static constexpr int kNextStop = 1000;
    struct Strip                          // BARS: the held step's track, 64 steps (STEP DETAIL in DRUMS)
    {
        bool on = false;
        uint64_t bits = 0, locks = 0;
        int first = 0;                    // the first step shown (step numbers in the caption)
        int held = -1, play = -1;         // 0..63 in the strip, -1 none
        int frameFrom = -1, frameTo = -1; // the steps the pads show (framed)
        uint16_t colour = 0;
        int playFrac = -1;                // [push2anim] 0..1000 through the playing step (the playhead sweeps), -1 = a step mark
    };
    // [push2anim] a page picture over the dock columns 1-6 (DEVICE): the shown SP-16 page drawn from its own knob
    // values (the columns' eased gauges, so the picture moves as the knobs do) and live state. PushGraphic.h.
    static constexpr int kWaveCols = 177;
    struct Graphic
    {
        enum Kind : uint8_t { None, Env, Filter, Lfo, Reverb, Delay, Euclid, Wave };
        Kind kind = None;
        int8_t src[6] { -1, -1, -1, -1, -1, -1 };   // the columns its inputs come from (kind's order, -1 none)
        int16_t val[3] { -1, -1, -1 };    // [pushlook2] an input that has no gauge (0..1000, -1 = the column's)
        char shape[16] {};                // LFO shape / filter type (the knob's value text)
        int phase = -1;                   // 0..1000: the LFO dot, the Euclid head (step x 1000 / steps), -1 none
        int hits = 0, steps = 0, rotate = 0;
        int beatTap = -1;                 // DELAY: the tap lit on this beat
        int play = -1;                    // WAVE: the playhead 0..1000 of the file, -1 none
        int marks[3] { -1, -1, -1 };      // WAVE: START / END / LOOP 0..1000 of the file
        int n = 0;                        // WAVE: columns
        int8_t lo[kWaveCols] {}, hi[kWaveCols] {};
        uint16_t colour = 0;
    };
    Style style = Style::Knobs;
    Button upper[8], lower[8];
    Column col[8];
    Strip strip;
    char mode[48] {};                     // [push2nav] the breadcrumb fits
    char context[64] {};
    // a free picture over columns [picFrom, picTo] in the graphic area; the mode draws it after drawView
    int picFrom = -1, picTo = -1;
    // a centred message box (overlays, confirms), "" = none
    char message[40] {};
    // [push2nav] a hint row over the whole status line (Shift held: what Shift + each control does), "" = none
    char hint[200] {};
    // [push2look] the value popup (Tempo / Swing / Master: controls with no column), name "" = none
    char popName[24] {}, popValue[24] {};
    // [push2look] the mode chip, 1.5 s after a mode change ("DRUMS · 3 HAT CL"), and the connect toast
    char chip[48] {};
    // [push2anim] motion and live state (all default = the static look, PUSH SCREEN ANIMATION OFF)
    uint8_t anim = 0;                     // 0 OFF, 1 REDUCED, 2 FULL (what the renderer may add)
    int chipWipe = 1000, popWipe = 1000;  // 0..1000 how much of the chip / popup is shown (they open as a wipe)
    int chipFade = 32;                    // 0..32 the chip's strength (it fades out)
    int bar = 0, beat = -1;               // the transport's bar (1..) and beat (1..4) in the status line, beat -1 = none
    int pulse = 0;                        // 0..32 the beat pulse (32 on the beat, decays over it)
    bool blinkOff = false;                // queued items blink in tempo: this half beat they are dim
    Graphic graphic;
    bool home = false;                    // [push2anim] HOME: the 16 tracks as tiles (upper + lower rows)
    // [push2anim] the list browser as a scrolling list (PushList.h): rows cursor-3 .. cursor+3, the cursor row in the
    // middle; scroll = the position shown x 100 (eased toward cursor x 100, so the rows glide)
    struct ListPic
    {
        bool on = false;
        int n = 0, cursor = 0, scroll = 0;
        char row[7][32] {};
        bool pick[7] {};
    };
    ListPic list;
    PicData pic;                          // [push2xy] the XY / EUCLID / MOD pictures (PushPics.h)
    // ---- [pushlook2]
    uint16_t accent = 0;                  // the selected track's colour (0 = orange)
    int16_t level = 0;                    // that track's sound now, 0..1000 (pictures that show it)
    char note[96] {};                     // a line under the bars (a plug-in: bank, name)
    int popBeat = -1, popPos = -1;        // the turned control: the beat 0..3 (TEMPO), else its place 0..1000
    struct Steps                          // steps as columns (STEP DETAIL, DRUMS)
    {
        bool on = false, drum = false; uint8_t n = 0; int16_t first = 0;   // drum: beside the page's name, no numbers
        uint8_t vel[32] {};               // 0 = no step, else its velocity
        uint32_t locks = 0;
        int8_t held = -1, play = -1; uint8_t repeats = 0;
        uint16_t colour = 0;
    };
    Steps steps;
    struct Roll                           // NOTES: the notes of the bars shown
    {
        struct Note { uint8_t step, note, vel, pad; uint16_t len; };   // len in 1/4 steps
        bool on = false; uint8_t count = 0, steps = 32, lo = 48, hi = 72, root = 0, press = 0;
        int8_t play = -1; uint16_t mask = 0xfff;
        uint32_t held[4] {};              // the keys held on the pads, a bit each
        Note note[64] {};
    };
    Roll roll;
    struct Head                           // what the page is on, at the left (DRUMS, NOTES, a list)
    {
        static constexpr int kWave = 44;
        char big[32] {}, line[3][40] {};
        bool hot = false, wide = false, waves = false;
        int16_t press = 0;                // the pressure on it now, 0..1000: brighter
        uint8_t wave[kWave] {};           // a small picture of the sound
    };
    Head head;
    struct Song { bool on = false; uint8_t n = 0; int8_t cur = -1, play = -1; uint8_t scene[8] {}, pattern[8] {}, repeat[8] {}; };
    Song song;
    FxPic fx;                             // an effect's own picture (PushFxPics.h)
    AtPic at;                             // AFTERTOUCH (PushAtPic.h)
};
static_assert (std::is_trivially_copyable<View>::value, "View is compared with memcmp");
// [push2fix] A View (or a part of one) set to its defaults with every padding byte zero, so two Views of the same page
// compare equal bytewise. Use this, never `x = T {}` (a temporary's padding is whatever the stack held), and never
// __builtin_clear_padding: GCC 12 (the unit's arm-linux-gnueabi-g++ 12.4, also aarch64 g++ 12.2) gets View's padding
// wrong and zeroes bytes INSIDE upper[0..4].label ("SCENE 1" -> "", "SCENE 2" -> "SCE", "SCENE 3" -> ""): the Push
// Session headers on the unit (2026-12-20). push_test testPaddingSafeView checks the tick path.
template <typename T> inline void zeroInit (T& x)
{
    static_assert (std::is_trivially_copyable<T>::value, "zeroInit: trivially copyable types only");
    std::memset (static_cast<void*> (&x), 0, sizeof x);
    new (&x) T();
}

inline void setText (char* dst, int n, const char* s) { std::snprintf (dst, (size_t) n, "%s", s ? s : ""); }
#define PUSH_SET(field, s) ::push::setText (field, (int) sizeof (field), s)

namespace look
{
// ---- the three sizes (the font's faces, PushFontData.h) and the page's lines (baselines)
constexpr int S = 13, M = 21, L = 29, XL = 86;
constexpr int kTabBase = 14, kTabLine = 19, kNameBase = 33, kValueBase = 52, kPicY = 58, kPicEnd = 137, kTrackY = 141, kTrackH = 19, kTrackBase = 155, kTrackLine = 158;
constexpr int kInset = 14, kColW = 92, kTextW = 104;                    // a column's text starts at + 14; its bars are 92 px wide

// " . " -> " · ", " > " -> " › "
inline void prettify (const char* s, char* out, int n)
{
    int o = 0;
    for (const char* p = s; *p && o < n - 4; ++p)
    {
        if (p[0] == ' ' && (p[1] == '.' || p[1] == '>') && p[2] == ' ')
        {
            out[o++] = ' ';
            if (p[1] == '.') { out[o++] = (char) 0xc2; out[o++] = (char) 0xb7; }
            else { out[o++] = (char) 0xe2; out[o++] = (char) 0x80; out[o++] = (char) 0xba; }
            ++p;
            continue;
        }
        out[o++] = *p;
    }
    out[o] = 0;
}
inline uint16_t onFill (const Canvas& cv, uint16_t fillC) { return luma565 (fillC) > 105 ? cv.theme->ink : kDark.max; }
// "<NAME" / "NAME>" (more blocks that way) and "< BACK" drawn with the angle quotes
inline const char* angles (const char* s, char* out, int n)
{
    const size_t len = std::strlen (s);
    const bool l = s[0] == '<', r = len > 1 && s[len - 1] == '>';
    if (! l && ! r) return s;
    const char* body = s + (l ? 1 : 0);
    while (l && *body == ' ') ++body;
    const int bl = (int) std::strlen (body) - (r ? 1 : 0);
    std::snprintf (out, (size_t) n, "%s%.*s%s", l ? "\xe2\x80\xb9 " : "", bl, body, r ? " \xe2\x80\xba" : "");
    return out;
}
// ---- colours: white = a value, gray = its name, the accent = the track; everything else is a mix of these with the ground
inline uint16_t gray (const Canvas& cv) { return cv.theme->seq; }
inline uint16_t faint (const Canvas& cv) { return blend565 (cv.theme->ground, cv.theme->seq, 18); }     // muted, empty, not available
inline uint16_t line (const Canvas& cv) { return cv.day() ? cv.theme->guide : bgr565 (41, 40, 41); }      // an empty bar (565: these two stay gray)
inline uint16_t well (const Canvas& cv) { return cv.day() ? blend565 (cv.theme->ground, cv.theme->guide, 13) : bgr565 (16, 16, 16); }     // a box's ground
inline uint16_t tint (const Canvas& cv, uint16_t c, int k) { return blend565 (cv.theme->ground, c, k); }   // k 0..32
inline uint16_t accentText (const Canvas& cv, uint16_t c) { return cv.day() ? blend565 (c, cv.theme->max, 14) : luma565 (c) < 85 ? blend565 (c, cv.theme->max, 9) : c; }
// text on its baseline
inline int text (Canvas& cv, const char* s, int x, int base, int w, int align, int px, uint16_t c, int minPx = S)
{
    if (s == nullptr || *s == 0) return 0;
    const Canvas::Fit ft = Canvas::fit (s, px, w, minPx);
    return cv.text (s, x, base - ft.f->ascent, w, align, px, c, minPx);
}
inline int width (const char* s, int px) { return Canvas::textWidth (s, px); }

// an upper button: its label; the one shown now = white on a line of the accent. A list button = its name and what it is set to
inline void upper (Canvas& cv, const View::Button& u, int x, uint16_t accent)
{
    if (! u.label[0]) return;
    char buf[32]; const char* label = angles (u.label, buf, sizeof buf);
    if (! u.track && u.name[0])
    {
        const int lw = width (label, S), vw = width (u.name, S);
        const int v = std::min (vw, 107 - std::min (lw, 44)), l = std::min (lw, 107 - v), x0 = x + 60 - (l + 5 + v) / 2;
        text (cv, label, x0, kTabBase, l, 0, S, gray (cv));
        text (cv, u.name, x0 + l + 5, kTabBase, v, 0, S, cv.theme->max);
        return;
    }
    const uint16_t c = u.colour ? cv.ink (u.colour) : accent;
    const bool dim = u.dim;
    if (u.track)
    {   // EUCLID / XY: a track's button
        text (cv, label, x + 6, kTabBase, 108, 1, S, dim ? faint (cv) : u.lit ? cv.theme->max : gray (cv));
        cv.fill (x + kInset, kTabLine, kColW, 2, dim ? line (cv) : u.lit ? c : tint (cv, c, 14));
        return;
    }
    text (cv, label, x + 6, kTabBase, 108, 1, S, dim ? faint (cv) : u.lit ? cv.theme->max : gray (cv));
    if (u.lit) cv.fill (x + kInset, kTabLine, kColW, 2, c);
}
// a lower button: a track (number, name, its colour as a line; the selected one filled), or a plain button
inline void lower (Canvas& cv, const View::Button& l, int x, uint16_t accent)
{
    if (! l.label[0] && ! l.name[0]) return;
    const uint16_t c = l.colour ? cv.ink (l.colour) : accent;
    char buf[32]; const char* label = angles (l.label, buf, sizeof buf);
    const bool off = l.dim || (l.track && l.chip[0] == 'M');
    uint16_t tc = off ? faint (cv) : gray (cv);
    if (l.lit) { cv.fill (x + 4, kTrackY, 112, kTrackH, off ? tint (cv, c, 18) : c); tc = onFill (cv, off ? tint (cv, c, 18) : c); }
    else if (l.track) cv.fill (x + kInset, kTrackLine, kColW, 2, off ? tint (cv, c, 11) : c);
    const char* tag = l.chip[0] == 'M' && ! l.chip[1] ? "MUTE" : l.chip[0] == 'S' && ! l.chip[1] ? "SOLO" : l.chip;
    const int tw = *tag ? width (tag, S) + 5 : 0, w = 108;
    // number (or MUTE / SOLO / STOP instead of it) + name, centred together; the name gives way first
    const char* lead = *tag && l.name[0] ? tag : label;
    const int nw = width (lead, S), gap = l.name[0] ? 5 : 0;
    if (! l.name[0])
    {
        const Canvas::Fit f = Canvas::fit (label, S, w - tw, S);
        const int x0 = x + 6 + (w - f.w - tw) / 2;
        text (cv, label, x0, kTrackBase, f.w, 0, S, tc);
        if (tw) text (cv, tag, x0 + f.w + 5, kTrackBase, tw - 5, 0, S, l.lit ? tc : cv.theme->max);
        return;
    }
    const Canvas::Fit f = Canvas::fit (l.name, S, w - nw - gap, S);
    const int x0 = x + 6 + (w - nw - gap - f.w) / 2;
    text (cv, lead, x0, kTrackBase, nw, 0, S, *tag == 'S' && ! l.lit ? cv.theme->max : tc);
    text (cv, l.name, x0 + nw + gap, kTrackBase, f.w, 0, S, tc);
}
inline uint16_t nameInk (const Canvas& cv, const View::Column& c) { return c.dim ? faint (cv) : c.touched ? cv.theme->max : gray (cv); }
inline uint16_t valueInk (const Canvas& cv, const View::Column& c, uint16_t accent)
{
    if (c.dim) return faint (cv);
    if (c.touched || c.lock) return accentText (cv, accent);
    return c.valueColour == ink::Dim ? faint (cv) : cv.theme->max;
}
// a column value: the medium size, a list's names all at one size (listPx), else down to the small one before it is cut
inline int value (Canvas& cv, const View::Column& c, int x, int base, uint16_t accent, int w = kTextW)
{
    const int px = c.listPx > 0 && c.listPx < M ? S : M;
    return text (cv, c.value, x + kInset, base, w, 0, px, valueInk (cv, c, accent), c.listPx > 0 ? px : S);
}
inline void name (Canvas& cv, const View::Column& c, int x, int base, int w = kTextW)
{
    if (c.lock) cv.fill (x + 5, base - 8, 5, 5, cv.theme->active);         // a step's own value
    text (cv, c.name, x + kInset, base, w, 0, S, nameInk (cv, c));
}
// name, value, a small gauge beside a short value (the rest of the column is the page's picture)
inline void knobSmall (Canvas& cv, const View::Column& c, int x, uint16_t accent)
{
    name (cv, c, x, kNameBase);
    const int w = value (cv, c, x, kValueBase, accent);
    if (c.pos >= 0 && w <= 54) cv.gauge (x + 72, 45, 34, 3, c.pos, line (cv), c.dim ? faint (cv) : c.touched || c.lock ? accentText (cv, accent) : cv.theme->max, c.centred);
}
// the wide bar of a value: filled to it (from the middle when it has two sides), a line at the value; level = the track's sound in it
inline void bar (Canvas& cv, const View::Column& c, int x, int y, int h, uint16_t accent)
{
    if (c.pos < 0) return;
    const bool hot = c.touched || c.lock;
    const int v = kColW * std::min (1000, c.pos) / 1000, x0 = x + kInset;
    const uint16_t f = c.dim ? tint (cv, cv.theme->seq, 7) : hot ? tint (cv, accent, 24) : tint (cv, cv.theme->max, 8);
    cv.fill (x0, y, kColW, h, well (cv));
    if (c.centred) { const int m = kColW / 2; cv.fill (x0 + std::min (m, v), y, std::max (1, std::abs (v - m)), h, f); cv.fill (x0 + m, y, 1, h, line (cv)); }
    else cv.fill (x0, y, v, h, f);
    cv.fill (x0 + std::max (0, std::min (kColW - 2, v - 1)), y, 2, h, c.dim ? faint (cv) : hot ? cv.theme->max : gray (cv));
    if (c.meter > 0) cv.fill (x0, y + h - 6, kColW * std::min (1000, c.meter) / 1000, 6, accent);
}
// name, value, the wide bar: pages with no picture (a plug-in, an instrument, MIDI ...)
inline void knobWide (Canvas& cv, const View::Column& c, int x, uint16_t accent, bool lineBelow)
{
    if (c.plug)
    {
        if (! c.pname[0]) return;
        text (cv, c.pname, x + kInset, 42, kTextW, 0, S, nameInk (cv, c), S);
        text (cv, c.pvalue, x + kInset, 67, kTextW, 0, M, valueInk (cv, c, accent), S);
    }
    else { name (cv, c, x, 42); value (cv, c, x, 67, accent); }
    bar (cv, c, x, 82, lineBelow ? 34 : 46, accent);
}
// MIX: value, a fader as wide as the column with the sound inside it; two-sided values from the middle
inline void mixer (Canvas& cv, const View& v, const View::Column& c, int i, uint16_t accent)
{
    const int x = 120 * i, x0 = x + kInset;
    const bool named = c.name[0] && std::strcmp (c.name, v.lower[i].name) != 0;    // MASTER: no track below to name it
    const bool mute = v.lower[i].chip[0] == 'M', solo = v.lower[i].chip[0] == 'S';
    const uint16_t tc = c.gaugeColour ? cv.ink (c.gaugeColour) : accent;
    if (! c.value[0]) return;
    View::Column k = c; k.dim = c.dim || mute;
    const int w = value (cv, k, x, 46, tc, c.fader || c.centred ? 60 : kTextW);
    const char* tag = named ? c.name : mute ? "MUTED" : solo ? "SOLO" : "";
    if (*tag && w <= 50) text (cv, tag, x0 + kColW - 50, 45, 50, 2, S, solo ? cv.theme->max : gray (cv));
    const int top = 54, h = 80, bot = top + h;
    cv.fill (x0, top, kColW, h, well (cv));
    const int lv = c.meter > 0 && ! mute ? h * std::min (1000, c.meter) / 1000 : 0;
    if (c.fader && c.pos >= 0)
    {
        const int f = h * std::min (1000, c.pos) / 1000;
        cv.fill (x0, bot - f, kColW, f, tint (cv, tc, mute || c.dim ? 4 : 9));
        const int s = f * std::min (1000, std::max (0, c.meter)) / 1000;            // the sound, inside what the fader lets through
        if (! mute) cv.fill (x0, bot - s, kColW, s, tint (cv, tc, 27));
        cv.fill (x0 - 3, std::max (top, bot - f - 1), kColW + 6, 3, mute || c.dim ? gray (cv) : c.touched ? accentText (cv, tc) : cv.theme->max);
    }
    else if (c.centred && c.pos >= 0)
    {
        cv.fill (x0, bot - lv, kColW, lv, tint (cv, tc, 9));
        const int m = kColW / 2, p = kColW * std::min (1000, c.pos) / 1000;
        cv.fill (x0 + std::min (m, p), top, std::max (2, std::abs (p - m)), h, tint (cv, tc, mute ? 8 : 24));
        cv.fill (x0 + m, top, 1, h, gray (cv));
        cv.fill (x0 + std::max (0, std::min (kColW - 3, p - 1)), top, 3, h, mute ? gray (cv) : cv.theme->max);
    }
    else cv.fill (x0, bot - lv, kColW, lv, tint (cv, tc, 20));
}
// SESSION: the pattern each track plays, where it is in it, what comes next, its 16 steps
inline void session (Canvas& cv, const View& v, const View::Column& c, int x, uint16_t accent)
{
    const int x0 = x + kInset;
    const uint16_t tc = c.muted ? gray (cv) : c.barColour ? cv.ink (c.barColour) : accent;
    char p[24];
    if (c.touched && c.value[0])
    {   // the encoder (MIX): its value instead of the pattern
        text (cv, c.name, x0, kNameBase, kTextW, 0, S, cv.theme->max);
        text (cv, c.value, x0, 54, kTextW, 0, M, accentText (cv, tc));
        if (c.pos >= 0) cv.gauge (x0, 64, kColW, 6, c.pos, line (cv), tc, c.centred);
    }
    else if (c.play >= 0)
    {
        std::snprintf (p, sizeof p, "P%02d", c.play + 1);
        text (cv, p, x0, 55, 56, 0, L, c.muted ? faint (cv) : c.running ? cv.theme->max : gray (cv));
        if (c.muted) PUSH_SET (p, "MUTED"); else if (c.running && c.bars > 0) std::snprintf (p, sizeof p, "%d / %d", c.barNow + 1, c.bars); else p[0] = 0;
        text (cv, p, x0 + kColW - 46, 53, 46, 2, S, gray (cv));
        cv.fill (x0, 64, kColW, 6, line (cv));
        if (c.running && c.progress >= 0) cv.fill (x0, 64, std::max (2, kColW * c.progress / 1000), 6, tc);
    }
    else if (c.play == -1)
    {
        text (cv, "-", x0, 55, 20, 0, L, faint (cv));
        text (cv, c.muted ? "MUTED" : "STOPPED", x0 + kColW - 66, 53, 66, 2, S, gray (cv));
        cv.fill (x0, 64, kColW, 6, line (cv));
    }
    if (c.next >= 0)
    {
        const bool stop = c.next == View::kNextStop;
        if (stop) PUSH_SET (p, "NEXT STOP"); else std::snprintf (p, sizeof p, "NEXT P%02d", c.next + 1);
        const uint16_t f = v.blinkOff ? line (cv) : tint (cv, stop ? cv.theme->rec : tc, 14);
        cv.fill (x0, 79, kColW, 20, f);
        text (cv, p, x0, 94, kColW, 1, S, cv.theme->max);
    }
    if (c.meter >= 0) cv.fill (x0, 105, kColW * std::min (1000, c.meter) / 1000, 3, c.muted ? faint (cv) : tc);
    for (int s = 0; s < 16; ++s)
        cv.fill (x0 + s * 58 / 10, 114, 4, 18, s == c.head ? cv.theme->max : c.steps >> s & 1 ? tc : line (cv));
    if (c.pos >= 0 && ! c.touched) cv.gauge (x0, 134, kColW, 2, c.pos, line (cv), gray (cv), c.centred);        // the encoder (MIX tab)
}
// HOME: a track as a tile: number, name, the sound it makes now
inline void tile (Canvas& cv, const View::Button& b, int x, int y)
{
    if (! b.label[0]) return;
    const uint16_t tc = cv.ink (b.colour);
    const bool mute = b.chip[0] == 'M';
    cv.fill (x + 4, y, 112, 74, b.lit ? tint (cv, tc, 9) : well (cv));
    cv.fill (x + 4, y, 3, 74, mute ? line (cv) : tc);
    text (cv, b.label, x + 16, y + 20, 30, 0, S, b.lit ? cv.theme->max : gray (cv));
    if (b.chip[0]) text (cv, mute ? "MUTED" : "SOLO", x + 58, y + 20, 50, 2, S, mute ? gray (cv) : cv.theme->max);
    text (cv, b.name, x + 16, y + 43, 96, 0, M, mute ? faint (cv) : cv.theme->max);
    cv.fill (x + 16, y + 57, kColW, 6, line (cv));
    if (b.level > 0 && ! mute) cv.fill (x + 16, y + 57, kColW * std::min (1000, (int) b.level) / 1000, 6, tc);
}
// steps as columns: how hard each one is, the held one, the one playing (STEP DETAIL: 16 of the bar, numbered; DRUMS: 32)
inline void steps (Canvas& cv, const View& v, uint16_t accent)
{
    const auto& p = v.steps;
    const uint16_t tc = p.colour ? cv.ink (p.colour) : accent;
    if (! p.drum)
        for (int i = 0; i < p.n; ++i)
        {
            const int x = 10 + 59 * i, on = p.vel[i], h = 74 * on / 127;
            const bool me = i == p.held, play = i == p.play;
            cv.fill (x, 62, 52, 75, me ? tint (cv, tc, 8) : play ? line (cv) : well (cv));
            if (on) cv.fill (x, 137 - h, 52, h, me ? tc : tint (cv, tc, play ? 22 : 12));
            if (me) { cv.fill (x, 60, 52, 2, cv.theme->max); for (int k = 1; k < p.repeats && k < 8; ++k) cv.fill (x + 52 * k / p.repeats, 137 - h, 2, h, cv.theme->ground); }
            char t[8]; std::snprintf (t, sizeof t, "%d", p.first + i + 1);
            text (cv, t, x, 78, 52, 1, S, me ? (h > 58 ? onFill (cv, tc) : cv.theme->max) : play ? cv.theme->max : gray (cv));
            if (p.locks >> i & 1) cv.fill (x + 24, 84, 5, 5, cv.theme->active);      // the step has its own values
        }
    else
        for (int i = 0; i < p.n; ++i)
        {
            const int x = 208 + 748 * i / p.n, w = 748 / p.n - 3, on = p.vel[i], h = 104 * on / 127;
            const bool play = i == p.play;
            cv.fill (x, 28, w, 106, play && ! on ? line (cv) : (i & 7) < 4 ? well (cv) : cv.day() ? tint (cv, cv.theme->guide, 18) : bgr565 (24, 24, 24));
            if (on) cv.fill (x, 134 - h, w, h, play ? cv.theme->max : tint (cv, tc, 11 + 21 * on / 127));
            if (p.locks >> i & 1) cv.fill (x + w / 2 - 2, 30, 5, 5, cv.theme->active);
            if (i % 4 == 0) cv.fill (x, 136, w, 2, gray (cv));
        }
}
// NOTES: the piano roll of the bars shown
inline void roll (Canvas& cv, const View& v, uint16_t accent)
{
    const auto& p = v.roll;
    const int x0 = 208, w = 748, y0 = 26, h = 110, rows = std::max (1, p.hi - p.lo + 1);
    const auto ry = [&] (int n) { return y0 + h * (p.hi - n) / rows; };
    for (int n = p.lo; n <= p.hi; ++n)
    {
        const int y = ry (n), rh = std::max (1, ry (n - 1) - y - (rows > 40 ? 0 : 1)), k = ((n - p.root) % 12 + 12) % 12;
        cv.fill (x0, y, w, rh, p.held[n >> 5 & 3] >> (n & 31) & 1 ? tint (cv, accent, 4 + 14 * p.press / 127) : p.mask >> k & 1 ? k == 0 ? line (cv) : cv.day() ? tint (cv, cv.theme->guide, 15) : bgr565 (24, 24, 24) : cv.day() ? tint (cv, cv.theme->guide, 6) : bgr565 (8, 8, 8));
    }
    const int n = std::max (1, (int) p.steps);
    for (int b = 0; b <= n; b += 4) cv.fill (x0 + w * b / n - (b == n), y0, 1, h, b % 16 == 0 ? gray (cv) : line (cv));
    for (int i = 0; i < p.count; ++i)
    {
        const auto& q = p.note[i];
        const int x = x0 + w * q.step / n + 1, e = std::min (x0 + w, x0 + w * (q.step * 4 + q.len) / (n * 4)) - 1, y = ry (q.note), rh = std::max (2, ry (q.note - 1) - y - 1);
        const bool on = p.play >= q.step && p.play * 4 < q.step * 4 + q.len;
        cv.fill (x, y, std::max (3, e - x), rh, on ? cv.theme->max : tint (cv, accent, 14 + 18 * q.vel / 127));
    }
    if (p.play >= 0) cv.fill (x0 + w * p.play / n, y0, 2, h, cv.theme->max);
}
// the left block of a page with no knobs: what you are on (large), then short lines
inline void head (Canvas& cv, const View& v, uint16_t accent)
{
    const auto& h = v.head;
    if (! h.big[0]) return;
    text (cv, h.big, kInset, 50, h.wide ? 226 : 184, 0, L, cv.theme->max, M);
    text (cv, h.line[0], kInset, 70, h.wide ? 226 : 184, 0, S, h.hot ? accentText (cv, accent) : gray (cv));
    text (cv, h.line[1], kInset, 87, 184, 0, S, gray (cv));
    text (cv, h.line[2], kInset, h.waves ? 132 : 104, 184, 0, S, gray (cv));
    if (h.waves)
        for (int i = 0; i < View::Head::kWave; ++i)
        {
            const int a = std::max (1, h.wave[i] * 15 / 127);
            cv.fill (kInset + i * 4, 104 - a, 3, 2 * a, h.press > 0 ? blend565 (accent, cv.theme->max, 8 + 24 * std::min (1000, (int) h.press) / 1000) : tint (cv, accent, 22));
        }
}
// the list: 5 rows, the cursor row in the accent; rows glide (View::ListPic)
inline void listPic (Canvas& cv, const View& v, uint16_t accent)
{
    const auto& Q = v.list;
    constexpr int x = 254, w = 572, y = 24, h = 114, rh = 24, mid = 69;
    cv.fill (x, mid, w, rh, accent);
    const int off = std::max (-3 * rh, std::min (3 * rh, (Q.scroll - Q.cursor * 100) * rh / 100));   // < 0: rows still above their place
    cv.clip (x, y, w, h);
    for (int k = 0; k < 7; ++k)
    {
        const int r = Q.cursor - 3 + k;
        if (r < 0 || r >= Q.n) continue;
        const int ry = mid + (k - 3) * rh - off;
        if (ry + rh <= y || ry >= y + h) continue;
        const int d = std::abs (k - 3);
        text (cv, Q.row[k], x + 16, ry + 20, w - 40, 0, M, d == 0 ? onFill (cv, accent) : ! Q.pick[k] ? faint (cv) : blend565 (cv.theme->ground, cv.theme->max, d == 1 ? 24 : 13), M);
    }
    cv.noClip();
    if (Q.n > 5)
    {
        const int bh = std::max (10, h * 5 / Q.n), by = y + (h - bh) * std::max (0, std::min (Q.n * 100 - 100, Q.scroll)) / std::max (1, Q.n * 100 - 100);
        cv.fill (x + w + 8, y, 3, h, line (cv)); cv.fill (x + w + 8, by, 3, bh, gray (cv));
    }
}
// ARRANGER: the 8 sections of the lower buttons as one line, each as long as it plays
inline void song (Canvas& cv, const View& v, uint16_t accent)
{
    const auto& p = v.song;
    int total = 0; for (int i = 0; i < p.n; ++i) total += std::max (1, (int) p.repeat[i]);
    if (p.n == 0) { text (cv, "NO SECTIONS YET", 0, 104, kDispW, 1, M, faint (cv)); return; }
    const int room = 932 - p.n * 46; int x = kInset;                             // every one wide enough for its name
    for (int i = 0; i < p.n; ++i)
    {
        const int w = 46 + room * std::max (1, (int) p.repeat[i]) / std::max (1, total), c = i == p.cur, play = i == p.play;
        const uint16_t f = c ? accent : play ? tint (cv, accent, 10) : well (cv), t1 = c ? onFill (cv, accent) : cv.theme->max, t2 = c ? t1 : gray (cv);
        cv.fill (x, 64, w - 4, 70, f);
        if (play) { cv.fill (x, 64, w - 4, 3, cv.theme->max); }
        char t[24]; std::snprintf (t, sizeof t, w > 110 ? "SCENE %d" : "S%d", p.scene[i] + 1); text (cv, t, x + 8, 90, w - 16, 0, M, t1);
        std::snprintf (t, sizeof t, "%c%d", 'A' + p.pattern[i] / 16, p.pattern[i] % 16 + 1); text (cv, t, x + 8, 108, w - 16, 0, S, t2);
        std::snprintf (t, sizeof t, "x%d", p.repeat[i]); text (cv, t, x + 8, 126, w - 16, 0, S, t2);
        x += w;
    }
}
// a turned control with no column (TEMPO, SWING, MASTER ...): the whole body for as long as it is turned
inline void turned (Canvas& cv, const View& v, uint16_t accent)
{
    cv.fill (0, 22, kDispW, 118, cv.theme->ground);
    text (cv, v.popName, kInset, 40, 400, 0, S, gray (cv));
    // the number large, what follows it (BPM, %, BARS) medium beside it
    char num[24]; int n = 0;
    while (v.popValue[n] && std::strchr ("0123456789.-+/:%", v.popValue[n]) != nullptr && n < (int) sizeof num - 1) { num[n] = v.popValue[n]; ++n; }
    num[n] = 0;
    const char* unit = v.popValue + n; while (*unit == ' ') ++unit;
    int x = kInset;
    if (n > 0) x += text (cv, num, x, 118, 380, 0, XL, cv.theme->max, L) + 14;
    text (cv, unit, x, 118, n > 0 ? 100 : 420, 0, n > 0 ? M : L, n > 0 ? gray (cv) : cv.theme->max);
    if (v.popBeat >= 0) for (int i = 0; i < 4; ++i) cv.fill (430 + i * 130, 46, 116, 72, i == v.popBeat ? accent : line (cv));
    else if (v.popPos >= 0) { cv.fill (430, 70, 516, 34, well (cv)); cv.fill (430, 70, 516 * std::min (1000, v.popPos) / 1000, 34, tint (cv, accent, 24)); cv.fill (430 + 514 * std::min (1000, v.popPos) / 1000, 70, 2, 34, cv.theme->max); }
}
} // namespace look

inline void drawGraphic (Canvas& cv, const View& v);      // [push2anim] PushGraphic.h
inline void drawAt (Canvas& cv, const View& v, uint16_t accent);
inline void drawPic (Canvas& cv, const View& v);          // [push2xy] PushPics.h

namespace look
{
inline bool wide (const View& v) { return v.graphic.kind == View::Graphic::None && v.fx.kind == FxPic::None && v.pic.kind == PicData::None && ! v.steps.on && ! v.song.on; }   // the columns' own bars
inline bool overlay (const View& v) { return v.hint[0] || v.chip[0] || v.popName[0] || v.message[0] || v.list.on || v.at.on; }
inline void column (Canvas& cv, const View& v, int i, uint16_t ac)
{
    const int x = 120 * i;
    const auto& c = v.col[i];
    if (v.home) { tile (cv, v.upper[i], x, 2); tile (cv, v.lower[i], x, 84); return; }
    switch (v.style)
    {
        case View::Style::Knobs: case View::Style::Bars:
            if (v.head.big[0] || v.at.on) break;
            if (wide (v)) knobWide (cv, c, x, ac, v.note[0] != 0); else if (v.pic.kind == PicData::None || i >= v.pic.firstCol) knobSmall (cv, c, x, ac);
            break;
        case View::Style::Mixer: mixer (cv, v, c, i, ac); break;
        case View::Style::Session: session (cv, v, c, x, ac); break;
    }
    upper (cv, v.upper[i], x, ac);
    lower (cv, v.lower[i], x, ac);
}
template <typename T> inline bool same (const T& a, const T& b) { return std::memcmp (&a, &b, sizeof (T)) == 0; }
}

// v = the page now; was = the page these pixels show (nullptr = not known): then only what changed is drawn again. The columns do not
// reach into each other, and the pictures have the band y 22..137 to themselves, so the result is the same as drawing it all
// (push_test testIncremental compares them)
inline void drawView (Canvas& cv, const View& v, const View* was = nullptr)
{
    using namespace look;
    const Theme& T = *cv.theme;
    const uint16_t ac = v.accent ? cv.ink (v.accent) : T.orange;
    const bool picture = v.graphic.kind != View::Graphic::None || v.fx.kind != FxPic::None || v.pic.kind != PicData::None || v.steps.on || v.roll.on || v.song.on || v.head.big[0];
    if (was != nullptr && ! overlay (v) && ! overlay (*was) && v.style == was->style && v.accent == was->accent && v.home == was->home
        && ! v.song.on && ! was->song.on && same (v.head, was->head)
        && v.graphic.kind == was->graphic.kind && v.fx.kind == was->fx.kind && v.pic.kind == was->pic.kind && v.steps.on == was->steps.on && v.roll.on == was->roll.on
        && same (v.note, was->note) && v.blinkOff == was->blinkOff)
    {
        const bool band = picture && ! (same (v.graphic, was->graphic) && same (v.fx, was->fx) && same (v.pic, was->pic) && same (v.steps, was->steps) && same (v.roll, was->roll) && v.pulse == was->pulse && v.level == was->level);
        const int colEnd = v.roll.on || v.steps.drum ? 22 : kPicY;              // the columns are above the picture
        bool redraw = band;
        for (int i = 0; i < 8; ++i)
        {
            const bool lo = same (v.lower[i], was->lower[i]);
            if (same (v.col[i], was->col[i]) && same (v.upper[i], was->upper[i]) && lo) continue;
            if (v.pic.kind != PicData::None) { redraw = true; continue; }        // (its texts sit among the columns)
            if (v.graphic.kind != View::Graphic::None && v.col[i].pos != was->col[i].pos)
                for (int8_t s : v.graphic.src) redraw |= s == i;                 // (drawn from these columns' gauges)
            const int x = 120 * i;
            if (picture)
            {
                cv.clip (x, 0, 120, colEnd); cv.fill (x, 0, 120, colEnd, T.ground); column (cv, v, i, ac);
                cv.clip (x, kPicEnd + 1, 120, kDispH - kPicEnd - 1); cv.fill (x, kPicEnd + 1, 120, kDispH, T.ground); column (cv, v, i, ac);
            }
            else { cv.clip (x, 0, 120, kDispH); cv.fill (x, 0, 120, kDispH, T.ground); column (cv, v, i, ac); }
            cv.noClip();
        }
        if (v.pic.kind != PicData::None && redraw)
        {
            cv.clear (T.ground);
            for (int i = 0; i < 8; ++i) column (cv, v, i, ac);
            drawPic (cv, v);
            return;
        }
        if (redraw)
        {
            if (! v.steps.drum && ! v.roll.on) cv.fill (0, kPicY, kDispW, kPicEnd + 1 - kPicY, T.ground);
            if (v.steps.on && v.steps.drum) { cv.fill (204, 22, kDispW, kPicEnd + 1 - 22, T.ground); steps (cv, v, ac); }                 // (the block at the left stays)
            else if (v.steps.on) steps (cv, v, ac);
            else if (v.roll.on) { cv.fill (204, 22, kDispW, kPicEnd + 1 - 22, T.ground); roll (cv, v, ac); }
            else drawGraphic (cv, v);
        }
        if (v.note[0] && ! picture) { char a[128]; prettify (v.note, a, sizeof a); cv.fill (0, 119, kDispW, 20, T.ground); text (cv, a, kInset, 135, 932, 0, S, gray (cv)); }
        return;
    }
    cv.clear (T.ground);
    for (int i = 0; i < 8; ++i) column (cv, v, i, ac);
    if (! v.home)
    {
        if (v.steps.on) steps (cv, v, ac);
        if (v.roll.on) roll (cv, v, ac);
        if (v.song.on) song (cv, v, ac);
        head (cv, v, ac);
        if (v.graphic.kind != View::Graphic::None || v.fx.kind != FxPic::None) drawGraphic (cv, v);
        if (v.pic.kind != PicData::None) drawPic (cv, v);
        if (v.at.on) drawAt (cv, v, ac);
        if (v.note[0] && ! picture) { char a[128]; prettify (v.note, a, sizeof a); text (cv, a, kInset, 135, 932, 0, S, gray (cv)); }
    }
    if (v.list.on) listPic (cv, v, ac);
    if (v.popName[0]) turned (cv, v, ac);
    if (v.message[0] && ! v.list.on)
    {   // a question / a notice: a band across the page
        cv.fill (0, 64, kDispW, 40, ac);
        text (cv, v.message, 20, 93, kDispW - 40, 1, L, onFill (cv, ac), M);
    }
    if (v.chip[0])
    {   // what a mode button just chose, for a moment
        char b[64]; prettify (v.chip, b, sizeof b);
        const int w = std::min (600, width (b, M) + 28);
        cv.fill (0, 24, w + 4, 34, T.ground); cv.fill (0, 24, w, 30, ac);
        text (cv, b, kInset, 47, w - 24, 0, M, onFill (cv, ac));
    }
    if (v.hint[0])
    {   // Shift held: where you are, and what Shift with the buttons near it does
        char a[256];
        cv.fill (0, 100, kDispW, 39, T.ground); cv.fill (0, 100, kDispW, 1, ac);
        prettify (v.mode, a, sizeof a);
        const int mw = text (cv, a, kInset, 117, 460, 0, S, T.max);
        prettify (v.context, a, sizeof a);
        text (cv, a, kInset + mw + 16, 117, kDispW - kInset - mw - 30, 0, S, gray (cv));
        prettify (v.hint, a, sizeof a);
        text (cv, a, kInset, 134, 932, 0, S, accentText (cv, ac));
    }
}
} // namespace push
#include "PushGraphic.h"
#include "PushFxPics.h"                   // [pushlook2]
#include "PushPics.h"                     // [push2xy]
#include "PushAtPic.h"                    // [pushlook2] AFTERTOUCH
