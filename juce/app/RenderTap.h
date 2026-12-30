// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [files] PROJECT > RENDER AUDIO capture. Stock switches its audio system to a renderer mode and renders offline
// (AudioRenderingManager, HexaTrackAudioSystem::switchToRendererMode); ours records IN REAL TIME what the engine plays:
// the audio thread pushes the master (stem 0) and the chosen tracks (stems 1..16, post volume / pan / mute, pre master)
// into lock-free FIFOs; a writer thread drains them to raw float files; finish() turns them into WAV files with the
// REMAINDER rule (CUT: exactly the length; LEAVE: + the tail; WRAP: the tail added onto the start, length kept).
// Real time keeps everything that only the live app does (arrangement queueing, follow actions, LFOs ...) exact.
// Audio thread: push() only (no allocation, no locks; a full FIFO drops and counts).
#pragma once
#include <JuceHeader.h>
#include "../../src/threads.h"   // [pretest] thread_role
#include "NetTime.h"             // [clock] the files' recording stamp
#include <atomic>
#include <memory>

namespace rnd
{
constexpr int kStems = 20;                    // [tidy3] + 17..19 = OUT3-4 / OUT5-6 / OUT7-8

class Tap final : private juce::Thread
{
public:
    // stems: bit 0 = master, bit 1 + t = track t
    Tap (uint32_t stems, const juce::File& tempDir) : juce::Thread ("sp16 render"), mask (stems), dir (tempDir)
    {
        dir.createDirectory();
        for (int s = 0; s < kStems; ++s)
            if (mask >> s & 1u)
            {
                st[s].buf.resize ((size_t) kCap * 2);
                st[s].fifo = std::make_unique<juce::AbstractFifo> (kCap);
                st[s].raw = dir.getChildFile ("stem" + juce::String (s) + ".raw");
                st[s].raw.deleteFile();
                st[s].out = std::make_unique<juce::FileOutputStream> (st[s].raw);
            }
        startThread();
    }
    ~Tap() override { stopThread (4000); }

    bool wants (int stem) const { return (mask >> stem & 1u) != 0; }
    // [tidy3] OUT ASSIGN of track t for the OUT3-4 / 5-6 / 7-8 stems (set before arming): [testerfix] trackmix::assign
    // (0 --, 1 1-2, 2 3-4, 3 5-6, 4 7-8, 5..12 = 1..8 mono). A mono output gets (L + R) / 2 on its side (UNVERIFIED).
    uint8_t route[16] {};
    static int outStem (int ch) { return ch >= 2 && ch <= 4 ? 15 + ch : ch >= 7 && ch <= 12 ? 17 + (ch - 7) / 2 : -1; }
    uint32_t stems() const { return mask; }

    // audio thread. zero: push silence of n frames (a track that did not render this piece)
    // [dsfline] owed: the master frames a deferMaster pushBlock booked while open (they go in even if open just fell)
    void push (int stem, const float* L, const float* R, int n, bool zero = false, bool owed = false)
    {
        auto& s = st[stem];
        if (s.fifo == nullptr || (! owed && ! open.load (std::memory_order_relaxed))) return;   // (stem 0 counts frames)
        int a, as, b, bs;
        s.fifo->prepareToWrite (n, a, as, b, bs);
        if (as + bs < n) { dropped.fetch_add (n, std::memory_order_relaxed); return; }
        int k = 0;
        for (int part = 0; part < 2; ++part)
        {
            const int at = part ? b : a, len = part ? bs : as;
            for (int i = 0; i < len; ++i, ++k)
            {
                s.buf[(size_t) (at + i) * 2] = zero ? 0.0f : L[k];
                s.buf[(size_t) (at + i) * 2 + 1] = zero ? 0.0f : R[k];
            }
        }
        s.fifo->finishedWrite (n);
    }
    // audio thread: a track's piece of the block (post volume / pan / mute gain), pushed by pushBlock after the block
    static constexpr int kBlock = 512;
    void trackPiece (int t, int at, const float* L, const float* R, int n, float g)
    {
        const int os = outStem (route[t]);                                   // [tidy3]
        if ((! wants (1 + t) && (os < 0 || ! wants (os))) || at + n > kBlock) return;
        for (int i = 0; i < n; ++i) { tb[t][0][at + i] = L == nullptr ? 0.0f : L[i] * g; tb[t][1][at + i] = R == nullptr ? 0.0f : R[i] * g; }
    }
    // [dsfline] deferMaster (analog filter on MASTER): the frames count and the track / OUT stems go now, the master
    // (stem 0) is left to pushMaster for the same frames (Engine::aux, after the filter); returns true when it is owed
    bool pushBlock (const float* L, const float* R, int n, bool deferMaster = false)
    {
        n = juce::jmin (n, kBlock);
        if (! open.load (std::memory_order_relaxed)) return false;
        frames.fetch_add (n, std::memory_order_relaxed);
        if (! deferMaster) push (0, L, R, n);
        for (int t = 0; t < 16; ++t) if (wants (1 + t)) push (1 + t, tb[t][0], tb[t][1], n);
        for (int o = 17; o < kStems; ++o)                                     // [tidy3] OUT3-4 / 5-6 / 7-8
        {
            if (! wants (o)) continue;
            for (int i = 0; i < n; ++i) ob[0][i] = ob[1][i] = 0.0f;
            for (int t = 0; t < 16; ++t)
            {
                const int ch = route[t];
                if (outStem (ch) != o) continue;
                for (int i = 0; i < n; ++i)
                {
                    if (ch <= 4) { ob[0][i] += tb[t][0][i]; ob[1][i] += tb[t][1][i]; }
                    else ob[(ch - 7) & 1][i] += 0.5f * (tb[t][0][i] + tb[t][1][i]);
                }
            }
            push (o, ob[0], ob[1], n);
        }
        return deferMaster;
    }
    void pushMaster (const float* L, const float* R, int n) { push (0, L, R, juce::jmin (n, kBlock), false, true); }   // [dsfline]
    std::atomic<bool> open { true };          // false = the audio thread stops pushing (UI)
    std::atomic<bool> started { false };      // the transport was seen playing (audio thread): frames count from there
    juce::int64 stopAt = 0;                   // > 0: the sequencer stops after this many frames (set before arming)
    std::atomic<juce::int64> frames { 0 };    // master frames pushed
    double startMono = 0.0;                   // [clock] RENDER started (monotonic s): the files' bext / ICRD time
    std::atomic<int> dropped { 0 };

