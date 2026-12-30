// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [lofidust] LO-FI's texture (user 2026-12-21), ours, not stock; own code. Two parts, both between the PREAMP and the bit
// crusher, so REDUCTION, BIT DEPTH, the filter and MIX RATIO shape them:
//   DUST   (LoFiDust) vinyl crackle, added. Events at random times (no clock, no table, nothing repeats): 0.6 a second at
//          1, 1.8 at 25, 8 at 60, 45 at 100; one in six starts a short cluster. Each is a burst of noise that swells and
//          fades (0.4..1.2 ms, a half sine: a rounded onset, no click) ringing one two-pole resonator: own pitch
//          (500..3000 Hz at TONE 50), decay (0.15..1.2 ms), level and place in the stereo picture. A few are pops (120..700
//          Hz, 2..7 ms, louder). Then a gentle 12 dB low-pass over all of it, bursts included (3.4 kHz at TONE 50, 0.85
//          kHz at 0, 13.6 kHz at 100): a worn record through a playback chain, energy mostly 0.5..4 kHz, soft top.
//          Its gate opens in 10 ms while the transport plays or the input is above -60 dBFS (a live note while stopped,
//          held 150 ms) and closes over 300 ms. Closed: step() returns false, nothing runs.
//   NOISE  (LoFiVoice) air made of the sound itself (user 2026-12-21, choosing from prototypes after a separate hiss: "it's
//          around the sound and not part of it", then "too compacted, it needs a bit of space and air"). The note is not
//          touched or delayed; noise is added to it, silence in = silence out. The knob opens it up (airMix below):
//            1-35 rises to its level, in the middle; 35-70 widens, a little more air; 70-100 a small soft room fades in.
//          Its parts:
//            voiced  the sound's own spectrum with its phases shuffled, so it hisses in tune and follows every harmonic: 16
//                    overlapping 23 ms grains (Hann) of the last 24 ms, each with a random delay and sign: a steady partial
//                    becomes a band of noise around it. Thinned: nothing below 350 Hz, less 400..1600 Hz;
//            breath  a puff of noise (1.5..9 kHz) on each onset (a fast follower over a slow one, more than 15 % apart, so
//                    held and beating notes give none), melting away in 50 ms, as strong as the onset;
//            air     a fine top above 5.5 kHz that floats off the tail (0.28 s release, power 0.7, zero below -42 dBFS);
//            width   a second, independent noise for the sides;
//            room    a few short damped echoes (4 lines) of the noise alone.
//          TONE tilts all of it, dark to airy.
//          After the PREAMP: the noise then sings what the PREAMP makes and stays in proportion to it at any drive.
// Real time: no allocation, no locks; the amounts glide per 32 samples. Deterministic from the seed.
#pragma once
#include "StockDsp.h"
#if defined (__ARM_NEON) || defined (__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace fx::stock
{
class LoFiDust
{
public:
    void prepare (double sampleRate) { sr = (float) sampleRate; reset(); }
    void setSeed (uint32_t s) { rng = s * 2654435761u ^ 0x9e3779b9u; if (rng == 0) rng = 1; for (int i = 0; i < 8; ++i) next(); }
    void reset()                                       // tails off (the random sequence goes on)
    {
        gate = 0; hold = 0; gDust = 0; cluster = 0;
        for (auto& e : ev) e = {};
        d1L = d1R = d2L = d2R = 0;
    }
    void setAmount (float dust, float tone)            // 0..1 each
    {
        dustOn = dust > 0;
        const float d = 1.0f - dust;
        tDust = dustOn ? dbToGain (-24.0f * d * std::sqrt (d)) : 0.0f;
        rate = dustOn ? 0.6f * std::pow (75.0f, dust) : 0.0f;
        dBright = std::pow (2.0f, (tone - 0.5f) * 2.2f);   // 50 = soft, 100 = about its first version
        dCut = 3400.0f * std::pow (2.0f, (tone - 0.5f) * 4.0f);
        dA = 1.0f - std::exp (-kTwoPi * std::min (dCut, 0.4f * sr) / sr);
    }
    void setRunning (bool on) { running = on; }
    bool active() const { return dustOn || gDust > 0; }
    bool sounding() const { return gate > 0; }
    bool awake() const { return running || gate > 0; }    // sounds although the input is silent

    // the next m (<= kCtl) samples of crackle into tl / tr; l / r = the dry input (it opens the gate while the transport
    // stands). false = silent, nothing written.
    bool step (const float* l, const float* r, float* tl, float* tr, int m)
    {
        if (running) hold = (int) (0.15f * sr);
        else
        {
            float pk = 0;
            for (int i = 0; i < m; ++i) pk = std::max (pk, absMax (l[i], r[i]));
            if (pk > 1.0e-3f) hold = (int) (0.15f * sr); else hold = std::max (0, hold - m);
        }
        const float g0 = gate;
        gate = hold > 0 ? std::min (1.0f, gate + (float) m / (0.010f * sr)) : std::max (0.0f, gate - (float) m / (0.300f * sr));
        if (gate <= 0 && g0 <= 0) return false;
        const float d0 = gDust, inv = 1.0f / (float) m;
        glide (gDust, tDust);
        std::memset (tl, 0, sizeof (float) * (size_t) m); std::memset (tr, 0, sizeof (float) * (size_t) m);

        if (hold > 0 && dustOn)
        {
            const float rnd = uni();
            const bool c = cluster > 0 && uni() < 0.12f;
            if (c) { --cluster; spawn (m, true); }
            else if (rnd < rate * (float) m / sr) { spawn (m, false); if (uni() < 0.17f) cluster = 1 + (int) (uni() * 4.0f); }
        }
        bool any = false;
        for (const auto& e : ev) any |= e.on;
        if (! any && std::max (absMax (d1L, d1R), absMax (d2L, d2R)) < 1.0e-9f) { d1L = d1R = d2L = d2R = 0; return finish(); }
        float dl[kCtl] {}, dr[kCtl] {};
        const float dd = (gate * gDust - g0 * d0) * inv;
        for (auto& e : ev)
        {
            if (! e.on) continue;
            float g = g0 * d0 + dd * (float) e.wait, y1 = e.y1, y2 = e.y2, pk = 0;
            for (int i = e.wait; i < m; ++i)
            {
                float x = 0;
                if (e.burst > 0) { --e.burst; x = (float) (int16_t) next() * kWhite * e.s1; const float s = e.sc * e.s1 - e.s2; e.s2 = e.s1; e.s1 = s; }
                const float y = e.c1 * y1 - e.c2 * y2 + x;
                y2 = y1; y1 = y;
                g += dd;
                const float o = clampf (y, -0.3f, 0.3f) * g;
                dl[i] += o * e.pl; dr[i] += o * e.pr;
                pk = std::max (pk, std::fabs (y));
            }
            e.wait = 0; e.y1 = y1; e.y2 = y2;
            if (e.burst <= 0 && pk < 1.0e-5f) e.on = false;
        }
#if SP16_SIMD
        {   // [optdsp]
            float32x2_t a = simd::pair (d1L, d1R), b = simd::pair (d2L, d2R); const float32x2_t A = vdup_n_f32 (dA);
            simd::pairs (dl, dr, m, [&] (float32x2_t x) { a = vadd_f32 (a, vmul_f32 (A, vsub_f32 (x, a))); b = vadd_f32 (b, vmul_f32 (A, vsub_f32 (a, b))); return b; });
            simd::unpair (a, d1L, d1R); simd::unpair (b, d2L, d2R);
            simd::add (tl, dl, m); simd::add (tr, dr, m);
        }
        return finish();
#endif
        for (int i = 0; i < m; ++i)
        {
            d1L += dA * (dl[i] - d1L); d2L += dA * (d1L - d2L); tl[i] += d2L;
            d1R += dA * (dr[i] - d1R); d2R += dA * (d1R - d2R); tr[i] += d2R;
        }
        return finish();
    }

private:
    bool finish()
    {
        if (gate <= 0) { for (auto& e : ev) e.on = false; cluster = 0; d1L = d1R = d2L = d2R = 0; }
        return true;
    }
    static constexpr float kTickLevel = 1.7f, kPopLevel = 1.3f;   // the first version's loudness (tools/lofidust_test)
    static constexpr float kWhite = 5.2859e-5f;          // sqrt (3) / 32768: int16 -> unit variance
    struct Event { bool on = false; int wait = 0, burst = 0; float c1 = 0, c2 = 0, sc = 0, s1 = 0, s2 = 0, y1 = 0, y2 = 0, pl = 0, pr = 0; };
    uint32_t next() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
    float uni() { return (float) (next() >> 8) * (1.0f / 16777216.0f); }
    static void glide (float& g, float t) { g += (t - g) * 0.15f; if (std::fabs (t - g) <= 1.0e-3f * t || (t == 0 && g < 1.0e-6f)) g = t; }
    void spawn (int m, bool small)
    {
        Event* e = nullptr;
        for (auto& x : ev) if (! x.on) { e = &x; break; }
        if (e == nullptr) return;                      // all ringing: this one is lost in the crackle anyway
        const bool pop = ! small && uni() < 0.35f / (rate + 6.0f);       // 0.03 a second at DUST 1, 0.3 at 100
        const float u = uni(), f = pop ? 120.0f * std::pow (6.0f, u) : std::min (0.4f * sr, 500.0f * std::pow (6.0f, u) * dBright);
        const float tau = (pop ? 0.002f + 0.005f * uni() : 0.00015f + 0.00105f * uni() * uni()) * sr;   // samples to 1/e
        const float gauss = uni() + uni() + uni() + uni() - 2.0f;        // about normal, sigma 0.58
        const float level = std::min (0.16f, dbToGain ((pop ? -17.0f : small ? -34.0f : -29.0f) + (pop ? 4.0f : 10.4f) * gauss));
        const float rr = std::exp (-1.0f / tau), th = kTwoPi * f / sr;
        const float shortest = 0.0004f / std::max (1.0f, dBright);        // TONE up: a sharper onset again
        e->burst = std::max (4, (int) ((pop ? 0.0006f + 0.0010f * uni() : shortest + 0.0008f * uni() * uni()) * sr));
        e->c1 = 2.0f * rr * std::cos (th); e->c2 = rr * rr;
        const float x = f / dCut, make = std::min (3.0f, 1.0f + x * x);    // what the low-pass takes at its pitch
        const float drive = level * make * (pop ? kPopLevel : kTickLevel) * std::sin (th) / std::sqrt (std::min (0.5f * (float) e->burst, tau));
        const float w = kPi / (float) (e->burst + 1);                     // the burst's envelope: sin (w), sin (2 w) ..
        e->sc = 2.0f * std::cos (w); e->s1 = drive * std::sin (w); e->s2 = 0;
        const float pan = 0.5f + 0.42f * (2.0f * uni() - 1.0f);
        e->pl = std::sqrt (2.0f * (1.0f - pan)); e->pr = std::sqrt (2.0f * pan);
        e->wait = std::min (m - 1, (int) (uni() * (float) m));
        e->y1 = e->y2 = 0; e->on = true;
    }
    float sr = 44100.0f, gate = 0, gDust = 0, tDust = 0, rate = 0;
    float dBright = 1, dCut = 3400, dA = 1, d1L = 0, d1R = 0, d2L = 0, d2R = 0;   // d1, d2: the low-pass
    int hold = 0, cluster = 0;
    bool running = false, dustOn = false;
    uint32_t rng = 1;
    Event ev[8];
};

// What NOISE n (0..1) mixes. Levels: 1 = the prototypes' reference for that part (LoFiVoice kVoiced ..); width: middle a,
// sides b with a * a + b * b = 1 (as loud at every width).
struct LoFiAirMix { float level = 0, air = 0, middle = 1, sides = 0, room = 0; };
inline LoFiAirMix airMix (float n)
{
    auto ease = [] (float x) { x = clampf (x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
    LoFiAirMix m;
    if (n <= 0) return m;
    const float up = std::max (0.0f, 1.0f - n / 0.35f), w = ease ((n - 0.35f) / 0.35f) * 0.25f * kPi, end = ease ((n - 0.70f) / 0.30f);
    m.level = dbToGain (-26.0f * up * std::sqrt (up) + 1.0f * end) * std::min (1.0f, n / 0.01f);       // NOISE 1: 25 dB down
    m.air = 0.8f + 0.2f * ease ((n - 0.35f) / 0.35f);
    m.middle = std::cos (w); m.sides = w > 0 ? std::sin (w) : 0.0f;
    m.room = end;
    return m;
}

class LoFiVoice
{
public:
    void prepare (double sampleRate)
    {
        sr = (float) sampleRate;
        for (auto& f : low) f.design (Biquad::HighPass, 350.0f, 0.707f, 0, sr);
        for (auto& f : mid) f.design (Biquad::Peak, 800.0f, 0.67f, -6.0f, sr);        // 400..1600 Hz, half as much
        reset();
    }
    void solo (float voiced, float breath, float air) { part[0] = voiced; part[1] = breath; part[2] = air; }   // tests: single parts
    void setSeed (uint32_t s) { rng = s * 2246822519u ^ 0x5bd1e995u; if (rng == 0) rng = 1; for (int i = 0; i < 8; ++i) next(); }
    void reset() { rested = false; rest(); }
    void setAmount (float noise, float tone)           // 0..1 each
    {
        tK = noise;
        const float t = 2.0f * tone - 1.0f;
        tiltLow = std::pow (2.0f, -0.8f * t); tiltHigh = std::pow (2.0f, 1.2f * t); tiltAir = std::pow (2.0f, t); tiltBreath = std::pow (2.0f, 0.3f * t);
        tiltA = coef (1500.0f);
        lpA = coef (std::min (12000.0f * std::pow (2.0f, t), 0.4f * sr)); hpA = coef (1500.0f * std::pow (2.0f, 0.6f * t));
        skyA = coef (std::min (5500.0f * std::pow (2.0f, 0.6f * t), 0.3f * sr));
    }
    bool active() const { return tK > 0 || k > 0; }
    bool still() const { return quiet >= kLine; }      // nothing left to sound
    void rest()                                        // silence (or off): the next sound starts fresh
    {
        if (rested && cold == (tK <= 0)) return;
        rested = true; cold = tK <= 0; fill = 0; now = airMix (tK); k = tK;
        std::memset (line, 0, sizeof line); dry();
        for (int c = 0; c < 2; ++c) { low[c].reset(); mid[c].reset(); dark[c] = 0; for (float& x : bz[c]) x = 0; for (float& x : az[c]) x = 0; }
        quiet = kLine;
        peak = slow = puff = tail = sky = 0; peakHold = 0;
        for (int g = 0; g < 2 * kGrains; ++g) { gr[g].age = (g % kGrains) * kLen / kGrains; gr[g].env = hannAt (gr[g].age); throwDice (gr[g]); }
    }
    // l / r = the sound after the PREAMP, in place, m <= kCtl; filt = the effect's filter for breath and air when it sits
    // before the PREAMP (the voiced part has it already), else nullptr
    void process (float* l, float* r, int m, Biquad* filt)
    {
        const float inv = 1.0f / (float) m;
        float pk = 0;
        int from = 0;
#if SP16_SIMD
        if (w >= kCtl && w + m + 4 <= kLine)             // [optdsp] a straight run of the ring (past its mirrored start)
        {
            for (; from + 4 <= m; from += 4) vst1q_f32 (line + w + from, vmulq_n_f32 (vaddq_f32 (vld1q_f32 (l + from), vld1q_f32 (r + from)), 0.5f));
            pk = simd::peak (line + w, from);
        }
#endif
        for (int i = from; i < m; ++i)
        {
            const float x = 0.5f * (l[i] + r[i]); const int at = (w + i) & (kLine - 1);
            pk = std::max (pk, std::fabs (x)); line[at] = x; if (at < kCtl) line[at + kLine] = x;
        }
        // switched on inside a sound: wait until the line holds it (24 ms), and take its level as it is (no puff)
        if (cold && tK > 0) { cold = false; k = 0; now = {}; fill = pk > 0 ? kLen + 64 : 0; peak = slow = tail = std::min (pk, 1.0f); }
        rested = false;
        const float to = fill > 0 ? 0.0f : tK;
        fill = std::max (0, fill - m);
        k = std::fabs (to - k) < 1.0e-3f ? to : k + (to - k) * std::min (1.0f, (float) m / (0.012f * sr));
        const LoFiAirMix was = now; now = airMix (k);
        const int sides = was.sides > 0 || now.sides > 0 ? 2 : 1;
        follow (std::min (pk, 1.0f), m);

        float n[2][kCtl];                                // middle, sides
#if SP16_SIMD
        int32_t rx[2][kCtl], ry[2][kCtl];
#endif
        for (int c = 0; c < sides; ++c)
        {
            float* const v = n[c];
            std::memset (v, 0, sizeof (float) * (size_t) m);
            int j = c * kGrains;
#if SP16_SIMD
            for (; j < (c + 1) * kGrains; j += 4)        // [optdsp] four grains a time, added one after the other as below
            {
                const float* a[4]; float e0[4], de[4];
                for (int q = 0; q < 4; ++q)
                {
                    auto& g = gr[j + q];
                    if (g.age >= kLen) { g.age = 0; g.env = 0; throwDice (g); }
                    const float e1 = hannAt (g.age += m);
                    e0[q] = g.env * g.sign; de[q] = (e1 * g.sign - e0[q]) * inv; g.env = e1;
                    a[q] = line + ((w - g.delay) & (kLine - 1));
                }
                grains (v, a, e0, de, m);
            }
#endif
            for (; j < (c + 1) * kGrains; ++j)
            {
                auto& g = gr[j];
                if (g.age >= kLen) { g.age = 0; g.env = 0; throwDice (g); }
                const float e0 = g.env * g.sign, e1 = hannAt (g.age += m), de = (e1 * g.sign - e0) * inv;
                g.env = e1;
                const float* a = line + ((w - g.delay) & (kLine - 1));
                grain (v, a, e0, de, m);
            }
#if SP16_SIMD
            if (sides == 2)                              // [optaudio] middle and sides together (their random numbers drawn in the old order)
            {
                if (puff0 > 0 || puff > 0 || sky0 > 0 || sky > 0)
                {
                    uint32_t u = rng;
                    for (int i = 0; i < m; ++i) { u ^= u << 13; u ^= u >> 17; u ^= u << 5; rx[c][i] = (int16_t) u; ry[c][i] = (int16_t) (u >> 16); }
                    rng = u;
                }
                if (c == 1) tint (n[0], n[1], rx, ry, m, filt, was, inv);
                continue;
            }
#endif
            Biquad &h = low[c], &q = mid[c];
            const float gv = kVoiced * part[0], gd = tiltLow * gv, gh = tiltHigh * gv;
            {                                            // (states in locals: the loops below are most of the cost)
                float h1 = h.zL1, h2 = h.zL2, q1 = q.zL1, q2 = q.zL2, dk = dark[c];
                const float hb0 = h.b0, hb1 = h.b1, hb2 = h.b2, ha1 = h.a1, ha2 = h.a2, qb0 = q.b0, qb1 = q.b1, qb2 = q.b2, qa1 = q.a1, qa2 = q.a2, ta = tiltA;
                for (int i = 0; i < m; ++i)
                {
                    const float x = v[i], y = hb0 * x + h1; h1 = hb1 * x - ha1 * y + h2; h2 = hb2 * x - ha2 * y;
                    const float o = qb0 * y + q1; q1 = qb1 * y - qa1 * o + q2; q2 = qb2 * y - qa2 * o;
                    dk += ta * (o - dk); v[i] = dk * gd + (o - dk) * gh;
                }
                h.zL1 = h1; h.zL2 = h2; q.zL1 = q1; q.zL2 = q2; dark[c] = dk;
            }
            if (puff0 > 0 || puff > 0 || sky0 > 0 || sky > 0)
            {
                const float gb = kBreath * part[1] * tiltBreath, ga = kAir * part[2] * tiltAir;
                float p = puff0 * gb, s = sky0 * ga * was.air; const float dp = (puff * gb - p) * inv, ds = (sky * ga * now.air - s) * inv;
                float b0 = bz[c][0], b1 = bz[c][1], b2 = bz[c][2], b3 = bz[c][3], z0 = az[c][0], z1 = az[c][1];
                const float la = lpA, ha = hpA, sa = skyA; uint32_t u = rng;
                for (int i = 0; i < m; ++i)
                {
                    u ^= u << 13; u ^= u >> 17; u ^= u << 5;
                    const float x = (float) (int16_t) u * kWhite, y = (float) (int16_t) (u >> 16) * kWhite;
                    b0 += la * (x - b0); b3 += la * (b0 - b3); b1 += ha * (b3 - b1); const float h1 = b3 - b1; b2 += ha * (h1 - b2);
                    z0 += sa * (y - z0); const float h2 = y - z0; z1 += sa * (h2 - z1);
                    p += dp; s += ds;
                    float o = (h1 - b2) * p + (h2 - z1) * s;
                    if (filt != nullptr) o = c == 0 ? filt->tickL (o) : filt->tickR (o);
                    v[i] += o;
                }
                rng = u; bz[c][0] = b0; bz[c][1] = b1; bz[c][2] = b2; bz[c][3] = b3; az[c][0] = z0; az[c][1] = z1;
            }
        }
        w = (w + m) & (kLine - 1);
        float a = was.middle * was.level, b = was.sides * was.level, d = was.room, top = 0;
        const float da = (now.middle * now.level - a) * inv, db = (now.sides * now.level - b) * inv, dd = (now.room - d) * inv;
        const bool wide = sides == 2, reverb = was.room > 0 || now.room > 0;
        from = 0;
#if SP16_SIMD
        if (! reverb)                                    // [optdsp]
            for (; from + 4 <= m; from += 4)
            {
                float ta[4], tb[4]; for (int q = 0; q < 4; ++q) { a += da; b += db; ta[q] = a; tb[q] = b; }
                const float32x4_t mi = vmulq_f32 (vld1q_f32 (ta), vld1q_f32 (n[0] + from)), s = wide ? vmulq_f32 (vld1q_f32 (tb), vld1q_f32 (n[1] + from)) : vdupq_n_f32 (0.0f);
                vst1q_f32 (l + from, vaddq_f32 (vld1q_f32 (l + from), vaddq_f32 (mi, s))); vst1q_f32 (r + from, vaddq_f32 (vld1q_f32 (r + from), vsubq_f32 (mi, s)));
            }
#endif
        for (int i = from; i < m; ++i)
        {
            a += da; b += db; d += dd;
            const float mi = a * n[0][i], s = wide ? b * n[1][i] : 0.0f, nl = mi + s, nr = mi - s;
            l[i] += nl; r[i] += nr;
            if (reverb) { float xl = nl, xr = nr; room (xl, xr); l[i] += xl * d; r[i] += xr * d; top = std::max (top, absMax (xl, xr)); }
        }
        if (was.room > 0 && now.room <= 0) dry();         // out of the third zone: the room forgets
        quiet = pk > 1.0e-9f || puff > 0 || sky > 0 || top > 2.0e-6f ? 0 : std::min (kLine, quiet + m);
        if (k <= 0 && tK <= 0) rest();
    }

private:
#if SP16_SIMD
    // [optaudio] the two channels' filters and noise (the loops of process() for c = 0 and 1) in one register each: the same
    // sums per channel, the random numbers drawn in the same order (all of the middle's, then the sides')
    void tint (float* v0, float* v1, const int32_t (&rx)[2][kCtl], const int32_t (&ry)[2][kCtl], int m, Biquad* filt, const LoFiAirMix& was, float inv)
    {
        const float gv = kVoiced * part[0], gd = tiltLow * gv, gh = tiltHigh * gv;
        {
            Biquad &h = low[0], &h_ = low[1], &q = mid[0], &q_ = mid[1];         // (the pairs share their coefficients: prepare())
            float32x2_t h1 = simd::pair (h.zL1, h_.zL1), h2 = simd::pair (h.zL2, h_.zL2), q1 = simd::pair (q.zL1, q_.zL1), q2 = simd::pair (q.zL2, q_.zL2), dk = simd::pair (dark[0], dark[1]);
            const float32x2_t hb0 = vdup_n_f32 (h.b0), hb1 = vdup_n_f32 (h.b1), hb2 = vdup_n_f32 (h.b2), ha1 = vdup_n_f32 (h.a1), ha2 = vdup_n_f32 (h.a2),
                              qb0 = vdup_n_f32 (q.b0), qb1 = vdup_n_f32 (q.b1), qb2 = vdup_n_f32 (q.b2), qa1 = vdup_n_f32 (q.a1), qa2 = vdup_n_f32 (q.a2),
                              ta = vdup_n_f32 (tiltA), Gd = vdup_n_f32 (gd), Gh = vdup_n_f32 (gh);
            simd::pairs (v0, v1, m, [&] (float32x2_t x)
            {
                const float32x2_t y = vadd_f32 (vmul_f32 (hb0, x), h1);
                h1 = vadd_f32 (vsub_f32 (vmul_f32 (hb1, x), vmul_f32 (ha1, y)), h2); h2 = vsub_f32 (vmul_f32 (hb2, x), vmul_f32 (ha2, y));
                const float32x2_t o = vadd_f32 (vmul_f32 (qb0, y), q1);
                q1 = vadd_f32 (vsub_f32 (vmul_f32 (qb1, y), vmul_f32 (qa1, o)), q2); q2 = vsub_f32 (vmul_f32 (qb2, y), vmul_f32 (qa2, o));
                dk = vadd_f32 (dk, vmul_f32 (ta, vsub_f32 (o, dk)));
                return vadd_f32 (vmul_f32 (dk, Gd), vmul_f32 (vsub_f32 (o, dk), Gh));
            });
            simd::unpair (h1, h.zL1, h_.zL1); simd::unpair (h2, h.zL2, h_.zL2); simd::unpair (q1, q.zL1, q_.zL1); simd::unpair (q2, q.zL2, q_.zL2); simd::unpair (dk, dark[0], dark[1]);
        }
        if (! (puff0 > 0 || puff > 0 || sky0 > 0 || sky > 0)) return;
        const float gb = kBreath * part[1] * tiltBreath, ga = kAir * part[2] * tiltAir;
        float p = puff0 * gb, s = sky0 * ga * was.air; const float dp = (puff * gb - p) * inv, ds = (sky * ga * now.air - s) * inv;
        float32x2_t b0 = simd::pair (bz[0][0], bz[1][0]), b1 = simd::pair (bz[0][1], bz[1][1]), b2 = simd::pair (bz[0][2], bz[1][2]), b3 = simd::pair (bz[0][3], bz[1][3]),
                    z0 = simd::pair (az[0][0], az[1][0]), z1 = simd::pair (az[0][1], az[1][1]);
        // [optdsp] in passes: the noise (middle, side, middle, side ..), the filters (both channels; the breath's and the
        // air's first stages in one register, the breath's last two one sample behind them: nothing waits), the levels
        const int whole = (m + 3) & ~3;
        float xy[kCtl][4], t1[2 * kCtl], t2[2 * kCtl], ps[2][kCtl], o0[kCtl], o1[kCtl];
        for (int i = 0; i < whole; i += 4)
        {
            auto real = [] (const int32_t* z) { return vmulq_n_f32 (vcvtq_f32_s32 (vld1q_s32 (z)), kWhite); };
            const float32x4x2_t x = vzipq_f32 (real (rx[0] + i), real (rx[1] + i)), y = vzipq_f32 (real (ry[0] + i), real (ry[1] + i));
            vst1q_f32 (xy[i], vcombine_f32 (vget_low_f32 (x.val[0]), vget_low_f32 (y.val[0]))); vst1q_f32 (xy[i + 1], vcombine_f32 (vget_high_f32 (x.val[0]), vget_high_f32 (y.val[0])));
            vst1q_f32 (xy[i + 2], vcombine_f32 (vget_low_f32 (x.val[1]), vget_low_f32 (y.val[1]))); vst1q_f32 (xy[i + 3], vcombine_f32 (vget_high_f32 (x.val[1]), vget_high_f32 (y.val[1])));
        }
        {
            float32x4_t a = vcombine_f32 (b0, z0), b = vcombine_f32 (b3, z1); const float32x4_t c = vcombine_f32 (vdup_n_f32 (lpA), vdup_n_f32 (skyA)); const float32x2_t ha = vdup_n_f32 (hpA);
            float32x2_t before = b3;                     // b3 of the sample before
            auto last = [&] (float* o) __attribute__ ((always_inline))
            {
                b1 = vadd_f32 (b1, vmul_f32 (ha, vsub_f32 (before, b1))); const float32x2_t h1 = vsub_f32 (before, b1); b2 = vadd_f32 (b2, vmul_f32 (ha, vsub_f32 (h1, b2)));
                vst1_f32 (o, vsub_f32 (h1, b2));
            };
            for (int i = 0; i < m; ++i)
            {
                const float32x4_t x = vld1q_f32 (xy[i]);
                if (i > 0) last (t1 + 2 * i - 2);
                a = vaddq_f32 (a, vmulq_f32 (c, vsubq_f32 (x, a)));
                const float32x2_t h2 = vsub_f32 (vget_high_f32 (x), vget_high_f32 (a));
                b = vaddq_f32 (b, vmulq_f32 (c, vsubq_f32 (vcombine_f32 (vget_low_f32 (a), h2), b)));
                before = vget_low_f32 (b); vst1_f32 (t2 + 2 * i, vsub_f32 (h2, vget_high_f32 (b)));
            }
            last (t1 + 2 * m - 2);
            b0 = vget_low_f32 (a); z0 = vget_high_f32 (a); b3 = vget_low_f32 (b); z1 = vget_high_f32 (b);
        }
        int i = 0;
        for (; i < m; ++i) { p += dp; s += ds; ps[0][i] = p; ps[1][i] = s; }
        for (; i < whole; ++i) ps[0][i] = ps[1][i] = t1[2 * i] = t1[2 * i + 1] = t2[2 * i] = t2[2 * i + 1] = 0.0f;
        for (i = 0; i < whole; i += 4)
        {
            const float32x4x2_t a = vld2q_f32 (t1 + 2 * i), b = vld2q_f32 (t2 + 2 * i); const float32x4_t u = vld1q_f32 (ps[0] + i), v = vld1q_f32 (ps[1] + i);
            vst1q_f32 (o0 + i, vaddq_f32 (vmulq_f32 (a.val[0], u), vmulq_f32 (b.val[0], v))); vst1q_f32 (o1 + i, vaddq_f32 (vmulq_f32 (a.val[1], u), vmulq_f32 (b.val[1], v)));
        }
        for (int c = 0; c < 2; ++c)
        {
            float* const v = c == 0 ? v0 : v1; const float* const o = c == 0 ? o0 : o1;
            if (filt != nullptr) for (i = 0; i < m; ++i) v[i] += c == 0 ? filt->tickL (o[i]) : filt->tickR (o[i]);
            else simd::add (v, o, m);
        }
        simd::unpair (b0, bz[0][0], bz[1][0]); simd::unpair (b1, bz[0][1], bz[1][1]); simd::unpair (b2, bz[0][2], bz[1][2]); simd::unpair (b3, bz[0][3], bz[1][3]);
        simd::unpair (z0, az[0][0], az[1][0]); simd::unpair (z1, az[0][1], az[1][1]);
    }
#endif
    void dry() { std::memset (echo, 0, sizeof echo); for (float& x : damp) x = 0; roomLow[0] = roomLow[1] = 0; }
#if SP16_SIMD
    // the same for four grains, one after the other into v (the order of the sums is the sound's bits)
    static void grains (float* v, const float* const* a, const float* e0, const float* de, int m)
    {
        const float *p = a[0], *q = a[1], *s = a[2], *t = a[3];
        int i = 0;
        auto start = [] (float e, float d) { const float r[4] = { e, e + d, e + 2 * d, e + 3 * d }; return vld1q_f32 (r); };
        float32x4_t w0 = start (e0[0], de[0]), w1 = start (e0[1], de[1]), w2 = start (e0[2], de[2]), w3 = start (e0[3], de[3]);
        const float32x4_t d0 = vdupq_n_f32 (4 * de[0]), d1 = vdupq_n_f32 (4 * de[1]), d2 = vdupq_n_f32 (4 * de[2]), d3 = vdupq_n_f32 (4 * de[3]);
        for (; i + 4 <= m; i += 4)
        {
            const float32x4_t x0 = vmulq_f32 (vld1q_f32 (p + i), w0), x1 = vmulq_f32 (vld1q_f32 (q + i), w1), x2 = vmulq_f32 (vld1q_f32 (s + i), w2), x3 = vmulq_f32 (vld1q_f32 (t + i), w3);
            w0 = vaddq_f32 (w0, d0); w1 = vaddq_f32 (w1, d1); w2 = vaddq_f32 (w2, d2); w3 = vaddq_f32 (w3, d3);
            vst1q_f32 (v + i, vaddq_f32 (vaddq_f32 (vaddq_f32 (vaddq_f32 (vld1q_f32 (v + i), x0), x1), x2), x3));
        }
        for (; i < m; ++i) for (int g = 0; g < 4; ++g) v[i] += a[g][i] * (e0[g] + de[g] * (float) i);
    }
#endif
    // v += a * (e0 + de * i)
    static void grain (float* v, const float* a, float e0, float de, int m)
    {
        int i = 0;
#if defined (__ARM_NEON) || defined (__ARM_NEON__)      // (the compiler does not vectorise floats by itself on the A9)
        const float ramp[4] = { e0, e0 + de, e0 + 2 * de, e0 + 3 * de };
        float32x4_t e = vld1q_f32 (ramp); const float32x4_t step = vdupq_n_f32 (4 * de);
        for (; i + 4 <= m; i += 4) { vst1q_f32 (v + i, vmlaq_f32 (vld1q_f32 (v + i), vld1q_f32 (a + i), e)); e = vaddq_f32 (e, step); }
#endif
        for (; i < m; ++i) v[i] += a[i] * (e0 + de * (float) i);
    }
    static constexpr int kGrains = 16, kLen = 1024, kLine = 2048, kHann = 256;
    static constexpr float kWhite = 5.2859e-5f;          // sqrt (3) / 32768: int16 -> unit variance
    static constexpr float kVoiced = 0.13f, kBreath = 1.15f, kAir = 0.045f;            // the prototype's levels
    struct Grain { int age = 0, delay = 0; float env = 0, sign = 1; };
    uint32_t next() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
    void throwDice (Grain& g) { const uint32_t x = next(); g.delay = 32 + (int) ((x >> 8) & 1023u); g.sign = (x >> 20 & 1u) != 0 ? 1.0f : -1.0f; }
    // [optdsp] the envelope at every age (a table of kHann steps, straight lines between them), one for all units, made at program start
    struct Ages
    {
        float at[kLen + 1];
        Ages()
        {
            float hann[kHann + 1];
            for (int i = 0; i <= kHann; ++i) { const float x = std::sin (kPi * (float) i / (float) kHann); hann[i] = x * x; }
            for (int a = 0; a <= kLen; ++a) { const float x = (float) a * ((float) kHann / (float) kLen); const int i = std::min ((int) x, kHann - 1); at[a] = hann[i] + (hann[i + 1] - hann[i]) * (x - (float) i); }
        }
    };
    static const Ages kAges;
    static float hannAt (int age) { return kAges.at[std::min (age, kLen)]; }
    float coef (float f) const { return 1.0f - std::exp (-kTwoPi * f / sr); }
    void follow (float pk, int m)
    {
        const float fm = (float) m;
        puff0 = puff; sky0 = sky;
        if (pk >= peak * 0.995f) { peak = std::max (pk, peak * 0.995f); peakHold = (int) (0.025f * sr); }      // held: steady on a bass note
        else if ((peakHold -= m) <= 0) peak = std::max (pk, peak - peak * std::min (1.0f, fm / (0.030f * sr)));
        slow += (peak - slow) * std::min (1.0f, fm / ((peak > slow ? 0.030f : 0.150f) * sr));
        const float on = std::max (0.0f, peak - slow - 0.15f * peak);          // how far the level jumped above its recent past
        puff += (on - puff) * std::min (1.0f, fm / (0.050f * sr));
        if (puff < 1.0e-5f && on <= 0) puff = 0;
        tail += (peak - tail) * std::min (1.0f, fm / ((peak > tail ? 0.004f : 0.280f) * sr));
        if (tail < 1.0e-4f && peak < 1.0e-4f) tail = peak = slow = 0;
        sky = tail > kFloor ? std::pow (tail, 0.7f) - kFloorLaw : 0.0f;
    }
    static constexpr float kFloor = 8.0e-3f, kFloorLaw = 0.0340497f;             // -42 dBFS, kFloor ^ 0.7
    void room (float& l, float& r)                     // 13..27 ms lines, crossed; about 0.7 s to -60 dB, darker as it goes
    {
        static constexpr int len[4] = { 587, 743, 947, 1181 };
        static constexpr float keep[4] = { 0.886f, 0.858f, 0.823f, 0.785f };     // exp (-len / 0.11 s)
        roomLow[0] += 0.069f * (l - roomLow[0]); roomLow[1] += 0.069f * (r - roomLow[1]);                    // no lows into it (500 Hz)
        const float in[4] = { l - roomLow[0], r - roomLow[1], l - roomLow[0], r - roomLow[1] };
        float o[4], sum = 0;
        for (int j = 0; j < 4; ++j) { o[j] = echo[j][(e - len[j]) & (kEcho - 1)]; damp[j] += 0.85f * (o[j] - damp[j]); o[j] = damp[j] * keep[j]; sum += o[j]; }
        sum *= 0.5f;
        for (int j = 0; j < 4; ++j) echo[j][e] = in[j] * (j < 2 ? 1.0f : -1.0f) + o[j] - sum;
        e = (e + 1) & (kEcho - 1);
        l = (o[0] - o[2]) * kRoom; r = (o[1] - o[3]) * kRoom;
    }
    static constexpr int kEcho = 2048;
    static constexpr float kRoom = 0.33f;
    LoFiAirMix now;
    float part[3] = { 1, 1, 1 };
    float sr = 44100.0f, tK = 0, k = 0, tiltLow = 1, tiltHigh = 1, tiltAir = 1, tiltBreath = 1, tiltA = 0, lpA = 0, hpA = 0, skyA = 0;
    float peak = 0, slow = 0, puff = 0, puff0 = 0, tail = 0, sky = 0, sky0 = 0, dark[2] {}, bz[2][4] {}, az[2][2] {}, damp[4] {}, roomLow[2] {};
    int w = 0, e = 0, quiet = kLine, peakHold = 0, fill = 0;
    bool rested = false, cold = true;
    uint32_t rng = 1;
    Biquad low[2], mid[2];
    Grain gr[2 * kGrains];
    float line[kLine + kCtl] {};                         // ring; its first kCtl samples again at the end: a block is one straight run
    float echo[4][kEcho] {};
};
inline const LoFiVoice::Ages LoFiVoice::kAges;
}
