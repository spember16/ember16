// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixout] The mix buses after the tracks (audio thread side): SEND bus + its effect, the MASTER effect, master
// volume, SOFT LIMITER, the SEND / MASTER meters, the headphone (PHONES) feed and the analog filter loop (Dave Smith
// filter, hardware only). Plain C++ (no JUCE): tools/mixbus_test.cpp runs it on the Mac.
//
//    (+0x4d4) -> send-amount unit (+0x138) on that copy | unit +0x134 on the track's own signal. Measured (emulator):
//    the send tap is the PANNED signal BEFORE the track VOLUME (+0x128 = pan, +0x134 = volume) and AFTER mute: on
//    stock a track muted while its pattern plays feeds the send delay nothing (echoes stop 0.5 s after the mute,
//    silence until unmuted; emulator 2026-11-26) - ours matches (same test, same timeline). Solo = mutes the others.
//  - The bus effect is ONE bank (fx/stock + mix/BusFx.h) used either on the send bus (RoutingData effectMode
//    "EffectModeSend": send sum -> effect -> SEND (sendTrackVolume) -> master) or on the master bus
//    ("EffectModeMaster": master sum -> effect). Stock keeps two processors (SendFxProcessor / MasterFxProcessor)
//    and two tree nodes per scene (SendFx / MasterFx); only the one of the current mode runs. [testerfix] VERIFIED
//    off, MASTER = send off -> processor +0x9e), the MIXER greys S dials / SEND AMOUNT / SEND / its meter in MODE MASTER,
//    and on the emulator a project with SendFx DELAY 509 ms (send 127) + MasterFx DELAY 259 ms MIX 100 plays only the
//    master delay in MODE MASTER (dry at +259 ms, no 509 ms echo) and only the send echo in MODE SEND (tester report:
//    a MASTER filter + a SEND tape echo do not play together - stock behaviour).
//  - Laws: sendAmount 0..127 and sendTrackVolume 0..127 gains, master volume: see sendGain / returnGain / masterGain
//    (measured on stock in the emulator, numbers in docs/MIXOUT.md).
// Threads: UI = load / set* (atomics, a Handoff for the effect object); audio = process* only (no allocation, no locks).
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "BusFx.h"
#include "MasterChain.h"                                 // [masterpage] the MASTER page's fixed chain
#include "../fx/SpecTap.h"      // [fxpic]
#include "../fx/LiveValues.h"                             // [modvis]
#include "../SeqCore.h"
#include "../../../src/threads.h"                           // [multicore] threads_mlock_new

