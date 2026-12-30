// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [sampling2] the SampleAdjunctData sidecar read back (JUCE core only, so tools/sampler_dat_test.cpp can use it).
#pragma once
#include <JuceHeader.h>
#include <atomic>

// { bar, bpm, sampleNum }. sampleNum must equal the file's length (else stock deletes it and re-analyses); bpm > 0 is
// used as is; else bar > 0 gives 60 * 44100 * bar * 4 / sampleNum, valid 30 .. 440.2; bar 0 and bpm 0 (or out of
// beat count with BPM <= 180 over the WHOLE file and writes that as bar (emulator: tone_d / tone_f got bar 0.5; a
// region shorter than the file still played at the whole-file tempo).
// only, if >= 65 bytes are free; error 5 (bar 0 bpm 0, out of range) = 999 = no tempo, no write). Ours writes it
// atomically (temp + rename), from the loader (never the audio thread), only when sidecarWrites() is on (the app;
// Mac tools that open projects in private/ leave sample folders alone).
inline double powerOfTwoBpm (juce::int64 frames, double rate)
{
    if (frames <= 0 || rate <= 0) return 0.0;
    const double secs = (double) frames / rate;
    double beats = 1.0;
    while (beats * 60.0 / secs < 90.0 && beats < 4096) beats *= 2.0;
    while (beats * 60.0 / secs >= 180.0 && beats > 1.0 / 64.0) beats *= 0.5;
    return beats * 60.0 / secs;
}
inline std::atomic<bool>& sidecarWrites() { static std::atomic<bool> on { false }; return on; }   // [integrate]
inline bool adjunctExt (const juce::File& f)
{
    const auto n = f.getFileName();
    return n.endsWithIgnoreCase (".wav") || n.endsWithIgnoreCase (".aiff") || n.endsWithIgnoreCase (".aif");
}
// [integrate] stock's load-time sidecar: bar from the tempo, bpm 0 (byte layout as SamplingService's writer)
inline bool writeAdjunct (const juce::File& f, double bar, juce::int64 frames)
{
    if (! adjunctExt (f) || bar <= 0.0) return false;
    const auto dat = f.getSiblingFile (f.getFileName() + ".dat");
    if (dat.getParentDirectory().getBytesFreeOnVolume() < 65) return false;
    juce::ValueTree adj ("SampleAdjunctData");
    adj.setProperty ("bar", bar, nullptr);
    adj.setProperty ("bpm", 0.0, nullptr);
    adj.setProperty ("sampleNum", (int) frames, nullptr);
    juce::MemoryOutputStream mo;
    adj.writeToStream (mo);
    const auto tmp = dat.getSiblingFile ("." + dat.getFileName() + ".part");
    if (! tmp.replaceWithData (mo.getData(), mo.getDataSize())) { tmp.deleteFile(); return false; }
    if (! tmp.moveFileTo (dat)) { tmp.deleteFile(); return false; }
    return true;
}
// writeBar (optional): set to the bar stock would write for this load (0 = none)
inline double adjunctBpm (const juce::File& f, juce::int64 frames, double rate, double* writeBar = nullptr)
{
    if (writeBar != nullptr) *writeBar = 0.0;
    const auto dat = f.getSiblingFile (f.getFileName() + ".dat");
    if (dat.existsAsFile() && dat.getSize() < 4096)
    {
        juce::FileInputStream in (dat);
        const auto v = in.openedOk() ? juce::ValueTree::readFromStream (in) : juce::ValueTree();
        if (v.hasType ("SampleAdjunctData") && (juce::int64) (int) v.getProperty ("sampleNum", -1) == frames)
        {
            const double bpm = v.getProperty ("bpm", 0.0), bar = v.getProperty ("bar", 0.0);
            if (bpm > 0.0) return bpm;
            if (bar > 0.0)
            {
                const double b = 60.0 * 44100.0 * bar * 4.0 / (double) frames;
                return b >= 30.0 && b <= 440.2 ? b : -1.0;
            }
            return -1.0;
        }
    }
    const double b = powerOfTwoBpm (frames, rate);
    if (writeBar != nullptr && b > 0.0) *writeBar = (double) frames * (1000.0 / 44100.0) / (60000.0 / b) * 0.25;   // [integrate]
    return b;
}
