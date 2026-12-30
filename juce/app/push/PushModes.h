// [push2] The pad-layer modes: SESSION (spec 3.1) and DRUMS layout LOOP (3.3). Each mode owns the 8x8 pads, the 8 scene
// buttons, the arrows / octave / page buttons and the upper / lower display buttons while it is shown; it acts through
// push::Host and paints into push::Surface. Plain C++.
#pragma once
#include <algorithm>
#include <cstdio>
#include <functional>
#include "PushConfig.h"
#include "PushHost.h"
#include "PushSurface.h"
#include "PushView.h"

namespace push
{
// [push2look] a track's screen colour = the palette's track.N for its SP-16 COLOR # (as the SP-16 screen draws it)
inline uint16_t trackInk (const Host& h, int t) { return trackScreenInk (h.trackColour (t)); }
// [push2look] a lower button that is track k: its number, its name, M / S chips, lit = selected
inline void trackButton (View::Button& l, const Host& h, int k, bool lit)
{
    std::snprintf (l.label, sizeof l.label, "%d", k + 1);
    h.trackName (k, l.name, sizeof l.name);
    l.track = true; l.lit = lit; l.colour = trackInk (h, k);
    if (h.trackSoloed (k)) { PUSH_SET (l.chip, "S"); l.chipColour = ink::Cyan; }
    else if (h.trackMuted (k)) { PUSH_SET (l.chip, "M"); l.chipColour = ink::Ember; }
}
// [push2look] a SESSION column: the pattern track k plays (or is stopped), the one queued, its progress and 16 steps
inline void sessionColumn (View::Column& c, const Host& h, int k, int peek = -1)
{
    if (peek >= 0)
    {   // [push2r4] Select + scene / clip: pattern `peek` shown (its first bar), nothing launched, no play mark
        c.muted = h.trackMuted (k);
        c.play = peek;
        for (int s = 0; s < 16; ++s) if (h.stepIsOnIn (peek, k, s)) c.steps = (uint16_t) (c.steps | 1u << s);
        c.bar = true; c.barColour = c.muted ? ink::Dim : trackInk (h, k);
        return;
    }
    c.running = h.playing();
    c.muted = h.trackMuted (k);
    const int src = h.trackSource (k);
    c.play = h.trackStopped (k) || (c.running && src < 0) ? -1 : src >= 0 ? src : h.currentPattern();
    const int q = h.trackLaunchQueued (k), qp = h.queuedPattern();
    if (q == Host::kStopClip) c.next = View::kNextStop;
    else if (q >= 0 && q != c.play) c.next = q;
    else if (qp >= 0 && qp != c.play) c.next = qp;
    const int ps = h.playStep (k), len = std::max (1, h.patternLength());
    if (ps >= 0) { c.progress = ps * 1000 / len; c.head = ps % 16; c.barNow = (int8_t) (ps / 16); }
    c.bars = (int8_t) ((len + 15) / 16);
    const int base = ps >= 0 ? ps / 16 * 16 : 0;
    for (int s = 0; s < 16; ++s) if (h.stepIsOn (k, base + s)) c.steps = (uint16_t) (c.steps | 1u << s);
    c.bar = true; c.barColour = c.muted ? ink::Dim : trackInk (h, k);
}

// Modifier buttons held on Push (Core keeps them)
struct Mods
{
    bool shift = false, select = false, del = false, mute = false, solo = false, stopClip = false, duplicate = false,
         accent = false, quantize = false;                     // [push2dec] quantize: Quantize held (+ pad / clip = that one)
};

// The blink EMBER16 times itself (2.6): on / off every 1/8 note, on the transport's beat grid while playing, on the
// clock at the current BPM while stopped.
inline bool blinkOn (const Host& h, double now)
{
    const double eighths = h.playing() ? h.beats() * 2.0 : now * std::max (20.0, h.bpm()) / 30.0;
    return ((long long) eighths & 1) == 0;
}
// [push2nav] the "playing" pulse (Live: a playing clip pulses green): bright on the first half of each beat
inline bool pulseOn (const Host& h, double now)
{
    const double b = h.playing() ? h.beats() : now * std::max (20.0, h.bpm()) / 60.0;
    return b - (double) (long long) b < 0.5;
}

// `now` of a release EMBER16 makes up itself (BYE, a lost release found by the heartbeat): it ends what the pad started
// but never acts as a tap (no step toggle)
constexpr double kCancel = -1.0;

class Mode
{
public:
    virtual ~Mode() = default;
    virtual const char* name() const = 0;
    virtual Page page() const = 0;
    // a pad (note 36..99) / a button (CC) this mode owns; true = handled
    virtual bool pad (int note, bool down, int vel, const Mods&, double now) = 0;
    virtual bool button (int cc, bool down, const Mods&) = 0;
    virtual void paint (Surface&, double now) = 0;
    // Push pad note -> SP-16 track the pad plays (aftertouch routing), -1 none
    virtual int padTrack (int /*note*/) const { return -1; }
    // per-pad pressure / the touch strip, when the mode plays them itself (NOTES); false = Core's default routing
    virtual bool pressure (int /*note*/, int /*value127*/) { return false; }
    virtual bool strip (int /*value127*/) { return false; }
    virtual bool stripRelease() { return false; }
    // the step pad held longest (STEP DETAIL, 3.7): step >= 0 when one is held past stepHoldSec
    virtual int heldStep (double /*now*/) const { return -1; }
    virtual void markHeldUsed() {}
    // [push2w2] Layout (Live: DRUMS loop selector <-> 16 velocities, NOTES play <-> melodic sequencer): false = this mode
    // has one layout (Layout dark)
    virtual bool canLayout() const { return false; }
    virtual void toggleLayout() {}
    virtual const char* layoutName() const { return ""; }
    // [push2lanes] Live: Layout held = the loop-length pads (momentary), Shift + Layout = locked. Core sets loopOverlay
    // each refresh; false = this mode / layout has none
    virtual bool hasLoopOverlay() const { return false; }
    bool loopOverlay = false, loopLock = false;
    // the steps the pads show (STEP DETAIL's 64-step strip frames them)
    virtual void stepFrame (int& from, int& to) const { from = 0; to = 31; }
};

// ---- [push2dec] Quantize (Live: Quantize = the selected clip, + pad / clip = that one; Shift + Quantize = settings) ----
// Quantize To: Live's grids without the mixed ones (Config::quantGrid)
constexpr int kQuantGrids = 6;
inline double quantGridBeats (int i) { static const double b[kQuantGrids] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 }; return b[std::max (0, std::min (kQuantGrids - 1, i))]; }
inline const char* quantGridName (int i) { static const char* n[kQuantGrids] = { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }; return n[std::max (0, std::min (kQuantGrids - 1, i))]; }
// track t's steps in pattern k toward the grid by the amount (one undo point when something moves); says what it did
inline int quantizeClip (Host& h, const Config& c, int k, int t)
{
    const int n = h.quantizeClip (k, t, quantGridBeats (c.quantGrid), c.quantAmount);
    if (n < 0) act ("not available (quantize)");
    else if (n == 0) act ("quantize track %d pattern %d: already on %s (%d %%)", t + 1, k + 1, quantGridName (c.quantGrid), c.quantAmount);
    else act ("quantize track %d pattern %d: %d steps to %s, %d %% (Undo goes back)", t + 1, k + 1, n, quantGridName (c.quantGrid), c.quantAmount);
    return n;
}

// ---- SESSION (3.1): columns = tracks w..w+7, rows = patterns r..r+7, scene buttons = pattern rows ---------------------
// [push2flow] a scene button / pad (Session upper row, the overview): always what the SP-16 SCENE key would do now.
// Another scene queued and the current one pressed = the queue cancelled (the current scene queued again); the queued
// one pressed again = nothing new; else that scene (queued while playing). The lights: current = solid, queued = blinking.
inline void sceneGo (Host& host, int sc)
{
    const int cur = host.currentScene(), q = host.queuedScene();
    if (const int w = host.waitingScene(); w >= 0 && host.waitingPattern() < 0 && (sc == w || sc == cur))
    {   // [scenekeys] the chosen scene again, or the current one = the choice cancelled
        host.cancelSceneChoice(); act ("scene %d no longer chosen", w + 1);
        return;
    }
    if (q >= 0 && sc == q) { act ("scene %d already queued", sc + 1); return; }
    if (sc == cur && q >= 0) { host.stayInScene(); act ("scene %d stays (scene %d no longer queued)", sc + 1, q + 1); return; }
    if (sc == cur) { act ("scene %d already %s", sc + 1, host.playing() ? "playing" : "selected"); return; }
    host.goScene (sc);
    if (host.waitingScene() == sc) { act ("scene %d: pick a pattern", sc + 1); return; }   // [scenekeys]
    act ("scene %d%s", sc + 1, host.playing() ? " (queued)" : "");
}
// [scenekeys] pattern k for the chosen scene (every track: a scene change cannot be launched per track)
inline void scenePick (Host& host, int k)
{
    const int w = host.waitingScene();
    host.pickPattern (k);
    act ("scene %d pattern %d%s", w + 1, k + 1, host.playing() ? " (queued)" : "");
}
// a pattern of the chosen scene on a pad: picked = blinking, with steps = lit, empty = dark
inline int scenePickColour (const Host& host, int k, bool steps, int lit, double now)
{
    if (host.waitingPattern() == k) return blinkOn (host, now) ? col::Play : col::Off;
    return steps ? lit : col::Off;
}
inline bool sceneHasSteps (const Host& host, int sc, int k)
{
    for (int t = 0; t < 16; ++t) if (host.patternTrackSteps (sc, k, t)) return true;
    return false;
}
class SessionMode : public Mode
{
public:
    SessionMode (Host& h, const Config& c) : host (h), cfg (c) {}
    const char* name() const override { return "SESSION"; }
    Page page() const override { return Page::SceneManager; }
    int w = 0, r = 0;                                          // window: first track, first pattern

