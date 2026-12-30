// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [sp16conf] A plug-in's own screen (org.sixteen.screen/2, else /1) as the PLUGIN page drives it, kept apart from the
// page so the Mac tests run the very same calls (tools/sp16conf_test.cpp). Main (UI) thread only. SPEC 9 of the
// sp16plugins standard (github.com/hdslave/sp16plugins, MIT):
//   * 9.1 version 2: the plug-in's preferred canvas, clamped to 32..780 x 32..285 (780 x 285 when it has none), given to
//     on_open; the first render after on_open has force_full; later renders only after a request_redraw (requests made
//     while the page was closed are dropped) or an input the plug-in consumed; dirty rectangles kept inside the canvas.
//   * 9.2 version 1: a fixed 780 x 285 canvas, rendered at the page's frame rate; knobs() names the encoders' six
//     parameters and the tab (6.3, knobBank).
//   * 9.3 version 2 wins when a plug-in offers both. 9.4 the canvas is a window of the page's 780 x 285 area (stride 780).
//   * 9.5 a canvas smaller than the area is shown 1:1, centred; a touch that starts outside it is not sent, a drag that
//     leaves it is clamped to its edge. 9.7 no render or input after close; close before the instance goes.
// [plaits-screen] EMBER16's own engines only (e16_screen.pixel_scale): open (in, nullptr, scale) = a LOW-RESOLUTION
// canvas: pixels() is w x h (stride w), shown scale times as big; touch() and render()'s union stay in area pixels,
// dirty() lists the changed rectangles in canvas pixels, one by one (the repainted area is what costs). captions() = the
// engine's short texts; the page writes them in the app's font (an engine draws no letters).
#pragma once
#include "ClapHost.h"
#include "../engines/e16_engine.h"
#include <cstddef>
#include <algorithm>

namespace plug
{
class Screen
{
public:
    static constexpr int kAreaW = SIXTEEN_SCREEN_DEFAULT_WIDTH, kAreaH = SIXTEEN_SCREEN_DEFAULT_HEIGHT;
    struct Rect { int x = 0, y = 0, w = 0, h = 0; bool empty() const { return w <= 0 || h <= 0; } };
    struct KnobBank { bool valid = false; uint32_t ids[SIXTEEN_SCREEN_V1_KNOB_COUNT] {}; char name[SIXTEEN_SCREEN_V1_TAB_NAME_SIZE] {}; };

