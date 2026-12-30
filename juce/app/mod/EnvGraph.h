// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mod] The big A-H-D-S-R graph (JUCE paths). Deps kept minimal so tools/envgraph_render.cpp can draw it on the Mac.
#pragma once
#include <JuceHeader.h>
#include "../Voice.h"
extern "C" uint32_t skin_color (int id);

// ---- the big A-H-D-S-R graph (our version of stock's AMP ENVELOPE graph page, AmpEnvelopeView; tap the selected AMP
// block on the AMP ENVELOPE page). Drawn with JUCE paths (anti-aliased) in stock's colours: the envelope area c131
// fill, the track-red line, the stage nodes. Time axis index-linear like stock's graph (ATTACK 20 %, HOLD 35 % (INF
// runs to the edge), DECAY 45 %, RELEASE 25 % of the width per full value; 1.63 used 0.5 w for DECAY on the page).
// DECAY as the engine plays it (option C, the default, ModCore.h): after the attack ONE curve over hold + release =
// the release fade x the decay curve (-60 dB toward SUSTAIN^2 over the DECAY width), one path point per pixel.
// The D/S node drags: right = longer DECAY, down = lower SUSTAIN (1.63 dc_mouse).
namespace modui
{
struct EnvGraph
{
    juce::Rectangle<float> area { 40.0f, 150.0f, 720.0f, 200.0f };
    float xa = 0, xh = 0, xd = 0, xr = 0, ys = 0;              // attack end, hold end, D/S node x, release end, sustain y

