// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Ableton Link for the step sequencer (Ableton's Link library, GPL-2.0-or-later: ~/code/ableton-link).
// Plain C++ (no JUCE) so it can be tested on the Mac against other Link peers.
//
// Model: 16 steps a bar, 4 steps a beat, quantum = 4 beats (one bar).
//  - tempo: the session's tempo; a local change (encoder) is pushed to the session
//  - phase: our position in the bar is pulled onto the session's bar phase (small errors smoothly, big ones snap)
//  - start/stop sync: PLAY/STOP here start/stop the session; a peer's start/stop starts/stops us, on the bar
// Everything below process() runs on the audio thread; the setters are lock-free requests from the UI thread.
#pragma once
// [linkwire] On the unit's eglibc 2.13 (ARM), htons / htonl are macros whose value is an int, and Link serialises
// "the size of what htons returns": every uint16 (the discovery header's group id, the measurement endpoint's port)
// went out as 4 bytes, so Ableton Live could not parse our announcements (peers never measured, "0 Links"; captured
// 2026-12-16). The plain functions have the exact uint16_t / uint32_t types.
#if defined (__linux__)
 #include <netinet/in.h>
 #undef htons
 #undef ntohs
 #undef htonl
 #undef ntohl
#endif
#include <ableton/Link.hpp>
#include <atomic>
#include <chrono>
#include <cmath>

class LinkSync
{
public:
    static constexpr double kQuantum = 4.0;

    explicit LinkSync (double bpm) : link (bpm) { link.enableStartStopSync (true); }

    void setEnabled (bool on) { link.enable (on); }
    bool isEnabled() const { return link.isEnabled(); }
    size_t peers() { return link.numPeers(); }

    // UI thread requests
    void requestTempo (double bpm) { pendingTempo.store (bpm); }
    void requestPlay (bool on) { pendingPlay.store (on ? 1 : 2); }

    struct Block
    {
        double tempo;          // in: our tempo; out: the session tempo
        bool playing;          // in: our transport; out: what it should be
        bool startOnBar;       // out: we just started from the session: begin at the bar position below
        double posSteps;       // in: our position (steps, continuous); out: corrected position
    };

    // Once per audio block. hostTimeOfBlock = when this block's first frame reaches the outputs (Link clock, us).
    void process (Block& b, std::chrono::microseconds outputTime, double blockSec)
    {
        auto state = link.captureAudioSessionState();
        bool commit = false;
        b.startOnBar = false;

        if (const double t = pendingTempo.exchange (0.0); t > 0.0) { state.setTempo (t, outputTime); commit = true; }
        if (const int p = pendingPlay.exchange (0); p != 0)
        {
            if (p == 1) state.setIsPlayingAndRequestBeatAtTime (true, outputTime, 0.0, kQuantum);   // start on a bar
            else state.setIsPlaying (false, outputTime);
            commit = true;
        }
        if (commit) link.commitAudioSessionState (state);

        b.tempo = state.tempo();
        const bool sessionPlaying = state.isPlaying();
        const double beat = state.beatAtTime (outputTime, kQuantum);
        if (sessionPlaying && ! b.playing)
        {
            // start the pattern from its top on a downbeat: now if we are inside the first step of a bar, else wait
            const double inBar = std::fmod (beat, kQuantum);
            if (beat >= 0.0 && inBar < 0.25)
            {
                b.playing = true; b.startOnBar = true;
                b.posSteps = inBar * 4.0;
            }
            return;
        }
        if (! sessionPlaying && b.playing) { b.playing = false; return; }
        if (! b.playing) return;

        // phase lock: where the session says we are in the bar vs where we are
        const double target = state.phaseAtTime (outputTime, kQuantum) * 4.0;   // 0..16 steps
        double err = target - std::fmod (b.posSteps, 16.0);
        while (err > 8.0) err -= 16.0;
        while (err < -8.0) err += 16.0;
        if (std::abs (err) > 2.0) b.posSteps += err;                    // more than half a beat out: snap
        else b.posSteps += err * std::min (1.0, blockSec / 0.25);       // else pull in with a 250 ms time constant
    }

    std::chrono::microseconds now() const { return link.clock().micros(); }

private:
    ableton::Link link;
    std::atomic<double> pendingTempo { 0.0 };
    std::atomic<int> pendingPlay { 0 };
};
