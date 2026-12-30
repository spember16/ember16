// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxpic] DynTap.h's columns in the page's model (UI thread)
#pragma once
#include "DynTap.h"
extern "C" {
#include "../../../src/fxpage.h"
}

namespace fx
{
struct DynView
{
    int key = DynTap::kNone;
    uint32_t seen = 0;
    double due = 0.0;                                                   // when the next column belongs on the screen (a sleeping slot sends none)
    static float db (float x) { return x > 1.0e-5f ? 20.0f * std::log10 (x) : -100.0f; }
    static void clear (fxpage_model_t& vm)
    {
        for (int i = 0; i < FXDYN_N; ++i) { vm.dyn_in[i] = vm.dyn_out[i] = -100.0f; vm.dyn_gr[i] = 0.0f; }
        vm.dyn_now[0] = vm.dyn_now[2] = -100.0f; vm.dyn_now[1] = 0.0f; vm.dyn_live = 0;
    }
    void off (fxpage_model_t& vm) { if (key == DynTap::kNone) return; key = DynTap::kNone; gDynTap.want.store (key, std::memory_order_relaxed); clear (vm); }
    // k = the shown slot (kNone: no such picture); once per frame
    void tick (fxpage_model_t& vm, int k, double now)
    {
        if (k == DynTap::kNone) { off (vm); return; }
        if (k != key) { clear (vm); key = k; gDynTap.want.store (k, std::memory_order_relaxed); seen = gDynTap.written.load (std::memory_order_acquire); due = now; return; }
        constexpr double kCol = DynTap::kSamples / 44100.0;
        const uint32_t w = gDynTap.written.load (std::memory_order_acquire);
        int add = (int) std::min<uint32_t> (w - seen, DynTap::kRing / 2), quiet = 0;
        if (add > 0) due = now + 3 * kCol;                               // (blocks and frames do not line up: a little patience)
        else if (now > due) { quiet = std::min (8, 1 + (int) ((now - due) / kCol)); due += quiet * kCol; if (now - due > 0.5) due = now; }
        const int n = add + quiet;
        for (float* f : { vm.dyn_in, vm.dyn_gr, vm.dyn_out }) if (n > 0) std::memmove (f, f + n, sizeof (float) * (size_t) (FXDYN_N - n));
        float top[3] = { -100.0f, 0.0f, -100.0f };
        for (int i = 0; i < n; ++i)
        {
            const auto& c = gDynTap.ring[(w - (uint32_t) add + (uint32_t) i) & (DynTap::kRing - 1)];
            const int p = FXDYN_N - n + i;
            vm.dyn_in[p] = i < add ? db (c[0].load (std::memory_order_relaxed)) : -100.0f;
            vm.dyn_gr[p] = i < add ? c[1].load (std::memory_order_relaxed) : 0.0f;
            vm.dyn_out[p] = i < add ? db (c[2].load (std::memory_order_relaxed)) : -100.0f;
            top[0] = std::max (top[0], vm.dyn_in[p]); top[1] = std::min (top[1], vm.dyn_gr[p]); top[2] = std::max (top[2], vm.dyn_out[p]);
        }
        seen = w;
        const float fall = 26.0f * (float) (n * kCol);                   // the meters: up at once, 26 dB a second down
        vm.dyn_now[0] = std::max (top[0], vm.dyn_now[0] - fall); vm.dyn_now[2] = std::max (top[2], vm.dyn_now[2] - fall);
        vm.dyn_now[1] = std::min (top[1], std::min (0.0f, vm.dyn_now[1] + fall));
        int live = 0;
        for (int i = 0; i < FXDYN_N; ++i) live |= vm.dyn_in[i] > -72.0f || vm.dyn_out[i] > -72.0f || vm.dyn_gr[i] < -0.05f;
        vm.dyn_live = live;
    }
};
}
