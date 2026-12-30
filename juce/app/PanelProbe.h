// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [dsfprobe] Opt-in panel RX probe (src/panelprobe.h): an empty file named sp16_panelprobe at the root of the boot stick
// turns it on for that session. The RX thread only records; this UI-thread side prints at most two lines a second (only
// when something moved): the three analog words, and every watched (undecoded) RX byte that changed. Plus, once, the
// known / watched ranges and the baseline of the watched bytes. Delete the file to turn it off.
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <cstdlib>
#include <JuceHeader.h>
#include "Log.h"
extern "C" {
#include "../../src/sp16.h"
}
#include "../../src/panelprobe.h"

namespace panelprobe
{
struct State { bool on = false, base = false; double t0 = 0.0, next = 0.0; int last[3] { -1, -1, -1 }; };
inline State& state() { static State s; return s; }
inline juce::File flagFile()
{
    const char* stick = std::getenv ("BOOTMENU_STICK");
    const juce::File root (stick != nullptr && *stick ? stick : PLAT_STICK_DIR);
    const auto f = root.getChildFile ("sp16_panelprobe");                  // an empty file; a ".txt" a Mac editor adds is fine
    return f.existsAsFile() ? f : root.getChildFile ("sp16_panelprobe.txt");
}
// once, after panel_open
inline void start (bool havePanel)
{
    if (! havePanel || ! flagFile().existsAsFile()) return;
    auto& s = state();
    s.on = true;
    s.t0 = s.next = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    panel_probe_enable (1);
    char line[600];
    pp_ranges_line (line, (int) sizeof line);
    logLine (line);
    logLine ("panelprobe: flag " + flagFile().getFullPathName() + " found; lines carry t = seconds since this line");
}
// UI tick (any rate)
inline void tick (double now)
{
    auto& s = state();
    if (! s.on || now < s.next) return;
    s.next = now + 1.0;
    static pprobe_t p;                                           // ~2 KB, UI thread only
    if (! panel_probe_take (&p, 1)) return;
    char buf[1200];
    if (! s.base) { s.base = true; pp_baseline_line (&p, buf, (int) sizeof buf); logLine (buf); }
    if (pp_report (&p, now - s.t0, 4, s.last, buf, (int) sizeof buf) > 0)
        for (auto& l : juce::StringArray::fromLines (buf)) if (l.isNotEmpty()) logLine (l);
}
}