    ~Screen() { close(); }
    // open the screen of `in` over the area's pixels (kAreaW x kAreaH, stride kAreaW; nullptr = our own buffer).
    // False: the plug-in has no screen. The caller renders full next (render (true)).
    bool open (Instance* in, uint32_t* areaPixels = nullptr, int pixelScale = 1)
    {
        close();
        zoom = 1; nDirty = 0;
        if (in == nullptr) return false;
        s2 = in->screenV2(); s1 = s2 == nullptr ? in->screenV1() : nullptr;
        if (s2 == nullptr && s1 == nullptr) return false;
        inst = in;
        if (areaPixels == nullptr) { own.assign ((size_t) kAreaW * kAreaH, 0xff000000u); areaPixels = own.data(); }
        px = areaPixels; stride = kAreaW;
        w = kAreaW; h = kAreaH;
        if (s2 != nullptr && s2->preferred_size != nullptr)
        {
            uint16_t pw = kAreaW, ph = kAreaH;
            if (s2->preferred_size (in->raw(), &pw, &ph)) { w = std::max (32, std::min<int> (kAreaW, pw)); h = std::max (32, std::min<int> (kAreaH, ph)); }
        }
        if (pixelScale > 1 && s2 != nullptr)                                // [plaits-screen]
        {
            zoom = pixelScale; w = std::min (w, kAreaW / zoom); h = std::min (h, kAreaH / zoom); stride = w;
            own.assign ((size_t) w * h, 0xff000000u); px = own.data();
        }
        ox = (kAreaW - w * zoom) / 2; oy = (kAreaH - h * zoom) / 2;
        if (zoom == 1 && (ox != 0 || oy != 0)) std::fill (px, px + (size_t) kAreaW * kAreaH, 0xff000000u);   // the bands around it
        in->redrawRequested();                                             // 9.1: requests from before the open do not count
        if (s2 != nullptr) { if (s2->on_open != nullptr) s2->on_open (in->raw(), (uint16_t) w, (uint16_t) h); }
        else if (s1->on_open != nullptr) s1->on_open (in->raw());
        opened = true; consumed = false; touching = false;
        return true;
    }
    void close()
    {
        if (! opened) return;
        if (touching) { touching = false; send (SIXTEEN_TOUCH_UP, lastX, lastY); }
        if (s2 != nullptr) { if (s2->on_close != nullptr) s2->on_close (inst->raw()); }
        else if (s1 != nullptr && s1->on_close != nullptr) s1->on_close (inst->raw());
        opened = false; inst = nullptr; s1 = nullptr; s2 = nullptr;
    }
    bool isOpen() const { return opened; }
    const Instance* instance() const { return inst; }
    int version() const { return ! opened ? 0 : s2 != nullptr ? 2 : 1; }
    int width() const { return w; }
    int height() const { return h; }
    int offX() const { return ox; }
    int offY() const { return oy; }
    uint32_t* pixels() const { return px; }
    int scale() const { return zoom; }                                      // [plaits-screen] 1 = a full-resolution canvas
    int dirtyCount() const { return nDirty; }                               // the last render's rectangles, canvas pixels
    Rect dirty (int i) const { return dirtyR[i]; }
    // something to render now: v2 = a request_redraw or a consumed input since the last render; v1 = polled (always)
    bool wantsRender()
    {
        if (! opened) return false;
        if (s1 != nullptr) return true;
        if (inst->redrawRequested()) consumed = true;
        return consumed;
    }
    // render; returns the changed rectangle in AREA coordinates (empty: nothing changed)
    Rect render (bool full)
    {
        Rect u;
        if (! opened) return u;
        const uint32_t now = nowMs();
        if (s2 != nullptr)
        {
            consumed = false;
            sixteen_screen_surface_t s { sizeof s, SIXTEEN_SCREEN_VERSION, zoom > 1 ? px : px + (size_t) oy * kAreaW + ox, (uint16_t) w, (uint16_t) h, (uint16_t) stride, 0, now };
            sixteen_screen_rect_t d[SIXTEEN_SCREEN_MAX_DIRTY] {};
            const uint32_t n = s2->render (inst->raw(), &s, full, d, SIXTEEN_SCREEN_MAX_DIRTY);
            int x0 = w, y0 = h, x1 = 0, y1 = 0;
            nDirty = 0;
            for (uint32_t i = 0; i < n && i < SIXTEEN_SCREEN_MAX_DIRTY; ++i)
            {
                x0 = std::min<int> (x0, d[i].x); y0 = std::min<int> (y0, d[i].y);
                x1 = std::max<int> (x1, d[i].x + d[i].width); y1 = std::max<int> (y1, d[i].y + d[i].height);
                const int a = std::max<int> (0, d[i].x), b = std::max<int> (0, d[i].y);
                const Rect r { a, b, std::min<int> (w, d[i].x + d[i].width) - a, std::min<int> (h, d[i].y + d[i].height) - b };
                if (! r.empty()) dirtyR[nDirty++] = r;
            }
            if (full) { x0 = 0; y0 = 0; x1 = w; y1 = h; dirtyR[0] = { 0, 0, w, h }; nDirty = 1; }
            x0 = std::max (0, x0); y0 = std::max (0, y0); x1 = std::min (w, x1); y1 = std::min (h, y1);
            if (x1 > x0 && y1 > y0) u = { ox + x0 * zoom, oy + y0 * zoom, (x1 - x0) * zoom, (y1 - y0) * zoom };
        }
        else
        {
            sixteen_screen_surface_v1_t s { px, (uint16_t) kAreaW, (uint16_t) kAreaH, (uint16_t) kAreaW, now };
            if (s1->render (inst->raw(), &s, full) || full) u = { 0, 0, kAreaW, kAreaH };
        }
        ++renders;
        return u;
    }
    // a touch at area coordinates (ax, ay); true = the plug-in consumed it
    bool touch (int phase, int ax, int ay)
    {
        if (! opened) return false;
        int x = ax - ox, y = ay - oy;
        if (zoom > 1) { x = x < 0 ? -1 : x / zoom; y = y < 0 ? -1 : y / zoom; }   // [plaits-screen] canvas pixels
        const bool inside = x >= 0 && x < w && y >= 0 && y < h;
        if (phase == SIXTEEN_TOUCH_DOWN) { if (! inside) return false; touching = true; }
        else if (! touching) return false;
        x = std::max (0, std::min (w - 1, x)); y = std::max (0, std::min (h - 1, y));
        if (phase == SIXTEEN_TOUCH_UP) touching = false;
        lastX = x; lastY = y;
        return send (phase, x, y);
    }
    bool inCanvas (int ax, int ay) const { return opened && ax >= ox && ax < ox + w * zoom && ay >= oy && ay < oy + h * zoom; }
    bool selector (int delta)
    {
        if (! opened) return false;
        const bool c = s2 != nullptr ? (s2->selector_turn != nullptr && s2->selector_turn (inst->raw(), delta))
                                     : (s1->selector_turn != nullptr && s1->selector_turn (inst->raw(), delta));
        consumed = consumed || c;
        return c;
    }
    bool selectorPush()
    {
        if (! opened) return false;
        const bool c = s2 != nullptr ? (s2->selector_push != nullptr && s2->selector_push (inst->raw()))
                                     : (s1->selector_push != nullptr && s1->selector_push (inst->raw()));
        consumed = consumed || c;
        return c;
    }
    // SPEC 6.3: version 1's knobs() bank (only while the page is shown through version 1)
    KnobBank knobBank() const { return knobBankOf (inst, opened && s2 == nullptr); }
    static KnobBank knobBankOf (const Instance* in, bool viaV1)
    {
        KnobBank b;
        if (! viaV1 || in == nullptr || in->screenV2() != nullptr) return b;
        auto* v1 = in->screenV1();
        if (v1 == nullptr || v1->knobs == nullptr) return b;
        for (auto& i : b.ids) i = SIXTEEN_SCREEN_V1_INVALID_PARAM_ID;
        b.valid = v1->knobs (in->raw(), b.ids, b.name);
        b.name[sizeof b.name - 1] = 0;
        return b;
    }
    uint64_t renders = 0;
    // [plaits-wide] the short texts the host writes over a low-resolution picture (e16_screen.captions)
    int captions (const e16_screen* es, void* engine, e16_caption* out, int most) const
    {
        if (! opened || zoom < 2 || es == nullptr || es->struct_size < offsetof (e16_screen, captions) + sizeof (void*) || es->captions == nullptr) return 0;
        const int n = std::max (0, std::min (most, es->captions (engine, out, most)));
        for (int i = 0; i < n; ++i) out[i].text[sizeof out[i].text - 1] = 0;
        return n;
    }

private:
    bool send (int phase, int x, int y)
    {
        const bool c = s2 != nullptr ? (s2->touch != nullptr && s2->touch (inst->raw(), phase, x, y))
                                     : (s1->touch != nullptr && s1->touch (inst->raw(), phase, x, y));
        consumed = consumed || c;
        return c;
    }
    Instance* inst = nullptr;
    const sixteen_plugin_screen_t* s2 = nullptr;
    const sixteen_plugin_screen_v1_t* s1 = nullptr;
    std::vector<uint32_t> own;
    uint32_t* px = nullptr;
    int w = kAreaW, h = kAreaH, stride = kAreaW, zoom = 1, ox = 0, oy = 0, lastX = 0, lastY = 0;
    Rect dirtyR[SIXTEEN_SCREEN_MAX_DIRTY]; int nDirty = 0;
    bool opened = false, consumed = false, touching = false;
};
}
