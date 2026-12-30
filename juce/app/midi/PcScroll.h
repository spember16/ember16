// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pcscroll] PROGRAM CHANGE while scrolling (a tester's request, 2026-12-21): on a MIDI / TORAIZ AS-1 track's PROGRAM
// CHANGE popup (TrackPopPage), every selector step stores the program (stock's MidiOtherData programchange, nothing
// new in the file) and sends it (miditrack::sendBankProgram: BANK MSB, BANK LSB, PROGRAM CHANGE; an AS-1 track first
// its NRPN bank prefix) with no button push. The rate limit for a fast turn:
//   - a step sends at once when the last send is kGapSec (200 ms) old or older (slow, single steps: instant);
//   - steps faster than that wait; the newest one goes out kGapSec after the last send (a fast spin sends at most
//     5 program changes a second, and the program it stops on always goes out).
// Why 200 ms and not every step: each program change makes most hardware synths load a patch (tens of ms, some cut
// the sound or drop messages while they load) and the bank prefix is 3 to 7 messages; a 30-step spin sent step by
// step would queue ~100 messages on DIN. Why not only "after it settles": slow scrolling would then always lag.
// Plain C++; the caller gives the time.
#pragma once

namespace pcscroll
{
constexpr double kGapSec = 0.2;

struct Throttle
{
    int sent = -1;                   // the program out there (-1 = none sent from this popup)
    int want = -1;                   // the newest program asked for (-1 = not scrolled)
    double at = -1.0e9;              // when `sent` went out
    void reset() { *this = Throttle {}; }
    bool scrolled() const { return want >= 0; }
    bool pending() const { return want >= 0 && want != sent; }
    // a step to program v: true = send it now
    bool move (double now, int v)
    {
        want = v;
        if (v == sent || now - at < kGapSec) return false;
        sent = v; at = now;
        return true;
    }
    // every tick: true = the waiting program goes out now
    bool due (double now)
    {
        if (! pending() || now - at < kGapSec) return false;
        sent = want; at = now;
        return true;
    }
    // the popup closes (OK, BACK, a tap outside, the page left): true = the waiting program goes out now
    bool flush (double now)
    {
        if (! pending()) return false;
        sent = want; at = now;
        return true;
    }
};
}
