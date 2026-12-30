// [push2anim] The DEVICE page pictures: the SP-16 page shown, drawn over the dock columns 1-6 from its own knobs (the
// columns' gauges, eased, so the picture moves as the knobs turn) and live state (the transport, the sample's
// waveform and playhead). Which picture = the dock's knob names (the same text the SP-16 dock draws, PushDockTap.h):
//   AMP          ATTACK + HOLD (+ RELEASE, DECAY / SUSTAIN)     the A-H-D-S-R shape (mod/EnvGraph.h's proportions)
//   FILTER       CUT OFF (+ RESONANCE, FILTER TYPE)             the response curve (LPF / HPF / BPF ...)
//   LFO          SHAPE + RATE / SPEED                           two cycles of the shape, a dot riding the phase
//   REVERB       PRE DELAY / REV TIME / ROOM SIZE               pre-delay, reflections, the tail (damping darkens it)
//   DELAY / ECHO TIME + FEEDBACK, no RATE (not a flanger)         the echo taps, the beat's tap lit
//   GENERATE     HITS + STEPS (+ ROTATE)                        the Euclid circle and its steps, the head going round
//   PLAYBACK     START + END (+ LOOP START)                     the waveform, START / END / LOOP, the playhead
// [pushlook2] Area: the whole width, y 58..136 (PushView.h). An effect with its own picture: PushFxPics.h. Plain C++; included by PushView.h.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "PushHost.h"
#include "PushView.h"
#include "PushFxPics.h"

