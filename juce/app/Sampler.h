// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [sampling] Audio input, recorder and monitor: the audio-thread side of TRACK MENU > SAMPLING/EDIT and LIVE SAMPLING.
// Plain C++ (no JUCE), so tools/sampler_test.cpp runs it on the Mac.
//
//    SOURCE 0 LINE IN / 1 RSMPL (the main mix). REC THRESHOLD -61 = OFF, -60..-20 dB, -19 = PLAY: while waiting, the
//    block's peak |x| over L and R -> level = round(20 log10 peak) (-80 below 1e-4); level > threshold starts the take AT
//    THE PEAK SAMPLE. PLAY waits for the sequencer start. REC LENGTH 0 = OFF, 1..8 bars: bars * 4 * 60 * fs / BPM samples
//    (BPM clamped >= 30), the take ends at that exact sample; OFF = until REC or the buffer is full.
//    and either swaps that ring into the take (retroactive start at the boundary) or queues the take to the next
//    ~0.1 s after a beat): the take started within ~0.1 s of the press, not at that beat, so the boundary is finer
//    than a beat. Ours: boundary = a 1/16 step (the page sets setBeatFrames to a 16th); pressed in the first half of a
//    step = starts at that step (retroactive, from the pre-roll ring), else at the next step. Unit and half rule
//    UNVERIFIED (QUANTIZE setting?).
//  - Stock's buffers hold 64 s. OURS: one buffer of prj::kSampleLimitSec = 32 s (kLimitFrames): every take stops there.
//
// Threads: the UI owns the buffer (allocated + pre-faulted off the audio thread) and only hands it in while Idle; the
// audio thread writes frames [0, frames) and publishes the count (release). The UI may read [0, frames()) any time.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <algorithm>

namespace smp
{
constexpr int kRate = 44100;
constexpr int kLimitFrames = 32 * kRate;              // prj::kSampleLimitSec (32 s) at 44.1 kHz
constexpr int kMaxLimitFrames = 64 * kRate;           // [pcm] UTILITY MAX SAMPLE LENGTH 64 s (the buffer the UI hands in)
constexpr int kThrOff = -61, kThrPlay = -19;           // REC THRESHOLD ends (stock: OFF / PLAY)

// one block's level as stock measures it: round(20 log10 peak), -80 below 1e-4
inline int blockLevelDb (float peak) { return peak < 1.0e-4f ? -80 : (int) std::lround (20.0 * std::log10 ((double) peak)); }
// SAMPLING/EDIT REC LENGTH (bars, 4/4) -> frames; 0 = OFF
inline long barsToFrames (int bars, double bpm) { if (bars <= 0) return 0; bpm = bpm < 30.0 ? (bpm <= 0 ? 120.0 : 30.0) : bpm; return std::lround (bars * 4.0 * 60.0 * kRate / bpm); }
// LIVE SAMPLING REC LENGTH (beats num/den) -> frames; den 0 or num 0 = MANUAL (0)
inline long beatsToFrames (int num, int den, double bpm) { if (num <= 0 || den <= 0 || bpm < 0.001) return 0; return std::lround (60.0 / bpm * num / den * kRate); }
// [testerfix] LIVE SAMPLING input latency (tester 2026-12-21: "captures audio late, never a seamless loop"). A beat our
// clock renders at output frame B is heard OUT frames later, played / looped back into LINE IN and reaches the
// recorder IN frames after that: the take window must open at input frame B + OUT + IN, not at B. Before this, every
// take started that round trip early, so the beat sat a few hundred frames into the take.
//   OUT = periods x period: the main out's ALSA buffer, kept full (src/audio.c g_nper x g_period)
//   IN  = the capture ring as primed: period + SUB_BLOCK frames (audio_capture_pull; SUB_BLOCK = min (period, 64))
// NOT counted (so this is a LOWER bound): the capture / playback period phase (0..1 capture period, different at every
// start: the two PCMs are not linked) and the converters' group delay (DAC + ADC, kCodecFrames, unmeasured = 0).
// Undershoot leaves the onset that many frames into the take (the old error, smaller); overshoot would cut the attack
// and put the next downbeat's onset at the take's end (a click at the loop point), so the bound errs low on purpose.
// 64 x 2 = 128 + 128 = 256 frames (5.8 ms); 48 x 2 = 96 + 96 = 192; 32 x 3 = 96 + 64 = 160; 32 x 2 = 64 + 64 = 128.
// UNVERIFIED on the unit: docs/HW_TEST_PLAN.md 12.18 TF1 measures the remainder (set kCodecFrames from it). Stock links
// compensates anywhere else).
constexpr int kCodecFrames = 0;
inline int roundTripFrames (int period, int periods)
{
    period = period > 0 ? period : 64; periods = periods >= 2 ? periods : 2;
    const int sub = period < 64 ? period : 64;
    return periods * period + (period + sub) + kCodecFrames;
}

// stock's SOFT LIMITER (AmplifierBypass, position in the chain UNVERIFIED): ours = transparent below -6 dBFS, then a
// tanh knee that never exceeds 1.0
inline float softLimit (float x)
{
    const float a = std::fabs (x);
    if (a <= 0.5f) return x;
    const float y = 0.5f + 0.5f * std::tanh ((a - 0.5f) * 2.0f);
    return x < 0 ? -y : y;
}

class Recorder
{
public:
    enum State { Idle = 0, Waiting = 1, Recording = 2, Done = 3 };
    enum Source { LineIn = 0, Resample = 1, Tracks = 2 };             // [restracks] Tracks: the chosen tracks' sum (Engine::mixPiece)

