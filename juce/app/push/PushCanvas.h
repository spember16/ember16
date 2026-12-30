// [push2] A 960 x 160 Push-native (BGR565) canvas with the few drawing calls the Push pages need: rects, frames,
// anti-aliased text, arcs, faders and meters. Plain C++, no JUCE, no FreeType at run time: it draws on its own thread
// (the display thread, Home (a)) or on the UI thread (Home (b)) without touching src/text.c's glyph cache (not
// thread-safe), and it renders on the Mac for the tests and the PNG dump.
// [push2look] Text = Ember16 Sans (EMBER16's own font, OFL), pre-rasterised by tools/push_font_gen.py into
// PushFontData.h (A8 coverage, sizes 9-30 px): the same pixels on the Mac and the unit, nothing to load at start.
// Colours = the palette tokens (PushPalette.h), DARK by default, DAY on request (Canvas::theme).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "PushFontData.h"
#include "PushFrame.h"
#include "PushPalette.h"
#include "PushProto.h"

namespace push
{
// The colours the modes put in a View, as DARK token values (PushPalette.h). The renderer maps them to the theme
// shown (DAY: Canvas::ink()).
namespace ink
{
constexpr uint16_t Black = kDark.ground, Text = kDark.bright, Label = kDark.label, Dim = kDark.dim, Rule = kDark.panel,
                   Ember = kDark.orange, EmberSoft = kDark.fx, Lock = kDark.active, Cyan = kDark.select,
                   Green = kDark.green, Track = kDark.tile, White = kDark.max, Loop = kDark.loop;
}

// a track's screen colour: the palette's track.N for the SP-16 COLOR # (Host::trackColour 0..15 = track.1..16)
inline uint16_t trackScreenInk (int colourIndex) { return kDark.track[colourIndex & 15]; }

// mix two 565 colours: k 0..32 (0 = a, 32 = b)
inline uint16_t blend565 (uint16_t a, uint16_t b, int k)
{
    uint32_t x = a, y = b;
    x = (x | x << 16) & 0x07e0f81fu;
    y = (y | y << 16) & 0x07e0f81fu;
    const uint32_t r = ((((y - x) * (uint32_t) k) >> 5) + x) & 0x07e0f81fu;
    return (uint16_t) (r | r >> 16);
}
inline int luma565 (uint16_t p) { int r, g, b; unpack565 (p, r, g, b); return (r * 3 + g * 6 + b) / 10; }

class Canvas
{
public:
    Canvas() : px ((size_t) kDispW * kDispH, 0) {}
    std::vector<uint16_t> px;
    const Theme* theme = &kDark;                  // [push2look] DARK (default) / DAY (Config::screenDay)
    bool day() const { return theme != &kDark; }
    // a View colour (a DARK token or DARK track colour) in the theme shown
    uint16_t ink (uint16_t c) const
    {
        if (theme == &kDark) return c;
        const uint16_t* d = &kDark.ground; const uint16_t* t = &theme->ground;
        const int n = (int) (sizeof (Theme) / sizeof (uint16_t));
        for (int i = 0; i < n; ++i) if (d[i] == c) return t[i];
        return c;
    }