    void layout (const vc::VoiceParams& v)
    {
        const float W = area.getWidth();
        xa = area.getX() + W * 0.20f * v.attack / 127.0f;
        xh = v.hold >= 127 ? area.getRight() - W * 0.25f * v.release / 127.0f - 8.0f : xa + W * 0.35f * v.hold / 127.0f;
        xr = v.hold >= 127 || v.release >= 127 ? area.getRight() : std::max (xh + W * 0.25f * v.release / 127.0f, xh + 1.0f);
        if (v.release >= 127 && v.hold < 127) xh = std::min (xh, area.getRight() - 8.0f);   // [unitfix2] RELEASE INF
        const float s = v.mod.sustain / 127.0f;
        xd = xa + W * 0.45f * v.mod.decay / 127.0f;
        ys = v.mod.decay ? area.getBottom() - area.getHeight() * s * s : area.getY();
    }
    float levelAt (const vc::VoiceParams& v, float x) const          // the DECAY multiplier, 0..1, from the attack's end
    {
        if (v.mod.decay == 0 || x <= xa) return 1.0f;
        const float s = v.mod.sustain / 127.0f, sl = s * s, wd = area.getWidth() * 0.45f * v.mod.decay / 127.0f;
        return sl + (1.0f - sl) * std::pow (0.001f, (x - xa) / wd);
    }
    float curveAt (const vc::VoiceParams& v, float x) const          // the whole level after the attack (option C)
    {
        float fade = (v.hold >= 127 || v.release >= 127 || x <= xh) ? 1.0f : juce::jlimit (0.0f, 1.0f, 1.0f - (x - xh) / (xr - xh));
        if (v.releaseCurve) fade = fade * fade * fade;                  // [touch2] SETTING Release Curve (stock x^3)
        return levelAt (v, x) * fade;
    }
    // [audiopass] everything paint() draws depends on (JuceRenderer::layer re-uses the picture while it holds)
    uint64_t key (const vc::VoiceParams& v, juce::Colour line) const
    {
        const int64_t f[11] = { v.attack, v.hold, v.release, v.mod.sustain, v.mod.decay, v.attackCurve ? 1 : 0, v.releaseCurve ? 1 : 0,
                                active, (int64_t) line.getARGB(), (int64_t) skin_color (131), (int64_t) (area.getX() * 7 + area.getY() * 13 + area.getWidth() * 17 + area.getHeight() * 19) };
        uint64_t h = 1469598103934665603ull;
        for (auto x : f) h = (h ^ (uint64_t) x) * 1099511628211ull;
        return h ? h : 1;
    }
    void paint (juce::Graphics& g, const vc::VoiceParams& v, juce::Colour line)
    {
        layout (v);
        const float top = area.getY(), bot = area.getBottom();
        auto y = [&] (float lev) { return bot - (bot - top) * lev; };
        g.setColour (juce::Colour (0xf0000000)); g.fillRoundedRectangle (area.expanded (14.0f, 30.0f), 6.0f);
        g.setColour (juce::Colour (skin_color (131))); g.fillRect (area);
        g.setColour (juce::Colour (0xff2a2f33));                       // quarter grid
        for (int i = 1; i < 4; ++i) g.drawHorizontalLine ((int) (top + (bot - top) * i / 4.0f), area.getX(), area.getRight());
        juce::Path p;
        p.startNewSubPath (area.getX(), bot);
        if (v.attackCurve)                                              // [touch2] SETTING Attack Curve: 1-(1-x)^3
            for (float x = area.getX() + 1.0f; x < xa; x += 1.0f) { const float u = 1.0f - (x - area.getX()) / (xa - area.getX()); p.lineTo (x, y (1.0f - u * u * u)); }
        p.lineTo (xa, top);
        // [unitfix2] the unit painted this page in 38-44 ms a frame (run 3): one point per pixel (+ a pow() each) and
        // curved joins. Straight stages (no DECAY, linear release) need only their corners; curves get a point every
        // 3 px (the 2 px line hides the difference), mitered joins.
        if (v.mod.decay == 0 && ! v.releaseCurve) { if (xh > xa && xh < xr) p.lineTo (xh, y (curveAt (v, xh))); }
        else for (float x = xa + 3.0f; x < xr; x += 3.0f) p.lineTo (x, y (curveAt (v, x)));   // hold + release: one curve
        p.lineTo (xr, v.hold >= 127 || v.release >= 127 ? y (curveAt (v, xr)) : bot);   // [unitfix2] RELEASE INF: flat
        juce::Path fillP (p);
        fillP.lineTo (xr, bot);
        fillP.lineTo (area.getX(), bot); fillP.closeSubPath();
        g.setColour (line.withAlpha (0.18f)); g.fillPath (fillP);
        g.setColour (line); g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));   // [unitfix2]
        if (v.mod.decay)                                                // SUSTAIN level, dashed
        {
            const float dash[] = { 4.0f, 4.0f };
            g.setColour (juce::Colour (0xff5a6973u));
            g.drawDashedLine ({ { xa, ys }, { area.getRight(), ys } }, dash, 2, 1.0f);
        }
        float lastLabel = -100.0f;
        auto node = [&] (float x, float yy, const char* name, bool hot)
        {
            g.setColour (hot ? juce::Colours::white : line);
            g.fillEllipse (x - 4.0f, yy - 4.0f, 8.0f, 8.0f);
            if (hot) { g.setColour (juce::Colours::white.withAlpha (0.5f)); g.drawEllipse (x - 9.0f, yy - 9.0f, 18.0f, 18.0f, 1.5f); }
            g.setColour (juce::Colour (0xffb5bec6)); g.setFont (juce::FontOptions (13.0f));
            if (std::abs (x - lastLabel) < 14.0f) return;                        // coinciding nodes: one letter
            lastLabel = x;
            g.drawText (name, (int) x - 10, (int) top - 22, 20, 14, juce::Justification::centred);
        };
        node (xa, top, "A", active == NodeA);                           // [touch] the grabbed node is drawn hot
        if (v.hold < 127) node (xh, y (curveAt (v, xh)), "H", active == NodeH);
        if (v.hold < 127) node (xr, bot, "R", active == NodeR);
        const float dx = std::min (xd, xr);                             // the D/S node on the curve (to the release end)
        node (dx, v.mod.decay ? y (curveAt (v, dx)) : top, v.mod.decay ? "D" : "", true);   // DECAY OFF: node only (no "D" over "A")
        char b[16], c[48];
        mod::decayText (b, 16, v.mod.decay, false);
        std::snprintf (c, sizeof c, "DECAY %s   SUSTAIN %d", b, v.mod.sustain);
        g.setColour (juce::Colour (0xffb5bec6)); g.setFont (juce::FontOptions (14.0f));
        g.drawText (c, (int) area.getX(), (int) bot + 6, 400, 16, juce::Justification::left);
    }
    // D/S node: grab (down near it), then drag; returns new decay / sustain
    bool grab (const vc::VoiceParams& v, int x, int y)
    {
        layout (v);
        const float nx = v.mod.decay ? std::min (xd, xr) : xa;              // where paint() drew the node
        const float ny = v.mod.decay ? area.getBottom() - area.getHeight() * curveAt (v, nx) : area.getY();
        return (x - nx) * (x - nx) + (y - ny) * (y - ny) <= 20.0f * 20.0f;
    }

    // [touch] A / H / R nodes, stock's AMP ENVELOPE gestures (AmpEnvelopeViewController Handler_2/3/4, TOUCH_AUDIT B3):
    // down within 20 px of a drawn node grabs it and keeps the finger's offset from it; the drag moves it along x only
    // (stock ignores y). Our geometry stays index-linear (layout()), so the value is layout()'s inverse.
    enum Node { NodeNone = -1, NodeA = 0, NodeH = 1, NodeR = 2 };
    int active = NodeNone;                                              // the node being dragged (drawn hot)
    float grabOffset = 0;
    int grabNode (const vc::VoiceParams& v, int x, int y)
    {
        layout (v);
        const float top = area.getY(), bot = area.getBottom();
        struct P { int n; float x, y; } pts[3] = { { NodeA, xa, top }, { NodeH, xh, bot - (bot - top) * curveAt (v, xh) }, { NodeR, xr, bot } };
        int best = NodeNone; float bd = 20.0f * 20.0f + 1.0f;
        for (auto& p : pts)
        {
            if (p.n != NodeA && v.hold >= 127) continue;                    // INF: H / R are not drawn
            const float d = (x - p.x) * (x - p.x) + (y - p.y) * (y - p.y);
            if (d < bd) { bd = d; best = p.n; grabOffset = x - p.x; }
        }
        // HOLD INF (stock's default) draws a flat top to the right edge with no H / R node: a touch on that top line
        // right of A grabs H as if it sat where HOLD 127 would be, so dragging left brings HOLD back from INF
        if (best == NodeNone && v.hold >= 127 && std::abs (y - top) <= 20.0f && x > xa + 20.0f && x <= area.getRight() + 10.0f)
        {
            best = NodeH;
            grabOffset = x - (xa + area.getWidth() * 0.35f);
        }
        return best;
    }
    // the index (0..127) node n gets when its x is moved to finger x (minus the grab offset)
    int dragNode (const vc::VoiceParams& v, int n, int x)
    {
        layout (v);
        const float W = area.getWidth(), nx = (float) x - grabOffset;
        auto idx = [] (float f) { return juce::jlimit (0, 127, (int) std::lround (f * 127.0f)); };
        if (n == NodeA) return idx ((nx - area.getX()) / (W * 0.20f));
        if (n == NodeH) return idx ((nx - xa) / (W * 0.35f));
        return idx ((nx - xh) / (W * 0.25f));
    }
    void dragTo (int x, int y, int& decay, int& sustain) const
    {
        decay = mod::clamp127 ((int) std::lround ((x - xa) * 127.0f / (area.getWidth() * 0.45f)));
        const float lev = juce::jlimit (0.0f, 1.0f, (area.getBottom() - (float) y) / area.getHeight());
        sustain = mod::clamp127 ((int) std::lround (std::sqrt (lev) * 127.0f));
    }
};
}