    // ---- UI thread
    // The buffer (two channels of cap floats). Only while Idle / Done.
    bool setBuffer (float* l, float* r, int cap)
    {
        if (st.load() == Waiting || st.load() == Recording) return false;
        bl = l; br = r; capacity = std::min (cap, kMaxLimitFrames);      // [pcm] the UI sizes it (32 / 64 s)
        return true;
    }
    // Arm a take. thresholdDb: kThrOff = start now, -60..-20 = wait for the level, kThrPlay = wait for the sequencer
    // start; lengthFrames 0 = until stop() / the buffer is full; nextBeat = (live sampling while playing) start on the
    // next beat. false when no buffer.
    bool start (Source s, int thresholdDb, long lengthFrames, bool soft, bool nextBeat = false)
    {
        if (bl == nullptr || capacity <= 0) return false;
        src = s; thr = thresholdDb; target = lengthFrames > 0 ? (int) std::min<long> (lengthFrames, capacity) : capacity;
        limit = soft; quantise = nextBeat; delay = -1; startIndex = 0;
        stopReq.store (false); cancelReq.store (false); n.store (0, std::memory_order_relaxed); hitLimit.store (false);   // [bugfix] a cancel() in Idle / Done no longer aborts this take
        wasPlaying = playingNow; heldArm = nextBeat && startAt != AtStep && playingNow; first = true;   // [qrec]
        st.store (thresholdDb > kThrOff || nextBeat ? Waiting : Recording, std::memory_order_release);
        return true;
    }
    // [sampling2] pre-roll ring for the retroactive live start: buffers allocated + pre-faulted by the UI, published
    // once (cap last, release); armed only while LIVE SAMPLING is shown; beatFrames = one beat at the tempo (0 = off)
    void setPreroll (float* l, float* r, int cap) { if (pcap.load() == 0) { pl = l; pr = r; pcap.store (cap, std::memory_order_release); } }
    void setPrerollOn (bool on) { prerollOn.store (on); }
    // [qrec] where a quantised take begins while the sequencer plays (bloomtone's QREC, the 1.61 mod): AtStep = the nearest 1/16 step (as
    // before), AtBar = the next bar, AtPattern = when the pattern comes round to step 1. Set before start(). Pressed up to half a step late =
    // still that bar / pattern (from the pre-roll ring). Stopped while waiting: the take waits on and begins with the next PLAY.
    enum StartAt { AtStep = 0, AtBar, AtPattern };
    void setStartAt (int m) { startAt = m < AtStep ? AtStep : m > AtPattern ? AtPattern : m; }
    // audio thread, before process(): frames from this block's start to the next bar line and to the pattern's top (0 = on it), and since the last ones
    void setClock (double toBar, double sinceBar, double toTop, double sinceTop) { ckTo[0] = toBar; ckSince[0] = sinceBar; ckTo[1] = toTop; ckSince[1] = sinceTop; }
    bool waiting() const { return state() == Waiting; }
    void setBeatFrames (double f) { beatFrames.store (f); }        // the boundary length (0 = framesToBeat as given)
    void setLatency (int f) { latency.store (f < 0 ? 0 : f > 4096 ? 4096 : f); }   // [testerfix] round trip, frames
    int latencyFrames() const { return latency.load(); }
    // [restracks] the tracks of a Source Tracks take (bit per track), set before start()
    void setTracks (uint32_t mask) { trackMask = mask; }
    // audio thread, at the top of a block: the tracks this block must sum for the recorder (0 = none: nothing to do)
    uint32_t tracksWanted() const
    {
        const int s = st.load (std::memory_order_acquire);
        return (s == Waiting || s == Recording) && src == Tracks ? trackMask : 0u;
    }
    void stop() { stopReq.store (true); }                // audio thread ends the take at its next block
    void reset() { if (st.load() == Done) st.store (Idle); }   // after the UI took the take
    void cancel() { stopReq.store (true); cancelReq.store (true); }
    State state() const { return (State) st.load (std::memory_order_acquire); }
    int frames() const { return n.load (std::memory_order_acquire); }
    int targetFrames() const { return target; }
    bool stoppedAtLimit() const { return hitLimit.load(); }
    bool limiter() const { return limit; }
    void setLimiter (bool on) { limit = on; }            // UI; read by the audio thread (benign: a bool)