    void clear (uint16_t c = 0) { for (auto& p : px) p = c; }
    void set (int x, int y, uint16_t c) { if (x >= cx0 && y >= cy0 && x < cx1 && y < cy1) px[(size_t) y * kDispW + x] = c; }
    // blend c over the pixel with coverage a255 (0..255)
    void mixPx (int x, int y, uint16_t c, int a255)
    {
        if (a255 <= 0 || x < cx0 || y < cy0 || x >= cx1 || y >= cy1) return;
        uint16_t& d = px[(size_t) y * kDispW + x];
        d = a255 >= 250 ? c : blend565 (d, c, (a255 + 4) >> 3);
    }
    uint16_t at (int x, int y) const { return px[(size_t) y * kDispW + x]; }
    void fill (int x, int y, int w, int h, uint16_t c)
    {
        const int x0 = x < cx0 ? cx0 : x, y0 = y < cy0 ? cy0 : y, x1 = x + w > cx1 ? cx1 : x + w, y1 = y + h > cy1 ? cy1 : y + h;
        for (int yy = y0; yy < y1; ++yy) for (int xx = x0; xx < x1; ++xx) px[(size_t) yy * kDispW + xx] = c;
    }
    void frame (int x, int y, int w, int h, uint16_t c) { fill (x, y, w, 1, c); fill (x, y + h - 1, w, 1, c); fill (x, y, 1, h, c); fill (x + w - 1, y, 1, h, c); }
    void clip (int x, int y, int w, int h) { cx0 = x; cy0 = y; cx1 = x + w; cy1 = y + h; }
    void noClip() { cx0 = cy0 = 0; cx1 = kDispW; cy1 = kDispH; }
    // dim everything towards c (k 0..32)
    void fade (uint16_t c, int k) { for (auto& p : px) p = blend565 (p, c, k); }

