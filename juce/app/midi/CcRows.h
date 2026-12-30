// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [ccrows] TRACK MENU hub of a MIDI / TORAIZ AS-1 track: the CC pages CC1..CC4 as four rows over stock's CC1 + CC2 tiles
// (ours; stock 1.60 has two tiles CC1 / CC2 with fixed pictures, tt_midi.png / tt_as1.png). Each row: "CCn : <summary>"
// + the ACTIVE count ("3/6"), dimmed while the page's MidiBypassFlg is set.
// Summary: the first ACTIVE parameter's dock label (the same text the page's dock shows: PITCH BEND / AFTER TOUCH, the
// guide name, the AS-1 short name, "CC #n"); with nothing ACTIVE the track's INSTRUMENT (midi.guide device) when this
// page has guide parameters on it, else empty (drawn "OFF": nothing is sent from that page).
// Reads stored properties only (no guide file parsing, no folder scans): cheap enough for every refreshTrackMenu.
#pragma once
#include <JuceHeader.h>
#include "MidiTrack.h"
#include "Guide.h"
#include "../TrackType.h"
extern "C" {
#include "../../../src/trackmenu.h"
}

namespace ccrows
{
// the dock label of CC page `page` (1..4) knob k (0..5); MidiPage::fillView uses it too, so row and dock agree
inline juce::String label (const juce::ValueTree& td, int page, int k)
{
    if (! miditrack::hasCcNo (page, k)) return k == 0 ? "PITCH BEND" : "AFTER TOUCH";
    if (MidiHub::bound (td, page, k))
    {
        const auto key = miditrack::cc (td, page).getProperty ("sp16Param" + juce::String (k + 1) + "Guide").toString().toStdString();
        const auto tab = key.find ('\t');
        return juce::String::fromUTF8 (guide::upper (tab == std::string::npos ? key : key.substr (tab + 1)).c_str());
    }
    const int no = miditrack::ccNo (td, page, k);
    const auto s = ttype::of (td) == ttype::As1 ? miditrack::as1Short (no) : juce::String();
    return s.isNotEmpty() ? s : "CC #" + juce::String (no);
}

// the track's INSTRUMENT shown name: the device file's stem ("Moog/Sub 37.csv" -> "Sub 37"), "" none
inline juce::String instrument (const juce::ValueTree& td)
{
    const auto rel = miditrack::data (td).getProperty ("sp16Guide").toString();
    if (rel.isEmpty()) return {};
    auto f = rel.fromLastOccurrenceOf ("/", false, false);
    if (f.endsWithIgnoreCase (".csv")) f = f.dropLastCharacters (4);
    return f;
}

struct Row { juce::String text; int active = 0; bool bypass = false; };

inline Row row (const juce::ValueTree& td, int page)
{
    Row r;
    const auto c = miditrack::cc (td, page);
    int first = -1;
    bool anyBound = false;
    for (int k = 0; k < 6; ++k)
    {
        if ((int) c.getProperty (miditrack::activeProp (page, k), 0) != 0) { ++r.active; if (first < 0) first = k; }
        anyBound = anyBound || MidiHub::bound (td, page, k);
    }
    r.bypass = (int) c.getProperty ("MidiBypassFlg", 0) != 0;
    if (first >= 0) r.text = label (td, page, first);
    else if (anyBound) r.text = instrument (td);
    return r;
}

// the hub model's CC rows (UI thread, from tracks::refreshTrackMenu)
inline void fill (trackmenu_model_t& m, const juce::ValueTree& td)
{
    for (int pg = 1; pg <= 4; ++pg)
    {
        const auto r = row (td, pg);
        guide::copyUtf8 (m.cc_text[pg - 1], (int) sizeof m.cc_text[pg - 1], r.text.toStdString());
        m.cc_active[pg - 1] = r.active;
        m.cc_bypass[pg - 1] = r.bypass ? 1 : 0;
    }
}
}
