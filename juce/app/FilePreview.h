// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [filesroot] PREVIEW WHILE SCROLLING for UTILITY > SYSTEM > APPS > FILES (UI-free; tools/filesroot_test.cpp tests it on the Mac).
// When the cursor rests on an audio file, it plays once from the start, streamed: CHOP's lock-free preview player
// (chop::Player: a worker reads the file into a 0.74 s ring, the audio thread only copies out of it), so a long file is
// never loaded whole and plays to its end. BROWSE's own preview (Engine::startPreview) holds a decoded buffer (its
// first 30 s); FILES shares BROWSE's MONITOR and VOLUME settings (MachineSettings previewMonitor / previewVolume) and the
// Engine routes this player by the same MONITOR (Engine::ExtraSource::followsPreviewMonitor).
// Debounce: a cursor move stops what plays at once; the new file starts only after the cursor has rested kDebounceMs
// (poll() from the page's tick, with the time passed in so the test needs no sleeping). Fast scrolling therefore opens
// no files at all. The header is read on this service's own worker (an MP3's length scan never stalls the UI); a newer
// request or a stop meanwhile cancels it (generation check under the lock, so a stopped preview never starts late).
// One shared instance for the app (never destroyed: the audio thread may still hold the hook at exit).
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include "Chop.h"

namespace fprev
{
constexpr double kDebounceMs = 150.0;

inline bool playable (const juce::File& f) { return chop::isAudio (f) && f.existsAsFile(); }

class Service
{
public:
    Service() = default;
    ~Service()
    {
        { std::lock_guard<std::mutex> l (mu); quit = true; }
        cv.notify_all();
        if (th.joinable()) th.join();
    }
    // the player's ring (the app locks its pages) and the audio side
    chop::Player& player() { return pl; }
    void render (float* L, float* R, int n) noexcept { if (! muted.load (std::memory_order_acquire)) pl.render (L, R, n); }   // a stop is silent at once

    // UI thread. onStart runs first on both worker threads (the app: thread_role).
    void start (std::function<void()> onStart = nullptr)
    {
        pl.startThread (onStart);
        std::lock_guard<std::mutex> l (mu);
        if (! th.joinable()) th = std::thread ([this, onStart] { if (onStart) onStart(); loop(); });
    }
    // the cursor is on f now (a folder / anything not audio = stop). Stops what plays unless it is f already.
    void want (const juce::File& f, double nowMs)
    {
        if (! playable (f)) { stop(); return; }
        if (f == pending && has) { return; }
        if (f == current() && ! has) return;                      // already playing / starting this one
        stopNow();
        pending = f; pendingAt = nowMs; has = true;
    }
    void stop()
    {
        const bool any = has || current() != juce::File();
        has = false; pending = juce::File();
        if (any) stopNow();                                           // nothing pending or playing: no player flush
    }
    // UI tick: hands the file over once the cursor has rested
    void poll (double nowMs)
    {
        if (! has || nowMs - pendingAt < kDebounceMs) return;
        has = false;
        std::lock_guard<std::mutex> l (mu);
        ++gen; job = pending; jobGen = gen; cur = pending; ++issuedN;
        cv.notify_all();
    }
    void setGain (float g) { pl.setGain (g); }
    bool waiting() const { return has; }
    juce::File current() const { std::lock_guard<std::mutex> l (mu); return cur; }
    int issued() const { std::lock_guard<std::mutex> l (mu); return issuedN; }      // files handed to the worker
    int started() const { std::lock_guard<std::mutex> l (mu); return startedN; }    // files that began to play
    juce::String lastError() const { std::lock_guard<std::mutex> l (mu); return err; }
    bool idle() const { std::lock_guard<std::mutex> l (mu); return job == juce::File() && ! busy; }

private:
    chop::Player pl;
    std::atomic<bool> muted { true };    // set by a stop (silent from the next block), cleared when a new file starts
    juce::File pending;                  // UI thread only
    double pendingAt = 0.0;
    bool has = false;
    mutable std::mutex mu;
    std::condition_variable cv;
    std::thread th;
    bool quit = false, busy = false;
    juce::File job, cur;
    int gen = 0, jobGen = 0, issuedN = 0, startedN = 0;
    juce::String err;

    void stopNow()
    {
        std::lock_guard<std::mutex> l (mu);
        ++gen; job = juce::File(); cur = juce::File();
        muted.store (true, std::memory_order_release);
        pl.stop();
    }
    void loop()
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        for (;;)
        {
            juce::File f; int g = 0;
            {
                std::unique_lock<std::mutex> lk (mu);
                cv.wait (lk, [this] { return quit || job != juce::File(); });
                if (quit) return;
                f = job; g = jobGen; job = juce::File(); busy = true;
            }
            auto a = std::make_shared<chop::Analysis>();
            juce::String e;
            {
                std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
                if (r == nullptr || r->lengthInSamples <= 0 || r->sampleRate <= 0) e = "cannot read " + f.getFileName();
                else
                {
                    auto& s = a->src;
                    s.file = s.pcm = f; s.rate = r->sampleRate; s.ch = (int) r->numChannels; s.bits = (int) r->bitsPerSample;
                    s.isFloat = r->usesFloatingPointData; s.frames = r->lengthInSamples;
                    s.format = f.getFileExtension().substring (1).toUpperCase();
                }
            }
            std::lock_guard<std::mutex> l (mu);
            busy = false;
            if (g != gen) continue;                                   // moved on / stopped meanwhile
            if (e.isNotEmpty()) { err = e; cur = juce::File(); continue; }
            pl.setSource (a);
            pl.play (0, a->src.frames, false);
            muted.store (false, std::memory_order_release);           // the stop was requested >= kDebounceMs before
            ++startedN;
        }
    }
};

// the app's one instance (leaked on purpose: see the header)
inline Service& shared() { static Service* s = new Service(); return *s; }
}
