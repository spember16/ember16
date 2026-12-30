// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midiincc] MIDI IN control, UI thread (docs/MIDI_IN.md): the CCs InRouter passed on (stock 1.60's per-CC table,
// midi/MidiInCc.h) become the same tree writes / engine pushes as the knobs, so every page shows the move and SAVE keeps
// it. CC 0 + CC 32 select scene / pattern through the Sequencer like the keys. Also on the UI thread: the switch gate
// (Config::switchQueued / bankDone), PITCH mode + bend range for the router, the feedback guard's log line and the
// CHANNEL MAPPING echo-risk log. Called by Shell::timerCallback every tick; nothing here runs on the audio thread.
#pragma once
#include "MidiHub.h"
#include "MidiInCc.h"
#include "../AppContext.h"
#include "../Sequencer.h"
#include "../VoiceTree.h"
#include "../mix/TrackMix.h"
#include "../fx/FxTree.h"
#include "../pages/PbDetail.h"
#include "../strip/TouchStrip.h"
#include "../Log.h"
#include "../motion/MotionRec.h"                   // [motionrec]

class MidiInControl
{
public:
    std::function<void (const midi::InEvent&)> onNote;          // [quantfx3] MIDI IN notes routed to the UI thread
    // blocked: the SAMPLING / EDIT screen is shown or a take runs (stock: no scene / pattern switch then)
    // edited: called once after this tick changed parameters (the shown page re-reads them)
    // edited (mask of tracks changed) at most every 8 ticks (~25 a second) while CCs stream in
    void tick (AppContext& app, Sequencer* seq, bool blocked, const std::function<void (uint32_t)>& edited)
    {
        if (app.midi == nullptr) return;
        auto& cfg = app.midi->link.cfg;
        const bool pitchMode = app.stripMode == 0;                   // stock: bend only in touch strip PITCH mode
        if (cfg.bendOn.load() && ! pitchMode) cfg.bendReset.fetch_add (1);   // leaving PITCH: no bend left behind
        cfg.bendOn.store (pitchMode);
        if (++ticks % 50 == 1 && app.project != nullptr)             // bend range = the strip's PITCH SETTING (stock)
        {
            int b, t; strip::pitchRange (app.project, b, t);
            cfg.bendRangeCents.store (midiin::bendRange (b, t));
        }
        cfg.recMotion.store (seq != nullptr ? seq->motionRecMask() : 0u);   // [motionrec] MIDI tracks' CC / bend reach us
        const uint32_t sent = cfg.bankSent.load();
        midi::InEvent buf[256];
        int n = 0;
        while (n < 256 && app.midi->link.toUi.pop (buf[n])) ++n;
        for (int i = 0; i < n; ++i)
        {
            const auto& e = buf[i];
            if ((e.type == midi::InNoteOn || e.type == midi::InNoteOff || e.type == midi::InAllOff) && e.track <= 15)
            { if (onNote) onNote (e); continue; }                       // [quantfx3] live quantize / REC (PadModes::midiIn)
            if (e.type == midi::InPitchBend && e.track <= 15)          // [motionrec] bend: a MIDI track's PITCH BEND slot /
            {                                                           // a SAMPLE track's PITCH lane (newest of this tick)
                bool later = false;
                for (int j = i + 1; j < n && ! later; ++j) later = buf[j].track == e.track && buf[j].type == midi::InPitchBend;
                if (! later) motionBend (app, e);
                continue;
            }
            if (e.type != midi::InCc || e.track > 15) continue;
            bool later = false;                                         // a knob sweep: only the newest value counts
            if (e.note != 0 && e.note != 32)
                for (int j = i + 1; j < n && ! later; ++j) later = buf[j].track == e.track && buf[j].note == e.note && buf[j].type == midi::InCc;
            if (! later && e.cents == 1) { if (applyMidiTrackCc (app, e.track, e.note, e.velocity)) editMask |= 1u << e.track; continue; }   // [motionrec]
            if (! later && apply (app, seq, blocked, e.track, e.note, e.velocity)) editMask |= 1u << e.track;
        }
        cfg.bankDone.store (sent);
        cfg.switchQueued.store (seq != nullptr && seq->userSwitchQueued());
        if (editMask != 0 && ticks - lastEdit >= 8 && edited) { edited (editMask); editMask = 0; lastEdit = ticks; }
        if (ticks % 200 == 0) housekeeping (app);
        if (applied > 0 && app.nowSec() - lastLog > 2.0)
        {
            logLine ("MIDI in: " + juce::String (applied) + " CC applied (last: track " + juce::String (lastTrack + 1) + " CC "
                     + juce::String (lastCc) + " = " + juce::String (lastVal) + ")");
            applied = 0; lastLog = app.nowSec();
        }
    }

