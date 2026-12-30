// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [tracktypes] A MIDI / TORAIZ AS-1 track's own settings (stock TrackData > MidiTrackData) and what goes out when they
// change. UI thread. Out through MidiHub (link.out.uiSend on the track's MIDI OUT channel).
//
// Stock 1.60 storage, confirmed in a stock save (emulator 2026-11-26, tt.prj):
//   MidiNoteData  note1 0..127 (shown C5 = 60), velocity 1..127, length (shown length / 4: 4 = "1", 5 = "1.25"),
//                 note2..note4 (semitones from note1, 0 = OFF, shown "+1")
//   MidiCc1Data   pitchBendValue -8192..8191, afterTouchValue, param3..6Value, param3..6CcNo, pitchBendActive /
//                 afterTouchActive / param3..6Active (0 / 1, the full page's ACTIVE buttons), MidiBypassFlg
//   MidiCc2Data   param1..6Value / CcNo / Active
//   MidiOtherData bankselmsb, banksellsb, programchange (BANK SELECT / PROGRAM CHANGE popups, OK)
//   MidiModeData  midimode -1 / 0 MIDI / 1 AS-1
// Defaults (stock save): MIDI CC1 3..6 = CC 7, 1, 2, 10, CC2 1..6 = CC 71..76, values 0; TORAIZ AS-1 CC1 3..6 = CC 70,
// 71, 78, 79 = 64, 127, 64, 127, CC2 1..6 = CC 47, 54, 50, 51, 52, 53 = 64, 64, 0, 0, 0, 0, ACTIVE all off.
// moment a value changes and the parameter is ACTIVE. [mod163] Switching ACTIVE on sends the value too: the switch itself is a
// changed nothing here (its guide states it as part of its aftertouch). BANK / PROGRAM on OK (sendBankProgram).
#pragma once
#include <JuceHeader.h>
#include "MidiHub.h"
#include "../TrackType.h"

