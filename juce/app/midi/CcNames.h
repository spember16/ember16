// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// (MIDI tracks). A number without a name reads "MIDI CC #n" in both. Which numbers stock leaves out of each list:
// UNVERIFIED (we list 0..127).
#pragma once
#include <cstdio>

namespace midinames
{
struct Named { int cc; const char* name; };

// TORAIZ AS-1 (note: stock writes "Mixier" for two of them; kept)
inline const Named* as1 (int& n)
{
    static const Named k[] = {
        { 3, "Arpeggiator / Sequencer BPM" }, { 5, "Glide Mode Time" }, { 8, "Mixer Sub Level" }, { 39, "Volume" },
        { 40, "AMP Envelope Amount" }, { 41, "AMP Envelope Velocity" }, { 43, "AMP Envelope Attack" },
        { 44, "AMP Envelope Decay" }, { 45, "AMP Envelope Sustain" }, { 46, "AMP Envelope Release" },
        { 47, "Filter Envelope LP Amount" }, { 50, "Filter Envelope Attack" }, { 51, "Filter Envelope Decay" },
        { 52, "Filter Envelope Sustain" }, { 53, "Filter Envelope Release" }, { 54, "Filter Envelope HP Amount" },
        { 58, "Arpeggiator On / Off" }, { 59, "Arpeggiator Mode" }, { 60, "Arpeggiator Range" },
        { 62, "Arpeggiator / Sequencer TimeDiv" }, { 65, "Glide On / Off" }, { 67, "Oscillator 1 Frequency" },
        { 69, "Mixier Oscillator 1 Level" }, { 70, "Oscillator 1 Shape" }, { 71, "Oscillator 1 Pulse Width" },
        { 75, "Oscillator 2 Frequency" }, { 76, "Oscillator 2 Frequency Fine" }, { 77, "Mixier Oscillator 2 Level" },
        { 78, "Oscillator 2 Shape" }, { 79, "Oscillator 2 Pulse Width" },
        { 102, "Low-Pass Filter Cutoff" }, { 103, "Low-Pass Filter Resonance" }, { 104, "Low-Pass Filter Key Amount" },
        { 105, "Low-Pass Filter Velocity" }, { 106, "High-Pass Filter Cutoff" }, { 107, "High-Pass Filter Resonance" },
        { 108, "High-Pass Filter Key Amount" }, { 109, "High-Pass Filter Velocity" } };
    n = (int) (sizeof k / sizeof k[0]);
    return k;
}

inline const Named* general (int& n)
{
    static const Named k[] = {
        { 0, "Bank Select MSB" }, { 1, "Modulation" }, { 2, "Breath Controller" }, { 4, "Foot Controller" },
        { 5, "Portamento Time" }, { 6, "Data Entry" }, { 7, "Channel Volume" }, { 8, "Balance" }, { 10, "Pan" },
        { 11, "Expression" }, { 12, "Effect Control 1" }, { 13, "Effect Control 2" },
        { 16, "General Purpose Controller 1" }, { 17, "General Purpose Controller 2" },
        { 18, "General Purpose Controller 3" }, { 19, "General Purpose Controller 4" }, { 32, "Bank Select LSB" },
        { 33, "Modulation LSB" }, { 34, "Breath Controller LSB" }, { 36, "Foot Controller LSB" },
        { 37, "Portamento Time LSB" }, { 38, "Data Entry LSB" }, { 39, "Channel Volume LSB" }, { 40, "Balance LSB" },
        { 42, "Pan LSB" }, { 43, "Expression LSB" }, { 44, "Effect Control 1 LSB" }, { 45, "Effect Control 2 LSB" },
        { 48, "General Purpose Controller 1 LSB" }, { 49, "General Purpose Controller 2 LSB" },
        { 50, "General Purpose Controller 3 LSB" }, { 51, "General Purpose Controller 4 LSB" }, { 64, "Hold1" },
        { 65, "Portamento" }, { 66, "Sostenuto" }, { 67, "Soft Pedal" }, { 68, "Legato Footswitch" }, { 69, "Hold 2" },
        { 70, "Sound Variation" }, { 71, "Timbre / Harmonic Intensity" }, { 72, "Release Time" }, { 73, "Attack Time" },
        { 74, "Brightness" }, { 75, "Decay Time" }, { 76, "Vibrato Rate" }, { 77, "Vibrato Depth" },
        { 78, "Vibrato Delay" }, { 80, "General Purpose Controller 5" }, { 81, "General Purpose Controller 6" },
        { 82, "General Purpose Controller 7" }, { 83, "General Purpose Controller 8" }, { 84, "Portamento Control" },
        { 91, "Effect1 Depth(Reverb Send Level)" }, { 92, "Effect2 Depth(Tremolo Depth)" },
        { 93, "Effect3 Depth(Chorus Send Level)" }, { 94, "Effect4 Depth(Celeste Depth)" },
        { 95, "Effect5 Depth(Phaser Depth)" }, { 96, "data increment" }, { 97, "data decrement" },
        { 98, "NRPN(LSB) non - registered parameter number" }, { 99, "NRPN(MSB) non - registered parameter number" },
        { 100, "RPN(LSB) registered parameter number" }, { 101, "RPN(MSB) registered parameter number" },
        { 120, "All Sound Off" }, { 121, "Reset All Controllers" }, { 122, "Local On / Off Switch" },
        { 123, "All Notes Off" }, { 124, "Omni Mode Off" }, { 125, "Omni Mode On" }, { 126, "Mono Mode" },
        { 127, "Poly Mode" } };
    n = (int) (sizeof k / sizeof k[0]);
    return k;
}

// "MIDI CC #102 Low-Pass Filter Cutoff" (AS-1 102..109: stock has no brackets), "MIDI CC #7 (Channel Volume)", "MIDI CC #9"
inline void label (bool as1List, int cc, char* out, int cap)
{
    int n = 0;
    const Named* k = as1List ? as1 (n) : general (n);
    for (int i = 0; i < n; ++i)
        if (k[i].cc == cc)
        {
            if (as1List && cc >= 102 && cc <= 109) std::snprintf (out, (size_t) cap, "MIDI CC #%d %s", cc, k[i].name);
            else std::snprintf (out, (size_t) cap, "MIDI CC #%d (%s)", cc, k[i].name);
            return;
        }
    std::snprintf (out, (size_t) cap, "MIDI CC #%d", cc);
}
}
