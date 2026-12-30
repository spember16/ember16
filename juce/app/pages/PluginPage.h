// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [plugintrack] The PLUGIN page (ours, docs/PLUGINS.md): HOME > TRACK MENU on a PLUGIN track ([plugintype] a second tap
// on SCREEN / KNOBS; the PLUGIN FX row = its PLUGIN FX), or SHIFT + an FX tile on any track (its PLUGIN FX).
//   * the TRACK MENU header (back icon, BYPASS of the shown plug-in; [plughdr] an instrument: KEY + NOTES in place of the
//     TRACK TYPE box, which the TRACK MENU hub keeps), then the plug-in's own 780 x 285 screen (org.sixteen.screen/2,
//     else /1) at 10,106 - or, without a screen, a stock-look list of the page's six parameters;
//   * the dock: six knobs = the plug-in's remote-controls page (slots 1-6; SHIFT: knobs 5 / 6 = slots 7 / 8), or our
//     pager over its parameters (6 a page) when it has none; SHIFT + selector = the next / previous page; the plug-in
//     can suggest a page (a tab tap on its screen);
//   * the selector turn / push and the touches inside the canvas go to the plug-in's screen; SHIFT + selector push =
//     SELECT PLUGIN (also: TRACK TYPE > PLUGIN). Pads play tracks as everywhere ([plugnotes] a PLUGIN track plays the
//     MIDI note path: SCALE pads = the MIDI SET SCALE, chords, MIDI FX).
//   * [plugnotes] NOTES (header button, left of BYPASS; instrument page only): a panel over the canvas with page
//     buttons - CHANNEL (drop-down 1..16: the channel of pads / MIDI IN / steps without a CH lock), CAPTURE (drop-down OFF / ON / 1 / 2 / 4 BARS), NOTE THRU (drop-down OFF / a note track / MIDI OUT
//     channel), [padoct] OCTAVE of the SCALE pads (drop-down, PadOctave.h) and SET SCALE (its page; BACK = here), PLUGIN SEQ OFF (the plug-in's "Internal Sequencer" parameter; lamp lit after a capture) - and one status
//     line. It opens by itself when a capture has ended (the SEQ OFF offer).
// Drawing: the canvas is one picture (image_t, the plug-in's own 0xAARRGGBB pixels): JUCE mode copies its dirty rects
// into a juce::Image; GPU mode emits it as an OP_IMAGE whose texture is re-uploaded when it changed (imageChanged).
// [plaits-screen] An engine's LOW-RESOLUTION screen (e16_screen.pixel_scale, PLAITS): the small picture is the texture and
// the GPU enlarges it; without the GPU the changed tiles are doubled up into the juce::Image. Only the changed rectangles
// are repainted, by a short paint that draws nothing else (lowPaint). ScreenLevel.h sets how much moves; nothing is
// rendered while NOTES or a list covers the picture.
#pragma once
#include "PushListKit.h"           // [push2flow] the Push list browser
#include "../Page.h"
#include "../Log.h"
#include "TrackShared.h"
#include "TrackTypePages.h"
#include "../plugin/PluginRack.h"
#include "../plugin/Screen.h"                                          // [sp16conf] the screen calls (SPEC 9)
#include "../plugin/InitPicture.h"                                     // [initpage]
#include "../plugin/ScreenLevel.h"                                     // [plaits-screen] how much may move at this load
#include "../plugin/PluginNotes.h"                                     // [plugnotes] NOTES: CAPTURE / NOTE THRU / SEQ OFF
#include "../PadOctave.h"                                               // [padoct] NOTES: OCTAVE
#include "GlobalKeyPage.h"                                              // [globalkey] the KEY button
#include "../engines/SoundBank.h"                                       // [sounds] INIT, SAVE, MY SOUNDS
#include "SamplingPages.h"                                              // smpui::NameKeys (naming a sound)
#include "../GlobalKeyPlug.h"                                           // [globalkey] a generator that keeps its own key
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
        level = {}; levelFrom = app.settings.screenLevel; if (levelFrom.isNotEmpty()) level.parse (levelFrom.toRawUTF8());   // [plaits-screen]
        bound = nullptr;
        if (sel || (inst() == nullptr && ! following)) openSelect(); else bind();   // [plugtrackchg] a track change: no picker
        repaintAll();
    }
    bool popupOpen() const override { return sndList.m.pop_open || pop.kind != POP_NONE; }   // [sounds]
    void leave() override { unbind(); picker.close(); notesOpen = false; sndList.m.pop_open = 0; pop.kind = POP_NONE; notesList.m.pop_open = 0; valList.m.pop_open = 0; if (app.plugins != nullptr) app.plugins->beforeDown = nullptr; }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        ++plugui::paints();                                                 // [plugintype] LOADING was shown
        if (r.gpuMode() && gpuDirty)
        {
            if (low() && ! gpuPart.isEmpty()) { r.imageChanged (&im, gpuPart); stat.up += (long) gpuPart.getWidth() * gpuPart.getHeight() * 4; }   // [plaits-wide]
            else { r.imageChanged (&im); stat.up += (long) im.w * im.h * 4; }
            gpuDirty = false; gpuPart = {};
        }
        if (bound != nullptr && hasScreen() && ! fx && ! low() && (thumbDue || (renders != thumbRenders && app.nowSec() - lastThumb >= 0.5)))
        {   // [plugintype] the hub's SCREEN thumbnail of this canvas (the renderer is told here: it caches by address)
            thumbRenders = renders;
            plugui::makeThumb (track, im.px, im.w, im.h, plugui::gen (app, track, false));
            r.imageChanged (&plugui::thumb (track).im);
            thumbDue = false; lastThumb = app.nowSec();
        }
        if (lowPaint (r, g)) return;                                        // [plaits-screen] only the picture changed
        r.run (g, [this] (emit_fn e, void* c)
        {
            fillRect (e, c, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
            // [sp16conf] HOME > TRACK MENU > <the plug-in's name>; the header's BYPASS lamp = this plug-in bypassed
            crumb = bound != nullptr ? juce::String (bound->info().name).toUpperCase() : juce::String (instTrack() ? "SELECT INSTRUMENT" : "SELECT PLUGIN");
            const int keepMode = app.tm.bypass_mode;
            app.tm.crumb_text = crumb.toRawUTF8();
            app.tm.hide_tracktype = notesShown() ? 1 : 0;                   // [plughdr] KEY + NOTES take its place
            app.tm.bypass_mode = bound != nullptr && app.plugins != nullptr && app.plugins->bypassed (track, fx) ? 1 : 0;
            trackmenu_walk_header (&app.tm, e, c);
            app.tm.crumb_text = nullptr; app.tm.bypass_mode = keepMode; app.tm.hide_tracktype = 0;
            if (bound == nullptr || ! hasScreen()) walkGeneric (e, c);
            walkCaption (e, c);                                             // [uipolish] over the body
            walkNotesButton (e, c);                                         // [plugnotes]
            walkKeyButton (e, c);                                           // [globalkey]
            walkSoundButton (e, c);                                         // [sounds]
            if (notesOpen) walkNotes (e, c);
            if (bound != nullptr && hasScreen() && ! notesOpen)
            {   // [assetsday] our skins: a 1 px frame round the plug-in's own canvas (it keeps its own colours)
                fillRect (e, c, kX - 1, kY - 1, kW + 2, 1, 0xff465059u);
                fillRect (e, c, kX - 1, kY, 1, kH, 0xff465059u);
                fillRect (e, c, kX + kW, kY, 1, kH, 0xff465059u);
            }
        });
        if (bound != nullptr && hasScreen() && ! notesOpen)
        {
            if (initShown()) drawInit (r, g);                               // [initpage]
            else { drawCanvas (r, g); if (low()) drawCaptions (r, g); }      // [plaits-wide]
        }
        r.run (g, [this] (emit_fn e, void* c)
        {
            if (! valList.m.pop_open && ! sndList.m.pop_open && pop.kind != POP_NAME) knobs.walkDock (e, c, knobs.tab (false));   // [plugintype] PluginUi.h; [dreams-screen] a long list covers it
            if (picker.open()) picker.walk (e, c);
            if (notesList.m.pop_open) notesList.walk (e, c);                 // [plugnotes]
            if (valList.m.pop_open) valList.walk (e, c);                     // [dreams-screen] a long list
            if (sndList.m.pop_open) sndList.walk (e, c);                     // [sounds]
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);
        });
    }

    // [push2flow] the Push list browser: SELECT PLUGIN / SELECT PLUGIN FX, a NOTES drop-down; Add Device = SELECT
    tt::BigList* pushBig() { return sndList.m.pop_open ? &sndList : valList.m.pop_open ? &valList : notesList.m.pop_open ? &notesList : picker.open() ? &picker.list : nullptr; }
    bool pushList (PushList& l) override { auto* b = pushBig(); return b != nullptr && pushlist::fromPop (b->m, l); }
    void pushListRow (int i, char* out, int n, bool& ok) override { if (auto* b = pushBig()) pushlist::popRow (b->m, i, out, n, ok); else { ok = false; if (n > 0) out[0] = 0; } }
    void pushListMove (int i) override { if (auto* b = pushBig()) { b->m.pop_cursor = juce::jlimit (0, juce::jmax (0, b->m.pop_n - 1), i); b->scroll(); repaintAll(); } }
    bool pushOpenPicker() override { if (! picker.open()) openSelect(); return picker.open(); }
    bool button (const char* n, bool down) override
    {
        if (kbd_shift (&pop, n, down)) repaintAll();                         // [sounds] capitals while SHIFT is held
        if (sndList.m.pop_open || pop.kind != POP_NONE)
        {
            if (! down) return ! std::strcmp (n, "selector") || ! std::strcmp (n, "back");
            if (! std::strcmp (n, "back")) { sndList.m.pop_open = 0; pop.kind = POP_NONE; repaintAll(); return true; }
            if (! std::strcmp (n, "selector"))
            {
                if (pop.kind == POP_NONE) pickSound (sndList.m.pop_cursor, app.held ("shift"));
                else if (pop.kind != POP_NAME || popup_button_enabled (&pop, 2)) popOk();
                return true;
            }
            return false;
        }
        if (! down) return false;
        if (valList.m.pop_open)                                             // [dreams-screen] a long list (Biomes, Tones)
        {
            if (! std::strcmp (n, "selector")) { pickValue (valList.m.pop_cursor); return true; }
            if (! std::strcmp (n, "back")) { valList.m.pop_open = 0; repaintAll(); return true; }
            return false;
        }
        if (notesList.m.pop_open)                                           // [plugnotes] a NOTES drop-down
        {
            if (! std::strcmp (n, "selector")) { pickNotes (notesList.m.pop_cursor); return true; }
            if (! std::strcmp (n, "back")) { notesList.m.pop_open = 0; repaintAll(); return true; }
            return false;
        }
        if (notesOpen && ! std::strcmp (n, "back")) { closeNotes(); return true; }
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
            if (initShown()) openSounds();                                   // [initpage]
            else if (hasScreen()) scr.selectorPush();                             // [sp16conf] a consumed push asks for a render
            else openSelect();
            return true;
        }
        return false;
    }
    void encoders (const panel_state_t& ps) override
    {
        if (pop.kind != POP_NONE) { if (const int d = ps.enc_delta[6]; d != 0 && pop.kind == POP_NAME) { pop.caret = juce::jlimit (0, (int) std::strlen (pop.text), pop.caret + d); repaintAll(); } return; }   // [sounds]
        if (sndList.m.pop_open) { if (const int d = ps.enc_delta[6]) { sndList.turn (d); repaintAll(); } return; }
        if (picker.open()) { if (const int d = ps.enc_delta[6]) { picker.list.turn (d); repaintAll(); } return; }
        if (notesList.m.pop_open) { if (const int d = ps.enc_delta[6]) { notesList.turn (d); repaintAll(); } return; }   // [plugnotes]
        if (valList.m.pop_open) { if (const int d = ps.enc_delta[6]) { valList.turn (d); repaintAll(); } return; }   // [dreams-screen]
        if (bound == nullptr) return;
        if (const int d = ps.enc_delta[6])
        {
            if (app.held ("shift") || ! hasScreen() || (initShown() && ! low())) { knobs.setPage (knobs.page + (d > 0 ? 1 : -1), app.held ("shift")); repaintAll(); }
            else scr.selector (d);                                           // [sp16conf] Screen.h
        }
        if (knobs.turn (ps, app.held ("shift"))) { dockDirty = true; knobUntil = app.nowSec() + 0.12; }   // [plugintype] PluginUi.h Knobs
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (pop.kind != POP_NONE)                                           // [sounds]
            return buttonIf ([&] (juce::Rectangle<int>& b, float&, juce::Rectangle<int>&)
            { char key[64] = {}; if (! popup_hit (&pop, x, y, key, sizeof key) || ! juce::String (key).endsWith ("p0001_genbtn")) return false;
              b = { sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }; return true; });
        if (sndList.m.pop_open || picker.open() || notesList.m.pop_open || valList.m.pop_open) return TouchTarget::list();
        if (soundBox().contains (x, y)) return TouchTarget::button (soundBox());
        if (instShown() && bypassBox().contains (x, y)) return TouchTarget::button (bypassBox());
        if (y >= kDockY && longListAt (x) >= 0) return TouchTarget::button ({ longListAt (x) * 130, kDockY, 130, 480 - kDockY });   // [dreams-screen]
        if (notesBox().contains (x, y)) return TouchTarget::button (notesBox());   // [plugnotes]
        if (keyBox().contains (x, y)) return TouchTarget::button (keyBox());       // [globalkey]
        if (trackmenu_hit_back (x, y) || (! notesShown() && trackmenu_hit_tracktype (x, y)) || (bound != nullptr && trackmenu_hit_bypass (x, y)))   // [plughdr] with NOTES open too
            return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        if (notesOpen)
        {
            if (capBtn().contains (x, y)) return TouchTarget::button (capBtn());       // [multitrack] CAPTURE | CAPTURE TO
            if (capToBtn().contains (x, y)) return TouchTarget::button (capToBtn());
            for (const auto& b : { seqBtn(), mfxBtn(), octBtn(), scaleBtn() }) if (b.contains (x, y)) return TouchTarget::button (b);   // [padoct]
            for (int r = 0; r < kRows; ++r) if (! split (r) && rowBtn (r).contains (x, y)) return TouchTarget::button (rowBtn (r));
            return {};
        }
        if (inCanvas (x, y)) return {};                                     // Down: the plug-in gets down / move / up
        if (selectBox().contains (x, y)) return TouchTarget::button (selectBox());
        return {};
    }
    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE)                                           // [sounds]
        {
            char key[64] = {};
            if (popup_hit (&pop, x, y, key, sizeof key))
            {
                const juce::String k (key);
                if (k == "bt_1_p0001_genbtn" && pop.kind == POP_MESSAGE) popOk();
                else if (k == "bt_2_p0001_genbtn") popOk();
                else if (k == "bt_1_p0001_genbtn") { pop.kind = POP_NONE; repaintAll(); }
                else if (pop.kind == POP_NAME && smpui::NameKeys::key (pop, k)) repaintAll();
            }
            return true;
        }
        if (sndList.m.pop_open) { const int q = sndList.rowAt (x, y); if (q >= 0) pickSound (q, app.held ("shift")); else if (q == -2) { sndList.m.pop_open = 0; repaintAll(); } return true; }
        if (picker.open())
        {
            const int r = picker.list.rowAt (x, y);
            if (r >= 0) pick (r); else if (r == -2) { picker.close(); if (inst() == nullptr) app.go (PageId::TrackMenu); else bind(); repaintAll(); }
            return true;
        }
        if (valList.m.pop_open)                                             // [dreams-screen]
        {
            const int r = valList.rowAt (x, y);
            if (r >= 0) pickValue (r); else if (r == -2) { valList.m.pop_open = 0; repaintAll(); }
            return true;
        }
        if (y >= kDockY && longListAt (x) >= 0) { openValueList (longListAt (x)); return true; }   // [dreams-screen]
        if (notesList.m.pop_open)                                           // [plugnotes]
        {
            const int r = notesList.rowAt (x, y);
            if (r >= 0) pickNotes (r); else if (r == -2) { notesList.m.pop_open = 0; repaintAll(); }
            return true;
        }
        if (notesBox().contains (x, y)) { if (notesOpen) closeNotes(); else openNotes(); return true; }
        if (keyBox().contains (x, y)) { gkui::open (app, PageId::Plugin); return true; }   // [globalkey]
        if (soundBox().contains (x, y)) { openSounds(); return true; }       // [sounds]
        if (bound != nullptr && trackmenu_hit_bypass (x, y))                // [sp16conf] SPEC 12: BYPASS of the shown plug-in
        {
            if (app.plugins != nullptr && app.plugins->toggleBypass (track, fx)) { tracks::refreshTrackMenu (app); repaintAll(); }
            return true;
        }
        if (notesOpen)
        {
            if (rowBtn (0).contains (x, y)) openChannelList();
            else if (capBtn().contains (x, y)) openCaptureList();
            else if (capToBtn().contains (x, y)) openCaptureToList();        // [multitrack]
            else if (rowBtn (2).contains (x, y)) openThruList();
            else if (seqBtn().contains (x, y)) seqOffPressed();
            else if (mfxBtn().contains (x, y)) openMfxList();
            else if (octBtn().contains (x, y)) openOctaveList();             // [padoct]
            else if (scaleBtn().contains (x, y)) app.go (PageId::SetScale);
            else if (trackmenu_hit_back (x, y)) closeNotes();
            return true;
        }
        if (inCanvas (x, y) && initShown() && (! low() || initCap().expanded (8, 10).contains (x, y))) { if (initCap().expanded (8, 10).contains (x, y)) openSounds(); return true; }   // [initpage]
        if (inCanvas (x, y)) { touching = true; capDown (x, y); sendTouch (SIXTEEN_TOUCH_DOWN, x - kX, y - kY); return true; }   // [sp16conf] outside a smaller canvas: not sent (9.5)
        if (trackmenu_hit_back (x, y)) { app.go (PageId::TrackMenu); return true; }
        if (! notesShown() && trackmenu_hit_tracktype (x, y)) { tracks::popRequest() = { tracks::PopRequest::TrackType, PageId::Plugin }; app.go (PageId::TrackPop); return true; }
        if (selectBox().contains (x, y)) { openSelect(); return true; }
        return false;
    }
    bool touchDrag (int x, int y) override
    {
        if (! touching) return false;
        if (std::abs (x - capX) + std::abs (y - capY) > 10) capTap = -1;    // [plaits-wide] a drag, not a tap on the name
        sendTouch (SIXTEEN_TOUCH_MOVE, x - kX, y - kY);                     // [sp16conf] clamped to the canvas (Screen.h)
        return true;
    }
    void touchUp() override { if (touching) { touching = false; sendTouch (SIXTEEN_TOUCH_UP, -1, -1); if (capTap >= 0 && low()) openValueListOf ((clap_id) capTap); capTap = -1; } }
    void listScroll (int dy) override { if (dragRows (listAcc, dy, picker.list.m.pop_top, picker.list.m.pop_n, 14)) repaintAll(); }

    void tick() override
    {
        if (app.model.selected != track) { trackChanged(); return; }       // [plugtrackchg]
        if (picker.open()) { if (picker.rescanned (app)) repaintAll(); return; }
        if (! fx && app.tm.plugin_track)                                    // [plugnotes] a capture ended: offer SEQ OFF
        {
            auto& cap = plugnotes::capture();
            if (cap.offerSeqOff[track] && ! offer) { notesOpen = true; offer = true; repaintAll(); }
            if (notesOpen && ++notesTicks % 10 == 0) { const int w = cap.capturedCount (track) + cap.mode[track] * 1000; if (w != notesSeen) { notesSeen = w; repaintAll(); } }
        }
        if (bound != inst()) { unbind(); if (inst() != nullptr) bind(); repaintAll(); return; }
        if (bound == nullptr) { if (++statusTicks % 40 == 0) repaint (bodyBox()); return; }
        if (knobs.poll (app.held ("shift"))) repaintAll();
        if (const auto* I = ! fx ? e16clap::instrumentOf (bound->clapPlugin()) : nullptr)   // [dreams-screen] the dock's page
        {                                                                   // to the engine's screen (its strip)
            const auto* d = I->description();
            if (d->struct_size >= offsetof (e16_engine, screen) + sizeof (void*) && d->screen && d->screen->page_shown && knobs.page != screenPage)
            {
                screenPage = knobs.page;
                d->screen->page_shown (I->engineMemory(), (uint32_t) screenPage);
                if (hasScreen()) { renderScreen (false); repaintAll(); }
            }
        }
        const double now = app.nowSec();
        if (! app.asleep) initTick (now);                                   // [initpage] [saver]
        if (hasScreen() && ! app.asleep)
        {   // [sp16conf] SPEC 9.1: v2 only on a request_redraw or a consumed input (Screen.h); v1 polled
            if (low()) lowTick (now);                                       // [plaits-screen] its level, the held step
            const double gap = low() ? plug::ScreenLevel::frameGap (level.level) : scr.version() == 1 ? 0.05 : 0.033;   // v1: polled at 20 fps; v2: on request, <= 30 fps
            // [instpads] an engine's screen shows the dock's values (DREAMS' strip): it follows a knob while it turns and a
            // little after (the last value reaches the screen's snapshot one audio block later); nothing changed = no paint
            const bool knob = now < knobUntil && ! fx && e16clap::instrumentOf (bound->clapPlugin()) != nullptr;
            if (now - lastRender >= gap && ! (low() && covered()) && (scr.wantsRender() || knob || lowWant)) { lowWant = false; renderScreen (false); lastRender = now; }
        }
        if (knobs.heldStep && knobs.heldStep() != knobs.step) dockDirty = true;   // [locksview] a step pressed / let go: at once
        if (now - lastDock >= 0.1 || dockDirty) { lastDock = now; dockDirty = false; fillDock(); paintKnobs (now); if (low()) lowState (now); }
        if (! fx && hasScreen() && ! low() && renders != thumbRenders && now - lastThumb >= 0.5) repaint ({ kX, kY, 1, 1 });   // [plugintype] thumbnail: in paint
    }
    bool focusList (focus::List&) override { return false; }
    long rendersNow() const { return (long) renders; }                     // tests: pictures of the engine's screen
    bool selecting() const { return picker.open(); }                       // tests: SELECT PLUGIN is open
    bool showsFx() const { return fx; }

