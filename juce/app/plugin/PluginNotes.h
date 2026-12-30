// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [plugnotes] PLUGIN track notes, UI side (docs/PLUGINS.md section 2b): NOTE THRU (where a plug-in's own output notes
// go live), CAPTURE (a plug-in's own output notes written into the track's pattern as note steps, REC rules) and PLUGIN
// SEQ OFF (switch a plug-in's internal sequencer off by a generic parameter convention). UI thread only.
//
// Storage (shared standard: stock never reads it, the re-save sidecar keeps it): TrackData sp16xPluginThru = "" (OFF),
// "T<n>" (track n, 1-based), "M<n>" (MIDI OUT channel n); sp16xPluginCh = the track's CHANNEL 1..16 (= CLAP channel
// 0..15; none = 1) for the notes played into the plug-in. CAPTURE is live (like REC), never saved.
#pragma once
#include <JuceHeader.h>
#include "../AppContext.h"
#include "../TrackType.h"
#include "../Engine.h"
#include "../Sequencer.h"
#include "../midi/MidiHub.h"
#include "../midi/NoteRoute.h"                   // [multitrack]
#include "../Log.h"
#include "PluginRack.h"

namespace plugnotes
{
constexpr const char* kThruProp = "sp16xPluginThru";
constexpr const char* kChProp = "sp16xPluginCh";

inline juce::ValueTree trackTree (AppContext& app, int t)
{
    if (app.project == nullptr) return {};
    return app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t & 15));
}

// ---- NOTE THRU ---------------------------------------------------------------------------------------------------
// target: -1 OFF, 0..15 track, 16..31 MIDI OUT channel 1..16
inline int thruOf (const juce::ValueTree& td)
{
    const auto s = td.getProperty (kThruProp).toString();
    if (s.length() < 2) return -1;
    const int n = s.substring (1).getIntValue();
    if (s[0] == 'T' && n >= 1 && n <= 16) return n - 1;
    if (s[0] == 'M' && n >= 1 && n <= 16) return 15 + n;
    return -1;
}
inline juce::String thruProp (int target)
{
    if (target >= 0 && target < 16) return "T" + juce::String (target + 1);
    if (target >= 16 && target < 32) return "M" + juce::String (target - 15);
    return {};
}
inline juce::String thruName (int target)
{
    if (target >= 0 && target < 16) return "TRACK " + juce::String (target + 1);
    if (target >= 16 && target < 32) return "MIDI OUT CH." + juce::String (target - 15);
    return "OFF";
}
// a track that can take thru notes: MIDI / AS-1 / PLUGIN
inline bool thruTarget (AppContext& app, int t) { return ttype::playsNotes (ttype::of (trackTree (app, t))); }

// ---- CHANNEL (level 1): 1..16 ---------------------------------------------------------------------------------------
inline int channelOf (const juce::ValueTree& td) { return juce::jlimit (1, 16, (int) td.getProperty (kChProp, 1)); }

// ---- [multitrack] NOTES TO: the graph of NOTE THRU + route edges of the current scene (midi/NoteRoute.h) ----------
inline noteroute::Graph graph (AppContext& app)
{
    if (app.project == nullptr) return {};
    return noteroute::fromScene (app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)));
}

// every track's PLUGIN flag (MIDI note path), NOTE THRU and CHANNEL into the MIDI link / engine (TrackShared pushTrackTypes)
// [multitrack] + the NOTES TO routes (TrackOut::route; dead = stored but its target cannot take notes or it closes a loop)
inline void push (AppContext& app)
{
    for (int t = 0; t < 16; ++t)
    {
        const auto td = trackTree (app, t);
        const bool pl = ttype::isPluginLike (ttype::of (td));          // [instruments] + INSTRUMENT
        if (app.midi != nullptr) app.midi->link.tracks[t].plug.store (pl);
        int to = pl ? thruOf (td) : -1;
        if (to >= 0 && to < 16 && (to == t || ! thruTarget (app, to))) to = -1;   // no longer a note track: OFF (kept saved)
        app.engine.setPluginThru (t, to);
        app.engine.setPluginChannel (t, pl ? channelOf (td) - 1 : 0);
    }
    if (app.midi == nullptr) return;
    const auto g = graph (app);
    uint32_t rm = 0;
    for (int t = 0; t < 16; ++t)
    {
        const int rv = noteroute::packed (g, t);
        if (rv >= 0) rm |= 1u << t;
        app.midi->link.tracks[t].route.store ((int16_t) rv);
    }
    app.midi->link.cfg.routedMask.store (rm);
    app.midi->pushNoteMask();                                           // [bugfix] PLUGIN flags changed: per-key note-offs
}

