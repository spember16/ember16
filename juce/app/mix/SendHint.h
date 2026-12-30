// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [lfosend] On-screen + log hint when a track's SEND AMOUNT modulation cannot be heard (user 2026-12-02, via the lead).
// A track "has a SEND target" when LFO DEST / DEST 2 / ENV DEST = MIXER > SEND AMOUNT, when its AT DEST is on and an
// AFTERTOUCH SETTING slot targets SEND AMOUNT, or (selected track only, the strip drives the selected track) a touch
// strip USER1 / USER2 row targets SEND AMOUNT. MIDI / AS-1 tracks are left out (their SEND = the MIXER CC, it plays).
// The send cannot be heard when (mixtree::sendSilentReason): MIXER MODE = MASTER with BUS FX = STOCK (stock turns the
// send off), the SEND return is 0, or the track is POST with VOLUME 0. Monitor::poll runs from the Shell timer (every
// 200 ms, UI thread, a few ValueTree reads per track) and reports a message only when a track's state CHANGES into a
// silent one (a target picked while the send is off, or MODE / return / volume changing while a target exists) - once
// per change (opening a project is a change), never repeated, never when the send plays. The Shell shows it ~3 s in the status bar and logs it.
#pragma once
#include <JuceHeader.h>
#include "MixTree.h"
#include "../strip/TouchStrip.h"
#include "../mod/AtUi.h"

namespace sendhint
{
inline bool hasTarget (AppContext& app, int t)
{
    if (app.project == nullptr) return false;
    const auto td = tracks::track (app, t);
    if (! td.isValid() || ttype::isMidiFamily (ttype::of (td))) return false;
    const auto lfo = td.getChildWithName ("LfoData");
    if ((int) lfo.getProperty ("destination", 0) == mod::Send || (int) lfo.getProperty ("destination2", 0) == mod::Send
        || (int) lfo.getProperty ("envDestination", 0) == mod::Send) return true;
    const auto r = mod::ribbon (app.project);
    if ((int) lfo.getProperty ("atDestination", 0) != 0 && r.isValid())
        for (int i = 0; i < mod::kAtSlots; ++i)
            if ((int) r.getProperty ("modAtDest" + juce::String (i), 0) == mod::Send) return true;
    if (t == app.model.selected)
        for (int u = 0; u < 2; ++u)
            for (int i = 0; i < 8; ++i)
                if (const auto it = strip::readItem (app.project, u, i); it.row != nullptr && it.row->dest == mod::Send) return true;
    return false;
}

class Monitor
{
public:
    // the message to show now ("" = none): the first track whose state just changed into "target + silent"
    juce::String poll (AppContext& app)
    {
        juce::String msg;
        const auto tree = app.project != nullptr ? app.project->tree : juce::ValueTree();
        if (tree != lastTree) { lastTree = tree; reset(); }      // another project opened: its state counts as a change
        for (int t = 0; t < 16; ++t)
        {
            const juce::String key = hasTarget (app, t) ? mixtree::sendSilentReason (app, t) : juce::String();
            if (key == last[t]) continue;
            last[t] = key;
            if (key.isNotEmpty() && msg.isEmpty()) { msg = key; track = t; }
        }
        return msg;
    }
    int track = -1;                                       // the track of the last message (log)
    void reset() { for (auto& s : last) s = {}; }
private:
    juce::String last[16];
    juce::ValueTree lastTree;
};
}
