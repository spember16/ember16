// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [motionrec] MOTION RECORD on screen (user-approved 2026-12-01, docs/STEP_LOCKS.md 8.9): the dock marks (cyan "M",
// red dot while recording, grey when OFF), the dock value following the lane while it plays (cyan value + gauge), and
// SHIFT + tap a dock cell = CLEAR that lane (the shell asks first). A page fills `dest` per cell (0 = no destination),
// calls update() from its tick (true = repaint the dock) and walk() after its dock; values: has[i] / val[i].
#pragma once
#include "../AppContext.h"
#include "../Sequencer.h"
#include "Motion.h"
#include "../Features.h"   // [package]
extern "C" {
#include "../../../src/trackmenu.h"
}

namespace motionui
{
constexpr uint32_t kCyan = TM_MOTION_CYAN;
struct Dock
{
    int t = -1;
    int dest[6] {};
    int st[6] {};                            // Sequencer::motionState
    bool has[6] {};                          // the lane plays now: val[i] is its value
    float val[6] {};
    uint64_t sig = 0;
    void clear() { for (auto& d : dest) d = 0; }
    bool update (AppContext& app)
    {
        uint64_t h = 1469598103934665603ull;
        for (int i = 0; i < 6; ++i)
        {
            st[i] = app.seq != nullptr && dest[i] != 0 && t >= 0 ? app.seq->motionState (t, dest[i]) : 0;
            has[i] = st[i] == 1 && app.engine.motionPlayer().shown (t, dest[i], val[i]);
            h = (h ^ (uint64_t) (st[i] * 2 + (has[i] ? 1 : 0))) * 1099511628211ull;
            if (has[i]) h = (h ^ (uint64_t) (int64_t) std::lround (val[i] * 4.0f)) * 1099511628211ull;
        }
        if (h == sig) return false;
        sig = h;
        return true;
    }
    void walk (emit_fn e, void* c) const { trackmenu_motion_tags (st, e, c); }   // ([package] motion off: marks only for lanes a project already has)
    // the cell's value text / gauge follow the lane (cyan); returns true when it did
    template <typename Fmt> bool follow (knob_view_t& k, int i, Fmt&& fmt) const
    {
        k.vcolor = 0;
        if (i < 0 || i > 5 || ! has[i]) return false;
        fmt (val[i], k);
        k.vcolor = kCyan;
        return true;
    }
};
}
