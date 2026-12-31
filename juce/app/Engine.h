// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Playback engine (audio thread): step sequencer + the sample voices (Voice.h: envelope, gate/one-shot, loop, reverse,
// choke, retrigger fade, LFO, RESMPL / M.TMP). Track parameters reach the audio thread as snapshots (trackChanged).
#pragma once
#include <chrono>
#include "Project.h"
#include "BlockLen.h"   // [lowlat]
#include "Stretch.h"
#include "Voice.h"      // [voice]
#include "VoiceTree.h"  // [voice]
#include "DjLink.h"
#include "LinkSync.h"
#include "Metronome.h"                                  // [system]
#include "SeqCore.h"                                     // [sequencer]
#include "PadCore.h"                                                        // [pads]
#include <climits>
#include "DiagRecorder.h"                                                 // [diagrec]
#include "midi/MidiCore.h"                                                  // [midi]
#include "fx/FxHost.h"                                                       // [fxframe]
#include "fx/Registry.h"                                                    // [fxframe]
#include <atomic>
#include <cmath>
#include <thread>                                                        // [wave] table builds
#include "Log.h"                                                         // [wave]
#include "RenderTap.h"
#include "JamRec.h"             // [jamrec]
#include "Simd.h"                                                          // [optaudio]
#include "Vban.h"                                                       // [vban] NETWORK AUDIO
#include "UsbAudio.h"                                                   // [usbaudio] USB AUDIO OUT
#include "mix/MixBus.h"                                                   // [mixout] send / master buses
#include "mix/OutVol.h"                                                   // [phonesknob] output-volume pot
#include "Sampler.h"                                                      // [sampling]
#include "AudioInput.h"                                                   // [integrate] one input per block
#include "BpmDetect.h"                                                    // [integrate] AUDIO INPUT BPM
#include "AudioProbe.h"                                                   // [unitfix] per-block profile hooks
#include "MultiCore.h"                                                   // [multicore] tracks on several cores
#include "plugin/ClapHost.h"                                              // [plugintrack] CLAP plug-ins
#include "engines/E16Clap.h"                                               // [instruments] INSTRUMENT tracks
#include "mfx/Sink.h"                                                     // [midifx] MIDI FX chains
#include "GlobalKey.h"                                                    // [globalkey] the key stage on outgoing notes
#include <memory>
#include <time.h>

// [merge] the sequencer's raw step locks go to the voice as they are: both must mean "no lock" the same way
static_assert (vc::kNoLock == seq::kNoLock, "sequencer and voice disagree on the no-lock value");
static_assert (midi::kCcLaneBase == seq::kCcLaneBase && midi::kSlots == 24, "[midicc34] CC3 / CC4 lane encoding, mod::Bus::midiAmt size");

// [scenecut] what a queued scene change brings at its hand-over frame (ProjectService::decorate attaches it through
// Sequencer::queueSnap): the tracks whose sample changes with the scene fade out just before the frame (their old
// settings) and take `params` at it, so the new scene's first step already plays its new sample. Other tracks play
// through and get their new settings from the UI (ProjectService::takeScene), as a knob edit. Immutable once queued.
struct SceneHandover final : seq::SnapExtra
{
    uint32_t cut = 0;                                   // bit t: track t takes params[t] at the hand-over
    vc::VoiceParams params[16];
    std::shared_ptr<SampleData> keep[16];               // their samples stay alive as long as this pattern can play
};

class Engine
{
public:
    Engine() { voices->fxMod = fx.get(); voices->bus.motion = &motionOut;   /* [motionrec] */ ain::setSource (&capture); pool.bind (&Engine::trackJob, this);
               e16::hooks().run = [] (void* p, int n, e16::JobFn f, void* c) { static_cast<mc::Pool*> (p)->shareJobs (n, f, c); };   // [instsched] voices: side jobs of the track pass
               e16::hooks().blockLoad = [] (void* p) { return static_cast<mc::Pool*> (p)->blockFraction(); };   // [instsched] the deadline check
               e16::hooks().poolCtx = &pool; }   // [multicore] bind   // [integrate] THRU tracks read `capture`                          // [merge] the mod bus drives the FX host's params
    ~Engine() { if (e16::hooks().poolCtx == &pool) e16::hooks() = {}; pool.stop(); }   // [instruments]                                          // [multicore] helpers gone before the engine
    // [multicore] audioCores: 1 = everything on the audio thread (the default: no threads), 2 / 3 = + helper threads
    // (MultiCore.h). Call while the audio renderer is not set (Main.cpp: before audio_set_renderer). Returns the cores
    // in use; `why` says why fewer. Logs one line.
    int startCores (int cores, const mc::Config& cfg = {}, char* why = nullptr, int whyLen = 0)
    {
        return pool.start (cores, cfg, why, whyLen);
    }
    void stopCores() { pool.stop(); }
    const mc::Pool& corePool() const { return pool; }
    void setProject (ProjectInfo* p)                      // call while stopped
    {
        project = p;
        for (auto& x : padSlice) x.store (-1);
        for (auto& x : padCents) x.store (INT_MIN);                                  // [pads]
        for (int t = 0; t < 16; ++t) trackChanged (t);                              // [voice]
        voices->guardOff.store (0xffffu);                                           // [scenecut]
        hoDone.store (0);
        stopAll.store (true);
        tempo.store (p->bpm);
    }

    // ---- [scenecut] scene hand-over (SceneHandover), UI side --------------------------------------------------------
    // Before a handed-over track's settings are queued: its M.TMP stretchers exist and its buffers are present +
    // locked (as trackChanged does before a post), so the audio thread neither allocates nor faults at the frame.
    void prepareHandover (int t, const vc::VoiceParams& p)
    {
        if (t < 0 || t >= 16) return;
        if (p.stretch == vc::Stretch::MT && p.lowL != nullptr && p.hits != nullptr)
        {
            const int had = voices->stretchers();
            voices->ensureStretch (t);
            if (voices->stretchers() != had) threads_mlock_new();
        }
        lockBuffers (p);
    }
    // The tracks the audio thread handed over when scene s took over (0 = none, or another scene's); taken once.
    uint32_t takeHandedOver (int s) { const uint64_t v = hoDone.exchange (0); return (int) (v >> 32) == s + 1 ? (uint32_t) v : 0u; }
    // The UI posted the new scene's settings of every track: snapshots of all tracks apply again (TrackVoices guard).
    void releaseHandGuards() { voices->guardOff.store (0xffffu); }
    // Mac tests: a track's settings as the audio thread has them (not thread-safe)
    const vc::VoiceParams& paramsForTest (int t) const { return voices->params[t & 15]; }

    // Synced to Pro DJ Link: start on the master's next downbeat; otherwise at once.
    void play()
    {
        if (! project) return;
        if (linkSynced.load() && linkMode.load() != 0) { waitDownbeat.store (true); return; }   // Pro DJ Link BEAT/BAR: master's next beat/downbeat
        if (auto* a = ableton.load()) { a->requestPlay (true); return; }    // Ableton Link: the session starts us on a bar
        startNow.store (true);
    }
    // [system] COUNT IN: `bars` bars of metronome clicks at the current tempo, then play() (stock: REC armed + PLAY)
    void playCountIn (int bars)
    {
        if (! project) return;
        if (bars <= 0 || linkSynced.load() || ableton.load() != nullptr) { play(); return; }   // synced: no count in
        countInReq.store (bars);
    }
    bool isCountingIn() const { return countingIn.load() || countInReq.load() > 0 || (startNow.load() && ! playing.load()); }
    // [push2r4] the COUNT IN only (not the one-block start of a plain PLAY): the 1/16 step counted, -1 none; its length
    int countInStep() const { return countStepPub.load (std::memory_order_relaxed); }
    int countInSteps() const { return countLenPub.load (std::memory_order_relaxed); }
    // [push2r4] bit t = a voice of track t sounded in the last block (Push DRUMS pads light green)
    uint32_t soundingTracks() const { return soundingMask.load (std::memory_order_relaxed); }
    metro::Metronome& metronome() { return metro; }             // [system] settings (UI thread writes the atomics)
    // [system] PATTERN QUANTIZE: 0 STEP, 1 BAR, 2 PATTERN (stock default; the pattern end)
    void setPatternQuantize (int q) { patternQuant.store (q); }
    void setChainActive (bool on) { chainActive.store (on); }
    void setLaunchBar (bool on) { launchBar.store (on); }        // [push2nav] a Push track launch: the queued hand-over at the next bar   // [system] chains keep the pattern-end hand-over (UNVERIFIED stock)
    void stop()
    {
        countInReq.store (0); countCancel.store (true);         // [system]
        waitDownbeat.store (false);
        if (auto* a = ableton.load(); a != nullptr && ! linkSynced.load()) a->requestPlay (false);
        if (! playing.load()) stopChoke.store (true);           // [sp16conf] SPEC 4.5: STOP while stopped = choke
        playing.store (false); stopAll.store (true);
    }
    // [stopkill] ALL SOUND OFF: STOP pressed while stopped (the unit's STOP, Push, OSC - never an external MIDI STOP).
    // UI thread. The engine fades MAIN, PHONES, the filter SEND, OUT 3-8 and the network / USB streams to silence over
    // 10 ms, then, still silent, clears every tail a few at a time (each block within a time budget: insert FX, PLUGIN
    // FX, plug-ins' and engines' own tails via clap reset / e16 reset_fx, send / bus / MASTER effects), then opens the
    // outputs again (live inputs - THRU, LINE IN, the network return - come back). PLAY meanwhile: the rest is cleared
    // in that block and PLAY starts on time. Notes: as the second STOP always did (stopChoke) + the BROWSE preview ends.
    void killAllSound()
    {
        stop();
        stopPreview();
        killReq.fetch_add (1, std::memory_order_release);
    }
    // tests / log: kills finished, the phase now (0 idle, 1 fading, 2 clearing, 3 opening), the dearest clearing block
    uint32_t killsDone() const { return killDone.load (std::memory_order_acquire); }
    uint32_t killRequests() const { return killReq.load (std::memory_order_acquire); }
    int killPhaseNow() const { return killPhasePub.load (std::memory_order_relaxed); }
    float killWorstClearUs() const { return killWorstUs.load (std::memory_order_relaxed); }
    static constexpr int kKillFadeFrames = 441, kKillOpenFrames = 256;   // 10 ms down, ~6 ms up
    static float& killBudgetUs() { static float b = 250.0f; return b; }  // clearing work per block (audio thread)
    // Swapped at run time from the UI thread (SYNC SOURCE SELECT). After setting nullptr, wait for the audio thread to
    // finish its current block (waitAudioBlock) before deleting the old object.
    void setAbletonLink (LinkSync* l) { ableton.store (l); }
    void waitAudioBlock() const
    {
        const auto b = blocksDone.load();
        for (int i = 0; i < 100 && blocksDone.load() == b; ++i) juce::Thread::sleep (1);
    }
    bool isWaitingForDownbeat() const { return waitDownbeat.load(); }

    // any precision; applied per block. Also sent to the Ableton Link session (our edits and, while following a CDJ,
    // the CDJ's tempo: the SP-16 then bridges Pro DJ Link tempo into Link).
    void setTempo (double bpm)
    {
        if (linkFollow.load()) return;                     // [linkfollow] in a Link session the session's tempo rules
        bpm = juce::jlimit (20.0, 300.0, bpm);
        if (auto* a = ableton.load(); bpm != tempo.load() && a != nullptr) a->requestTempo (bpm);
        tempo.store (bpm);
    }
    double getTempo() const { return tempo.load(); }
    void setLinkSynced (bool on) { linkSynced.store (on); if (! on) waitDownbeat.store (false); }
    void linkBeatArrived (int beatInBar) { linkBeat.store (beatInBar); }           // network thread
    // [clockfix] MIDI clock (MIDI-in thread): the clock reached stepInBar (0..15) at time t (CLOCK_MONOTONIC s)
    void linkStepArrived (int stepInBar, double t) { linkStepT.store (t); linkStep.store (stepInBar + 1); }
    // start now at step pos (MIDI START / CONTINUE from the song position)
    // [clockfix] t = when the master's downbeat clock arrived (CLOCK_MONOTONIC s, MIDI clock START): the playhead starts
    // where the master already is (pos + the time since), not at pos a block or more late (unit 2026-12-14: first beat
    // ~10 ms late after START, a flam on the first kick)
    void startAt (int pos, double t = 0.0) { if (! project) return; waitDownbeat.store (false); startT.store (t); startPos.store (pos); startNow.store (true); }
    void setLinkMode (int m) { linkMode.store (m); }        // PRO DJ LINK SYNC SETTING: 0 BPM SYNC, 1 BEAT SYNC, 2 BAR SYNC
    bool isPlaying() const { return playing.load(); }
    int currentStep() const { return displayStep.load(); }

    // [sequencer] Patterns to play (UI thread; see Sequencer.h). setPattern replaces what plays now (an edit);
    // queuePattern waits for the end of the current pass (at once while stopped). Each returns a snapshot the audio
    // thread never took (or nullptr): the caller frees it. Snapshots the audio thread is done with come back through
    // takeRetired().
    seq::PatternSnap* setPattern (seq::PatternSnap* p) { return liveIn.publish (p); }
    seq::PatternSnap* queuePattern (seq::PatternSnap* p) { return queuedIn.publish (p); }
    template <typename F> void takeRetired (F free) { liveIn.drain (free); }
    int playingPatternKey() const { return playingKey.load(); }        // scene * 64 + pattern of what plays, -1 none ([songx] banks)
    long passCount() const { return passes.load(); }                   // [songx] passes since PLAY (follow actions)
    bool takeFollowStop() { return followStop.exchange (false); }       // [songx] a follow STOP ended the transport
    const seq::PatternSnap* playingSnapForTest() const { return cur; }   // [songx] Mac tests only (not thread-safe)
    int patternAdoptions() const { return adoptions.load(); }          // +1 each time a queued pattern took over
    double positionSteps() const { return posSteps.load(); }           // 16ths inside the pattern
    // [quantfx3] one consistent (pattern position, monotonic position) pair, both in 16ths
    void positions (double& pos, double& mono) const
    {
        for (int k = 0; k < 4; ++k) { mono = monoPos.load(); pos = posSteps.load(); if (monoPos.load() == mono) return; }
    }
    double trackPhaseBeats() const { return trackPhase.load(); }      // [polylong] beats since every track's step 0
    void setSwing (int percent) { swing.store (juce::jlimit (0, 100, percent)); }
    int getSwing() const { return swing.load(); }                      // [leanings] touch strip REPEAT 1/32
    // [pads] BPM/QUANTIZE NUDGE as stock's Nudger: while held the internal tempo is bent by +-5 BPM (60..220), released
    // = back to the set tempo (dir 0). Not while an outside source leads: Pro DJ Link (linkSynced), MIDI clock after
    // its START (MidiClockIn sets linkSynced), Ableton Link (tempo is the session's). UNVERIFIED: stock has its own
    // MIDI-clock nudge (MidiClockInterpreter::setMidiNudgeOnUp/Down), not built.
    void nudge (int dir) { nudgeDir.store (dir > 0 ? 1 : dir < 0 ? -1 : 0); }
    int nudging() const { return nudgeDir.load(); }
    double runTempo() const                                                     // [pads] the tempo the clock runs at
    {
        const int d = nudgeDir.load (std::memory_order_relaxed);
        if (d == 0 || linkSynced.load() || ableton.load() != nullptr) return tempo.load (std::memory_order_relaxed);
        return pads::nudgedTempo (tempo.load(), d);
    }
    // [pads] pads in SCALE mode: the next pad hit on track t plays `cents` from the track's pitch
    void triggerPitched (int t, int cents, float velocity) { padCents[t].store (cents); triggerPad (t, velocity); }
    // [pads] tracks that started a sound since the last call (pad lamp hit flash), and the notes of the last MIDI step
    // per track (chord pads flash): note1 | note2 << 8 | note3 << 16 | note4 << 24 (0 = none)
    uint32_t takeHits() { return hitMask.exchange (0u); }
    uint32_t lastMidiNotes (int t) const { return midiNotes[t].load(); }
    // [pads] CPU meter: audio-thread load per block (render time / block period); UI takes deltas
    void cpuTake (double& sum, long& n, double& peak)
    {
        sum = cpuSum.load(); n = cpuN.load(); peak = cpuPeak.exchange (0.0);
    }

    // [midi] MIDI in/out link (MidiHub owns it). Set nullptr + waitAudioBlock() before destroying it.
    void setMidi (midi::Link* m) { midiLink.store (m); }
    midi::Link* midiLinkNow() const { return midiLink.load(); }                // [midimixer] meter words (UI)
    // [midifx] MIDI FX (mfx/Core.h, docs/MIDI_FX.md): the chains' parameters (UI writes; live notes: MidiHub::padNote)
    mfx::Host& midiFx() { return *mfxHost; }
    // [globalkey] GLOBAL KEY (GlobalKey.h): the UI publishes the tables, the engine the key that plays now
    gkey::Shared& globalKey() { return gkShared; }
    // [sampling] the input stage (Sampler.h), nullptr = none. Set nullptr + waitAudioBlock() before destroying it.
    void setInputTap (smp::InputTap* t) { inputTap.store (t); }
    // [integrate] LINE IN: the capture ring's pull (audio_capture_pull), nullptr = silence. Pulled ONCE per block at
    // the top of render(); the input stage (inputTap) and THRU tracks both read that block.
    void setInputPull (ain::Capture::Pull p) { capture.setPull (p); }
    void setInputBpm (abpm::Detector* d) { inputBpm.store (d); }      // [integrate] BPM/QUANTIZE: LINE IN tempo detector
    void setInputMuted (bool m) { capture.setMuted (m); }   // [integrate] SOFT LIMITER line switch (mix/Dsf.h LimitLine)
    // [integrate] THRU input meter: the input's peaks since the last call (linear)
    void takeInputPeaks (float& l, float& r) { l = inPeakL.exchange (0.0f); r = inPeakR.exchange (0.0f); }

    void triggerPad (int t, float velocity)               // UI thread -> audio thread (lock-free single slot per pad); velocity 0..1
    {
        padVelocity[t].store (velocity);
        padDue[t].store (nextDue);                                       // [quantfx3] live quantize (setNextDue)
        padPending[t].store (true);
    }
    // [quantfx3] live quantize (LiveQuant.h), UI thread: the next pad triggers sound at `due` (monotonic 16ths, -1 = at
    // once). Stopped before `due`: the hit is dropped (stock). A release while it waits follows it at once (stock Gate tap).
    void setNextDue (double due) { nextDue = due; }
    // [quantfx3] UI thread, before REC writes a live hit's step: track t's step `step`, due near `pointMono` (its grid
    // point, monotonic 16ths), does not fire in this pass (the live hit is that sound; a track OFFSET / swing could
    // otherwise play the new step again a moment later). Next passes play it.
    void skipStepOnce (int t, int step, double pointMono)
    {
        if (t < 0 || t > 15) return;
        skipMono[t].store (pointMono); skipStep[t].store (step);
    }
    double monoSteps() const { return monoPos.load(); }               // [quantfx3] 16ths since the transport start
    uint32_t liveStepSkips() const { return liveSkipCount; }           // [quantfx3] Mac tests: REC'd steps not fired twice

    static void render (void* self, float* L, float* R, int n)
    {
        auto* e = static_cast<Engine*> (self);
        blk::len() = n;                                                         // [lowlat] the block for control-rate constants
        // [blockclock] the block's start, read once by the audio loop and shared (CPU meter, pool, Ableton Link); a
        // render outside the audio loop (tests, offline) reads its own
        const double stamp = audio_block_t0();
        e->blockStamp = stamp;
        const double t0 = stamp >= 0.0 ? stamp : mc::now();                     // [pads] CPU meter (the stamp's own clock)
        const double lead = audio_block_lead();                                 // [buffer128] a later piece of the period: heard that much later
        e->blockLead = lead;
        e->pool.beginBlock (n / 44100.0, stamp, lead);                          // [multicore] deadline (+ [lazywake])
        e->capture.beginBlock (n);                                              // [integrate] the one pull of the block
        if (e->vbanTap.load (std::memory_order_relaxed) != nullptr)             // [netbus] FX return of this block (mixPiece fills)
            if (e->vbFxDirty) { std::fill (e->vbFxL, e->vbFxL + mix::kMaxBlock, 0.0f); std::fill (e->vbFxR, e->vbFxR + mix::kMaxBlock, 0.0f); e->vbFxDirty = false; }
        if (e->capture.available())
        {
            if (auto* d = e->inputBpm.load (std::memory_order_relaxed)) d->feed (e->capture.left(), e->capture.right(), n);   // [integrate] AUDIO INPUT BPM (a copy, only while shown)
            const float* a = e->capture.left(); const float* b = e->capture.right();
            raise (e->inPeakL, simd::peak (a, juce::jmin (n, ain::kMaxBlock))); raise (e->inPeakR, simd::peak (b, juce::jmin (n, ain::kMaxBlock)));
        }
        auto* const rt = e->renderTap.load (std::memory_order_acquire);         // [files] RENDER AUDIO
        const juce::int64 left = rt != nullptr && rt->started.load (std::memory_order_relaxed) && rt->stopAt > 0 && e->playing.load()
                                     ? rt->stopAt - rt->frames.load (std::memory_order_relaxed) : (juce::int64) n;
        if (e->outsAny) { for (auto& o : e->outBuf) std::fill (o, o + juce::jmin (n, mix::kMaxBlock), 0.0f); e->outsAny = false; }   // [testerfix]
        // [restracks] SAMPLING/EDIT SOURCE = TRACKS: the tracks this block sums for the recorder (only while a take is armed or runs)
        if (auto* tap = e->inputTap.load(); (e->resNow = tap != nullptr ? tap->rec.tracksWanted() : 0u) != 0)
        { std::fill (e->resL, e->resL + juce::jmin (n, mix::kMaxBlock), 0.0f); std::fill (e->resR, e->resR + juce::jmin (n, mix::kMaxBlock), 0.0f); }
        e->procAt = 0;
        // [dsfline] analog filter on MASTER: EMBERLINE's master (SP16-MASTER / the OUTS stream) is pushed by aux() after
        // the filter stage, so it carries what MAIN plays (render only books the range); tracks still go out here
        e->vbPendN = 0; e->rtPendN = 0; e->usbPendN = 0; e->jamPendN = 0;                        // [dsfline] RENDER AUDIO's master too [usbaudio]
        const bool vbDefer = e->auxRuns && e->dsfMode.load (std::memory_order_relaxed) == 1;
        if (left > 0 && left < n)                                                // the render length ends inside this block:
        {                                                                        // the sequencer stops exactly there, voices ring on
            e->process (L, R, (int) left);
            e->procAt = (int) left;                                              // [testerfix] OUT 3-8 offset
            e->renderPush (rt, L, R, 0, (int) left, vbDefer);
            e->vbanPush (L, R, 0, (int) left, vbDefer);                          // [vban]
            e->playing.store (false);
            e->process (L + left, R + left, n - (int) left);
            e->renderPush (rt, L + left, R + left, (int) left, n - (int) left, vbDefer);
            e->vbanPush (L + left, R + left, (int) left, n - (int) left, vbDefer);   // [vban]
        }
        else
        {
            e->process (L, R, n);
            e->vbanPush (L, R, 0, n, vbDefer);                                   // [vban]
            if (rt != nullptr)
            {
                if (e->playing.load()) rt->started.store (true, std::memory_order_relaxed);
                if (rt->started.load (std::memory_order_relaxed)) e->renderPush (rt, L, R, 0, n, vbDefer);
                if (left <= 0 && rt->stopAt > 0 && e->playing.load()) e->playing.store (false);
            }
        }
        if (auto* tap = e->inputTap.load())                                     // [sampling] input, recorder, monitor
        {
            const double spBeat = 60.0 * 44100.0 / std::max (1.0, e->tempo.load());
            const double ps = e->posSteps.load() - n * 4.0 / spBeat;            // posSteps = this block's end
            const double inBeat = std::fmod (std::fmod (ps, 4.0) + 4.0, 4.0);
            {   // [qrec] this block's start against the bar line and the pattern's top (ps < 0: the pattern came round inside the block)
                const double st = spBeat / 4.0; const int len = juce::jmax (1, e->tapLen.load (std::memory_order_relaxed));
                double toTop, sinceTop, toBar, sinceBar;
                if (ps < -1e-6) { toTop = toBar = -ps * st; sinceTop = sinceBar = 1.0e12; }
                else
                {
                    const double q = ps < 1e-6 ? 0.0 : std::fmod (ps, (double) len), b = std::fmod (q, 16.0);
                    sinceTop = q * st; toTop = q < 1e-6 ? 0.0 : (len - q) * st;
                    sinceBar = b * st; toBar = b < 1e-6 ? 0.0 : std::min ((16.0 - b) * st, toTop);
                }
                tap->rec.setClock (toBar, sinceBar, toTop, sinceTop);
            }
            tap->process (L, R, n, e->playing.load(), inBeat < 1e-6 ? 0.0 : (4.0 - inBeat) / 4.0 * spBeat, e->capture.left(), e->capture.right(),
                          e->resNow != 0 ? e->resL : nullptr, e->resNow != 0 ? e->resR : nullptr);   // [restracks]
        }
        {
            // [buffer128] over the whole ALSA period: one 64-frame piece past its own 1.45 ms is no overload when the
            // period (128: 2 pieces) still has room
            e->cpuS += mc::now() - t0; e->cpuFrames += n;
            if (audio_period_left (n) <= 0)
            {
                const double load = e->cpuS / (e->cpuFrames / 44100.0);
                e->cpuS = 0.0; e->cpuFrames = 0;
                e->cpuSum.store (e->cpuSum.load() + load); e->cpuN.store (e->cpuN.load() + 1);
                if (load > e->cpuPeak.load()) e->cpuPeak.store (load);
            }
        }
        e->pool.endBlock();                                                     // [multicore] per-core figures -> profile
        e->blocksDone.fetch_add (1);
        audio_set_playing (e->playing.load() ? 1 : 0);                          // [unitfix] profile: playing blocks
        raise (e->meterL, simd::peak (L, n)); raise (e->meterR, simd::peak (R, n));   // master peaks for the level meter
    }
    // [optaudio] a peak the UI takes with exchange: a plain read while it is not higher
    static void raise (std::atomic<float>& a, float v)
    {
        float o = a.load (std::memory_order_relaxed);
        while (v > o && ! a.compare_exchange_weak (o, v)) {}
    }
    // [optaudio] a published pointer (acquire), the barrier only when there is one (16 tracks, mostly empty, several times a block)
    template <class T> static T* ptr (const std::atomic<T*>& a) { T* p = a.load (std::memory_order_relaxed); if (p != nullptr) std::atomic_thread_fence (std::memory_order_acquire); return p; }
    // [optaudio] exchange (false / 0) on a UI flag, with a plain read while it is not set (16 pads x 3 flags a block)
    template <class T> static T took (std::atomic<T>& a) { return a.load (std::memory_order_relaxed) == T() ? T() : a.exchange (T()); }