    // [motionrec] REC + PLAY, a MIDI / AS-1 track's channel: CC `cc` = v moves the track's CC page parameter that sends
    // that plain CC (CC1-CC4 pages, first match; a guide's 14-bit / NRPN binding is not matched), exactly as its knob
    // (value, MIDI out) and records it into its motion lane. No parameter sends that CC: nothing (not recorded).
    static bool applyMidiTrackCc (AppContext& app, int t, int cc, int v)
    {
        if (app.project == nullptr || app.midi == nullptr) return false;
        auto td = tracks::track (app, t);
        for (int page = 1; page <= 4; ++page)
            for (int k = page == 1 ? 2 : 0; k < 6; ++k)
            {
                const auto b = MidiHub::binding (td, page, k);
                if (b.kind != guide::Cc7 || b.a != cc) continue;
                const int x = b.clamp (v);
                if (MidiHub::value (td, page, k) != x) { miditrack::setValue (td, page, k, x); miditrack::sendParam (app.midi, t, td, page, k); }
                motionrec::touch (app, t, mod::midiSlotDest (MidiHub::slotIndex (page, k)), (float) x);
                return true;
            }
        return false;
    }
    // [motionrec] pitch bend while REC + PLAY. MIDI / AS-1 track (note 1, cents = raw 0..16383): its PITCH BEND
    // parameter (CC1 page row 1) as the knob + its lane. SAMPLE track (stock's bend, the engine plays it live): the
    // track's PITCH lane = PITCH + the bend in cents.
    static void motionBend (AppContext& app, const midi::InEvent& e)
    {
        if (app.project == nullptr) return;
        const int t = e.track & 15;
        if (e.note == 1)
        {
            if (app.midi == nullptr) return;
            auto td = tracks::track (app, t);
            const int raw = juce::jlimit (0, 16383, (int) e.cents);
            if (MidiHub::value (td, 1, 0) != raw - 8192) { miditrack::setValue (td, 1, 0, raw - 8192); miditrack::sendParam (app.midi, t, td, 1, 0); }
            motionrec::touch (app, t, mod::midiSlotDest (0), (float) raw);
            return;
        }
        motionrec::touch (app, t, mod::Pitch, (float) juce::jlimit (-2400, 2400, app.project->tracks[t].pitchCent + (int) e.cents));
    }
    // one CC on track t (the router checked channel, NOTE/CC, table and track type). Returns true when a parameter moved.
    bool apply (AppContext& app, Sequencer* seq, bool blocked, int t, int cc, int v)
    {
        using midiin::Target;
        auto* p = app.project;
        if (p == nullptr) return false;
        const auto rule = midiin::ccTarget (cc);
        auto& tr = p->tracks[t];
        bool changed = true, voice = true;
        switch (rule.t)
        {
            case Target::Scene:
                if (blocked || seq == nullptr) return false;
                bank.cc0 (v);
                return false;
            case Target::Pattern:
            {
                if (blocked || seq == nullptr) return false;
                int s, k;
                if (bank.cc32 (v, seq->currentScene(), seq->userSwitchQueued(), s, k))
                {
                    seq->midiSelect (s, k);
                    logLine ("MIDI in: CC 32 = " + juce::String (v) + (s >= 0 ? " scene " + juce::String (s + 1) : juce::String()) + " pattern " + juce::String (k + 1));
                }
                return false;
            }
            case Target::Volume: case Target::Pan: case Target::Send:
            {
                const int k = rule.t == Target::Volume ? 0 : rule.t == Target::Pan ? 1 : 2;
                const int x = k == 1 ? midiin::scale (-64, 65, v) : midiin::scale (0, 128, v);
                changed = trackmix::set (app, t, k, x); voice = false;
                break;
            }
            case Target::Mute:
            {
                auto td = tracks::track (app, t);
                const bool on = midiin::high (v);
                if ((bool) td.getProperty ("muteSetting", false) == on) return false;
                if (seq != nullptr) seq->syncMutes();
                td.setProperty ("muteSetting", on, nullptr);
                tracks::pushMuteSolo (app); voice = false;
                break;
            }
            case Target::TimeStretch:
            {
                static const char* mode[3] = { "Off", "Resample", "MT" };
                const int i = midiin::stretchIndex (v);
                const bool grain = vtree::isGrain (*p, t), wave = vtree::isWave (*p, t);
                if (! grain && ! wave && tr.stretch == mode[i]) return false;
                if (grain) vtree::setGrain (*p, t, false);
                if (wave) vtree::setWave (*p, t, false);
                tr.stretch = mode[i];
                vtree::set (*p, t, "PlaybackData", "stretchMode", tr.stretch);
                app.model.track[t].ts = i;
                if (i == 2 && app.projects != nullptr) app.projects->splitTrack (t);
                break;
            }
            case Target::Loop:
                if (tr.loop == midiin::high (v)) return false;
                tr.loop = midiin::high (v);
                vtree::set (*p, t, "PlaybackData", "bLoop", tr.loop);
                break;
            case Target::Trigger:
            {
                const juce::String want = midiin::high (v) ? "Gate" : "OneShot";
                if (tr.trigger == want || (want == "OneShot" && tr.trigger.isEmpty())) return false;
                tr.trigger = want;
                vtree::setTrack (*p, t, "triggerMode", tr.trigger);
                break;
            }
            case Target::Pitch:
            {
                const int c = midiin::pitchCents (v, tr.stretch == "MT");
                if (c == tr.pitchCent) return false;
                tr.pitchCent = c;
                vtree::set (*p, t, "PlaybackData", "pitchCent", tr.pitchCent);
                motionrec::touch (app, t, mod::Pitch, (float) c);         // [motionrec] as the knob
                break;
            }
            case Target::Start: case Target::LoopStart: case Target::Length:
            {
                const juce::int64 frames = tr.audio.getNumSamples();
                if (frames < pbd::kMinLength * 2) return false;
                juce::int64 g[PBD_MAX_GRID + 2];
                const int ng = pbd::gridPoints (frames, (int) tracks::track (app, t).getChildWithName ("SliceData").getProperty ("nGrids", 16),
                                                false, g, PBD_MAX_GRID + 2);
                const juce::int64 x = g[midiin::gridIndex (ng, v)];
                pbd::Region r; r.start = tr.start; r.loopStart = tr.loopStart; r.length = tr.length;
                if (rule.t == Target::Start) pbd::setStart (r, frames, x);
                else if (rule.t == Target::LoopStart) pbd::setLoop (r, frames, x);
                else pbd::setLength (r, frames, juce::jmin (x, frames - r.start));
                if (r.start == tr.start && r.loopStart == tr.loopStart && r.length == tr.length) return false;
                tr.start = r.start; tr.loopStart = r.loopStart; tr.length = r.length;
                vtree::set (*p, t, "PlaybackData", "startSample", (int) tr.start);
                vtree::set (*p, t, "PlaybackData", "loopStartSample", (int) tr.loopStart);
                vtree::set (*p, t, "PlaybackData", "lengthSample", (int) tr.length);
                break;
            }
            case Target::Velocity: vtree::set (*p, t, "AmpEnvelopeData", "volumeIndex", midiin::scale (0, 128, v)); break;
            case Target::Attack: vtree::set (*p, t, "AmpEnvelopeData", "attackNorm", vtree::indexNorm (v)); break;
            case Target::Hold: vtree::set (*p, t, "AmpEnvelopeData", "holdNorm", vtree::indexNorm (v)); break;
            case Target::Release: vtree::set (*p, t, "AmpEnvelopeData", "releaseNorm", vtree::indexNorm (v)); break;
            case Target::Fx:
            {
                const auto* ty = fxtree::type (fxtree::node (app, t, rule.slot));
                int bankIx = -1;
                for (int i = 0; i < fx::stock::count(); ++i) if (fx::stock::types()[i] == ty) bankIx = i;
                if (ty == nullptr) return false;                                     // empty slot
                // stock effects: stock's table, never changed; [leanings] ours: knobs 1-6 in page order (FX1 / FX2 only)
                const int k = bankIx >= 0 ? midiin::fxSlot (bankIx, rule.param)
                                          : midiin::ourFxSlot (rule.param, ty->numParams, [ty] (int i) { return ty->params[i].name[0] != 0; },
                                                               [ty] (int i) { return ty->params[i].treeKey != nullptr && ! std::strcmp (ty->params[i].treeKey, "bSync"); });
                if (k < 0 || k >= ty->numParams) return false;                       // no such Param on this effect
                fxtree::setValue (app, t, rule.slot, k, fx::fromNorm (ty->params[k], v / 127.0));
                voice = false;
                break;
            }
            case Target::SeqOffset: case Target::RetrigCount: case Target::RetrigSpeed:
            {
                if (seq == nullptr) return false;
                auto d = seq->trackDefaults (t);
                if (rule.t == Target::SeqOffset) d.offset = midiin::scale (-seq::kOffsetMax, seq::kOffsetMax + 1, v);
                else if (rule.t == Target::RetrigCount) d.retrigCount = midiin::scale (1, 9, v);
                else { const int i = midiin::scaleShift (0, 9, v); d.retrigSpeed = seq::makeFraction (seq::kRetrigSpeeds[i].perBeat, seq::kRetrigSpeeds[i].beats); }
                seq->setTrackDefaults (t, d); voice = false;
                break;
            }
            case Target::LfoSpeed:
                if (vtree::build (*p, t).lfoSync) vtree::setLfoSyncOf (vtree::node (*p, t, "LfoData"), midiin::scaleShift (0, 12, v));   // [stockrates]
                else vtree::set (*p, t, "LfoData", "speed", vtree::indexNorm (v));
                break;
            case Target::LfoDepth: vtree::set (*p, t, "LfoData", "depth", midiin::scale (-64, 64, v)); break;
            case Target::LfoPhase: vtree::set (*p, t, "LfoData", "phaseOffset", midiin::scale (0, 100, v)); break;
            default: return false;                                          // CC 3: stock's empty handler
        }
        if (! changed) return false;
        if (voice) app.engine.trackChanged (t);
        ++applied; lastTrack = t; lastCc = cc; lastVal = v;
        return true;
    }

