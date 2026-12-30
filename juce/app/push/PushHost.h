// [push2] What the Push modes need from EMBER16, as one small interface (UI thread only). The real one wraps Sequencer /
// AppContext / PadModes (Shell side, next step); tools/push_test.cpp has a stub. Keeping the modes behind it keeps them
// plain C++ and testable on the Mac, and keeps every EMBER16 state change on the paths the panel already uses.
// Ids: tracks 0..15, patterns 0..63 of the current scene, steps absolute 0..255 (16 x bar + i), rates = SeqCore.h kRates
// index (0 1/32, 1 1/16T, 2 1/16, 3 1/8T, 4 1/8, 5 1/4).
#pragma once
#include "PushPicData.h"                 // [pushlook2] FxPic
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <string>
#include <vector>

namespace push
{
// [push2map] what the last button / encoder did, for the "push2: button X -> <action>" log line (UI thread only)
inline char* actBuf() { static char b[96]; return b; }
inline void act (const char* fmt, ...)
{
    va_list a; va_start (a, fmt);
    std::vsnprintf (actBuf(), 96, fmt, a);
    va_end (a);
}

enum class Page { SceneManager, SeqFull, TrackMenu, Mixer, Arranger };   // spec 3.17, the SP-16 page a Push mode shows
enum class TrackKind { Sample, Thru, Midi, Plugin, Other };    // TrackType.h, as the Push modes need it

// MIX tabs (3.6) that are per-track values
enum class MixParam { Volume, Pan, Send, Output, PrePost, Colour, Count };
struct MixRange { int lo, hi, def; bool centred; };
inline MixRange defaultMixRange (MixParam p)
{
    switch (p)
    {
        case MixParam::Volume: return { 0, 127, 100, false };
        case MixParam::Pan: return { -64, 63, 0, true };
        case MixParam::Send: return { 0, 127, 0, false };
        case MixParam::Output: return { 0, 6, 0, false };       // -- 3-4 5-6 7-8 3 .. 8 (OutputPage steps)
        case MixParam::PrePost: return { 0, 1, 1, false };
        case MixParam::Colour: return { 0, 15, 0, false };
        default: return { 0, 127, 0, false };
    }
}
// DEVICE (3.5)
struct DeviceBlock { char name[12] {}; bool bypassed = false, empty = false; };
struct Dock                                                   // the shown page's 6 knobs (knob_view_t + text)
{
    char name[6][16] {};
    char value[6][16] {};
    int pos[6] { -1, -1, -1, -1, -1, -1 };                    // 0..1000 gauge, -1 = no gauge
    bool centred[6] {}, dim[6] {}, lock[6] {};
    bool shiftLayer = false;                                  // the page has a SHIFT layer (bank 2)
    char title[24] {};
};
// [pushctl] a touch button of the shown page on an upper display button: a toggle (lit = its state) or a list (value = what it
// shows now); name "" = an empty slot
struct PageButton { char name[16] {}, value[16] {}; bool lit = false, list = false, dim = false; };
// STEP DETAIL (3.7), encoders 1-8
enum class StepParam { Pitch, Velocity, Start, Length, Offset, RetrigCount, RetrigSpeed, Probability, Count };
// [push2nav] the page navigator (the SP-16 hierarchy as a Push device chain): the selected track's TRACK MENU blocks,
// read from EMBER16's TRACK MENU model (id = the TM_* focus), and the global destinations
struct NavBlock { char name[12] {}; int id = -1; bool bypassed = false; int y = 0; };   // [push2flow] y = the tile's top on the hub (Up / Down rows)
enum class Nav { TrackMenu, Mixer, Browse, Clip, Utility, SceneManager, Arranger, Home, Sequence, TrackMixer };   // [push2flow] + Home; [push2w2] + Sequence (Clip), TrackMixer (Mix again)
// [push2flow] a list / drop-down / picker open on the SP-16 (TRACK TYPE, SELECT CH, SELECT FX, SELECT PLUGIN, BROWSE,
// the MOD lists ...): the Push list browser shows and drives THE SAME list (Host::list*)
struct ListInfo { char title[32] {}; int n = 0, cursor = 0; };
// [push2nav] one ARRANGER section (SONG)
struct SongEntry { int scene = 0, pattern = 0, repeat = 1; float bpm = 0.0f; };
// [push2anim] a sample track's waveform for the Push PLAYBACK picture: n min / max columns over the whole file
// (-127..127, normalised to the file's peak) and START / END / LOOP START as 0..1000 of the file (-1 none)
// [push2plug] a plug-in's parameter (CLAP params: clap_param_info) and its favourite pages (clap.remote-controls pages,
// else the screen/1 knob bank): what the Push encoders show on a plug-in's SCREEN / KNOBS / PLUGIN FX block
constexpr uint32_t kNoParam = 0xffffffffu;                    // CLAP_INVALID_ID
struct PlugParamInfo
{
    uint32_t id = kNoParam;
    char name[64] {}, module[64] {};
    double min = 0.0, max = 1.0, def = 0.0;
    bool stepped = false, readonly = false;
    bool listed = true;                                       // in the SP-16 pager's list (docs/PLUGINS.md SPEC 6.2)
};
struct PlugPage { char name[48] {}; uint32_t ids[8] { kNoParam, kNoParam, kNoParam, kNoParam, kNoParam, kNoParam, kNoParam, kNoParam }; };
struct PlugShown
{
    char name[48] {};                                         // the plug-in's name
    int track = -1; bool fx = false;
    uint32_t instance = 0;                                    // changes with a new instance (a pick, a scene change)
    uint32_t serial = 0;                                      // changes when its parameter list / pages change
};
// [push2xy] the XY pad as the Push XY mode reads it (shown = where the engine has the point now, after the glide)
struct XyState { float x = 0.5f, y = 0.5f, shownX = 0.5f, shownY = 0.5f, depth = 1.0f; bool touch = false, hold = false; int releaseMs = 300; };
struct XyRouteInfo
{
    uint16_t on = 0xffff; int solo = -1; uint8_t grp[16] {}; int sel = 0;
    bool listens (int t) const { if (t < 0 || t > 15) return false; if (solo >= 0) return t == solo; if (! (on >> t & 1u)) return false; return sel == 0 || grp[t] == sel; }
};
// [push2euclid] a track's GENERATE settings (seq::Euclid + the track's loop length + the pattern's RESET)
struct GenInfo
{
    bool on = false, live = false; int source = 0, hits = 0, steps = 16, rotate = 0, accent = 0, ghost = 0, roll = 0,
    mutate = 0, seed = 0, combine = 0, reset = 0, sqHits = 0, sqSteps = 0;   // [eucsq] the euclidean squeeze, hits 0 = off
    char rhythm[24] {}, rollName[8] {}, resetName[10] {};
};
// [push2mod] one MOD row as Push shows it (amount -100..100, viaDepth 0..100, now = what it does this moment -100..100)
struct ModRowInfo
{
    int src = -1, dest = 0, via = -1, amount = 0, viaDepth = 100, now = 0;
    char srcName[12] {}, destName[16] {}, viaName[12] {};
};
// [pushlook2] an AFTERTOUCH SETTING slot: dest 0 = empty; lo .. hi = the parameter's range; release "PAGE" / "300ms"
struct AtSlotInfo { int dest = 0, lo = 0, hi = 127, bottom = 0, top = 127; char name[20] {}, unit[4] {}, release[12] {}; };
struct WaveData { static constexpr int kMax = 177; int n = 0; int8_t lo[kMax] {}, hi[kMax] {}; int start = -1, end = -1, loop = -1; };

class Host
{
public:
    static constexpr int kStopClip = -2;                       // launchTrack target: the track plays nothing (3.1, NEW)
    virtual ~Host() = default;
    // tracks
    virtual int selectedTrack() const = 0;
    virtual void selectTrack (int t) = 0;                      // silent (no sound), the SP-16 selection follows
    virtual int trackColour (int t) const = 0;                 // TrackData colourIndex resolved, 0..15
    virtual bool trackMuted (int t) const = 0;
    virtual void setTrackMuted (int t, bool on) = 0;
    virtual void toggleSolo (int /*t*/) {}
    virtual void trackPad (int t, bool down, int velocity127) = 0;   // play (+ select) as the SP-16 TRACK pad mode
    virtual void trackPressure (int /*t*/, int /*value127*/) {}      // a held track pad's pressure (aftertouch)
    // transport
    virtual bool playing() const = 0;
    virtual bool recording() const = 0;
    virtual double bpm() const = 0;
    virtual double beats() const = 0;                          // transport position in quarter notes (blink phase)
    // patterns (current scene)
    virtual int currentPattern() const = 0;
    virtual int queuedPattern() const = 0;                     // -1 none
    virtual bool patternHasSteps (int k) const = 0;
    virtual bool trackHasSteps (int k, int t) const = 0;
    virtual int trackSource (int t) const = 0;                 // the pattern track t plays now
    virtual void selectPattern (int k) = 0;                    // as a pattern key: queued while playing
    // One track plays pattern k's steps from the next pass (k == kStopClip: nothing). False = not supported here: the
    // Session pad then launches the whole pattern (spec 3.1 stage-2 fallback).
    virtual bool launchTrack (int /*t*/, int /*k*/) { return false; }
    virtual int trackLaunchQueued (int /*t*/) const { return -1; }
    virtual bool canStopTrack() const { return false; }          // launchTrack (t, kStopClip) works (Stop Clip lit)
    virtual void clearTrackSteps (int k, int t) = 0;           // track t's steps in pattern k
    // steps of the current pattern
    virtual int patternLength() const = 0;                     // steps (16 x bars)
    virtual void setPatternBars (int bars) = 0;
    virtual bool stepIsOn (int t, int step) const = 0;
    virtual bool stepHasLocks (int t, int step) const = 0;
    virtual bool stepFaint (int t, int step) const = 0;        // probability < 100 % or a HALF step (drawn dim)
    virtual void toggleStep (int t, int step) = 0;
    virtual void clearStepLocks (int /*t*/, int /*step*/) {}
    virtual int playStep (int t) const = 0;                    // -1 when stopped
    virtual int trackRate (int t) const = 0;
    virtual void setTrackRate (int t, int rate) = 0;
    // globals
    virtual bool canUndo() const { return false; }
    virtual void undo() {}
    virtual bool metronomeOn() const { return false; }
    virtual void toggleMetronome() {}
    virtual void tapTempo() {}
    virtual void nudgeBpm (double /*d*/) {}
    virtual void nudgeSwing (int /*d*/) {}
    virtual void nudgeMaster (int /*d*/) {}
    virtual int swingPercent() const { return -1; }            // [push2look] the popups; -1 = unknown
    virtual int masterVolume() const { return -1; }            // 0..127 (the project's masterVolume)
    // the SP-16 screen (3.17)
    virtual void showPage (Page) {}
    // [push2map] the SP-16 page shown now (its title, as the log) and a counter that changes whenever that page or its
    // dock as drawn changes (the Push display redraws at once)
    virtual const char* pageTitle() const { return ""; }
    virtual unsigned displayGeneration() const { return 0; }
    virtual double localInputAge() const { return 1e9; }       // seconds since the SP-16's own panel was used