    // [project] Track hold: while held, a track neither starts nor plays, so the UI thread may change its TrackInfo
    // (new sample, new project) once waitAudioBlock() has returned twice. Release when done.
    void holdTrack (int t, bool on) { hold[t].store (on); }
    void holdAll (bool on) { for (auto& h : hold) h.store (on); }
    // [project] BROWSE preview: plays `b` (stereo, at `rate` source frames per output frame) once on the main out.
    // The caller keeps `b` alive until stopPreview() + waitAudioBlock().
    void startPreview (const pcm::View* b, double rate, float gain)            // [pcm] any sample format
    {
        if (b != nullptr && ! b->empty())                                       // [audiopass] present + locked before the audio side
            for (int c = 0; c < (b->isMono() ? 1 : 2); ++c) threads_mlock_range (b->raw (c), (size_t) b->channelBytes());
        previewRate.store (rate); previewGain.store (gain); previewBuf.store (b); previewGen.fetch_add (1);
    }
    void stopPreview() { previewBuf.store (nullptr); previewGen.fetch_add (1); }
    // [chop] an extra preview source on the master after the BROWSE preview (UTILITY > SYSTEM > APPS > CHOP's streamed player):
    // render() adds n frames, audio thread, no locks / allocation. Set nullptr + waitAudioBlock() twice before freeing.
    struct ExtraSource { virtual ~ExtraSource() = default; virtual void render (float* L, float* R, int n) noexcept = 0;
                         virtual bool followsPreviewMonitor() const noexcept { return false; } };   // [filesroot] true: BROWSE's MONITOR setting (Headphones = PHONES only)
    void setExtraSource (ExtraSource* s) { extraSource.store (s, std::memory_order_release); }
    // [files] BROWSE > SETTING monitor: true = the preview plays on the headphones only (not the master)
    void setPreviewPhones (bool on) { previewPhones.store (on); }
    // [files] RENDER AUDIO: the tap records master / tracks while playing (nullptr = off; wait two blocks before freeing)
    void setJam (jam::Recorder* j) { jamRec.store (j, std::memory_order_release); }   // [jamrec] (nullptr = none; wait two blocks before freeing)
    void setRenderTap (rnd::Tap* t) { renderTap.store (t, std::memory_order_release); }
    // [vban] audio thread: this process() call's master + OUT 3-8 (outBuf from offset `at`) into the VBAN streams
    // [dsfline] deferMaster: the tracks go now, the master (+ OUT 3-8 in OUTPUTS 8CH) waits for aux() (vbPend*)
    void vbanPush (const float* L, const float* R, int at, int n, bool deferMaster = false)
    {
        if (auto* d = diagRec.load (std::memory_order_acquire)) d->push (L, R, n, playing.load (std::memory_order_relaxed));   // [diagrec]
        if (auto* ub = usbTap.load (std::memory_order_acquire); ub != nullptr && at + n <= mix::kMaxBlock)   // [usbaudio] same signals
        {
            if (ub->pushBlock (L, R, n, deferMaster))
            {
                if (usbPendN == 0) { usbPendAt = at; usbPendTap = ub; usbPendN = n; }
                else if (usbPendTap == ub) usbPendN += n;
            }
        }
        if (auto* j = jamRec.load (std::memory_order_acquire); j != nullptr && j->running())   // [jamrec] the same master
        {
            if (! deferMaster) j->push (L, R, n);
            else if (at + n <= mix::kMaxBlock) { if (jamPendN == 0) jamPendAt = at; jamPendN += n; }
        }
        auto* vb = vbanTap.load (std::memory_order_acquire);
        if (vb == nullptr || at + n > mix::kMaxBlock) return;
        const float* outs[kOuts];
        for (int c = 0; c < kOuts; ++c) outs[c] = outBuf[c] + at;
        if (! deferMaster) { vb->pushBlock (L, R, outs, kOuts, n); return; }
        if (! vb->pushBlock (L, R, outs, kOuts, n, true)) return;               // asleep / closed: nothing owed
        if (vbPendN == 0) { vbPendAt = at; vbPendTap = vb; }
        else if (vbPendTap != vb) return;                                       // swapped mid-block: drop (rare)
        vbPendN += n;
    }
    void setVbanTap (vban::Tap* t) { vbanTap.store (t, std::memory_order_release); }
    void setUsbTap (usbaudio::Tap* t) { usbTap.store (t, std::memory_order_release); }   // [usbaudio] (nullptr = off; keep the old one alive two blocks)
    // [dsfline] RENDER AUDIO's push of this process() call; deferMaster: the master stem waits for aux() (rtPend*)
    void renderPush (rnd::Tap* rt, const float* L, const float* R, int at, int n, bool deferMaster)
    {
        if (! rt->pushBlock (L, R, n, deferMaster) || at + n > mix::kMaxBlock) return;
        if (rtPendN == 0) { rtPendAt = at; rtPendTap = rt; }
        else if (rtPendTap != rt) return;
        rtPendN += n;
    }
    // [metertheme] EMBERLINE is on and sending (not asleep after its silence time)
    bool emberlineSending() const { auto* t = vbanTap.load (std::memory_order_acquire); return t != nullptr && ! t->sleeping(); }
    void setDiagRecorder (DiagRecorder* d) { diagRec.store (d, std::memory_order_release); }   // [diagrec] unit builds      // [vban] (nullptr = off; keep the old one alive two blocks)
    bool isPreviewing() const { return previewBuf.load() != nullptr && ! previewDone.load(); }
    int previewFrame() const { return isPreviewing() ? pvShown.load (std::memory_order_relaxed) : -1; }   // [pbplay] -1 none

    // Peak since the last call (linear), L and R; the UI calls this once per meter frame.
    void takeMeterPeaks (float& l, float& r) { l = meterL.exchange (0.0f); r = meterR.exchange (0.0f); }

    // [trackmenu] mixer: mute / solo (bit per track; a muted voice keeps running, silent, 5 ms ramps), master volume
    // (ProjectData masterVolume 0..127, 100 = unity: our measured track curve already includes stock's master at 100;
    // [integrate] shape measured: mix::masterVolumeGain), per-track peaks for the MIXER strip meters (post fader/pan/mute).
    void setMuteSolo (uint32_t mute, uint32_t solo) { muteMask.store (mute); soloMask.store (solo); }
    void setMasterVolume (int v)
    {
        v = juce::jlimit (0, 127, v);
        masterGain.store (mix::masterVolumeGain (v));                               // [integrate] one law (MixBus.h)
        mixBus->setMasterVolume (v);                                                // [mixout] applied in the bus
    }
    float masterGainNow() const { return masterGain.load(); }                       // [masterpage] tests: the volume in effect
    uint32_t muteBits() const { return muteMask.load(); }
    // [ringout] UTILITY MUTE: RING OUT (the app's default; bloomtone's 1.61 MIDI-mute, feat_midimute) = a muted / soloed-out
    // track gets no new notes from the sequencer: its steps (retrigs, locks, LFO restarts, choke, DUCKER source) do nothing. What
    // sounds rings out with its effects and sends, pads and MIDI IN still play it, and un-muting waits for the next step (no
    // voice runs unheard). THRU tracks and effect plug-ins on LINE IN have no notes: cut in both modes. CUT (false, the Engine's
    // own default) = stock: the 5 ms gain ramp, steps run on silently. Any thread; taken at the next block (ringMode).
    void setMuteRing (bool ring) { ringReq.store (ring); }
    bool muteRing() const { return ringReq.load(); }
    uint32_t ringSilentBits() const { return ringPub.load (std::memory_order_relaxed); }   // tests: the tracks whose steps are shut now
    // [patmute] UTILITY MUTE MEMORY = PATTERN: every pattern keeps its own track mutes (bloomtone's 1.62 / 1.63 mod
    // feat_perpatternmute). At each hand-over to another pattern the audio thread itself stores the live mutes as the
    // leaving pattern's snapshot and, if the entering one has a snapshot, makes it the live mutes - at the hand-over
    // frame (Clock::adoptAt: events of the new pattern already play with them; a newly muted track fades out over the
    // 5 ms before the switch when the switch is known that far ahead, a newly audible one opens at the switch). No
    // snapshot = the live mutes stay (and become its snapshot when it is left). Off (SCENE, stock): nothing changes.
    // [patsolo] solos the same way (user 2026-11-30): the snapshot holds both, each restored when saved.
    // Table: key = scene * 64 + pattern, value = low 32 bits kPmSaved | 16-bit mute mask, high 32 bits kPmSaved | 16-bit
    // solo mask (0 = none of that part). The UI mirrors what changed into the tree (Sequencer::syncMutes:
    // patternMutesGen / takePatternMutesDirty / muteMemoryKey). Any thread.
    static constexpr uint32_t kPmSaved = 0x10000u;
    static constexpr uint64_t kPmMask = (uint64_t) (kPmSaved | 0xffffu) * 0x100000001ull;   // both parts
    void setMuteMemory (bool perPattern) { pmOn.store (perPattern); }
    bool muteMemory() const { return pmOn.load(); }
    void setPatternMutes (int key, uint64_t v) { if (key >= 0 && key < 4096) pmTab[key].store (v & kPmMask, std::memory_order_relaxed); }
    uint64_t patternMutes (int key) const { return key >= 0 && key < 4096 ? pmTab[key].load (std::memory_order_relaxed) : 0u; }
    uint64_t takePatternMutesDirty (int s) { return pmDirty[s & 63].exchange (0); }
    uint32_t patternMutesGen() const { return pmGen.load(); }
    int muteMemoryKey() const { return pmKeyPub.load(); }      // the pattern the live mutes belong to (-1 none yet)
    uint32_t soloBits() const { return soloMask.load(); }
    // TRACK TYPE: only SAMPLE tracks start their sample (bit per track, set from the tree at load and on edits)
    void setSampleTracks (uint32_t mask) { sampleMask.store (mask); }
    void setThruTracks (uint32_t mask) { thruMask.store (mask); }       // [integrate] THRU: LINE IN through the track chain
    // [plugintrack] PLUGIN tracks (plugin/PluginRack.h): the instrument (or an effect fed LINE IN) that plays track t, and
    // an effect after FX3 on any track. UI thread; nullptr = none. After replacing one, wait two audio blocks
    // (waitAudioBlock) before the old instance is freed.
    void setPlugin (int t, plug::Instance* p) { if (t >= 0 && t < 16) plugInst[t].store (p, std::memory_order_release); }
    void setPluginFx (int t, plug::Instance* p) { if (t >= 0 && t < 16) plugFx[t].store (p, std::memory_order_release); }
    void setPluginTracks (uint32_t mask) { pluginMask.store (mask); }
    // [instruments] INSTRUMENT step locks (docs/ENGINES.md): the table of the playing pattern for track t (UI thread;
    // returns the old table: free it after two waitAudioBlock). Entries sorted by step.
    struct InstLockTable { int pattern = -1; struct E { int16_t step; uint32_t id; float v; }; std::vector<E> e; };
    const InstLockTable* setInstLocks (int t, const InstLockTable* tb) { return t >= 0 && t < 16 ? instLocks[t].exchange (tb, std::memory_order_acq_rel) : tb; }
    // [plugnotes] PLUGIN track notes (docs/PLUGINS.md 2b). NOTE THRU of PLUGIN track t: its plug-in's own output notes
    // (echoes of what we sent in removed) go live to target: -1 OFF, 0..15 that track (MIDI / AS-1 / PLUGIN: as its
    // live notes, through its MIDI FX), 16..31 MIDI OUT channel 1..16 (DIN / USB as the MIDI OUT settings route it)
    void setPluginThru (int t, int target) { if (t >= 0 && t < 16) plugThru[t].store (target >= -1 && target < 32 ? target : -1); }
    int pluginThru (int t) const { return t >= 0 && t < 16 ? plugThru[t].load() : -1; }
    // [plugnotes] the CHANNEL of PLUGIN track t (CLAP 0..15): pads, MIDI IN, MIDI FX outputs and steps without a CH lock.
    // A note's destination = (plug-in track, channel): every path below takes both.
    void setPluginChannel (int t, int ch) { if (t >= 0 && t < 16) plugCh[t].store (ch & 15, std::memory_order_relaxed); }
    int pluginChannel (int t) const { return t >= 0 && t < 16 ? plugCh[t].load (std::memory_order_relaxed) : 0; }
    // [instpads] the channel the player's own notes use: the part picked on the instrument's screen (DREAMS' windows), else
    // the track's CHANNEL. Steps keep theirs: a step without a CH lock stays on CHANNEL.
    int playChannel (int t) const
    {
        if (t < 0 || t > 15) return 0;
        const auto* I = instOf (t);
        const int p = I != nullptr ? I->playPart.load (std::memory_order_relaxed) : -1;
        return p >= 0 ? p & 15 : pluginChannel (t);
    }
    // [padoct] the voice of an instrument with parts the player's notes go to (1..16), 0 = the track is one voice; its name
    int playSlot (int t) const { const auto* I = t >= 0 && t < 16 ? instOf (t) : nullptr; return I != nullptr ? juce::jlimit (0, 16, I->playSlot()) : 0; }
    juce::String partName (int t, int slot) const { const auto* I = t >= 0 && t < 16 ? instOf (t) : nullptr; return I != nullptr ? juce::String (I->partName (slot)) : juce::String(); }
    void clearPlayPart (int t) { if (t >= 0 && t < 16) if (auto* I = instOf (t)) I->playPart.store (-1, std::memory_order_relaxed); }   // CHANNEL set by hand
    // CAPTURE feed (PluginNotes.h, UI thread pops): the output notes of PLUGIN tracks in `mask`, with the sequencer
    // position (16ths) of their sample (-1 when stopped) and the monotonic position (16ths since start)
    struct CapNote { uint8_t track = 0, key = 0, vel = 0, on = 0, ch = 0; uint16_t vel16 = 0; double pos = -1.0, mono = 0.0; uint8_t sent = 0; };   // [globalkey] sent = the key as heard   // vel16: the plug-in's velocity x 65535
    void setCaptureTracks (uint32_t mask) { capMask.store (mask); }
    bool popCapture (CapNote& c) { return capRing.pop (c); }
    uint32_t captureDrops() const { return capDrops.load (std::memory_order_relaxed); }
    uint32_t pluginTracks() const { return pluginMask.load(); }
    uint64_t pluginBlocks() const { return plugBlocks.load (std::memory_order_relaxed); }
    uint32_t routeDropCount() const { return routeDrops.load (std::memory_order_relaxed); }   // [multitrack] notes of dead routes
    uint32_t partMeterWord (int t) const { return t >= 0 && t < 16 ? partMeter[t].load (std::memory_order_relaxed) : 0u; }   // [multitrack] a part's tile meter
    float takePushPeak (int t) { return pushPeak[t & 15].exchange (0.0f); }     // [push2] Push's own reader (the pages take theirs)
    void takeTrackPeaks (int t, float& l, float& r) { l = trackPeakL[t].exchange (0.0f); r = trackPeakR[t].exchange (0.0f); }

    // [voice] ---- the sample voice (Voice.h): per-track snapshots, note on/off, release on pad up -------------------
    // Re-read track t from the project (tree + loaded sample) and hand it to the audio thread. UI thread; call after any
    // edit of the track's sound (HOME knobs, Track Menu pages, project load) and, under a hold, after its sample changed.
    void trackChanged (int t)
    {
        if (project == nullptr || t < 0 || t >= 16) return;
        auto p = vtree::build (*project, t);
        if (p.stretch == vc::Stretch::MT && p.lowL != nullptr && p.hits != nullptr)
        {
            const int had = voices->stretchers();
            voices->ensureStretch (t);                                                                // [opt] B6, before the post
            if (voices->stretchers() != had) threads_mlock_new();                                     // [multicore] new stretchers locked
        }
        if (p.L != lockedL[t] || p.lowL != lockedLow[t])                    // [multicore] a new sample (or its M.TMP bands):
        {                                                                   // present + locked before the audio side reads it
            lockedL[t] = p.L; lockedLow[t] = p.lowL;
            lockBuffers (p);
        }
        if (p.engine == vc::EngineWave) p.wave = waveTable (t, p);                                  // [wave]
        else if (waveSlot[t].cur != nullptr) retireWave (t);                                         // [wave] no longer WAVE
        voices->mail[t].post (p);
        pruneWaveTables();
    }
    static void lockBuffers (const vc::VoiceParams& p)                     // [multicore] present + locked ([scenecut] shared)
    {
        // [pcm] the real sizes: the native sample (+ spare frame; mono = one channel) and the float low band
        const size_t sb = (size_t) (std::max<int64_t> (0, p.frames) + 1) * (size_t) pcm_bytes (p.fmt);
        const size_t lb = (size_t) std::max<int64_t> (0, p.frames) * sizeof (float);
        if (p.L != nullptr) threads_mlock_range (p.L, sb);
        if (p.R != nullptr && p.R != p.L) threads_mlock_range (p.R, sb);
        if (p.lowL != nullptr) threads_mlock_range (p.lowL, lb);
        if (p.lowR != nullptr && p.lowR != p.lowL) threads_mlock_range (p.lowR, lb);
    }
    void releasePad (int t) { if (t >= 0 && t < 16) padRelease[t].store (true); }        // UI thread: pad up (Gate tracks)
    // whatever its trigger mode (a looping OneShot too); ours closes both voice slots (the choke fade)
    void cutPad (int t) { if (t >= 0 && t < 16) padCut[t].store (true); }
    // pads in SLICE mode etc.: play slice k of track t
    void triggerSlice (int t, int slice, float velocity) { padSlice[t].store (slice); triggerPad (t, velocity); }
    int activeVoices() const { return voices->activeVoices(); }
    uint32_t liveTracks() const { return liveMask.load (std::memory_order_relaxed); }   // [optaudio] the tracks the last piece rendered (tests / bench)
    // [mod] our 1.63 modulation: pad pressure in (UI thread), AFTERTOUCH SETTING page, the FX host's modulation input
    mod::Bus& modBus() { return voices->bus; }
    void setFxMod (fx::ModInput* m) { voices->fxMod = m; }          // [merge] set to fxMod() by the constructor; call while stopped

    // [fxframe] insert FX (fx/FxHost.h): the UI commits slots through fxHost() (load / setBase / setBypass / collect);
    // the modulation code (audio thread) uses fxMod() (fx/Mod.h).
    fx::Host& fxHost() { return *fx; }
    // [motionrec] MOTION RECORD lanes: the UI publishes a table per pattern and marks lanes moved live (motion/Motion.h)
    motion::Player& motionPlayer() { return motionPlay; }
    const motion::Out& motionValuesForTest() const { return motionOut; }   // Mac tests (not thread-safe)
    uint32_t blockCount() const { return blocksDone.load(); }
    fx::ModInput& fxMod() { return *fx; }
    // [grain] waveform animation: the track whose GRAIN cloud the UI shows (-1 = none) and its latest snapshot
    void watchGrain (int t) { voices->watchGrain (t); }
    std::atomic<uint32_t>& lfoLiveTriggers() { return lfoLive; }                        // [lfofix] MidiHub::lfoTrig
    // [lfoanim] the one LFO watch (Voices publishes that track's LFO value + phase) has an owner (UI thread): the TRACK MENU
    // tile's driver or the LFO full page. A user releases only its own watch, so the order they tick in no longer matters.
    enum { kLfoOwnerAny = 0, kLfoOwnerTile = 1, kLfoOwnerPage = 2 };
    void watchLfo (int t, int owner = kLfoOwnerAny) { lfoOwner = t >= 0 ? owner : kLfoOwnerAny; voices->watchLfo (t); }
    void releaseLfo (int owner) { if (lfoOwner == owner) { lfoOwner = kLfoOwnerAny; voices->watchLfo (-1); } }
    int lfoWatched() const { return voices->lfoWatched(); }
    int lfoOwner = kLfoOwnerAny;
    float lfoShownValue() const { return voices->lfoShownValue(); }                     // [fxanim]
    float lfoShownPhase() const { return voices->lfoShownPhase(); }                     // [lfoanim] LFO page playhead
    bool readGrain (grn::View& v) const { return voices->readGrain (v); }
    bool readWave (wav::View& v) const { return voices->readWave (v); }        // [wave] (the same watched track)
    int trackPlayFrame (int t) const { return voices->playPosition (t & 15); }   // [pbplay] playhead: file frame, -1 none

private:
    std::unique_ptr<vc::TrackVoices> voices { std::make_unique<vc::TrackVoices>() };   // ~0.1 MB + 263 KB per M.TMP track (B6)
    mod::mx::Pad xyPad;                                                         // [modmatrix] the ONE global XY pad (UI writes x / y / touch)
    xyout::Sender xyOutTx;                                                      // [xyout] XY OUT (audio thread)
    int modRot = 0;                                                             // [modmidi] modSlots' rotating start track
    double xyOutClock = 0.0;
    void xyOutTick (midi::Link* ml)
    {
        xyOutClock += 256.0 / 44100.0;
        midi::xyOutTick (xyOutTx, xyOutClock, xyPad.cx, xyPad.cy, xyPad.touch.load (std::memory_order_relaxed), *ml);
    }
    std::unique_ptr<fx::Host> fx { std::make_unique<fx::Host>() };                     // [fxframe] insert FX chains
    std::unique_ptr<mix::MixBus> mixBus { std::make_unique<mix::MixBus>() };           // [mixout] send / master buses
public:
    mod::mx::Pad& xy() { return xyPad; }
    int hitSendOf (int t) const { return voices->hitSendAmount (t & 15); }              // [homemix] tests: the SEND lock in force (-1 none)
    bool mixLockedOf (int t) const { return voices->mixLocked (t); }                    // [homemix] tests
    void setXyMask (uint32_t m) { xyMask.store (m); }                            // [xyroute] UI: tracks the pad moves
    uint32_t xyMaskNow() const { return xyMask.load(); }                                        // [modmatrix] the global XY pad (UI: x / y / touch / hold / release)
    mix::MixBus& bus() { return *mixBus; }                                             // [mixout]
    // [testerfix] OUT ASSIGN (mix/TrackMix.h outRoute codes, -1 = master only) and the HP CUE source (cueSource, -1 =
    // the master). UI thread; the audio thread reads them per piece.
    void setOutRoute (int t, int code) { if (t >= 0 && t < 16) outRoute[t].store (code, std::memory_order_relaxed); }
    void setCue (int c) { cueSrc.store (c, std::memory_order_relaxed); }
    int cueSource() const { return cueSrc.load (std::memory_order_relaxed); }      // [dsfprobe] diagnostic
    // [dsfprobe] MASTER variant: false = LOOP (line 133 always 0, insert by send / return), true = MAIN PATH (stock: line
    // 133 = 1, MAIN DAC x DRIVE into the filter in series with MAIN, PHONES = the loop capture). mix/Dsf.h
    void setDsfMainPath (bool on) { dsfMainPath.store (on); }
    int outRouteOf (int t) const { return outRoute[t & 15].load (std::memory_order_relaxed); }   // tests
    // audio.c's OUT 3-8 callback (audio thread, after render + aux): the 6 logical outputs (OUT 3 .. OUT 8) of the last
    // render; returns 0 when nothing is routed there (audio.c then leaves those DAC slots at zero)
    static int outs (void* self, float* const* ch, int n)
    {
        auto* e = static_cast<Engine*> (self);
        if (! e->outsAny) return 0;
        n = juce::jmin (n, mix::kMaxBlock);
        auto& rg = e->outVol.outs;                        // [phonesknob] the pot on OUT 3-8 (stock pairs 1-3, UNVERIFIED) -
        if (rg.unity())                                   // on the copy to the DAC only (HP CUE reads outBuf)
            for (int c = 0; c < kOuts; ++c) std::memcpy (ch[c], e->outBuf[c], sizeof (float) * (size_t) n);
        else
            for (int i = 0; i < n; ++i) { const float g = rg.next(); for (int c = 0; c < kOuts; ++c) ch[c][i] = e->outBuf[c][i] * g; }
        return 1;
    }
    static constexpr int kOuts = 6;
    // [phonesknob] the output-volume pot's calibrated level (src/potfilt.h, panel RX thread; -1 = no frame: x1)
    void setPotLevel (int v) { outVol.setLevel (v); }
    int potLevel() const { return outVol.level.load (std::memory_order_relaxed); }
    const float* outBuffer (int c) const { return outBuf[c]; }                         // tests
    const float* dsfPhonesSource (int c) const { return c ? dsfPhR : dsfPhL; }        // tests: [dsfline] MAIN-PATH loop capture
    // [mixout] analog filter route (UI thread): mode 0 off (or no loop), 1 MASTER, 2 TRACK (track t, post = after the
    // inserts); drive = DaveSmith DRIVE gain into the loop. The loop exists on the hardware only (audio_enable_loop).
    void setDsf (int mode, int t, bool post, float drive)
    {
        dsfTrack.store (juce::jlimit (0, 15, t)); dsfPost.store (post); dsfDrive.store (drive); dsfMode.store (mode);
    }
    // [mixout] audio.c's second-outputs callback (audio thread, right after render): the filter loop + PHONES
    static void aux (void* self, float* L, float* R, const float* rtL, const float* rtR, float* phL, float* phR,
                     float* sdL, float* sdR, int n)
    {
        auto* e = static_cast<Engine*> (self);
        e->auxRuns = true;                                // [dsfline] render may leave EMBERLINE's master to us
        const int mode = e->dsfMode.load (std::memory_order_relaxed);
        const float dg = e->dsfDrive.load (std::memory_order_relaxed);
        n = juce::jmin (n, mix::kMaxBlock);
        // [unitfix3] watchdog: the return is used only while audio.c says it is live (ring primed and healthy,
        // src/loopring.h); otherwise the dry signal - crossfaded over ~6 ms both ways (an underrun's own block is zeros at
        // the old weight: a ~6 ms dip, then dry)
        const float w0 = e->dsfW, wT = mode != 0 && audio_loop_live() ? 1.0f : 0.0f;
        if (mode == 2) e->dsfListen (rtL, rtR, n);          // [optaudio] nothing goes in, only noise comes back: the return closes
        const float w1 = wT > w0 ? juce::jmin (wT, w0 + (float) n / 256.0f) : juce::jmax (wT, w0 - (float) n / 256.0f);
        e->dsfW = w1;
        e->dsfWPrev = w0;
        e->dsfFadeN = n > 0 && n < 64 ? n : 64;           // [lowlat] the insert's fade spans one block
        const float* phSrcL = L; const float* phSrcR = R;   // [dsfprobe] what PHONES plays (CueMaster)
        const bool mainPath = e->dsfMainPath.load (std::memory_order_relaxed);
        const float d0 = e->dsfDg;
        e->dsfDg = mode == 1 ? dg : 1.0f;                 // [levelmatch] both MASTER variants: stock's MAIN = master x DRIVE
        if (d0 != 1.0f && e->dsfDg == 1.0f)               // [dsfprobe] leaving the MAIN-PATH MASTER: MAIN's DRIVE ramps back to x1
            for (int i = 0; i < n; ++i) { const float g = d0 + (1.0f - d0) * (float) (i + 1) / (float) n; L[i] *= g; R[i] *= g; }
        if (mode == 1 && ! mainPath)                      // MASTER, LOOP variant (default, line 133 = 0): the master goes out on
            for (int i = 0; i < n; ++i)                   // the loop playback x DRIVE, the filter's return replaces MAIN, PHONES
            {                                             // follow MAIN (unit 2026-11-29: return = send within 0.1 dB)
                const float w = w0 + (w1 - w0) * (float) i / (float) n;
                const float g = d0 + (e->dsfDg - d0) * (float) (i + 1) / (float) n;   // [levelmatch] the dry fallback
                sdL[i] = L[i] * dg; sdR[i] = R[i] * dg;   // carries the DRIVE too (= stock's MAIN DAC, = the send), so a dead
                const float l = L[i] * g, r = R[i] * g;   // return crossfades to the same level, not to master x1
                L[i] = l + (rtL[i] - l) * w; R[i] = r + (rtR[i] - r) * w;
            }
        else if (mode == 1)                               // [dsfprobe] MASTER, MAIN-PATH variant = stock: the filter in the MAIN analog path
            for (int i = 0; i < n; ++i)                   // (board line 133 = 1, mix/Dsf.h): MAIN DAC = master x DRIVE, the loop
            {                                             // playback stays silent, PHONES = the loop capture (= the filter's
                const float w = w0 + (w1 - w0) * (float) i / (float) n;   // output) while live, else the dry master
                const float g = d0 + (e->dsfDg - d0) * (float) (i + 1) / (float) n;
                const float l = L[i], r = R[i];
                e->dsfPhL[i] = l + (rtL[i] - l) * w; e->dsfPhR[i] = r + (rtR[i] - r) * w;
                L[i] = l * g; R[i] = r * g;
                sdL[i] = 0.0f; sdR[i] = 0.0f;
            }
        if (mode == 1 && mainPath) { phSrcL = e->dsfPhL; phSrcR = e->dsfPhR; }
        if (mode == 1) {}                                 // (the send is set above)
        else if (mode == 2)                               // TRACK: the track's tap went out; its return re-enters it
        {
            std::memcpy (e->dsfRetL, rtL, sizeof (float) * (size_t) n); std::memcpy (e->dsfRetR, rtR, sizeof (float) * (size_t) n);
            if (e->dsfTapped)                             // [optaudio] the insert ran in this block
            {
                simd::scaleTo (sdL, e->dsfTapL, dg, n); simd::scaleTo (sdR, e->dsfTapR, dg, n);
                std::fill (e->dsfTapL, e->dsfTapL + mix::kMaxBlock, 0.0f); std::fill (e->dsfTapR, e->dsfTapR + mix::kMaxBlock, 0.0f);   // a track that does
                e->dsfTapped = false;                     // not render next block (asleep, held) sends silence, not this block again
            }
            else { std::fill (sdL, sdL + n, 0.0f); std::fill (sdR, sdR + n, 0.0f); }
        }
        else { std::fill (sdL, sdL + n, 0.0f); std::fill (sdR, sdR + n, 0.0f); }
        if (const int cs = e->cueSrc.load (std::memory_order_relaxed); cs >= 0)   // [testerfix] HP CUE = an output
        {
            const int c0 = cs & 0xf, c1 = (cs & 0x10) ? c0 + 1 : c0;
            e->mixBus->phones (e->outBuf[juce::jmin (c0, kOuts - 1)], e->outBuf[juce::jmin (c1, kOuts - 1)], phL, phR, n);
        }
        else
        e->mixBus->phones (phSrcL, phSrcR, phL, phR, n);  // PHONES = CueMaster (the master as it goes out; [dsfprobe] MASTER:
                                                          // after the analog filter = the loop capture)
        if (e->pvPhonesN > 0)                             // [files] BROWSE preview on the headphones only
        {
            const float g = e->mixBus->phonesGain();
            for (int i = 0; i < n && i < e->pvPhonesN; ++i) { phL[i] += e->pvPhL[i] * g; phR[i] += e->pvPhR[i] * g; }
            e->pvPhonesN = 0;
        }
        int cn = 0;                                       // [integrate] METRONOME MONITOR = Headphones: the click here only
        if (const float* c = e->metro.phonesClick (cn))
        {
            const float g = e->mixBus->phonesGain();
            for (int i = 0; i < n && i < cn; ++i) { phL[i] += c[i] * g; phR[i] += c[i] * g; }
        }
        if (e->killOn)                                    // [stopkill] MAIN (the loop's return included), the filter SEND, PHONES
        { e->killApply (L, R, n, 0); e->killApply (sdL, sdR, n, 0); e->killApply (phL, phR, n, 0); }
        if (e->vbPendN > 0)                               // [dsfline] EMBERLINE's master after the analog filter, at MAIN's
        {                                                 // level before the pot: LOOP = L / R as replaced above (return,
            const int at = e->vbPendAt, k = e->vbPendN;   // crossfade, DRIVE'd dry fallback); MAIN-PATH = the loop capture
            e->vbPendN = 0;                               // (PHONES' source), since MAIN's filter is analog after the DAC
            const bool cap = mode == 1 && mainPath;
            const float* outs[kOuts];
            for (int c = 0; c < kOuts; ++c) outs[c] = e->outBuf[c] + at;
            if (at + k <= n) e->vbPendTap->pushMaster ((cap ? e->dsfPhL : L) + at, (cap ? e->dsfPhR : R) + at, outs, kOuts, k);
        }
        if (e->usbPendN > 0)                              // [usbaudio] USB AUDIO OUT's master: as EMBERLINE's (above)
        {
            const int at = e->usbPendAt, k = e->usbPendN;
            e->usbPendN = 0;
            const bool cap = mode == 1 && mainPath;
            if (at + k <= n) e->usbPendTap->pushMaster ((cap ? e->dsfPhL : L) + at, (cap ? e->dsfPhR : R) + at, k);
        }
        if (e->jamPendN > 0)                              // [jamrec] REC JAM's master: the same signal
        {
            const int at = e->jamPendAt, k = e->jamPendN;
            e->jamPendN = 0;
            const bool cap = mode == 1 && mainPath;
            if (auto* j = e->jamRec.load (std::memory_order_acquire); j != nullptr && at + k <= n) j->push ((cap ? e->dsfPhL : L) + at, (cap ? e->dsfPhR : R) + at, k);
        }
        if (e->rtPendN > 0)                               // [dsfline] RENDER AUDIO's master stem: the same signal
        {
            const int at = e->rtPendAt, k = e->rtPendN;
            e->rtPendN = 0;
            const bool cap = mode == 1 && mainPath;
            if (at + k <= n) e->rtPendTap->pushMaster ((cap ? e->dsfPhL : L) + at, (cap ? e->dsfPhR : R) + at, k);
        }
        if (auto* vb = e->vbanTap.load (std::memory_order_acquire))             // [netbus] EMBERLINE SP16-BUSES: FX return,
        {                                                                       // PHONES before the pot, the dry input
            const bool in = e->capture.available() && n <= ain::kMaxBlock;
            vb->pushBuses (e->vbFxL, e->vbFxR, phL, phR, in ? e->capture.left() : nullptr, in ? e->capture.right() : nullptr, n);
        }
        // [phonesknob] the output-volume pot as stock's device output unit (mix/OutVol.h): PHONES (cue + BROWSE preview +
        // click, after the HEADPHONES level) x the pot's gain, MAIN silent at level 0, OUT 3-8 in outs()
        e->outVol.beginBlock();
        e->outVol.phones.apply (phL, phR, n);
        e->phonesDelay.apply (phL, phR, n);              // [r3fix] PHONES one period behind MAIN, like stock
        e->outVol.main.apply (L, R, n);
        if (! e->outsAny) { auto& o = e->outVol.outs; o.cur = o.tgt; o.left = 0; }
    }
private:
    std::atomic<bool> padRelease[16] {};
    std::atomic<bool> padCut[16] {};                                           // [pads audit]
    std::atomic<int> padSlice[16] {};
    std::atomic<int> padCents[16] {};                                       // [pads] SCALE mode, INT_MIN = none
    std::atomic<int> nudgeDir { 0 };                                       // [pads]
    std::atomic<uint32_t> hitMask { 0 }, midiNotes[16] {};                 // [pads]
    std::atomic<double> cpuSum { 0.0 }, cpuPeak { 0.0 };                   // [pads] audio thread writes, UI reads
    std::atomic<long> cpuN { 0 };
    bool wasRunning = false;                                               // [pads] audio thread: play start -> pass count
    uint32_t bendResetSeen = 0;                                            // [midiincc] audio thread: Config::bendReset seen

