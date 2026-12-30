// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mod] Aftertouch, UI-thread side (Shell calls poll() every panel frame, 5 ms):
//   * pad pressure -> the engine's mod bus (sample tracks with AT DEST ON follow the AFTERTOUCH SETTING page)
//   * MIDI tracks: pad pressure out as MIDI aftertouch (1.63 MIDIAT / AT MODE): with the track's MIDI CC page After Touch
//     ACTIVE (MidiTrackData/MidiCc1Data afterTouchActive), while the pad is held: the pressure 0..127; inside the dead
//     zone and on release: the After Touch value (afterTouchValue, the resting value). CHANNEL = channel pressure
//     {0xD0|ch, v}, the strongest held pad; POLY = poly key pressure {0xA0|ch, note, v}. [atpoly] In SCALE mode every held pad
//     drives the key(s) it plays (1.63 at_poly PNOTE; a CHORDS pad its chord; two pads on one key: the stronger); every
//     other sounding note of the track (PLAY / TRACK pads, sequenced steps) follows the strongest held pad. With MIDI FX on
//     the track (or its notes sent into a plug-in) the keys are not the pads' own any more: all follow the strongest.
//     [atout] the sender's note book knows the notes really out (after MIDI FX PITCH / ARP, SCALE / DRUM MAP, step locks).
//     Sent only when the value changes. ACTIVE off: nothing (stock never sent pad pressure). [atout] A MIDI MIXER muted /
//     soloed-out track sends none (a mute during a hold: the rest once).
//   * the project's AFTERTOUCH SETTING page (8 slots) -> the bus, re-read every 50 ms (project changes, edits).
//
// unit's calibration + PAD THRESHOLD / SENSITIVITY / CURVE), 1.63's dead zone 16 on top. In PLAY / TRACK pad mode pad i = track i; [merge] in SLICE / SCALE
// the selected track follows the strongest held pad (Shell passes PadModes::padTrack).
//
// Storage of the page (ours, stock-safe): properties on the project's RibbonData node, modAtDest<i> / modAtBottom<i> /
// modAtTop<i> (i 0..7). [units] modAtUnits<i> = 1: BOTTOM / TOP are in the parameter's own units (mod/ModUnits.h ownRange);
// without it (slots saved before 2.0) they are in mod::atRange's coarse steps (0..99, whole semitones) and are read as they
// always were, until that slot is turned. Stock ignores unknown properties.
// [mod163] 1.63 stored the page as RibbonData/UserSetting2 (Item0..7: target = packed ribbon id, topValue / bottomValue).
// While the project has none of our modAtDest properties, that page is read from there (ModUnits.h from163, atvel.c read_page)
// and nothing is written; the first edit on our page copies all 8 slots into our properties. UserSetting2 is never written.
// 1.63 builds up to 177 ran the pressure from TOP to BOTTOM (atvel.c AV_BTFIX, fixed in 178 = 1.63.3): we follow the page's labels.
#pragma once
#include "../AppContext.h"
#include "../midi/MidiHub.h"
#include "ModCore.h"
#include "ModUnits.h"

