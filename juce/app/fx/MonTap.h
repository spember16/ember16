// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [rings-fx] What a loaded effect's own picture sees of the sound (e16_fx_monitor: hits, level, notes). Audio thread: the ONE
// slot on the screen writes it after each block; every other slot pays one compare. UI thread: PicScreen.h reads it. No
// lock, no allocation; the values belong together only loosely (a picture), `ran` moves with every write.
#pragma once
#include <atomic>
#include <cstdint>
#include "../engines/e16_effect.h"

namespace fx
{
struct MonTap
{
    static constexpr int kNone = -1;
    std::atomic<int> want { kNone };                                    // UI -> audio (track * 4 + slot)
    std::atomic<uint32_t> ran { 0 }, hits { 0 }, notes { 0 };
    std::atomic<float> hitLevel { 0 }, level { 0 }, held { 0 }, note[4] {};
    void push (const e16_fx_monitor& m)                                 // audio thread (one slot, so one writer)
    {
        hits.store (m.hits, std::memory_order_relaxed); notes.store (m.note_count, std::memory_order_relaxed);
        hitLevel.store (m.hit_level, std::memory_order_relaxed); level.store (m.level, std::memory_order_relaxed);
        held.store (m.held, std::memory_order_relaxed);                 // [clouds-fx]
        for (int i = 0; i < 4; ++i) note[i].store (m.note[i], std::memory_order_relaxed);
        ran.store (ran.load (std::memory_order_relaxed) + 1, std::memory_order_release);
    }
    uint32_t read (e16_fx_monitor& m) const                             // UI thread
    {
        const uint32_t r = ran.load (std::memory_order_acquire);
        m.hits = hits.load (std::memory_order_relaxed); m.note_count = notes.load (std::memory_order_relaxed);
        m.hit_level = hitLevel.load (std::memory_order_relaxed); m.level = level.load (std::memory_order_relaxed);
        m.held = held.load (std::memory_order_relaxed);
        for (int i = 0; i < 4; ++i) m.note[i] = note[i].load (std::memory_order_relaxed);
        return r;
    }
};
inline MonTap gMonTap;
}
