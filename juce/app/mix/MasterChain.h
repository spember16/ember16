// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [master] The MASTER page's fixed chain on the master bus:  GLUE -> TAPE -> TILT -> IMAGER -> MAXIMIZER  (+ the
// loudness meter on the chain OUTPUT). Plain C++17, no JUCE. The stages are the one-file effects fx/ours/Glue.h,
// Saturate.h (TAPE), Imager.h, Maximizer.h (Glue / Imager / Maximizer through their continuous set*() methods, TAPE
// through setParam) and a tilt EQ made of two fx::dsp::Svf shelves. [masterpage 2026-12-20] the chain runs BEFORE the
// master volume (mix/MixBus.h finish); while MASTER is ON the master volume is capped at unity (tracks::pushMaster), so
// nothing after the chain lifts the output over the CEILING.
//
// Macro laws (MasterSettings -> stages):
//   GLUE 0..100 (g = GLUE / 100)   0 = stage off (threshold moved to +24 dB, makeup 0: GR releases to exactly 0, then
//                                  the stage is skipped). Else threshold = -2 - 14 g dB (-2.1 .. -16 dB),
//                                  ratio = 1.5 + 2.5 g (1.5:1 .. 4:1), attack = 30 - 20 g ms (slow: 30 .. 10 ms),
//                                  release AUTO (program dependent), makeup = 0.25 * |threshold| * (1 - 1/ratio) dB
//                                  (moderate: +0.0 .. +3.0 dB), MIX 100.
//   TAPE DRIVE 0..100, CHARACTER  fx/ours/Saturate.h with AUTO LEVEL ON, TONE 0, MIX 100, QUALITY 2X. DRIVE 0 = the
//   TAPE / TUBE / CONSOLE         effect's own bit-exact pass-through (settled), whatever CHARACTER says.
//   TONE -100..100 (t = TONE / 100) low shelf at 1 kHz with -6 t dB and high shelf at 1 kHz with +6 t dB, Q 0.5 (a
//                                  gentle tilt around 1 kHz: TONE +100 = highs +6 dB, lows -6 dB). Gains slew 0.1 dB
//                                  per 16 samples (~ 28 dB/s; faster shelf sweeps tick); at 0
//                                  (settled) the stage is skipped.
//   LOW END lowHz 0 / 40..300 Hz    IMAGER crossover at lowHz (Linkwitz-Riley 24 dB/oct) with MONO BELOW on; 0 = OFF.
//   WIDTH 0..200 %                 IMAGER WIDTH (above the crossover; the whole band when LOW END is OFF).
//                                  WIDTH 100 + LOW END OFF = the imager passes bit-exact.
//   LOUDNESS target 0 / -30..-5    MAXIMIZER TARGET (auto gain 0..+18 dB from its own K-weighted short-term
//                                  loudness, several seconds); 0 = OFF (GAIN 0: the maximizer only limits).
//   CEILING -60..0 (0.1 dBTP)      MAXIMIZER CEILING (true peak).
// The MAXIMIZER always runs while on = 1 (it is the safety limiter). Latency while on: the maximizer's look-ahead,
// latencySamples() (71 samples at 44.1 kHz).
// on = 0: process() returns at once (untouched buffer, nothing else runs, the meter neither). Turning on: the dry
// signal fades out over the latency while the chain fills, then the chain fades in over 64 samples (a short dip, no
// click); turning off: 64-sample cross-fade back to the dry signal.
// Settings: set() (UI thread) writes one relaxed atomic per field and bumps a sequence number; process() applies the
// fields when the number changed (each field is valid on its own; a half-new set lasts one block at most).
// Metering: runs only while the UI calls keepAlive() (at least every second): the UI bumps a counter, the audio
// thread counts the frames since it last saw it change and stops the meter after 1 s. The values are published as
// relaxed atomics after every metered block; read() returns false when not measuring.
#pragma once
#include "../Simd.h"                                      // [optaudio]
#include <atomic>
#include <cstring>
#include "../fx/Loudness.h"
#include "../fx/ours/Glue.h"
#include "../fx/ours/Imager.h"
#include "../fx/ours/Maximizer.h"
#include "../fx/ours/Saturate.h"