namespace mod
{
inline juce::ValueTree ribbon (ProjectInfo* p) { return p != nullptr ? p->tree.getChildWithName ("RibbonData") : juce::ValueTree(); }

// [atfeel] the project's AT RELEASE (ms, RibbonData modAtRelease; missing = 60 ms, 1.63's glide) and a slot's own
// (modAtRelease0..7; 0 / missing = PAGE). Snapped to the page's choices (atfeel::relMsOf).
inline int pageReleaseMs (const juce::ValueTree& r)
{
    return atfeel::relMsOf (atfeel::relIndexOf (r.isValid() ? (int) r.getProperty ("modAtRelease", atfeel::kRelDefaultMs) : atfeel::kRelDefaultMs));
}
inline int slotReleaseMs (const juce::ValueTree& r, int i)           // 0 = PAGE
{
    const int v = r.isValid() ? (int) r.getProperty ("modAtRelease" + juce::String (i), 0) : 0;
    return v > 0 ? atfeel::relMsOf (atfeel::relIndexOf (v)) : 0;
}

// ---- one slot of the page ----
struct SlotIds
{
    juce::Identifier d[kAtSlots], b[kAtSlots], t[kAtSlots], r[kAtSlots], u[kAtSlots], item[kAtSlots], user2 { "UserSetting2" }, target { "target" }, top { "topValue" }, bottom { "bottomValue" };
    SlotIds() { for (int i = 0; i < kAtSlots; ++i) { const juce::String n (i); d[i] = "modAtDest" + n; b[i] = "modAtBottom" + n; t[i] = "modAtTop" + n; r[i] = "modAtRelease" + n; u[i] = "modAtUnits" + n; item[i] = "Item" + n; } }
};
inline const SlotIds& slotIds() { static const SlotIds ids; return ids; }
// b, t = BOTTOM / TOP in the parameter's own units (as shown); nb, nt = the same 0..1 over its range (what the engine uses)
struct SlotData { int dest = None, b = 0, t = 0; float nb = 0, nt = 1; bool own = false; };
inline bool pageIsOurs (const juce::ValueTree& r) { for (const auto& d : slotIds().d) if (r.hasProperty (d)) return true; return false; }
inline SlotData readSlot (const juce::ValueTree& r, int i, bool ours)
{
    SlotData s;
    const auto& ids = slotIds();
    if (! r.isValid() || i < 0 || i >= kAtSlots) return s;
    int lo, hi;
    if (ours)
    {
        const int dest = (int) r.getProperty (ids.d[i], 0);
        if (dest == None || kindOf (dest) == KNone || kindOf (dest) == KMidi) return s;
        s.dest = dest;
        s.own = (int) r.getProperty (ids.u[i], 0) == 1;
        if (s.own) munits::ownRange (dest, lo, hi); else atRange (dest, lo, hi);
        s.b = (int) r.getProperty (ids.b[i], lo); s.t = (int) r.getProperty (ids.t[i], hi);
        s.nb = juce::jlimit (0.0f, 1.0f, (float) (s.b - lo) / (float) (hi - lo));
        s.nt = juce::jlimit (0.0f, 1.0f, (float) (s.t - lo) / (float) (hi - lo));
        if (s.own) { s.b = juce::jlimit (lo, hi, s.b); s.t = juce::jlimit (lo, hi, s.t); return s; }
    }
    else
    {   // [mod163]
        const auto it = r.getChildWithName (ids.user2).getChildWithName (ids.item[i]);
        if (! it.isValid()) return s;
        const auto m = munits::from163 ((int) it.getProperty (ids.target, 255));
        const Kind k = kindOf (m.dest);
        if (m.dest == None || k == KNone || k == KMidi) return s;           // LFO, SEQUENCE, MIDI rows: 1.63 had no effect either
        s.dest = m.dest;
        munits::ownRange (m.dest, lo, hi);
        auto norm = [&] (const juce::Identifier& id)
        {
            const double v = (double) it.getProperty (id);
            if (! std::isfinite (v)) return 0.0f;
            if (m.norm || m.added) return (float) juce::jlimit (0.0, 1.0, m.norm ? v : v / 99.0);
            return juce::jlimit (0.0f, 1.0f, ((float) v - (float) lo) / (float) juce::jmax (1, hi - lo));
        };
        s.nb = norm (ids.bottom); s.nt = norm (ids.top);
    }
    munits::ownRange (s.dest, lo, hi);
    s.b = munits::fromNorm (s.nb, lo, hi); s.t = munits::fromNorm (s.nt, lo, hi);
    return s;
}
inline void writeSlot (juce::ValueTree r, int i, int dest, int bottom, int top)    // own units; dest None = DELETE
{
    const auto& ids = slotIds();
    r.setProperty (ids.d[i], dest, nullptr);
    if (dest == None)
    {   // [atfeel] DELETE clears the slot's RELEASE too
        for (auto* id : { &ids.b[i], &ids.t[i], &ids.u[i], &ids.r[i] }) r.removeProperty (*id, nullptr);
        return;
    }
    r.setProperty (ids.b[i], bottom, nullptr); r.setProperty (ids.t[i], top, nullptr); r.setProperty (ids.u[i], 1, nullptr);
}
// before the first edit: a page read from the 1.63 mod's UserSetting2 becomes ours, all 8 slots
inline void adoptPage (juce::ValueTree r)
{
    if (! r.isValid() || pageIsOurs (r)) return;
    if (r.getChildWithName (slotIds().user2).isValid())
        for (int i = 0; i < kAtSlots; ++i) { const auto s = readSlot (r, i, false); writeSlot (r, i, s.dest, s.b, s.t); }
}

// the page from the tree -> engine table
inline AtTable readAtTable (ProjectInfo* p)
{
    AtTable t;
    auto r = ribbon (p);
    if (! r.isValid()) return t;
    const int pageMs = pageReleaseMs (r);                            // [atfeel]
    for (auto& s : t.s) s.rel = atfeel::relSec (pageMs);
    const bool ours = pageIsOurs (r);
    for (int i = 0; i < kAtSlots; ++i)
    {
        const auto d = readSlot (r, i, ours);
        if (d.dest == None) continue;
        auto& s = t.s[t.n++];
        s.dest = d.dest; s.nb = d.nb; s.nt = d.nt;
        const int own = (int) r.getProperty (slotIds().r[i], 0);     // [atfeel] 0 / missing = PAGE
        if (own > 0) s.rel = atfeel::relSec (atfeel::relMsOf (atfeel::relIndexOf (own)));
    }
    return t;
}

// [pushat] a pad held on Push (AppHost keeps the list): its track, the note it plays (NOTES; -1 = a track pad: the track's own
// notes, as an SP-16 pad) and its pressure on the SP-16 pads' scale 0..1023
struct PushAt { int track = -1, note = -1, value = 0; };
constexpr int kPushAts = 16;
// [atpoly] the MIDI keys each pad holds now (PadModes::padKeys: SCALE / DRUM MAP pads, CHORDS pads), as passed to
// MidiHub::liveNote; n 0 = the pad plays no key of its own
struct PadKeys { int track[16] {}; int n[16] {}; uint8_t k[16][12] {}; };

class AtUi
{
public:
    // [pushat] a Push pad struck: as an SP-16 pad's strike (AMP ENVELOPE rows take the pressure at the hit); the next poll goes on
    // with the pad's pressure
    void strike (AppContext& app, int t, int value) { if (t < 0 || t > 15) return; last[t] = pressure01 (app.settings, value); app.engine.modBus().setPressure (t, last[t]); }
    float shown (int t) const { return last[t & 15]; }              // [pushat] what the track gets now, 0..1 (after AT feel)
    int raw (int t) const { return rawNow[t & 15]; }                // the strongest held pad before it, 0..1023
    // [pads audit] the pressure stock reports while a pad is held: the shaped value 0..1023 (after the unit's calibration
    // and PAD THRESHOLD / SENSITIVITY / CURVE, src/padsense.h), with 1.63's anti-jitter dead zone 16 (1.63 at_level)
    // [atfeel] + the machine-wide AT feel (UTILITY > PROJECT > AFTERTOUCH SETTING: AT THRESHOLD / SENSITIVITY / CURVE,
    // ModCore.h atfeel); the defaults are 1.63's formula bit for bit
    static atfeel::Feel feelOf (const MachineSettings& m) { atfeel::Feel f; f.sens = m.atSens; f.curve = m.atCurve; f.thrIdx = m.atThreshold; f.atkIdx = m.atAttack; return f; }
    static float pressure01 (const MachineSettings& m, int value) { return feelOf (m).pressure (value); }