namespace push
{
namespace gfx
{
constexpr int kX = 8, kY = 59, kW = 944, kH = 76, kBot = kY + kH;
inline uint32_t hash (uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
// an input 0..1 (the column's gauge as shown); def when the page has no such knob
inline float in (const View& v, int k, float def = 0.5f)
{
    const int s = v.graphic.src[k];
    if (s >= 0 && k < 3 && v.graphic.val[k] >= 0) return v.graphic.val[k] / 1000.0f;
    if (s < 0 || s > 7 || v.col[s].pos < 0) return def;
    return std::fmin (1.0f, std::fmax (0.0f, v.col[s].pos / 1000.0f));
}
inline bool has (const char* s, const char* sub) { return std::strstr (s, sub) != nullptr; }
// a curve: y[x] (0 = the baseline, 1 = the top) drawn as a 2 px line with a soft fill under it
template <typename F> inline void curve (Canvas& cv, F&& f, uint16_t c, float zero = 0.0f)
{
    const uint16_t fillC = blend565 (cv.theme->ground, c, 6);
    const float yz = kBot - zero * kH;
    float px = kX, py = kBot - f (0) * kH;
    for (int x = 0; x <= kW; x += 3)
    {
        const float y = kBot - std::fmax (0.0f, std::fmin (1.0f, f (x))) * kH;
        const int top = (int) std::fmin (y, yz), bot = (int) std::fmax (y, yz);
        cv.fill (kX + x, top, std::min (3, kW + 1 - x), bot - top, fillC);
        if (x > 0) cv.line2 (px, py, (float) (kX + x), y, c);
        px = (float) (kX + x); py = y;
    }
}

inline void env (Canvas& cv, const View& v, uint16_t c)
{   // src: ATTACK HOLD DECAY SUSTAIN RELEASE (mod/EnvGraph.h: ATTACK 20 %, HOLD 35 %, DECAY 45 %, RELEASE 25 % of the width)
    const float A = in (v, 0, 0.1f), H = in (v, 1, 0.3f), R = in (v, 4, 0.3f);
    const bool hasD = v.graphic.src[2] >= 0;
    const float D = in (v, 2, 0.0f), S = in (v, 3, 1.0f), W = (float) kW;
    const float xa = W * 0.20f * A;
    const bool inf = H >= 0.999f;
    float xh = inf ? W - W * 0.25f * R - 8.0f : xa + W * 0.35f * H;
    const float xr = inf || R >= 0.999f ? W : std::fmax (xh + W * 0.25f * R, xh + 1.0f);
    if (xh > xr) xh = xr;
    const float sl = S * S, wd = std::fmax (1.0f, W * 0.45f * D);
    const auto dec = [&] (float x) { return ! hasD || D <= 0.0f || x <= xa ? 1.0f : sl + (1.0f - sl) * std::pow (0.001f, (x - xa) / wd); };
    const auto lvl = [&] (float x)
    {
        if (x <= xa) return xa < 1.0f ? 1.0f : x / xa;
        if (x <= xh) return dec (x);
        if (x <= xr) return dec (x) * (1.0f - (x - xh) / std::fmax (1.0f, xr - xh));
        return 0.0f;
    };
    curve (cv, [&] (int x) { return lvl ((float) x) * 0.95f; }, c);
    const uint16_t node = cv.theme->max;
    cv.disc (kX + xa, kBot - 0.95f * kH, 4.0f, node);
    cv.disc (kX + xh, kBot - lvl (xh) * 0.95f * kH, 4.0f, node);
    if (xr < W) cv.disc (kX + xr, kBot - 3.0f, 4.0f, node);
}
inline void filter (Canvas& cv, const View& v, uint16_t c)
{   // src: CUT OFF RESONANCE; shape = FILTER TYPE's text. x = log frequency, y = -30 .. +18 dB
    const float fc = in (v, 0, 0.6f), Q = 0.6f + 6.0f * in (v, 1, 0.1f);
    const char* t = v.graphic.shape;
    const int kind = has (t, "HP") ? 1 : has (t, "BP") ? 2 : has (t, "NOTCH") || has (t, "NT") ? 3 : has (t, "PEAK") ? 4 : 0;
    const float zero = 30.0f / 48.0f;
    cv.fill (kX, (int) (kBot - zero * kH), kW, 1, cv.theme->guide);       // 0 dB
    curve (cv, [&] (int x)
    {
        const float r = std::exp (6.9077553f * ((float) x / kW - fc)), r2 = r * r;
        const float den = std::sqrt ((1.0f - r2) * (1.0f - r2) + (r / Q) * (r / Q));
        float m = 1.0f / den;
        if (kind == 1) m = r2 / den;
        else if (kind == 2) m = (r / Q) / den;
        else if (kind == 3) m = std::fabs (1.0f - r2) / den;
        else if (kind == 4) m = 1.0f + (Q - 0.6f) * 0.5f * (r / Q) / den;
        const float db = 8.6858896f * std::log (std::fmax (1e-4f, m));
        return (std::fmax (-30.0f, std::fmin (18.0f, db)) + 30.0f) / 48.0f;
    }, c);
}
// an LFO shape at phase p (0..1) -> -1..1
inline float lfoShape (const char* t, float p)
{
    p -= std::floor (p);
    if (has (t, "TRI")) return p < 0.5f ? 4.0f * p - 1.0f : 3.0f - 4.0f * p;
    if (has (t, "SAW") && has (t, "DOWN")) return 1.0f - 2.0f * p;
    if (has (t, "SAW") || has (t, "RAMP")) return 2.0f * p - 1.0f;
    if (has (t, "PULSE25")) return p < 0.25f ? 1.0f : -1.0f;
    if (has (t, "PULSE12")) return p < 0.125f ? 1.0f : -1.0f;
    if (has (t, "SQ") || has (t, "PULSE")) return p < 0.5f ? 1.0f : -1.0f;
    if (has (t, "RAND") || has (t, "S&H") || has (t, "S/H")) return (float) (hash ((uint32_t) (p * 8.0f) + 7u) % 2001u) / 1000.0f - 1.0f;
    return std::sin (p * 6.2831853f);
}
inline void lfo (Canvas& cv, const View& v, uint16_t c)
{   // src: RATE DEPTH PHASE; two cycles across; the dot = the phase (0..2000 over the two)
    const float a = v.graphic.src[1] >= 0 ? 0.25f + 0.75f * in (v, 1) : 1.0f;
    const float off = v.graphic.src[2] >= 0 ? in (v, 2, 0.0f) : 0.0f;
    const char* t = v.graphic.shape;
    cv.fill (kX, kY + kH / 2, kW, 1, cv.theme->guide);
    const auto y01 = [&] (float x) { return 0.5f + 0.47f * a * lfoShape (t, 2.0f * x / kW + off); };
    curve (cv, [&] (int x) { return y01 ((float) x); }, c, 0.5f);
    if (v.graphic.phase >= 0)
    {
        const float x = kW * (v.graphic.phase % 2000) / 2000.0f;
        cv.fill (kX + (int) x, kY, 1, kH, blend565 (cv.theme->ground, cv.theme->max, 8));
        cv.disc (kX + x, kBot - y01 (x) * kH, 5.0f, cv.theme->max);
    }
}
inline void reverb (Canvas& cv, const View& v, uint16_t c)
{   // src: PRE DELAY, SIZE / TIME, DAMPING, MIX
    const float pre = kW * 0.12f * in (v, 0, 0.1f), len = kW * (0.12f + 0.85f * in (v, 1, 0.5f));
    const float damp = in (v, 2, 0.3f), mix = v.graphic.src[3] >= 0 ? 0.45f + 0.55f * in (v, 3) : 1.0f;
    const uint16_t dim = cv.theme->dim;
    cv.fill (kX, kBot, kW, 1, cv.theme->guide);
    cv.fill (kX, kY + 4, 3, kH - 4, cv.theme->max);                   // the dry hit
    for (int k = 0; k < 6; ++k)
    {   // early reflections: sparse, tall, they flash on the beat
        const float x = pre + 6.0f + (float) (hash ((uint32_t) k) % 1000u) * 0.03f + 7.0f * k;
        const float h = mix * kH * (0.85f - 0.09f * k);
        cv.fill (kX + (int) x, (int) (kBot - h), 2, (int) h, blend565 (c, cv.theme->max, v.pulse / 2));
    }
    for (int x = (int) pre + 52; x < kW; x += 3)
    {   // the tail: dense, decaying; damping takes its brightness away as it goes
        const float u = (x - pre - 52.0f) / len;
        if (u > 1.6f) break;
        const float e = std::exp (-3.2f * u) * (0.55f + 0.45f * (float) (hash ((uint32_t) x * 31u) % 1000u) / 1000.0f);
        const float h = mix * kH * 0.8f * e;
        if (h < 1.0f) continue;
        cv.fill (kX + x, (int) (kBot - h), 2, (int) h, blend565 (c, dim, (int) std::fmin (32.0f, 32.0f * damp * u)));
    }
}
inline void delay (Canvas& cv, const View& v, uint16_t c)
{   // src: TIME FEEDBACK MIX: the echo taps, each one FEEDBACK of the last
    const float sp = 34.0f + 160.0f * in (v, 0, 0.4f), fb = 0.15f + 0.8f * in (v, 1, 0.5f);
    const float mix = v.graphic.src[2] >= 0 ? 0.45f + 0.55f * in (v, 2) : 1.0f;
    cv.fill (kX, kBot, kW, 1, cv.theme->guide);
    float h = kH - 4.0f;
    cv.fill (kX, kY + 4, 4, kH - 4, cv.theme->max);                   // the dry hit
    int i = 0;
    for (float x = sp; x < kW - 4 && h >= 1.0f; x += sp, ++i)
    {
        h *= i == 0 ? mix : fb;
        const bool lit = i == v.graphic.beatTap;
        const uint16_t tc = lit ? blend565 (c, cv.theme->max, 8 + v.pulse / 2) : c;
        cv.fill (kX + (int) x, (int) (kBot - h), 4, (int) h, tc);
        cv.disc (kX + x + 1.5f, kBot - h - 1.0f, 2.5f, tc);
    }
}
inline bool euclidHit (int i, int hits, int steps, int rot)
{
    if (steps <= 0 || hits <= 0) return false;
    const int k = ((i - rot) % steps + steps) % steps;
    return (k * hits) % steps < hits;
}
inline void euclid (Canvas& cv, const View& v, uint16_t c)
{   // the circle (left) and the steps in a row; the head = the playing step
    const auto& g = v.graphic;
    const int n = std::max (1, std::min (64, g.steps)), head = g.phase >= 0 ? g.phase * n / 1000 : -1;
    const float cx = kX + 44.0f, cy = kY + 38.0f, r = 30.0f;
    const uint16_t base = cv.theme->gaugeBase;
    for (int i = 0; i < n; ++i)
    {
        const float a = 6.2831853f * i / n - 1.5707963f;
        const bool hit = euclidHit (i, g.hits, n, g.rotate);
        cv.disc (cx + r * std::cos (a), cy + r * std::sin (a), i == head ? 5.5f : hit ? 4.0f : 2.0f, i == head ? cv.theme->max : hit ? c : base);
    }
    if (head >= 0)
    {
        const float a = 6.2831853f * head / n - 1.5707963f;
        cv.line (cx, cy, cx + (r - 4.0f) * std::cos (a), cy + (r - 4.0f) * std::sin (a), cv.theme->max);
    }
    const int x0 = kX + 104, w = (kW - 104) / n;
    for (int i = 0; i < n; ++i)
    {
        const bool hit = euclidHit (i, g.hits, n, g.rotate);
        const uint16_t sc = i == head ? (hit ? blend565 (c, cv.theme->max, 12 + v.pulse / 2) : cv.theme->label) : hit ? c : base;
        cv.fill (x0 + i * w, kY + 4, w - 3, kH - 8, sc);
    }
}
inline void wave (Canvas& cv, const View& v, uint16_t c)
{
    const auto& g = v.graphic;
    if (g.n <= 0) return;
    const float cy = kY + kH / 2.0f, half = kH / 2.0f - 1.0f, cw = (float) kW / g.n;
    const int s = g.marks[0] >= 0 ? g.marks[0] : 0, e = g.marks[1] >= 0 ? g.marks[1] : 1000;
    for (int i = 0; i < g.n; ++i)
    {
        const int u = (int) ((i + 0.5f) * 1000.0f / g.n);
        const uint16_t wc = u >= s && u <= e ? c : look::line (cv);
        const int y0 = (int) (cy - half * g.hi[i] / 127.0f), y1 = (int) (cy - half * g.lo[i] / 127.0f);
        cv.fill (kX + (int) (i * cw), y0, std::max (1, (int) cw - 1), std::max (1, y1 - y0 + 1), wc);
    }
    const auto xAt = [] (int m) { return kX + (int) ((float) (kW - 2) * std::min (1000, m) / 1000.0f); };
    const auto flag = [&] (int m, const char* t, bool left, uint16_t mc)
    {   // START and END (their letter inside the sound), LOOP
        if (m < 0) return;
        const int x = xAt (m);
        cv.fill (x, kY, 2, kH, mc);
        cv.fill (left ? x - 13 : x, kY, 15, 15, mc);
        look::text (cv, t, left ? x - 13 : x, kY + 12, 15, 1, look::S, cv.day() ? kDark.max : cv.theme->ink);
    };
    if (g.marks[2] >= 0)
    {
        const int x = xAt (g.marks[2]);
        cv.fill (x, kY, 2, kH, look::gray (cv)); cv.fill (x, kBot - 15, 15, 15, look::gray (cv));
        look::text (cv, "L", x, kBot - 3, 15, 1, look::S, cv.day() ? kDark.max : cv.theme->ink);
    }
    flag (g.marks[0], "S", false, cv.theme->max);
    flag (g.marks[1], "E", true, cv.theme->max);
    if (g.play >= 0) cv.fill (xAt (g.play), kY, 2, kH, cv.theme->max);
}
} // namespace gfx

inline void drawGraphic (Canvas& cv, const View& v)
{
    const auto& g = v.graphic;
    const uint16_t c = g.colour ? cv.ink (g.colour) : cv.theme->orange;
    cv.clip (0, look::kPicY, kDispW, look::kPicEnd + 1 - look::kPicY);
    if (v.fx.kind != FxPic::None) { drawFx (cv, v, v.accent ? cv.ink (v.accent) : c); cv.noClip(); return; }   // [pushlook2]
    switch (g.kind)
    {
        case View::Graphic::Env: gfx::env (cv, v, c); break;
        case View::Graphic::Filter: gfx::filter (cv, v, c); break;
        case View::Graphic::Lfo: gfx::lfo (cv, v, c); break;
        case View::Graphic::Reverb: gfx::reverb (cv, v, c); break;
        case View::Graphic::Delay: gfx::delay (cv, v, c); break;
        case View::Graphic::Euclid: gfx::euclid (cv, v, c); break;
        case View::Graphic::Wave: gfx::wave (cv, v, c); break;
        default: break;
    }
    cv.noClip();
}

// ---- which picture the shown page gets (DEVICE, from its dock) --------------------------------------------------------
inline int dockIndex (const Dock& d, const char* n) { for (int i = 0; i < 6; ++i) if (! std::strcmp (d.name[i], n)) return i; return -1; }
// "1/4" "1/8T" "1/16." "2/1" "4 BAR" "1BAR" -> the cycle in beats (quarter notes); 0 = not a tempo division
inline double divisionBeats (const char* s)
{
    int a = 0, b = 0;
    char t = 0;
    if (std::sscanf (s, "%d/%d%c", &a, &b, &t) >= 2 && a > 0 && b > 0)
        return 4.0 * a / b * (t == 'T' ? 2.0 / 3.0 : t == '.' || t == 'D' ? 1.5 : 1.0);
    if (std::sscanf (s, "%d", &a) == 1 && a > 0 && std::strstr (s, "BAR") != nullptr) return 4.0 * a;
    return 0.0;
}
// fills v.graphic for the dock shown (none when the dock is no picture's); t = the selected track
inline void pageGraphic (View& v, const Dock& d, const Host& h, int t)
{
    auto& g = v.graphic;
    zeroInit (g);                                                 // [push2fix] not {}: padding stays zero
    const auto ix = [&] (const char* n) { return dockIndex (d, n); };
    const double beats = h.beats();
    const bool playing = h.playing();
    g.colour = trackScreenInk (h.trackColour (t));
    for (auto& x : g.val) x = -1;
    if (ix ("ATTACK") >= 0 && ix ("HOLD") >= 0)                     // AMP (a compressor / ducker has no HOLD)
    {
        g.kind = View::Graphic::Env;
        const int s[5] = { ix ("ATTACK"), ix ("HOLD"), ix ("DECAY"), ix ("SUSTAIN"), ix ("RELEASE") };
        for (int k = 0; k < 5; ++k) g.src[k] = (int8_t) s[k];
    }
    else if (ix ("CUT OFF") >= 0 || ix ("CUTOFF") >= 0)
    {
        g.kind = View::Graphic::Filter;
        g.src[0] = (int8_t) (ix ("CUT OFF") >= 0 ? ix ("CUT OFF") : ix ("CUTOFF"));
        g.src[1] = (int8_t) ix ("RESONANCE");
        if (const int k = ix ("FILTER TYPE"); k >= 0) PUSH_SET (g.shape, d.value[k]);
        else if (const int k2 = ix ("TYPE"); k2 >= 0) PUSH_SET (g.shape, d.value[k2]);
    }
    else if ((ix ("SHAPE") >= 0 || (ix ("PHASE OFFSET") >= 0 && h.lfoShape (t)[0] != 0)) && (ix ("RATE") >= 0 || ix ("SPEED") >= 0) && ix ("FEEDBACK") < 0)
    {
        g.kind = View::Graphic::Lfo;
        const int r = ix ("RATE") >= 0 ? ix ("RATE") : ix ("SPEED");
        g.src[0] = (int8_t) r; g.src[1] = (int8_t) ix ("DEPTH");
        g.src[2] = (int8_t) (ix ("PHASE") >= 0 ? ix ("PHASE") : ix ("PHASE OFFSET"));
        PUSH_SET (g.shape, ix ("SHAPE") >= 0 ? d.value[ix ("SHAPE")] : h.lfoShape (t));     // [pushlook2] the track LFO: its shape is a button on the SP-16
        const auto num = [&] (int k, float hi) { return k >= 0 ? (int16_t) std::lround (1000.0f * std::fmin (1.0f, std::fmax (0.0f, (float) std::atof (d.value[k]) / hi))) : (int16_t) -1; };
        for (int k = 0; k < 3; ++k) if (g.src[k] >= 0 && d.pos[g.src[k]] < 0) g.val[k] = num (g.src[k], k == 2 ? 360.0f : 127.0f);   // (a knob with no gauge)
        // [stockrates] the track LFO (SPEED) shows 16th steps, or a plain number when FREE: only the engine's phase below
        const double cyc = ix ("RATE") >= 0 ? divisionBeats (d.value[r]) : 0.0;
        const float live = h.lfoPhase (t);
        if (live >= 0.0f) g.phase = (int) (live * 1000.0f);                 // the engine's own phase (0..1, the first cycle)
        else if (playing && cyc > 0.0)
        {   // a synced LFO: its phase follows the transport (two cycles drawn)
            const double p = std::fmod (beats / cyc, 2.0);
            g.phase = (int) (p * 1000.0);
        }
    }
    else if (ix ("HITS") >= 0 && ix ("STEPS") >= 0)
    {
        g.kind = View::Graphic::Euclid;
        g.hits = std::atoi (d.value[ix ("HITS")]); g.steps = std::atoi (d.value[ix ("STEPS")]);
        g.rotate = ix ("ROTATE") >= 0 ? std::atoi (d.value[ix ("ROTATE")]) : 0;
        if (g.steps <= 0) g.steps = 16;
        g.hits = std::max (0, std::min (g.hits, g.steps));
        const int ps = playing ? h.playStep (t) : -1;
        if (ps >= 0) g.phase = (ps % g.steps) * 1000 / g.steps + 1;
    }
    else if (ix ("FEEDBACK") >= 0 && ix ("TIME") >= 0 && ix ("RATE") < 0)   // DELAY / TAPE ECHO (a flanger: DELAY + RATE, no picture)
    {
        g.kind = View::Graphic::Delay;
        g.src[0] = (int8_t) ix ("TIME");
        g.src[1] = (int8_t) ix ("FEEDBACK"); g.src[2] = (int8_t) (ix ("MIX RATIO") >= 0 ? ix ("MIX RATIO") : ix ("MIX"));
        if (playing) g.beatTap = (int) std::floor (beats) % 4;
    }
    else if (ix ("PRE DELAY") >= 0 || ix ("REV TIME") >= 0 || ix ("ROOM SIZE") >= 0)
    {
        g.kind = View::Graphic::Reverb;
        g.src[0] = (int8_t) ix ("PRE DELAY");
        g.src[1] = (int8_t) (ix ("REV TIME") >= 0 ? ix ("REV TIME") : ix ("DECAY") >= 0 ? ix ("DECAY") : ix ("ROOM SIZE"));
        g.src[2] = (int8_t) ix ("DAMPING"); g.src[3] = (int8_t) (ix ("MIX RATIO") >= 0 ? ix ("MIX RATIO") : ix ("MIX"));
    }
    else if (ix ("START") >= 0 && (ix ("END") >= 0 || (ix ("LENGTH") >= 0 && ix ("LOOP START") >= 0)))   // [pushlook2] + the PLAYBACK dock itself (START, LOOP START, LENGTH)
    {
        WaveData w;
        if (! h.sampleWave (t, w) || w.n <= 0) return;
        g.kind = View::Graphic::Wave;
        g.n = std::min (w.n, View::kWaveCols);
        for (int i = 0; i < g.n; ++i) { g.lo[i] = w.lo[i]; g.hi[i] = w.hi[i]; }
        g.marks[0] = w.start; g.marks[1] = w.end; g.marks[2] = w.loop;
        g.play = h.samplePlayPos (t);
    }
}
} // namespace push