namespace mix {

struct MasterSettings {            // stored in EMBER16 side data (the caller does storage)
    int on = 0;                    // 0 = MASTER off: process() returns immediately, bit-exact, zero cost
    int glue = 0;                  // 0..100 macro (0 = glue stage off)
    int tone = 0;                  // -100..100 tilt (0 = flat, stage skipped)
    int lowHz = 0;                 // 0 = OFF, else 40..300 Hz: mono below, WIDTH applies above
    int width = 100;               // 0..200 %
    int target = 0;                // 0 = OFF, else LUFS -30..-5 (QUIET -18, STREAM -14, CLUB -9 are named presets)
    int ceiling = -10;             // tenths of dBTP, -60..0 (default -1.0)
    int tapeDrive = 0;             // [masterpage] TAPE stage DRIVE 0..100 (0 = bit-exact pass-through)
    int tapeChar = 0;              // TAPE CHARACTER 0 TAPE, 1 TUBE, 2 CONSOLE
};

inline const char* targetName (int lufs)
{
    return lufs == -18 ? "QUIET" : lufs == -14 ? "STREAM" : lufs == -9 ? "CLUB" : nullptr;
}

inline MasterSettings cleanPreset()
{
    MasterSettings s;
    s.on = 1; s.glue = 0; s.tone = 0; s.lowHz = 0; s.width = 100; s.target = 0; s.ceiling = -10; s.tapeDrive = 0; s.tapeChar = 0;
    return s;
}

class MasterChain {
public:
    MasterChain() { meter.prepare (44100.0); }

    // loader / UI thread; allocations allowed here only (there are none: every buffer is a member)
    void prepare (double fs)
    {
        fs_ = fs > 0.0 ? fs : 44100.0;
        glue.prepare (fs_, 256); img.prepare (fs_, 256); mx.prepare (fs_, 256);
        tape.setParam (fx::ours::saturate::Quality, 1); tape.setParam (fx::ours::saturate::AutoLevel, 1);   // 2X, level kept
        tape.setParam (fx::ours::saturate::Mix, 100); tape.setParam (fx::ours::saturate::Tone, 0);
        tape.setParam (fx::ours::saturate::Drive, 0); tape.prepare (fs_, 256);
        meter.prepare (fs_);
        lo.clear(); hi.clear(); tiltCur = tiltTgt = 0.0f; lo.on = hi.on = false;
        seen = seq.load (std::memory_order_acquire) - 1;             // apply the stored settings on the next block
        cur = MasterSettings(); cur.on = 0; active = false; fade = 0;
        meterOn = false; framesQuiet = 1 << 30;
        measuring.store (false, std::memory_order_relaxed);
    }

    void set (const MasterSettings& s)                                // UI thread
    {
        a_on.store (s.on, std::memory_order_relaxed); a_glue.store (s.glue, std::memory_order_relaxed);
        a_tone.store (s.tone, std::memory_order_relaxed); a_low.store (s.lowHz, std::memory_order_relaxed);
        a_width.store (s.width, std::memory_order_relaxed); a_target.store (s.target, std::memory_order_relaxed);
        a_ceiling.store (s.ceiling, std::memory_order_relaxed);
        a_tapeDrive.store (s.tapeDrive, std::memory_order_relaxed); a_tapeChar.store (s.tapeChar, std::memory_order_relaxed);
        seq.fetch_add (1, std::memory_order_release);
    }
    MasterSettings get() const
    {
        MasterSettings s;
        s.on = a_on.load (std::memory_order_relaxed); s.glue = a_glue.load (std::memory_order_relaxed);
        s.tone = a_tone.load (std::memory_order_relaxed); s.lowHz = a_low.load (std::memory_order_relaxed);
        s.width = a_width.load (std::memory_order_relaxed); s.target = a_target.load (std::memory_order_relaxed);
        s.ceiling = a_ceiling.load (std::memory_order_relaxed);
        s.tapeDrive = a_tapeDrive.load (std::memory_order_relaxed); s.tapeChar = a_tapeChar.load (std::memory_order_relaxed);
        return s;
    }

