// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxpic] The moving sound of a big picture page: asks the audio thread for the shown slot's input only while the page shows it,
// steps the spectrum at the animation rate and says what to repaint. The rules of docs/FX_PICTURES_PLAN.md: <= 20 a second, half that from
// 60 % load, standing still from the freeze level, no frame when nothing visibly moved, nothing at all once it is silent.
#pragma once
#include "SpecTap.h"
#include <cmath>
#include "../../../src/fxpage.h"

namespace fxvis
{
struct SpecTune { double hz = 0; bool noPaint = false, wide = false, free = false; };   // measuring only (test-drive builds: the "spec" command)
inline SpecTune tune;
// when a moving picture takes its next frame: at most hz, half from 60 % load, on the steps while the song plays (see SpecView::tick)
struct PicGate
{
    double at = -1.0;
    long long lastPart = -1;
    bool due (double now, double hz, int load, double pos, double bpm)
    {
        if (load >= 60) hz *= 0.5;
        const double dt = now - at;
        if (pos >= 0.0 && bpm > 0.0)
        {
            const double n = std::floor (15.0 / bpm * hz);
            const long long part = (long long) std::floor (pos * (n < 1.0 ? 1.0 : n));
            if (part == lastPart && dt < 0.25) return false;
            lastPart = part;
        }
        else if (dt < 1.0 / hz) return false;
        at = now;
        return true;
    }
};
// [pushlook2] who wants the one tap: 0 the SP-16's page, 1 Push's own page. The SP-16 goes first. true = `side` has it. UI thread
inline bool specWant (int side, int key)
{
    static int want[2] = { fx::SpecTap::kNone, fx::SpecTap::kNone };
    want[side] = key;
    const int k = want[0] != fx::SpecTap::kNone ? want[0] : want[1];
    if (fx::gSpecTap.want.load (std::memory_order_relaxed) != k) fx::gSpecTap.want.store (k, std::memory_order_relaxed);
    return key != fx::SpecTap::kNone && k == key;
}
struct SpecView
{
    fx::Spectrum sp;
    double at = 0.0;
    int key = fx::SpecTap::kNone;
    long long lastPart = -1;
    unsigned frames = 0, held = 0;                                      // log / tests

    void off (fxpage_model_t& vm)
    {
        if (key == fx::SpecTap::kNone) return;
        key = fx::SpecTap::kNone;
        specWant (0, key);
        sp.clear(); vm.spec_on = 0;
    }
    // show = the page is up with a big graph; run = it may move now (no popup, ANIMATED FX ICONS on). returns how many boxes r (x, y, w, h) to repaint
    // pos / bpm: while the song plays (pos >= 0, in steps) the frames fall on the steps and an even part between them, so they go out together
    // with the header's BAR:BEAT:STEP: 16 screen updates a second instead of 26 (each one costs the audio memory time)
    static constexpr int kRects = fx::Spectrum::kParts;
    int tick (fxpage_model_t& vm, int k, bool show, bool run, double now, double hz, int load, int freeze, int r[kRects][4], double pos = -1.0, double bpm = 0.0)
    {
        if (! show || k < 0) { off (vm); return 0; }
        if (k != key)
        {
            const bool had = vm.spec_on != 0;
            key = k; sp.clear(); vm.spec_on = 0; at = now;
            specWant (0, k);
            if (had) { whole (r[0]); return 1; }
            return 0;
        }
        if (tune.hz > 0) hz = tune.hz;
        const double dt = now - at;
        if (load >= 60) hz *= 0.5;
        if (! run) return 0;
        if (pos >= 0.0 && bpm > 0.0 && ! tune.free)
        {
            const double n = std::floor (15.0 / bpm * hz);
            const long long part = (long long) std::floor (pos * (n < 1.0 ? 1.0 : n));
            if (part == lastPart && dt < 0.25) return 0;
            lastPart = part;
        }
        else if (dt < 1.0 / hz) return 0;
        at = now;
        if (load >= freeze) { ++held; return 0; }
        if (! sp.step (fx::gSpecTap, (float) (dt > 0.2 ? 0.2 : dt))) return 0;
        std::memcpy (vm.spec, sp.col, sizeof vm.spec);
        vm.spec_on = sp.any ? 1 : 0;
        ++frames;
        if (tune.noPaint) return 0;
        const float w = (FXBIG_W - 2.0f) / (FXSPEC_N - 1), dbPt = (float) (FXBIG_N - 1) / (FXSPEC_N - 1);
        int n = 0;
        for (int p = 0; p < fx::Spectrum::kParts; ++p)                      // only the columns that moved, each part as high as it needs (area = memory time)
        {
            const int a = tune.wide ? p * FXSPEC_N / kRects : sp.c0[p], b = tune.wide ? (p + 1) * FXSPEC_N / kRects - 1 : sp.c1[p];
            if (b < a) continue;
            float up = 0;                                                    // the curve lifts what comes out
            for (int i = (int) ((float) (a > 0 ? a - 1 : 0) * dbPt); i < FXBIG_N && i <= (int) ((float) (b + 1) * dbPt) + 1; ++i) up = vm.curve_db[i] > up ? vm.curve_db[i] : up;
            const int x0 = (int) ((float) (a - 1) * w) - 2, x1 = (int) ((float) (b + 1) * w) + 3;
            const int y = (int) (FXBIG_Y + FXBIG_H - 1.5f - (sp.tops[p] + up / FXSPEC_DB) * (FXBIG_H * 0.72f)) - 3;
            int* q = r[n++];
            q[0] = FXBIG_X + 1 + (x0 < 0 ? 0 : x0); q[1] = y < FXBIG_Y + 1 ? FXBIG_Y + 1 : y;
            q[2] = FXBIG_X + 1 + (x1 > FXBIG_W - 2 ? FXBIG_W - 2 : x1) - q[0]; q[3] = FXBIG_Y + FXBIG_H - 1 - q[1];
        }
        return n;
    }
    static void whole (int r[4]) { r[0] = FXBIG_X; r[1] = FXBIG_Y; r[2] = FXBIG_W; r[3] = FXBIG_H; }
};
static_assert (fx::Spectrum::kCols == FXSPEC_N, "one column per point of the picture");
}
