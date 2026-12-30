// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] The 57x57 picture of an effect for the picker tile / FX page header. [fxicons3] Every effect we ship (the
// AIRWINDOWS set too, whatever its engine file draws) has its picture in src/fxicons.h, looked up by tree name / id.
// Others: a PNG (Def::iconFile, optional, in /root/data/sp16app_skin/) or a code-drawn icon (Def::icon: loaded sets we do
// not know, new MIDI FX), rasterised once, 4x4 supersampled, in the same three tones. lit = the current tile (three blues).
// UI thread. Include after src/fxpage.h (image_t).
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>
#include "FxDef.h"
#include "../../../src/threads.h"
extern "C" {
#include "../../../src/fxicons.h"
}

namespace fx
{
// [tidy4] the cache is shared with warmIcons' worker thread (a mutex: UI + worker only, never the audio thread)
struct IconCache
{
    struct Cached { IconFn f; bool lit; unsigned gen; image_t im; uint32_t px[57 * 57]; };
    static constexpr int kMax = kMaxDefs + 16;      // [fxicons3] + the lit ones
    std::mutex lock;
    Cached* items[kMax] {};
    int n = 0;
    static IconCache& get() { static IconCache c; return c; }
    Cached* find (IconFn f, bool lit) { for (int i = 0; i < n; ++i) if (items[i]->f == f && items[i]->lit == lit) return items[i]; return nullptr; }
};
inline void rasterInto (IconFn f, uint32_t* px, bool lit = false)
{
    const uint32_t c[3] = { fxicon_tone (1, lit), fxicon_tone (2, lit), fxicon_tone (3, lit) };
    for (int y = 0; y < 57; ++y)
        for (int x = 0; x < 57; ++x)
        {
            int n[4] {};
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i)
                    ++n[f ((float) x + (i + 0.5f) / 4.0f, (float) y + (j + 0.5f) / 4.0f) & 3];
            const int ink = n[1] + n[2] + n[3];
            px[y * 57 + x] = ink == 0 ? 0u : (uint32_t) (ink * 255 / 16) << 24 | c[n[1] >= n[2] && n[1] >= n[3] ? 0 : n[2] >= n[3] ? 1 : 2];
        }
}
// warm = from the worker: never touches a picture that is already out (a theme switch recolours those here, on the UI thread)
inline const image_t* rasterIcon (IconFn f, bool lit = false, bool warm = false)
{
    auto& c = IconCache::get();
    const unsigned gen = skin_generation();
    {
        std::lock_guard<std::mutex> g (c.lock);
        if (auto* e = c.find (f, lit))
        {
            if (! warm && e->gen != gen) { e->gen = gen; rasterInto (f, e->px, lit); skin_image_dirty (&e->im); }
            return &e->im;
        }
    }
    auto* e = new IconCache::Cached();
    e->f = f; e->lit = lit; e->gen = gen; e->im.w = 57; e->im.h = 57; e->im.px = e->px;
    rasterInto (f, e->px, lit);
    std::lock_guard<std::mutex> g (c.lock);
    if (auto* o = c.find (f, lit)) { delete e; return &o->im; }
    if (c.n >= IconCache::kMax) { delete e; return nullptr; }
    c.items[c.n++] = e;
    return &e->im;
}
// [tidy4] rasterise the code-drawn icons once in the background (stock's SELECT FX opens in ~0.4 s; ours spent 1.8 s
// rasterising on the first open in the emulator): a worker thread, started once, a few seconds after boot
// [fxicons3] only effects without a picture there are left here: fxicons.c unpacks a map in microseconds
inline void warmIcons (std::vector<IconFn> fns)
{
    static std::atomic<bool> started { false };
    if (fns.empty() || started.exchange (true)) return;
    std::thread ([fns] {
        thread_role ("worker");
        std::this_thread::sleep_for (std::chrono::seconds (4));
        for (auto f : fns) if (f != nullptr) rasterIcon (f, false, true);
    }).detach();
}

inline const image_t* iconImage (const Def* d, bool lit = false)
{
    if (d == nullptr) return nullptr;
    if (const int ic = fxicon_find (d->treeName()); ic >= 0) return fxicon_picture (ic, 57, lit ? 1 : 0);
    if (d->iconFile != nullptr) if (const image_t* im = fx_own_picture (d->iconFile)) return im;
    return d->icon != nullptr ? rasterIcon (d->icon, lit) : nullptr;
}
}
