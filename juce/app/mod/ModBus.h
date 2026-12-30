// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mod] The modulation bus (audio thread): adds up, per track, what the track LFO (DEST 1 + DEST 2), the envelope
// (ENV DEST) and pad aftertouch (AFTERTOUCH SETTING slots, AT DEST ON) do to each target, once per audio block and at
// each note start. Owned by vc::TrackVoices (Voice.h); no allocation, no locks, no ValueTree.
//
// 1.63 rules kept (SP16_1.63_GUIDE.md 13-16, atvel.c, LFO_PROB_MUTE_ENV_SPEC.md):
//   * every source on the same target adds up; aftertouch SETS (absolute) FX / PITCH / VOLUME / PAN / SEND / GRAIN to
//     BOTTOM..TOP and moves AMP ENVELOPE VELOCITY / ATTACK / HOLD / RELEASE BY (TOP - BOTTOM) * pressure; LFO / ENV add
//     on top; on release the target returns to its own value (we glide back over ~60 ms, 1.62's rule, so pitch /
//     volume do not click; 1.63 let go at once). [atfeel] the glide time = AT RELEASE (default 60 ms; per slot), the
//     follow speed = AT ATTACK, the slow held fall / mid-fade hand-over above 60 ms: ModCore.h atfeel notes.
//   * ENV DEST: level x ENV DEPTH; level = the newest voice's amp level (ENV DECAY = AMP) or our own decay envelope.
//   * PROBABILITY: chance = base % + amount x 100 % (base 100 % when the step has none: only thins out); MUTE: no new
//     triggers while the amount is > 0 (sounding notes ring out, the track's MUTE state / lamp are untouched).
// Deliberate change from 1.63: DEST 2 = wave x DEPTH 2 on its own (1.63 computed v1 x DEPTH2 / DEPTH1, so DEST 2 went
// silent when DEPTH was 0).
#pragma once
#include "../BlockLen.h"   // [lowlat]
#include "ModCore.h"
#include "FxModInput.h"
#include "../fx/FxUnit.h"
#include "../motion/Motion.h"                          // [motionrec]
#include "ModMatrix.h"                                  // [modmatrix]
#include <algorithm>

namespace mod
{
class Bus
{
public:
    float midiAmt[16][24] {};                 // [midiguides] this block's LFO / ENV amounts on each MIDI slot (-1..1 of the range); [midicc34] 24 = midi::kSlots
    // [midimixer] a MIDI / AS-1 track's MIXER VOLUME / PAN / SEND (dest 30 / 31 / 32: stock lists them on MIDI tracks)
    // drive its MIDI MIXER CCs: mixAmt = LFO + ENV in wire steps (VOLUME / SEND a x 127, PAN a x 128, the audio law's
    // scale); mixAtV / mixAtW = an absolute target (wire 0..127) and its weight from aftertouch (glides) or the touch
    // strip (weight 1, wins). Read by the engine for MIDI tracks only (OutCore::mixTick); a sample track ignores them.
    float mixAmt[16][3] {}, mixAtV[16][3] {}, mixAtW[16][3] {};
    float bendCent[16] {};                    // [midiincc] MIDI IN pitch bend per track, cents (audio thread: Engine)
    // ---- UI thread ----
    // pad pressure of track t, 0..1 after the dead zone (0 = released / too light): Shell / pad modes call this
    void setPressure (int t, float p) { if (t >= 0 && t < 16) press[t].store (p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p, std::memory_order_relaxed); }
    float pressure (int t) const { return press[t].load (std::memory_order_relaxed); }
    // [leanings] MIDI IN pressure of track t, 0..1 (channel / poly pressure of the track's held MIDI notes; Engine, audio
    // thread). Kept apart from the pad value: the bus uses the larger of the two (atPress), so a pad release never
    // drops a held keyboard's pressure and the other way round. 0 = none (note-off of the last note, stop, load).
    void setMidiPressure (int t, float p) { if (t >= 0 && t < 16) midiPress[t].store (p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p, std::memory_order_relaxed); }
    void clearMidiPressure() { for (auto& x : midiPress) x.store (0.0f, std::memory_order_relaxed); }
    float midiPressure (int t) const { return midiPress[t].load (std::memory_order_relaxed); }
    float atPress (int t) const { return std::max (press[t].load (std::memory_order_relaxed), midiPress[t].load (std::memory_order_relaxed)); }
    void postAt (const AtTable& tab) { atMail.post (tab); }
    // [tracktypes] touch strip (strip/TouchStrip.h): the selected track's PITCH bend (cents, PITCH mode) and the USER1 /
    // USER2 page (slots normalised like AtTable, `pos` 0..1 = BOTTOM..TOP, applied absolute while `on`)
    // [striprows] + the LFO / SEQUENCE rows (not mod targets: the bus only carries them): LFO SPEED as a step lock's word
    // (vc::lfoSpeedLockOf), LFO DEPTH, RETRIGGER CNT 1..64, RETRIGGER SPD = seq::kRetrigSpeeds index; the lowest values = none
    struct StripState { int track = -1; float cent = 0; bool on = false; float pos = 0; AtTable user;
                        int lfoSpeed = -1, lfoDepth = INT32_MIN, retrigCnt = 0, retrigSpd = -1; };
    void postStrip (const StripState& s) { stripMail.post (s); }

