// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [wavelook] WAVEFORM STYLE TWO TONE, the app side (src/wavelook.h has the look): one min / max / RMS pyramid per
// sample, built on a worker thread (low priority, never the audio threads' cores' business: plain loops, no locks held
// while building) and kept while the sample lives (weak reference) under a memory budget; the TWO TONE columns of a
// view from it. Until a sample's pyramid is there (a few ms per minute of audio) and while recording, the columns
// come from a bounded scan (256 frames a column) and the views redraw once it arrives (gen() changes).
// UI thread only, except the worker.
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include "Project.h"
extern "C" {
#include "../../src/wavelook.h"
}

namespace wavelook
{
class Cache
{
public:
    ~Cache()
    {
        { std::lock_guard<std::mutex> l (mu); quit = true; cancel = 1; jobs.clear(); }
        cv.notify_all();
        if (th.joinable()) th.join();
        for (auto& e : ents) wpyr_free (e.p);
        for (auto* p : old) wpyr_free (p);
    }

    // the pyramid of this sample, or nullptr (then it is queued; gen() changes when it is ready)
    const wpyr_t* get (const std::shared_ptr<SampleData>& s)
    {
        if (s == nullptr || s->audio.getNumSamples() <= 0) return nullptr;
        const juce::int64 n = s->audio.getNumSamples();
        std::lock_guard<std::mutex> l (mu);
        ++clock;
        for (auto* o : old) wpyr_free (o);                            // [wavebands] replaced by one with bands
        old.clear();
        size_t total = 0;
        for (auto it = ents.begin(); it != ents.end();)              // forget freed samples
        {
            if (! it->queued && it->s.expired()) { wpyr_free (it->p); it = ents.erase (it); continue; }
            total += it->p != nullptr ? it->p->bytes : 0;
            ++it;
        }
        for (auto& e : ents)
            if (e.raw == s.get() && e.n == n && e.s.lock() == s)
            {
                e.used = clock;
                if (e.p != nullptr && wantBands.load() && ! e.p->bands && ! e.queued)   // [wavebands] once more, with them; the
                { e.queued = true; jobs.push_back (s); cv.notify_one(); }               // old one draws until then
                return e.p;                                           // nullptr while it is being built
            }
        while (total > kBudget)                                       // over the budget: drop the least recently used
        {
            Entry* lru = nullptr;
            for (auto& e : ents) if (e.p != nullptr && (lru == nullptr || e.used < lru->used)) lru = &e;
            if (lru == nullptr || lru->queued) break;
            total -= lru->p->bytes; wpyr_free (lru->p); lru->p = nullptr; lru->n = -1;
        }
        ents.erase (std::remove_if (ents.begin(), ents.end(), [] (const Entry& e) { return e.n < 0 && ! e.queued; }), ents.end());
        Entry e; e.s = s; e.raw = s.get(); e.n = n; e.queued = true; e.used = clock;
        ents.push_back (e);
        jobs.push_back (s);
        if (! th.joinable()) th = std::thread ([this] { loop(); });
        cv.notify_one();
        return nullptr;
    }

    std::atomic<bool> wantBands { false };                            // [wavebands] WAVEFORM STYLE = 3 BAND
    int gen() const { return generation.load(); }
    void bump() { ++generation; }
    // build statistics (worker): last build ms and its frames; totals
    std::atomic<double> lastMs { 0 }, totalMs { 0 };
    std::atomic<juce::int64> lastFrames { 0 }, totalFrames { 0 };
    std::atomic<int> builds { 0 };

private:
    struct Entry { std::weak_ptr<SampleData> s; const SampleData* raw = nullptr; juce::int64 n = 0; wpyr_t* p = nullptr; bool queued = false; juce::uint32 used = 0; };
    static constexpr size_t kBudget = 48u << 20;                    // ~18 stereo minutes of pyramids

