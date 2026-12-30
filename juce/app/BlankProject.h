// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [system] PROJECT > CREATE NEW: stock's blank project, built in code. The tree below is the structure and defaults of
// the project stock 1.60 writes for CREATE NEW (captured in the emulator 2026-11-26: CREATE NEW "xxblank" with no
// project loaded -> /mnt/emmc/PIONEER DJ SAMPLER/Projects/xxblank.prj, 20530 bytes; the file holds structure and
// default values only, no samples and no other content). tools/blank_test.cpp checks node-by-node equality with the
// capture. Facts of that capture:
// - ProjectData > SceneData0..15 (all alike) > TrackData0..15 (alike except colourIndex = track number), SendFx,
//   MasterFx, RoutingData > TrackRoutingData0..15; then ArrangementData0, RibbonData (UserSetting0/1 > Item0..7,
//   PitchSetting), MidiSettingData (Input / Output). No PatternData: stock adds those when a pattern gets steps.
// - Stock 1.60 has two insert slots (InsertFx0/1) and the short LfoData; our 1.6x extras are added by the code that
//   uses them, as for any stock project.
// - ArrangementData0 Sections = zlib of 999 records {00 00 01 00 00 00 00 00}; FX params = 6 x ["None", 0.0];
//   MIDI channelNo = [0..15]; SliceData grids = an empty array.
// - CREATE NEW with no project loaded saves to internal storage at once (the OPEN list shows it without the USB icon).
#pragma once
#include <JuceHeader.h>

