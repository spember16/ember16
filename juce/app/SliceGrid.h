// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [song] A track's slice grid (stock SliceGridHolder): SliceData nGrids = slice count; "grids" = juce::Array<int> of
// SET SLICE on mastress: slice 1 = 0 .. 41344 = 661500 / 16). Manual arrays are the n + 1 boundaries: [slice1] VERIFIED
// 2026-12-01 by a stock 1.60 SAVE after moving slice 1's END (emulator): grids = [0, 52750, 82688, .., 661500], nGrids 16.
// [slice1] grids[0] = slice 1's START. Stock's own SET SLICE never moves it off 0, but stock 1.60 loads a non-zero
// grids[0] (emulator, mastress with grids[0] = 20000): it draws slice 1's line / flag / veil / pad window there and pad 1
// (SLICE mode) plays from it; its START value then reads 0 and turning START on slice 1 puts grids[0] back to 0.
// The frames before grids[0] belong to no slice (kept in the file). Plain JUCE core, UI thread.
#pragma once
#include <JuceHeader.h>
#include <vector>

namespace slices
{
constexpr int kMax = 64;
constexpr juce::int64 kMinLen = 128;                  // stock: ADD SLICE leaves 128 samples (emulator), as kMinLength

inline std::vector<juce::int64> equal (juce::int64 frames, int n)
{
    std::vector<juce::int64> b;
    n = juce::jlimit (1, kMax, n);
    // [setslice] half to even (juce::roundToInt, as stock's float conversion): 661500 / 16 x 6 = 248062.5 -> 248062 puts
    // stock's slice 7 line at x 379 (emulator setslice_ss0); +0.5 gave 248063 = x 380
    for (int k = 0; k <= n; ++k) b.push_back ((juce::int64) juce::roundToInt ((double) frames * k / n));
    return b;
}
inline bool isManual (const juce::ValueTree& sliceData)
{
    const auto* a = sliceData.getProperty ("grids").getArray();
    return a != nullptr && a->size() > 1;
}
// the n + 1 boundaries of the grid
inline std::vector<juce::int64> read (const juce::ValueTree& sd, juce::int64 frames)
{
    if (const auto* a = sd.getProperty ("grids").getArray(); a != nullptr && a->size() > 1)
    {
        std::vector<juce::int64> b;
        for (const auto& v : *a) b.push_back (juce::jlimit<juce::int64> (0, frames, (juce::int64) (int) v));
        std::sort (b.begin(), b.end());
        if (b.back() != frames) b.push_back (frames);
        if (b.front() > frames - kMinLen) b.front() = 0;           // [slice1] the front = slice 1's start (kept)
        if ((int) b.size() > kMax + 1) b.resize (kMax + 1);
        return b;
    }
    return equal (frames, (int) sd.getProperty ("nGrids", 1));
}
inline void writeManual (juce::ValueTree sd, const std::vector<juce::int64>& b)
{
    juce::Array<juce::var> a;
    for (auto v : b) a.add ((int) v);
    sd.setProperty ("grids", a, nullptr);
    sd.setProperty ("nGrids", (int) b.size() - 1, nullptr);
}
// [slice1] slice 1's start (0 unless moved; equal grids always start at 0)
inline juce::int64 firstStart (const juce::ValueTree& sd, juce::int64 frames)
{
    return frames > 0 && isManual (sd) ? read (sd, frames).front() : 0;
}
// [slice1] n equal parts of [from, frames) (from = a moved slice 1 start; 0 = stock's equal grid)
inline std::vector<juce::int64> equalFrom (juce::int64 from, juce::int64 frames, int n)
{
    auto b = equal (frames - from, n);
    for (auto& v : b) v += from;
    return b;
}
inline void writeEqual (juce::ValueTree sd, int n)
{
    sd.setProperty ("grids", juce::Array<juce::var>(), nullptr);
    sd.setProperty ("nGrids", juce::jlimit (1, kMax, n), nullptr);
    sd.setProperty ("windowOffset", 0, nullptr);
}
}
