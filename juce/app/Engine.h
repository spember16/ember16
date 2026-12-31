// Playback engine (audio thread): step sequencer + the sample voices (Voice.h: envelope, gate/one-shot, loop, reverse,
// choke, retrigger fade, LFO, RESMPL / M.TMP). Track parameters reach the audio thread as snapshots (trackChanged).
#pragma once
#include "Project.h"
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
#include "Vban.h"                                                       // [vban] NETWORK AUDIO
#include "mix/MixBus.h"                                                   // [mixout] send / master buses
#include "mix/OutVol.h"                                                   // [phonesknob] output-volume pot
#include "Sampler.h"                                                      // [sampling]
#include "AudioInput.h"                                                   // [integrate] one input per block
#include "BpmDetect.h"                                                    // [integrate] AUDIO INPUT BPM
#include "AudioProbe.h"                                                   // [unitfix] per-block profile hooks
#include "MultiCore.h"                                                   // [multicore] tracks on several cores
#include "plugin/ClapHost.h"                                              // [plugintrack] CLAP plug-ins
#include "mfx/Sink.h"                                                     // [midifx] MIDI FX chains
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
    Engine() { voices->fxMod = fx.get(); voices->bus.motion = &motionOut;   /* [motionrec] */ ain::setSource (&capture); pool.bind (&Engine::trackJob, this); }   // [multicore] bind   // [integrate] THRU tracks read `capture`                          // [merge] the mod bus drives the FX host's params
    ~Engine() { pool.stop(); }                                          // [multicore] helpers gone before the engine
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
    metro::Metronome& metronome() { return metro; }             // [system] settings (UI thread writes the atomics)
    // [system] PATTERN QUANTIZE: 0 STEP, 1 BAR, 2 PATTERN (stock default; the pattern end)
    void setPatternQuantize (int q) { patternQuant.store (q); }
    void setChainActive (bool on) { chainActive.store (on); }   // [system] chains keep the pattern-end hand-over (UNVERIFIED stock)
    void stop()
    {
        countInReq.store (0); countCancel.store (true);         // [system]
        waitDownbeat.store (false);
        if (auto* a = ableton.load(); a != nullptr && ! linkSynced.load()) a->requestPlay (false);
        playing.store (false); stopAll.store (true);
    }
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
        const int d = nudgeDir.load();
        if (d == 0 || linkSynced.load() || ableton.load() != nullptr) return tempo.load();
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
        const double t0 = juce::Time::getMillisecondCounterHiRes();             // [pads] CPU meter
        e->pool.beginBlock (n / 44100.0);                                       // [multicore] deadline, early wake-up
        e->capture.beginBlock (n);                                              // [integrate] the one pull of the block
        if (e->vbanTap.load (std::memory_order_relaxed) != nullptr)             // [netbus] FX return of this block (mixPiece fills)
        { std::fill (e->vbFxL, e->vbFxL + juce::jmin (n, mix::kMaxBlock), 0.0f); std::fill (e->vbFxR, e->vbFxR + juce::jmin (n, mix::kMaxBlock), 0.0f); }
        if (e->capture.available())
        {
            if (auto* d = e->inputBpm.load (std::memory_order_relaxed)) d->feed (e->capture.left(), e->capture.right(), n);   // [integrate] AUDIO INPUT BPM (a copy, only while shown)
            const float* a = e->capture.left(); const float* b = e->capture.right();
            float pl = 0.0f, pr = 0.0f;
            for (int i = 0; i < n && i < ain::kMaxBlock; ++i) { pl = std::max (pl, std::abs (a[i])); pr = std::max (pr, std::abs (b[i])); }
            float o = e->inPeakL.load(); while (pl > o && ! e->inPeakL.compare_exchange_weak (o, pl)) {}
            o = e->inPeakR.load(); while (pr > o && ! e->inPeakR.compare_exchange_weak (o, pr)) {}
        }
        auto* const rt = e->renderTap.load (std::memory_order_acquire);         // [files] RENDER AUDIO
        const juce::int64 left = rt != nullptr && rt->started.load (std::memory_order_relaxed) && rt->stopAt > 0 && e->playing.load()
                                     ? rt->stopAt - rt->frames.load (std::memory_order_relaxed) : (juce::int64) n;
        if (e->outsAny) { for (auto& o : e->outBuf) std::fill (o, o + juce::jmin (n, mix::kMaxBlock), 0.0f); e->outsAny = false; }   // [testerfix]
        e->procAt = 0;
        if (left > 0 && left < n)                                                // the render length ends inside this block:
        {                                                                        // the sequencer stops exactly there, voices ring on
            e->process (L, R, (int) left);
            e->procAt = (int) left;                                              // [testerfix] OUT 3-8 offset
            rt->pushBlock (L, R, (int) left);
            e->vbanPush (L, R, 0, (int) left);                                   // [vban]
            e->playing.store (false);
            e->process (L + left, R + left, n - (int) left);
            rt->pushBlock (L + left, R + left, n - (int) left);
            e->vbanPush (L + left, R + left, (int) left, n - (int) left);         // [vban]
        }
        else
        {
            e->process (L, R, n);
            e->vbanPush (L, R, 0, n);                                            // [vban]
            if (rt != nullptr)
            {
                if (e->playing.load()) rt->started.store (true, std::memory_order_relaxed);
                if (rt->started.load (std::memory_order_relaxed)) rt->pushBlock (L, R, n);
                if (left <= 0 && rt->stopAt > 0 && e->playing.load()) e->playing.store (false);
            }
        }
        if (auto* tap = e->inputTap.load())                                     // [sampling] input, recorder, monitor
        {
            const double spBeat = 60.0 * 44100.0 / std::max (1.0, e->tempo.load());
            const double ps = e->posSteps.load() - n * 4.0 / spBeat;            // posSteps = this block's end
            const double inBeat = std::fmod (std::fmod (ps, 4.0) + 4.0, 4.0);
            tap->process (L, R, n, e->playing.load(), inBeat < 1e-6 ? 0.0 : (4.0 - inBeat) / 4.0 * spBeat, e->capture.left(), e->capture.right());
        }
        {
            const double load = (juce::Time::getMillisecondCounterHiRes() - t0) / (n * 1000.0 / 44100.0);
            e->cpuSum.store (e->cpuSum.load() + load); e->cpuN.store (e->cpuN.load() + 1);
            if (load > e->cpuPeak.load()) e->cpuPeak.store (load);
        }
        e->pool.endBlock();                                                     // [multicore] per-core figures -> profile
        e->blocksDone.fetch_add (1);
        audio_set_playing (e->playing.load() ? 1 : 0);                          // [unitfix] profile: playing blocks
        float pl = 0.0f, pr = 0.0f;                                   // master peaks for the level meter
        for (int i = 0; i < n; ++i) { pl = std::max (pl, std::abs (L[i])); pr = std::max (pr, std::abs (R[i])); }
        float o = e->meterL.load();
        while (pl > o && ! e->meterL.compare_exchange_weak (o, pl)) {}
        o = e->meterR.load();
        while (pr > o && ! e->meterR.compare_exchange_weak (o, pr)) {}
    }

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
    // [chop] an extra preview source on the master after the BROWSE preview (UTILITY > APPS > CHOP's streamed player):
    // render() adds n frames, audio thread, no locks / allocation. Set nullptr + waitAudioBlock() twice before freeing.
    struct ExtraSource { virtual ~ExtraSource() = default; virtual void render (float* L, float* R, int n) noexcept = 0;
                         virtual bool followsPreviewMonitor() const noexcept { return false; } };   // [filesroot] true: BROWSE's MONITOR setting (Headphones = PHONES only)
    void setExtraSource (ExtraSource* s) { extraSource.store (s, std::memory_order_release); }
    // [files] BROWSE > SETTING monitor: true = the preview plays on the headphones only (not the master)
    void setPreviewPhones (bool on) { previewPhones.store (on); }
    // [files] RENDER AUDIO: the tap records master / tracks while playing (nullptr = off; wait two blocks before freeing)
    void setRenderTap (rnd::Tap* t) { renderTap.store (t, std::memory_order_release); }
    // [vban] audio thread: this process() call's master + OUT 3-8 (outBuf from offset `at`) into the VBAN streams
    void vbanPush (const float* L, const float* R, int at, int n)
    {
        if (auto* d = diagRec.load (std::memory_order_acquire)) d->push (L, R, n, playing.load (std::memory_order_relaxed));   // [diagrec]
        auto* vb = vbanTap.load (std::memory_order_acquire);
        if (vb == nullptr || at + n > mix::kMaxBlock) return;
        const float* outs[kOuts];
        for (int c = 0; c < kOuts; ++c) outs[c] = outBuf[c] + at;
        vb->pushBlock (L, R, outs, kOuts, n);
    }
    void setVbanTap (vban::Tap* t) { vbanTap.store (t, std::memory_order_release); }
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
    uint32_t muteBits() const { return muteMask.load(); }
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
    uint32_t pluginTracks() const { return pluginMask.load(); }
    uint64_t pluginBlocks() const { return plugBlocks.load (std::memory_order_relaxed); }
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
    void watchLfo (int t) { voices->watchLfo (t); }                                     // [fxanim] LFO tile trace
    float lfoShownValue() const { return voices->lfoShownValue(); }                     // [fxanim]
    bool readGrain (grn::View& v) const { return voices->readGrain (v); }
    bool readWave (wav::View& v) const { return voices->readWave (v); }        // [wave] (the same watched track)
    int trackPlayFrame (int t) const { return voices->playPosition (t & 15); }   // [pbplay] playhead: file frame, -1 none