private:
    int track = 0, listAcc = 0;
    bool fx = false, touching = false, redraw = true, dockDirty = false, gpuDirty = false, opened = false, thumbDue = false;
    double lastThumb = 0.0;
    uint64_t thumbRenders = 0;                                              // [plugintype] canvas renders at the last thumbnail
    int lastX = 0, lastY = 0, statusTicks = 0;
    double lastRender = 0.0, lastDock = 0.0, knobUntil = 0.0;              // [instpads] knobUntil: the screen follows a turn
    plug::Instance* bound = nullptr;
    std::vector<uint32_t> px;
    image_t im {};
    juce::Image img;
    juce::Rectangle<int> imgDirty;
    plugui::Knobs knobs;                                                    // [plugintype] the dock (PluginUi.h)
    plug::Screen scr;                                                       // [sp16conf] the plug-in's screen (Screen.h)
    juce::String crumb;                                                     // [sp16conf] the status bar's last crumb
    tt::PluginPicker picker;                                                // [plugintype] SELECT PLUGIN (TrackTypePages.h)

    bool following = false;                                                 // [plugtrackchg] enter() from a track change

    // [plugtrackchg] another track selected (a pad tap / TRACK button). As stock's type pages (VoicePages, MidiFxPage):
    // the page follows the track while it is of the page's kind, else that track's TRACK MENU. PLUGIN: a PLUGIN track
    // keeps the page (its plug-in, or NO PLUG-IN CHOSEN + the SELECT PLUGIN button; never the picker by itself: the
    // picker rescans the stick); PLUGIN FX: a track with a PLUGIN FX keeps it. Any other track: no plug-in lookup at all.
    void trackChanged()
    {
        tracks::refreshTrackMenu (app);
        const int t = app.model.selected;
        const bool keep = fx ? tracks::track (app, t).getProperty ("sp16xPluginFx").toString().isNotEmpty() : app.tm.plugin_track != 0;
        picker.close();                                                     // an open list belonged to the old track
        if (! keep) { logLine ("PLUGIN page: track " + juce::String (t + 1) + (fx ? " has no PLUGIN FX" : " is not a PLUGIN track") + ": TRACK MENU"); app.go (PageId::TrackMenu); return; }
        tracks::pluginRequest() = { false, fx };
        following = true; enter(); following = false;
    }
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
        const auto* es = engineScreen();                                   // [plaits-screen] a low-resolution canvas
        const int zoom = es != nullptr && es->struct_size >= offsetof (e16_screen, pixel_scale) + sizeof (uint32_t) ? (int) es->pixel_scale : 1;
        opened = scr.open (bound, px.data(), zoom);                        // [sp16conf] 9.1 the preferred canvas, centred (9.5)
        im = opened && low() ? image_t { scr.width(), scr.height(), scr.pixels() } : image_t { kW, kH, px.data() };
        gpuDirty = true; gpuPart = {}; nCaps = 0; capTap = -1;
        if (low())
        {
            auto* I = e16clap::instrumentOf (bound->clapPlugin());
            I->uiTurn = [this] (uint32_t id, double d) { dockDirty = true; return knobs.lockTurn && knobs.lockTurn (id, d); };
            I->uiList = -1; lowSum = 0.0; lowStep = -1; lowSent = -1; stat = {};
            lowState (app.nowSec());
        }
        renderScreen (true);
        logLine (juce::String ("PLUGIN page: track ") + juce::String (track + 1) + (fx ? " PLUGIN FX " : " ") + bound->info().name
                 + (scr2() ? " (screen/2)" : scr1() ? " (screen/1)" : " (parameter pages)") + ", " + juce::String (knobs.pages) + " knob pages");
    }
    void unbind()
    { screenPage = -1;
        touching = false;
        if (low())                                                          // [plaits-screen] the hub's thumbnail: once, when the page is left
        {
            if (auto* I = e16clap::instrumentOf (bound->clapPlugin())) I->uiTurn = nullptr;
            plugui::makeThumb (track, im.px, im.w, im.h, plugui::gen (app, track, false));
            plugui::thumb (track).told = false; plugui::thumbsUntold() = true;
            im = { kW, kH, px.data() };                                     // scr.close leaves its small picture behind
        }
        scr.close();                                                       // [sp16conf] a held touch ends first (Screen.h)
        opened = false; bound = nullptr;
    }
    void sendTouch (int phase, int ax, int ay)                              // area coordinates (-1: the last point)
    {
        if (ax < 0) { ax = lastX; ay = lastY; } else { lastX = ax; lastY = ay; }
        scr.touch (phase, ax, ay);
        dockDirty = true;
    }
    void renderScreen (bool full)
    {
        if (bound == nullptr || ! hasScreen()) return;
        lowT0 = juce::Time::getMillisecondCounterHiRes();
        const auto r = scr.render (full);                                 // [sp16conf] Screen.h: area coordinates
        if (low()) { lowRendered (full); return; }                          // [plaits-screen]
        juce::Rectangle<int> u (r.x, r.y, r.w, r.h);
        if (full) u = { 0, 0, kW, kH };                                    // a new canvas: the bands around it too
        u = u.getIntersection ({ 0, 0, kW, kH });
        if (u.isEmpty()) return;
        imgDirty = imgDirty.getUnion (u);
        gpuDirty = true;
        ++renders;
        if (! initShown()) repaint (u.translated (kX, kY));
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
    // [knobdraw] only what changed: a knob's dock cell and, on a generated page, its text in the body (both were painted whole
    // ten times a second and at every turn, 780 x 285 + the dock: on a busy unit the page fell behind the knobs). All of it
    // once a second and when the page / tab changes (what is drawn around the values).
    static juce::Rectangle<int> dockCell (int k) { return juce::Rectangle<int> (k * 138 - 14, 391, 138, 89).getIntersection ({ 0, 391, SCREEN_W, 89 }); }   // trackmenu_walk_dock CX = 11 + 138 k, 87 wide
    juce::String knobDrawn[6], tabDrawn;
    double lastAllKnobs = 0.0;
    void paintKnobs (double now)
    {
        const juce::String tab = knobs.tab (false) + "|" + juce::String (hasScreen() ? 1 : 0) + "|" + juce::String (knobs.step);   // [locksview]
        const bool all = tab != tabDrawn || now - lastAllKnobs >= 1.0;
        const bool body = ! hasScreen();
        if (all) { tabDrawn = tab; lastAllKnobs = now; repaint ({ 0, 391, SCREEN_W, 89 }); if (body) repaint (bodyBox()); }
        else if (body && notesOpen) repaint (bodyBox());                    // the NOTES panel's own values, as before
        for (int k = 0; k < 6; ++k)
        {
            const auto& v = knobs.knob[k];
            const juce::String s = knobs.labels[k] + "|" + juce::String (v.value) + "|" + juce::String (v.pos, 4) + "|" + juce::String ((int) v.gauge) + juce::String ((int) v.dim) + juce::String ((int) knobs.locked[k]) + juce::String ((int) knobs.lockable[k]);
            if (s == knobDrawn[k]) continue;
            knobDrawn[k] = s;
            if (all) continue;
            repaint (dockCell (k));
            if (body) repaint ({ 24 + (k % 3) * 255, 172 + (k / 3) * 80, 252, 58 });   // walkGeneric: label y 190, value y 220
        }
    }
    void fillDock() { knobs.read (app.held ("shift")); }                    // [plugintype] PluginUi.h Knobs

    // ---- [dreams-screen] long lists: a dock knob whose parameter is a long list (an engine's e16_engine.list_groups:
    // DREAMS' 312 Biomes by family, its Tones by model) opens as a list with the full names, grouped, the value checked
    static constexpr int kDockY = 391;
    tt::BigList valList;
    clap_id valId = CLAP_INVALID_ID;
    int screenPage = -1;                                                    // the dock page the engine's screen was told
    const e16_engine* engineDesc() const
    {
        if (bound == nullptr || fx) return nullptr;
        const auto* I = e16clap::instrumentOf (bound->clapPlugin());
        const auto* d = I ? I->description() : nullptr;
        return d && d->struct_size >= offsetof (e16_engine, group_values) + sizeof (void*) && d->list_groups && d->group_values ? d : nullptr;
    }
    int longListAt (int x) const
    {
        const auto* d = engineDesc();
        const int k = x / 130;
        if (d == nullptr || k < 0 || k > 5 || knobs.ids[k] == CLAP_INVALID_ID) return -1;
        return d->list_groups ((uint32_t) knobs.ids[k]) > 0 ? k : -1;
    }
    void openValueList (int k) { openValueListOf (knobs.ids[k]); }
    void openValueListOf (clap_id id)                                       // [plaits-screen] also asked for by the engine's screen
    {
        const auto* d = engineDesc();
        if (d == nullptr || id == CLAP_INVALID_ID || d->list_groups ((uint32_t) id) <= 0) return;
        valId = id;
        const int cur = (int) std::lround (stepValue (valId));
        valList.clear();
        int at = 0, pos = 0;
        char name[96];
        std::vector<int> vals (1024);
        for (int g = 0, ng = d->list_groups ((uint32_t) valId); g < ng; ++g)
        {
            const int n = d->group_values ((uint32_t) valId, g, vals.data(), (int) vals.size());
            if (n <= 0) continue;
            const char* gn = d->group_name ? d->group_name ((uint32_t) valId, g) : nullptr;
            valList.add (juce::String (gn ? gn : "").toUpperCase().toStdString(), -1); ++pos;   // a header row
            for (int i = 0; i < n; ++i)
            {
                if (! (d->value_text && d->value_text ((uint32_t) valId, vals[(size_t) i], name, sizeof name))) std::snprintf (name, sizeof name, "%d", vals[(size_t) i]);
                valList.add (juce::String (name).toUpperCase().toStdString(), vals[(size_t) i]);
                if (vals[(size_t) i] == cur) at = pos;
                ++pos;
            }
        }
        const auto* pr = bound->param (valId);
        valList.open (pr ? juce::String (pr->name).toUpperCase().toStdString() : "LIST", at);
        repaintAll();
    }
    void pickValue (int row)
    {
        if (row < 0 || row >= valList.m.pop_n) return;
        const int v = valList.tag[(size_t) row];
        if (tt::BigList::skips (v) || valId == CLAP_INVALID_ID || bound == nullptr) return;
        valList.m.pop_open = 0;
        // as the knob would (the host keeps, saves it); [plaits-screen] while a step is held: that step's lock
        double cur = 0.0;
        const bool lock = knobs.heldStep && knobs.heldStep() >= 0 && knobs.lockRead && knobs.lockRead (valId, knobs.heldStep(), cur) > 0;
        if (! (lock && knobs.lockTurn (valId, (double) v - stepValue (valId)))) bound->setValue (valId, (double) v);
        lowWant = true;
        dockDirty = true;
        repaintAll();
    }

    // ---- [plaits-screen] an engine's low-resolution screen (e16_screen.pixel_scale) ------------------------------------
    plug::ScreenLevel level;
    juce::String levelFrom;                                                 // where the level's rule came from (setting / file text)
    bool lowWant = false;                                                   // render at the next chance (a level / step / value changed)
    int lowStep = -1, lowSent = -1, lowTurnSent = 0;                        // what host_state last said
    double lowSum = 0.0, lowTurnUntil = 0.0, lowFileAt = 0.0;
    float lowVals[E16_MAX_PARAMS] {};
    struct Stat { double from = 0, us = 0, usMax = 0; long frames = 0, calls = 0, px = 0, up = 0, late = 0, blocks = 0; } stat;
    bool low() const { return bound != nullptr && opened && scr.scale() > 1; }
public:
    // [picture] where an engine's low-resolution picture is on screen now (Shell: the theme leaves it alone); empty = none
    juce::Rectangle<int> pictureBox() const { return low() ? juce::Rectangle<int> (kX + scr.offX(), kY + scr.offY(), scr.width() * scr.scale(), scr.height() * scr.scale()) : juce::Rectangle<int>(); }
private:
    bool covered() const { return sndList.m.pop_open || pop.kind != POP_NONE || notesOpen || valList.m.pop_open || notesList.m.pop_open; }
    const e16_screen* engineScreen() const
    {
        const auto* I = bound != nullptr && ! fx ? e16clap::instrumentOf (bound->clapPlugin()) : nullptr;
        const auto* d = I ? I->description() : nullptr;
        return d && d->struct_size >= offsetof (e16_engine, screen) + sizeof (void*) ? d->screen : nullptr;
    }
    double stepValue (clap_id id) const                                     // what the held step plays, else the sound's value
    {
        double v = bound->value (id);
        const int hs = knobs.heldStep ? knobs.heldStep() : -1;
        if (hs >= 0 && knobs.lockRead) knobs.lockRead (id, hs, v);
        return v;
    }
    // every tick: the level from the load, a list the screen asked for, the test file, the log line
    void lowTick (double now)
    {
        if (now >= lowFileAt)
        {
            lowFileAt = now + 2.0;
            juce::String s = app.settings.screenLevel;
            char b[64] {};
            if (FILE* f = std::fopen ("/tmp/sp16_screenlevel", "r")) { if (std::fgets (b, sizeof b, f) != nullptr) s = juce::String (b).trim(); std::fclose (f); }
            if (s != levelFrom && level.parse (s.isEmpty() ? "auto" : s.toRawUTF8())) { levelFrom = s; logLine ("engine screen: level rule \"" + s + "\""); }
        }
        if (level.tick (now, app.loadPct, app.haveAudio ? (long) audio_xruns() : 0)) { lowState (now); lowWant = true; }
        if (auto* I = e16clap::instrumentOf (bound->clapPlugin()); I != nullptr && I->uiList >= 0) { const auto id = (clap_id) I->uiList; I->uiList = -1; openValueListOf (id); }
        if (stat.from == 0.0) { stat.from = now; stat.late = app.haveAudio ? (long) audio_xruns() : 0; stat.blocks = app.haveAudio ? (long) audio_blocks() : 0; }
        if (now - stat.from >= 10.0)
        {
            const long late = (app.haveAudio ? (long) audio_xruns() : 0) - stat.late, blocks = (app.haveAudio ? (long) audio_blocks() : 0) - stat.blocks;
            const double f = (double) juce::jmax (1L, stat.frames), c = (double) juce::jmax (1L, stat.calls);
            logLine (juce::String ("engine screen: level ") + plug::ScreenLevel::name (level.level) + (level.forced >= 0 ? " (forced)" : "") + ", load " + juce::String (app.loadPct)
                     + " %, level changes " + juce::String ((juce::int64) level.changes) + ", frames " + juce::String ((juce::int64) stat.frames) + " in " + juce::String (now - stat.from, 0)
                     + " s, drawn " + juce::String ((double) stat.px * scr.scale() * scr.scale() / f, 0) + " px a frame, upload " + juce::String ((double) stat.up / f, 0)
                     + " B a frame, render " + juce::String (stat.us / c, 0) + " us (max " + juce::String (stat.usMax, 0) + "), late blocks " + juce::String ((juce::int64) late)
                     + " of " + juce::String ((juce::int64) blocks) + " = " + juce::String (blocks > 0 ? 1000.0 * (double) late / (double) blocks : 0.0, 2) + " per 1000");
            stat = {}; level.changes = 0;
        }
    }
    // ten times a second and at once after an input: the level, the held step and its values, "being turned" to the engine
    void lowState (double now)
    {
        const auto* es = engineScreen();
        if (es == nullptr || es->struct_size < offsetof (e16_screen, host_state) + sizeof (void*) || es->host_state == nullptr) return;
        auto* I = e16clap::instrumentOf (bound->clapPlugin());
        if (I == nullptr) return;
        const int n = juce::jmin ((int) I->description()->param_count, (int) E16_MAX_PARAMS), hs = knobs.heldStep ? knobs.heldStep() : -1;
        double sum = 0.0;                                                   // a value turned anywhere (dock, Push, MIDI, OSC)
        for (int i = 0; i < n; ++i)
        {
            double v = I->base (i);
            if (hs >= 0 && knobs.lockRead) knobs.lockRead (I->param (i).id, hs, v);
            lowVals[i] = (float) v; sum += v * (double) (i + 1) * 1.37;
        }
        if (sum != lowSum && hs == lowStep && lowSent >= 0) lowTurnUntil = now + 0.3;
        const int turning = now < lowTurnUntil ? 1 : 0;
        const bool changed = sum != lowSum || hs != lowStep || level.level != lowSent || turning != lowTurnSent;
        lowSum = sum; lowStep = hs; lowSent = level.level; lowTurnSent = turning;
        if (! changed) return;
        e16_screen_state st { sizeof (e16_screen_state), level.level, hs, turning, hs >= 0 ? lowVals : nullptr, (uint32_t) n };
        es->host_state (I->engineMemory(), &st);
        lowWant = true;
    }
    void lowRendered (bool full)
    {
        const double us = (juce::Time::getMillisecondCounterHiRes() - lowT0) * 1000.0;
        stat.us += us; stat.usMax = juce::jmax (stat.usMax, us); ++stat.calls;
        readCaptions();
        if (scr.dirtyCount() == 0) return;
        ++stat.frames; ++renders;
        const int z = scr.scale();
        // the texture: the box of what changed (one upload call; not yet drawn ones join it), all of it after a full render
        juce::Rectangle<int> box;
        for (int i = 0; i < scr.dirtyCount(); ++i) { const auto d = scr.dirty (i); box = box.getUnion ({ d.x, d.y, d.w, d.h }); }
        if (full || (gpuDirty && gpuPart.isEmpty())) gpuPart = {}; else gpuPart = gpuPart.getUnion (box);
        gpuDirty = true;
        for (int i = 0; i < scr.dirtyCount(); ++i)
        {
            const auto d = scr.dirty (i);
            stat.px += (long) d.w * d.h;
            lowDirty.add ({ d.x, d.y, d.w, d.h });
            if (! full && ! initShown()) repaint ({ kX + scr.offX() + d.x * z, kY + scr.offY() + d.y * z, d.w * z, d.h * z });
        }
        if (full) repaint ({ kX, kY, kW, kH });
    }
    // ---- [initpage] at INIT: one plain picture for every instrument (plugin/InitPicture.h) instead of the engine's own ----
    InitPicture initPic; image_t initIm { InitPicture::W, InitPicture::H, initPic.px }; juce::Image initImg; bool initUp = false, initGpu = false; double initAt = 0.0;
public:
    bool initShown() const { auto* I = instrument(); return I != nullptr && hasScreen() && I->atInit(); }
private:
    static juce::Rectangle<int> initCap() { return { kX + kCapMargin, kY + kH - kCapMargin - kCapH, 42, kCapH }; }
    void initTick (double now)
    {
        const bool on = initShown();
        if (on != initUp) { initUp = on; initPic.built = false; if (! on) { lowWant = true; gpuDirty = true; gpuPart = {}; } repaintAll(); }
        if (! on || covered() || now - initAt < (low() ? juce::jmax (0.05, plug::ScreenLevel::frameGap (level.level)) : 0.066)) return;
        const float dt = (float) juce::jlimit (0.0, 0.25, now - initAt); initAt = now;
        float v[4] { .5f, .5f, .5f, .5f }; auto* I = instrument(); int n = 0;
        for (int i = 0; i < I->paramCount() && n < 4; ++i) if (const auto& p = I->param (i); ! I->isHostParam (i) && ! (p.flags & (E16_PARAM_STEPPED | E16_PARAM_HIDDEN)) && p.max > p.min) v[n++] = (I->base (i) - p.min) / (p.max - p.min);
        const bool first = ! initPic.built;
        if (! initPic.update (bound->takeUiPeak(), v, dt)) return;
        initGpu = true; initImg = {};
        repaint (first ? bodyBox() : juce::Rectangle<int> (kX, kY + InitPicture::kTop * InitPicture::Z, kW, (InitPicture::kBottom - InitPicture::kTop) * InitPicture::Z));
    }
    void drawInit (JuceRenderer& r, juce::Graphics& g)
    {
        if (! initPic.built) { const float v[4] { .5f, .5f, .5f, .5f }; initPic.update (0.0f, v, 0.0f); initGpu = true; initImg = {}; }
        if (r.gpuMode())
        {
            if (initGpu) { r.imageChanged (&initIm); initGpu = false; }
            r.run (g, [this] (emit_fn e, void* c) { draw_op_t o {}; o.kind = OP_IMAGE; o.im = &initIm; o.zoom = InitPicture::Z; o.opacity = 100; o.x = kX; o.y = kY; o.w = kW; o.h = kH; e (c, &o); });
        }
        else
        {
            if (initImg.isNull())
            {
                initImg = juce::Image (juce::Image::ARGB, InitPicture::W, InitPicture::H, false, juce::SoftwareImageType()); juce::Image::BitmapData bd (initImg, juce::Image::BitmapData::writeOnly);
                for (int y = 0; y < InitPicture::H; ++y) for (int x = 0; x < InitPicture::W; ++x) { const uint32_t q = initPic.px[y * InitPicture::W + x]; reinterpret_cast<juce::PixelARGB*> (bd.getLinePointer (y))[x].setARGB (255, (juce::uint8) (q >> 16), (juce::uint8) (q >> 8), (juce::uint8) q); }
            }
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality); g.drawImageTransformed (initImg, juce::AffineTransform::scale ((float) InitPicture::Z).translated ((float) kX, (float) kY));
        }
        const auto b = initCap(); if (! g.getClipBounds().intersects (b)) return;
        r.run (g, [&] (emit_fn e, void* c) { fillRect (e, c, b.getX(), b.getY(), b.getWidth(), b.getHeight(), 0xc00b0e14u); text (e, c, "INIT", b.getX() + 7, b.getBottom() - 6, b.getWidth() - 7, kCapSize, 0xffd7dde4u); });
    }
    juce::RectangleList<int> lowDirty;                                      // JUCE mode: canvas rectangles not yet in img
    double lowT0 = 0.0;
    // the changed rectangles are all inside the picture and nothing covers it: draw the picture alone
    bool lowPaint (JuceRenderer& r, juce::Graphics& g)
    {
        if (initShown() && ! covered() && ! picker.open()) { if (! bodyBox().contains (g.getClipBounds())) return false; drawInit (r, g); return true; }   // [initpage]
        if (! low() || covered() || picker.open()) return false;
        const juce::Rectangle<int> all (kX + scr.offX(), kY + scr.offY(), scr.width() * scr.scale(), scr.height() * scr.scale());
        if (! all.contains (g.getClipBounds())) return false;
        drawCanvas (r, g);
        drawCaptions (r, g);
        return true;
    }
    // [plaits-wide] the engine's captions (the model's name, a held step) in the app's own font over the picture, at full
    // resolution: asked for after every render, repainted only when one changed
    static constexpr int kCapSize = 13, kCapH = 20, kCapMargin = 6;
    struct Caption { juce::String text; bool lit = false; int64_t list = -1; juce::Rectangle<int> box; } caps[2];
    int nCaps = 0, capX = 0, capY = 0; int64_t capTap = -1;
    juce::Rectangle<int> gpuPart;                                           // canvas pixels not yet in the texture (empty + gpuDirty = all)
    void readCaptions()
    {
        e16_caption c[2] {};
        const int n = scr.captions (engineScreen(), e16clap::instrumentOf (bound->clapPlugin())->engineMemory(), c, 2);
        for (int i = 0; i < 2; ++i)
        {
            Caption k;
            if (i < n && c[i].text[0] != 0)
            {
                k.text = juce::String::fromUTF8 (c[i].text); if (auto* I = instrument(); I != nullptr && i == 0 && *I->soundName() && ! I->atInit()) k.text = E16_HAS_PRESETS (I->description()) ? juce::String (I->soundName()) : k.text + ": " + I->soundName();   // [initpage] the player's name for it
                k.lit = c[i].lit != 0; k.list = c[i].list_param;
                text_set_xscale (90); const int w = text_width (k.text.toRawUTF8(), kCapSize) + 14; text_set_xscale (100);
                k.box = { c[i].place == 1 ? kX + kW - kCapMargin - w : kX + kCapMargin, kY + kH - kCapMargin - kCapH, w, kCapH };
            }
            if (k.text == caps[i].text && k.lit == caps[i].lit && k.box == caps[i].box) { caps[i].list = k.list; continue; }
            if (! caps[i].box.isEmpty()) repaint (caps[i].box);
            if (! k.box.isEmpty()) repaint (k.box);
            caps[i] = k;
        }
        nCaps = n;
    }
    void drawCaptions (JuceRenderer& r, juce::Graphics& g)
    {
        for (int i = 0; i < nCaps; ++i)
        {
            const auto& k = caps[i];
            if (k.text.isEmpty() || ! g.getClipBounds().intersects (k.box)) continue;
            r.run (g, [&] (emit_fn e, void* c)
            {
                fillRect (e, c, k.box.getX(), k.box.getY(), k.box.getWidth(), k.box.getHeight(), 0xc00b0e14u);
                text (e, c, k.text, k.box.getX() + 7, k.box.getBottom() - 6, k.box.getWidth() - 7, kCapSize, k.lit ? 0xffffd166u : 0xffd7dde4u);
            });
        }
    }
    void capDown (int x, int y)                                             // a tap on a caption opens its parameter's list
    {
        capX = x; capY = y; capTap = -1;
        if (low()) for (int i = 0; i < nCaps; ++i) if (caps[i].list >= 0 && caps[i].box.expanded (8, 10).contains (x, y)) capTap = caps[i].list;
    }
    void drawCanvas (JuceRenderer& r, juce::Graphics& g)
    {
        if (! low())
        {
            if (r.gpuMode())
                r.run (g, [this] (emit_fn e, void* c) { draw_op_t o {}; o.kind = OP_IMAGE; o.im = &im; o.x = kX; o.y = kY; o.w = kW; o.h = kH; o.opacity = 100; e (c, &o); });
            else { syncImage(); g.drawImageAt (img, kX, kY); }
            return;
        }
        if (r.gpuMode())
        {
            lowDirty.clear(); if (! img.isNull()) img = juce::Image();       // the CPU image is made anew if the GPU view stops
            r.run (g, [this] (emit_fn e, void* c)
            {
                draw_op_t o {}; o.kind = OP_IMAGE; o.im = &im; o.zoom = scr.scale(); o.opacity = 100;
                o.x = kX + scr.offX(); o.y = kY + scr.offY(); o.w = im.w * o.zoom; o.h = im.h * o.zoom; e (c, &o);
            });
            return;
        }
        growTiles();
        g.drawImageAt (img, kX, kY);
    }
    // JUCE mode: the changed rectangles enlarged into img; whole pixels, one row built and copied
    void growTiles()
    {
        const int z = scr.scale();
        if (img.isNull()) { img = juce::Image (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType()); lowDirty.clear(); lowDirty.add ({ 0, 0, scr.width(), scr.height() }); }
        for (auto& d : lowDirty)
        {
            const int x = scr.offX() + d.getX() * z, y = scr.offY() + d.getY() * z, w = d.getWidth() * z, h = d.getHeight() * z;
            juce::Image::BitmapData bd (img, x, y, w, h, juce::Image::BitmapData::writeOnly);
            for (int j = 0; j < d.getHeight(); ++j)
            {
                const uint32_t* s = scr.pixels() + (size_t) (d.getY() + j) * scr.width() + d.getX();
                auto* row = reinterpret_cast<uint32_t*> (bd.getLinePointer (j * z));
                juce::PixelARGB q;
                for (int i = 0; i < d.getWidth(); ++i)
                {
                    const uint32_t v = s[i];
                    q.setARGB (255, (juce::uint8) (v >> 16), (juce::uint8) (v >> 8), (juce::uint8) v);
                    const uint32_t raw = q.getNativeARGB();
                    for (int k = 0; k < z; ++k) *row++ = raw;
                }
                for (int k = 1; k < z; ++k) std::memcpy (bd.getLinePointer (j * z + k), bd.getLinePointer (j * z), (size_t) w * 4);
            }
        }
        lowDirty.clear();
    }

    // ---- drawing without a screen / the caption -----------------------------------------------------------------------
    // [uipolish] the caption was squeezed between the header and the body (18,96, 14 px): the plug-in's name is now the
    // body's title (no own screen; the screen names itself), level with SELECT PLUGIN; the knob page goes in the dock tab
    void walkCaption (emit_fn e, void* c)
    {
        if (bound != nullptr && hasScreen()) return;
        juce::String s = bound != nullptr ? juce::String (bound->info().name).toUpperCase() : juce::String (instTrack() ? "INSTRUMENT" : "PLUGIN");
        if (fx) s = "PLUGIN FX: " + s;
        if (knobs.step >= 0) s << "   STEP " << (knobs.step + 1);              // [locksview] the values are that step's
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
                text (e, c, knobs.labels[k], x, y, 240, 16, knobs.locked[k] ? 0xffb53839u : 0xff9aa6b2u);   // [locksview] red = this step's lock
                text (e, c, knobs.knob[k].value, x, y + 30, 240, 24, 0xffffffffu);
            }
        }
        const auto sb = selectBox();
        if (! sb.isEmpty())
        {
            skin_sliced ("p0001_genbtn", "1nrm", sb.getX(), sb.getY(), sb.getWidth(), sb.getHeight(), e, c);   // [uipolish] the skin's button, not a flat fill
            text (e, c, instTrack() ? "SELECT INSTRUMENT" : "SELECT PLUGIN", sb.getX(), sb.getY() + 26, sb.getWidth(), 15, 0xffffffffu, 1);
        }
    }

    // ---- [plugnotes] NOTES: CAPTURE / NOTE THRU / PLUGIN SEQ OFF -------------------------------------------------------
    bool notesOpen = false, offer = false;
    int notesTicks = 0, notesSeen = -1, notesKind = 0;                       // notesKind: 0 CAPTURE, 1 NOTE THRU, 2 MIDI FX, 3 CHANNEL list, 4 CAPTURE TO, 5 OCTAVE
    tt::BigList notesList;
    std::vector<int> thruRows;
    bool notesShown() const { return ! fx && app.tm.plugin_track; }
    bool instTrack() const { return ! fx && ttype::of (tracks::track (app, track)) == ttype::Instrument; }   // [instruments]
    // [globalkey] KEY (GLOBAL KEY page) + NOTES when the GLOBAL KEY feature is on, else NOTES alone. [plughdr] in the TRACK
    // TYPE box's place, 504..640 (they covered BYPASS, 646..782: user 2026-12-21)
    bool keyShown() const { return notesShown() && feat::on (feat::GlobalKey); }
    juce::Rectangle<int> keyBox() const { return keyShown() ? juce::Rectangle<int> (504, 36, 66, 50) : juce::Rectangle<int>(); }
    juce::Rectangle<int> notesBox() const { return ! notesShown() ? juce::Rectangle<int>() : keyShown() ? juce::Rectangle<int> (574, 36, 66, 50) : juce::Rectangle<int> (504, 36, 136, 50); }
    void walkKeyButton (emit_fn e, void* c)
    {
        const auto b = keyBox();
        if (b.isEmpty() || app.project == nullptr) return;
        skin_sliced ("p0001_genbtn", "1nrm", b.getX(), b.getY(), b.getWidth(), b.getHeight(), e, c);
        const bool on = gkey::isOn (app.project->tree) && gkey::project (app.project->tree).on();
        if (on && gkey::follows (tracks::track (app, track))) skin_sliced ("p0021_indicator", "on", b.getX() + 6, b.getY() + 5, b.getWidth() - 12, 4, e, c);
        text (e, c, "KEY", b.getX(), b.getY() + 23, b.getWidth(), 12, 0xffcbd0dbu, 1);
        const auto k = gkey::unpack ((int) (app.engine.globalKey().now.load() & 0xff));
        const auto pk = gkey::project (app.project->tree);
        // a generator that cannot take the key (its key / scale params do not map): OWN (its own notes keep its key)
        const bool own = on && gkey::follows (tracks::track (app, track)) && gkplug::ownFollows (track) == 0;
        text (e, c, on && gkey::follows (tracks::track (app, track)) && gkplug::listening (track) ? juce::String ("LISTENS") : own ? juce::String ("OWN") : on && k.on() ? juce::String (mkey::standardName (k)) : pk.on() ? juce::String (mkey::standardName (pk)) : juce::String ("OFF"),
              b.getX(), b.getY() + 41, b.getWidth(), 14, own ? 0xff8a96a3u : 0xffffffffu, 1);
    }
    // ---- [sounds] SOUNDS (left half of BYPASS' box on an INSTRUMENT track): INIT, SAVE, MY SOUNDS, the same for every engine ----------------
    e16::Instrument* instrument() const { return bound != nullptr && ! fx ? const_cast<e16::Instrument*> (e16clap::instrumentOf (bound->clapPlugin())) : nullptr; }
    bool instShown() const { return notesShown() && instrument() != nullptr; }
    juce::Rectangle<int> soundBox() const { return instShown() ? juce::Rectangle<int> (646, 36, 66, 50) : juce::Rectangle<int>(); }
    static juce::Rectangle<int> bypassBox() { return { 716, 36, 66, 50 }; }
    void walkSoundButton (emit_fn e, void* c)
    {
        if (! instShown()) return;
        fillRect (e, c, 644, 34, 140, 54, 0xff000000u);                      // the header's wide BYPASS makes room
        const auto b = soundBox(), q = bypassBox();
        skin_sliced ("p0001_genbtn", "1nrm", b.getX(), b.getY(), b.getWidth(), b.getHeight(), e, c);
        text (e, c, "SOUNDS", b.getX(), b.getY() + 31, b.getWidth(), 14, 0xffffffffu, 1);
        skin_sliced ("p0001_genbtn", "1nrm", q.getX(), q.getY(), q.getWidth(), q.getHeight(), e, c);
        skin_sliced ("p0021_indicator", app.plugins != nullptr && app.plugins->bypassed (track, fx) ? "on" : "off", q.getX() + 6, q.getY() + 5, q.getWidth() - 12, 4, e, c);
        text (e, c, "BYPASS", q.getX(), q.getY() + 31, q.getWidth(), 14, 0xffffffffu, 1);
    }
    tt::BigList sndList; popup_t pop {};
    std::vector<sounds::Item> mine; int pendIndex = -1;
    enum class Pend { None, Save, Overwrite, Delete } pend = Pend::None;
    juce::String popTitle, popLine, pendName;
    struct Before { std::string text; uint32_t of = 0; }; std::map<int, Before> soundBefore;   // of = the very instance it was (E16Instrument serial): another instrument or song drops it
    bool hasBefore() const { const auto it = soundBefore.find (track); return it != soundBefore.end() && instrument() != nullptr && it->second.of == instrument()->serial; }
    //                                 // per track: what it was before INIT / MY SOUNDS
    static constexpr int kInit = 1, kSave = 2, kBefore = 3, kNew = 4, kMine = 100, kReady = 1000, kPreset = 2000;   // kReady + index of the model, kPreset + value
    // the MODEL's name (its folder of MY SOUNDS); empty = an engine without models
    juce::String modelName() const { auto* I = instrument(); const auto* D = I->description(); const int m = I->model(); return m >= 0 && m < (int) D->model_count && D->models[m].name != nullptr ? juce::String (D->models[m].name) : juce::String(); }
    bool ownModel (const sounds::Item& q) const { return q.model == juce::File::createLegalFileName (modelName()); }
    // an engine whose ready-made sounds are PRESETs (ELEMENTS): the ones of the model it stands at
    std::vector<std::pair<int, const char*>> presetsHere() const
    {
        std::vector<std::pair<int, const char*>> v; auto* I = instrument(); const auto* D = I->description(); if (! E16_HAS_PRESETS (D)) return v;
        int prm = -1, mdl = -1; for (int i = 0; i < (int) D->param_count; ++i) { if (D->params[i].flags & E16_PARAM_PRESET) prm = i; if (D->params[i].flags & E16_PARAM_MODEL) mdl = i; }
        if (prm < 0 || D->params[prm].value_names == nullptr) return v;
        for (int k = (int) D->params[prm].min; k <= (int) D->params[prm].max; ++k)
        {
            float to[E16_MAX_PARAMS]; uint8_t set[E16_MAX_PARAMS] = {}; if (! D->preset_values (k, to, set, D->param_count)) continue;
            if (mdl < 0 || ! set[mdl] || (int) to[mdl] == I->model()) v.push_back ({ k, D->params[prm].value_names[k - (int) D->params[prm].min] });
        }
        return v;
    }
    const char* engineId() const { return instrument()->description()->id; }
    // SAVE THIS SOUND: into this model's sounds, a new one or in place of one that is there
    bool saveTo = false;
    void openSaveTo()
    {
        openSounds(); saveTo = true; const auto rows = sndList.rows; const auto tags = sndList.tag; sndList.clear(); sndList.add ("NEW SOUND", kNew);
        const auto m = modelName(); sndList.add ("OR IN PLACE OF", -1);
        for (size_t i = 0; i < rows.size(); ++i) { const int v = tags[i]; if (v >= kReady || (v >= kMine && ownModel (mine[(size_t) (v - kMine)]))) sndList.add (rows[i], v); }
        if (sndList.count() == 2) { sndList.m.pop_open = 0; saveTo = false; askName(); return; }
        sndList.open (("SAVE TO " + (m.isEmpty() ? juce::String (bound->info().name).toUpperCase() : m) + " SOUNDS").toStdString(), 0); repaintAll();
    }
    void openSounds()
    {
        if (! instShown()) return;
        saveTo = false;
        if (touching) { touching = false; sendTouch (SIXTEEN_TOUCH_UP, -1, -1); }
        const auto m = modelName(), of = m.isEmpty() ? juce::String() : m + " "; auto* I = instrument();
        mine = sounds::list (engineId(), m); sndList.clear();
        sndList.add ("INIT (A PLAIN START)", kInit); sndList.add ("SAVE THIS SOUND", kSave);
        if (hasBefore()) sndList.add ("BACK TO THE SOUND BEFORE", kBefore);
        int first = 1; bool own = false, other = false; for (auto& q : mine) (ownModel (q) ? own : other) = true;
        sndList.add ((own ? "MY " + of + "SOUNDS (SHIFT = DELETE)" : "MY " + of + "SOUNDS: NONE SAVED YET").toStdString(), -1); if (own) first = sndList.count();
        for (int i = 0; i < (int) mine.size(); ++i) if (ownModel (mine[(size_t) i])) sndList.add (mine[(size_t) i].name.toStdString(), kMine + i);
        const auto ps = presetsHere(); const char* nm = nullptr;
        if (! ps.empty() || I->modelSound (I->model(), 1)) sndList.add (("READY-MADE " + of + "SOUNDS").toStdString(), -1);
        const auto yours = [&] (const juce::String& n) { for (auto& q : mine) if (ownModel (q) && q.name.equalsIgnoreCase (sounds::cleanName (n))) return true; return false; };   // yours stands in its place
        for (int i = 1; i < 500 && I->modelSound (I->model(), i, &nm); ++i) if (const auto n = juce::String (nm).toUpperCase(); ! yours (n)) sndList.add (n.toStdString(), kReady + i);
        for (auto& q : ps) if (! yours (q.second)) sndList.add (q.second, kPreset + q.first);
        if (other) sndList.add ("MY SOUNDS OF OTHER MODELS", -1);
        for (int i = 0; i < (int) mine.size(); ++i) if (const auto& q = mine[(size_t) i]; ! ownModel (q)) sndList.add ((q.model + ": " + q.name).toStdString(), kMine + i);
        sndList.open ((juce::String (bound->info().name).toUpperCase() + " SOUNDS").toStdString(), first);
        repaintAll();
    }
    void loadSound (const std::string& t, const char* what, const std::string& name)
    {
        std::string now; if (t.empty() || ! bound->saveState (now)) return;
        bool ok = false; if (app.plugins != nullptr) app.plugins->quietly (track, [&] { ok = bound->loadState (sounds::withPart (t, now)); });   // [sndfix]
        if (! ok) { message ("SOUNDS", "This sound could not be loaded."); return; }
        instrument()->setSoundName (name.c_str()); soundBefore[track] = { now, instrument()->serial }; logLine (juce::String ("sounds: track ") + juce::String (track + 1) + " " + what);
        lowWant = true; dockDirty = true; repaintAll();
    }
    void pickSound (int row, bool shift)
    {
        if (row < 0 || row >= sndList.m.pop_n || ! instShown()) return;
        const int v = sndList.tag[(size_t) row]; if (tt::BigList::skips (v)) return;
        if (shift && (saveTo || v < kMine || v >= kReady)) return;
        sndList.m.pop_open = 0;
        if (v == kSave) { openSaveTo(); return; }
        if (v == kNew) { askName(); return; }
        if (saveTo) { pendName = v >= kMine && v < kReady ? mine[(size_t) (v - kMine)].name : sounds::cleanName (juce::String (sndList.rows[(size_t) row])); ask (Pend::Overwrite, POP_CONFIRM, "SAVE SOUND", "Put your sound in place of " + pendName + "?"); return; }
        if (v == kBefore) { const auto t = soundBefore[track].text; loadSound (t, "back to the sound before", sounds::nameIn (t)); }
        else if (v == kInit)
        {
            auto* I = instrument(); std::string now; bound->saveState (now); loadSound (sounds::initText (*I, now), "INIT", "INIT"); if (I->setModelSound (0)) { lowWant = true; dockDirty = true; }
        }
        else if (v >= kReady)                                                // [modelsounds] ready-made
        {
            auto* I = instrument(); std::string now; bound->saveState (now); bool done = false;
            if (v < kPreset) { done = I->setModelSound (v - kReady); if (done) I->setSoundName (sndList.rows[(size_t) row].c_str()); }
            else for (int i = 0; i < I->paramCount(); ++i) if (! I->isHostParam (i) && (I->param (i).flags & E16_PARAM_PRESET)) { if (I->base (i) == (float) (v - kPreset)) I->setBase (i, I->param (i).max == I->base (i) ? I->param (i).min : I->param (i).max); I->setByPlayer (i, (float) (v - kPreset)); done = true; }
            if (done) { soundBefore[track] = { now, I->serial }; lowWant = true; dockDirty = true; logLine (juce::String ("sounds: track ") + juce::String (track + 1) + " ready-made " + sndList.rows[(size_t) row].c_str()); }
        }
        else if (v - kMine < (int) mine.size())
        {
            pendIndex = v - kMine; const auto& q = mine[(size_t) pendIndex];
            if (shift) { ask (Pend::Delete, POP_CONFIRM, "DELETE SOUND", q.name + "?"); return; }
            const auto t = sounds::load (engineId(), q.file); if (t.empty()) message ("SOUNDS", "This file is not a sound of this instrument."); else loadSound (t, q.name.toRawUTF8(), q.name.toStdString());
        }
        repaintAll();
    }
    void ask (Pend p, int kind, const juce::String& title, const juce::String& line)
    {
        pend = p; popTitle = title; popLine = line; pop = {}; pop.kind = kind; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLine.toRawUTF8();
        if (kind == POP_MESSAGE) pop.buttons[0] = "OK"; else { pop.buttons[0] = "CANCEL"; pop.buttons[1] = kind == POP_NAME ? "SAVE" : "OK"; }
        repaintAll();
    }
    void message (const juce::String& title, const juce::String& line) { ask (Pend::None, POP_MESSAGE, title, line); }
    void askName()
    {
        ask (Pend::Save, POP_NAME, "SAVE SOUND", "Save as:"); pop.measure = &smpui::NameKeys::measure;
        int n = 1; for (auto& q : mine) n += ownModel (q) ? 1 : 0; const auto taken = [this] (const juce::String& s) { for (auto& q : mine) if (ownModel (q) && q.name.equalsIgnoreCase (s)) return true; return false; };
        while (taken ("SOUND " + juce::String (n))) ++n;
        std::snprintf (pop.text, sizeof pop.text, "SOUND %d", n); pop.caret = (int) std::strlen (pop.text); pop.layer = 0; pop.caps = app.held ("shift") ? 1 : 0;
    }
    void popOk()
    {
        const auto was = pend; pend = Pend::None;
        if (pop.kind == POP_MESSAGE || ! instShown()) { pop.kind = POP_NONE; repaintAll(); return; }
        if (was == Pend::Delete)
        {
            pop.kind = POP_NONE; if (pendIndex >= 0 && pendIndex < (int) mine.size()) { mine[(size_t) pendIndex].file.deleteFile(); logLine ("sounds: deleted " + mine[(size_t) pendIndex].name); }
            openSounds(); return;
        }
        if (was != Pend::Save && was != Pend::Overwrite) { pop.kind = POP_NONE; repaintAll(); return; }
        const auto name = was == Pend::Save ? sounds::cleanName (juce::String (pop.text)) : pendName;
        if (name.isEmpty()) { pend = was; return; }
        bool same = false; for (auto& q : mine) same |= ownModel (q) && q.name.equalsIgnoreCase (name);
        if (was == Pend::Save && same) { pendName = name; ask (Pend::Overwrite, POP_CONFIRM, "SAVE SOUND", name + " exists. Replace it?"); return; }
        if (! same && (int) mine.size() >= sounds::kMax) { message ("SAVE SOUND", "200 sounds is the most. Delete one first."); return; }
        if (same) for (auto& q : mine) if (ownModel (q) && q.name.equalsIgnoreCase (name) && q.name != name) q.file.deleteFile();
        std::string t; if (! bound->saveState (t) || ! sounds::save (engineId(), modelName(), name, t)) { message ("SAVE SOUND", "Could not write the sound."); return; }
        instrument()->setSoundName (name.toRawUTF8()); lowWant = true;
        message ("SAVE SOUND", "Saved " + name + ". You find it under SOUNDS, in every project.");
    }
    static constexpr int kRows = 5;                                          // CHANNEL CAPTURE NOTE THRU, PLUGIN SEQ | MIDI FX, SCALE PADS
    static juce::Rectangle<int> rowBtn (int r) { return { 430, 114 + r * 52, 330, 44 }; }
    // [multitrack] the CAPTURE row holds two buttons: CAPTURE (mode) and CAPTURE TO (THIS TRACK / SPLIT BY CH)
    static juce::Rectangle<int> halfBtn (int r, int k) { return rowBtn (r).withWidth (162).translated (168 * k, 0); }
    static juce::Rectangle<int> capBtn() { return halfBtn (1, 0); }
    static juce::Rectangle<int> capToBtn() { return halfBtn (1, 1); }
    // [padoct] PLUGIN SEQ | MIDI FX share a row (without the MIDI FX feature PLUGIN SEQ keeps it), SCALE PADS: OCTAVE | SET SCALE
    static bool split (int r) { return r == 1 || r == 3 || r == 4; }
    static juce::Rectangle<int> seqBtn() { return feat::on (feat::MidiFx) ? halfBtn (3, 0) : rowBtn (3); }
    static juce::Rectangle<int> mfxBtn() { return feat::on (feat::MidiFx) ? halfBtn (3, 1) : juce::Rectangle<int>(); }
    static juce::Rectangle<int> octBtn() { return halfBtn (4, 0); }
    static juce::Rectangle<int> scaleBtn() { return halfBtn (4, 1); }
    void openOctaveList()
    {
        if (padoct::blocked (app, track).isNotEmpty()) return;              // DRUM MAP: disabled
        notesKind = 5; notesList.clear();
        for (int o = padoct::kMax; o >= -padoct::kMax; --o) notesList.add (padoct::text (o).toStdString(), o + 100);
        notesList.open (("OCTAVE " + padoct::who (app, track)).toStdString(), padoct::kMax - padoct::get (app, track));
        repaintAll();
    }
    juce::String scaleValue()                                                // what the SCALE pads are set to
    {
        const auto td = tracks::track (app, track);
        if (feat::on (feat::Chords) && chords::Bank::padChords (td)) return "CHORDS";
        const auto ss = td.getChildWithName ("ScaleSettingMidi");
        if ((int) ss.getProperty ("sp16DrumOn", 0) == 1) return "DRUM MAP";
        return juce::String (pads::scaleShown (pads::scaleIndex (ss.getProperty ("scaleTypeMidi", "Chromatic").toString().toRawUTF8()))).toUpperCase();
    }
    // a half-width button: its name small on top, the value under it
    void walkHalf (emit_fn e, void* c, juce::Rectangle<int> b, const char* name, const juce::String& value, bool lamp, bool dim = false)
    {
        skin_sliced ("p0001_genbtn", "1nrm", b.getX(), b.getY(), b.getWidth(), b.getHeight(), e, c);
        if (lamp) skin_sliced ("p0021_indicator", "on", b.getX() + 6, b.getY() + 5, b.getWidth() - 12, 4, e, c);
        text (e, c, name, b.getX() + 6, b.getY() + 20, b.getWidth() - 12, 11, 0xff84868cu, 1);
        text (e, c, value, b.getX() + 6, b.getY() + 37, b.getWidth() - 12, 14, dim ? 0xff6a6f78u : 0xffffffffu, 1);
    }
    std::vector<unsigned char> notesFlag;
    void openNotes() { notesOpen = true; if (touching) { touching = false; sendTouch (SIXTEEN_TOUCH_UP, -1, -1); } repaintAll(); }   // the screen stays bound (hidden)
    void closeNotes()
    {
        notesOpen = false; offer = false; notesList.m.pop_open = 0;
        plugnotes::capture().offerSeqOff[track] = false;
        repaintAll();
    }
    void openCaptureList()
    {
        notesKind = 0; notesList.clear();
        for (int m = 0; m < plugnotes::Capture::kModes; ++m) notesList.add (plugnotes::Capture::modeName (m), m);
        notesList.open ("CAPTURE", plugnotes::capture().mode[track]);
        repaintAll();
    }
    void openCaptureToList()                                                 // [multitrack] CAPTURE TO
    {
        notesKind = 4; notesList.clear();
        for (int m = 0; m < plugnotes::Capture::kToModes; ++m) notesList.add (plugnotes::Capture::toName (m), m);
        notesList.open ("CAPTURE TO", plugnotes::capture().to[track]);
        repaintAll();
    }
    void openThruList()
    {
        notesKind = 1; notesList.clear(); thruRows.clear(); notesFlag.clear();
        const int cur = plugnotes::thruOf (tracks::track (app, track));
        const auto g = plugnotes::graph (app);                               // [multitrack] a choice closing a loop: disabled
        int curRow = 0;
        auto add = [&] (const juce::String& name, int target, bool off = false)
        {
            if (target == cur) curRow = (int) notesList.rows.size();
            notesList.add (name.toStdString(), off ? tt::BigList::kDisabled : (int) thruRows.size()); thruRows.push_back (target); notesFlag.push_back (off ? 1 : 0);
        };
        add ("OFF", -1);
        for (int t = 0; t < 16; ++t)
        {
            if (t == track || ! plugnotes::thruTarget (app, t)) continue;
            const auto ty = ttype::of (tracks::track (app, t));
            const bool loop = g.thruLoops (track, t);
            add ("TRACK " + juce::String (t + 1) + juce::String::fromUTF8 (" \xc2\xb7 ") + (ty == ttype::Instrument ? "INSTRUMENT" : ty == ttype::Plugin ? "PLUGIN" : ty == ttype::As1 ? "TORAIZ AS-1" : "MIDI") + (loop ? " (LOOP)" : ""), t, loop);
        }
        for (int ch = 0; ch < 16; ++ch) add ("MIDI OUT CH." + juce::String (ch + 1), 16 + ch);
        notesList.open ("NOTE THRU", curRow);
        notesList.m.pop_flag = notesFlag.data();
        repaintAll();
    }
    void openChannelList()                                                   // the CHANNEL notes into the plug-in use
    {
        notesKind = 3; notesList.clear();
        for (int ch = 1; ch <= 16; ++ch) notesList.add ("CHANNEL " + std::to_string (ch), ch);
        notesList.open ("CHANNEL", plugnotes::channelOf (tracks::track (app, track)) - 1);
        repaintAll();
    }
    void openMfxList()                                                       // MIDI FX1..3 -> that slot's full page
    {
        notesKind = 2; notesList.clear();
        mfxui::refreshRows (app);
        for (int sl = 0; sl < 3; ++sl) notesList.add (("MIDI FX" + juce::String (sl + 1) + "  " + juce::String (app.tm.mfx_text[sl])).toStdString(), sl);
        notesList.open ("MIDI FX", 0);
        repaintAll();
    }
    void pickNotes (int row)
    {
        if (row < 0 || row >= notesList.m.pop_n) return;
        const int tag = notesList.tag[(size_t) row];
        if (tt::BigList::skips (tag)) return;                               // [multitrack] a disabled row
        notesList.m.pop_open = 0;
        if (notesKind == 4) { plugnotes::capture().to[track] = juce::jlimit (0, plugnotes::Capture::kToModes - 1, tag); logLine ("PLUGIN: track " + juce::String (track + 1) + " CAPTURE TO " + plugnotes::Capture::toName (tag)); repaintAll(); return; }
        if (notesKind == 5) { padoct::set (app, track, tag - 100); repaintAll(); return; }   // [padoct]
        if (notesKind == 2) { notesOpen = false; app.go (tag == 0 ? PageId::MfxFull1 : tag == 1 ? PageId::MfxFull2 : PageId::MfxFull3); return; }
        if (notesKind == 3) plugnotes::setChannel (app, track, tag);
        else if (notesKind == 0) plugnotes::capture().setMode (app, track, tag);
        else if (tag >= 0 && tag < (int) thruRows.size()) plugnotes::setThru (app, track, thruRows[(size_t) tag]);
        repaintAll();
    }
    void seqOffPressed()
    {
        auto* in = inst();
        if (plugnotes::seqParam (in) < 0) return;                           // disabled: no such parameter
        plugnotes::seqOff (in);
        plugnotes::capture().offerSeqOff[track] = false; offer = false;
        repaintAll();
    }
    void walkNotesButton (emit_fn e, void* c)
    {
        const auto b = notesBox();
        if (b.isEmpty()) return;
        skin_sliced ("p0001_genbtn", "1nrm", b.getX(), b.getY(), b.getWidth(), b.getHeight(), e, c);
        if (notesOpen || plugnotes::capture().mode[track] != 0) skin_sliced ("p0021_indicator", "on", b.getX() + 6, b.getY() + 5, b.getWidth() - 12, 4, e, c);
        text (e, c, "NOTES", b.getX(), b.getY() + 31, b.getWidth(), 15, 0xffffffffu, 1);
    }
    void walkNotes (emit_fn e, void* c)
    {
        fillRect (e, c, 18, 108, 764, 274, 0xff0c1014u);
        auto& cap = plugnotes::capture();
        auto* in = inst();
        const bool hasSeq = plugnotes::seqParam (in) >= 0;
        int mfxUsed = 0;
        for (int sl = 0; sl < 3; ++sl) mfxUsed += mfxtree::type (tracks::track (app, track), sl) != nullptr ? 1 : 0;
        juce::String parts;                                                  // [multitrack] "PARTS  CH.2 T10  CH.3 T12"
        {
            const auto g = plugnotes::graph (app);
            for (int ch = 0; ch < 16; ++ch)
                for (int t = 0; t < 16; ++t)
                    if (g.live (t) && g.route[t].track == track && g.route[t].ch == ch) parts << "  CH." << (ch + 1) << " T" << (t + 1);
            if (parts.isNotEmpty()) parts = "PARTS" + parts;
        }
        const juce::String labels[kRows] = { "CHANNEL", "CAPTURE", "NOTE THRU", feat::on (feat::MidiFx) ? "PLUGIN SEQ, MIDI FX" : "PLUGIN SEQ", "SCALE PADS" };
        const juce::String values[kRows] = { juce::String (plugnotes::channelOf (tracks::track (app, track))),
                                             plugnotes::Capture::modeName (cap.mode[track]), plugnotes::thruName (plugnotes::thruOf (tracks::track (app, track))), {}, {} };
        for (int r = 0; r < kRows; ++r)
        {
            const auto b = rowBtn (r);
            if (r == 0 && parts.isNotEmpty())                                // [multitrack] the PARTS routed in (read only)
            {
                text (e, c, labels[r], 40, b.getY() + 21, 360, 18, 0xffcbd0dbu);
                text (e, c, parts, 40, b.getY() + 40, 380, 12, 0xff84868cu);
            }
            else text (e, c, labels[r], 40, b.getY() + 29, 360, 18, 0xffcbd0dbu);
            if (r == 1)                                                      // [multitrack] CAPTURE | CAPTURE TO
            {
                walkHalf (e, c, capBtn(), "CAPTURE", plugnotes::Capture::modeName (cap.mode[track]), cap.mode[track] != 0);
                walkHalf (e, c, capToBtn(), "CAPTURE TO", plugnotes::Capture::toName (cap.to[track]), cap.to[track] != 0);
            }
            else if (r == 3)
            {
                walkHalf (e, c, seqBtn(), "PLUGIN SEQ", hasSeq ? (plugnotes::seqRunning (in) ? "SEQ OFF" : "SEQ IS OFF") : "NOT AVAILABLE", offer && hasSeq, ! hasSeq || ! plugnotes::seqRunning (in));
                if (! mfxBtn().isEmpty()) walkHalf (e, c, mfxBtn(), "MIDI FX", mfxUsed == 0 ? juce::String ("NONE") : juce::String (mfxUsed) + (mfxUsed == 1 ? " SLOT" : " SLOTS"), mfxUsed > 0);
            }
            else if (r == 4)                                                 // [padoct]
            {
                const auto no = padoct::blocked (app, track);
                const int oct = padoct::get (app, track);
                walkHalf (e, c, octBtn(), "OCTAVE", no.isNotEmpty() ? juce::String ("NOT AVAILABLE") : (app.engine.playSlot (track) > 0 ? padoct::who (app, track) + "  " : juce::String()) + padoct::text (oct),
                          no.isEmpty() && oct != 0, no.isNotEmpty());
                walkHalf (e, c, scaleBtn(), "SET SCALE", scaleValue(), false);
            }
            if (split (r)) { if (r < kRows - 1) fillRect (e, c, 30, b.getY() + 48, 740, 1, 0xff2a3038u); continue; }
            skin_sliced ("p0001_genbtn", "1nrm", b.getX(), b.getY(), b.getWidth(), b.getHeight(), e, c);
            const bool lamp = r == 2 && plugnotes::thruOf (tracks::track (app, track)) >= 0;
            if (lamp) skin_sliced ("p0021_indicator", "on", b.getX() + 6, b.getY() + 5, b.getWidth() - 12, 4, e, c);
            text (e, c, values[r], b.getX(), b.getY() + 28, b.getWidth(), 15, 0xffffffffu, 1);
            if (r < kRows - 1) fillRect (e, c, 30, b.getY() + 48, 740, 1, 0xff2a3038u);
        }
        // one short status line (UI_STYLE 3)
        juce::String st;
        if (offer && ! hasSeq) st = "STOP THE PLUG-IN'S OWN SEQUENCER";
        else if (cap.mode[track] != 0 && ! (app.seq != nullptr && app.seq->isRecording())) st = "ARM REC TO CAPTURE";
        else if ((cap.mode[track] != 0 || offer) && cap.to[track] == 1 && cap.splitStatus (track).isNotEmpty()) st = cap.splitStatus (track);   // [multitrack]
        else if (cap.mode[track] != 0 || offer) st = juce::String (cap.capturedCount (track)) + " NOTES CAPTURED";
        else if (in != nullptr && in->noteOutPortCount() == 0) st = "THIS PLUG-IN HAS NO NOTE OUTPUT";
        if (st.isNotEmpty()) text (e, c, st, 40, 378, 720, 14, 0xffced3deu);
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
