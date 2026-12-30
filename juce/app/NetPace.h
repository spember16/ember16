// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [netpace] The NETWORK AUDIO send schedule (juce/app/Vban.h), pure (no JUCE, no clock of its own: the caller passes
// the time; tools/netpace_test.cpp runs it for hours of simulated audio).
//
// Before: the sender polled every 1 ms (wait(1), ~1-2 ms real) and sent whatever was due "+96 samples ahead of the
// clock", so packets left as the FIFO filled: 64-frame audio blocks against 48-sample packets, plus a burst of every
// overdue packet after each late wake (2026-12-21: on BACKUP under load the sender, FIFO 60 below the FIFO 79
// helpers, was held back and sent in bursts; the receiver needed a bigger buffer).
//
// Now: packet k of a stream (its samples end at sample count s = (k + 1) x nbs) is due at t0 + s / rate. All streams
// carry the same samples per block, so one schedule serves all ([oneclock]); the sender sleeps until the next due time
// (absolute), so the spacing is nbs / rate (+ the wake-up jitter), computed from integer counts (no drift from adding
// intervals).
// t0 is set so the schedule runs `lag` samples behind the newest audio (lag = the largest audio block seen + kMargin):
// at a packet's due time its samples are already in the FIFO, even with the audio thread's normal jitter.
//
// The codec clock is not the CPU clock (the unit measured 44101.0 Hz against the Mac), so the schedule follows the
// audio, never the other way round:
//   - audio behind the schedule (a packet is due but its samples are not there): wait for them, then move t0 so the
//     schedule is `lag` behind the newest audio again ("nudge later"; large = an audio stall, counted as a re-anchor);
//   - audio ahead (the FIFO holds more than needed for a whole window): t0 moves earlier by half the surplus, at most
//     kSlew samples per 2 s window ("nudge earlier"), so the latency does not creep up.
// Each nudge makes ONE gap longer (later: up to one audio block + a 0.3 ms look, ~1.75 ms at 64 frames) or shorter
// (earlier: <= 0.36 ms). At 100 ppm codec-vs-CPU difference that is one such gap every ~10-15 s; the rest are exact.
// A packet sent more than kLateMs after its due time while its samples were there = a LATE send: the sender itself
// was held back (the starvation this fixes). It is counted, its lateness kept (max), and every overdue packet still
// goes out at once (late audio is no use to a receiver later).
#pragma once
#include <cstdint>

namespace netpace
{
struct Pacer
{
    double rate = 44100.0;
    int nbs = 48;                                   // samples per packet (every stream)
    static constexpr int kMargin = 32;              // samples of jitter room on top of one audio block (~0.7 ms)
    static constexpr double kLateMs = 2.0;          // later than this after its due time = a late send
    static constexpr double kWindowS = 2.0;         // the "audio ahead" window
    static constexpr int kStall = 1024;             // a nudge later of more than this = an audio stall (re-anchor)
    static constexpr int kSlew = 16;                // the most one "audio ahead" correction moves t0 (samples, ~0.36 ms)
    static constexpr int kMaxBlock = 512;           // the arrival step is learnt up to this

    // state
    double t0 = 0.0;                                // the schedule's origin (s)
    bool started = false;                           // t0 set (the first packet's samples arrived)
    int64_t sent = 0;                               // samples sent of stream 0 (the schedule's count)
    int block = 64;                                 // the largest step the audio arrives in (pushes, or several pushes
                                                    // at once: a 256-frame period rendered as 4 x 64; learnt in poll)
    int64_t lastArrived = -1;
    double lastPoll = -1.0;
    bool shortNow = false;                          // a packet was due and its samples were not there
    double winStart = -1.0;
    int64_t winMin = -1;                            // the smallest FIFO surplus seen at a due time in the window

    // counters (read by the sender thread for its log lines)
    int64_t packets = 0, late = 0, nudgesLater = 0, nudgesEarlier = 0, reanchors = 0;
    double lateMaxMs = 0.0, lateWorstMs = 0.0;     // lateMaxMs: since takeLateMax(); lateWorstMs: ever