    // [voice] one hit on track t (audio thread). Every start goes through here: [project] hold, [trackmenu] TRACK TYPE
    // (only SAMPLE tracks sound), then the voice (choke, retrigger fade, envelope).
    void noteOn (int t, const vc::StepOverrides* o = nullptr)
    {
        if (hold[t].load()) return;                                                     // [project]
        if (pluginMask.load() >> t & 1u) { pluginNoteOn (t, o); return; }               // [plugintrack]
        if (! (sampleMask.load() >> t & 1u)) return;                                    // [trackmenu] THRU / MIDI
        duckSources (t);                                                                // [fxframe] [busfx] DUCKER sources
        voices->chokeQuiet = ringNow ? 0u : ~pmAudible (muteMask.load (std::memory_order_relaxed), soloMask.load (std::memory_order_relaxed)) & 0xffffu;   // [stockgaps] [ringout] a hand hit is heard: it chokes
        vc::StepOverrides ko;                                                           // [globalkey] a pitched SAMPLE track:
        if (o != nullptr && gk.follows (t, gkOff))                                      // its pitch (semitones over the track's,
        {                                                                               // C = 0: an untagged sample is in C, as
            const int base = voices->params[t].pitchCent;                               // MasterKey) through the stage. A voice
            const int pc = o->pitchCent != INT_MIN ? o->pitchCent : base;               // ends per track: no pairing to keep
            const int key = juce::jlimit (0, 127, 60 + (int) std::lround ((pc - base) / 100.0));
            if (const int d = gk.note (t, key, gkOff) - key; d != 0) { ko = *o; ko.pitchCent = pc + d * 100; o = &ko; }
        }
#ifdef SP16_GK_PROBE
        gkProbeCent[t] = o != nullptr ? o->pitchCent : INT_MIN; ++gkProbeHits[t];     // [globalkey] tests: the pitch a hit got
#endif
        voices->noteOn (t, o, tempo.load());
        hitMask.fetch_or (1u << t, std::memory_order_relaxed);             // [pads] pad lamp hit flash
    }
    // [voice] + [sequencer] merge point: sp = the step's values (raw stock step locks by param id, velocity 0..1),
    // valid only during this call (the voice copies what it keeps); nullptr = a pad hit at `velocity`. The voice
    // applies the ids it owns (vc::applyStepLocks: PITCH START LOOP START LENGTH VELOCITY ATTACK HOLD RELEASE LFO).
    // gateSamples = how long a Gate track's note stays down (-1 = until noteOff).
    template <class StepParams>
    void start (int t, float velocity, const StepParams* sp, int64_t gateSamples = -1)
    {
        vc::StepOverrides o;
        if (sp != nullptr) vc::applyStepLocks (o, sp->lock, (int) (sizeof sp->lock / sizeof sp->lock[0]), sp->velocity);
        else o.velocity = juce::jlimit (1, 127, (int) std::lround (velocity * 127.0f));
        o.gateSamples = gateSamples; o.step = true;                                     // [ringout]
        noteOn (t, &o);
    }
    void noteOff (int t)
    {
        if (pluginMask.load() >> t & 1u)                                                // [plugintrack] (every channel)
        {
            if (routeInto[t] != 0) { instReleaseSrc (t, t, 0, false); return; }        // [multitrack] parts play: A's own only
            if (auto* p = ptr (plugInst[t])) p->releaseHeld();
            return;
        }
        voices->noteOff (t);
        if (ringSil >> t & 1u && voices->params[t].gate) voices->finishTrack (t);       // [ringout] a held loop with RELEASE INF, let go on a muted track
    }
    // [duckmute] user 2026-12-08: "Ducker seems to be persistent when the source is muted": a hit on a muted track (or one
    // silenced by another track's SOLO) makes no sound, so it no longer triggers a DUCKER whose SOURCE it is (track
    // slots and bus slots); a duck already running releases on its own
    void duckSources (int t)
    {
        const uint32_t mu = muteMask.load (std::memory_order_relaxed) | pmPre, so = soloMask.load (std::memory_order_relaxed);
        if (ringNow) { if (ringCut >> t & 1u && ! (audibleMask (mu, so) >> t & 1u)) return; }   // [ringout] a muted track's steps never come here, a hand hit is heard
        else if (rtNow[t] >= 0 ? ! notesPass (t, mu, so) : ! (pmAudible (mu, so) >> t & 1u)) return;   // [multitrack] a part: its own gate
        fx->noteOn (t);
        mixBus->noteOn (t);
    }
    // [plugintrack] a hit on a PLUGIN track: key 60 + the semitones the hit asks for over the track's own pitch (SCALE pads,
    // a PITCH step lock; a plain pad / step = 60), velocity, a step's gate length (pads: until released)
    void pluginNoteOn (int t, const vc::StepOverrides* o, int key = -1, bool keyed = false)
    {
        auto* p = ptr (plugInst[t]);
        if (p == nullptr) return;
        if (key < 0)
        {
            key = 60;
            if (o != nullptr && o->pitchCent != INT_MIN) key += (int) std::lround ((o->pitchCent - voices->params[t].pitchCent) / 100.0);
        }
        if (! keyed && gk.follows (t, gkOff)) key = gk.note (t, juce::jlimit (0, 127, key), gkOff);   // [globalkey] (held ones end by releaseHeld)
        const int vel = o != nullptr && o->velocity > 0 ? o->velocity : 127;
        if (plugOwnSilenced (t, soloMask.load (std::memory_order_relaxed))) return;     // [multitrack] SOLO of a part
        duckSources (t);                                                                // DUCKER sources, as noteOn
        p->noteOn (key, vel / 127.0, o != nullptr ? o->gateSamples : -1, 0, pluginChannel (t));   // [plugnotes] the track's CHANNEL (default 0)
        ownSet (t, pluginChannel (t), key, t, ! (o != nullptr && o->gateSamples > 0), vel);   // [multitrack]
        hitMask.fetch_or (1u << t, std::memory_order_relaxed);
    }
    // [plugnotes] a note for PLUGIN track t at sample `off` of this block (the coming mix piece starts at blockAt: the
    // plug-in gets it at that frame of its next process() calls), lenFrames > 0 = it ends itself, else held
    bool plugTrack (midi::Link* ml, int t) const { return ml != nullptr && t >= 0 && t < 16 && ml->tracks[t].plug.load (std::memory_order_relaxed); }
    // The frame handed to the plug-in (CLAP header.time) is the note's exact sample inside the next process() call: the
    // event loop renders the block up to each step's sample first (mix to `at`), MIDI FX outputs split the mix at theirs.
    void plugNoteOut (int t, int key, int vel, int64_t lenFrames, int off, int ch = 0) { plugNoteOutF (t, key, juce::jlimit (1, 127, vel) / 127.0, lenFrames, off, ch); }
    // [multitrack] t = the SOURCE track: a PLUGIN track (its own plug-in) or a NOTES TO track (the plug-in of its route's
    // PLUGIN track, noteTarget). The side effects stay with the source: hold, DUCKER source, pad lamp. Delivery and the
    // per-target owner table: instOn / instOff.
    void plugNoteOutF (int t, int key, double vel01, int64_t lenFrames, int off, int ch = 0)    // velocity 0..1 (12 / 16-bit sources)
    {
        t &= 15;
        const int a = noteTarget (t);
        auto* p = a >= 0 ? ptr (plugInst[a]) : nullptr;
        if (p == nullptr || hold[t].load()) return;
        if (a == t && plugOwnSilenced (t, soloMask.load (std::memory_order_relaxed))) return;   // [multitrack] SOLO of a part
        duckSources (t);
        p->noteOn (key, vel01, lenFrames, (uint32_t) juce::jmax (0, off - blockAt), ch);
        ownSet (a, ch, key, t, lenFrames <= 0, (int) std::lround (vel01 * 127.0));
        hitMask.fetch_or (1u << t, std::memory_order_relaxed);
    }
    // a = the target the note-on went to (-2 = the source's target now)
    void plugNoteEnd (int t, int key, int off, int ch = 0, int a = -2) { instOff (t & 15, a == -2 ? noteTarget (t & 15) : a, key, off, ch); }
    // MIDI FX output on a PLUGIN track (mfx::MidiHeld's job for MIDI tracks) [multitrack] or a NOTES TO track: each held
    // note keeps the (target, channel) its note-on went to, so its off follows it after a route change
    void plugMfxOn (int t, int off, const mfx::Ev& e)
    {
        // live notes: the part picked on the instrument's screen ([instpads]); MIDI FX outputs of steps: the track's CHANNEL
        const int ch = rtNow[t] < 0 && (e.src & mfx::FromLive) != 0 ? playChannel (t) : srcChannel (t);
        if (e.len > 0) { plugNoteOut (t, e.key, e.vel, e.len, off, ch); return; }
        plugNoteOut (t, e.key, e.vel, -1, off, ch);
        const int a = noteTarget (t);
        if (a < 0) return;                                              // a dead route: nothing was sent
        auto& n = plugHeldN[t];
        if (n >= 32) { plugNoteEnd (t, plugHeld[t][0].key, off, plugHeld[t][0].ch, plugHeld[t][0].a); plugHeld[t][0] = plugHeld[t][--n]; }
        plugHeld[t][n++] = { e.id, e.key, (uint8_t) ch, (uint8_t) a };
    }
    void plugMfxOff (int t, int off, const mfx::Ev& e)
    {
        auto& n = plugHeldN[t];
        for (int i = 0; i < n; ++i) if (plugHeld[t][i].id == e.id) { plugNoteEnd (t, plugHeld[t][i].key, off, plugHeld[t][i].ch, plugHeld[t][i].a); plugHeld[t][i] = plugHeld[t][--n]; return; }
    }
    void plugMfxReleaseAll (int t, int off) { for (int i = 0; i < plugHeldN[t]; ++i) plugNoteEnd (t, plugHeld[t][i].key, off, plugHeld[t][i].ch, plugHeld[t][i].a); plugHeldN[t] = 0; }

