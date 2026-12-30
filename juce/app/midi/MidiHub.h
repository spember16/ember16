// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midi] MIDI IN / OUT for the app: owns midi::Link (MidiCore.h), the sender thread and the ALSA out ports, and keeps
// the settings in step with the project (MidiSettingData) and machine settings (MIDI OUT MODE).
//
// Attach points for other subsystems (all lock-free, see MidiCore.h):
//  - sequencer (audio thread): link.out.stepAt is called by Engine::process; a MIDI track's step calls
//    link.out.trackStepAt (offset, track, velocity) or link.out.noteAt (offset, ch, notes, count, velocity, lengthQ)
//    for step-locked notes / chords.
//  - pads (UI thread): Shell asks MidiHub::pad first; MIDI tracks send their note (+ chord) on pad down, off on up.
//  - knobs / CC / aftertouch out (UI thread): link.out.uiSend (bytes) - e.g. {0xB0|ch, cc, v}, channel pressure
//    {0xD0|ch, v}, poly pressure {0xA0|ch, note, v}; MidiHub::trackChannel (t) gives the track's OUT channel.
//  - MIDI in -> engine: link.toEngine (InEvent: note on/off with cents, all-off, pitch bend, pressure, CC).
#pragma once
#include <cstring>                                        // [testerfix] memset
#include <JuceHeader.h>
#include "MidiCore.h"
#include "../mfx/Core.h"                         // [midifx]
#include "Guide.h"                               // [midiguides]
#include "../mix/MidiMix.h"                      // [midimixer]
#include "NoteRoute.h"                           // [multitrack]
#include "../Project.h"
#include "../Settings.h"
#include "../Log.h"
#include <pthread.h>
#include <time.h>
extern "C" {
#include "../../../src/midi_in.h"
}
#include "../../../src/plat/plat_midi.h"         // [plat] the THRU device name

class MidiHub final : private juce::Thread, private midi::InSink
{
public:
    midi::Link link;
    bool outOk = false;

    MidiHub() : juce::Thread ("MidiOut") {}
    ~MidiHub() override { close(); }

    bool open()
    {
        outOk = midi_out_open() == 0;
        if (outOk) startThread (juce::Thread::Priority::highest);
        return outOk;
    }
    void close()
    {
        if (isThreadRunning()) { link.out.uiPanic(); juce::Thread::sleep (5); signalThreadShouldExit(); link.out.wakeSender(); stopThread (1000); }
        if (outOk) midi_out_close();
        outOk = false;
    }

