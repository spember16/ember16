// [push2] The Push layer's core: one per app, owned by the Shell. It drains the transport, parses Push's MIDI, runs the
// global buttons (spec 2.3) and the current pad mode (SESSION / DRUMS), feeds the panel merge (PushPanel.h), and keeps
// Push's LEDs in step (PushSurface.h). Connection = the Bridge's HELLO / BYE / HELD (5.1, 5.3, 5.4).
//
// Shell wiring (next step, spec 7): Core::tick (now) from Shell::timerCallback before pollPanel(); in pollPanel(), right
// after panel_take(): core.panel.merge (ps), and for each pad event e, core.panel.velocity (e) (>= 0) instead of
// padsense_velocity (value). Push input must also count as user input (Shell::userInput: screen saver, auto standby),
// and Host::localInputAge must count the SP-16's own panel only. The real push::Host wraps Sequencer / AppContext /
// PadModes. In SESSION / DRUMS the pads go to the Host (trackPad / trackPressure), not to the merge: the merge's pad
// path is for the SP-16 MIRROR mode (3.0), not built yet.
//
// Idle (OPTIMIZATION_NOTES idle CPU rules): with no transport (PUSH setting OFF) tick() returns at once; with a transport
// but no Bridge connected it is one atomic load per tick; LED refresh runs only while connected, every 2nd tick (10 ms).
#pragma once
#include <cstring>
#include <cstdlib>
#include <functional>
#include <new>
#include "PushAnim.h"
#include "PushCanvas.h"
#include "PushConfig.h"
#include "PushDisplayModes.h"
#include "PushEdit.h"
#include "PushHost.h"
#include "PushLink.h"
#include "PushList.h"
#include "PushModes.h"
#include "PushPanel.h"
#include "PushProto.h"
#include "PushStrip.h"                       // [push2r4]
#include "PushSurface.h"
#include "PushView.h"
#include "PushXy.h"                       // [push2xy]
#include "PushEuclid.h"                   // [push2euclid]
#include "PushMod.h"
#include "PushAt.h"                       // [pushlook2]

namespace push
{
// [push2map] a Push button's printed name, for the log
inline const char* ccName (int c, char* buf, int n)
{
    switch (c)
    {
        case cc::TapTempo: return "Tap Tempo"; case cc::Metronome: return "Metronome"; case cc::Master: return "Master";
        case cc::StopClip: return "Stop Clip"; case cc::Setup: return "Setup"; case cc::Layout: return "Layout";
        case cc::Convert: return "Convert"; case cc::Left: return "Left"; case cc::Right: return "Right"; case cc::Up: return "Up";
        case cc::Down: return "Down"; case cc::Select: return "Select"; case cc::Shift: return "Shift"; case cc::Note: return "Note";
        case cc::Session: return "Session"; case cc::AddDevice: return "Add Device"; case cc::AddTrack: return "Add Track";
        case cc::OctaveDown: return "Octave Down"; case cc::OctaveUp: return "Octave Up"; case cc::Repeat: return "Repeat";
        case cc::Accent: return "Accent"; case cc::Scale: return "Scale"; case cc::User: return "User"; case cc::Mute: return "Mute";
        case cc::Solo: return "Solo"; case cc::PageLeft: return "Page <"; case cc::PageRight: return "Page >";
        case cc::Play: return "Play"; case cc::Record: return "Record"; case cc::New: return "New"; case cc::Duplicate: return "Duplicate";
        case cc::Automate: return "Automate"; case cc::FixedLength: return "Fixed Length"; case cc::Device: return "Device";
        case cc::Browse: return "Browse"; case cc::Mix: return "Mix"; case cc::Clip: return "Clip"; case cc::Quantize: return "Quantize";
        case cc::DoubleLoop: return "Double Loop"; case cc::Delete: return "Delete"; case cc::Undo: return "Undo";
        case cc::Pedal1: return "Footswitch 1"; case cc::Pedal2: return "Footswitch 2";   // [push2w2]
        default: break;
    }
    if (c >= cc::UpperFirst && c <= cc::UpperLast) std::snprintf (buf, (size_t) n, "Upper %d", c - cc::UpperFirst + 1);
    else if (c >= cc::LowerFirst && c <= cc::LowerLast) std::snprintf (buf, (size_t) n, "Lower %d", c - cc::LowerFirst + 1);
    else if (c >= cc::SceneBottom && c <= cc::SceneTop) std::snprintf (buf, (size_t) n, "Scene %d", cc::SceneTop - c + 1);
    else std::snprintf (buf, (size_t) n, "CC %d", c);
    return buf;
}

class Core
{
public:
    static constexpr double kHeldTimeout = 0.5;       // no HELD heartbeat (every 100 ms) for this long: release all
    static constexpr double kHelloTimeout = 12.0;     // no HELLO (every 5 s) for this long: the Bridge is gone
    static constexpr int kFlushBudget = 200;          // LED messages per flush (2.6, network)
    // LED repaint + flush while connected: every kPaintEvery-th UI tick (5 ms) = 100 Hz, the spec's flush rate (2.6).
    // UNMEASURED on the unit with the real Host behind paint() (64 pads + ~60 buttons of Host reads a pass); raise it
    // if the idle-CPU check shows it.
    static constexpr int kPaintEvery = 2;
    bool loadHigh = false; double readyAt = -1e9; int paintEvery = kPaintEvery;                                // [pushpage]

    Core (Host& h, Panel::ButtonIndex buttonIndex)
        : host (h), panel (buttonIndex), session (h, cfg), drums (h, cfg), notes (h, cfg), device (h, panel, cfg), mix (h, cfg), step (h),
          overview (h), song (h), arranger (h, panel), list (h), edit (h, cfg), xyPads (h), xyDisp (h, xyPads), euclid (h), modDisp (h), at (h, cfg)
    {
        featureInit();                                 // [push2xy]
        session.log = &log; arranger.window = &song.c0;
        session.recordEmpty = [this] (int t, int k) { recordEmpty (t, k); };   // [push2r4]
        // [push2w2] Repeat on the DRUMS track pads; the Scale menu edits NOTES' In Key / Fixed; Setup goes to Push
        drums.repeatDown = [this] (int t, int v) { return repeat.padDown (t, v, host.playing()); };
        drums.repeatUp = [this] (int t) { return repeat.padUp (t); };
        drums.repeatRate = [this] { return repeat.rate; };
        drums.setRepeatRate = [this] (int i) { repeat.rate = i & 7; act ("repeat rate %s%s", Repeat::nameOf (repeat.rate), repeat.on() ? "" : " (Repeat off)"); };
        for (auto& t : pressTrack) t = -1;                               // [pushat]
        edit.openAt = [this] { setDisplay (&at); act ("AFTERTOUCH"); };   // [pushlook2]
        edit.inKey = &notes.inKey; edit.fixed = &notes.fixed;
        edit.setupChanged = [this] { sendSetup(); };
        edit.settingsChanged = [this] { settingsDirty = true; };      // [push2dec] saved when the panel closes
        // [push2dec] footswitch 1 HOLD: the pads' / notes' releases wait for the pedal
        drums.holdPad = [this] (int t, bool down) { if (down) { hold.padDown (t); return false; } return hold.padUp (host, t); };
        notes.holdNote = [this] (int t, int n, bool down) { if (down) { hold.noteDown (t, n); return false; } return hold.noteUp (host, t, n); };
    }
    Config cfg;
    Host& host;
    Panel panel;
    Surface surface;
    SessionMode session;
    DrumsMode drums;
    NotesMode notes;
    DeviceMode device;
    MixMode mix;
    StepDetail step;
    OverviewMode overview;                             // [push2nav] Shift + Session
    SongMode song;                                     // [push2nav] Shift + Note (pads)
    ArrangerDisplay arranger;                          // [push2nav] Shift + Note (display)
    ListBrowser list;                                  // [push2flow] any SP-16 list / picker, ahead of the display mode
    // ---- [push2w2] wave 2 (PushEdit.h): Live's tap / hold / lock buttons, note repeat, the edit panels ----
    Repeat repeat;
    EditPanel edit;
    XyPads xyPads;                                     // [push2xy] XY = Push as a Kaoss pad (PushXy.h)
    XyDisplay xyDisp;
    EuclidDisplay euclid;                              // [push2euclid] GENERATE (PushEuclid.h)
    ModDisplay modDisp;                                // [push2mod] the MOD matrix (PushMod.h)
    AtDisplay at;                                      // [pushlook2] AFTERTOUCH SETTING (PushAt.h)
    HoldButton hbAccent, hbMute, hbSolo, hbStop, hbDup, hbQuant, hbFixed, hbLayout, hbScale, hbNew;
    bool overviewLocked = false, trackMix = false;
    double foot2At = -1e9; bool foot2Rec = false; int sustainTrack = -1;
    PadHold hold;                                      // [push2dec] footswitch 1 on SAMPLE tracks
    // [push2dec] the Push Setup / Quantize values to keep (Config): changed on a panel -> written by the Shell
    // (onSettingsSave: EMBER16's own settings file) once that panel is closed, or when Push leaves
    bool settingsDirty = false;
    std::function<void()> onSettingsSave;
    // [push2nav] the SHIFT encoder layer latched with Page > (DEVICE): the Shell holds SHIFT in app.panel only (no
    // edge, never the quit poll) while it is on; dropped on a page / track change, BYE, the SP-16's own panel, any other
    // Push button that reaches the SP-16
    bool shiftLatched() const { return shiftLatch && ready; }
    void dropShiftLatch (const char* why)
    {
        if (! shiftLatch) return;
        shiftLatch = false;
        std::snprintf (dropWhy, sizeof dropWhy, "%s", why);   // [push2flow] said by a later Page <
        if (log) { char ln[96]; std::snprintf (ln, sizeof ln, "push2: SHIFT layer off (%s)", why); log (ln); }
    }
    bool sessionView() const { return current == &session && display == &mix && ! mixTabs; }
    // [push2nav] the Session view has ONE track window: the encoders' mixer columns follow the grid's (session.w)
    void syncWindows() { mix.first = sessionView() ? session.w : -1; }
    Canvas canvas;                                     // the Push display, drawn when the carrier takes frames
    std::function<void (const char*)> log;             // [push2map] "push2: ..." lines (Shell: logLine; tests: capture)
    // display pacing (6.3): within kBusySec of any Push input or a mode change, a frame at most every kFrameBusy s;
    // otherwise every kFrameIdle s (a value the SP-16 itself changed still shows within that)
    // [push2anim] ... and only when the page as shown CHANGED (the View is compared before anything is drawn): an idle
    // screen sends nothing. While the animation moves (Animator::apply) the page is looked at the animation's cap
    // (FULL 30 / REDUCED 10 a second). After the last change kHealFrames unchanged frames follow at the idle rate (they
    // carry kHealLines refresh lines each, PushFrame.h: a lost packet heals), then silence.
    static constexpr double kFrameBusy = 0.033, kFrameIdle = 0.25, kBusySec = 1.0, kFrameReduced = 0.1;
    static constexpr int kHealFrames = 10;
    int framesSent = 0, healSent = 0, polls = 0;
    Animator anim;

    void attach (Transport* t) { if (t != link) { if (ready) goodbye (true); link = t; } }
    bool connected() const { return ready; }
    Mode& mode() { return *current; }
    DisplayMode* displayMode() { return display; }
    double inputAt() const { return lastInput; }       // the last Push event (Shell: wakes the screen saver)
    bool displayOk() const { return ready && link != nullptr && (link->caps() & kCapDisplay) && link->displayReady(); }
    const Mods& mods() const { return mods_; }
    const char* status() const { return ready ? "PUSH (VIA BRIDGE)" : wasReady ? "PUSH: LIVE" : ""; }