namespace mix
{
constexpr int kMaxBlock = 256;

// gains (0..127 integers -> linear), measured on stock 1.60 in the emulator (2026-11-26, SEND DELAY 509 ms, MIX 100,
// feedback 0; echo against the dry hit, docs/MIXOUT.md):
//  SEND AMOUNT (relative to 127): 16 .0128, 32 .0512, 64 .2048, 100 .500, 115 .750, 120 .848, 127 1.000 =
//    0.5 (v/100)^2 up to 100, 0.5 (v/100)^2.8906 above (2.8906 = ln 2 / ln 1.27: exact at 115 / 120 / 127)
//  absolute: the tap is the panned, pre-volume signal; echo / dry at VOLUME 100, SEND 127, SEND knob 100 = 1.033 ->
//    full send path 1.033 x the dry gain at VOLUME 100: [integrate] 1.033 x 0.8757 (stock's, fixes 4be51c6) = 0.9046 (was
//    0.908 = 1.033 x our old 0.879)
//  SEND knob (sendTrackVolume): 50 -> 0.25 of 100, 0 = silent: (s/100)^2 (above 100 not measured: same law)
// [lfosend] the same law on a fractional SEND AMOUNT (0..127): LFO / ENV / aftertouch / strip / motion modulation of
// the send (Engine::sendTarget) moves smoothly instead of in 128 steps; equal to sendAmountGain (int) at integers
inline float sendAmountGainF (float v)
{
    v = v < 0.0f ? 0.0f : v > 127.0f ? 127.0f : v;
    const float x = v / 100.0f;
    static const float k = 0.5165f / std::pow (1.27f, 2.8906f);
    return k * (v <= 100.0f ? x * x : std::pow (x, 2.8906f));
}
inline float sendAmountGain (int v)
{
    v = v < 0 ? 0 : v > 127 ? 127 : v;
    const float x = (float) v / 100.0f;
    // [levelmatch] 1.033 x the undriven dry gain 0.5 (Voice.h kVolumeGain100) = 0.5165 (was 0.9046 = 1.033 x 0.8757,
    // the driven capture's scale): the echo / dry ratio stock showed stays 1.033
    static const float k = 0.5165f / std::pow (1.27f, 2.8906f);      // 127 -> exactly 0.5165

    return k * (v <= 100 ? x * x : std::pow (x, 2.8906f));
}
inline float sendReturnGain (int v) { v = v < 0 ? 0 : v > 127 ? 127 : v; const float x = (float) v / 100.0f; return x * x; }
// [integrate] masterVolume as stock (emulator 2026-11-26, mastress copies with masterVolume 50/80/100/115/127, track 2
// VOLUME 50, pad V127, peak vs masterVolume 100: 0.2500 / 0.6397 / 1 / 1.4995 / 1.9995): (m/100)^2 up to 100,
// (m/100)^2.9 above - the track VOLUME law (Voice.h volumeGain) without its 0.5 scale; was (m/100)^2.08 (-0.15 dB at 80,
// -0.6 dB at 50, -1.9 dB at 127)
inline float masterVolumeGain (int v)
{
    v = v < 0 ? 0 : v > 127 ? 127 : v;
    const float x = (float) v / 100.0f;
    return v <= 100 ? x * x : std::pow (x, 2.9f);
}
inline float headphoneGain (int v) { v = v < 0 ? 0 : v > 127 ? 127 : v; const float x = (float) v / 127.0f; return x * x; }   // UNVERIFIED

// SOFT LIMITER (ProjectData bSoftLimitter): stock's is the ANALOG limiter on board line 134 (mix/Dsf.h LimitLine; shown
// on SAMPLING/EDIT + the THRU hub, the input muted around the write = the LINE IN path) and nothing digital on MAIN: [levelmatch] emulator 2026-12-02, the same hot project (masterVolume 127, VOLUME 127) with the limiter
// off / on = bit-identical MAIN, hard-clipped at +-1.0 both times. So finish() no longer applies this curve (it added a
// soft knee from -6 dBFS = distortion stock never has); kept for tools/mixbus_test only.
inline float softLimit (float x)
{
    const float a = std::fabs (x);
    if (a <= 0.5f) return x;
    const float y = 0.5f + 0.5f * std::tanh ((a - 0.5f) * 2.0f);
    return x < 0.0f ? -y : y;
}

// One loaded bus effect (UI builds it, the audio thread adopts it).
struct BusLoad
{
    Unit* unit = nullptr;
    const TypeInfo* type = nullptr;
    std::atomic<int32_t> value[fx::kMaxParams] {};      // UI writes knob edits here (the newest load is the UI's)
    bool master = false;                                // [busfx] MASTER mode (else SEND): switches with the effect
    int duckSrc = -1;                                   // [busfx] DUCKER: index of its SOURCE param (bType1)
    ~BusLoad() { delete unit; }
};

// [busboth] Two effect SLOTS (user 2026-11-30: "BUS FX = BOTH", ours; stock 1.60 runs one at a time):
//  - slot 0 (kMain) = today's single bus effect: in STOCK mode the effect of the current MODE (MASTER or SEND routing,
//    exactly the code and the fades that ran before: STOCK renders are bit-identical, tools/busboth_test.sh compares
//    against the base header); in BOTH mode the SEND effect (always SEND routing).
//  - slot 1 (kSecond) = MASTER routing only; it holds a NONE load (no unit, no cost) unless BOTH is on, then the MASTER
//    effect. It runs after slot 0, so the master effect also processes the send return (a console's master insert).
// Each slot has its own hand-off, cross-fade, bypass, sent values, meters, LFO phase, DUCKER triggers, live values.
// The two slots run one after the other on the audio thread (serial: the master effect needs the send return).
class MixBus
{
public:
    static constexpr int kMain = 0, kSecond = 1;                // [busboth]
    MixBus()
    {
        slot[kSecond].cur = new BusLoad();                       // [busboth] NONE (fades in from nothing, no click)
        slot[kSecond].cur->master = true;
        master.prepare (44100.0);                                // [masterpage] (the engine runs at 44.1 kHz; prepare() is never called)
    }
    ~MixBus()
    {
        for (auto& s : slot)
        {
            if (auto* p = s.in.take()) delete p;
            s.in.drain ([] (BusLoad* p) { delete p; });
            delete s.cur;
            delete s.prev;                                       // [busfx]
        }
    }
    void prepare (double sr) { sampleRate = sr; }