    // [push2nav] Session pads, Push / Live style. Column = track w + col, row = pattern r + row (current scene).
    //  - playing: the pad launches that track's pattern k at the next BAR (Host::launchTrack = Sequencer::launchTrack,
    //    transient: any pattern / scene change puts every track back); the pattern the track already plays (nothing
    //    queued for it) = nothing restarts. Chains / the arrangement / a pattern change queued: launchTrack refuses,
    //    the pad queues the whole pattern row instead (as its scene button).
    //  - stopped: the pad cues pattern k (what PLAY starts; a stopped SP-16 has one pattern).
    //  - either way the pad selects track t (Live: a launched clip's track is selected), once per press.
    //  Stop Clip + pad = stop that track; Shift + pad = select the track only (Push: select without launching).
    const std::function<void (const char*)>* log = nullptr;   // Core's "push2: ..." lines
    void logLaunch (int t, int k)                              // "push2: launch track T pattern P" / "... stop" (t -1 = a row)
    {
        if (log == nullptr || ! *log) return;
        char ln[96];
        if (t < 0) std::snprintf (ln, sizeof ln, "push2: launch row pattern %d", k + 1);
        else if (k == Host::kStopClip) std::snprintf (ln, sizeof ln, "push2: launch track %d stop", t + 1);
        else std::snprintf (ln, sizeof ln, "push2: launch track %d pattern %d", t + 1, k + 1);
        (*log) (ln);
    }
    bool pad (int note, bool down, int, const Mods& m, double) override
    {
        if (! isPad (note)) return false;
        if (! down) return true;
        const int t = w + padCol (note), k = r + padRow (note);
        if (host.waitingScene() >= 0)
        {   // [scenekeys] the grid shows the chosen scene: a pad picks its pattern; no clip edits on a scene not playing
            if (m.duplicate || m.quantize || m.select || m.shift || m.mute || m.solo || m.stopClip || m.del) act ("not available (pick a pattern for scene %d first)", host.waitingScene() + 1);
            else scenePick (host, k);
            return true;
        }
        if (m.duplicate)
        {   // [push2w2] Duplicate + clip A (+ clip B ...): A copied onto B; A alone (Duplicate let go) = the next slot of A's
            // track with no steps (Session::duplicateRelease)
            if (dupT < 0) { dupT = t; dupK = k; dupDone = false; act ("duplicate: track %d pattern %d chosen (press a target, or let go: next empty)", t + 1, k + 1); return true; }
            if (t == dupT && k == dupK) { act ("duplicate: the source itself"); return true; }
            dupDone = true;
            act (host.copyClip (dupK, dupT, k, t, true) ? "copy track %d pattern %d -> track %d pattern %d" : "not available (track %d pattern %d -> track %d pattern %d)", dupT + 1, dupK + 1, t + 1, k + 1);
            return true;
        }
        if (m.quantize) { quantizeClip (host, cfg, k, t); return true; }   // [push2dec] Quantize + clip = that clip
        if (m.select) { host.selectTrack (t); peekK = k; peekT = t; act ("select track %d, show pattern %d (not launched)", t + 1, k + 1); return true; }   // [push2r4] Live: Select + clip
        if (m.shift) { host.selectTrack (t); act ("select track %d", t + 1); return true; }
        if (m.mute) { host.setTrackMuted (t, ! host.trackMuted (t)); act ("mute track %d", t + 1); return true; }
        if (m.solo) { host.toggleSolo (t); act ("solo track %d", t + 1); return true; }
        if (m.stopClip) { stopTrack (t); return true; }
        if (m.del)
        {   // [push2w2] Delete + clip = that track's steps in pattern k (Live: delete the clip), also while it plays: one
            // undo point (Push Undo brings it back)
            if (! host.trackHasSteps (k, t)) { act ("track %d pattern %d is empty", t + 1, k + 1); return true; }
            host.clearTrackSteps (k, t); act ("clear track %d in pattern %d (undo: Undo)", t + 1, k + 1);
            return true;
        }
        if (recordEmpty && t == host.selectedTrack() && ! host.trackHasSteps (k, t)) { recordEmpty (t, k); return true; }   // [push2r4] Live: empty slot = record
        launch (t, k);
        if (host.selectedTrack() != t) host.selectTrack (t);
        return true;
    }
    // [push2r4] Select + scene / clip: the pattern shown on the display without launching (-1 none; Core times it out)
    int peekK = -1, peekT = -1;
    std::function<void (int, int)> recordEmpty;            // [push2r4] Core: REC into an empty slot (track, pattern)
    // [push2w2] Duplicate let go: a source clip with no target = the next pattern after it where that track is empty
    int dupT = -1, dupK = -1; bool dupDone = false;
    void duplicateRelease (bool cancel)
    {
        const int t = dupT, k = dupK;
        dupT = dupK = -1;
        if (t < 0 || dupDone || cancel) return;
        int to = -1;
        for (int i = 1; i < 64 && to < 0; ++i) if (! host.trackHasSteps ((k + i) % 64, t)) to = (k + i) % 64;
        if (to < 0) { act ("duplicate: no empty slot for track %d", t + 1); return; }
        act (host.copyClip (k, t, to, t, true) ? "copy track %d pattern %d -> next empty pattern %d" : "not available (track %d pattern %d -> %d)", t + 1, k + 1, to + 1);
    }
    void stopTrack (int t)
    {
        if (host.launchTrack (t, Host::kStopClip)) { act ("stop track %d", t + 1); logLaunch (t, Host::kStopClip); }
        else act ("not available (stop track %d: stopped / chain / arrangement)", t + 1);
    }
    void launch (int t, int k)
    {
        if (! host.playing())
        {
            if (host.currentPattern() != k) { host.selectPattern (k); act ("cue pattern %d (stopped)", k + 1); }
            else act ("pattern %d already cued", k + 1);
            return;
        }
        const int q = host.trackLaunchQueued (t);
        if (host.trackSource (t) == k && (q == -1 || q == k)) { act ("track %d already plays pattern %d", t + 1, k + 1); return; }
        if (cfg.sessionLaunch == Config::SessionLaunch::OneTrack && host.launchTrack (t, k))
        {
            act ("launch track %d -> pattern %d at the next bar", t + 1, k + 1);
            logLaunch (t, k);
            return;
        }
        launchRow (k);
    }
    // a scene button: pattern k for every track; the pattern playing as it is (no track diverted, nothing queued) is
    // not restarted
    bool wantPlay = false;                                     // [pushrow] a row button while stopped: Core presses PLAY after it
    void launchRow (int k)
    {
        if (! host.playing())
        {   // [pushrow] stopped: the row plays at once, as Live's scene launch (user 2026-12-23; it only cued the pattern)
            if (host.currentPattern() != k) host.selectPattern (k);
            wantPlay = true;
            act ("play pattern %d", k + 1);
            logLaunch (-1, k);
            return;
        }
        bool diverted = false;
        for (int t = 0; t < 16 && ! diverted; ++t) diverted = host.trackSource (t) != host.currentPattern() || host.trackLaunchQueued (t) != -1;
        if (k == host.currentPattern() && host.queuedPattern() < 0 && ! diverted) { act ("pattern %d already %s", k + 1, host.playing() ? "playing" : "cued"); return; }
        host.selectPattern (k);
        act ("%s pattern %d", host.playing() ? "queue" : "cue", k + 1);
        logLaunch (-1, k);
    }
    // [push2nav] Session view (SESSION + the MIX display, its tabs not shown): upper = the 8 scenes of the current
    // bank half (tap = go to that scene, queued while playing, as the SP-16 SCENE key), lower = tracks (select; with
    // Mute / Solo / Stop Clip held: mute / solo / stop)
    int sceneBase() const { const int c = host.currentScene(); return c - c % 8; }
    bool rowButton (int c, bool down, const Mods& m)
    {
        if (c >= cc::UpperFirst && c <= cc::UpperLast)
        {
            const int sc = sceneBase() + c - cc::UpperFirst;
            if (! down) return true;
            if (sc >= 64) { act ("not used"); return true; }
            sceneGo (host, sc);                                    // [push2flow] queued / cancelled, never refused
            if (host.waitingScene() == sc) r = 0;                  // [scenekeys] a chosen scene: its patterns from the first
            return true;
        }
        if (c >= cc::LowerFirst && c <= cc::LowerLast)
        {
            const int t = w + c - cc::LowerFirst;
            if (! down) return true;
            if (m.mute) { host.setTrackMuted (t, ! host.trackMuted (t)); act ("mute track %d", t + 1); }
            else if (m.solo) { host.toggleSolo (t); act ("solo track %d", t + 1); }
            else if (m.stopClip) stopTrack (t);
            else { host.selectTrack (t); act ("select track %d", t + 1); }
            return true;
        }
        return false;
    }
    void paintRows (Surface& s, double now)
    {
        const int b0 = sceneBase();
        for (int i = 0; i < 8; ++i)
        {
            const int sc = b0 + i;
            int v = sc >= 64 ? col::Off : host.sceneUsed (sc) ? col::WhiteDim : sc < host.sceneCount() ? col::PushDarkGrey : col::Off;
            if (sc == host.queuedScene()) v = blinkOn (host, now) ? col::Play : col::Off;
            else if (sc == host.waitingScene()) v = blinkOn (host, now) ? col::White : col::Off;   // [scenekeys] chosen
            else if (sc == host.currentScene()) v = host.playing() ? col::Play : col::White;
            s.setCc (cc::UpperFirst + i, v);
            const int t = w + i, tc = host.trackColour (t);
            s.setCc (cc::LowerFirst + i, host.trackStopped (t) ? col::RecDim : host.selectedTrack() == t ? col::track (tc) : col::trackDim (tc));
        }
    }
    void decorate (View& v) const
    {
        const int b0 = sceneBase();
        for (int i = 0; i < 8; ++i)
        {
            const int sc = b0 + i;
            auto& u = v.upper[i];
            if (sc < 64 && (sc < host.sceneCount() || host.sceneUsed (sc))) std::snprintf (u.label, sizeof u.label, sc == host.queuedScene() ? "SCENE %d >" : sc == host.waitingScene() ? "SCENE %d ?" : "SCENE %d", sc + 1);   // [push2flow] > = queued (its light blinks)
            else u.label[0] = 0;
            u.lit = sc == host.currentScene(); u.dim = sc < 64 && ! host.sceneUsed (sc);
            const int t = w + i;
            auto& l = v.lower[i];
            std::snprintf (l.label, sizeof l.label, "%d", t + 1);
            if (host.trackStopped (t)) { PUSH_SET (l.chip, "STOP"); l.chipColour = ink::Lock; }
            sessionColumn (v.col[i], host, t, peekK);           // [push2look] the body: what each track plays ([push2r4] or the peeked pattern)
        }
        v.style = View::Style::Session;
    }
    bool button (int c, bool down, const Mods& m) override
    {
        if (isScene (c))
        {   // [push2w2] Delete + scene = clear that pattern (every track, undo); Duplicate + scene = copy it to the next
            // empty pattern (undo). Select + scene: not built (swallowed, never a plain launch)
            const int k = r + sceneIndex (c);
            if (! down) return true;
            if (host.waitingScene() >= 0)
            {   // [scenekeys]
                if (m.del || m.duplicate || m.select) act ("not available (pick a pattern for scene %d first)", host.waitingScene() + 1);
                else { scenePick (host, k); wantPlay = ! host.playing(); }
                return true;
            }
            if (m.del) { act (host.clearPatternAt (k) ? "clear pattern %d (undo: Undo)" : "not available (clear pattern %d)", k + 1); return true; }
            if (m.duplicate)
            {
                const int to = host.nextEmptyPattern (k);
                if (to < 0) act ("no empty pattern");
                else act (host.duplicatePattern (k, to, -1, false) ? "copy pattern %d -> next empty pattern %d" : "not available (pattern %d -> %d)", k + 1, to + 1);
                dupDone = true;
                return true;
            }
            if (m.select) { peekK = k; peekT = -1; act ("pattern %d shown (not launched)", k + 1); return true; }   // [push2r4] Live: Select + scene
            launchRow (k);
            return true;
        }
        const int step = m.shift ? 8 : 1;
        if (rowButton (c, down, m)) return true;
        switch (c)
        {
            case cc::Left: if (down) { w = std::max (0, w - step); act ("tracks %d-%d", w + 1, w + 8); } return true;
            case cc::Right: if (down) { w = std::min (8, w + step); act ("tracks %d-%d", w + 1, w + 8); } return true;
            case cc::Up: if (down) { r = std::max (0, r - step); act ("patterns %d-%d", r + 1, r + 8); } return true;
            case cc::Down: if (down) { r = std::min (56, r + step); act ("patterns %d-%d", r + 1, r + 8); } return true;
            // [push2w2] Live: Octave = 8 scenes; Shift + Octave = a bank of 16 (EMBER16 A-D); Page < > = 8 tracks
            case cc::OctaveUp: if (down) { r = m.shift ? std::max (0, (r / 16 - (r % 16 == 0 ? 1 : 0)) * 16) : std::max (0, r - 8); act ("patterns %d-%d", r + 1, r + 8); } return true;
            case cc::OctaveDown: if (down) { r = m.shift ? std::min (48, (r / 16 + 1) * 16) : std::min (56, r + 8); act ("patterns %d-%d", r + 1, r + 8); } return true;
            case cc::PageLeft: if (down) { w = std::max (0, w - 8); act ("tracks %d-%d", w + 1, w + 8); } return true;
            case cc::PageRight: if (down) { w = std::min (8, w + 8); act ("tracks %d-%d", w + 1, w + 8); } return true;
            case cc::Layout: return false;                                                                 // Core: SESSION OVERVIEW
            default: return false;
        }
    }
    int slotColour (int t, int k, double now) const
    {
        const int c = host.trackColour (t);
        if (const int ws = host.waitingScene(); ws >= 0) return scenePickColour (host, k, host.patternTrackSteps (ws, k, t), col::track (c), now);   // [scenekeys]
        const bool steps = host.trackHasSteps (k, t), on = host.playing();
        const bool queued = host.trackLaunchQueued (t) == k || (host.queuedPattern() == k && host.trackSource (t) != k);
        if (queued) return blinkOn (host, now) ? col::Play : col::Off;                 // [push2nav] blinking = queued
        if (on && host.trackSource (t) == k)
        {
            if (host.trackLaunchQueued (t) == Host::kStopClip) return blinkOn (host, now) ? col::Rec : col::Off;   // a stop queued
            if (host.recording() && t == host.selectedTrack()) return col::Rec;
            return steps ? (pulseOn (host, now) ? col::Play : col::PlayDim) : col::Off;   // [push2nav] pulsing green = playing
        }
        if (host.trackMuted (t)) return steps ? col::trackDim (c) : col::Muted;
        if (! steps) return col::Off;
        if (! on && k == host.currentPattern()) return col::White;
        return col::track (c);
    }
    void paint (Surface& s, double now) override
    {
        for (int row = 0; row < 8; ++row)
            for (int cl = 0; cl < 8; ++cl) s.setNote (padNote (row, cl), slotColour (w + cl, r + row, now));
        for (int i = 0; i < 8; ++i)
        {
            const int k = r + i;
            int sc = host.patternHasSteps (k) ? col::WhiteDim : col::Off;
            if (const int ws = host.waitingScene(); ws >= 0) sc = scenePickColour (host, k, sceneHasSteps (host, ws, k), col::WhiteDim, now);   // [scenekeys]
            else if (host.queuedPattern() == k) sc = blinkOn (host, now) ? col::Play : col::Off;
            else if (host.playing() && host.currentPattern() == k) sc = pulseOn (host, now) ? col::Play : col::PlayDim;
            s.setCc (sceneCc (i), sc);
        }
        paintRows (s, now);                                        // [push2nav] scenes / tracks (a display mode may own them)
        s.setCc (cc::Left, w > 0 ? col::WDark : col::WOff);
        s.setCc (cc::Right, w < 8 ? col::WDark : col::WOff);
        s.setCc (cc::Up, r > 0 ? col::WDark : col::WOff);
        s.setCc (cc::Down, r < 56 ? col::WDark : col::WOff);
        s.setCc (cc::OctaveUp, r > 0 ? col::WDark : col::WOff);                   // [push2w2] 8 rows, Page = 8 tracks
        s.setCc (cc::OctaveDown, r < 56 ? col::WDark : col::WOff);
        s.setCc (cc::PageLeft, w > 0 ? col::WDark : col::WOff); s.setCc (cc::PageRight, w < 8 ? col::WDark : col::WOff);
        s.setCc (cc::Layout, col::WDark);                                         // Layout = SESSION OVERVIEW
    }
private:
    Host& host;
    const Config& cfg;
};

