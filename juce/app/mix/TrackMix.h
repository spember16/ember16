// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixtile] One track's mixer values, shared by the MIXER page (MixerPage.h), OUTPUT SETTING (OutputPage.h) and the
// TRACK MENU MIXER tile's dock (TmMixerPage.h): the same tree properties, value ranges, engine pushes (so the same
// laws / ramps: Voice.h volumeGain + pan, the engine's send / mute ramps) and the same step locks. One source of truth
// = the project tree + ProjectInfo::tracks (VOLUME / PAN) - the pages read from there, never from each other.
//   VOLUME 0..127   TrackData volume  + ProjectInfo::tracks[t].volume -> Engine::trackChanged
//   PAN   -64..64   TrackData pan     + ProjectInfo::tracks[t].pan    -> Engine::trackChanged
//   SEND  0..127    SendData sendAmount (mixtree::setSendAmount -> bus)
//   PRE / POST      SendData sp16SendMode (ours, mixtree::setSendPost)
//   OUT ASSIGN      RoutingData > TrackRoutingDataN assignableOutCh "AssignToNull" .. "AssignTo8" [testerfix]
//   MUTE / SOLO     TrackData muteSetting / soloSetting -> tracks::pushMuteSolo (as the MUTE pad mode, PadModes.h)
// ints; played by Voice.h applyStepLocks (stock audio measured in the emulator 2026-11-26, tools/voice_test [fxstock2]).
// A MIDI / AS-1 track's words 0xd..0xf are its CC1 PARAMETER3..5 locks: no mixer locks there (THRU: no steps either).
// No undo (tracks::undo() is nullptr, as the MIXER page); SAVE writes the tree as for the MIXER page. UI thread only.
#pragma once
#include "MixTree.h"
#include "MidiMix.h"                                   // [midimixer]
#include "../pages/TrackShared.h"
#include "../motion/MotionRec.h"                             // [motionrec]