    // ---- [push2 stage 3] NOTES / DEVICE / MIX / STEP DETAIL (3.4-3.7). Defaults = "not available here": the modes
    // then show dark buttons / "--" cells, nothing breaks.
    virtual TrackKind trackKind (int /*t*/) const { return TrackKind::Sample; }
    virtual void trackName (int t, char* out, int n) const { std::snprintf (out, (size_t) n, "TRACK %02d", t + 1); }
    // NOTES (3.4). Scale: root 0..11 (C = 0), mask bit i = semitone i above the root is in key.
    virtual int scaleRoot() const { return 0; }
    virtual int scaleMask() const { return 0xab5; }            // major: 0 2 4 5 7 9 11
    virtual const char* scaleName() const { return "MAJOR"; }
    // A note on track t: MIDI note 0..127 (60 = the track's own pitch on a sample track, PITCH 0). False = out of the
    // track's range (PadCore.h scaleInRange): the pad stays dark and silent.
    virtual bool noteInRange (int /*t*/, int note) const { return note >= 36 && note <= 84; }
    virtual void playNote (int /*t*/, int /*note*/, bool /*down*/, int /*vel*/) {}
    virtual void notePressure (int /*t*/, int /*note*/, int /*value127*/) {}   // 0 = the pad is up
    virtual void pressureOff() {}                               // [pushat] no Push pad is held (Push gone)
    // [pushlook2] the picture of the effect page shown (Push's own page), false = none
    virtual bool fxPicture (FxPic&) const { return false; }
    virtual const char* fxName() const { return ""; }           // the effect on it, "" = not an effect's page
    // [pushlook2] AFTERTOUCH SETTING (PushAt.h). what: 0 TOP, 1 BOTTOM, 2 the slot's own RELEASE. atPick = the list of parameters
    // for slot i (Push's list browser). atFeel k: 0 SENSITIVITY 1 CURVE 2 THRESHOLD 3 ATTACK (the machine's) 4 RELEASE (the project's)
    virtual bool atSlot (int /*i*/, AtSlotInfo&) const { return false; }
    virtual void atNudge (int /*i*/, int /*what*/, int /*d*/) {}
    virtual void atClear (int /*i*/) {}
    virtual void atPick (int /*i*/) {}
    virtual bool atDest (int /*t*/) const { return false; }    // Track Setting AT DEST on
    virtual void atFeel (int /*k*/, char* out, int n, int& /*pos*/) const { if (n > 0) out[0] = 0; }
    virtual void atFeelNudge (int /*k*/, int /*d*/) {}
    virtual void atFeelReset() {}
    virtual void atFeelSave() {}                               // the knob is let go: the machine's settings to the file
    virtual void atFeelCurve (int16_t* out, int n, int& dead) const { for (int i = 0; i < n; ++i) out[i] = 0; dead = 0; }
    virtual int atRaw (int /*t*/) const { return 0; }          // [pushat] the finger on track t's pads, 0..1000 ..
    virtual int atNow (int /*t*/) const { return 0; }          // .. and what the track gets of it (AFTERTOUCH SETTING)
    virtual void pitchBend (int /*t*/, int /*value -8192..8191*/) {}
    virtual bool canBend() const { return false; }             // false: the strip stays the SP-16 strip in NOTES
    virtual bool hasStepKey() const { return false; }          // holdStepKey works (else DEVICE + a held step = the overlay)
    virtual bool stepParamEditable (StepParam) const { return true; }
    // MIX (3.6): values in the parameter's own units (mixRange); a MIDI track's VOLUME / PAN / SEND = CC 7 / 10 / 91.
    virtual MixRange mixRange (MixParam p) const { return defaultMixRange (p); }
    virtual int mixValue (int /*t*/, MixParam p) const { return defaultMixRange (p).def; }
    virtual void setMixValue (int /*t*/, MixParam, int) {}
    virtual void mixText (int t, MixParam p, char* out, int n) const { std::snprintf (out, (size_t) n, "%d", mixValue (t, p)); }
    virtual int meterLevel (int /*t*/) const { return 0; }    // 0..1000, post-fader
    virtual bool trackSoloed (int /*t*/) const { return false; }
    virtual bool sendsGreyed() const { return false; }         // MIXER MODE = MASTER: SEND greyed (stock)
    // DEVICE (3.5): the TRACK MENU blocks of the selected track (lower buttons) and the shown page's dock.
    virtual int deviceBlocks (DeviceBlock* /*out*/, int /*max*/) const { return 0; }
    virtual int currentBlock() const { return -1; }
    virtual void openBlock (int /*i*/, bool /*full*/) {}       // full = the block's full page (tap the focused tile again)
    virtual void openMaster() {}                                // [masterpage] the Master button: the SP-16's MASTER page
    virtual int masterVolumeMax() const { return 127; }         // [masterpage] 100 (0 dB) while the MASTER chain is ON
    virtual void toggleBypass (int /*i*/) {}
    virtual bool dock (Dock& /*d*/) const { return false; }    // false = no dock on the shown page
    // [modsize] every value dock knob k (0..5) of the shown page can step through (a destination list), so Push draws
    // them all at ONE size (Canvas::listPx); nullptr = a free value (per-value fit). The vector must outlive the call
    // and keep its contents (Push caches the size per vector).
    virtual const std::vector<std::string>* valueList (int /*k*/) const { return nullptr; }
    // [pushctl] out[k] = upper display button k + 1; 0 = the page has none (the upper row keeps the blocks). notice (n) = a
    // question the page asks now, "" = none. shift = Push Shift held: SP-16 SHIFT + that button
    virtual int pageButtons (PageButton* /*out*/, int /*max*/, char* /*notice*/ = nullptr, int /*n*/ = 0) const { return 0; }
    virtual void pressPageButton (int /*i*/, bool /*shift*/ = false) {}
    // STEP DETAIL (3.7): the step's own values (native calls, not knob injection)
    virtual int stepParamValue (int /*t*/, int /*step*/, StepParam) const { return 0; }
    virtual bool stepParamLocked (int /*t*/, int /*step*/, StepParam) const { return false; }
    virtual void nudgeStepParam (int /*t*/, int /*step*/, StepParam, int /*delta*/) {}
    virtual void stepParamText (int t, int step, StepParam p, char* out, int n) const
    { std::snprintf (out, (size_t) n, "%d", stepParamValue (t, step, p)); }
    virtual void setStepOff (int t, int step) { if (stepIsOn (t, step)) toggleStep (t, step); }
    // DEVICE + a held step: the SP-16 step key k (step % 16) held / released with the step's bar shown (3.7)
    virtual void holdStepKey (int /*t*/, int /*step*/, bool /*down*/) {}