// ---- [push2lanes] the loop-length pads (Live's loop selector), shared by DRUMS and the melodic sequencer ------------------
// Pad b = bar b (16 steps). Tap = show that bar (the mode's view moves there); hold one + tap another = the selected
// track's own loop over them; double tap = that one bar; Shift + tap = PATTERN LENGTH b + 1 bars; Delete + bar = clear
// that bar of the track; Duplicate + bar A, bar B = A onto B. Colours as Live: outside the loop grey, shown white,
// playing green, bars with steps the track colour dim, empty bars inside the length dim white, past the length dark.
struct LoopPads
{
    int barHeld = -1, lastBarTap = -1, dupBar = -1;
    double lastBarAt = -1e9;
    // returns the bar to show (>= 0), -1 = the view stays
    int press (Host& host, int t, int b, bool down, const Mods& m, double now)
    {
        if (! down) { if (barHeld == b) barHeld = -1; return -1; }
        if (m.select) return -1;
        if (m.del) { host.clearBar (t, b); act ("clear bar %d of track %d (undo: Undo)", b + 1, t + 1); return -1; }   // [push2w2]
        if (m.duplicate)
        {   // [push2w2] Duplicate + bar A, bar B = the selected track's bar A onto bar B (undo)
            if (dupBar < 0) { dupBar = b; act ("duplicate: bar %d chosen (press the target bar)", b + 1); }
            else if (dupBar != b) { host.copyBar (t, dupBar, b); act ("copy bar %d -> bar %d (track %d)", dupBar + 1, b + 1, t + 1); }
            return -1;
        }
        if (m.shift) { host.setPatternBars (b + 1); return -1; }
        if (b * 16 >= host.patternLength()) { act ("bar %d (past the length)", b + 1); return b; }
        if (barHeld >= 0 && barHeld != b)
        {   // [push2w2] Live: hold one loop pad + tap another = the loop over them (here: the selected track's own loop)
            const int a = std::min (barHeld, b), z = std::max (barHeld, b);
            host.setTrackLoop (t, 16 * a, 16 * (z - a + 1));
            act ("track %d loop bars %d-%d", t + 1, a + 1, z + 1);
            return -1;
        }
        if (b == lastBarTap && now != kCancel && now - lastBarAt < 0.35)
        {   // double tap = that one bar
            host.setTrackLoop (t, 16 * b, 16);
            act ("track %d loop bar %d", t + 1, b + 1);
            lastBarTap = -1; barHeld = b;
            return -1;
        }
        lastBarTap = b; lastBarAt = now; barHeld = b;
        return b;
    }
    // shownLo..shownHi = the bars the mode's steps show now
    static int colour (const Host& host, int t, int b, int shownLo, int shownHi)
    {
        const int c = host.trackColour (t), len = host.patternLength();
        const int playBar = host.playing() && host.playStep (t) >= 0 ? host.playStep (t) / 16 : -1;
        bool steps = false;
        for (int i = 0; i < 16 && ! steps; ++i) steps = host.stepIsOn (t, 16 * b + i);
        const int ls = host.trackLoopStart (t), ll = host.trackLoopLength (t);
        const bool inLoop = 16 * b + 15 >= ls && 16 * b < ls + ll;   // [push2w2] Live: outside the loop = grey
        return b * 16 >= len ? col::Off
             : b == playBar ? (host.recording() ? col::Rec : col::Play)
             : (b >= shownLo && b <= shownHi) ? col::White
             : ! inLoop ? col::PushDarkGrey
             : steps ? col::trackDim (c) : col::WhiteDim;
    }
};
// [push2lanes] a step pad's colour, as Live's step sequencers: grey beat marks when empty, the track colour when on
// (dim = a quiet step: velocity under 64, probability, HALF), cyan = locks, white = held, green = the playhead (red
// while recording), dark past the pattern length
inline int stepPadColour (const Host& host, int t, int s, int c, bool held)
{
    if (s < 0 || s >= host.patternLength()) return col::Off;
    if (held) return col::White;
    if (host.playing() && host.playStep (t) == s) return host.recording() ? col::Rec : col::Play;
    switch (host.genStep (t, s))                               // [push2euclid] LIVE: what the generator plays here
    {
        case -1: break;
        case 1: return col::track (c);
        case 2: return col::White;
        case 3: return col::trackDim (c);
        case 4: return col::PushDarkGrey;                      // a stored step the generator masks out
        default: return s % 4 == 0 ? col::WhiteDim : col::Off;
    }
    if (host.stepIsOn (t, s))
    {
        if (host.stepHasLocks (t, s)) return col::Cyan;
        return host.stepFaint (t, s) || host.stepVelocity (t, s) < 64 ? col::trackDim (c) : col::track (c);
    }
    return s % 4 == 0 ? col::WhiteDim : col::Off;
}