    // ---- settings (UI thread) ----
    void loadProject (ProjectInfo* p)
    {
        // [midifx] scene recall: the same project in another scene -> the ACTIVE CC slots whose value differs from the
        // scene before are sent at the switch (the synth follows the scene, as the MIDI FX do). UNVERIFIED stock: whether
        // stock 1.60 sends CC values on a scene change (not measured); ours sends only what changed.
        const bool sceneSwitch = p != nullptr && p == project && p->scene != lastScene;
        const bool opened = p != nullptr && p != project;                 // [midimixer] another project: resend the mixer
        uint32_t oldSlot[16][midi::kSlots]; int32_t oldBase[16][midi::kSlots]; bool oldMidi[16]; int8_t oldCh[16];
        for (int t = 0; t < 16; ++t)
        {
            oldMidi[t] = link.tracks[t].isMidi.load(); oldCh[t] = link.cfg.chOut[t].load();
            for (int j = 0; j < midi::kSlots; ++j) { oldSlot[t][j] = link.tracks[t].slot[j].load(); oldBase[t][j] = link.tracks[t].base[j].load(); }
        }
        loadProjectNow (p, p != nullptr && ! opened);                   // [scenecut] same project: no panic
        if (opened) for (auto& o : link.tracks) o.mixGen.fetch_add (1);   // [midimixer] every set VOLUME / PAN / SEND goes out
        if (p != nullptr) lastScene = p->scene;
        if (! sceneSwitch) return;
        int sent = 0;
        for (int t = 0; t < 16; ++t)
        {
            const int ch = link.cfg.chOut[t].load();
            if (! link.tracks[t].isMidi.load() || ! oldMidi[t] || ch < 0 || ch != oldCh[t] || link.tracks[t].routed()) continue;   // [multitrack]
            for (int j = 0; j < midi::kSlots; ++j)
            {
                const uint32_t w = link.tracks[t].slot[j].load();
                const int32_t v = link.tracks[t].base[j].load();
                if ((w & 7u) == midi::SlotNone || ! (w & midi::kSlotActive)) continue;
                if (w == oldSlot[t][j] && v == oldBase[t][j]) continue;
                link.out.uiSlot (ch, w, v); ++sent;
            }
        }
        if (sent > 0) logLine ("MIDI: scene " + juce::String (p->scene + 1) + ": " + juce::String (sent) + " CC value(s) of the new scene sent");
    }
    int lastScene = -1;
    // same ([scenecut]): the project stays (scene change, BROWSE assign): no ALL NOTES OFF and no reset to defaults
    // first. The channels and switches are project settings, so they keep their values; each track's MIDI state is
    // written once, directly to the new scene's (the reset left every track not-MIDI for a moment, which a step on
    // the audio thread could see). Notes the old scene sent end by their own scheduled note-offs. Used to send ALL
    // NOTES OFF to the external gear at every scene change (tester report 2026-12-07). A track that stops being MIDI
    // still gets the panic (a note held from a pad would have no note-off).
    void loadProjectNow (ProjectInfo* p, bool same = false)
    {
        project = p;
        bool wasMidi[16];
        for (int t = 0; t < 16; ++t) wasMidi[t] = link.tracks[t].isMidi.load();
        if (! same) panic();
        link.cfg.bendReset.fetch_add (1);                                  // [midiincc] no MIDI IN bend carried over
        auto& c = link.cfg;
        if (! same)
        {
            for (int i = 0; i < 4; ++i) { c.in[i].store (true); c.out[i].store (true); }
            for (int t = 0; t < 16; ++t) { c.chIn[t].store ((int8_t) t); c.chOut[t].store ((int8_t) t); link.tracks[t].isMidi.store (false); link.tracks[t].plug.store (false); link.tracks[t].route.store (-1); }
            c.routedMask.store (0);
            c.noteMask.store (0);                                         // [bugfix]
        }
        if (p == nullptr) return;
        for (int dir = 0; dir < 2; ++dir)
        {
            auto node = settingsNode (dir);
            for (int i = 0; i < 4; ++i) (dir ? c.out[i] : c.in[i]).store ((bool) node.getProperty (kSwitch[i], true));
            if (auto* arr = node.getProperty ("channelNo").getArray())
                for (int t = 0; t < 16 && t < arr->size(); ++t)
                    (dir ? c.chOut[t] : c.chIn[t]).store ((int8_t) juce::jlimit (-1, 15, (int) (*arr)[t]));
        }
        auto scene = p->tree.getChildWithName ("SceneData" + juce::String (p->scene));
        int midiTracks = 0;
        uint32_t routed = 0;
        const auto routes = noteroute::fromScene (scene);               // [multitrack] a dead route never reaches DIN
        for (int t = 0; t < 16; ++t)
        {
            auto td = scene.getChildWithName ("TrackData" + juce::String (t));
            const bool isMidi = td.getProperty ("trackMode").toString().containsIgnoreCase ("midi");   // UNVERIFIED identifier
            auto nd = td.getChildWithName ("MidiTrackData").getChildWithName ("MidiNoteData");
            auto& o = link.tracks[t];
            o.note1.store ((uint8_t) juce::jlimit (0, 127, (int) nd.getProperty ("note1", 60)));
            o.velocity.store ((uint8_t) juce::jlimit (1, 127, (int) nd.getProperty ("velocity", 100)));
            o.lengthQ.store ((uint16_t) juce::jlimit (1, 4096, (int) nd.getProperty ("length", 4)));
            o.note2.store ((int8_t) juce::jlimit (-127, 127, (int) nd.getProperty ("note2", 0)));
            o.note3.store ((int8_t) juce::jlimit (-127, 127, (int) nd.getProperty ("note3", 0)));
            o.note4.store ((int8_t) juce::jlimit (-127, 127, (int) nd.getProperty ("note4", 0)));
            o.transpose.store ((int8_t) juce::jlimit (-24, 24, (int) td.getChildWithName ("SequencerData").getProperty ("transpose", 0)));   // [stockgaps]
            o.isMidi.store (isMidi);
            o.plug.store (ttype::isPluginLike (ttype::of (td)));      // [plugnotes] PLUGIN; [instpads] INSTRUMENT too (as plugnotes::push)
            o.route.store ((int16_t) noteroute::packed (routes, t));                         // [multitrack] NOTES TO (+ loop check)
            if (o.route.load() >= 0) routed |= 1u << t;
            link.cfg.mode[t].store ((int8_t) (isMidi ? midiin::ModeMidi : td.getProperty ("trackMode").toString().equalsIgnoreCase ("Thru") ? midiin::ModeThru : midiin::ModeSample));   // [midiincc]
            pushSlots (o, td);                                                              // [midiguides]
            midimix::push (o, td);                                                          // [midimixer]
            midiTracks += isMidi ? 1 : 0;
        }
        link.cfg.routedMask.store (routed);                             // [multitrack]
        pushNoteMask();                                                 // [bugfix]
        if (same)                                                       // [scenecut] a track that stopped being MIDI
            for (int t = 0; t < 16; ++t)
                if (wasMidi[t] && ! link.tracks[t].isMidi.load()) { panic(); break; }
        logLine ("MIDI: project settings in " + describe (0) + ", out " + describe (1) + ", " + juce::String (midiTracks) + " MIDI track(s)");
    }

