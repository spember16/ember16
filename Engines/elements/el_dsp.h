// SPDX-License-Identifier: MIT
// Copyright 2014-2015 Emilie Gillet (the original: elements/dsp/voice.cc, resonator.cc, part.cc and stmlib/dsp; the full
// notice is in LICENSE and at the top of every file in upstream/).
// Copyright (C) 2026 the EMBER16 authors (this port).
//
// One voice of Mutable Instruments ELEMENTS: an exciter (bow, blow, strike) into a resonator (modal bank, one string, five
// strings in a chord). The exciters, the tube, the envelope and the diffuser ARE the original's code (upstream/); the
// resonators are rewritten for the SP-16's processor. The module's own rate and block: 32 kHz, 16 samples.
// What differs from the module (docs/ELEMENTS.md has the numbers; `asModule` switches all of it back for the comparison):
//   * modal bank: four modes at a time (NEON); a pick-up level glides over a block instead of being worked out per sample;
//     coefficients only when something moved; modes that have died away (-120 dB) are not run until the next excitation;
//   * strings: Engines/rings/rings_dsp.h's four-at-a-time strings (the same algorithm), in tune, DAMPING ends at 0.95;
//   * a silent exciter (BOW / BLOW at 0) is not run;
//   * a note has its own velocity from its first sample (the module glides there from the last note's in 0.5 ms).
#pragma once
#include "../rings/rings_dsp.h"
#include "elements/dsp/dsp.h"
#include "elements/dsp/exciter.h"
#include "elements/dsp/tube.h"
#include "elements/dsp/multistage_envelope.h"
#include "elements/dsp/fx/diffuser.h"
#include "elements/resources.h"

namespace el
{
using rg::f4; using rg::ld; using rg::st; using rg::all; using rg::add; using rg::sub; using rg::mul; using rg::mla; using rg::mls; using rg::fabs4; using rg::mn; using rg::mx;
constexpr float kRate = 32000.0f;
constexpr int kBlock = 16, kModes = 52, kBowed = 8, kBowLine = 1024;
enum Model { MODAL = 0, STRING = 1, STRINGS = 2 };

inline float peak4 (f4 a) { alignas (16) float v[4]; st (v, a); return mx (mx (v[0], v[1]), mx (v[2], v[3])); }
#ifdef RG_NEON
inline f4 max4 (f4 a, f4 b) { return vmaxq_f32 (a, b); }
#else
inline f4 max4 (f4 a, f4 b) { f4 r; for (int i = 0; i < 4; ++i) r.v[i] = mx (a.v[i], b.v[i]); return r; }
#endif

// what a voice is played with: the module's knobs, 0..1
struct Patch
{
    float contour, bow, bowTimbre, blow, flow, blowTimbre, strike, mallet, strikeTimbre, geometry, brightness, damping, position;
    int model; bool wide;                                              // wide = the second pick-up is heard (SPACE > 0)
};

// ---- the modal bank (elements/dsp/resonator.cc) ---------------------------------------------------------------------------
struct Modal
{
    alignas (16) float g[kModes], rg_[kModes], h[kModes], s1[kModes], s2[kModes], amC[kModes], amS[kModes], toC[kModes], toS[kModes];
    alignas (16) float bg[kBowed], brg[kBowed], bh[kBowed], br[kBowed], b1[kBowed], b2[kBowed];
    int32_t bd[kBowed]; int bw;
    float key[4]; float lastPos; uint32_t clock; bool allModes;      // allModes: also those that have died away (the test)
    float lfo, bowSignal; int modes; bool fresh, bowAwake; uint32_t awake;   // awake: a bit per group of four
    float line[kBowLine][kBowed];