    // ---- audio thread ----
    struct In
    {
        float wave = 0;                       // LFO now, -1..1 (0 while bypassed)
        int d1 = None; float a1 = 0;          // DEST 1 and its amount (wave x DEPTH)
        int d2 = None; float a2 = 0;          // DEST 2
        float ampLevel = 0;                   // the newest voice's envelope level 0..1 (0 when silent)
        int pitchCent = 0, volume = 100, pan = 0;   // the track's own values (aftertouch absolute targets)
        uint8_t locked = 0;                   // [motionrec] the sounding note's own VOLUME 1 / PAN 2 / PITCH 4 / SEND 8 (a lock wins)
        const TrackMod* m = nullptr;
    };

    // [handbend] the pitch a hand holds on track t: the touch strip (PITCH) and MIDI IN's bend, cents (instruments and plug-ins; samples have it in o.pitchCent)
    float handCent (int t) const { return bendCent[t & 15] + (strip.track == t ? strip.cent : 0.0f); }
    const StripState& stripNow() const { return strip; }                // [striprows] this block's
    void beginBlock() { atMail.take (at); stripMail.take (strip); }   // [tracktypes] + strip

    // [modmatrix] the global XY pad's values of this block (X Y DIST CIRCLE, mx::Pad::v); the rows come with the track's
    // snapshot (TrackMod::mx); the note sources are set by TrackVoices::noteOn before noteStart
    float padV[4] {};                         // Engine::process copies mx::Pad::v here before any track renders
    uint32_t xyListen = 0xffffu;              // [xyroute] tracks the pad moves (others see it at rest)
    float noteVel[16] {}, noteRand[16] {};
    // [modmidi] MIDI / AS-1 tracks (the engine sets both every block): they have no sampler voice, so their MOD rows'
    // ENV is the track's own note envelope (midiNote: 1 at a step's note, held for the note's length, or falling over
    // ENV DECAY when that is set) and, while the transport is stopped, the sequencer-bound sources (LFO, ENV, VELOCITY,
    // RANDOM) give 0 to their MIDI CC rows (the CC rests on its base value); XY and AFTERTOUCH stay live.
    uint32_t midiTracks = 0;
    bool transportOn = false;
    int64_t envHold[16] {};
    void midiNote (int t, int velocity, int64_t lenSamples)
    {
        noteSources (t, velocity);
        envE[t] = 1.0f; envHold[t] = lenSamples < 1 ? 1 : lenSamples;
    }
    uint32_t mxRng[16] { 0x9e3779b9u, 0x85ebca6bu, 0xc2b2ae35u, 0x27d4eb2fu, 0x165667b1u, 0xd3a2646cu, 0xfd7046c5u, 0xb55a4f09u,
                         0x7feb352du, 0x846ca68bu, 0xa136aaadu, 0x9e3779b1u, 0x61c88647u, 0x2545f491u, 0x4f6cdd1du, 0x1b873593u };
    void noteSources (int t, int velocity)    // per track (tracks may render on several cores)
    {
        noteVel[t] = (float) (velocity < 1 ? 127 : velocity > 127 ? 127 : velocity) / 127.0f;
        uint32_t& g = mxRng[t]; g ^= g << 13; g ^= g >> 17; g ^= g << 5;
        noteRand[t] = (float) (g % 20001u) / 10000.0f - 1.0f;
    }
    void mxSources (int t, const In& in, float* s) const
    {
        const bool l = (xyListen >> t & 1u) != 0;                       // [xyroute] not listening: the pad at rest
        for (int i = 0; i < 4; ++i) s[i] = l ? padV[i] : 0.0f;
        s[mx::Lfo] = in.wave; s[mx::Env] = in.ampLevel; s[mx::At] = atPress (t);
        s[mx::Vel] = noteVel[t]; s[mx::Rand] = noteRand[t];
        if (midiTracks >> t & 1u)                                       // [modmidi] see midiNote
        {
            s[mx::Env] = envE[t];
            if (! transportOn) s[mx::Lfo] = s[mx::Env] = s[mx::Vel] = s[mx::Rand] = 0.0f;
        }
    }