    void applyMachine (const MachineSettings& s)
    {
        auto& c = link.cfg;
        c.dinMode.store ((int) s.midiOutDin);
        c.usbMode.store ((int) s.midiOutUsb);
        c.inToMidiTracks.store (s.midiInToMidiTracks);                                     // [stockgaps2]
        c.followPort.store (s.sync == SyncSource::DinMidi ? midi::PortDin : s.sync == SyncSource::UsbMidi ? midi::PortUsb : -1);
        const int thru = s.midiOutDin == MidiOutDin::ThruMidiIn ? 1 : 0;
        if (thru != lastThru)
        {
            const bool ok = midi_out_set_through (thru) == 0;
            if (ok || lastThru == -2) logLine (juce::String ("MIDI out: DIN hardware through ") + (thru ? "on" : "off") + (ok ? "" : " (no " PLAT_MIDI_THROUGH_NAME ")"));
            lastThru = thru;
        }
    }

    // PROJECT SETTING (MIDI IN) dir 0 / (MIDI OUT) dir 1: 0 CLOCK, 1 START/STOP/CONTINUE, 2 NOTE/CC, 3 SONG POSITION
    bool getSwitch (int dir, int i) const { return (dir ? link.cfg.out[i] : link.cfg.in[i]).load(); }
    void setSwitch (int dir, int i, bool on)
    {
        (dir ? link.cfg.out[i] : link.cfg.in[i]).store (on);
        if (project != nullptr)                                                             // saved with the project
            project->tree.getOrCreateChildWithName ("MidiSettingData", nullptr)
                .getOrCreateChildWithName (dir ? "Output" : "Input", nullptr).setProperty (kSwitch[i], on, nullptr);
        if (dir == 1 && i == 2 && ! on) panic();
    }
    bool haveProject() const { return project != nullptr; }
    // the channel a track's UI-sent messages (CC knobs, bank / program, strip, aftertouch) go out on; -1 = none
    // ([multitrack] a NOTES TO track sends nothing out: its notes go to a plug-in). outChannel: the stored channel.
    int trackChannel (int t) const { return link.tracks[t & 15].routed() ? -1 : link.cfg.chOut[t].load(); }
    int outChannel (int t) const { return link.cfg.chOut[t & 15].load(); }

    // pad on a MIDI track (UI thread): true = handled here
    bool pad (int track, float velocity, bool down)
    {
        if (track < 0 || track > 15) return false;
        if (! down)
        {   // [testerfix] the release ends what the press started, by the path it took, also when the track stopped
            // playing notes meanwhile (TRACK TYPE changed while held: the press's notes would hang)
            if (fxRoute != nullptr && padVia[track][128]) { padNote (track, -1, 0, false); return true; }
            if (link.out.uiNoteOff (track)) return true;
            return link.tracks[track].playsNotes();
        }
        if (! link.tracks[track].playsNotes()) return false;                // [plugnotes] + PLUGIN tracks
        lfoHit (track);                                                     // [lfofix] TRIGGER: the pad's note restarts the LFO
        if (silent (track)) return true;                                    // [midimixer] muted: no new notes
        if (padNote (track, -1, juce::jlimit (1, 127, (int) std::lround (velocity * 127.0f)), down)) return true;   // [midifx]
        link.out.uiNoteOn (track, juce::jlimit (1, 127, (int) std::lround (velocity * 127.0f)), gkRoute);   // [globalkey]
        return true;
    }