    // audio thread, in place, n <= 256
    // [stopkill] ALL SOUND OFF: the stages' state cleared (audio thread), the settings kept
    void resetTails() { glue.reset(); tape.reset(); img.reset(); mx.reset(); lo.clear(); hi.clear(); rest = false; }

    void process (float* L, float* R, int n)
    {
        const unsigned q = seq.load (std::memory_order_acquire);
        if (q == seen && ! active) { runMeter (L, R, n); return; }    // off and settled: untouched (the meter only reads, and only while watched)
        if (n <= 0 || n > 256) return;
        if (q != seen) { seen = q; apply (get()); rest = false; }
        const bool want = cur.on != 0;
        if (! want && ! active) { runMeter (L, R, n); return; }
        if (want && ! active)
        {   // turning on: fresh stages, dry fades out while the look-ahead fills, then the chain fades in
            glue.reset(); tape.reset(); img.reset(); mx.reset(); lo.clear(); hi.clear();
            active = true; fade = 0; fadingIn = true; fadingOut = false; rest = false;
        }
        else if (! want && active && ! fadingOut) { fadingOut = true; fadingIn = false; fade = 0; }
        // [optaudio] asleep: silence in, every stage at rest since a whole block (below): nothing in them would change
        const bool still = simd::zero (L, R, n);
        if (still && rest && ! fadingIn && ! fadingOut) { runMeter (L, R, n); return; }
        if (fadingIn || fadingOut) { std::memcpy (dry[0], L, sizeof (float) * (size_t) n); std::memcpy (dry[1], R, sizeof (float) * (size_t) n); }

        runChain (L, R, n);

        if (fadingIn)
        {
            const int lat = mx.latency();
            for (int i = 0; i < n; ++i, ++fade)
            {
                const float dg = fade < lat ? 1.0f - (float) fade / (float) lat : 0.0f;
                const float wg = fade < lat ? 0.0f : std::fmin (1.0f, (float) (fade - lat + 1) / 64.0f);
                L[i] = dry[0][i] * dg + L[i] * wg; R[i] = dry[1][i] * dg + R[i] * wg;
            }
            if (fade >= lat + 64) fadingIn = false;
        }
        else if (fadingOut)
        {
            for (int i = 0; i < n; ++i, ++fade)
            {
                const float wg = std::fmax (0.0f, 1.0f - (float) (fade + 1) / 64.0f);
                L[i] = dry[0][i] + (L[i] - dry[0][i]) * wg; R[i] = dry[1][i] + (R[i] - dry[1][i]) * wg;
            }
            if (fade >= 64) { fadingOut = false; active = false; }   // [masterpage] the meter goes on measuring the dry output
        }

        rest = still && ! fadingIn && ! fadingOut && simd::zero (L, R, n) && lo.quiet() && hi.quiet() && tiltCur == tiltTgt
               && (! glueOn || glue.resting()) && tape.resting() && img.resting() && mx.resting();
        runMeter (L, R, n);
        r_glueGr.store (glue.grDb(), std::memory_order_relaxed);
        r_maxGr.store (mx.grDb(), std::memory_order_relaxed);
        r_auto.store (mx.autoGainDb(), std::memory_order_relaxed);
    }

