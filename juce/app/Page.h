// A screen of the app (HOME, UTILITY, ...). The shell owns all pages, shows one at a time and routes input to it.
// Global controls the shell handles first: PLAY / STOP, the gear (UTILITY), HOME; pads play their tracks unless the
// page claims them (wantsPads). Everything else goes to the current page. All calls are on the UI thread.
#pragma once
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
    virtual void midiEdited() {}                                // [midiincc] MIDI IN CC changed track values: re-read them
    virtual bool wantsPads() const { return false; }            // true: pads go to pad() instead of playing tracks
    virtual bool modal() const { return false; }                // [system] true: the shell's header icons are off
    virtual bool popupOpen() const { return modal(); }          // [integrate] a popup dims the page: no KEY status item
    virtual void pad (int index, float velocity) { (void) index; (void) velocity; }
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