    // every panel frame; padDown[i] = pad i is held; padTrack[i] = the track pad i plays in the current pad mode
    // (-1 none; nullptr = pad i plays track i). [merge] several pads on one track (SLICE / SCALE): the strongest wins.
    void poll (AppContext& app, const panel_state_t& ps, const bool* padDown, const int* padTrack = nullptr, uint32_t gen = 0,
               const PushAt* push = nullptr, int nPush = 0, const PadKeys* keys = nullptr)
    {
        auto& bus = app.engine.modBus();
        // [optui] gen (PadModes::treeChanges, 0 = not known): the tree is read again only when it moved
        if ((++frames % 10 == 0 && (gen == 0 || gen != lastGen || app.settings.atAttack != lastAttack)) || app.project != lastProject)      // 50 ms: the page -> bus
        {
            lastProject = app.project; lastGen = gen; lastAttack = app.settings.atAttack;
            AtTable t = readAtTable (app.project);
            t.atkTau = atfeel::atkTauOf (app.settings.atAttack);    // [atfeel] machine-wide AT ATTACK
            if (std::memcmp (&t, &posted, sizeof t) != 0) { posted = t; bus.postAt (t); }
            pageRelMs = pageReleaseMs (ribbon (app.project));         // [atfeel] MIDI out RELEASE
        }
        if (frames % 200 == 0)                                     // 1 s: LFO PROB / MUTE activity (audio thread)
            if (const uint32_t b = bus.blockedSteps(); b != lastBlocked)
            {
                logLine ("LFO gate: " + juce::String ((int) (b - lastBlocked)) + " step(s) blocked (PROB / MUTE)");
                lastBlocked = b;
            }
        const atfeel::Feel feel = feelOf (app.settings);
        const double now = app.nowSec();                            // [atfeel] MIDI out follower time step
        dt = lastPoll > 0.0 ? (float) juce::jlimit (0.0, 0.05, now - lastPoll) : 0.005f;
        lastPoll = now;
        float press[16] {};
        bool held[16] {};
        for (auto& x : rawNow) x = 0;
        for (int i = 0; i < 16; ++i)
        {
            const int t = padTrack != nullptr ? padTrack[i] : i;
            if (t < 0 || t >= 16 || ! padDown[i]) continue;
            held[t] = true;
            press[t] = std::max (press[t], feel.pressure (ps.pad_value[i]));              // [pads audit] shaped, [atfeel]
            rawNow[t] = std::max (rawNow[t], (int) ps.pad_value[i]);
        }
        // [pushat] Push's pads on the same rule: the strongest held pad of a track counts. A NOTES pad of a MIDI track in POLY sends on
        // its own note instead (noteOut below), so it leaves the track's other notes alone
        for (int k = 0; k < nPush; ++k)
        {
            const auto& q = push[k];
            if (q.track < 0 || q.track > 15) continue;
            rawNow[q.track] = std::max (rawNow[q.track], q.value);
            if (q.note >= 0 && noteKey (app, q.track, q.note) >= 0) continue;
            held[q.track] = true;
            press[q.track] = std::max (press[q.track], feel.pressure (q.value));
        }
        polyKeys (app, ps, padDown, keys, feel);                    // [atpoly] before the tracks: the sender knows whose keys they are
        noteOut (app, push, nPush, feel);
        for (int t = 0; t < 16; ++t)
        {
            const float p = press[t];
            const bool sil = app.midi != nullptr && app.midi->silent (t);  // [atout] a mute / unmute during a steady hold
            const bool flip = sil != wasSilent[t];
            wasSilent[t] = sil;
            if (std::abs (p - last[t]) < 0.5f / 127.0f)
            {
                if (follow[t].moving || flip) midiPressure (app, t, held[t], p);   // [atfeel] a MIDI ease still running
                continue;
            }
            if ((p > 0.0f) != (last[t] > 0.0f) || p >= 1.0f)
                logLine ("AT track " + juce::String (t + 1) + " pressure " + juce::String ((int) std::lround (p * 127.0f)));
            bus.setPressure (t, p);                                // sample tracks (the bus checks AT DEST)
            last[t] = p;
            midiPressure (app, t, held[t], p);
        }
    }

private:
    float last[16] {};
    int rawNow[16] {};                                              // [pushat]
    // [pushat] POLY of a NOTES pad: the key it really sounds (channel << 8 | note after TRANSPOSE / MASTER KEY), -1 = not a MIDI
    // track in POLY with AFTER TOUCH ACTIVE, or its notes go through MIDI FX (then all of the track's sounding notes follow, as
    // with an SP-16 pad: the sender's note book knows them)
    static juce::ValueTree trackNode (AppContext& app, int t) { return app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t)); }
    static int noteKey (AppContext& app, int t, int note)
    {
        if (app.midi == nullptr || app.project == nullptr || ! app.midi->link.tracks[t].isMidi.load()) return -1;
        const auto td = trackNode (app, t);
        if ((int) td.getChildWithName ("LfoData").getProperty ("atDepth", 0) != 1) return -1;
        if (! (bool) (int) td.getChildWithName ("MidiTrackData").getChildWithName ("MidiCc1Data").getProperty ("afterTouchActive", 0)) return -1;
        return app.midi->liveKey (t, note);
    }
    struct NoteAt { int track = -1, note = -1, key = -1, sent = -1; atfeel::MidiFollow follow; };
    NoteAt notes[kPushAts];
    void noteOut (AppContext& app, const PushAt* push, int n, const atfeel::Feel& feel)
    {
        for (int k = 0; k < n; ++k)
        {   // a pad pressed since: a place for it
            if (push[k].note < 0 || push[k].track < 0) continue;
            const int key = noteKey (app, push[k].track, push[k].note);
            if (key < 0) continue;
            NoteAt* to = nullptr;
            for (auto& a : notes) if (a.track == push[k].track && a.note == push[k].note) to = &a;
            for (auto& a : notes) if (to == nullptr && a.track < 0) to = &a;
            if (to == nullptr) continue;
            if (to->track < 0) { *to = {}; to->track = push[k].track; to->note = push[k].note; }
            to->key = key;
        }
        for (auto& a : notes)
        {
            if (a.track < 0) continue;
            if (app.midi == nullptr || app.project == nullptr) { a = {}; continue; }
            bool on = false; int v = 0;
            for (int k = 0; k < n; ++k) if (push[k].track == a.track && push[k].note == a.note) { on = true; v = std::max (v, push[k].value); }
            const bool sil = app.midi->silent (a.track);
            if (sil && a.sent < 0) { a = {}; continue; }
            const int rest = juce::jlimit (0, 127, (int) trackNode (app, a.track).getChildWithName ("MidiTrackData").getChildWithName ("MidiCc1Data").getProperty ("afterTouchValue", 0));
            const int out = a.follow.step (on && ! sil, on && ! sil ? feel.pressure (v) : 0.0f, rest, dt, atfeel::atkMsOf (app.settings.atAttack), pageRelMs);
            if (out != a.sent && ! (a.sent < 0 && out == rest))
            {
                const uint8_t m[3] { (uint8_t) (0xA0 | (a.key >> 8)), (uint8_t) (a.key & 0x7f), (uint8_t) out };
                app.midi->link.out.uiSend (m, 3);
                a.sent = out;
            }
            if ((! on || sil) && ! a.follow.moving) a = {};        // back at the rest value: the place is free
        }
    }
    atfeel::MidiFollow follow[16];                                  // [atfeel] MIDI out ATTACK / RELEASE
    float dt = 0.005f;
    double lastPoll = 0.0;
    int pageRelMs = atfeel::kRelDefaultMs;
    int sent[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    int frames = 0;
    bool wasSilent[16] {};                                          // [atout]
    bool polyHeld[16] {};                                           // [atout] the sender holds a poly value of the track
    uint32_t lastBlocked = 0;
    ProjectInfo* lastProject = nullptr;
    uint32_t lastGen = 0; int lastAttack = -1;                     // [optui] poll
    AtTable posted;

    // [atpoly] a held SCALE pad's own pressure on its keys. sent -1 = held, nothing sent yet (still inside the dead zone)
    struct PolyPad { int track = -1, n = 0, sent = -1; uint8_t out[12] {}, ch = 0; bool up = false; atfeel::MidiFollow f; };
    PolyPad polyPad[16];
    static bool polyOn (AppContext& app, int t)
    {
        if (t < 0 || t > 15 || ! app.midi->link.tracks[t].isMidi.load() || app.midi->notesViaEngine (t)) return false;
        auto td = app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t));
        return (int) td.getChildWithName ("LfoData").getProperty ("atDepth", 0) == 1
            && (bool) (int) td.getChildWithName ("MidiTrackData").getChildWithName ("MidiCc1Data").getProperty ("afterTouchActive", 0);
    }
    static int restOf (AppContext& app, int t)
    {
        return juce::jlimit (0, 127, (int) app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t))
                                         .getChildWithName ("MidiTrackData").getChildWithName ("MidiCc1Data").getProperty ("afterTouchValue", 0));
    }
    // pad i's keys get v (mode as OutCore::uiPolyKey); a key another held pad plays too keeps the stronger value
    void polySend (AppContext& app, int i, int v, int mode)
    {
        auto& me = polyPad[i];
        for (int k = 0; k < me.n; ++k)
        {
            int val = v, m = mode;
            for (int o = 0; o < 16; ++o)
            {
                const auto& x = polyPad[o];
                if (o == i || x.track != me.track || x.up || x.ch != me.ch) continue;
                for (int j = 0; j < x.n; ++j)
                    if (x.out[j] == me.out[k]) { if (mode != 0) { val = x.sent; m = x.sent < 0 ? 3 : 0; } else val = juce::jmax (val, x.sent); break; }
            }
            app.midi->link.out.uiPolyKey (me.track, me.ch, me.out[k], juce::jmax (0, val), m);
        }
    }
    void polyKeys (AppContext& app, const panel_state_t& ps, const bool* padDown, const PadKeys* keys, const atfeel::Feel& feel)
    {
        if (app.midi == nullptr || app.project == nullptr) return;
        for (int i = 0; i < 16; ++i)
        {
            auto& pp = polyPad[i];
            const bool has = keys != nullptr && padDown[i] && keys->n[i] > 0;
            if (! has && pp.track < 0) continue;
            if (pp.track >= 0 && ! polyOn (app, pp.track)) { polySend (app, i, 0, 2); pp = {}; }    // AT MODE / ACTIVE switched off: forget
            uint8_t out[12]; int n = 0, ch = -1;
            const int t = has ? keys->track[i] : -1;
            if (has && polyOn (app, t) && ! app.midi->silent (t))
                for (int k = 0; k < keys->n[i] && n < 12; ++k)
                {
                    int c = -1;
                    const int o = app.midi->liveKeyOut (t, keys->k[i][k], c);
                    if (o >= 0 && c >= 0 && (ch < 0 || c == ch)) { out[n++] = (uint8_t) o; ch = c; }
                }
            if (n > 0 && (pp.track != t || pp.up || pp.n != n || pp.ch != ch || std::memcmp (pp.out, out, (size_t) n) != 0))
            {   // a new press (or other keys): what it held before ends on the rest value
                if (pp.track >= 0) polySend (app, i, restOf (app, pp.track), pp.sent < 0 ? 2 : 1);
                pp = {}; pp.track = t; pp.n = n; pp.ch = (uint8_t) ch; std::memcpy (pp.out, out, (size_t) n);
                polySend (app, i, 0, 3);
            }
            if (pp.track < 0) continue;
            pp.up = n == 0;                                         // let go (or the track was muted)
            const float p = pp.up ? 0.0f : feel.pressure (ps.pad_value[i]);
            const int rest = restOf (app, pp.track);
            const int v = pp.f.step (! pp.up, p, rest, dt, atfeel::atkMsOf (app.settings.atAttack), pageRelMs);
            const bool done = pp.up && ! pp.f.moving;
            if (done) { polySend (app, i, rest, pp.sent < 0 ? 2 : 1); pp = {}; continue; }
            if (v == pp.sent || (pp.sent < 0 && p <= 0.0f)) continue;
            pp.sent = v;
            polySend (app, i, v, 0);
        }
    }

    void midiPressure (AppContext& app, int t, bool held, float p)
    {
        if (app.midi == nullptr || app.project == nullptr || ! app.midi->link.tracks[t].isMidi.load()) return;
        auto td = app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t));
        const auto cc = td.getChildWithName ("MidiTrackData").getChildWithName ("MidiCc1Data");
        const bool poly = (int) td.getChildWithName ("LfoData").getProperty ("atDepth", 0) == 1;
        if (polyHeld[t] && ! poly) { app.midi->link.out.uiPolyTrack (t, 0, 0, 2); polyHeld[t] = false; }   // [atout] forget
        if (! (bool) (int) cc.getProperty ("afterTouchActive", 0))
        {
            if (polyHeld[t]) { app.midi->link.out.uiPolyTrack (t, 0, 0, 2); polyHeld[t] = false; }       // [atout]
            sent[t] = -1; follow[t] = {}; return;
        }
        // [atout] MIDI MIXER MUTE / SOLO out: no pressure (as no notes); a hold under way eases back to the rest value once
        if (app.midi->silent (t)) { if (sent[t] < 0) return; held = false; p = 0.0f; }
        const int rest = juce::jlimit (0, 127, (int) cc.getProperty ("afterTouchValue", 0));
        // [atfeel] defaults: round (p x 127) while pressed, the rest value at once (1.63); longer ATTACK / RELEASE ease
        const int v = follow[t].step (held, p, rest, dt, atfeel::atkMsOf (app.settings.atAttack), pageRelMs);
        if (v == sent[t]) return;
        sent[t] = v;
        const int ch = app.midi->trackChannel (t);
        if (ch < 0) return;
        if (! poly)
        {
            const uint8_t m[2] { (uint8_t) (0xD0 | ch), (uint8_t) v };
            app.midi->link.out.uiSend (m, 2);
            if ((v == rest || v == 127) && ! follow[t].moving) logLine ("AT out track " + juce::String (t + 1) + " channel pressure " + juce::String (v));
            return;
        }
        // [atout] POLY: on the notes the track really sounds (the sender's note book: after MIDI FX PITCH / ARP, SCALE /
        // DRUM MAP pad notes, step-locked notes), was: note1 + chord intervals (wrong keys after PITCH or in SCALE mode);
        // the rest value also reaches the notes pressured last when they have ended (pad up before the ease)
        app.midi->link.out.uiPolyTrack (t, ch, v, v == rest ? 1 : 0);
        polyHeld[t] = v != rest;
        if ((v == rest || v == 127) && ! follow[t].moving) logLine ("AT out track " + juce::String (t + 1) + " poly pressure " + juce::String (v));
    }
};
}
