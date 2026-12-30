// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxpic] The levels over time behind the compressors' pictures (docs/FX_PICTURES_PLAN.md). Audio thread: the ONE slot on the screen adds its
// meters (in, gain reduction, out) to a column of ~27 ms and hands over full ones; every other slot pays one compare. No lock, no
// allocation. UI thread: DynView.h scrolls them into the page's model.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fx
{
struct DynTap
{
    static constexpr int kRing = 64, kSamples = 1200, kNone = -1;        // 64 columns = 1.7 s
    std::atomic<int> want { kNone };                                    // UI -> audio (track * 4 + slot)
    std::atomic<uint32_t> written { 0 };
    std::atomic<float> ring[kRing][3] {};
    float in = 0, gr = 0, out = 0; int n = 0;                           // audio thread (one slot, so one writer)

    void push (int key, float i, float g, float o, int samples)
    {
        if (want.load (std::memory_order_relaxed) != key) return;
        in = std::max (in, i); out = std::max (out, o); gr = std::min (gr, g);
        if ((n += samples) < kSamples) return;
        n = 0;
        const uint32_t w = written.load (std::memory_order_relaxed);
        auto& c = ring[w & (kRing - 1)];
        c[0].store (in, std::memory_order_relaxed); c[1].store (gr, std::memory_order_relaxed); c[2].store (out, std::memory_order_relaxed);
        in = out = gr = 0;
        written.store (w + 1, std::memory_order_release);
    }
};
inline DynTap gDynTap;

}
