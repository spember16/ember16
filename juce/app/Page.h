// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// A screen of the app (HOME, UTILITY, ...). The shell owns all pages, shows one at a time and routes input to it.
// Global controls the shell handles first: PLAY / STOP, the gear (UTILITY), HOME; pads play their tracks unless the
// page claims them (wantsPads). Everything else goes to the current page. All calls are on the UI thread.
#pragma once
#include "push/PushPicData.h"      // [pushlook2] push::FxPic
#include "AppContext.h"
#include "JuceRenderer.h"
#include "Focus.h"                                    // [bigknob]

class Page
{
public:
    explicit Page (AppContext& c) : app (c) {}
    virtual ~Page() = default;

    virtual const char* title() const = 0;                      // for the log
    virtual void enter() {}                                     // became the shown page
    virtual void leave() {}
    virtual void paint (JuceRenderer& r, juce::Graphics& g) = 0;
    virtual bool button (const char* name, bool down) { (void) name; (void) down; return false; }   // true = handled
    virtual void encoders (const panel_state_t& ps) { (void) ps; }    // enc_delta[0..5] knobs, [6] big encoder
    virtual bool touch (int x, int y) { (void) x; (void) y; return false; }
    virtual bool touchDrag (int x, int y) { (void) x; (void) y; return false; }   // [mod] finger moved (after touch)
    virtual void touchUp() {}                                                      // [mod] finger lifted
    // [touchtap] true = a touch landing at x, y skips the unit's tap slop and drag deadband (TouchCal.h tcal::Gesture):
    // surfaces that must follow every pixel from the first one (the XY pad)
    virtual bool touchFluid (int x, int y) { (void) x; (void) y; return false; }
    // [touch2] what a touch at x,y lands on (Shell, docs/TOUCH_AUDIT.md G1 / UTILITY TOUCH BUTTON RESPONSE):
    //   Down   (default) touch() runs on the down, then drags / up as before (tiles, handles, graphs, TAP, NUDGE)
    //   Button a stock IGuiButton: lit from the down until the lift (stock stays lit when slid off), touch(x, y) runs on
    //          the lift inside rect (ON RELEASE)
    //          or on the down (ON TOUCH); sliding off cancels. lit = the white overlay's alpha (stock: 0.146 buttons,
    //          0.113 TRACK MENU tiles, measured in the emulator)
    //   List   a list row: a lift without moving = touch(x, y) (a tap, both modes); a vertical drag = listScroll()
    struct TouchTarget
    {
        enum Kind { Down, Button, List } kind = Down;
        juce::Rectangle<int> rect;
        float lit = 0.146f;
        juce::Rectangle<int> hole;                 // not lit (stock: a TRACK MENU tile's picture box stays dark)
        static TouchTarget button (juce::Rectangle<int> r, float a = 0.146f, juce::Rectangle<int> h = {}) { return { Button, r, a, h }; }
        static TouchTarget list() { return { List, {}, 0.0f, {} }; }
    };
    virtual TouchTarget touchTarget (int x, int y) { (void) x; (void) y; return {}; }
    // [touch2] a button test that also gives its rect (r) and lit alpha, as TrackShared's trackMenuButton
    template <typename Fn> static TouchTarget buttonIf (Fn&& hit)
    {
        juce::Rectangle<int> r, hole; float lit = 0.146f;
        return hit (r, lit, hole) ? TouchTarget::button (r, lit, hole) : TouchTarget {};
    }
    virtual void listScroll (int dy) { (void) dy; }                                // [touch2] finger moved dy px (List)
    virtual void tick() {}                                      // every 5 ms while shown
    // [pushpage] the project was changed elsewhere (the other of SP-16 / Push): show it. The page keeps its place (popup, scroll)
    virtual void treeEdited() { midiEdited(); repaintAll(); }
    virtual void midiEdited() {}                                // [midiincc] MIDI IN CC changed track values: re-read them
    virtual bool wantsPads() const { return false; }            // true: pads go to pad() instead of playing tracks
    // [push2nav] the Push navigator's level of a page whose PageId does not tell it (PLAYBACK full page, AMP graph): 1 =
    // a full page shown inside a dock page
    virtual int navDepth() const { return 0; }
    virtual bool modal() const { return false; }                // [system] true: the shell's header icons are off
    virtual bool popupOpen() const { return modal(); }          // [integrate] a popup dims the page: no KEY status item
    virtual void pad (int index, float velocity) { (void) index; (void) velocity; }
    // [restracks] a picker on the page takes the pads in EVERY pad mode (pad() toggles, nothing plays); a pad-mode button
    // ends it (padsPickEnd), so the pads then do what that button says. AppContext::pickLamps tells PadModes
    virtual bool padsPick() const { return false; }
    virtual void padsPickEnd() {}
    virtual void padUp (int index) { (void) index; }            // [chords] a pad the page took (pad()) went up
    virtual void syncIconChanged() {}                           // the status bar's sync icon changed
    // [motionrec] dock cell 0..5 -> the track and motion destination it shows (SHIFT + tap = CLEAR that lane); false = none
    virtual bool motionCell (int cell, int& track, int& dest) const { (void) cell; (void) track; (void) dest; return false; }
    // [mixermotion] a tap on a motion mark outside the dock (HOME tile badge) at x,y -> its track + lane (0 = the first):
    // the Shell opens the MOTION page there (on the down, before the page's own touch)
    virtual bool motionMarkAt (int x, int y, int& track, int& dest) const { (void) x; (void) y; (void) track; (void) dest; return false; }
    // [bigknob] the selector focus walk (Focus.h): fill l and return true while the selector has no other meaning here
    // (no popup, no value / list it edits); focusMoved = the page draws its own focus (l.pageDraws) and moves it to id;
    // focusPush = stock's push on id (false: the Shell taps the item's centre)
    // [push2flow] the Push list browser (push/PushList.h): the list / drop-down / picker open on this page now, read and
    // driven by Push. pushList: false = none open (else its title, rows, cursor). pushListRow: row i's text, pickable =
    // not a header / disabled row. pushListMove: the cursor to row i, drawn on the SP-16 as by the big knob (scrolls,
    // pages). pushListChoose / pushListCancel: what the selector push / BACK do on that list (default: exactly those
    // calls on this page). pushOpenPicker: Add Device on this page = its SELECT FX / SELECT PLUGIN FX (true = opened).
    struct PushList { const char* title = ""; int n = 0, cursor = 0; };
    virtual bool pushList (PushList& l) { (void) l; return false; }
    virtual void pushListRow (int i, char* out, int n, bool& pickable) { (void) i; if (n > 0) out[0] = 0; pickable = false; }
    virtual void pushListMove (int i) { (void) i; }
    virtual void pushListChoose() { button ("selector", true); button ("selector", false); }
    virtual void pushListCancel() { button ("back", true); button ("back", false); }
    virtual bool pushOpenPicker() { return false; }
    // [pushctl] the page's own touch buttons for Push's 8 upper display buttons: c[slot] = its name, what a list shows now,
    // a toggle's state; id = the page's (0 = an empty slot). Returns false = none (Push keeps its blocks there).
    // pushControl (id) = that button touched (SHIFT held counts, as on the screen). notice = a popup's question
    struct PushControl { char name[16] {}, value[16] {}; int id = 0; bool lit = false, list = false, dim = false; };
    static constexpr int kPushControls = 8;
    virtual bool pushControls (PushControl (&c)[kPushControls], const char** notice) { (void) c; (void) notice; return false; }
    virtual void pushControl (int id) { (void) id; }
    // [pushlook2] the effect shown, as a picture for Push's screen and by name (false = this page has none)
    virtual bool pushPicture (push::FxPic& p) { (void) p; return false; }
    virtual const char* pushName() { return ""; }
    virtual bool focusList (focus::List& l) { (void) l; return false; }
    virtual void focusMoved (int id) { (void) id; }
    virtual bool focusPush (int id) { (void) id; return false; }

protected:
    AppContext& app;
    // [touch2] list drag-scroll in whole rows: acc collects the finger's px, every rowH moves top by one row (finger up
    // = later rows), top stays in 0 .. n - visible. true when top moved. The cursor is not moved (BROWSE would preview).
    static bool dragRows (int& acc, int dy, int& top, int n, int visible, int rowH = 28)
    {
        acc -= dy;
        const int rows = acc / rowH;
        if (rows == 0) return false;
        acc -= rows * rowH;
        const int nt = juce::jlimit (0, juce::jmax (0, n - visible), top + rows);
        if (nt == top) { acc = 0; return false; }
        top = nt;
        return true;
    }
    int listAcc = 0;
    void repaint (juce::Rectangle<int> r) { if (app.repaint) app.repaint (r); }
    void repaintAll() { repaint ({ 0, 0, SCREEN_W, SCREEN_H }); }
};
