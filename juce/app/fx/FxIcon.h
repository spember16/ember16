// [fxapps] The 57x57 picture of an effect for the picker tile / FX page header: its PNG (Def::iconFile, optional, in
// /root/data/sp16app_skin/) or its code-drawn icon (Def::icon) rasterised once, 4x4 supersampled, in stock's icon greys
// (p61xx_fxicon*_off: light 189,190,198 / dark 140,146,148). UI thread. Include after src/fxpage.h (image_t).
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>
#include "FxDef.h"
#include "../../../src/threads.h"

namespace fx
{
// [tidy4] the cache is shared with warmIcons' worker thread (a mutex: UI + worker only, never the audio thread)
struct IconCache
{
    struct Cached { IconFn f; image_t im; uint32_t px[57 * 57]; };
    std::mutex lock;
    Cached* items[kMaxDefs] {};
    int n = 0;
    static IconCache& get() { static IconCache c; return c; }
    const image_t* find (IconFn f) { for (int i = 0; i < n; ++i) if (items[i]->f == f) return &items[i]->im; return nullptr; }
};
inline void rasterInto (IconFn f, uint32_t* px)
{
    for (int y = 0; y < 57; ++y)
        for (int x = 0; x < 57; ++x)
        {
            int n1 = 0, n2 = 0;
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i)
                {
                    const int s = f ((float) x + (i + 0.5f) / 4.0f, (float) y + (j + 0.5f) / 4.0f);
                    n1 += s == 1; n2 += s == 2;
                }
            px[y * 57 + x] = n1 + n2 == 0 ? 0u : (uint32_t) ((n1 + n2) * 255 / 16) << 24 | (n1 >= n2 ? 0xbdbec6u : 0x8c9294u);
        }
}
inline const image_t* rasterIcon (IconFn f)
{
    auto& c = IconCache::get();
    {
        std::lock_guard<std::mutex> g (c.lock);
        if (const image_t* im = c.find (f)) return im;
    }
    auto* e = new IconCache::Cached();
    e->f = f; e->im.w = 57; e->im.h = 57; e->im.px = e->px;
    rasterInto (f, e->px);
    std::lock_guard<std::mutex> g (c.lock);
    if (const image_t* im = c.find (f)) { delete e; return im; }
    if (c.n >= kMaxDefs) { delete e; return nullptr; }
    c.items[c.n++] = e;
    return &e->im;
}
// [tidy4] rasterise the code-drawn icons once in the background (stock's SELECT FX opens in ~0.4 s; ours spent 1.8 s
// rasterising on the first open in the emulator): a worker thread, started once, a few seconds after boot
inline void warmIcons (std::vector<IconFn> fns)
{
    static std::atomic<bool> started { false };
    if (started.exchange (true)) return;
    std::thread ([fns] {
        thread_role ("worker");
        std::this_thread::sleep_for (std::chrono::seconds (4));
        for (auto f : fns) if (f != nullptr) rasterIcon (f);
    }).detach();
}

inline const image_t* iconImage (const Def* d)
{
    if (d == nullptr) return nullptr;
    if (d->iconFile != nullptr) if (const image_t* im = fx_own_picture (d->iconFile)) return im;
    return d->icon != nullptr ? rasterIcon (d->icon) : nullptr;
}
}