    // [eucsq] the euclidean squeeze of each track (SeqCore.h seq::Move): the engine sets it on the audio thread, between two
    // pieces, BEFORE the hit it belongs to starts; it stays until the next one. v = the offset in the destination's own
    // measure: PITCH semitones, all others -1..1 of the range. An own step lock of that parameter: v 0 for that hit.
    // KInst (an INSTRUMENT parameter) goes past this bus: Engine::instPrepare reads it in the very piece of the note.
    struct Arm { int dest = None; float v = 0.0f; } arm[16];
    bool armRan[16] {};                       // the last block had one (one more block takes it away)
    // a note of track t starts now: ENV restarts; returns the note-start targets (START .. RELEASE, VELOCITY)
    Targets noteStart (int t, const In& in)
    {
        envE[t] = 1.0f;
        Targets o;
        if (in.d1 != None && in.a1 != 0.0f && kindOf (in.d1) == KNote) o.add (in.d1, in.a1, nullptr);
        if (in.d2 != None && in.a2 != 0.0f && kindOf (in.d2) == KNote) o.add (in.d2, in.a2, nullptr);
        const TrackMod& m = *in.m;
        if (m.envDest != None && m.envDepth != 0 && kindOf (m.envDest) == KNote)
            o.add (m.envDest, (m.envDecay == 0 ? in.ampLevel : 1.0f) * depthAmount (m.envDepth), nullptr);
        // aftertouch on AMP ENVELOPE rows: the pressure at the strike (posted before the hit), else the gliding value
        // [atfeel] per slot: its own fading level (RELEASE per slot)
        const float pn = m.atOn ? atPress (t) : 0.0f;   // [leanings] pad or MIDI IN, the larger
        if (m.atOn)
            for (int i = 0; i < at.n; ++i)
            {
                const auto& s = at.s[i];
                const float src = pn > 0.0f ? pn : atL[t][i] * atWs[t][i];
                if (src > 0.0f && kindOf (s.dest) == KNote) o.add (s.dest, 2.0f * (s.nt - s.nb) * src, nullptr);   // x2: add() halves
            }
        if (strip.on && strip.track == t)                          // [tracktypes] strip USER: AMP rows like aftertouch
            for (int i = 0; i < strip.user.n; ++i)
            {
                const auto& s = strip.user.s[i];
                if (kindOf (s.dest) == KNote) o.add (s.dest, 2.0f * (s.nt - s.nb) * strip.pos, nullptr);
            }
        if (in.m != nullptr)                                       // [modmatrix] note-start rows: full range (x2: add() halves)
        {
            float sv[mx::kSrcCount]; mxSources (t, in, sv);
            for (const auto& r : in.m->mx.r)
                if (r.dest != None && kindOf (r.dest) == KNote) if (const float a = mx::rowAmount (r, sv); a != 0.0f) o.add (r.dest, 2.0f * a, nullptr);
        }
        if (arm[t].dest != None && arm[t].v != 0.0f && kindOf (arm[t].dest) == KNote) o.add (arm[t].dest, 2.0f * arm[t].v, nullptr);   // [eucsq]
        return o;
    }