// ---- DRUMS (3.3) -----------------------------------------------------------------------------------------------------
// [push2lanes] Layout cycles LOOP SELECTOR -> 16 VELOCITIES -> LANES -> 64 PADS (Live: Loop Selector -> 16 Velocities ->
// 64 pads; EMBER16 has 16 tracks, so LANES = 4 tracks x 16 steps comes in before the 64-pad play layout).
//  LOOP: rows 0-3 = 32 steps of the selected track (bars p, p+1), bottom-left 4x4 = the 16 tracks in SP-16 order,
//        bottom-right 4x4 = bars 1-16.
//  16 VELOCITIES: bottom-right = 16 velocities (the entry velocity; a held step + a velocity pad = that step's VELOCITY).
//  LANES: rows 2r / 2r+1 = track lane0 + r, steps 1-8 / 9-16 of bar p; a lane's step pad selects that track (silent).
//  64 PADS: each track a 2x2 block (T1 bottom-left, as the 4x4), for finger drumming.
// Layout held (Live: momentary loop pads) / Shift + Layout (locked): the loop-length pads over 16 VELOCITIES (bottom-
// right) and LANES / 64 PADS (rows 1-2 = bars 1-16). Scene buttons = the Repeat rate (Live). [push2w2]
class DrumsMode : public Mode
{
public:
    DrumsMode (Host& h, const Config& c) : host (h), cfg (c) {}
    enum Lay { Loop, Velocities, Lanes, Pads64, kLays };
    int lay = Loop;
    int velPick = 15;                                          // the velocity pad chosen (0..15): 8 (j + 1) - 1
    int lane0 = 0;                                             // LANES: the first lane's track (0, 4, 8, 12)
    static int velOf (int j) { return 8 * ((j & 15) + 1) - 1; }
    bool velocities() const { return lay == Velocities; }
    bool canLayout() const override { return true; }
    void toggleLayout() override { allOff(); clearHeld(); lay = (lay + 1) % kLays; if (lay == Lanes) { p = std::min (p, std::max (0, host.patternLength() / 16 - 1)); lane0 = host.selectedTrack() / 4 * 4; } }
    const char* layoutName() const override { static const char* n[kLays] = { "LOOP SELECTOR", "16 VELOCITIES", "LANES", "64 PADS" }; return n[lay]; }
    bool hasLoopOverlay() const override { return lay != Loop; }
    // the Repeat hooks (defined after Repeat, PushEdit.h)
    std::function<bool (int, int)> repeatDown;                 // t, velocity -> true = the press is held back
    std::function<bool (int)> repeatUp;                        // false = no release to send (a press that never sounded)
    std::function<int()> repeatRate;                           // scene index of the rate, -1 = no Repeat here
    std::function<void (int)> setRepeatRate;
    // [push2dec] footswitch 1 HOLD (PushEdit.h PadHold): track, down -> true = the release is held back (the pedal)
    std::function<bool (int, bool)> holdPad;
    const char* name() const override { return "DRUMS"; }
    Page page() const override { return Page::SeqFull; }
    int p = 0;                                                 // first bar shown in the step area (LANES: the bar)
    // [push2lanes] Live: the step view follows the playhead; a tap on a loop pad (or Page < >) locks it there; holding
    // Page < or > (0.5 s) follows again
    bool follow = true;
    bool pageDown = false; double pageAt = -1.0;
    void followPlayhead (double now)
    {
        if (pageDown) { if (pageAt < 0) pageAt = now; else if (now - pageAt >= 0.5 && ! follow) { follow = true; act ("steps follow the playhead"); } }
        const int ps = host.playing() ? host.playStep (lay == Lanes ? lane0 : host.selectedTrack()) : -1;
        if (! follow || ps < 0 || lay == Pads64 || anyHeld()) return;   // a held step: the grid stays put
        const int b = ps / 16;
        p = lay == Lanes ? b : std::min (14, b - b % 2);
    }

    static int stepOf (int note, int bar0) { const int row = padRow (note); return 16 * (bar0 + row / 2) + (row % 2) * 8 + padCol (note); }
    static int trackOf (int note) { return 4 * (7 - padRow (note)) + padCol (note); }     // T1 bottom-left (2.2)
    static int barOf (int note) { return 4 * (padRow (note) - 4) + padCol (note) - 4; }   // bars 1-16 reading order
    // what a pad is in the layout shown now
    enum Area { None, Step, TrackPad, Bar, Vel };
    Area areaOf (int note, int& idx, int& trk) const
    {
        idx = -1; trk = host.selectedTrack();
        if (! isPad (note)) return None;
        const int row = padRow (note), cl = padCol (note);
        if (lay == Lanes || lay == Pads64)
        {
            if (loopOverlay && row < 2) { idx = 8 * row + cl; return Bar; }
            if (lay == Pads64) { trk = 4 * (3 - row / 2) + cl / 2; idx = trk; return TrackPad; }
            trk = (lane0 + row / 2) & 15; idx = 16 * p + (row % 2) * 8 + cl; return Step;
        }
        if (row < 4) { idx = stepOf (note, p); return Step; }
        if (cl < 4) { trk = trackOf (note); idx = trk; return TrackPad; }
        idx = barOf (note);
        return lay == Velocities && ! loopOverlay ? Vel : Bar;
    }
    static bool isStepPad (int note) { return isPad (note) && padRow (note) < 4; }   // LOOP / 16 VELOCITIES
    static bool isTrackPad (int note) { return isPad (note) && padRow (note) >= 4 && padCol (note) < 4; }
    static bool isBarPad (int note) { return isPad (note) && padRow (note) >= 4 && padCol (note) >= 4; }
    // Scene button i (0 top) -> kRates index; -1 = no such rate (1/32t, 1/4t: dark, C2)
    static int rateOfScene (int i) { static const int r[8] = { -1, 0, 1, 2, 3, 4, -1, 5 }; return r[i & 7]; }
    int padTrack (int note) const override { int i, k; return areaOf (note, i, k) == TrackPad ? k : -1; }
    // STEP DETAIL (3.7): the step held longest, once held past stepHoldSec; a STEP DETAIL edit marks it used (the
    // release then keeps the step as it is, the SP-16 keepOn rule)
    int heldStep (double now) const override
    {
        int best = -1; double at = 1e300;
        for (int i = 0; i < 64; ++i) if (held[i] >= 0 && heldAt[i] < at) { at = heldAt[i]; best = held[i]; }
        return best >= 0 && (now - at >= cfg.stepHoldSec || anyUsed()) ? best : -1;
    }
    void markHeldUsed() override { for (int i = 0; i < 64; ++i) if (held[i] >= 0) heldUsed[i] = true; }
    bool anyUsed() const { for (int i = 0; i < 64; ++i) if (held[i] >= 0 && heldUsed[i]) return true; return false; }
    bool anyHeld() const { for (int i = 0; i < 64; ++i) if (held[i] >= 0) return true; return false; }
    void clearHeld() { for (int i = 0; i < 64; ++i) { held[i] = -1; heldUsed[i] = false; } }
    void stepFrame (int& from, int& to) const override { from = 16 * p; to = 16 * p + (lay == Lanes ? 15 : 31); }