namespace miditrack
{
inline juce::ValueTree data (const juce::ValueTree& td) { return td.getChildWithName ("MidiTrackData"); }
inline juce::ValueTree note (const juce::ValueTree& td) { return data (td).getChildWithName ("MidiNoteData"); }
inline juce::ValueTree cc (const juce::ValueTree& td, int page) { return data (td).getChildWithName (midi::ccNodeName (page)); }   // [midicc34] 1..4
inline juce::ValueTree ccMake (juce::ValueTree td, int page)                                       // [midicc34]
{
    return td.getOrCreateChildWithName ("MidiTrackData", nullptr).getOrCreateChildWithName (midi::ccNodeName (page), nullptr);
}
inline int ccNo (const juce::ValueTree& td, int page, int k) { return MidiHub::ccNo (td, page, k); }       // [midicc34] with defaults
inline juce::ValueTree other (const juce::ValueTree& td) { return data (td).getChildWithName ("MidiOtherData"); }

// CC page param k (0..5) property names. CC1 k 0 / 1 = PITCH BEND / AFTER TOUCH (no CC number).
inline juce::String valueProp (int page, int k)
{
    if (page == 1 && k == 0) return "pitchBendValue";
    if (page == 1 && k == 1) return "afterTouchValue";
    return "param" + juce::String (k + 1) + "Value";
}
inline juce::String activeProp (int page, int k)
{
    if (page == 1 && k == 0) return "pitchBendActive";
    if (page == 1 && k == 1) return "afterTouchActive";
    return "param" + juce::String (k + 1) + "Active";
}
inline juce::String ccNoProp (int k) { return "param" + juce::String (k + 1) + "CcNo"; }
inline bool hasCcNo (int page, int k) { return ! (page == 1 && k < 2); }
inline void range (int page, int k, int& lo, int& hi) { if (page == 1 && k == 0) { lo = -8192; hi = 8191; } else { lo = 0; hi = 127; } }

// the CC numbers / values a fresh MIDI or AS-1 track has (stock save). [miditracks] stock setMidiMode (vtable slot +0x50,
// the mode's CC numbers / values / ACTIVE off; PITCH BEND / AFTER TOUCH and NOTE / VELOCITY / LENGTH are kept.
inline void resetForMode (juce::ValueTree td, bool as1)
{
    auto d = td.getOrCreateChildWithName ("MidiTrackData", nullptr);
    auto c1 = d.getOrCreateChildWithName ("MidiCc1Data", nullptr), c2 = d.getOrCreateChildWithName ("MidiCc2Data", nullptr);
    static const int m1[4] = { 7, 1, 2, 10 }, a1[4] = { 70, 71, 78, 79 }, a1v[4] = { 64, 127, 64, 127 };
    static const int m2[6] = { 71, 72, 73, 74, 75, 76 }, a2[6] = { 47, 54, 50, 51, 52, 53 }, a2v[6] = { 64, 64, 0, 0, 0, 0 };
    auto n = d.getOrCreateChildWithName ("MidiNoteData", nullptr), o = d.getOrCreateChildWithName ("MidiOtherData", nullptr);
    for (auto* k : { "note2", "note3", "note4" }) n.setProperty (k, 0, nullptr);
    for (auto* k : { "bankselmsb", "banksellsb", "programchange" }) o.setProperty (k, 0, nullptr);
    for (auto c : { c1, c2 })                    // [midiguides] guide bindings go with the CC numbers (the instrument stays)
        for (int k = 0; k < 6; ++k)
            for (auto* w : { "Guide", "Bind", "Value" }) c.removeProperty ("sp16Param" + juce::String (k + 1) + w, nullptr);
    for (int i = 0; i < 4; ++i)
    {
        c1.setProperty (ccNoProp (i + 2), as1 ? a1[i] : m1[i], nullptr);
        c1.setProperty (valueProp (1, i + 2), as1 ? a1v[i] : 0, nullptr);
        c1.setProperty (activeProp (1, i + 2), 0, nullptr);
    }
    for (int i = 0; i < 6; ++i)
    {
        c2.setProperty (ccNoProp (i), as1 ? a2[i] : m2[i], nullptr);
        c2.setProperty (valueProp (2, i), as1 ? a2v[i] : 0, nullptr);
        c2.setProperty (activeProp (2, i), 0, nullptr);
    }
    // [midicc34] CC3 / CC4 (ours) as CC1 / CC2: back to the mode's defaults (the node goes; defaults are read when absent)
    for (int page = 3; page <= 4; ++page) d.removeChild (d.getChildWithName (midi::ccNodeName (page)), nullptr);
}

// ---- display -------------------------------------------------------------------------------------------------------
inline juce::String noteName (int n)
{
    static const char* k[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    n = juce::jlimit (0, 127, n);
    return juce::String (k[n % 12]) + juce::String (n / 12);          // stock: 60 = C5
}
inline juce::String lengthText (int len)                              // stock: 4 = "1", 5 = "1.25"
{
    if (len % 4 == 0) return juce::String (len / 4);
    if (len % 2 == 0) return juce::String (len / 4.0, 1);
    return juce::String (len / 4.0, 2);
}
inline juce::String offsetText (int v) { return v == 0 ? juce::String ("OFF") : (v > 0 ? "+" : "") + juce::String (v); }

// AS-1 short dock names of its default CCs (stock screens tt_as1_cc1 / tt_as1_cc2); other CCs read "CC #n" like MIDI
inline juce::String as1Short (int cc)
{
    switch (cc)
    {
        case 70: case 78: return "SHAPE";
        case 71: case 79: return "PULSE WIDTH";
        case 47: return "LP AMOUNT";
        case 54: return "HP AMOUNT";
        case 50: return "ATTACK";
        case 51: return "DECAY";
        case 52: return "SUSTAIN";
        case 53: return "RELEASE";
        // [uipolish] C6: CC3 / CC4 defaults (the AS-1 filters 102..109; AMP envelope 43..46, mixer levels 69 / 77) in
        // short names as CC1 / CC2
        case 43: return "AMP ATTACK";
        case 44: return "AMP DECAY";
        case 45: return "AMP SUSTAIN";
        case 46: return "AMP RELEASE";
        case 69: return "OSC1 LEVEL";
        case 77: return "OSC2 LEVEL";
        case 102: return "LP CUTOFF";
        case 103: return "LP RESO";
        case 104: return "LP KEY AMT";
        case 105: return "LP VELOCITY";
        case 106: return "HP CUTOFF";
        case 107: return "HP RESO";
        case 108: return "HP KEY AMT";
        case 109: return "HP VELOCITY";
        default: return {};
    }
}
// once in the same function, read from the 1.60 binary 2026-11-26)
inline juce::String as1Value (int cc, int v)
{
    static const char* const offOn[2] { "Off", "On" }, * const offHalf[3] { "Off", "Half", "Full" },
        * const oct[3] { "1Oct", "2Oct", "3Oct" }, * const arpMode[5] { "Up", "Down", "Up+Down", "Random", "Assign" },
        * const div[10] { "2", "4", "8D", "8", "8S", "8T", "16", "16S", "16T", "32" },
        * const fx[4] { "FxRate", "FxTime", "FxRtA", "FxTmA" };
    auto pick = [v] (const char* const* t, int n) { return v >= 0 && v < n ? juce::String (t[v]) : juce::String (v); };
    switch (cc)
    {
        case 3:
            return juce::String (v < 16 ? 30 : v < 32 ? 2 * v - 1 : v < 64 ? 2 * (v - 1) : v < 96 ? 2 * v - 3 : v < 128 ? 2 * (v - 2) : 250);
        case 5: return pick (fx, 4);
        case 41: case 58: case 65: case 105: case 109: return pick (offOn, 2);
        case 47: case 54: case 76: return juce::String (2 * v - 127);
        case 59: return pick (arpMode, 5);
        case 60: return pick (oct, 3);
        case 62: return pick (div, 10);
        case 67: case 75:                                                   // C0 .. C5
        {
            static const char* k[12] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            return v >= 0 && v < 61 ? juce::String (k[v % 12]) + juce::String (v / 12) : juce::String (v);
        }
        case 70: case 78:                                                   // SHAPE: Tri, T-125-S .. T-1-S, S-1-P .. S-125-P, Pulse
            if (v == 0) return "Tri";
            if (v >= 1 && v <= 63) return "T-" + juce::String (127 - 2 * v) + "-S";
            if (v >= 64 && v <= 126) return "S-" + juce::String (2 * v - 127) + "-P";
            if (v == 127) return "Pulse";
            return juce::String (v);
        case 71: case 79: case 103: case 107: return juce::String (v < 127 ? 2 * v : 255);
        case 102: return juce::String (v >= 0 && v < 128 ? v * 164 / 127 : v);
        case 104: case 108: return pick (offHalf, 3);
        default: return juce::String (v);
    }
}

// ---- output ----------------------------------------------------------------------------------------------------------
inline void send3 (MidiHub* hub, int t, uint8_t st, int a, int b)
{
    if (hub == nullptr) return;
    const int ch = hub->trackChannel (t);
    if (ch < 0) return;
    const uint8_t m[3] { (uint8_t) (st | ch), (uint8_t) (a & 0x7f), (uint8_t) (b & 0x7f) };
    hub->link.out.uiSend (m, st == 0xC0 || st == 0xD0 ? 2 : 3);
}
// the message of CC page param k with its value (ACTIVE only). [midiguides] through the slot encoder: a guide binding
// sends its CC / 14-bit CC / NRPN group unbroken (MidiCore OutSlot), a plain CC / bend / pressure the stock bytes.
inline void pushSlots (MidiHub* hub, int t, const juce::ValueTree& td)
{
    if (hub != nullptr && t >= 0 && t < 16) MidiHub::pushSlots (hub->link.tracks[t], td);
}
inline void sendParam (MidiHub* hub, int t, const juce::ValueTree& td, int page, int k)
{
    pushSlots (hub, t, td);
    auto n = cc (td, page);
    if (hub == nullptr || ! (bool) (int) n.getProperty (activeProp (page, k), 0)) return;
    const int ch = hub->trackChannel (t);
    if (ch < 0) return;
    const auto b = MidiHub::binding (td, page, k);
    hub->link.out.uiSlot (ch, b.packed(), MidiHub::value (td, page, k) + (b.kind == midi::SlotBend ? 8192 : 0));
}
// [midiguides] a parameter's value written: stock's property in 0..127 (a guide range scaled into it) + ours in the
// guide's units, so stock reads a sensible value and our extra resolution is kept
inline void setValue (juce::ValueTree td, int page, int k, int v)
{
    auto c = ccMake (td, page);                                                                    // [midicc34]
    if (! MidiHub::bound (td, page, k)) { c.setProperty (valueProp (page, k), v, nullptr); return; }
    const auto b = MidiHub::binding (td, page, k);
    v = b.clamp (v);
    c.setProperty ("sp16Param" + juce::String (k + 1) + "Value", v, nullptr);
    const int s7 = b.hi <= 127 ? v : (int) ((int64_t) (v - b.lo) * 127 / juce::jmax (1, b.hi - b.lo));
    c.setProperty (valueProp (page, k), juce::jlimit (0, 127, s7), nullptr);
}
// sends NRPN 99 = 8, 98 = 6, 6 = 0, 38 = 1, then every track CC 0 = bankselmsb, CC 32 = banksellsb, PROGRAM CHANGE.
// UNVERIFIED: the queue's flush order (taken as slot order 0..6) - check on the unit.
inline void sendBankProgram (MidiHub* hub, int t, const juce::ValueTree& td)
{
    auto o = other (td);
    if (ttype::of (td) == ttype::As1)
    {
        send3 (hub, t, 0xB0, 99, 8); send3 (hub, t, 0xB0, 98, 6); send3 (hub, t, 0xB0, 6, 0); send3 (hub, t, 0xB0, 38, 1);
    }
    send3 (hub, t, 0xB0, 0, (int) o.getProperty ("bankselmsb", 0));
    send3 (hub, t, 0xB0, 32, (int) o.getProperty ("banksellsb", 0));
    send3 (hub, t, 0xC0, (int) o.getProperty ("programchange", 0), 0);
}
// MIDI NOTE page values -> the hub's per-track note set (pads / steps read these atomics)
inline void pushNote (MidiHub* hub, int t, const juce::ValueTree& td)
{
    if (hub == nullptr || t < 0 || t > 15) return;
    auto nd = note (td);
    auto& o = hub->link.tracks[t];
    o.note1.store ((uint8_t) juce::jlimit (0, 127, (int) nd.getProperty ("note1", 60)));
    o.velocity.store ((uint8_t) juce::jlimit (1, 127, (int) nd.getProperty ("velocity", 100)));
    o.lengthQ.store ((uint16_t) juce::jlimit (1, 4096, (int) nd.getProperty ("length", 4)));
    o.note2.store ((int8_t) juce::jlimit (-127, 127, (int) nd.getProperty ("note2", 0)));
    o.note3.store ((int8_t) juce::jlimit (-127, 127, (int) nd.getProperty ("note3", 0)));
    o.note4.store ((int8_t) juce::jlimit (-127, 127, (int) nd.getProperty ("note4", 0)));
    o.transpose.store ((int8_t) juce::jlimit (-24, 24, (int) td.getChildWithName ("SequencerData").getProperty ("transpose", 0)));   // [stockgaps]
}

// CC numbers the CC list offers for page / param: 1..127 without 0 / 32 (bank select) and without the numbers the
// track's other CC params use (stock screens tt_cc1_list*: #0, #1, #2, #10, #32, #71..#76 missing for CC1 param 3)
inline int ccChoices (const juce::ValueTree& td, int page, int k, int* out)
{
    bool used[128] {};
    used[0] = used[32] = true;
    // [midicc34] CC1 / CC2 lists keep stock's rule (CC1 / CC2 numbers only: tt_cc1_list.png); CC3 / CC4 leave out all four
    for (int p = 1; p <= (page <= 2 ? 2 : 4); ++p)
        for (int i = 0; i < 6; ++i)
            if (hasCcNo (p, i) && ! (p == page && i == k))
                used[ccNo (td, p, i)] = true;
    int n = 0;
    for (int c = 0; c < 128; ++c) if (! used[c]) out[n++] = c;
    return n;
}
}