    // after open = false and two audio blocks: drain, then the WAV files. remainder 0 CUT, 1 WRAP, 2 LEAVE.
    // names[s] = the file for stem s. "" or the error.
    juce::String finish (juce::int64 length, int remainder, const juce::File (&names)[kStems])
    {
        stopThread (4000);
        drain();
        for (int s = 0; s < kStems; ++s) if (st[s].out) { st[s].out->flush(); st[s].out.reset(); }
        juce::String err;
        for (int s = 0; s < kStems; ++s)
        {
            if (! wants (s)) continue;
            if (auto e = toWav (st[s].raw, names[s], length, remainder, startMono); e.isNotEmpty()) err += names[s].getFileName() + ": " + e + " ";
            st[s].raw.deleteFile();
        }
        dir.deleteRecursively();
        return err;
    }

    // raw float stereo -> 24-bit 44.1 kHz WAV (UNVERIFIED: stock's bit depth), REMAINDER applied
    // [clock] startMono: monotonic seconds when RENDER started (0 = unknown: the write time); stamped into bext / ICRD
    static juce::String toWav (const juce::File& raw, const juce::File& wav, juce::int64 length, int remainder, double startMono = 0.0)
    {
        const juce::int64 have = raw.getSize() / 8;
        const juce::int64 outLen = remainder == 2 ? have : juce::jmin (length, have);
        juce::FileInputStream in (raw);
        if (! in.openedOk()) return "no data";
        std::vector<float> tail;                                              // WRAP: what came after the end
        if (remainder == 1 && have > length)
        {
            tail.resize ((size_t) (have - length) * 2);
            in.setPosition (length * 8);
            in.read (tail.data(), (int) (tail.size() * sizeof (float)));
            in.setPosition (0);
        }
        wav.getParentDirectory().createDirectory();
        const auto tmp = wav.getSiblingFile ("." + wav.getFileName() + ".sp16tmp");
        tmp.deleteFile();
        {
            juce::WavAudioFormat fmt;
            std::unique_ptr<juce::OutputStream> os (std::make_unique<juce::FileOutputStream> (tmp));
            const double start = startMono > 0.0 ? nettime::wallAt (startMono) : nettime::wallNow();     // [clock]
            std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (24)
                                                                                      .withMetadataValues (nettime::Clock::get().wavMeta (start, 44100.0, "RENDER AUDIO " + wav.getFileNameWithoutExtension()))));
            if (w == nullptr) return "cannot write";
            constexpr int B = 4096;
            std::vector<float> il ((size_t) B * 2), l (B), r (B);
            for (juce::int64 at = 0; at < outLen; at += B)
            {
                const int n = (int) juce::jmin<juce::int64> (B, outLen - at);
                in.read (il.data(), n * 8);
                for (int i = 0; i < n; ++i)
                {
                    l[(size_t) i] = il[(size_t) i * 2]; r[(size_t) i] = il[(size_t) i * 2 + 1];
                    const juce::int64 ti = at + i;
                    if (ti * 2 + 1 < (juce::int64) tail.size()) { l[(size_t) i] += tail[(size_t) ti * 2]; r[(size_t) i] += tail[(size_t) ti * 2 + 1]; }
                }
                const float* ch[2] = { l.data(), r.data() };
                if (! w->writeFromFloatArrays (ch, 2, n)) return "write failed (storage full?)";
            }
        }
        wav.deleteFile();
        return tmp.moveFileTo (wav) ? juce::String() : juce::String ("rename failed");
    }

private:
    static constexpr int kCap = 44100 * 2;    // 2 s per stem
    struct Stem { std::vector<float> buf; std::unique_ptr<juce::AbstractFifo> fifo; juce::File raw; std::unique_ptr<juce::FileOutputStream> out; };
    Stem st[kStems];
    float tb[16][2][kBlock] {};
    float ob[2][kBlock] {};                                                   // [tidy3]
    uint32_t mask;
    juce::File dir;

    void drain()
    {
        for (auto& s : st)
        {
            if (s.fifo == nullptr || s.out == nullptr) continue;
            int a, as, b, bs;
            const int n = s.fifo->getNumReady();
            if (n == 0) continue;
            s.fifo->prepareToRead (n, a, as, b, bs);
            s.out->write (s.buf.data() + (size_t) a * 2, (size_t) as * 8);
            if (bs > 0) s.out->write (s.buf.data() + (size_t) b * 2, (size_t) bs * 8);
            s.fifo->finishedRead (as + bs);
        }
    }
    void run() override { thread_role ("worker"); while (! threadShouldExit()) { drain(); wait (20); } }   // [pretest] role
};
} // namespace rnd