    bool pad (int note, bool down, int vel, const Mods& m, double now) override
    {
        int idx, k;
        const Area a = areaOf (note, idx, k);
        if (a == None && (down || ! isPad (note) || sounding[note - note::PadFirst] == 0)) return false;
        const int t = host.selectedTrack(), i = note - note::PadFirst;
        if (! down && sounding[i] != 0) { endPad (i); return true; }   // [pushhang] what this pad's press started, whatever is held or shown now
        if (! down && held[i] >= 0 && a != Step) { held[i] = -1; heldUsed[i] = false; }   // the layout / loop pads changed under a held step
        if (a == Step)
        {
            const int s = idx;
            if (down)
            {
                if (k != t && ! m.del && ! m.shift && ! m.duplicate) { host.selectTrack (k); act ("lane: track %d", k + 1); }   // [push2lanes] the step keys act on the selected track
                if (m.del) { host.clearStep (k, s); act ("clear step %d (undo: Undo)", s + 1); return true; }   // [push2w2] the step itself
                if (m.shift || m.duplicate) { host.copyPasteStep (k, s); act ("%s + step %d (copy / paste)", m.duplicate ? "Duplicate" : "SP-16 SHIFT", s + 1); return true; }   // [push2nav] [push2w2]
                if (m.select) return true;                          // select + step: not built
                held[i] = s; heldTrk[i] = k; heldAt[i] = now; heldUsed[i] = false;
                return true;
            }
            if (held[i] == s && ! heldUsed[i] && now != kCancel && now - heldAt[i] < cfg.stepHoldSec && s < host.patternLength())
            {
                const int kk = heldTrk[i];
                const bool wasOn = host.stepIsOn (kk, s);
                host.toggleStep (kk, s);
                if (lay == Velocities && ! wasOn && host.stepIsOn (kk, s)) host.setStepVelocity (kk, s, m.accent ? 127 : velOf (velPick));   // [push2w2] 16 VELOCITIES
                else if (m.accent && ! wasOn && host.stepIsOn (kk, s)) host.setStepVelocity (kk, s, 127);   // [push2r4] Accent: new steps 127 (Live)
            }
            held[i] = -1; heldUsed[i] = false;
            return true;
        }
        if (a == TrackPad) return trackPad (i, k, down, vel, m, now);
        if (a == Vel)
        {   // [push2w2] 16 VELOCITIES: pick the velocity new steps get; the pad plays the selected track at it.
            // [push2lanes] With steps held: those steps' VELOCITY (one undo point), no sound.
            const int j = idx;
            if (anyHeld())
            {
                if (! down) return true;
                host.stepUndoPoint();
                for (int h = 0; h < 64; ++h) if (held[h] >= 0) host.setStepVelocity (heldTrk[h], held[h], velOf (j));
                markHeldUsed();
                act ("held step velocity %d", velOf (j));
                return true;
            }
            if (! down) return true;                                     // [pushhang] its release: endPad
            velPick = j; act ("velocity %d", velOf (j));
            if (holdPad) holdPad (t, true);                              // [push2dec]
            sounding[i] = (int8_t) (t + 1); soundVel[i] = true;
            host.trackPad (t, true, velOf (j));
            return true;
        }
        const int b = loop.press (host, t, idx, down, m, now);           // a bar pad
        if (b >= 0)
        {
            p = lay == Lanes ? b : std::min (b, 14);
            const int ps = host.playing() ? host.playStep (t) : -1;
            follow = ps >= 0 && ps / 16 == b;                            // [push2lanes] Live: a tap locks the view; the playing bar = follow again
            if (lay == Lanes) act ("bar %d", p + 1); else act ("bars %d-%d", p + 1, p + 2);
        }
        return true;
    }
    // a track pad (LOOP / 16 VELOCITIES: the 4x4; 64 PADS: a 2x2 block)
    bool trackPad (int i, int k, bool down, int vel, const Mods& m, double now)
    {
        if (! down) return true;                                   // [pushhang] a press that sounded nothing
        if (down && m.select) { host.selectTrack (k); return true; }
        if (down && m.mute) { host.setTrackMuted (k, ! host.trackMuted (k)); act ("mute track %d", k + 1); return true; }
        if (down && m.solo) { host.toggleSolo (k); act ("solo track %d", k + 1); return true; }
        if (down && m.stopClip) { act (host.launchTrack (k, Host::kStopClip) ? "stop track %d" : "not available (stop track %d)", k + 1); return true; }   // [push2w2]
        if (down && m.del)
        {   // [push2w2] Delete + pad = that track's steps in this pattern (undo)
            if (host.trackHasSteps (host.currentPattern(), k)) { host.clearTrackSteps (host.currentPattern(), k); act ("clear track %d in pattern %d (undo: Undo)", k + 1, host.currentPattern() + 1); }
            else act ("track %d has no steps here", k + 1);
            return true;
        }
        if (down && m.duplicate)
        {   // [push2w2] Duplicate + pad A, pad B = A's steps onto B (this pattern, undo)
            if (dupPad < 0) { dupPad = k; act ("duplicate: track %d chosen (press the target pad)", k + 1); }
            else if (dupPad != k) act (host.copyClip (host.currentPattern(), dupPad, host.currentPattern(), k) ? "copy track %d steps -> track %d" : "not available (track %d -> %d)", dupPad + 1, k + 1);
            return true;
        }
        if (down && m.quantize) { quantizeClip (host, cfg, host.currentPattern(), k); return true; }   // [push2dec]
        if (down && m.shift) { host.stopSound (k); act ("SP-16 SHIFT + pad %d (stop sound)", k + 1); return true; }   // [push2nav]
        flashUntil[k] = now + 0.045;                      // hit flash (3.3: white 45 ms)
        const int v = m.accent ? 127 : vel;
        sounding[i] = (int8_t) (k + 1); soundVel[i] = false;
        if (repeatDown && repeatDown (k, v)) return true;           // [push2w2] Repeat playing: the first hit is the next grid point
        if (holdPad) holdPad (k, true);
        host.trackPad (k, true, v);
        return true;
    }
    // [pushhang] each pad remembers the track its press played: the release ends that one, also with a modifier held, another
    // track selected or another layout / mode shown by then. Two pads on one track (64 PADS): the last one up ends it.
    int8_t sounding[64] {};                                    // track + 1, 0 = none
    bool soundVel[64] {};                                      // a 16 VELOCITIES pad (no Repeat)
    void endPad (int i)
    {
        const int k = sounding[i] - 1; const bool v = soundVel[i];
        sounding[i] = 0;
        for (int j = 0; j < 64; ++j) if (sounding[j] == k + 1) return;
        if (! v && repeatUp && ! repeatUp (k)) return;
        if (holdPad && holdPad (k, false)) return;                   // [push2dec] the pedal holds it
        host.trackPad (k, false, 0);
    }
    void allOff() { for (int i = 0; i < 64; ++i) if (sounding[i] != 0) endPad (i); }
    int dupPad = -1;                                           // [push2w2] Duplicate's first pick (Core resets on release)
    LoopPads loop;
    bool button (int c, bool down, const Mods& m) override
    {
        const int t = host.selectedTrack();
        if (isScene (c))
        {   // [push2w2] the Repeat rate (Live's Scene/Grid buttons in Note mode)
            if (down && setRepeatRate) { setRepeatRate (sceneIndex (c)); }
            else if (down) act ("not used");
            return true;
        }
        if (c >= cc::LowerFirst && c <= cc::LowerLast)
        {
            const int k = (t / 8) * 8 + c - cc::LowerFirst;
            if (! down) return true;
            if (m.mute) { host.setTrackMuted (k, ! host.trackMuted (k)); act ("mute track %d", k + 1); }          // [push2w2]
            else if (m.solo) { host.toggleSolo (k); act ("solo track %d", k + 1); }
            else if (m.stopClip) act (host.launchTrack (k, Host::kStopClip) ? "stop track %d" : "not available (stop track %d)", k + 1);
            else if (k != t) { host.selectTrack (k); act ("select track %d", k + 1); }
            else act ("track %d already selected", k + 1);
            return true;
        }
        if (c >= cc::UpperFirst && c <= cc::UpperLast) { if (down) act ("not used"); return true; }   // dark in Drums for now
        const int bars = std::max (1, host.patternLength() / 16);
        switch (c)
        {
            case cc::PageLeft:
                pageDown = down; pageAt = -1.0; if (down) follow = false;  // [push2lanes] hold = follow again (paint)
                if (down) { if (lay == Lanes) { p = std::max (0, p - 1); act ("bar %d", p + 1); } else { p = std::max (0, p - 2); act ("bars %d-%d", p + 1, p + 2); } }
                return true;
            case cc::PageRight:
                pageDown = down; pageAt = -1.0; if (down) follow = false;
                if (down) { if (lay == Lanes) { p = std::min (std::min (15, bars - 1), p + 1); act ("bar %d", p + 1); } else { p = std::min (14, p + 2); act ("bars %d-%d", p + 1, p + 2); } }
                return true;
            case cc::Left: if (down && t > 0) { host.selectTrack (t - 1); act ("select track %d", t); } return true;
            case cc::Right: if (down && t < 15) { host.selectTrack (t + 1); act ("select track %d", t + 2); } return true;
            case cc::Up: if (down) { { const int k = std::max (0, host.currentPattern() - 1); host.selectPattern (k); act ("pattern %d", k + 1); } } return true;
            case cc::Down: if (down) { { const int k = std::min (63, host.currentPattern() + 1); host.selectPattern (k); act ("pattern %d", k + 1); } } return true;
            case cc::OctaveUp: case cc::OctaveDown:
                if (! down) return true;
                if (lay != Lanes) { act ("not used"); return true; }   // dark (C12): 16 tracks fit
                lane0 = c == cc::OctaveUp ? std::min (12, lane0 + 4) : std::max (0, lane0 - 4);   // [push2lanes] Live: Octave = the next 16 pads
                act ("lanes tracks %d-%d", lane0 + 1, lane0 + 4);
                return true;
            case cc::Layout: return false;                                                     // [push2w2] Core: tap / hold
            default: return false;
        }
    }
    bool heldAt_ (int k, int s) const { for (int i = 0; i < 64; ++i) if (held[i] == s && heldTrk[i] == k) return true; return false; }
    void paint (Surface& sf, double now) override
    {
        followPlayhead (now);
        const int t = host.selectedTrack(), c = host.trackColour (t);
        for (int row = 0; row < 8; ++row)
            for (int cl = 0; cl < 8; ++cl)
            {
                const int n = padNote (row, cl);
                int idx, k, v = col::Off;
                switch (areaOf (n, idx, k))
                {
                    case Step: v = stepPadColour (host, k, idx, host.trackColour (k), heldAt_ (k, idx)); break;
                    case TrackPad:
                        if (host.trackSounding (k)) soundUntil[k] = now + kSoundHold;   // [push2r4] green while it sounds (Live)
                        v = now < flashUntil[k] ? col::White
                          : now < soundUntil[k] ? col::Play
                          : host.trackSoloed (k) ? col::Solo                                  // [push2r4] soloed (PUSH2_UX 3.1)
                          : host.trackMuted (k) ? col::Muted
                          : k == t ? col::track (host.trackColour (k)) : col::trackDim (host.trackColour (k));
                        break;
                    case Vel: v = idx == velPick ? col::White : idx >= 8 ? col::track (c) : col::trackDim (c); break;   // [push2w2] brighter = louder
                    case Bar: v = LoopPads::colour (host, t, idx, p, lay == Lanes ? p : p + 1); break;
                    default: break;
                }
                sf.setNote (n, v);
            }
        const int rr = repeatRate ? repeatRate() : -1;
        for (int i = 0; i < 8; ++i)
        {
            sf.setCc (sceneCc (i), rr < 0 ? col::Off : i == rr ? col::White : col::WhiteDim);   // [push2w2] the Repeat rate
            sf.setCc (cc::UpperFirst + i, col::Off);
            const int lt = (t / 8) * 8 + i, lc = host.trackColour (lt);
            sf.setCc (cc::LowerFirst + i, lt == t ? col::track (lc) : col::trackDim (lc));
        }
        const int len = host.patternLength();
        sf.setCc (cc::PageLeft, p > 0 && lay != Pads64 ? col::WDark : col::WOff);
        sf.setCc (cc::PageRight, lay == Pads64 ? col::WOff : lay == Lanes ? ((p + 1) * 16 < len ? col::WDark : col::WOff) : (p < 14 && (p + 2) * 16 < len ? col::WDark : col::WOff));
        sf.setCc (cc::Left, t > 0 ? col::WDark : col::WOff);
        sf.setCc (cc::Right, t < 15 ? col::WDark : col::WOff);
        sf.setCc (cc::Up, host.currentPattern() > 0 ? col::WDark : col::WOff);
        sf.setCc (cc::Down, host.currentPattern() < 63 ? col::WDark : col::WOff);
        sf.setCc (cc::OctaveUp, lay == Lanes && lane0 < 12 ? col::WLight : col::WOff);
        sf.setCc (cc::OctaveDown, lay == Lanes && lane0 > 0 ? col::WLight : col::WOff);
        sf.setCc (cc::Layout, loopOverlay ? col::WFull : lay != Loop ? col::WLight : col::WDark);   // [push2lanes]
    }
private:
    Host& host;
    const Config& cfg;
    int held[64] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                     -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                     -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                     -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // per pad: the step it holds
    int heldTrk[64] {};                                        // [push2lanes] ... on that track (LANES)
    double heldAt[64] {};
    bool heldUsed[64] {};
    double flashUntil[16] {};
    double soundUntil[16] {};                               // [push2r4] lit green at least this long per hit (no flicker)
    static constexpr double kSoundHold = 0.08;
};
// ---- NOTES (3.4): the selected track played melodically, 64 pads ------------------------------------------------------
// [push2w2] [push2lanes] Layouts (Layout button, Live): PLAY (64 notes) -> MELODIC SEQUENCER (8 steps x 8 notes) ->
// MELODIC SEQ + 32 NOTES (top 4 rows = 32 steps, bottom 4 rows = 32 notes in key) -> PLAY, on MIDI / AS-1, PLUGIN (its
// note steps) and SAMPLE tracks (one pitch per step: the PITCH lock). Layout held / Shift + Layout = the loop-length pads
// (bars 1-8 from the shown one's group: the top row in MELODIC SEQUENCER, the fifth row in + 32 NOTES).
// IN KEY / CHROMATIC and FIXED / MOVING are in the Scale menu (Live): IN KEY = rows 3 scale degrees apart (Live's 4ths
// in key), CHROMATIC = rows +5 semitones, out-of-key pads dark; MOVING = the root at the bottom left, FIXED = C at the
// bottom left. Octave Up / Down = +-1 octave, Shift + Octave = +-1 scale degree. Pads go to Host::playNote with the note
// they started. Touch strip = pitch bend. Poly pressure = notePressure of that pad's note. Scene buttons: dark.
// Step pads toggle on release (the SP-16 step-key rule); held past stepHoldSec = STEP DETAIL (NOTE, VELOCITY, GATE).
class NotesMode : public Mode
{
public:
    NotesMode (Host& h, const Config& c) : host (h), cfg (c) {}
    enum Lay { Play, Seq, Seq32, kLays };
    const char* name() const override { return seqOn() ? (lay == Seq32 ? "NOTES SEQ + 32 NOTES" : "NOTES SEQUENCER") : inKey ? "NOTES IN KEY" : "NOTES CHROMATIC"; }
    Page page() const override { return Page::SeqFull; }
    bool inKey = true, fixed = false;                          // the Scale menu's (Push-only, never saved)
    int lay = Play;
    int octave = 3;                                            // the bottom-left pad's octave: root + 12 x (octave + 1)
    int degreeShift = 0;                                       // Shift + Octave
    int seqPage = 0;                                           // MELODIC SEQUENCER: steps 8 seqPage .. + 7
    int seqBar = 0;                                            // + 32 NOTES: bars seqBar, seqBar + 1
    bool follow = true;                                        // [push2lanes] as DRUMS: the pages follow the playhead
    bool pageDown = false; double pageAt = -1.0;
    void followPlayhead (double now)
    {
        if (pageDown) { if (pageAt < 0) pageAt = now; else if (now - pageAt >= 0.5 && ! follow) { follow = true; act ("steps follow the playhead"); } }
        const int ps = seqOn() && host.playing() ? host.playStep (host.selectedTrack()) : -1;
        if (! follow || ps < 0 || firstHeld() >= 0) return;          // a held step: the grid stays put
        if (lay == Seq) seqPage = ps / 8; else { const int b = ps / 16; seqBar = std::min (14, b - b % 2); }
    }
    bool canLayout() const override { return host.canStepNotes (host.selectedTrack()); }
    void toggleLayout() override { allOff(); clearHeld(); lay = (lay + 1) % kLays; }
    const char* layoutName() const override { static const char* n[kLays] = { "PLAY", "MELODIC SEQUENCER", "MELODIC SEQ + 32 NOTES" }; return n[lay]; }
    bool hasLoopOverlay() const override { return seqOn(); }
    bool seqOn() const { return lay != Play && host.canStepNotes (host.selectedTrack()); }
    std::function<bool (int, int, bool)> holdNote;             // [push2dec] footswitch 1 HOLD: track, note, down -> held back