    // once per block (n samples) for track t: continuous targets + the FX / SEND / GRAIN frame + the trigger latches
    Targets block (int t, const In& in0, int n)
    {
        Targets o;
        ExtFrame& x = ext[t];
        x.clear();
        In in = in0;                                               // [motionrec] a motion lane replaces the track's own value
        if (motion != nullptr)                                     // (offsets / AT / strip below then work from it)
            for (int i = 0; i < motion->n[t]; ++i)
            {
                const float v = motion->v[t][i];
                const int d = motion->dest[t][i];
                if ((d == Volume && (in.locked & 1)) || (d == Pan && (in.locked & 2)) || (d == Pitch && (in.locked & 4)) || (d == Send && (in.locked & 8))) continue;
                switch (d)
                {
                    case Pitch: o.pitchCent += v - (float) in.pitchCent; in.pitchCent = (int) std::lround (v); break;
                    case Volume: o.volume += (v - (float) in.volume) / 127.0f; in.volume = (int) std::lround (v); break;
                    case Pan: o.pan += (v - (float) in.pan) / 128.0f; in.pan = (int) std::lround (v); break;
                    case Send: if (auto* e = x.at (Send)) { e->abs = std::min (1.0f, std::max (0.0f, v / 127.0f)); e->w = 1.0f; } break;
                    default: break;                                // FX: applyFx; MIDI tracks: the engine (MIDI out)
                }
            }
        const TrackMod& m = *in.m;
        FxSrc* f = fxs[t];
        for (uint32_t x = fset[t]; x != 0; x &= x - 1) f[__builtin_ctz (x)].dest = None;      // [optaudio] those of the last block
        uint32_t fs = 0;
        auto route = [&] (int src, int id, float a)                // FX params: one fx::ModInput source each
        {
            if (id == None || a == 0.0f) return;
            if (kindOf (id) == KFx && id != Send) { fs |= 1u << src; f[src].dest = id; f[src].v = a; f[src].abs = false; }
            else o.add (id, a, &x);
        };
        for (auto& a : midiAmt[t]) a = 0.0f;                       // [midiguides] LFO / ENV -> MIDI slots
        if (const int j = midiSlotOf (in.d1); j >= 0) midiAmt[t][j] += in.a1;
        if (const int j = midiSlotOf (in.d2); j >= 0) midiAmt[t][j] += in.a2;
        if (const int j = midiSlotOf (m.envDest); j >= 0 && m.envDepth != 0)
            midiAmt[t][j] += (m.envDecay == 0 ? in.ampLevel : envE[t]) * depthAmount (m.envDepth);
        {   // [midimixer] LFO / ENV -> the MIDI MIXER amounts
            for (int k = 0; k < 3; ++k) { mixAmt[t][k] = 0.0f; mixAtW[t][k] = 0.0f; }
            auto mixAdd = [&] (int id, float a) { if (id == Volume) mixAmt[t][0] += a * 127.0f; else if (id == Pan) mixAmt[t][1] += a * 128.0f; else if (id == Send) mixAmt[t][2] += a * 127.0f; };
            mixAdd (in.d1, in.a1);
            mixAdd (in.d2, in.a2);
            if (m.envDest != None && m.envDepth != 0) mixAdd (m.envDest, (m.envDecay == 0 ? in.ampLevel : envE[t]) * depthAmount (m.envDepth));
        }
        route (fx::ModLfo1, in.d1, in.a1);
        route (fx::ModLfo2, in.d2, in.a2);
        // ENV DEST (own envelope: -60 dB over ENV DECAY, per block)
        const bool midiT = (midiTracks >> t & 1u) != 0;            // [modmidi] a MIDI track's note envelope
        if (m.envDecay > 0 && (m.envDest != None || midiT) && envE[t] > 1.0e-6f)   // idle tracks: no pow
            envE[t] *= std::pow (decayTable().k[clamp127 (m.envDecay)], (float) n);
        else if (midiT && m.envDecay == 0 && envHold[t] > 0 && (envHold[t] -= n) <= 0) envE[t] = 0.0f;
        if (m.envDest != None && m.envDepth != 0)
        {
            const Kind k = kindOf (m.envDest);
            if (k != KTrig && k != KDecay && k != KMidi && k != KNote)
                route (fx::ModEnv, m.envDest, (m.envDecay == 0 ? in.ampLevel : envE[t]) * depthAmount (m.envDepth));
        }
        // aftertouch: smoothed pressure (AT ATTACK), weight glides to 0 on release (AT RELEASE, default 60 ms)
        const float p = m.atOn ? atPress (t) : 0.0f;    // [leanings] pad or MIDI IN, the larger
        if (p > 0.0f || atW[t] > 0.0f) atFollow (t, p, n);       // [atfeel] per slot (ModCore.h atfeel notes)
        int atSrc = 0;                                             // AT FX rows: one source each, all 8 slots ([at8] was 4)
        static const int kAtSrc[kAtSlots] = { fx::ModAftertouch, fx::ModSpare5, fx::ModSpare6, fx::ModSpare7, fx::ModAt5, fx::ModAt5 + 1, fx::ModAt5 + 2, fx::ModAt5 + 3 };
        if (atW[t] > 0.0f)
            for (int i = 0; i < at.n; ++i)
            {
                const auto& s = at.s[i];
                const float v = s.nb + (s.nt - s.nb) * atL[t][i], w = atWs[t][i];
                if (w <= 0.0f) { if (kindOf (s.dest) == KFx && s.dest != Send) ++atSrc; continue; }   // its FX source stays its own
                int lo, hi; atRange (s.dest, lo, hi);
                if (const int mk = s.dest == Volume ? 0 : s.dest == Pan ? 1 : s.dest == Send ? 2 : -1; mk >= 0)   // [midimixer]
                { mixAtV[t][mk] = (lo + v * (hi - lo)) + (mk == 1 ? 64.0f : 0.0f); mixAtW[t][mk] = w; }
                switch (kindOf (s.dest))
                {
                    case KPitch: o.pitchCent += w * ((lo + v * (hi - lo)) * 100.0f - (float) in.pitchCent); break;
                    case KMix:
                        if (s.dest == Volume) o.volume += w * ((lo + v * (hi - lo)) - (float) in.volume) / 127.0f;
                        else o.pan += w * ((lo + v * (hi - lo)) - (float) in.pan) / 128.0f;
                        break;
                    case KFx:
                        if (s.dest == Send) { if (auto* e = x.at (s.dest)) { e->abs = v; e->w = w; } }
                        else if (atSrc < kAtSlots) { fs |= 1u << kAtSrc[atSrc]; auto& r = f[kAtSrc[atSrc++]]; r.dest = s.dest; r.v = v; r.w = w; r.abs = true; }
                        break;
                    case KGrain: case KWave: case KInst: if (auto* e = x.at (s.dest)) { e->abs = v; e->w = w; } break;   // [wave]
                    default: break;                                     // KNote: at note start (noteStart)
                }
            }
        o.pitchCent += bendCent[t];                                // [midiincc] MIDI IN pitch bend (Engine, audio thread)
        if (strip.track == t)                                      // [tracktypes] touch strip (selected track only)
        {
            o.pitchCent += strip.cent;
            // [integrate] every USER row has its own FX source (fx::ModStripRow0 + row): up to 8 FX parameters at once
            if (strip.on)
                for (int i = 0; i < strip.user.n; ++i)
                {
                    const auto& s = strip.user.s[i];
                    const float v = s.nb + (s.nt - s.nb) * strip.pos;
                    int lo, hi; atRange (s.dest, lo, hi);
                    if (const int mk = s.dest == Volume ? 0 : s.dest == Pan ? 1 : s.dest == Send ? 2 : -1; mk >= 0)   // [midimixer]
                    { mixAtV[t][mk] = (lo + v * (hi - lo)) + (mk == 1 ? 64.0f : 0.0f); mixAtW[t][mk] = 1.0f; }
                    switch (kindOf (s.dest))
                    {
                        case KPitch: o.pitchCent += (lo + v * (hi - lo)) * 100.0f - (float) in.pitchCent; break;
                        case KMix:
                            if (s.dest == Volume) o.volume += ((lo + v * (hi - lo)) - (float) in.volume) / 127.0f;
                            else o.pan += ((lo + v * (hi - lo)) - (float) in.pan) / 128.0f;
                            break;
                        case KFx:
                            if (s.dest == Send) { if (auto* e = x.at (s.dest)) { e->abs = v; e->w = 1.0f; } }
                            else if (i < 8) { fs |= 1u << (fx::ModStripRow0 + i); auto& r = f[fx::ModStripRow0 + i]; r.dest = s.dest; r.v = v; r.w = 1.0f; r.abs = true; }
                            break;
                        case KGrain: case KWave: case KInst: if (auto* e = x.at (s.dest)) { e->abs = v; e->w = 1.0f; } break;
                        default: break;
                    }
                }
        }
        {                                                          // [modmatrix] every row: its own FX source (ModMatrix0 + row)
            float sv[mx::kSrcCount]; mxSources (t, in, sv);
            for (int i = 0; i < mx::kRows; ++i)
            {
                const auto& r = m.mx.r[i];
                if (r.dest == None || kindOf (r.dest) == KNote) continue;
                if (const int j = midiSlotOf (r.dest); j >= 0) { midiAmt[t][j] += mx::rowAmount (r, sv); continue; }   // [modmidi] the LFO -> CC path
                route (fx::ModMatrix0 + i, r.dest, mx::rowAmount (r, sv));
            }
        }
        armRan[t] = arm[t].dest != None && arm[t].v != 0.0f;       // [eucsq]
        if (armRan[t])
        {
            const int d = arm[t].dest; const float a = arm[t].v;
            const Kind k = kindOf (d);
            if (k == KPitch) o.pitchCent += a * 100.0f;
            else if (const int j = midiSlotOf (d); j >= 0) midiAmt[t][j] += a;
            else if (k != KNote && k != KInst && k != KTrig) route (fx::ModSqueeze, d, a);
            if (d == Volume) mixAmt[t][0] += a * 127.0f; else if (d == Pan) mixAmt[t][1] += a * 128.0f; else if (d == Send) mixAmt[t][2] += a * 127.0f;
        }
        // [modmatrix] the summed pitch modulation stops at +-4 octaves (LFO + DEST 2 + ENV + AT + strip + matrix rows could
        // stack to +-19200 cents; the voice has no limit of its own)
        o.pitchCent = o.pitchCent < -4800.0f ? -4800.0f : o.pitchCent > 4800.0f ? 4800.0f : o.pitchCent;
        fset[t] = fs;
        prob[t] = o.prob; probOn[t] = o.probOn; mute[t] = o.mute;
        return o;
    }

