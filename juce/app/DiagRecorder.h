// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [diagrec] (user 2026-12-14: the kick over EMBERLINE "loses depth then returns"; "create a log recording over time")
// Unit test builds only. Records exactly what EMBERLINE sends (the master at Engine::vbanPush: before the
// analog filter loop in its MASTER route, after it in TRACK) to the USB stick, EMBER16/diag/<start time>/:
//   levels.csv  every 50 ms: wall clock, seconds, playing, RMS (dBFS) full / low (< 120 Hz) / high (> 4 kHz), peak
//   clip_NNN.wav every 120 s: 8 s of the stream (32-bit float stereo), for listening and spectra
// The audio thread only copies into a lock-free FIFO; a low-priority thread does the filters and the file writes.
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <cmath>
#include <vector>

class DiagRecorder final : public juce::Thread
{
public:
    explicit DiagRecorder (const juce::File& dir) : juce::Thread ("diagrec"), folder (dir), fifo (kFifo)
    {
        buf[0].assign ((size_t) kFifo, 0.0f); buf[1].assign ((size_t) kFifo, 0.0f);
    }
    ~DiagRecorder() override { stopThread (2000); }

    // audio thread
    void push (const float* L, const float* R, int n, bool playing)
    {
        playingNow.store (playing, std::memory_order_relaxed);
        int s1, n1, s2, n2;
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        if (n1 + n2 < n) { dropped.fetch_add (n, std::memory_order_relaxed); return; }
        std::memcpy (&buf[0][(size_t) s1], L, sizeof (float) * (size_t) n1); std::memcpy (&buf[1][(size_t) s1], R, sizeof (float) * (size_t) n1);
        if (n2 > 0) { std::memcpy (&buf[0][(size_t) s2], L + n1, sizeof (float) * (size_t) n2); std::memcpy (&buf[1][(size_t) s2], R + n1, sizeof (float) * (size_t) n2); }
        fifo.finishedWrite (n1 + n2);
    }
    bool ok() const { return opened; }
    juce::File dir() const { return folder; }

