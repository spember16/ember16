// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [synthpick] The SYNTH button on a MIDI track's TRACK MENU (user 2026-12-07 / 12-08: "add that select button for the
// MIDI synth ... click the button, type in their synth, and it will auto update all of the features on that page").
// Picking a synth (a midi.guide CSV, GuideLib.h) sets the track's guide and fills its CC slots with the synth's most
// useful parameters: filter cutoff / resonance first, then envelope amounts, envelope times, LFO, oscillators, glide /
// drive, effects, the rest in the file's order. Slots: CC1 PARAMETER3..6 (1 / 2 = PITCH BEND / AFTER TOUCH, not CCs),
// CC2..CC4 PARAMETER1..6 = 22. Default: only empty slots (not bound to a guide parameter and not ACTIVE) are filled, so
// slots set by hand stay; replaceAll (SHIFT + pick): every slot. Filled slots are ACTIVE at the parameter's default.
// Plain C++ on the ValueTree (tools/synthpick_test runs it on the Mac).
#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <string>
#include <vector>
#include "Guide.h"
#include "MidiTrack.h"

namespace synthpick
{
inline std::string lower (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; }
inline bool has (const std::string& s, const char* w) { return s.find (w) != std::string::npos; }

// messages that are not sound parameters (bank, sustain pedal, data entry / NRPN addressing, channel mode)
inline bool excluded (const guide::Param& p)
{
    const auto n = lower (p.name);
    if (has (n, "bank select") || has (n, "program") || has (n, "all notes") || has (n, "all sound") || has (n, "reset all")
        || has (n, "local control") || has (n, "omni") || has (n, "damper") || has (n, "sustain pedal") || has (n, "hold pedal")
        || has (n, "data entry") || has (n, "nrpn") || has (n, "rpn")) return true;
    if (p.bind.kind == guide::Cc7 || p.bind.kind == guide::Cc14)
    {
        const int c = p.bind.a;
        if (c == 0 || c == 32 || c == 6 || c == 38 || c == 64 || (c >= 96 && c <= 101) || c >= 120) return true;
    }
    return false;
}

// higher = more useful on the knobs
inline int score (const guide::Param& p)
{
    const auto n = lower (p.name), s = lower (p.section), ns = s + " " + n;
    const bool filt = has (ns, "filter") || has (ns, "vcf") || has (ns, "lpf");
    if (has (n, "cutoff") || has (n, "brightness") || (filt && (has (n, "freq") || has (n, "frequency")))) return 100;
    if (has (n, "resonance") || has (n, "emphasis") || has (n, "reso") || (filt && n == "q")) return 95;
    if ((has (ns, "env") || has (ns, "eg") || has (n, "contour")) && (has (n, "amount") || has (n, "depth") || has (n, "int"))) return 90;
    if (has (n, "attack") || has (n, "decay") || has (n, "release") || (has (n, "sustain") && ! has (n, "pedal"))) return filt ? 82 : 80;
    if (has (ns, "lfo") && (has (n, "rate") || has (n, "speed") || has (n, "depth") || has (n, "amount") || has (n, "freq"))) return 70;
    if (has (n, "mod wheel") || has (n, "modulation")) return 62;
    if (has (ns, "osc") || has (n, "wave") || has (n, "shape") || has (n, "detune") || has (n, "pulse width") || has (n, "pw")
        || has (n, "mix") || has (n, "sub") || has (n, "noise")) return 60;
    if (has (n, "glide") || has (n, "portamento") || has (n, "drive") || has (n, "distortion") || has (n, "overdrive")) return 50;
    if (has (ns, "delay") || has (ns, "reverb") || has (ns, "chorus") || has (ns, "fx") || has (ns, "effect")) return 40;
    if (has (n, "volume") || has (n, "pan") || has (n, "expression")) return 20;   // the MIXER sends these already
    return 30;
}

// the parameters in fill order (stable: file order within a score)
inline std::vector<const guide::Param*> ranked (const guide::Guide& g)
{
    std::vector<const guide::Param*> v;
    for (const auto& p : g.params) if (p.bind.valid() && ! excluded (p)) v.push_back (&p);
    std::stable_sort (v.begin(), v.end(), [] (const guide::Param* a, const guide::Param* b) { return score (*a) > score (*b); });
    return v;
}

struct Slot { int page, k; };
inline std::vector<Slot> slots()
{
    std::vector<Slot> s;
    for (int k = 2; k < 6; ++k) s.push_back ({ 1, k });
    for (int page = 2; page <= 4; ++page) for (int k = 0; k < 6; ++k) s.push_back ({ page, k });
    return s;                                                         // 22
}
inline juce::String slotProp (int k, const char* what) { return "sp16Param" + juce::String (k + 1) + what; }
inline bool isEmpty (const juce::ValueTree& td, Slot s)
{
    const auto c = miditrack::cc (td, s.page);
    return ! c.isValid() || (c.getProperty (slotProp (s.k, "Guide")).toString().isEmpty()
                             && ! (bool) (int) c.getProperty (miditrack::activeProp (s.page, s.k), 0));
}
// a guide parameter onto a slot (as the CC list's pick: our binding + name; stock's CC number = the CC for CC kinds)
inline void bind (juce::ValueTree td, Slot s, const guide::Param& p)
{
    auto c = miditrack::ccMake (td, s.page);
    c.setProperty (slotProp (s.k, "Guide"), juce::String::fromUTF8 (p.key().c_str()), nullptr);
    c.setProperty (slotProp (s.k, "Bind"), juce::String (p.bind.text()), nullptr);
    if (p.bind.kind == guide::Cc7 || p.bind.kind == guide::Cc14) c.setProperty (miditrack::ccNoProp (s.k), (int) p.bind.a, nullptr);
    miditrack::setValue (td, s.page, s.k, p.bind.def);
    c.setProperty (miditrack::activeProp (s.page, s.k), 1, nullptr);
}
inline void clear (juce::ValueTree td, Slot s)
{
    auto c = miditrack::ccMake (td, s.page);
    for (auto* w : { "Guide", "Bind", "Value" }) c.removeProperty (slotProp (s.k, w), nullptr);
    c.setProperty (miditrack::activeProp (s.page, s.k), 0, nullptr);
}

// the track's guide + its slots; returns how many slots were filled
inline int apply (juce::ValueTree td, const juce::String& rel, const guide::Guide* g, bool replaceAll)
{
    auto d = td.getOrCreateChildWithName ("MidiTrackData", nullptr);
    if (rel.isEmpty()) d.removeProperty ("sp16Guide", nullptr); else d.setProperty ("sp16Guide", rel, nullptr);
    if (g == nullptr) return 0;
    const auto all = slots();
    if (replaceAll) for (auto s : all) clear (td, s);
    std::vector<std::string> used;                                    // parameters already on a slot (kept ones too)
    for (auto s : all)
        if (! isEmpty (td, s)) used.push_back (miditrack::cc (td, s.page).getProperty (slotProp (s.k, "Guide")).toString().toStdString());
    const auto order = ranked (*g);
    size_t next = 0;
    int filled = 0;
    for (auto s : all)
    {
        if (! isEmpty (td, s)) continue;
        while (next < order.size() && std::find (used.begin(), used.end(), order[next]->key()) != used.end()) ++next;
        if (next >= order.size()) break;
        bind (td, s, *order[next]);
        used.push_back (order[next]->key());
        ++next; ++filled;
    }
    return filled;
}
}