    // scale degrees in semitones above the root (from the Host's mask), n of them
    int degrees (int* out) const
    {
        const int m = host.scaleMask() & 0xfff;
        int n = 0;
        for (int i = 0; i < 12; ++i) if (m >> i & 1) out[n++] = i;
        if (n == 0) { for (int i = 0; i < 12; ++i) out[i] = i; n = 12; }
        return n;
    }
    // the note of scale step d counted from the layout's base (IN KEY: degrees; CHROMATIC: semitones); -1 = none
    int noteOfIndex (int d) const
    {
        const int root = host.scaleRoot(), c0 = 12 * (octave + 1);
        if (! inKey || ! inKeyLayout()) { const int n = (fixed ? c0 : c0 + root) + d; return n >= 0 && n <= 127 ? n : -1; }
        int deg[12]; const int n = degrees (deg);
        auto at = [&] (int i) { int o = 0; while (i < 0) { i += n; --o; } return root + deg[i % n] + 12 * (o + i / n); };   // i 0 = the root
        int i0 = 0;
        if (fixed) { i0 = -n; while (at (i0) < 0) ++i0; }          // FIXED: the first scale note at or above C
        const int note = c0 + at (i0 + d);
        return note >= 0 && note <= 127 ? note : -1;
    }
    // the play layout's note at (row, col): rows 4ths in key / +5 chromatic
    int playNoteAt (int row, int col) const { return noteOfIndex (inKeyLayout() ? (7 - row) * 3 + col + degreeShift : (7 - row) * 5 + col + degreeShift); }
    // the MIDI note of pad (row, col); -1 = no note there (+ 32 NOTES: the bottom half; the top half is steps)
    int noteAt (int row, int col) const
    {
        if (seqOn() && lay == Seq) return noteOfIndex ((7 - row) + degreeShift);
        if (seqOn() && row < 4) return -1;
        return playNoteAt (row, col);
    }
    // [push2w2] a 12-note scale (stock's default Chromatic) laid out IN KEY would stack rows 3 semitones apart: it plays
    // as the CHROMATIC layout (rows +5), as Live does with no scale
    bool inKeyLayout() const { int deg[12]; return inKey && degrees (deg) < 12; }
    bool isInKey (int note) const { return host.scaleMask() >> ((note - host.scaleRoot() + 120) % 12) & 1; }
    bool isRoot (int note) const { return (note - host.scaleRoot() + 120) % 12 == 0; }

    // ---- [push2lanes] the sequencer areas
    bool barRow (int row) const { return loopOverlay && ((lay == Seq && row == 0) || (lay == Seq32 && row == 4)); }
    int barFirst() const { const int b = lay == Seq ? seqPage / 2 : seqBar; return b / 8 * 8; }   // the loop pads show bars barFirst .. + 7
    int stepAt (int row, int col) const
    {
        if (lay == Seq) return 8 * seqPage + col;
        return row < 4 ? 16 * (seqBar + row / 2) + (row % 2) * 8 + col : -1;
    }
    int heldStep (double now) const override
    {
        int best = -1; double at = 1e300;
        for (int i = 0; i < 64; ++i) if (held[i] >= 0 && heldAt[i] < at) { at = heldAt[i]; best = held[i]; }
        return best >= 0 && (now - at >= cfg.stepHoldSec || anyUsed()) ? best : -1;
    }
    void markHeldUsed() override { for (int i = 0; i < 64; ++i) if (held[i] >= 0) heldUsed[i] = true; }
    bool anyUsed() const { for (int i = 0; i < 64; ++i) if (held[i] >= 0 && heldUsed[i]) return true; return false; }
    int firstHeld() const { for (int i = 0; i < 64; ++i) if (held[i] >= 0) return held[i]; return -1; }
    void clearHeld() { for (int i = 0; i < 64; ++i) { held[i] = -1; heldUsed[i] = false; } }
    void stepFrame (int& from, int& to) const override
    {
        if (lay == Seq) { from = 8 * seqPage; to = from + 7; }
        else { from = 16 * seqBar; to = from + 31; }
    }
    // + 32 NOTES: the notes a step tap adds (Live: the selected notes; default the root of the shown octave)
    int selectedNotes (int* out) const
    {
        int n = 0;
        for (int i = 0; i < nSel && n < 4; ++i) if (host.noteInRange (host.selectedTrack(), sel[i])) out[n++] = sel[i];
        if (n == 0) { const int r = noteOfIndex (degreeShift); if (r >= 0) out[n++] = r; }
        if (host.stepNotesMono (host.selectedTrack()) && n > 1) n = 1;
        return n;
    }
    bool stepHas (int t, int s, int note) const { int ns[4]; const int k = host.stepNotes (t, s, ns, 4); for (int j = 0; j < k; ++j) if (ns[j] == note) return true; return false; }

