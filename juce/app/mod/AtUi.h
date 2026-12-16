// [mod] Aftertouch, UI-thread side (Shell calls poll() every panel frame, 5 ms):
//   * pad pressure -> the engine's mod bus (sample tracks with AT DEST ON follow the AFTERTOUCH SETTING page)
//   * MIDI tracks: pad pressure out as MIDI aftertouch (1.63 MIDIAT / AT MODE): with the track's MIDI CC page After Touch
//     ACTIVE (MidiTrackData/MidiCc1Data afterTouchActive), while the pad is held: the pressure 0..127; inside the dead
//     zone and on release: the After Touch value (afterTouchValue, the resting value). CHANNEL = channel pressure
//     {0xD0|ch, v}; POLY = poly key pressure {0xA0|ch, note, v} on every note the track really sounds (the held pad
//     drives every sounding note, 1.63; [atout] the sender's note book: after MIDI FX PITCH / ARP, SCALE / DRUM MAP pad
//     keys, step-locked notes; was note1 + chord). Sent only when the value changes. ACTIVE off: nothing (stock never
//     sent pad pressure). [atout] A MIDI MIXER muted / soloed-out track sends none (a mute during a hold: the rest once).
//   * the project's AFTERTOUCH SETTING page (8 slots) -> the bus, re-read every 50 ms (project changes, edits).
//
// unit's calibration + PAD THRESHOLD / SENSITIVITY / CURVE), 1.63's dead zone 16 on top. In PLAY / TRACK pad mode pad i = track i; [merge] in SLICE / SCALE
// the selected track follows the strongest held pad (Shell passes PadModes::padTrack).
//
// Storage of the page (ours, stock-safe): properties on the project's RibbonData node, modAtDest<i> / modAtBottom<i> /
// modAtTop<i> (i 0..7; BOTTOM / TOP in the page's display units, mod::atRange). Stock ignores unknown properties.
// 1.63 itself stored the page as RibbonData/UserSetting2 items (target = stock packed ribbon id, topValue /
// extension) is not decoded here, so a 1.63 project's AFTERTOUCH SETTING page is not read (UserSetting2 is kept as is).
#pragma once
#include "../AppContext.h"
#include "../midi/MidiHub.h"
#include "ModCore.h"