    void clear()
    {
        std::memset (s1, 0, sizeof s1); std::memset (s2, 0, sizeof s2); std::memset (b1, 0, sizeof b1); std::memset (b2, 0, sizeof b2);
        bowSignal = 0; fresh = true; awake = 0; bowAwake = false; key[0] = -1.0f; lastPos = -1.0f;
        std::memset (line, 0, sizeof line); bw = 0;
    }
    void coefficients (float f, float geometry, float brightness, float damping, bool asModule)
    {
        ++clock;                                                       // the module takes turns with the modes above the 25th
        if (! asModule && key[0] == f && key[1] == geometry && key[2] == brightness && std::fabs (key[3] - damping) < 2.0e-5f) return;
        key[0] = f; key[1] = geometry; key[2] = brightness; key[3] = damping;
        float stiffness = rg::lut (elements::lut_stiffness, geometry, 256.0f), harmonic = f, stretch = 1.0f;
        float q = 500.0f * rg::lut (elements::lut_4_decades, damping * 0.8f, 256.0f);
        float att = 1.0f - geometry; att *= att; att *= att; att *= att;
        const float br0 = brightness * (1.0f - 0.2f * att);
        float loss = br0 * (2.0f - br0) * 0.85f + 0.15f;
        const float lossRate = geometry * (2.0f - geometry) * 0.1f;
        modes = 0;
        for (int i = 0; i < kModes; ++i)
        {
            float pf = harmonic * stretch;
            if (pf >= 0.49f) pf = 0.49f; else modes = i + 1;
            const bool turn = ! asModule || i <= 24 || (i & 1) == (int) (clock & 1);
            const float gg = rg::tanFast (pf), r = 1.0f / (1.0f + pf * q);
            if (turn) { g[i] = gg; rg_[i] = r + gg; h[i] = 1.0f / (1.0f + r * gg + gg * gg); }
            if (i < kBowed)
            {
                int32_t period = (int32_t) (1.0f / pf); while (period >= kBowLine) period >>= 1;
                const float r2 = 1.0f / (1.0f + pf * 1500.0f);
                bd[i] = period; bg[i] = gg; br[i] = r2; brg[i] = r2 + gg; bh[i] = 1.0f / (1.0f + r2 * gg + gg * gg);
            }
            stretch += stiffness;
            stiffness *= stiffness < 0.0f ? 0.93f : 0.98f;
            loss += lossRate * (1.0f - loss);
            harmonic += f; q *= loss;
        }
        lastPos = -1.0f;                                               // the number of modes heard may have changed
    }
    // stmlib CosineOscillator, approximate: each mode's level for a pick-up at `at`
    void levels (float at, float* to) const
    {
        float fr = at - 0.25f, sign = 16.0f;
        if (fr < 0.0f) fr = -fr; else if (fr > 0.5f) fr -= 0.5f; else sign = -16.0f;
        const float c = sign * fr * (1.0f - 2.0f * fr);
        float y1 = c * 0.25f, y0 = 0.5f;
        for (int i = 0; i < kModes; ++i) { const float t = y0; y0 = c * y0 - y1; y1 = t; to[i] = i < modes ? t + 0.5f : 0.0f; }
    }
    struct Four
    {
        f4 a, b, c, s, G, RG, H, dc, ds;
        Four (Modal& m, int i, f4 step) : a (ld (m.s1 + i)), b (ld (m.s2 + i)), c (ld (m.amC + i)), s (ld (m.amS + i)), G (ld (m.g + i)), RG (ld (m.rg_ + i)), H (ld (m.h + i)),
                                          dc (mul (sub (ld (m.toC + i), c), step)), ds (mul (sub (ld (m.toS + i), s), step)) {}
        inline __attribute__ ((always_inline)) f4 tick (f4 x)
        {
            const f4 hp = mul (sub (mls (x, RG, a), b), H);
            const f4 t = mul (G, hp), bp = add (t, a); a = add (t, bp);
            const f4 u = mul (G, bp), lp = add (u, b); b = add (u, lp);
            return bp;
        }
    };
    // two groups at once: each waits for its own last sample, so the other one fills the gap
    template <bool WIDE, bool RAMP> void run (const float* x, float* C, float* S, int i, bool two, int n)
    {
        const f4 step = all (1.0f / (float) n);
        Four A (*this, i, step), B (*this, two ? i + 4 : i, step);
        for (int k = 0; k < n; ++k)
        {
            const f4 in = all (x[k]), y = A.tick (in);
            if (RAMP) { A.c = add (A.c, A.dc); if (WIDE) A.s = add (A.s, A.ds); }
            f4 c = mla (ld (C + k * 4), y, A.c), s = WIDE ? mla (ld (S + k * 4), y, A.s) : c;
            if (two)
            {
                const f4 z = B.tick (in);
                if (RAMP) { B.c = add (B.c, B.dc); if (WIDE) B.s = add (B.s, B.ds); }
                c = mla (c, z, B.c); if (WIDE) s = mla (s, z, B.s);
            }
            st (C + k * 4, c); if (WIDE) st (S + k * 4, s);
        }
        st (s1 + i, A.a); st (s2 + i, A.b); if (two) { st (s1 + i + 4, B.a); st (s2 + i + 4, B.b); }
        const uint32_t bits = two ? 3u << (i >> 2) : 1u << (i >> 2);
        f4 p = max4 (fabs4 (A.a), fabs4 (A.b)); if (two) p = max4 (p, max4 (fabs4 (B.a), fabs4 (B.b)));
        if (peak4 (p) < 1.0e-6f) awake &= ~bits; else awake |= bits;
    }
    // in: the excitation; centre, side: the two pick-ups (side = second - first). bow: how hard the bow presses, a sample each
    void process (const float* in, const float* bow, bool bowing, float position, bool wide, float* centre, float* side, int n, bool asModule)
    {
        constexpr float lfoRate = 0.5f / kRate, lfoOffset = 0.1f;            // the module's stereo drift (Part::Init's values)
        if (asModule) for (int k = 0; k < n; ++k) lfo += lfoRate; else lfo += lfoRate * (float) n;       // (its float sum runs a little slow)
        if (lfo >= 1.0f) lfo -= 1.0f;
        if (position != lastPos) { levels (position, toC); lastPos = position; }
        if (wide) levels (lfoOffset + (lfo > 0.5f ? 1.0f - lfo : lfo), toS);
        if (fresh) { std::memcpy (amC, toC, sizeof amC); std::memcpy (amS, toS, sizeof amS); fresh = false; }
        alignas (16) float x[kBlock], C[kBlock * 4], S[kBlock * 4];
        float loud = 0.0f;
        for (int k = 0; k < n; ++k) { x[k] = in[k] * 0.125f; loud = mx (loud, std::fabs (x[k])); }
        std::memset (C, 0, sizeof C); std::memset (S, 0, sizeof S);
        const bool heard = loud > 1.0e-8f || asModule || allModes;
        bool move = wide; for (int i = 0; i < kModes && ! move; ++i) move = amC[i] != toC[i];
        for (int i = 0; i < modes; i += 8)
        {
            const bool two = i + 4 < modes;
            if (! heard && ! (awake & (3u << (i >> 2)))) continue;
            if (wide) run<true, true> (x, C, S, i, two, n);
            else if (move) run<false, true> (x, C, S, i, two, n);
            else run<false, false> (x, C, S, i, two, n);
        }
        std::memcpy (amC, toC, sizeof amC); if (wide) std::memcpy (amS, toS, sizeof amS);
        for (int k = 0; k < n; ++k)
        {
            const float* c = C + k * 4; const float* s = S + k * 4;
            centre[k] = (c[0] + c[1]) + (c[2] + c[3]); side[k] = wide ? (s[0] + s[1]) + (s[2] + s[3]) - centre[k] : 0.0f;
        }
        if (bowing || heard || bowAwake) bowed (x, bow, centre, n);
    }
    // the eight lowest modes once more, as narrow band-passes with a delay of one period each: what the bow grips. They ring
    // along with every strike too, softly
    void bowed (const float* x, const float* bow, float* centre, int n)
    {
        const int have = modes < kBowed ? modes : kBowed;
        alignas (16) float on[kBowed], rd[kBowed], out[kBowed];
        for (int i = 0; i < kBowed; ++i) on[i] = i < have ? 1.0f : 0.0f;
        const f4 O0 = ld (on), O1 = ld (on + 4), G0 = ld (bg), G1 = ld (bg + 4), RG0 = ld (brg), RG1 = ld (brg + 4), H0 = ld (bh), H1 = ld (bh + 4),
                 R0 = mul (ld (br), O0), R1 = mul (ld (br + 4), O1), A0 = mul (ld (amC), all (8.0f)), A1 = mul (ld (amC + 4), all (8.0f)), k99 = all (0.99f);
        f4 a0 = ld (b1), a1 = ld (b1 + 4), c0 = ld (b2), c1 = ld (b2 + 4), pk = all (0.0f);
        float sig = bowSignal; int W = bw;
        for (int k = 0; k < n; ++k)
        {
            for (int i = 0; i < kBowed; ++i) rd[i] = line[(W + bd[i]) & (kBowLine - 1)][i];
            const f4 d0 = mul (ld (rd), k99), d1 = mul (ld (rd + 4), k99), in = all (x[k] + sig);
            st (out, add (d0, d1)); const float sum = (out[0] + out[1]) + (out[2] + out[3]);
            f4 hp = mul (sub (mls (add (in, d0), RG0, a0), c0), H0), t = mul (G0, hp), bp = add (t, a0); a0 = add (t, bp);
            f4 u = mul (G0, bp), lp = add (u, c0); c0 = add (u, lp); const f4 y0 = mul (bp, R0);
            hp = mul (sub (mls (add (in, d1), RG1, a1), c1), H1); t = mul (G1, hp); bp = add (t, a1); a1 = add (t, bp);
            u = mul (G1, bp); lp = add (u, c1); c1 = add (u, lp); const f4 y1 = mul (bp, R1);
            st (line[W], y0); st (line[W] + 4, y1); W = (W - 1) & (kBowLine - 1);
            st (out, mla (mul (y0, A0), y1, A1)); centre[k] += (out[0] + out[1]) + (out[2] + out[3]);
            pk = max4 (pk, max4 (fabs4 (y0), fabs4 (y1)));
            // Resonator::BowTable
            const float v = 0.13f * bow[k] - sum; float w = std::fabs (v * 6.0f) + 0.75f; w *= w; w *= w; w = 0.25f / w;
            sig = v * (w < 0.0025f ? 0.0025f : w > 0.245f ? 0.245f : w);
        }
        st (b1, a0); st (b1 + 4, a1); st (b2, c0); st (b2 + 4, c1); bowSignal = sig; bw = W;
        bowAwake = peak4 (pk) > 1.0e-7f;
    }
};

// ---- the voice (elements/dsp/voice.cc) -----------------------------------------------------------------------------------
struct Voice
{
    elements::MultistageEnvelope envelope; elements::Tube tube; elements::Exciter bow, blow, strike; elements::Diffuser diffuser;
    float diffuserMem[1024];
    float strength, envValue, dcx, dcy, chordIndex; bool gateWas; int diffuse;     // diffuse: samples until the diffuser is empty
    int modelNow; float strKey[6]; bool strNew; int wipe;                         // wipe: string frames still to clear after a kill
    Modal modal;
    alignas (16) rg::Strings4 str[2];
    float peak;                                                         // of the last block's output