    bool pad (int n, bool down, int vel, const Mods& m, double now) override
    {
        if (! isPad (n)) return false;
        const int i = n - note::PadFirst, t = host.selectedTrack(), row = padRow (n), cl = padCol (n);
        if (! down && held[i] >= 0 && ! (seqOn() && ! barRow (row) && stepAt (row, cl) == held[i])) { held[i] = -1; heldUsed[i] = false; }   // [push2lanes] the grid changed under it
        if (! down && playing[i] >= 0) { endNote (i); return true; }   // [pushhang] the note this pad started, whatever the pad is by now
        if (down && m.shift && ! (seqOn() && stepAt (row, cl) >= 0 && ! barRow (row))) { host.stopSound (t); act ("SP-16 SHIFT + pad (stop sound)"); return true; }   // [push2nav]
        if (seqOn() && barRow (row))
        {   // [push2lanes] the loop-length pads
            const int b = loop.press (host, t, barFirst() + cl, down, m, now);
            if (b >= 0)
            {
                const int ps = host.playing() ? host.playStep (t) : -1;
                follow = ps >= 0 && ps / 16 == b;                        // [push2lanes] the playing bar = follow again
                if (lay == Seq) { seqPage = 2 * b; act ("steps %d-%d", 16 * b + 1, 16 * b + 8); }
                else { seqBar = std::min (b, 14); act ("bars %d-%d", seqBar + 1, seqBar + 2); }
            }
            return true;
        }
        const int s = seqOn() ? stepAt (row, cl) : -1;
        if (s >= 0)
        {   // [push2w2] [push2lanes] a step pad: MELODIC SEQUENCER = (step, note); + 32 NOTES = the step (the selected notes)
            const int note = lay == Seq ? noteAt (row, cl) : -1;
            if (down)
            {
                if (lay == Seq && (note < 0 || ! host.noteInRange (t, note))) return true;   // dark and silent
                if (s >= host.patternLength()) { act ("step %d is past the pattern's length", s + 1); return true; }
                if (m.del)
                {
                    if (lay == Seq) { if (stepHas (t, s, note)) { host.toggleStepNote (t, s, note, 0); act ("step %d note %d off (undo: Undo)", s + 1, note); } }
                    else { host.clearStep (t, s); act ("clear step %d (undo: Undo)", s + 1); }
                    return true;
                }
                if (m.shift || m.duplicate) { host.copyPasteStep (t, s); act ("%s + step %d (copy / paste)", m.duplicate ? "Duplicate" : "SP-16 SHIFT", s + 1); return true; }
                held[i] = s; heldNote[i] = note; heldVel[i] = m.accent ? 127 : std::max (1, vel); heldAt[i] = now; heldUsed[i] = false;
                return true;
            }
            if (held[i] == s && ! heldUsed[i] && now != kCancel && now - heldAt[i] < cfg.stepHoldSec)
            {
                if (lay == Seq) { host.toggleStepNote (t, s, heldNote[i], heldVel[i]); act ("step %d note %d", s + 1, heldNote[i]); }
                else
                {   // Live: a tap adds the selected notes; all of them there already = they come off
                    int ns[4]; const int k = selectedNotes (ns);
                    bool all = k > 0;
                    for (int j = 0; j < k; ++j) all = all && stepHas (t, s, ns[j]);
                    host.editGroup (true);
                    for (int j = 0; j < k; ++j) if (all || ! stepHas (t, s, ns[j])) host.toggleStepNote (t, s, ns[j], heldVel[i]);
                    host.editGroup (false);
                    act ("step %d %s %d note%s", s + 1, all ? "off:" : "on:", k, k == 1 ? "" : "s");
                }
            }
            held[i] = -1; heldUsed[i] = false;
            return true;
        }
        if (down)
        {
            const int note = noteAt (row, cl);
            if (note < 0 || ! host.noteInRange (t, note)) return true;            // dark and silent
            if (lay == Seq32 && seqOn())
            {
                const int hs = firstHeld();
                if (hs >= 0)
                {   // [push2lanes] a held step + a note = that note on / off on every held step (one undo point), no sound
                    host.editGroup (true);
                    for (int h = 0; h < 64; ++h) if (held[h] >= 0) host.toggleStepNote (t, held[h], note, heldVel[h]);
                    host.editGroup (false);
                    markHeldUsed();
                    act ("held step %d note %d", hs + 1, note);
                    return true;
                }
                // the notes held together become the selection (Live: tap = play + select)
                bool other = false;
                for (int j = 0; j < 64; ++j) if (playing[j] >= 0 && j != i) other = true;
                if (! other) nSel = 0;
                if (nSel < 4) sel[nSel++] = note;
            }
            if (playing[i] >= 0) host.playNote (playTrack[i], playing[i], false, 0);
            playing[i] = note; playTrack[i] = t; press[i] = 0;
            if (holdNote) holdNote (t, note, true);
            host.playNote (t, note, true, m.accent ? 127 : vel);
            return true;
        }
        return true;
    }
    void endNote (int i)
    {
        if (press[i] > 0) sendPress (i, 0);                                                   // [pushat] the finger is off, whatever the pedal holds
        if (! (holdNote && holdNote (playTrack[i], playing[i], false))) host.playNote (playTrack[i], playing[i], false, 0);   // [push2dec] the pedal holds it
        playing[i] = -1;
    }
    bool pressure (int n, int v) override
    {
        if (! isPad (n)) return true;
        const int i = n - note::PadFirst;
        if (playing[i] >= 0) sendPress (i, v);
        return true;
    }
    int playingAt (int n) const { return isPad (n) ? playing[n - note::PadFirst] : -1; }   // the note pad n sounds, -1 none
    int press[64] {};                                          // [pushat] each pad's pressure; the same note on two pads: the stronger
    void sendPress (int i, int v)
    {
        press[i] = v;
        for (int j = 0; j < 64; ++j) if (j != i && playing[j] == playing[i] && playTrack[j] == playTrack[i]) v = std::max (v, press[j]);
        host.notePressure (playTrack[i], playing[i], v);
    }
    bool strip (int v) override { if (! host.canBend()) return false; host.pitchBend (host.selectedTrack(), (v - 64) * 128 + (v > 64 ? (v - 64) : 0)); return true; }
    bool stripRelease() override { if (! host.canBend()) return false; host.pitchBend (host.selectedTrack(), 0); return true; }
    int padTrack (int n) const override { return isPad (n) && playing[n - note::PadFirst] >= 0 ? playTrack[n - note::PadFirst] : -1; }
    LoopPads loop;
    bool button (int c, bool down, const Mods& m) override
    {
        const int t = host.selectedTrack();
        if (isScene (c)) { if (down) act ("not used"); return true; }       // [push2w2] dark (no track RATE here)
        if (c >= cc::LowerFirst && c <= cc::LowerLast)
        {
            const int k = (t / 8) * 8 + c - cc::LowerFirst;
            if (! down) return true;
            if (m.mute) { host.setTrackMuted (k, ! host.trackMuted (k)); act ("mute track %d", k + 1); }          // [push2w2]
            else if (m.solo) { host.toggleSolo (k); act ("solo track %d", k + 1); }
            else if (m.stopClip) act (host.launchTrack (k, Host::kStopClip) ? "stop track %d" : "not available (stop track %d)", k + 1);
            else if (k != t) { allOff(); clearHeld(); host.selectTrack (k); act ("select track %d", k + 1); }
            else act ("track %d already selected", k + 1);
            return true;
        }
        if (c >= cc::UpperFirst && c <= cc::UpperLast) { if (down) act ("not used"); return true; }
        if (c == cc::Layout) return false;                                    // [push2w2] Core: tap / hold
        if (! down && (c == cc::PageLeft || c == cc::PageRight)) pageDown = false;
        if (! down) return c == cc::OctaveUp || c == cc::OctaveDown || c == cc::Left || c == cc::Right
                         || c == cc::Up || c == cc::Down || c == cc::PageLeft || c == cc::PageRight;
        switch (c)
        {
            case cc::OctaveUp: if (m.shift) ++degreeShift; else if (octave < 8) ++octave; act ("octave %d shift %d", octave, degreeShift); return true;
            case cc::OctaveDown: if (m.shift) --degreeShift; else if (octave > -1) --octave; act ("octave %d shift %d", octave, degreeShift); return true;
            case cc::Left: if (t > 0) { allOff(); clearHeld(); host.selectTrack (t - 1); act ("select track %d", t); } return true;
            case cc::Right: if (t < 15) { allOff(); clearHeld(); host.selectTrack (t + 1); act ("select track %d", t + 2); } return true;
            case cc::Up: { const int k = std::max (0, host.currentPattern() - 1); host.selectPattern (k); act ("pattern %d", k + 1); } return true;
            case cc::Down: { const int k = std::min (63, host.currentPattern() + 1); host.selectPattern (k); act ("pattern %d", k + 1); } return true;
            case cc::PageLeft: case cc::PageRight:                        // [push2w2] MELODIC SEQUENCER: 8-step pages; + 32 NOTES: 2 bars
            {
                if (! seqOn()) { act ("not used"); return true; }
                pageDown = true; pageAt = -1.0; follow = false;        // [push2lanes] hold = follow again
                const int len = host.patternLength();
                if (lay == Seq)
                {
                    seqPage = c == cc::PageLeft ? std::max (0, seqPage - 1) : std::min (std::max (0, (len - 1) / 8), seqPage + 1);
                    act ("steps %d-%d", 8 * seqPage + 1, 8 * seqPage + 8);
                }
                else
                {
                    seqBar = c == cc::PageLeft ? std::max (0, seqBar - 2) : std::min (std::max (0, std::min (14, (len - 1) / 16 - 1)), seqBar + 2);
                    act ("bars %d-%d", seqBar + 1, seqBar + 2);
                }
                return true;
            }
            default: return false;
        }
    }
    bool heldAtStep (int s) const { for (int i = 0; i < 64; ++i) if (held[i] == s) return true; return false; }
    int padColour (int row, int col) const
    {
        const int t = host.selectedTrack(), tc = host.trackColour (t);
        if (seqOn())
        {
            if (barRow (row)) return LoopPads::colour (host, t, barFirst() + col, lay == Seq ? seqPage / 2 : seqBar, lay == Seq ? seqPage / 2 : seqBar + 1);
            const int s = stepAt (row, col);
            if (s >= 0 && lay == Seq)
            {   // [push2w2] note on the step: the track colour (green under the playhead); the playhead's column dim white;
                // root rows dim track colour; held = white
                const int note = noteAt (row, col);
                if (note < 0 || s >= host.patternLength() || ! host.noteInRange (t, note)) return col::Off;
                const bool play = host.playing() && host.playStep (t) == s;
                if (stepHas (t, s, note))
                {
                    if (heldAtStep (s)) return col::White;
                    if (play) return host.recording() ? col::Rec : col::Play;
                    return host.stepVelocity (t, s) < 64 ? col::trackDim (tc) : col::track (tc);
                }
                if (play) return col::WhiteDim;
                return isRoot (note) ? col::trackDim (tc) : col::Off;
            }
            if (s >= 0)
            {   // + 32 NOTES: a step with the selected notes = the track colour, with other notes = dim
                if (s >= host.patternLength()) return col::Off;
                if (heldAtStep (s)) return col::White;
                if (host.playing() && host.playStep (t) == s) return host.recording() ? col::Rec : col::Play;
                if (! host.stepIsOn (t, s)) return s % 4 == 0 ? col::WhiteDim : col::Off;
                int ns[4]; const int k = selectedNotes (ns);
                bool any = false; for (int j = 0; j < k; ++j) any = any || stepHas (t, s, ns[j]);
                return any ? col::track (tc) : col::trackDim (tc);
            }
            // + 32 NOTES keys: the held step's notes in the track colour, sounding green, selected white
            const int note = noteAt (row, col);
            if (note < 0 || ! host.noteInRange (t, note)) return col::Off;
            for (int i = 0; i < 64; ++i) if (playing[i] == note) return col::Play;
            const int hs = firstHeld();
            if (hs >= 0) return stepHas (t, hs, note) ? col::track (tc) : isInKey (note) ? col::WhiteDim : col::Off;
            for (int j = 0; j < nSel; ++j) if (sel[j] == note) return col::White;
            if (isRoot (note)) return col::track (tc);
            return isInKey (note) ? col::InKey : col::Off;
        }
        const int note = noteAt (row, col);
        if (note < 0 || ! host.noteInRange (t, note)) return col::Off;
        for (int i = 0; i < 64; ++i) if (playing[i] == note) return col::Play;
        if (isRoot (note)) return col::track (tc);
        if (isInKey (note)) return col::InKey;
        return col::Off;                                                    // CHROMATIC: out of key
    }
    void paint (Surface& sf, double now) override
    {
        followPlayhead (now);
        for (int row = 0; row < 8; ++row) for (int cl = 0; cl < 8; ++cl) sf.setNote (padNote (row, cl), padColour (row, cl));
        const int t = host.selectedTrack();
        for (int i = 0; i < 8; ++i)
        {
            sf.setCc (sceneCc (i), col::Off);
            sf.setCc (cc::UpperFirst + i, col::Off);
            const int lt = (t / 8) * 8 + i, lc = host.trackColour (lt);
            sf.setCc (cc::LowerFirst + i, lt == t ? col::track (lc) : col::trackDim (lc));
        }
        sf.setCc (cc::OctaveUp, octave < 8 ? col::WLight : col::WOff);
        sf.setCc (cc::OctaveDown, octave > -1 ? col::WLight : col::WOff);
        sf.setCc (cc::Layout, ! canLayout() ? col::WOff : loopOverlay ? col::WFull : lay != Play ? col::WLight : col::WDark);
        sf.setCc (cc::Left, t > 0 ? col::WDark : col::WOff);
        sf.setCc (cc::Right, t < 15 ? col::WDark : col::WOff);
        sf.setCc (cc::Up, host.currentPattern() > 0 ? col::WDark : col::WOff);
        sf.setCc (cc::Down, host.currentPattern() < 63 ? col::WDark : col::WOff);
        const bool sq = seqOn();
        const int len = host.patternLength();
        const bool more = lay == Seq ? 8 * (seqPage + 1) < len : 16 * (seqBar + 2) < len;
        sf.setCc (cc::PageLeft, sq && (lay == Seq ? seqPage > 0 : seqBar > 0) ? col::WDark : col::WOff);
        sf.setCc (cc::PageRight, sq && more ? col::WDark : col::WOff);
    }
    void allOff() { for (int i = 0; i < 64; ++i) if (playing[i] >= 0) { if (press[i] > 0) host.notePressure (playTrack[i], playing[i], 0); host.playNote (playTrack[i], playing[i], false, 0); playing[i] = -1; press[i] = 0; } }
    // the note names held now, for the display ("C3 Eb3 G3")
    int heldNotes (int* out, int max) const { int n = 0; for (int i = 0; i < 64 && n < max; ++i) if (playing[i] >= 0) out[n++] = playing[i]; return n; }
    int sel[4] {}; int nSel = 0;                               // + 32 NOTES: the selected notes
private:
    Host& host;
    const Config& cfg;
    int playing[64] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    int playTrack[64] {};
    int held[64] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                     -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                     -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // [push2lanes] per pad: the step it holds
    int heldNote[64] {}, heldVel[64] {};
    double heldAt[64] {};
    bool heldUsed[64] {};
};

