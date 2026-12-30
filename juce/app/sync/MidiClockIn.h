// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// MIDI input thread (always running while the sequencer opened). [midi] Every message goes to MidiHub (notes/CC to
// tracks, soft thru per MIDI OUT MODE). Clock / START / CONTINUE / STOP / SONG POSITION are followed only from the
// PROJECT SETTING (MIDI IN) switches allow (MidiSettingData > Input: CLOCK, START/STOP/CONTINUE, SONG POSITION).
// Tempo from the clock (MidiClock.h), START / CONTINUE / STOP drive our transport, song position pointer sets where
// CONTINUE resumes, bar lock every beat. With CLOCK off, START/CONTINUE/STOP still start and stop us on our own tempo.
#pragma once
#include <JuceHeader.h>
#include "../Engine.h"
#include "../Log.h"
#include "../MidiClock.h"
#include "../midi/MidiHub.h"
#include "SyncFeed.h"
#include "../midi/DeviceDetect.h"                     // [mididetect]
extern "C" {
#include "../../../src/midi_in.h"
}

class MidiClockIn final : public juce::Thread, public SyncFeed
{
public:
    MidiClockIn (Engine& e, MidiHub& h) : juce::Thread ("MidiClockIn"), engine (e), hub (h)
    {
        name = "MIDI clock"; timeoutSec = 0.5; drivesTransport = true;
        clock.onTempo = [this] (double b) { engine.setTempo (b); bpm = clock.shownTempo(); };
        clock.onStartAt = [this] (int pos) { engine.setLinkMode (2); engine.setLinkSynced (true); engine.startAt (pos, clock.lastTick());
                                             logLine ("MIDI clock: start at step " + juce::String (pos)); };
        clock.onStop = [this] { engine.setLinkSynced (false); engine.stop(); logLine ("MIDI clock: stop"); };
        clock.onStep = [this] (int s, double t) { engine.linkStepArrived (s, t); };   // [clockfix] phase lock per 16th (was per beat)
    }
    ~MidiClockIn() override { stopThread (1000); }

    bool open() { ok = midi_in_open() == 0; return ok; }
    void setFollow (bool on, const char* kind)                                     // [midi] SYNC SOURCE SELECT = DIN/USB MIDI
    {
        if (on == follow.load() && std::strcmp (kind, want.load()) == 0) return;
        want.store (kind);
        follow.store (on);
        logLine (juce::String ("MIDI clock in: ") + (on ? juce::String ("following ") + kind : juce::String ("off")));
    }

    void run() override
    {
        thread_role ("midi_in");                                                // [pretest]
        midi_in_event_t ev;
        bool wasFollowing = false;
        int ticks = 0;
        int portChanges = midi_in_port_changes();
        hub.setAnnounce (true);                                                    // [opt A4] OUT rescans follow us
        while (! threadShouldExit())
        {
            const bool fol = follow.load();
            if (wasFollowing && ! fol && clock.isRunning()) engine.setLinkSynced (false);
            wasFollowing = fol;
            const double t0 = midi::monoNow();                                     // [pretest] this thread is SCHED_FIFO:
            if (midi_in_read (&ev, 100) != 1)                                      // an error that returns at once
            {                                                                      // (poll / input failure) must not spin
                if (midi::monoNow() - t0 < 0.001) juce::Thread::sleep (2);
                continue;
            }
            if (const int pc = midi_in_port_changes(); pc != portChanges) { portChanges = pc; hub.portsChanged(); }   // [opt A4]
            if (ev.type == MIDI_EV_SYSEX) { devdet::inbox().add (ev.sx, ev.sxlen); continue; }   // [mididetect] not to thru / router
            if (ev.type == MIDI_EV_OTHER) continue;
            const char* kind = midi_in_source_name (ev.client);
            const int port = std::strcmp (kind, "USB") == 0 ? midi::PortUsb : midi::PortDin;
            if (ev.len > 0) hub.fromInput (ev.raw, ev.len, port);                  // [midi] notes/CC, soft thru
            if (ev.type == MIDI_EV_CHANNEL)
            {
                if (++chanMsgs == 1) logLine (juce::String ("MIDI in: first channel message from ") + kind);
                continue;
            }
            if (! fol || std::strcmp (kind, want.load()) != 0) continue;           // realtime: only the chosen port
            const auto& c = hub.link.cfg;
            const bool useClock = c.in[0].load(), useTransport = c.in[1].load(), useSpp = c.in[3].load();
            switch (ev.type)
            {
                case MIDI_EV_CLOCK:
                    if (! useClock) break;
                    clock.clock (ev.t); lastBeatSec = juce::Time::getMillisecondCounterHiRes() / 1000.0; device = ev.client;
                    if (++ticks % (24 * 64) == 0) logLine ("MIDI clock: " + juce::String (clock.tempo(), 2) + " BPM");
                    break;
                case MIDI_EV_START:
                    if (! useTransport) break;
                    if (useClock) clock.start (ev.t); else { songPos = 0; engine.startAt (0); logLine ("MIDI in: START (CLOCK off)"); }
                    dg = Diag();                                           // [clockdiag] count from this START
                    break;
                case MIDI_EV_CONTINUE:
                    if (! useTransport) break;
                    if (useClock) clock.cont (ev.t); else { engine.startAt (songPos); logLine ("MIDI in: CONTINUE (CLOCK off)"); }
                    break;
                case MIDI_EV_STOP:
                    if (! useTransport) break;
                    if (useClock) clock.stop (ev.t); else { engine.stop(); logLine ("MIDI in: STOP (CLOCK off)"); }
                    break;
                case MIDI_EV_SONGPOS:
                    if (! useSpp) break;
                    clock.songPosition (ev.value); songPos = ev.value;
                    break;
                default: break;
            }
        }
        if (clock.isRunning()) { engine.setLinkSynced (false); }
        hub.setAnnounce (false);                                                   // [opt A4] back to the 2 s scan
    }

