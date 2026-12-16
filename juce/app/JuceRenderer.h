// JUCE back end for the shared C draw operations (src/sp16.h draw_op_t): fills, skin pictures (tiled, tinted,
// cached as premultiplied juce::Images) and text in the unit's own font.
#pragma once
#include <JuceHeader.h>
#include <map>
extern "C" {
#include "../../src/sp16.h"
#include "../../src/theme.h"     // [theme]
}

class JuceRenderer
{
public:
    explicit JuceRenderer (juce::Typeface::Ptr tf) : typeface (std::move (tf)) {}

    // [gpu] GPU mode (GpuView.h): the ops go to the GPU back end instead of the Graphics (which then only gives the
    // clip); dirty() = a layer picture's pixels changed. nullptr = draw with JUCE as before.
    struct GpuSink { emit_fn emit; void* ctx; void (*dirty) (void* ctx, const image_t* im); };
    void setGpu (const GpuSink* s) { gpu = s; }
    // [wavelook] a picture's pixels changed in place (a waveform strip): drop its cached copies / re-upload it
    void imageChanged (const image_t* im)
    {
        for (auto it = cache.begin(); it != cache.end();) it = it->first.first == im ? cache.erase (it) : std::next (it);
        if (gpu != nullptr && gpu->dirty != nullptr) gpu->dirty (gpu->ctx, im);
    }
    bool gpuMode() const { return gpu != nullptr; }
   #ifdef SP16_UI_PROBE
    static inline void (*probe) (const draw_op_t&, const juce::Typeface::Ptr&) = nullptr;   // [uisweep] tools/uisweep_test
   #endif
    // [gpu] the few draws that are not ops: a plain fill (a list of rects), and a JUCE-drawn layer (paths: EnvGraph)
    void fill (juce::Graphics& g, const juce::RectangleList<int>& rl, juce::Colour c)
    {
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

    // walk(emit, ctx) = a page's C walker, e.g. [&] (emit_fn e, void* c) { home_walk (&model, e, c); }
    template <typename Walk>
    void run (juce::Graphics& g, Walk&& walk)
    {
        graphics = &g;
        clip = g.getClipBounds();
        walk (&JuceRenderer::emit, this);
        graphics = nullptr;
    }

private:
    static void emit (void* self, const draw_op_t* o) { static_cast<JuceRenderer*> (self)->draw (*o); }

    void draw (const draw_op_t& o)
    {
        auto& g = *graphics;
       #ifdef SP16_UI_PROBE
        if (probe != nullptr) probe (o, typeface);                       // [uisweep] Mac harness: every op seen
       #endif
        const juce::Rectangle<int> r (o.x, o.y, o.w, o.h);
        if (o.kind != OP_TEXT && ! clip.intersects (r)) return;          // outside the area being repainted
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
                if (o.w == o.im->w && o.h == o.im->h)
                    g.drawImageAt (img, o.x, o.y);
                else
                {
                    g.setFillType (juce::FillType (img, juce::AffineTransform::translation ((float) o.x, (float) o.y)));
                    g.fillRect (r);
                }
                g.setOpacity (1.0f);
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
    std::map<std::pair<const image_t*, uint32_t>, juce::Image> cache;
    const GpuSink* gpu = nullptr;                                         // [gpu]
    struct Layer { juce::Image img; std::vector<uint32_t> px; image_t im {}; uint64_t key = 0; };   // [audiopass] key
    std::map<int, Layer> layers;                                          // [gpu]
};