    // ---- UI thread ---------------------------------------------------------------------------------------------
    // the bus effect: type nullptr = none; master = MASTER mode (else SEND)
    void load (const TypeInfo* type, const int32_t* values, bool bypass) { loadSlot (kMain, type, values, bypass, masterMode.load()); }
    // [busboth] slot s (kMain / kSecond); master = the routing (kSecond is always MASTER)
    void loadSlot (int s, const TypeInfo* type, const int32_t* values, bool bypass, bool master)
    {
        if (s < 0 || s > 1) return;
        auto& sl = slot[s];
        auto* l = new BusLoad();
        l->type = type;
        if (type != nullptr)
        {
            for (int k = 0; k < type->numParams && k < fx::kMaxParams; ++k)
                l->value[k].store (values != nullptr ? values[k] : type->params[k].defaultValue);
            if (type->create != nullptr)
            {
                l->unit = type->create();
                if (l->unit != nullptr && type == &fx::stock::kCompressorType)                       // [stockgaps] LOOK AHEAD:
                    static_cast<fx::stock::CompressorUnit*> (l->unit)->busLookAhead = true;          // the bus unit only (stock)
                if (l->unit) { l->unit->setSeed (129u + (uint32_t) s); l->unit->prepare (sampleRate, kMaxBlock); }   // [lofidust] seed (tracks: 1..112)
            }
            if (l->unit != nullptr) threads_mlock_new();   // [multicore] present + locked before the audio side
            if (! std::strcmp (type->treeName, "FxType_Ducker"))                                    // [busfx]
                for (int k = 0; k < type->numParams; ++k)
                    if (type->params[k].treeKey != nullptr && ! std::strcmp (type->params[k].treeKey, "bType1")) l->duckSrc = k;
        }
        l->master = s == kSecond ? true : master;                                                   // [busfx][busboth]
        sl.uiLoad = l;
        sl.bypass.store (bypass);
        if (auto* old = sl.in.publish (l)) delete old;
    }
    // [scenecut] scene change: the same type in the same routing keeps its running effect (reverb / delay tail,
    // compressor envelope) and takes the scene's values and bypass, as knob edits do; anything else is a loadSlot.
    // Used to be a loadSlot every time, which cut the reverb tail and reset the master compressor at each scene change.
    void updateSlot (int s, const TypeInfo* type, const int32_t* values, bool bypass, bool master)
    {
        if (s < 0 || s > 1) return;
        auto& sl = slot[s];
        const bool m = s == kSecond ? true : master;
        if (sl.uiLoad == nullptr || sl.uiLoad->type != type || sl.uiLoad->master != m) { loadSlot (s, type, values, bypass, master); return; }
        if (type != nullptr)
            for (int k = 0; k < type->numParams && k < fx::kMaxParams; ++k)
                sl.uiLoad->value[k].store (values != nullptr ? values[k] : type->params[k].defaultValue);
        sl.bypass.store (bypass);
    }
    const void* loadId (int s) const { return s >= 0 && s <= 1 ? slot[s].uiLoad : nullptr; }   // [scenecut] Mac tests
    void setValue (int k, int32_t v) { setValue (kMain, k, v); }
    void setValue (int s, int k, int32_t v) { if (s >= 0 && s <= 1 && slot[s].uiLoad != nullptr && k >= 0 && k < fx::kMaxParams) slot[s].uiLoad->value[k].store (v); }
    void setBypass (bool on) { slot[kMain].bypass.store (on); }
    void setBypass (int s, bool on) { if (s >= 0 && s <= 1) slot[s].bypass.store (on); }   // [busboth]
    void setMasterMode (bool m) { masterMode.store (m); }
    // [busboth] UI: slot s holds an effect (its newest load has a type)
    bool slotUsed (int s) const { return s >= 0 && s <= 1 && slot[s].uiLoad != nullptr && slot[s].uiLoad->type != nullptr; }
    void collect() { for (auto& s : slot) s.in.drain ([] (BusLoad* p) { delete p; }); }
    void setTrackSend (int t, int v) { if (t >= 0 && t < 16) trackSend[t].store (v); }
    // [mixout] FX SEND POST (ours, per track, off by default): the send follows the track VOLUME; PRE = stock's tap
    void setTrackPost (int t, bool post) { if (t >= 0 && t < 16) { if (post) postMask.fetch_or (1u << t); else postMask.fetch_and (~(1u << t)); } }
    bool trackPost (int t) const { return (postMask.load (std::memory_order_relaxed) >> t & 1u) != 0; }
    void setSendReturn (int v) { returnTarget.store (sendReturnGain (v)); }
    void setMasterVolume (int v) { masterTarget.store (masterVolumeGain (v)); }
    void setSoftLimiter (bool on) { limiter.store (on); }
    void setHeadphones (int v) { phonesTarget.store (headphoneGain (v)); }
    float phonesGain() const { return phonesTarget.load (std::memory_order_relaxed); }   // [integrate] metronome on PHONES
    // the meters: peaks since the last call, linear
    void takeSendPeaks (float& l, float& r) { l = sendPkL.exchange (0.0f); r = sendPkR.exchange (0.0f); }
    void takePhonesPeaks (float& l, float& r) { l = phPkL.exchange (0.0f); r = phPkR.exchange (0.0f); }

