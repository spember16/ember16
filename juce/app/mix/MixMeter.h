// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midimixer] MIDI MIXER meter state (user 2026-11-30 "keep" = both bars), one per track, UI thread. Input: the
// sender's published word (midi::OutCore::meterWord: last note-on velocity, notes sounding, a note-on counter), taken
// from the real MIDI out path (after MIDI FX, MUTE and the NOTE/CC OUT switch). Output: what the two bars show.
//   VELOCITY: jumps to the note-on's velocity, holds while any note of the track sounds, then falls to 0 over kFall
//             (0.3 s) from the last note-off. A note that starts and ends between two frames (the counter moved, nothing
//             sounds) still jumps and falls.
//   NOTES HELD: the count of sounding notes (chords, ARP, ECHO of the MIDI FX show as more segments).
//   stuck: notes still sound while the transport is stopped and nothing changed for kStuck (4 s): the held bar turns
//          red so a hanging note is seen (a pad held that long while stopped shows it too - harmless).
// Plain C++ (no JUCE): tools/midimixer_test.cpp drives it with made-up words.
#pragma once
#include <cstdint>

namespace midimix
{
struct Meter
{
    static constexpr double kFall = 0.3, kStuck = 4.0;
    float level = 0.0f;                  // shown velocity 0..127
    int held = 0;
    bool stuck = false;

    // word = OutCore::meterWord; now in seconds; playing = transport runs. Returns true when the bars changed.
    bool step (uint32_t word, double now, bool playing)
    {
        const int vel = (int) (word & 0x7fu), h = (int) (word >> 7 & 0xffu);
        const uint16_t ons = (uint16_t) (word >> 16);
        const float l0 = level; const int h0 = held; const bool s0 = stuck;
        if (! seen) { seen = true; lastOns = ons; lastWord = word; changedAt = now; offAt = now - kFall; }
        if (word != lastWord) changedAt = now;
        const bool fresh = ons != lastOns;
        if (fresh || h > 0) { peak = (float) vel; level = peak; }
        if (h == 0 && (heldBefore > 0 || fresh)) offAt = now;          // the last note-off (or a note between frames)
        if (h == 0)
        {
            const double f = (now - offAt) / kFall;
            level = f >= 1.0 ? 0.0f : peak * (float) (1.0 - (f < 0.0 ? 0.0 : f));
        }
        held = h;
        stuck = h > 0 && ! playing && now - changedAt >= kStuck;
        heldBefore = h; lastOns = ons; lastWord = word;
        return (int) (level + 0.5f) != (int) (l0 + 0.5f) || held != h0 || stuck != s0;
    }
    void clear() { level = 0.0f; held = 0; stuck = false; seen = false; heldBefore = 0; peak = 0.0f; }

private:
    bool seen = false;
    uint16_t lastOns = 0;
    uint32_t lastWord = 0;
    int heldBefore = 0;
    float peak = 0.0f;
    double changedAt = 0.0, offAt = -1.0;
};

// the shared per-track meters (the TRACK MENU MIXER tile and the MIXER page are never shown together)
inline Meter* meters() { static Meter m[16]; return m; }
}
