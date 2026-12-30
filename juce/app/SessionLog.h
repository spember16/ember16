// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [xrunlog] One summary line per session at a clean quit and before standby closes the log: how long, the AUDIO CORES
// mode, xruns / capture glitches / trouble bursts / the worst block (src/audio.c audio_session_line) and EMBERLINE's
// packets / late sends / FIFO drops / audio stalls (vban::session(), over every sender of the session). Timestamped.
#pragma once
#include <JuceHeader.h>
#include "../../src/xrunlog.h"
#include "Vban.h"
#include "Log.h"

// src/audio.c (src/sp16.h); Mac tests that compile this without audio.c get the weak stand-in (as AudioProbe.h)
extern "C" int audio_session_line (char* buf, int len);
extern "C" __attribute__((weak)) int audio_session_line (char* buf, int len) { return std::snprintf (buf, (size_t) len, "no audio"); }

namespace sessionlog
{
// the session's start (monotonic): touched once at app start (Main), else at the first summary
inline double startMono() { static const double t = xl_mono(); return t; }
inline juce::String hms (double s)
{
    const int t = (int) s;
    return juce::String (t / 3600) + "h" + juce::String ((t / 60) % 60).paddedLeft ('0', 2) + "m" + juce::String (t % 60).paddedLeft ('0', 2) + "s";
}
inline void summary (const char* why, bool haveAudio, const juce::String& cores)
{
    char a[480] = "no audio";
    if (haveAudio) audio_session_line (a, (int) sizeof a);
    char st[64];
    const double now = xl_mono();
    xl_stamp (st, (int) sizeof st, now);
    auto& z = vban::session();
    logLine ("[xrunlog] session summary (" + juce::String (why) + ") at " + juce::String (st) + ", up " + hms (now - startMono())
             + ", AUDIO CORES " + cores + ": " + juce::String (a) + "; EMBERLINE packets " + juce::String ((juce::int64) z.packets.load())
             + ", late sends " + juce::String ((juce::int64) z.late.load()) + " (worst " + juce::String (z.lateWorstUs.load() / 1000.0, 1)
             + " ms), FIFO drops " + juce::String ((juce::int64) z.droppedFrames.load()) + " frames, audio stalls "
             + juce::String ((juce::int64) z.stalls.load()) + ", schedule nudges " + juce::String ((juce::int64) z.nudges.load()));
}
}
