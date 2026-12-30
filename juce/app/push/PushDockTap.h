// [push2map] The ONE source of truth for "what the 6 dock knobs of the shown SP-16 page are": the dock exactly as the
// page draws it on the SP-16 screen. Every dock in the app is drawn by the same few C walkers (trackmenu_walk_dock,
// home.c walk_dock, midi_walk_dock, fxpage.c walk_dock) plus dock_text_label: value text at y 450 in the 87 px cells
// x = 11 150 288 426 564 702, labels at y 424 (text) or as 75x9 label pictures at y 415, gauges as 3 px fills at y 454,
// the dock ground = the 800x76 picture at 0,404. The renderer hands every draw op to feed() before it draws it, so
// the Push DEVICE display shows the same labels and values as the SP-16 dock, and Push encoder k turns the same SP-16
// knob k (Panel::encoder -> enc_delta[k] -> the page's own encoders()): label, value and action come from the page.
// Plain C++ (draw_op_t from src/sp16.h); the picture -> text table is PushLabelPics.h.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include "PushHost.h"
#include "PushLabelPics.h"
extern "C" {
#include "../../../src/sp16.h"
}

namespace push
{
class DockTap
{
public:
    using PicName = const char* (*) (const image_t*);
    static constexpr int kCx[6] = { 11, 150, 288, 426, 564, 702 };
    static constexpr int kValueY = 450, kLabelY = 424, kLabelPicY = 415, kGaugeY = 454, kGroundY = 404;
    static constexpr uint32_t kDimValue = 0xff3b4140u, kRedLabel = 0xffb53839u, kGreyLabel = 0xff5a6973u;

    PicName picName = nullptr;                        // skin_picture_name on the unit / Mac app; tests pass their own
    unsigned generation = 0;                          // changes whenever the committed dock changes (Push redraws)

    // A frame (Shell::paintContent -> JuceRenderer::frameStart) = one or more renderer runs (a page may draw its dock
    // values in one walk and some labels in the next): frameStart, then per run begin / feed every op / end. Each end
    // commits what the frame has drawn so far, but only when the frame drew the dock ground (the whole dock): a clipped
    // repaint that redraws one cell or bar never replaces the dock with a partial one.
    void frameStart() { cur = Cells {}; seen = false; }
    void begin() {}
    void feed (const draw_op_t& o)
    {
        if (o.y < 391 || o.y > 480) return;            // cheap: everything above the dock leaves at once
        if (o.kind == OP_IMAGE && o.x == 0 && o.y == kGroundY && o.w == 800) { seen = true; return; }
        const int c = column (o);
        if (c < 0) return;
        auto& k = cur.k[c];
        if (o.kind == OP_TEXT && o.text != nullptr)
        {
            if (o.y == kValueY && o.w == 87 && o.x == kCx[c])
            {
                std::snprintf (k.value, sizeof k.value, "%s", o.text);
                k.dimValue = o.argb == kDimValue;
            }
            else if (o.y >= kLabelPicY && o.y <= kLabelY + 2 && o.size <= 14)
            {   // dock_text_label (x CX - 6, w 99) and the Labels helpers (x CX + 6, w 75): baseline 424
                std::snprintf (k.label, sizeof k.label, "%s", o.text);
                k.lockable = o.argb == kRedLabel;
                k.dimLabel = o.argb != kRedLabel && o.argb != kGreyLabel;
            }
            return;
        }
        if (o.kind == OP_IMAGE && o.im != nullptr && o.y >= kLabelPicY - 2 && o.y <= kLabelPicY + 2 && o.h <= 13 && o.w <= 110)
        {
            const char* n = picName != nullptr ? picName (o.im) : nullptr;
            if (n == nullptr) return;
            const char* t = labelOf (n);
            if (t == nullptr) return;
            std::snprintf (k.label, sizeof k.label, "%s", t);
            k.dimLabel = o.opacity > 0 && o.opacity < 60;
            return;
        }
        if (o.kind == OP_FILL && o.y == kGaugeY && o.h == 3)
        {
            const int gx = kCx[c] + 9;
            if (o.w == 71 && o.x == gx && ! k.gaugeBase) { k.gaugeBase = true; return; }
            if (! k.gaugeBase || k.ticks >= 2) return;
            if (o.w == 1 && (o.x == kCx[c] + 8 || o.x == kCx[c] + 80)) { ++k.ticks; return; }
            if (o.w == 1 && o.x == gx + 35) { k.bipolar = true; return; }
            k.fx = o.x; k.fw = o.w; k.hasFill = true;
        }
    }
    void end()
    {
        if (! seen) return;
        if (! same (cur, last)) { last = cur; ++generation; }
        haveDock = true;
    }
    // the shown page changed: its dock is unknown until it draws (a page without a dock leaves "no dock")
    void clear() { if (haveDock) { last = Cells {}; haveDock = false; ++generation; } }
    bool has() const { return haveDock; }

    // the committed dock as push::Dock (names, values, gauges); false = the shown page draws no dock
    bool dock (Dock& d) const
    {
        if (! haveDock) return false;
        for (int i = 0; i < 6; ++i)
        {
            const auto& k = last.k[i];
            std::snprintf (d.name[i], sizeof d.name[i], "%s", k.label);
            std::snprintf (d.value[i], sizeof d.value[i], "%s", k.value);
            d.dim[i] = k.dimValue || k.dimLabel;
            d.lock[i] = false;
            d.centred[i] = k.bipolar;
            d.pos[i] = -1;
            if (k.gaugeBase)
            {
                const int gx = kCx[i] + 9, mid = gx + 35;
                int p;
                if (k.bipolar) p = ! k.hasFill ? 500 : k.fx < mid ? (k.fx - gx) * 1000 / 71 : (k.fx + k.fw - gx) * 1000 / 71;
                else p = k.hasFill ? k.fw * 1000 / 71 : 0;
                d.pos[i] = p < 0 ? 0 : p > 1000 ? 1000 : p;
            }
        }
        return true;
    }
    // label / value of knob k (0..5) as the SP-16 dock shows them now ("" = none)
    const char* label (int k) const { return haveDock && k >= 0 && k < 6 ? last.k[k].label : ""; }
    const char* value (int k) const { return haveDock && k >= 0 && k < 6 ? last.k[k].value : ""; }

    static const char* labelOf (const char* pic)
    {
        for (const auto& l : kLabelPics) if (std::strcmp (l.pic, pic) == 0) return l.text;
        return nullptr;
    }
private:
    struct Cell
    {
        char label[24] {};
        char value[16] {};
        bool dimValue = false, dimLabel = false, lockable = false, gaugeBase = false, bipolar = false, hasFill = false;
        int fx = 0, fw = 0, ticks = 0;
    };
    struct Cells { Cell k[6] {}; };
    Cells cur {}, last {};
    bool seen = false, haveDock = false;
    static int column (const draw_op_t& o)
    {
        const int cx = o.x + o.w / 2;
        for (int i = 0; i < 6; ++i) if (cx >= kCx[i] - 6 && cx <= kCx[i] + 93) return i;
        return -1;
    }
    static bool same (const Cells& a, const Cells& b)
    {
        for (int i = 0; i < 6; ++i)
        {
            const auto& x = a.k[i]; const auto& y = b.k[i];
            if (std::strcmp (x.label, y.label) || std::strcmp (x.value, y.value) || x.dimValue != y.dimValue || x.dimLabel != y.dimLabel
                || x.gaugeBase != y.gaugeBase || x.bipolar != y.bipolar || x.hasFill != y.hasFill || x.fx != y.fx || x.fw != y.fw) return false;
        }
        return true;
    }
};
} // namespace push
