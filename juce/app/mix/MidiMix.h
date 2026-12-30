// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midimixer] MIDI MIXER (user 2026-11-30, OPTIMIZATION_NOTES "QUEUED" + "MIDI MIXER meter"): on a MIDI / TORAIZ AS-1
// track the TRACK MENU MIXER tile dock and the track's MIXER strip drive the external instrument by CC:
//   VOLUME 0..127 -> CC 7, PAN L64..R63 -> CC 10 (C = 64), SEND 0..127 -> CC 91 (reverb send)
// The three CC numbers are per track (SHIFT + knob 1-3; OFF = that knob sends nothing; defaults 7 / 10 / 91).
// Storage (ours; stock 1.60 ignores the node and drops it on its own save, the re-save sidecar Resave.h restores it):
//   SceneDataN/TrackDataM/Sp16MidiMix  vol, pan, send (absent = not set: shown "--", never sent), ccVol, ccPan,
//   ccSend (absent = the default, -1 = OFF)
// Per scene like every TrackData value (stock's MIDI CC pages too), so a scene change recalls them; scene copy, track
// copy / SWAP and .scn export copy whole TrackData nodes and carry it. Not the stock volume / pan / sendAmount: those feed
// the voice snapshot and the send bus (a TRACK TYPE change back to SAMPLE would inherit the synth's levels).
// A value is sent only once it was set (turned) in that scene: an old project or a fresh MIDI track sends nothing at
// load (Elektron's "--" rule), so no synth gets CC 7 = 100 it never asked for.
// Sending: the values are mirrored into midi::TrackOut (mixCc / mixVal); the audio thread sends on change, every 4th
// block (OutCore::mixTick): knob turns (rate-limited, only changes), scene changes (the new scene's values that differ),
// project load (mixGen: everything set goes out again), a channel change. UI thread only here.
#pragma once
#include <JuceHeader.h>
#include "../midi/MidiCore.h"
#include "../midi/GuideLib.h"

namespace midimix
{
constexpr const char* kNode = "Sp16MidiMix";
inline const char* valueProp (int k) { static const char* n[3] = { "vol", "pan", "send" }; return n[k < 0 ? 0 : k > 2 ? 2 : k]; }
inline const char* ccProp (int k) { static const char* n[3] = { "ccVol", "ccPan", "ccSend" }; return n[k < 0 ? 0 : k > 2 ? 2 : k]; }
inline int defaultCc (int k) { return k == 0 ? 7 : k == 1 ? 10 : 91; }
inline int defaultValue (int k) { return k == 0 ? 100 : 0; }                 // shown while not set (the knob starts here)
inline int clampValue (int k, int v) { return k == 1 ? juce::jlimit (-64, 63, v) : juce::jlimit (0, 127, v); }
inline int wire (int k, int v) { return k == 1 ? juce::jlimit (0, 127, v + 64) : juce::jlimit (0, 127, v); }   // PAN C = 64

inline juce::ValueTree node (const juce::ValueTree& td) { return td.getChildWithName (kNode); }
inline bool isSet (const juce::ValueTree& td, int k) { return node (td).hasProperty (valueProp (k)); }
inline int value (const juce::ValueTree& td, int k) { return clampValue (k, (int) node (td).getProperty (valueProp (k), defaultValue (k))); }
inline int cc (const juce::ValueTree& td, int k) { const int c = (int) node (td).getProperty (ccProp (k), defaultCc (k)); return c < 0 ? -1 : juce::jlimit (0, 127, c); }

inline void writeValue (juce::ValueTree td, int k, int v)
{
    if (! td.isValid()) return;
    td.getOrCreateChildWithName (kNode, nullptr).setProperty (valueProp (k), clampValue (k, v), nullptr);
}
inline void writeCc (juce::ValueTree td, int k, int c)
{
    if (! td.isValid()) return;
    auto n = td.getOrCreateChildWithName (kNode, nullptr);
    c = c < 0 ? -1 : juce::jlimit (0, 127, c);
    if (c == defaultCc (k)) n.removeProperty (ccProp (k), nullptr); else n.setProperty (ccProp (k), c, nullptr);
    if (n.getNumProperties() == 0) td.removeChild (n, nullptr);
}
// the knob's CC step: OFF, 0 .. 127 (one per detent, clamped)
inline int stepCc (int c, int d) { return juce::jlimit (-1, 127, (c < 0 ? -1 : c) + (d > 0 ? 1 : d < 0 ? -1 : 0)); }

// the audio thread's copy of one track (project load, scene change, every edit)
inline void push (midi::TrackOut& o, const juce::ValueTree& td)
{
    for (int k = 0; k < 3; ++k)
    {
        o.mixCc[k].store ((int16_t) cc (td, k), std::memory_order_relaxed);
        o.mixVal[k].store ((int16_t) (isSet (td, k) ? wire (k, value (td, k)) : -1), std::memory_order_relaxed);
    }
}

// value text: VOLUME / SEND "100", PAN "C" / "L12" / "R5"; not set "--"; CC OFF "OFF"
inline void valueText (const juce::ValueTree& td, int k, char* out, int cap)
{
    if (cc (td, k) < 0) { std::snprintf (out, (size_t) cap, "OFF"); return; }
    if (! isSet (td, k)) { std::snprintf (out, (size_t) cap, "--"); return; }
    const int v = value (td, k);
    if (k == 1 && v == 0) std::snprintf (out, (size_t) cap, "C");
    else if (k == 1) std::snprintf (out, (size_t) cap, "%c%d", v < 0 ? 'L' : 'R', std::abs (v));
    else std::snprintf (out, (size_t) cap, "%d", v);
}
inline float gaugePos (const juce::ValueTree& td, int k) { const int v = value (td, k); return k == 1 ? 0.5f + v / 128.0f : v / 127.0f; }
// SHIFT layer value text: "CC 7", "OFF"
inline void ccText (const juce::ValueTree& td, int k, char* out, int cap)
{
    const int c = cc (td, k);
    if (c < 0) std::snprintf (out, (size_t) cap, "OFF"); else std::snprintf (out, (size_t) cap, "CC %d", c);
}

// The knob's label: the track's INSTRUMENT guide name of that CC (a 7-bit or 14-bit CC row, the first in the file),
// else "CC n" when the CC is not the knob's default, else "" (= stock's VOLUME / PAN / SEND AMOUNT picture).
// [midimixer] the guide is parsed once and cached by GuideLib (same as the CC pages).
inline juce::String label (const juce::ValueTree& td, int k)
{
    const int c = cc (td, k);
    if (c < 0) return {};
    if (const auto* g = guide::of (td))
        for (const auto& p : g->params)
            if ((p.bind.kind == guide::Cc7 || p.bind.kind == guide::Cc14) && p.bind.a == c)
                return juce::String::fromUTF8 (guide::upper (p.name).c_str());
    if (c != defaultCc (k)) return "CC " + juce::String (c);
    return {};
}
}
