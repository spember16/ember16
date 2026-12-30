// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [masterpage] Storage of the MASTER page's settings (mix/MasterChain.h MasterSettings) in EMBER16's own side data:
// ONE property "sp16appMaster" on the project root (ProjectData), text
// "2,on,glue,tone,lowHz,width,target,ceiling,tapeDrive,tapeChar" (leading number = format version; version 1 records
// "1,on,glue,tone,lowHz,width,target,ceiling" from before TAPE joined the chain still load, TAPE neutral = DRIVE 0). Shared-standard rule: stock's MasterFx / SendFx nodes are not touched (stock 1.60 and
// DriftOS open the project exactly as before; stock drops the unknown property on its own re-save and resave::
// restores it from the .prj.sp16x sidecar as a project-level extra). No property = MASTER off and neutral (the
// default for every project, new or old). A setting back at "off + neutral" removes the property again.
#pragma once
#include <JuceHeader.h>
#include "MasterChain.h"

namespace mastertree
{
constexpr const char* kProp = "sp16appMaster";

inline bool neutral (const mix::MasterSettings& s)
{
    const mix::MasterSettings d;
    return s.on == d.on && s.glue == d.glue && s.tone == d.tone && s.lowHz == d.lowHz && s.width == d.width
        && s.target == d.target && s.ceiling == d.ceiling && s.tapeDrive == d.tapeDrive && s.tapeChar == d.tapeChar;
}

inline mix::MasterSettings clampSettings (mix::MasterSettings s)
{
    s.on = s.on ? 1 : 0;
    s.glue = juce::jlimit (0, 100, s.glue);
    s.tone = juce::jlimit (-100, 100, s.tone);
    s.lowHz = s.lowHz <= 0 ? 0 : juce::jlimit (40, 300, s.lowHz);
    s.width = juce::jlimit (0, 200, s.width);
    s.target = s.target == 0 ? 0 : juce::jlimit (-30, -5, s.target);
    s.ceiling = juce::jlimit (-60, 0, s.ceiling);
    s.tapeDrive = juce::jlimit (0, 100, s.tapeDrive);
    s.tapeChar = juce::jlimit (0, 2, s.tapeChar);
    return s;
}

inline mix::MasterSettings read (const juce::ValueTree& root)
{
    mix::MasterSettings s;
    if (! root.isValid() || ! root.hasProperty (kProp)) return s;
    const auto t = juce::StringArray::fromTokens (root.getProperty (kProp).toString(), ",", "");
    const int ver = t.size() > 0 ? t[0].getIntValue() : 0;
    if (! ((ver == 1 && t.size() >= 8) || (ver == 2 && t.size() >= 10))) return s;   // unknown format: neutral (never guess)
    s.on = t[1].getIntValue(); s.glue = t[2].getIntValue(); s.tone = t[3].getIntValue(); s.lowHz = t[4].getIntValue();
    s.width = t[5].getIntValue(); s.target = t[6].getIntValue(); s.ceiling = t[7].getIntValue();
    if (ver >= 2) { s.tapeDrive = t[8].getIntValue(); s.tapeChar = t[9].getIntValue(); }   // version 1: TAPE neutral
    return clampSettings (s);
}

inline juce::String text (const mix::MasterSettings& s)
{
    return "2," + juce::String (s.on) + "," + juce::String (s.glue) + "," + juce::String (s.tone) + "," + juce::String (s.lowHz)
         + "," + juce::String (s.width) + "," + juce::String (s.target) + "," + juce::String (s.ceiling)
         + "," + juce::String (s.tapeDrive) + "," + juce::String (s.tapeChar);
}

inline void write (juce::ValueTree root, const mix::MasterSettings& s)
{
    if (! root.isValid()) return;
    if (neutral (s)) root.removeProperty (kProp, nullptr);
    else root.setProperty (kProp, text (s), nullptr);
}
}
