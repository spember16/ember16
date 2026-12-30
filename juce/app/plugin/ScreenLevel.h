// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [plaits-screen] SOUND ALWAYS WINS: how much an engine's low-resolution screen may move, from the app's own audio load
// (CpuMeter::loadPct, the header's number) and its late blocks. No JUCE: tools/plaits_screen_test.cpp runs it.
//   FULL 30 fps, all moves | STILL 15 fps, the water stands | POSES 10 fps, three poses | LIGHTS 8 fps, only lights |
//   PAUSED no frames (a new model / a held step still shows, 2 a second at most)
// Cheaper at once (as many levels as the load asks for; a late block = one level cheaper for kLateHold); dearer again one
// level at a time, only after the load stayed kBack points below that level's threshold for kCalm seconds: no flicker.
// TUNING ON THE UNIT without a build: the settings attribute screenLevel (sp16app_settings.xml, read at start) or the
// file /tmp/sp16_screenlevel (looked at every 2 s while such a screen is open): "0".."4" = that level forced,
// "auto" = the rule below, "auto 80 86 91 95" = the rule with these four thresholds (percent).
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace plug
{
struct ScreenLevel
{
    enum Level { Full = 0, Still, Poses, Lights, Paused, kLevels };
    static const char* name (int l) { static const char* const n[] = { "FULL", "STILL", "POSES", "LIGHTS", "PAUSED" }; return n[std::max (0, std::min (4, l))]; }
    // ---- the constants to tune ----
    // unit 2026-12-22 (6.12, PLAITS + DREAMS + 11 FX tracks, header load 57..81 %): with 55 / 68 / 78 / 90 the screen sat in POSES (4..9
    // frames in 10 s, "the animation seems to give up"); with these it ran FULL at 28 frames a second, no late block, no xrun.
    // A late block still makes it one level cheaper at once
    static constexpr int kUp[4] = { 80, 86, 91, 95 };                      // load % from which STILL, POSES, LIGHTS, PAUSED
    static constexpr int kBack = 8;                                        // hysteresis, load points
    static constexpr double kCalm = 2.0, kLateHold = 5.0, kSample = 0.25;  // seconds
    static double frameGap (int l) { static const double g[] = { 0.033, 0.066, 0.099, 0.124, 0.5 }; return g[std::max (0, std::min (4, l))]; }

    int up[4] = { kUp[0], kUp[1], kUp[2], kUp[3] };
    int forced = -1;                                                       // 0..4 = this level always
    int level = Full;
    long changes = 0;

    // every UI tick; true when the level changed. late = the counter of late blocks (audio_xruns)
    bool tick (double now, int loadPct, long late)
    {
        if (now < next && started) return false;
        next = now + kSample;
        if (! started) { started = true; lastLate = late; calmSince = now; if (forced < 0) level = want (loadPct, 0); }
        const int before = level;
        if (late > lastLate) { lateFloor = std::min ((int) Paused - 1, std::max (lateFloor, before + 1)); lateUntil = now + kLateHold; }
        lastLate = late;
        if (now >= lateUntil) lateFloor = 0;
        if (forced >= 0) level = std::min (forced, (int) Paused);
        else
        {
            const int hot = std::max (want (loadPct, 0), lateFloor), cool = std::max (want (loadPct, kBack), lateFloor);
            if (hot > level) { level = hot; calmSince = now; }
            else if (cool >= level) calmSince = now;
            else if (now - calmSince >= kCalm) { --level; calmSince = now; }
        }
        changes += level != before;
        return level != before;
    }
    // the setting's / the file's text; false = not understood (nothing changed)
    bool parse (const char* s)
    {
        while (*s == ' ') ++s;
        if (*s >= '0' && *s <= '4') { forced = *s - '0'; return true; }
        if (std::strncmp (s, "auto", 4) != 0 && std::strncmp (s, "AUTO", 4) != 0) return false;
        int t[4];
        if (std::sscanf (s + 4, "%d %d %d %d", t, t + 1, t + 2, t + 3) == 4) { if (! (t[0] <= t[1] && t[1] <= t[2] && t[2] <= t[3])) return false; for (int i = 0; i < 4; ++i) up[i] = t[i]; }
        else for (int i = 0; i < 4; ++i) up[i] = kUp[i];
        forced = -1;
        return true;
    }

private:
    int want (int load, int back) const { int l = 0; for (int i = 0; i < 4; ++i) if (load >= up[i] - back) l = i + 1; return l; }
    double next = 0.0, calmSince = 0.0, lateUntil = -1.0;
    long lastLate = 0;
    int lateFloor = 0;
    bool started = false;
};
}
