// [plugintrack] The PLUGIN page (ours, docs/PLUGINS.md): HOME > TRACK MENU on a PLUGIN track ([plugintype] a second tap
// on SCREEN / KNOBS; the PLUGIN FX row = its PLUGIN FX), or SHIFT + an FX tile on any track (its PLUGIN FX).
//   * the TRACK MENU header (back icon, TRACK TYPE box), then the plug-in's own 780 x 285 screen (org.sixteen.screen/2,
//     else /1) at 10,106 - or, without a screen, a stock-look list of the page's six parameters;
//   * the dock: six knobs = the plug-in's remote-controls page (slots 1-6; SHIFT: knobs 5 / 6 = slots 7 / 8), or our
//     pager over its parameters (6 a page) when it has none; SHIFT + selector = the next / previous page; the plug-in
//     can suggest a page (a tab tap on its screen);
//   * the selector turn / push and the touches inside the canvas go to the plug-in's screen; SHIFT + selector push =
//     SELECT PLUGIN (also: TRACK TYPE > PLUGIN). Pads play tracks as everywhere (SCALE mode: notes 60 + pad).
// Drawing: the canvas is one picture (image_t, the plug-in's own 0xAARRGGBB pixels): JUCE mode copies its dirty rects
// into a juce::Image; GPU mode emits it as an OP_IMAGE whose texture is re-uploaded when it changed (imageChanged).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "TrackShared.h"
#include "TrackTypePages.h"
#include "../plugin/PluginRack.h"
extern "C" {
#include "../../../src/miditrack.h"
}