    bool ok = false;

private:
    Engine& engine;
    MidiHub& hub;
    MidiClock clock;
    std::atomic<const char*> want { "DIN" };
    std::atomic<bool> follow { false };
    int songPos = 0, chanMsgs = 0;

    // [clockdiag] (user 2026-12-14: test EMBER16 as a DIN MIDI clock slave against the Reliq) one log line every 16 beats
    // (and any beat over 3 ms out) while
    // following and running: the beat's length from the clock (ms), the tempo estimate, the shortest / longest single
    // clock interval in that beat (jitter), and PHASE = how far our playhead is from where the clock says it should be
    // (ms; 0 at the first beat after START, + = we are ahead). Our playhead moves per audio block, so +-1.5 ms is the
    // floor; a steady trend = drift, a sawtooth = the tempo estimate hunting. Unit test builds only.
    struct Diag { int snaps = 0; int ticks = -1, beat = 0; double beatT = 0, minDt = 1e9, maxDt = 0, lastT = 0, mono0 = 0; bool have0 = false; };
    Diag dg;
    void diagTick (double t)
    {
        if (! clock.isRunning() || ! engine.isPlaying()) { dg = Diag(); return; }
        if (dg.ticks >= 0 && dg.lastT > 0) { const double dt = t - dg.lastT; dg.minDt = std::min (dg.minDt, dt); dg.maxDt = std::max (dg.maxDt, dt); }
        dg.lastT = t;
        if (++dg.ticks % 24 != 0) return;
        double pos = 0, mono = 0; engine.positions (pos, mono);
        const double bpmNow = clock.tempo();
        if (! dg.have0)
        {
            dg.have0 = true; dg.mono0 = mono; dg.beatT = t; dg.beat = 0; dg.minDt = 1e9; dg.maxDt = 0;
            logLine ("clockdiag: START began " + juce::String (engine.startLateUs.exchange (-1) / 1000.0, 2) + " ms after the downbeat clock");
            return;
        }
        ++dg.beat;
        const double beatMs = (t - dg.beatT) * 1000.0;
        dg.beatT = t;
        const double stepMs = bpmNow > 0 ? 60000.0 / bpmNow / 4.0 : 0.0;
        const double phaseMs = ((mono - dg.mono0) - 4.0 * dg.beat) * stepMs;
        if (dg.beat == 4 && engine.startErrN.load() >= 16)
        {
            juce::String s; for (int i = 0; i < 16; ++i) s << juce::String (engine.startErr[i].load(), 3) << " ";
            logLine ("clockdiag: lock error per step after START (steps): " + s);
        }
        if (const int sn = engine.lockSnaps.load(); sn != dg.snaps)
        {
            logLine ("clockdiag: SNAP " + juce::String (engine.lastSnapSteps.load(), 3) + " steps (pos " + juce::String (pos, 3) + ", " + juce::String (sn) + " in all)");
            dg.snaps = sn;
        }
        if (dg.beat % 16 != 0 && std::abs (((mono - dg.mono0) - 4.0 * dg.beat) * stepMs) < 3.0) { dg.minDt = 1e9; dg.maxDt = 0; return; }   // every 16 beats, or when out
        logLine ("clockdiag: beat " + juce::String (dg.beat) + " bpm " + juce::String (bpmNow, 3) + " beat " + juce::String (beatMs, 2)
                 + " ms tick " + juce::String (dg.minDt * 1000.0, 2) + ".." + juce::String (dg.maxDt * 1000.0, 2)
                 + " ms phase " + juce::String (phaseMs, 2) + " ms");
        dg.minDt = 1e9; dg.maxDt = 0;
    }
};
