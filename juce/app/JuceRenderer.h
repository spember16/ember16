// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// JUCE back end for the shared C draw operations (src/sp16.h draw_op_t): fills, skin pictures (tiled, tinted,
// cached as premultiplied juce::Images) and text in the unit's own font.
#pragma once
#include <JuceHeader.h>
#include <map>
#include <cstring>
#include <cstdlib>
extern "C" {
#include "../../src/sp16.h"
#include "../../src/theme.h"     // [theme]
}
#include "../../src/plat/plat.h"
#include "push/PushDockTap.h"     // [push2map] the dock as drawn = the Push DEVICE display
#if ! SP16_PLAT_STOCK
#include "FbView.h"              // [fb612] fb612::region(): the boxes of the 6.12 CPU frame being painted
#endif

class JuceRenderer
{
public:
    explicit JuceRenderer (juce::Typeface::Ptr tf) : typeface (std::move (tf)) {}

    // [gpu] GPU mode (GpuView.h): the ops go to the GPU back end instead of the Graphics (which then only gives the
    // clip); dirty() = a layer picture's pixels changed. nullptr = draw with JUCE as before.
    struct GpuSink { emit_fn emit; void* ctx; void (*dirty) (void* ctx, const image_t* im); void (*part) (void* ctx, const image_t* im, int x, int y, int w, int h) = nullptr;
                     bool (*hit) (void* ctx, int x0, int y0, int x1, int y1) = nullptr; };   // [optui] does the box meet a damage rectangle?
    void setGpu (const GpuSink* s) { gpu = s; }
    // [wavelook] a picture's pixels changed in place (a waveform strip): drop its cached copies / re-upload it
    void imageChanged (const image_t* im)
    {
        for (auto it = cache.begin(); it != cache.end();) it = it->first.first == im ? cache.erase (it) : std::next (it);
        if (gpu != nullptr && gpu->dirty != nullptr) gpu->dirty (gpu->ctx, im);
    }
    // [plaits-wide] only this part of it changed: the GPU uploads just that
    void imageChanged (const image_t* im, juce::Rectangle<int> part)
    {
        if (gpu == nullptr || gpu->part == nullptr) { imageChanged (im); return; }
        gpu->part (gpu->ctx, im, part.getX(), part.getY(), part.getWidth(), part.getHeight());
    }
    bool gpuMode() const { return gpu != nullptr; }
    bool tapOnly = false;                                              // [pushpage] nothing is drawn: every op goes to dockTap alone
   #ifdef SP16_UI_PROBE
    static inline void (*probe) (const draw_op_t&, const juce::Typeface::Ptr&) = nullptr;   // [uisweep] tools/uisweep_test
   #endif
    // [gpu] the few draws that are not ops: a plain fill (a list of rects), and a JUCE-drawn layer (paths: EnvGraph)
    void fill (juce::Graphics& g, const juce::RectangleList<int>& rl, juce::Colour c)
    {
        if (tapOnly) return;
        if (skin_day()) c = juce::Colour (skin_op_color (c.getARGB(), 0));     // [ownassets] THEME DAY
        for (auto& r : rl) { draw_op_t o {}; o.kind = OP_FILL; o.x = r.getX(); o.y = r.getY(); o.w = r.getWidth(); o.h = r.getHeight(); o.argb = c.getARGB(); noteGround (o); }
        if (gpu == nullptr) { g.setColour (c); g.fillRectList (rl); return; }
        for (auto& r : rl)
        {
            if (! g.getClipBounds().intersects (r)) continue;
            draw_op_t o {}; o.kind = OP_FILL; o.x = r.getX(); o.y = r.getY(); o.w = r.getWidth(); o.h = r.getHeight(); o.argb = c.getARGB();
            gpu->emit (gpu->ctx, &o);
        }
    }
    void fill (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour c) { fill (g, juce::RectangleList<int> (r), c); }
    // fn(g) draws with JUCE at screen coordinates inside area; on the GPU it is drawn into a picture (straight alpha)
    // that is uploaded again each time it is drawn. slot: one picture per caller.
    // [audiopass] key != 0: what fn draws depends only on the key (the caller hashes its inputs); an unchanged key
    // re-uses the picture already made and uploaded (no JUCE drawing, no conversion, no upload: the AMP ENVELOPE graph
    // was re-made on every repaint that touched its 800 x 291 area). key 0 = always draw (as before).
    template <typename Fn>
    void layer (juce::Graphics& g, int slot, juce::Rectangle<int> area, Fn&& fn, uint64_t key = 0)
    {
        if (tapOnly) return;
        if (gpu == nullptr) { fn (g); return; }
        if (! g.getClipBounds().intersects (area)) return;
        auto& L = layers[slot];
        if (L.img.getWidth() != area.getWidth() || L.img.getHeight() != area.getHeight())
        {
            L.img = juce::Image (juce::Image::ARGB, area.getWidth(), area.getHeight(), true, juce::SoftwareImageType());
            L.px.assign ((size_t) area.getWidth() * (size_t) area.getHeight(), 0u);
            L.im.w = area.getWidth(); L.im.h = area.getHeight(); L.im.px = L.px.data();
            L.key = 0;
        }
        if (key == 0 || key != L.key)
        {
        L.key = key;
        L.img.clear (L.img.getBounds());
        {
            juce::Graphics lg (L.img);
            lg.setOrigin (-area.getX(), -area.getY());
            fn (lg);
        }
        juce::Image::BitmapData bd (L.img, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < L.im.h; ++y)                                   // [audiopass] = getPixelColour (x, y).getARGB(),
        {                                                                  // without the per-pixel call
            const juce::uint8* sp = bd.getLinePointer (y);
            uint32_t* dp = L.px.data() + (size_t) y * (size_t) L.im.w;
            for (int x = 0; x < L.im.w; ++x, sp += bd.pixelStride)
                dp[x] = reinterpret_cast<const juce::PixelARGB*> (sp)->getUnpremultiplied().getInARGBMaskOrder();   // un-premultiplied (= Colour::getARGB)
        }
        gpu->dirty (gpu->ctx, &L.im);
        }
        draw_op_t o {}; o.kind = OP_IMAGE; o.im = &L.im; o.x = area.getX(); o.y = area.getY(); o.w = L.im.w; o.h = L.im.h; o.opacity = 100;
        gpu->emit (gpu->ctx, &o);
    }