    // ---- audio thread ------------------------------------------------------------------------------------------
    // [busfx] a new load (type, MODE or scene change) cross-fades from the old effect + routing to the new one over
    // kFadeSamples (both run meanwhile); the first load (nothing before it) starts at once. [busboth] per slot.
    void beginBlock (double bpm)
    {
        for (auto& s : slot)
            if (auto* l = s.in.take())
            {
                if (s.prev != nullptr && ! s.in.retire (s.prev)) { /* ring full: leaked */ }       // a fade cut short
                s.prev = nullptr;
                if (s.cur != nullptr) { s.prev = s.cur; s.prevWet = s.wet; s.fade = 0.0f; }
                s.cur = l;
                for (auto& v : s.sent) v = INT32_MIN;
                ++s.liveLoad; s.liveDirty = true;                    // [modvis]
                s.wet = s.bypass.load() ? 0.0f : 1.0f;
                s.idle = 0;
                s.gen = l->unit != nullptr ? l->unit->generators() : 0;  // [lofidust]
            }
        tempo = bpm;
    }
    // [lofidust] the transport plays (once per block, after it moved): LO-FI's DUST sounds without input too
    void transport (bool on) { running = on; }
    // [busfx] a note starts on track src (audio thread, Engine::noteOn): a DUCKER on the bus whose SOURCE is src ducks
    // ([busboth] in either slot)
    void noteOn (int src)
    {
        for (auto& s : slot)
        {
            BusLoad* const c = s.cur;
            if (c == nullptr || c->unit == nullptr || c->duckSrc < 0) continue;
            if (c->value[c->duckSrc].load (std::memory_order_relaxed) != src + 1) continue;
            c->unit->setParam (kDuckerTrigger, 1);
            s.idle = 0;
            s.duckTrig.fetch_add (1, std::memory_order_relaxed);
        }
    }
    // the send amount of track t for its current hit: lock (>= 0) wins over the track's value
    int sendOf (int t, int hitLock) const { return hitLock >= 0 ? hitLock : trackSend[t].load (std::memory_order_relaxed); }
    // add one track's send tap (post volume, post mute, pre pan) - g = the per-sample-ramped send gain is the
    // caller's; n <= kMaxBlock; at = offset of this piece inside the block
    float* sendL() { return sL; }
    const float* returnL() const { return rtL; }                 // [netbus] the send return of the last finish() (n frames;
    bool returned() const { return rtDirty; }                   // [optaudio] false: both are zeros
    const float* returnR() const { return rtR; }                 // zeros when the effect is on the master or idle)
    float* sendR() { return sR; }
    void clearSend (int n)
    {
        if (sendDirty) { std::memset (sL, 0, sizeof (float) * (size_t) sendN); std::memset (sR, 0, sizeof (float) * (size_t) sendN); sendDirty = false; sendN = 0; }   // [optaudio] only after something was written
        sendN = std::max (sendN, std::min (n, kMaxBlock)); sendAny = false;          // (what this piece may write)
    }
    void markSend() { sendAny = sendDirty = true; }
    // [stopkill] ALL SOUND OFF (audio thread): the bus effects' tails in steps (Unit::resetStep) - unit u = 0 / 1: slot 0
    // now / fading out, 2 / 3: slot 1, 4: the MASTER page's stages. Returns the next step of unit u, -1 = it is done.
    // The settings stay.
    static constexpr int kResetUnits = 5;
    int resetUnitStep (int u, int step)
    {
        if (u == 4) { master.resetTails(); return -1; }
        auto& s = slot[u >> 1];
        BusLoad* l = (u & 1) ? s.prev : s.cur;
        if (l != nullptr && l->unit != nullptr && ! l->unit->resetStep (step)) return step + 1;
        s.idle = kSleepSamples;
        return -1;
    }