    // ---- [push2nav] page navigator (spec 2.9). Defaults = no navigator: dark buttons, nothing breaks.
    virtual int navBlocks (NavBlock* /*out*/, int /*max*/) const { return 0; }
    virtual int navBlockShown() const { return -1; }          // index (navBlocks) of the block the shown page belongs to
    virtual bool navTrackPage() const { return false; }       // the shown page is a TRACK MENU page (hub, dock, full ...)
    virtual int navDepth() const { return 0; }                // 0 hub / dock / any other page, 1 a full page, 2 below one
    // press block i: its dock (the SP-16's own tile tap); the block shown again = its full page (the SP-16's second
    // tap). With the SP-16 SHIFT held (Push Shift) the tap is SHIFT + tile (MOTION, PLUGIN FX, MIDI FX freeze).
    virtual void navPress (int /*i*/, bool /*shift*/) {}
    virtual void navBack() {}                                 // up one level (the SP-16 BACK)
    virtual void navGo (Nav) {}
    virtual void navCrumb (char* out, int n) const { std::snprintf (out, (size_t) n, "%s", pageTitle()); }
    virtual unsigned navKey() const { return 0; }             // [pushpage] changes when navCrumb may (0 = not known: ask each time)
    virtual bool navSubPage (int /*dir*/) { return false; }   // Page < >: the full page's sibling pages (false = none)
    virtual unsigned pageSerial() const { return 0; }         // changes whenever the SP-16 page changes
    // ---- [push2nav] SHIFT pass-throughs
    virtual void stopSound (int /*t*/) {}                     // SP-16 SHIFT + pad: the track's sound stops, no hit
    virtual void copyPasteStep (int /*t*/, int /*step*/) {}   // SP-16 SHIFT + step: copy, then paste
    virtual void endCopyPaste() {}                            // [fix163] Duplicate let go: the next copy starts fresh
    virtual bool trackStopped (int /*t*/) const { return false; }   // Stop Clip: the track plays nothing now
    // ---- [push2nav] scenes (Session upper row, overview)
    virtual int sceneCount() const { return 16; }
    virtual int currentScene() const { return 0; }
    virtual int queuedScene() const { return -1; }
    virtual bool sceneUsed (int /*s*/) const { return false; }
    virtual void goScene (int /*s*/) {}                       // as the SP-16 SCENE key (UTILITY SCENE KEYS)
    // [scenekeys] SCENE KEYS = PICK PATTERN: goScene only chooses the scene, pickPattern then plays pattern k of it
    virtual int waitingScene() const { return -1; }           // the scene chosen (-1 none), until its pattern plays
    virtual int waitingPattern() const { return -1; }         // the pattern picked for it, still queued (-1 = to pick)
    virtual void pickPattern (int /*k*/) {}
    virtual void cancelSceneChoice() {}
    virtual void stayInScene() { goScene (currentScene()); }  // a queued scene taken back, the pattern stays
    // ---- [push2nav] SONG / ARRANGER
    virtual int songSize() const { return 0; }
    virtual SongEntry songEntry (int /*i*/) const { return {}; }
    virtual int songCursor() const { return 0; }
    virtual void setSongCursor (int /*i*/) {}
    virtual int songPlaying() const { return -1; }            // the section playing, -1 none
    virtual int songJumpQueued() const { return -1; }
    virtual bool songOn() const { return false; }
    virtual void songJump (int /*i*/) {}
    virtual void songToggle() {}                              // ARRANGEMENT on / off (the page's button)
    virtual bool patternTrackSteps (int /*scene*/, int k, int t) const { return trackHasSteps (k, t); }
    // ---- [push2flow] HOME, the list browser, Add Device
    virtual bool navShown (Nav) const { return false; }        // that SP-16 page is shown now (Home, TrackMenu = the hub ...)
    // the list open on the SP-16 page shown (false = none). Rows 0..n-1; pickable false = a header / disabled row.
    virtual bool listOpen (ListInfo&) const { return false; }
    virtual void listRow (int /*i*/, char* out, int n, bool& pickable) const { if (n > 0) out[0] = 0; pickable = false; }
    virtual void listMove (int /*i*/) {}                       // the SP-16 list's cursor to row i (it scrolls / pages)
    virtual void listChoose() {}                               // the cursor row picked (the list's own selector push / tap)
    virtual void listCancel() {}                               // the list closed (the list's own BACK)
    // Add Device: the SELECT FX / SELECT PLUGIN FX picker of the shown FX block, else of the track's first empty FX slot
    // (what = that slot's name). false = no slot to fill (what = why).
    virtual bool navSubPageExists (int /*dir*/) const { return false; }   // Page < > has a sibling page to open (its light)
    virtual bool canTrackType() const { return false; }
    virtual bool openTrackType() { return false; }            // Add Track: the selected track's TRACK TYPE list (false = none)
    virtual bool canAddDevice() const { return false; }
    virtual bool addDevice (char* what, int n) { if (n > 0) std::snprintf (what, (size_t) n, "no FX slot"); return false; }

