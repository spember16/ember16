// [tracktypes] The touch strip: MODE (PITCH / REPEAT / USER1 / USER2, AppContext::stripMode, lamps by PadModes) and
// HOLD (AppContext::stripHold) act on the SELECTED track. UI thread (Shell::pollPanel every 5 ms): the panel's CDC
// reader (src/panel.c) gives the newest strip value; this class turns it into the mode's action and the strip LEDs
// (mono lamps 15..22, bottom to top).
//
//          from RibbonData > PitchSetting bottomCent / topCent = -200 / 200 by default; MIDI pitch bend -8192 / 8191),
//          77) / 40; > 117 = top; cents rounded to 10. MIDI tracks: pitch bend 2..64 = -8192 x (64 - pos) / 62, 65..125 =
//          8191 x (pos - 63) / 62, 0/1 and 126/127 the ends (also rounded to 10). Release: 0 (observer reset).
//          1/16 (19,20), 112..127 = 1/32 (21,22); release = off, LEDs off. What repeats: the held pads. [leanings] Timing
//          (emulator stock vs ours 2026-12-01, StripRules.h RepeatPad): playing = on the transport's grid of the rate,
//          a press while REPEAT is on waits for the next grid point; stopped = free-running from the press / touch.
//   USER   UserModeRibbonController / RibbonUserSettingData (8 items {target, bottomValue, topValue}): value =
//   HOLD   latches the last value on release (stock lamp lit while held, hwsuite HW-29); HOLD off = release now.
//          on and a latched value does NOT reach the mode's controller - for EVERY mode, REPEAT included (its rate
//          stays on: held pads keep repeating at the latched rate), MODE (button 11) = release + the next mode.
// [striprec] MOTION RECORD (ours, motion/Motion.h, docs/STEP_LOCKS.md 8.10): while REC + PLAY what the strip does to
// the selected track is written into that track's motion lanes, as the knobs / MIDI IN do: PITCH = the PITCH lane (track
// PITCH + strip cents; MIDI / AS-1: the CC1 PITCH BEND lane, wire 0..16383), USER1 / USER2 = the lane of each row's
// destination (the value the mod bus / MIDI out applies). Every poll while touched or HOLD-latched re-submits the
// values (a still finger keeps writing); the release writes the value the track returns to. REPEAT: not recorded.
// REC off: no take-over on SAMPLE / THRU tracks (PITCH adds to a playing lane, USER rows override it, as on the knob
// value); MIDI / AS-1 tracks take the lane over until the pass ends, as a knob does (the strip's messages are heard).
// Storage (stock ProjectData > RibbonData): PitchSetting {topCent, bottomCent}; UserSetting0 / UserSetting1 > Item0..7
// {target (packed stock id, 255 = none: strip/StripTargets.h), topValue, bottomValue (display units; void = unset)}.
#pragma once
#include "../AppContext.h"
#include "../Log.h"
#include "../midi/MidiHub.h"
#include "../mod/ModCore.h"
#include "../TrackType.h"
#include "../fx/FxTree.h"                                        // [striprec] FX rows: committed type, knob value
#include "../motion/MotionRec.h"                                 // [striprec]
#include "../midi/MidiTrack.h"                                   // [striprec] ACTIVE of a CC page row
#include "StripTargets.h"
#include "StripRules.h"
#include <functional>