    // [optaudio] the SEND effect of slot kMain on the send sum, by itself: it needs nothing of the master sum, so a helper
    // core can run it while the audio thread adds the tracks up. finish() then only adds its return (the same sums).
    // sendJob(): would it do anything now (one effect in SEND routing, no cross-fade)? audio thread, after the send sum's
    // markSend; runSend(): any core, once a piece, before finish().
    bool sendWaits() const { const auto& s = slot[kMain]; return s.prev == nullptr && s.cur != nullptr && s.cur->unit != nullptr && ! s.cur->master && s.idle < kSleepSamples; }   // a SEND effect that is awake, no cross-fade
    bool sendJob() const
    {
        const auto& s = slot[kMain];
        return s.prev == nullptr && s.cur != nullptr && s.cur->unit != nullptr && ! s.cur->master && (sendAny || s.idle < kSleepSamples);
    }
    void runSend (int n)
    {
        auto& s = slot[kMain];
        Unit* const u = s.cur->unit;
        applyParams (s);
        tickLive (s);
        sendRan = sendStage (s, u, s.wet, true, sL, sR, n);
        sendDone = true;
    }
    // after every track of a piece: L/R = the master sum (in place). Runs the bus effect(s), master volume, limiter.
    // [optaudio] still: the caller knows L / R are all zeros (no track was mixed)
    void finish (float* L, float* R, int n, bool still = false)
    {
        if (n > kMaxBlock) n = kMaxBlock;
        if (rtDirty) { std::memset (rtL, 0, sizeof (float) * (size_t) rtN); std::memset (rtR, 0, sizeof (float) * (size_t) rtN); rtDirty = false; }   // [netbus] ([optaudio] only after a return)
        const float tg = returnTarget.load (std::memory_order_relaxed);
        const float g0 = retGain, dg = (tg - g0) / (float) n;
        retGain = tg;
        runSlot (slot[kMain], masterMode.load (std::memory_order_relaxed), L, R, g0, dg, n);
        {   // [busboth] the MASTER effect of BOTH mode, on the master sum incl. the send return; NONE = nothing at all
            const auto& s2 = slot[kSecond];
            if ((s2.cur != nullptr && s2.cur->unit != nullptr) || s2.prev != nullptr) runSlot (slot[kSecond], true, L, R, g0, dg, n);
        }
        // [masterpage 2026-12-20] the MASTER page's chain BEFORE the master volume (GLUE > TAPE > TILT > IMAGER >
        // MAXIMIZER; off = untouched). While MASTER is ON the volume is capped at unity (tracks::pushMaster): the
        // CEILING holds at the output.
        master.process (L, R, n);
        // master volume (ramped). [levelmatch] no digital limiter: stock's SOFT LIMITER is the analog line 134 only
        const float tm = masterTarget.load (std::memory_order_relaxed);
        if (still && simd::zero (L, R, n)) { mGain = tm; return; }                   // [optaudio] nothing came out of the effects either
        float m = mGain; const float dm = (tm - m) / (float) n;
        if (dm == 0.0f) { if (m != 1.0f) { simd::scale (L, m, n); simd::scale (R, m, n); } return; }   // [optaudio] settled: a constant (x1 = untouched)
        for (int i = 0; i < n; ++i)
        {
            m += dm;
            L[i] *= m; R[i] *= m;
        }
        mGain = tm;
    }

    // PHONES (CueMaster: the master out) after finish(); other cue sources need OUTPUT SETTING's assign mode, ours
    // has only the master (docs/MIXOUT.md)
    void phones (const float* L, const float* R, float* pL, float* pR, int n)
    {
        const float t = phonesTarget.load (std::memory_order_relaxed);
        float g = phGain; const float d = (t - g) / (float) n;
        if (d == 0.0f)                                                               // [optaudio] settled: a constant gain
        {
            simd::scaleTo (pL, L, g, n); simd::scaleTo (pR, R, g, n);
            raise (phPkL, simd::peak (pL, n)); raise (phPkR, simd::peak (pR, n));
            return;
        }
        float a = 0.0f, b = 0.0f;
        for (int i = 0; i < n; ++i) { g += d; pL[i] = L[i] * g; pR[i] = R[i] * g; a = std::max (a, std::fabs (pL[i])); b = std::max (b, std::fabs (pR[i])); }
        phGain = t;
        raise (phPkL, a); raise (phPkR, b);
    }

