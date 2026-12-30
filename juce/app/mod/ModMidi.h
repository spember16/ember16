// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [modmidi] MOD MATRIX destinations of a MIDI / TORAIZ AS-1 track (user 2026-12-21): the track's CC page slots (PITCH
// BEND, AFTER TOUCH, CC1 PARAMETER 3..6, CC2..CC4 PARAMETER 1..6 = mod::midiSlotDest ids 1020..1085) that have
// something assigned (an unassigned slot is not offered and sends nothing). Named after what the slot sends: the MIDI
// guide's parameter name when one is bound ("FILTER CUTOFF"), else the CC ("CC 74", long "MIDI CC1 > CC 74 (Brightness)").
// The sample-track list (mod::destList (0)) stays as it is for SAMPLE tracks; THRU / PLUGIN tracks have no MOD table.
// UI thread (names read the project tree; slot words come from the hub: midi::TrackOut::slot).
#pragma once
#include <JuceHeader.h>
#include "ModDest.h"
#include "../midi/MidiCore.h"
#include "../midi/CcNames.h"

namespace modmidi
{
// NONE + every assigned slot, in page order (PITCH BEND, AFTER TOUCH, CC1 P3.., CC2.., CC3.., CC4..)
inline int dests (const uint32_t* words, int* ids, int cap)
{
    int n = 0;
    if (n < cap) ids[n++] = mod::None;
    for (int j = 0; j < midi::kSlots && n < cap; ++j)
        if ((words[j] & 7u) != midi::SlotNone) ids[n++] = mod::midiSlotDest (j);
    return n;
}
inline juce::String guideName (const juce::ValueTree& track, int j)
{
    if (j < 2) return {};
    const int pg = mod::midiSlotPage (j), k = mod::midiSlotParam (j);
    const auto c = track.getChildWithName ("MidiTrackData").getChildWithName (midi::ccNodeName (pg));
    const auto key = c.getProperty ("sp16Param" + juce::String (k + 1) + "Guide").toString();
    return key.isNotEmpty() ? key.fromFirstOccurrenceOf ("\t", false, false).toUpperCase() : juce::String();
}
// what the slot sends, short ("CC 74", "PITCH BEND") or long ("CC 74 (Brightness)")
inline juce::String wireName (uint32_t w, bool longForm)
{
    const int a = (int) (w >> 4 & 0x7f), b = (int) (w >> 11 & 0x7f);
    switch (w & 7u)
    {
        case midi::SlotCc7:
        {
            if (! longForm) return "CC " + juce::String (a);
            char nm[64]; midinames::label (false, a, nm, sizeof nm);           // "MIDI CC #74 (Brightness)"
            return juce::String (nm).replace ("MIDI CC #", "CC ");
        }
        case midi::SlotCc14: return "CC " + juce::String (a) + "/" + juce::String (b);
        case midi::SlotNrpn: return "NRPN " + juce::String (a) + ":" + juce::String (b);
        case midi::SlotBend: return "PITCH BEND";
        case midi::SlotPressure: return "AFTER TOUCH";
        default: return "NOT ASSIGNED";
    }
}
// the destination's name on this track: short (dock / table, CAPS) or long ("MIDI CC1 > FILTER CUTOFF")
inline juce::String name (const juce::ValueTree& track, uint32_t w, int id, bool longForm)
{
    const int j = mod::midiSlotOf (id);
    if (j < 0) return {};
    const juce::String g = guideName (track, j);
    const juce::String what = g.isNotEmpty() ? g : wireName (w, longForm);
    if (! longForm) return what.toUpperCase();
    const juce::String sec = j == 0 || j == 1 ? juce::String ("MIDI CC1") : "MIDI CC" + juce::String (mod::midiSlotPage (j));
    return sec + " > " + what;
}
}