    void run() override
    {
        if (! folder.createDirectory()) return;
        csv = folder.getChildFile ("levels.csv").createOutputStream();
        if (csv == nullptr) return;
        opened = true;
        csv->writeText ("wall,sec,playing,rms_db,low_db,high_db,peak_db,dropped\n", false, false, nullptr);
        coef();
        std::vector<float> l ((size_t) kChunk), r ((size_t) kChunk);
        while (! threadShouldExit())
        {
            int s1, n1, s2, n2;
            fifo.prepareToRead (kChunk, s1, n1, s2, n2);
            const int got = n1 + n2;
            if (got == 0) { wait (10); continue; }
            std::memcpy (l.data(), &buf[0][(size_t) s1], sizeof (float) * (size_t) n1); std::memcpy (r.data(), &buf[1][(size_t) s1], sizeof (float) * (size_t) n1);
            if (n2 > 0) { std::memcpy (l.data() + n1, &buf[0][(size_t) s2], sizeof (float) * (size_t) n2); std::memcpy (r.data() + n1, &buf[1][(size_t) s2], sizeof (float) * (size_t) n2); }
            fifo.finishedRead (got);
            for (int i = 0; i < got; ++i) sample (l[(size_t) i], r[(size_t) i]);
        }
        flushClip();
        if (csv != nullptr) csv->flush();
    }

private:
    static constexpr int kFifo = 44100 * 4, kChunk = 1024, kWin = 2205;        // 50 ms windows
    static constexpr double kClipEvery = 120.0, kClipLen = 8.0;
    juce::File folder;
    juce::AbstractFifo fifo;
    std::vector<float> buf[2];
    std::atomic<bool> playingNow { false };
    std::atomic<long> dropped { 0 };
    bool opened = false;
    std::unique_ptr<juce::FileOutputStream> csv;
    long frames = 0;
    // 2nd-order low-pass 120 Hz and high-pass 4 kHz (RBJ), one state per channel
    struct Bq { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1[2] {}, z2[2] {};
        float run (int c, float x) { const double y = b0 * x + z1[c]; z1[c] = b1 * x - a1 * y + z2[c]; z2[c] = b2 * x - a2 * y; return (float) y; } };
    Bq lp, hp;
    double sAll = 0, sLow = 0, sHigh = 0; float pk = 0; int win = 0;
    std::vector<float> clip; int clipN = 0;
    void coef()
    {
        auto set = [] (Bq& q, double f, bool high)
        {
            const double w = 2.0 * juce::MathConstants<double>::pi * f / 44100.0, a = std::sin (w) / (2.0 * 0.7071), c = std::cos (w), a0 = 1 + a;
            if (high) { q.b0 = (1 + c) / 2 / a0; q.b1 = -(1 + c) / a0; q.b2 = (1 + c) / 2 / a0; }
            else { q.b0 = (1 - c) / 2 / a0; q.b1 = (1 - c) / a0; q.b2 = (1 - c) / 2 / a0; }
            q.a1 = -2 * c / a0; q.a2 = (1 - a) / a0;
        };
        set (lp, 120.0, false); set (hp, 4000.0, true);
    }
    static double db (double ms) { return ms > 1e-12 ? 10.0 * std::log10 (ms) : -120.0; }
    void sample (float l, float r)
    {
        const float lo0 = lp.run (0, l), lo1 = lp.run (1, r), hi0 = hp.run (0, l), hi1 = hp.run (1, r);
        sAll += 0.5 * ((double) l * l + (double) r * r); sLow += 0.5 * ((double) lo0 * lo0 + (double) lo1 * lo1);
        sHigh += 0.5 * ((double) hi0 * hi0 + (double) hi1 * hi1);
        pk = std::max (pk, std::max (std::abs (l), std::abs (r)));
        // clips: kClipLen seconds every kClipEvery
        const double t = (double) frames / 44100.0;
        if (std::fmod (t, kClipEvery) < kClipLen) { if (clip.empty()) clip.reserve ((size_t) (kClipLen * 44100 * 2) + 4); clip.push_back (l); clip.push_back (r); }
        else if (! clip.empty()) flushClip();
        ++frames;
        if (++win < kWin) return;
        const auto now = juce::Time::getCurrentTime();
        csv->writeText (now.formatted ("%H:%M:%S.") + juce::String (now.getMilliseconds()).paddedLeft ('0', 3) + "," + juce::String (t, 2) + ","
                        + (playingNow.load() ? "1" : "0") + "," + juce::String (db (sAll / win), 1) + "," + juce::String (db (sLow / win), 1) + ","
                        + juce::String (db (sHigh / win), 1) + "," + juce::String (20.0 * std::log10 (std::max (1e-6f, pk)), 1) + ","
                        + juce::String (dropped.load()) + "\n", false, false, nullptr);
        if (++lines % 20 == 0) csv->flush();
        sAll = sLow = sHigh = 0; pk = 0; win = 0;
    }
    long lines = 0;
    void flushClip()
    {
        if (clip.empty()) return;
        const auto f = folder.getChildFile ("clip_" + juce::String (clipN++).paddedLeft ('0', 3) + ".wav");
        if (auto out = f.createOutputStream())
        {
            const uint32_t bytes = (uint32_t) (clip.size() * 4);
            auto u32 = [&] (uint32_t v) { out->writeInt ((int) v); };
            auto u16 = [&] (uint16_t v) { out->writeShort ((short) v); };
            out->write ("RIFF", 4); u32 (36 + bytes); out->write ("WAVEfmt ", 8); u32 (16); u16 (3); u16 (2); u32 (44100); u32 (44100 * 8); u16 (8); u16 (32);
            out->write ("data", 4); u32 (bytes); out->write (clip.data(), bytes);
        }
        clip.clear();
    }
};
