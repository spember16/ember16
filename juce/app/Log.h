// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// One log line on stderr. The emulator bridge only exports lines starting "[sp16-mod]".
#pragma once
#include <JuceHeader.h>
#include <cstdio>
#include "../../src/threads.h"   // [pretest] thread_role() for every thread body
inline void logLine (const juce::String& s) { std::fprintf (stderr, "[sp16-mod] app: %s\n", s.toRawUTF8()); }
