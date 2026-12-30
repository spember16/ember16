// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [system] Metronome click and COUNT IN (audio thread side). Stock: Sequencer::setMetronomeMode (the metronome indicator
// of the BPM/QUANTIZE popup) switches it; UTILITY METRONOME MONITOR (Master + Headphones / Headphones) and METRONOME
// (OFF / 1 BAR / 2 BAR) plays that many bars of clicks before a recording start. The firmware holds no click file:
// our click is synthesised (shape / level measured against stock's output in the emulator, see Click below).
// No allocation, no locks: settings arrive as atomics, the click table is built once in the constructor.
#pragma once
#include <atomic>
#include <cmath>
#include <vector>
#include <algorithm>

namespace metro
{
// Stock's click, measured on its main out in the emulator (2026-11-26, METRONOME VOLUME 100): a triangle wave starting
// downwards, 1764 Hz on the bar (accent) and 882 Hz on the other beats (44100 / 25 and / 50 samples per cycle), peak
// 0.438 (-7.2 dBFS), flat for ~2.2 ms then decaying with a ~5 ms time constant, gone after ~24 ms. Our table is built
// from that description (normalised to peak 1; the volume gain carries the level).
struct Click
{
    static constexpr int kLen = 1102;                    // 25 ms
    float accent[kLen], beat[kLen];
    Click()
    {
        make (accent, 25);
        make (beat, 50);
    }
    static void make (float* t, int period)
    {
        for (int i = 0; i < kLen; ++i)
        {
            const double ph = (double) (i % period) / period;                         // 0..1
            const double tri = ph < 0.25 ? -4.0 * ph : ph < 0.75 ? -2.0 + 4.0 * ph : 4.0 - 4.0 * ph;   // 0 -> -1 -> +1 -> 0
            const double ms = i / 44.1;
            const double env = (i < 3 ? i / 3.0 : 1.0) * (ms < 2.2 ? 1.0 : std::exp (-(ms - 2.2) / 5.0));
            t[i] = (float) (-tri * env);   // [integrate] stored inverted: the DAC split negates MAIN / PHONES (fixes 7cbf000),
                                           // so the output starts downwards like stock's (emulator: stock -0.366 at +7,
                                           // ours was +0.438 before this)
        }
    }
};

class Metronome
{
public:
    std::atomic<bool> on { false };                     // the popup's metronome switch
    std::atomic<int> volume { 100 };                    // METRONOME VOLUME 0..127 (stock default 100)
    std::atomic<bool> headphonesOnly { false };         // METRONOME MONITOR = Headphones: not on the main out

    // Audio thread: clicks at the step boundaries of [p0, p0 + n / samplesPerStep) that fall on a beat (4 steps).
    // stepInBar0 = the step index (0-based) that p0 counts from for the bar accent (pattern steps: bar = 16 steps).
    void render (float* L, float* R, int n, double p0, double samplesPerStep, bool clickOn)
    {
        if (clickOn && samplesPerStep > 0.0)
            for (double k = std::ceil (p0 - 1e-6); (k - p0) * samplesPerStep < n; k += 1.0)
            {
                const long ki = (long) std::llround (k);
                if (ki % 4 != 0) continue;
                startClick ((int) ((k - p0) * samplesPerStep), ki % 16 == 0);
            }
        mix (L, R, n);
    }
    // a click at offset `at` of this block (count-in)
    void startClick (int at, bool accent) { pos = -at; acc = accent; active = true; }
    void silence() { active = false; }                     // [stopkill] ALL SOUND OFF: a ringing click ends (audio thread)

    // what the main out gets. [integrate] METRONOME MONITOR = Headphones: nothing here; this block's click is kept in
    // phonesClick() and the PHONES output adds it (Engine::aux). Master + Headphones: the main out carries it, and PHONES
    // (= the master, mixout's CueMaster) with it.
    static constexpr int kMaxBlock = 512;
    void mix (float* L, float* R, int n)
    {
        hpN = 0;
        if (! active) return;
        const float g = gainFor (volume.load());
        const bool toMain = ! headphonesOnly.load();
        const float* t = acc ? click.accent : click.beat;
        if (! toMain) { n = n < kMaxBlock ? n : kMaxBlock; std::fill (hp, hp + n, 0.0f); hpN = n; }
        for (int i = 0; i < n; ++i, ++pos)
        {
            if (pos < 0) continue;
            if (pos >= Click::kLen) { active = false; break; }
            const float v = t[pos] * g;
            if (toMain) { L[i] += v; R[i] += v; }
            else hp[i] = v;
        }
    }
    // [integrate] audio thread, after mix(): the click for the PHONES only (nullptr when this block has none)
    const float* phonesClick (int& n) { n = hpN; hpN = 0; return n > 0 ? hp : nullptr; }   // once per block (no stale re-add)
    // volume 0..127 -> peak level. Measured on stock (emulator 2026-11-26): 100 -> 0.4378 (-7.2 dBFS), 10 -> 0.0044
    // (-47.2 dBFS): 40 dB over a tenfold step = a square law, gain = (v / 100)^2 x the level at 100. Above 100 the same
    // law (UNVERIFIED; 127 -> 0.71, no clipping). x1.041: our sampled triangle peaks at 0.96 (emulator: 0.4205 ->
    // 0.4378 = stock).
    // [levelmatch] 0.4378 was stock's DRIVEN MAIN (fresh boot = analog filter MASTER + ACTIVE, DRIVE pot mid x1.7515).
    // Stock 1.60, emulator 2026-12-02, METRONOME VOLUME 100: DRIVE mid 0.43784, DRIVE 0 0.24998, ACTIVE off 0.24998
    // -> the click's own peak is 0.25 (-12.0 dBFS), driven like the tracks in MASTER + ACTIVE.
    static float gainFor (int v)
    {
        if (v <= 0) return 0.0f;
        const float r = (float) v / 100.0f;
        return 0.25f * 1.041f * r * r;
    }

private:
    Click click;
    float hp[kMaxBlock] {};                              // [integrate] this block's PHONES-only click
    int hpN = 0;
    int pos = 0;
    bool acc = false, active = false;
};
} // namespace metro