    static float chord (int c, int i)
    {
        static const float t[11][5] = { { 0, -12, 0, .01f, 12 }, { 0, -12, 3, 7, 10 }, { 0, -12, 3, 7, 12 }, { 0, -12, 3, 7, 14 }, { 0, -12, 3, 7, 17 }, { 0, -12, 7, 12, 19 },
                                        { 0, -12, 4, 7, 17 }, { 0, -12, 4, 7, 14 }, { 0, -12, 4, 7, 12 }, { 0, -12, 4, 7, 11 }, { 0, -12, 5, 7, 12 } };
        return t[c][i];
    }
    // the slot's memory is zeroed
    void init()
    {
        using namespace elements;
        envelope.Init(); tube.Init(); bow.Init(); blow.Init(); strike.Init(); diffuser.Init (diffuserMem);
        bow.set_model (EXCITER_MODEL_FLOW); bow.set_parameter (0.7f); bow.set_timbre (0.5f); blow.set_model (EXCITER_MODEL_GRANULAR_SAMPLE_PLAYER);
        envelope.set_adsr (0.5f, 0.5f, 0.5f, 0.5f);
        gateWas = false; strength = envValue = dcx = dcy = chordIndex = peak = 0; diffuse = 0; modelNow = -1; wipe = 0;
        modal.clear(); str[0].clear(); str[1].clear(); str[1].seed = 77;
    }
    // stop dead: nothing of the old note may come back. The strings are long: a note's own period is wiped at once, the rest
    // while it plays (the write position walks away from it at 16 a block)
    void kill()
    {
        std::memset (modal.s1, 0, sizeof modal.s1); std::memset (modal.s2, 0, sizeof modal.s2); std::memset (modal.b1, 0, sizeof modal.b1); std::memset (modal.b2, 0, sizeof modal.b2);
        modal.awake = 0; modal.bowAwake = false; modal.bowSignal = 0;
        for (rg::Strings4& s : str) for (float* p : { s.x1, s.x2, s.s1, s.s2, s.dcx, s.dcy, s.curved, s.noise }) std::memset (p, 0, 16);
        dcx = dcy = 0; wipe = rg::kLine; gateWas = false; envValue = 0; diffuse = 0; envelope.Init(); strNew = true; for (rg::Strings4& s : str) s.fresh = true;
        std::memset (diffuserMem, 0, sizeof diffuserMem); std::memset ((void*) &tube, 0, sizeof tube); tube.Init();
    }
    void wipeStep (float f)
    {
        if (wipe <= 0) return;
        const int from = rg::kLine - wipe;                              // offset ahead of the write position (= older sound)
        int per = 256; if (from == 0) { const int need = (int) (2.1f / f) + 8; per = need > per ? need : per; }   // the first time: what this note can read
        if (per > wipe) per = wipe;
        const auto zero = [] (void* line, int size, int bytes, int at, int count)
        {
            if (count > size) count = size;
            at &= size - 1; const int first = count < size - at ? count : size - at;
            std::memset ((char*) line + at * bytes, 0, (size_t) (first * bytes)); std::memset (line, 0, (size_t) ((count - first) * bytes));
        };
        for (rg::Strings4& s : str) { zero (s.line, rg::kLine, 16, s.w + from + 1, per); if (from < rg::kStretch) zero (s.stretch, rg::kStretch, 16, s.ws + from + 1, per < rg::kStretch - from ? per : rg::kStretch - from); }
        if (from < kBowLine) zero (modal.line, kBowLine, (int) sizeof modal.line[0], modal.bw + from + 1, per < kBowLine - from ? per : kBowLine - from);
        wipe -= per;
    }
    // (the module's limiter; past 3 it stays at full scale instead of growing again)
    static float softLimit (float x) { x = x > 3.0f ? 3.0f : x < -3.0f ? -3.0f : x; return x * (27.0f + x * x) / (27.0f + 9.0f * x * x); }