namespace strip
{

// ---- the project's strip pages ---------------------------------------------------------------------------------------
inline juce::ValueTree ribbon (ProjectInfo* p, bool create = false)
{
    if (p == nullptr) return {};
    return create ? p->tree.getOrCreateChildWithName ("RibbonData", nullptr) : p->tree.getChildWithName ("RibbonData");
}
// [midicc34] the picker with our MIDI CC3 / CC4 rows after stock's MIDI CC2 group (before MIXER). Their codes (kOwnTarget
// + midi slot 12..23) never go into stock's Item `target` (stock reads it: a code it does not know stays out of its
// project): such an item keeps target = 255 (stock: none, "-") and our code in sp16Target (sidecar-carried).
constexpr int32_t kOwnTarget = 0x53500000;
inline const PickRow* allRows (int& n)
{
    static std::vector<PickRow> rows;
    if (rows.empty())
    {
        int sn = 0;
        const PickRow* k = pickRows (sn);
        static const char* const lb[14] = { "MIDI CC3", "MIDI CC3 > PARAMETER1", "MIDI CC3 > PARAMETER2", "MIDI CC3 > PARAMETER3",
            "MIDI CC3 > PARAMETER4", "MIDI CC3 > PARAMETER5", "MIDI CC3 > PARAMETER6", "MIDI CC4", "MIDI CC4 > PARAMETER1",
            "MIDI CC4 > PARAMETER2", "MIDI CC4 > PARAMETER3", "MIDI CC4 > PARAMETER4", "MIDI CC4 > PARAMETER5", "MIDI CC4 > PARAMETER6" };
        for (int i = 0; i < sn; ++i)
        {
            if (k[i].header && std::strcmp (k[i].label, "MIXER") == 0)
                for (int r = 0; r < 14; ++r)
                {
                    const int j = 12 + (r / 7) * 6 + r % 7 - 1;
                    rows.push_back (r % 7 == 0 ? PickRow { 1, lb[r], 255, 0, 0, 0 }
                                               : PickRow { 0, lb[r], kOwnTarget + j, (int16_t) mod::midiSlotDest (j), 0, 127 });
                }
            rows.push_back (k[i]);
        }
    }
    n = (int) rows.size();
    return rows.data();
}
inline const PickRow* rowOfTarget (int target)
{
    int n = 0;
    const PickRow* k = allRows (n);
    for (int i = 0; i < n; ++i) if (! k[i].header && k[i].target == target) return &k[i];
    return nullptr;
}
inline int itemTarget (const juce::ValueTree& it)                     // [midicc34] stock's target, or our sp16Target
{
    const int t = (int) it.getProperty ("target", 255);
    return t == 255 && it.hasProperty ("sp16Target") ? (int) it.getProperty ("sp16Target") : t;
}
struct UserItem { const PickRow* row = nullptr; int bottom = 0, top = 0; };
inline UserItem readItem (ProjectInfo* p, int user, int i)
{
    UserItem u;
    auto it = ribbon (p).getChildWithName ("UserSetting" + juce::String (user)).getChildWithName ("Item" + juce::String (i));
    if (! it.isValid()) return u;
    u.row = rowOfTarget (itemTarget (it));                             // [midicc34]
    if (u.row == nullptr) return u;
    const auto& b = it.getProperty ("bottomValue"), & t = it.getProperty ("topValue");
    u.bottom = b.isVoid() ? u.row->lo : juce::jlimit (u.row->lo, u.row->hi, (int) b);
    u.top = t.isVoid() ? u.row->hi : juce::jlimit (u.row->lo, u.row->hi, (int) t);
    return u;
}
inline void pitchRange (ProjectInfo* p, int& bottom, int& top)
{
    auto ps = ribbon (p).getChildWithName ("PitchSetting");
    top = (int) ps.getProperty ("topCent", 200);
    bottom = (int) ps.getProperty ("bottomCent", -200);
}

class TouchStrip
{
public:
    std::function<void (int pad)> rehit;          // REPEAT: re-hit a held pad (Shell: PadModes padUp + padDown)

    // every panel frame; padHeld[i] = pad i is down now
    void poll (AppContext& app, const panel_state_t& ps, const bool* padHeld)
    {
        if (! ps.strip_ok) return;
        const bool contact = (ps.strip_value & 0x8000) != 0;
        const int pos = ps.strip_value & 0x7f;
        const int mode = app.stripMode, sel = app.model.selected;
        const double now = app.nowSec();
        if (mode != lastMode || sel != lastSel) { release (app, true); lastMode = mode; lastSel = sel; }
        if (! app.stripHold && held) release (app, false);             // HOLD switched off: let go now
        if (contact)
        {
            held = false;
            if (! touching || pos != lastPos || ps.strip_frames != lastFrames) act (app, mode, sel, pos, now, ! touching);
            touching = true;
        }
        else if (touching)
        {
            touching = false;
            if (app.stripHold) held = true;
            else release (app, false);
        }
        if (mode == 1 && (touching || held)) repeatTick (app, now, padHeld);   // [unitfix3] latched REPEAT keeps repeating
        if (touching || held) recSubmit (app, false);                  // [striprec] a still / latched value keeps recording
        for (int i = 0; i < 16; ++i) prevHeld[i] = padHeld[i];             // [leanings] press vs held before the touch
        lastPos = pos; lastFrames = ps.strip_frames;
        // idle: PITCH shows its centre (hwsuite E10), the other modes are dark. [stripleds] Set for the CURRENT mode every
        // frame: a mode change calls release() before lastMode moves on, so leaving PITCH re-lit the centre and REPEAT
        // kept it on (tester 2026-12-07).
        if (! touching && ! held) setLeds (app, mode == 0 ? pitchLeds (64) : 0);
    }