    push::DockTap* dockTap = nullptr;                                  // [push2map] Shell: set while Push is on
    void frameStart() { grounds.clear(); if (dockTap != nullptr) dockTap->frameStart(); }                             // [assetsday] a new frame: no grounds yet
    // walk(emit, ctx) = a page's C walker, e.g. [&] (emit_fn e, void* c) { home_walk (&model, e, c); }
    template <typename Walk>
    void run (juce::Graphics& g, Walk&& walk)
    {
        if (tapOnly)
        {
            if (dockTap == nullptr) return;
            dockTap->begin(); walk (&JuceRenderer::tapEmit, this); dockTap->end();
            return;
        }
        graphics = &g;
        clip = g.getClipBounds();
       #if ! SP16_PLAT_STOCK
        // [fb612] an FbView frame: its boxes, when g is still the frame's own (same clip, screen origin)
        region = fb612::region() != nullptr && fb612::region()->getBounds() == clip ? fb612::region() : nullptr;
       #endif
        if (dockTap != nullptr) dockTap->begin();                       // [push2map]
        walk (&JuceRenderer::emit, this);
        if (dockTap != nullptr) dockTap->end();
        graphics = nullptr;
    }

private:
    static void tapEmit (void* self, const draw_op_t* o) { static_cast<JuceRenderer*> (self)->dockTap->feed (*o); }
    static void emit (void* self, const draw_op_t* o)
    {
        auto* me = static_cast<JuceRenderer*> (self);
        if (me->dockTap != nullptr) me->dockTap->feed (*o);              // [push2map] before any colour mapping
        {   // [assetsday] DAY palette and text contrast [noStock] always (our set only)
            if (me->gen != skin_generation()) { me->gen = skin_generation(); me->cache.clear(); me->grounds.clear(); }
            draw_op_t d = *o;
            if (skin_day() && (o->kind == OP_FILL || o->kind == OP_TEXT))   // [ownassets] THEME DAY: code colours -> light palette
                d.argb = skin_op_color (o->argb, o->kind == OP_TEXT);
            if (d.kind == OP_TEXT)
            {
                if (me->gpu != nullptr && ! me->textMayShow (d)) return;   // [optui] nothing of it in the damage: no colour, no layout
                uint32_t gnd = d.on;   // [day2] already in the set's colours (the walker maps it in DAY: mapping twice snapped e.g. the veiled LOADING badge to a dark blue)
                bool found = gnd != 0 || me->groundAt (d, gnd);
                d.dim = skin_text_dim (o->argb) ? 1 : 0;                 // [assetsmerge] disabled text stays visibly dim
                if (d.dim && ! found && skin_day()) { gnd = skin_op_color (0xff000000u, 0); found = true; }   // DAY: the screen ground
                if (found) d.argb = d.dim ? skin_text_contrast_dim (d.argb, gnd) : skin_text_contrast (d.argb, gnd);
            }
            else me->noteGround (d);
            me->draw (d);
        }
    }