    int32_t sentValue (int k, int s = kMain) const { return k >= 0 && k < fx::kMaxParams && s >= 0 && s <= 1 ? slot[s].sent[k] : INT32_MIN; }   // tests
    bool hasEffect (int s = kMain) const { return s >= 0 && s <= 1 && slot[s].cur != nullptr && slot[s].cur->unit != nullptr; }
    bool fading (int s = kMain) const { return s >= 0 && s <= 1 && slot[s].prev != nullptr; }                  // [busfx] tests

    // [busfx] UI, lock-free as fx::Host's: the effect's meter peaks since the last call (COMPRESSOR / LIMITER), its LFO
    // phase (TREMOLO / AUTO PAN, -1 = none), DUCKER triggers taken (the page's SOURCE TRIGGER lamp). [busboth] per slot
    bool takeMeters (float* inLR, float& grDb, float* outLR) { return takeMeters (kMain, inLR, grDb, outLR); }
    bool takeMeters (int s, float* inLR, float& grDb, float* outLR)
    {
        if (s < 0 || s > 1) return false;
        auto& sl = slot[s];
        if (! sl.mFresh.exchange (false, std::memory_order_acquire)) return false;
        inLR[0] = sl.mIn[0].exchange (0.0f); inLR[1] = sl.mIn[1].exchange (0.0f);
        outLR[0] = sl.mOut[0].exchange (0.0f); outLR[1] = sl.mOut[1].exchange (0.0f);
        grDb = sl.mGr.exchange (0.0f);
        return true;
    }
    float lfoPhase (int s = kMain) const { return s >= 0 && s <= 1 ? slot[s].lfoPh.load (std::memory_order_relaxed) : -1.0f; }
    uint32_t duckTriggers (int s = kMain) const { return s >= 0 && s <= 1 ? slot[s].duckTrig.load (std::memory_order_relaxed) : 0u; }
    // [modvis] the values the bus effect used (fx/LiveValues.h; parity with fx::Host::liveValues - equal to the knobs
    // today: no LFO / lock reaches the bus)
    bool liveValues (fx::LiveValues::Snap& out, uint32_t& ran, int s = kMain) const
    {
        if (s < 0 || s > 1) return false;
        ran = slot[s].live.ran(); return slot[s].live.read (out) && out.loadSeq != 0;
    }
    uint32_t nanResets() const { return nanCount.load (std::memory_order_relaxed); }

private:
    static constexpr int kSleepSamples = 12 * 44100;           // > SEND DELAY 4 s at feedback 0.99 decays below -120 dB?
                                                               // no: long tails keep running while the unit is not
                                                               // silent (its own idle early-out); 12 s caps the calls
    static constexpr float kRamp = 1.0f / 220.0f;
    static constexpr int kDuckerTrigger = 8;                   // [busfx] fx::Host::kDuckerTrigger
    static constexpr float kFadeStep = 1.0f / 441.0f;          // [busfx] 10 ms type / MODE cross-fade
    static void raise (std::atomic<float>& a, float v) { if (v > a.load (std::memory_order_relaxed)) a.store (v, std::memory_order_relaxed); }

    // [busboth] one effect slot's state (was MixBus' own members: one slot)
    struct Slot
    {
        seq::Handoff<BusLoad> in;
        BusLoad* cur = nullptr;            // audio
        BusLoad* prev = nullptr;           // [busfx] audio: fading out
        float prevWet = 1.0f, fade = 1.0f;
        BusLoad* uiLoad = nullptr;         // UI: the newest published load (its values take the knob edits)
        std::atomic<bool> bypass { false };
        int32_t sent[fx::kMaxParams] {};
        float wet = 1.0f;
        int idle = kSleepSamples;
        uint32_t gen = 0;                  // [lofidust] audio: Unit::generators()
        std::atomic<float> mIn[2] {}, mOut[2] {}, mGr { 0.0f }, lfoPh { -1.0f };           // [busfx] page meters
        std::atomic<bool> mFresh { false };
        std::atomic<uint32_t> duckTrig { 0u };
        fx::LiveValues live;                                       // [modvis]
        uint32_t liveLoad = 0;                                     // [modvis] audio: loads adopted
        bool liveDirty = false;
    };