private:
    std::unique_ptr<vc::TrackVoices> voices { std::make_unique<vc::TrackVoices>() };   // ~0.1 MB + 263 KB per M.TMP track (B6)
    mod::mx::Pad xyPad;                                                         // [modmatrix] the ONE global XY pad (UI writes x / y / touch)
    std::unique_ptr<fx::Host> fx { std::make_unique<fx::Host>() };                     // [fxframe] insert FX chains
    std::unique_ptr<mix::MixBus> mixBus { std::make_unique<mix::MixBus>() };           // [mixout] send / master buses
public:
    mod::mx::Pad& xy() { return xyPad; }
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
        const int mode = e->dsfMode.load (std::memory_order_relaxed);
        const float dg = e->dsfDrive.load (std::memory_order_relaxed);
        n = juce::jmin (n, mix::kMaxBlock);
        // [unitfix3] watchdog: the return is used only while audio.c says it is live (ring primed and healthy,
        // src/loopring.h); otherwise the dry signal - crossfaded over ~6 ms both ways (an underrun's own block is zeros at
        // the old weight: a ~6 ms dip, then dry)
        const float w0 = e->dsfW, wT = mode != 0 && audio_loop_live() ? 1.0f : 0.0f;
        const float w1 = wT > w0 ? juce::jmin (wT, w0 + (float) n / 256.0f) : juce::jmax (wT, w0 - (float) n / 256.0f);
        e->dsfW = w1;
        e->dsfWPrev = w0;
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
            for (int i = 0; i < n; ++i) { sdL[i] = e->dsfTapL[i] * dg; sdR[i] = e->dsfTapR[i] * dg; e->dsfRetL[i] = rtL[i]; e->dsfRetR[i] = rtR[i]; }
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
        voices->chokeQuiet = ~pmAudible (muteMask.load (std::memory_order_relaxed), soloMask.load (std::memory_order_relaxed)) & 0xffffu;   // [stockgaps]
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
        o.gateSamples = gateSamples;
        noteOn (t, &o);
    }
    void noteOff (int t)
    {
        if (pluginMask.load() >> t & 1u) { if (auto* p = plugInst[t].load (std::memory_order_acquire)) p->releaseHeld(); return; }   // [plugintrack]
        voices->noteOff (t);
    }
    // [duckmute] user 2026-12-08: "Ducker seems to be persistent when the source is muted": a hit on a muted track (or one
    // silenced by another track's SOLO) makes no sound, so it no longer triggers a DUCKER whose SOURCE it is (track
    // slots and bus slots); a duck already running releases on its own
    void duckSources (int t)
    {
        if (! (pmAudible (muteMask.load (std::memory_order_relaxed) | pmPre, soloMask.load (std::memory_order_relaxed)) >> t & 1u)) return;
        fx->noteOn (t);
        mixBus->noteOn (t);
    }
    // [plugintrack] a hit on a PLUGIN track: key 60 + the semitones the hit asks for over the track's own pitch (SCALE pads,
    // a PITCH step lock; a plain pad / step = 60), velocity, a step's gate length (pads: until released)
    void pluginNoteOn (int t, const vc::StepOverrides* o, int key = -1)
    {
        auto* p = plugInst[t].load (std::memory_order_acquire);
        if (p == nullptr) return;
        if (key < 0)
        {
            key = 60;
            if (o != nullptr && o->pitchCent != INT_MIN) key += (int) std::lround ((o->pitchCent - voices->params[t].pitchCent) / 100.0);
        }
        const int vel = o != nullptr && o->velocity > 0 ? o->velocity : 127;
        duckSources (t);                                                                // DUCKER sources, as noteOn
        p->noteOn (key, vel / 127.0, o != nullptr ? o->gateSamples : -1);
        hitMask.fetch_or (1u << t, std::memory_order_relaxed);
    }
    void pluginReleaseAll (bool choke)
    {
        for (int t = 0; t < 16; ++t)
            if (auto* p = plugInst[t].load (std::memory_order_acquire)) { if (choke) p->chokeAll(); else p->releaseAll(); }
    }

    void process (float* L, float* R, int n)
    {
        std::fill (L, L + n, 0.0f);
        std::fill (R, R + n, 0.0f);
        if (project == nullptr) return;
        voices->takeParams();                                                       // [voice] new track snapshots
        xyPad.advance (n, 44100.0);                                                 // [modmatrix] before any track renders
        std::memcpy (voices->bus.padV, xyPad.v, sizeof xyPad.v);
        voices->bus.xyListen = xyMask.load (std::memory_order_relaxed);             // [xyroute]
        fx->beginBlock (tempo.load());                                              // [fxframe] new slots, tempo
        mixBus->beginBlock (tempo.load());                                          // [mixout] bus effect
        if (stopAll.exchange (false)) { voices->stopAll(); pluginReleaseAll (false); mfxFlushAll = true; voices->bus.clearMidiPressure(); }   // [leanings] MIDI IN pressure: stop / load   // [midifx] + chains   // [plugintrack] notes off
        takeSnapshots();
        if (startNow.exchange (false))
        {
            const double t0 = startT.exchange (0.0);
            const double since = t0 > 0.0 ? juce::jlimit (0.0, 0.05, midi::monoNow() - t0) : 0.0;   // [clockfix]
            clock.setPositionSteps (startPos.exchange (0), patLength());          // exactly on the step: its notes play
            phaseOwe = 0.0; startErrN.store (0);
            startCatchUp = since * runTempo() / 15.0;                             // then jump to the master after this block
            startLateUs.store ((int) std::lround (since * 1.0e6));
            playing.store (true);
        }
        auto* const link = ableton.load();
        if (link != nullptr && ! linkSynced.load())
        {   // Ableton Link: session tempo, start/stop on the bar, bar-phase lock
            LinkSync::Block lb { tempo.load(), playing.load(), false, clock.positionSteps() };
            const double before = lb.posSteps;
            const bool wasPlaying = lb.playing;
            link->process (lb, link->now() + std::chrono::microseconds (3000), n / 44100.0);   // ~2 periods out
            if (std::abs (lb.tempo - tempo.load()) > 1.0e-6) tempo.store (lb.tempo);
            if (lb.startOnBar) { clock.reset(); playing.store (true); }
            else if (wasPlaying && ! lb.playing) { playing.store (false); voices->stopAll(); }
            else if (lb.playing && lb.posSteps != before) clock.pullPositionSteps (lb.posSteps, patLength());   // [polylong] tracks keep their phase
        }
        if (const int b = linkBeat.exchange (0))
        {
            if (waitDownbeat.load() && (b == 1 || linkMode.load() == 1)) { waitDownbeat.store (false); clock.reset(); playing.store (true); }
            else if (playing.load())
            {   // phase lock to the master's beat (DjLink.h BeatLock): pull in by half, snap if over two steps out
                const double pos = clock.positionSteps();
                clock.pullPositionSteps (pos + BeatLock::correction (pos, b, linkMode.load() == 2), patLength());   // [polylong]
            }
        }
        if (const int s1 = linkStep.exchange (0); s1 != 0 && playing.load() && ! waitDownbeat.load())
        {   // [clockfix] MIDI clock phase lock per 16th: where the clock is now = its step + the time since that tick.
            // The playhead is STEERED (runs up to 4 % faster / slower until it has made up half the error), never
            // moved: a jump across a step boundary skipped that step or played it twice (unit 2026-12-14: "we skipped
            // some beats"). An error over half a step is not a drift (a start / a jump): it snaps (10 % steering of a
            // one-step start error was an audible ramp, unit 2026-12-14).
            const double since = juce::jlimit (0.0, 0.05, midi::monoNow() - linkStepT.load());
            const double pos = clock.positionSteps();
            double err = (s1 - 1) + since * runTempo() / 15.0 - std::fmod (pos, 16.0);
            while (err > 8.0) err -= 16.0;
            while (err < -8.0) err += 16.0;
            if (const int k = startErrN.load(); k < 16) { startErr[k].store ((float) err); startErrN.store (k + 1); }   // [clockfix] diag
            if (std::abs (err) > 0.5) { clock.pullPositionSteps (pos + err, patLength()); phaseOwe = 0.0; lockSnaps.fetch_add (1); lastSnapSteps.store ((float) err); }
            else phaseOwe = 0.5 * err;
        }
        auto* const ml = midiLink.load();                                    // [midi] clock/transport out, MIDI-in notes
        mfxBegin (n, ml);                                                    // [midifx] chains: new params, countdowns, live notes
        const double monoBlk0 = monoPos.load (std::memory_order_relaxed);    // [quantfx3] where this block starts
        const double monoBlk1 = monoBlk0 + (playing.load() ? n * juce::jmax (20.0, runTempo()) / (44100.0 * 15.0) : 0.0);
        for (int t = 0; t < 16; ++t)                                               // [voice] pads: hit / release
        {
            if (int st = skipStep[t].load (std::memory_order_relaxed); st >= 0 && monoBlk0 > skipMono[t].load() + 1.5)
                skipStep[t].compare_exchange_strong (st, -1);                      // [quantfx3] its pass is over
            if (padPending[t].load (std::memory_order_acquire))                    // [quantfx3] a live-quantized hit waits
                if (const double due = padDue[t].load(); due >= 0.0)
                {
                    if (! playing.load()) { padPending[t].store (false); padSlice[t].store (-1); padCents[t].store (INT_MIN); padRelease[t].store (false); continue; }   // stock: STOP drops it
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
            if (padCut[t].exchange (false)) { voices->cutTrack (t); if (auto* pp = plugInst[t].load (std::memory_order_acquire)) pp->chokeAll(); }   // [pads audit] [plugintrack]
        }
        if (ml != nullptr)
        {
            ml->out.blockBegin (midi::monoNow(), n, 44100.0, 44100.0 * 60.0 / juce::jmax (20.0, runTempo()) / 4.0);   // [pads]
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
                    continue;
                }
                if (ml->tracks[me.track].isMidi.load() && (me.type == midi::InNoteOn || me.type == midi::InNoteOff || me.type == midi::InAllOff))
                {   // [midifx] MidiHub sends a MIDI track's notes here only while its MIDI FX are on
                    mfxMidiIn (ml, me);
                    continue;
                }
                if (pluginMask.load() >> me.track & 1u)                             // [plugintrack] the note as it came
                {                                                                   // (track-trigger notes 0..15 = key 60)
                    const int key = me.note >= 16 && me.note < 128 ? me.note : 60;
                    auto* pp = plugInst[me.track].load (std::memory_order_acquire);
                    if (me.type == midi::InNoteOn) { if (! hold[me.track].load()) { vc::StepOverrides o; o.velocity = juce::jlimit (1, 127, (int) me.velocity); pluginNoteOn (me.track, &o, key); } }
                    else if (me.type == midi::InNoteOff) { if (pp != nullptr) pp->noteOff (key); }
                    else if (me.type == midi::InAllOff) { if (pp != nullptr) pp->chokeAll(); }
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

        audio_stage (0);                                                           // [unitfix] prep: params, handoffs, pads, MIDI in
        profTracks = audio_profile_tracks() != 0;
        // [sequencer] the steps of this block, placed by time (grid + swing + offset, retriggers), then the voices
        // rendered between them
        int ne = 0;
        const double spbNow = 44100.0 * 60.0 / juce::jmax (20.0, runTempo());     // [pads] NUDGE bend
        if (playing.load() && ! wasRunning) clock.markPass();                     // [pads] probability: first pass
        if (playing.load() && ! wasRunning) plugBeats = clock.positionSteps() / 4.0;    // [plugintrack] song position from the start point
        plugBlockBeats = plugBeats;
        plugBeatsPerFrame = runTempo() / 60.0 / 44100.0;
        if (wasRunning && ! playing.load()) voices->bus.clearMidiPressure();     // [leanings] any transport stop (Link, follow STOP)
        wasRunning = playing.load();
        double metroP0 = -1.0;                                                     // [system] metronome
        pmAt = -1; pmPreAt = -1; pmPreBits = 0;                                    // [patmute]
        hoAt = -1; hoPreAt = -1; hoPreBits = 0; hoNow = nullptr;                   // [scenecut]
        if (playing.load())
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
            { const int pq = chainActive.load() ? 2 : patternQuant.load(); clock.quantUnitBeats = pq == 0 ? 0.25 : pq == 1 ? 4.0 : 0.0; }   // [system]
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
                const uint32_t mu = muteMask.load(), so = soloMask.load();
                const uint32_t mu1 = ((uint32_t) e & kPmSaved) != 0 ? (uint32_t) e & 0xffffu : mu;          // [patsolo]
                const uint32_t so1 = ((uint32_t) (e >> 32) & kPmSaved) != 0 ? (uint32_t) (e >> 32) & 0xffffu : so;
                const uint32_t newly = pmAudible (mu, so) & ~pmAudible (mu1, so1);   // newly inaudible tracks
                const double d = clock.framesToHandover (cur, next, spb);
                if (newly != 0 && d >= 0.0 && d - kPmFade < n) { pmPreAt = juce::jmax (0, (int) std::ceil (d - kPmFade)); pmPreBits = newly; }
            }
            if (mfxRun != 0 || mfxShifted != 0) mfxClockShift();                // [midifx] SHIFT earlier: the steps' look-ahead
            ne = clock.advance (n, spb, swing.load(), cur, next, adopted, events);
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
                    if ((uint32_t) m == (muteMask.load() | soloMask.load() << 16) && pmPre == 0 && pmPreAt < 0) pmGen.fetch_add (1);   // same: no split
                    else { pmAt = juce::jlimit (0, n, clock.adoptAt); pmMask = (uint32_t) m; }
                }
            displayStep.store ((int) std::floor (clock.positionSteps() + 1e-9));
            posSteps.store (clock.positionSteps());
            monoPos.store (clock.positionSteps() + (double) clock.loopCount() * juce::jmax (1, patLength()));   // [quantfx3]
            trackPhase.store (clock.phaseBeats());                                 // [polylong] per-track playheads (UI)
        }
        audio_stage (1);                                                           // [unitfix] seq: the clock + step events
        {   // [locks] LATCH locks end when the transport stops / starts or another pattern plays (docs/STEP_LOCKS.md)
            const int key = playingKey.load(); const bool pl = playing.load();
            if (key != latchKey || pl != latchPlaying)
            {
                latchKey = key; latchPlaying = pl;
                fx->clearLatches();
                if (ml != nullptr) ml->out.mixUnlock();                            // [midimixer] MIDI MIXER locks too
                for (int t = 0; t < 16; ++t)
                    if (latchVol[t] || latchPan[t]) { latchVol[t] = latchPan[t] = false; voices->restoreUnlocked (t, false, false); }
            }
        }
        motionPlay.block (playingKey.load(), cur, clock.phaseBeats(), playing.load(), n, motionOut);   // [motionrec] lanes -> values
        mfxRunBlock (ml, ne, spbNow);                                               // [midifx] steps + live notes -> chains
        int done = 0;
        blockAt = 0;                                                                // [mixout]
        // [rlevel] stock (emulator 1.60): a hit WITHOUT a VOLUME / PAN lock sends the track back to its own value from
        // the START of the audio block holding the step; a lock takes effect at the step's sample. Only a hit that
        // surely plays (a PROBABILITY / LFO PROB-MUTE step may not: its restore waits for its noteOn)
        for (int i = 0; i < ne; ++i)
            if (! seq::stepNoteless (events[i].params->flags) && ! events[i].retrig)   // [testerfix] HALF / PARAM: no hit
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
                while (mfxNo < mfxN && mfxHost->merged_()[mfxNo].off <= at) mfxDispatch (ml, mfxHost->merged_()[mfxNo++]);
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
            if (pmAt >= 0 && (pmAt < at || (pmAt == at && (i == ne || events[i].fresh))))
            {
                if (pmAt > done) { mix (L + done, R + done, pmAt - done); done = pmAt; }
                pmApply (pmMask); pmAt = -1;
            }
            if (at > done) { mix (L + done, R + done, at - done); done = at; }
            if (i < ne)
            {
                const auto& ev = events[i];
                if (seq::stepNoteless (ev.params->flags))                         // [tidy3] PARAM [testerfix] + HALF: no trigger
                {
                    // any word 2) and a MIDI track's CC ids (0x80.., +0x204 / +0x244). The playing voice keeps playing.
                    // 0x4 is clear) and HALF's bit 0x1 re-arms an envelope softly when a track setting (+0x46) is on.
                    fx->stepLocks (ev.track, ev.params->fxLane, ev.params->modeBits);
                    const int lt = ev.track & 15;
                    voices->latchHit (lt, ev.params->lock[0xd] != seq::kNoLock ? juce::jlimit (0, 127, (int) ev.params->lock[0xd]) : -1,
                                      ev.params->lock[0xe] != seq::kNoLock ? juce::jlimit (-64, 64, (int) ev.params->lock[0xe]) : INT_MIN);
                    const uint32_t nmu = muteMask.load(), nso = soloMask.load();
                    if (ml != nullptr && ! (nmu >> lt & 1u) && (nso == 0 || (nso >> lt & 1u)))   // (as a hit's: not while muted / soloed out)
                        ml->out.stepLocks (at, ev.track, ev.params->lock, seq::kNoLock, ev.params->fxLane);   // [midiguides] CC / NRPN locks
                    continue;
                }
                if (int st = skipStep[ev.track & 15].load (std::memory_order_relaxed); st >= 0 && ! ev.retrig && ev.step == st   // [quantfx3] a
                    && std::fabs (monoBlk0 + at * runTempo() / (44100.0 * 15.0) - skipMono[ev.track & 15].load()) < 1.5)       // live hit REC'd
                { skipStep[ev.track & 15].compare_exchange_strong (st, -1); ++liveSkipCount; continue; }                   // here: no 2nd sound
                // [mod] LFO PROBABILITY / MUTE + [merge] the step's own percentage (pads) in one roll; a retrig hit
                // needs its step to have fired, then passes the LFO gate again (1.63: every voice fire is gated)
                const bool viaFx = (mfxRun >> (ev.track & 15) & 1u) != 0 && ! mfxDry (ev);   // [midifx] rolled in mfxRunBlock [freeze] dry
                const bool fire = viaFx ? mfxFired[i] : (ev.retrig ? stepFired[ev.track] : true) && voices->bus.stepGate (ev.track, ev.retrig ? 100 : ev.probPct);
                if (! ev.retrig && ! viaFx) stepFired[ev.track] = fire;
                if (! fire) continue;
                // Gate tracks: the note stays down one step (UNVERIFIED: stock's step gate length); [gatehold] a step with
                // a HOLD lock (stock writes the time a REC'd Gate pad was held there) plays its HOLD instead
                start (ev.track, ev.params->velocity, ev.params, ev.params->lock[6] != seq::kNoLock ? (int64_t) -1 : (int64_t) (spbNow / 4.0));
                {   // [locks] LATCH VOLUME / PAN: a hit without its own lock keeps the latched value
                    const int lt = ev.track & 15;
                    voices->latchHit (lt, latchVol[lt] && ev.params->lock[0xd] == seq::kNoLock ? latchVolV[lt] : -1,
                                      latchPan[lt] && ev.params->lock[0xe] == seq::kNoLock ? latchPanV[lt] : INT_MIN);
                }
                fx->stepLocks (ev.track, ev.params->fxLane, ev.params->modeBits);   // [fxframe] FX1/FX2 step locks ([locks] + end modes)
                const uint32_t mu = muteMask.load(), so = soloMask.load();
                const bool audible = ! (mu >> ev.track & 1u) && (so == 0 || (so >> ev.track & 1u));
                if (ml != nullptr && audible)                                       // [midi] MIDI track: its note(s) out
                {                                                                   // (not while muted / soloed out)
                    ml->out.stepLocks (at, ev.track, ev.params->lock, seq::kNoLock, ev.params->fxLane);  // [midiguides] CC / NRPN locks, before the note ([midicc34] + CC3 / CC4 lanes)
                    ml->out.mixStep (at, ev.track, ev.params->mixLock, ev.params->mixLatch);   // [midimixer] MIXER locks at the step
                    const int32_t lv = ev.params->lock[4];                          // step velocity lock, else the track's
                    uint8_t nn[4]; int nk = 0, nlen = 0;                            // [integrate] NOTE dock locks
                    if (viaFx) { hitMask.fetch_or (1u << ev.track, std::memory_order_relaxed); continue; }   // [midifx] notes: the chain
                    if (ml->out.stepNotes (ev.track, ev.params->lock, seq::kNoLock, nn, nk, nlen))
                    {
                        const auto& tk = ml->tracks[ev.track];
                        ml->out.noteAt (at, ml->cfg.chOut[ev.track].load(), nn, nk, lv == seq::kNoLock ? tk.velocity.load() : juce::jlimit (1, 127, (int) lv), nlen, ev.track);   // [midimixer] + track
                        uint32_t packed = 0; for (int j = 0; j < nk; ++j) packed |= (uint32_t) nn[j] << (8 * j);
                        midiNotes[ev.track].store (packed);
                    }
                    else
                    {
                        ml->out.trackStepAt (at, ev.track, lv == seq::kNoLock ? -1 : juce::jlimit (1, 127, (int) lv));
                        midiNotes[ev.track].store (0);
                    }
                    hitMask.fetch_or (1u << ev.track, std::memory_order_relaxed);
                }
            }
        }
        if (retiredLater != nullptr) { retire (retiredLater); retiredLater = nullptr; }   // events above pointed into it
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
        if (ml != nullptr && (++midiModBlocks & 3) == 0)                     // [midiguides] LFO / ENV -> MIDI slots,
            for (int t = 0; t < 16; ++t)
            {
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
                ml->out.modSlots (t, voices->bus.midiAmt[t], mo ? ms : nullptr);   // every 4th block (~5.8 ms)
                ml->out.mixTick (t, voices->bus.mixAmt[t], voices->bus.mixAtV[t], voices->bus.mixAtW[t], mo ? mm : nullptr);   // [midimixer] VOLUME / PAN / SEND CCs
            }
        if (ml != nullptr) midiMuteEdges (ml, n);                                   // [midimixer]
        if (ml != nullptr) while (mfxNo < mfxN) mfxDispatch (ml, mfxHost->merged_()[mfxNo++]);   // [midifx] (none left: offsets < n)
        mfxHost->endBlock();                                                // [midifx]
        if (ml != nullptr) ml->out.blockEnd (playing.load());                // [midi]
        audio_stage (3);                                                           // [unitfix] post: metronome, preview, MIDI out
        if (playing.load()) plugBeats += n * plugBeatsPerFrame;                    // [plugintrack] monotonic while playing
        if (pluginMask.load() != 0)                                                // [plugintrack] per-block cost
            for (int t = 0; t < 16; ++t)
            {
                if (auto* p = plugInst[t].load (std::memory_order_acquire)) p->endBlock();
                if (auto* p = plugFx[t].load (std::memory_order_acquire)) p->endBlock();
            }
        else for (int t = 0; t < 16; ++t) if (auto* p = plugFx[t].load (std::memory_order_acquire)) p->endBlock();
        plugBlocks.fetch_add (1, std::memory_order_relaxed);
    }
    // ---- [midifx] MIDI FX on MIDI / AS-1 tracks (user 2026-11-30: MIDI tracks only; mfx/Core.h is track-type agnostic)
    std::unique_ptr<mfx::Host> mfxHost { new mfx::Host() };
    mfx::MidiHeld mfxMidi;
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
        if (ml != nullptr) for (int t = 0; t < 16; ++t) if (ml->tracks[t].isMidi.load (std::memory_order_relaxed)) m |= 1u << t;
        return m;
    }
    void mfxBegin (int n, midi::Link* ml)
    {
        const double sps = 44100.0 * 15.0 / juce::jmax (20.0, runTempo());
        const uint32_t midiTracks = mfxMidiMask (ml);
        const uint32_t before = mfxRun;
        const double mono = clock.positionSteps() + (double) clock.loopCount() * juce::jmax (1, patLength());   // monotonic steps
        mfxRun = mfxHost->beginBlock (n, sps, mono, playing.load(), midiTracks, mfxScene, clock.positionSteps());
        mfxNo = mfxN = 0;
        const bool stopped = mfxWasPlaying && ! playing.load();
        mfxWasPlaying = playing.load();
        if (ml == nullptr) return;
        for (int t = 0; t < 16; ++t)
        {   // STOP / stop-all / a track that left the chain or is no MIDI track any more: queued notes gone, held MIDI
            // notes get their offs (OutCore's own STOP all-off covers the sent ones as well)
            const bool left = (before >> t & 1u) && ! (mfxRun >> t & 1u);
            if (mfxFlushAll || left || ! (midiTracks >> t & 1u)) { if (mfxFlushAll || left) mfxHost->flushTrack (t); if (mfxMidi.n[t] > 0) mfxPendingRelease |= 1u << t; }
            else if (stopped && mfxMidi.n[t] > 0) mfxPendingRelease |= 1u << t;
            else if ((mfxHost->typeChanged >> t & 1u) && mfxMidi.n[t] > 0) mfxPendingRelease |= 1u << t;   // [midifx] no stuck voices
        }
        mfxHost->typeChanged = 0;
        mfxFlushAll = false;
    }
    uint32_t mfxPendingRelease = 0;
    // a live MIDI-track note (pad, SCALE pad, MIDI in): into the chain, or straight out if the chain went off meanwhile
    void mfxLiveNote (midi::Link* ml, int t, int key, int vel, bool on)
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
            e.off = 0; e.key = e.key0 = keys[i]; e.track = (uint8_t) t; e.src = mfx::FromLive;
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
            mfxHost->flushTrack (t); mfxMidi.releaseAll (ml->out, t, 0);
            return;
        }
        // MidiHub's rule for a MIDI track: note1 + the incoming offset (SCALE: note - 48 semitones; notes 0..15: note1)
        const int n = me.note & 127;
        if (me.type == midi::InNoteOn) mfxInKey[t][n] = (uint8_t) juce::jlimit (0, 127, (int) ml->tracks[t].note1.load() + me.cents / 100 + ml->tracks[t].transpose.load());   // [stockgaps]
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
        for (int t = 0; t < 16; ++t) if (mfxPendingRelease >> t & 1u) mfxMidi.releaseAll (ml->out, t, 0);
        mfxPendingRelease = 0;
        mfx::Live lv;
        while (mfxHost->live.pop (lv)) if (lv.track < 16) mfxLiveNote (ml, lv.track, lv.key == 255 ? -1 : lv.key, lv.vel, lv.on != 0);
        if (const int sc = cur != nullptr ? cur->scene : mfxScene; sc != mfxScene)
        {   // scene recall: the new scene's MIDI FX from its hand-over block on (the old scene's pending notes ring on)
            mfxScene = sc;
            mfxRun = mfxHost->loadScene (sc, mfxMidiMask (ml));
        }
        if (mfxRun == 0 && mfxHost->inputCount() == 0) return;
        const uint32_t mu = muteMask.load(), so = soloMask.load();
        for (int i = 0; i < ne; ++i)
        {
            const auto& ev = events[i];
            const int t = ev.track & 15;
            mfxFired[i] = false;
            if (! (mfxRun >> t & 1u) || seq::stepNoteless (ev.params->flags) || mfxDry (ev)) continue;   // [testerfix] HALF too   // [freeze] a dry pattern: the plain path
            const bool fire = (ev.retrig ? stepFired[t] : true) && voices->bus.stepGate (t, ev.retrig ? 100 : ev.probPct);
            if (! ev.retrig) stepFired[t] = fire;
            mfxFired[i] = fire;
            if (! fire || (mu >> t & 1u) || (so != 0 && ! (so >> t & 1u))) continue;   // muted / soloed out: no notes in
            const int32_t lv = ev.params->lock[4];
            uint8_t nn[4]; int nk = 0, nlen = 0;
            if (! ml->out.stepNotes (t, ev.params->lock, seq::kNoLock, nn, nk, nlen))
            {
                if (! ml->out.trackNoteList (t, nn, nk)) continue;
                nlen = ml->tracks[t].lengthQ.load();
            }
            const int vel = lv == seq::kNoLock ? ml->tracks[t].velocity.load() : juce::jlimit (1, 127, (int) lv);
            const int len = (int) juce::jmax (1.0, juce::jmax (1, nlen) * 0.25 * spbNow / 4.0);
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
        if (e.kind == mfx::Off) { mfxMidi.off (ml->out, t, e.off, e); return; }
        const uint32_t mu = muteMask.load(), so = soloMask.load();
        if ((mu >> t & 1u) || (so != 0 && ! (so >> t & 1u)) || hold[t].load()) return;   // an echo tail obeys MUTE / SOLO
        mfxMidi.on (ml->out, t, e.off, ml->out.trackChannel (t), e);
        hitMask.fetch_or (1u << t, std::memory_order_relaxed);
    }

    bool profTracks = false;                                                       // [unitfix] audioProfile: per-track times
    static double profNow() { timespec t; clock_gettime (CLOCK_MONOTONIC, &t); return (double) t.tv_sec + t.tv_nsec * 1e-9; }

    unsigned midiModBlocks = 0;                                     // [midiguides]
    // [midimixer] MUTE / SOLO of a MIDI / AS-1 track (step notes, MIDI FX outputs: gated where they start; live notes:
    // MidiHub reads Link::silent): when the track goes silent (MUTE, a SOLO elsewhere, a MUTE MEMORY hand-over) the
    // notes it has sounding get their note-offs at the end of this block, so nothing hangs
    uint32_t midiSilentWas = 0;
    void midiMuteEdges (midi::Link* ml, int n)
    {
        const uint32_t mu = muteMask.load(), so = soloMask.load(), midiT = mfxMidiMask (ml);
        uint32_t silent = 0;
        for (int t = 0; t < 16; ++t) if ((mu >> t & 1u) || (so != 0 && ! (so >> t & 1u))) silent |= 1u << t;
        silent &= midiT;
        if (const uint32_t fresh = silent & ~midiSilentWas; fresh != 0)
            for (int t = 0; t < 16; ++t) if (fresh >> t & 1u) ml->out.trackOffAt (n, t);
        midiSilentWas = silent;
        ml->silent.store (silent, std::memory_order_relaxed);
    }
    // [system] metronome (while playing and switched on) and COUNT IN (before a start: clicks only, then the start)
    metro::Metronome metro;
    std::atomic<int> countInReq { 0 }, patternQuant { 2 };
    std::atomic<bool> countingIn { false }, countCancel { false }, chainActive { false };
    double countPos = 0.0, countLen = 0.0;
    void metroBlock (float* L, float* R, int n, double p0, double sps)
    {
        if (countCancel.exchange (false)) { countingIn.store (false); countLen = 0.0; }
        if (const int b = countInReq.exchange (0); b > 0 && ! playing.load()) { countLen = b * 16.0; countPos = 0.0; countingIn.store (true); }
        if (countingIn.load())
        {
            metro.render (L, R, n, countPos, sps, true);
            countPos += n / sps;
            if (countPos >= countLen - 1e-9) { countingIn.store (false); startNow.store (true); }   // next block starts at 0
            return;
        }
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
        if (next != nullptr && ! playing.load())                    // stopped: a pattern change is immediate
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
        for (int i = 0; i < n && pieceAt + i < mix::kMaxBlock; ++i)
        {
            dsfTapL[pieceAt + i] = L[i]; dsfTapR[pieceAt + i] = R[i];
            const float w = dsfWPrev + (dsfW - dsfWPrev) * juce::jmin (1.0f, (float) (pieceAt + i) / 64.0f);   // [unitfix3] watchdog fade
            L[i] += (dsfRetL[pieceAt + i] - L[i]) * w; R[i] += (dsfRetR[pieceAt + i] - R[i]) * w;
        }
    }

    // [trackmenu] each track renders into a scratch buffer ([merge] stock order: voices, inserts, volume / pan), then gets the
    // mute/solo gain (ramped) and the strip peak (MIXER meters) before they are added to the bus.
    // [multicore] two stages: (1) trackJob (t) for all 16 tracks - on any core (mc::Pool: helpers + the audio thread),
    // each touching only track t's state and its own buffers job[t]; (2) on the audio thread, in track order 0..15,
    // everything that crosses tracks: mute ramp, bus and send sums, stem taps, meters, then the master. audioCores 1
    // runs the very same two stages inline, so every setting gives the same bits.
    void mixPiece (float* busL, float* busR, int n)
    {
        const uint32_t mute = muteMask.load() | pmPre, solo = soloMask.load();   // [patmute] + the pre-switch fade
        rnd::Tap* const tp = renderTap.load (std::memory_order_relaxed);             // [files] RENDER AUDIO stems
        if (tp != nullptr) for (int t = 0; t < 16; ++t) tp->trackPiece (t, pieceAt, nullptr, nullptr, n, 0.0f);
        vban::Tap* const vb = vbanTap.load (std::memory_order_relaxed);              // [vban] track streams
        if (vb != nullptr) for (int t = 0; t < 16; ++t) vb->trackPiece (t, pieceAt, nullptr, nullptr, n, 0.0f);
        pcSps = 44100.0 * 60.0 / juce::jmax (20.0, runTempo()) / 4.0;              // [voice] LFO sync, [pads] NUDGE
        mixBus->clearSend (n);                                                       // [mixout]
        pcThru = capture.available() ? thruMask.load() : 0u;                          // [integrate]
        pcAudible = 0;
        for (int t = 0; t < 16; ++t) pcAudible |= (! (mute >> t & 1u) && (solo == 0 || (solo >> t & 1u)) ? 1u : 0u) << t;
        pcN = n;
        pcDsfMode = dsfMode.load (std::memory_order_relaxed); pcDsfTrack = dsfTrack.load (std::memory_order_relaxed);
        pcDsfPost = dsfPost.load (std::memory_order_relaxed);
        pcPlug = pluginMask.load (std::memory_order_relaxed);                        // [plugintrack]
        pcPlugFx = false;
        for (int t = 0; t < 16; ++t) if (plugFx[t].load (std::memory_order_relaxed) != nullptr) { pcPlugFx = true; break; }
        if (pcPlug != 0 || pcPlugFx) pluginTransport (pcTransport, plugBlockBeats + pieceAt * plugBeatsPerFrame);
        pool.run (n);                                                                // [multicore] stage 1
        for (int t = 0; t < 16; ++t)                                                 // [multicore] stage 2, in order
        {
            auto& j = job[t];
            if (profTracks && j.prof) audio_track_cost (t, j.tv, j.tf);              // [unitfix]
            if (j.nan) audio_count_nan (j.nan);
            if (! j.mix) continue;
            chainMask.fetch_or (1u << t, std::memory_order_relaxed);                   // [opt] diagnostics
            const float* const L = j.L;
            const float* const R = j.R;
            const bool audible = pcAudible >> t & 1u;
            const float sTarget = j.sTarget;
            const bool sends = j.sends;
            const float target = audible ? 1.0f : 0.0f;
            float g = muteGain[t], pl = 0.0f, pr = 0.0f;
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
            sendG[t] = sTarget;
            muteGain[t] = g;
            const float mg = masterGain.load();                                        // strips show post-master level
            pl *= mg; pr *= mg;
            float o = trackPeakL[t].load();
            while (pl > o && ! trackPeakL[t].compare_exchange_weak (o, pl)) {}
            o = trackPeakR[t].load();
            while (pr > o && ! trackPeakR[t].compare_exchange_weak (o, pr)) {}
        }
        mixBus->finish (busL, busR, n);                                              // [mixout] send FX, master
        if (vb != nullptr)                                                           // [netbus] EMBERLINE FX RETURN
        {
            const int oat = procAt + pieceAt;
            if (oat >= 0 && oat + n <= mix::kMaxBlock)
            { std::memcpy (vbFxL + oat, mixBus->returnL(), sizeof (float) * (size_t) n); std::memcpy (vbFxR + oat, mixBus->returnR(), sizeof (float) * (size_t) n); }
        }
    }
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
        if (hold[t].load()) { voices->stopTrack (t); muteGain[t] = audible ? 1.0f : 0.0f; return; }   // [project]
        const bool thru = pcThru >> t & 1u;                                         // [integrate] THRU track
        plug::Instance* const pin = pcPlug >> t & 1u ? plugInst[t].load (std::memory_order_acquire) : nullptr;   // [plugintrack]
        plug::Instance* const pfx = pcPlugFx ? plugFx[t].load (std::memory_order_acquire) : nullptr;
        const bool voiced = thru || pin != nullptr || pfx != nullptr || voices->trackActive (t);   // plug-ins run every piece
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
        if (pin != nullptr)                                                         // [plugintrack] the plug-in is the voice
        {                                                                           // (an effect: LINE IN through it)
            const bool in = pin->isEffect() && capture.available() && pieceAt + n <= ain::kMaxBlock;
            pin->process (L, R, (uint32_t) n, &pcTransport, in ? capture.left() + pieceAt : nullptr, in ? capture.right() + pieceAt : nullptr);
        }
        voices->renderTrackDry (t, L, R, n, sps);                                   // [merge] stock order: voice ->
        if (thru) thruSide (t, L, R, n);                                            // [thrupan]
        const double pt1 = profTracks ? profNow() : 0.0;
        const bool dsfHere = pcDsfMode == 2 && pcDsfTrack == t;                     // [mixout]
        if (dsfHere && ! pcDsfPost) dsfInsert (L, R, n);                            // analog filter PRE FX
        fx->process (t, L, R, n, ! voiced);                                         // [fxframe] FX1 -> FX2 -> FX3 ->
        if (pfx != nullptr) pfx->process (L, R, (uint32_t) n, &pcTransport, L, R);   // [plugintrack] -> PLUGIN FX ->
        if (profTracks) { j.prof = true; j.tv = pt1 - pt0; j.tf = profNow() - pt1; }   // [unitfix] reported in stage 2
        {   // [unitfix] a NaN / Inf from a voice or effect would stay in that effect's state for good (a silent or
            // stuck track): this piece is zeroed, the track's FX states cleared, the samples counted (alive line)
            int bad = 0;
            for (int i = 0; i < n; ++i) if (! (L[i] > -1e30f && L[i] < 1e30f) || ! (R[i] > -1e30f && R[i] < 1e30f)) ++bad;
            if (bad) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); fx->resetTrack (t); j.nan = bad; }
        }
        if (dsfHere && pcDsfPost) dsfInsert (L, R, n);                              // analog filter POST FX
        j.sTarget = sendTarget (t);                                                 // [lfosend] knob / lock + modulation
        j.sends = j.sTarget > 0.0f || sendG[t] > 0.0f;
        voices->applyTrackGain (t, L, R, n, j.sends ? j.pL : nullptr, j.sends ? j.pR : nullptr, mixBus->trackPost (t));   // [merge] volume / pan
        j.mix = true;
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
    static_assert (kScratch <= vc::kMaxBlock, "TrackVoices renders at most kMaxBlock frames per call");
    std::atomic<uint32_t> muteMask { 0 }, soloMask { 0 }, sampleMask { 0xffffu };
    std::atomic<float> masterGain { 1.0f };
    std::atomic<float> trackPeakL[16] {}, trackPeakR[16] {};
    float muteGain[16] { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    float sendG[16] {};                                                          // [mixout] send tap
    // [multicore] per-track stage-1 results (cache-line aligned: tracks render on different cores) + the piece context
    struct alignas(64) TrackJob
    {
        float L[kScratch], R[kScratch], pL[kScratch], pR[kScratch];             // post volume / pan; send tap (pre pan)
        float sTarget = 0.0f;
        bool mix = false, sends = false, prof = false;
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
    std::atomic<uint32_t> pluginMask { 0 };
    std::atomic<uint64_t> plugBlocks { 0 };
    uint32_t pcPlug = 0;
    bool pcPlugFx = false;
    clap_event_transport_t pcTransport {};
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
    float dsfW = 0.0f, dsfWPrev = 0.0f;                                            // [unitfix3] return weight (audio thread)
    std::atomic<bool> dsfMainPath { false };                                       // [dsfprobe]
    float dsfDg = 1.0f, dsfPhL[mix::kMaxBlock] {}, dsfPhR[mix::kMaxBlock] {};       // [dsfprobe] MAIN DRIVE ramp, PHONES source (MASTER)
    int pieceAt = 0, blockAt = 0;
    // [testerfix] OUT 3-8 (logical outputs 0..5 = DAC slots 0-1 .. 10-11, audio.c) + routes / HP CUE
    float outBuf[kOuts][mix::kMaxBlock] {};
    float vbFxL[mix::kMaxBlock] {}, vbFxR[mix::kMaxBlock] {};             // [netbus] the block's send return (EMBERLINE)
    int procAt = 0;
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
        const uint32_t a0 = pmAudible (muteMask.load() | pmPre, soloMask.load()), a1 = pmAudible (m, so1);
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
