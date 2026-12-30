// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [xyroute] which tracks the XY pad moves (user 2026-12-14: "can i solo a track for the xy only and choose between all
// tracks or solo or a few tracks vs others"). A track still needs MOD rows with an XY source (or VIA) to react; this
// only gates them:
//   - ON per track (default on): off = its XY rows see the pad at rest, the rows stay;
//   - SOLO (one track or none): only that track listens;
//   - GROUP A / B per track and the PLAYING group (ALL / A / B): with A or B selected only that group's tracks listen.
// Kept in the project root property sp16appXyRoute "on=ffff;solo=-1;grp=0000000000000000;sel=0" (stock keeps unknown
// properties and our sidecar carries them). UI thread; the engine gets the resulting 16-bit mask.
#pragma once
#include <JuceHeader.h>
#include <cstdint>

namespace xyroute
{
struct Route
{
    uint16_t on = 0xffff;
    int solo = -1;              // track 0..15, -1 = none
    uint8_t grp[16] {};         // 0 none, 1 A, 2 B
    int sel = 0;                // the group that plays: 0 ALL, 1 A, 2 B
    bool listens (int t) const
    {
        if (t < 0 || t > 15) return false;
        if (solo >= 0) return t == solo;
        if (! (on >> t & 1u)) return false;
        return sel == 0 || grp[t] == sel;
    }
    uint32_t mask() const { uint32_t m = 0; for (int t = 0; t < 16; ++t) if (listens (t)) m |= 1u << t; return m; }
};

inline Route parse (const juce::String& s)
{
    Route r;
    for (auto& kv : juce::StringArray::fromTokens (s, ";", ""))
    {
        const auto k = kv.upToFirstOccurrenceOf ("=", false, false), v = kv.fromFirstOccurrenceOf ("=", false, false);
        if (k == "on") r.on = (uint16_t) (v.getHexValue32() & 0xffff);
        else if (k == "solo") r.solo = juce::jlimit (-1, 15, v.getIntValue());
        else if (k == "sel") r.sel = juce::jlimit (0, 2, v.getIntValue());
        else if (k == "grp") for (int t = 0; t < 16 && t < v.length(); ++t) r.grp[t] = (uint8_t) juce::jlimit (0, 2, (int) (v[t] - '0'));
    }
    return r;
}
inline juce::String text (const Route& r)
{
    juce::String g; for (int t = 0; t < 16; ++t) g << (int) r.grp[t];
    return "on=" + juce::String::toHexString ((int) r.on).paddedLeft ('0', 4) + ";solo=" + juce::String (r.solo) + ";grp=" + g + ";sel=" + juce::String (r.sel);
}
inline Route read (const juce::ValueTree& project) { return parse (project.getProperty ("sp16appXyRoute").toString()); }
inline void write (juce::ValueTree project, const Route& r)
{
    if (! project.isValid()) return;
    const Route def;
    if (text (r) == text (def)) project.removeProperty ("sp16appXyRoute", nullptr);   // default: nothing in the file
    else project.setProperty ("sp16appXyRoute", text (r), nullptr);
}
}