    // [optaudio] vc::TrackVoices::calm: nothing moves track t's targets by itself this block (called every block)
    bool still (int t, const TrackMod& m) const
    {
        return ! armRan[t] && (arm[t].dest == None || arm[t].v == 0.0f) && atW[t] <= 0.0f && (! m.atOn || atPress (t) <= 0.0f) && ! (strip.on && strip.track == t) && ! motFx[t]
               && (motion == nullptr || motion->n[t] == 0) && ((midiTracks >> t & 1u) == 0 || envE[t] <= 1.0e-6f);   // (a MIDI track: its note envelope is over)
    }
    // [optaudio] still() for every track at once, from the values alone (no table of a track is looked at): false may only
    // mean "ask one by one"
    bool stillAll() const
    {
        if (strip.on) return false;
        float up = 0.0f; int lanes = 0; bool mot = false;
        for (int t = 0; t < 16; ++t)
        {
            up = std::max (up, std::max (atW[t], std::max (press[t].load (std::memory_order_relaxed), midiPress[t].load (std::memory_order_relaxed))));
            lanes |= motion != nullptr ? motion->n[t] : 0; mot |= motFx[t] || armRan[t] || (arm[t].dest != None && arm[t].v != 0.0f);   // [eucsq]
        }
        if (up > 0.0f || lanes != 0 || mot) return false;
        for (uint32_t m = midiTracks & 0xffffu; m != 0; m &= m - 1) if (! (envE[__builtin_ctz (m)] <= 1.0e-6f)) return false;
        return true;
    }
    // ... nothing of a past note is left in its envelope, no latch is set
    bool settled (int t, const TrackMod& m) const
    {
        return ! mute[t] && ! probOn[t] && (m.envDecay == 0 || m.envDest == None || envE[t] <= 1.0e-6f);
    }
    // ... a destination whose value only matters while the track sounds
    static bool passing (int dest)
    {
        if (dest == None || dest == Send) return dest == None;
        const Kind k = kindOf (dest);
        return k != KMix && k != KTrig && k != KMidi && k != KInst;
    }
    // the sequencer's step on track t may fire? basePercent = the step's / track's probability (100 = none set)
    // [rlevel] true when stepGate (t, basePercent) cannot fail right now (no LFO MUTE, chance >= 100 %): no random roll
    bool surelyFires (int t, int basePercent = 100) const
    {
        if (mute[t]) return false;
        return (float) basePercent + (probOn[t] ? prob[t] * 100.0f : 0.0f) >= 100.0f;
    }
    bool stepGate (int t, int basePercent = 100)
    {
        if (mute[t]) { blocked.fetch_add (1, std::memory_order_relaxed); return false; }
        float chance = (float) basePercent;
        if (probOn[t]) chance += prob[t] * 100.0f;
        if (chance >= 100.0f) return true;
        bool ok = false;
        if (chance > 0.0f) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; ok = (float) (rng % 10000u) < chance * 100.0f; }
        if (! ok) blocked.fetch_add (1, std::memory_order_relaxed);
        return ok;
    }
    // [mod] MERGE: hand this block's FX sources of track t to the FX host (call right after block(), before the
    // track's FX chain runs). Offsets: setModByDest (dropped unless the slot runs that effect, stock rule). Aftertouch:
    // absolute = base + w x (BOTTOM..TOP value - base) in the parameter's stored domain, only while that effect is
    // committed in the slot (same rule). A source that stopped is cleared once.
    void applyFx (int t, fx::ModInput* in)
    {
        if (in == nullptr) return;
        for (uint32_t left = fset[t] | fxOn[t]; left != 0; left &= left - 1)      // [optaudio] the sources in use now or before
        {
            const int src = __builtin_ctz (left);
            const FxSrc& r = fxs[t][src];
            const uint32_t bit = 1u << src;
            bool set = false;
            if (r.dest != None && ! r.abs) set = in->setModByDest (t, src, r.dest, r.v);
            else if (r.dest != None)
            {
                fx::DestRef d;
                const fx::TypeInfo* ti = fx::decodeDest (r.dest, d) ? in->committed (t, d.slot) : nullptr;
                int32_t lo = 0, hi = 0;
                if (ti != nullptr && std::strcmp (ti->treeName, d.treeName) == 0 && in->range (t, d.slot, d.k, lo, hi))
                {
                    const float b = (float) in->base (t, d.slot, d.k);
                    const float target = (float) lo + r.v * (float) (hi - lo);
                    in->setModAbsolute (t, src, d.slot, d.k, (int32_t) std::lround (b + r.w * (target - b)));
                    set = true;
                }
            }
            if (set) fxOn[t] |= bit;
            else if (fxOn[t] & bit) { in->clearMod (t, src); fxOn[t] &= ~bit; }
        }
        bool mot = false;                                          // [motionrec] FX motion lanes take the knob's place
        if (motion != nullptr)
            for (int i = 0; i < motion->n[t]; ++i)
                if (const int d = motion->dest[t][i]; d != Send && kindOf (d) == KFx) { in->setMotionByDest (t, d, motion->v[t][i]); mot = true; }
        if (mot || motFx[t]) in->motionDone (t);                   // a lane gone: the knob returns (gliding)
        motFx[t] = mot;
    }
    const motion::Out* motion = nullptr;                           // [motionrec] this block's lane values (Engine)
    // [mod] MERGE (GRAIN, wave2/grain d6f3f52): this block's GRAIN knob modulation of track t for BlockMods.grain[k]
    // (-1..1 of the knob's full range; LFO / ENV, summed) and BlockMods.grainAt[k] (aftertouch 0..1 between BOTTOM and
    // TOP while pressed, -1 otherwise). k 0..5 = SCATTER SCAN SIZE DENSITY SPRAY SPREAD = dest 0x25..0x2a. At merge, in
    // TrackVoices::renderTrack after bus.block(): bus.grainMods (t, bm.grain, bm.grainAt).
    void grainMods (int t, float* add, float* atv) const
    {
        for (int k = 0; k < 6; ++k) { add[k] = 0.0f; atv[k] = -1.0f; }
        const ExtFrame& x = ext[t];
        for (int i = 0; i < x.n; ++i)
        {
            const int k = x.e[i].id - GrainFirst;
            if (k < 0 || k > 5) continue;
            add[k] = x.e[i].add;
            if (x.e[i].w > 0.0f) atv[k] = x.e[i].abs;              // absolute while pressed (1.63: no glide on GRAIN)
        }
    }
    // [wave] the same for the WAVE knobs (k 0..5 = dest 43..48, Wave.h order; FRAME SIZE never driven)
    void waveMods (int t, float* add, float* atv) const
    {
        for (int k = 0; k < 6; ++k) { add[k] = 0.0f; atv[k] = -1.0f; }
        const ExtFrame& x = ext[t];
        for (int i = 0; i < x.n; ++i)
        {
            const int k = x.e[i].id - WaveFirst;
            if (k < 0 || k > 5 || x.e[i].id == WaveFrameSize) continue;
            add[k] = x.e[i].add;
            if (x.e[i].w > 0.0f) atv[k] = x.e[i].abs;
        }
    }
    struct FxSrc { int dest = None; float v = 0, w = 0; bool abs = false; };
    const FxSrc& fxSource (int t, int src) const { return fxs[t][src]; }   // tests / displays