    // ---- [push2w2] wave 2: Push's edit buttons (docs/PUSH2_FULL_MAP.md 1.1-1.5). Every edit that changes steps takes
    // one undo point first (Host::undo = Push Undo). Defaults = not available here: the button stays dark.
    virtual bool canEdit() const { return false; }             // the pattern edits below work (Duplicate / Delete / New lit)
    virtual int nextEmptyPattern (int /*k*/) const { return -1; }   // the next pattern after k with no steps (wraps), -1 none
    // copy pattern `from` onto pattern `to` (steps, length, locks, motion; `clearTrack` >= 0: that track's steps are left
    // out); one undo point on `to`; `select`: then cue / queue `to` (Undo goes back to `from`)
    virtual bool duplicatePattern (int /*from*/, int /*to*/, int /*clearTrack*/, bool /*select*/) { return false; }
    // a track's steps, pattern to pattern. [push2dec] wholeClip (Session): the track's own loop / RATE go along and an
    // empty target pattern takes the source's Length (Live: a clip keeps its loop)
    virtual bool copyClip (int /*kFrom*/, int /*tFrom*/, int /*kTo*/, int /*tTo*/, bool /*wholeClip*/ = false) { return false; }
    virtual bool clearPatternAt (int /*k*/) { return false; }  // every track of pattern k (undo point)
    virtual void copyBar (int /*t*/, int /*from*/, int /*to*/) {}   // track t's bar `from` onto bar `to`, current pattern (undo)
    virtual void clearBar (int /*t*/, int /*bar*/) {}          // (undo)
    virtual void clearStep (int t, int s) { clearStepLocks (t, s); setStepOff (t, s); }
    virtual void clearStepParam (int /*t*/, int /*s*/, StepParam) {}   // Delete + touched encoder in STEP DETAIL
    virtual bool doublePattern() { return false; }             // Double Loop: LENGTH x 2, the new bars a copy (undo)
    virtual void setPatternSteps (int steps) { setPatternBars (std::max (1, steps / 16)); }   // Fixed Length (undo)
    virtual int trackLoopStart (int /*t*/) const { return 0; }  // the track's own loop (polymeter), steps
    virtual int trackLoopLength (int /*t*/) const { return patternLength(); }
    virtual void setTrackLoop (int /*t*/, int /*start*/, int /*len*/) {}
    virtual void setStepVelocity (int /*t*/, int /*s*/, int /*vel*/) {}   // 16 VELOCITIES layout: VELOCITY lock (id 4)
    // MOTION (Automate)
    virtual bool motionArmed() const { return true; }
    virtual void setMotionArmed (bool) {}
    virtual int clearMotion (int /*t*/) { return 0; }        // the track's motion lanes in this pattern (undo); how many
    virtual bool hasMotion (int /*t*/) const { return false; }
    // [push2dec] Quantize (Live: quantize the clip): track t's steps in pattern k (OFFSET + FINE, steps moved when the
    // grid is coarser than the track's RATE) `amountPct` % toward a `gridBeats` grid; one undo point. Returns the steps
    // changed, -1 = not available here.
    virtual int quantizeClip (int /*k*/, int /*t*/, double /*gridBeats*/, int /*amountPct*/) { return -1; }
    // [push2dec] footswitch 1 HOLD: a pad of this track let go while the pedal is down keeps sounding until the pedal
    // is up (SAMPLE tracks: a Gate sample holds as a sustain pedal holds a note)
    virtual bool canHold (int t) const { return trackKind (t) == TrackKind::Sample; }
    // QUANTIZE (record quantize, SeqCore kQuant index 0 OFF .. 5 1/8) for Quantize held
    virtual int recQuantize() const { return -1; }
    virtual void setRecQuantize (int) {}
    virtual void setSwingPercent (int v) { nudgeSwing (v - std::max (0, swingPercent())); }
    // SCALE (the selected track's SET SCALE: stock ScaleSetting, PadCore kScales index 0..21)
    virtual bool scaleEditable() const { return false; }
    virtual int scaleType() const { return 1; }
    virtual void setScaleType (int) {}
    virtual void setScaleRoot (int) {}
    virtual bool scaleRootEditable() const { return false; }   // a MIDI-family track (SAMPLE: the root is the sample's pitch)
    virtual bool scaleFollowsKey() const { return false; }     // MASTER KEY FOLLOW on: the root follows the master key
    // NOTES melodic sequencer: MIDI note steps (stock NOTE + NOTE2..4)
    virtual bool canStepNotes (int /*t*/) const { return false; }
    virtual int stepNotes (int /*t*/, int /*s*/, int* /*out*/, int /*max*/) const { return 0; }
    virtual void toggleStepNote (int /*t*/, int /*s*/, int /*note*/, int /*vel*/) {}
    // CAPTURE (Record + New): a PLUGIN track's output notes into the pattern while REC plays
    virtual bool canCapture (int /*t*/) const { return false; }
    virtual bool captureOn (int /*t*/) const { return false; }
    virtual void setCapture (int /*t*/, bool) {}
    // footswitch 1 (Live: sustain): CC 64 to a MIDI / AS-1 / PLUGIN track
    virtual bool canSustain (int /*t*/) const { return false; }
    virtual void sustain (int /*t*/, bool /*on*/) {}
    // Repeat: the grid the strip REPEAT counts on (beats from step 0) and the swing it uses
    virtual double repeatBeats() const { return beats(); }
    virtual int repeatSwing() const { return std::max (0, swingPercent()); }
    // ---- [push2anim] read-only live state for the Push screen's pictures (defaults = not available: no picture / dot)
    virtual bool sampleWave (int /*t*/, WaveData& /*out*/) const { return false; }
    virtual int samplePlayPos (int /*t*/) const { return -1; }        // the playhead, 0..1000 of the file; -1 none
    virtual const char* lfoShape (int /*t*/) const { return ""; }   // [pushlook2] the track LFO's shape, "" = not known
    virtual float lfoPhase (int /*t*/) const { return -1.0f; }        // the track LFO's phase 0..1; -1 unknown
    // ---- [push2plug] a plug-in's parameters on encoders 1-8 (DEVICE on SCREEN / KNOBS of a PLUGIN track with its
    // plug-in up, or on PLUGIN FX with an effect up). UI thread = the CLAP main thread; plugSetValue goes through the
    // instance's UI -> audio edit ring. Defaults = no plug-in shown: DEVICE stays the SP-16 dock.
    virtual bool plugShown (PlugShown&) const { return false; }
    virtual int plugParamCount() const { return 0; }
    virtual bool plugParamInfo (int /*i*/, PlugParamInfo&) const { return false; }
    virtual int plugPageCount() const { return 0; }
    virtual bool plugPage (int /*i*/, PlugPage&) const { return false; }
    virtual double plugValue (uint32_t /*id*/) const { return 0.0; }
    virtual void plugValueText (uint32_t /*id*/, double v, char* out, int n) const { std::snprintf (out, (size_t) n, "%.2f", v); }
    virtual void plugSetValue (uint32_t /*id*/, double /*v*/) {}