    bool active() const { return touching || held; }
    // [leanings] stock: while the transport plays and REPEAT is on (touched or HOLD-latched), a pad press does not sound
    // at the press; its first hit is the next grid point of the rate (StripRules.h RepeatPad). Shell asks before padDown.
    bool defersPress (AppContext& app) const { return rehit && app.stripMode == 1 && repeatRate > 0 && (touching || held) && app.engine.isPlaying(); }
    // [leanings] Shell deferred pad i's press: if it is let go before the next 1/16 step, that step still sounds once
    // when it is on the rate's grid (stock t16); see StripRules.h nextSixteenth / onRepeatGrid
    void deferred (AppContext& app, int i) { if (i >= 0 && i < 16) pendAt[i] = nextSixteenth (app.engine.trackPhaseBeats()); }
    std::function<void (int pad)> tapUp;          // [leanings] ends a one-shot tap hit (Shell: PadModes padUp)

private:
    bool touching = false, held = false;
    int lastPos = -1, lastFrames = -1, lastMode = -1, lastSel = -1, leds = -1;
    int lastBend = 0x7fffffff, lastCent = 0x7fffffff;
    int repeatRate = 0;
    RepeatPad rep[16];                            // [leanings] stock timing per held pad (StripRules.h)
    bool prevHeld[16] {};
    double pendAt[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // [leanings] deferred press: its step
    bool tapOn[16] {};                            // [leanings] a one-shot tap hit to end on the next tick
    int lastSentCc[8] { -1, -1, -1, -1, -1, -1, -1, -1 };

    static bool isMidi (AppContext& app, int t) { return ttype::isMidiFamily (ttype::of (tracksTrack (app, t))); }
    static juce::ValueTree tracksTrack (AppContext& app, int t)
    {
        if (app.project == nullptr) return {};
        return app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t));
    }
    void setLeds (AppContext& app, int mask)
    {
        if (mask == leds || ! app.havePanel) return;
        leds = mask;
        for (int k = 0; k < kLeds; ++k) panel_set_mono (kLedFirst + k, (mask >> k) & 1);
    }

    void act (AppContext& app, int mode, int sel, int pos, double now, bool first)
    {
        recN = 0; recT = sel;                                          // [striprec] this gesture's lanes, refilled below
        if (mode == 0)
        {
            setLeds (app, pitchLeds (pos));
            if (isMidi (app, sel))
            {
                sendBend (app, sel, pitchBend (pos));
                if (slotActive (app, sel, 0)) recAdd (mod::midiSlotDest (0), (float) (pitchBend (pos) + 8192), false);
                else recSkip (app, "CC1 PITCH BEND");
            }
            else
            {
                int b, t; pitchRange (app.project, b, t);
                const int c = pitchCents (pos, b, t);
                if (c != lastCent) { lastCent = c; postPitch (app, sel, (float) c); }
                recAdd (mod::Pitch, (float) c, true);                  // + the track's PITCH at submit
            }
            recSubmit (app, recChanged());
            return;
        }
        if (mode == 1)
        {
            setLeds (app, repeatLeds (pos));
            const int d = repeatDiv (pos);
            if (d != repeatRate || first) { repeatRate = d; logLine ("strip: REPEAT 1/" + juce::String (d)); }
            if (first) { for (auto& r : rep) r = {}; for (auto& x : pendAt) x = -1.0; }
            return;
        }
        setLeds (app, userLeds (pos));
        user (app, mode - 2, sel, pos, first);
        recSubmit (app, recChanged());                                 // [striprec]
    }

    void release (AppContext& app, bool quiet)
    {
        const bool was = touching || held;
        if (recN > 0) recReturn (app);                                 // [striprec] the value the track goes back to (the
        recN = 0; recPrevN = -1; recSkipLogged = false;                // finger's lift clears `touching` before this call)
        touching = held = false;
        repeatRate = 0;
        for (auto& r : rep) r = {};
        for (auto& x : pendAt) x = -1.0;
        if (lastBend != 0x7fffffff && lastSel >= 0) sendBend (app, lastSel, 0);
        lastBend = 0x7fffffff;
        lastCent = 0x7fffffff;
        for (auto& c : lastSentCc) c = -1;
        mod::Bus::StripState s;                                       // nothing on any track
        app.engine.modBus().postStrip (s);
        setLeds (app, lastMode == 0 ? pitchLeds (64) : 0);
        if (was && ! quiet) logLine ("strip: released");
    }

