// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [xyout] XY OUT settings in the project (EMBER16 side data): the project root property sp16appXyOut
// "on=1;ch=0;x=85;y=86;t=-1" (midi/XyOutCore.h Settings::text). Stock keeps unknown root properties away on its own
// SAVE; our re-save sidecar (Resave.h) carries it. Default settings = no property in the file. UI thread.
#pragma once
#include <JuceHeader.h>
#include "XyOutCore.h"

namespace xyout
{
inline Settings read (const juce::ValueTree& project)
{
    return project.isValid() && project.hasProperty ("sp16appXyOut") ? Settings::parse (project.getProperty ("sp16appXyOut").toString().toRawUTF8()) : Settings {};
}
inline void write (juce::ValueTree project, const Settings& s)
{
    if (! project.isValid()) return;
    if (s.clamped() == Settings {}) { project.removeProperty ("sp16appXyOut", nullptr); return; }
    char t[64]; s.text (t, sizeof t);
    project.setProperty ("sp16appXyOut", juce::String (t), nullptr);
}
}