    // ---- [push2lanes] DRUMS layouts (LOOP / 16 VELOCITIES / LANES / 64 PADS) and the melodic sequencer on SAMPLE /
    // PLUGIN tracks. canStepNotes() (above) = the melodic sequencer works on track t (MIDI / AS-1 / PLUGIN / SAMPLE).
    virtual bool stepNotesMono (int /*t*/) const { return false; }   // one pitch per step (SAMPLE: the PITCH lock)
    virtual int stepVelocity (int /*t*/, int /*s*/) const { return 127; }   // the step's velocity (LED brightness)
    // one Push undo point before an edit gesture (the first encoder tick of a held step, a held step + velocity pad).
    // toggleStep / toggleStepNote take their own.
    virtual void stepUndoPoint() {}
    // several edits of one gesture (a chord onto a step) = one undo point: the first stepUndoPoint inside counts
    virtual void editGroup (bool /*on*/) {}

    // ---- [push2r4] round 4 (docs/PUSH2_GAPS_2026-12-20.md quick wins, H1, P2 / P3 / P5 / P7). Defaults = not available.
    virtual int phonesVolume() const { return -1; }                    // 0..127 (the project's headphoneVolume), -1 unknown
    virtual void nudgePhones (int /*d*/) {}
    virtual void toStart() { setSongCursor (0); }                      // Shift + Play stopped: PLAY starts at the top
    virtual int countInStep() const { return -1; }                     // COUNT IN running: the 1/16 step counted (0..), -1 no
    virtual int countInSteps() const { return 0; }                     // the count in's length in 1/16 steps
    // step s of track t in pattern k (any pattern of the current scene; Select + clip shows it). Default: the current only
    virtual bool stepIsOnIn (int k, int t, int s) const { return k == currentPattern() && stepIsOn (t, s); }
    virtual bool trackSounding (int /*t*/) const { return false; }     // a voice of track t sounds now (sequencer too)
    // the SP-16 touch strip: MODE 0 PITCH, 1 REPEAT, 2 USER1, 3 USER2; HOLD
    virtual int stripMode() const { return 0; }
    virtual bool stripHold() const { return false; }
    // the SP-16 page shown, as a token (-1 = unknown) and back to it (momentary Session / Note / Device / Mix / Clip)
    virtual int navMark() const { return -1; }
    virtual void navReturn (int /*mark*/) {}
    // ---- [pushpage] Push has its own page and its own selected track (the SP-16 stays where it is). showOnUnit = the SP-16
    // goes to Push's track and page now (Shift + Device). false = Push mirrors the SP-16's page (as before)
    virtual bool ownPage() const { return false; }
    virtual void showOnUnit() {}
    virtual int loadPct() const { return 0; }                  // [pushpage] the audio load as the header CPU meter shows it
    // ---- [push2xy] the ONE global XY pad (mod/ModMatrix.h mx::Pad) and who listens (mod/XyRoute.h). The SP-16 XY
    // page shows the same model. Defaults = no XY here: the XY mode says "not available".
    virtual bool xyAvailable() const { return false; }
    virtual void xyState (XyState&) const {}
    // the Push pads: the point to x, y (0..1, 0 = left / bottom) gliding over glideMs; down false = let go (RELEASE /
    // HOLD as the page). depth 0..1 = how much of the pad's offset from the centre the rows get (pad pressure).
    virtual void xyTouch (float /*x*/, float /*y*/, bool /*down*/, float /*depth*/, int /*glideMs*/) {}
    virtual void xyNudge (int /*axis 0 X, 1 Y*/, int /*d (-100..100 steps)*/) {}   // as the SP-16 knobs 1 / 2: HOLD goes on
    virtual void xyNudgeRelease (int /*d*/) {}
    virtual void xySetHold (bool) {}
    virtual bool xyRoute (XyRouteInfo&) const { return false; }
    virtual void xySetRoute (const XyRouteInfo&) {}
    // track t's MOD rows with an XY source / VIA: how many, the first one's destination short name, its live level 0..100
    virtual int xyRows (int /*t*/, char* first, int n, int& level) const { if (n > 0) first[0] = 0; level = 0; return 0; }
    virtual void xyOpen() {}                                   // the SP-16 shows its XY page
    // ---- [push2euclid] GENERATE of track t in the shown pattern (Sequencer euclid*, SeqCore.h seq::Euclid). Every edit
    // goes through the Sequencer as the SP-16 GENERATE page's; genUndoPoint = one Push undo point (the pattern).
    virtual bool genAvailable (int /*t*/) const { return false; }   // the track has a SEQUENCE (not THRU)
    virtual bool genInfo (int /*t*/, GenInfo&) const { return false; }
    virtual int genCycle (int /*t*/, uint8_t* /*out kGen*: 0 rest 1 hit 2 accent 3 ghost*/, int /*max*/) const { return 0; }
    virtual int genPosition (int /*t*/) const { return -1; }  // where the track is in its loop, steps x 100; -1 stopped
    virtual void genSetOn (int /*t*/, bool) {}
    // k: 0 HITS, 1 STEPS, 2 ROTATE, 3 ACCENT, 4 GHOST, 5 ROLL, 6 MUTATE, 7 SEED, 8 RESET (the pattern's)
    virtual void genKnob (int /*t*/, int /*k*/, int /*d*/) {}
    virtual void genSetSource (int /*t*/, int /*0 EUCLID, 1 RHYTHM*/) {}
    virtual bool genWrite (int /*t*/) { return false; }       // WRITE STEPS (LIVE only)
    virtual void genUndoPoint() {}
    // what step s of track t plays under LIVE (the overlay): -1 = no LIVE overlay (the stored steps), 0 silent, 1 hit,
    // 2 accent, 3 ghost, 4 = a stored step the generator masks out
    virtual int genStep (int /*t*/, int /*s*/) const { return -1; }
    virtual void genOpen() {}                                  // the SP-16 shows GENERATE of the selected track
    // ---- [push2mod] the selected track's MOD matrix (mod/ModMatrix.h, saved as pages/ModPages.h modpg::save: the SP-16
    // MOD pages re-read it). Rows 0..7. No undo (the SP-16 has none for MOD edits; PASTE's own 5 s UNDO stays there).
    virtual bool modAvailable (int /*t*/) const { return false; }   // a SAMPLE track (MIDI / THRU / PLUGIN: no MOD table)
    virtual bool modRow (int /*t*/, int /*i*/, ModRowInfo&) const { return false; }
    virtual void modNudge (int /*t*/, int /*i*/, int /*0 AMOUNT, 1 VIA DEPTH*/, int /*d*/) {}
    virtual void modClear (int /*t*/, int /*i*/) {}
    // the SP-16 MOD page's own drop-down for row i (1 SOURCE, 2 VIA, 3 DESTINATION): the Push list browser shows it
    virtual bool modOpenList (int /*t*/, int /*i*/, int /*kind*/) { return false; }
    // QUICK ASSIGN: dock knob k of the shown page becomes the DESTINATION of the selected track's next free row, then its
    // SOURCE list opens (cancelled = the row goes again). Returns the row, -1 (what = why not).
    virtual int modQuickAssign (int /*k*/, char* what, int n) { if (n > 0) std::snprintf (what, (size_t) n, "no MOD here"); return -1; }
    virtual const std::vector<std::string>* modDestNames() const { return nullptr; }   // every destination short name (one size)
    virtual void modOpen (int /*t*/) {}                        // the SP-16 shows the MOD full page of track t
    // [push2xy] the SP-16 page shown now that has a Push mode of its own: 0 none, 1 XY, 2 GENERATE, 3 MOD full page
    virtual int featurePage() const { return 0; }
};
} // namespace push