    // metering: costs nothing unless a watcher keeps it alive (call keepAlive() at least every 1 s from the UI)
    void keepAlive() { alive.fetch_add (1, std::memory_order_relaxed); }                     // UI thread
    void resetMeter() { resetReq.fetch_add (1, std::memory_order_relaxed); }                  // UI thread (request)
    struct Readout { float momentary, shortTerm, integrated, truePeakMax, truePeakNow, correlation, monoLossDb, glueGrDb, maxGrDb, autoGainDb; bool measuring; };
    bool read (Readout& r) const                                                              // UI thread
    {
        const bool m = measuring.load (std::memory_order_relaxed);         // [masterpage] also while OFF (the dry output)
        const bool on = a_on.load (std::memory_order_relaxed) != 0;
        r.momentary = r_m.load (std::memory_order_relaxed); r.shortTerm = r_s.load (std::memory_order_relaxed);
        r.integrated = r_i.load (std::memory_order_relaxed); r.truePeakMax = r_tpMax.load (std::memory_order_relaxed);
        r.truePeakNow = r_tpNow.load (std::memory_order_relaxed); r.correlation = r_corr.load (std::memory_order_relaxed);
        r.monoLossDb = r_mono.load (std::memory_order_relaxed); r.glueGrDb = r_glueGr.load (std::memory_order_relaxed);
        r.maxGrDb = r_maxGr.load (std::memory_order_relaxed); r.autoGainDb = r_auto.load (std::memory_order_relaxed);
        if (! on) r.glueGrDb = r.maxGrDb = r.autoGainDb = 0.0f;           // OFF: no gain change
        r.measuring = m;
        return m;
    }
    bool isOn() const { return a_on.load (std::memory_order_relaxed) != 0; }   // [masterpage] the volume cap
    int latencySamples() const { return a_on.load (std::memory_order_relaxed) != 0 ? mx.latency() : 0; }

    // tests: direct access to the stages
    const fx::ours::maximizer::Unit& maximizer() const { return mx; }
    const fx::loud::Meter& loudnessMeter() const { return meter; }

private:
    double fs_ = 44100.0;
    fx::ours::glue::Unit glue;
    fx::ours::saturate::Unit tape;                                    // [masterpage] stage 2
    fx::ours::imager::Unit img;
    fx::ours::maximizer::Unit mx;
    fx::dsp::Svf lo, hi;
    float tiltCur = 0.0f, tiltTgt = 0.0f;                             // tilt dB at the ends (+ = highs up), slewed
    fx::loud::Meter meter;
    MasterSettings cur;
    bool active = false, fadingIn = false, fadingOut = false, glueOn = false, meterOn = false;
    int fade = 0, framesQuiet = 1 << 30;
    bool rest = false;                                                // [optaudio] asleep on silence (process)
    unsigned seen = 0, seenAlive = 0, seenReset = 0;
    float dry[2][256] {};

    std::atomic<int> a_on { 0 }, a_glue { 0 }, a_tone { 0 }, a_low { 0 }, a_width { 100 }, a_target { 0 }, a_ceiling { -10 }, a_tapeDrive { 0 }, a_tapeChar { 0 };
    std::atomic<unsigned> seq { 0 }, alive { 0 }, resetReq { 0 };
    std::atomic<bool> measuring { false };
    std::atomic<float> r_m { fx::loud::kSilenceLufs }, r_s { fx::loud::kSilenceLufs }, r_i { fx::loud::kSilenceLufs },
        r_tpMax { fx::loud::kSilenceLufs }, r_tpNow { fx::loud::kSilenceLufs }, r_corr { 0.0f }, r_mono { 0.0f },
        r_glueGr { 0.0f }, r_maxGr { 0.0f }, r_auto { 0.0f };

    static int clampi (int x, int a, int b) { return x < a ? a : x > b ? b : x; }