// ---- [multitrack] NOTES TO, the UI side ----------------------------------------------------------------------------
inline noteroute::Route routeOf (AppContext& app, int t) { return ttype::of (trackTree (app, t)) == ttype::Midi ? noteroute::of (trackTree (app, t)) : noteroute::Route {}; }
inline bool routeLive (AppContext& app, int t) { return graph (app).live (t & 15); }
inline void setRoute (AppContext& app, int t, noteroute::Route r)
{
    auto td = trackTree (app, t);
    if (! td.isValid()) return;
    if (! r.valid()) td.removeProperty (noteroute::kProp, nullptr); else td.setProperty (noteroute::kProp, noteroute::format (r), nullptr);
    push (app);
    logLine ("NOTES TO: track " + juce::String (t + 1) + (r.valid() ? " -> track " + juce::String (r.track + 1) + " CH." + juce::String (r.ch + 1)
                                                         : juce::String (" -> MIDI OUT")) + (r.valid() && ! routeLive (app, t) ? " (dead)" : ""));
}
// the parts routed into PLUGIN track a, by channel: lowest track number first (CAPTURE SPLIT, the PARTS line)
inline int partOf (const noteroute::Graph& g, int a, int ch)
{
    for (int t = 0; t < 16; ++t) if (g.live (t) && g.route[t].track == a && g.route[t].ch == ch) return t;
    return -1;
}
// SWAP of tracks a and b in one scene (TRACK SETTING): every route that named a names b and the reverse (the routes are
// stored on the swapped scene's tracks, so only that scene); NOTE THRU T<n> the same
inline void swapRoutes (juce::ValueTree scene, int a, int b)
{
    for (int t = 0; t < 16; ++t)
    {
        auto td = scene.getChildWithName ("TrackData" + juce::String (t));
        auto r = noteroute::of (td);
        if (r.valid() && (r.track == a || r.track == b)) { r.track = r.track == a ? b : a; td.setProperty (noteroute::kProp, noteroute::format (r), nullptr); }
        const int to = thruOf (td);
        if (to >= 0 && to < 16 && (to == a || to == b)) td.setProperty (kThruProp, thruProp (to == a ? b : a), nullptr);
    }
}
inline void setChannel (AppContext& app, int t, int ch)              // 1..16; 1 = no property (old projects unchanged)
{
    auto td = trackTree (app, t);
    if (! td.isValid()) return;
    if (ch <= 1) td.removeProperty (kChProp, nullptr); else td.setProperty (kChProp, juce::jlimit (1, 16, ch), nullptr);
    app.engine.clearPlayPart (t);                                       // [instpads] CHANNEL by hand wins over the screen's part
    push (app);
    logLine ("PLUGIN: track " + juce::String (t + 1) + " CHANNEL " + juce::String (channelOf (td)));
}
inline void setThru (AppContext& app, int t, int target)
{
    auto td = trackTree (app, t);
    if (! td.isValid()) return;
    if (target < 0) td.removeProperty (kThruProp, nullptr); else td.setProperty (kThruProp, thruProp (target), nullptr);
    push (app);
    logLine ("PLUGIN: track " + juce::String (t + 1) + " NOTE THRU " + thruName (target));
}

// ---- PLUGIN SEQ OFF ----------------------------------------------------------------------------------------------
// The convention (docs/PLUGIN_GUIDELINES.md): a plug-in with an internal sequencer exposes a stepped 0 / 1 parameter
// named "Internal Sequencer" (1 = on); "Seq Run", "Sequencer Run", "Internal Seq" are accepted too. -1 = none.
inline juce::String normName (const std::string& s)
{
    juce::String r;
    for (auto ch : juce::String (s).toLowerCase()) if (juce::CharacterFunctions::isLetterOrDigit (ch)) r << juce::String::charToString (ch);
    return r;
}
inline int seqParam (const plug::Instance* in)
{
    if (in == nullptr) return -1;
    const auto& ps = in->paramList();
    for (size_t i = 0; i < ps.size(); ++i)
    {
        const auto n = normName (ps[i].name);
        const bool named = n == "internalsequencer" || n == "internalseq" || n == "seqrun" || n == "sequencerrun";
        if (named && ps[i].max - ps[i].min >= 0.5 && ps[i].max - ps[i].min <= 1.0 + 1e-9) return (int) i;
    }
    return -1;
}
inline bool seqRunning (plug::Instance* in)
{
    const int i = seqParam (in);
    if (i < 0) return false;
    const auto& p = in->paramList()[(size_t) i];
    return in->value (p.id) > p.min + 0.5 * (p.max - p.min);
}
// true = switched off (the parameter exists)
inline bool seqOff (plug::Instance* in)
{
    const int i = seqParam (in);
    if (i < 0) return false;
    const auto p = in->paramList()[(size_t) i];
    in->setValue (p.id, p.min);
    logLine ("PLUGIN: " + juce::String (in->info().name) + " internal sequencer OFF (" + juce::String (p.name) + ")");
    return true;
}