    // ---- text ---------------------------------------------------------------------------------------------------
    // y = the top of the ascender (as the mockups: Pillow anchor "la"). Sizes in px; the face used is the largest
    // pre-rasterised one <= px. UTF-8: ASCII plus U+2026 (ellipsis), U+00B7 (middle dot), U+203A / U+2039 (angles).
    static constexpr int kMinPx = 13;            // PUSH2_UX 3.1: nothing smaller (Push is read from 60 cm)
    static constexpr int kEllipsis = 95;
    static const font::Face& face (int sizePx)
    {
        int k = 0;
        for (int i = 0; i < font::kFaceCount; ++i) if (font::kFaces[i].px <= sizePx) k = i;
        return font::kFaces[k];
    }
    // the glyph index of the next character of s (advances s); -1 at the end
    static int nextGlyph (const char*& s)
    {
        const unsigned char c = (unsigned char) *s;
        if (c == 0) return -1;
        if (c < 0x80) { ++s; return c >= 32 && c <= 126 ? c - 32 : '?' - 32; }
        int cp = 0, n = 0;
        if ((c & 0xe0) == 0xc0) { cp = c & 0x1f; n = 1; } else if ((c & 0xf0) == 0xe0) { cp = c & 0x0f; n = 2; } else n = 3;
        ++s;
        for (int i = 0; i < n && (*s & 0xc0) == 0x80; ++i, ++s) cp = cp << 6 | (*s & 0x3f);
        switch (cp)
        {
            case 0x2026: return 95;
            case 0x00b7: return 96;
            case 0x203a: return 97;
            case 0x2039: return 98;
            default: return '?' - 32;
        }
    }
    // width in px of the first `bytes` bytes of s (-1 = all) at this face, + an ellipsis
    static int width (const font::Face& f, const char* s, int bytes = -1, bool ellipsis = false)
    {
        int adv = 0;
        const char* e = bytes < 0 ? nullptr : s + bytes;
        for (const char* p = s; e == nullptr || p < e;) { const int g = nextGlyph (p); if (g < 0) break; adv += f.g[g].adv64; }
        if (ellipsis) adv += f.g[kEllipsis].adv64;
        return (adv + 63) >> 6;
    }
    static int textWidth (const char* s, int sizePx) { return width (face (sizePx), s); }
    // how s fits w: the face (shrunk down to minPx), then cut to `bytes` + U+2026
    struct Fit { const font::Face* f; int bytes; bool ellipsis; int w; };
    static Fit fit (const char* s, int sizePx, int w, int minPx = kMinPx)
    {
        const int all = (int) std::strlen (s);
        int k = 0;
        for (int i = 0; i < font::kFaceCount; ++i) if (font::kFaces[i].px <= sizePx) k = i;
        for (;; --k)
        {
            const font::Face& f = font::kFaces[k];
            const int tw = width (f, s);
            if (tw <= w) return { &f, all, false, tw };
            if (k == 0 || font::kFaces[k - 1].px < minPx) break;
        }
        const font::Face& f = font::kFaces[k];
        int n = all;
        while (n > 0)
        {
            do --n; while (n > 0 && (s[n] & 0xc0) == 0x80);              // drop one whole UTF-8 character
            while (n > 0 && s[n - 1] == ' ') --n;                         // never "word …"
            const int tw = width (f, s, n, true);
            if (tw <= w) return { &f, n, true, tw };
        }
        return { &f, 0, true, width (f, "", 0, true) };
    }
    // [modsize] ONE size for a whole list (a knob stepping through destination names): the largest face px at which
    // every name fits w (never below kMinPx). Drawn as text (s, ..., min (want, it), ..., minPx = the same size), a name
    // the list does not hold (free text: a synth guide's parameter) ends in U+2026 at that size instead of shrinking.
    static int listPx (const std::vector<std::string>& names, int w)
    {
        for (int k = font::kFaceCount - 1; k >= 0; --k)
        {
            const font::Face& f = font::kFaces[k];
            if (f.px < kMinPx) break;
            bool all = true;
            for (const auto& s : names) if (width (f, s.c_str()) > w) { all = false; break; }
            if (all) return f.px;
        }
        return kMinPx;
    }
    // s inside [x, x + w): align 0 left, 1 centre, 2 right; shrunk then ellipsized, so it never leaves the cell.
    // Returns the width drawn.
    int text (const char* s, int x, int y, int w, int align, int sizePx, uint16_t c, int minPx = kMinPx)
    {
        if (s == nullptr || *s == 0 || w <= 0) return 0;
        const Fit ft = fit (s, sizePx, w, minPx);
        if (textLog != nullptr)
        {
            const int tx = align == 1 ? x + (w - ft.w) / 2 : align == 2 ? x + w - ft.w : x;
            textLog->push_back ({ s, x, w, tx, ft.w, sizePx, ft.f->px, ft.ellipsis, y });
        }
        return drawFit (s, ft, x, y, w, align, c);
    }
    // [push2look] tests: every text() call, its cell and where it landed (push_test checks nothing leaves its cell)
    struct TextLog { std::string s; int cellX, cellW, x, w, askPx, px; bool ellipsis; int y = 0; };
    std::vector<TextLog>* textLog = nullptr;
    int drawFit (const char* s, const Fit& ft, int x, int y, int w, int align, uint16_t c)
    {
        const font::Face& f = *ft.f;
        const int tx = align == 1 ? x + (w - ft.w) / 2 : align == 2 ? x + w - ft.w : x;
        int pen = tx * 64;
        const char* e = s + ft.bytes;
        for (const char* p = s; p < e;) { const int g = nextGlyph (p); if (g < 0) break; glyph (f, g, pen, y, c); pen += f.g[g].adv64; }
        if (ft.ellipsis) glyph (f, kEllipsis, pen, y, c);
        return ft.w;
    }
    // the play mark: a right-pointing triangle h px tall, anti-aliased tip edges
    void play (int x, int y, int h, uint16_t c)
    {
        const int w = h * 4 / 5;
        const float half = (h - 1) * 0.5f;
        for (int yy = 0; yy < h; ++yy)
        {
            const float len = w * (1.0f - std::fabs (yy - half) / (half + 0.5f));
            const int full = (int) len;
            fill (x, y + yy, full, 1, c);
            mixPx (x + full, y + yy, c, (int) ((len - full) * 255.0f));
        }
    }