    void apply (const MasterSettings& s)
    {
        cur = s;
        const int gl = clampi (s.glue, 0, 100);
        if (gl > 0)
        {
            const float g = gl * 0.01f, thr = -2.0f - 14.0f * g, ratio = 1.5f + 2.5f * g;
            glue.setThresholdDb (thr); glue.setRatio (ratio); glue.setAttackMs (30.0f - 20.0f * g);
            glue.setMakeupDb (0.25f * -thr * (1.0f - 1.0f / ratio));
            glueOn = true;
        }
        else { glue.setThresholdDb (24.0f); glue.setMakeupDb (0.0f); }
        tiltTgt = clampi (s.tone, -100, 100) * 0.06f;
        const int low = s.lowHz <= 0 ? 0 : clampi (s.lowHz, 40, 300);
        img.setCrossoverHz ((float) low); img.setMono (low > 0);
        img.setWidth ((float) clampi (s.width, 0, 200));
        mx.setTargetLufs (s.target == 0 ? 0.0f : (float) clampi (s.target, -30, -5));
        mx.setCeilingDb (clampi (s.ceiling, -60, 0) * 0.1f);
        tape.setParam (fx::ours::saturate::Character, clampi (s.tapeChar, 0, 2));
        tape.setParam (fx::ours::saturate::Drive, clampi (s.tapeDrive, 0, 100));
    }

    void runChain (float* L, float* R, int n)
    {
        if (glueOn)
        {
            glue.process (L, R, n);
            if (cur.glue <= 0 && glue.neutral()) glueOn = false;     // released to exactly 0 GR: skip from now on
        }
        tape.process (L, R, n);                                       // [masterpage] TAPE: DRIVE 0 (settled) returns untouched
        if (tiltCur != 0.0f || tiltTgt != 0.0f)
        {
            for (int s = 0; s < n; s += fx::dsp::kSub)
            {
                const int m = n - s < fx::dsp::kSub ? n - s : fx::dsp::kSub;
                if (tiltCur != tiltTgt || ! lo.on)
                {   // slew 0.1 dB per 16 samples (full +-6 -> -+6 swing in ~ 0.4 s): a fast shelf-gain sweep ticks
                    const float d = tiltTgt - tiltCur;
                    tiltCur = d > 0.1f ? tiltCur + 0.1f : d < -0.1f ? tiltCur - 0.1f : tiltTgt;
                    lo.design (fx::dsp::Svf::LowShelf, fs_, 1000.0, 0.5, -tiltCur);
                    hi.design (fx::dsp::Svf::HighShelf, fs_, 1000.0, 0.5, tiltCur);
                    lo.on = hi.on = true;
                }
                lo.process (L + s, R + s, m); hi.process (L + s, R + s, m);
            }
            if (tiltCur == 0.0f && tiltTgt == 0.0f) { lo.clear(); hi.clear(); lo.on = hi.on = false; }
        }
        img.process (L, R, n);
        mx.process (L, R, n);
    }

    void runMeter (const float* L, const float* R, int n)
    {
        const unsigned a = alive.load (std::memory_order_relaxed);
        if (a != seenAlive) { seenAlive = a; framesQuiet = 0; }
        else if (framesQuiet < (1 << 30)) framesQuiet += n;
        const bool want = framesQuiet < (int) fs_;
        if (! want)
        {
            if (meterOn) { meterOn = false; measuring.store (false, std::memory_order_relaxed); }
            return;
        }
        if (! meterOn) { meter.restart(); meterOn = true; }
        const unsigned rq = resetReq.load (std::memory_order_relaxed);
        if (rq != seenReset) { seenReset = rq; meter.reset(); }
        meter.process (L, R, n);
        r_m.store (meter.momentary(), std::memory_order_relaxed); r_s.store (meter.shortTerm(), std::memory_order_relaxed);
        r_i.store (meter.integrated(), std::memory_order_relaxed); r_tpMax.store (meter.truePeakDb(), std::memory_order_relaxed);
        r_tpNow.store (meter.truePeakNowDb(), std::memory_order_relaxed); r_corr.store (meter.correlation(), std::memory_order_relaxed);
        r_mono.store (meter.monoLossDb(), std::memory_order_relaxed);
        measuring.store (true, std::memory_order_relaxed);
    }
};
}
