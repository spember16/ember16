// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [chop] Folder item counts for the file lists (UTILITY > SYSTEM > APPS > FILES, BROWSE): how many items a folder holds, as its
// list shows them (files + subfolders; hidden "."-names, macOS "._" files and companions - "<sample>.dat",
// "<project>.sp16x" - left out, as fops::isCompanion / FILES' hidden()). Counted on one worker thread (never the UI:
// a big folder on a slow stick shows its row at once and the count when ready), cached per folder path until
// invalidate() (any FILES operation, re-entering the page). UI thread API; get() never blocks.
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include "FileOps.h"

namespace dircount
{
inline bool hiddenEntry (const juce::File& f, bool isDir)
{
    return f.getFileName().startsWithChar ('.') || (! isDir && fops::isCompanion (f));
}
// the count itself (any thread)
inline int count (const juce::File& dir, const std::atomic<bool>* stop = nullptr)
{
    int n = 0;
    for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findFilesAndDirectories))
    {
        if (stop != nullptr && stop->load()) return -1;
        if (! hiddenEntry (e.getFile(), e.isDirectory())) ++n;
    }
    return n;
}

class Counter
{
public:
    ~Counter()
    {
        { std::lock_guard<std::mutex> l (mu); quit = true; }
        stop = true; cv.notify_all();
        if (th.joinable()) th.join();
    }
    // the count, or -1 while it is being counted (queued now; gen() changes when it is ready)
    int get (const juce::File& dir)
    {
        const auto key = dir.getFullPathName();
        std::lock_guard<std::mutex> l (mu);
        if (auto it = cache.find (key); it != cache.end()) return it->second;
        if (std::find (queue.begin(), queue.end(), key) == queue.end()) queue.push_back (key);
        if (! th.joinable()) th = std::thread ([this] { loop(); });
        cv.notify_one();
        return -1;
    }
    // forget every count (a FILES operation changed folders); counts still running are dropped
    void invalidate()
    {
        std::lock_guard<std::mutex> l (mu);
        cache.clear(); queue.clear(); ++epoch;
    }
    int gen() const { return generation.load(); }
    int counted() const { return done.load(); }        // tests: counts made so far

private:
    std::mutex mu;
    std::condition_variable cv;
    std::deque<juce::String> queue;
    std::map<juce::String, int> cache;
    std::thread th;
    bool quit = false;
    int epoch = 0;
    std::atomic<bool> stop { false };
    std::atomic<int> generation { 0 }, done { 0 };

    void loop()
    {
        for (;;)
        {
            juce::String key; int ep;
            {
                std::unique_lock<std::mutex> l (mu);
                cv.wait (l, [this] { return quit || ! queue.empty(); });
                if (quit) return;
                key = queue.front(); queue.pop_front(); ep = epoch;
            }
            const int n = count (juce::File (key), &stop);
            ++done;
            std::lock_guard<std::mutex> l (mu);
            if (n >= 0 && ep == epoch) { cache[key] = n; ++generation; }
        }
    }
};
inline Counter& shared() { static Counter c; return c; }
}