namespace trackmix
{
constexpr int kLockId0 = 0xd;                          // + 0 VOLUME, 1 PAN, 2 SEND AMOUNT
// [midimixer] a MIDI / AS-1 track: VOLUME / PAN / SEND are its MIDI MIXER CC values (mix/MidiMix.h), not audio
inline bool isMidi (AppContext& app, int t) { return ttype::isMidiFamily (ttype::of (tracks::track (app, t))); }
inline int volume (AppContext& app, int t)
{
    if (isMidi (app, t)) return midimix::value (tracks::track (app, t), 0);                 // [midimixer]
    return app.project != nullptr ? app.project->tracks[t & 15].volume : 100;
}
inline int pan (AppContext& app, int t)
{
    if (isMidi (app, t)) return midimix::value (tracks::track (app, t), 1);                 // [midimixer]
    return app.project != nullptr ? app.project->tracks[t & 15].pan : 0;
}
inline int send (AppContext& app, int t)
{
    if (isMidi (app, t)) return midimix::value (tracks::track (app, t), 2);                 // [midimixer]
    return (int) tracks::track (app, t).getChildWithName ("SendData").getProperty ("sendAmount", 0);
}
inline int value (AppContext& app, int t, int k) { return k == 0 ? volume (app, t) : k == 1 ? pan (app, t) : send (app, t); }
inline int clampValue (int k, int v) { return k == 1 ? juce::jlimit (-64, 64, v) : juce::jlimit (0, 127, v); }

// [midimixer] MIDI MIXER edits (UI thread): tree + the audio thread's copy (sent there on change, mixTick)
inline void pushMidiMix (AppContext& app, int t)
{
    if (app.midi != nullptr) midimix::push (app.midi->link.tracks[t & 15], tracks::track (app, t));
}
inline bool setMidi (AppContext& app, int t, int k, int v)
{
    auto td = tracks::track (app, t);
    if (! td.isValid()) return false;
    v = midimix::clampValue (k, v);
    if (midimix::isSet (td, k) && v == midimix::value (td, k)) return false;
    midimix::writeValue (td, k, v);
    pushMidiMix (app, t);
    motionrec::touch (app, t, k == 0 ? mod::Volume : k == 1 ? mod::Pan : mod::Send, (float) midimix::wire (k, v));   // [motionrec] wire value
    return true;
}
inline bool stepMidiCc (AppContext& app, int t, int k, int d)
{
    auto td = tracks::track (app, t);
    const int c0 = midimix::cc (td, k), c1 = midimix::stepCc (c0, d);
    if (c1 == c0 || ! td.isValid()) return false;
    midimix::writeCc (td, k, c1);
    pushMidiMix (app, t);
    static const char* nm[3] = { "VOLUME", "PAN", "SEND" };
    logLine ("MIDI MIXER: track " + juce::String ((t & 15) + 1) + " " + nm[k] + " CC " + (c1 < 0 ? juce::String ("OFF") : juce::String (c1)));
    return true;
}

// knobs 1-3 of the MIXER page / the tile dock and the MIXER strip drags: k 0 VOLUME, 1 PAN, 2 SEND AMOUNT. Returns
// false when nothing changed.
inline bool set (AppContext& app, int t, int k, int v)
{
    auto* p = app.project;
    if (p == nullptr) return false;
    if (isMidi (app, t)) return setMidi (app, t, k, v);                          // [midimixer]
    auto td = tracks::track (app, t);
    v = clampValue (k, v);
    if (v == value (app, t, k)) return false;
    if (k == 0) { p->tracks[t].volume = v; td.setProperty ("volume", v, nullptr); }
    else if (k == 1) { p->tracks[t].pan = v; td.setProperty ("pan", v, nullptr); }
    if (k < 2) app.engine.trackChanged (t);                   // the voice snapshot follows
    else mixtree::setSendAmount (app, t, v);                  // tree + engine
    motionrec::touch (app, t, k == 0 ? mod::Volume : k == 1 ? mod::Pan : mod::Send, (float) v);   // [motionrec]
    return true;
}

// OUT ASSIGN (OutputPage): [testerfix] stock keeps it per scene in RoutingData > TrackRoutingDataN assignableOutCh as a
// string of its enum (AssignToNull, AssignTo12, 34, 56, 78, AssignTo1 .. 8 = our 0..12) and the mode in RoutingData
// the emulator, 2026-11-30: stock loads AssignTo34 and shows 3-4). Before, ours read / wrote SendData sendChannel (an
// int stock leaves at 0) and wrote "Assign" for 8ch: stock projects' assignments never loaded. The list a knob steps
// through depends on the ASSIGN MODE (M+6ch: -- 3-4 5-6 7-8 3 .. 8; 8ch: 1-2 .. 8)
inline const char* const* assignNames() { static const char* n[13] = { "--", "1-2", "3-4", "5-6", "7-8", "1", "2", "3", "4", "5", "6", "7", "8" }; return n; }
inline const char* const* assignIds()
{
    static const char* n[13] = { "AssignToNull", "AssignTo12", "AssignTo34", "AssignTo56", "AssignTo78", "AssignTo1", "AssignTo2",
                                 "AssignTo3", "AssignTo4", "AssignTo5", "AssignTo6", "AssignTo7", "AssignTo8" };
    return n;
}
inline int assignFromId (const juce::String& s) { for (int i = 0; i < 13; ++i) if (s == assignIds()[i]) return i; return 0; }
inline bool eightCh (AppContext& app) { return tracks::routing (app).getProperty ("assignMode", "Master").toString() == "4Assign"; }
inline juce::ValueTree assignNode (AppContext& app, int t, bool create = false)
{
    auto rd = tracks::routing (app);
    auto n = rd.getChildWithName ("TrackRoutingData" + juce::String (t & 15));
    if (! n.isValid() && create && rd.isValid())
    {
        n = juce::ValueTree ("TrackRoutingData" + juce::String (t & 15));
        n.setProperty ("assignableOutCh", "AssignToNull", nullptr);
        rd.appendChild (n, nullptr);
    }
    return n;
}
inline int assign (AppContext& app, int t) { return assignFromId (assignNode (app, t).getProperty ("assignableOutCh", "AssignToNull").toString()); }
inline void pushOutputs (AppContext& app);              // [testerfix] below: the routes -> engine
inline void setAssign (AppContext& app, int t, int v)
{
    if (auto n = assignNode (app, t, true); n.isValid()) n.setProperty ("assignableOutCh", assignIds()[juce::jlimit (0, 12, v)], nullptr);
    pushOutputs (app);
}
inline const std::vector<int>& assignList (AppContext& app)
{
    static const std::vector<int> m6 { 0, 2, 3, 4, 7, 8, 9, 10, 11, 12 }, c8 { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
    return eightCh (app) ? c8 : m6;
}
// one entry per detent (stock); returns the new value or -1 when it did not move
inline int stepAssign (AppContext& app, int t, int d)
{
    if (isMidi (app, t)) return -1;                                               // [midimixer] no audio: no OUT ASSIGN
    const auto& l = assignList (app);
    int i = 0;
    for (int k = 0; k < (int) l.size(); ++k) if (l[(size_t) k] == assign (app, t)) i = k;
    const int ni = juce::jlimit (0, (int) l.size() - 1, i + (d > 0 ? 1 : -1));
    if (ni == i || d == 0) return -1;
    setAssign (app, t, l[(size_t) ni]);
    return l[(size_t) ni];
}
// [testerfix] ASSIGN MODE as stock (emulator 2026-11-30): to 8ch every "--" becomes 1-2 and HP CUE MASTER becomes 1-2;
// back to M+6ch every 1-2 becomes "--" and HP CUE becomes MASTER (other assignments stay)
inline void setEightCh (AppContext& app, bool on)
{
    auto rd = tracks::routing (app);
    if (! rd.isValid()) return;
    rd.setProperty ("assignMode", on ? "4Assign" : "Master", nullptr);
    for (int t = 0; t < 16; ++t)
    {
        const int a = assign (app, t);
        if (on && a == 0) assignNode (app, t, true).setProperty ("assignableOutCh", assignIds()[1], nullptr);
        if (! on && a == 1) assignNode (app, t, true).setProperty ("assignableOutCh", assignIds()[0], nullptr);
    }
    const auto cue = rd.getProperty ("headphoneOutCh", "CueMaster").toString();
    if (on && (cue == "CueMaster" || cue.isEmpty())) rd.setProperty ("headphoneOutCh", "Cue12", nullptr);
    if (! on && (cue == "Cue12" || cue == "Cue1" || cue == "Cue2")) rd.setProperty ("headphoneOutCh", "CueMaster", nullptr);
    pushOutputs (app);
}
// [testerfix] OUT ASSIGN + HP CUE -> engine (Engine::setOutRoute / setCue). Stock (emulator 2026-11-30, main out):
// M+6ch = the master keeps EVERY track and an assigned track is copied to its output too (track 2 on 3-4 still on MAIN
// at the same level, its send echo too); 8ch = only tracks on 1-2 (or 1 / 2) reach MAIN (track 2 on 3-4: MAIN silent).
// Route codes: -1 = master only; else bits 0..3 = first logical out channel (0..5 = OUT 3..8), bit 4 = stereo pair,
// bit 5 = also on the master (M+6ch), bit 6 = mono into the master L (1) / bit 7 R (2) only (8ch)
inline int outRoute (bool eight, int a)
{
    a = juce::jlimit (0, 12, a);
    if (a == 0 || a == 1) return -1;                                         // -- / 1-2: the master
    if (a == 5 || a == 6) return eight ? (a == 5 ? 0x40 : 0x80) : -1;        // mono 1 / 2 (8ch): main L / R only
    const int code = a <= 4 ? ((a - 2) * 2) | 0x10 : (a - 7);                // 3-4 5-6 7-8 / 3 .. 8
    return code | (eight ? 0 : 0x20);
}
inline int cueSource (const juce::String& cue)                               // -1 master; else as outRoute (no master bit)
{
    static const char* ids[] = { "Cue34", "Cue56", "Cue78", "Cue3", "Cue4", "Cue5", "Cue6", "Cue7", "Cue8" };
    for (int i = 0; i < 9; ++i) if (cue == ids[i]) return i < 3 ? (i * 2) | 0x10 : i - 3;
    return -1;                                                                // CueMaster, Cue12, Cue1, Cue2
}
inline void pushOutputs (AppContext& app)
{
    if (app.project == nullptr) return;
    const bool e = eightCh (app);
    for (int t = 0; t < 16; ++t) app.engine.setOutRoute (t, outRoute (e, assign (app, t)));
    app.engine.setCue (cueSource (tracks::routing (app).getProperty ("headphoneOutCh", "CueMaster").toString()));
}

// MUTE / SOLO: the tree flags (the MUTE pad mode and the MIXER page read the engine bits pushed from them)
inline bool muted (AppContext& app, int t) { if (app.seq != nullptr) app.seq->syncMutes(); return (bool) tracks::track (app, t).getProperty ("muteSetting", false); }   // [patmute] sync first
inline bool soloed (AppContext& app, int t) { return (bool) tracks::track (app, t).getProperty ("soloSetting", false); }
inline void setMuteSolo (AppContext& app, int t, bool mute, bool solo)
{
    if (app.seq != nullptr) app.seq->syncMutes();                              // [patmute]
    auto td = tracks::track (app, t);
    if (! td.isValid()) return;
    td.setProperty ("muteSetting", mute, tracks::undo());
    td.setProperty ("soloSetting", solo, tracks::undo());
    tracks::pushMuteSolo (app);
}
// the tile dock's knob 6: OFF -> MUTE -> SOLO (one per detent, clamped); both on (set elsewhere) counts as MUTE
inline bool stepMuteSolo (AppContext& app, int t, int d)
{
    const int cur = soloed (app, t) && ! muted (app, t) ? 2 : muted (app, t) ? 1 : 0;
    const int nx = juce::jlimit (0, 2, cur + (d > 0 ? 1 : -1));
    if (d == 0 || (nx == cur && ! (muted (app, t) && soloed (app, t)))) return false;
    setMuteSolo (app, t, nx == 1, nx == 2);
    return true;
}

// ---- [midimixer] MIDI / AS-1 track MIXER step locks (own storage: Sequencer mlocks, PatternData sp16appMixLocks):
// held step + knob 1-3 = that step's VOLUME / PAN / SEND CC value, sent at the step (OutCore::mixStep); tap the knob's
// dock cell with the step held = STEP <-> LATCH. Shown in display units (PAN -64..63); stored as the wire value.
inline bool midiLockable (AppContext& app, int t) { return app.seq != nullptr && isMidi (app, t); }
inline int midiLock (AppContext& app, int t, int step, int k, bool* latch = nullptr)        // display value, INT_MIN none
{
    if (! midiLockable (app, t) || step < 0) return INT_MIN;
    const int w = app.seq->mixLock (t, step, k, latch);
    return w < 0 ? INT_MIN : k == 1 ? w - 64 : w;
}
inline int midiLockBits (AppContext& app, int t, int step)
{
    int b = 0;
    for (int k = 0; k < 3; ++k) if (midiLock (app, t, step, k) != INT_MIN) b |= 1 << k;
    return b;
}
inline bool writeMidiLock (AppContext& app, int t, int step, int k, int d, const char* who)
{
    if (! midiLockable (app, t) || step < 0 || d == 0) return false;
    bool latch = false;
    const int l = midiLock (app, t, step, k, &latch);
    const int v = midimix::clampValue (k, (l != INT_MIN ? l : value (app, t, k)) + d);
    app.seq->setMixLock (t, step, k, midimix::wire (k, v), latch);
    app.seq->stepKnobTurned();
    static const char* nm[3] = { "VOLUME", "PAN", "SEND" };
    logLine (juce::String (who) + " track " + juce::String ((t & 15) + 1) + " step " + juce::String (step + 1) + " MIDI MIXER lock " + nm[k] + " " + juce::String (v));
    return true;
}
inline int toggleMidiLatch (AppContext& app, int t, int step, int k)            // the new mode (1 LATCH, 0 STEP), -1 none
{
    bool latch = false;
    const int w = midiLockable (app, t) && step >= 0 ? app.seq->mixLock (t, step, k, &latch) : -1;
    if (w < 0) return -1;
    app.seq->setMixLock (t, step, k, w, ! latch);
    app.seq->stepKnobTurned();
    return latch ? 0 : 1;
}

// ---- step locks (VOLUME / PAN / SEND AMOUNT) ----
inline bool lockable (AppContext& app, int t) { return app.seq != nullptr && app.model.track[t & 15].type == 0; }   // SAMPLE only
// the step whose locks the knobs write: held on the step keys, not with SHIFT (stock's SHIFT + step = copy), -1 none
inline int lockStep (AppContext& app) { return app.seq != nullptr && ! app.held ("shift") ? app.seq->heldStep() : -1; }
inline int32_t lock (AppContext& app, int t, int step, int k)
{
    if (! lockable (app, t) || step < 0) return seq::kNoLock;
    return app.seq->stepParam (t, step, kLockId0 + k);
}
// bits 0..2: the held step's VOLUME / PAN / SEND locks (0 = none / no step held)
inline int lockBits (AppContext& app, int t, int step)
{
    int b = 0;
    for (int k = 0; k < 3; ++k) if (lock (app, t, step, k) != seq::kNoLock) b |= 1 << k;
    return b;
}
// a knob turn with a step held: the step's lock moves from its value (else from the track's); returns the value
inline int writeLock (AppContext& app, int t, int step, int k, int d, const char* who)
{
    if (! lockable (app, t) || step < 0) return value (app, t, k);
    const int32_t l = lock (app, t, step, k);
    const int v = clampValue (k, (l != seq::kNoLock ? (int) l : value (app, t, k)) + d);
    app.seq->setStepParam (t, step, kLockId0 + k, v);
    app.seq->stepKnobTurned();
    static const char* nm[3] = { "VOLUME", "PAN", "SEND AMOUNT" };
    logLine (juce::String (who) + " track " + juce::String (t + 1) + " step " + juce::String (step + 1) + " lock " + nm[k] + " " + juce::String (v));
    return v;
}
}