    // one slot over the master sum L/R (and the send sum): params, then its routing (cross-faded while a load is new)
    void runSlot (Slot& s, bool fallbackMaster, float* L, float* R, float g0, float dg, int n)
    {
        Unit* u = s.cur != nullptr ? s.cur->unit : nullptr;
        if (u != nullptr && ! (sendDone && &s == &slot[kMain])) { applyParams (s); tickLive (s); }
        const bool mm = s.cur != nullptr ? s.cur->master : fallbackMaster;
        if (s.prev == nullptr) route (s, u, mm, s.wet, true, L, R, sL, sR, g0, dg, n);
        else
        {   // [busfx] cross-fade: the old effect + routing on copies, the new one in place, then old -> new
            std::memcpy (aL, L, sizeof (float) * (size_t) n); std::memcpy (aR, R, sizeof (float) * (size_t) n);
            std::memcpy (tL, sL, sizeof (float) * (size_t) n); std::memcpy (tR, sR, sizeof (float) * (size_t) n);
            route (s, s.prev->unit, s.prev->master, s.prevWet, false, aL, aR, tL, tR, g0, dg, n);
            route (s, u, mm, s.wet, true, L, R, sL, sR, g0, dg, n);
            float f = s.fade;
            for (int i = 0; i < n; ++i)
            {
                f = std::min (1.0f, f + kFadeStep);
                L[i] = aL[i] + (L[i] - aL[i]) * f; R[i] = aR[i] + (R[i] - aR[i]) * f;
            }
            s.fade = f;
            if (f >= 1.0f) { if (! s.in.retire (s.prev)) { /* ring full: leaked */ } s.prev = nullptr; }
        }
    }
    static void tickLive (Slot& s)
    {
        s.live.tick();                                            // [modvis] the bus has no modulation: moved stays 0
        if (s.liveDirty) { s.liveDirty = false; s.live.publish (s.sent, s.cur->type->numParams, 0u, s.liveLoad); }
    }
    // the effect on the send sum (or its tail); true = it ran
    bool sendStage (Slot& s, Unit* u, float& w, bool live, float* S, float* SR, int n)
    {
        if (live && texture (s)) s.idle = 0;                        // [lofidust]
        const bool runFx = u != nullptr && (sendAny || ! live || s.idle < kSleepSamples);
        if (runFx && live) { if (sendAny) s.idle = 0; else s.idle += n; }
        if (runFx) runEffect (s, u, w, live, S, SR, n);
        return runFx;
    }
    bool sendDone = false, sendRan = false;                         // [optaudio] runSend ran for this piece / its effect did
    void applyParams (Slot& s)
    {
        const TypeInfo* ty = s.cur->type;
        for (int k = 0; k < ty->numParams && k < fx::kMaxParams; ++k)
        {
            const auto& p = ty->params[k];
            int32_t v = s.cur->value[k].load (std::memory_order_relaxed);
            v = fx::clampValue (p, v);                                 // [echotimes]
            if (v != s.sent[k]) { s.sent[k] = v; s.cur->unit->setParam (k, v); s.liveDirty = true; }   // [modvis]
        }
        s.cur->unit->setTempo (tempo);
        if (s.gen != 0) s.cur->unit->setRunning (running);                                     // [lofidust]
    }
    // [lofidust] the slot's texture sounds now: the SEND effect runs although no track sends
    bool texture (const Slot& s) const
    {
        if (s.gen == 0 || ! running || s.bypass.load (std::memory_order_relaxed)) return false;
        for (int k = 0; k < fx::kMaxParams; ++k) if ((s.gen >> k & 1u) && s.sent[k] > 0) return true;
        return false;
    }
    // [busfx] one routing: MASTER = the effect on the master sum; SEND = the effect on the send sum, then the SEND return
    // (gain ramp g0 + i dg) into the master. live = the current load (meters, sleep counter); the fading-out one runs as is
    void route (Slot& s, Unit* u, bool master, float& w, bool live, float* L, float* R, float* S, float* SR, float g0, float dg, int n)
    {
        if (master) { if (u != nullptr) runEffect (s, u, w, live, L, R, n); return; }
        const bool early = sendDone && live && &s == &slot[kMain];   // [optaudio] another core did it already (runSend)
        const bool runFx = early ? sendRan : sendStage (s, u, w, live, S, SR, n);
        if (early) sendDone = false;
        if (! sendAny && ! runFx) return;
        float pl = 0.0f, pr = 0.0f, g = g0;
        const bool tap = live && &s == &slot[kMain];                // [netbus] the send return, for EMBERLINE's FX RETURN
        rtDirty |= tap; rtN = n; if (runFx) sendDirty = true;                // [optaudio]
        if (dg == 0.0f)                                             // [optaudio] the SEND level stands still
        {
            simd::scale (S, g, n); simd::scale (SR, g, n);
            simd::add (L, S, n); simd::add (R, SR, n);
            if (tap) { std::memcpy (rtL, S, sizeof (float) * (size_t) n); std::memcpy (rtR, SR, sizeof (float) * (size_t) n); }
            pl = simd::peak (S, n); pr = simd::peak (SR, n);
        }
        else
        for (int i = 0; i < n; ++i)
        {
            g += dg;
            const float a = S[i] * g, b = SR[i] * g;
            L[i] += a; R[i] += b;
            if (tap) { rtL[i] = a; rtR[i] = b; }
            pl = std::max (pl, std::fabs (a)); pr = std::max (pr, std::fabs (b));
        }
        if (live) { raise (sendPkL, pl); raise (sendPkR, pr); }
    }
    void runEffect (Slot& s, Unit* u, float& wv, bool live, float* L, float* R, int n)
    {
        const float target = live ? (s.bypass.load (std::memory_order_relaxed) ? 0.0f : 1.0f) : wv;
        if (live) fx::gSpecTap.push (fx::SpecTap::kBus + (int) (&s - slot), L, R, n);   // [fxpic]
        if (target == 0.0f && wv == 0.0f) return;                 // bypassed: dry
        if (target == 1.0f && wv == 1.0f) u->process (L, R, n);
        else
        {
            std::memcpy (dL, L, sizeof (float) * (size_t) n); std::memcpy (dR, R, sizeof (float) * (size_t) n);
            u->process (L, R, n);
            float w = wv;
            for (int i = 0; i < n; ++i)
            {
                if (w != target) w = target > w ? std::min (target, w + kRamp) : std::max (target, w - kRamp);
                L[i] = dL[i] + (L[i] - dL[i]) * w; R[i] = dR[i] + (R[i] - dR[i]) * w;
            }
            wv = w;
        }
        // [busfx] NaN / Inf guard (the tracks have one in Engine): clear the effect, output silence this block
        const bool bad = simd::wild (L, n) || simd::wild (R, n);
        if (bad) { u->reset(); std::memset (L, 0, sizeof (float) * (size_t) n); std::memset (R, 0, sizeof (float) * (size_t) n); nanCount.fetch_add (1, std::memory_order_relaxed); }
        if (! live) return;
        float i2[2], o2[2], gr = 0.0f, ph;                         // [busfx] meters / LFO phase for the page
        if (u->lfoPhase (ph)) s.lfoPh.store (ph, std::memory_order_relaxed);
        if (u->meters (i2, gr, o2))
        {
            raise (s.mIn[0], i2[0]); raise (s.mIn[1], i2[1]); raise (s.mOut[0], o2[0]); raise (s.mOut[1], o2[1]);
            if (gr < s.mGr.load (std::memory_order_relaxed)) s.mGr.store (gr, std::memory_order_relaxed);
            s.mFresh.store (true, std::memory_order_release);
        }
    }