namespace mod
{
inline juce::ValueTree ribbon (ProjectInfo* p) { return p != nullptr ? p->tree.getChildWithName ("RibbonData") : juce::ValueTree(); }

// [atfeel] the project's AT RELEASE (ms, RibbonData modAtRelease; missing = 60 ms, 1.63's glide) and a slot's own
// (modAtRelease0..7; 0 / missing = PAGE). Snapped to the page's choices (atfeel::relMsOf).
inline int pageReleaseMs (const juce::ValueTree& r)
{
    return atfeel::relMsOf (atfeel::relIndexOf (r.isValid() ? (int) r.getProperty ("modAtRelease", atfeel::kRelDefaultMs) : atfeel::kRelDefaultMs));
}
inline int slotReleaseMs (const juce::ValueTree& r, int i)           // 0 = PAGE
{
    const int v = r.isValid() ? (int) r.getProperty ("modAtRelease" + juce::String (i), 0) : 0;
    return v > 0 ? atfeel::relMsOf (atfeel::relIndexOf (v)) : 0;
}

// the page from the tree (display units) -> engine table
inline AtTable readAtTable (ProjectInfo* p)
{
    AtTable t;
    auto r = ribbon (p);
    if (! r.isValid()) return t;
    static const struct Ids
    {
        juce::Identifier d[kAtSlots], b[kAtSlots], t[kAtSlots], r[kAtSlots], page { "modAtRelease" };
        Ids() { for (int i = 0; i < kAtSlots; ++i) { d[i] = "modAtDest" + juce::String (i); b[i] = "modAtBottom" + juce::String (i); t[i] = "modAtTop" + juce::String (i); r[i] = "modAtRelease" + juce::String (i); } }
    } ids;
    const int pageMs = pageReleaseMs (r);                            // [atfeel]
    for (auto& s : t.s) s.rel = atfeel::relSec (pageMs);
    for (int i = 0; i < kAtSlots; ++i)
    {
        const int dest = (int) r.getProperty (ids.d[i], 0);
        if (dest == None || kindOf (dest) == KNone || kindOf (dest) == KMidi) continue;
        int lo, hi; atRange (dest, lo, hi);
        const int b = (int) r.getProperty (ids.b[i], lo), tp = (int) r.getProperty (ids.t[i], hi);
        auto& s = t.s[t.n++];
        s.dest = dest;
        s.nb = juce::jlimit (0.0f, 1.0f, (float) (b - lo) / (float) (hi - lo));
        s.nt = juce::jlimit (0.0f, 1.0f, (float) (tp - lo) / (float) (hi - lo));
        const int own = (int) r.getProperty (ids.r[i], 0);           // [atfeel] 0 / missing = PAGE
        if (own > 0) s.rel = atfeel::relSec (atfeel::relMsOf (atfeel::relIndexOf (own)));
    }
    return t;
}

class AtUi
{
public:
    // [pads audit] the pressure stock reports while a pad is held: the shaped value 0..1023 (after the unit's calibration
    // and PAD THRESHOLD / SENSITIVITY / CURVE, src/padsense.h), with 1.63's anti-jitter dead zone 16 (1.63 at_level)
    // [atfeel] + the machine-wide AT feel (UTILITY > AFTERTOUCH SETTING: AT THRESHOLD / SENSITIVITY / CURVE,
    // ModCore.h atfeel); the defaults are 1.63's formula bit for bit
    static atfeel::Feel feelOf (const MachineSettings& m) { atfeel::Feel f; f.sens = m.atSens; f.curve = m.atCurve; f.thrIdx = m.atThreshold; f.atkIdx = m.atAttack; return f; }
    static float pressure01 (const MachineSettings& m, int value) { return feelOf (m).pressure (value); }

