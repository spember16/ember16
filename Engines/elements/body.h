// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// MODEL = BODY: struck things as they are. The module's modal bank walks through one long line of shapes, so most of its places belong to no
// real instrument (their loudest partial is not the note). Here each body is a list of partials: ratio, level, ring time, measured on
// recordings (docs/ELEMENTS_BODIES.md) or known from the physics of bars, combs, shells and skins, hit by a mallet pulse and a little noise.
// LOG is the odd one out: amapiano's log drum was never a drum but an FM bass, so it is one here.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
namespace el
{
constexpr int kParts = 20;
struct Part { float ratio, db, t60, rise, phase; };                 // rise: seconds until it is there (gongs bloom); phase (radians, 0 = a sine): neighbours that belong together
// give wood its knock only when they start as in the recording
struct BodyDef { const char* name; float hz, slope; float noise, noiseHz, noiseMs; Part p[kParts]; };   // t60 as at hz, shorter with the pitch: (hz / f) ^ slope
const BodyDef kBodies[] = {
    { "LOG",      55,  .35f, 0,    0,    0,   {} },
    { "MARIMBA",  220, .55f, 0.286f, 700,  7,   { { 1.0f, 0.0f, 1.5f }, { 4.0f, -5.4f, 0.5f }, { 9.9f, 3.0f, 0.2f }, { 16.2f, 3.0f, 0.09f } } },
    { "KALIMBA",  440, .60f, 0.9f, 260,  14,  { { 1.0f, 0.0f, 1.0f }, { 2.01f, -12.7f, 0.6f }, { 5.9f, 2.8f, 0.28f }, { 11.4f, 3.0f, 0.13f }, { 16.6f, 3.0f, 0.08f } } },
    { "BLOCK", 1354.0f, 0.10f, 2.0f, 7000, 14.0f, { { 1.0278f, 0.0f, 0.152f, 0.0f, 0.04f }, { 0.9529f, -2.9f, 0.067f, 0.0f, 1.97f }, { 0.9999f, -3.3f, 0.199f, 0.0f, -2.88f }, { 0.9948f, -4.7f, 0.163f, 0.0f, -2.97f }, { 0.9835f, -4.9f, 0.266f, 0.0f, -1.26f }, { 1.0524f, -9.5f, 0.150f, 0.0f, 2.26f }, { 0.9159f, -9.8f, 0.196f, 0.0f, 0.01f }, { 1.0222f, -13.1f, 0.485f, 0.0f, -0.23f }, { 2.2471f, -13.5f, 0.167f, 0.0f, 3.13f }, { 1.7143f, -15.0f, 0.112f, 0.0f, 1.71f }, { 1.7670f, -15.1f, 0.083f, 0.0f, -2.26f }, { 2.3298f, -16.6f, 0.152f, 0.0f, -1.50f }, { 0.8911f, -16.7f, 0.163f, 0.0f, -1.59f }, { 2.2126f, -17.2f, 0.138f, 0.0f, 0.14f }, { 1.6082f, -17.2f, 0.168f, 0.0f, 1.45f }, { 0.9701f, -17.9f, 0.595f, 0.0f, 1.82f }, { 0.8543f, -19.6f, 0.181f, 0.0f, -1.06f }, { 2.1569f, -19.7f, 0.138f, 0.0f, -3.12f }, { 1.4154f, -21.0f, 0.138f, 0.0f, -0.01f }, { 2.9541f, -22.2f, 0.168f, 0.0f, 1.36f } } },
    { "SLIT",     108, .40f, .30f, 420,  9,   { { 1.0f, 0.0f, 1.0f }, { 1.46f, -6.0f, 0.45f }, { 1.99f, -1.8f, 0.4f }, { 3.0f, -3.8f, 0.38f }, { 4.55f, 3.0f, 0.19f }, { 9.0f, 2.1f, 0.2f } } },
    { "GLASS",    440, .50f, 0.125f, 5200, 2,   { { 1.0f, 0.0f, 3.6f }, { 1.0035f, -6.9f, 3.3f }, { 2.32f, -9.4f, 2.4f }, { 4.25f, -11.1f, 1.4f }, { 6.63f, -14.5f, 0.9f }, { 9.38f, -17.9f, 0.55f } } },
    { "COMB",     440, .45f, 0.32f, 3500, 2,   { { 1.0f, 0.0f, 2.2f }, { 3.99f, -0.0f, 0.75f }, { 10.8f, -3.0f, 0.4f }, { 18.6f, -5.8f, 0.25f }, { 20.5f, 1.2f, 0.25f } } },
    { "ICE",      880, .50f, 0.2f, 6500, 2,   { { 1.0f, 0.0f, 0.8f }, { 2.756f, -3.3f, 0.5f }, { 5.404f, -3.9f, 0.32f }, { 8.933f, -4.3f, 0.2f } } },
    { "VIBES",    220, .55f, 0.15f, 1200, 4,   { { 1.0f, 0.0f, 5.0f }, { 4.0f, -14.8f, 1.3f }, { 10.3f, -4.2f, 0.38f }, { 3.0f, -33.7f, 2.5f } } },
    { "BOWL",     220, .50f, 0.06f, 2500, 3,   { { 1.0f, 0.0f, 10.0f }, { 1.0045f, -5.0f, 9.0f }, { 2.71f, -4.7f, 5.5f }, { 2.722f, -10.7f, 5.0f }, { 5.0f, -12.0f, 2.6f }, { 5.03f, -16.9f, 2.4f }, { 7.9f, -18.8f, 1.3f }, { 11.3f, -24.8f, 0.7f } } },
    { "GONG",     140, .35f, 0.125f, 300,  20,  { { 1, 0, 15 }, { 2.0f, -12, 10, .02f }, { 2.25f, -13, 8, .03f }, { 2.45f, -13, 10, .04f }, { 2.99f, -14, 4, .05f }, { 3.14f, -18, 5, .06f }, { 3.25f, -15, 4, .06f },
                                                { 3.40f, -10, 4.5f, .08f }, { 4.11f, -14, 4.5f, .10f }, { 5.23f, -17, 3.6f, .12f }, { 6.31f, -19, 3.0f, .14f }, { 7.74f, -21, 2.4f, .16f }, { 9.42f, -24, 1.9f, .18f }, { 11.3f, -27, 1.4f, .20f } } },
    { "PAN",      220, .30f, .10f, 1500, 3,   { { 1.0f, 0.0f, 1.5f }, { 2.0f, -5.2f, 1.8f, 0.01f }, { 3.0f, -9.1f, 0.8f }, { 4.01f, -7.3f, 1.2f, 0.006f }, { 5.02f, -16.4f, 0.7f }, { 6.03f, -11.1f, 0.8f }, { 8.05f, -12.4f, 0.7f } } },
    { "TOM",      136, .35f, 1.2f, 900,  8,   { { 1.0f, 0.0f, 1.1f }, { 1.31f, -15.6f, 0.8f }, { 1.59f, -10.6f, 0.8f }, { 2.14f, -6.9f, 0.5f }, { 2.3f, -8.1f, 0.45f }, { 2.65f, -6.9f, 0.4f }, { 3.1f, -4.3f, 0.32f } } },
    { "HAND",     144, .35f, 1.35f, 2300, 6,   { { 1.0f, 0.0f, 0.95f }, { 1.62f, -7.6f, 0.35f }, { 2.2f, -2.0f, 0.26f }, { 3.25f, 1.1f, 0.22f }, { 5.0f, 3.0f, 0.12f } } },
    { "TABLA",    220, .35f, 0.75f, 2600, 4,   { { 1.0f, -4.0f, 1.4f }, { 2.0f, 0.0f, 1.2f }, { 3.0f, -4.0f, 0.9f }, { 4.02f, -6.4f, 0.6f }, { 5.04f, -7.9f, 0.4f }, { 6.2f, -8.0f, 0.2f } } },
    { "TAIKO",    77,  .30f, 1.6f, 500,  12,  { { 1.0f, 0.0f, 1.4f }, { 1.55f, -8.6f, 0.8f }, { 2.17f, -8.9f, 0.7f }, { 2.67f, -5.9f, 0.5f }, { 3.2f, -3.2f, 0.35f }, { 4.1f, 3.0f, 0.2f } } },
};
constexpr int kBodyCount = (int) (sizeof kBodies / sizeof kBodies[0]);

struct BodyPatch { int body; float hard, shape, bright, ring, pos, noise, strike, click, drop, dropS, drive, sub, vel, bow, blow; };   // 0..1; drop in semitones, dropS in seconds; shape, bright, ring: .5 = as it is
struct Body
{
    float re[kParts], im[kParts], cr[kParts], ci[kParts], g[kParts], gTo[kParts], pc[kParts], ps[kParts], up[kParts], upC[kParts]; int n, was;
    float key[6]; float dropNow, ph, ph2, ph3, idx, idx2, amp, subPh, subAmp, lp, lp2, nAmp; int pulseAt, pulseLen; float pulse, saw, push, breath, sawLp; uint32_t seed; bool hot;
    void clear() { std::memset (this, 0, sizeof *this); was = -1; seed = 0x5a17u; }
    static float k60 (float t, float rate) { return std::exp (-6.9077553f / (t * rate)); }
    void hit (const BodyPatch& p, float rate)               // a new stroke on what still rings
    {
        const float soft = p.hard + .35f * (p.vel - .8f), h = soft < 0 ? 0 : soft > 1 ? 1 : soft;
        pulseLen = (int) (rate * .0042f * std::exp2f (-6.0f * h)); if (pulseLen < 1) pulseLen = 1; pulseAt = 0; pulse = 2.0f / (float) (pulseLen + 1);
        dropNow = 1.0f; idx = idx2 = 1.0f; amp = 1.0f; subAmp = 1.0f; ph = ph2 = ph3 = subPh = 0.0f; nAmp = 1.0f; hot = true;
        for (float& u : up) u = 0.0f;
    }
    // f = the note, cycles per sample. in = the player's own mallet (nullptr: the built-in one)
    void process (const BodyPatch& p, float f, const float* in, float* C, float* S, int len, float rate)
    {
        const BodyDef& d = kBodies[p.body < 0 ? 0 : p.body >= kBodyCount ? kBodyCount - 1 : p.body];
        if (was != p.body) { for (int i = 0; i < kParts; ++i) re[i] = im[i] = 0; was = p.body; key[0] = -1; for (float& x : g) x = -1; }
        const float fall = p.drop > 0.0f ? std::exp (-(float) len * 3.0f / (p.dropS * rate)) : 0.0f, bend = p.drop * dropNow, f1 = f * (bend > 1.0e-3f ? std::exp2f (bend * (1.0f / 12.0f)) : 1.0f); dropNow *= fall;
        const float ring = std::exp2f ((p.ring - .5f) * 6.0f), touch = std::pow (std::fmax (.02f, p.vel), 1.7f), level = p.strike * 1.25f * touch;
        if (p.body == 0) { log (p, f1, f, ring, level, touch, C, S, len, rate); return; }
        if (key[0] != f1 || key[1] != p.ring || key[2] != p.shape || key[3] != p.bright || key[4] != p.pos)
        {
            key[0] = f1; key[1] = p.ring; key[2] = p.shape; key[3] = p.bright; key[4] = p.pos; n = 0;
            const float high = std::pow (d.hz / (f * rate), d.slope) * ring;
            for (int i = 0; i < kParts && d.p[i].ratio > 0.0f; ++i)
            {
                const Part& q = d.p[i]; const float r = p.shape == .5f ? q.ratio : std::pow (q.ratio, 1.0f + (p.shape - .5f) * .8f), w = f1 * r; n = i + 1;
                if (w > .42f) { gTo[i] = cr[i] = ci[i] = 0; continue; }
                const float k = k60 (std::fmax (.012f, q.t60 * high), rate); cr[i] = k * std::cos (6.2831853f * w); ci[i] = k * std::sin (6.2831853f * w);
                gTo[i] = std::pow (10.0f, q.db * .05f) * std::pow (q.ratio, (p.bright - .5f) * 3.0f) * (p.pos > 0.0f ? .12f + .88f * std::fabs (std::cos ((float) i * p.pos * 1.5707963f)) : 1.0f);
                pc[i] = std::sin (q.phase); ps[i] = std::cos (q.phase); upC[i] = q.rise > 0.0f ? 1.0f - std::exp (-1.0f / (q.rise * rate)) : 1.0f;
            }
        }
        float ex[64]; const float nk = d.noiseMs > 0 ? std::exp (-1.0f / (d.noiseMs * .001f * rate)) : 0.0f, c = d.noiseHz > 0 ? 1.0f - std::exp (-6.2831853f * d.noiseHz * (.6f + .8f * p.hard) / rate) : 0.0f, nl = p.noise * d.noise * 2.0f * level * (.4f + .6f * p.hard);
        float thud[64];
        for (int i = 0; i < len; ++i)
        {
            float x = 0; if (in != nullptr) x = in[i] * .25f; else if (pulseAt < pulseLen) { const float t = ((float) pulseAt + .5f) / (float) pulseLen; ++pulseAt; const float w = std::sin (3.1415927f * t); x = pulse * w * w * level; }
            seed = seed * 1664525u + 1013904223u; const float r = (float) (int32_t) seed * 4.6566e-10f; lp += c * (r - lp); lp2 += c * .35f * (lp - lp2); thud[i] = (lp - lp2) * nAmp * nl; nAmp *= nk; if (nAmp < 1.0e-5f) nAmp = 0; ex[i] = x + thud[i] * .05f;
        }
        for (int i = 0; i < len; ++i) { C[i] = in == nullptr ? thud[i] : 0.0f; S[i] = 0.0f; }
        if (p.bow > 0 || p.blow > 0 || push > 1.0e-5f || breath > 1.0e-5f)
        {   // a bow drags it round at its own pitch, breath rushes past it (both fade in: nothing jumps)
            for (int i = 0; i < len; ++i)
            {
                push += .0012f * (p.bow - push); breath += .0012f * (p.blow - breath); saw += f1; if (saw >= 1) saw -= 1; seed = seed * 1664525u + 1013904223u; const float r = (float) (int32_t) seed * 4.6566e-10f;
                sawLp += .25f * (2.0f * saw - 1.0f - sawLp); ex[i] += .010f * push * (sawLp + .15f * r) + .016f * breath * r; C[i] += .02f * breath * r;
            }
        }
        for (int k = 0; k < n; ++k)
        {
            if (g[k] < 0) g[k] = gTo[k];                 // (a turned knob glides: 4 ms)
            float a = re[k], b = im[k], u = up[k], gk = g[k]; const float x = cr[k], y = ci[k], uc = upC[k], fc = pc[k], fs = ps[k], dg = (gTo[k] - gk) * (1.0f / 8.0f) / (float) len; float* const o = S; const float side = (k & 1) != 0 ? .45f : k == 0 ? 0.0f : -.45f;
            for (int i = 0; i < len; ++i) { const float t = a * x - b * y + ex[i]; b = a * y + b * x; a = t; u += uc * (1.0f - u); gk += dg; const float v = (b * fs + a * fc) * gk * u; C[i] += v; o[i] += v * side; }
            if (a * a + b * b < 1.0e-14f) a = b = 0.0f; re[k] = a; im[k] = b; up[k] = u; g[k] = gk;
        }
        extras (p, f, ring, level, touch, d.p[0].t60 * std::pow (d.hz / (f * rate), d.slope), C, len, rate);
    }
    void extras (const BodyPatch& p, float f, float ring, float level, float touch, float t60, float* C, int len, float rate)
    {
        if (p.sub > 0.0f && subAmp > 1.0e-5f) { const float k = k60 (std::fmax (.05f, t60 * ring), rate); for (int i = 0; i < len; ++i) { subPh += f; if (subPh >= 1) subPh -= 1; C[i] += p.sub * level * subAmp * std::sin (6.2831853f * subPh); subAmp *= k; } }
        if (p.drive > 0.0f) { const float a = 1.0f + 7.0f * p.drive * p.drive, m = 1.0f / std::tanh (std::fmin (a, 3.0f)); const float in = a / touch, out = m * .8f * touch; for (int i = 0; i < len; ++i) C[i] = std::tanh (C[i] * in) * out; }     // (a soft hit is as warm as a hard one, only quieter)
    }
    // the amapiano log drum: a low sine whose phase is pushed at TWICE its pitch, so only the odd overtones speak (3 and 5 strong, 2 and 4 weak:
    // the hollow "donk", measured on the melody notes of released songs); a faster push gives the woody knock of the first milliseconds
    void log (const BodyPatch& p, float f1, float f, float ring, float level, float touch, float* C, float* S, int len, float rate)
    {
        const float h = .45f + .55f * p.vel, t60 = 1.5f * std::pow (55.0f / (f * rate), .35f) * ring, ka = k60 (std::fmax (.03f, t60), rate);
        const float hollow = 1.5f * p.bright * h, knock = 2.6f * p.click * h, kb = std::exp (-1.0f / ((.10f + .22f * p.bright) * rate)), kk = std::exp (-1.0f / ((.004f + .010f * (1.0f - p.hard)) * rate)), even = .30f * p.bright * h;
        const float r2 = std::floor (3.0f + 8.0f * p.shape + .5f), up1 = 1.0f / (1.0f + (.0003f + .0025f * (1.0f - p.hard)) * rate); float u = up[0];
        for (int i = 0; i < len; ++i)
        {
            ph += f1; if (ph >= 1) ph -= 1; ph2 += f1 * r2; ph2 -= std::floor (ph2); const float a = 6.2831853f * ph;
            const float x = std::sin (a + idx * (hollow * std::sin (2.0f * a) + even * std::sin (a)) + idx2 * knock * std::sin (6.2831853f * ph2)); idx *= kb; idx2 *= kk; u += up1 * (1.0f - u); C[i] = x * amp * u * level * .8f; S[i] = 0; amp *= ka;
        }
        up[0] = u; if (amp < 1.0e-6f) amp = 0; extras (p, f, ring, level * .7f, touch, t60 / std::fmax (ring, 1.0e-3f), C, len, rate);
    }
};
}
