// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// PLAITS' own screen ("Night Lab"): one pixel scene per model on a 260 x 95 canvas (scene.h, docs/ENGINES.md 5c).
// UI thread only. It reads the instrument through Shown, relaxed atomics the audio thread stores (no lock, no wait; a
// closed screen: nothing is published but the parameter values, which only change when a knob, lock or LFO moves them).
// Memory: allocated when the screen opens, freed when it closes.
#pragma once
#include <atomic>
#include <stdint.h>
#include "../../../juce/app/engines/e16_engine.h"

struct Shown
{
    std::atomic<float> v[64];                           // every parameter as the voices use it (locks and LFO included)
    std::atomic<uint32_t> notes;                        // notes started (a counter)
    std::atomic<int> key, held;                         // the last note, voices with their key down
    std::atomic<float> level;                           // the loudest voice, 0..1, falling slowly
    std::atomic<int> open;                              // 1 = a screen looks at it
};
struct PScreenIds { int model, harmonics, timbre, morph, decay; const char* const* names; int models; };

struct PScreen;
PScreen* pscreen_create (const Shown*, const e16_host*, const PScreenIds&);
void pscreen_destroy (PScreen*);
void pscreen_state (PScreen*, const e16_screen_state*);
uint32_t pscreen_render (PScreen*, uint32_t* px, int stride, uint32_t now_ms, bool full, e16_rect* dirty, uint32_t max_dirty);
bool pscreen_touch (PScreen*, int phase, int x, int y);
bool pscreen_turn (PScreen*, int delta);
bool pscreen_push (PScreen*);
int pscreen_captions (PScreen*, e16_caption*, int most);