    // [midifx] a MIDI / AS-1 track's live note (pad: key -1 = its note + chord; SCALE pad: the key) through its MIDI FX
    // chain (Engine audio thread) when the track has any; the release takes the path its press took. UI thread.
    mfx::Host* fxRoute = nullptr;
    // [lfofix] live notes of a note track (MIDI / AS-1 / PLUGIN / NOTES TO) restart its LFO in TRIGGER mode: marked here
    // (UI or MIDI-in thread), taken by the engine at its next block (Engine::lfoLiveTriggers; atomic, no allocation)
    std::atomic<uint32_t>* lfoTrig = nullptr;
    void lfoHit (int t) { if (lfoTrig != nullptr && t >= 0 && t < 16) lfoTrig->fetch_or (1u << t, std::memory_order_release); }
    const gkey::Shared* gkRoute = nullptr;                             // [globalkey] the engine's key stage (live notes here)
    bool padNote (int track, int key, int velocity, bool down)
    {
        if (fxRoute == nullptr || track < 0 || track > 15) return false;
        const int k = key < 0 ? 128 : key & 127;
        if (down) padVia[track][k] = fxRoute->wanted (track) || link.tracks[track].plug.load() || link.tracks[track].routed();   // [plugnotes] a PLUGIN track's ([multitrack] + NOTES TO)
                                                                                                   // live notes: always the engine
        if (! padVia[track][k]) return false;
        if (! down) padVia[track][k] = false;
        mfx::Live lv { (uint8_t) track, (uint8_t) (down ? 1 : 0), (uint8_t) (key < 0 ? 255 : k), (uint8_t) velocity, 0, -1, 1 };
        return fxRoute->live.push (lv) || true;
    }
    bool padVia[16][129] {};
    // [midimixer] MUTE / SOLO gate for live notes (the engine publishes Link::silent every block; [ringout] none with MUTE = RING OUT)
    bool silent (int track) const { return track >= 0 && track < 16 && (link.silent.load (std::memory_order_relaxed) >> track & 1u) != 0; }
    // [midimixer] a SCALE / DRUM MAP pad's note on a MIDI track (vel 0 = off): MIDI FX, MUTE gate, track-tagged out
    // [testerfix] the off ends exactly the (channel, key) its on sent: TRANSPOSE / CHANNEL changed while the pad is held no
    // longer move the off (it was recomputed: stuck notes, tester report). liveOut[track][key as passed] = ((channel + 1) << 8 |
    // key sent) + 1, liveCnt = presses of that key still held. UI thread; cleared with the panic (forgetLive).
    void liveNote (int track, int note, int vel, bool fromMidiIn = false)
    {
        if (track < 0 || track > 15 || note < 0 || note > 127) return;
        uint16_t& mem = liveOut[track][note];
        if (vel <= 0)
        {
            int out, ch;
            if (mem != 0) { out = (mem - 1) & 0x7f; ch = (((mem - 1) >> 8) & 31) - 1; if (liveCnt[track][note] > 0 && --liveCnt[track][note] == 0) mem = 0; }
            else { out = note + link.tracks[track].transpose.load(); ch = trackChannel (track); if (out < 0 || out > 127) return; }   // never pressed here: as before
            if (padNote (track, out, 0, false)) return;                     // [midifx] the path its press took (padVia)
            link.out.uiNote (track, ch, out, 0, fromMidiIn);
            return;
        }
        lfoHit (track);                                                     // [lfofix] a SCALE / DRUM / chord / Push note
        int out = note + link.tracks[track].transpose.load();               // [stockgaps] TRANSPOSE
        if (out < 0 || out > 127) return;
        // [globalkey] straight out (not through the engine, whose stage keys it): the key stage here; liveOut keeps it
        const bool viaEngine = fxRoute != nullptr && (fxRoute->wanted (track) || link.tracks[track].plug.load() || link.tracks[track].routed());
        if (! viaEngine) out = gkey::liveMap (gkRoute, track, out);
        const int ch = trackChannel (track);
        const uint16_t want = (uint16_t) ((((ch + 1) & 31) << 8 | out) + 1);   // channel -1 (routed) .. 15
        if (mem != 0 && mem != want) liveNote (track, note, 0, fromMidiIn);   // the same key held with an old TRANSPOSE: end it
        if (padNote (track, out, vel, true)) { remember (track, note, want); return; }   // [midifx] through the track's MIDI FX
        if (silent (track)) return;
        link.out.uiNote (track, ch, out, vel, fromMidiIn);
        remember (track, note, want);
    }
    // [pushat] UI thread: the key a live note held now went out on, channel << 8 | note; -1 = not held, or through MIDI FX / a plug-in
    int liveKey (int track, int note) const
    {
        if (track < 0 || track > 15 || note < 0 || note > 127) return -1;
        const uint16_t mem = liveOut[track][note];
        const int ch = (((mem - 1) >> 8) & 31) - 1;
        if (mem == 0 || ch < 0 || ch > 15 || (fxRoute != nullptr && fxRoute->wanted (track))) return -1;
        return ch << 8 | ((mem - 1) & 0x7f);
    }
    // [atpoly] the key (and channel) a held live note went out on straight; -1 = none / through the engine (MIDI FX, a plug-in)
    int liveKeyOut (int track, int note, int& ch) const
    {
        if (track < 0 || track > 15 || note < 0 || note > 127) return -1;
        const int mem = liveOut[track][note];
        if (mem == 0 || padVia[track][(mem - 1) & 0x7f]) return -1;
        ch = (((mem - 1) >> 8) & 31) - 1;
        return (mem - 1) & 0x7f;
    }
    bool notesViaEngine (int track) const { return (fxRoute != nullptr && fxRoute->wanted (track)) || link.tracks[track].plug.load() || link.tracks[track].routed(); }
    void remember (int track, int note, uint16_t want)
    {
        uint16_t& mem = liveOut[track][note];
        if (mem == want) { if (liveCnt[track][note] < 255) ++liveCnt[track][note]; }
        else { mem = want; liveCnt[track][note] = 1; }
    }
    void forgetLive() { std::memset (liveOut, 0, sizeof liveOut); std::memset (liveCnt, 0, sizeof liveCnt); }
    void panic() { forgetLive(); link.out.uiPanic(); }
    void soundOff() { forgetLive(); link.out.uiSoundOff(); }    // [stopkill] ALL SOUND OFF: + CC 123 / 120 on the MIDI tracks' channels
    uint16_t liveOut[16][128] {};
    uint8_t liveCnt[16][128] {};
    bool inVia[16][128] {};
    midi::ThruKeys thruKeys;                                                   // [bugfix] MIDI IN thru: the key each note went out on
    midi::MidiTrackInGate midiGate;                     // [stockgaps2] MIDI-in thread                             // MIDI-in thread: which notes went through the chain
    bool uiVia[16][128] {};                             // [quantfx3] MIDI-in thread: which notes went to the UI thread
    bool inEcho = false;                                // [quantfx3] the message being routed echoes our own note