    // [assetsday] what lies under a text: the fills and pictures drawn so far in this frame (across its runs; Shell's
    // frameStart() or a full-screen opaque fill starts over). The text's colour is checked against it
    // (skin_text_contrast). Searched from the newest op back, so a text usually stops at its own tile or badge.
    struct Ground { int x, y, w, h; uint32_t argb; const image_t* im; uint32_t tint; int opacity, sx, sy; };
    std::vector<Ground> grounds;
    mutable std::vector<int> near;                                      // [optui] groundAt
    unsigned gen = 0;
    // [optui] could this text put a pixel into the area being repainted? (gles.c clips a text with a box to that box, left
    // and right, and to 8 px around it; its glyphs lie within 2 x size above the baseline and 1 x size below.) A
    // box-less text may run anywhere to the side.
    bool textMayShow (const draw_op_t& o) const
    {
        if (o.text == nullptr || o.text[0] == 0) return false;
        int y0 = o.y - 2 * o.size - 8, y1 = o.y + o.size + 8;
        if (y1 <= clip.getY() || y0 >= clip.getBottom()) return false;
        int x0 = -100000, x1 = 100000;
        if (o.h > 0) { x0 = o.x; x1 = o.x + o.w; }
        if (x1 <= clip.getX() || x0 >= clip.getRight()) return false;
        if (gpu->hit != nullptr) return gpu->hit (gpu->ctx, juce::jmax (x0, 0), y0, juce::jmin (x1, SCREEN_W), y1);
        return true;
    }
    void noteGround (const draw_op_t& o)
    {
        if (o.kind == OP_IMAGE_XF || o.kind == OP_MESH || o.w <= 0 || o.h <= 0) return;   // [fxpic] a picture's labels read on the fill under it
        if (o.kind == OP_IMAGE && (o.im == nullptr || o.im->px == nullptr || o.im->w <= 0 || o.im->h <= 0)) return;
        if (o.kind == OP_FILL && (o.argb >> 24) == 0) return;
        if (o.kind == OP_FILL && (o.argb >> 24) == 255 && o.x <= 0 && o.y <= 0 && o.x + o.w >= SCREEN_W && o.y + o.h >= SCREEN_H) grounds.clear();
        if (grounds.size() >= 4096) grounds.erase (grounds.begin(), grounds.begin() + 2048);
        grounds.push_back ({ o.x, o.y, o.w, o.h, o.argb, o.kind == OP_IMAGE ? o.im : nullptr, o.tint, o.opacity, o.sx, o.sy });
    }
    // the ground of a text: sampled on a grid over where its glyphs likely go (5 across, 3 up its x-height); the colour
    // seen most often wins (as tools/assets_contrast.py measures: thin lines and edges do not count), a tie goes to
    // the one the text reads worst on. false = nothing solid known under it.
    bool groundAt (const draw_op_t& t, uint32_t& out) const
    {
        const int s = juce::jmax (4, t.size);
        const int len = t.text != nullptr ? (int) std::strlen (t.text) : 1;
        int tw = (int) ((float) len * (float) s * 0.55f * (float) juce::jmax (50, t.xscale) / 100.0f);
        if (t.w > 0) tw = juce::jmin (tw, t.w);
        tw = juce::jmax (2, tw);
        const int x0 = t.align == 1 ? t.x + t.w / 2 - tw / 2 : t.align == 2 ? t.x + t.w - tw : t.x;
        uint32_t col[15]; int cnt[15], n = 0;
        // [optui] the fills and pictures that meet the box of the 15 points, front to back, down to the first solid fill that
        // holds all of them; each point then looks through these few instead of the whole frame's list
        const int bx0 = x0 + tw / 10, bx1 = x0 + (tw * 9) / 10, by0 = t.y - (s * 6) / 10, by1 = t.y - (s * 2) / 10;
        near.clear();
        for (int k = (int) grounds.size() - 1; k >= 0; --k)
        {
            const auto& gd = grounds[(size_t) k];
            if (gd.x > bx1 || gd.y > by1 || gd.x + gd.w <= bx0 || gd.y + gd.h <= by0) continue;
            near.push_back (k);
            if (gd.im == nullptr && (gd.argb >> 24) == 255 && gd.x <= bx0 && gd.y <= by0 && gd.x + gd.w > bx1 && gd.y + gd.h > by1) break;
        }
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 5; ++i)
            {
                uint32_t c;
                if (! pointGround (x0 + (tw * (2 * i + 1)) / 10, t.y - (s * (2 + 2 * j)) / 10, c)) continue;
                int k = 0;
                while (k < n && col[k] != c) ++k;
                if (k == n) { col[n] = c; cnt[n++] = 0; }
                ++cnt[k];
            }
        if (n == 0) return false;
        int best = 0;
        for (int k = 1; k < n; ++k)
            if (cnt[k] > cnt[best] || (cnt[k] == cnt[best] && skin_contrast (t.argb & 0xffffffu, col[k]) < skin_contrast (t.argb & 0xffffffu, col[best]))) best = k;
        out = col[best];
        return true;
    }
    bool pointGround (int px, int py, uint32_t& out) const
    {
        float acc[3] = { 0, 0, 0 }, keep = 1.0f;                        // front to back: colour so far, what still shows
        for (size_t q = 0; q < near.size() && keep > 0.02f; ++q)
        {
            const auto& gd = grounds[(size_t) near[q]];
            if (px < gd.x || py < gd.y || px >= gd.x + gd.w || py >= gd.y + gd.h) continue;
            uint32_t c = gd.argb;
            float a;
            if (gd.im != nullptr)
            {
                const int ix = (px - gd.x + gd.sx) % gd.im->w, iy = (py - gd.y + gd.sy) % gd.im->h;
                c = gd.im->px[iy * gd.im->w + ix];
                if (gd.tint)
                    c = (c & 0xff000000u) | (((c >> 16 & 255) * (gd.tint >> 16 & 255) + 127) / 255) << 16
                      | (((c >> 8 & 255) * (gd.tint >> 8 & 255) + 127) / 255) << 8 | (((c & 255) * (gd.tint & 255) + 127) / 255);
                a = (float) (c >> 24) / 255.0f * (float) gd.opacity / 100.0f;
            }
            else a = (float) (c >> 24) / 255.0f;
            if (a <= 0.0f) continue;
            acc[0] += keep * a * (float) (c >> 16 & 255); acc[1] += keep * a * (float) (c >> 8 & 255); acc[2] += keep * a * (float) (c & 255);
            keep *= 1.0f - a;
        }
        if (keep > 0.1f) return false;                                  // nothing solid under it in what we saw
        const float n = 1.0f - keep;
        out = 0xff000000u | (uint32_t) juce::jlimit (0.0f, 255.0f, acc[0] / n + 0.5f) << 16
                          | (uint32_t) juce::jlimit (0.0f, 255.0f, acc[1] / n + 0.5f) << 8 | (uint32_t) juce::jlimit (0.0f, 255.0f, acc[2] / n + 0.5f);
        return true;
    }

    void draw (const draw_op_t& o)
    {
        auto& g = *graphics;
       #ifdef SP16_UI_PROBE
        if (probe != nullptr) probe (o, typeface);                       // [uisweep] Mac harness: every op seen
       #endif
        const juce::Rectangle<int> r (o.x, o.y, o.w, o.h);
       #if SP16_PLAT_STOCK
        if (o.kind != OP_TEXT && ! clip.intersects (r)) return;          // outside the area being repainted
       #else
        if (gpu == nullptr && ! visible (o, r)) return;                  // [fb612] outside the area being repainted
        if (gpu != nullptr && o.kind != OP_TEXT && ! clip.intersects (r)) return;
       #endif
        if (gpu != nullptr) { gpu->emit (gpu->ctx, &o); return; }        // [gpu]

        switch (o.kind)
        {
            case OP_FILL:
                g.setColour (juce::Colour (o.argb));
                g.fillRect (r);
                break;

            case OP_IMAGE:
            {
                const auto& img = imageFor (o.im, o.tint);
                g.setOpacity ((float) o.opacity / 100.0f);
                if (o.zoom > 1)                                             // [plaits-screen] nearest neighbour
                {
                    juce::Graphics::ScopedSaveState ss (g);
                    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                    g.drawImageTransformed (img, juce::AffineTransform::scale ((float) o.zoom).translated ((float) o.x, (float) o.y));
                }
                else if (o.sx != 0 || o.sy != 0)                            // [optui] a piece of it
                {
                    g.setFillType (juce::FillType (img, juce::AffineTransform::translation ((float) (o.x - o.sx), (float) (o.y - o.sy))));
                    g.fillRect (r);
                }
                else if (o.w == o.im->w && o.h == o.im->h)
                    g.drawImageAt (img, o.x, o.y);
                else
                {
                    g.setFillType (juce::FillType (img, juce::AffineTransform::translation ((float) o.x, (float) o.y)));
                    g.fillRect (r);
                }
                g.setOpacity (1.0f);
                break;
            }

            case OP_MESH:                                                   // [fxpic] no GPU: into a picture of its own (it covers its box)
            {
                if (o.mesh == nullptr || o.w <= 0 || o.h <= 0) break;
                canvas_t* c = canvas_new (o.w, o.h);
                if (c == nullptr) break;
                gfx_mesh (c, o.mesh, (float) -o.x, (float) -o.y);
                juce::Image img (juce::Image::RGB, o.w, o.h, false);
                {
                    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
                    for (int y = 0; y < o.h; ++y)
                        for (int x = 0; x < o.w; ++x) bd.setPixelColour (x, y, juce::Colour (0xff000000u | c->px[y * o.w + x]));
                }
                std::free (c->px); std::free (c);
                g.drawImageAt (img, o.x, o.y);
                break;
            }

            case OP_IMAGE_XF:                                               // [merge] turned / pie-masked picture
            {
                const auto& img = imageFor (o.im, o.tint);
                juce::Graphics::ScopedSaveState ss (g);
                if (o.arc_to > o.arc_from)
                {
                    const float rr = (float) (o.im->w + o.im->h) * 2.0f;
                    juce::Path pie;
                    pie.addPieSegment (o.px - rr, o.py - rr, rr * 2.0f, rr * 2.0f,
                                       juce::degreesToRadians (o.arc_from), juce::degreesToRadians (o.arc_to), 0.0f);
                    g.reduceClipRegion (pie);
                }
                g.setOpacity ((float) o.opacity / 100.0f);
                g.drawImageTransformed (img, juce::AffineTransform::translation ((float) o.x, (float) o.y)
                                                 .rotated (juce::degreesToRadians (o.angle), o.px, o.py));
                break;
            }

            case OP_TEXT:
            {
                if (typeface == nullptr) break;
                // [miditracks] no kerning, as stock: decker.ttf's 'kern' table pulls "H." by -405 units, so HarfBuzz
                // (the unit) drew "MIDI CH.1" with the dot hidden in the H (emulator); stock spaces glyphs by advance
                const juce::Font font (juce::FontOptions (typeface).withPointHeight ((float) o.size)
                                                                   .withHorizontalScale ((float) o.xscale / 100.0f)
                                                                   .withFeatureDisabled ("kern"));
                g.setFont (font);
                g.setColour (juce::Colour (o.argb));
                auto text = juce::String::fromUTF8 (o.text);
                if (o.ellipsis && juce::GlyphArrangement::getStringWidth (font, text) > (float) o.w)
                {                                                           // shorten to fit, ending in "..."
                    auto t = text;
                    while (t.isNotEmpty() && juce::GlyphArrangement::getStringWidth (font, t + "...") > (float) o.w)
                        t = t.dropLastCharacters (1);
                    text = t + "...";
                }
                const auto j = o.align == 1 ? juce::Justification::horizontallyCentred
                             : o.align == 2 ? juce::Justification::right : juce::Justification::left;
                const int x = o.align == 1 ? o.x + o.w / 2 : o.align == 2 ? o.x + o.w : o.x;
                juce::Graphics::ScopedSaveState keep (g);
                if (o.clip_y > 0) g.reduceClipRegion (o.x, o.clip_y - 8, o.w, o.h + 16);   // clip left/right only (stock keeps descenders)
                if (text.containsAnyOf ("[]")) { bracketText (g, font, text, x, o.y, o.align, o.size); break; }   // [files]
                g.drawSingleLineText (text, x, o.y, j);
                break;
            }
        }
    }

    // [files] decker.ttf has no square brackets (its '[' is a paren shape, "Samples (INTERNAL)"); stock shows square
    // ones: drawn as a bar with top / bottom serifs (as src/text.c), the text runs around them by their own widths
    static void bracketText (juce::Graphics& g, const juce::Font& font, const juce::String& text, int x, int y, int align, int size)
    {
        const int sw = size >= 20 ? 2 : 1, sf = size / 5, adv = sw + sf + 3;
        juce::StringArray runs;
        float total = 0;
        for (int i = 0, s = 0; i <= text.length(); ++i)
            if (i == text.length() || text[i] == '[' || text[i] == ']')
            {
                const auto r = text.substring (s, i);
                runs.add (r); total += juce::GlyphArrangement::getStringWidth (font, r);
                if (i < text.length()) { runs.add (juce::String::charToString (text[i])); total += (float) adv; }
                s = i + 1;
            }
        float pen = align == 1 ? (float) x - total / 2 : align == 2 ? (float) x - total : (float) x;
        const float top = (float) y - font.getAscent() * 0.86f, bot = (float) y + font.getDescent() * 0.8f;
        for (auto& r : runs)
        {
            if (r == "[" || r == "]")
            {
                const float bx = r == "[" ? pen + 2 : pen + 1, xb = r == "[" ? bx : bx + (float) sf;
                g.fillRect (xb, top, (float) sw, bot - top);
                g.fillRect (bx, top, (float) (sw + sf), (float) sw);
                g.fillRect (bx, bot - (float) sw, (float) (sw + sf), (float) sw);
                pen += (float) adv;
                continue;
            }
            g.drawSingleLineText (r, juce::roundToInt (pen), y, juce::Justification::left);
            pen += juce::GlyphArrangement::getStringWidth (font, r);
        }
    }

    // Our PNG decoder's straight-alpha pixels -> a premultiplied juce::Image, tinted once, cached.
    const juce::Image& imageFor (const image_t* im, uint32_t tint)
    {
        const auto key = std::make_pair (im, tint);
        if (auto it = cache.find (key); it != cache.end()) return it->second;
        juce::Image img (juce::Image::ARGB, im->w, im->h, true);
        {
            juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < im->h; ++y)
                for (int x = 0; x < im->w; ++x)
                {
                    uint32_t p = im->px[y * im->w + x];
                    if (tint)
                    {
                        const uint32_t r = ((p >> 16 & 255) * (tint >> 16 & 255) + 127) / 255,
                                       gg = ((p >> 8 & 255) * (tint >> 8 & 255) + 127) / 255,
                                       b = ((p & 255) * (tint & 255) + 127) / 255;
                        p = (p & 0xff000000u) | r << 16 | gg << 8 | b;
                    }
                    bd.setPixelColour (x, y, juce::Colour (p));
                }
        }
        return cache.emplace (key, img).first->second;
    }

    juce::Typeface::Ptr typeface;
    juce::Graphics* graphics = nullptr;
    juce::Rectangle<int> clip;
   #if ! SP16_PLAT_STOCK
    const juce::RectangleList<int>* region = nullptr;                    // [fb612] the FbView frame's boxes (or none)
    // [fb612] could the op put a pixel inside the area being repainted? Text too now (it was always drawn: font set-up,
    // shaping and glyphs for every label on the page, also when only the meter changed), by a box that surely holds
    // it: up to 2 x size above the baseline, 1 x size below, and per byte the font's widest ASCII advance + 25 %
    // (2 x size for text with any non-ASCII byte: a fallback font may be wider). Turned / masked pictures keep the old
    // test (their pixels can leave o.x .. o.w).
    float advPerSize = 0.0f;                                             // widest ASCII advance / size (0 = not known yet)
    bool visible (const draw_op_t& o, juce::Rectangle<int> r)
    {
        if (o.kind == OP_TEXT)
        {
            if (o.text == nullptr || o.size <= 0 || typeface == nullptr) return true;
            if (advPerSize <= 0.0f)
            {
                const juce::Font f (juce::FontOptions (typeface).withPointHeight (100.0f).withFeatureDisabled ("kern"));
                float mx = 0.0f;
                for (int c = 32; c < 127; ++c) mx = juce::jmax (mx, juce::GlyphArrangement::getStringWidth (f, juce::String::charToString ((juce::juce_wchar) c)));
                advPerSize = juce::jlimit (0.3f, 2.0f, mx / 100.0f * 1.25f);
            }
            int len = 0; bool ascii = true;
            for (const char* p = o.text; *p; ++p, ++len) if ((unsigned char) *p >= 0x80) ascii = false;
            const float per = ascii ? advPerSize : 2.0f;
            const int xs = juce::jmax (100, (int) o.xscale);
            const int ext = (int) juce::jmin (100000.0f, (float) len * per * (float) o.size * (float) xs / 100.0f) + 8;
            const int top = o.y - 2 * o.size - 8, h = 3 * o.size + 16;
            const int ax = o.align == 1 ? o.x + o.w / 2 - ext / 2 - 8 : o.align == 2 ? o.x + o.w - ext : o.x - 8;
            r = juce::Rectangle<int> (ax, top, ext + 16, h);
            // shortened to fit (ellipsis) or clipped to its box (clip_y): never wider than o.x .. o.x + o.w
            if ((o.ellipsis || o.clip_y > 0) && o.w > 0) r = r.getIntersection (juce::Rectangle<int> (o.x - 8, top, o.w + 16, h));
        }
        if (! clip.intersects (r)) return false;
        if (region != nullptr && o.kind != OP_IMAGE_XF && ! region->intersectsRectangle (r)) return false;
        return true;
    }
   #endif
    std::map<std::pair<const image_t*, uint32_t>, juce::Image> cache;
    const GpuSink* gpu = nullptr;                                         // [gpu]
    struct Layer { juce::Image img; std::vector<uint32_t> px; image_t im {}; uint64_t key = 0; };   // [audiopass] key
    std::map<int, Layer> layers;                                          // [gpu]
};