    // ---- audio thread. in = the input (LINE IN), mix = the main out before the monitor; framesToBeat = frames from
    // this block's start to the next beat (used when quantised and the sequencer plays), playing = sequencer running.
    // [restracks] tkL / tkR = the chosen tracks' sum of this block (nullptr: tracksWanted() was 0 at its top)
    void process (const float* inL, const float* inR, const float* mixL, const float* mixR, int nf, bool playing, double framesToBeat,
                  const float* tkL = nullptr, const float* tkR = nullptr)
    {
        playingNow = playing;
        const int s0 = st.load (std::memory_order_acquire);              // [bugfix] pairs with start()'s release (ARMv7)
        // [restracks] armed while this block was already rendering: it has no track sum, the take is on from the next one
        if ((s0 == Waiting || s0 == Recording) && src == Tracks && tkL == nullptr && ! cancelReq.load()) return;
        if (s0 == Idle || s0 == Done) { wasPlaying = playing; ring (inL, inR, nf, playing); return; }
        const float* a = src == Resample ? mixL : src == Tracks ? tkL : inL;
        const float* b = src == Resample ? mixR : src == Tracks ? tkR : inR;
        if (cancelReq.exchange (false)) { n.store (0, std::memory_order_release); st.store (Done, std::memory_order_release); return; }
        int from = 0;
        if (s0 == Waiting)
        {
            if (stopReq.exchange (false)) { st.store (Done, std::memory_order_release); return; }   // stopped while waiting
            bool go = false;
            if (quantise)
            {
                if (heldArm)                                                                       // [qrec] BAR / PATTERN
                {
                    const int c = startAt == AtBar ? 0 : 1;
                    const double lat = (double) latency.load (std::memory_order_relaxed), bf = beatFrames.load (std::memory_order_relaxed);
                    if (playing && delay < 0)
                    {
                        if (first && wasPlaying && ckSince[c] <= bf * 0.5)                         // a little late: the bar that just began
                        {
                            const int r = retro (ckSince[c] < 1e-6 ? 0.0 : bf - ckSince[c], lat);
                            if (r == 1) go = true;
                        }
                        if (! go && delay < 0 && ckTo[c] < nf) delay = (long) std::ceil (ckTo[c] + lat - 1e-9);   // it comes in this block
                    }
                    if (playing) first = false;
                    if (! go && delay >= 0) { if (delay < nf) { go = true; from = (int) delay; } else delay -= nf; }
                }
                else if (! playing) go = true;                                                     // stopped: at once
                else
                {
                    const double bf = beatFrames.load (std::memory_order_relaxed);           // [sampling2] boundary
                    const double toB = bf > 0 ? std::fmod (framesToBeat, bf) : framesToBeat;
                    // [testerfix] the boundary's audio reaches the input `lat` frames after the boundary (roundTripFrames):
                    // the take starts at input frame ceil (boundary + lat) of this block, in the ring when that is past
                    const double lat = (double) latency.load (std::memory_order_relaxed);
                    if (delay < 0)
                    {
                        const int r = retro (toB, lat);
                        if (r == 1) { go = true; from = 0; }
                        else if (r == 2) {}                                                    // delay set (this step, ahead)
                        else delay = (long) std::ceil (toB + lat - 1e-9);                     // the next boundary
                    }
                    if (! go && delay < nf) { go = true; from = (int) std::max (0L, delay); }
                    else if (! go) delay -= nf;
                }
            }
            else if (thr >= kThrPlay) { if (playing && ! wasPlaying) go = true; }                 // PLAY: sequencer start
            else
            {
                float pk = 0; int at = 0;
                for (int i = 0; i < nf; ++i)
                {
                    const float v = std::max (std::fabs (a[i]), std::fabs (b[i]));
                    if (v > pk) { pk = v; at = i; }
                }
                if (blockLevelDb (pk) > thr) { go = true; from = at; }
            }
            wasPlaying = playing;
            if (! go) { ring (inL, inR, nf, playing); return; }
            st.store (Recording, std::memory_order_release);
        }
        wasPlaying = playing;
        int k = n.load (std::memory_order_relaxed);
        const int take = std::min (nf - from, target - k);
        for (int i = 0; i < take; ++i)
        {
            float l = a[from + i], r = b[from + i];
            if (limit) { l = softLimit (l); r = softLimit (r); }
            bl[k + i] = l; br[k + i] = r;
        }
        k += std::max (0, take);
        n.store (k, std::memory_order_release);
        ring (inL, inR, nf, playing);
        if (k >= target) { if (target >= capacity) hitLimit.store (true); st.store (Done, std::memory_order_release); }   // [pcm] capacity = the limit
        else if (stopReq.exchange (false)) st.store (Done, std::memory_order_release);
    }

private:
    // [sampling2] the pre-roll ring (audio thread): the input of every block while armed and playing
    float* pl = nullptr; float* pr = nullptr;
    std::atomic<int> pcap { 0 };
    std::atomic<bool> prerollOn { false };
    std::atomic<double> beatFrames { 0.0 };
    std::atomic<int> latency { 0 };                         // [testerfix] round trip (frames), 0 = none
    int pw = 0, pfill = 0;
    void ring (const float* l, const float* r, int nf)
    {
        const int cap = pcap.load (std::memory_order_acquire);
        if (cap <= 0) return;
        for (int i = 0; i < nf; ++i) { pl[pw] = l[i]; pr[pw] = r[i]; if (++pw == cap) pw = 0; }
        pfill = std::min (cap, pfill + nf);
    }
    void ring (const float* l, const float* r, int nf, bool playing)
    {
        if (! playing || ! prerollOn.load (std::memory_order_relaxed)) { pfill = 0; return; }
        ring (l, r, nf);
    }
    // a quantised take's first block while playing: pressed in the first half of a step -> the take starts at that
    // step's boundary. [testerfix] its audio is at input frame p = lat - since of this block: p <= 0 = already in the ring
    // (copy the `back` frames as the take's start, record on from frame 0: returns 1); p > 0 = still to come (delay =
    // ceil p: returns 2). 0 = second half / no ring: the caller queues the next boundary.
    int retro (double framesToBeat, double lat)
    {
        const double bf = beatFrames.load (std::memory_order_relaxed);
        const int cap = pcap.load (std::memory_order_acquire);
        if (bf <= 0 || cap <= 0 || ! prerollOn.load (std::memory_order_relaxed)) return 0;
        double since = bf - framesToBeat;
        while (since >= bf) since -= bf;
        while (since < 0) since += bf;
        if (since > bf * 0.5) return 0;
        const double p = lat - since;
        if (p > 0.0) { delay = (long) std::ceil (p - 1e-9); return 2; }
        const int back = (int) std::floor (-p + 1e-9);
        if (back > pfill || back >= target) return 0;
        for (int i = 0; i < back; ++i)
        {
            int j = pw - back + i; if (j < 0) j += cap;
            float l = pl[j], r = pr[j];
            if (limit) { l = softLimit (l); r = softLimit (r); }
            bl[i] = l; br[i] = r;
        }
        n.store (back, std::memory_order_relaxed);
        return 1;
    }
    float* bl = nullptr; float* br = nullptr;
    int capacity = 0, target = 0, thr = kThrOff, startIndex = 0;
    Source src = LineIn;
    uint32_t trackMask = 0;                                 // [restracks]
    bool limit = false, quantise = false, wasPlaying = false, playingNow = false;
    long delay = -1;
    int startAt = AtStep; bool heldArm = false, first = false;                // [qrec]
    double ckTo[2] {}, ckSince[2] {};
    std::atomic<int> st { Idle }, n { 0 };
    std::atomic<bool> stopReq { false }, cancelReq { false }, hitLimit { false };
};

// The engine's input stage, once per audio block after the mix: input from the capture ring, input meter peaks,
// the recorder, then the input monitor added to the main out. pull = audio_capture_pull (a function so the Mac test
// can feed its own signal).
class InputTap
{
public:
    using Pull = int (*) (float*, float*, int);
    explicit InputTap (Pull p) : pull (p) {}
    Recorder rec;
    // UI: monitor gain (linear; 0 = off)
    void setMonitor (float g) { monitor.store (g); }
    // UI: input peaks since the last call (linear)
    void takePeaks (float& l, float& r) { l = pkL.exchange (0.0f); r = pkR.exchange (0.0f); }

