// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [rings-fx] A loaded effect's OWN moving picture on its full FX page (e16_effect.h e16_fx_screen, docs/RINGS.md): the box of
// the big pictures (src/fxpage.h FXBIG_*), a small canvas shown 3 x 3. FxPages.h owns one: tick() from the page's tick,
// paint() after the page's walk. Its memory exists only while such a page is open. The effect draws; here: when (the audio
// load picks a level as on the PLAITS screen, plugin/ScreenLevel.h; ANIMATED FX ICONS off, a popup or a held step = it stands
// still), what is repainted (only the rectangles that changed) and the GPU texture (only the changed part goes up).
#pragma once
#include <vector>
#include "../fx/Loaded.h"
#include "../fx/MonTap.h"
#include "../plugin/ScreenLevel.h"

struct PicScreen
{
    const e16_fx_screen* s = nullptr;
    plug::ScreenLevel level;
    long frames = 0, area = 0;                                              // tests / log

    static const e16_fx_screen* of (const fx::TypeInfo* ty)
    {
        const auto* e = ty != nullptr ? fx::load::entryOf (ty->treeName) : nullptr;
        return e != nullptr && E16_FX_HAS (e->d, screen) ? e->d->screen : nullptr;
    }
    bool isOpen() const { return s != nullptr; }
    juce::Rectangle<int> box() const { return s == nullptr ? juce::Rectangle<int>() : juce::Rectangle<int> (FXBIG_X + (FXBIG_W - W() * Z()) / 2, FXBIG_Y + (FXBIG_H - H() * Z()) / 2, W() * Z(), H() * Z()); }
    void close()
    {
        if (s == nullptr) return;
        fx::gMonTap.want.store (fx::MonTap::kNone, std::memory_order_relaxed);
        s = nullptr; mem = {}; px = {}; img = juce::Image(); im = {};
    }
    // every page tick. show = the page with this picture is on the screen; key = track * 4 + slot; v = the values shown;
    // still = nothing moves by itself (but a new value may show). Calls out (rect) for every screen rectangle to repaint
    static bool& resting() { static bool r = false; return r; }             // [saver] Shell: nothing of the page shows
    template <class Out> void tick (const e16_fx_screen* want, int key, const int32_t* v, int n, bool still, double now, int load, long late, Out&& out)
    {
        if (want != s) close();
        if (want == nullptr) return;
        if (resting() && s != nullptr) return;                             // [saver] the screen saver covers it
        bool full = false;
        if (s == nullptr)
        {
            s = want; mem.assign ((s->state_size + 15) / 16 * 2, 0); px.assign ((size_t) (W() * H()), 0xff000000u);
            im = image_t { W(), H(), px.data() }; full = true; due = 0; level = {}; mon = {}; seen = 0; quietAt = now; lastV.clear();
        }
        fx::gMonTap.want.store (key, std::memory_order_relaxed);
        if (key != shownKey) { shownKey = key; full = true; mon = {}; }
        const bool lv = level.tick (now, load, late);
        const uint32_t ran = fx::gMonTap.read (mon);
        if (ran != seen) { seen = ran; quietAt = now; } else if (now - quietAt > 0.2) mon.level = 0;      // asleep or bypassed: nothing sounds
        const bool hit = mon.hits != hits, turned = lastV.size() != (size_t) n || std::memcmp (lastV.data(), v, sizeof (int32_t) * (size_t) n) != 0;
        hits = mon.hits;
        const bool wake = mon.level > 0.003f && due <= 0.0;
        if (! (full || lv || turned || (! still && (hit || wake || (due > 0.0 && now >= due))))) return;
        if (! full && now - drawn < plug::ScreenLevel::frameGap (level.level)) { due = drawn + plug::ScreenLevel::frameGap (level.level); return; }
        lastV.assign (v, v + n); drawn = now;
        const e16_fx_view view { sizeof (e16_fx_view), still ? (int32_t) plug::ScreenLevel::Lights : (int32_t) level.level, v, &mon };
        e16_fx_rect d[10]; uint32_t next = 0;
        const uint32_t k = std::min<uint32_t> (10, s->render (mem.data(), &view, px.data(), (uint32_t) (juce::int64) (now * 1000.0), full ? 1 : 0, d, 10, &next));
        due = next > 0 ? now + next * 0.001 : 0.0;
        if (k > 0) ++frames;
        for (uint32_t i = 0; i < k; ++i)
        {
            const auto r = juce::Rectangle<int> (d[i].x, d[i].y, d[i].width, d[i].height).getIntersection ({ 0, 0, W(), H() });
            if (r.isEmpty()) continue;
            area += r.getWidth() * r.getHeight(); part = part.getUnion (r); imgDirty.add (r);
            out (juce::Rectangle<int> (box().getX() + r.getX() * Z(), box().getY() + r.getY() * Z(), r.getWidth() * Z(), r.getHeight() * Z()));
        }
    }
    void paint (JuceRenderer& r, juce::Graphics& g)
    {
        if (s == nullptr || ! g.getClipBounds().intersects (box())) return;
        if (r.gpuMode())
        {
            if (img.isValid()) { img = juce::Image(); part = { 0, 0, W(), H() }; }
            if (! part.isEmpty()) { if (part.getWidth() == W() && part.getHeight() == H()) r.imageChanged (&im); else r.imageChanged (&im, part); part = {}; }
            imgDirty.clear();
            r.run (g, [this] (emit_fn e, void* c) { draw_op_t o {}; o.kind = OP_IMAGE; o.im = &im; o.zoom = Z(); o.opacity = 100; o.x = box().getX(); o.y = box().getY(); o.w = box().getWidth(); o.h = box().getHeight(); e (c, &o); });
            return;
        }
        if (r.tapOnly) return;
        if (img.isNull()) { img = juce::Image (juce::Image::RGB, box().getWidth(), box().getHeight(), false, juce::SoftwareImageType()); imgDirty.clear(); imgDirty.add ({ 0, 0, W(), H() }); }
        for (auto& d : imgDirty)
        {
            juce::Image::BitmapData bd (img, d.getX() * Z(), d.getY() * Z(), d.getWidth() * Z(), d.getHeight() * Z(), juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < bd.height; ++y) for (int x = 0; x < bd.width; ++x) bd.setPixelColour (x, y, juce::Colour (px[(size_t) ((d.getY() + y / Z()) * W() + d.getX() + x / Z())]));
        }
        imgDirty.clear(); part = {};
        g.drawImageAt (img, box().getX(), box().getY());
    }

private:
    std::vector<uint64_t> mem; std::vector<uint32_t> px; std::vector<int32_t> lastV;
    image_t im {}; juce::Image img; juce::Rectangle<int> part; juce::RectangleList<int> imgDirty;
    e16_fx_monitor mon {}; uint32_t seen = 0, hits = 0; int shownKey = -1; double due = 0, drawn = 0, quietAt = 0;
    int W() const { return s->width; } int H() const { return s->height; } int Z() const { return (int) s->pixel_scale; }
};