    void loop()
    {
        for (;;)
        {
            std::shared_ptr<SampleData> s;
            {
                std::unique_lock<std::mutex> l (mu);
                cv.wait (l, [this] { return quit || ! jobs.empty(); });
                if (quit) return;
                s = jobs.front(); jobs.pop_front();
            }
            const auto& a = s->audio;
            const void* ch[2] = { a.raw (0), a.raw (1) };                     // [pcm] native storage
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            wpyr_t* p = wpyr_build_fmt (ch, a.fmt, juce::jmin (2, a.getNumChannels()), a.getNumSamples(), &cancel);
            if (p != nullptr && wantBands.load()) wpyr_add_bands (p, ch, a.fmt, s->sampleRate, &cancel);   // [wavebands]
            const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
            {
                std::lock_guard<std::mutex> l (mu);
                bool kept = false;
                for (auto& e : ents)
                    if (e.queued && e.raw == s.get() && e.n == a.getNumSamples()) { if (e.p != nullptr) old.push_back (e.p); e.p = p; e.queued = false; kept = true; break; }
                if (! kept) wpyr_free (p);
            }
            lastMs = ms; lastFrames = a.getNumSamples(); totalMs = totalMs.load() + ms; totalFrames += a.getNumSamples(); ++builds;
            ++generation;
            s.reset();                                                // (may free the sample here: fine off the UI thread)
        }
    }

    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::shared_ptr<SampleData>> jobs;
    std::vector<Entry> ents;
    std::vector<wpyr_t*> old;                                         // freed by get() (UI thread: it may be reading one)
    std::thread th;
    bool quit = false;
    volatile int cancel = 0;
    juce::uint32 clock = 0;
    std::atomic<int> generation { 1 };
};
inline Cache& cache() { static Cache c; return c; }

// WAVEFORM STYLE (MachineSettings::waveStyle; 0 here until Main sets it): the pages fill TWO TONE columns (model tt = 1)
// only in that style, which is all the C walkers look at
inline int& style() { static int s = WL_STOCK; return s; }
// the picture drawer the models get in TWO TONE (src/wavelook.c; the app's Shell sets it, tests leave it unset = STOCK)
inline wl_emit_fn& emitter() { static wl_emit_fn f = nullptr; return f; }
// [wavestyles] the one way to choose a style
inline void setStyle (int v) { v = juce::jlimit (0, WL_COUNT - 1, v); style() = v; wavelook_look = v; cache().wantBands = v == WL_3BAND; cache().bump(); }
inline void setLight (bool day) { if (wavelook_light != (int) day) { wavelook_light = day ? 1 : 0; cache().bump(); } }   // THEME = DAY
inline bool on() { return style() != WL_STOCK && emitter() != nullptr; }
// a change every view must follow: a pyramid arrived or the style changed
inline int gen() { return cache().gen() * WL_COUNT + style(); }

// [wavelook] the repaint gate of the columns: true when (sample, buffer, range, columns, gen) are what slot last
// computed exactly, so its model still holds them (paint paths call the column code on every paint). After computing,
// the caller sets memo (slot).exact.
struct Memo { const void* o = nullptr; const void* c = nullptr; juce::int64 n = -1; double f0 = -1, f1 = -1; int cols = 0, g = -1; bool exact = false; };
inline Memo& memo (int slot) { static Memo m[WLS_N]; return m[juce::jlimit (0, WLS_N - 1, slot)]; }
inline bool unchanged (int slot, const void* owner, const void* ch0, juce::int64 n, double f0, double f1, int cols)
{
    auto& e = memo (slot);
    const int g = gen();
    if (e.exact && e.o == owner && e.c == ch0 && e.n == n && e.f0 == f0 && e.f1 == f1 && e.cols == cols && e.g == g) return true;
    e.o = owner; e.c = ch0; e.n = n; e.f0 = f0; e.f1 = f1; e.cols = cols; e.g = g; e.exact = false;
    return false;
}

// The TWO TONE columns of frames [f0, f1) of buf (= owner->audio, or a buffer being recorded: owner nullptr) over cols
// columns. mono: one lane (c0). Returns true when exact (the pyramid was there or the range is small).
// [pcm] buf = a view of the sample (any native format) or of float channels being recorded (pcm::View::ofFloat)
inline bool columns (const std::shared_ptr<SampleData>& owner, const pcm::View& buf, juce::int64 n,
                     double f0, double f1, int cols, bool mono, float lineh, wl_col_t* c0, wl_col_t* c1)
{
    if (buf.getNumChannels() <= 0 || n <= 0)
    {
        for (int x = 0; x < cols; ++x) { c0[x] = { 1.0f, -1.0f, 0.0f }; if (c1 != nullptr) c1[x] = c0[x]; }
        return true;
    }
    const void* ch[2] = { buf.raw (0), buf.raw (1) };
    const wpyr_t* p = owner != nullptr ? cache().get (owner) : nullptr;
    if (p != nullptr && (p->n != n || owner->audio.raw (0) != ch[0])) p = nullptr;   // not this buffer
    const bool small = (f1 - f0) <= 256.0 * cols;                       // a plain scan is exact and cheap enough
    wavelook_columns_fmt (p, ch, buf.fmt, juce::jmin (2, buf.getNumChannels()), n, f0, f1, cols, mono ? 1 : 0, lineh,
                          p != nullptr || small ? 0 : 256, c0, c1);
    return p != nullptr || small;
}
inline bool columns (const std::shared_ptr<SampleData>& owner, const juce::AudioBuffer<float>& buf, juce::int64 n,
                     double f0, double f1, int cols, bool mono, float lineh, wl_col_t* c0, wl_col_t* c1)
{
    const auto v = buf.getNumChannels() > 0 ? pcm::View::ofFloat (buf.getReadPointer (0), buf.getReadPointer (buf.getNumChannels() > 1 ? 1 : 0), buf.getNumSamples())
                                            : pcm::View();
    return columns (owner, v, n, f0, f1, cols, mono, lineh, c0, c1);
}
}