    // [pushpage] at rest (nothing pending, no pad / button / strip held) only the ticks that paint do anything: the others are
    // skipped. Repeat, holds and everything a hand started keep every 5 ms tick.
    bool rests()
    {
        if (! ready || link == nullptr || link->pending() || stripTouched || heldStepKey >= 0 || (ticks + 1) % (unsigned) paintEvery == 0) return false;
        for (bool d : padsDown) if (d) return false;
        for (bool d : buttonsDown) if (d) return false;
        ++ticks;
        return true;
    }
    void tick (double now)
    {
        if (link == nullptr) return;
        if (link->pending()) drain (now);
        if (! ready) return;
        if (! (link->caps() & kCapNoHeartbeat))           // the Bridge's heartbeats; a USB carrier has none (it sees the device)
        {
            if (now - lastHeld > kHeldTimeout && anyHeld) { release(); anyHeld = false; }
            if (now - lastHello > kHelloTimeout) { goodbye(); return; }
        }
        followHeldStep (now);
        featureSync();                                                     // [push2xy]
        wave2Tick (now);                                                   // [push2w2] Repeat, mode locks, Quantize held
        if (settingsDirty && edit.kind != EditPanel::Kind::Setup && edit.kind != EditPanel::Kind::Quantize) saveSettings();   // [push2dec]
        if (shiftLatch && (host.pageSerial() != latchPage || host.selectedTrack() != latchTrack)) dropShiftLatch ("page / track changed");   // [push2nav]
        if (shiftLatch && list.shown()) dropShiftLatch ("a list opened");   // [push2flow] a pick must never read SHIFT
        logTick (now);
        paintEvery = now - lastInput < 0.5 || now - readyAt < 4.0 || step.active() ? kPaintEvery : host.playing() ? 2 * kPaintEvery : 4 * kPaintEvery;   // [pushpage] lights: 100 a second after input, 50 while playing, 25 at rest
        if (++ticks % (unsigned) paintEvery == 0)
        {
            paint (now);
            const int dt = lastFlush > 0 ? (int) ((now - lastFlush) * 1000.0) : 0;
            lastFlush = now;
            surface.flush (*link, kFlushBudget, dt);
            hw.tick (*link, dt);                                           // [push2r4] 0x18 / 0x1F / 0x1A (+ retries)
            stripOut (now);                                                // [push2r4] 0x17 / 0x19 on change
            r4Tick (now);
        }
        const unsigned gen = host.displayGeneration();           // [push2map] the SP-16 page / dock changed: next frame now
        const bool dok = displayOk();
        if (dok && ! dispWasOk) viewValid = false;               // [push2anim] the display came back (Live quit): a whole frame
        dispWasOk = dok;
        if (! dok) return;
        if (link->needsFrame()) viewValid = false;                // a new Bridge
        // [pushpage] a full song needs the CPU and the memory bus: from 75 % load on Push's screen moves 10 times a second
        // instead of 30 (back at 65 %). A turned knob is still shown at once: only what follows it is spaced out
        const int load = host.loadPct();
        if (load >= 75) loadHigh = true; else if (load < 65) loadHigh = false;
        const double cap = loadHigh || Animator::level (cfg) == 1 ? kFrameReduced : kFrameBusy;
        const bool busy = now - lastInput < kBusySec || gen != frameGen || animMoving || ! viewValid;
        if (now - lastPoll < (busy ? cap : kFrameIdle)) return;
        lastPoll = now; frameGen = gen; ++polls;
        View& v = nextView;
        zeroInit (v);                                            // padding included: the Views are compared bytewise
        animMoving = prepare (v, now);                           // [push2fix] no __builtin_clear_padding (PushView.h zeroInit)
        if (! viewValid || anim.sliding (now) || std::memcmp (&v, &shownView, sizeof v) != 0)
        {
            const bool slid = anim.sliding (now);
            paint (canvas, v, now, viewValid && ! slid && ! slidWas ? &shownView : nullptr);   // [pushlook2] only what changed
            slidWas = slid;
            link->sendFrame (canvas.px.data());
            std::memcpy (static_cast<void*> (&shownView), &v, sizeof v);
            viewValid = true; haveShown = true;
            lastFrame = now; healLeft = kHealFrames;
            ++framesSent;
        }
        else if (healLeft > 0 && now - lastFrame >= kFrameIdle)
        {   // [push2anim] the screen settled: a few refresh-only frames, then nothing
            lastFrame = now; --healLeft;
            link->sendFrame (canvas.px.data());
            ++healSent;
        }
    }
    // The display page of what is shown now (tests and the Mac PNG dump call it too)
    void render (Canvas& cv, double now)
    {
        View v;
        prepare (v, now);
        paint (cv, v, now);
    }
    // [push2anim] the page as shown at `now` (built, then animated); true = it still moves with time alone
    bool prepare (View& v, double now)
    {
        buildView (v, now);
        const int lvl = Animator::level (cfg);
        anim.keyChange (animKey (v), lvl, canvas, haveShown, now);
        double spb = 0.0;
        if (v.strip.on)
        {
            static const double kSpb[6] = { 8.0, 6.0, 4.0, 3.0, 2.0, 1.0 };  // SeqCore.h kRates: 1/32 1/16T 1/16 1/8T 1/8 1/4
            const int r = host.trackRate (step.track);
            spb = r >= 0 && r < 6 ? kSpb[r] : 4.0;
        }
        const double chipAge = v.chip[0] ? now - chipAt : -1.0;
        return anim.apply (v, now, lvl, host.playing(), host.beats(), chipAge, kChipSec, spb) || v.pic.moving;   // [push2xy] a live picture
    }
    bool slidWas = false;                              // the last frame was a page sliding: its pixels are no page
    void paint (Canvas& cv, const View& v, double now, const View* was = nullptr)
    {
        const Theme* th = cfg.screenDay ? &kDay : &kDark;     // [push2look]
        if (th != cv.theme) was = nullptr;
        cv.theme = th;
        drawView (cv, v, was);
        anim.compose (cv, now);                               // [push2anim] a page slide
    }
    // [push2anim] what the screen is "on" (a change: no easing across it; a block / bank / tab change slides)
    Animator::Key animKey (const View& v) const
    {
        Animator::Key k = Animator::blankKey();
        k.display = display; k.mode = current; k.style = (int) v.style;
        k.step = (step.active() && ! deviceOwnsStep() ? 1 : 0) + (v.list.on ? 2 : 0) + (v.home ? 4 : 0);
        k.serial = host.pageSerial();
        if (display == &device) { k.block = host.navBlockShown(); k.depth = host.navDepth(); k.tbank = device.tbank; if (device.plug.active()) k.mtab = 1 + device.plug.bank(); }   // [push2plug] a bank change slides
        if (display == &mix) { k.mbank = mix.bank; k.mtab = (int) mix.tab; k.sw = sessionView() ? session.w : 0; }
        return k;
    }
    // [push2nav] the page drawn now (tests read its text)
    void buildView (View& v, double now)
    {
        syncWindows();
        if (list.shown()) list.view (v);                   // [push2flow] the SP-16 list, ahead of everything
        else if (edit.active()) edit.view (v);             // [push2w2] SCALE / QUANTIZE / LENGTH / SETUP
        else if (step.active() && ! deviceOwnsStep())
        {
            step.view (v);
            if (display != nullptr)
            {   // [push2look] the lower row still works the display mode's tracks: show them
                View d; zeroInit (d); display->view (d, now);   // [push2fix] its parts are copied into v (compared bytewise)
                for (int i = 0; i < 8; ++i) { v.lower[i] = d.lower[i]; v.col[i].bar = d.col[i].bar; v.col[i].barColour = d.col[i].barColour; }
            }
        }
        else if (padPage (now)) padView (v, now);              // [pushlook2] DRUMS / NOTES: what you play, not the faders
        else if (display != nullptr) { display->view (v, now); if (sessionView()) session.decorate (v); padContext (v); }
        else padView (v, now);
        if (shiftLatched() && display == &device) { const size_t n = std::strlen (v.context); std::snprintf (v.context + n, sizeof v.context - n, " | SHIFT LAYER"); }
        if (mods_.shift && display == &device && v.col[0].plug) plugHint (v);   // [push2plug] what Shift does on a plug-in
        else if (mods_.shift) shiftHint (v);               // [push2nav] what Shift + each nearby control does
        if (step.active() && ! deviceOwnsStep()) stepStrip (v);   // [push2look] [push2lanes] + the melodic sequencer
        overlays (v, now);
        r4Overlays (v, now);                               // [push2r4]
        liveState (v);                                     // [push2anim]
        // [pushlook2] levels only where they are drawn, and in steps of a pixel: a look at the same picture sends nothing
        for (auto& c : v.col) { if (v.style == View::Style::Knobs && ! look::wide (v)) c.meter = -1; else if (c.meter > 0) c.meter = c.meter / 11 * 11; c.peak = -1; }
        for (auto& b : v.upper) b.level = (int16_t) (b.level / 33 * 33);
        for (auto& b : v.lower) b.level = (int16_t) (b.level / 33 * 33);
        const int at = step.active() && ! deviceOwnsStep() ? step.track : host.selectedTrack();
        v.accent = trackInk (host, at);                    // [pushlook2] the one accent
        if (host.waitingScene() >= 0 && host.waitingPattern() < 0 && ! v.message[0]) std::snprintf (v.message, sizeof v.message, "SCENE %d: PICK A PATTERN", host.waitingScene() + 1);
    }
    // [push2anim] what the animation levels add to the page: the bar / beat counter, the DEVICE page picture
    void liveState (View& v)
    {
        v.anim = (uint8_t) Animator::level (cfg);
        if (v.list.on || v.home) return;
        if (display == &device && v.style == View::Style::Knobs && ! edit.active() && ! (step.active() && ! deviceOwnsStep()) && ! v.col[0].plug)   // [push2plug] no SP-16 page picture
        {
            Dock d;
            if (! host.dock (d)) return;
            if (host.fxPicture (v.fx))
            {   // [pushlook2] an effect: its own picture, its name in the last column
                fxLive (v);
            }
            else if (dockIndex (d, "RETRIGGER CNT") >= 0 && dockIndex (d, "OFFSET") >= 0)
            {   // [pushlook2] SEQUENCE: the track's steps, the bar playing
                const int t = host.selectedTrack(), ps = host.playStep (t);
                fillSteps (v, t, ps >= 0 ? ps / 16 * 16 : 0);
            }
            else pageGraphic (v, d, host, host.selectedTrack());
            if (const char* n = host.fxName(); *n) PUSH_SET (v.col[7].value, n);
        }
    }
    // [pushlook2] what an effect's picture takes from the song: the track's level (dynamics), its last hits (echoes, the room, a hit, the duck)
    void fxLive (View& v)
    {
        auto& p = v.fx;
        const int t = host.selectedTrack();
        if (p.kind == FxPic::Comp || p.kind == FxPic::Limit) { v.level = (int16_t) (host.playing() || host.trackSounding (t) ? host.meterLevel (t) / 8 * 8 : 0); return; }
        if (! host.playing() || ! (p.kind == FxPic::Room || p.kind == FxPic::Echo || p.kind == FxPic::Tape || p.kind == FxPic::Trans || p.kind == FxPic::Duck)) return;
        const int s = p.kind == FxPic::Duck ? p.source : t;
        if (s < 0) return;
        static const double kSpb[6] = { 8.0, 6.0, 4.0, 3.0, 2.0, 1.0 };           // steps a beat (SeqCore.h kRates)
        const int r = host.trackRate (s), len = std::max (16, host.patternLength()), ps = host.playStep (s);
        if (ps < 0) return;
        const double spb = r >= 0 && r < 6 ? kSpb[r] : 4.0, f = host.beats() * spb, ms = 60000.0 / std::fmax (20.0, host.bpm()) / spb, in = f - std::floor (f);
        for (int k = 0, n = 0; k < 64 && n < FxPic::kHits; ++k)
        {
            const int st = ((ps - k) % len + len) % len;
            if (k > f) break;                                                  // before the song started
            if (! host.stepIsOn (s, st)) continue;
            const int age = (int) (in * ms) / 66 * 66 + (int) (k * ms);                    // (15 pictures a second: the whole width moves)
            if (age > 9000) break;
            p.hitMs[n] = age; p.hit[n++] = (uint8_t) std::max (1, host.stepVelocity (s, st));
        }
    }
    // [push2look] the popups and the mode chip (PUSH2_UX 3.1 "Feedback")
    static constexpr double kPopHold = 0.6, kChipSec = 1.5;
    int popKind = -1; bool popTouched = false; double popAt = -1e9;     // 0 tempo, 1 swing, 2 master
    double chipAt = -1e9; bool chipConnect = false;
    void popup (int kind, bool touched, double now) { popKind = kind; popTouched = touched; popAt = now; }
    void modeChip (bool connect = false) { chipAt = connect ? lastHello : lastInput; chipConnect = connect; }
    void overlays (View& v, double now)
    {
        if (popKind >= 0 && (popTouched || now - popAt < kPopHold))
        {
            if (popKind == 0) { PUSH_SET (v.popName, "TEMPO"); std::snprintf (v.popValue, sizeof v.popValue, "%.1f BPM", host.bpm()); v.popBeat = host.playing() ? (int) std::fmax (0.0, host.beats()) % 4 : -1; v.popPos = (int) ((host.bpm() - 20.0) * 1000.0 / 280.0); }
            else if (popKind == 1)
            {
                PUSH_SET (v.popName, "SWING");
                const int sw = host.swingPercent();
                if (sw >= 0) { std::snprintf (v.popValue, sizeof v.popValue, "%d %%", sw); v.popPos = sw * 10; } else PUSH_SET (v.popValue, "--");
            }
            else if (popKind == 3)
            {   // [push2w2] Fixed Length tapped / Double Loop
                PUSH_SET (v.popName, "LENGTH");
                const int n = host.patternLength();
                if (n % 16 == 0) std::snprintf (v.popValue, sizeof v.popValue, "%d BAR%s", n / 16, n == 16 ? "" : "S"); else std::snprintf (v.popValue, sizeof v.popValue, "%d STEPS", n);
            }
            else if (popKind == kPopPhones)
            {   // [push2r4]
                PUSH_SET (v.popName, "HEADPHONES");
                const int pv = host.phonesVolume();
                if (pv >= 0) { std::snprintf (v.popValue, sizeof v.popValue, "%d", pv); v.popPos = pv * 1000 / 127; } else PUSH_SET (v.popValue, "--");
            }
            else
            {
                PUSH_SET (v.popName, "MASTER");
                const int mv = host.masterVolume();
                const int mx = host.masterVolumeMax();                       // [masterpage] MASTER ON: stops at 0 dB
                if (mv >= 0) { std::snprintf (v.popValue, sizeof v.popValue, mx < 127 && mv >= mx ? "%d MAX" : "%d", mv); v.popPos = mv * 1000 / 127; } else PUSH_SET (v.popValue, "--");
            }
        }
        if (now - chipAt >= 0.0 && now - chipAt < kChipSec)
        {
            if (chipConnect) PUSH_SET (v.chip, "PUSH CONNECTED");
            else
            {
                const int t = host.selectedTrack();
                char tn[24]; host.trackName (t, tn, sizeof tn);
                std::snprintf (v.chip, sizeof v.chip, "%s \xc2\xb7 %s \xc2\xb7 %d %s", current->name(), display != nullptr ? display->name() : "", t + 1, tn);
            }
        }
    }
    // [pushlook2] 16 steps of track t from `first` as columns, how hard each one is
    void fillSteps (View& v, int t, int first)
    {
        auto& q = v.steps;
        const int ps = host.playStep (t), len = std::max (1, host.patternLength());
        q.on = true; q.n = 16; q.first = (int16_t) first; q.colour = trackInk (host, t);
        for (int i = 0; i < 16; ++i)
        {
            const int k = first + i;
            if (k >= len) { q.n = (uint8_t) i; break; }
            if (host.stepIsOn (t, k)) q.vel[i] = (uint8_t) std::max (1, host.stepVelocity (t, k));
            if (host.stepHasLocks (t, k)) q.locks |= 1u << i;
        }
        q.play = (int8_t) (ps >= first && ps < first + 16 ? ps - first : -1);
    }
    // [push2look] STEP DETAIL in DRUMS: 64 steps of the held step's track over the params, the pads' 2 bars framed
    void stepStrip (View& v)
    {
        auto& s = v.strip;
        const int t = step.track, len = std::max (16, host.patternLength()), bars = len / 16;
        int f0, f1; current->stepFrame (f0, f1);                 // [push2lanes] the steps the pads show
        const int fb = f0 / 16;
        int first = fb / 4 * 4;
        if (f1 / 16 >= first + 4) first = fb;
        first = std::max (0, std::min (first, bars - 4));
        s.first = 16 * first;
        for (int i = 0; i < 64 && s.first + i < len; ++i)
        {
            if (host.stepIsOn (t, s.first + i)) s.bits |= 1ull << i;
            if (host.stepHasLocks (t, s.first + i)) s.locks |= 1ull << i;
        }
        s.held = step.step - s.first;
        const int ps = host.playStep (t);
        s.play = ps >= s.first && ps < s.first + 64 ? ps - s.first : -1;
        s.frameFrom = f0 - s.first; s.frameTo = std::min (s.frameFrom + (f1 - f0), std::min (63, len - 1 - s.first));
        s.colour = trackInk (host, t);
        s.on = true;
        // [pushlook2] drawn: the bar the step is in, 16 steps with how hard each is
        auto& q = v.steps;
        fillSteps (v, t, step.step / 16 * 16);
        q.held = (int8_t) (step.step - q.first);
        if (host.stepParamLocked (t, step.step, StepParam::RetrigCount)) q.repeats = (uint8_t) std::max (0, std::min (16, host.stepParamValue (t, step.step, StepParam::RetrigCount)));
    }
    // the Note button (3.3 / 3.4): DRUMS for SAMPLE / THRU tracks, NOTES for MIDI / PLUGIN; Note again on a SAMPLE
    // track flips DRUMS <-> NOTES (the sample played melodically). THRU has no pitch: always DRUMS.
    Mode& noteTarget() const
    {
        const TrackKind k = host.trackKind (host.selectedTrack());
        if (k == TrackKind::Midi || k == TrackKind::Plugin) return const_cast<NotesMode&> (notes);
        if (k == TrackKind::Sample && current == &drums) return const_cast<NotesMode&> (notes);
        return const_cast<DrumsMode&> (drums);
    }
    // [push2map] The display layer is always DEVICE or MIX (Push / Live: the encoders always work Device or Mix), the
    // pad layer SESSION / DRUMS / NOTES. Display modes never switch the SP-16 page themselves: DEVICE follows the page
    // shown (whoever opened it), MIX is Push's own mixer. Pad modes show their SP-16 page (Q5 screenFollows).
    void setDisplay (DisplayMode* d, bool chosen = true)
    {
        if (chosen) displayChosen = true;
        if (display == d || d == nullptr) return;
        display = d;
        modeChip();                                        // [push2look]
        logMode();
    }
    void setMode (Mode& m)
    {
        if (current == &m) return;
        if (current == &notes) notes.allOff();             // a note held across the switch ends now
        if (current == &drums) drums.allOff();             // [pushhang] and so do the pads
        if (current == &xyPads) xyPads.allUp();            // [push2xy] held pads / a kept snapshot let go
        if (current == &song && display == &arranger) setDisplay (&device, false);   // [push2nav] the ARRANGER encoders go with SONG
        current = &m;
        modeChip();                                        // [push2look]
        if (cfg.screenFollows && ! quietMode && host.localInputAge() > cfg.localHoldSec) host.showPage (m.page());   // [push2xy] quiet: XY / EUCLID set the page
        // [push2flow] a pad mode never changes the display view (Device / Mix choose it; the default = at connect only)
        logMode();
    }
    DisplayMode* defaultDisplay() { return current == &session || current == &overview ? static_cast<DisplayMode*> (&mix) : current == &song ? static_cast<DisplayMode*> (&arranger) : static_cast<DisplayMode*> (&device); }

