// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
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
// [stripsq] SQUEEZE (ours): PITCH on a talking drum (an INSTRUMENT whose engine offers strip_param: ELEMENTS' drums) is the drummer's other
// hand: the finger's place = how tight, bottom loose, top = RANGE; it acts on what rings and on the next hit, so it can be there BEFORE the
// hit; let go = loose, HOLD keeps it. UTILITY > PLAYING > TOUCH STRIP ON TALKING DRUMS turns it off (Settings stripSqueeze). REC + PLAY:
// the squeeze is written as step locks of that parameter (instruments have no motion lanes).
// Storage (stock ProjectData > RibbonData): PitchSetting {topCent, bottomCent}; UserSetting0 / UserSetting1 > Item0..7
// {target (packed stock id, 255 = none: strip/StripTargets.h), topValue, bottomValue (void = unset)}. [striprows] Stock keeps the
// values of effect parameters, ATTACK / HOLD / RELEASE and LFO SPEED as 0..1 doubles, the others as whole display units; whole
// numbers on such a row = our versions before 2.0. Our own rows (our effects on FX1 / FX2, all of FX3, GRAIN, WAVE): target
// 255 (stock: an empty row), sp16Target = kOwnDest + destination id, values in the parameter's own units.
// LFO SPEED / DEPTH and SEQUENCE RETRIGGER CNT / SPD take the place of the track's (or the step's) value while touched / held,
// every track type; they and GRAIN / WAVE have no motion lane, so REC does not record them.
#pragma once
#include "../AppContext.h"
#include "../Log.h"
#include "../midi/MidiHub.h"
#include "../mod/ModCore.h"
#include "../TrackType.h"
#include "../fx/FxTree.h"                                        // [striprec] FX rows: committed type, knob value
#include "../motion/MotionRec.h"                                 // [striprec]
#include "../midi/MidiTrack.h"                                   // [striprec] ACTIVE of a CC page row
#include "../mod/ModUnits.h"                                     // [striprows] our rows: names, ranges
#include "StripTargets.h"
#include "StripRules.h"
#include <deque>
#include <functional>
#include <string>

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
constexpr int32_t kOwnTarget = 0x53500000, kOwnDest = kOwnTarget + 0x10000;    // [striprows] kOwnDest + mod destination id
inline const PickRow* allRows (int& n)
{
    static std::vector<PickRow> rows;
    static std::deque<std::string> names;                              // (stable c_str()s)
    static int haveLoaded = -1;
    if (rows.empty() || haveLoaded != fx::loaded().n)                   // [airwindows] effects found since: their rows too
    {
        haveLoaded = fx::loaded().n;
        rows.clear(); names.clear();
        int sn = 0;
        const PickRow* k = pickRows (sn);
        std::vector<int> ids ((size_t) mod::kMaxDests * 2);              // [striprows] every pad destination stock's list has no row for
        {   // (what a package hides is left out of the picker only: StripUserPage)
            const unsigned hide = mod::listHide();
            mod::listHide() = 0;
            ids.resize ((size_t) mod::destList (2, ids.data(), (int) ids.size()));
            mod::listHide() = hide;
        }
        bool have[400] {};
        for (int i = 0; i < sn; ++i) if (! k[i].header && k[i].dest > 0 && k[i].dest < 400) have[munits::fromStock (k[i].dest)] = true;
        auto own = [&] (auto&& want, const char* header)
        {
            bool first = header != nullptr;
            for (const int id : ids)
            {
                if ((id < 400 && have[id]) || ! want (id)) continue;
                if (first) { rows.push_back ({ 1, header, 255, 0, 0, 0 }); first = false; }
                int lo, hi; munits::ownRange (id, lo, hi);
                names.push_back (munits::name (id).toStdString());
                rows.push_back ({ 0, names.back().c_str(), kOwnDest + id, (int16_t) id, lo, hi });
            }
        };
        auto fxSlot = [&] (int s) { return [s] (int id) { fx::DestRef d; return id != mod::Send && mod::kindOf (id) == mod::KFx && fx::decodeDest (id, d) && d.slot == s; }; };
        static const char* const lb[14] = { "MIDI CC3", "MIDI CC3 > PARAMETER1", "MIDI CC3 > PARAMETER2", "MIDI CC3 > PARAMETER3",
            "MIDI CC3 > PARAMETER4", "MIDI CC3 > PARAMETER5", "MIDI CC3 > PARAMETER6", "MIDI CC4", "MIDI CC4 > PARAMETER1",
            "MIDI CC4 > PARAMETER2", "MIDI CC4 > PARAMETER3", "MIDI CC4 > PARAMETER4", "MIDI CC4 > PARAMETER5", "MIDI CC4 > PARAMETER6" };
        for (int i = 0; i < sn; ++i)
        {
            if (k[i].header && std::strcmp (k[i].label, "FX2") == 0) own (fxSlot (0), nullptr);
            if (k[i].header && std::strcmp (k[i].label, "MIDI NOTE") == 0) { own (fxSlot (1), nullptr); own (fxSlot (2), "FX3"); }
            if (k[i].header && std::strcmp (k[i].label, "MIXER") == 0)
                for (int r = 0; r < 14; ++r)
                {
                    const int j = 12 + (r / 7) * 6 + r % 7 - 1;
                    rows.push_back (r % 7 == 0 ? PickRow { 1, lb[r], 255, 0, 0, 0 }
                                               : PickRow { 0, lb[r], kOwnTarget + j, (int16_t) mod::midiSlotDest (j), 0, 127 });
                }
            rows.push_back (k[i]);
            rows.back().dest = (int16_t) munits::fromStock (k[i].dest);
        }
        own ([] (int id) { return mod::kindOf (id) == mod::KGrain; }, "GRAIN");
        own ([] (int id) { return mod::kindOf (id) == mod::KWave; }, "WAVE");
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
    if (t == 255 && it.hasProperty ("sp16Target")) return (int) it.getProperty ("sp16Target");
    if (const auto m = munits::from163 (t); m.added && m.dest != 0) return kOwnDest + m.dest;     // [mod163] 1.63.3's REVERB / TAPE ECHO rows
    return t;
}
// bottom / top in the row's units (shown); nb / nt = 0..1 over its range (what moves)
struct UserItem { const PickRow* row = nullptr; int bottom = 0, top = 0; float nb = 0, nt = 1; };
inline UserItem readItem (ProjectInfo* p, int user, int i)
{
    UserItem u;
    auto it = ribbon (p).getChildWithName ("UserSetting" + juce::String (user)).getChildWithName ("Item" + juce::String (i));
    if (! it.isValid()) return u;
    u.row = rowOfTarget (itemTarget (it));                             // [midicc34]
    if (u.row == nullptr) return u;
    const int target = (int) it.getProperty ("target", 255);
    const bool of99 = target != 255 && target != u.row->target;           // [mod163] the mod's rows: 0..99 = the whole range
    const float span = (float) juce::jmax (1, u.row->hi - u.row->lo);
    auto get = [&] (const char* prop, int def, float& nv)
    {
        const auto& v = it.getProperty (prop);
        int x = v.isVoid() ? def : juce::jlimit (u.row->lo, u.row->hi, (int) v);
        nv = (float) (x - u.row->lo) / span;
        if (! v.isVoid() && (of99 || (v.isDouble() && munits::stockNorm (target) && target != 255)))      // [striprows] stock's 0..1
        {
            const double d = (double) v / (of99 ? 99.0 : 1.0);
            nv = std::isfinite (d) ? (float) juce::jlimit (0.0, 1.0, d) : 0.0f;
            x = munits::fromNorm (nv, u.row->lo, u.row->hi);
        }
        return x;
    };
    u.bottom = get ("bottomValue", u.row->lo, u.nb);
    u.top = get ("topValue", u.row->hi, u.nt);
    return u;
}
// the row and its values into the item, as stock keeps them (its rows) or ours (target 255 = stock's empty row)
inline void writeItem (juce::ValueTree it, const PickRow& r, int bottom, int top)
{
    const bool own = r.target >= kOwnTarget;
    it.setProperty ("target", own ? 255 : r.target, nullptr);
    if (own) it.setProperty ("sp16Target", r.target, nullptr); else it.removeProperty ("sp16Target", nullptr);
    const bool norm = ! own && munits::stockNorm (r.target);
    auto val = [&] (int v) { return norm ? juce::var ((double) (v - r.lo) / (double) juce::jmax (1, r.hi - r.lo)) : juce::var (v); };
    it.setProperty ("bottomValue", val (bottom), nullptr);
    it.setProperty ("topValue", val (top), nullptr);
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
    // [stripsq] (Shell) the parameter the strip squeezes on track t (-1 none), its value at the top; the finger 0..1 / -1; one step lock while REC
    std::function<int (int t, float& top)> squeezeOf;
    std::function<void (int t, float pos)> squeezeTo;
    std::function<void (int t, int param, float v, bool force)> squeezeRec;
    bool squeezing (AppContext& app) const { float top = 0; return squeezeOf && squeezeTo && app.stripMode == 0 && squeezeOf (app.model.selected & 15, top) >= 0; }
    static constexpr int kSqueeze = 4;                                 // a mode of its own inside: PITCH's lamp stays on
    std::function<void (int pad)> rehit;          // REPEAT: re-hit a held pad (Shell: PadModes padUp + padDown)

    bool busy() const { return touching || held; }   // [optui] a finger on it, or a latched value (REPEAT goes on)
    int workTrack() const { return touching || held ? lastSel : -1; }   // tests
    // every panel frame; padHeld[i] = pad i is down now
    void poll (AppContext& app, const panel_state_t& ps, const bool* padHeld)
    {
        if (! ps.strip_ok) return;
        const bool contact = (ps.strip_value & 0x8000) != 0;
        const int pos = ps.strip_value & 0x7f;
        const int mode = squeezing (app) ? kSqueeze : app.stripMode, sel = app.model.selected;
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
        if (mode == kSqueeze && (touching || held)) squeezeRecord (sel, false);   // [stripsq] each step gets where the hand is
        if (touching || held) recSubmit (app, false);                  // [striprec] a still / latched value keeps recording
        for (int i = 0; i < 16; ++i) prevHeld[i] = padHeld[i];             // [leanings] press vs held before the touch
        lastPos = pos; lastFrames = ps.strip_frames;
        // idle: PITCH shows its centre (hwsuite E10), the other modes are dark. [stripleds] Set for the CURRENT mode every
        // frame: a mode change calls release() before lastMode moves on, so leaving PITCH re-lit the centre and REPEAT
        // kept it on (tester 2026-12-07).
        if (! touching && ! held) setLeds (app, mode == 0 ? pitchLeds (64) : mode == kSqueeze ? squeezeLeds (-1) : 0);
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
    int noteMoved = -1;                           // [striprows] the MIDI track whose note VELOCITY / LENGTH the strip holds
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
        if (mode == kSqueeze)
        {
            setLeds (app, squeezeLeds (pos));
            if (first || pos != sqPos) { sqPos = pos; squeezeTo (sel & 15, (float) pos / 127.0f); }
            squeezeRecord (sel, true);
            return;
        }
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
        setLeds (app, hasMiddle (app.project, mode - 2) ? pitchLeds (pos) : userLeds (pos));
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
        if (sqPos >= 0 && squeezeTo && lastSel >= 0) squeezeTo (lastSel & 15, -1.0f);   // [stripsq] loose again
        sqPos = -1;
        for (auto& c : lastSentCc) c = -1;
        if (noteMoved >= 0) { if (app.project != nullptr) miditrack::pushNote (app.midi, noteMoved, tracksTrack (app, noteMoved)); noteMoved = -1; }
        mod::Bus::StripState s;                                       // nothing on any track
        app.engine.modBus().postStrip (s);
        setLeds (app, lastMode == 0 ? pitchLeds (64) : lastMode == kSqueeze ? squeezeLeds (-1) : 0);
        if (was && ! quiet) logLine ("strip: released");
    }

    int sqPos = -1;                                                    // [stripsq]
    void squeezeRecord (int t, bool moved)
    {
        float top = 0; const int p = squeezeOf ? squeezeOf (t & 15, top) : -1;
        if (p >= 0 && sqPos >= 0 && squeezeRec) squeezeRec (t & 15, p, top * (float) sqPos / 127.0f, moved);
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
public:
    // a USER page whose rows all have a middle (PAN, PITCH, a DEPTH ..) with it about halfway up the strip: PITCH's lights, from the middle. Else the
    // stock single lamp at the finger (user 2026-12-24: "only in pitch mode - or any other user mode that requires it")
    static bool hasMiddle (ProjectInfo* p, int u)
    {
        int rows = 0;
        for (int i = 0; i < 8; ++i)
        {
            const auto it = readItem (p, u, i);
            if (it.row == nullptr) continue;
            const double lo = it.row->lo, hi = it.row->hi;
            if (lo >= 0 || hi <= 0) return false;
            const double b = lo + (hi - lo) * it.nb, t = lo + (hi - lo) * it.nt;      // the values at the two ends
            if (b * t >= 0 || std::fabs (-b / (t - b) - 0.5) > 0.11) return false;
            ++rows;
        }
        return rows > 0;
    }
private:
    void user (AppContext& app, int u, int sel, int pos, bool first)
    {
        const float x = (float) pos / 127.0f;
        if (isMidi (app, sel) && app.midi != nullptr)
        {
            mod::Bus::StripState s;                                    // [striprows] LFO / SEQUENCE rows act on MIDI tracks too
            s.track = sel; s.on = true; s.pos = x;
            for (int i = 0; i < 8; ++i)
            {
                const auto it = readItem (app.project, u, i);
                if (it.row != nullptr) seqRow (app, s, it, x);
                if (it.row != nullptr && (it.row->target == 0x84 || it.row->target == 0x86))   // [striprows] MIDI NOTE VELOCITY / LENGTH: the next notes
                {
                    const int nv = munits::fromNorm (it.nb + (it.nt - it.nb) * x, it.row->lo, it.row->hi);
                    auto& o = app.midi->link.tracks[sel];
                    if (it.row->target == 0x84) o.velocity.store ((uint8_t) juce::jlimit (1, 127, nv)); else o.lengthQ.store ((uint16_t) juce::jmax (1, nv));
                    noteMoved = sel;
                    recSkip (app, it.row->label, false);
                    continue;
                }
                if (it.row != nullptr && (it.row->dest == mod::Volume || it.row->dest == mod::Pan || it.row->dest == mod::Send) && s.user.n < mod::kAtSlots)
                {   // [striprows] MIXER rows: the MIDI MIXER's CC 7 / 10 / send through the bus (ModBus mixAtV), not recorded
                    auto& sl = s.user.s[s.user.n++];
                    sl.dest = it.row->dest; sl.nb = it.nb; sl.nt = it.nt;
                    recSkip (app, it.row->label, false);
                    continue;
                }
                if (it.row == nullptr || mod::kindOf (it.row->dest) != mod::KMidi) continue;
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
            app.engine.modBus().postStrip (s);
            return;
        }
        mod::Bus::StripState s;
        s.track = sel; s.on = true; s.pos = x;
        for (int i = 0; i < 8 && s.user.n < mod::kAtSlots; ++i)
        {
            const auto it = readItem (app.project, u, i);
            if (it.row == nullptr || seqRow (app, s, it, x)) continue;
            const auto kind = mod::kindOf (it.row->dest);
            if (kind == mod::KNone || kind == mod::KMidi) continue;
            auto& sl = s.user.s[s.user.n++];
            sl.dest = it.row->dest;
            sl.nb = it.nb;
            sl.nt = it.nt;
            if (kind == mod::KGrain || kind == mod::KWave) recSkip (app, it.row->label, false);   // no motion lane
            float lv = 0;                                              // [striprec] what the mod bus applies, lane units
            if (userLaneValue (app, sel, sl.dest, sl.nb + (sl.nt - sl.nb) * x, lv)) recAdd (sl.dest, lv, false);
        }
        app.engine.modBus().postStrip (s);
    }

    // [striprows] LFO > SPEED (8) / DEPTH (9), SEQUENCE > RETRIGGER CNT (11) / SPD (12): into the strip state (Voice.h lfoParams,
    // SeqCore.h stripRetrig); true = it was one of them
    bool seqRow (AppContext& app, mod::Bus::StripState& s, const UserItem& it, float x)
    {
        const float n = it.nb + (it.nt - it.nb) * x;
        const int v = munits::fromNorm (n, it.row->lo, it.row->hi);
        switch (it.row->target)
        {
            case 8: s.lfoSpeed = vc::lfoSpeedLockOf ((int32_t) std::lround (n * vc::kLockNorm)); break;
            case 9: s.lfoDepth = v; break;
            case 11: s.retrigCnt = v; break;
            case 12: s.retrigSpd = v; break;
            default: return false;
        }
        recSkip (app, it.row->label, false);
        return true;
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
        if (j < 0) return false;                                       // (MIDI NOTE VELOCITY / LENGTH: user())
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
    void recSkip (AppContext& app, const char* what, bool cc = true)
    {
        if (recSkipLogged || app.seq == nullptr || ! app.seq->motionRecording (juce::jmax (0, recT))) return;
        recSkipLogged = true;
        logLine (juce::String ("strip: ") + what + (cc ? " is not ACTIVE on the CC page: not recorded" : " cannot be recorded (no motion lane)"));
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
        const bool rec_ = app.seq->motionRecording (juce::jmax (0, recT));
        if (! rec_ && ! isMidi (app, recT)) return;                    // REC off, SAMPLE / THRU: the strip sums / overrides
        for (int i = 0; i < recN; ++i) app.seq->motionTouch (recT, rec[i].dest, recValue (app, rec[i]));   // REC off + MIDI: take-over
    }
    // the release: each recorded lane gets the value the track is heard at again (MIDI USER CC rows: none - the strip
    // sends nothing on release, the synth keeps the last value)
    void recReturn (AppContext& app)
    {
        if (recN == 0 || recT < 0 || app.seq == nullptr || ! app.seq->motionRecording (juce::jmax (0, recT))) return;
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
