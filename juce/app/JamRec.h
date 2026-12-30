// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [jamrec] REC JAM (ours; user 2026-12-27 "record jam to usb"): the master, for as long as you like, straight into one
// 24-bit 44.1 kHz stereo WAV on the USB drive, on any page, playing or stopped (RENDER AUDIO plays one pattern / the
// arrangement from its start; SAMPLING/EDIT stops at 32 s). Same signal as RENDER AUDIO's OUT1-2 MASTER (after the
// limiter and the analog filter on MASTER, before the output volume pot).
//   - audio thread: push() only: no allocation, no lock, no file. A full ring (the drive stalled longer than kSeconds)
//     drops frames and owes the same number of silent ones, so the file never gets shorter than the jam.
//   - one writer thread does everything on the drive (folder, free space, open, write, close): a slow drive never holds up
//     the pads. WAV under its final name, header brought up to date and synced every kHeaderSec: after a pulled drive or a
//     power cut the file opens up to there.
//   - kPartBytes: then the next file ("..._part2"), without a gap (FAT32 ends at 4 GB, many programs read WAVs to 2 GB).
//   - less than m2u::kReserve free, a write error or a pulled drive: it stops by itself and says so.
// Files: PIONEER DJ SAMPLER/RenderedAudio/<project>/Jam/Jam_2026-12-27_1432.wav (Jam_0001.wav without network time).
#pragma once
#include <JuceHeader.h>
#include "../../src/threads.h"
#include "MoveToUsb.h"
#include "NetTime.h"
#include "TimeCore.h"
#include <atomic>
#include <cstring>
#include <memory>
#include <vector>