    // [midiincc] CHANNEL MAPPING warning (ours): the MIDI / AS-1 track whose OUT channel is track t's IN channel, or -1
    static int echoRisk (const midi::Link& l, int t)
    {
        int8_t in[16], out[16]; uint32_t m = 0;
        for (int i = 0; i < 16; ++i) { in[i] = l.cfg.chIn[i].load(); out[i] = l.cfg.chOut[i].load(); if (l.tracks[i].isMidi.load()) m |= 1u << i; }
        return midiin::echoRiskTrack (t, in, out, m);
    }

    midiin::BankSelect bank;

private:
    int ticks = 0, applied = 0, lastTrack = 0, lastCc = 0, lastVal = 0, lastEdit = -100;
    uint32_t editMask = 0;
    double lastLog = 0.0;
    uint32_t loggedHits = 0;                                     // bit per channel: guard drop logged
    uint32_t loggedNoteHits = 0;                                 // [quantfx3] the same for notes
    juce::String lastRisk;

    const void* fx3Logged = nullptr;                             // [quantfx3] project the FX3 CC line was logged for
    void housekeeping (AppContext& app)                          // once a second
    {
        auto& l = app.midi->link;
        if (app.project != nullptr && app.project != fx3Logged)  // [quantfx3] once per loaded project
        {
            fx3Logged = app.project;
            logLine ("MIDI in: FX Param1-6 = CC 46-51 (FX1), 63-68 (FX2), " + juce::String (midiin::kFx3CcFirst) + "-"
                     + juce::String (midiin::kFx3CcFirst + 5) + " (FX3, ours)");
        }
        for (int ch = 0; ch < 16; ++ch)
            if (! (loggedHits >> ch & 1u) && l.cfg.echo.hits[ch].load() > 0)
            {
                loggedHits |= 1u << ch;
                logLine ("MIDI in: echo of our CC dropped on CH." + juce::String (ch + 1) + " (feedback guard)");
            }
        for (int ch = 0; ch < 16; ++ch)                          // [quantfx3] notes: played, never recorded
            if (! (loggedNoteHits >> ch & 1u) && l.cfg.noteEcho.hits[ch].load() > 0)
            {
                loggedNoteHits |= 1u << ch;
                logLine ("MIDI in: echo of our note on CH." + juce::String (ch + 1) + " (not recorded)");
            }
        juce::String risk;                                       // logged when it changes (project load, CH MAPPING)
        for (int t = 0; t < 16; ++t)
            if (const int m = echoRisk (l, t); m >= 0)
                risk << "MIDI in: CH." << (l.cfg.chIn[t].load() + 1) << " is TRACK " << (t + 1) << " IN and MIDI TRACK " << (m + 1) << " OUT (echo risk)\n";
        if (risk != lastRisk)
        {
            lastRisk = risk;
            for (auto& line : juce::StringArray::fromLines (risk)) if (line.isNotEmpty()) logLine (line);
        }
    }
};
