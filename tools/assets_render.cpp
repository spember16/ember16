// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [ownassets] Renders EMBER16's own pictures: SVG (JUCE's SVG parser, the same rasteriser as the app's JUCE path) and
// text in our font, one PNG per job. Driven by tools/assets_build.py, which writes the job list from assets/.
//   usage: assets_render <jobs.json> <font.ttf>
// jobs.json: [ { "out": "<png path>", "w": 50, "h": 32, "svg": "<svg ...>" (optional),
//                "texts": [ { "s": "BPM", "cap": 7 | "size": 10, "x": 32, "base": 9, "align": 0|1|2,
//                             "color": "#rrggbb" | "#aarrggbb", "xscale": 100, "fit": 1 } ],
//                "crops": [ { "out": "<png>", "x": 0, "y": 0, "w": 16, "h": 16 } ] (optional: pieces cut from the picture) } ]
// "fit" = narrow the text (horizontal scale) until it fits the picture width, 1 px margin each side.
// "cap" = the wanted height of a capital H in pixels (the size is found from it); "size" = JUCE point height as the app
// draws text (OP_TEXT). No kerning, as the app (JuceRenderer.h). Our own code.
#include <JuceHeader.h>
#include <cmath>
#include <cstdio>

static juce::Colour colourOf (const juce::String& s)
{
    auto h = s.trimCharactersAtStart ("#");
    if (h.length() == 6) h = "ff" + h;
    return juce::Colour ((juce::uint32) h.getHexValue64());
}

static float capOfPoint (const juce::Typeface::Ptr& tf, float pt)
{
    const juce::Font f (juce::FontOptions (tf).withPointHeight (pt));
    juce::GlyphArrangement ga;
    ga.addLineOfText (f, "H", 0.0f, 0.0f);
    juce::Path p;
    ga.createPath (p);                                // ink of the H, not its line box
    return p.getBounds().getHeight();
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 3) { std::printf ("usage: assets_render <jobs.json> <font.ttf>\n"); return 2; }
    juce::MemoryBlock mb;
    if (! juce::File (argv[2]).loadFileAsData (mb)) { std::printf ("no font %s\n", argv[2]); return 2; }
    auto tf = juce::Typeface::createSystemTypefaceFor (mb.getData(), mb.getSize());
    const float capPerPt = capOfPoint (tf, 100.0f) / 100.0f;
    const auto jobs = juce::JSON::parse (juce::File (argv[1]));
    if (! jobs.isArray()) { std::printf ("bad job list %s\n", argv[1]); return 2; }
    int done = 0, bad = 0;
    for (const auto& j : *jobs.getArray())
    {
        const int w = j["w"], h = j["h"];
        const juce::String out = j["out"].toString();
        if (w <= 0 || h <= 0 || (out.isEmpty() && j["crops"].getArray() == nullptr)) { ++bad; continue; }
        juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        {
            juce::Graphics g (img);
            const auto svg = j["svg"].toString();
            if (svg.isNotEmpty())
            {
                auto d = juce::Drawable::createFromSVGString (svg);
                if (d == nullptr) { std::printf ("bad svg for %s\n", out.toRawUTF8()); ++bad; continue; }
                d->draw (g, 1.0f);                    // our SVGs are drawn at 1 unit = 1 pixel (viewBox = picture size)
            }
            if (const auto* texts = j["texts"].getArray())
                for (const auto& t : *texts)
                {
                    float pt = (float) (double) t["size"];
                    if (t.hasProperty ("cap")) pt = (float) (double) t["cap"] / capPerPt;
                    float xs = t.hasProperty ("xscale") ? (float) (double) t["xscale"] / 100.0f : 1.0f;
                    const auto str = t["s"].toString();
                    if ((int) t["fit"] != 0)
                    {
                        const juce::Font f1 (juce::FontOptions (tf).withPointHeight (pt).withHorizontalScale (xs).withFeatureDisabled ("kern"));
                        const float sw = juce::GlyphArrangement::getStringWidth (f1, str), room = (float) w - 2.0f;
                        if (sw > room && sw > 0) xs *= room / sw;
                    }
                    const juce::Font font (juce::FontOptions (tf).withPointHeight (pt).withHorizontalScale (xs).withFeatureDisabled ("kern"));
                    g.setFont (font);
                    g.setColour (colourOf (t["color"].toString()));
                    const int align = t["align"];
                    const auto jj = align == 1 ? juce::Justification::horizontallyCentred
                                  : align == 2 ? juce::Justification::right : juce::Justification::left;
                    int x = (int) t["x"];
                    if ((int) t["fit"] != 0)                  // keep a fitted run inside the picture
                    {
                        const float sw = juce::GlyphArrangement::getStringWidth (font, str);
                        const float l = align == 1 ? (float) x - sw / 2 : align == 2 ? (float) x - sw : (float) x;
                        if (l < 1.0f) x += (int) std::ceil (1.0f - l);
                        if (l + sw > (float) w - 1.0f) x -= (int) std::ceil (l + sw - ((float) w - 1.0f));
                    }
                    g.drawSingleLineText (str, x, (int) t["base"], jj);
                }
        }
        auto save = [&] (const juce::String& path, const juce::Image& im)
        {
            juce::File f (path);
            f.getParentDirectory().createDirectory();
            f.deleteFile();
            juce::FileOutputStream os (f);
            if (! os.openedOk() || ! juce::PNGImageFormat().writeImageToStream (im, os)) { ++bad; return; }
            ++done;
        };
        if (const auto* crops = j["crops"].getArray())
            for (const auto& c : *crops)
                save (c["out"].toString(), img.getClippedImage ({ (int) c["x"], (int) c["y"], (int) c["w"], (int) c["h"] }).createCopy());
        else
            save (out, img);
    }
    std::printf ("assets_render: %d pictures, %d failed\n", done, bad);
    return bad ? 1 : 0;
}