    int lag() const { return block + kMargin; }
    // the due time of the packet ending at sample count s
    double dueOf (int64_t s) const { return t0 + (double) s / rate; }
    double nextDue() const { return dueOf (sent + nbs); }
    // how many samples of a stream that has sent `sentS` are due at `now` (whole packets)
    bool due (double now, int64_t sentS) const { return started && dueOf (sentS + nbs) <= now; }

    void reset() { lastArrived = -1; lastPoll = -1.0; started = false; t0 = 0.0; sent = 0; shortNow = false; winStart = -1.0; winMin = -1; }
    void seenBlock (int n) { if (n > block) block = n; }

    // start / re-anchor: the newest audio sample (count sent + ready) arrived about now; the schedule runs lag behind
    void anchor (double now, int ready) { t0 = now + (double) (lag() - (sent + ready)) / rate; }

    // stream 0 at time `now` with `ready` samples in its FIFO: whether to send one packet now. Call again after
    // each sent() until it says no. After a false, the caller sleeps until wakeAt().
    bool poll (double now, int ready)
    {
        {   // the arrival step: how much audio came between two looks close together (a held-back sender's long gap
            // would look like one big step: not counted)
            const int64_t arrived = sent + ready;
            if (lastArrived >= 0 && now - lastPoll < 0.003 && arrived - lastArrived > block)
                block = (int) (arrived - lastArrived < kMaxBlock ? arrived - lastArrived : kMaxBlock);
            lastArrived = arrived; lastPoll = now;
        }
        if (! started)
        {
            if (ready < nbs) return false;
            anchor (now, ready);
            started = true;
            winStart = now;
        }
        if (nextDue() > now)
        {
            if (ready >= nbs && ! shortNow) earlierCheck (now, ready);
            return false;
        }
        if (ready < nbs) { shortNow = true; return false; }             // audio behind the schedule: wait for it
        if (shortNow)
        {   // the samples came after their due time: follow the audio (t0 later), not a late send
            shortNow = false;
            const double before = nextDue();
            anchor (now, ready);
            if (nextDue() < before) t0 += before - nextDue();             // never earlier here
            const double moved = (nextDue() - before) * rate;
            if (moved > 0.5) { ++nudgesLater; if (moved > kStall) ++reanchors; }
            winStart = now; winMin = -1;
            if (nextDue() > now) return false;
            return true;
        }
        const double lateMs = (now - nextDue()) * 1000.0;
        if (lateMs > kLateMs)
        {
            ++late;
            if (lateMs > lateMaxMs) lateMaxMs = lateMs;
            if (lateMs > lateWorstMs) lateWorstMs = lateMs;
        }
        const int64_t surplus = (int64_t) ready - nbs;
        if (winMin < 0 || surplus < winMin) winMin = surplus;
        return true;
    }
    void sentOne() { sent += nbs; ++packets; }
    // when to look again after poll() said no: the next due time, or soon when waiting for late audio
    double wakeAt (double now) const
    {
        if (! started || shortNow) return now + 0.0003;                 // waiting for audio: 0.3 ms
        return nextDue();
    }
    double takeLateMax() { const double m = lateMaxMs; lateMaxMs = 0.0; return m; }

private:
    // audio ahead: over each window, the smallest surplus at a due time should stay near lag - block (the samples of
    // the block still arriving). More than one block above that = latency crept up: take half of it back.
    void earlierCheck (double now, int ready)
    {
        (void) ready;
        if (winStart < 0.0) { winStart = now; return; }
        if (now - winStart < kWindowS) return;
        const int64_t target = lag() - block;                          // = kMargin
        if (winMin > target + block)
        {
            int64_t back = (winMin - target) / 2;
            if (back > kSlew) back = kSlew;                            // slewed: no gap moves by more than ~0.36 ms
            t0 -= (double) back / rate;
            ++nudgesEarlier;
        }
        winStart = now; winMin = -1;
    }
};
}