class PluginPage final : public Page
{
public:
    using Page::Page;
    const char* title() const override { return "TRACK MENU > PLUGIN"; }
    static constexpr int kX = 10, kY = 106, kW = SIXTEEN_SCREEN_DEFAULT_WIDTH, kH = SIXTEEN_SCREEN_DEFAULT_HEIGHT;

    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        tracks::refreshTrackMenu (app);
        unbind();                                                           // a track change re-enters: close the old screen
        if (app.plugins != nullptr) app.plugins->beforeDown = [this] (plug::Instance* p) { if (p == bound) { unbind(); repaintAll(); } };
        track = app.model.selected;
        fx = tracks::pluginRequest().fx || ! app.tm.plugin_track;
        const bool sel = tracks::pluginRequest().select;
        tracks::pluginRequest() = {};
        px.assign ((size_t) kW * kH, 0xff000000u); img = juce::Image();
        im = { kW, kH, px.data() };
        bound = nullptr;
        if (sel || inst() == nullptr) openSelect(); else bind();
        repaintAll();
    }
    void leave() override { unbind(); picker.close(); if (app.plugins != nullptr) app.plugins->beforeDown = nullptr; }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        ++plugui::paints();                                                 // [plugintype] LOADING was shown
        if (r.gpuMode() && gpuDirty) { r.imageChanged (&im); gpuDirty = false; }
        if (bound != nullptr && hasScreen() && ! fx && (thumbDue || (renders != thumbRenders && app.nowSec() - lastThumb >= 0.5)))
        {   // [plugintype] the hub's SCREEN thumbnail of this canvas (the renderer is told here: it caches by address)
            thumbRenders = renders;
            plugui::makeThumb (track, px.data(), kW, kH, plugui::gen (app, track, false));
            r.imageChanged (&plugui::thumb (track).im);
            thumbDue = false; lastThumb = app.nowSec();
        }
        r.run (g, [this] (emit_fn e, void* c)
        {
            fillRect (e, c, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
            trackmenu_walk_header (&app.tm, e, c);
            if (bound == nullptr || ! hasScreen()) walkGeneric (e, c);
            walkCaption (e, c);                                             // [uipolish] over the body
        });
        if (bound != nullptr && hasScreen())
        {
            if (r.gpuMode())
                r.run (g, [this] (emit_fn e, void* c) { draw_op_t o {}; o.kind = OP_IMAGE; o.im = &im; o.x = kX; o.y = kY; o.w = kW; o.h = kH; o.opacity = 100; e (c, &o); });
            else { syncImage(); g.drawImageAt (img, kX, kY); }
        }
        r.run (g, [this] (emit_fn e, void* c)
        {
            knobs.walkDock (e, c, knobs.tab (false));                       // [plugintype] PluginUi.h (the hub's / HOME's too)
            if (picker.open()) picker.walk (e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (picker.open())
        {
            if (! std::strcmp (n, "selector")) { pick (picker.list.m.pop_cursor); return true; }
            if (! std::strcmp (n, "back")) { picker.close(); if (inst() == nullptr) app.go (PageId::TrackMenu); else { bind(); repaintAll(); } return true; }
            return false;
        }
        if (! std::strcmp (n, "back")) { app.go (PageId::TrackMenu); return true; }
        if (! std::strcmp (n, "selector"))
        {
            if (app.held ("shift")) { openSelect(); return true; }
            if (auto* s2 = scr2()) { if (s2->selector_push != nullptr && s2->selector_push (bound->raw())) redraw = true; }
            else if (auto* s1 = scr1()) { if (s1->selector_push != nullptr && s1->selector_push (bound->raw())) redraw = true; }
            else openSelect();
            return true;
        }
        return false;
    }
    void encoders (const panel_state_t& ps) override
    {
        if (picker.open()) { if (const int d = ps.enc_delta[6]) { picker.list.turn (d); repaintAll(); } return; }
        if (bound == nullptr) return;
        if (const int d = ps.enc_delta[6])
        {
            if (app.held ("shift") || ! hasScreen()) { knobs.setPage (knobs.page + (d > 0 ? 1 : -1), app.held ("shift")); repaintAll(); }
            else if (auto* s2 = scr2()) { if (s2->selector_turn != nullptr && s2->selector_turn (bound->raw(), d)) redraw = true; }
            else if (auto* s1 = scr1()) { if (s1->selector_turn != nullptr && s1->selector_turn (bound->raw(), d)) redraw = true; }
        }
        if (knobs.turn (ps, app.held ("shift"))) dockDirty = true;          // [plugintype] PluginUi.h Knobs
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (picker.open()) return TouchTarget::list();
        if (inCanvas (x, y)) return {};                                     // Down: the plug-in gets down / move / up
        if (trackmenu_hit_back (x, y) || trackmenu_hit_tracktype (x, y)) return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        if (selectBox().contains (x, y)) return TouchTarget::button (selectBox());
        return {};
    }
    bool touch (int x, int y) override
    {
        if (picker.open())
        {
            const int r = picker.list.rowAt (x, y);
            if (r >= 0) pick (r); else if (r == -2) { picker.close(); if (inst() == nullptr) app.go (PageId::TrackMenu); else bind(); repaintAll(); }
            return true;
        }
        if (inCanvas (x, y)) { touching = true; lastX = x - kX; lastY = y - kY; sendTouch (SIXTEEN_TOUCH_DOWN); return true; }
        if (trackmenu_hit_back (x, y)) { app.go (PageId::TrackMenu); return true; }
        if (trackmenu_hit_tracktype (x, y)) { tracks::popRequest() = { tracks::PopRequest::TrackType, PageId::Plugin }; app.go (PageId::TrackPop); return true; }
        if (selectBox().contains (x, y)) { openSelect(); return true; }
        return false;
    }
    bool touchDrag (int x, int y) override
    {
        if (! touching) return false;
        lastX = juce::jlimit (0, kW - 1, x - kX); lastY = juce::jlimit (0, kH - 1, y - kY);
        sendTouch (SIXTEEN_TOUCH_MOVE);
        return true;
    }
    void touchUp() override { if (touching) { touching = false; sendTouch (SIXTEEN_TOUCH_UP); } }
    void listScroll (int dy) override { if (dragRows (listAcc, dy, picker.list.m.pop_top, picker.list.m.pop_n, 14)) repaintAll(); }

    void tick() override
    {
        if (app.model.selected != track) { enter(); return; }
        if (picker.open()) { if (picker.rescanned (app)) repaintAll(); return; }
        if (bound != inst()) { unbind(); if (inst() != nullptr) bind(); repaintAll(); return; }
        if (bound == nullptr) { if (++statusTicks % 40 == 0) repaint (bodyBox()); return; }
        if (knobs.poll (app.held ("shift"))) repaintAll();
        const double now = app.nowSec();
        if (hasScreen())
        {
            if (bound->redrawRequested()) redraw = true;
            const double gap = scr1() != nullptr ? 0.05 : 0.033;            // v1: polled at 20 fps; v2: on request, <= 30 fps
            if ((redraw || scr1() != nullptr) && now - lastRender >= gap) { renderScreen (false); lastRender = now; }
        }
        if (now - lastDock >= 0.1 || dockDirty) { lastDock = now; dockDirty = false; fillDock(); repaint ({ 0, 391, SCREEN_W, 89 }); if (! hasScreen()) repaint (bodyBox()); }
        if (! fx && hasScreen() && renders != thumbRenders && now - lastThumb >= 0.5) repaint ({ kX, kY, 1, 1 });   // [plugintype] thumbnail: in paint
    }
    bool focusList (focus::List&) override { return false; }

private:
    int track = 0, listAcc = 0;
    bool fx = false, touching = false, redraw = true, dockDirty = false, gpuDirty = false, opened = false, thumbDue = false;
    double lastThumb = 0.0;
    uint64_t thumbRenders = 0;                                              // [plugintype] canvas renders at the last thumbnail
    int lastX = 0, lastY = 0, statusTicks = 0;
    double lastRender = 0.0, lastDock = 0.0;
    plug::Instance* bound = nullptr;
    std::vector<uint32_t> px;
    image_t im {};
    juce::Image img;
    juce::Rectangle<int> imgDirty;
    plugui::Knobs knobs;                                                    // [plugintype] the dock (PluginUi.h)
    tt::PluginPicker picker;                                                // [plugintype] SELECT PLUGIN (TrackTypePages.h)

    plug::Instance* inst() const { return app.plugins == nullptr ? nullptr : fx ? app.plugins->effect (track) : app.plugins->instrument (track); }
    const sixteen_plugin_screen_t* scr2() const { return bound != nullptr ? bound->screenV2() : nullptr; }
    const sixteen_plugin_screen_v1_t* scr1() const { return bound != nullptr && bound->screenV2() == nullptr ? bound->screenV1() : nullptr; }
    bool hasScreen() const { return scr2() != nullptr || scr1() != nullptr; }
    static bool inCanvas (int x, int y) { return x >= kX && x < kX + kW && y >= kY && y < kY + kH; }
    static juce::Rectangle<int> bodyBox() { return { kX, kY, kW, kH }; }
    juce::Rectangle<int> selectBox() const { return bound != nullptr && hasScreen() ? juce::Rectangle<int>() : juce::Rectangle<int> (600, 112, 180, 40); }
    static void fillRect (emit_fn e, void* c, int x, int y, int w, int h, uint32_t argb)
    {
        draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; e (c, &o);
    }
    static void text (emit_fn e, void* c, const juce::String& s, int x, int base, int w, int size, uint32_t argb, int align = 0)
    {
        draw_op_t o {}; o.kind = OP_TEXT; o.text = s.toRawUTF8(); o.x = x; o.y = base; o.w = w; o.h = size + 4; o.size = size; o.xscale = 90;
        o.argb = argb; o.align = align; o.ellipsis = 1; o.clip_y = base - size; e (c, &o);
    }

    // ---- binding the shown instance ----------------------------------------------------------------------------------
    void bind()
    {
        bound = inst();
        if (bound == nullptr) { knobs.clear(); return; }
        knobs.attach (app, track, fx, app.held ("shift"));               // [plugintype] the track's page (shared with the hub)
        thumbDue = true;
        if (auto* s2 = scr2())
        {
            uint16_t w = kW, h = kH;
            if (s2->preferred_size != nullptr) s2->preferred_size (bound->raw(), &w, &h);   // we keep 780 x 285 (the largest)
            if (s2->on_open != nullptr) s2->on_open (bound->raw(), kW, kH);
            opened = true;
        }
        else if (auto* s1 = scr1()) { if (s1->on_open != nullptr) s1->on_open (bound->raw()); opened = true; }
        renderScreen (true);
        logLine (juce::String ("PLUGIN page: track ") + juce::String (track + 1) + (fx ? " PLUGIN FX " : " ") + bound->info().name
                 + (scr2() ? " (screen/2)" : scr1() ? " (screen/1)" : " (parameter pages)") + ", " + juce::String (knobs.pages) + " knob pages");
    }
    void unbind()
    {
        if (bound != nullptr && opened)
        {
            if (touching) { touching = false; sendTouch (SIXTEEN_TOUCH_UP); }
            if (auto* s2 = scr2()) { if (s2->on_close != nullptr) s2->on_close (bound->raw()); }
            else if (auto* s1 = scr1()) { if (s1->on_close != nullptr) s1->on_close (bound->raw()); }
        }
        opened = false; bound = nullptr;
    }
    void sendTouch (int phase)
    {
        if (auto* s2 = scr2()) { if (s2->touch != nullptr && s2->touch (bound->raw(), phase, lastX, lastY)) redraw = true; }
        else if (auto* s1 = scr1()) { if (s1->touch != nullptr && s1->touch (bound->raw(), phase, lastX, lastY)) redraw = true; }
        dockDirty = true;
    }
    void renderScreen (bool full)
    {
        if (bound == nullptr || ! hasScreen()) return;
        redraw = false;
        juce::Rectangle<int> u;
        const uint32_t now = (uint32_t) juce::Time::getMillisecondCounter();
        if (auto* s2 = scr2())
        {
            sixteen_screen_surface_t s { sizeof s, SIXTEEN_SCREEN_VERSION, px.data(), (uint16_t) kW, (uint16_t) kH, (uint16_t) kW, 0, now };
            sixteen_screen_rect_t d[SIXTEEN_SCREEN_MAX_DIRTY];
            const uint32_t n = s2->render (bound->raw(), &s, full, d, SIXTEEN_SCREEN_MAX_DIRTY);
            for (uint32_t i = 0; i < n && i < SIXTEEN_SCREEN_MAX_DIRTY; ++i) u = u.getUnion (juce::Rectangle<int> (d[i].x, d[i].y, d[i].width, d[i].height));
            if (full) u = { 0, 0, kW, kH };
        }
        else if (auto* s1 = scr1())
        {
            sixteen_screen_surface_v1_t s { px.data(), (uint16_t) kW, (uint16_t) kH, (uint16_t) kW, now };
            if (s1->render (bound->raw(), &s, full) || full) u = { 0, 0, kW, kH };
        }
        u = u.getIntersection ({ 0, 0, kW, kH });
        if (u.isEmpty()) return;
        imgDirty = imgDirty.getUnion (u);
        gpuDirty = true;
        ++renders;
        repaint (u.translated (kX, kY));
    }
    void syncImage()                                                        // JUCE mode: the changed rects into img
    {
        if (img.isNull()) { img = juce::Image (juce::Image::ARGB, kW, kH, false, juce::SoftwareImageType()); imgDirty = { 0, 0, kW, kH }; }
        if (imgDirty.isEmpty()) return;
        juce::Image::BitmapData bd (img, imgDirty.getX(), imgDirty.getY(), imgDirty.getWidth(), imgDirty.getHeight(), juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < imgDirty.getHeight(); ++y)
        {
            const uint32_t* s = px.data() + (size_t) (y + imgDirty.getY()) * kW + imgDirty.getX();
            auto* d = reinterpret_cast<juce::PixelARGB*> (bd.getLinePointer (y));
            for (int x = 0; x < imgDirty.getWidth(); ++x)
            {
                const uint32_t v = s[x];
                d[x].setARGB ((juce::uint8) (v >> 24), (juce::uint8) (v >> 16), (juce::uint8) (v >> 8), (juce::uint8) v);
                if ((v >> 24) != 0xffu) d[x].premultiply();
            }
        }
        imgDirty = {};
    }
public:
    uint64_t renders = 0;                                                   // tests / log
private:
    void fillDock() { knobs.read (app.held ("shift")); }                    // [plugintype] PluginUi.h Knobs

    // ---- drawing without a screen / the caption -----------------------------------------------------------------------
    // [uipolish] the caption was squeezed between the header and the body (18,96, 14 px): the plug-in's name is now the
    // body's title (no own screen; the screen names itself), level with SELECT PLUGIN; the knob page goes in the dock tab
    void walkCaption (emit_fn e, void* c)
    {
        if (bound != nullptr && hasScreen()) return;
        juce::String s = bound != nullptr ? juce::String (bound->info().name).toUpperCase() : juce::String ("PLUGIN");
        if (fx) s = "PLUGIN FX: " + s;
        text (e, c, s, 30, 140, 560, 18, 0xffced3deu);
    }
    void walkGeneric (emit_fn e, void* c)
    {
        fillRect (e, c, kX, kY, kW, kH, 0xff0c1014u);
        if (bound == nullptr)
        {
            const auto st = plugui::loadingPick (track, fx) ? juce::String ("LOADING")               // [plugintype]
                          : app.plugins != nullptr ? app.plugins->status (track, fx) : juce::String ("NO PLUG-IN HOST");
            text (e, c, st.isNotEmpty() ? st : juce::String ("NO PLUG-IN CHOSEN"), 30, 200, 560, 22, 0xffffffffu);
            // [uipolish] no help prose on pages (UI_STYLE 3): SHIFT + SELECTOR PUSH is in the manual
        }
        else
        {
            for (int k = 0; k < 6; ++k)
            {
                const int col = k % 3, row = k / 3;
                const int x = 30 + col * 255, y = 190 + row * 80;
                if (knobs.labels[k].isEmpty()) continue;
                text (e, c, knobs.labels[k], x, y, 240, 16, 0xff9aa6b2u);
                text (e, c, knobs.knob[k].value, x, y + 30, 240, 24, 0xffffffffu);
            }
        }
        const auto sb = selectBox();
        if (! sb.isEmpty())
        {
            skin_sliced ("p0001_genbtn", "1nrm", sb.getX(), sb.getY(), sb.getWidth(), sb.getHeight(), e, c);   // [uipolish] the skin's button, not a flat fill
            text (e, c, "SELECT PLUGIN", sb.getX(), sb.getY() + 26, sb.getWidth(), 15, 0xffffffffu, 1);
        }
    }

    // ---- SELECT PLUGIN (tt::PluginPicker: the same list as the hub's) -------------------------------------------------
    void openSelect()
    {
        unbind();
        picker.show (app, track, fx);
        repaintAll();
    }
    void pick (int row)
    {
        if (! picker.pick (app, row)) return;                               // carried out one painted frame later (LOADING)
        repaintAll();
    }
};