    // ---- MIDI-in thread ----
    void fromInput (const uint8_t* b, int n, int port)
    {
        link.countIn (b, n);                               // [midiicons] received (before the echo guard)
        // [midiincc] feedback guard (ours): our own CC coming back within 200 ms with the same value is dropped here,
        // before the soft thru and the router (docs/MIDI_IN.md)
        if (n >= 3 && (b[0] & 0xF0) == 0xB0 && link.cfg.echo.echo (b[0] & 0x0F, b[1] & 0x7F, b[2] & 0x7F, midi::monoNow())) return;
        link.out.thruSend (b, n, port);                    // soft thru / merge per MIDI OUT MODE
        inEcho = n >= 3 && (b[0] & 0xF0) == 0x90 && (b[2] & 0x7F) != 0 && link.cfg.noteEcho.echo (b[0] & 0x0F, b[1] & 0x7F, 0, midi::monoNow());   // [quantfx3]
        if (b[0] < 0xF0) link.router.channelMessage (b, n, *this);
    }

    // [opt A4] MIDI-in thread: the ALSA announce port reported a port / client start or exit; the sender re-checks the
    // OUT subscriptions now (its own sequencer handle). haveAnnounce: the input thread follows the announce port, so the
    // periodic rescan drops from 2 s to a 30 s safety net.
    void portsChanged() { rescanWanted.store (true); link.out.wakeSender(); }
    void setAnnounce (bool on) { haveAnnounce.store (on); rescanWanted.store (true); link.out.wakeSender(); }

