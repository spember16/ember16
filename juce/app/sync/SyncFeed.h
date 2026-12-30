// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// What the header shows for an outside tempo source (Pro DJ Link now, MIDI clock next): last time it delivered a beat
// or clock, its tempo, and who sent it. Written by the source's thread, read by the UI.
#pragma once
#include <atomic>
struct SyncFeed
{
    std::atomic<double> lastBeatSec { -100.0 }, bpm { 0.0 };
    std::atomic<int> device { 0 };
    const char* name = "";
    double timeoutSec = 2.0;                 // this long without beats = lost
    bool drivesTransport = false;            // the source starts/stops our transport itself (MIDI START/STOP)
    // [tidy2] PRO DJ LINK MASTER PLAYER SELECT: 0 AUTO (mixer, else the lowest player), 1..4 that player only (UI
    // writes); playerSeen[n-1] = last beat heard from player n (source thread writes)
    std::atomic<int> masterPick { 0 };
    std::atomic<double> playerSeen[4] { { -100.0 }, { -100.0 }, { -100.0 }, { -100.0 } };
    virtual ~SyncFeed() = default;
};