    Slot slot[2];                      // [busboth] kMain, kSecond
public:
    MasterChain master;                // [masterpage] before the master volume (capped at unity while ON)
private:
    std::atomic<bool> masterMode { false }, limiter { false };
    std::atomic<int> trackSend[16] {};
    std::atomic<uint32_t> postMask { 0u };
    std::atomic<float> returnTarget { sendReturnGain (100) }, masterTarget { 1.0f }, phonesTarget { 1.0f };
    std::atomic<float> sendPkL { 0.0f }, sendPkR { 0.0f }, phPkL { 0.0f }, phPkR { 0.0f };
    double sampleRate = 44100.0, tempo = 120.0;
    float retGain = sendReturnGain (100), mGain = 1.0f, phGain = 1.0f;
    int sendN = kMaxBlock, rtN = kMaxBlock;                              // [optaudio] ... in their first N frames
    bool sendDirty = false, rtDirty = false;                            // [optaudio] sL / sR, rtL / rtR may hold something
    bool sendAny = false, running = false;                              // [lofidust] running: the transport plays
    float sL[kMaxBlock] {}, sR[kMaxBlock] {}, dL[kMaxBlock] {}, dR[kMaxBlock] {};
    float rtL[kMaxBlock] {}, rtR[kMaxBlock] {};                                         // [netbus] last finish()'s send return
    float aL[kMaxBlock] {}, aR[kMaxBlock] {}, tL[kMaxBlock] {}, tR[kMaxBlock] {};       // [busfx] cross-fade copies (slots run in turn)
    std::atomic<uint32_t> nanCount { 0u };
};
}