    // [midiguides] a CC page parameter's slot (midi::kSlots order) and what it sends: a guide binding (our properties
    // sp16ParamNBind / sp16ParamNValue on MidiCc1Data / MidiCc2Data) or stock's plain CC paramNCcNo / paramNValue;
    // PITCH BEND / AFTER TOUCH as stock. Value in wire units (bend -8192..8191 -> 0..16383).
    static int slotIndex (int page, int k) { return page == 1 ? k : 6 * (page - 1) + k; }      // [midicc34] pages 1..4
    // [midicc34] a CC page's node (CC3 / CC4: ours, midi::ccNodeName) and its plain CC number (CC3 / CC4 default by mode)
    static juce::ValueTree ccNode (const juce::ValueTree& td, int page) { return td.getChildWithName ("MidiTrackData").getChildWithName (midi::ccNodeName (page)); }
    static bool isAs1 (const juce::ValueTree& td)
    {
        return td.getProperty ("trackMode").toString().containsIgnoreCase ("midi")
            && (int) td.getChildWithName ("MidiTrackData").getChildWithName ("MidiModeData").getProperty ("midimode", -1) == 1;
    }
    static int ccNo (const juce::ValueTree& td, int page, int k)
    {
        return juce::jlimit (0, 127, (int) ccNode (td, page).getProperty ("param" + juce::String (k + 1) + "CcNo", midi::defaultCcNo (page, k, isAs1 (td))));
    }
    static guide::Binding binding (const juce::ValueTree& td, int page, int k)
    {
        auto c = ccNode (td, page);
        guide::Binding b;
        if (page == 1 && k == 0) { b.kind = midi::SlotBend; b.lo = -8192; b.hi = 8191; b.centered = true; return b; }
        if (page == 1 && k == 1) { b.kind = midi::SlotPressure; return b; }
        const juce::String n = juce::String (k + 1);
        b = guide::Binding::parse (c.getProperty ("sp16Param" + n + "Bind").toString().toRawUTF8());
        if (b.valid()) return b;
        b = {}; b.kind = guide::Cc7; b.a = (uint8_t) ccNo (td, page, k);
        return b;
    }
    static bool bound (const juce::ValueTree& td, int page, int k)
    {
        if (page == 1 && k < 2) return false;
        auto c = ccNode (td, page);
        return guide::Binding::parse (c.getProperty ("sp16Param" + juce::String (k + 1) + "Bind").toString().toRawUTF8()).valid();
    }
    // the parameter's value in its own units (bend -8192..8191, guide range, stock 0..127)
    static int value (const juce::ValueTree& td, int page, int k)
    {
        auto c = ccNode (td, page);
        if (page == 1 && k == 0) return (int) c.getProperty ("pitchBendValue", 0);
        if (page == 1 && k == 1) return (int) c.getProperty ("afterTouchValue", 0);
        const juce::String n = juce::String (k + 1);
        if (bound (td, page, k)) return binding (td, page, k).clamp ((int) c.getProperty ("sp16Param" + n + "Value", c.getProperty ("param" + n + "Value", 0)));
        return (int) c.getProperty ("param" + n + "Value", 0);
    }
    static void pushSlots (midi::TrackOut& o, const juce::ValueTree& td)
    {
        for (int j = 0; j < midi::kSlots; ++j)
        {
            const int page = j < 6 ? 1 : (j - 6) / 6 + 2, k = j < 6 ? j : (j - 6) % 6;     // [midicc34] 4 pages
            auto c = ccNode (td, page);
            const juce::String act = page == 1 && k == 0 ? "pitchBendActive" : page == 1 && k == 1 ? "afterTouchActive" : "param" + juce::String (k + 1) + "Active";
            const auto b = binding (td, page, k);
            o.slot[j].store (b.packed() | ((int) c.getProperty (act, 0) ? midi::kSlotActive : 0u), std::memory_order_relaxed);
            o.base[j].store (value (td, page, k) + (b.kind == midi::SlotBend ? 8192 : 0), std::memory_order_relaxed);
            const int lo = b.kind == midi::SlotBend ? 0 : b.lo, hi = b.kind == midi::SlotBend ? 16383 : b.hi;
            o.range[j].store ((uint32_t) juce::jlimit (0, 16383, lo) | (uint32_t) juce::jlimit (0, 16383, hi) << 14, std::memory_order_relaxed);
        }
    }