    // ---- gauges ---------------------------------------------------------------------------------------------------
    // a knob ring: 270 degrees with the gap at the bottom (as the mockups); r = outer radius, a band `thick` px wide.
    // pos 0..1000 (-1: ring only); centred = bipolar, filled from the top.
    void arc (int cx, int cy, int r, int thick, int pos, uint16_t base, uint16_t fillC, bool centred = false)
    {
        const Ring& rg = ring (r, thick);
        if (pos > 1000) pos = 1000;
        const int lo = centred ? (pos < 500 ? pos : 500) : 0, hi = centred ? (pos < 500 ? 500 : pos) : pos;
        for (const auto& q : rg.px)
        {
            const bool on = pos >= 0 && q.t >= lo && q.t <= hi && (centred || pos > 0);
            mixPx (cx + q.dx, cy + q.dy, on ? fillC : base, q.cov);
        }
    }
    // a horizontal gauge (pos 0..1000); centred = bipolar from the middle (PAN)
    void gauge (int x, int y, int w, int h, int pos, uint16_t base, uint16_t c, bool centred = false)
    {
        fill (x, y, w, h, base);
        if (pos < 0) return;
        if (pos > 1000) pos = 1000;
        const int v = w * pos / 1000;
        if (! centred) fill (x, y, v, h, c);
        else if (v >= w / 2) fill (x + w / 2, y, v - w / 2 + 1, h, c);
        else fill (x + v, y, w / 2 - v + 1, h, c);
    }
    // a vertical segmented meter (level 0..1000, bottom up): green, yellow from 75 %, red from 90 % (the mockups)
    // [push2anim] peak >= 0: the peak-hold mark, a 2 px line in its zone's colour
    void meter (int x, int y, int w, int h, int level, int peak = -1)
    {
        fill (x, y, w, h, theme->meterBase);
        if (level > 1000) level = 1000;
        if (level > 0)
        {
            const int top = y + h - h * level / 1000;
            for (int yy = y + h - 2; yy >= top; yy -= 3)
            {
                const int frac = (y + h - yy) * 1000 / h;
                fill (x, yy, w, 2, frac < 750 ? theme->green : frac < 900 ? theme->yellow : theme->red);
            }
        }
        if (peak > 0)
        {
            if (peak > 1000) peak = 1000;
            const int py = std::max (y, y + h - h * peak / 1000 - 1);
            fill (x, py, w, 2, peak < 750 ? theme->green : peak < 900 ? theme->yellow : theme->red);
        }
    }