    // ---- [multitrack] NOTES TO (docs/PLUGIN_MULTITRACK_DESIGN.md): MIDI tracks play parts of a PLUGIN track's plug-in ----
    // rtNow[t]: the route of track t this block (TrackOut::route: -1 none, a * 16 + c, + kRouteDead); rtA[t]: the target
    // track when it is live (a PLUGIN track now), else -1; routeInto[a]: the tracks playing into a's plug-in.
    int rtNow[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    int rtA[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    uint32_t routeInto[16] {}, routedAny = 0;
    // owner of (channel, key) per target plug-in: source track + 1 (0 = none). A note-off from a source that is not the
    // owner is swallowed (another source retriggered the key: its note, not ours).
    uint8_t own[16][16][128] {};                                         // source + 1, | 0x80 = a held note (not a gate)
    // the parts' tile meter (MixMeter's word, as OutCore::meterWord for MIDI tracks: last velocity, notes held, ons)
    std::atomic<uint32_t> partMeter[16] {};
    int partHeld[16] {}, partVel[16] {};
    uint32_t partOns[16] {};
    void partPub (int s) { partMeter[s].store ((uint32_t) (partVel[s] & 0x7f) | (uint32_t) juce::jlimit (0, 255, partHeld[s]) << 7 | (partOns[s] & 0xffffu) << 16, std::memory_order_relaxed); }
    void ownDrop (uint8_t& o)                                            // an owner entry goes (its held count with it)
    {
        if ((o & 0x80) != 0) if (const int s0 = (o & 0x7f) - 1; s0 >= 0 && s0 < 16) { if (partHeld[s0] > 0) --partHeld[s0]; partPub (s0); }
        o = 0;
    }
    void ownSet (int a, int ch, int key, int s, bool held, int vel7)
    {
        uint8_t& o = own[a & 15][ch & 15][juce::jlimit (0, 127, key)];
        ownDrop (o);
        o = (uint8_t) ((s + 1) | (held ? 0x80 : 0));
        ++partOns[s]; partVel[s] = juce::jlimit (1, 127, vel7); if (held) ++partHeld[s];
        partPub (s);
    }
    plug::Instance* ownInst[16] {};
    std::atomic<uint32_t> routeDrops { 0 };                              // notes of dead routes (tests / log)
    // where source t's notes go: itself (a PLUGIN track), its route's live target, -1 (a dead route)
    int noteTarget (int t) const { return rtNow[t] >= 0 ? rtA[t] : t; }
    int srcChannel (int t) const { return rtNow[t] >= 0 ? (rtNow[t] & 15) : pluginChannel (t); }
    bool routedSrc (int t) const { return rtNow[t] >= 0; }
    // the note gate of a source (step notes, MIDI FX in / out, live notes): not muted, and no SOLO, or itself soloed, or
    // ([multitrack] user 2026-12-19) a part whose PLUGIN track is soloed (SOLO A = A + every part routed to it)
    bool notesPass (int t, uint32_t mu, uint32_t so) const
    {
        if (mu >> t & 1u) return false;
        if (so == 0 || (so >> t & 1u)) return true;
        return rtNow[t] >= 0 && rtA[t] >= 0 && (so >> rtA[t] & 1u);
    }
    // SOLO of a part (user 2026-12-19: SOLO B = hear only B's part): A's audio opens, A's own notes stay out
    // ([ringout] MUTE = RING OUT: A's steps are shut at the event, a hand plays A)
    bool plugOwnSilenced (int a, uint32_t so) const { return ! ringNow && so != 0 && ! (so >> a & 1u) && (routeInto[a] & so & ~muteMask.load (std::memory_order_relaxed)) != 0; }
    // what is heard: stock's mute / solo, plus a PLUGIN track with a soloed (unmuted) part playing into it
    uint32_t audibleMask (uint32_t mu, uint32_t so) const
    {
        uint32_t a = pmAudible (mu, so);
        if (so != 0 && routedAny != 0)
            for (int t = 0; t < 16; ++t) if (! (mu >> t & 1u) && (routeInto[t] & so & ~mu) != 0) a |= 1u << t;
        if (ringNow) a |= ~ringCut & 0xffffu;                               // [ringout] only what has no notes is cut
        return a;
    }
    // ---- [ringout] MUTE = RING OUT (setMuteRing), audio thread ----
    // ringSil = the tracks whose steps are shut: muted, soloed out, or a part whose PLUGIN track is muted (MUTE A = A and every
    // part routed to it, as SOLO A). ringSil0 / ringSil1: before / from this block's pattern hand-over (ringAt, -1 none).
    uint32_t ringGate (uint32_t mu, uint32_t so) const
    {
        uint32_t m = 0;
        for (int t = 0; t < 16; ++t) if (! notesPass (t, mu, so) || (rtNow[t] >= 0 && rtA[t] >= 0 && (mu >> rtA[t] & 1u))) m |= 1u << t;
        return m & ~ringCut;
    }
    bool ringShut (const seq::Event& ev) const { return ringNow && ((ringAt >= 0 && (ev.fresh || ev.sampleOffset > ringAt) ? ringSil1 : ringSil0) >> (ev.track & 15) & 1u) != 0; }
    // the tracks shut from now on: a note that would sound for ever gets an end (Voice::finish; an old PLUGIN step with a HOLD
    // lock is held until the next note), an ARP LATCH lets the sequencer's notes go
    void ringSet (uint32_t sil)
    {
        for (uint32_t m = sil & ~ringSil; m != 0; m &= m - 1)
        {
            const int t = __builtin_ctz (m);
            voices->finishTrack (t);
            mfxHost->muteTrack (t);
            if (plugHoldStep >> t & 1u) { noteOff (t); plugHoldStep &= ~(1u << t); }
        }
        ringSil = sil;
        ringPub.store (sil, std::memory_order_relaxed);
    }
    // before the block's snapshots: the setting. CUT -> RING OUT opens the gains: what ran unheard under a mute goes first (a
    // sample must not open in the middle). RING OUT -> CUT: the 5 ms ramp / midiMuteEdges cut what still rings.
    void ringMode()
    {
        const bool want = ringReq.load (std::memory_order_relaxed);
        ringCut = 0;
        if (want)
        {
            ringCut = thruMask.load (std::memory_order_relaxed);
            for (uint32_t m = pluginMask.load (std::memory_order_relaxed) & 0xffffu; m != 0; m &= m - 1)
                if (const int t = __builtin_ctz (m); ptr (plugInst[t]) != nullptr && ptr (plugInst[t])->isEffect()) ringCut |= 1u << t;
        }
        if (want == ringNow) return;
        if (want && blocksDone.load (std::memory_order_relaxed) != 0)
            for (uint32_t m = ~audibleMask (muteMask.load (std::memory_order_relaxed), soloMask.load (std::memory_order_relaxed)) & ~ringCut & 0xffffu; m != 0; m &= m - 1)
            {
                const int t = __builtin_ctz (m);
                voices->stopTrack (t);
                if (auto* p = ptr (plugInst[t])) { p->chokeAll(); ownClear (t); }
                fx->resetTrack (t);
            }
        ringNow = want;
        ringSil = ringSil0 = ringSil1 = 0; ringAt = -1;
        ringPub.store (0, std::memory_order_relaxed);
    }
    std::atomic<bool> ringReq { false };
    std::atomic<uint32_t> ringPub { 0 };
    bool ringNow = false;
    uint32_t ringCut = 0, ringSil = 0, ringSil0 = 0, ringSil1 = 0, plugHoldStep = 0;
    int ringAt = -1;
    void instOff (int s, int a, int key, int off, int ch)
    {
        if (a < 0) return;
        auto* p = ptr (plugInst[a]);
        if (p == nullptr) return;
        uint8_t& o = own[a][ch & 15][key & 127];
        if (o != 0 && (o & 0x7f) != s + 1) return;                       // another source owns the key now
        ownDrop (o);
        p->noteOff (key, (uint32_t) juce::jmax (0, off - blockAt), ch);
    }
    // the notes source s owns in a's plug-in end; gates = step notes still running too (MUTE), else held ones (pad up)
    void instReleaseSrc (int s, int a, int off, bool gates)
    {
        if (a < 0 || a > 15) return;
        auto* p = ptr (plugInst[a]);
        if (p == nullptr) return;
        const uint32_t at = (uint32_t) juce::jmax (0, off - blockAt);
        for (int c = 0; c < 16; ++c)
            for (int k = 0; k < 128; ++k)
                if ((own[a][c][k] & 0x7f) == s + 1) { ownDrop (own[a][c][k]); if (gates) p->noteEnd (k, at, c); else p->noteOff (k, at, c); }
    }
    void ownClear (int a) { for (auto& c : own[a & 15]) for (auto& o : c) if (o != 0) ownDrop (o); }
    // once per block: the routes as they are now; a source whose route changed lets go of what it held in the old target
    void routeSnapshot (midi::Link* ml)
    {
        uint32_t into[16] {}, any = 0;
        for (int t = 0; t < 16; ++t)
        {
            int r = ml != nullptr && ml->tracks[t].isMidi.load (std::memory_order_relaxed) ? (int) ml->tracks[t].route.load (std::memory_order_relaxed) : -1;
            if (r != rtNow[t])
            {
                if (rtNow[t] >= 0) { plugMfxReleaseAll (t, 0); instReleaseSrc (t, rtA[t], 0, true); }
                else if (r >= 0 && ml != nullptr) { mfxMidi.releaseAll (ml->out, t, 0); ml->out.trackOffAt (0, t); }   // its DIN notes end (offs pass)
                rtNow[t] = r;
            }
            const int a = r >= 0 && r < midi::TrackOut::kRouteDead ? r >> 4 : -1;
            rtA[t] = a >= 0 && a != t && plugTrack (ml, a) ? a : -1;
            if (rtA[t] >= 0) { into[rtA[t]] |= 1u << t; any |= 1u << t; }
        }
        std::memcpy (routeInto, into, sizeof into);
        routedAny = any;
        for (int a = 0; a < 16; ++a)                                     // a replaced / removed plug-in: its owners go
        {                                                                // (the old instance is going down, no note-offs)
            auto* p = ptr (plugInst[a]);
            if (p != ownInst[a]) { ownClear (a); ownInst[a] = p; }
        }
    }
    // a PLUGIN track step's notes (SeqCore kPlugIvId): a note step = root (PITCH) + its chord, VELOCITY lock else the
    // track's, LENGTH lock else the track's NOTE LENGTH; an old step = key 60 + PITCH, the step's velocity, one step
    int plugStepNotes (midi::Link* ml, int t, const seq::StepParams& p, double spbNow, uint8_t* nn, int& vel, int64_t& len, double* vel01 = nullptr, uint8_t* ch = nullptr) const
    {
        const int root = seq::plugRootOf (p.lock[0], voices->params[t].pitchCent);
        int k = 0;
        const uint8_t tch = (uint8_t) pluginChannel (t);
        if (ch != nullptr) for (int j = 0; j < 4; ++j) ch[j] = tch;
        if (root >= 0 && root <= 127) nn[k++] = (uint8_t) root;
        if (! (p.plugNote & 1u))
        {
            vel = juce::jlimit (1, 127, (int) std::lround (p.velocity * 127.0f));
            if (vel01 != nullptr) *vel01 = vel / 127.0;
            len = (int64_t) (spbNow / 4.0);
            return k;
        }
        const auto ps = seq::plugFrom (p.lock[seq::kPlugIvId], p.lock[seq::kPlugLenId], p.lock[seq::kPlugVelId], p.plugNote);
        if (ch != nullptr && k > 0) ch[0] = ps.chLock ? ps.ch[0] : tch;       // the step's CH lock, else the track's CHANNEL
        for (int j = 0; j < 3 && k > 0; ++j)
            if (ps.iv[j] != 0 && root + ps.iv[j] >= 0 && root + ps.iv[j] <= 127) { if (ch != nullptr) ch[k] = ps.chLock ? ps.ch[j + 1] : tch; nn[k++] = (uint8_t) (root + ps.iv[j]); }
        vel = p.lock[4] != seq::kNoLock ? juce::jlimit (1, 127, (int) p.lock[4]) : ml != nullptr ? (int) ml->tracks[t].velocity.load() : 100;
        if (vel01 != nullptr) *vel01 = ps.vel12 > 0 ? ps.vel12 / 4095.0 : vel / 127.0;   // the 12-bit captured velocity first
        const int lq = ps.lenQ > 0 ? ps.lenQ : ml != nullptr ? (int) ml->tracks[t].lengthQ.load() : 4;
        len = (int64_t) juce::jmax (1.0, lq * 0.25 * spbNow / 4.0);
        return k;
    }
    // [plugnotes] after the block's pieces: every PLUGIN track's own output notes -> CAPTURE feed + NOTE THRU
    void plugOutBlock (midi::Link* ml, int n, double p0, double mono0)
    {
        const uint32_t cm = capMask.load (std::memory_order_relaxed);
        const double spf = playing.load (std::memory_order_relaxed) ? juce::jmax (20.0, runTempo()) / (44100.0 * 15.0) : 0.0;
        for (int t = 0; t < 16; ++t)
        {
            auto* p = ptr (plugInst[t]);
            if (p == nullptr) continue;
            const uint32_t k = p->takeOutNotes (plugOut, 256);
            if (k == 0) continue;
            const int to = plugThru[t].load (std::memory_order_relaxed);
            for (uint32_t i = 0; i < k; ++i)
            {
                const auto& o = plugOut[i];
                const int f = juce::jlimit (0, juce::jmax (0, n - 1), (int) o.frame);
                if (cm >> t & 1u)
                {
                    CapNote c; c.track = (uint8_t) t; c.key = o.key; c.vel = o.vel; c.on = o.on; c.ch = o.channel; c.vel16 = o.vel16;
                    c.sent = o.key;                                     // [globalkey] the steps get WRITTEN IN (keyed once on
                    if (o.on)                                           // playback); the off ends what its on became
                    {
                        if (gkSrcKeyed (t, f)) c.key = (uint8_t) gkey::unmap (o.key, gk.written, gk.keyAt (f), gk.modeOf (t, f));
                        capKey[t][o.key] = (uint8_t) (c.key + 1);
                    }
                    else if (capKey[t][o.key] != 0) { c.key = (uint8_t) (capKey[t][o.key] - 1); capKey[t][o.key] = 0; }
                    c.pos = p0 >= 0.0 ? p0 + f * spf : -1.0; c.mono = mono0 + f * spf;
                    if (! capRing.push (c)) capDrops.fetch_add (1, std::memory_order_relaxed);
                }
                // NOTE THRU: a key goes where its note-on went (a target change keeps the off with its on)
                int dest = o.on ? to : thruTo[t][o.key] - 1;
                if (o.on) thruTo[t][o.key] = (int8_t) (to + 1); else thruTo[t][o.key] = 0;
                if (dest < 0 || ml == nullptr) continue;
                if (dest < 16)
                {
                    if (dest == t || ! ml->tracks[dest].playsNotes()) continue;
                    if (rtNow[dest] >= 0 && rtA[dest] == t) continue;            // [multitrack] a loop: back into this plug-in
                    // [globalkey] a note is keyed once: by the track that made it when that one follows the key, else by the
                    // track it is passed to (the stage there; thruSent keeps what went out, the off ends exactly that)
                    const bool keyed = gkSrcKeyed (t, f);                // (an OWN-key generator's notes: keyed by the target)
                    if (plugTrack (ml, dest) && ! (mfxRun >> dest & 1u))       // [plugnotes] a PLUGIN target without MIDI FX:
                    {                                                          // the note on its own channel and velocity
                        if (o.on) { const int k = keyed ? o.key : gk.note (dest, o.key, f); thruSent[t][o.key] = (uint8_t) (k + 1); plugNoteOutF (dest, k, o.vel16 / 65535.0, -1, 0, o.channel); }
                        else { const int k = thruSent[t][o.key] != 0 ? thruSent[t][o.key] - 1 : o.key; thruSent[t][o.key] = 0; plugNoteEnd (dest, k, 0, o.channel); }
                    }
                    else mfxLiveNote (ml, dest, o.key, o.vel, o.on != 0, keyed);    // through its MIDI FX (channel 0) / a MIDI track's channel
                }
                else
                {
                    const int ch = dest - 16;
                    if (o.on) { if (thruId[t][o.key] != 0) ml->out.noteOffHeld (f, ch, o.key, thruId[t][o.key]); thruId[t][o.key] = ml->out.noteOnHeld (f, ch, o.key, o.vel); }
                    else if (thruId[t][o.key] != 0) { ml->out.noteOffHeld (f, ch, o.key, thruId[t][o.key]); thruId[t][o.key] = 0; }
                }
            }
        }
    }
    void pluginReleaseAll (bool choke)
    {
        for (int t = 0; t < 16; ++t)
            if (auto* p = ptr (plugInst[t])) { if (choke) p->chokeAll(); else p->stopRelease(); ownClear (t); }   // [multitrack] [sp16conf] 4.5: wildcard release / choke
    }

    void process (float* L, float* R, int n)
    {
        std::fill (L, L + n, 0.0f);
        std::fill (R, R + n, 0.0f);
        procN = n;
        if (project == nullptr) return;
        voices->takeParams();                                                       // [voice] new track snapshots
        xyPad.advance (n, 44100.0);                                                 // [modmatrix] before any track renders
        std::memcpy (voices->bus.padV, xyPad.v, sizeof xyPad.v);
        {   // [modmidi] which tracks are MIDI / AS-1 (their MOD rows' ENV / stopped-transport rules), the transport
            uint32_t mm = 0;
            if (auto* ml0 = midiLink.load()) for (int t = 0; t < 16; ++t) if (ml0->tracks[t].isMidi.load (std::memory_order_relaxed)) mm |= 1u << t;
            voices->bus.midiTracks = mm; voices->bus.transportOn = playing.load (std::memory_order_relaxed);
        }
        voices->bus.xyListen = xyMask.load (std::memory_order_relaxed);             // [xyroute]
        fx->beginBlock (tempo.load());                                              // [fxframe] new slots, tempo
        mixBus->beginBlock (tempo.load());                                          // [mixout] bus effect
        if (took (stopAll)) { voices->stopAll(); pluginReleaseAll (stopChoke.exchange (false)); mfxFlushAll = true; voices->bus.clearMidiPressure(); }   // [leanings] MIDI IN pressure: stop / load   // [midifx] + chains   // [plugintrack] notes off
        killStep (n);                                                               // [stopkill] ALL SOUND OFF: this call's gain
        ringMode();                                                                 // [ringout]
        takeSnapshots();
        if (took (startNow))
        {
            const double t0 = startT.exchange (0.0);
            const double since = t0 > 0.0 ? juce::jlimit (0.0, 0.05, midi::monoNow() + blockLead - t0) : 0.0;   // [clockfix] [buffer128]
            clock.setPositionSteps (startPos.exchange (0), patLength());          // exactly on the step: its notes play
            phaseOwe = 0.0; startErrN.store (0);
            startCatchUp = since * runTempo() / 15.0;                             // then jump to the master after this block
            startLateUs.store ((int) std::lround (since * 1.0e6));
            playing.store (true);
        }
        auto* const link = ableton.load();
        if (link != nullptr && ! linkSynced.load())
        {   // Ableton Link: session tempo, start/stop on the bar, bar-phase lock
            LinkSync::Block lb { tempo.load(), playing.load (std::memory_order_relaxed), false, clock.positionSteps() };
            const double before = lb.posSteps;
            const bool wasPlaying = lb.playing;
            link->process (lb, linkHostNow (link) + std::chrono::microseconds (blk::outFrames() == 128 ? 3000 : (long long) std::llround (blk::outFrames() * 1e6 / 44100.0) + 100), n / 44100.0);   // ~2 periods out ([lowlat] the buffer's)
            if (std::abs (lb.tempo - tempo.load()) > 1.0e-6) tempo.store (lb.tempo);
            if (lb.startOnBar) { clock.reset(); playing.store (true); }
            else if (wasPlaying && ! lb.playing) { playing.store (false); voices->stopAll(); }
            else if (lb.playing && lb.posSteps != before) clock.pullPositionSteps (lb.posSteps, patLength());   // [polylong] tracks keep their phase
        }
        if (const int b = took (linkBeat))
        {
            if (waitDownbeat.load() && (b == 1 || linkMode.load() == 1)) { waitDownbeat.store (false); clock.reset(); playing.store (true); }
            else if (playing.load (std::memory_order_relaxed))
            {   // phase lock to the master's beat (DjLink.h BeatLock): pull in by half, snap if over two steps out
                const double pos = clock.positionSteps();
                clock.pullPositionSteps (pos + BeatLock::correction (pos, b, linkMode.load() == 2), patLength());   // [polylong]
            }
        }
        if (const int s1 = took (linkStep); s1 != 0 && playing.load (std::memory_order_relaxed) && ! waitDownbeat.load())
        {   // [clockfix] MIDI clock phase lock per 16th: where the clock is now = its step + the time since that tick.
            // The playhead is STEERED (runs up to 4 % faster / slower until it has made up half the error), never
            // moved: a jump across a step boundary skipped that step or played it twice (unit 2026-12-14: "we skipped
            // some beats"). An error over half a step is not a drift (a start / a jump): it snaps (10 % steering of a
            // one-step start error was an audible ramp, unit 2026-12-14).
            const double since = juce::jlimit (0.0, 0.05, midi::monoNow() + blockLead - linkStepT.load());   // [buffer128]
            const double pos = clock.positionSteps();
            double err = (s1 - 1) + since * runTempo() / 15.0 - std::fmod (pos, 16.0);
            while (err > 8.0) err -= 16.0;
            while (err < -8.0) err += 16.0;
            if (const int k = startErrN.load(); k < 16) { startErr[k].store ((float) err); startErrN.store (k + 1); }   // [clockfix] diag
            if (std::abs (err) > 0.5) { clock.pullPositionSteps (pos + err, patLength()); phaseOwe = 0.0; lockSnaps.fetch_add (1); lastSnapSteps.store ((float) err); }
            else phaseOwe = 0.5 * err;
        }
        auto* const ml = midiLink.load();                                    // [midi] clock/transport out, MIDI-in notes
        routeSnapshot (ml);                                                  // [multitrack] NOTES TO routes of this block
        if (ringNow) ringSet (ringGate (muteMask.load (std::memory_order_relaxed), soloMask.load (std::memory_order_relaxed)));   // [ringout] before the pads: a hand hit from here on is the player's
        ringSil0 = ringSil1 = ringSil; ringAt = -1;
        mfxBegin (n, ml);                                                    // [midifx] chains: new params, countdowns, live notes
        const double monoBlk0 = monoPos.load (std::memory_order_relaxed);    // [quantfx3] where this block starts
        const double monoBlk1 = monoBlk0 + (playing.load (std::memory_order_relaxed) ? n * juce::jmax (20.0, runTempo()) / (44100.0 * 15.0) : 0.0);
        for (int t = 0; t < 16; ++t)                                               // [voice] pads: hit / release
        {
            if (skipStep[t].load (std::memory_order_relaxed) < 0 && ! padPending[t].load (std::memory_order_relaxed)
                && ! padRelease[t].load (std::memory_order_relaxed) && ! padCut[t].load (std::memory_order_relaxed)) continue;   // [optaudio] nothing for this pad
            if (int st = skipStep[t].load (std::memory_order_relaxed); st >= 0 && monoBlk0 > skipMono[t].load() + 1.5)
                skipStep[t].compare_exchange_strong (st, -1);                      // [quantfx3] its pass is over
            if (padPending[t].load (std::memory_order_acquire))                    // [quantfx3] a live-quantized hit waits
                if (const double due = padDue[t].load(); due >= 0.0)
                {
                    if (! playing.load (std::memory_order_relaxed)) { padPending[t].store (false); padSlice[t].store (-1); padCents[t].store (INT_MIN); padRelease[t].store (false); continue; }   // stock: STOP drops it
                    if (due >= monoBlk1 && due < monoBlk0 + 8.0) continue;         // not in this block yet (its release waits too;
                }                                                                  // a position jump of over 8 steps: now)
            const bool hitNow = padPending[t].exchange (false);
            if (hitNow && voices->bus.muted (t)) { padSlice[t].store (-1); padCents[t].store (INT_MIN); }   // [mod] LFO MUTE blocks live hits
            else if (hitNow)
            {
                vc::StepOverrides o;
                o.velocity = juce::jlimit (1, 127, (int) std::lround (padVelocity[t].load() * 127.0f));
                o.slice = padSlice[t].exchange (-1);
                if (const int c = padCents[t].exchange (INT_MIN); c != INT_MIN) o.pitchCent = voices->params[t].pitchCent + c;   // [pads]
                noteOn (t, &o);
            }
            if (padRelease[t].exchange (false)) noteOff (t);
            if (padCut[t].exchange (false))                                        // [pads audit] [plugintrack]
            {
                voices->cutTrack (t);
                if (auto* pp = ptr (plugInst[t])) { pp->chokeAll(); ownClear (t); }
                else if (rtNow[t] >= 0) instReleaseSrc (t, rtA[t], 0, true);     // [multitrack] a part: its notes only
            }
        }
        if (ml != nullptr)
        {
            ml->out.blockBegin ((blockStamp >= 0.0 ? blockStamp : midi::monoNow()) + blockLead, n, 44100.0, 44100.0 * 60.0 / juce::jmax (20.0, runTempo()) / 4.0);   // [pads]
            midi::InEvent me;
            if (const uint32_t br = ml->cfg.bendReset.load (std::memory_order_relaxed); br != bendResetSeen)   // [midiincc]
            { bendResetSeen = br; for (auto& b : voices->bus.bendCent) b = 0.0f; }
            if (! ml->cfg.in[2].load (std::memory_order_relaxed)) voices->bus.clearMidiPressure();   // [leanings] NOTE/CC off: no key left
            while (ml->toEngine.pop (me))                                           // [voice] MIDI-in notes -> voices
            {
                if (me.track >= 16) continue;
                if (me.type == midi::InPressure)                                    // [leanings] MIDI IN pressure -> the track's
                {                                                                   // aftertouch (sample / THRU / plug-in tracks,
                    if (! ml->tracks[me.track].isMidi.load()) voices->bus.setMidiPressure (me.track, me.velocity / 127.0f);   // as pads)
                    if (plugTrack (ml, me.track)) if (auto* pp = ptr (plugInst[me.track])) pp->pressure (me.velocity / 127.0, routeInto[me.track] != 0 ? pluginChannel (me.track) : -1);   // [plugnotes] ([multitrack] parts: A's channel)
                    if (rtNow[me.track] >= 0 && rtA[me.track] >= 0)                 // [multitrack] a part: on its channel
                        if (auto* pp = ptr (plugInst[rtA[me.track]])) pp->pressure (me.velocity / 127.0, rtNow[me.track] & 15);
                    continue;
                }
                if (me.type == midi::InPitchBend && me.note == 2)                   // [multitrack] a part's pitch bend (raw)
                {
                    if (rtNow[me.track] >= 0 && rtA[me.track] >= 0)
                        if (auto* pp = ptr (plugInst[rtA[me.track]])) pp->bend ((uint16_t) me.cents, rtNow[me.track] & 15);
                    continue;
                }
                if (ml->tracks[me.track].playsNotes() && (me.type == midi::InNoteOn || me.type == midi::InNoteOff || me.type == midi::InAllOff))
                {   // [midifx] MidiHub sends a MIDI track's notes here only while its MIDI FX are on
                    mfxMidiIn (ml, me);
                    continue;
                }
                if (pluginMask.load (std::memory_order_relaxed) >> me.track & 1u)                             // [plugintrack] the note as it came
                {                                                                   // (track-trigger notes 0..15 = key 60)
                    const int key = me.note >= 16 && me.note < 128 ? me.note : 60;
                    auto* pp = ptr (plugInst[me.track]);
                    if (me.type == midi::InNoteOn) { if (! hold[me.track].load()) { vc::StepOverrides o; o.velocity = juce::jlimit (1, 127, (int) me.velocity);
                        const int k = gk.note (me.track, key, gkOff); gkPlugIn[me.track][key] = (uint8_t) (k + 1); pluginNoteOn (me.track, &o, k, true); } }   // [globalkey] the off ends k
                    else if (me.type == midi::InNoteOff) { const int k = gkPlugIn[me.track][key] != 0 ? gkPlugIn[me.track][key] - 1 : key; gkPlugIn[me.track][key] = 0; if (pp != nullptr) pp->noteOff (k, 0, pluginChannel (me.track)); }
                    else if (me.type == midi::InAllOff) { if (pp != nullptr) pp->chokeAll(); }
                    else if (me.type == midi::InPitchBend) voices->bus.bendCent[me.track] = (float) me.cents;   // [handbend] plugBend / setHandBend pass it on
                    continue;
                }
                if (me.type == midi::InNoteOn)
                {
                    vc::StepOverrides o;
                    o.velocity = juce::jlimit (1, 127, (int) me.velocity);
                    if (const int c = midi::inPitchCents (me.cents, (int) voices->params[me.track].stretch); c != 0) o.pitchCent = voices->params[me.track].pitchCent + c;
                    noteOn (me.track, &o);
                }
                else if (me.type == midi::InNoteOff) noteOff (me.track);             // Gate tracks release
                else if (me.type == midi::InAllOff) voices->stopTrack (me.track);
                else if (me.type == midi::InPitchBend) voices->bus.bendCent[me.track] = (float) me.cents;   // [midiincc] live, every voice of the track
                // [midiincc] InCc goes to the UI thread (MidiHub -> MidiInControl), never here. InPressure: above ([leanings];
                // stock 1.60 ignores channel / poly pressure)
            }
        }

        if (const uint32_t lt = took (lfoLive); lt != 0)   // [lfofix] live notes (UI / MIDI-in
            for (int t = 0; t < 16; ++t)                                            // threads: MidiHub::lfoHit) on note tracks:
                if ((lt >> t & 1u) && ml != nullptr && (ml->tracks[t].playsNotes() || routedSrc (t)))   // a FULL trigger at the block
                    voices->lfoTrigger (t, 0xf);                                    // start (sample tracks: their voice's noteOn)
        audio_stage (0);                                                           // [unitfix] prep: params, handoffs, pads, MIDI in
        profTracks = audio_profile_tracks() != 0;
        // [sequencer] the steps of this block, placed by time (grid + swing + offset, retriggers), then the voices
        // rendered between them
        int ne = 0;
        const double spbNow = 44100.0 * 60.0 / juce::jmax (20.0, runTempo());     // [pads] NUDGE bend
        if (playing.load (std::memory_order_relaxed) && ! wasRunning) clock.markPass();                     // [pads] probability: first pass
        if (playing.load (std::memory_order_relaxed) && ! wasRunning) plugBeats = clock.positionSteps() / 4.0;    // [plugintrack] song position from the start point
        plugBlockBeats = plugBeats;
        plugBeatsPerFrame = runTempo() / 60.0 / 44100.0;
        if (wasRunning && ! playing.load (std::memory_order_relaxed)) voices->bus.clearMidiPressure();     // [leanings] any transport stop (Link, follow STOP)
        wasRunning = playing.load (std::memory_order_relaxed);
        double metroP0 = -1.0;                                                     // [system] metronome
        pmAt = -1; pmPreAt = -1; pmPreBits = 0;                                    // [patmute]
        hoAt = -1; hoPreAt = -1; hoPreBits = 0; hoNow = nullptr;                   // [scenecut]
        int gkAdopt = -1, gkBar = -1;                                              // [globalkey] hand-over / first bar line
        if (playing.load (std::memory_order_relaxed))
        {
            double spb = spbNow;
            if (phaseOwe != 0.0)
            {   // [clockfix] steer: this block covers its steps plus part of what the phase lock owes (max +-10 %)
                const double blockSteps = n * 4.0 / spbNow;
                const double extra = juce::jlimit (-0.04 * blockSteps, 0.04 * blockSteps, phaseOwe);   // max 4 %: inaudible
                phaseOwe -= extra;
                if (std::abs (phaseOwe) < 1.0e-6) phaseOwe = 0.0;
                spb = spbNow * blockSteps / (blockSteps + extra);
            }
            const seq::PatternSnap* before = cur;
            bool adopted = false;
            const double p0 = clock.positionSteps();
            metroP0 = p0;                                                          // [system]
            { const int pq = launchBar.load (std::memory_order_relaxed) ? 1 : chainActive.load (std::memory_order_relaxed) ? 2 : patternQuant.load (std::memory_order_relaxed); clock.quantUnitBeats = pq == 0 ? 0.25 : pq == 1 ? 4.0 : 0.0; }   // [system]
            if (next != nullptr && cur != nullptr && ! next->stopMark)            // [scenecut] the coming scene's changed
                if (const auto* h = handoverOf (next); h != nullptr && h->cut != 0)   // tracks fade out just before it
                {
                    const double d = clock.framesToHandover (cur, next, spb);
                    if (d >= 0.0 && d - kHoFade < n) { hoPreAt = juce::jmax (0, (int) std::ceil (d - kHoFade)); hoPreBits = h->cut; }
                }
            if (next != nullptr && cur != nullptr && ! next->stopMark && pmOn.load (std::memory_order_relaxed)
                && next->scene * 64 + next->pattern != pmKey && next->scene * 64 + next->pattern < 4096)
            {
                const uint64_t e = pmTab[next->scene * 64 + next->pattern].load (std::memory_order_relaxed);
                const uint32_t mu = muteMask.load (std::memory_order_relaxed), so = soloMask.load (std::memory_order_relaxed);
                const uint32_t mu1 = ((uint32_t) e & kPmSaved) != 0 ? (uint32_t) e & 0xffffu : mu;          // [patsolo]
                const uint32_t so1 = ((uint32_t) (e >> 32) & kPmSaved) != 0 ? (uint32_t) (e >> 32) & 0xffffu : so;
                const uint32_t newly = audibleMask (mu, so) & ~audibleMask (mu1, so1);   // newly inaudible tracks ([multitrack])
                const double d = clock.framesToHandover (cur, next, spb);
                if (newly != 0 && d >= 0.0 && d - kPmFade < n) { pmPreAt = juce::jmax (0, (int) std::ceil (d - kPmFade)); pmPreBits = newly; }
            }
            if (mfxRun != 0 || mfxShifted != 0) mfxClockShift();                // [midifx] SHIFT earlier: the steps' look-ahead
            { const auto& st = voices->bus.stripNow(); clock.stripRetrig (st.on ? st.track : -1, st.retrigCnt, st.retrigSpd); }   // [striprows]
            ne = clock.advance (n, spb, swing.load (std::memory_order_relaxed), cur, next, adopted, events);
            if (startCatchUp > 0.0) { phaseOwe += startCatchUp; startCatchUp = 0.0; }   // [clockfix] START: made up by steering
            passes.store (clock.loopCount());                                      // [songx] follow actions count passes
            if (clock.takeStopHit()) { playing.store (false); followStop.store (true); }   // [songx] follow STOP: at the pass end
            if (ml != nullptr)
            {   // [midi] step boundaries inside this block (clock out: 6 ticks per step, START / SPP + CONTINUE)
                const double sps = spb / 4.0;
                const int len = juce::jmax (1, patLength());
                // boundaries in [p0, p0 + n/sps): consecutive blocks partition time, none is skipped; a boundary seen
                // twice through rounding (or a Link / beat-lock pull-back) is ignored by OutCore (same step again)
                for (double k = std::ceil (p0 - 1e-6); (k - p0) * sps < n; k += 1.0)
                    ml->out.stepAt (juce::jmax (0, (int) ((k - p0) * sps)), (int) std::fmod (k, (double) len));
            }
            if (adopted) { retiredLater = before; playingKey.store (cur->scene * 64 + cur->pattern); adoptions.fetch_add (1); }
            if (adopted && ! cur->stopMark) gkAdopt = juce::jlimit (0, n, clock.adoptAt >= 0 ? clock.adoptAt : 0);   // [globalkey] its key from here
            {   // [globalkey] the first bar line of the playing pattern in this block (bar = 16 steps from its start)
                const double sps = spb / 4.0;
                const int len = juce::jmax (1, patLength());
                for (double k = std::ceil (p0 - 1e-6); (k - p0) * sps < n && gkBar < 0; k += 1.0)
                {
                    const long ks = (long) std::llround (k) % len;
                    if (ks % 16 == 0) gkBar = juce::jlimit (0, n - 1, (int) ((k - p0) * sps));
                }
            }
            if (adopted && ! cur->stopMark)                                       // [scenecut] the hand-over frame
            {
                if ((hoNow = handoverOf (cur)) != nullptr) hoAt = juce::jlimit (0, n, clock.adoptAt >= 0 ? clock.adoptAt : 0);
                // the scene's / section's own BPM from here (the next block's steps); with Ableton Link the session
                // owns the tempo: the UI requests it there as before (Main onSceneTempo, SongPlayer setTempo)
                if (cur->tempoAt > 0.0 && ableton.load() == nullptr) tempo.store (juce::jlimit (20.0, 300.0, cur->tempoAt));
            }
            if (adopted && clock.adoptAt >= 0 && ! cur->stopMark)                 // [patmute] the hand-over's mutes
                if (const int64_t m = pmHandOver (cur->scene * 64 + cur->pattern); m >= 0)
                {
                    if ((uint32_t) m == (muteMask.load (std::memory_order_relaxed) | soloMask.load (std::memory_order_relaxed) << 16) && pmPre == 0 && pmPreAt < 0) pmGen.fetch_add (1);   // same: no split
                    else { pmAt = juce::jlimit (0, n, clock.adoptAt); pmMask = (uint32_t) m; if (ringNow) { ringAt = pmAt; ringSil1 = ringGate (pmMask & 0xffffu, pmMask >> 16); } }   // [ringout]
                }
            displayStep.store ((int) std::floor (clock.positionSteps() + 1e-9));
            posSteps.store (clock.positionSteps());
            tapLen.store (patLength(), std::memory_order_relaxed);              // [qrec]
            monoPos.store (clock.positionSteps() + (double) clock.loopCount() * juce::jmax (1, patLength()));   // [quantfx3]
            trackPhase.store (clock.phaseBeats());                                 // [polylong] per-track playheads (UI)
        }
        audio_stage (1);                                                           // [unitfix] seq: the clock + step events
        {   // [lofidust] LO-FI's DUST runs with the transport on every track that makes audio (never a MIDI track)
            const bool pl = playing.load (std::memory_order_relaxed);
            fx->transport (pl ? ~(mfxMidiMask (ml) & ~pluginMask.load (std::memory_order_relaxed)) & ~ringSil & 0xffffu : 0u);   // [ringout] a muted track's texture ends as at STOP
            mixBus->transport (pl);
        }
        {   // [locks] LATCH locks end when the transport stops / starts or another pattern plays (docs/STEP_LOCKS.md)
            const int key = playingKey.load(); const bool pl = playing.load (std::memory_order_relaxed);
            if (key != latchKey || pl != latchPlaying)
            {
                latchKey = key; latchPlaying = pl;
                fx->clearLatches();
                if (ml != nullptr) ml->out.mixUnlock();                            // [midimixer] MIDI MIXER locks too
                for (int t = 0; t < 16; ++t)
                {
                    if (latchVol[t] || latchPan[t]) { latchVol[t] = latchPan[t] = false; voices->restoreUnlocked (t, false, false); }
                    if (! pl && plugTrack (ml, t) && voices->mixLocked (t)) voices->mixUnlock (t);   // [homemix]
                }
            }
        }
        motionPlay.block (playingKey.load(), cur, clock.phaseBeats(), playing.load (std::memory_order_relaxed), n, motionOut);   // [motionrec] lanes -> values
        gk.begin (gkShared, cur != nullptr ? cur->scene : 0, cur != nullptr ? cur->pattern : 0, gkAdopt, playing.load (std::memory_order_relaxed), gkBar);   // [globalkey]
        gkHanded = gkAdopt >= 0;
        gkSplitAt = gk.switched() && gk.switchAt < n && (pluginMask.load (std::memory_order_relaxed) & gk.masks & ~gkOwnMask.load (std::memory_order_relaxed) & 0xffffu) != 0 ? gk.switchAt : -1;
        if (gk.on && gk.written.on()) mfxHost->ctxKey (gk.written.root, gk.written.minor);   // [globalkey] chains: the WRITTEN key
        mfxRunBlock (ml, ne, spbNow);                                               // [midifx] steps + live notes -> chains
        armKeep();                                                                  // [eucsq] a pattern / setting without it: at rest
        int armedTo = 0;                                                            // [eucsq] chain hits armed so far
        int done = 0;
        blockAt = 0;                                                                // [mixout]
        // [rlevel] stock (emulator 1.60): a hit WITHOUT a VOLUME / PAN lock sends the track back to its own value from
        // the START of the audio block holding the step; a lock takes effect at the step's sample. Only a hit that
        // surely plays (a PROBABILITY / LFO PROB-MUTE step may not: its restore waits for its noteOn)
        for (int i = 0; i < ne; ++i)
            if (! seq::stepNoteless (events[i].params->flags) && ! events[i].retrig && ! ringShut (events[i]))   // [testerfix] HALF / PARAM: no hit [ringout] nor a muted step
            {   // [locks] a VOLUME / PAN lock in LATCH mode: later unlocked hits keep it (its next lock decides again)
                const auto& ev = events[i]; const int t = ev.track & 15;
                const bool vl = ev.params->lock[0xd] != seq::kNoLock, pl = ev.params->lock[0xe] != seq::kNoLock;
                if (vl) { latchVol[t] = seq::lockModeOf (ev.params->modeBits, 16) == seq::kModeLatch; latchVolV[t] = juce::jlimit (0, 127, (int) ev.params->lock[0xd]); }
                if (pl) { latchPan[t] = seq::lockModeOf (ev.params->modeBits, 17) == seq::kModeLatch; latchPanV[t] = juce::jlimit (-64, 64, (int) ev.params->lock[0xe]); }
                voices->restoreUnlocked (ev.track, vl || latchVol[t], pl || latchPan[t], ev.probPct);
            }
        if (pmPreAt < 0 && pmAt < 0) pmPre = 0;                                    // [patmute] no switch coming: no fade
        for (int i = 0; i <= ne; ++i)
        {
            const int at = i < ne ? juce::jlimit (0, n, events[i].sampleOffset) : n;
            if (mfxNo < mfxN)                                                      // [midifx] chain outputs up to here
            {                                                                      // (MIDI: no mix split needed)
                while (mfxNo < mfxN && mfxHost->merged_()[mfxNo].off <= at)
                {
                    if (i < ne && armedTo <= i && mfxHost->merged_()[mfxNo].off >= at)   // [eucsq] the squeeze of the steps
                        for (armedTo = i; armedTo < ne && juce::jlimit (0, n, events[armedTo].sampleOffset) == at; ++armedTo)   // at this frame
                            if (events[armedTo].move != nullptr && mfxFired[armedTo] && ! events[armedTo].retrig)   // before the chain's notes
                            {
                                if (at > done) { mix (L + done, R + done, at - done); done = at; }
                                armStep (ml, events[armedTo], at);
                            }
                    const auto& me = mfxHost->merged_()[mfxNo++];
                    if ((plugTrack (ml, me.track & 15) || routedSrc (me.track & 15)) && me.off > done)   // [plugnotes] a plug-in hears it from its sample
                    { mix (L + done, R + done, me.off - done); done = me.off; }
                    mfxDispatch (ml, me);
                }
            }
            if (hoPreAt >= 0 && hoPreAt <= at)                                     // [scenecut] the changed tracks fade out
            {                                                                      // (their old settings, the short choke fade)
                if (hoPreAt > done) { mix (L + done, R + done, hoPreAt - done); done = hoPreAt; }
                for (int t = 0; t < 16; ++t) if (hoPreBits >> t & 1u) voices->closeTrack (t);
                hoPreAt = -1;
            }
            if (hoAt >= 0 && (hoAt < at || (hoAt == at && (i == ne || events[i].fresh))))   // [scenecut] the new scene's
            {                                                                      // settings, before its first steps
                if (hoAt > done) { mix (L + done, R + done, hoAt - done); done = hoAt; }
                applyHandover();
                hoAt = -1;
            }
            if (pmPreAt >= 0 && pmPreAt <= at)                                     // [patmute] split where the mutes change
            {
                if (pmPreAt > done) { mix (L + done, R + done, pmPreAt - done); done = pmPreAt; }
                pmPre |= pmPreBits; pmPreAt = -1;
            }
            if (gkSplitAt >= 0 && gkSplitAt <= at)                                // [globalkey] the key changes here: a
            {                                                                      // following generator / plug-in gets it
                if (gkSplitAt > done) { mix (L + done, R + done, gkSplitAt - done); done = gkSplitAt; }   // at this frame
                gkSplitAt = -1;
            }
            if (pmAt >= 0 && (pmAt < at || (pmAt == at && (i == ne || events[i].fresh))))
            {
                if (pmAt > done) { mix (L + done, R + done, pmAt - done); done = pmAt; }
                pmApply (pmMask); pmAt = -1;
                if (ringNow) ringSet (ringSil1);                                   // [ringout]
            }
            if (at > done) { mix (L + done, R + done, at - done); done = at; }
            if (i < ne)
            {
                const auto& ev = events[i];
                const bool shut = ringShut (ev);                                  // [ringout] a muted track's step
                if (shut && seq::stepNoteless (ev.params->flags)) continue;
                if (seq::stepNoteless (ev.params->flags))                         // [tidy3] PARAM [testerfix] + HALF: no trigger
                {
                    // any word 2) and a MIDI track's CC ids (0x80.., +0x204 / +0x244). The playing voice keeps playing.
                    // 0x4 is clear) and HALF's bit 0x1 re-arms an envelope softly when a track setting (+0x46) is on.
                    if (ev.move != nullptr) armStep (ml, ev, at);                  // [eucsq] (an own lock on it only)
                    fx->stepLocks (ev.track, ev.params->fxLane, ev.params->modeBits);
                    const int lt = ev.track & 15;
                    voices->lfoTrigger (lt, ev.params->flags);                     // [lfofix] TRIGGER ON FULL & HALF: a HALF step
                    voices->latchHit (lt, ev.params->lock[0xd] != seq::kNoLock ? juce::jlimit (0, 127, (int) ev.params->lock[0xd]) : -1,
                                      ev.params->lock[0xe] != seq::kNoLock ? juce::jlimit (-64, 64, (int) ev.params->lock[0xe]) : INT_MIN);
                    if (ml != nullptr && ! plugTrack (ml, lt) && ml->tracks[lt].isMidi.load() && notesPass (lt, muteMask.load (std::memory_order_relaxed), soloMask.load (std::memory_order_relaxed)))
                        ml->out.stepLocks (at, ev.track, ev.params->lock, seq::kNoLock, ev.params->fxLane);   // [midiguides] CC / NRPN locks
                    continue;
                }
                if (int st = skipStep[ev.track & 15].load (std::memory_order_relaxed); st >= 0 && ! ev.retrig && ev.step == st   // [quantfx3] a
                    && std::fabs (monoBlk0 + at * runTempo() / (44100.0 * 15.0) - skipMono[ev.track & 15].load()) < 1.5)       // live hit REC'd
                { skipStep[ev.track & 15].compare_exchange_strong (st, -1); ++liveSkipCount; continue; }                   // here: no 2nd sound
                // [mod] LFO PROBABILITY / MUTE + [merge] the step's own percentage (pads) in one roll; a retrig hit
                // needs its step to have fired, then passes the LFO gate again (1.63: every voice fire is gated)
                const bool viaFx = (mfxRun >> (ev.track & 15) & 1u) != 0 && ! mfxDry (ev);   // [midifx] rolled in mfxRunBlock [freeze] dry
                // [plugnotes] a PLUGIN track: an old step (no note data, no MIDI FX) plays as it always did (start ->
                // pluginNoteOn: key 60 + PITCH); a note step plays its notes below; with MIDI FX the chain has them
                const bool plugT = plugTrack (ml, ev.track & 15);
                const bool plugNew = plugT && (viaFx || (ev.params->plugNote & 1u));
                const bool fire = viaFx ? mfxFired[i] : (ev.retrig ? stepFired[ev.track] : true) && voices->bus.stepGate (ev.track, ev.retrig ? 100 : ev.probPct);
                if (! ev.retrig && ! viaFx) stepFired[ev.track] = fire;
                if (! fire) continue;
                if (shut)                                                          // [ringout] nothing starts, no lock, no LFO restart; its
                {                                                                  // retrigs neither (un-muting waits for the next step)
                    const int st = ev.track & 15;
                    if (! viaFx) stepFired[st] = false;
                    if ((sampleMask.load (std::memory_order_relaxed) >> st & 1u) != 0 || plugT) hitMask.fetch_or (1u << st, std::memory_order_relaxed);   // MUTE mode's dim pad flash, as stock
                    continue;
                }
                if (ev.move != nullptr) armStep (ml, ev, at);                      // [eucsq] the arm is there before the stick lands
                // every track type; sample tracks restart in their voice's noteOn). Muted steps fire too (as a muted sample
                // track's voice starts); a PROBABILITY / condition skip does not (no trigger reached the LFO). With MIDI FX:
                // the step (the chain's input), not the notes the chain makes (stock has no MIDI FX). UNVERIFIED stock: mute.
                if (ml != nullptr && (ml->tracks[ev.track & 15].playsNotes() || routedSrc (ev.track & 15))) voices->lfoTrigger (ev.track & 15, ev.params->flags);
                if (plugT && ! ev.retrig && ev.step >= 0) applyInstLocks (ev.track & 15, ev.step);   // [instruments] STEP locks
                // Gate tracks: the note stays down one step (UNVERIFIED: stock's step gate length); [gatehold] a step with
                // a HOLD lock (stock writes the time a REC'd Gate pad was held there) plays its HOLD instead
                if (! plugNew) { gkOff = gkAtOf (ev, at); start (ev.track, ev.params->velocity, ev.params, ev.params->lock[6] != seq::kNoLock ? (int64_t) -1 : (int64_t) (spbNow / 4.0)); gkOff = kGkLater; if (plugT && ev.params->lock[6] != seq::kNoLock) plugHoldStep |= 1u << (ev.track & 15); }   // [globalkey] the step's frame
                else if (! viaFx && ! hold[ev.track & 15].load())                  // [plugnotes] a note step -> the plug-in
                {
                    uint8_t pn[4], pc[4]; int pv = 100; int64_t plen = 0; double pv01 = 1.0;
                    const int pk = plugStepNotes (ml, ev.track & 15, *ev.params, spbNow, pn, pv, plen, &pv01, pc);
                    for (int j = 0; j < pk; ++j) plugNoteOutF (ev.track & 15, gk.note (ev.track & 15, pn[j], gkAtOf (ev, at)), pv01, plen, at, pc[j]);   // [plugnotes] channel + velocity kept [globalkey]
                    uint32_t packed = 0; for (int j = 0; j < pk; ++j) packed |= (uint32_t) pn[j] << (8 * j);
                    midiNotes[ev.track & 15].store (packed);
                }
                else if (viaFx) hitMask.fetch_or (1u << (ev.track & 15), std::memory_order_relaxed);
                {   // [locks] LATCH VOLUME / PAN: a hit without its own lock keeps the latched value
                    const int lt = ev.track & 15;
                    // [homemix] a PLUGIN / INSTRUMENT track has no voice that would apply the step's own lock: here
                    const bool vl = ev.params->lock[0xd] != seq::kNoLock, pl = ev.params->lock[0xe] != seq::kNoLock, pt = plugTrack (ml, lt);
                    voices->latchHit (lt, vl ? (pt ? juce::jlimit (0, 127, (int) ev.params->lock[0xd]) : -1) : latchVol[lt] ? latchVolV[lt] : -1,
                                      pl ? (pt ? juce::jlimit (-64, 64, (int) ev.params->lock[0xe]) : INT_MIN) : latchPan[lt] ? latchPanV[lt] : INT_MIN);
                    if (pt) voices->hitSendLock (lt, ev.params->lock[0xf] != seq::kNoLock ? juce::jlimit (0, 127, (int) ev.params->lock[0xf]) : -1);
                }
                fx->stepLocks (ev.track, ev.params->fxLane, ev.params->modeBits);   // [fxframe] FX1/FX2 step locks ([locks] + end modes)
                const uint32_t mu = muteMask.load (std::memory_order_relaxed), so = soloMask.load (std::memory_order_relaxed);
                const bool audible = ringNow || notesPass (ev.track & 15, mu, so); // [ringout] (shut above) [multitrack] (a part: its PLUGIN track's SOLO)
                if (ml != nullptr && audible && ! plugT && routedSrc (ev.track & 15))  // [multitrack] NOTES TO: into the plug-in
                {
                    const int bt = ev.track & 15;
                    if (viaFx) { hitMask.fetch_or (1u << bt, std::memory_order_relaxed); continue; }   // the chain has them
                    const int32_t lv = ev.params->lock[4];
                    uint8_t nn[4]; int nk = 0, nlen = 0;
                    if (! ml->out.stepNotes (bt, ev.params->lock, seq::kNoLock, nn, nk, nlen))
                    {
                        if (! ml->out.trackNoteList (bt, nn, nk)) nk = 0;
                        nlen = ml->tracks[bt].lengthQ.load();
                    }
                    const int vel = lv == seq::kNoLock ? ml->tracks[bt].velocity.load() : juce::jlimit (1, 127, (int) lv);
                    const int64_t len = (int64_t) juce::jmax (1.0, juce::jmax (1, nlen) * 0.25 * spbNow / 4.0);
                    if (rtA[bt] < 0) routeDrops.fetch_add ((uint32_t) nk, std::memory_order_relaxed);   // dead: nowhere, never DIN
                    else if (! hold[bt].load()) for (int j = 0; j < nk; ++j) plugNoteOut (bt, gk.note (bt, nn[j], gkAtOf (ev, at)), vel, len, at, srcChannel (bt));   // [globalkey]
                    uint32_t packed = 0; for (int j = 0; j < nk; ++j) packed |= (uint32_t) nn[j] << (8 * j);
                    midiNotes[bt].store (packed);
                    hitMask.fetch_or (1u << bt, std::memory_order_relaxed);
                }
                else if (ml != nullptr && audible && ! plugT)                       // [midi] MIDI track: its note(s) out
                {                                                                   // (not while muted / soloed out)
                    ml->out.stepLocks (at, ev.track, ev.params->lock, seq::kNoLock, ev.params->fxLane);  // [midiguides] CC / NRPN locks, before the note ([midicc34] + CC3 / CC4 lanes)
                    ml->out.mixStep (at, ev.track, ev.params->mixLock, ev.params->mixLatch);   // [midimixer] MIXER locks at the step
                    const int32_t lv = ev.params->lock[4];                          // step velocity lock, else the track's
                    {   // [modmidi] the MOD rows' VELOCITY / RANDOM / ENV of a MIDI track: this step's note
                        const auto& tq = ml->tracks[ev.track];
                        voices->bus.midiNote (ev.track, lv == seq::kNoLock ? tq.velocity.load() : juce::jlimit (1, 127, (int) lv),
                                              (int64_t) (juce::jmax (1, (int) tq.lengthQ.load()) * 0.25 * spbNow / 4.0));
                    }
                    uint8_t nn[4]; int nk = 0, nlen = 0;                            // [integrate] NOTE dock locks
                    if (viaFx) { hitMask.fetch_or (1u << ev.track, std::memory_order_relaxed); continue; }   // [midifx] notes: the chain
                    if (ml->out.stepNotes (ev.track, ev.params->lock, seq::kNoLock, nn, nk, nlen))
                    {
                        const auto& tk = ml->tracks[ev.track];
                        uint8_t kn[4]; for (int j = 0; j < nk && j < 4; ++j) kn[j] = (uint8_t) gk.note (ev.track & 15, nn[j], gkAtOf (ev, at));   // [globalkey] (they end themselves)
                        ml->out.noteAt (at, ml->cfg.chOut[ev.track].load(), kn, nk, lv == seq::kNoLock ? tk.velocity.load() : juce::jlimit (1, 127, (int) lv), nlen, ev.track);   // [midimixer] + track
                        uint32_t packed = 0; for (int j = 0; j < nk; ++j) packed |= (uint32_t) nn[j] << (8 * j);
                        midiNotes[ev.track].store (packed);
                    }
                    else
                    {
                        if (gk.follows (ev.track & 15, gkAtOf (ev, at)) && ml->out.trackNoteList (ev.track, nn, nk))   // [globalkey] as trackStepAt,
                        {                                                                              // through the stage
                            for (int j = 0; j < nk && j < 4; ++j) nn[j] = (uint8_t) gk.note (ev.track & 15, nn[j], gkAtOf (ev, at));
                            ml->out.noteAt (at, ml->cfg.chOut[ev.track].load(), nn, nk, lv == seq::kNoLock ? ml->tracks[ev.track].velocity.load() : juce::jlimit (1, 127, (int) lv), ml->tracks[ev.track].lengthQ.load(), ev.track);
                        }
                        else ml->out.trackStepAt (at, ev.track, lv == seq::kNoLock ? -1 : juce::jlimit (1, 127, (int) lv));
                        midiNotes[ev.track].store (0);
                    }
                    hitMask.fetch_or (1u << ev.track, std::memory_order_relaxed);
                }
            }
        }
        if (retiredLater != nullptr) { retire (retiredLater); retiredLater = nullptr; }   // events above pointed into it
        if (pluginMask.load (std::memory_order_relaxed) != 0) plugOutBlock (ml, n, metroP0, monoBlk0);   // [plugnotes] CAPTURE / NOTE THRU
        audio_stage (2);                                                           // [unitfix] mix: voices, FX, bus (+ note starts)
        // [mixout] master volume + limiter now run per piece in mixBus->finish (mixPiece)
        metroBlock (L, R, n, metroP0, spbNow / 4.0);                 // [system] metronome / COUNT IN clicks
        mixPreview (L, R, n);                                        // [project] BROWSE preview, after master
        if (auto* xs = extraSource.load (std::memory_order_acquire))                       // [chop]
        {
            if (xs->followsPreviewMonitor() && previewPhones.load (std::memory_order_relaxed))   // [filesroot] FILES preview,
            {                                                                                // MONITOR = Headphones: PHONES only
                const int m = juce::jmin (n, mix::kMaxBlock);
                if (! pvPhPiece) { std::fill (pvPhL, pvPhL + m, 0.0f); std::fill (pvPhR, pvPhR + m, 0.0f); }
                xs->render (pvPhL, pvPhR, m); pvPhonesN = m;
            }
            else xs->render (L, R, n);
        }
        killApply (L, R, n, 0);                                                     // [stopkill] MAIN (+ metronome, previews)
        const bool midiTick = ml != nullptr && ((midiModFrames += n) >= 256 ? (midiModFrames -= 256, true) : false);   // [lowlat] every 256 frames (4 blocks of 64)
        if (midiTick) xyOutTick (ml);                                                // [xyout] the XY pad -> its CCs (~5.8 ms tick)
        if (midiTick) ml->out.modTickBegin (256.0 / 44100.0);                       // [modmidi] the DIN budget of this tick
        if (midiTick) ++modRot;
        if (midiTick)                                                                // [midiguides] LFO / ENV -> MIDI slots,
            for (int k = 0; k < 16; ++k)
            {
                const int t = (k + modRot) & 15;                                     // [modmidi] rotating: no track starves
                static const float kNoMod[midi::kSlots] {};
                const bool muted = (ml->silent.load (std::memory_order_relaxed) >> t & 1u) != 0    // [modmidi] muted: resting values
                                || ((ringSil >> t & 1u) != 0 && (ml->out.meterWord (t) >> 7 & 0xffu) == 0);   // [ringout] ... once its last note has ended
                int ms[midi::kSlots]; float mm[3] { -1.0f, -1.0f, -1.0f };      // [motionrec] lanes of a MIDI track (wire values)
                const bool mo = motionOut.n[t] > 0;
                if (mo)
                {
                    for (auto& x : ms) x = -1;
                    for (int i = 0; i < motionOut.n[t]; ++i)
                    {
                        const int d = motionOut.dest[t][i]; const float v = motionOut.v[t][i];
                        if (const int j = mod::midiSlotOf (d); j >= 0) ms[j] = juce::jmax (0, (int) std::lround (v));
                        else if (d == mod::Volume) mm[0] = v; else if (d == mod::Pan) mm[1] = v; else if (d == mod::Send) mm[2] = v;
                    }
                }
                ml->out.modSlots (t, muted ? kNoMod : voices->bus.midiAmt[t], mo ? ms : nullptr);   // every 4th block (~5.8 ms)
                ml->out.mixTick (t, voices->bus.mixAmt[t], voices->bus.mixAtV[t], voices->bus.mixAtW[t], mo ? mm : nullptr);   // [midimixer] VOLUME / PAN / SEND CCs
            }
        if (ml != nullptr) midiMuteEdges (ml, n);                                   // [midimixer]
        if (ml != nullptr) while (mfxNo < mfxN) mfxDispatch (ml, mfxHost->merged_()[mfxNo++]);   // [midifx] (none left: offsets < n)
        mfxHost->endBlock();                                                // [midifx]
        if (ml != nullptr) ml->out.blockEnd (playing.load (std::memory_order_relaxed));                // [midi]
        audio_stage (3);                                                           // [unitfix] post: metronome, preview, MIDI out
        if (playing.load (std::memory_order_relaxed)) plugBeats += n * plugBeatsPerFrame;                    // [plugintrack] monotonic while playing
        if (pluginMask.load (std::memory_order_relaxed) != 0)                                                // [plugintrack] per-block cost
            for (int t = 0; t < 16; ++t)
            {
                if (auto* p = ptr (plugInst[t])) p->endBlock();
                if (auto* p = ptr (plugFx[t])) p->endBlock();
            }
        else for (int t = 0; t < 16; ++t) if (auto* p = ptr (plugFx[t])) p->endBlock();
        plugBlocks.fetch_add (1, std::memory_order_relaxed);
    }
    // ---- [midifx] MIDI FX on MIDI / AS-1 tracks (user 2026-11-30: MIDI tracks only; mfx/Core.h is track-type agnostic)
    std::unique_ptr<mfx::Host> mfxHost { new mfx::Host() };
    mfx::MidiHeld mfxMidi;
    // ---- [globalkey] GLOBAL KEY: the stage on the outgoing notes (GlobalKey.h). gk.note() only at a note-on; each sink
    // keeps the key it sent (MidiHeld / plugHeld / OutCore / own / the tables below), so a release ends exactly that.
    gkey::Shared gkShared;
    gkey::Stage gk;
    static constexpr int kGkLater = 1 << 30;                         // a note outside the step loop: the key in force now
    int gkOff = kGkLater;                                            // the frame of the step start() is playing
    bool gkHanded = false;                                           // a hand-over switched the key in this block
    // a step of the pattern taken over in this block plays its key even when its frame is before the hand-over frame
    // (a negative OFFSET / swing pulled it early); the old pattern's steps keep the old key
    int gkAtOf (const seq::Event& ev, int at) const { return gkHanded && ev.fresh ? std::max (at, gk.switchAt) : at; }
    uint8_t gkPlugIn[16][128] {};                                    // MIDI IN straight to a plug-in: the key its on sent + 1
    uint8_t thruSent[16][128] {};                                    // NOTE THRU into a plug-in (no MIDI FX): the key sent + 1
    uint8_t capKey[16][128] {};                                      // CAPTURE: the WRITTEN key an output note-on got + 1
    int gkSplitAt = -1;                                              // the mix splits here (a following plug-in's key)
public:
    // [globalkey] GENERATORS (docs/GLOBAL_KEY.md "Generators"). A track whose plug-in makes notes of its own in a key it
    // cannot be told (its key / scale params do not map): its OUTPUT is not in the playing key, so NOTE THRU / CAPTURE key
    // those notes once downstream. UI publishes (GlobalKeyPlug.h).
    std::atomic<uint32_t> gkOwnMask { 0 };
    // a plain CLAP plug-in's KEY / SCALE parameters driven as an OVERLAY (UI maps them, the audio thread sends the values
    // at the switch frame as parameter events, restores the user's values when the overlay ends; hold = restored while
    // the project saves the plug-in's state, so the overlay is never saved)
    static constexpr int kNoKeyVal = -1000;
    struct GkPlug
    {
        std::atomic<uint32_t> armed { 0 };                           // generation of the fields below; 0 = no overlay
        std::atomic<int> keyId { -1 }, scaleId { -1 }, keyVal[12] {}, majVal { -1 }, minVal { -1 };
        std::atomic<double> baseKey { 0.0 }, baseScale { 0.0 };
        std::atomic<bool> relative { false };                        // [keylearn] no scale parameter: a minor key = its relative major's notes
        std::atomic<int> baseRoot { -1 };                            // the user's own root (pitch class), -1 = unknown
        std::atomic<bool> hold { false }, applied { false };         // applied: published by the audio thread
        // the overlay values the audio thread sent last and before (the plug-in may report the older one for a while: an
        // echo, not a user edit); resend: the UI saw a user edit on the plug-in's own screen, the overlay goes out again
        std::atomic<double> sentKey { -1e9 }, prevKey { -1e9 }, sentScale { -1e9 }, prevScale { -1e9 };
        std::atomic<bool> resend { false };
    };
    GkPlug gkPlug[16];
    bool gkSrcKeyed (int t, int at) const { return gk.follows (t, at) && ! (gkOwnMask.load (std::memory_order_relaxed) >> (t & 15) & 1u); }
private:
    struct GkRun { const plug::Instance* inst = nullptr; uint32_t gen = 0; bool applied = false; int keyId = -1, scaleId = -1; double baseKey = 0, baseScale = 0; double lastKey = -1e9, lastScale = -1e9; };
    GkRun gkRun[16];
    e16_key gkE16Key (int t, int at) const
    {
        e16_key k {}; k.struct_size = sizeof k;
        const auto K = gk.keyAt (at);
        if (! gk.follows (t, at) || ! gk.written.on() || ! K.on()) return k;
        k.follow = 1; k.mode = gk.modeOf (t, at) == gkey::Transpose ? E16_KEY_TRANSPOSE : E16_KEY_FIT;
        k.root = K.root; k.minor = K.minor ? 1 : 0; k.written_root = gk.written.root; k.written_minor = gk.written.minor ? 1 : 0;
        k.shift = gkey::shortest (gk.written.root, K.root);
        return k;
    }
    // [rings-fx] the same for an insert effect that plays notes. Whenever GLOBAL KEY is on: the track's own FOLLOW KEY is about
    // its pads (a drum track's is off, and RINGS on the drums is just what should be in key); FIT / TRANSPOSE is the track's
    e16_fx_key gkFxKey (int t, int at) const
    {
        e16_fx_key k {}; k.struct_size = sizeof k;
        const auto K = gk.keyAt (at);
        if (! gk.on || ! gk.written.on() || ! K.on()) return k;
        k.follow = 1; k.mode = gk.modeOf (t, at) == gkey::Transpose ? 1 : 0;
        k.root = K.root; k.minor = K.minor ? 1 : 0; k.written_root = gk.written.root; k.written_minor = gk.written.minor ? 1 : 0;
        k.shift = gkey::shortest (gk.written.root, K.root);
        return k;
    }
    // audio thread (the track's job), before the plug-in renders the piece starting at `at`
    void gkPlugApply (int t, plug::Instance* pin, int at)
    {
        auto& P = gkPlug[t]; auto& R = gkRun[t];
        if (R.inst != pin) { R = GkRun(); R.inst = pin; }
        const uint32_t g = P.armed.load (std::memory_order_acquire);
        const auto K = gk.keyAt (at);
        const bool on = g != 0 && ! P.hold.load (std::memory_order_relaxed) && gk.follows (t, at) && gk.written.on() && K.on();
        auto send = [&] (int id, double v, double& last)
        {
            if (id < 0 || v == last) return;
            pin->audioParam ((clap_id) id, v); last = v;
            auto& s0 = id == R.keyId ? P.sentKey : P.sentScale; auto& s1 = id == R.keyId ? P.prevKey : P.prevScale;
            s1.store (s0.load (std::memory_order_relaxed), std::memory_order_relaxed); s0.store (v, std::memory_order_relaxed);
        };
        if (P.resend.exchange (false, std::memory_order_acq_rel)) R.lastKey = R.lastScale = -1e9;
        if (! on)
        {   // the user's values as they are now (an edit made while it followed became the user's value)
            if (R.applied) { send (R.keyId, P.baseKey.load(), R.lastKey); send (R.scaleId, P.baseScale.load(), R.lastScale); R.applied = false; R.lastKey = R.lastScale = -1e9; }
            P.applied.store (false, std::memory_order_relaxed);
            return;
        }
        if (! R.applied || R.gen != g)
        {
            if (R.applied && R.gen != g) { send (R.keyId, P.baseKey.load(), R.lastKey); send (R.scaleId, P.baseScale.load(), R.lastScale); }
            R.gen = g; R.keyId = P.keyId.load(); R.scaleId = P.scaleId.load(); R.baseKey = P.baseKey.load(); R.baseScale = P.baseScale.load();
            R.applied = true; R.lastKey = R.lastScale = -1e9;
        }
        const bool tr = gk.modeOf (t, at) == gkey::Transpose;
        const int br = P.baseRoot.load();
        const int root = tr && br >= 0 ? gkey::mod12 (br + gkey::shortest (gk.written.root, K.root)) : K.root;
        // TRANSPOSE moves the knob by the interval from where the maker's sound has it: no relative major there
        const int kv = P.keyVal[P.relative.load (std::memory_order_relaxed) && K.minor && ! (tr && br >= 0) ? gkey::mod12 (root + 3) : root].load();
        if (kv > kNoKeyVal) send (R.keyId, kv, R.lastKey);
        const int sv = tr ? -1 : (K.minor ? P.minVal.load() : P.majVal.load());
        send (R.scaleId, sv >= 0 ? (double) sv : P.baseScale.load(), R.lastScale);
        P.applied.store (true, std::memory_order_relaxed);
    }
private:
#ifdef SP16_GK_PROBE
public:
    int gkProbeCent[16] {}, gkProbeHits[16] {};
private:
#endif
    uint32_t mfxLiveId[16][128] {};                                  // live (pad / MIDI in) held notes by key -> chain id
    uint8_t padKeys[16][4] {}, padKeyN[16] {};                       // [testerfix] a held PLAY pad's resolved keys (audio thread)
    uint8_t mfxInKey[16][128] {};                                    // MIDI in: incoming note -> the key it played
    uint32_t mfxRun = 0, mfxShifted = 0, mfxLiveIds = 0x10000000u;
    bool mfxFired[seq::Clock::kMaxEvents] {};
    bool mfxFlushAll = false, mfxWasPlaying = false;
    int mfxScene = 0;                                                // [midifx] the scene whose MIDI FX play (scene recall)
    int mfxNo = 0, mfxN = 0;
    uint32_t mfxMidiMask (midi::Link* ml) const
    {
        uint32_t m = 0;
        if (ml != nullptr) for (int t = 0; t < 16; ++t) if (ml->tracks[t].playsNotes()) m |= 1u << t;   // [plugnotes] + PLUGIN
        return m;
    }
    void mfxBegin (int n, midi::Link* ml)
    {
        const double sps = 44100.0 * 15.0 / juce::jmax (20.0, runTempo());
        const uint32_t midiTracks = mfxMidiMask (ml);
        const uint32_t before = mfxRun;
        const double mono = clock.positionSteps() + (double) clock.loopCount() * juce::jmax (1, patLength());   // monotonic steps
        mfxRun = mfxHost->beginBlock (n, sps, mono, playing.load (std::memory_order_relaxed), midiTracks, mfxScene, clock.positionSteps());
        mfxNo = mfxN = 0;
        const bool stopped = mfxWasPlaying && ! playing.load (std::memory_order_relaxed);
        mfxWasPlaying = playing.load (std::memory_order_relaxed);
        if (ml == nullptr) return;
        for (int t = 0; t < 16; ++t)
        {   // STOP / stop-all / a track that left the chain or is no MIDI track any more: queued notes gone, held MIDI
            // notes get their offs (OutCore's own STOP all-off covers the sent ones as well)
            const bool left = (before >> t & 1u) && ! (mfxRun >> t & 1u);
            const int heldN = mfxMidi.n[t] + plugHeldN[t];                // [plugnotes] + a PLUGIN track's held notes
            if (mfxFlushAll || left || ! (midiTracks >> t & 1u)) { if (mfxFlushAll || left) mfxHost->flushTrack (t); if (heldN > 0) mfxPendingRelease |= 1u << t; }
            else if (stopped && heldN > 0) mfxPendingRelease |= 1u << t;
            else if ((mfxHost->typeChanged >> t & 1u) && heldN > 0) mfxPendingRelease |= 1u << t;   // [midifx] no stuck voices
        }
        mfxHost->typeChanged = 0;
        mfxFlushAll = false;
    }
    uint32_t mfxPendingRelease = 0;
    // a live MIDI-track note (pad, SCALE pad, MIDI in): into the chain, or straight out if the chain went off meanwhile
    void mfxLiveNote (midi::Link* ml, int t, int key, int vel, bool on, bool keyed = false)
    {
        uint8_t keys[4]; int k = 0;
        if (key >= 0 && key < 128) keys[k++] = (uint8_t) key;
        else if (! on)
        {   // [testerfix] a PLAY pad's release (key -1): the keys its press resolved, not the track's notes now (NOTE /
            // PITCH / CHORD changed while held = offs for keys never pressed, the pressed ones stuck)
            k = padKeyN[t]; for (int i = 0; i < k; ++i) keys[i] = padKeys[t][i];
            padKeyN[t] = 0;
            if (k == 0) return;
        }
        else
        {
            if (padKeyN[t] > 0) mfxLiveNote (ml, t, -1, 0, false);          // pressed again before its release
            if (! ml->out.trackNoteList (t, keys, k)) return;
            padKeyN[t] = (uint8_t) k; for (int i = 0; i < k; ++i) padKeys[t][i] = keys[i];
        }
        const bool chain = (mfxRun >> t & 1u) != 0;
        for (int i = 0; i < k; ++i)
        {
            mfx::Ev e;
            e.off = 0; e.key = e.key0 = keys[i]; e.track = (uint8_t) t; e.src = (uint8_t) (mfx::FromLive | (keyed ? mfx::Keyed : 0));   // [globalkey]
            if (on)
            {
                if (mfxLiveId[t][keys[i]] != 0) mfxLiveNote (ml, t, keys[i], 0, false);   // the same key again: end the last
                e.kind = mfx::On; e.vel = (uint8_t) juce::jlimit (1, 127, vel); e.len = -1; e.id = ++mfxLiveIds;
                mfxLiveId[t][keys[i]] = e.id;
            }
            else
            {
                e.kind = mfx::Off; e.id = mfxLiveId[t][keys[i]];
                if (e.id == 0) continue;
                mfxLiveId[t][keys[i]] = 0;
            }
            if (chain) mfxHost->input (e);
            else mfxDispatch (ml, e);
        }
    }
    void mfxMidiIn (midi::Link* ml, const midi::InEvent& me)
    {
        const int t = me.track;
        if (me.type == midi::InAllOff)
        {
            for (int k = 0; k < 128; ++k) mfxLiveId[t][k] = 0;
            padKeyN[t] = 0;                                                  // [testerfix]
            mfxHost->flushTrack (t); mfxMidi.releaseAll (ml->out, t, 0); plugMfxReleaseAll (t, 0);   // [plugnotes]
            if (plugTrack (ml, t))
            {
                if (routeInto[t] != 0) instReleaseSrc (t, t, 0, true);             // [multitrack] parts play: A's own only
                else if (auto* p = ptr (plugInst[t])) p->releaseAll();
            }
            else if (rtNow[t] >= 0) instReleaseSrc (t, rtA[t], 0, true);          // [multitrack] a part
            return;
        }
        // MidiHub's rule for a MIDI track: note1 + the incoming offset (SCALE: note - 48 semitones; notes 0..15: note1)
        const int n = me.note & 127;
        // [plugnotes] a PLUGIN track: NOTE 1 + key - 60 (the key as it came at NOTE 1 = 60), cents = (key - 48) x 100
        const int plugShift = ml->tracks[t].plug.load() && me.note >= 24 ? -12 : 0;
        if (me.type == midi::InNoteOn) mfxInKey[t][n] = (uint8_t) juce::jlimit (0, 127, (int) ml->tracks[t].note1.load() + me.cents / 100 + plugShift + ml->tracks[t].transpose.load());   // [stockgaps]
        mfxLiveNote (ml, t, mfxInKey[t][n], me.velocity, me.type == midi::InNoteOn);   // the release: the key its press played
    }
    void mfxClockShift()
    {
        mfxShifted = 0;
        for (int t = 0; t < 16; ++t)
        {
            const double b = (mfxRun >> t & 1u) && ! (cur != nullptr && cur->track[t].mfxOff) ? mfxHost->seqShiftSteps (t) / 4.0 : 0.0;   // [freeze] dry: no look-ahead
            clock.trackShift[t] = b;
            if (b != 0.0) mfxShifted |= 1u << t;
        }
    }
    // the block's step notes of MIDI FX tracks (rolled here: probability / LFO gates as the main loop does) and the
    // live notes from the UI, then every chain; the main loop sends the outputs at their offsets
    void mfxRunBlock (midi::Link* ml, int ne, double spbNow)
    {
        if (ml == nullptr) return;
        for (int t = 0; t < 16; ++t) if (mfxPendingRelease >> t & 1u) { mfxMidi.releaseAll (ml->out, t, 0); plugMfxReleaseAll (t, 0); }   // [plugnotes]
        mfxPendingRelease = 0;
        mfx::Live lv;
        while (mfxHost->live.pop (lv)) if (lv.track < 16) mfxLiveNote (ml, lv.track, lv.key == 255 ? -1 : lv.key, lv.vel, lv.on != 0);
        if (const int sc = cur != nullptr ? cur->scene : mfxScene; sc != mfxScene)
        {   // scene recall: the new scene's MIDI FX from its hand-over block on (the old scene's pending notes ring on)
            mfxScene = sc;
            mfxRun = mfxHost->loadScene (sc, mfxMidiMask (ml));
        }
        if (mfxRun == 0 && mfxHost->inputCount() == 0) return;
        const uint32_t mu = muteMask.load (std::memory_order_relaxed), so = soloMask.load (std::memory_order_relaxed);
        for (int i = 0; i < ne; ++i)
        {
            const auto& ev = events[i];
            const int t = ev.track & 15;
            mfxFired[i] = false;
            if (! (mfxRun >> t & 1u) || seq::stepNoteless (ev.params->flags) || mfxDry (ev)) continue;   // [testerfix] HALF too   // [freeze] a dry pattern: the plain path
            const bool fire = (ev.retrig ? stepFired[t] : true) && voices->bus.stepGate (t, ev.retrig ? 100 : ev.probPct);
            if (! ev.retrig) stepFired[t] = fire && ! ringShut (ev);           // [ringout]
            mfxFired[i] = fire;
            if (! fire || (ringNow ? ringShut (ev) : ! notesPass (t, mu, so))) continue;   // [ringout]   // muted / soloed out: no notes in ([multitrack] gate)
            const int32_t lv = ev.params->lock[4];
            uint8_t nn[4]; int nk = 0, nlen = 0;
            int vel = 0, len = 0;
            if (plugTrack (ml, t))                                              // [plugnotes] a PLUGIN step's notes
            {
                int64_t pl = 0;
                nk = plugStepNotes (ml, t, *ev.params, spbNow, nn, vel, pl);
                len = (int) juce::jmax ((int64_t) 1, pl);
                if (nk == 0) continue;
            }
            else
            {
            if (! ml->out.stepNotes (t, ev.params->lock, seq::kNoLock, nn, nk, nlen))
            {
                if (! ml->out.trackNoteList (t, nn, nk)) continue;
                nlen = ml->tracks[t].lengthQ.load();
            }
            vel = lv == seq::kNoLock ? ml->tracks[t].velocity.load() : juce::jlimit (1, 127, (int) lv);
            len = (int) juce::jmax (1.0, juce::jmax (1, nlen) * 0.25 * spbNow / 4.0);
            }
            uint32_t packed = 0;
            for (int j = 0; j < nk; ++j)
            {
                mfx::Ev e;
                e.off = juce::jlimit (0, juce::jmax (0, mfxHost->context().n - 1), ev.sampleOffset);
                e.kind = mfx::On; e.key = e.key0 = nn[j]; e.vel = (uint8_t) vel; e.len = len; e.id = ++mfxLiveIds;
                e.track = (uint8_t) t; e.src = mfx::FromSeq;
                mfxHost->input (e);
                packed |= (uint32_t) nn[j] << (8 * j);
            }
            midiNotes[t].store (packed);
        }
        mfxHost->run (mfxRun);
        mfxN = mfxHost->mergedCount(); mfxNo = 0;
        if (mfxN == 0) return;
    }
    // [freeze] per-pattern MIDI FX OFF (FREEZE TO PATTERN): the step's pattern plays its track dry (the old path); notes the
    // chain queued before still ring. A step before this block's hand-over belongs to the pattern that was playing.
    bool mfxDry (const seq::Event& ev) const
    {
        const seq::PatternSnap* p = ev.fresh || retiredLater == nullptr ? cur : retiredLater;
        return p != nullptr && p->track[ev.track & 15].mfxOff;
    }
    void mfxDispatch (midi::Link* ml, const mfx::Ev& e)
    {
        const int t = e.track & 15;
        const bool pl = plugTrack (ml, t) || routedSrc (t);                 // [plugnotes] a PLUGIN track: its plug-in ([multitrack] a part: its target's)
        if (e.kind == mfx::Off) { if (pl) plugMfxOff (t, e.off, e); else mfxMidi.off (ml->out, t, e.off, e); return; }
        const uint32_t mu = muteMask.load(), so = soloMask.load();
        if ((! ringNow && ! notesPass (t, mu, so)) || hold[t].load()) return;   // an echo tail obeys MUTE / SOLO ([ringout] rings out)
        mfx::Ev k = e;                                                      // [globalkey] the stage, after the chain: the sinks
        if (! (e.src & mfx::Keyed)) k.key = (uint8_t) gk.note (t, e.key, e.off);   // store the key sent (offs go by id)
        if (pl) { plugMfxOn (t, k.off, k); return; }
        mfxMidi.on (ml->out, t, k.off, ml->out.trackChannel (t), k);
        hitMask.fetch_or (1u << t, std::memory_order_relaxed);
    }

    // [blockclock] Ableton Link's host time (its clock is CLOCK_MONOTONIC_RAW) from the shared block start
    // (CLOCK_MONOTONIC): the offset between the two clocks is read once a second (two reads), not a read per block
    double blockStamp = -1.0, linkRawOff = 0.0;
    double blockLead = 0.0, cpuS = 0.0; int cpuFrames = 0;              // [buffer128] audio thread
    int linkOffAge = 1 << 29;
    std::chrono::microseconds linkHostNow (LinkSync* link)
    {
        if (blockStamp < 0.0) return link->now();
        if ((linkOffAge += blk::len()) >= 689 * 64)                           // [lowlat] ~1 s in frames
        {
            linkOffAge = 0;
            timespec m; clock_gettime (CLOCK_MONOTONIC, &m);
            const double raw = (double) link->now().count() * 1e-6;
            linkRawOff = raw - ((double) m.tv_sec + (double) m.tv_nsec * 1e-9);
        }
        return std::chrono::microseconds ((long long) std::llround ((blockStamp + blockLead + linkRawOff) * 1e6));   // [buffer128]
    }

    bool profTracks = false;                                                       // [unitfix] audioProfile: per-track times
    static double profNow() { timespec t; clock_gettime (CLOCK_MONOTONIC, &t); return (double) t.tv_sec + t.tv_nsec * 1e-9; }

    int midiModFrames = 0;                                          // [midiguides] ([lowlat] frames, was blocks)
    // [midimixer] MUTE / SOLO of a MIDI / AS-1 track (step notes, MIDI FX outputs: gated where they start; live notes:
    // MidiHub reads Link::silent): when the track goes silent (MUTE, a SOLO elsewhere, a MUTE MEMORY hand-over) the
    // notes it has sounding get their note-offs at the end of this block, so nothing hangs
    uint32_t midiSilentWas = 0;
    void midiMuteEdges (midi::Link* ml, int n)
    {
        if (ringNow) { midiSilentWas = 0; ml->silent.store (0u, std::memory_order_relaxed); return; }   // [ringout] every note ends by its own length, live notes pass
        const uint32_t mu = muteMask.load (std::memory_order_relaxed), so = soloMask.load (std::memory_order_relaxed), midiT = mfxMidiMask (ml);
        uint32_t silent = 0;
        for (int t = 0; t < 16; ++t) if (! notesPass (t, mu, so)) silent |= 1u << t;   // [multitrack] the parts' gate
        silent &= midiT;
        if (const uint32_t fresh = silent & ~midiSilentWas; fresh != 0)
            for (int t = 0; t < 16; ++t)
                if (fresh >> t & 1u)
                {
                    if (routedSrc (t)) { plugMfxReleaseAll (t, n); instReleaseSrc (t, rtA[t], n, true); continue; }   // [multitrack] a part
                    if (! plugTrack (ml, t)) { ml->out.trackOffAt (n, t); continue; }
                    plugMfxReleaseAll (t, n);                                   // [plugnotes] a PLUGIN track: its plug-in's
                    if (routeInto[t] != 0) { instReleaseSrc (t, t, n, true); continue; }   // [multitrack] parts play: A's own
                    if (auto* p = ptr (plugInst[t])) p->releaseAll();   // notes end
                }
        midiSilentWas = silent;
        ml->silent.store (silent, std::memory_order_relaxed);
    }
    // [system] metronome (while playing and switched on) and COUNT IN (before a start: clicks only, then the start)
    metro::Metronome metro;
    std::atomic<int> countInReq { 0 }, patternQuant { 2 };
    std::atomic<bool> countingIn { false }, countCancel { false }, chainActive { false }, launchBar { false };
    std::atomic<int> countStepPub { -1 }, countLenPub { 0 };                    // [push2r4] UI copies of countPos / countLen
    std::atomic<uint32_t> soundingMask { 0 };                                  // [push2r4]
    double countPos = 0.0, countLen = 0.0;
    void metroBlock (float* L, float* R, int n, double p0, double sps)
    {
        if (took (countCancel)) { countingIn.store (false); countLen = 0.0; }
        if (const int b = took (countInReq); b > 0 && ! playing.load (std::memory_order_relaxed)) { countLen = b * 16.0; countPos = 0.0; countingIn.store (true); }
        if (countingIn.load (std::memory_order_relaxed))
        {
            metro.render (L, R, n, countPos, sps, true);
            countPos += n / sps;
            if (countPos >= countLen - 1e-9) { countingIn.store (false); startNow.store (true); }   // next block starts at 0
            countStepPub.store (countingIn.load (std::memory_order_relaxed) ? (int) countPos : -1, std::memory_order_relaxed);   // [push2r4]
            countLenPub.store ((int) countLen, std::memory_order_relaxed);
            return;
        }
        countStepPub.store (-1, std::memory_order_relaxed);   // [push2r4]
        metro.render (L, R, n, p0, sps, p0 >= 0.0 && metro.on.load());
    }

    // [sequencer] snapshot handoff, audio side (no allocation, no locks)
    int patLength() const { return cur != nullptr ? cur->length : 16; }
    void retire (const seq::PatternSnap* p) { if (p != nullptr) (void) liveIn.retire (const_cast<seq::PatternSnap*> (p)); }   // ring full: leaked (UI drains every 5 ms)
    void takeSnapshots()
    {
        if (auto* p = liveIn.take())
        {
            clock.rebind (cur, p);
            retire (cur);
            cur = p;
            playingKey.store (cur->scene * 64 + cur->pattern);
            if (pmKey != cur->scene * 64 + cur->pattern) { pmKey = cur->scene * 64 + cur->pattern; pmKeyPub.store (pmKey); }   // [patmute] (a project load)
        }
        if (auto* q = queuedIn.take()) { retire (next); next = q; }
        if (next != nullptr && ! playing.load (std::memory_order_relaxed))                    // stopped: a pattern change is immediate
        {
            retire (cur); cur = next; next = nullptr;
            clock.cancel();
            playingKey.store (cur->scene * 64 + cur->pattern);
            if (! cur->bounceOnStop && ! cur->stopMark)                              // [patmute] at once while stopped
                if (const int64_t m = pmHandOver (cur->scene * 64 + cur->pattern); m >= 0) pmApply ((uint32_t) m);
            adoptions.fetch_add (1);
        }
    }

    // [project] BROWSE preview voice (linear interpolation, plays once).
    void mixPreview (float* L, float* R, int n)
    {
        if (const int g = previewGen.load(); g != previewSeen)
        {
            previewSeen = g; pvBuf = previewBuf.load(); pvPos = 0.0; pvRate = previewRate.load(); pvGain = previewGain.load();
            previewDone.store (false);
        }
        pvPhPiece = false;                                                                 // [filesroot]
        if (pvBuf == nullptr) { pvShown.store (-1, std::memory_order_relaxed); return; }   // [pbplay]
        if (previewPhones.load (std::memory_order_relaxed))          // [files] into the headphones' scratch instead
        {
            pvPhPiece = true;                                                              // [filesroot] filled this piece
            n = juce::jmin (n, mix::kMaxBlock);
            std::fill (pvPhL, pvPhL + n, 0.0f); std::fill (pvPhR, pvPhR + n, 0.0f);
            L = pvPhL; R = pvPhR; pvPhonesN = n;
        }
        const int len = pvBuf->getNumSamples();
        const pcm::View& pv = *pvBuf;                                           // [pcm] native: per-sample convert (one voice)
        for (int i = 0; i < n; ++i)
        {
            const int k = (int) pvPos;
            if (k + 1 >= len) { pvBuf = nullptr; previewDone.store (true); break; }
            const float f = (float) (pvPos - k);
            const float a0 = pv.getSample (0, k), a1 = pv.getSample (0, k + 1), b0 = pv.getSample (1, k), b1 = pv.getSample (1, k + 1);
            L[i] += (a0 + (a1 - a0) * f) * pvGain;
            R[i] += (b0 + (b1 - b0) * f) * pvGain;
            pvPos += pvRate;
        }
        pvShown.store (pvBuf != nullptr ? (int) pvPos : -1, std::memory_order_relaxed);    // [pbplay]
    }

    void mix (float* L, float* R, int n)
    {
        for (int at = 0; at < n; at += kScratch)                                       // [trackmenu] scratch-sized pieces
        {
            pieceAt = blockAt + at;                                                    // [mixout] dsf tap offset
            mixPiece (L + at, R + at, juce::jmin (kScratch, n - at));
        }
        blockAt += n;
    }
    // [mixout] the analog filter as an insert of one track: its signal goes out (tap), last block's return comes in
    void dsfInsert (float* L, float* R, int n)
    {
        dsfTapped = true;
        // [optaudio] the return's gate (dsfListen): shut while the track has been silent and only the loop's own noise comes
        // back, so the track's FX can fall asleep. It opens over 64 frames as soon as the track sends again: the loop's
        // round trip is longer than that (its ring alone is 64), so nothing of the signal passes a half-open gate
        if (dsfGate >= 1.0f && dsfOpen)
        {
            for (int i = 0; i < n && pieceAt + i < mix::kMaxBlock; ++i)
            {
                dsfTapL[pieceAt + i] = L[i]; dsfTapR[pieceAt + i] = R[i];
                const float w = dsfWPrev + (dsfW - dsfWPrev) * juce::jmin (1.0f, (float) (pieceAt + i) / (float) dsfFadeN);   // [unitfix3] watchdog fade ([lowlat] over the block: 64 or 32 / 48)
                L[i] += (dsfRetL[pieceAt + i] - L[i]) * w; R[i] += (dsfRetR[pieceAt + i] - R[i]) * w;
            }
            return;
        }
        if (! dsfOpen)
            for (int i = 0; i < n; ++i) if (L[i] != 0.0f || R[i] != 0.0f) { dsfOpen = true; dsfStill = 0; break; }
        const float d = dsfOpen ? 1.0f / 64.0f : -1.0f / 2205.0f;                 // 1.5 ms open, 50 ms shut (noise under -60 dBFS)
        for (int i = 0; i < n && pieceAt + i < mix::kMaxBlock; ++i)
        {
            dsfGate = juce::jlimit (0.0f, 1.0f, dsfGate + d);
            dsfTapL[pieceAt + i] = L[i]; dsfTapR[pieceAt + i] = R[i];
            const float w = dsfWPrev + (dsfW - dsfWPrev) * juce::jmin (1.0f, (float) (pieceAt + i) / (float) dsfFadeN);
            L[i] += (dsfRetL[pieceAt + i] * dsfGate - L[i]) * w; R[i] += (dsfRetR[pieceAt + i] * dsfGate - R[i]) * w;
        }
    }
    // [optaudio] aux, TRACK route: how long the track has sent exact silence while the return stays under -60 dBFS (the
    // filter's ring is over; the converters' and the filter's own noise, about -70 dBFS on the unit). After 1 s the gate shuts.
    static constexpr float kDsfNoise = 1.0e-3f;
    void dsfListen (const float* rL, const float* rR, int n)
    {
        const float s = dsfTapped ? simd::peak (dsfTapL, dsfTapR, n) : 0.0f, r = simd::peak (rL, rR, n);
        if (s != 0.0f || r > kDsfNoise) { dsfStill = 0; dsfOpen = true; }
        else if (dsfStill < 44100) dsfStill += n;
        else dsfOpen = false;
    }

    // [trackmenu] each track renders into a scratch buffer ([merge] stock order: voices, inserts, volume / pan), then gets the
    // mute/solo gain (ramped) and the strip peak (MIXER meters) before they are added to the bus.
    // [multicore] two stages: (1) trackJob (t) for all 16 tracks - on any core (mc::Pool: helpers + the audio thread),
    // each touching only track t's state and its own buffers job[t]; (2) on the audio thread, in track order 0..15,
    // everything that crosses tracks: mute ramp, bus and send sums, stem taps, meters, then the master. audioCores 1
    // runs the very same two stages inline, so every setting gives the same bits.
    void mixPiece (float* busL, float* busR, int n)
    {
        const uint32_t mute = muteMask.load (std::memory_order_relaxed) | pmPre, solo = soloMask.load (std::memory_order_relaxed);   // [patmute] + the pre-switch fade
        rnd::Tap* const tp = renderTap.load (std::memory_order_relaxed);             // [files] RENDER AUDIO stems
        if (tp != nullptr) for (int t = 0; t < 16; ++t) tp->trackPiece (t, pieceAt, nullptr, nullptr, n, 0.0f);
        vban::Tap* const vb = vbanTap.load (std::memory_order_relaxed);              // [vban] track streams
        if (vb != nullptr) vb->noPieces (pieceAt, n);
        usbaudio::Tap* const ub = usbTap.load (std::memory_order_relaxed);           // [usbaudio] STEMS
        if (ub != nullptr) for (int t = 0; t < 16; ++t) ub->trackPiece (t, pieceAt, nullptr, nullptr, n, 0.0f);
        pcSps = 44100.0 * 60.0 / juce::jmax (20.0, runTempo()) / 4.0;              // [voice] LFO sync, [pads] NUDGE
        mixBus->clearSend (n);                                                       // [mixout]
        pcThru = capture.available() ? thruMask.load() : 0u;                          // [integrate]
        pcAudible = audibleMask (mute, solo);                                        // [multitrack] + a soloed part's PLUGIN track
        pcN = n;
        const bool busWritten = ! simd::zero (busL, busR, n);                         // [optaudio] (zeros but for an earlier piece's overlap)
        pcDsfMode = dsfMode.load (std::memory_order_relaxed); pcDsfTrack = dsfTrack.load (std::memory_order_relaxed);
        pcDsfPost = dsfPost.load (std::memory_order_relaxed);
        pcPlug = pluginMask.load (std::memory_order_relaxed);                        // [plugintrack]
        pcPlugFx = false;
        for (int t = 0; t < 16; ++t) if (plugFx[t].load (std::memory_order_relaxed) != nullptr) { pcPlugFx = true; break; }
        if (pcPlug != 0 || pcPlugFx) { pluginTransport (pcTransport, plugBlockBeats + pieceAt * plugBeatsPerFrame); pcTransportMuted = pcTransport; pcTransportMuted.flags &= ~(uint32_t) CLAP_TRANSPORT_IS_PLAYING; }   // [ringout]
        instPrePass (n);                                                             // [instruments] per instrument on the audio thread
                                                                                     // (instInPass: only its track; it renders in the pass)
        uint32_t live = 0;                                                           // [optaudio] the tracks with work
        if (! calmAll (n, live)) for (int t = 0; t < 16; ++t) if (! calmTrack (t, n)) live |= 1u << t;
        restN = live == 0 ? n : 0; restSps = pcSps; restAudible = pcAudible;
        liveMask.store (live, std::memory_order_relaxed);
        pcPlainTaps = tp == nullptr && ub == nullptr;
        // [optaudio] a second round of two jobs after the tracks when there is a SEND effect to run beside the master sum
        const bool again = pool.heavy (kMixJobsUs) && mixBus->sendWaits();
        pool.run (n, live, again);                                                          // [multicore] stage 1
        for (uint32_t m = live; m != 0; m &= m - 1) if (const int t = __builtin_ctz (m); ! job[t].mix) voices->settle (t);   // [optaudio]
        uint32_t mixed = 0;                                                          // [optaudio] tracks added to the bus
        uint32_t plain = 0;                                                          // [optaudio] ... those waiting for addPlain
        for (uint32_t m = live; m != 0; m &= m - 1)                                  // [multicore] stage 2, in order ([optaudio] a calm track has nothing)
        {
            const int t = __builtin_ctz (m);
            auto& j = job[t];
            if (profTracks && j.prof) audio_track_cost (t, j.tv, j.tf);              // [unitfix]
            if (j.nan) audio_count_nan (j.nan);
            if (! j.mix) continue;
            if (killOn) { killApply (j.L, j.R, n, pieceAt); killApply (j.pL, j.pR, n, pieceAt); }   // [stopkill] every output of the track
            mixed |= 1u << t;
            const float* const L = j.L;
            const float* const R = j.R;
            const bool audible = pcAudible >> t & 1u;
            const float sTarget = j.sTarget;
            const bool sends = j.sends;
            const float target = audible ? 1.0f : 0.0f;
            float g = muteGain[t], pl = 0.0f, pr = 0.0f;
            if (j.ready)                                                               // [optaudio] all but the sums is done
            {
                const float mg = masterGain.load (std::memory_order_relaxed);
                raise (trackPeakL[t], j.pkL * mg); raise (trackPeakR[t], j.pkR * mg); raise (pushPeak[t], juce::jmax (j.pkL, j.pkR) * mg);
                plain |= 1u << t;
                continue;
            }
            addPlain (busL, busR, plain, n); plain = 0;                                // (the sums stay in track order)
            const float step = 1.0f / 220.0f;                                          // ~5 ms at 44.1 kHz
            float sg = sendG[t];
            const float sd = (sTarget - sg) / (float) n;
            float* const sl = mixBus->sendL();
            float* const sr = mixBus->sendR();
            const float* const preL = j.pL;
            const float* const preR = j.pR;
            const int route = outRoute[t].load (std::memory_order_relaxed);                // [testerfix] OUT ASSIGN
            const bool toMaster = route < 0 || (route & 0x20) != 0;
            const int oat = procAt + pieceAt;
            if (route >= 0 && oat + n <= mix::kMaxBlock)
            {   // OUT 3-8 (and the 8ch mono 1 / 2 on main L / R): the track as it goes to the master (post volume / pan / mute)
                float gg = g;
                const int c0 = route & 0xf;
                for (int i = 0; i < n; ++i)
                {
                    if (gg != target) gg = target > gg ? juce::jmin (target, gg + step) : juce::jmax (target, gg - step);
                    const float l = L[i] * gg, r = R[i] * gg;
                    if (route & 0xc0) ((route & 0x40) ? busL : busR)[i] += 0.5f * (l + r);   // 8ch mono 1 / 2 (UNVERIFIED sum)
                    else if (route & 0x10) { outBuf[c0][oat + i] += l; outBuf[c0 + 1][oat + i] += r; }
                    else outBuf[c0][oat + i] += 0.5f * (l + r);                            // mono out (UNVERIFIED sum)
                }
                if (! (route & 0xc0)) outsAny = true;
            }
            if ((resNow >> t & 1u) && oat + n <= mix::kMaxBlock)
            {   // [restracks] the recorder's sum: this track as the master gets it (inserts, PLUGIN FX, volume, pan, mute ramp),
                // wherever OUT ASSIGN sends it; no bus / master effects, no send returns
                float gg = g;
                for (int i = 0; i < n; ++i)
                {
                    if (gg != target) gg = target > gg ? juce::jmin (target, gg + step) : juce::jmax (target, gg - step);
                    resL[oat + i] += L[i] * gg; resR[oat + i] += R[i] * gg;
                }
            }
            if (g == target && (! sends || sd == 0.0f))                                // [optaudio] nothing ramps: the same sums, by blocks
            {
                float tmp[kScratch];
                const auto put = [&] (float* bus, const float* x) { if (g == 1.0f) { if (toMaster) simd::add (bus, x, n); return simd::peak (x, n); }
                                                                    simd::scaleTo (tmp, x, g, n); if (toMaster) simd::add (bus, tmp, n); return simd::peak (tmp, n); };
                pl = put (busL, L); pr = put (busR, R);
                if (sends) { simd::scaleTo (tmp, preL, g, n); simd::addScaled (sl, tmp, sg, n); simd::scaleTo (tmp, preR, g, n); simd::addScaled (sr, tmp, sg, n); }
            }
            else
            for (int i = 0; i < n; ++i)
            {
                if (g != target) g = target > g ? juce::jmin (target, g + step) : juce::jmax (target, g - step);
                const float l = L[i] * g, r = R[i] * g;
                if (toMaster) { busL[i] += l; busR[i] += r; }
                pl = std::max (pl, std::abs (l)); pr = std::max (pr, std::abs (r));
                if (sends) { sg += sd; sl[i] += preL[i] * g * sg; sr[i] += preR[i] * g * sg; }
            }
            if (sends) mixBus->markSend();
            if (tp != nullptr) tp->trackPiece (t, pieceAt, L, R, n, g);             // [files]
            if (vb != nullptr) vb->trackPiece (t, pieceAt, L, R, n, g);             // [vban]
            if (ub != nullptr) ub->trackPiece (t, pieceAt, L, R, n, g);             // [usbaudio]
            sendG[t] = sTarget;
            muteGain[t] = g;
            const float mg = masterGain.load (std::memory_order_relaxed);                                        // strips show post-master level
            pl *= mg; pr *= mg;
            raise (trackPeakL[t], pl); raise (trackPeakR[t], pr); raise (pushPeak[t], juce::jmax (pl, pr));
        }
        if (plain == mixed && again)                                                 // [optaudio] every track is ready: the master sum
        {                                                                            // here, the send sum + SEND effect on a helper
            mixJobs = { this, busL, busR, plain, n, vb };
            pool.runJobs (vb != nullptr && pieceAt == 0 && procAt == 0 && n == procN ? 3 : 2, &Engine::mixJob, &mixJobs);
        }
        else addPlain (busL, busR, plain, n);
        if (mixed != 0) chainMask.fetch_or (mixed, std::memory_order_relaxed);       // [opt] diagnostics
        mixBus->finish (busL, busR, n, mixed == 0 && ! busWritten);                  // [mixout] send FX, master
        killApply (busL, busR, n, pieceAt);                                          // [stopkill] the bus / MASTER effects' tails
        if (vb != nullptr)                                                           // [netbus] EMBERLINE FX RETURN
        {
            const int oat = procAt + pieceAt;
            if (mixBus->returned() && oat >= 0 && oat + n <= mix::kMaxBlock)     // [optaudio] else: zeros already
            { vbFxDirty = true; std::memcpy (vbFxL + oat, mixBus->returnL(), sizeof (float) * (size_t) n); std::memcpy (vbFxR + oat, mixBus->returnR(), sizeof (float) * (size_t) n);
              killApply (vbFxL + oat, vbFxR + oat, n, pieceAt); }                     // [stopkill]
        }
    }
    // [optaudio] track t has nothing to render this piece (vc::TrackVoices::calm: no voice, no FX tail, nothing that moves
    // but its LFO; an INSTRUMENT with no voice and no tail): done here, true. The state after it is what renderJob's idle
    // path leaves. Audio thread, before the pool.
    bool calmTrack (int t, int n)
    {
        if (! voices->calm (t) || fx->awake (t) || voices->trackActive (t) || (pcThru >> t & 1u) || hold[t].load (std::memory_order_relaxed)) return false;
        if (pcPlugFx && ptr (plugFx[t]) != nullptr) return false;
        if (pcPlug >> t & 1u)
            if (plug::Instance* const pin = ptr (plugInst[t]); pin != nullptr)
            {
                e16::Instrument* const I = instInPass ? e16clap::instrumentOf (pin->clapPlugin()) : nullptr;
                if (I == nullptr || ! instIdle (t, pin, I, n)) return false;
            }
        auto& j = job[t];
        j.mix = false; j.nan = 0; j.prof = false;
        if (soundingMask.load (std::memory_order_relaxed) >> t & 1u) soundingMask.fetch_and (~(1u << t), std::memory_order_relaxed);
        voices->calmAdvance (t, n, pcSps);
        muteGain[t] = pcAudible >> t & 1u ? 1.0f : 0.0f;
        if (const int s = mixBus->sendOf (t, voices->hitSendAmount (t)); s != sendIdx[t]) { sendG[t] = sendTarget (t); sendIdx[t] = s; }
        return true;
    }
    // [optaudio] the piece after an all-calm one, still all calm: what calmTrack leaves behind is there already (job flags,
    // gains), so only the LFOs and the INSTRUMENTs' clocks move on, and none of the 16 tracks' own data is read. live: the
    // INSTRUMENT tracks that want to play after all. false = nothing done, ask track by track.
    int restN = 0; double restSps = 0.0; uint32_t restAudible = 0;
    bool calmAll (int n, uint32_t& live)
    {
        if (restN != n || restSps != pcSps || restAudible != pcAudible || pcThru != 0 || pcPlugFx || profTracks || soundingMask.load (std::memory_order_relaxed) != 0) return false;
        if (! voices->calmAll() || fx->anyAwake()) return false;
        bool ok = true;
        for (int t = 0; t < 16; ++t) ok &= ! hold[t].load (std::memory_order_relaxed) && mixBus->sendOf (t, voices->hitSendAmount (t)) == sendIdx[t];
        if (! ok) return false;
        for (uint32_t m = pcPlug & 0xffffu; m != 0; m &= m - 1)
            if (const int t = __builtin_ctz (m); ptr (plugInst[t]) != nullptr && (! instInPass || e16clap::instrumentOf (ptr (plugInst[t])->clapPlugin()) == nullptr)) return false;
        for (int t = 0; t < 16; ++t)
        {
            if (pcPlug >> t & 1u)
                if (plug::Instance* const pin = ptr (plugInst[t]); pin != nullptr && ! instIdle (t, pin, e16clap::instrumentOf (pin->clapPlugin()), n)) { live |= 1u << t; continue; }
            voices->calmAgain (t);
        }
        return true;
    }
    std::atomic<uint32_t> liveMask { 0 };
    // [optaudio] INSTRUMENT track t's piece when it has nothing to play (true: done, it is silent)
    bool instIdle (int t, plug::Instance* pin, e16::Instrument* I, int n)
    {
        if (n > 64 || ! pin->nothingIn()) return false;
        instPrepare (t, I);
        if (! I->idlePiece ((uint32_t) n, playing.load (std::memory_order_relaxed) && ! (ringSil >> t & 1u), pcTransport.tempo, (double) pcTransport.song_pos_beats / (double) CLAP_BEATTIME_FACTOR)) return false;
        pin->idled ((uint32_t) n);
        return true;
    }
    int sendIdx[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // the SEND AMOUNT sendG holds
    // [optaudio] the tracks in `m` (their gain, sends and meters done) into the buses, in track order; what: 1 master, 2 send
    void addPlain (float* busL, float* busR, uint32_t m, int n, int what = 3)
    {
        if (m == 0) return;
        for (int t = 0; t < 16; ++t)
        {
            if (! (m >> t & 1u)) continue;
            const auto& j = job[t];
            if (what & 1) { simd::add (busL, j.L, n); simd::add (busR, j.R, n); }
            if ((what & 2) && j.sends) { simd::add (mixBus->sendL(), j.pL, n); simd::add (mixBus->sendR(), j.pR, n); mixBus->markSend(); }
        }
    }
    struct MixJobs { Engine* e = nullptr; float* L = nullptr; float* R = nullptr; uint32_t m = 0; int n = 0; vban::Tap* vb = nullptr; } mixJobs;
    static void mixJob (void* c, int k)
    {
        auto& x = *static_cast<MixJobs*> (c);
        if (k == 0) x.e->addPlain (x.L, x.R, x.m, x.n, 1);
        else if (k == 2) x.vb->pushTracks (x.n);   // the whole block is this piece: EMBERLINE's track streams
        else { x.e->addPlain (nullptr, nullptr, x.m, x.n, 2); if (x.e->mixBus->sendJob()) x.e->mixBus->runSend (x.n); }
    }
    static constexpr float kMixJobsUs = 300.0f;                  // track work a piece from which the second round pays
    bool pcPlainTaps = false;
    // [multicore] stage 1 of mixPiece for track t (any core): voices, analog filter insert, FX chain, NaN guard, volume /
    // pan and the send tap into job[t]; reads the piece context pc* (set before the hand-off) and only track t's state
    static void trackJob (void* self, int t) { static_cast<Engine*> (self)->renderJob (t); }
    void renderJob (int t)
    {
        auto& j = job[t];
        const int n = pcN;
        const double sps = pcSps;
        j.mix = false; j.nan = 0; j.prof = false;
        const bool audible = pcAudible >> t & 1u;
        const bool vAct = voices->trackActive (t);
        {   // [push2r4] Push DRUMS green pads: a voice sounds and the track is heard (not muted / soloed away)
            const bool snd = vAct && audible && ! hold[t].load (std::memory_order_relaxed);
            if (snd != ((soundingMask.load (std::memory_order_relaxed) >> t & 1u) != 0))
                { if (snd) soundingMask.fetch_or (1u << t, std::memory_order_relaxed); else soundingMask.fetch_and (~(1u << t), std::memory_order_relaxed); }
        }
        if (hold[t].load (std::memory_order_relaxed)) { voices->stopTrack (t); muteGain[t] = audible ? 1.0f : 0.0f; return; }   // [project]
        const bool thru = pcThru >> t & 1u;                                         // [integrate] THRU track
        plug::Instance* const pin = pcPlug >> t & 1u ? ptr (plugInst[t]) : nullptr;   // [plugintrack]
        plug::Instance* const pfx = pcPlugFx ? ptr (plugFx[t]) : nullptr;
        e16::Instrument* const I = pin != nullptr && ! (pcInst >> t & 1u) ? e16clap::instrumentOf (pin->clapPlugin()) : nullptr;
        const bool pinQuiet = I != nullptr && instIdle (t, pin, I, n);              // [optaudio] nothing to play: as a track without a voice
        const bool voiced = thru || (pin != nullptr && ! pinQuiet) || pfx != nullptr || vAct;   // plug-ins run every piece
        sendIdx[t] = -1;
        if (! voiced && ! fx->awake (t))                                            // [fxframe] no FX tail either
        {
            voices->renderTrackDry (t, j.L, j.R, n, sps);                           // no voice: only its LFO advances
            voices->resetTrackGain (t, n);                                          // [rlevel] ramps advance
            muteGain[t] = audible ? 1.0f : 0.0f;
            sendG[t] = sendTarget (t);                                              // [mixout] no ramp from a stale level ([lfosend] modulated)
            return;
        }
        float* L = j.L;
        float* R = j.R;
        if (thru && pieceAt + n <= ain::kMaxBlock)                                  // [integrate] THRU: this piece of
        {                                                                           // the block's input, then the chain
            std::copy (capture.left() + pieceAt, capture.left() + pieceAt + n, L);
            std::copy (capture.right() + pieceAt, capture.right() + pieceAt + n, R);
        }
        else { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); }
        const double pt0 = profTracks ? profNow() : 0.0;                          // [unitfix]
        if (pin != nullptr && (pcInst >> t & 1u))                                   // [instruments] rendered before stage 1
        {
            std::memcpy (L, instL (t), sizeof (float) * (size_t) n);
            std::memcpy (R, instR (t), sizeof (float) * (size_t) n);
        }
        else if (pinQuiet) {}
        else if (I != nullptr)
        {   // [instsched] an INSTRUMENT track renders here, in the track pass: its voices are side jobs other cores take
            // between their tracks (mc::Pool::shareJobs); its sum, shared part (engine FX) and this track's FX follow
            instPrepare (t, I);
            pin->setPieceAt ((uint32_t) pieceAt);
            pin->process (L, R, (uint32_t) n, transportOf (t), nullptr, nullptr);
        }
        else if (pin != nullptr)                                                    // [plugintrack] the plug-in is the voice
        {                                                                           // (an effect: LINE IN through it)
            const bool in = pin->isEffect() && capture.available() && pieceAt + n <= ain::kMaxBlock;
            pin->setPieceAt ((uint32_t) pieceAt);                                   // [plugnotes] output note times
            gkPlugApply (t, pin, pieceAt);                                          // [globalkey] its KEY / SCALE params
            plugBend (t, pin);
            pin->process (L, R, (uint32_t) n, transportOf (t), in ? capture.left() + pieceAt : nullptr, in ? capture.right() + pieceAt : nullptr);
        }
        voices->renderTrackDry (t, L, R, n, sps);                                   // [merge] stock order: voice ->
        if (thru) thruSide (t, L, R, n);                                            // [thrupan]
        const double pt1 = profTracks ? profNow() : 0.0;
        const bool dsfHere = pcDsfMode == 2 && pcDsfTrack == t;                     // [mixout]
        if (dsfHere && ! pcDsfPost) dsfInsert (L, R, n);                            // analog filter PRE FX
        if (fx->keyed (t))                                                          // [rings-fx] an effect that plays notes: GLOBAL KEY
        {
            fx->setKey (t, gkFxKey (t, pieceAt));
        }
        fx->process (t, L, R, n, ! voiced);                                         // [fxframe] FX1 -> FX2 -> FX3 ->
        if (pfx != nullptr) pfx->process (L, R, (uint32_t) n, &pcTransport, L, R);   // [plugintrack] -> PLUGIN FX ->
        if (profTracks) { j.prof = true; j.tv = pt1 - pt0; j.tf = profNow() - pt1; }   // [unitfix] reported in stage 2
        {   // [unitfix] a NaN / Inf from a voice or effect would stay in that effect's state for good (a silent or
            // stuck track): this piece is zeroed, the track's FX states cleared, the samples counted (alive line)
            int bad = 0;
            if (simd::wild (L, n) || simd::wild (R, n))                              // [optaudio] counted only when there is one
                for (int i = 0; i < n; ++i) if (! (L[i] > -1e30f && L[i] < 1e30f) || ! (R[i] > -1e30f && R[i] < 1e30f)) ++bad;
            if (bad) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); fx->resetTrack (t); j.nan = bad; }
        }
        if (dsfHere && pcDsfPost) dsfInsert (L, R, n);                              // analog filter POST FX
        j.sTarget = sendTarget (t);                                                 // [lfosend] knob / lock + modulation
        j.sends = j.sTarget > 0.0f || sendG[t] > 0.0f;
        voices->applyTrackGain (t, L, R, n, j.sends ? j.pL : nullptr, j.sends ? j.pR : nullptr, mixBus->trackPost (t));   // [merge] volume / pan
        j.mix = true;
        // [optaudio] the usual case of stage 2 (no gain ramp, the track straight to the master, no recorder / RENDER / USB tap): what
        // concerns this track alone is done here, on its core - mute gain, send gain, meter, EMBERLINE copy - and stage 2 only adds
        const float g = audible ? 1.0f : 0.0f;
        j.ready = muteGain[t] == g && (! j.sends || sendG[t] == j.sTarget) && ! killOn && ! (resNow >> t & 1u) && outRoute[t].load (std::memory_order_relaxed) < 0 && pcPlainTaps;
        if (! j.ready) return;
        if (g != 1.0f) { simd::scale (L, g, n); simd::scale (R, g, n); }
        if (j.sends) for (float* p : { j.pL, j.pR }) { if (g != 1.0f) simd::scale (p, g, n); simd::scale (p, j.sTarget, n); }
        j.pkL = simd::peak (L, n); j.pkR = simd::peak (R, n);
        if (auto* vb = vbanTap.load (std::memory_order_relaxed)) vb->trackPiece (t, pieceAt, L, R, n, 1.0f);
        sendG[t] = j.sTarget;
    }