    // [bugfix] Config::noteMask from the tracks' note flags (MIDI / AS-1 / PLUGIN): per-key MIDI IN note-offs
    void pushNoteMask()
    {
        uint32_t m = 0;
        for (int t = 0; t < 16; ++t) if (link.tracks[t].playsNotes()) m |= 1u << t;
        link.cfg.noteMask.store (m);
    }

    static constexpr const char* kSwitch[4] = { "bUseClock", "bUseStartStop", "bUseNoteCC", "bUseSongPosition" };

private:
    ProjectInfo* project = nullptr;
    int lastThru = -2;
    std::atomic<bool> rescanWanted { false }, haveAnnounce { false };

    juce::ValueTree settingsNode (int dir) const
    {
        return project->tree.getChildWithName ("MidiSettingData").getChildWithName (dir ? "Output" : "Input");
    }
    juce::String describe (int dir) const
    {
        juce::String s;
        for (int i = 0; i < 4; ++i) s << (getSwitch (dir, i) ? "1" : "0");
        s << " ch";
        for (int t = 0; t < 16; ++t) s << " " << (int) (dir ? link.cfg.chOut[t] : link.cfg.chIn[t]).load() + 1;
        return s;
    }

    // MIDI in -> a MIDI track plays its note (shifted by the incoming pitch in SCALE mode); others -> the engine
    void event (const midi::InEvent& e) override
    {
        auto& o = link.tracks[e.track];
        if (e.track < 16 && o.playsNotes())                                    // [stockgaps2] UTILITY MIDI IN TO MIDI TRACKS ([plugnotes] + PLUGIN)
        {
            if (e.type == midi::InAllOff) midiGate.allOff (e.track);
            else if ((e.type == midi::InNoteOn || e.type == midi::InNoteOff)
                     && ! midiGate.allow (e.track, e.note, e.type == midi::InNoteOn, link.cfg.inToMidiTracks.load())) return;
        }
        if ((e.type == midi::InNoteOn || e.type == midi::InNoteOff) && e.track < 16)
        {   // [quantfx3] live quantize / REC: the UI thread plays these (PadModes::midiIn); a note-off follows its note-on
            bool& via = uiVia[e.track][e.note & 127];
            const bool toUi = e.type == midi::InNoteOn ? (link.cfg.liveRoute.load() && (link.cfg.uiNoteMask.load() >> e.track & 1u)) : via;
            if (e.type == midi::InNoteOn) via = toUi; else via = false;
            if (toUi)
            {
                auto u = e;
                if (inEcho && e.type == midi::InNoteOn) u.flags |= midi::InEvent::kOwnEcho;
                if (! link.toUi.push (u)) ++inDrops;
                return;
            }
        }
        if (e.type == midi::InAllOff && e.track < 16)                          // [quantfx3] the UI drops its waiting ones
        {
            thruKeys.clear (e.track);                                          // [bugfix] (the engine sends the track's all-off)
            for (auto& v : uiVia[e.track]) v = false;
            if (! link.toUi.push (e)) ++inDrops;
        }
#ifdef SP16_TEST_FAKE_CDJ
        std::fprintf (stderr, "[sp16-mod] app: TEST MIDI in -> track %d type %d vel %d note %d cents %d%s\n", e.track + 1, e.type,
                      e.velocity, e.note, e.cents, o.isMidi.load() ? " (MIDI track: note out)" : "");
#endif
        if (o.playsNotes() && e.type == midi::InNoteOn) lfoHit (e.track);     // [lfofix] a MIDI IN note restarts the track's LFO
        if (o.playsNotes() && fxRoute != nullptr && (e.type == midi::InNoteOn || e.type == midi::InNoteOff || e.type == midi::InAllOff))
        {   // [midifx] through the track's MIDI FX (Engine): a press while it has any, its release the same way
            // [plugnotes] a PLUGIN track's notes always go to the engine (mfxMidiIn: its chain or straight to the plug-in)
            const int k = e.note & 127;
            bool via = false;
            if (e.type == midi::InAllOff) { via = true; for (auto& v : inVia[e.track]) v = false; }
            else if (e.type == midi::InNoteOn) via = inVia[e.track][k] = fxRoute->wanted (e.track) || o.plug.load() || o.routed();   // [multitrack]
            else { via = inVia[e.track][k]; inVia[e.track][k] = false; }
            if (via) { if (! link.toEngine.push (e)) ++inDrops; return; }
        }
        if (o.isMidi.load() && (e.type == midi::InNoteOn || e.type == midi::InNoteOff))
        {
            const int ch = link.cfg.chOut[e.track].load();
            if (ch < 0) return;
            // [bugfix] the note-off goes out on the key its note-on used (ThruKeys), not note1 + its (zero) cents
            if (e.type == midi::InNoteOff) { const int k = thruKeys.off (e.track, e.note); if (k < 0) return; const uint8_t m[3] { (uint8_t) (0x80 | ch), (uint8_t) k, 0 }; link.out.thruOwn (m, 3, e.track); return; }
            int note = (int) o.note1.load() + e.cents / 100 + o.transpose.load();   // [stockgaps] TRANSPOSE
            if (note < 0 || note > 127) return;
            note = gkey::liveMap (gkRoute, e.track, note);                    // [globalkey] ThruKeys keeps the key sent
            if (e.type == midi::InNoteOn && silent (e.track)) return;          // [midimixer] muted: no new notes
            if (const int k = thruKeys.off (e.track, e.note); k >= 0)          // [bugfix] the same key again: end the old one
            { const uint8_t x[3] { (uint8_t) (0x80 | ch), (uint8_t) k, 0 }; link.out.thruOwn (x, 3, e.track); }
            thruKeys.on (e.track, e.note, note);
            const uint8_t m[3] { (uint8_t) ((e.type == midi::InNoteOn ? 0x90 : 0x80) | ch), (uint8_t) note, e.type == midi::InNoteOn ? e.velocity : (uint8_t) 0 };
            link.out.thruOwn (m, 3, e.track);
            return;
        }
        if (e.type == midi::InCc) { if (! link.toUi.push (e)) ++inDrops; return; }   // [midiincc] parameters: UI thread
        if (e.type == midi::InPitchBend && e.note == 2) { if (! link.toEngine.push (e)) ++inDrops; return; }   // [multitrack] NOTES TO: to the plug-in
        if (e.type == midi::InPitchBend && e.note == 1) { if (! link.toUi.push (e)) ++inDrops; return; }   // [motionrec] MIDI track bend
        if (e.type == midi::InPitchBend && (link.cfg.recMotion.load (std::memory_order_relaxed) >> (e.track & 15) & 1u)) { if (! link.toUi.push (e)) ++inDrops; }   // [motionrec] + the PITCH lane
        if (! link.toEngine.push (e)) ++inDrops;
    }
    int inDrops = 0;

    struct AlsaSink final : midi::Sink
    {
        void send (int port, const uint8_t* b, int n) override { midi_out_send (port, b, n); }
    };

    void run() override
    {
        AlsaSink sink;
        double nextScan = 0.0;
        // JUCE's priorities are SCHED_OTHER on Linux: real time below the audio thread (role map: FIFO 70)
        thread_role ("midi_out");                                                // [pretest] was: SCHED_FIFO 70 here

        while (! threadShouldExit())
        {
            const double now = midi::monoNow();
            const double next = link.out.pump (now, sink);
            if (const bool announced = rescanWanted.exchange (false); announced || now >= nextScan)
            {   // after an announce, one more look 2 s later (a device may finish setting up after its first port)
                midi_out_rescan();
                nextScan = now + (announced || ! haveAnnounce.load() ? 2.0 : 30.0);
            }
            // [opt A4] sleep until the next due event, the next scan, or a producer's wake-up (was: a 1 ms poll)
            link.out.sleepUntil (std::min (next, nextScan));
        }
        link.out.pump (midi::monoNow(), sink);                    // close() queued a panic: the note-offs go out
    }
};