// ---- CAPTURE -----------------------------------------------------------------------------------------------------
// Modes per track: OFF, ON (until switched off), 1 / 2 / 4 BARS (from the bar of the first captured note, then off).
// Writes only while REC is armed and the sequencer plays (the MIDI IN REC rules): placed by Sequencer::placeAt
// (QUANTIZE as for live hits, OFF = nearest step + OFFSET), velocity kept, length from its note-off (quarter steps),
// overdub (a note on a step that has notes joins its chord, up to 4). Echoes of the notes we send in never get here
// (ClapHost echo guard).
struct Capture
{
    static constexpr int kModes = 5;
    static const char* modeName (int m) { static const char* n[kModes] = { "OFF", "ON", "1 BAR", "2 BARS", "4 BARS" }; return n[juce::jlimit (0, kModes - 1, m)]; }
    static int modeBars (int m) { return m == 2 ? 1 : m == 3 ? 2 : m == 4 ? 4 : 0; }

    int mode[16] {};
    // [multitrack] CAPTURE TO: 0 THIS TRACK (each note on this PLUGIN track, its channel as a CH lock), 1 SPLIT BY CH (a
    // note on channel c goes to the MIDI track that routes to (this track, c) with NOTES TO, lowest track number first, as
    // a stock MIDI note step; a channel with no part: this track, as THIS TRACK). Live, like CAPTURE (never saved).
    static constexpr int kToModes = 2;
    static const char* toName (int m) { return m == 1 ? "SPLIT BY CH" : "THIS TRACK"; }
    int to[16] {};
    int splitDest[16][16];                  // [multitrack] this capture: channel -> the track it wrote to + 1 (0 = none)
    // the status line: "SPLIT: CH2>T2 CH3>T3 CH9>T1" (channels the current / last capture wrote), "" = none
    juce::String splitStatus (int t) const
    {
        juce::String r;
        for (int c = 0; c < 16; ++c) if (const int d = splitDest[t & 15][c]; d > 0) r << " CH" << (c + 1) << ">T" << d;
        return r.isEmpty() ? r : "SPLIT:" + r;
    }
    Capture() { std::memset (splitDest, 0, sizeof splitDest); }
    bool offerSeqOff[16] {};                // a capture ended: offer PLUGIN SEQ OFF (the page reads + clears it)
    int written[16] {};                     // notes written by the current capture
    void setMode (AppContext& app, int t, int m)
    {
        t &= 15;
        const int was = mode[t];
        if (was != 0 && m == 0) finish (app, t, false);
        mode[t] = juce::jlimit (0, kModes - 1, m);
        if (mode[t] != 0) { written[t] = 0; undoTaken[t] = false; offerSeqOff[t] = false; std::memset (splitDest[t], 0, sizeof splitDest[t]); }
        winStart[t] = -1.0;
        pushMask (app);
        logLine ("PLUGIN: track " + juce::String (t + 1) + " CAPTURE " + modeName (mode[t]));
    }
    void pushMask (AppContext& app)
    {
        uint32_t m = 0;
        for (int t = 0; t < 16; ++t) if (mode[t] != 0) m |= 1u << t;
        app.engine.setCaptureTracks (m);
    }
    // UI tick: the engine's output notes -> steps. Returns true when something was written (repaint).
    bool tick (AppContext& app)
    {
        bool wrote = false;
        Engine::CapNote c;
        auto* sq = app.seq;
        const bool rec = sq != nullptr && sq->isRecording() && app.engine.isPlaying();
        while (app.engine.popCapture (c))
        {
            const int t = c.track & 15;
            if (mode[t] == 0) continue;
            if (! rec || c.pos < 0.0) { for (auto& h : held[t]) h.on = false; continue; }
            const int hk = (c.ch & 15) * 128 + (c.key & 127);                  // [plugnotes] per channel
            if (const int bars = modeBars (mode[t]); bars > 0)
            {
                if (winStart[t] < 0.0 && c.on) winStart[t] = std::floor (c.mono / 16.0) * 16.0;
                if (winStart[t] >= 0.0 && c.mono >= winStart[t] + bars * 16.0)
                {
                    finish (app, t, true, winStart[t] + bars * 16.0);
                    wrote = true;
                    continue;
                }
            }
            auto& h = held[t][hk];
            if (c.on)
            {
                if (h.on) wrote |= write (app, t, hk, h, c.mono);              // retrigger: the last one ends here
                h = { true, c.pos, c.mono, c.vel16 };
            }
            else if (h.on) { wrote |= write (app, t, hk, h, c.mono); h.on = false; }
        }
        const double now = lastMono (app);
        for (int t = 0; t < 16; ++t)
        {
            if (mode[t] == 0) continue;
            if (! rec) { flushHeld (app, t, now); continue; }
            if (const int bars = modeBars (mode[t]); bars > 0 && winStart[t] >= 0.0 && now >= winStart[t] + bars * 16.0)
            { finish (app, t, true, winStart[t] + bars * 16.0); wrote = true; }   // the window is over (no note needed)
        }
        return wrote;
    }
    int capturedCount (int t) const { return written[t & 15]; }

private:
    struct Held { bool on = false; double pos = -1.0, mono = 0.0; uint16_t vel16 = 0; };
    Held held[16][16 * 128];                                                // [plugnotes] [track][channel * 128 + key]
    double winStart[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    bool undoTaken[16] {};
    static double lastMono (AppContext& app) { double p = 0.0, m = 0.0; app.engine.positions (p, m); return m; }
    bool write (AppContext& app, int t, int hk, const Held& h, double endMono)
    {
        auto* sq = app.seq;
        if (sq == nullptr || h.pos < 0.0) return false;
        if (! undoTaken[t]) { sq->captureUndoPoint(); undoTaken[t] = true; }   // one REC undo: the whole pattern, every track
        const int lenQ = juce::jlimit (1, 4095, (int) std::lround (juce::jmax (0.0, endMono - h.mono) * 4.0));
        if (to[t] == 1)                                                     // [multitrack] SPLIT BY CH: the part's MIDI track
            if (const int b = partOf (graph (app), t, hk >> 7); b >= 0)
            {
                int boff = 0;
                const int bs = sq->placeAt (b, h.pos, boff);                // B's own loop / grid / QUANTIZE
                sq->captureMidiNote (b, bs, boff, (uint8_t) (hk & 127), juce::jlimit (1, 127, (int) std::lround (juce::jmax (1, (int) h.vel16) / 65535.0 * 127.0)), lenQ);
                splitDest[t][hk >> 7] = b + 1;
                ++written[t];
                return true;
            }
        if (to[t] == 1) splitDest[t][hk >> 7] = t + 1;                       // no part on that channel: this track
        int off = 0;
        const int s = sq->placeAt (t, h.pos, off);
        // QUANTIZE OFF on the pattern grid: what OFFSET units cannot hold (1/48 step) goes into FINE (1/16 of a unit)
        int fine = 0;
        if (sq->quantPerBeat() <= 0 && ! sq->trackOwnGrid (t))
        {
            const double len = juce::jmax (1, sq->patternLength());
            double d = h.pos - s;
            d -= std::round (d / len) * len;
            const double unit16 = seq::kOffsetBeats * 4.0;                  // an OFFSET unit in 16ths
            fine = juce::jlimit (-8, 7, (int) std::lround ((d / unit16 - off) * 16.0));
        }
        sq->captureNote (t, s, off, fine, (uint8_t) (hk & 127), juce::jmax (1, (int) h.vel16) / 65535.0, hk >> 7, lenQ);
        ++written[t];
        return true;
    }
    void flushHeld (AppContext& app, int t, double endMono)
    {
        for (int k = 0; k < 16 * 128; ++k) if (held[t][k].on) { write (app, t, k, held[t][k], endMono); held[t][k].on = false; }
    }
    void finish (AppContext& app, int t, bool auto_, double endMono = -1.0)
    {
        flushHeld (app, t, endMono >= 0.0 ? endMono : lastMono (app));
        if (written[t] > 0) offerSeqOff[t] = true;
        if (auto_)
        {
            mode[t] = 0; winStart[t] = -1.0;
            pushMask (app);
            logLine ("PLUGIN: track " + juce::String (t + 1) + " CAPTURE done (" + juce::String (written[t]) + " notes)");
        }
    }
};
inline Capture& capture() { static Capture c; return c; }
}