namespace blank
{
inline juce::var fxParams()
{
    juce::Array<juce::var> a;
    for (int i = 0; i < 6; ++i) { juce::Array<juce::var> p; p.add ("None"); p.add (0.0); a.add (juce::var (p)); }
    return juce::var (a);
}
inline juce::ValueTree fx (const char* type)
{
    juce::ValueTree f (type);
    f.setProperty ("effectType", "Off", nullptr); f.setProperty ("bSync", false, nullptr); f.setProperty ("bBypass", false, nullptr);
    f.setProperty ("bType1", "FilterTypeOff", nullptr); f.setProperty ("bType2", "FilterTypeOff", nullptr);
    f.setProperty ("params", fxParams(), nullptr);
    return f;
}
inline juce::ValueTree node (const char* type, std::initializer_list<std::pair<const char*, juce::var>> props)
{
    juce::ValueTree n (type);
    for (auto& p : props) n.setProperty (p.first, p.second, nullptr);
    return n;
}
inline juce::ValueTree track (int t)
{
    auto tr = node (("TrackData" + juce::String (t)).toRawUTF8(), { { "trackMode", "Sample" }, { "triggerMode", "OneShot" },
        { "chokeGroup", -1 }, { "volume", 100 }, { "pan", 0 }, { "soloSetting", false }, { "muteSetting", false },
        { "colourIndex", t }, { "instrument", "Off" } });
    tr.appendChild (node ("PlaybackData", { { "startSample", 0 }, { "loopStartSample", 0 }, { "lengthSample", 0 }, { "bLoop", false },
        { "bReverse", false }, { "pitchCent", 0 }, { "stretchMode", "Off" }, { "audioSourceUrl", "" }, { "bBypass", false } }), nullptr);
    tr.appendChild (node ("AmpEnvelopeData", { { "attackNorm", 0.0 }, { "holdNorm", 1.0 }, { "releaseNorm", 0.0 }, { "volumeIndex", 127 },
        { "bSync", false }, { "bVelocityEffective", false }, { "bRetriggerMode", true }, { "attackCurveType", "Linear" },
        { "releaseCurveType", "Linear" }, { "bBypass", false } }), nullptr);
    tr.appendChild (node ("SequencerData", { { "retriggerCount", 1 }, { "retriggerSpeed", 65544 }, { "offset", 0 },
        { "stepShiftArea", -1 }, { "transpose", 0 } }), nullptr);
    tr.appendChild (node ("SliceData", { { "grids", juce::var (juce::Array<juce::var>()) }, { "nGrids", 1 }, { "windowOffset", 0 } }), nullptr);
    tr.appendChild (node ("ScaleSetting", { { "scaleType", "Chromatic" }, { "keyShift", 0 }, { "windowOffset", 0 } }), nullptr);
    tr.appendChild (node ("ScaleSettingMidi", { { "scaleTypeMidi", "Chromatic" }, { "scalePosition", 60 }, { "rootNote", 60 } }), nullptr);
    tr.appendChild (fx ("InsertFx0"), nullptr);
    tr.appendChild (fx ("InsertFx1"), nullptr);
    tr.appendChild (node ("SendData", { { "sendChannel", 0 }, { "sendAmount", 0 } }), nullptr);
    tr.appendChild (node ("LfoData", { { "speed", 0.16535432636737823 }, { "depth", 63 }, { "phaseOffset", 0 }, { "destination", 0 },
        { "type", "Sine" }, { "triggerMode", "Trigger" }, { "triggerOn", "Full" }, { "sync", false }, { "randStartNum", 0 },
        { "bypass", false } }), nullptr);
    juce::ValueTree midi ("MidiTrackData");
    midi.appendChild (node ("MidiNoteData", { { "note1", 60 }, { "velocity", 100 }, { "length", 4 }, { "note2", 0 }, { "note3", 0 }, { "note4", 0 } }), nullptr);
    auto cc1 = node ("MidiCc1Data", { { "pitchBendValue", 0 }, { "afterTouchValue", 0 } });
    for (int i = 3; i <= 6; ++i) cc1.setProperty ("param" + juce::String (i) + "Value", 0, nullptr);
    const int cc1No[4] = { 7, 1, 2, 10 };
    for (int i = 3; i <= 6; ++i) cc1.setProperty ("param" + juce::String (i) + "CcNo", cc1No[i - 3], nullptr);
    cc1.setProperty ("pitchBendActive", 0, nullptr); cc1.setProperty ("afterTouchActive", 0, nullptr);
    for (int i = 3; i <= 6; ++i) cc1.setProperty ("param" + juce::String (i) + "Active", 0, nullptr);
    cc1.setProperty ("MidiBypassFlg", 0, nullptr);
    midi.appendChild (cc1, nullptr);
    juce::ValueTree cc2 ("MidiCc2Data");
    for (int i = 1; i <= 6; ++i) cc2.setProperty ("param" + juce::String (i) + "Value", 0, nullptr);
    for (int i = 1; i <= 6; ++i) cc2.setProperty ("param" + juce::String (i) + "CcNo", 70 + i, nullptr);
    for (int i = 1; i <= 6; ++i) cc2.setProperty ("param" + juce::String (i) + "Active", 0, nullptr);
    cc2.setProperty ("MidiBypassFlg", 0, nullptr);
    midi.appendChild (cc2, nullptr);
    midi.appendChild (node ("MidiOtherData", { { "bankselmsb", 0 }, { "banksellsb", 0 }, { "programchange", 0 } }), nullptr);
    midi.appendChild (node ("MidiModeData", { { "midimode", -1 } }), nullptr);
    tr.appendChild (midi, nullptr);
    return tr;
}
inline juce::ValueTree scene (int s)
{
    auto sc = node (("SceneData" + juce::String (s)).toRawUTF8(), { { "colourIndex", -1 }, { "name", "" }, { "bpm", 0.0 } });
    for (int t = 0; t < 16; ++t) sc.appendChild (track (t), nullptr);
    sc.appendChild (fx ("SendFx"), nullptr);
    sc.appendChild (fx ("MasterFx"), nullptr);
    auto r = node ("RoutingData", { { "assignMode", "Master" }, { "headphoneOutCh", "CueMaster" }, { "effectMode", "EffectModeSend" },
        { "bDaveSmithFilter", true }, { "daveSmithRouteMode", "DaveSmithRouteMode_Master" },
        { "daveSmithSendMode", "DaveSmithSendMode_PreFx" }, { "daveSmithSendTrack", 0 } });
    for (int t = 0; t < 16; ++t) r.appendChild (node (("TrackRoutingData" + juce::String (t)).toRawUTF8(), { { "assignableOutCh", "AssignToNull" } }), nullptr);
    sc.appendChild (r, nullptr);
    return sc;
}
inline juce::MemoryBlock sections()
{
    juce::MemoryBlock raw (999 * 8, true);
    for (int i = 0; i < 999; ++i) static_cast<char*> (raw.getData())[i * 8 + 2] = 1;
    juce::MemoryOutputStream out;
    {   // zlib format (JUCE default window bits)
        juce::GZIPCompressorOutputStream z (out, 9);
        z.write (raw.getData(), raw.getSize());
    }
    return out.getMemoryBlock();
}
inline juce::var channels() { juce::Array<juce::var> a; for (int i = 0; i < 16; ++i) a.add (i); return juce::var (a); }

// the whole blank project; `path` = where it will live (stock keeps it in projectFilePath)
inline juce::ValueTree project (const juce::String& path)
{
    auto p = node ("ProjectData", { { "masterVolume", 100 }, { "headphoneVolume", 127 }, { "sendTrackVolume", 100 }, { "monitorVolume", 100 },
        { "bDaveSmithFilter", true }, { "daveSmithRouteMode", "DaveSmithRouteMode_Master" }, { "daveSmithSendMode", "DaveSmithSendMode_PreFx" },
        { "daveSmithSendTrack", 0 }, { "bSoftLimitter", false }, { "bPlayArrangement", false }, { "swingRate", 0 }, { "projectBpm", 120.0 },
        { "patternQuantizeUnit", 0x100001 }, { "padQuantizeUnit", 0x10004 }, { "padSequenceStart", false }, { "sceneIndex", 0 },
        { "patternIndex", 0 }, { "projectFilePath", path }, { "versionNo", 3 }, { "minorVersionNo", 1 } });
    for (int s = 0; s < 16; ++s) p.appendChild (scene (s), nullptr);
    p.appendChild (node ("ArrangementData0", { { "length", 0 }, { "Sections", juce::var (sections()) } }), nullptr);
    juce::ValueTree rib ("RibbonData");
    for (int u = 0; u < 2; ++u)
    {
        juce::ValueTree us ("UserSetting" + juce::String (u));
        for (int i = 0; i < 8; ++i)
            us.appendChild (node (("Item" + juce::String (i)).toRawUTF8(), { { "target", 255 }, { "topValue", juce::var() }, { "bottomValue", juce::var() } }), nullptr);
        rib.appendChild (us, nullptr);
    }
    rib.appendChild (node ("PitchSetting", { { "topCent", 200 }, { "bottomCent", -200 } }), nullptr);
    p.appendChild (rib, nullptr);
    juce::ValueTree ms ("MidiSettingData");
    for (auto* dir : { "Input", "Output" })
        ms.appendChild (node (dir, { { "bUseClock", true }, { "bUseStartStop", true }, { "bUseNoteCC", true }, { "bUseSongPosition", true },
                                     { "channelNo", channels() } }), nullptr);
    p.appendChild (ms, nullptr);
    return p;
}
} // namespace blank