    void postPitch (AppContext& app, int t, float cent)
    {
        mod::Bus::StripState s;
        s.track = t; s.cent = cent;
        app.engine.modBus().postStrip (s);
    }
    void sendBend (AppContext& app, int t, int v)
    {
        if (app.midi == nullptr || v == lastBend) return;
        lastBend = v;
        const int ch = app.midi->trackChannel (t);
        if (ch < 0) return;
        const int u = juce::jlimit (0, 16383, v + 8192);
        const uint8_t m[3] { (uint8_t) (0xE0 | ch), (uint8_t) (u & 0x7f), (uint8_t) (u >> 7) };
        app.midi->link.out.uiSend (m, 3);
    }

    // USER1 / USER2: the page's 8 items, absolute, selected track. Sample / THRU tracks: through the mod bus ([integrate]
    // each row its own FX source, so all 8 rows can drive FX parameters together); MIDI tracks: the MIDI rows go out as their messages (MIDI CC1 / CC2 page numbers).
    void user (AppContext& app, int u, int sel, int pos, bool first)
    {
        const float x = (float) pos / 127.0f;
        if (isMidi (app, sel))
        {
            for (int i = 0; i < 8; ++i)
            {
                const auto it = readItem (app.project, u, i);
                if (it.row == nullptr || it.row->dest < 1000) continue;
                const int v = (int) std::lround (it.bottom + (it.top - it.bottom) * x);
                int wire = 0;                                          // [striprec] the slot's wire value = its lane value
                if (midiRowWire (app, sel, it.row->target, v, wire))
                {
                    if (slotActive (app, sel, stripSlot (it.row->target))) recAdd (mod::midiSlotDest (stripSlot (it.row->target)), (float) wire, false, false);
                    else recSkip (app, it.row->label);
                }
                if (v == lastSentCc[i] && ! first) continue;
                lastSentCc[i] = v;
                sendMidiRow (app, sel, it.row->target, v);
            }
            return;
        }
        mod::Bus::StripState s;
        s.track = sel; s.on = true; s.pos = x;
        for (int i = 0; i < 8 && s.user.n < mod::kAtSlots; ++i)
        {
            const auto it = readItem (app.project, u, i);
            if (it.row == nullptr || it.row->dest <= 0 || it.row->dest >= 1000) continue;
            const float span = (float) juce::jmax (1, it.row->hi - it.row->lo);
            auto& sl = s.user.s[s.user.n++];
            sl.dest = it.row->dest;
            sl.nb = (float) (it.bottom - it.row->lo) / span;
            sl.nt = (float) (it.top - it.row->lo) / span;
            float lv = 0;                                              // [striprec] what the mod bus applies, lane units
            if (userLaneValue (app, sel, sl.dest, sl.nb + (sl.nt - sl.nb) * x, lv)) recAdd (sl.dest, lv, false);
        }
        app.engine.modBus().postStrip (s);
    }

    // a MIDI picker row (stock ids 0x84.. = the MIDI step-lock ids) -> its message on the track's channel.
    // [midiguides] CC rows go through the slot encoder: a guide parameter sends its CC / 14-bit CC / NRPN, the row's
    // 0..127 spread over the guide's range (e.g. 0..16383)
    static int stripSlot (int target)
    {
        if (target == 0x85) return 0;
        if (target == 0x87) return 1;
        if (target >= 0x8d && target <= 0x96) return target - 0x8b;
        if (target >= kOwnTarget + 12 && target < kOwnTarget + midi::kSlots) return target - kOwnTarget;   // [midicc34]
        return -1;
    }
    // [striprec] the wire value a MIDI row sends for display value v (also its motion lane value); false = no slot
    static bool midiRowWire (AppContext& app, int t, int target, int v, int& x)
    {
        const int j = stripSlot (target);
        if (j < 0) return false;                                       // MIDI NOTE VELOCITY / LENGTH: next notes (not built)
        const auto td = tracksTrack (app, t);
        const int page = mod::midiSlotPage (j), k = mod::midiSlotParam (j);          // [midicc34] 4 pages
        const auto b = MidiHub::binding (td, page, k);
        x = v;
        if (b.kind == midi::SlotBend) x = juce::jlimit (0, 16383, v + 8192);
        else if (MidiHub::bound (td, page, k)) x = b.lo + (int) ((int64_t) juce::jlimit (0, 127, v) * (b.hi - b.lo) / 127);
        return true;
    }
    static void sendMidiRow (AppContext& app, int t, int target, int v)
    {
        if (app.midi == nullptr) return;
        const int ch = app.midi->trackChannel (t);
        const int j = stripSlot (target);
        int x = 0;
        if (ch < 0 || ! midiRowWire (app, t, target, v, x)) return;
        const auto b = MidiHub::binding (tracksTrack (app, t), mod::midiSlotPage (j), mod::midiSlotParam (j));
        app.midi->link.out.uiSlot (ch, b.packed(), x);
    }

