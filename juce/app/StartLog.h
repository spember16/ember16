// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [faststart] Where the start's time goes: one "start:" log line when each step of Main::initialise ends, with ms since
// this process started and seconds since the kernel started, and one summary line once the first picture is on screen.
// UI thread only. No JUCE besides String (tools/splash_test.cpp).
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <unistd.h>
#include "Log.h"

namespace startlog
{
inline double kernelSec() { timespec t; clock_gettime (CLOCK_MONOTONIC, &t); return (double) t.tv_sec + (double) t.tv_nsec * 1e-9; }

// field 22 of /proc/<pid>/stat (clock ticks since the kernel's start) in seconds, < 0 = not readable. The name (field 2)
// may hold spaces and ')': the fields are counted from the LAST ')'
inline double startTicks (const char* stat, long hz)
{
    const char* p = stat != nullptr ? std::strrchr (stat, ')') : nullptr;
    if (p == nullptr || hz <= 0) return -1.0;
    ++p;
    for (int field = 3; field <= 22; ++field)
    {
        while (*p == ' ') ++p;
        if (*p == 0) return -1.0;
        if (field == 22) return std::atof (p) / (double) hz;
        while (*p != 0 && *p != ' ') ++p;
    }
    return -1.0;
}

struct Clock
{
    double born = -1.0;                                   // this process's start, s since the kernel's
    double last = -1.0;
    std::string line;                                     // the summary: "name +ms, ..."
    bool closed = false;
    Clock()
    {
        const double now = kernelSec();
        char b[1024] = "";
        if (auto* f = std::fopen ("/proc/self/stat", "r")) { const size_t n = std::fread (b, 1, sizeof b - 1, f); b[n] = 0; std::fclose (f); }
        born = startTicks (b, sysconf (_SC_CLK_TCK));
        if (born < 0.0 || born > now) born = now;         // no /proc (Mac): from the first use
        last = born;
    }
};
inline Clock& clock() { static Clock c; return c; }

// a step has ended (name = what has just been done)
inline void mark (const char* name)
{
    auto& c = clock();
    if (c.closed) return;
    const double now = kernelSec();
    char b[256];
    std::snprintf (b, sizeof b, "start: %s: %.0f ms, at %.0f ms (kernel %.2f s)", name, (now - c.last) * 1000.0, (now - c.born) * 1000.0, now);
    logLine (b);
    std::snprintf (b, sizeof b, "%s%s %.0f", c.line.empty() ? "" : ", ", name, (now - c.last) * 1000.0);
    c.line += b;
    c.last = now;
}
// the last one: the summary
inline void finish (const char* name)
{
    auto& c = clock();
    if (c.closed) return;
    mark (name);
    c.closed = true;
    char b[96];
    std::snprintf (b, sizeof b, "start: TOTAL %.0f ms, process %.2f s .. %.2f s after the kernel (ms: ", (c.last - c.born) * 1000.0, c.born, c.last);
    logLine (juce::String (b) + juce::String (c.line) + ")");
}
}