    // Mac tests: pull the input here, then run the stage
    void process (float* L, float* R, int nf, bool playing, double framesToBeat)
    {
        float inL[256], inR[256];
        nf = std::min (nf, 256);
        pull (inL, inR, nf);
        process (L, R, nf, playing, framesToBeat, inL, inR);
    }
    // [integrate] the app: the engine pulls the capture ring ONCE per block (Engine::render, shared with THRU tracks
    // through ain::audioInput()) and hands this block's input here - never a second pull
    void process (float* L, float* R, int nf, bool playing, double framesToBeat, const float* inL, const float* inR,
                  const float* tkL = nullptr, const float* tkR = nullptr)                  // [restracks]
    {
        nf = std::min (nf, 256);
        float pl = 0, pr = 0;
        for (int i = 0; i < nf; ++i) { pl = std::max (pl, std::fabs (inL[i])); pr = std::max (pr, std::fabs (inR[i])); }
        float o = pkL.load(); while (pl > o && ! pkL.compare_exchange_weak (o, pl)) {}
        o = pkR.load(); while (pr > o && ! pkR.compare_exchange_weak (o, pr)) {}
        rec.process (inL, inR, L, R, nf, playing, framesToBeat, tkL, tkR);
        if (const float g = monitor.load(); g > 0.0f)
            for (int i = 0; i < nf; ++i) { L[i] += inL[i] * g; R[i] += inR[i] * g; }
    }

private:
    Pull pull;
    std::atomic<float> monitor { 0.0f }, pkL { 0.0f }, pkR { 0.0f };
};
}