    // ---- [striprec] MOTION RECORD of the strip -------------------------------------------------------------------------
    struct RecDest { int dest = 0; float v = 0; bool addPitch = false, ret = true; };
    RecDest rec[mod::kAtSlots + 1], recPrev[mod::kAtSlots + 1];
    int recN = 0, recT = -1, recPolls = 0, recPrevN = -1, recPrevT = -1;
    bool recSkipLogged = false;
    // the list differs from the last act's (the unit acts on every strip frame: an unchanged value waits for the poll cadence)
    bool recChanged()
    {
        bool ch = recN != recPrevN || recT != recPrevT;
        for (int i = 0; ! ch && i < recN; ++i) ch = rec[i].dest != recPrev[i].dest || rec[i].v != recPrev[i].v;
        for (int i = 0; i < recN; ++i) recPrev[i] = rec[i];
        recPrevN = recN; recPrevT = recT;
        return ch;
    }
    // a MIDI / AS-1 CC page row plays its lane only while ACTIVE (MidiCore::modSlots), the strip sends to it anyway: an
    // inactive row is not recorded (a lane that would never play back), logged once per touch while REC + PLAY
    static bool slotActive (AppContext& app, int t, int j)
    {
        if (j < 0) return false;
        return (int) miditrack::cc (tracksTrack (app, t), mod::midiSlotPage (j)).getProperty (miditrack::activeProp (mod::midiSlotPage (j), mod::midiSlotParam (j)), 0) != 0;
    }
    void recSkip (AppContext& app, const char* what)
    {
        if (recSkipLogged || app.seq == nullptr || ! app.seq->motionRecording()) return;
        recSkipLogged = true;
        logLine (juce::String ("strip: ") + what + " is not ACTIVE on the CC page: not recorded");
    }
    void recAdd (int dest, float v, bool addPitch, bool ret = true)
    {
        if (recN < (int) (sizeof rec / sizeof rec[0])) rec[recN++] = { dest, v, addPitch, ret };
    }
    float recValue (AppContext& app, const RecDest& r) const
    {
        return r.addPitch && app.project != nullptr ? (float) app.project->tracks[recT & 15].pitchCent + r.v : r.v;
    }
    // every act (force) and every poll while touched / latched (every 8th poll when nothing changed: ~40 ms on the
    // unit, well inside Sequencer::kMotionHold, so a still finger stays one move)
    void recSubmit (AppContext& app, bool force)
    {
        if (recN == 0 || recT < 0 || app.seq == nullptr || ! app.seq->motionArmed()) return;
        if (! force && (++recPolls & 7) != 0) return;
        recPolls = 0;
        const bool rec_ = app.seq->motionRecording();
        if (! rec_ && ! isMidi (app, recT)) return;                    // REC off, SAMPLE / THRU: the strip sums / overrides
        for (int i = 0; i < recN; ++i) app.seq->motionTouch (recT, rec[i].dest, recValue (app, rec[i]));   // REC off + MIDI: take-over
    }
    // the release: each recorded lane gets the value the track is heard at again (MIDI USER CC rows: none - the strip
    // sends nothing on release, the synth keeps the last value)
    void recReturn (AppContext& app)
    {
        if (recN == 0 || recT < 0 || app.seq == nullptr || ! app.seq->motionRecording()) return;
        for (int i = 0; i < recN; ++i)
        {
            if (! rec[i].ret) continue;
            float v = 0;
            if (trackValue (app, recT, rec[i].dest, v)) app.seq->motionTouch (recT, rec[i].dest, v);
        }
    }
    // the track's own value of `dest` in lane units (what it returns to on release)
    static bool trackValue (AppContext& app, int t, int dest, float& v)
    {
        if (app.project == nullptr) return false;
        if (dest == mod::midiSlotDest (0)) { v = 8192.0f; return true; }        // the strip's release sends bend 0
        if (dest == mod::Pitch) { v = (float) app.project->tracks[t & 15].pitchCent; return true; }
        if (dest == mod::Volume) { v = (float) app.project->tracks[t & 15].volume; return true; }
        if (dest == mod::Pan) { v = (float) app.project->tracks[t & 15].pan; return true; }
        if (dest == mod::Send) { v = (float) (int) tracksTrack (app, t).getChildWithName ("SendData").getProperty ("sendAmount", 0); return true; }
        fx::DestRef d;
        if (! fx::decodeDest (dest, d)) return false;
        const auto n = fxtree::node (app, t, d.slot);
        const auto* ty = fxtree::type (n);
        if (ty == nullptr || std::strcmp (ty->treeName, d.treeName) != 0 || d.k < 0 || d.k >= ty->numParams) return false;
        int32_t vals[fx::kMaxParams] {};
        fxtree::readValues (n, *ty, vals);
        v = (float) vals[d.k];
        return true;
    }
public:
    // [striprec] a USER row's applied value (normalised 0..1 of the mod bus range, ModBus.h block) in the lane units of
    // its destination (motion/Motion.h); false = no motion lane / not applied on this track (AMP ENVELOPE rows act at
    // note start, an FX row whose effect is not in its slot, LFO / SEQUENCE rows have no destination)
    static bool userLaneValue (AppContext& app, int t, int dest, float x, float& v)
    {
        int lo = 0, hi = 0; mod::atRange (dest, lo, hi);
        switch (mod::kindOf (dest))
        {
            case mod::KPitch: v = (lo + x * (hi - lo)) * 100.0f; return true;      // absolute cents
            case mod::KMix: v = lo + x * (hi - lo); return true;                  // VOLUME 0..127, PAN -64..63
            case mod::KFx:
            {
                if (dest == mod::Send) { v = x * 127.0f; return true; }
                fx::DestRef d;
                if (! fx::decodeDest (dest, d)) return false;
                const auto* ty = fxtree::type (fxtree::node (app, t, d.slot));
                if (ty == nullptr || std::strcmp (ty->treeName, d.treeName) != 0 || d.k < 0 || d.k >= ty->numParams) return false;
                const auto& pi = ty->params[d.k];
                v = (float) std::lround ((float) pi.minValue + x * (float) (pi.maxValue - pi.minValue));   // ModBus::applyFx
                return true;
            }
            default: return false;
        }
    }
private:

