// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// MIDI clock follower (MIDI 1.0 real-time messages): 24 clocks a beat, START (0xFA) / CONTINUE (0xFB) / STOP (0xFC),
// SONG POSITION POINTER (0xF2, in 16th notes = our steps). Plain C++ so it can be tested on the Mac.
//
// Behaviour:
//  - tempo: least-squares slope over the last up-to-96 clock times (4 beats), restarted when an interval jumps by
//    more than 15 % (tempo change); reported once 6 clocks are in. Display value has hysteresis (no 0.01 flicker).
//  - START: the next clock is the downbeat -> start(pos 0). CONTINUE: next clock -> start(at the song position).
//  - every 24 clocks (a beat) -> beat(beatInBar) for the bar lock, counted from the song position.
//  - STOP -> stop(). Clocks without START (master stopped but sending clock): tempo only.
//  - [clockfix] (unit test 2026-12-14 against a Reliq: steady tempo locked to +-0.8 ms, but a 3-beat glide 128 -> 115
//    left us 31 ms out for ~7 beats: the 4-beat fit lags a glide). Now:
//      * a 12-tick (half-beat) fit runs beside the long one; when it disagrees by more than the threshold for 12 ticks
//        in a row, the history is cut to those 12 ticks (the long fit then widens again by itself, back to 4 beats).
//        Threshold = max (0.3 %, 4 x the short fit's own noise from the measured tick jitter), so a jittery source
//        (USB from a computer, a MIDI merger) does not trip it;
//      * onStep (stepInBar 0..15, tick time) every 6 clocks = every 16th: the engine locks its phase per step instead
//        of per beat (4x as often).
#pragma once
#include <cmath>
#include <cstdint>
#include <functional>

class MidiClock
{
public:
    std::function<void (int pos16)> onStartAt;      // start the pattern at this step (0 = top)
    std::function<void()> onStop;
    std::function<void (int beatInBar)> onBeat;     // 1..4, on the clock that starts that beat
    std::function<void (double bpm)> onTempo;       // precise estimate, every clock once valid
    std::function<void (int stepInBar, double t)> onStep;   // [clockfix] every 16th while running (the clock's time)

    void start (double) { songPos16 = 0; armed = true; }
    void cont (double) { armed = true; }
    void stop (double) { armed = false; running = false; if (onStop) onStop(); }
    void songPosition (int sixteenths) { if (! running) songPos16 = sixteenths; }

    double lastTick() const { return lastT; }        // [clockfix] the time of the clock being handled (START: the downbeat)
    void clock (double t)
    {
        lastT = t;
        addTime (t);
        if (armed)
        {
            armed = false; running = true; ticks = 0;
            if (onStartAt) onStartAt (songPos16);
            if (songPos16 % 4 == 0 && onBeat) onBeat (songPos16 / 4 % 4 + 1);
            if (onStep) onStep (songPos16 % 16, t);
        }
        else if (running)
        {
            ++ticks;
            if (ticks % 6 == 0) ++songPos16;
            if (ticks % 6 == 0 && songPos16 % 4 == 0 && onBeat) onBeat (songPos16 / 4 % 4 + 1);
            if (ticks % 6 == 0 && onStep) onStep (songPos16 % 16, t);
        }
        if (n >= 6 && onTempo) onTempo (bpm);
    }

    bool isRunning() const { return running; }
    bool tempoValid() const { return n >= 6; }
    int window() const { return n; }                                        // [clockfix] ticks in the fit (tests)
    int cuts() const { return nCuts; }                                      // [clockfix] glide cuts so far (tests)
    double tempo() const { return bpm; }

    // for the display: changes only when the estimate moves by 0.02 or more
    double shownTempo()
    {
        const double r = std::round (bpm * 100.0) / 100.0;
        if (std::abs (r - shown) >= 0.02 || shown == 0.0) shown = r;
        return shown;
    }

private:
    static constexpr int kMax = 96;
    double times[kMax] {};
    int n = 0, head = 0;
    double bpm = 0.0, shown = 0.0;
    bool armed = false, running = false;
    int ticks = 0, songPos16 = 0;
    double jitVar = 0.0;                                   // [clockfix] EMA of (tick interval - expected)^2, s^2
    int over = 0, nCuts = 0, jumpRun = 0;
    double lastT = 0.0;
    static constexpr int kShort = 12;
    // slope (s per tick) of the last m points
    double slope (int m) const
    {
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        const double t0 = times[(head + kMax - m) % kMax];
        for (int i = 0; i < m; ++i)
        {
            const double y = times[(head + kMax - m + i) % kMax] - t0;
            sx += i; sy += y; sxx += (double) i * i; sxy += i * y;
        }
        const double den = m * sxx - sx * sx;
        return den > 0.0 ? (m * sxy - sx * sy) / den : 0.0;
    }

    void addTime (double t)
    {
        if (n > 0)
        {
            const double last = times[(head + kMax - 1) % kMax];
            const double dt = t - last;
            if (dt <= 0.0) return;
            if (n >= 3 && bpm > 0.0)
            {
                const double expect = 60.0 / (bpm * 24.0);
                { const double e = std::min (std::abs (dt - expect), 0.01); jitVar += 0.02 * (e * e - jitVar); }   // [clockfix]
                // tempo jump: start over - [clockfix] only when the interval is off by more than the jitter can explain
                // (6 sigma of the measured interval jitter) and that happens twice in a row (1.5 ms-jitter USB clock
                // tripped the plain 15 % rule every few ticks: the tempo swung by 10 BPM)
                const double off = std::abs (dt - expect);
                if (off > 0.15 * expect && off > 0.004 && off > 6.0 * std::sqrt (jitVar))
                {
                    if (++jumpRun >= 2) { times[0] = last; n = 1; head = 1; jumpRun = 0; }
                }
                else jumpRun = 0;
            }
            if (dt > 1.0) { n = 0; head = 0; }                    // long gap: start over
        }
        times[head] = t; head = (head + 1) % kMax; if (n < kMax) ++n;
        if (n < 2) return;
        // least squares: time = a + b * index
        double b = slope (n);
        if (n >= 2 * kShort && b > 0.0)
        {   // [clockfix] a glide / tempo change: the last half-beat disagrees with the long fit, for a half-beat in a row
            const double bs = slope (kShort);
            const double sigT = std::sqrt (jitVar * 0.5);                  // per-tick time jitter from interval jitter
            const double thr = std::max (0.003, 4.0 * sigT * 0.0836 / b);   // 0.0836 = sqrt (12 / (m^3 - m)), m = 12
            const double dev = bs > 0.0 ? std::abs (bs - b) / b : 0.0;
            if (dev > thr) ++over; else over = 0;
            if (over >= (dev > 4.0 * thr ? kShort / 2 : kShort))          // a big change: cut after a quarter beat
            {
                // keep the last kShort times only, in order at the ring's start
                double keep[kShort];
                for (int i = 0; i < kShort; ++i) keep[i] = times[(head + kMax - kShort + i) % kMax];
                for (int i = 0; i < kShort; ++i) times[i] = keep[i];
                n = kShort; head = kShort % kMax; over = 0; ++nCuts;
                b = slope (n);
            }
        }
        if (b > 0.0) bpm = 60.0 / (b * 24.0);
    }
};