    // One parsed event (tests feed these directly too)
    void event (const Event& e, double now)
    {
        evNow = now;                                                       // [push2w2] kCancel = a made-up release
        if (now != kCancel) lastInput = now;
        syncWindows();
        if (e.type == Event::PadDown || e.type == Event::Encoder) markUsed (-1);   // [push2w2] a held button is a modifier now
        else if (e.type == Event::ButtonDown) markUsed (e.num);
        switch (e.type)
        {
            case Event::PadDown: case Event::PadUp:
            {
                const bool down = e.type == Event::PadDown;
                if (! down && now != kCancel && ! padsDown[e.num - note::PadFirst]) break;   // [push2r4] its release was made up already
                if (down && mods_.select) selectUsed = true;     // [push2nav] Select + pad = a modifier, never a selector push
                padsDown[e.num - note::PadFirst] = down;
                if (down) holding (now);
                if (! down) trackPress (e.num - note::PadFirst, 0);             // [pushat] before the mode forgets the pad
                current->pad (e.num, down, e.value, mods_, now);
                break;
            }
            case Event::PadPressure:
                if (current->pressure (e.num, e.value)) break;
                if (! padsDown[e.num - note::PadFirst]) break;                 // [pushat] a late one after the release
                if (const int t = current->padTrack (e.num); t >= 0) { trackPress (e.num - note::PadFirst, e.value, t); if (current == &drums) repeat.padPressure (t, e.value); }   // [push2w2] repeat volume
                break;
            case Event::ChannelPressure:
                for (int n = note::PadFirst; n <= note::PadLast; ++n)
                    if (padsDown[n - note::PadFirst])
                    {
                        if (current->pressure (n, e.value)) continue;
                        if (const int t = current->padTrack (n); t >= 0) { trackPress (n - note::PadFirst, e.value, t); if (current == &drums) repeat.padPressure (t, e.value); }
                    }
                break;
            case Event::ButtonDown: case Event::ButtonUp:
                // [push2flow] one action per press: a second press of a button still down (no release between) is a
                // repeat (a resent / duplicated message), never a new press
                if (e.type == Event::ButtonDown && buttonsDown[e.num & 127])
                {
                    if (log) { char nb[16], ln[96]; std::snprintf (ln, sizeof ln, "push2: button %s repeat ignored (no release since the press)", ccName (e.num, nb, sizeof nb)); log (ln); }
                    ++repeatsIgnored;
                    break;
                }
                buttonsDown[e.num & 127] = e.type == Event::ButtonDown;
                if (e.type == Event::ButtonDown) holding (now);
                button (e.num, e.type == Event::ButtonDown);
                break;
            case Event::Encoder: encoder (e.num, e.value); break;
            case Event::TouchOn: case Event::TouchOff:
            {
                const bool on = e.type == Event::TouchOn;
                if (e.num == note::TouchStrip)
                {
                    stripTouched = on;
                    if (stripOwned()) { if (! on) current->stripRelease(); }     // NOTES: pitch bend, springs back
                    else panel.stripTouch (on);
                    if (! on) stripReleased();                              // [push2r4] HOLD: the LEDs keep the value
                    if (on) holding (now);
                }
                else if (e.num == note::TouchTempo || e.num == note::TouchSwing || e.num == note::TouchMaster)   // [push2look]
                    popup (e.num == note::TouchTempo ? 0 : e.num == note::TouchSwing ? 1 : mods_.shift ? kPopPhones : 2, on, now);   // [push2r4] Shift: HEADPHONES
                else if (e.num >= note::TouchEnc1 && e.num <= note::TouchEnc8)
                {
                    const int i = e.num - note::TouchEnc1;
                    if (on && mods_.del && step.active() && ! deviceOwnsStep() && ! edit.active())
                    {   // [push2w2] Delete + touch = that step lock gone (Live: delete that encoder's automation)
                        host.clearStepParam (step.track, step.step, (StepParam) i); step.edited = true; current->markHeldUsed();
                        if (log) { char ln[96]; std::snprintf (ln, sizeof ln, "push2: delete + touch enc %d -> step %d %s lock cleared", i + 1, step.step + 1, StepDetail::paramName ((StepParam) i)); log (ln); }
                    }
                    if (on && mods_.select && display == &device && ! list.shown() && ! edit.active()) { selectUsed = true; quickAssign (i); }   // [push2mod]
                    encTouched[i] = on;
                    encTouchAt[i] = now; encTurned[i] = false; encFine[i] = false;   // [push2nav] touch-and-hold = fine
                    if (display != nullptr) display->touch (i, on, mods_);
                }
                break;
            }
            case Event::Strip:
                stripPos = e.value;
                if (! current->strip (e.value)) panel.strip (e.value);
                break;
            case Event::Sysex: if (! hw.sysex (parser.sysex(), parser.sysexLen())) surface.sysex (parser.sysex(), parser.sysexLen()); break;
            default: break;
        }
    }

private:
    // The first thing going down after a quiet spell restarts the heartbeat clock: a HELD pause while nothing was held
    // must not release a fresh press
    void holding (double now) { if (! anyHeld && now != kCancel) lastHeld = now; anyHeld = true; }
    void drain (double now)
    {
        Inbound in;
        while (link->take (in))
        {
            switch (in.kind)
            {
                case Inbound::Hello:
                    lastHello = lastHeld = now;
                    if (! ready) hello();
                    // [overnight] every HELLO (the same Bridge too): one whole frame. A Bridge restarted inside
                    // kHelloTimeout keeps its address, and an idle screen sends nothing, so it would never get one.
                    viewValid = false;
                    link->ack ("READY 1");
                    break;
                case Inbound::Bye: goodbye(); break;
                case Inbound::Held:
                {
                    Held h;
                    if (ready && parseHeld (in.data, in.n, h)) { lastHeld = now; reconcile (h, now); }
                    break;
                }
                case Inbound::Midi:
                    if (ready) parser.feed (in.data, in.n, [&] (const Event& e) { event (e, now); });
                    break;
            }
        }
    }
    bool deviceOwnsStep() const { return display == &device && host.hasStepKey(); }
    bool stripOwned() { return current == &notes && host.canBend(); }
    void hello()
    {
        ready = wasReady = true; readyAt = lastHello;      // [pushpage]
        lastFrame = -1e9;
        viewValid = false; anim.reset();                   // [push2anim] a whole frame, nothing to ease from
        modeChip (true);                                   // [push2look] the connect toast
        if (display == nullptr) { display = defaultDisplay(); }
        logMode();
        parser.reset();
        surface.connect (link->caps());
        hw.connect ((link->caps() & kCapSysex) != 0);       // [push2r4] what Push has, read before anything changes it
        hw.tick (*link, 0);
        if (link->caps() & kCapSysex) { uint8_t m[16]; link->send (m, setAftertouchMode (m, true)); }   // poly: per pad
        if (cfg.hwSet) sendSetup();                        // [push2dec] the saved PUSH SETUP (never changed: Push's own stay)
        lastFlush = 0;
    }
    void goodbye (bool restore = false)
    {
        dropShiftLatch ("Push released");
        release();
        wave2Reset();                                                      // [push2w2] nothing Push set stays on without Push
        r4Reset();                                                         // [push2r4]
        if (restore && ready && link != nullptr && (link->caps() & kCapSysex))
        {   // [push2r4] PUSH 2 switched off while Push is still there: the strip (and on USB the aftertouch mode) as Push
            // had them (the Bridge restores the aftertouch mode itself at BYE; a BYE / unplug reaches nothing)
            const auto back = hw.restoreMessages ((link->caps() & kCapNoHeartbeat) != 0);
            if (! back.empty()) link->send (back.data(), (int) back.size());
        }
        hw.disconnect();
        ready = false;
        surface.disconnect();
    }
    // Everything Push holds goes up: pads (through the mode, so a playing pad stops), buttons, modifiers, the strip.
    void release()
    {
        selectUsed = true;                                 // [push2nav] a made-up Select release is never a selector push
        for (int i = 0; i < 64; ++i) if (padsDown[i]) { Event e; e.type = Event::PadUp; e.num = note::PadFirst + i; event (e, kCancel); }
        for (int c = 0; c < 128; ++c) if (buttonsDown[c]) { Event e; e.type = Event::ButtonUp; e.num = c; event (e, kCancel); }
        if (stripTouched) { Event e; e.type = Event::TouchOff; e.num = note::TouchStrip; event (e, kCancel); }
        panel.releaseAll();
        for (auto& t : pressTrack) t = -1;
        host.pressureOff();                                // [pushat]
        xyPads.allUp();                                    // [push2xy] a kept snapshot lets go too
    }
    // The Bridge's held-state heartbeat: whatever we think is held and Push does not = a lost release
    void reconcile (const Held& h, double)
    {
        anyHeld = false;
        for (int i = 0; i < 64; ++i)
            if (padsDown[i] && ! (h.pads >> i & 1)) { Event e; e.type = Event::PadUp; e.num = note::PadFirst + i; event (e, kCancel); }
            else anyHeld |= padsDown[i];
        for (int c = 0; c < 128; ++c)
            if (buttonsDown[c] && ! h.button (c)) { if (c == cc::Select) selectUsed = true; Event e; e.type = Event::ButtonUp; e.num = c; event (e, kCancel); }
            else anyHeld |= buttonsDown[c];
        if (stripTouched && ! (h.touches >> 11 & 1)) { Event e; e.type = Event::TouchOff; e.num = note::TouchStrip; event (e, kCancel); }
        anyHeld |= stripTouched;
    }
    void button (int c, bool down)
    {
        actBuf()[0] = 0;
        deferMode = true;                                  // [push2flow] the button line first, then the mode line it caused
        if (down && isViewButton (c) && ! mods_.shift) viewPress (c);   // [push2r4] momentary when held
        if (! down && viewRelease (c)) { deferMode = false; if (modePending) { modePending = false; logMode(); } return; }
        buttonDo (c, down);
        if (down && c == viewBtn) viewPressed();
        deferMode = false;
        if (down && log)
        {
            char nb[16], ln[160];
            std::snprintf (ln, sizeof ln, "push2: button %s -> %s", ccName (c, nb, sizeof nb), actBuf()[0] ? actBuf() : "not used");
            log (ln);
        }
        if (modePending) { modePending = false; logMode(); }
    }
    // [push2nav] a press / release Push sends to the SP-16 panel: any of them (but SHIFT / the selector) leaves the
    // latched SHIFT layer first, so the button means what it means on the SP-16 without SHIFT
    void press (const char* name, bool down)
    {
        if (down && std::strcmp (name, "shift") && std::strcmp (name, "selector")) dropShiftLatch ("another button");
        panel.button (name, down);
    }
    void buttonDo (int c, bool down)
    {
        // modifiers (held state, also passed to the mode)
        switch (c)
        {
            case cc::Shift:
                mods_.shift = down;
                if (cfg.shiftIsSp16Shift) { panel.button ("shift", down); act ("SP-16 SHIFT held (SHIFT layer; Push's own Shift meanings first)"); }
                else act ("fine");
                return;
            case cc::Select:
                // [push2nav] Select tapped alone = the SP-16 SELECTOR push (it was upper 8); held with a pad = select
                if (down) { mods_.select = true; selectUsed = false; act ("select modifier / SP-16 selector push on release"); return; }
                mods_.select = false;
                if (! selectUsed && list.shown()) list.choose();             // [push2flow] a list open: pick its cursor row
                else if (! selectUsed) { press ("selector", true); press ("selector", false); act ("SP-16 selector push"); }
                return;
            case cc::Delete:
                mods_.del = down;
                if (! down) drums.dupPad = drums.loop.dupBar = notes.loop.dupBar = -1;
                act ("delete modifier (+ pad / step / clip / scene / Automate / touched encoder)"); return;
            case cc::Mute: holdMode (hbMute, mods_.mute, c, down, 0); return;            // [push2w2] tap / hold / lock
            case cc::Solo: holdMode (hbSolo, mods_.solo, c, down, 1); return;
            case cc::StopClip:
                if (down && mods_.shift)
                {   // [push2nav] Shift + Stop Clip = stop all (Push's own): every track stops at the next bar
                    int n = 0;
                    for (int t = 0; t < 16; ++t) n += host.launchTrack (t, Host::kStopClip) ? 1 : 0;
                    if (n > 0 && log) log ("push2: launch all tracks stop");
                    act (n > 0 ? "stop all tracks (at the next bar)" : "not available (stopped / chain / arrangement)");
                    return;
                }
                holdMode (hbStop, mods_.stopClip, c, down, 2); return;
            case cc::Duplicate: duplicateButton (down); return;                         // [push2w2]
            case cc::Accent:                                                             // [push2w2] tap = latch, hold = momentary
                if (down && mods_.shift) { hbAccent.latched = ! hbAccent.latched; mods_.accent = hbAccent.latched; act (hbAccent.latched ? "accent latched" : "accent off"); return; }   // the old Shift + Accent (alias)
                if (down) { hbAccent.press (evNow); mods_.accent = true; act ("accent (velocity 127; tap = latch)"); return; }
                if (hbAccent.release (evNow)) { hbAccent.latched = ! hbAccent.latchedAtPress; logUp (c, hbAccent.latched ? "accent latched" : "accent off"); }
                mods_.accent = hbAccent.latched;
                return;
            case cc::User: act ("reserved (Live / EMBER16 flip)"); return;   // reserved: the Live <-> EMBER16 flip (5.1)
            default: break;
        }
        if (wave2Button (c, down)) return;                                               // [push2w2]
        if (mods_.select && down) selectUsed = true;
        if (list.button (c, down, mods_)) return;                            // [push2flow] the list browser's buttons
        if (edit.button (c, down)) return;                                   // [push2w2] a panel owns the rows
        // [masterpage] Master = the SP-16's MASTER page in every mode (one press); Shift + Master = the mode's own Master
        // (DEVICE: MASTER / SEND FX, MIX: the master strip with HEADPHONES)
        if (c == cc::Master && ! mods_.shift) { if (down) { host.openMaster(); if (host.ownPage()) setDisplay (&device); act ("MASTER page"); } return; }   // [pushctl] Push's own page: shown on Push from every mode
        if (step.active() && ! deviceOwnsStep() && step.button (c, down)) { if (step.edited) current->markHeldUsed(); act ("STEP DETAIL"); return; }
        // [push2nav] Page < > in DEVICE: the SHIFT encoder layer (>: on, <: off), then the full page's sub-pages
        if (display == &device && (c == cc::PageLeft || c == cc::PageRight) && ! (current == &notes && notes.seqOn()))   // [push2w2] MELODIC SEQUENCER: step pages
        {
            if (device.plugPage (c, down, mods_)) return;                 // [push2plug] a plug-in shown: Page < > = its banks
            if (! down) return;
            if (c == cc::PageRight && ! shiftLatch) { shiftLatch = true; dropWhy[0] = 0; latchPage = host.pageSerial(); latchTrack = host.selectedTrack(); act ("SP-16 SHIFT layer on (labels switch)"); }
            else if (c == cc::PageLeft && shiftLatch) { shiftLatch = false; act ("SP-16 SHIFT layer off"); }
            else if (host.navSubPage (c == cc::PageRight ? 1 : -1)) { shiftLatch = false; act ("sub-page %s", host.pageTitle()); }
            else if (c == cc::PageLeft && dropWhy[0]) act ("SHIFT layer already off (%s)", dropWhy);   // [push2flow]
            else act (c == cc::PageRight ? "no next sub-page" : "no previous sub-page");
            return;
        }
        const bool row = (c >= cc::UpperFirst && c <= cc::UpperLast) || (c >= cc::LowerFirst && c <= cc::LowerLast);
        if (sessionView() && row) { session.rowButton (c, down, mods_); return; }   // [push2nav] Session view: scenes / tracks
        if (down && display == &mix && c >= cc::UpperFirst && c <= cc::UpperLast) userMix = true;   // [pushlook2] a mixer tab = the mixer
        if (display != nullptr && display->button (c, down, mods_)) return;
        if (current->button (c, down, mods_))
        {
            if (session.wantPlay) { session.wantPlay = false; if (! host.playing()) { press ("play", true); press ("play", false); } }   // [pushrow]
            return;
        }
        if (! down)
        {
            if (c == cc::Record) press (shiftTrack ? "track" : "rec", false);
            if (c == cc::DoubleLoop && patternHeld) { press ("pattern", false); patternHeld = false; }
            return;
        }
        switch (c)
        {
            case cc::Play:
            {
                if (mods_.shift && ! host.playing())
                {   // [push2r4] Live: Shift + Play stopped = back to the start, not started. PLAY always starts at step 1;
                    // the ARRANGER cursor goes to section 1. Never SP-16 SHIFT + PLAY.
                    host.toStart();
                    act ("back to the start (not started)");
                    break;
                }
                const char* k = host.playing() ? "stop" : "play";
                press (k, true); press (k, false);
                act (host.playing() ? "SP-16 STOP" : "SP-16 PLAY");
                break;
            }
            case cc::Record:                                    // [push2nav] Shift + Record = SP-16 SHIFT + TRACK (LIVE SAMPLING)
                shiftTrack = mods_.shift;
                press (shiftTrack ? "track" : "rec", true);
                act (shiftTrack ? "SP-16 SHIFT + TRACK (live sampling)" : "SP-16 REC");
                break;
            case cc::DoubleLoop:                                // [push2nav] Shift + Double Loop = SP-16 SHIFT + PATTERN (LENGTH)
                if (mods_.shift) { press ("pattern", true); patternHeld = true; act ("SP-16 SHIFT + PATTERN (length)"); }
                else act ("not built (double loop)");
                break;
            case cc::Session:
                if (mods_.shift) { overview.follow(); setMode (overview); host.navGo (Nav::SceneManager); act ("SCENE OVERVIEW (SCENE MANAGER)"); }
                else { mixTabs = false; setMode (session); act ("SESSION"); }   // [push2flow] the display view stays (Device / Mix choose it)
                break;
            case cc::Note:
                if (mods_.shift) { song.follow(); setMode (song); setDisplay (&arranger); host.navGo (Nav::Arranger); act ("ARRANGER"); }
                else { setMode (noteTarget()); if (display == &mix) { userMix = false; mix.master = false; } act ("%s", current->name()); }   // [pushlook2] + its own page instead of the faders   // [push2flow] the display view stays
                break;
            // [push2flow] Device / Mix as on Push: Device = the device view, Mix = the mixer. Pressed when lit: Mix = nothing;
            // Device = one level up the SP-16 hierarchy (a full page -> its dock (the SP-16 BACK), a dock / any other page ->
            // the TRACK MENU hub -> HOME -> the hub again). Shift + Device = HOME at once (a page change, never SHIFT + BACK).
            case cc::Device:
            {
                if (mods_.shift && host.ownPage() && ! host.navShown (Nav::Home))   // [pushpage]
                { host.showOnUnit(); act ("shown on the SP-16 (track %d %s)", host.selectedTrack() + 1, host.pageTitle()); break; }
                if (mods_.shift && host.navShown (Nav::Home) && host.xyAvailable()) { enterXy(); act ("XY (Shift + Device on HOME)"); break; }   // [push2xy]
                userMix = false; trackMix = false;                 // [push2w2]
                const bool was = display == &device;
                setDisplay (&device);
                const int t = host.selectedTrack() + 1;
                if (mods_.shift) { host.navGo (Nav::Home); act ("HOME (Shift + Device)"); }
                else if (! was && host.navTrackPage()) act ("DEVICE (%s)", host.pageTitle());
                else if (! was || host.navShown (Nav::Home)) { host.navGo (Nav::TrackMenu); act ("DEVICE (TRACK MENU of track %d)", t); }
                else if (host.navShown (Nav::TrackMenu)) { host.navGo (Nav::Home); act ("HOME (Device again on the TRACK MENU)"); }
                else if (host.navTrackPage() && host.navDepth() >= 1) { host.navBack(); act ("BACK (Device again: up one level)"); }
                else { host.navGo (Nav::TrackMenu); act ("TRACK MENU of track %d (Device again: up to the hub)", t); }
                break;
            }
            case cc::Mix:
                if (mods_.shift) { if (enterMod (-1)) act ("MOD MATRIX of track %d", host.selectedTrack() + 1); break; }   // [push2mod] Shift + Mix
                if (sessionView()) { mixTabs = true; trackMix = false; host.navGo (Nav::Mixer); act ("MIX (the mixer over the Session view)"); }
                else if (display == &mix)
                {   // [push2w2] Live: Mix pressed again toggles Global Mix <-> Track Mix (the selected track's MIXER dock)
                    trackMix = true; setDisplay (&device); host.navGo (Nav::TrackMixer);
                    act ("TRACK MIX (track %d MIXER)", host.selectedTrack() + 1);
                }
                else { trackMix = false; setDisplay (&mix); host.navGo (Nav::Mixer); act ("GLOBAL MIX"); }
                userMix = true;
                break;
            // [push2flow] Browse / Clip pressed when lit (their page shown) = closed again: back to the TRACK MENU hub
            case cc::Browse:
                if (host.navShown (Nav::Browse)) { host.navGo (Nav::TrackMenu); act ("BROWSE closed (TRACK MENU)"); }
                else { setDisplay (&device); host.navGo (Nav::Browse); act ("BROWSE"); }
                break;
            case cc::Clip:                                      // [push2w2] Live's clip mode = the track's SEQUENCE (loop / rate / length)
                trackMix = false;
                if (mods_.shift)                                // [push2euclid] Shift + Clip = EUCLID (GENERATE)
                {
                    if (! host.genAvailable (host.selectedTrack())) { act ("not available (EUCLID: track %d has no SEQUENCE)", host.selectedTrack() + 1); break; }
                    enterEuclid(); act ("EUCLID (GENERATE)"); break;
                }
                if (host.trackKind (host.selectedTrack()) == TrackKind::Thru) { act ("not available (THRU tracks have no SEQUENCE)"); break; }
                if (host.navShown (Nav::Sequence)) { host.navGo (Nav::TrackMenu); act ("SEQUENCE closed (TRACK MENU)"); }
                else { setDisplay (&device); host.navGo (Nav::Sequence); act ("CLIP = SEQUENCE of track %d (loop / rate / length)", host.selectedTrack() + 1); }
                break;
            case cc::AddTrack:                                  // [push2flow] 16 fixed tracks: the selected track's TRACK TYPE
                if (host.openTrackType()) { userMix = false; setDisplay (&device); act ("TRACK TYPE of track %d (16 fixed tracks)", host.selectedTrack() + 1); }
                else act ("not available");
                break;
            case cc::AddDevice:                                 // [push2flow] SELECT FX of the shown / first empty FX slot
            {
                char w[48];
                if (host.addDevice (w, sizeof w)) { userMix = false; setDisplay (&device); act ("ADD DEVICE: %s", w); }
                else act ("not available (%s)", w);
                break;
            }
            case cc::Setup:
                if (mods_.shift) { setDisplay (&device); host.navGo (Nav::Utility); act ("UTILITY"); }
                else act ("not built (Push setup)");
                break;
            case cc::Undo:
                if (mods_.shift) { act ("no redo"); break; }
                if (host.canUndo()) { host.undo(); act ("undo (= SP-16 SHIFT + REC)"); } else act ("nothing to undo");
                break;
            case cc::Metronome: host.toggleMetronome(); act (host.metronomeOn() ? "metronome on" : "metronome off"); break;
            case cc::TapTempo: host.tapTempo(); act ("tap tempo"); break;
            default: break;
        }
    }
    // ---- [push2xy] XY / EUCLID / MOD: entered from Push, or following the SP-16 page (Device view only) ---------------
    Mode* xyPrev = nullptr;
    int lastFeature = 0;
    bool quietMode = false;                            // setMode without moving the SP-16 page (the feature modes show their own)
    void setModeQuiet (Mode& m) { quietMode = true; setMode (m); quietMode = false; }
    // GENERATE / MOD full are also pages of the Device navigator (Page >, a block pressed again): Push follows them only
    // when the SP-16's own panel / screen opened them (used within this long); XY has no navigator path, it always follows
    static constexpr double kFollowSec = 1.0;
    void featureInit()
    {
        xyDisp.openMod = [this] (int t) { host.selectTrack (t); if (enterMod (-1)) act ("MOD of track %d (Select + tile)", t + 1); };
        euclid.mods = &mods_; modDisp.mods = &mods_;
        modDisp.openXy = [this] { if (! host.xyAvailable()) { act ("not available (XY)"); return; } enterXy(); act ("XY (MOD: Shift + upper 8, the page's XY PAD)"); };
    }
    // [push2mod] the MOD matrix of the selected track; row >= 0 = that row selected
    bool enterMod (int row)
    {
        const int t = host.selectedTrack();
        if (! host.modAvailable (t)) { act ("not available (MOD: track %d is not a SAMPLE track)", t + 1); return false; }
        modDisp.row = row;
        setDisplay (&modDisp);
        if (host.featurePage() != 3) host.modOpen (t);
        return true;
    }
    // QUICK ASSIGN: Select held + an encoder touched on a Device page = that knob is the next free MOD row's DESTINATION
    void quickAssign (int k)
    {
        char w[64] = "";
        const int r = host.modQuickAssign (k, w, sizeof w);
        char ln[160];
        if (r >= 0) { modDisp.row = r; setDisplay (&modDisp); std::snprintf (ln, sizeof ln, "push2: QUICK ASSIGN encoder %d -> %s = MOD row %d DESTINATION; pick its SOURCE", k + 1, w, r + 1); }
        else std::snprintf (ln, sizeof ln, "push2: QUICK ASSIGN encoder %d: %s", k + 1, w);
        if (log) log (ln);
    }
    Mode* euPrev = nullptr;
    int euPrevLay = 0;
    bool euActive = false;
    void enterEuclid()
    {
        if (! euActive) { euPrev = current; euPrevLay = drums.lay; euActive = true; }
        euclid.reset();
        for (int k = 0; k < DrumsMode::kLays && drums.lay != DrumsMode::Lanes; ++k) drums.toggleLayout();   // LANES (its own lane0 = the selected track's)
        setModeQuiet (drums);
        setDisplay (&euclid);
        if (host.featurePage() != 2) host.genOpen();
    }
    void enterXy()
    {
        if (current != &xyPads) xyPrev = current;
        setModeQuiet (xyPads);
        setDisplay (&xyDisp);
        if (host.featurePage() != 1) host.xyOpen();
    }
    // the SP-16 page with a Push mode of its own opened (any source) while Push shows the Device view: that mode; the
    // page closed: back to the Device view. A pad mode / display left on its own takes its partner along.
    void featureSync()
    {
        const int fp = host.featurePage();
        if (fp != lastFeature)
        {
            const int was = lastFeature;
            lastFeature = fp;
            if (fp == 1 && display == &device && host.xyAvailable()) { enterXy(); if (log) log ("push2: XY follows the SP-16 page"); }
            else if (was == 1 && display == &xyDisp) setDisplay (&device, false);
            else if (fp == 2 && display == &device && host.localInputAge() < kFollowSec) { enterEuclid(); if (log) log ("push2: EUCLID follows the SP-16 page"); }   // [push2euclid]
            else if (was == 2 && display == &euclid) setDisplay (&device, false);
            else if (fp == 3 && display == &device && host.localInputAge() < kFollowSec) { modDisp.row = -1; setDisplay (&modDisp, false); if (log) log ("push2: MOD follows the SP-16 page"); }   // [push2mod]
            else if (was == 3 && display == &modDisp && ! list.shown()) setDisplay (&device, false);
        }
        if (display == &euclid && current != &drums) setDisplay (&device, false);
        if (euActive && display != &euclid)
        {   // [push2euclid] EUCLID left: DRUMS' layout and the pad mode from before come back
            euActive = false;
            for (int k = 0; k < DrumsMode::kLays && drums.lay != euPrevLay; ++k) drums.toggleLayout();
            if (current == &drums && euPrev != nullptr && euPrev != &drums && euPrev != &xyPads) setModeQuiet (*euPrev);
        }
        if (display == &xyDisp && current != &xyPads) setDisplay (&device, false);
        if (current == &xyPads && display != &xyDisp) setModeQuiet (xyPrev != nullptr && xyPrev != &xyPads ? *xyPrev : static_cast<Mode&> (drums));
    }
    // ---- [push2w2] wave 2: Push's edit buttons the Live way (docs/PUSH2_FULL_MAP.md; PUSH2_MAPPING.md 2.14) ----------
    double evNow = 0.0;                                // the event's own time (kCancel = a made-up release)
    // anything else pressed / turned while a button is held: that button was a modifier, not a tap
    void markUsed (int c)
    {
        struct { HoldButton* b; int cc; } all[] = { { &hbAccent, cc::Accent }, { &hbMute, cc::Mute }, { &hbSolo, cc::Solo }, { &hbStop, cc::StopClip },
            { &hbDup, cc::Duplicate }, { &hbQuant, cc::Quantize }, { &hbFixed, cc::FixedLength }, { &hbLayout, cc::Layout },
            { &hbScale, cc::Scale }, { &repeat.btn, cc::Repeat }, { &hbView, viewBtn } };
        for (auto& x : all) if (x.b->down && x.cc != c) x.b->used = true;
    }
    // the log line of something a button did when let go (Core::button logs presses only)
    void logUp (int c, const char* what)
    {
        // [push2fix] callers pass actBuf() itself: act ("%s", actBuf()) is vsnprintf with source = destination (UB).
        // glibc (the unit's builds) writes the destination first and the line came out empty ("... (release) -> ");
        // macOS libc happened to copy it. Copy first.
        char w[96];
        std::snprintf (w, sizeof w, "%s", what != nullptr ? what : "");
        what = w;
        act ("%s", what);
        if (! log) return;
        char nb[16], ln[160];
        std::snprintf (ln, sizeof ln, "push2: button %s (release) -> %s", ccName (c, nb, sizeof nb), what);
        log (ln);
    }
    // Mute / Solo / Stop Clip (Live): tap = the selected track; held a few moments with nothing else = the mode locked
    // on (pads / track buttons then mute / solo / stop), pressed again = unlocked; held + pad / track button = that track
    void holdMode (HoldButton& b, bool& flag, int c, bool down, int kind)
    {
        static const char* nm[3] = { "mute", "solo", "stop clip" };
        if (down)
        {
            b.press (evNow); flag = true;
            act (b.unlocking ? "%s mode locked (let go to unlock)" : "%s (tap = selected track, hold = lock, + pad / track button)", nm[kind]);
            return;
        }
        const bool unl = b.unlocking;
        const bool tap = b.release (evNow);
        flag = b.locked;
        if (unl) { if (! b.locked) logUp (c, kind == 0 ? "mute mode unlocked" : kind == 1 ? "solo mode unlocked" : "stop clip mode unlocked"); return; }
        if (! tap) return;
        const int t = host.selectedTrack();
        char w[64];
        if (kind == 0) { host.setTrackMuted (t, ! host.trackMuted (t)); std::snprintf (w, sizeof w, "%s track %d", host.trackMuted (t) ? "mute" : "unmute", t + 1); }
        else if (kind == 1) { host.toggleSolo (t); std::snprintf (w, sizeof w, "solo track %d %s", t + 1, host.trackSoloed (t) ? "on" : "off"); }
        else std::snprintf (w, sizeof w, host.launchTrack (t, Host::kStopClip) ? "stop track %d" : "not available (stop track %d)", t + 1);
        logUp (c, w);
    }
    // Duplicate: + Session clip / scene, + DRUMS step / pad / bar; alone (tapped) = the pattern onto the next empty one
    void duplicateButton (bool down)
    {
        if (down)
        {
            hbDup.press (evNow); mods_.duplicate = true;
            session.dupT = session.dupK = -1; session.dupDone = false; drums.dupPad = drums.loop.dupBar = notes.loop.dupBar = -1;
            act ("duplicate (tap = the pattern; + clip / scene / pad / step / bar)");
            return;
        }
        const bool tap = hbDup.release (evNow);
        mods_.duplicate = false;
        host.endCopyPaste();                                                        // [fix163]
        actBuf()[0] = 0;
        session.duplicateRelease (evNow == kCancel);
        if (actBuf()[0]) logUp (cc::Duplicate, actBuf());
        drums.dupPad = drums.loop.dupBar = notes.loop.dupBar = -1;
        if (! tap) return;
        const int k = host.currentPattern(), to = host.nextEmptyPattern (k);
        char w[96];
        if (! host.canEdit()) std::snprintf (w, sizeof w, "not available");
        else if (to < 0) std::snprintf (w, sizeof w, "no empty pattern");
        else if (host.duplicatePattern (k, to, -1, true)) std::snprintf (w, sizeof w, "pattern %d -> pattern %d (%s; Undo goes back)", k + 1, to + 1, host.playing() ? "queued" : "cued");
        else std::snprintf (w, sizeof w, "not available");
        logUp (cc::Duplicate, w);
    }
    // New (Live: a new empty clip for the selected track, the others keep playing): the pattern onto the next empty one
    // without the selected track's steps, queued (cued when stopped)
    void newPattern()
    {
        const int t = host.selectedTrack(), k = host.currentPattern(), to = host.nextEmptyPattern (k);
        if (! host.canEdit()) { act ("not available"); return; }
        if (to < 0) { act ("no empty pattern"); return; }
        if (host.duplicatePattern (k, to, t, true)) act ("new: pattern %d = pattern %d without track %d (%s; Undo goes back)", to + 1, k + 1, t + 1, host.playing() ? "queued" : "cued");
        else act ("not available");
    }
    void openPanel (EditPanel::Kind k) { if (edit.kind != k) { edit.close(); edit.kind = k; modeChip(); } }
    void closePanel (EditPanel::Kind k) { if (edit.kind == k) edit.close(); }
    bool sessionLike() const { return current == &session || current == &overview; }
    bool wave2Button (int c, bool down)
    {
        switch (c)
        {
            case cc::Repeat:                                      // tap = latch, hold = momentary (DRUMS track pads)
                if (current != &drums && ! repeat.btn.down && down && repeat.btn.latched) { repeat.btn.latched = false; act ("repeat off"); return true; }   // [pushhang]
                if (current != &drums && ! repeat.btn.down) { if (down) act ("not available (Repeat: DRUMS pads)"); return true; }
                if (down) { repeat.btn.press (evNow); act ("repeat %s (tap = latch; rate on the scene buttons)", Repeat::nameOf (repeat.rate)); return true; }
                if (repeat.btn.release (evNow)) { repeat.btn.latched = ! repeat.btn.latchedAtPress; logUp (c, repeat.btn.latched ? "repeat latched" : "repeat off"); }
                return true;
            case cc::Quantize:
                // [push2dec] Live: tap = quantize the selected clip (the selected track's steps in this pattern: QUANTIZE
                // TO + AMOUNT, undo); held + DRUMS pad / Session clip = that one; Shift + Quantize = the settings (latched;
                // again = closed); held alone = the settings while held. With the settings shown, a tap closes them.
                if (down)
                {
                    hbQuant.press (evNow); mods_.quantize = true;
                    hbQuant.latchedAtPress = edit.kind == EditPanel::Kind::Quantize;
                    quantShift = mods_.shift;
                    if (hbQuant.latchedAtPress) { edit.close(); act ("QUANTIZE settings closed"); }
                    else if (quantShift) { openPanel (EditPanel::Kind::Quantize); act ("QUANTIZE settings (Shift + Quantize again closes)"); }
                    else act ("quantize (tap = the selected clip; + pad / clip = that one; hold / Shift = settings)");
                    return true;
                }
                {
                    mods_.quantize = false;
                    const bool was = hbQuant.latchedAtPress, tap = hbQuant.release (evNow);
                    if (was || quantShift) { quantShift = false; return true; }
                    if (tap)
                    {
                        actBuf()[0] = 0;
                        if (! host.canEdit()) act ("not available (quantize)");
                        else quantizeClip (host, cfg, host.currentPattern(), host.selectedTrack());
                        logUp (c, actBuf());
                    }
                    else closePanel (EditPanel::Kind::Quantize);
                }
                return true;
            case cc::FixedLength:
                if (down) { hbFixed.press (evNow); openPanel (EditPanel::Kind::Length); act ("FIXED LENGTH: lower buttons = 1 beat .. 16 bars"); return true; }
                hbFixed.release (evNow);
                closePanel (EditPanel::Kind::Length);
                popup (3, false, lastInput);
                return true;
            case cc::DoubleLoop:
                if (mods_.shift || (! down && patternHeld)) return false;   // Shift + Double Loop (its release too, Shift up or not) = SP-16 SHIFT + PATTERN (alias)
                if (down) { const int n = host.patternLength(); popup (3, false, lastInput); act (host.doublePattern() ? "double loop: %d -> %d steps (Undo goes back)" : "not available (%d steps, max 256)", n, n * 2); }
                return true;
            case cc::New:
                if (! down) return true;
                if (buttonsDown[cc::Record])
                {   // Record + New = CAPTURE (a PLUGIN track's notes into the pattern while REC plays)
                    const int t = host.selectedTrack();
                    if (host.canCapture (t)) { host.setCapture (t, ! host.captureOn (t)); act ("CAPTURE %s on track %d", host.captureOn (t) ? "on" : "off", t + 1); }
                    else act ("not available (CAPTURE: PLUGIN tracks)");
                    return true;
                }
                newPattern();
                return true;
            case cc::Automate:
                if (! down) return true;
                if (mods_.del)
                {
                    const int t = host.selectedTrack(), n = host.clearMotion (t);
                    act (n > 0 ? "clear motion of track %d (%d lanes; Undo brings them back)" : "track %d has no motion here", t + 1, n);
                    return true;
                }
                host.setMotionArmed (! host.motionArmed());
                act ("MOTION record %s", host.motionArmed() ? "on for this track (REC + knobs = motion)" : "off for this track (REC records hits / notes only)");
                return true;
            case cc::Convert:
                if (! down) return true;
                trackMix = false; setDisplay (&device);
                if (mods_.shift) { press ("track", true); press ("track", false); act ("SP-16 SHIFT + TRACK (live sampling)"); }
                else { host.navGo (Nav::Clip); act ("SAMPLING/EDIT of track %d", host.selectedTrack() + 1); }
                return true;
            case cc::Scale:
                if ((! host.scaleEditable() || current != &notes) && ! hbScale.down && edit.kind != EditPanel::Kind::Scale) { if (down) act ("not available (Scale: NOTES)"); return true; }
                if (down) { hbScale.press (evNow); hbScale.latchedAtPress = edit.kind == EditPanel::Kind::Scale; if (hbScale.latchedAtPress) edit.close(); else openPanel (EditPanel::Kind::Scale); act ("SCALE %s", hbScale.latchedAtPress ? "closed" : "(keys on the buttons, scale on the encoders)"); return true; }
                if (! hbScale.release (evNow) && ! hbScale.latchedAtPress && evNow != kCancel) closePanel (EditPanel::Kind::Scale);   // held = momentary
                return true;
            case cc::Setup:
                if (mods_.shift) return false;                    // Shift + Setup = UTILITY
                if (down) { if (edit.kind == EditPanel::Kind::Setup) { edit.close(); act ("PUSH SETUP closed"); } else { openPanel (EditPanel::Kind::Setup); act ("PUSH SETUP (encoders 1-5)"); } }
                return true;
            case cc::Layout:
                layoutButton (down);
                return true;
            case cc::PageLeft: case cc::PageRight:                // MELODIC SEQUENCER: Page = its 8-step pages (Live)
                if (current == &notes && notes.seqOn())
                {   // [merge push2-lanes + push2-plugin-knobs] a PLUGIN track's melodic sequencer with its plug-in on DEVICE:
                    // Page < > = the step pages (Live), Shift + Page < > = the plug-in's previous / next bank
                    Mods plain = mods_; plain.shift = false;
                    if (mods_.shift && display == &device && device.plugPage (c, down, plain)) return true;
                    current->button (c, down, mods_);
                    return true;
                }
                return false;
            case cc::Pedal1:                                      // Live: sustain
            {   // [push2dec] the selected track at the press decides: MIDI / AS-1 = CC 64; SAMPLE = HOLD (every SAMPLE
                // track's pad let go keeps sounding until the pedal is up, PadHold)
                const int t = host.selectedTrack();
                if (down)
                {
                    if (host.canSustain (t)) { sustainTrack = t; host.sustain (t, true); act ("sustain on (track %d)", t + 1); }
                    else if (host.canHold (t)) { hold.on = true; act ("HOLD on (SAMPLE pads keep sounding until the pedal is up)"); }
                    else act ("not available (footswitch 1: MIDI / AS-1 sustain, SAMPLE hold)");
                }
                else if (sustainTrack >= 0) { host.sustain (sustainTrack, false); sustainTrack = -1; logUp (c, "sustain off"); }
                else if (hold.on) { char w[48]; std::snprintf (w, sizeof w, "HOLD off (%d released)", hold.release (host)); logUp (c, w); }
                return true;
            }
            case cc::Pedal2:                                      // Live: tap = Record, double tap = New
                if (! down || evNow == kCancel) return true;
                if (evNow - foot2At < 0.4)
                {
                    press ("rec", true); press ("rec", false);    // the first tap's Record undone
                    newPattern();
                    foot2At = -1e9;
                    return true;
                }
                press ("rec", true); press ("rec", false);
                foot2At = evNow;
                act ("SP-16 REC (double tap = New)");
                return true;
            default: return false;
        }
    }
    // Layout: SESSION = SCENE OVERVIEW (tap toggles, hold = momentary, Shift + Layout = locked); DRUMS / NOTES =
    // [push2lanes] tap = the next layout, hold = the loop-length pads (momentary), Shift + Layout = them locked
    void layoutButton (bool down)
    {
        if (sessionLike())
        {
            if (down)
            {
                hbLayout.press (evNow);
                hbLayout.latchedAtPress = current == &overview;
                if (mods_.shift) { overviewLocked = ! (current == &overview && overviewLocked); }
                if (current == &overview && ! mods_.shift) { overviewLocked = false; mixTabs = false; setMode (session); setDisplay (&mix, false); act ("SESSION"); }
                else if (current != &overview) { overview.follow(); setMode (overview); host.navGo (Nav::SceneManager); act ("SCENE OVERVIEW%s (tap / hold; Shift + Layout = lock)", overviewLocked ? " locked" : ""); }
                else act (overviewLocked ? "SCENE OVERVIEW locked" : "SCENE OVERVIEW unlocked");
                return;
            }
            const bool tap = hbLayout.release (evNow);
            if (! tap && ! hbLayout.latchedAtPress && ! overviewLocked && current == &overview && evNow != kCancel)
            { mixTabs = false; setMode (session); setDisplay (&mix, false); logUp (cc::Layout, "SESSION (overview was momentary)"); }
            return;
        }
        // [push2lanes] DRUMS / NOTES (Live): tap = the next layout; hold = the loop-length pads while held (paint);
        // Shift + Layout = the loop pads locked on / off
        if (! current->canLayout()) { if (down) act ("not used"); return; }
        if (down)
        {
            hbLayout.press (evNow);
            if (mods_.shift) { hbLayout.used = true; current->loopLock = ! current->loopLock; act ("loop pads %s", current->loopLock ? "locked (Shift + Layout again = off)" : "off"); }
            else act ("layout: tap = next, hold = loop pads");
            return;
        }
        const double at = hbLayout.at;
        if (hbLayout.release (evNow) && evNow - at < kLoopHold && ! mods_.shift) { current->toggleLayout(); logUp (cc::Layout, current->layoutName()); logMode(); }   // a tap = the loop pads never showed
    }
    void wave2Tick (double now)
    {
        struct { HoldButton* b; bool* f; int cc; const char* what; } locks[] = {
            { &hbMute, &mods_.mute, cc::Mute, "mute mode locked (pads / track buttons mute; press again to unlock)" },
            { &hbSolo, &mods_.solo, cc::Solo, "solo mode locked (pads / track buttons solo; press again to unlock)" },
            { &hbStop, &mods_.stopClip, cc::StopClip, "stop clip mode locked (pads / track buttons stop; press again to unlock)" } };
        for (auto& l : locks)
            if (l.b->lockDue (now)) { l.b->locked = true; *l.f = true; logUp (l.cc, l.what); }
        if (hbQuant.heldFor (now, 0.4) && ! hbQuant.latchedAtPress && ! hbQuant.used && edit.kind == EditPanel::Kind::None) openPanel (EditPanel::Kind::Quantize);   // [push2dec] not while it is a modifier
        if (current == &drums || repeat.on()) repeat.tick (host, now, mods_.accent);
    }
    void wave2Reset()
    {
        for (HoldButton* b : { &hbAccent, &hbMute, &hbSolo, &hbStop, &hbDup, &hbQuant, &hbFixed, &hbLayout, &hbScale, &hbNew }) b->reset();
        repeat.reset();
        mods_.accent = mods_.mute = mods_.solo = mods_.stopClip = mods_.duplicate = mods_.quantize = false;
        quantShift = false;
        edit.close();
        overviewLocked = trackMix = false;
        if (sustainTrack >= 0) { host.sustain (sustainTrack, false); sustainTrack = -1; }
        if (hold.on || hold.pads != 0 || ! hold.notes.empty()) hold.release (host);   // [push2dec] the HOLD pedal's pads
        if (settingsDirty) saveSettings();                                             // [push2dec]
    }
    // ---- [push2r4] round 4 (docs/PUSH2_GAPS_2026-12-20.md) -------------------------------------------------------------
public:
    PushHw hw;                                         // Push's strip / aftertouch / power, read at connect (PushStrip.h)
    static constexpr int kPopPhones = 4;               // popKind: Shift + Master = HEADPHONES
    static constexpr double kPeekSec = 1.5, kUsbWarnSec = 5.0;
    int recPending = -1;                               // an empty Session slot pressed while playing: REC on when it plays
    bool recSawQueue = false;
    double recAt = 0.0;
    static constexpr double kRecQueueSec = 1.0;
private:
    // B: hold Session / Note / Device / Mix / Clip = that view only while held (Live); tap = latched as before
    struct ViewSnap { Mode* mode = nullptr; DisplayMode* disp = nullptr; bool mixTabs = false, trackMix = false, userMix = false, chosen = false; int nav = -1; };
    HoldButton hbView;
    int viewBtn = -1;
    bool viewArmed = false;                            // the press changed the view: a hold goes back on release
    ViewSnap viewSnap;
    static bool isViewButton (int c) { return c == cc::Session || c == cc::Note || c == cc::Device || c == cc::Mix || c == cc::Clip; }
    ViewSnap snapView() const { ViewSnap v; v.mode = current; v.disp = display; v.mixTabs = mixTabs; v.trackMix = trackMix; v.userMix = userMix; v.chosen = displayChosen; v.nav = host.navMark(); return v; }
    static bool sameView (const ViewSnap& a, const ViewSnap& b) { return a.mode == b.mode && a.disp == b.disp && a.mixTabs == b.mixTabs && a.trackMix == b.trackMix && a.nav == b.nav; }
    void viewPress (int c) { hbView.reset(); hbView.press (evNow); viewBtn = c; viewArmed = false; viewSnap = snapView(); }
    void viewPressed() { if (viewBtn >= 0 && hbView.down) viewArmed = ! sameView (viewSnap, snapView()); }
    // the release: true = handled (a hold went back)
    bool viewRelease (int c)
    {
        if (c != viewBtn) return false;
        viewBtn = -1;
        const bool tap = hbView.release (evNow);
        if (tap || ! viewArmed || evNow == kCancel) return false;
        viewArmed = false;
        // pads still down end in the mode that took them (the restored mode never saw their press: no stuck note)
        for (int i = 0; i < 64; ++i) if (padsDown[i]) { Event e; e.type = Event::PadUp; e.num = note::PadFirst + i; event (e, kCancel); }
        const ViewSnap& v = viewSnap;
        if (v.mode != nullptr) setMode (*v.mode);
        if (v.disp != nullptr) setDisplay (v.disp, v.chosen);
        if (v.disp == &euclid && ! euActive)
        {   // [merge] EUCLID held away from: featureSync put DRUMS' own layout back meanwhile; EUCLID again = LANES again
            // (euPrev / euPrevLay still hold the mode and layout from before EUCLID, for when it is left for good)
            euActive = true;
            for (int k = 0; k < DrumsMode::kLays && drums.lay != DrumsMode::Lanes; ++k) drums.toggleLayout();
        }
        displayChosen = v.chosen;
        mixTabs = v.mixTabs; trackMix = v.trackMix; userMix = v.userMix;
        host.navReturn (v.nav);
        char nb[16], w[64];
        std::snprintf (w, sizeof w, "back to %s (%s was held: momentary)", current->name(), ccName (c, nb, sizeof nb));
        logUp (c, w);
        logMode();
        return true;
    }
    // C: the strip set-up per context + its LEDs (spec 3.21): NOTES pitch bend / SP-16 PITCH = Push's own spring;
    // REPEAT, USER rows and HOLD = no spring, EMBER16 draws the value
    int stripHeldPos = -1, stripCtx = -1;
    void stripOut (double now)
    {
        if (link == nullptr || ! ready || ! (link->caps() & kCapSysex) || ! hw.stripKnown()) return;
        const bool own = stripOwned();
        const int mode = own ? 0 : host.stripMode();
        const bool hold = ! own && host.stripHold();
        const int ctx = (own ? 8 : 0) + mode * 2 + (hold ? 1 : 0);
        if (ctx != stripCtx) { stripCtx = ctx; stripHeldPos = -1; }
        const int flags = own || (mode == 0 && ! hold) ? strip::kDefault : strip::kHostLeds;
        uint8_t leds[strip::kLeds];
        const bool shown = stripTouched || stripHeldPos >= 0;
        stripLeds (mode, stripTouched ? stripPos : stripHeldPos, shown, leds);
        hw.strip (*link, flags, leds, now);
    }
    void stripReleased() { stripHeldPos = ! stripOwned() && host.stripHold() ? stripPos : -1; }
    // A / D: count-in, USB power, the Session peek, REC into an empty slot
    double peekAt = -1e9, usbWarnAt = -1e9;
    int peekSeen = -1;
    void r4Tick (double now)
    {
        if (session.peekK != peekSeen) { peekSeen = session.peekK; peekAt = now; }
        if (session.peekK >= 0 && ! mods_.select && now - peekAt > kPeekSec) session.peekK = session.peekT = peekSeen = -1;
        if (hw.takePowerNews() && hw.onUsbPower())
        {
            usbWarnAt = now;
            if (log) log ("push2: Push 2 on USB power (no power supply): LEDs and screen dimmed by Push");
        }
        if (recPending >= 0)
        {
            if (host.currentPattern() == recPending && host.playing())
            {
                if (! host.recording()) { press ("rec", true); press ("rec", false); }
                if (log) { char ln[96]; std::snprintf (ln, sizeof ln, "push2: REC into pattern %d (empty slot)", recPending + 1); log (ln); }
                recPending = -1;
            }
            else if (! host.playing() || (host.queuedPattern() >= 0 && host.queuedPattern() != recPending)
                     || (recSawQueue && host.queuedPattern() < 0)) recPending = -1;   // another pattern / cancelled / STOP: dropped
            else if (host.queuedPattern() == recPending) recSawQueue = true;
            else if (! recSawQueue && now - recAt > kRecQueueSec) recPending = -1;   // never queued (chain / arrangement): dropped
        }
    }
    void r4Reset() { hbView.reset(); viewBtn = -1; viewArmed = false; stripHeldPos = -1; stripCtx = -1; recPending = -1; session.peekK = session.peekT = -1; }
    // D: Session pad on an empty slot of the selected track = record a new clip there (user decision 2026-12-20).
    // EMBER16 records into the playing pattern, so the pattern changes to k first: stopped = at once + REC armed;
    // playing = queued, REC goes on when k plays (no notes land in the old pattern).
    void recordEmpty (int t, int k)
    {
        if (k == host.currentPattern())
        {
            if (host.recording()) { act ("track %d pattern %d: already recording", t + 1, k + 1); return; }
            press ("rec", true); press ("rec", false);
            act ("REC into track %d pattern %d (empty slot)", t + 1, k + 1);
            return;
        }
        host.selectPattern (k);
        if (! host.playing())
        {
            if (! host.recording()) { press ("rec", true); press ("rec", false); }
            act ("REC armed into pattern %d for track %d (empty slot; PLAY starts it)", k + 1, t + 1);
            return;
        }
        recPending = k; recSawQueue = false; recAt = evNow;
        act ("pattern %d queued, REC on when it plays (track %d empty slot)", k + 1, t + 1);
    }
    void r4Overlays (View& v, double now)
    {
        const int cs = host.countInStep();
        if (cs >= 0)
        {   // [push2r4] COUNT IN (Live: a bar flashing in tempo): the box shows the beats left, on for the first half of each beat
            const int left = (std::max (0, host.countInSteps() - cs) + 3) / 4;
            if (cs % 4 < 2) std::snprintf (v.message, sizeof v.message, "COUNT IN  %d", left);
            return;
        }
        if (now - usbWarnAt >= 0.0 && now - usbWarnAt < kUsbWarnSec && ! v.message[0]) PUSH_SET (v.message, "PUSH 2 ON USB POWER: LEDS DIMMED");
    }
    bool quantShift = false;                           // [push2dec] this Quantize press was Shift + Quantize (settings)
    void saveSettings() { settingsDirty = false; if (onSettingsSave) onSettingsSave(); }
    void sendSetup()
    {
        if (link == nullptr || ! ready || ! (link->caps() & kCapSysex)) return;
        uint8_t m[32];
        link->send (m, setLedBrightness (m, cfg.ledBrightness));
        link->send (m, setDisplayBrightness (m, cfg.displayBrightness));
        for (int i = 0; i < 8; ++i) link->send (m, setPadCurveBlock (m, cfg.padCurve, i));
    }
    static constexpr double kLoopHold = 0.25;          // [push2lanes] Layout held this long = the loop pads (momentary)
    void wave2Paint()
    {
        const bool ed = host.canEdit();
        auto lit = [&] (int c, bool avail, bool on) { surface.setCc (c, ! avail ? col::WOff : on ? col::WFull : col::WDark); };
        surface.setCc (cc::Mute, mods_.mute ? col::MuteOn : col::WhiteDim);
        surface.setCc (cc::Solo, mods_.solo ? col::Solo : col::WhiteDim);
        lit (cc::Duplicate, ed, mods_.duplicate);
        lit (cc::New, ed, false);
        lit (cc::Quantize, host.canEdit(), hbQuant.down || edit.kind == EditPanel::Kind::Quantize);   // [push2dec] a real quantize
        lit (cc::FixedLength, ed, hbFixed.down);
        lit (cc::DoubleLoop, ed && host.patternLength() * 2 <= 256, false);
        lit (cc::Convert, true, false);
        lit (cc::Clip, host.trackKind (host.selectedTrack()) != TrackKind::Thru, display == &device && host.navShown (Nav::Sequence));   // THRU: no SEQ
        surface.setCc (cc::Automate, host.motionArmed() ? (host.recording() && host.playing() ? col::Rec : col::RecDim) : col::WDark);
        lit (cc::Repeat, current == &drums, repeat.on());
        lit (cc::Scale, host.scaleEditable() && current == &notes, edit.kind == EditPanel::Kind::Scale);
        lit (cc::Setup, true, edit.kind == EditPanel::Kind::Setup || mods_.shift);
        if (trackMix && ! (display == &device && host.navShown (Nav::TrackMixer))) trackMix = false;   // left the track's MIXER
        lit (cc::Mix, true, (display == &mix && ! sessionView()) || trackMix);   // lit: Mix again = the other mix (Global <-> Track)
        if (sessionLike()) lit (cc::Layout, true, current == &overview);
        else if (current == &song) surface.setCc (cc::Layout, col::WOff);
        if (edit.active()) edit.paint (surface);
    }
    // [push2nav] encoder fine control = touch it and hold still for kFineHold s before turning (Push Shift is the SP-16
    // SHIFT); Select held still works too
    static constexpr double kFineHold = 0.4;
    bool fineFor (int i)
    {
        if (i < 0 || i > 7) return mods_.select;
        if (! encTurned[i])
        {
            encTurned[i] = true;
            encFine[i] = encTouched[i] && lastInput - encTouchAt[i] >= kFineHold;
        }
        return encFine[i] || mods_.select;
    }
    void encoder (int c, int ticks)
    {
        const bool fineAny = cfg.shiftIsSp16Shift ? mods_.select : mods_.shift;
        if (mods_.select) selectUsed = true;
        panel.ticksPerDetent = cfg.ticksPerDetent;                  // PUSH KNOB SPEED: one setting for every encoder
        if (c >= cc::Enc1 && c <= cc::Enc8)
        {   // [push2map] encoders 1-8 work only what the Push display shows: STEP DETAIL, else the display mode
            // (DEVICE = the SP-16 dock knobs, MIX = Push's mixer). Never the SP-16 knobs behind another mode's labels.
            const int i = c - cc::Enc1;
            const bool plugOn = display == &device && device.plugOn();   // [push2plug] a plug-in's parameters: Shift = fine (as MIX)
            const bool fine = (cfg.shiftIsSp16Shift ? fineFor (i) : mods_.shift) || ((display == &mix || plugOn) && mods_.shift);   // [push2flow] MIX: Shift = fine
            encTurn (i);
            if (list.shown()) { list.encoder (i, ticks, fine, cfg.ticksPerDetent); return; }   // [push2flow]
            if (edit.encoder (i, ticks)) return;                         // [push2w2] SCALE / QUANTIZE / LENGTH / SETUP
            // [push2flow] the encoder feel: values Push changes itself (MIX, VOLUME, STEP DETAIL, the arranger cursor) take
            // at most cfg.accelCap() ticks a message; the SP-16 dock knobs keep their ticks (PUSH KNOB SPEED + the pages'
            // own speed curves)
            step.stepTicks = arranger.stepTicks = cfg.stepTicks();
            if ((step.active() && ! deviceOwnsStep()) || display == &mix || (display == &device && (i == 6 || plugOn)) || (display == &arranger && i == 0))
                ticks = cfg.shape (ticks);
            if (step.active() && ! deviceOwnsStep()) { step.encoder (i, ticks, fine); if (step.edited) current->markHeldUsed(); return; }
            if (display == &mix) mixTurnedAt = lastInput;                 // [pushlook2]
            if (display != nullptr) { display->encoder (i, ticks, fine, mods_); if (display == &device && heldStepKey >= 0) current->markHeldUsed(); }
            return;
        }
        const bool fine = fineAny;
        const bool phones = c == cc::MasterEnc && mods_.shift;        // [push2r4] Shift + Master = the headphone level (Live: pre-cue)
        const int pk = c == cc::Tempo ? 0 : c == cc::Swing ? 1 : phones ? kPopPhones : 2;
        if (c == cc::Tempo || c == cc::Swing || c == cc::MasterEnc)   // [push2look] the value popup follows the turn
            popup (pk, (popKind == pk || (pk == kPopPhones && popKind == 2)) && popTouched, lastInput);
        if (c == cc::Tempo) { host.nudgeBpm (fine || mods_.shift ? ticks * 0.1 : (double) ticks); return; }   // detented: 1 tick = 1; [push2r4] Shift = 0.1 (Live)
        if (c == cc::Swing || c == cc::MasterEnc) ticks = cfg.shape (ticks);   // [push2flow] the encoder feel
        int& a = c == cc::Swing ? accSwing : accMaster;
        if (c != cc::Swing && c != cc::MasterEnc) return;
        a += ticks;
        const int n = fine ? a : a / cfg.stepTicks();        // [push2flow] the encoder feel
        if (n == 0) return;
        a -= fine ? a : n * cfg.stepTicks();
        if (c == cc::Swing) host.nudgeSwing (n); else if (phones) host.nudgePhones (n); else host.nudgeMaster (n);
    }
    // [push2nav] while Push Shift is held: the status line shows what Shift + each nearby control does (spec 2.10)
    void shiftHint (View& v)
    {
        // [merge] items in priority order, each added only while the whole row fits the status line at 11 px (drawn
        // with no shrinking: PushView.h): the pad meanings of this mode, the Push entries (XY / EUCLID / MOD, the Master
        // button and the Master encoder), then the SP-16 SHIFT aliases
        const char* items[16]; int n = 0;
        if (current == &drums) { items[n++] = "PAD STOP"; items[n++] = "STEP COPY"; items[n++] = "BAR LENGTH"; }
        else if (current == &notes) items[n++] = "PAD STOP";
        else if (current == &session) { items[n++] = "PAD SELECT"; items[n++] = "STOP CLIP ALL"; }
        else if (current == &song) items[n++] = "ARROWS x8";
        if (host.navShown (Nav::Home) && host.xyAvailable()) items[n++] = "DEVICE XY";
        else if (host.ownPage()) items[n++] = "DEVICE ON SP-16";        // [pushpage]
        items[n++] = "CLIP EUCLID";
        items[n++] = "MIX MOD";
        if (display == &device) items[n++] = "MASTER SEND FX";          // Shift + Master button: the mode's own Master
        else if (display == &mix) items[n++] = "MASTER STRIP";
        items[n++] = "MASTER ENC PHONES";                               // Shift + Master encoder: HEADPHONES
        items[n++] = "REC SAMPLING";
        items[n++] = "DBL LENGTH";
        items[n++] = "SESSION SCENES";
        items[n++] = "NOTE ARRANGER";
        items[n++] = "SETUP UTILITY";
        std::snprintf (v.hint, sizeof v.hint, "SHIFT ");
        for (int i = 0; i < n; ++i)
        {
            char t[sizeof v.hint];
            std::snprintf (t, sizeof t, "%s%s%s", v.hint, i == 0 ? " " : " . ", items[i]);
            char a[sizeof v.hint + 64];
            look::prettify (t, a, (int) sizeof a);
            if (Canvas::textWidth (a, kHintPx) > kHintW) continue;      // too long: the next (shorter) one may still fit
            std::snprintf (v.hint, sizeof v.hint, "%s", t);
        }
    }
    static constexpr int kHintPx = look::S, kHintW = 932;                     // the status line (PushView.h draws it so)
    // [push2plug] Shift held on a plug-in's parameters (a touched encoder's full name wins: it is set already)
    void plugHint (View& v)
    {
        if (v.hint[0]) return;
        std::snprintf (v.hint, sizeof v.hint, "BANK %d/%d  .  SHIFT + ENCODER = FINE . SHIFT + PAGE < > = %s . DELETE + TOUCH = DEFAULT",
                       device.plug.bank() + 1, std::max (1, device.plug.bankCount()),
                       current == &notes && notes.seqOn() ? "PREV / NEXT BANK" : "FIRST / LAST BANK");   // [merge] the melodic sequencer keeps Page < > for its steps
    }
    // [push2map] the pad mode's own context (the display is DEVICE / MIX): appended to the context line
    void padContext (View& v)
    {
        static const char* rates[] = { "1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4" };
        const int t = host.selectedTrack(), r = host.trackRate (t);
        char b[40];
        if (const int ws = host.waitingScene(); ws >= 0 && (current == &session || current == &overview))   // [scenekeys]
        { if (host.waitingPattern() < 0) std::snprintf (b, sizeof b, "SCENE %d: PICK PATTERN", ws + 1); else std::snprintf (b, sizeof b, "SCENE %d P%d NEXT", ws + 1, host.waitingPattern() + 1); }
        else if (current == &session) std::snprintf (b, sizeof b, "SESSION P%d-%d", session.r + 1, session.r + 8);
        else if (current == &overview) std::snprintf (b, sizeof b, "SCENES %c", 'A' + overview.bank);
        else if (current == &song) std::snprintf (b, sizeof b, "SONG %d-%d", song.c0 + 1, song.c0 + 8);
        else if (current == &drums && drums.lay == DrumsMode::Lanes) std::snprintf (b, sizeof b, "DRUMS LANES T%d-%d BAR %d %s", drums.lane0 + 1, drums.lane0 + 4, drums.p + 1, r >= 0 && r < 6 ? rates[r] : "");   // [push2lanes]
        else if (current == &drums && drums.lay == DrumsMode::Pads64) std::snprintf (b, sizeof b, "DRUMS 64 PADS");
        else if (current == &drums) std::snprintf (b, sizeof b, "DRUMS BARS %d-%d %s", drums.p + 1, drums.p + 2, r >= 0 && r < 6 ? rates[r] : "");
        else std::snprintf (b, sizeof b, "%s OCT %d", notes.seqOn() ? (notes.lay == NotesMode::Seq32 ? "NOTES SEQ+32" : "NOTES SEQ") : notes.inKey ? "NOTES IN KEY" : "NOTES CHROM", notes.octave);
        const size_t n = std::strlen (v.context);
        std::snprintf (v.context + n, sizeof v.context - n, " | %s", b);
    }
    // ---- [push2map] log lines -------------------------------------------------------------------------------------
    void logMode()
    {
        if (! log) return;
        if (deferMode) { modePending = true; return; }    // [push2flow] after the button line
        char ln[96];
        std::snprintf (ln, sizeof ln, "push2: mode %s + %s", current->name(), display != nullptr ? display->name() : "-");
        if (std::strcmp (ln, lastModeLine) == 0) return;
        std::snprintf (lastModeLine, sizeof lastModeLine, "%s", ln);
        log (ln);
    }
    // [push2nav] "push2: nav <breadcrumb>" whenever the SP-16 hierarchy position changes (any source: Push or the SP-16)
    void logCrumb()
    {
        if (! log) return;
        const unsigned k = host.navKey();                  // [pushpage] not 200 times a second for the same text
        if (k != 0 && k == crumbKey) return;
        crumbKey = k;
        char c[96]; host.navCrumb (c, sizeof c);
        if (std::strcmp (c, lastCrumb) == 0) return;
        std::snprintf (lastCrumb, sizeof lastCrumb, "%s", c);
        char ln[128]; std::snprintf (ln, sizeof ln, "push2: nav %s", c);
        log (ln);
    }
    // [push2flow] "push2: list <name> item N/M "<text>"" whenever the open list or its cursor changes (any source)
    void logList()
    {
        ListInfo li;
        char key[64] = "";
        if (list.shown (li)) std::snprintf (key, sizeof key, "%s|%d|%d", li.title, li.cursor, li.n);
        if (std::strcmp (key, lastList) == 0) return;
        const bool was = lastList[0] != 0;
        std::snprintf (lastList, sizeof lastList, "%s", key);
        char ln[160];
        if (key[0] == 0) { if (was) log ("push2: list closed"); return; }
        char t[64]; bool p = false; host.listRow (li.cursor, t, sizeof t, p);
        std::snprintf (ln, sizeof ln, "push2: list %s item %d/%d \"%s\"", li.title, li.n > 0 ? li.cursor + 1 : 0, li.n, t);
        log (ln);
    }
    void encTurn (int i) { if (! encPending[i]) encFirst[i] = lastInput; encPending[i] = true; encLast[i] = lastInput; }
    // what encoder i (0..7) works now, as "<page> knob K <label> = <value>"
    void encText (int i, char* out, int n, double now)
    {
        View v;
        if (list.shown()) { ListInfo li; host.listOpen (li); std::snprintf (out, (size_t) n, "list %s row %d/%d", li.title, li.cursor + 1, li.n); return; }   // [push2flow]
        if (step.active() && ! deviceOwnsStep()) step.view (v);
        else if (display != nullptr) display->view (v, now);
        const auto& c = v.col[i & 7];
        if (step.active() && ! deviceOwnsStep()) std::snprintf (out, (size_t) n, "STEP DETAIL step %d %s = %s", step.step + 1, c.name, c.value);
        else if (display == &device && i < 6) std::snprintf (out, (size_t) n, "%s knob %d %s = %s", host.pageTitle(), i + 1, c.name, c.value);
        else if (display == &device && i == 6) std::snprintf (out, (size_t) n, "track %d VOLUME = %s", host.selectedTrack() + 1, c.value);
        else if (display == &device) std::snprintf (out, (size_t) n, "%s selector", host.pageTitle());
        else if (display == &mix) std::snprintf (out, (size_t) n, "%s %s = %s", v.mode, c.name, c.value);
        else std::snprintf (out, (size_t) n, "nothing (no display mode)");
    }
    void logTick (double now)
    {
        if (! log) return;
        const char* pt = host.pageTitle();
        if (std::strcmp (pt, lastPage) != 0)
        {
            std::snprintf (lastPage, sizeof lastPage, "%s", pt);
            char ln[128]; std::snprintf (ln, sizeof ln, "push2: page -> %s", pt);
            log (ln);
        }
        logCrumb();
        logList();                                         // [push2flow]
        for (int i = 0; i < 8; ++i)
        {   // one line per encoder per 200 ms with the latest value; 60 ms after the last tick (the page has drawn)
            if (! encPending[i] || now - encLog[i] < 0.2) continue;
            if (now - encLast[i] < 0.06 && now - encFirst[i] < 0.2) continue;
            encPending[i] = false; encLog[i] = now;
            char t[128], ln[180];
            encText (i, t, sizeof t, now);
            std::snprintf (ln, sizeof ln, "push2: enc %d -> %s", i + 1, t);
            log (ln);
        }
    }
    void paint (double now)
    {
        syncWindows();
        current->loopOverlay = current->hasLoopOverlay() && (current->loopLock || (! sessionLike() && hbLayout.heldFor (now, kLoopHold)));   // [push2lanes]
        current->paint (surface, now);
        const auto w = [&] (int c, bool on) { surface.setCc (c, on ? col::WFull : col::WDark); };
        surface.setCc (cc::Play, host.playing() ? col::Play : col::WhiteDim);
        surface.setCc (cc::Record, host.recording() ? col::Rec : col::RecDim);
        surface.setCc (cc::Mute, mods_.mute ? col::MuteOn : col::WhiteDim);
        surface.setCc (cc::Solo, mods_.solo ? col::Solo : col::WhiteDim);
        surface.setCc (cc::StopClip, ! host.canStopTrack() ? col::Off : mods_.stopClip ? col::Rec : col::WhiteDim);   // [push2nav] track stop
        surface.setCc (cc::Automate, col::Off);
        w (cc::Session, current == &session || current == &overview);
        w (cc::Note, current == &drums || current == &notes || current == &song);
        surface.setCc (cc::Device, display == &device ? col::WFull : col::WDark);
        surface.setCc (cc::Mix, display == &mix && ! sessionView() ? col::WFull : col::WDark);   // [push2flow] lit = pressing does nothing
        if (display != nullptr) display->paint (surface);
        if (sessionView()) session.paintRows (surface, now);                      // [push2nav] scenes / tracks over the MIX tabs
        if (step.active() && ! deviceOwnsStep()) step.paint (surface);
        list.paint (surface);                                                     // [push2flow]
        w (cc::Shift, mods_.shift); w (cc::Delete, mods_.del);
        surface.setCc (cc::Duplicate, col::WOff);                                  // [push2map] not built: dark
        w (cc::Accent, mods_.accent); w (cc::Metronome, host.metronomeOn());
        surface.setCc (cc::TapTempo, col::WDark);
        surface.setCc (cc::Undo, host.canUndo() ? col::WLight : col::WOff);
        // not built yet: dark, so nothing promises a function (Device, Mix, Browse, Clip, Setup ... stages 3 / 6)
        if (display == nullptr) surface.setCc (cc::Master, col::WDark);           // [masterpage] Master = the MASTER page
        surface.setCc (cc::AddTrack, host.canTrackType() ? col::WDark : col::WOff);                                                              // [push2flow] TRACK TYPE
        for (int c : { cc::Convert, cc::Quantize, cc::New, cc::FixedLength, cc::Scale, cc::Repeat })
            surface.setCc (c, col::WOff);
        surface.setCc (cc::AddDevice, host.canAddDevice() ? col::WDark : col::WOff);                           // [push2flow]
        surface.setCc (cc::Browse, host.navShown (Nav::Browse) ? col::WFull : col::WDark);                      // [push2nav] lit = shown:
        surface.setCc (cc::Clip, host.navShown (Nav::Clip) ? col::WFull : col::WDark);                          // again = closed
        surface.setCc (cc::Setup, mods_.shift ? col::WLight : col::WOff);                                         // Shift + Setup = UTILITY
        surface.setCc (cc::DoubleLoop, mods_.shift ? col::WLight : col::WOff);                                    // Shift + Double Loop = LENGTH
        surface.setCc (cc::Select, mods_.select ? col::WFull : col::WDark);
        const bool seqPages = current == &notes && notes.seqOn() && ! (mods_.shift && display == &device && device.plugOn());   // [merge] the melodic sequencer's Page LEDs (NotesMode::paint) stay; Shift = the plug-in's banks
        if (seqPages) {}
        else if (display == &device && device.plugOn())
        {   // [push2plug] the plug-in's banks: lit = there is a bank that way
            surface.setCc (cc::PageLeft, device.plug.canPage (-1) ? col::WDark : col::WOff);
            surface.setCc (cc::PageRight, device.plug.canPage (1) ? col::WDark : col::WOff);
        }
        else if (display == &device)
        {   // [push2flow] lit = the press does something: < = the latch off / the previous sub-page; > = the latch on / the next
            surface.setCc (cc::PageLeft, shiftLatch ? col::WLight : host.navSubPageExists (-1) ? col::WDark : col::WOff);
            surface.setCc (cc::PageRight, shiftLatch ? (host.navSubPageExists (1) ? col::WFull : col::WOff) : col::WDark);
        }
        wave2Paint();                                                      // [push2w2]
    }
    // STEP DETAIL (3.7): follow the pad mode's held step. With DEVICE shown, the SP-16's own lock path takes it (the
    // step key held, Host::holdStepKey); otherwise the STEP DETAIL overlay edits it natively.
    void followHeldStep (double now)
    {
        const int t = host.selectedTrack(), s = current->heldStep (now);
        if (display == &device && host.hasStepKey())
        {
            if (step.active()) { step.step = -1; }
            if (s != heldStepKey)
            {
                if (heldStepKey >= 0) host.holdStepKey (heldTrack, heldStepKey, false);
                heldStepKey = s; heldTrack = t;
                if (s >= 0) host.holdStepKey (t, s, true);
            }
            return;
        }
        if (heldStepKey >= 0) { host.holdStepKey (heldTrack, heldStepKey, false); heldStepKey = -1; }
        if (s != step.step) { step.track = t; step.step = s; step.edited = false; step.undoTaken = false; }
    }
    // [pushlook2] DRUMS / NOTES show themselves while nobody asked for the mixer (Mix) or another page; an encoder touched (they are
    // the mixer's) shows the mixer for as long
    bool padPage (double now) const
    {
        if (display != &mix || userMix || mix.master || (current != &drums && current != &notes)) return false;
        for (bool t : mix.touched) if (t) return false;
        return now - mixTurnedAt >= 0.8 || mixTurnedAt > now;
    }
    double mixTurnedAt = -1e9;
    void padView (View& v, double now)
    {
        const int t = host.selectedTrack();
        char tn[24]; host.trackName (t, tn, sizeof tn);
        if (current == &session)
        {
            PUSH_SET (v.mode, "EMBER16 . SESSION");
            if (const int ws = host.waitingScene(); ws >= 0)      // [scenekeys] the grid shows the chosen scene
                std::snprintf (v.context, sizeof v.context, host.waitingPattern() < 0 ? "SCENE %d: PICK PATTERN" : "SCENE %d PATTERN %d NEXT", ws + 1, host.waitingPattern() + 1);
            else
            std::snprintf (v.context, sizeof v.context, "PATTERNS %d-%d . %.1f BPM", session.r + 1, session.r + 8, host.bpm());
            for (int i = 0; i < 8; ++i)
            {
                const int k = session.w + i;
                auto& c = v.col[i];
                host.trackName (k, c.name, sizeof c.name);
                const int src = host.trackSource (k);
                if (host.playing()) std::snprintf (c.value, sizeof c.value, src < 0 ? "STOP" : "P%02d", src + 1);
                else PUSH_SET (c.value, host.trackMuted (k) ? "MUTED" : "");
                c.valueColour = host.playing() ? ink::Green : ink::Dim;
                c.meter = host.meterLevel (k);
                sessionColumn (c, host, k);                    // [push2look] drawn as the SESSION body
                if (host.trackMuted (k)) c.barColour = ink::Dim;
                PUSH_SET (v.upper[i].label, host.trackMuted (k) ? "MUTED" : "MUTE");
                v.upper[i].lit = host.trackMuted (k); v.upper[i].colour = host.trackMuted (k) ? ink::EmberSoft : 0;
                trackButton (v.lower[i], host, k, k == t);
            }
            v.style = View::Style::Session;
            return;
        }
        static const char* rates[] = { "1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4" };
        const int r = host.trackRate (t), len = std::max (1, host.patternLength()), ps = host.playStep (t);
        const char* rate = r >= 0 && r < 6 ? rates[r] : "--";
        auto& h = v.head;
        // the upper buttons stay the mixer's tabs (one of them = the mixer), the lower ones its tracks
        { View m; zeroInit (m); mix.view (m, now); for (int i = 0; i < 8; ++i) { v.upper[i] = m.upper[i]; v.upper[i].lit = false; v.lower[i] = m.lower[i]; } }
        char pos[16] = "";
        if (ps >= 0) std::snprintf (pos, sizeof pos, " \xc2\xb7 BAR %d", ps / 16 + 1);
        int f0 = 0, f1 = 0; current->stepFrame (f0, f1);
        if (current == &drums)
        {   // [pushlook2] the drum you are on: its steps in the bars the pads show, how hard each one is
            PUSH_SET (v.mode, "EMBER16 . DRUMS");
            std::snprintf (v.context, sizeof v.context, "TRACK %02d . %s . P%02d", t + 1, tn, host.currentPattern() + 1);
            auto& q = v.steps;
            q.on = true; q.drum = true; q.n = (uint8_t) (len - (drums.lay == DrumsMode::Pads64 ? 0 : f0 / 16 * 16) > 16 ? 32 : 16); q.first = (int16_t) (drums.lay == DrumsMode::Pads64 ? 0 : f0 / 16 * 16); q.colour = trackInk (host, t);
            int hits = 0;
            for (int i = 0; i < len; ++i) hits += host.stepIsOn (t, i);
            for (int i = 0; i < q.n; ++i)
            {
                const int k = q.first + i;
                if (k >= len) break;
                if (host.stepIsOn (t, k)) q.vel[i] = (uint8_t) std::max (1, host.stepVelocity (t, k));
                if (host.stepHasLocks (t, k)) q.locks |= 1u << i;
            }
            if (ps >= q.first && ps < q.first + q.n) q.play = (int8_t) (ps - q.first);
            PUSH_SET (h.big, tn);
            const int bars = std::min (2, std::max (1, (len - q.first + 15) / 16));
            std::snprintf (h.line[0], sizeof h.line[0], bars > 1 ? "PATTERN %02d \xc2\xb7 BARS %d-%d" : "PATTERN %02d \xc2\xb7 BAR %d", host.currentPattern() + 1, q.first / 16 + 1, q.first / 16 + 2);
            std::snprintf (h.line[1], sizeof h.line[1], "%d HIT%s \xc2\xb7 %s", hits, hits == 1 ? "" : "S", rate);
            WaveData w;
            if (host.sampleWave (t, w) && w.n > 0)
            {
                h.waves = true;
                for (int i = 0; i < View::Head::kWave; ++i)
                {
                    int m = 0; for (int k = i * w.n / View::Head::kWave; k < std::max (i * w.n / View::Head::kWave + 1, (i + 1) * w.n / View::Head::kWave); ++k) m = std::max (m, std::max ((int) w.hi[k], -(int) w.lo[k]));
                    h.wave[i] = (uint8_t) m;
                }
            }
            std::snprintf (h.line[2], sizeof h.line[2], "%s%s", drums.layoutName(), pos);
            h.press = (int16_t) host.atNow (t);
            return;
        }
        PUSH_SET (v.mode, "EMBER16 . NOTES");
        std::snprintf (v.context, sizeof v.context, "TRACK %02d . %s", t + 1, tn);
        static const char* keys[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const int root = (host.scaleRoot() % 12 + 12) % 12;
        const char* sc = host.scaleName();
        std::snprintf (h.big, sizeof h.big, "%s %s", keys[root], sc);
        const bool minor = std::strcmp (sc, "MINOR") == 0, major = std::strcmp (sc, "MAJOR") == 0;
        if (minor || major) { std::snprintf (h.line[0], sizeof h.line[0], "%d%c \xc2\xb7 %s", (7 * (root + (minor ? 3 : 0)) + 7) % 12 + 1, minor ? 'A' : 'B', tn); }   // the Camelot code (MasterKeyCore.h)
        else PUSH_SET (h.line[0], tn);
        h.hot = true;
        std::snprintf (h.line[1], sizeof h.line[1], "%s \xc2\xb7 OCT %d \xc2\xb7 %s", notes.seqOn() ? (notes.lay == NotesMode::Seq32 ? "SEQ + KEYS" : "SEQUENCER") : notes.inKey ? "IN KEY" : "CHROMATIC", notes.octave, rate);
        int held[8]; const int nh = notes.heldNotes (held, 8);
        char hs[40] = ""; char nb[8];
        for (int i = 0; i < nh; ++i) { std::strncat (hs, noteName (held[i], nb, sizeof nb), sizeof hs - std::strlen (hs) - 2); if (i + 1 < nh) std::strncat (hs, " ", sizeof hs - std::strlen (hs) - 1); }
        if (nh > 0) PUSH_SET (h.line[2], hs); else std::snprintf (h.line[2], sizeof h.line[2], "PATTERN %02d%s", host.currentPattern() + 1, pos);
        auto& q = v.roll;
        q.on = true; q.root = (uint8_t) root; q.mask = (uint16_t) (host.scaleMask() & 0xfff);
        const int first = notes.seqOn() ? f0 / 32 * 32 : ps >= 0 ? ps / 32 * 32 : 0;
        q.steps = (uint8_t) std::max (1, std::min (32, len - first));
        int lo = 127, hi = 0;
        const bool longNotes = host.trackKind (t) != TrackKind::Sample && host.trackKind (t) != TrackKind::Thru;
        for (int s = 0; s < q.steps && q.count < 64; ++s)
        {
            if (! host.stepIsOn (t, first + s)) continue;
            int ns[4]; int n = host.stepNotes (t, first + s, ns, 4);
            if (n <= 0 && ! longNotes) { ns[0] = 60; n = 1; }                  // a sample at its own pitch
            const int g = longNotes ? host.stepParamValue (t, first + s, StepParam::Length) : 0;
            for (int i = 0; i < n && q.count < 64; ++i)
            {
                auto& o = q.note[q.count++];
                o.step = (uint8_t) s; o.note = (uint8_t) std::max (0, std::min (127, ns[i])); o.vel = (uint8_t) std::max (1, host.stepVelocity (t, first + s)); o.len = (uint16_t) std::max (1, std::min (256, g > 0 ? g : 4));
                lo = std::min (lo, (int) o.note); hi = std::max (hi, (int) o.note);
            }
        }
        for (int i = 0; i < nh; ++i) { const int k = std::max (0, std::min (127, held[i])); q.held[k >> 5] |= 1u << (k & 31); lo = std::min (lo, k); hi = std::max (hi, k); }
        if (lo > hi) { lo = 12 * (notes.octave + 1) + root; hi = lo + 12; }
        while (hi - lo < 17) { if (lo > 0) --lo; if (hi < 127 && hi - lo < 17) ++hi; }   // never fewer than 18 rows, else a jump of a semitone looks like an octave
        q.lo = (uint8_t) lo; q.hi = (uint8_t) hi;
        if (ps >= first && ps < first + q.steps) q.play = (int8_t) (ps - first);
        q.press = (uint8_t) (host.atNow (t) * 127 / 1000);
        (void) now;
    }
    bool deferMode = false, modePending = false;        // [push2flow] log order
    char dropWhy[48] = "";                             // [push2flow] why the SHIFT layer went off last
    char lastList[64] = "";
public:
    int repeatsIgnored = 0;                            // [push2flow] (tests)
private:
    bool displayChosen = false;
    bool mixTabs = false, shiftLatch = false, selectUsed = true, shiftTrack = false, patternHeld = false;   // [push2nav]
    bool userMix = false;                              // [push2nav] MIX chosen with the Mix button (else DEVICE follows Note)
    unsigned latchPage = 0; int latchTrack = -1;
    double encTouchAt[8] {}; bool encTurned[8] {}, encFine[8] {};
    unsigned crumbKey = 0;                             // [pushpage]
    char lastCrumb[96] = "";
    unsigned frameGen = 0;
    char lastPage[96] = "", lastModeLine[96] = "";
    bool encPending[8] {};
    double encFirst[8] {}, encLast[8] {}, encLog[8] { -1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9 };
    Transport* link = nullptr;
    Parser parser;
    DisplayMode* display = nullptr;
    int heldStepKey = -1, heldTrack = 0, stripPos = 64;
    bool encTouched[8] {};
    double lastFrame = -1e9, lastInput = -1e9;
    Mode* current = &session;
    Mods mods_;
    bool ready = false, wasReady = false, stripTouched = false, anyHeld = false;
    // [push2anim] the change gate: the View last sent, the next one, the heal frames left
    View shownView, nextView;
    bool viewValid = false, haveShown = false, animMoving = false, dispWasOk = false;
    double lastPoll = -1e9;
    int healLeft = 0;
    bool padsDown[64] {}, buttonsDown[128] {};
    // [pushat] the track each held track pad presses (it keeps it until it is up, whatever the layout becomes); the strongest counts
    int8_t pressTrack[64]; uint8_t pressVal[64] {};
    void trackPress (int i, int v, int t = -1)
    {
        if (v > 0 && pressTrack[i] < 0) pressTrack[i] = (int8_t) t;
        t = pressTrack[i];
        pressVal[i] = (uint8_t) v;
        if (t < 0) return;
        if (v <= 0) pressTrack[i] = -1;
        for (int j = 0; j < 64; ++j) if (pressTrack[j] == t) v = std::max (v, (int) pressVal[j]);
        host.trackPressure (t, v);
    }
    double lastHello = 0, lastHeld = 0, lastFlush = 0;
    int ticks = 0, accSwing = 0, accMaster = 0;
};
} // namespace push
