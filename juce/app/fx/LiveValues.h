// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [modvis] The values an FX slot's DSP really uses (knob + step lock / glide / LATCH / RING + LFO / ENV / aftertouch /
// touch strip), published by the audio side for the FX page and the TRACK MENU FX dock (live knob marker, pictures).
//
// One writer (the audio code that runs the slot: fx::Host::runLive for a track - whichever core renders that track this
// block - or mix::MixBus::finish), any number of UI readers. Lock-free seqlock over relaxed atomics, no allocation:
//   - publish(): only when a value changed (the caller tracks that), seq odd -> payload -> seq even;
//   - tick(): once per block the slot ran (a plain counter the UI watches: unchanged for a while = the slot sleeps);
//   - read(): retry while the writer is inside (bounded), false = no consistent copy this time (keep the last one).
// Read-only for the audio maths: nothing here feeds back into the DSP (bit-identical output).
#pragma once
#include <atomic>
#include <cstdint>
#include "FxUnit.h"

namespace fx
{
struct LiveValues
{
    std::atomic<uint32_t> seq { 0 };
    std::atomic<uint32_t> loadSeq { 0 };          // the slot load these values belong to (fx::SlotLoad::seq), 0 = none
    std::atomic<uint32_t> moved { 0 };            // bit k: value k differs from the slot's own knob value (modulated / locked)
    std::atomic<int32_t> v[kMaxParams] {};
    std::atomic<uint32_t> blocks { 0 };           // blocks the slot ran (UI: unchanged = asleep)

    // ---- audio side (single writer) ----
    void publish (const int32_t* values, int n, uint32_t movedMask, uint32_t ofLoad)
    {
        const uint32_t s = seq.load (std::memory_order_relaxed);
        seq.store (s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);
        for (int k = 0; k < n && k < kMaxParams; ++k) v[k].store (values[k], std::memory_order_relaxed);
        moved.store (movedMask, std::memory_order_relaxed);
        loadSeq.store (ofLoad, std::memory_order_relaxed);
        seq.store (s + 2, std::memory_order_release);
    }
    void tick() { blocks.store (blocks.load (std::memory_order_relaxed) + 1, std::memory_order_relaxed); }

    // ---- UI side ----
    struct Snap { int32_t v[kMaxParams] {}; uint32_t moved = 0, loadSeq = 0; };
    bool read (Snap& out) const
    {
        for (int tries = 0; tries < 8; ++tries)
        {
            const uint32_t s0 = seq.load (std::memory_order_acquire);
            if (s0 & 1u) continue;
            Snap t;
            for (int k = 0; k < kMaxParams; ++k) t.v[k] = v[k].load (std::memory_order_relaxed);
            t.moved = moved.load (std::memory_order_relaxed);
            t.loadSeq = loadSeq.load (std::memory_order_relaxed);
            std::atomic_thread_fence (std::memory_order_acquire);
            if (seq.load (std::memory_order_relaxed) == s0) { out = t; return true; }
        }
        return false;
    }
    uint32_t ran() const { return blocks.load (std::memory_order_relaxed); }
};
}