    // [lfosend] track t's send gain for this piece: SEND AMOUNT (its step lock wins over the knob) + this block's SEND
    // modulation from the mod bus (renderTrackDry ran bus.block just before, same thread): LFO DEST 1 / DEST 2 / ENV add
    // (amount x 127, the knob's whole range: depth 63 = +-127, as stock's FX LFO adds in the normalised domain),
    // aftertouch / touch strip / motion lanes set an absolute value (weight w), clamp 0..127, then the knob's law
    // (mix::sendAmountGainF). The caller ramps sendG -> target across the piece (no zipper); PRE / POST stays the tap's.
    // Before this fix the bus wrote the SEND entry (ext[t]) but nothing read it: LFO -> SEND AMOUNT did nothing on
    // sample / THRU / plug-in tracks (MIDI tracks: their MIXER CC path, OutCore::mixTick, unchanged).
    float sendTarget (int t) const
    {
        const int base = mixBus->sendOf (t, voices->hitSendAmount (t));
        const mod::ExtEntry* e = voices->bus.ext[t].find (mod::Send);
        if (e == nullptr || (e->add == 0.0f && e->w <= 0.0f)) return mix::sendAmountGain (base);   // unmodulated: as before
        float v = (float) base / 127.0f;
        if (e->w > 0.0f) v += e->w * (e->abs - v);
        v += e->add;
        v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        return mix::sendAmountGainF (v * 127.0f);
    }