// ---- [push2nav] SCENE OVERVIEW (Shift + Session): the 16 scenes of a bank on the top two rows ----------------------
// Pad = go to that scene (as the SP-16 SCENE key: queued while playing). Octave Up / Down = scene bank A-D (the SP-16
// SHIFT + SCENE). Lit: the current scene green (pulsing while playing) / white, a queued one blinks, used scenes dim
// white, existing empty ones grey. The SP-16 shows SCENE MANAGER. Session (no Shift) goes back to the clip grid.
class OverviewMode : public Mode
{
public:
    OverviewMode (Host& h) : host (h) {}
    const char* name() const override { return "SCENE OVERVIEW"; }
    Page page() const override { return Page::SceneManager; }
    int bank = 0;                                              // 0..3 = A..D
    void follow() { bank = host.currentScene() / 16; }
    // [scenekeys] while a scene is chosen (SCENE KEYS = PICK PATTERN): the lower four rows = its patterns 1-32, Down
    // = 33-64, Up = back (as Session)
    int patHalf = 0;
    int patternOf (int note) const { return padRow (note) >= 4 ? patHalf * 32 + (padRow (note) - 4) * 8 + padCol (note) : -1; }
    static int sceneOf (int note, int bank) { return padRow (note) < 2 ? bank * 16 + padRow (note) * 8 + padCol (note) : -1; }
    bool pad (int note, bool down, int, const Mods&, double) override
    {
        if (! isPad (note)) return false;
        if (! down) return true;
        const int sc = sceneOf (note, bank);
        if (const int k = patternOf (note); k >= 0 && host.waitingScene() >= 0) { scenePick (host, k); return true; }   // [scenekeys]
        if (sc < 0) { act ("not used"); return true; }
        sceneGo (host, sc);                                        // [push2flow]
        patHalf = 0;
        return true;
    }
    bool button (int c, bool down, const Mods&) override
    {
        if (isScene (c)) { if (down) act ("not used"); return true; }
        switch (c)
        {
            case cc::OctaveUp: if (down) { bank = std::max (0, bank - 1); act ("scene bank %c", 'A' + bank); } return true;
            case cc::OctaveDown: if (down) { bank = std::min (3, bank + 1); act ("scene bank %c", 'A' + bank); } return true;
            case cc::Up: case cc::Down:                            // [scenekeys]
                if (down) { if (host.waitingScene() >= 0) { patHalf = c == cc::Down; act ("patterns %d-%d", patHalf * 32 + 1, patHalf * 32 + 32); } else act ("not used"); }
                return true;
            case cc::Left: case cc::Right: case cc::PageLeft: case cc::PageRight: case cc::Layout:
                if (down) act ("not used"); return true;
            default: return false;
        }
    }
    void paint (Surface& s, double now) override
    {
        for (int row = 0; row < 8; ++row)
            for (int cl = 0; cl < 8; ++cl)
            {
                const int n = padNote (row, cl), sc = sceneOf (n, bank);
                int v = col::Off;
                if (sc >= 0)
                {
                    v = host.sceneUsed (sc) ? col::WhiteDim : sc < host.sceneCount() ? col::PushDarkGrey : col::Off;
                    if (sc == host.queuedScene()) v = blinkOn (host, now) ? col::Play : col::Off;
                    else if (sc == host.waitingScene()) v = blinkOn (host, now) ? col::White : col::Off;   // [scenekeys] chosen
                    else if (sc == host.currentScene()) v = host.playing() ? (pulseOn (host, now) ? col::Play : col::PlayDim) : col::White;
                }
                if (const int k = patternOf (n), ws = host.waitingScene(); k >= 0 && ws >= 0)       // [scenekeys]
                    v = scenePickColour (host, k, sceneHasSteps (host, ws, k), col::WhiteDim, now);
                s.setNote (n, v);
            }
        for (int i = 0; i < 8; ++i) s.setCc (sceneCc (i), col::Off);
        const bool picking = host.waitingScene() >= 0;
        s.setCc (cc::Up, picking && patHalf > 0 ? col::WLight : col::WOff);
        s.setCc (cc::Down, picking && patHalf == 0 ? col::WLight : col::WOff);
        s.setCc (cc::OctaveUp, bank > 0 ? col::WLight : col::WOff);
        s.setCc (cc::OctaveDown, bank < 3 ? col::WLight : col::WOff);
        for (int c : { cc::Left, cc::Right, cc::Layout }) s.setCc (c, col::WOff);
    }
private:
    Host& host;
};

// ---- [push2nav] SONG (Shift + Note): the ARRANGER as a timeline on the pads ------------------------------------------
// Column = a section of the arrangement (sections c0..c0+7, Left / Right; Shift = by 8), row = a track (1-8 / 9-16 with
// Up / Down): lit in the track colour where that section's pattern has steps on that track; the section playing is
// green (pulsing), the queued jump blinks, the cursor column white where empty. Pad = jump there (Host::songJump: the
// cursor; while the arrangement plays, that section from the end of the pass).
class SongMode : public Mode
{
public:
    SongMode (Host& h) : host (h) {}
    const char* name() const override { return "SONG"; }
    Page page() const override { return Page::Arranger; }
    int c0 = 0, t0 = 0;
    void follow() { const int c = host.songCursor(); if (c < c0) c0 = c; if (c >= c0 + 8) c0 = c - 7; c0 = std::max (0, c0); }
    bool pad (int note, bool down, int, const Mods&, double) override
    {
        if (! isPad (note)) return false;
        if (! down) return true;
        const int i = c0 + padCol (note);
        if (i >= host.songSize()) { act ("no section %d", i + 1); return true; }
        host.songJump (i);
        act (host.songOn() && host.songPlaying() >= 0 ? "jump to section %d (at the end of this pass)" : "section %d", i + 1);
        return true;
    }
    bool button (int c, bool down, const Mods& m) override
    {
        if (isScene (c)) { if (down) act ("not used"); return true; }
        const int step = m.shift ? 8 : 1;
        switch (c)
        {
            case cc::Left: if (down) { c0 = std::max (0, c0 - step); act ("sections %d-%d", c0 + 1, c0 + 8); } return true;
            case cc::Right: if (down) { c0 = std::max (0, std::min (std::max (0, host.songSize() - 1), c0 + step)); act ("sections %d-%d", c0 + 1, c0 + 8); } return true;
            case cc::Up: if (down) { t0 = 0; act ("tracks 1-8"); } return true;
            case cc::Down: if (down) { t0 = 8; act ("tracks 9-16"); } return true;
            case cc::OctaveUp: case cc::OctaveDown: case cc::Layout: if (down) act ("not used"); return true;
            default: return false;
        }
    }
    int slotColour (int i, int t, double now) const
    {
        if (i >= host.songSize()) return col::Off;
        const SongEntry e = host.songEntry (i);
        const bool steps = host.patternTrackSteps (e.scene, e.pattern, t);
        if (i == host.songJumpQueued()) return blinkOn (host, now) ? col::Play : col::Off;
        if (i == host.songPlaying()) return steps ? (pulseOn (host, now) ? col::Play : col::PlayDim) : col::PlayDim;
        if (steps) return col::track (host.trackColour (t));
        return i == host.songCursor() ? col::WhiteDim : col::Off;
    }
    void paint (Surface& s, double now) override
    {
        for (int row = 0; row < 8; ++row)
            for (int cl = 0; cl < 8; ++cl) s.setNote (padNote (row, cl), slotColour (c0 + cl, t0 + row, now));
        for (int i = 0; i < 8; ++i) s.setCc (sceneCc (i), col::Off);
        s.setCc (cc::Left, c0 > 0 ? col::WDark : col::WOff);
        s.setCc (cc::Right, c0 + 8 < host.songSize() ? col::WDark : col::WOff);
        s.setCc (cc::Up, t0 > 0 ? col::WDark : col::WOff);
        s.setCc (cc::Down, t0 == 0 ? col::WDark : col::WOff);
        for (int c : { cc::OctaveUp, cc::OctaveDown, cc::Layout }) s.setCc (c, col::WOff);
    }
private:
    Host& host;
};

inline const char* noteName (int n, char* buf, int len)
{
    static const char* k[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    std::snprintf (buf, (size_t) len, "%s%d", k[n % 12], n / 12 - 1);
    return buf;
}
} // namespace push