    // [leanings] stock 1.60 timing (StripRules.h RepeatPad): playing = the transport's grid of the rate (from the
    // playhead, Engine::trackPhaseBeats), stopped = free-running from the press / touch
    void repeatTick (AppContext& app, double now, const bool* padHeld)
    {
        if (repeatRate <= 0 || ! rehit) return;
        const double bpm = juce::jmax (20.0, app.engine.getTempo());
        const bool playing = app.engine.isPlaying();
        const double beats = playing ? app.engine.trackPhaseBeats() : 0.0;
        const int swing = app.engine.getSwing();
        for (int i = 0; i < 16; ++i)
        {
            if (tapOn[i] && ! padHeld[i]) { tapOn[i] = false; if (tapUp) tapUp (i); }
            if (pendAt[i] >= 0.0)
            {
                if (! playing || padHeld[i]) { if (! playing || beats + 0.0025 * bpm / 60.0 >= pendAt[i]) pendAt[i] = -1.0; }   // held: RepeatPad hits it
                else if (beats + 0.0025 * bpm / 60.0 >= pendAt[i])
                {   // let go before its step: one hit there when the step is on the rate's grid (stock t16 / t4)
                    if (onRepeatGrid (pendAt[i], repeatRate)) { rehit (i); tapOn[i] = true; }
                    pendAt[i] = -1.0;
                }
            }
            if (rep[i].step (padHeld[i], prevHeld[i], playing, beats, now, bpm, repeatRate, swing)) rehit (i);
        }
    }
};
}
