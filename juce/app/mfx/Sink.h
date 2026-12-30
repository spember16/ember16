// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midifx] MIDI-track side of the MIDI FX sinks (audio thread, JUCE-free): a generated note goes out with its length
// (OutCore schedules its note-off), a held one (live pads / MIDI in) is remembered until its Off; STOP / a flush sends
// the note-offs of everything still held. Used by Engine.h and tools/midifx_test.cpp.
#pragma once
#include "Core.h"
#include "../midi/MidiCore.h"

namespace mfx
{
struct MidiHeld
{
    struct E { uint32_t id, outId; uint8_t key; int8_t ch; };
    E e[16][32];
    int n[16] {};
    void on (midi::OutCore& out, int t, int off, int ch, const Ev& ev)
    {
        if (ch < 0) return;
        if (ev.len > 0) { out.noteLenAt (off, ch, ev.key, ev.vel, ev.len, t); return; }      // [midimixer] + track
        const uint32_t oid = out.noteOnHeld (off, ch, ev.key, ev.vel, t);
        if (n[t] >= 32) { out.noteOffHeld (off, e[t][0].ch, e[t][0].key, e[t][0].outId); e[t][0] = e[t][--n[t]]; }
        e[t][n[t]++] = { ev.id, oid, ev.key, (int8_t) ch };
    }
    void off (midi::OutCore& out, int t, int off, const Ev& ev)
    {
        for (int i = 0; i < n[t]; ++i)
            if (e[t][i].id == ev.id) { out.noteOffHeld (off, e[t][i].ch, e[t][i].key, e[t][i].outId); e[t][i] = e[t][--n[t]]; return; }
    }
    void releaseAll (midi::OutCore& out, int t, int off)
    {
        for (int i = 0; i < n[t]; ++i) out.noteOffHeld (off, e[t][i].ch, e[t][i].key, e[t][i].outId);
        n[t] = 0;
    }
};
}