    // f = frequency / 32000; vel = the module's STRENGTH 0..1; extra = the player's own mallet (nullptr = none)
    void process (const Patch& p, float f, float vel, bool gate, const float* extra, float* raw, float* centre, float* side, int n, bool asModule)
    {
        using namespace elements;
        const uint8_t flags = gate ? (uint8_t) (EXCITER_FLAG_GATE | (gateWas ? 0 : EXCITER_FLAG_RISING_EDGE)) : (uint8_t) (gateWas ? EXCITER_FLAG_FALLING_EDGE : 0);
        gateWas = gate;
        wipeStep (f);
        // the envelope of BOW and BLOW
        float gain = 1.0f;
        if (p.contour < 0.4f) { const float a = p.contour * 0.75f + 0.15f, dr = a * 1.8f; envelope.set_adsr (a, dr, 0.0f, dr); gain = 5.0f - p.contour * 10.0f; }
        else if (p.contour < 0.6f) envelope.set_adsr (0.45f, 0.81f, (p.contour - 0.4f) * 5.0f, 0.81f);
        else { const float a = (1.0f - p.contour) * 0.75f + 0.15f, dr = a * 1.8f; envelope.set_adsr (a, dr, 1.0f, dr); }
        const float env = envelope.Process (flags) * gain, dEnv = (env - envValue) / (float) n;

        float bowX[kBlock], blowX[kBlock], hitX[kBlock], press[kBlock];
        const bool doBow = p.bow > 0.0f || asModule, doBlow = p.blow > 0.0f || asModule;
        if (doBow) { bow.set_timbre (p.bowTimbre * (0.4f + 0.6f * p.brightness)); bow.Process (flags, bowX, (size_t) n); }
        if (doBlow)
        {
            float level = p.blow * 1.5f; const float tubeLevel = level > 1.0f ? (level - 1.0f) * 2.0f : 0.0f; level = level < 1.0f ? level * 0.4f : 0.4f;
            blow.set_parameter (p.flow); blow.set_timbre (p.blowTimbre); blow.set_signature (0.0f);
            blow.Process (flags, blowX, (size_t) n);
            tube.Process (f, env, p.damping, tubeLevel, blowX, tubeLevel * 0.5f, (size_t) n);
            for (int i = 0; i < n; ++i) blowX[i] = blowX[i] * level + 0.0f;
            diffuse = 4096;
        }
        else std::memset (blowX, 0, sizeof blowX);
        if (diffuse > 0) { diffuser.Process (blowX, (size_t) n); diffuse -= n; }
        strike.set_meta (p.mallet <= 0.4f ? p.mallet * 0.625f : p.mallet * 1.25f - 0.25f, EXCITER_MODEL_SAMPLE_PLAYER, EXCITER_MODEL_PARTICLES);
        strike.set_timbre (p.strikeTimbre); strike.set_signature (0.0f);
        strike.Process (flags, hitX, (size_t) n);
        float hitLevel = p.strike * 1.25f; const float bleed = hitLevel > 1.0f ? (hitLevel - 1.0f) * 2.0f : 0.0f; hitLevel = (hitLevel < 1.0f ? hitLevel : 1.0f) * 1.5f;

        // all of it together
        // (a mallet's whole hit is in its first sample: it must have this note's velocity, not what is left of the last one's)
        if (! asModule && (flags & EXCITER_FLAG_RISING_EDGE)) strength = vel * 256.0f;
        const float to = vel * 256.0f, dS = (to - strength) / (float) n; float loud = 0.0f;
        float s = strength, e = envValue, accent = accentOf (to);
        const bool glide = to != strength;
        for (int i = 0; i < n; ++i)
        {
            if (glide) { s += dS; accent = accentOf (s); }
            e += dEnv;
            press[i] = e * p.bow; hitX[i] *= accent;
            float x = blowX[i] * e * accent + hitX[i] * hitLevel;
            if (doBow) x += bowX[i] * press[i] * 0.125f * accent;
            if (extra != nullptr) x += extra[i] * accent;
            raw[i] = x * 0.5f; loud = mx (loud, std::fabs (raw[i]));
        }
        strength = asModule ? s : to; envValue = asModule ? e : env;
        // some mallets mute the sound with the palm when the key goes up
        float damping = p.damping - strike.damping() * hitLevel * 0.125f - (1.0f - press[0]) * p.bow * 0.0625f;
        if (damping <= 0.0f) damping = 0.0f;

        if (p.model != modelNow) { if (modelNow >= 0) { modal.fresh = true; } modelNow = p.model; strNew = true; for (rg::Strings4& q : str) q.fresh = true; }
        if (p.model == MODAL)
        {
            modal.coefficients (f, p.geometry, p.brightness, damping, asModule);
            modal.process (raw, press, p.bow > 0.0f, p.position, p.wide, centre, side, n, asModule);
        }
        else strings (p, f, damping, raw, centre, side, n, asModule);
        for (int i = 0; i < n; ++i) centre[i] += bleed * hitX[i];
    }
    static float accentOf (float s)
    {
        const int i = (int) s; return elements::lut_accent_gain_coarse[i] * elements::lut_accent_gain_fine[(int) (256.0f * (s - (float) i))];
    }
    void strings (const Patch& p, float f, float damping, float* raw, float* centre, float* side, int n, bool asModule)
    {
        const int count = p.model == STRING ? 1 : 5;
        const float pole = 1.0f - 10.0f / kRate, norm = 1.0f / (float) count;
        for (int i = 0; i < n; ++i) { const float old = dcx; dcx = raw[i]; raw[i] = dcy = dcy * pole + dcx - old; }
        for (int i = 0; i < n; ++i) raw[i] *= norm;
        const float c = p.geometry * 10.0f; int ci = (int) (c + (c > chordIndex ? -0.1f : 0.1f) + 0.5f); ci = ci < 0 ? 0 : ci > 10 ? 10 : ci; chordIndex = (float) ci;
        if (! asModule) damping = mn (damping, 0.95f);
        const float key[6] = { f, p.geometry, p.brightness, damping, p.position, (float) p.model };
        if (strNew || std::memcmp (key, strKey, sizeof key) != 0)
        {
            std::memcpy (strKey, key, sizeof key);
            const rg::Knobs k { p.geometry, p.brightness, damping, p.position };
            const auto bend = [] (float d) { return d < 0.24f ? (d - 0.24f) * 4.166f : d > 0.26f ? (d - 0.26f) * 1.35135f : 0.0f; };
            const float d = p.model == STRING ? bend (p.geometry) : bend (p.brightness < 0.5f ? 0.0f : (p.brightness - 0.5f) * -0.4f);
            for (int b = 0; b * 4 < count; ++b)
            {
                rg::Strings4& q = str[b]; q.dcPole = 1.0f - 20.0f / kRate; q.keep = p.model == STRING;
                for (int i = 0; i < (count == 4 * b + 1 ? 1 : 4); ++i)
                {
                    const int j = b * 4 + i; const bool on = j < count;
                    float hz = p.model == STRING || ! on ? f : f * rg::ratio (chord (ci, j));
                    while (hz * (float) (rg::kLine - 8) < 1.0f) hz *= 2.0f;
                    hz = mn (hz, 0.22f);
                    q.set (i, hz, d, k, damping, kRate, asModule);
                    q.gainA[i] = q.gainP[i] = on ? 1.0f : 0.0f; q.gainM[i] = 0.0f;
                }
            }
            strNew = false;
        }
        alignas (16) static const float pan1[4] = { 1, 0, 0, 0 }, pan4[4] = { 1, 1, 1, 1 };
        rg::Sum o; std::memset (o.a, 0, sizeof o.a); std::memset (o.p, 0, sizeof o.p); std::memset (o.m, 0, sizeof o.m);
        str[0].process (raw, count == 1 ? pan1 : pan4, o, n, asModule, count == 1);
        if (count == 5) str[1].process (raw, pan1, o, n, asModule, true);
        for (int i = 0; i < n; ++i) { centre[i] = o.a[i] - o.p[i]; side[i] = o.a[i] + o.p[i]; }
    }
};
}
