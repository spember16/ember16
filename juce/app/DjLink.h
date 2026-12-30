// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Pro DJ Link beat packets (UDP 50001, type 0x28, 0x60 bytes; Deep Symmetry's protocol analysis,
// djl-analysis.deepsymmetry.org/djl-analysis/beats.html). Plain C++ so it can be tested on the Mac.
//   0x00 magic "Qspt1WmJOL"   0x0a type 0x28   0x21 device number (0x21 = mixer)
//   0x24 ms to next beat (at normal speed)   0x54 pitch, big-endian, 0x00100000 = normal speed
//   0x5a BPM x 100 (track BPM; effective = BPM x pitch)   0x5c beat within bar 1..4
// Beat packets do not say who is master. The mixer relays the master's BPM and beat, so we follow the mixer when we
// hear one, else the lowest-numbered player that is sending beats.
#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>

struct LinkBeat
{
    int device = 0;          // sender's device number
    double bpm = 0.0;        // effective tempo (track BPM x pitch), two decimals as sent
    int beatInBar = 0;       // 1..4
    double msToNextBeat = 0; // at the effective tempo
};

inline bool parseLinkBeat (const uint8_t* p, size_t n, LinkBeat& out)
{
    static const uint8_t magic[10] = { 0x51, 0x73, 0x70, 0x74, 0x31, 0x57, 0x6d, 0x4a, 0x4f, 0x4c };
    if (n < 0x60 || std::memcmp (p, magic, 10) != 0 || p[0x0a] != 0x28) return false;
    auto be32 = [p] (int o) { return (uint32_t) p[o] << 24 | (uint32_t) p[o + 1] << 16 | (uint32_t) p[o + 2] << 8 | p[o + 3]; };
    const uint32_t pitch = be32 (0x54);
    const unsigned bpm100 = (unsigned) p[0x5a] << 8 | p[0x5b];
    const int bib = p[0x5c];
    if (bpm100 == 0 || bpm100 == 0xffff || bib < 1 || bib > 4) return false;
    const double speed = (double) pitch / (double) 0x100000;
    out.device = p[0x21];
    out.bpm = bpm100 / 100.0 * (speed > 0.0 ? speed : 1.0);
    out.beatInBar = bib;
    const uint32_t nb = be32 (0x24);
    out.msToNextBeat = nb == 0xffffffffu ? -1.0 : nb / (speed > 0.0 ? speed : 1.0);
    return true;
}

// Which sender to follow: the mixer if we have heard one in the last 2 s, else the lowest player number heard.
class LinkSource
{
public:
    // returns true if this beat comes from the device we follow
    bool accept (const LinkBeat& b, double nowSec, int pick = 0)   // [tidy2] pick 1..4 = MASTER PLAYER SELECT
    {
        if (b.device == 0x21) lastMixer = nowSec;
        if (pick > 0) { current = pick; return b.device == pick; }
        const bool mixerAlive = nowSec - lastMixer < 2.0;
        if (mixerAlive) { current = 0x21; return b.device == 0x21; }
        if (current == 0 || current == 0x21 || nowSec - lastFromCurrent > 2.0 || b.device < current) current = b.device;
        if (b.device == current) { lastFromCurrent = nowSec; return true; }
        return false;
    }
    int following() const { return current; }
private:
    double lastMixer = -100.0, lastFromCurrent = -100.0;
    int current = 0;
};

// Phase lock for the step sequencer (16 steps a bar, 4 per beat). Runs on the audio thread.
// pos = our continuous position in steps; on a beat from the master (beatInBar b) the target is the nearest position
// with pos mod 16 == (b - 1) * 4. Small errors are pulled in by half per beat (smooth, no audible jump); errors over
// two steps (e.g. just started, or the DJ jumped) snap.
struct BeatLock
{
    // returns the correction in steps to add to our position
    // barLock false = BEAT SYNC: only the beat is aligned (any step that starts a beat), not the bar's first beat.
    static double correction (double posSteps, int beatInBar, bool barLock = true)
    {
        const double span = barLock ? 16.0 : 4.0;
        const double target = barLock ? (beatInBar - 1) * 4.0 : 0.0;
        double err = target - std::fmod (posSteps, span);
        while (err > span / 2) err -= span;
        while (err < -span / 2) err += span;
        if (std::abs (err) > 2.0) return err;            // snap
        return err * 0.5;                                 // pull in
    }
    // [clockfix] MIDI clock: the same per 16th - target = the clock's step in the bar (fractional: the time since the
    // tick arrived is added by the caller), the error wrapped to +-8 steps; snap over 2 steps, else pull in by half
    static double stepCorrection (double posSteps, double targetInBar)
    {
        double err = targetInBar - std::fmod (posSteps, 16.0);
        while (err > 8.0) err -= 16.0;
        while (err < -8.0) err += 16.0;
        if (std::abs (err) > 2.0) return err;
        return err * 0.5;
    }
};