    bool muted (int t) const { return mute[t]; }
    uint32_t blockedSteps() const { return blocked.load (std::memory_order_relaxed); }   // steps the gate dropped (log)        // live hits are blocked too (1.63: the voice-fire gate)
    float probOffset (int t) const { return probOn[t] ? prob[t] : 0.0f; }

    ExtFrame ext[16];                                   // SEND / GRAIN: read by the mixer send / GRAIN engine
    const AtTable& atTable() const { return at; }
    float atWeight (int t) const { return atW[t]; }

private:
    std::atomic<float> press[16] {};
    std::atomic<float> midiPress[16] {};      // [leanings]
    Mailbox<AtTable> atMail;
    AtTable at;
    Mailbox<StripState> stripMail;                          // [tracktypes]
    StripState strip;
    float envE[16] {}, atW[16] {};                          // atW: the strongest slot weight (0 = idle: no work)
    float atL[16][kAtSlots] {}, atWs[16][kAtSlots] {};     // [atfeel] per slot: level 0..1 (BOTTOM..TOP), weight

    // [atfeel] one block of the aftertouch follower for track t (pressure p, 0 = released). Defaults (atkTau -1, every
    // rel 0.06f) = 1.63's atS += (p - atS) x 0.25 / atW -= n / (0.06 x 44100) on every slot, bit for bit.
    void atFollow (int t, float p, int n)
    {
        const float c = at.atkTau < 0.0f ? blk::coef25() :   // [lowlat] 0.25 per 64 frames
                       at.atkTau == 0.0f ? 1.0f : 1.0f - std::exp (-(float) n / at.atkTau);
        float wmax = 0.0f;
        for (int i = 0; i < kAtSlots; ++i)
        {
            float& L = atL[t][i];
            float& W = atWs[t][i];
            const float rel = at.s[i].rel;
            const bool slow = rel > 0.06f;
            if (p > 0.0f)
            {
                if (slow)
                {
                    if (W <= 0.0f) L = 0.0f;                         // a fresh press swells from BOTTOM
                    if (W < 1.0f)                                    // pressed (again) during the fade: weight and
                    {                                                // level glide over at the ATTACK rate (no jump)
                        W += (1.0f - W) * c;
                        if (W > 0.999f) W = 1.0f;
                        L = c == 1.0f ? p : L + (p - L) * c;
                    }
                    else
                    {
                        float nl = c == 1.0f ? p : L + (p - L) * c;
                        if (nl < L) nl = std::max (nl, L - (float) n / ((rel - 0.06f) * 44100.0f));   // held fall
                        L = nl;
                    }
                }
                else
                {
                    if (W < 1.0f && at.atkTau >= 0.0f) L *= W;      // own ATTACK: a new press starts from where it is
                    W = 1.0f;                                        // (0 after a finished fade); default: 1.63
                    L = c == 1.0f ? p : L + (p - L) * c;
                }
            }
            else if (W > 0.0f) W = std::max (0.0f, W - (float) n / (rel * 44100.0f));
            wmax = std::max (wmax, W);
        }
        atW[t] = wmax;
    }
    float prob[16] {};
    bool probOn[16] {}, mute[16] {};
    uint32_t rng = 0x9e3779b9u;
    std::atomic<uint32_t> blocked { 0 };
    FxSrc fxs[16][fx::kModSources];
    uint32_t fset[16] {};                                         // [optaudio] bit = that source has a destination
    uint32_t fxOn[16] {};
    bool motFx[16] {};                                             // [motionrec]
};
}