    // ---- [push2anim] the page pictures' strokes ----------------------------------------------------------------------
    // an anti-aliased line (Wu), 1 px
    void line (float x0, float y0, float x1, float y1, uint16_t c)
    {
        const bool steep = std::fabs (y1 - y0) > std::fabs (x1 - x0);
        if (steep) { std::swap (x0, y0); std::swap (x1, y1); }
        if (x0 > x1) { std::swap (x0, x1); std::swap (y0, y1); }
        const float dx = x1 - x0, g = dx < 1e-4f ? 0.0f : (y1 - y0) / dx;
        float y = y0;
        for (int x = (int) std::lround (x0); x <= (int) std::lround (x1); ++x, y += g)
        {
            const int yi = (int) std::floor (y);
            const int a = (int) ((y - (float) yi) * 255.0f);
            if (steep) { mixPx (yi, x, c, 255 - a); mixPx (yi + 1, x, c, a); }
            else { mixPx (x, yi, c, 255 - a); mixPx (x, yi + 1, c, a); }
        }
    }
    // a thicker stroke: two Wu lines a pixel apart
    void line2 (float x0, float y0, float x1, float y1, uint16_t c) { line (x0, y0, x1, y1, c); line (x0, y0 + 1.0f, x1, y1 + 1.0f, c); }
    // a filled anti-aliased disc
    void disc (float cx, float cy, float r, uint16_t c)
    {
        for (int y = (int) (cy - r - 1); y <= (int) (cy + r + 1); ++y)
            for (int x = (int) (cx - r - 1); x <= (int) (cx + r + 1); ++x)
            {
                const float d = std::sqrt ((x - cx) * (x - cx) + (y - cy) * (y - cy));
                const float cov = r + 0.5f - d;
                if (cov > 0.0f) mixPx (x, y, c, cov >= 1.0f ? 255 : (int) (cov * 255.0f));
            }
    }
    // a whole anti-aliased ring (no gap), filled clockwise from 12 o'clock to pos 0..1000 in fillC
    void ring (int cx, int cy, float r, float thick, int pos, uint16_t base, uint16_t fillC)
    {
        const float ro = r + 0.5f, ri = r + 0.5f - thick;
        for (int dy = (int) -r - 1; dy <= (int) r + 1; ++dy)
            for (int dx = (int) -r - 1; dx <= (int) r + 1; ++dx)
            {
                const float d = std::sqrt ((float) (dx * dx + dy * dy));
                float cov = std::fmin (d - ri, ro - d) + 0.5f;
                if (cov <= 0.0f) continue;
                if (cov > 1.0f) cov = 1.0f;
                float a = std::atan2 ((float) dx, (float) -dy) * 57.29578f;      // 0 = 12 o'clock, clockwise
                if (a < 0.0f) a += 360.0f;
                mixPx (cx + dx, cy + dy, a * 1000.0f / 360.0f <= (float) pos ? fillC : base, (int) (cov * 255.0f));
            }
    }

private:
    void glyph (const font::Face& f, int g, int pen64, int y, uint16_t c)
    {
        const font::Glyph& q = f.g[g];
        if (q.w == 0) return;
        const int gx = ((pen64 + 32) >> 6) + q.dx, gy = y + q.dy;
        const uint8_t* a = f.a + q.off;
        for (int yy = 0; yy < q.h; ++yy)
        {
            const int py = gy + yy;
            if (py < cy0 || py >= cy1) { a += q.w; continue; }
            for (int xx = 0; xx < q.w; ++xx, ++a) if (*a) mixPx (gx + xx, py, c, *a);
        }
    }
    struct RingPx { int8_t dx, dy; uint8_t cov; int16_t t; };
    struct Ring { int r = 0, thick = 0; std::vector<RingPx> px; };
    static void buildRing (Ring& rg, int r, int thick)
    {
        rg.r = r; rg.thick = thick; rg.px.clear();
        const float ro = r + 0.5f, ri = r + 0.5f - (float) thick;
        for (int dy = -r - 1; dy <= r + 1; ++dy)
            for (int dx = -r - 1; dx <= r + 1; ++dx)
            {
                const float d = std::sqrt ((float) (dx * dx + dy * dy));
                float cov = std::fmin (d - ri, ro - d) + 0.5f;
                if (cov <= 0.0f) continue;
                if (cov > 1.0f) cov = 1.0f;
                float a = std::atan2 ((float) dy, (float) dx) * 57.29578f;    // 0 = 3 o'clock, clockwise (y down)
                if (a < 135.0f) a += 360.0f;                                  // [135, 495)
                const float span = a - 135.0f;
                if (span > 270.0f)
                {   // in the gap: soften the two ends over 1 px
                    const float over = std::fmin (span - 270.0f, 360.0f - span) * 0.01745f * d;
                    if (over >= 1.0f) continue;
                    cov *= 1.0f - over;
                }
                const int t = span > 270.0f ? (span > 315.0f ? 0 : 1000) : (int) (span * 1000.0f / 270.0f);
                rg.px.push_back ({ (int8_t) dx, (int8_t) dy, (uint8_t) (cov * 255.0f), (int16_t) t });
            }
    }
    // the ring masks, built once per (radius, band) on first use: no trig per frame
    static const Ring& ring (int r, int thick)
    {
        static Ring cache[8];
        static int n = 0;
        static std::atomic_flag busy = ATOMIC_FLAG_INIT;
        while (busy.test_and_set (std::memory_order_acquire)) {}
        const Ring* hit = nullptr;
        for (int i = 0; i < n && hit == nullptr; ++i) if (cache[i].r == r && cache[i].thick == thick) hit = &cache[i];
        if (hit == nullptr && n < 8) { buildRing (cache[n], r, thick); hit = &cache[n++]; }
        busy.clear (std::memory_order_release);
        if (hit != nullptr) return *hit;
        thread_local Ring spare;                                          // more than 8 sizes: built per call
        buildRing (spare, r, thick);
        return spare;
    }
    int cx0 = 0, cy0 = 0, cx1 = kDispW, cy1 = kDispH;
};

// a palette index (PushProto.h col::) -> a display colour, so the display matches the LEDs
inline uint16_t inkOf (int paletteIdx) { const Rgb c = paletteRgb (paletteIdx); return bgr565 (c.r, c.g, c.b); }
} // namespace push
