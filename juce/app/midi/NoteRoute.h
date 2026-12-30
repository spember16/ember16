// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [multitrack] NOTES TO (docs/PLUGIN_MULTITRACK_DESIGN.md): a MIDI track B plays one part of a multi-part plug-in on
// PLUGIN track A, on a channel. Storage (shared standard: our property, stock never reads it, the re-save sidecar keeps
// it): B's TrackData sp16xNoteRoute = "" / none (MIDI OUT, stock) or "T<a>C<c>" (track a 1..16, channel c 1..16). Per
// scene, like every TrackData property. B's steps stay stock MIDI-track steps; B's stock MIDI OUT channel is untouched.
//
// The graph rule (loops): a NOTE THRU edge P -> X (PLUGIN track P's own output notes into track X) and a route edge
// B -> A. Every track has at most one edge out (a PLUGIN track has NOTE THRU, a MIDI track a route), so a loop is found
// by walking at most 16 edges. A route on a loop is dead (its notes go nowhere, never to DIN).
#pragma once
#include <JuceHeader.h>
#include "../TrackType.h"

namespace noteroute
{
constexpr const char* kProp = "sp16xNoteRoute";

struct Route { int track = -1, ch = 0; bool valid() const { return track >= 0; } };   // track 0..15, ch 0..15 (CLAP)

inline Route parse (const juce::String& s)
{
    Route r;
    if (! s.startsWithChar ('T')) return r;
    const int c = s.indexOfChar ('C');
    if (c < 2) return r;
    const int a = s.substring (1, c).getIntValue(), ch = s.substring (c + 1).getIntValue();
    if (a < 1 || a > 16 || ch < 1 || ch > 16) return r;
    r.track = a - 1; r.ch = ch - 1;
    return r;
}
inline juce::String format (Route r) { return r.valid() ? "T" + juce::String (r.track + 1) + "C" + juce::String (r.ch + 1) : juce::String(); }
inline Route of (const juce::ValueTree& td) { return parse (td.getProperty (kProp).toString()); }

// the tracks' types as the graph needs them
struct Graph
{
    bool midi[16] {}, plugin[16] {};           // MIDI (not AS-1): may route; PLUGIN: may be a target / have NOTE THRU
    bool chosen[16] {};                        // a PLUGIN track with a plug-in chosen (sp16xPlugin not empty)
    int thru[16];                              // NOTE THRU of a PLUGIN track: 0..15 a track, else -1
    Route route[16];
    Graph() { for (auto& t : thru) t = -1; }
    int next (int t) const
    {
        if (plugin[t]) return thru[t];
        if (midi[t] && route[t].valid()) return route[t].track;
        return -1;
    }
    // does the walk from `from` reach `to` (edges as now, with `t`'s edge replaced by `edge` when t >= 0)?
    bool reaches (int from, int to, int t = -1, int edge = -1) const
    {
        int x = from;
        for (int i = 0; i < 17 && x >= 0; ++i)
        {
            if (x == to) return true;
            x = x == t ? edge : next (x);
        }
        return false;
    }
    // a route B -> a would close a loop
    bool routeLoops (int b, int a) const { return a >= 0 && reaches (a, b, b, a); }
    // NOTE THRU P -> x would close a loop
    bool thruLoops (int p, int x) const { return x >= 0 && x < 16 && reaches (x, p, p, x); }
    // the route of B can play: a MIDI track routed to a PLUGIN track with a plug-in, not itself, not on a loop
    bool live (int b) const
    {
        const auto r = route[b];
        return midi[b] && r.valid() && r.track != b && plugin[r.track] && chosen[r.track] && ! reaches (r.track, b);
    }
};

// the graph of one scene's tracks (SceneData node): types, NOTE THRU (sp16xPluginThru "T<n>"), routes
inline Graph fromScene (const juce::ValueTree& scene)
{
    Graph g;
    for (int t = 0; t < 16; ++t)
    {
        const auto td = scene.getChildWithName ("TrackData" + juce::String (t));
        const auto ty = ttype::of (td);
        g.midi[t] = ty == ttype::Midi;                                   // AS-1 tracks: no NOTES TO
        g.plugin[t] = ttype::isPluginLike (ty);                          // [instruments] + INSTRUMENT
        if (g.plugin[t])
        {
            g.chosen[t] = td.getProperty (ty == ttype::Instrument ? ttype::kEngineProp : ttype::kPluginProp).toString().isNotEmpty();
            const auto s = td.getProperty ("sp16xPluginThru").toString();
            const int n = s.startsWithChar ('T') ? s.substring (1).getIntValue() : 0;
            g.thru[t] = n >= 1 && n <= 16 && n - 1 != t ? n - 1 : -1;
        }
        if (g.midi[t]) g.route[t] = of (td);
    }
    return g;
}
constexpr int kDead = 0x100;                                             // = midi::TrackOut::kRouteDead
// what TrackOut::route holds for track t: -1 none (MIDI OUT), a * 16 + c, + kDead when it cannot play
inline int packed (const Graph& g, int t)
{
    if (! g.midi[t] || ! g.route[t].valid()) return -1;
    return g.route[t].track * 16 + g.route[t].ch + (g.live (t) ? 0 : kDead);
}

// the label of a route as the HOME tile / hub strip show it: "T1 CH.2"
inline juce::String label (Route r) { return r.valid() ? "T" + juce::String (r.track + 1) + " CH." + juce::String (r.ch + 1) : juce::String(); }
}