namespace jam
{
constexpr int kRate = 44100, kSeconds = 12;
constexpr juce::int64 kPartBytes = (juce::int64) 2000 * 1000 * 1000;        // about 2 h 6 min
constexpr double kHeaderSec = 4.0;

enum class End { None, Stopped, DriveFull, WriteError, CannotOpen };

inline juce::String timeText (juce::int64 frames)
{
    const int s = (int) (frames / kRate);
    return s >= 3600 ? juce::String::formatted ("%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60) : juce::String::formatted ("%02d:%02d", s / 60, s % 60);
}

// the next free take name in `dir`: RENDER AUDIO's rule (TimeCore renderFolder) with Jam in front
inline juce::String takeName (const juce::File& dir, bool synced, const timecore::Local& now)
{
    std::vector<std::string> taken;
    for (const auto& e : juce::RangedDirectoryIterator (dir, false, "Jam_*.wav", juce::File::findFiles))
    {
        const auto n = e.getFile().getFileNameWithoutExtension().fromFirstOccurrenceOf ("Jam_", false, true).upToFirstOccurrenceOf ("_part", false, true);
        taken.push_back (n.toStdString());                                   // 2026-12-27_1432 ...
        taken.push_back (("Render_" + n).toStdString());                     // ... or 0007
    }
    return "Jam_" + juce::String (timecore::renderFolder (synced, now, taken)).replace ("Render_", "");
}

class Recorder final : private juce::Thread
{
public:
    Recorder() : juce::Thread ("sp16 jam") {}
    ~Recorder() override { stopNow (4000); }

    // ---- UI thread. "" or why it did not start. The caller hands the recorder to the engine afterwards.
    juce::String start (const juce::File& folder, juce::int64 partBytes = kPartBytes)
    {
        if (isThreadRunning()) return "Still saving the last jam.";
        dir = folder; part = 1; limit = partBytes; first = juce::File();
        startMono = nettime::monoNow();
        if (ring.empty()) ring.resize ((size_t) kCap * 2);
        fifo.reset(); owed = 0; frames = 0; lost = 0; written = 0; reason = End::None;
        open.store (true, std::memory_order_release);
        startThread();
        return {};
    }
    bool running() const { return open.load (std::memory_order_acquire); }
    bool busy() const { return isThreadRunning(); }                          // running, or closing its file
    juce::int64 length() const { return frames.load (std::memory_order_relaxed); }
    juce::int64 lostFrames() const { return lost.load (std::memory_order_relaxed); }
    juce::File file() const { return first; }
    int parts() const { return part; }

    // STOP: no more audio; the writer empties the ring, closes the file and ends (finished() then reports once)
    void stop() { open.store (false, std::memory_order_release); }
    // the same and wait for the file: standby, USB STOP, quit
    bool stopNow (int ms) { stop(); return ! isThreadRunning() || waitForThreadToExit (ms); }
    // once after the writer ended: how
    End finished()
    {
        if (isThreadRunning() || running()) return End::None;
        const auto r = reason; reason = End::None; return r;
    }

    // ---- audio thread
    void push (const float* L, const float* R, int n)
    {
        if (! open.load (std::memory_order_acquire) || n <= 0) return;
        frames.fetch_add (n, std::memory_order_relaxed);
        int space = fifo.getFreeSpace();
        if (owed > 0) { const int k = (int) juce::jmin<juce::int64> (owed, space, 4096); put (nullptr, nullptr, k); owed -= k; space -= k; }   // a piece a block
        if (owed > 0 || space < n) { owed += n; lost.fetch_add (n, std::memory_order_relaxed); return; }
        put (L, R, n);
    }

private:
    static constexpr int kCap = kRate * kSeconds;
    std::vector<float> ring;
    juce::AbstractFifo fifo { kCap };
    juce::int64 owed = 0;                                                     // audio thread: silent frames to come
    std::atomic<bool> open { false };
    std::atomic<juce::int64> frames { 0 }, lost { 0 };
    juce::File dir, first;
    juce::String base;
    int part = 1;
    juce::int64 limit = kPartBytes, written = 0;                              // written: frames of this part
    double startMono = 0.0;
    End reason = End::None;                                                   // the writer sets it before it ends
    std::unique_ptr<juce::AudioFormatWriter> w;
    juce::FileOutputStream* out = nullptr;                                    // owned by w

    void put (const float* L, const float* R, int n)
    {
        int a, as, b, bs;
        fifo.prepareToWrite (n, a, as, b, bs);
        int k = 0;
        for (int p = 0; p < 2; ++p)
        {
            float* d = ring.data() + (size_t) (p ? b : a) * 2;
            const int len = p ? bs : as;
            if (L == nullptr) { std::memset (d, 0, sizeof (float) * 2 * (size_t) len); continue; }
            for (int i = 0; i < len; ++i, ++k) { *d++ = L[k]; *d++ = R[k]; }
        }
        fifo.finishedWrite (as + bs);
    }
    bool openPart()
    {
        const auto f = dir.getChildFile (base + (part > 1 ? "_part" + juce::String (part) : juce::String()) + ".wav");
        auto fs = std::make_unique<juce::FileOutputStream> (f);
        if (fs->failedToOpen()) return false;
        out = fs.get();
        std::unique_ptr<juce::OutputStream> os (std::move (fs));
        juce::WavAudioFormat fmt;
        w = fmt.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (kRate).withNumChannels (2).withBitsPerSample (24)
                                         .withMetadataValues (nettime::Clock::get().wavMeta (nettime::wallAt (startMono), kRate, "JAM " + base)));
        if (w == nullptr) { out = nullptr; return false; }
        if (part == 1) first = f;
        written = 0;
        return header();                                                      // a valid (empty) WAV from the first moment
    }
    bool header() { const bool ok = w->flush(); out->flush(); return ok && out->getStatus().wasOk(); }   // + fsync
    bool closePart() { const bool ok = w != nullptr && header(); w.reset(); out = nullptr; return ok; }

    // everything in the ring now -> the file. false = the drive said no
    bool drain()
    {
        constexpr int B = 4096;
        for (;;)
        {
            const int n = juce::jmin (B, fifo.getNumReady());
            if (n == 0) return true;
            int a, as, b, bs;
            fifo.prepareToRead (n, a, as, b, bs);
            for (int p = 0, k = 0; p < 2; ++p)
            {
                const float* s = ring.data() + (size_t) (p ? b : a) * 2;
                for (int i = 0, len = p ? bs : as; i < len; ++i, ++k) { l[k] = *s++; r[k] = *s++; }
            }
            fifo.finishedRead (as + bs);
            const float* ch[2] = { l, r };
            if (! w->writeFromFloatArrays (ch, 2, n) || out->getStatus().failed()) return false;
            written += n;
            if (written * 6 >= limit)
            {
                if (! closePart()) return false;
                ++part;
                if (! openPart()) return false;
            }
        }
    }
    float l[4096] {}, r[4096] {};

    End begin()                                                               // (the audio since the tap waits in the ring)
    {
        if (! dir.isDirectory() && dir.createDirectory().failed()) return End::CannotOpen;
        if (m2u::wouldFill (dir, (juce::int64) kRate * 6 * 60)) return End::DriveFull;   // room for a minute at least
        auto& clk = nettime::Clock::get();
        base = takeName (dir, clk.synced(), clk.localNow());
        return openPart() ? End::None : End::CannotOpen;
    }

    void run() override
    {
        thread_role ("worker");
        End why = begin();
        if (why != End::None) { open.store (false, std::memory_order_release); w.reset(); out = nullptr; reason = why; return; }
        why = End::Stopped;
        double headerAt = nettime::monoNow();
        for (;;)
        {
            const bool last = ! open.load (std::memory_order_acquire) || threadShouldExit();
            if (last) wait (20);                                              // the block in flight
            if (! drain()) { why = End::WriteError; break; }
            if (last) break;
            if (const double t = nettime::monoNow(); t - headerAt >= kHeaderSec)
            {
                headerAt = t;
                if (! header()) { why = End::WriteError; break; }
                if (m2u::wouldFill (dir, 0)) { why = End::DriveFull; break; }
            }
            wait (50);
        }
        open.store (false, std::memory_order_release);
        if (! closePart() && why != End::DriveFull) why = End::WriteError;
        reason = why;
    }
};
} // namespace jam