    // every panel frame; padDown[i] = pad i is held; padTrack[i] = the track pad i plays in the current pad mode
    // (-1 none; nullptr = pad i plays track i). [merge] several pads on one track (SLICE / SCALE): the strongest wins.
    void poll (AppContext& app, const panel_state_t& ps, const bool* padDown, const int* padTrack = nullptr)
    {
        auto& bus = app.engine.modBus();
        if (++frames % 10 == 0 || app.project != lastProject)      // 50 ms: the page -> bus
        {
            lastProject = app.project;
            AtTable t = readAtTable (app.project);
            t.atkTau = atfeel::atkTauOf (app.settings.atAttack);    // [atfeel] machine-wide AT ATTACK
            if (std::memcmp (&t, &posted, sizeof t) != 0) { posted = t; bus.postAt (t); }
            pageRelMs = pageReleaseMs (ribbon (app.project));         // [atfeel] MIDI out RELEASE
        }
        if (frames % 200 == 0)                                     // 1 s: LFO PROB / MUTE activity (audio thread)
            if (const uint32_t b = bus.blockedSteps(); b != lastBlocked)
            {
                logLine ("LFO gate: " + juce::String ((int) (b - lastBlocked)) + " step(s) blocked (PROB / MUTE)");
                lastBlocked = b;
            }
        const atfeel::Feel feel = feelOf (app.settings);
        const double now = app.nowSec();                            // [atfeel] MIDI out follower time step
        dt = lastPoll > 0.0 ? (float) juce::jlimit (0.0, 0.05, now - lastPoll) : 0.005f;
        lastPoll = now;
        float press[16] {};
        bool held[16] {};
        for (int i = 0; i < 16; ++i)
        {
            const int t = padTrack != nullptr ? padTrack[i] : i;
            if (t < 0 || t >= 16 || ! padDown[i]) continue;
            held[t] = true;
            press[t] = std::max (press[t], feel.pressure (ps.pad_value[i]));              // [pads audit] shaped, [atfeel]
        }
        for (int t = 0; t < 16; ++t)
        {
            const float p = press[t];
            const bool sil = app.midi != nullptr && app.midi->silent (t);  // [atout] a mute / unmute during a steady hold
            const bool flip = sil != wasSilent[t];
            wasSilent[t] = sil;
            if (std::abs (p - last[t]) < 0.5f / 127.0f)
            {
                if (follow[t].moving || flip) midiPressure (app, t, held[t], p);   // [atfeel] a MIDI ease still running
                continue;
            }
            if ((p > 0.0f) != (last[t] > 0.0f) || p >= 1.0f)
                logLine ("AT track " + juce::String (t + 1) + " pressure " + juce::String ((int) std::lround (p * 127.0f)));
            bus.setPressure (t, p);                                // sample tracks (the bus checks AT DEST)
            last[t] = p;
            midiPressure (app, t, held[t], p);
        }
    }

private:
    float last[16] {};
    atfeel::MidiFollow follow[16];                                  // [atfeel] MIDI out ATTACK / RELEASE
    float dt = 0.005f;
    double lastPoll = 0.0;
    int pageRelMs = atfeel::kRelDefaultMs;
    int sent[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    int frames = 0;
    bool wasSilent[16] {};                                          // [atout]
    bool polyHeld[16] {};                                           // [atout] the sender holds a poly value of the track
    uint32_t lastBlocked = 0;
    ProjectInfo* lastProject = nullptr;
    AtTable posted;

    void midiPressure (AppContext& app, int t, bool held, float p)
    {
        if (app.midi == nullptr || app.project == nullptr || ! app.midi->link.tracks[t].isMidi.load()) return;
        auto td = app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t));
        const auto cc = td.getChildWithName ("MidiTrackData").getChildWithName ("MidiCc1Data");
        const bool poly = (int) td.getChildWithName ("LfoData").getProperty ("atDepth", 0) == 1;
        if (polyHeld[t] && ! poly) { app.midi->link.out.uiPolyTrack (t, 0, 0, 2); polyHeld[t] = false; }   // [atout] forget
        if (! (bool) (int) cc.getProperty ("afterTouchActive", 0))
        {
            if (polyHeld[t]) { app.midi->link.out.uiPolyTrack (t, 0, 0, 2); polyHeld[t] = false; }       // [atout]
            sent[t] = -1; follow[t] = {}; return;
        }
        // [atout] MIDI MIXER MUTE / SOLO out: no pressure (as no notes); a hold under way eases back to the rest value once
        if (app.midi->silent (t)) { if (sent[t] < 0) return; held = false; p = 0.0f; }
        const int rest = juce::jlimit (0, 127, (int) cc.getProperty ("afterTouchValue", 0));
        // [atfeel] defaults: round (p x 127) while pressed, the rest value at once (1.63); longer ATTACK / RELEASE ease
        const int v = follow[t].step (held, p, rest, dt, atfeel::atkMsOf (app.settings.atAttack), pageRelMs);
        if (v == sent[t]) return;
        sent[t] = v;
        const int ch = app.midi->trackChannel (t);
        if (ch < 0) return;
        if (! poly)
        {
            const uint8_t m[2] { (uint8_t) (0xD0 | ch), (uint8_t) v };
            app.midi->link.out.uiSend (m, 2);
            if ((v == rest || v == 127) && ! follow[t].moving) logLine ("AT out track " + juce::String (t + 1) + " channel pressure " + juce::String (v));
            return;
        }
        // [atout] POLY: on the notes the track really sounds (the sender's note book: after MIDI FX PITCH / ARP, SCALE /
        // DRUM MAP pad notes, step-locked notes), was: note1 + chord intervals (wrong keys after PITCH or in SCALE mode);
        // the rest value also reaches the notes pressured last when they have ended (pad up before the ease)
        app.midi->link.out.uiPolyTrack (t, ch, v, v == rest ? 1 : 0);
        polyHeld[t] = v != rest;
        if ((v == rest || v == 127) && ! follow[t].moving) logLine ("AT out track " + juce::String (t + 1) + " poly pressure " + juce::String (v));
    }
};
}