    ProjectInfo* project = nullptr;
    std::atomic<bool> playing { false }, stopAll { false }, padPending[16] {};
    std::atomic<double> padDue[16] {}, monoPos { 0.0 }, skipMono[16] {};   // [quantfx3] live quantize
    std::atomic<int> skipStep[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    double nextDue = -1.0;                                               // [quantfx3] UI thread only
    uint32_t liveSkipCount = 0;                                          // [quantfx3] audio thread (tests read it)
    std::atomic<float> padVelocity[16] {};
    std::atomic<int> displayStep { -1 }, linkBeat { 0 }, linkStep { 0 };   // [clockfix] linkStep = step in bar + 1
    std::atomic<double> linkStepT { 0.0 }, startT { 0.0 };
    std::atomic<uint32_t> xyMask { 0xffffu };                              // [xyroute]
    double startCatchUp = 0.0, phaseOwe = 0.0;                             // [clockfix] audio thread: steps the lock still owes
public:
    std::atomic<int> startLateUs { -1 };                                   // [clockfix] how late the last MIDI START began (us)
    std::atomic<int> lockSnaps { 0 };                                      // [clockfix] phase-lock snaps (an error over 2 steps)
    std::atomic<float> lastSnapSteps { 0.0f };
    std::atomic<float> startErr[16] {};                                    // [clockfix] diag: the lock's error, first 16 steps
    std::atomic<int> startErrN { 16 };
private:
    std::atomic<double> tempo { 120.0 };
    std::atomic<bool> linkSynced { false }, waitDownbeat { false }, startNow { false };
    std::atomic<int> linkMode { 2 }, startPos { 0 };
    std::atomic<LinkSync*> ableton { nullptr };
public:
    // [linkfollow] set by the UI while the Ableton Link session has peers: the SP-16 follows (Live leads the tempo,
    // user 2026-12-16), nothing here (encoder, TAP, scene / section tempos) pushes a tempo into the session
    void setLinkFollow (bool on) { linkFollow.store (on); }
    bool isLinkFollowing() const { return linkFollow.load(); }
private:
    std::atomic<bool> linkFollow { false };
    std::atomic<midi::Link*> midiLink { nullptr };                           // [midi]
    std::atomic<uint32_t> blocksDone { 0 };
    motion::Player motionPlay;                                           // [motionrec]
    motion::Out motionOut;                                               // [motionrec] audio thread (the mod bus reads it)
    std::atomic<float> meterL { 0.0f }, meterR { 0.0f };
    // [trackmenu] mixer state (see setMuteSolo / setMasterVolume / takeTrackPeaks)
    static constexpr int kScratch = 256;
    // [instruments] INSTRUMENT tracks render BEFORE stage 1, on the audio thread: their voices go to the pool's cores
    // (E16Instrument: mc::Pool::runJobs, summed in slot order), which cannot happen inside a track job (no nesting).
    // The MOD matrix reaches each engine parameter as destination 2000 + its index (mod::KInst): the track's ext frame
    // from its last bus block (one piece late, <= 1.45 ms), added in the parameter's normalised range like GRAIN.
    uint32_t pcInst = 0;
    std::unique_ptr<float[]> instBuf { new float[16 * 2 * kScratch] () };   // heap: tests keep Engine on the stack
    float* instL (int t) { return instBuf.get() + (size_t) t * 2 * kScratch; }
    float* instR (int t) { return instL (t) + kScratch; }
    std::atomic<const InstLockTable*> instLocks[16] {};
    e16::Instrument* instOf (int t) const
    {
        const plug::Instance* p = ptr (plugInst[t]);
        return p != nullptr ? e16clap::instrumentOf (p->clapPlugin()) : nullptr;
    }
    // [instsched] true: INSTRUMENT tracks render inside the track pass (trackJob), false: the phase-1 pre-pass (tests A/B)
    bool instInPass = true;
public:
    void setInstrumentsInPass (bool on) { instInPass = on; }                      // [instsched] tests / bench: A / B
private:
    // the pads' pressure (MIDI IN's too) on every note of the track: ELEMENTS' PRESSURE > (it came from MIDI IN only)
    float padPressSeen[16] {};
    void padPress (int t, e16::Instrument* I) { const float p = voices->bus.atPress (t); if (p != padPressSeen[t]) { padPressSeen[t] = p; I->pressure (-1, p); } }
    // the per-piece setup of an instrument (the track's own state only: safe in its track job on any core)
    float handSeen[16] {};
    void plugBend (int t, plug::Instance* p)      // [handbend] a plug-in: as MIDI pitch bend, +-2 semitones full scale; sent when it moves
    {
        const float c = voices->bus.handCent (t); if (c == handSeen[t]) return;
        handSeen[t] = c; p->bend (8192 + (int) std::lround (c * (8192.0f / 200.0f)), pluginChannel (t));
    }
    void instPrepare (int t, e16::Instrument* I)
    {   // (I->track: set by instPrePass on the audio thread before the pass)
        I->setHandBend (voices->bus.handCent (t) * 0.01f);                          // [handbend]
        const mod::ExtFrame& x = voices->bus.ext[t];
        bool any = false;                                                           // [optaudio] no entry for it now nor last
        for (int i = 0; i < x.n; ++i) any |= x.e[i].id >= mod::InstFirst && x.e[i].id <= mod::InstLast;   // time: all offsets are 0 already
        const auto& arm = voices->bus.arm[t];                                       // [eucsq] straight from its step: this very piece
        any |= arm.dest >= mod::InstFirst && arm.dest <= mod::InstLast && arm.v != 0.0f;
        padPress (t, I);
        const bool walk = any || instMods[t] || I != instSeen[t];
        instMods[t] = any; instSeen[t] = I;
        if (walk) for (int i = 0, np = I->paramCount(); i < np; ++i)
        {
            const mod::ExtEntry* e = x.find (mod::InstFirst + I->destOffset (i));
            float m = 0.0f;
            if (e != nullptr)
            {
                m = e->add;
                if (e->w > 0.0f) m += e->w * (e->abs - e16_to_norm (&I->param (i), I->base (i)));
            }
            if (arm.dest == mod::InstFirst + I->destOffset (i)) m += arm.v;         // [eucsq]
            I->setMod (i, m);
        }
        if (I->followsKey()) I->setKey (gkE16Key (t, pieceAt));
    }
    bool instMods[16] {};                                                          // [optaudio] instPrepare
    const e16::Instrument* instSeen[16] {};
    void instPrePass (int n)
    {
        pcInst = 0;
        if (pcPlug == 0) return;
        for (int t = 0; t < 16; ++t)
        {
            if (! (pcPlug >> t & 1u) || hold[t].load()) continue;
            plug::Instance* const pin = ptr (plugInst[t]);
            if (pin == nullptr) continue;
            e16::Instrument* const I = e16clap::instrumentOf (pin->clapPlugin());
            if (I == nullptr) continue;
            I->track = t;                                                           // (audio thread, once a piece)
            I->hostCh.store (pluginChannel (t), std::memory_order_relaxed);              // [instpads]
            if (instInPass) continue;                                               // [instsched] it renders in its track job
            const mod::ExtFrame& x = voices->bus.ext[t];
            for (int i = 0, np = I->paramCount(); i < np; ++i)
            {
                const mod::ExtEntry* e = x.find (mod::InstFirst + I->destOffset (i));   // 2000 + position / 2064 + host
                float m = 0.0f;
                if (e != nullptr)
                {
                    m = e->add;
                    if (e->w > 0.0f) m += e->w * (e->abs - e16_to_norm (&I->param (i), I->base (i)));
                }
                if (voices->bus.arm[t].dest == mod::InstFirst + I->destOffset (i)) m += voices->bus.arm[t].v;   // [eucsq]
                I->setMod (i, m);
            }
            pin->setPieceAt ((uint32_t) pieceAt);
            padPress (t, I); I->setHandBend (voices->bus.handCent (t) * 0.01f);
            if (I->followsKey()) I->setKey (gkE16Key (t, pieceAt));                 // [globalkey] its generator's key
            pin->process (instL (t), instR (t), (uint32_t) n, transportOf (t), nullptr, nullptr);
            pcInst |= 1u << t;
        }
    }
    void applyInstLocks (int t, int step)
    {
        e16::Instrument* const I = instOf (t);
        if (I == nullptr) return;
        I->clearLocks();
        const InstLockTable* tb = instLocks[t].load (std::memory_order_acquire);
        if (tb == nullptr) return;
        auto it = std::lower_bound (tb->e.begin(), tb->e.end(), step, [] (const InstLockTable::E& a, int s) { return a.step < s; });
        for (; it != tb->e.end() && it->step == step; ++it) I->setLock (I->indexOf (it->id), it->v);
    }
    // ---- [eucsq] the euclidean squeeze (SeqCore.h seq::Move, docs/EUCLID_SQUEEZE.md), audio thread ----
    struct ArmState { bool live = false; int16_t dest = -1; float level = 0.0f; } armSt[16];
    static int instParam (const e16::Instrument* I, const char* key)      // (no allocation)
    {
        for (int i = 0, n = I->paramCount(); i < n; ++i) if (std::strcmp (I->param (i).key, key) == 0) return i;
        return -1;
    }
public:
    mod::Bus::Arm squeezeNow (int t) const { return voices->bus.arm[t & 15]; }   // tests
    // where AUTO goes on track t: a drum's SQUEEZE, the PITCH of a sample / an instrument, a MIDI track's PITCH BEND slot
    // or its first assigned CC; None on another plug-in. Any thread that may look at the track's plug-in.
    int squeezeAuto (int t, const midi::Link* ml) const
    {
        t &= 15;
        if (const e16::Instrument* I = instOf (t); I != nullptr)
        {
            const int i = instParam (I, "squeeze");
            return i >= 0 ? mod::InstFirst + I->destOffset (i) : mod::Pitch;
        }
        if (pluginMask.load (std::memory_order_relaxed) >> t & 1u) return mod::None;
        if (ml != nullptr && ml->tracks[t].isMidi.load())
        {
            for (int j = 0; j < midi::kSlots; ++j)
                if (const uint32_t w = ml->tracks[t].slot[j].load (std::memory_order_relaxed); (w & 7u) != midi::SlotNone && (w & midi::kSlotActive)) return mod::midiSlotDest (j);
            return mod::None;
        }
        return mod::Pitch;
    }
private:
    bool armLocked (int t, const seq::Event& ev, int dest) const                  // the step has its own lock on it
    {
        const auto& p = *ev.params;
        auto has = [&p] (int id) { return p.lock[id] != seq::kNoLock; };
        if (const int j = mod::midiSlotOf (dest); j >= 0)
            return j < midi::kStockSlots ? has (midi::slotLockId (j)) : midi::laneLock (p.fxLane[j - midi::kStockSlots], seq::kNoLock) != seq::kNoLock;
        switch (dest)
        {
            case mod::Pitch: return has (0);
            case mod::Start: return has (1);
            case mod::LoopStart: return has (2);
            case mod::Length: return has (3);
            case mod::Attack: return has (5);
            case mod::Hold: return has (6);
            case mod::Release: return has (7);                        // (VELOCITY: the generator's own ACCENT / GHOST live there)
            case mod::Volume: return has (0xd) || p.mixLock[0] >= 0;
            case mod::Pan: return has (0xe) || p.mixLock[1] >= 0;
            case mod::Send: return has (0xf) || p.mixLock[2] >= 0;
            case mod::Decay: return has (0x11);
            case mod::Sustain: return has (0x12);
            default: break;
        }
        int v = 0;
        if (dest >= mod::GrainFirst && dest <= mod::GrainLast) { const int k = dest - mod::GrainFirst, id = grn::kLockId0 + (k >> 1); return has (id) && grn::decodeLock (p.lock[id], k, v); }
        if (dest >= mod::WaveFirst && dest <= mod::WaveLast) { const int k = dest - mod::WaveFirst, id = wav::kLockId0 + (k >> 1); return has (id) && wav::decodeLock (p.lock[id], k, v); }
        if (dest >= mod::InstFirst && dest <= mod::InstLast)
        {
            const e16::Instrument* const I = instOf (t);
            const InstLockTable* const tb = instLocks[t].load (std::memory_order_acquire);
            if (I == nullptr || tb == nullptr) return false;
            auto it = std::lower_bound (tb->e.begin(), tb->e.end(), ev.step, [] (const InstLockTable::E& a, int s) { return a.step < s; });
            for (; it != tb->e.end() && it->step == ev.step; ++it) if (I->destOffset (I->indexOf (it->id)) == dest - mod::InstFirst) return true;
            return false;
        }
        fx::DestRef d;
        if (fx::decodeDest (dest, d) && d.slot >= 0 && d.slot < 2 && d.k >= 0 && d.k < 6) { const int32_t w = p.fxLane[d.slot * 6 + d.k]; return w != seq::kNoLock && ! seq::isCcLane (w); }
        return false;
    }
    // a step of a track with a squeeze fires at frame `at` (everything before it is rendered, its note is not started):
    // a strong hit takes the arm to the walk's level, a ghost leaves it; a step's own lock wins while it holds
    void armStep (midi::Link* ml, const seq::Event& ev, int at)
    {
        if (ev.retrig || ev.step < 0 || ev.move == nullptr) return;
        const int t = ev.track & 15;
        const seq::Move& mv = *ev.move;
        auto& st = armSt[t];
        if (! st.live || st.dest != mv.dest) st = { true, mv.dest, 0.0f };
        if (ev.params->velocity > seq::kGhostTop && ! seq::stepNoteless (ev.params->flags)) st.level = ev.level;
        const int dest = mv.dest >= 0 ? mv.dest : squeezeAuto (t, ml);
        const bool own = armLocked (t, ev, dest);
        const float a = own ? 0.0f : st.level * (float) mv.amount / 100.0f;
        auto& arm = voices->bus.arm[t];
        const mod::Bus::Arm was = arm;
        e16::Instrument* const I = instOf (t);
        arm.dest = dest;
        arm.v = dest == mod::Pitch ? std::round (a * 12.0f) : a;       // PITCH: whole semitones, AMOUNT 100 = an octave
        if (I != nullptr && dest >= mod::InstFirst && dest <= mod::InstLast)
            if (const int i = I->indexOfDestOffset (dest - mod::InstFirst); i >= 0 && std::strcmp (I->param (i).key, "squeeze") == 0)
                if (const int r = instParam (I, "range"); r >= 0)      // a drum's SQUEEZE: AMOUNT 100 = as far as its RANGE
                    arm.v = a * (e16_to_norm (&I->param (i), I->effective (r)) - e16_to_norm (&I->param (i), I->param (i).min));
        if (I != nullptr) I->setPitchMod (dest == mod::Pitch ? arm.v : 0.0f);
        if (ml != nullptr && ml->tracks[t].isMidi.load() && notesPass (t, muteMask.load (std::memory_order_relaxed), soloMask.load (std::memory_order_relaxed)))
        {
            const float d = arm.v - (was.dest == dest ? was.v : 0.0f);
            if (const int j = mod::midiSlotOf (dest); j >= 0) { voices->bus.midiAmt[t][j] += d; ml->out.armSlot (at, t, j, voices->bus.midiAmt[t][j], own); }
            else if (dest == mod::Volume) ml->out.armMix (at, t, 0, d * 127.0f);
            else if (dest == mod::Pan) ml->out.armMix (at, t, 1, d * 128.0f);
            else if (dest == mod::Send) ml->out.armMix (at, t, 2, d * 127.0f);
        }
    }
    // once a block, before its steps: the arm goes to rest when the transport stops, the squeeze is switched off or gets
    // another destination, or the next pattern has none (with the same one it stays where it is until the next hit)
    void armKeep()
    {
        const bool run = playing.load (std::memory_order_relaxed) && cur != nullptr;
        for (int t = 0; t < 16; ++t)
            if (armSt[t].live && ! (run && cur->track[t].move.on() && cur->track[t].move.dest == armSt[t].dest))
            {
                armSt[t] = {};
                voices->bus.arm[t] = {};
                if (e16::Instrument* const I = instOf (t)) I->setPitchMod (0.0f);
            }
    }
    static_assert (kScratch <= vc::kMaxBlock, "TrackVoices renders at most kMaxBlock frames per call");
    std::atomic<uint32_t> muteMask { 0 }, soloMask { 0 }, sampleMask { 0xffffu };
    std::atomic<float> masterGain { 1.0f };
    std::atomic<float> trackPeakL[16] {}, trackPeakR[16] {}, pushPeak[16] {};
    float muteGain[16] { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    float sendG[16] {};                                                          // [mixout] send tap
    // [multicore] per-track stage-1 results (cache-line aligned: tracks render on different cores) + the piece context
    struct alignas(64) TrackJob
    {
        float L[kScratch], R[kScratch], pL[kScratch], pR[kScratch];             // post volume / pan; send tap (pre pan)
        float sTarget = 0.0f;
        bool mix = false, sends = false, prof = false, ready = false;            // [optaudio] ready: stage 2 only adds it
        float pkL = 0.0f, pkR = 0.0f;
        int nan = 0;
        double tv = 0.0, tf = 0.0;                                               // audioProfile: voice / FX seconds
    };
    TrackJob job[16];
    int pcN = 0, pcDsfMode = 0, pcDsfTrack = 0;
    bool pcDsfPost = false;
    double pcSps = 0.0;
    uint32_t pcThru = 0, pcAudible = 0;
    // [plugintrack] plug-ins: instances per track, the piece's transport, the song position (beats, audio thread)
    std::atomic<plug::Instance*> plugInst[16] {}, plugFx[16] {};
    // [plugnotes] PLUGIN track notes
    std::atomic<int> plugThru[16] { {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1} };
    std::atomic<uint32_t> capMask { 0 }, capDrops { 0 };
    std::atomic<int> plugCh[16] {};                                  // [plugnotes] track CHANNEL (CLAP 0..15)
    plug::Ring<CapNote, 2048> capRing;
    plug::OutNote plugOut[256];
    struct PlugHeldE { uint32_t id; uint8_t key, ch, a; };              // [multitrack] a = the target track
    PlugHeldE plugHeld[16][32] {};                                   // MIDI FX held notes on a PLUGIN track (id -> key)
    int plugHeldN[16] {};
    uint32_t thruId[16][128] {};                                     // NOTE THRU to MIDI OUT: the held note's out id
    int8_t thruTo[16][128] {};                                       // NOTE THRU: where a key's note-on went (+1, 0 none)
    std::atomic<uint32_t> pluginMask { 0 };
    std::atomic<bool> stopChoke { false };
    // [stopkill] ALL SOUND OFF state (audio thread; killReq from the UI)
    std::atomic<uint32_t> killReq { 0 }, killDone { 0 };
    std::atomic<int> killPhasePub { 0 };
    std::atomic<float> killWorstUs { 0.0f };
    uint32_t killSeen = 0;
    int killPhase = 0, killJob = 0;
    float killG = 1.0f, kgA = 1.0f, kgD = 0.0f;
    bool killOn = false;                                              // this process call scales its outputs
    static constexpr int kKillJobs = 16 * fx::kSlots + 16 + 16 + mix::MixBus::kResetUnits;
    int killStepNo = 0;                                               // the step within job killJob
    // one step of a clearing job: the slots (their effects in ~64 KB steps), the plug-ins / engines (clap reset; an e16
    // engine: its voices + reset_fx), PLUGIN FX, the bus / MASTER effects. Returns the next step, -1 = the job is done.
    int killJobStep (int k, int step)
    {
        if (k < 16 * fx::kSlots) return fx->resetSlotStep (k / fx::kSlots, k % fx::kSlots, step);
        k -= 16 * fx::kSlots;
        if (k < 16) { if (auto* p = ptr (plugInst[k])) p->resetTails(); return -1; }
        k -= 16;
        if (k < 16) { if (auto* p = ptr (plugFx[k])) p->resetTails(); return -1; }
        return mixBus->resetUnitStep (k - 16, step);
    }
    // the clearing steps within the budget (all: every one left, now)
    void killClear (bool all)
    {
        const auto t0 = std::chrono::steady_clock::now();
        while (killJob < kKillJobs)
        {
            const int next = killJobStep (killJob, killStepNo);
            if (next < 0) { ++killJob; killStepNo = 0; } else killStepNo = next;
            if (! all && std::chrono::duration<float, std::micro> (std::chrono::steady_clock::now() - t0).count() >= killBudgetUs()) break;
        }
        const float us = std::chrono::duration<float, std::micro> (std::chrono::steady_clock::now() - t0).count();
        if (us > killWorstUs.load (std::memory_order_relaxed)) killWorstUs.store (us, std::memory_order_relaxed);
    }
    // start of a process call: the phase, this call's gain ramp (kgA + kgD * (i + 1) at frame i)
    void killStep (int n)
    {
        if (const uint32_t r = killReq.load (std::memory_order_acquire); r != killSeen)
        {
            killSeen = r;
            if (killPhase == 0 || killPhase == 3) { killPhase = 1; killJob = 0; killStepNo = 0; }
            mfxFlushAll = true;                                       // MIDI FX: echoes, a LATCHed arp
            previewBuf.store (nullptr, std::memory_order_relaxed);
            metro.silence();
        }
        kgA = killG;
        const bool startReq = startNow.load (std::memory_order_relaxed) || countInReq.load (std::memory_order_relaxed) != 0;
        if (killPhase == 1 || killPhase == 2)
        {
            if (startReq) { killClear (true); killG = 1.0f; killPhase = 0; killDone.fetch_add (1, std::memory_order_release); }   // PLAY: clean, on time
            else if (killPhase == 1) { killG = std::max (0.0f, killG - (float) n / (float) kKillFadeFrames); if (killG == 0.0f) killPhase = 2; }
            else { killClear (false); if (killJob >= kKillJobs) killPhase = 3; }
        }
        else if (killPhase == 3)
        {
            killG = std::min (1.0f, killG + (float) n / (float) kKillOpenFrames);
            if (killG >= 1.0f) { killPhase = 0; killDone.fetch_add (1, std::memory_order_release); }
        }
        kgD = (killG - kgA) / (float) std::max (1, n);
        killOn = kgA < 1.0f || killG < 1.0f;
        killPhasePub.store (killPhase, std::memory_order_relaxed);
    }
    void killApply (float* L, float* R, int n, int at) const
    {
        if (! killOn) return;
        for (int i = 0; i < n; ++i) { const float g = std::max (0.0f, std::min (1.0f, kgA + kgD * (float) (at + i + 1))); L[i] *= g; R[i] *= g; }
    }                           // [sp16conf] the second STOP: choke (SPEC 4.5)
    std::atomic<uint64_t> plugBlocks { 0 };
    uint32_t pcPlug = 0;
    bool pcPlugFx = false;
    clap_event_transport_t pcTransport {}, pcTransportMuted {};
    // [ringout] a muted PLUGIN track's instrument sees a stopped transport: a sequencer of its own (DREAMS' generator, a plug-in's
    // pattern) starts no new notes either; what it plays rings out
    const clap_event_transport_t* transportOf (int t) const { return ringSil >> t & 1u ? &pcTransportMuted : &pcTransport; }
    double plugBeats = 0.0, plugBlockBeats = 0.0, plugBeatsPerFrame = 0.0;
    void pluginTransport (clap_event_transport_t& tr, double beats) const
    {
        tr = {};
        tr.header.size = sizeof tr; tr.header.type = CLAP_EVENT_TRANSPORT; tr.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        tr.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_SECONDS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE
                 | (playing.load (std::memory_order_relaxed) ? CLAP_TRANSPORT_IS_PLAYING : 0u);
        tr.tempo = plugBeatsPerFrame * 60.0 * 44100.0;
        tr.song_pos_beats = (clap_beattime) std::llround (beats * (double) CLAP_BEATTIME_FACTOR);
        tr.song_pos_seconds = (clap_sectime) std::llround (beats * 60.0 / juce::jmax (1.0, tr.tempo) * (double) CLAP_SECTIME_FACTOR);
        const double bar = std::floor (beats / 4.0);
        tr.bar_start = (clap_beattime) std::llround (bar * 4.0 * (double) CLAP_BEATTIME_FACTOR);
        tr.bar_number = (int32_t) bar;
        tr.tsig_num = 4; tr.tsig_denom = 4;
    }
    mc::Pool pool;                                                               // [multicore] (MultiCore.h)
    std::atomic<int> dsfMode { 0 }, dsfTrack { 0 };                                // [mixout] analog filter route
    std::atomic<bool> dsfPost { false };
    std::atomic<float> dsfDrive { 1.0f };
    float dsfTapL[mix::kMaxBlock] {}, dsfTapR[mix::kMaxBlock] {}, dsfRetL[mix::kMaxBlock] {}, dsfRetR[mix::kMaxBlock] {};
    float dsfW = 0.0f, dsfWPrev = 0.0f;
    float dsfGate = 1.0f; bool dsfOpen = true, dsfTapped = false; int dsfStill = 0;                    // [optaudio] the return's noise gate (dsfInsert)
    int dsfFadeN = 64;                                                              // [lowlat] engine block of the last aux                                            // [unitfix3] return weight (audio thread)
    std::atomic<bool> dsfMainPath { false };                                       // [dsfprobe]
    float dsfDg = 1.0f, dsfPhL[mix::kMaxBlock] {}, dsfPhR[mix::kMaxBlock] {};       // [dsfprobe] MAIN DRIVE ramp, PHONES source (MASTER)
    int pieceAt = 0, blockAt = 0;
    // [testerfix] OUT 3-8 (logical outputs 0..5 = DAC slots 0-1 .. 10-11, audio.c) + routes / HP CUE
    float outBuf[kOuts][mix::kMaxBlock] {};
    float resL[mix::kMaxBlock] {}, resR[mix::kMaxBlock] {}; uint32_t resNow = 0;   // [restracks] the recorder's track sum, audio thread
    bool vbFxDirty = false;                                                // [optaudio] the last block had a send return
    float vbFxL[mix::kMaxBlock] {}, vbFxR[mix::kMaxBlock] {};             // [netbus] the block's send return (EMBERLINE)
    int procAt = 0, procN = 0;                                             // [optaudio] procN: frames of this process() call
    bool outsAny = false;
    mix::OutVol outVol;                                                    // [phonesknob]
    mix::PhonesDelay phonesDelay;                                          // [r3fix]
    std::atomic<int> outRoute[16] { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    std::atomic<int> cueSrc { -1 };
    // [sequencer]
    seq::Clock clock;
    seq::Handoff<seq::PatternSnap> liveIn, queuedIn;
    const seq::PatternSnap* cur = nullptr;
    const seq::PatternSnap* next = nullptr;
    seq::Event events[seq::Clock::kMaxEvents];
    bool stepFired[16] {};                                           // [merge] the last step's gate result (retrigs)
    std::atomic<int> playingKey { -1 }, swing { 0 }, adoptions { 0 };
    int latchKey = -1; bool latchPlaying = false;                       // [locks] audio thread: LATCH reset detection
    // [scenecut] scene hand-over (SceneHandover), audio-thread state of this block + what the UI takes afterwards
    int hoAt = -1, hoPreAt = -1; uint32_t hoPreBits = 0;
    const SceneHandover* hoNow = nullptr;
    static constexpr int kHoFade = 2 * vc::kCloseSamples;   // the fade starts this early: close() fades over kCloseSamples
    std::atomic<uint64_t> hoDone { 0 };                     // (scene + 1) << 32 | tracks handed over (takeHandedOver)
    static const SceneHandover* handoverOf (const seq::PatternSnap* s) { return s != nullptr ? dynamic_cast<const SceneHandover*> (s->extra.get()) : nullptr; }
    void applyHandover()
    {   // the changed tracks: what is left of their old sound stops, the new scene's settings take over (no allocation:
        // VoiceParams is plain data, prepared and locked by the UI); their old scene's snapshots are dropped until the
        // UI has posted the new scene (guard)
        const auto* h = hoNow; hoNow = nullptr;
        if (h == nullptr || cur == nullptr) return;
        for (int t = 0; t < 16; ++t)
            if (h->cut >> t & 1u)
            {
                voices->stopTrack (t);
                voices->params[t] = h->params[t];
                voices->guardTrack (t, h->params[t].L);
            }
        hoDone.store ((uint64_t) (uint32_t) (cur->scene + 1) << 32 | h->cut);
    }
    // [patmute] mute memory (see setMuteMemory); pm* below are audio-thread state
    std::atomic<bool> pmOn { false };
    std::atomic<uint64_t> pmTab[4096] {};                 // [patsolo] mutes + solos
    std::atomic<uint64_t> pmDirty[64] {};
    std::atomic<uint32_t> pmGen { 0 };
    std::atomic<int> pmKeyPub { -1 };
    int pmKey = -1;                    // the pattern whose snapshot the live mutes are
    uint32_t pmPre = 0;                // newly muted tracks fading out ahead of the coming hand-over (OR'd into the mix)
    int pmAt = -1; uint32_t pmMask = 0;   // this block: the hand-over frame and the live mutes | solos << 16 from there
    int pmPreAt = -1; uint32_t pmPreBits = 0;
    static constexpr int kPmFade = 220;   // = the mute ramp (1 / 220 per frame, mixPiece)
    // a hand-over from pmKey to `key`: the leaving snapshot is stored now, the new live mask returned (-1: no change)
    // (value = mute mask | solo mask << 16)
    int64_t pmHandOver (int key)
    {
        if (key == pmKey) return -1;
        const int left = pmKey;
        pmKey = key; pmKeyPub.store (key);
        if (! pmOn.load (std::memory_order_relaxed) || left < 0 || left >= 4096 || key < 0 || key >= 4096) return -1;
        const uint32_t mu = muteMask.load() & 0xffffu, so = soloMask.load() & 0xffffu;
        pmTab[left].store ((uint64_t) (kPmSaved | mu) | (uint64_t) (kPmSaved | so) << 32, std::memory_order_relaxed);
        pmDirty[left / 64].fetch_or (1ull << (left % 64));
        const uint64_t e = pmTab[key].load (std::memory_order_relaxed);
        const uint32_t mu1 = ((uint32_t) e & kPmSaved) != 0 ? (uint32_t) e & 0xffffu : mu;
        const uint32_t so1 = ((uint32_t) (e >> 32) & kPmSaved) != 0 ? (uint32_t) (e >> 32) & 0xffffu : so;   // [patsolo]
        return (int64_t) (mu1 | so1 << 16);
    }
    static uint32_t pmAudible (uint32_t mu, uint32_t so) { return ~mu & (so == 0 ? 0xffffu : so) & 0xffffu; }
    // the hand-over mask goes live (between two mix pieces); gains: newly inaudible tracks closed (their fade normally
    // ended at this frame), newly audible ones open at once (so the new pattern's first hit is whole)
    void pmApply (uint32_t ms)                       // mute | solo << 16
    {
        const uint32_t m = ms & 0xffffu, so1 = ms >> 16;
        const uint32_t a0 = audibleMask (muteMask.load() | pmPre, soloMask.load()), a1 = audibleMask (m, so1);   // [multitrack]
        for (int t = 0; t < 16; ++t)
        {
            if ((a0 >> t & 1u) && ! (a1 >> t & 1u)) muteGain[t] = 0.0f;
            if (! (a0 >> t & 1u) && (a1 >> t & 1u)) muteGain[t] = 1.0f;
        }
        muteMask.store (m); soloMask.store (so1);           // [patsolo]
        pmPre = 0;
        pmGen.fetch_add (1);
    }
    bool latchVol[16] {}, latchPan[16] {};                              // [locks] VOLUME / PAN locks held in LATCH mode
    int latchVolV[16] {}, latchPanV[16] {};                             // [locks] their values
    std::atomic<long> passes { 0 };                                       // [songx]
    std::atomic<bool> followStop { false };                               // [songx]
    const seq::PatternSnap* retiredLater = nullptr;
    std::atomic<double> posSteps { 0.0 };
    std::atomic<double> trackPhase { 0.0 };                             // [polylong]
    std::atomic<int> tapLen { 16 };                                  // [qrec] the playing pattern's length (steps)
    std::atomic<smp::InputTap*> inputTap { nullptr };                // [sampling]
    ain::Capture capture;                                             // [integrate] this block's LINE IN
    // [thrupan] a THRU track panned hard to one side plays that input alone (two mono instruments on LINE IN L / R, one track
    // each): the other input is taken off BEFORE the effects. After them it is too late: REVERB, TAPE ECHO, FREEZE VERB,
    // RINGS, CLOUDS mix both sides (a user's report 2026-12-31). Any other pan: both inputs, as stock. ~2 ms ramp, no click.
    // The pan in effect counts (LFO, MOTION), as the track gain after the effects uses it.
    float thruL[16] { 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1 }, thruR[16] { 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1 };
    void thruSide (int t, float* L, float* R, int n)
    {
        float v, pL, pR;
        voices->gainTargets (t, v, pL, pR);
        const auto side = [n] (float* x, float& g, float target)
        {
            if (g == target) { if (g == 0.0f) std::fill (x, x + n, 0.0f); return; }
            for (int i = 0; i < n; ++i) { g = target > g ? juce::jmin (target, g + 0.01f) : juce::jmax (target, g - 0.01f); x[i] *= g; }
        };
        side (L, thruL[t], pL <= 0.0f ? 0.0f : 1.0f);
        side (R, thruR[t], pR <= 0.0f ? 0.0f : 1.0f);
    }
    std::atomic<abpm::Detector*> inputBpm { nullptr };                // [integrate] AUDIO INPUT BPM feed (BpmDetect.h)
    std::atomic<float> inPeakL { 0.0f }, inPeakR { 0.0f };            // [integrate] THRU input meter
    std::atomic<uint32_t> thruMask { 0 };                             // [integrate] THRU tracks
    std::atomic<uint32_t> lfoLive { 0 };                             // [lfofix] note tracks' live notes since the last block
    std::atomic<bool> hold[16] {};                                   // [project] track hold (see holdTrack)
    std::atomic<const pcm::View*> previewBuf { nullptr };             // [project] preview request ([pcm] a view)
    std::atomic<int> previewGen { 0 };
    std::atomic<double> previewRate { 1.0 };
    std::atomic<float> previewGain { 1.0f };
    std::atomic<bool> previewDone { true };
    std::atomic<int> pvShown { -1 };                                  // [pbplay] the preview's frame after the last block
    const pcm::View* pvBuf = nullptr;                                // audio thread's copy [pcm]
    int previewSeen = 0;
    double pvPos = 0.0, pvRate = 1.0;
    float pvGain = 1.0f;
    std::atomic<ExtraSource*> extraSource { nullptr };                     // [chop]
    std::atomic<bool> previewPhones { false };                             // [files]
    std::atomic<rnd::Tap*> renderTap { nullptr };                          // [files]
    std::atomic<vban::Tap*> vbanTap { nullptr };                           // [vban]
    bool auxRuns = false;                                                  // [dsfline] audio thread: aux() follows render()
    vban::Tap* vbPendTap = nullptr;                                        // [dsfline] master frames owed to EMBERLINE by aux()
    int vbPendAt = 0, vbPendN = 0;
    std::atomic<usbaudio::Tap*> usbTap { nullptr };                        // [usbaudio] USB AUDIO OUT
    usbaudio::Tap* usbPendTap = nullptr;                                   // [usbaudio] master frames owed by aux()
    int usbPendAt = 0, usbPendN = 0;
    rnd::Tap* rtPendTap = nullptr;                                         // [dsfline] master frames owed to RENDER AUDIO
    int rtPendAt = 0, rtPendN = 0;
    std::atomic<jam::Recorder*> jamRec { nullptr };                        // [jamrec]
    int jamPendAt = 0, jamPendN = 0;
    std::atomic<DiagRecorder*> diagRec { nullptr };                        // [diagrec]
    std::atomic<uint32_t> chainMask { 0 };                                 // [opt] tracks that ran their chain (log)
public:
    uint32_t takeChainMask() { return chainMask.exchange (0, std::memory_order_relaxed); }
private:
    float pvPhL[mix::kMaxBlock] {}, pvPhR[mix::kMaxBlock] {};            // [files] audio thread: render -> aux
    int pvPhonesN = 0;
    bool pvPhPiece = false;                                               // [filesroot] mixPreview filled pvPh this piece

    // [wave] WAVE tables (Wave.h), UI thread only. One per WAVE track, keyed by what it was made from (the sample, its
    // region, FRAME SIZE): a VOLUME or POSITION turn reuses it, START / LENGTH / FRAME SIZE / a new sample rebuild it.
    // Small tables (<= 2 frames, ~8 ms on the unit at worst) are built at once; bigger ones on a worker thread (one per track
    // at a time; a newer request waits for it), the old table playing until the new one is posted. A replaced table
    // stays alive until the audio thread has finished two more blocks (it may be inside one with the old snapshot).
    struct WaveSlot
    {
        std::shared_ptr<const wav::Table> cur;
        std::weak_ptr<SampleData> src;              // weak: no ABA on a freed and reused sample buffer
        int64_t start = -1, len = -1; int size = -1;
        bool building = false;
    };
    WaveSlot waveSlot[16];
    const void* lockedL[16] {};                                                  // [multicore] sample last locked ([pcm] any format)
    const float* lockedLow[16] {};
    std::vector<std::pair<std::shared_ptr<const wav::Table>, uint32_t>> waveRetired;
    std::shared_ptr<int> waveAlive { std::make_shared<int> (0) };

    const wav::Table* waveTable (int t, const vc::VoiceParams& p)
    {
        auto& s = waveSlot[t];
        const auto& tr = project->tracks[t];
        auto sample = tr.sample;
        const int size = p.waveKnob[wav::FrameSize];
        if (sample == nullptr || p.L == nullptr) { retireWave (t); return nullptr; }
        const bool same = s.cur != nullptr && ! s.src.expired() && s.src.lock() == sample && s.start == p.start && s.len == p.length && s.size == size;
        if (same || s.building) return s.cur.get();                // (a build in flight re-checks the key when it ends)
        const int64_t len = std::max<int64_t> (2, std::min<int64_t> (p.length, p.frames - p.start));
        const int64_t fl = wav::frameLen (size, len);
        const int64_t frames = std::min<int64_t> (wav::kMaxFrames, std::max<int64_t> (1, len / std::max<int64_t> (1, fl)));
        const void* L = p.L; const void* R = p.R; const int fmt = p.fmt;                       // [pcm] native sample
        const int64_t total = p.frames, st = p.start, ln = p.length;
        if (frames <= 2)
        {
            std::shared_ptr<const wav::Table> nt (wav::build (L, R, fmt, total, st, ln, size).release());
            setWave (t, nt, sample, st, ln, size);
            logLine ("WAVE track " + juce::String (t + 1) + " table " + juce::String (nt ? nt->frames : 0) + " frames of "
                     + juce::String ((int) fl) + " (" + wav::frameSizeName (size) + "), built at once");
            return s.cur.get();
        }
        s.building = true;
        std::weak_ptr<int> alive = waveAlive;
        std::thread ([this, alive, t, sample, L, R, fmt, total, st, ln, size]
        {
            thread_role ("worker");                                         // [pretest] role
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            std::shared_ptr<const wav::Table> nt (wav::build (L, R, fmt, total, st, ln, size).release());   // `sample` keeps L / R alive
            const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
            juce::MessageManager::callAsync ([this, alive, t, sample, nt, st, ln, size, ms]
            {
                if (alive.expired()) return;
                waveSlot[t].building = false;
                if (project == nullptr || project->tracks[t].sample != sample) { trackChanged (t); return; }
                setWave (t, nt, sample, st, ln, size);
                logLine ("WAVE track " + juce::String (t + 1) + " table " + juce::String (nt ? nt->frames : 0)
                         + " frames, " + juce::String ((int) ((nt ? nt->bytes() : 0) / 1024)) + " KB, built in " + juce::String (ms, 1) + " ms");
                trackChanged (t);                                  // posts it (or starts the next build if the key moved on)
            });
        }).detach();
        return s.cur.get();
    }
    void setWave (int t, std::shared_ptr<const wav::Table> nt, const std::shared_ptr<SampleData>& sample, int64_t st, int64_t ln, int size)
    {
        auto& s = waveSlot[t];
        if (s.cur != nullptr) waveRetired.emplace_back (s.cur, blocksDone.load());
        if (nt != nullptr) threads_mlock_new();                                   // [multicore] the new table locked first
        s.cur = std::move (nt); s.src = sample; s.start = st; s.len = ln; s.size = size;
    }
    void retireWave (int t)
    {
        auto& s = waveSlot[t];
        if (s.cur != nullptr) waveRetired.emplace_back (s.cur, blocksDone.load());
        s.cur.reset(); s.src.reset(); s.start = s.len = -1; s.size = -1;
    }
    void pruneWaveTables()
    {
        const uint32_t now = blocksDone.load();
        waveRetired.erase (std::remove_if (waveRetired.begin(), waveRetired.end(),
                                           [now] (const auto& r) { return now - r.second >= 3; }), waveRetired.end());
    }
};
