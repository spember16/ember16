// [fxframe] The insert FX host: per track FX1 -> FX2 -> FX3 after the voice (Engine::mixPiece), bypass per slot,
// step locks (sequencer FX lanes, StepData words 26..37), modulation input (fx/Mod.h), tempo to every Unit.
// Plain C++ (no JUCE) so tools/fx_test.cpp runs it on the Mac.
//
// Threads
//  - UI ("loader") thread: load() builds + prepares a Unit and publishes ONE object per slot change (unit + type +
//    its values + bypass) through a seq::Handoff, so a new type's values never reach the old Unit; setBase / setBypass
//    are atomics; collect() frees what the audio thread let go (call it from a UI timer).
//  - audio thread: beginBlock, stepLocks, process, the ModInput calls. No allocation, no locks, no logging.
//
//  - StepData words 26..37 = FX lock lanes, 6 per slot (FX1 = 26..31, FX2 = 32..37); word = (22-bit value << 8) | id;
//    lane k of a slot = word position (the id byte is the effect's param id, mapped to k by stock's table).
//    we use C = 2^21 - 1 (UNVERIFIED; fits the only stock project with FX lane data: Demo 03 values / C = 0.23, 0.61,
//    0.86, 0.62). No lock = -0x8000. FX3 and SHIFT-layer params have no lanes (1.63: FX3 has no step locks).
//  - A step trigger applies its lane locks (lock or none) to the slot until the next trigger of that track
//    locks as they are (UNVERIFIED). [locks] emulator 2026-11-29 (docs/STEP_LOCKS.md): stock holds a DELAY MIX lock past
//    the next grid step and drops it at the next note; the return is a jump (applied on stock's message thread).
//  - [locks] ours: lock END MODES (seq::LockMode, per lane): STEP = stock; LATCH = an unlocked note keeps the value
//    (it ends at the next lock of that lane, or clearLatches: transport stop / start, pattern change); a lock that ends
//    GLIDES back to the knob over kReturnSamples (5 ms) instead of jumping (continuous params only: a range of more
//    than kGlideMinRange steps). LFO / ENV / AT offsets still add on top of whatever the lock / glide gives.
//  - [locks] RING (FX lanes): when a RING lock ends, the slot's Unit becomes a TAIL (its input fades to zero over 5 ms,
//    it keeps the locked values and rings out) and a spare Unit of the same type takes the live input at the knob
//    values (5 ms input cross-fade); the tail goes back to being the spare (reset) once it was silent for kTailQuiet.
//    One spare per slot, built on the UI thread (collect()) after a RING lock first plays there; no spare free (a tail
//    still ringing, or not built yet) = the lock ends as STEP. A type change drops spare and tail.
//  - A bypassed slot is dry (EffectData +0x29 = tree bBypass); stock fades on un-bypass: we ramp 5 ms both ways.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "FxUnit.h"
#include "Mod.h"
#include "LiveValues.h"                                     // [modvis]
#include "../SeqCore.h"
#include "../../../src/threads.h"                                   // [multicore] threads_mlock_new before a publish

namespace fx
{
constexpr int kLaneWords = 12;                        // StepData words 26..37
constexpr int kLaneFirstWord = 26;
constexpr int32_t kLaneNoLock = -0x8000;
constexpr double kLockScale = 2097151.0;              // UNVERIFIED (see top)
constexpr int kHostMaxBlock = 256;

// stored integer <-> lane value / tree double (stock: norm = (v - min) / (max - min))
inline double toNorm (const ParamInfo& p, int32_t v) { return p.maxValue > p.minValue ? (double) (v - p.minValue) / (p.maxValue - p.minValue) : 0.0; }
inline int32_t fromNorm (const ParamInfo& p, double n)
{
    n = n < 0.0 ? 0.0 : n > 1.0 ? 1.0 : n;
    return p.minValue + (int32_t) std::lround (n * (p.maxValue - p.minValue));
}
inline int32_t laneToValue (const ParamInfo& p, int32_t raw) { return fromNorm (p, raw / kLockScale); }
inline int32_t valueToLane (const ParamInfo& p, int32_t v) { return (int32_t) std::lround (toNorm (p, v) * kLockScale); }

struct SlotLoad
{
    Unit* unit = nullptr;                             // owned; nullptr = pass through (NONE / unknown type)
    const TypeInfo* type = nullptr;
    int32_t values[kMaxParams] {};
    uint32_t seq = 0;
};

class Host final : public ModInput
{
public:
    Host() = default;
    ~Host() override
    {
        for (auto& tr : slots) for (auto& s : tr)
        {
            if (auto* p = s.in.take()) free (p);
            s.in.drain ([] (SlotLoad* p) { free (p); });
            free (s.cur);
            free (s.prev);                                        // [busfx]
            free (s.spare); free (s.tail);                        // [locks]
            free (s.spareIn.exchange (nullptr));
        }
    }

    void prepare (double sr) { sampleRate = sr; }

    // ---- UI / loader thread ----------------------------------------------------------------------------------
    // Commit `type` (nullptr = NONE) with its values to track t slot s. Builds and prepares the Unit here.
    void load (int t, int s, const TypeInfo* type, const int32_t* values, bool bypass)
    {
        if (t < 0 || t >= kTracks || s < 0 || s >= kSlots) return;
        auto& sl = slots[t][s];
        auto* l = new SlotLoad();
        l->type = type;
        if (type != nullptr)
        {
            for (int k = 0; k < type->numParams && k < kMaxParams; ++k)
                l->values[k] = values != nullptr ? values[k] : type->params[k].defaultValue;
            if (type->create != nullptr) { l->unit = type->create(); if (l->unit) l->unit->prepare (sampleRate, kHostMaxBlock); }
            if (l->unit != nullptr) threads_mlock_new();       // [multicore] its buffers present + locked before the audio side
        }
        l->seq = sl.publishedSeq.fetch_add (1) + 1;          // before the bases change (see applyParams)
        for (int k = 0; k < kMaxParams; ++k) sl.base[k].store (l->values[k]);
        sl.bypass.store (bypass);
        sl.typeUi = type;
        if (auto* old = sl.in.publish (l)) free (old);           // replaced before the audio thread took it
    }
    // [scenecut] scene change (fxtree::pushAll keep = true): a slot that keeps its type keeps its running Unit (filter
    // state, ducker envelope, delay / reverb lines) and takes the scene's values and bypass as knob edits do; another
    // type is a full load(). Used to be a load() of every slot, which restarted every effect at each scene change.
    void update (int t, int s, const TypeInfo* type, const int32_t* values, bool bypass)
    {
        if (t < 0 || t >= kTracks || s < 0 || s >= kSlots) return;
        auto& sl = slots[t][s];
        if (type != sl.typeUi) { load (t, s, type, values, bypass); return; }
        if (type != nullptr)
            for (int k = 0; k < type->numParams && k < kMaxParams; ++k)
                sl.base[k].store (values != nullptr ? values[k] : type->params[k].defaultValue);
        sl.bypass.store (bypass);
    }
    void setBase (int t, int s, int k, int32_t v) { if (ok (t, s, k)) slots[t][s].base[k].store (v); }
    void setBypass (int t, int s, bool on) { if (ok (t, s, 0)) slots[t][s].bypass.store (on); }
    const TypeInfo* typeUi (int t, int s) const { return ok (t, s, 0) ? slots[t][s].typeUi : nullptr; }
    // [scenecut] loads committed to the slot so far (a new Unit each); Mac tests: update() of the same type adds none
    uint32_t loads (int t, int s) const { return ok (t, s, 0) ? slots[t][s].publishedSeq.load() : 0; }
    void collect()
    {
        for (auto& tr : slots) for (auto& s : tr) s.in.drain ([] (SlotLoad* p) { free (p); });
        for (auto& tr : slots)                                   // [locks] RING: a spare Unit where the audio side asked
            for (auto& s : tr)
            {
                if (! s.wantSpare.exchange (false) || s.typeUi == nullptr || s.typeUi->create == nullptr || s.spareIn.load() != nullptr) continue;
                auto* l = new SlotLoad();
                l->type = s.typeUi;
                l->unit = s.typeUi->create();
                if (l->unit != nullptr) { l->unit->prepare (sampleRate, kHostMaxBlock); threads_mlock_new(); }
                if (auto* old = s.spareIn.exchange (l)) free (old);
                ++sparesBuilt;
            }
    }
    int sparesBuilt = 0;                                          // [locks] UI: RING spare Units built (log / tests)
    int ringOutCount() const { return ringOuts.load (std::memory_order_relaxed); }                 // [locks] tests
    bool ringing (int t, int s) const { return ok (t, s, 0) && slots[t][s].tail != nullptr; }   // [locks] tests
    bool spareReady (int t, int s) const { return ok (t, s, 0) && slots[t][s].spare != nullptr; }

    // ---- audio thread -----------------------------------------------------------------------------------------
    void beginBlock (double bpmNow)
    {
        bpm = bpmNow;
        for (int t = 0; t < kTracks; ++t)
            for (int s = 0; s < kSlots; ++s)
            {
                auto& sl = slots[t][s];
                if (auto* l = sl.in.take()) adopt (t, s, l);
                if (sl.spareIn.load (std::memory_order_relaxed) != nullptr)        // [locks] RING spare from the UI
                    if (auto* sp = sl.spareIn.exchange (nullptr))
                    {
                        if (sl.spare == nullptr && sl.tail == nullptr && sl.cur != nullptr && sp->type == sl.cur->type && sp->unit != nullptr) sl.spare = sp;
                        else if (! sl.in.retire (sp)) { /* ring full: leaked */ }
                    }
            }
    }

    // a step of track t fires: its 12 FX lanes (raw 22-bit values, kLaneNoLock = none) set FX1/FX2 locks;
    // [locks] modeBits = the step's lock end modes (seq::lockModeShift), 0 = all STEP (stock)
    void stepLocks (int t, const int32_t* lanes, uint32_t modeBits = 0)
    {
        if (t < 0 || t >= kTracks) return;
        for (int s = 0; s < 2; ++s)
        {
            auto& sl = slots[t][s];
            int32_t v[6];
            bool ringEnds = false;
            for (int k = 0; k < 6; ++k)
            {
                int32_t raw = lanes != nullptr ? lanes[s * 6 + k] : kLaneNoLock;
                if (seq::isCcLane (raw)) raw = kLaneNoLock;                  // [midicc34] a MIDI CC3 / CC4 lock word
                v[k] = (raw == kLaneNoLock || sl.cur == nullptr || sl.cur->type == nullptr || k >= sl.cur->type->numParams)
                     ? kNoValue : laneToValue (sl.cur->type->params[k], raw);
                ringEnds |= v[k] == kNoValue && sl.lock[k] != kNoValue && sl.lmode[k] == seq::kModeRing;
            }
            if (ringEnds) ringOut (sl);                                      // [locks] RING: the tail keeps those values
            for (int k = 0; k < 6; ++k)
            {
                if (v[k] != kNoValue)
                {
                    sl.lock[k] = v[k]; sl.lmode[k] = (uint8_t) seq::lockModeOf (modeBits, 26 + s * 6 + k); sl.glide[k] = 0;
                    if (sl.lmode[k] == seq::kModeRing && sl.spare == nullptr && sl.tail == nullptr) sl.wantSpare.store (true, std::memory_order_relaxed);
                    if (sl.lmode[k] == seq::kModeRing && sl.tail != nullptr) sl.tailKill = true;   // a new throw: the old tail fades (5 ms) and frees the spare
                    continue;
                }
                if (sl.lock[k] == kNoValue || sl.lmode[k] == seq::kModeLatch) continue;   // nothing to end / LATCH holds
                endLock (sl, k);                                             // STEP (or RING without a free spare)
            }
        }
    }
    // [locks] transport stop / start, pattern change: latched locks end (gliding back to the knob)
    void clearLatches()
    {
        for (auto& tr : slots)
            for (int s = 0; s < 2; ++s)
                for (int k = 0; k < 6; ++k)
                    if (tr[s].lock[k] != kNoValue && tr[s].lmode[k] == seq::kModeLatch) endLock (tr[s], k);
    }
    static constexpr int kGlideMinRangeTest = 8;                  // [locks] = kGlideMinRange (tests)
    void setGlideForTest (bool on) { glideOn = on; }              // [locks] Mac no-click test: the old jump for comparison
    // [locks] Mac tests: the lock a slot plays now (kNoValue = none) and whether a return glide is running
    int32_t activeLock (int t, int s, int k) const { return ok (t, s, k) ? slots[t][s].lock[k] : kNoValue; }
    bool gliding (int t, int s, int k) const { return ok (t, s, k) && slots[t][s].glide[k] > 0; }

    // A note starts on track `src` (audio thread, at its event time, before the next process()): stock's DUCKER is
    // trigger driven: every slot whose type is DUCKER and whose SOURCE (the param stored in bType1; value v = SOURCE
    // TRACK v, 0 = None: UNVERIFIED encoding, the stock agent's table decides) is `src` gets setParam (8, 1).
    static constexpr int kDuckerTrigger = 8;
    void noteOn (int src)
    {
        if (src < 0 || src >= kTracks || duckers == 0) return;
        for (int t = 0; t < kTracks; ++t)
            for (int s = 0; s < kSlots; ++s)
            {
                auto& sl = slots[t][s];
                if (sl.duckSrcParam < 0 || sl.cur == nullptr || sl.cur->unit == nullptr) continue;
                if (sl.local[sl.duckSrcParam] == src + 1)
                {
                    sl.cur->unit->setParam (kDuckerTrigger, 1); sl.idleSamples = 0; awakeT[t] = true;   // [multicore]
                    sl.duckTrig.fetch_add (1, std::memory_order_relaxed);        // [fxstock2] the page's SOURCE TRIGGER lamp
                }
            }
    }

    // [unitfix] clear every slot's state of track t (audio thread: Unit::reset is allowed there) - after a NaN / Inf
    void resetTrack (int t)
    {
        if (t < 0 || t >= kTracks) return;
        for (auto& sl : slots[t])
        {
            if (sl.cur != nullptr && sl.cur->unit != nullptr) sl.cur->unit->reset();
            if (sl.tail != nullptr) { sl.tail->unit->reset(); sl.spare = sl.tail; sl.tail = nullptr; }   // [locks] RING tail too
        }
    }

    // true while track t's chain must keep running without voice input (a tail may still sound)
    bool awake (int t) const { return t >= 0 && t < kTracks && awakeT[t]; }   // [multicore] per track (several cores)

    // Run track t's chain over L/R (in place). inputSilent: the caller fed zeros (no voice) - lets a slot sleep.
    void process (int t, float* L, float* R, int n, bool inputSilent)
    {
        if (n <= 0 || n > kHostMaxBlock) return;
        bool any = false;
        for (int s = 0; s < kSlots; ++s)
        {
            auto& sl = slots[t][s];
            if (sl.prev != nullptr) { crossfade (t, s, L, R, n, inputSilent); any = true; continue; }   // [busfx]
            any |= runSlot (t, s, L, R, n, inputSilent);
        }
        finishTrack (t, any, inputSilent);
    }

private:
    // [busfx] a TYPE change cross-fades over 10 ms (it used to switch at once: a click on a sounding track): the old Unit
    // (as it was, its bypass state frozen) on a copy, the new one in place, then old -> new. NONE <-> a type = from / to dry.
    void crossfade (int t, int s, float* L, float* R, int n, bool inputSilent)
    {
        auto& sl = slots[t][s];
        float oL[kHostMaxBlock], oR[kHostMaxBlock];
        std::memcpy (oL, L, sizeof (float) * (size_t) n);
        std::memcpy (oR, R, sizeof (float) * (size_t) n);
        if (Unit* pu = sl.prev->unit; pu != nullptr && sl.prevWet > 0.0f)
        {
            pu->setTempo (bpm);
            pu->process (oL, oR, n);
            if (sl.prevWet < 1.0f)
                for (int i = 0; i < n; ++i) { oL[i] = L[i] + (oL[i] - L[i]) * sl.prevWet; oR[i] = R[i] + (oR[i] - R[i]) * sl.prevWet; }
        }
        runSlot (t, s, L, R, n, false);
        float f = sl.fade;
        for (int i = 0; i < n; ++i)
        {
            f = std::min (1.0f, f + kFadeStep);
            L[i] = oL[i] + (L[i] - oL[i]) * f; R[i] = oR[i] + (R[i] - oR[i]) * f;
        }
        sl.fade = f;
        sl.idleSamples = 0;
        (void) inputSilent;
        if (f >= 1.0f) { if (! sl.in.retire (sl.prev)) { /* ring full: leaked */ } sl.prev = nullptr; }
    }
    // one slot over L/R in place; true = it ran (or is bypassed but present). [locks] with a RING tail: the live Unit
    // gets the input faded in, the tail the input faded out (then zeros), both outputs summed.
    bool runSlot (int t, int s, float* L, float* R, int n, bool inputSilent)
    {
        auto& sl = slots[t][s];
        if (sl.tail == nullptr) return runLive (t, s, L, R, n, inputSilent);
        float tL[kHostMaxBlock], tR[kHostMaxBlock];                               // [multicore] per call
        float f = sl.xf;
        for (int i = 0; i < n; ++i)
        {
            f = std::min (1.0f, f + kRamp);
            tL[i] = L[i] * (1.0f - f); tR[i] = R[i] * (1.0f - f);
            L[i] *= f; R[i] *= f;
        }
        sl.xf = f;
        runLive (t, s, L, R, n, inputSilent);
        Unit* tu = sl.tail->unit;
        tu->setTempo (bpm);
        tu->process (tL, tR, n);
        sl.tailAge += n;
        if (sl.tailAge >= kTailMax) sl.tailKill = true;                         // a tail that never dies (FEEDBACK 100)
        float g = sl.tailGain;
        for (int i = 0; i < n; ++i)
        {
            if (sl.tailKill) g = std::max (0.0f, g - kRamp);
            L[i] += tL[i] * g; R[i] += tR[i] * g;
        }
        sl.tailGain = g;
        if (f >= 1.0f && peak (tL, tR, n) < kTailSilent) sl.tailQuiet += n; else sl.tailQuiet = 0;
        if (sl.tailQuiet >= kTailQuiet || (sl.tailKill && g <= 0.0f))
        {   // rung out: reset, it is the spare again
            tu->reset();
            sl.spare = sl.tail; sl.tail = nullptr;
        }
        return true;
    }
    bool runLive (int t, int s, float* L, float* R, int n, bool inputSilent)
    {
        {
            auto& sl = slots[t][s];
            Unit* u = sl.cur != nullptr ? sl.cur->unit : nullptr;
            if (u == nullptr) return false;
            const bool silentIn = inputSilent && peak (L, R, n) < kSilent;
            if (silentIn && sl.idleSamples >= kSleepSamples) return false;            // asleep: nothing left to sound
            applyParams (t, s, anyGlide (sl) ? std::min (n, kGlideChunk) : n);   // [locks] (gliding: per chunk below)
            u->setTempo (bpm);
            const float target = sl.bypass.load (std::memory_order_relaxed) ? 0.0f : 1.0f;
            if (target == 0.0f && sl.wet == 0.0f)                                     // bypassed: dry
            {
                if (silentIn) sl.idleSamples += n; else sl.idleSamples = 0;
                publishLive (sl);                                                     // [modvis]
                return true;
            }
            if (target == 1.0f && sl.wet == 1.0f && anyGlide (sl))
            {   // [locks] a lock-return glide: the parameter steps every kGlideChunk samples instead of once per piece
                for (int at = 0; at < n; at += kGlideChunk)
                {
                    const int m = std::min (kGlideChunk, n - at);
                    if (at > 0) applyParams (t, s, m);
                    u->process (L + at, R + at, m);
                }
                publishMeters (sl, u);
            }
            else if (target == 1.0f && sl.wet == 1.0f) { u->process (L, R, n); publishMeters (sl, u); }
            else
            {   // 5 ms dry <-> wet ramp (bypass toggled)
                float dryL[kHostMaxBlock], dryR[kHostMaxBlock];                   // [multicore] per call (several cores)
                std::memcpy (dryL, L, sizeof (float) * (size_t) n);
                std::memcpy (dryR, R, sizeof (float) * (size_t) n);
                u->process (L, R, n);
                publishMeters (sl, u);
                float w = sl.wet;
                for (int i = 0; i < n; ++i)
                {
                    if (w != target) w = target > w ? std::min (target, w + kRamp) : std::max (target, w - kRamp);
                    L[i] = dryL[i] + (L[i] - dryL[i]) * w;
                    R[i] = dryR[i] + (R[i] - dryR[i]) * w;
                }
                sl.wet = w;
            }
            if (silentIn && peak (L, R, n) < kSilent) sl.idleSamples += n; else sl.idleSamples = 0;
            publishLive (sl);                                                         // [modvis]
            return true;
        }
    }
    void finishTrack (int t, bool any, bool inputSilent)
    {
        awakeT[t] = any;                                                       // [multicore]
        if (any && inputSilent)
        {   // every slot slept this piece -> the track needs no more zero-input renders
            bool sleeping = true;
            for (int s = 0; s < kSlots; ++s)
            {
                const auto& sl = slots[t][s];
                if (sl.cur != nullptr && sl.cur->unit != nullptr && sl.idleSamples < kSleepSamples) sleeping = false;
                if (sl.tail != nullptr) sleeping = false;                          // [locks] a RING tail still rings
            }
            if (sleeping) awakeT[t] = false;
        }
    }

public:
    // ---- ModInput ----------------------------------------------------------------------------------------------
    void setMod (int t, int src, int s, int k, int32_t offset) override
    {
        if (! ok (t, s, k) || src < 0 || src >= kModSources) return;
        mods[t][src] = { (int8_t) s, (int8_t) k, false, offset };
    }
    void setModAbsolute (int t, int src, int s, int k, int32_t value) override
    {
        if (! ok (t, s, k) || src < 0 || src >= kModSources) return;
        mods[t][src] = { (int8_t) s, (int8_t) k, true, value };
    }
    void clearMod (int t, int src) override { if (t >= 0 && t < kTracks && src >= 0 && src < kModSources) mods[t][src].slot = -1; }
    bool setModByDest (int t, int src, int dest, float normOffset) override
    {
        DestRef d;
        const TypeInfo* ty = decodeDest (dest, d) ? committed (t, d.slot) : nullptr;
        if (ty == nullptr || std::strcmp (ty->treeName, d.treeName) || d.k >= ty->numParams) { clearMod (t, src); return false; }
        const auto& p = ty->params[d.k];
        setMod (t, src, d.slot, d.k, (int32_t) std::lround (normOffset * (p.maxValue - p.minValue)));
        return true;
    }
    // [motionrec] motion lanes (fx/Mod.h): audio thread, from the mod bus (Voice.h renderTrackDry -> Bus::applyFx)
    void setMotionByDest (int t, int dest, float value) override
    {
        DestRef d;
        const TypeInfo* ty = decodeDest (dest, d) ? committed (t, d.slot) : nullptr;
        if (ty == nullptr || std::strcmp (ty->treeName, d.treeName) || d.k >= ty->numParams || d.k >= kMaxParams) return;
        auto& sl = slots[t][d.slot];
        sl.mot[d.k] = (int32_t) std::lround (value);
        sl.motSeen |= 1u << d.k;
    }
    void motionDone (int t) override
    {
        if (t < 0 || t >= kTracks) return;
        for (int s = 0; s < kSlots; ++s)
        {
            auto& sl = slots[t][s];
            for (int k = 0; k < kMaxParams; ++k)
                if (sl.mot[k] != kNoValue && ! (sl.motSeen >> k & 1u)) { sl.mot[k] = kNoValue; startReturn (sl, k); }
            sl.motSeen = 0;
        }
    }
    int32_t motionValue (int t, int s, int k) const { return ok (t, s, k) ? slots[t][s].mot[k] : kNoValue; }   // tests
    const TypeInfo* committed (int t, int s) const override
    {
        if (! ok (t, s, 0)) return nullptr;
        const auto* c = slots[t][s].cur;
        return c != nullptr ? c->type : nullptr;
    }
    int32_t base (int t, int s, int k) const override { return ok (t, s, k) ? slots[t][s].local[k] : 0; }
    bool range (int t, int s, int k, int32_t& lo, int32_t& hi) const override
    {
        const TypeInfo* ty = committed (t, s);
        if (ty == nullptr || k < 0 || k >= ty->numParams) return false;
        lo = ty->params[k].minValue; hi = ty->params[k].maxValue;
        return true;
    }

    // [fxstock2] UI: the slot's meter peaks since the last call (linear in / out per channel, gain reduction dB <= 0),
    // then cleared. false = nothing measured since (asleep, bypassed, no meters). Lock-free: the audio thread raises the
    // values with relaxed atomics; a peak landing between a read and its reset may be lost (one block of a meter).
    bool takeMeters (int t, int s, float* inLR, float& grDb, float* outLR)
    {
        if (! ok (t, s, 0)) return false;
        auto& sl = slots[t][s];
        if (! sl.mFresh.exchange (false, std::memory_order_acquire)) return false;
        inLR[0] = sl.mIn[0].exchange (0.0f); inLR[1] = sl.mIn[1].exchange (0.0f);
        outLR[0] = sl.mOut[0].exchange (0.0f); outLR[1] = sl.mOut[1].exchange (0.0f);
        grDb = sl.mGr.exchange (0.0f);
        return true;
    }

    // [unitfix3] UI: the slot's LFO phase 0..1 as the audio thread last published it, -1 = none / not running
    float lfoPhase (int t, int s) const { return ok (t, s, 0) ? slots[t][s].lfoPh.load (std::memory_order_relaxed) : -1.0f; }
    // [fxanim] the TRACK MENU icon's own gain-reduction peak since its last call (dB <= 0; the FX page keeps takeMeters)
    float takeIconGr (int t, int s) { return ok (t, s, 0) ? slots[t][s].mGrIcon.exchange (0.0f, std::memory_order_relaxed) : 0.0f; }
    uint32_t duckTriggers (int t, int s) const { return ok (t, s, 0) ? slots[t][s].duckTrig.load (std::memory_order_relaxed) : 0u; }

    // [modvis] UI: the values the slot's DSP used in its last block (fx/LiveValues.h) + `ran` = its block counter (the
    // caller watches it: unchanged = asleep). false = nothing usable: no type, not run yet since the newest load (a type
    // change in flight), or the writer was busy all 8 tries.
    bool liveValues (int t, int s, LiveValues::Snap& out, uint32_t& ran) const
    {
        if (! ok (t, s, 0)) return false;
        const auto& sl = slots[t][s];
        ran = sl.live.ran();
        if (! sl.live.read (out)) return false;
        return out.loadSeq != 0 && out.loadSeq == sl.publishedSeq.load (std::memory_order_relaxed);
    }

    // what the audio thread last sent to a slot's Unit (tests, displays)
    int32_t sent (int t, int s, int k) const { return ok (t, s, k) ? slots[t][s].sentV[k] : kNoValue; }

private:
    static constexpr float kSilent = 1.0e-6f;                     // -120 dBFS
    static constexpr int kSleepSamples = 4 * 44100;               // > the longest echo (TAPE ECHO 2.95 s) + margin
    static constexpr float kRamp = 1.0f / 220.0f;                 // 5 ms at 44.1 kHz
    static constexpr float kFadeStep = 1.0f / 441.0f;             // [busfx] 10 ms type cross-fade
    static constexpr int kReturnSamples = 220;                    // [locks] lock-return glide 5 ms ([lead] 2026-11-29: cleaner than stock's ~100-sample ramp on big jumps; the onset stays as stock)
    static constexpr int kGlideMinRange = 8;                      // [locks] ranges up to this many steps (types, switches) jump
    static constexpr int kTailQuiet = 11025;                      // [locks] a RING tail silent this long (0.25 s) is done
    static constexpr float kTailSilent = 3.0e-5f;                 // [locks] -90 dBFS
    static constexpr int kTailMax = 10 * 44100;                   // [locks] a tail rings at most 10 s, then fades
    static constexpr int kGlideChunk = 8;                         // [locks] samples per parameter step while a glide runs
    template <class S> static bool anyGlide (const S& sl) { for (int k = 0; k < kMaxParams; ++k) if (sl.glide[k] > 0) return true; return false; }

    struct Slot
    {
        Slot() { for (auto& m : mot) m = kNoValue; }              // [motionrec]
        seq::Handoff<SlotLoad> in;                                // UI -> audio, retired back to the UI
        SlotLoad* cur = nullptr;                                  // audio thread's
        SlotLoad* prev = nullptr;                                 // [busfx] fading out after a type change
        float prevWet = 1.0f, fade = 1.0f;
        std::atomic<int32_t> base[kMaxParams] {};
        std::atomic<bool> bypass { false };
        std::atomic<uint32_t> publishedSeq { 0 };                 // seq of the newest load() (UI writes)
        const TypeInfo* typeUi = nullptr;                         // UI side: what was committed last
        // audio side
        int32_t local[kMaxParams] {};                             // bases as adopted (until the UI's seq matches)
        int32_t lock[kMaxParams] {};
        int32_t sentV[kMaxParams] {};
        uint8_t lmode[kMaxParams] {};                             // [locks] the active lock's end mode
        int32_t glideFrom[kMaxParams] {};                         // [locks] value the return glide starts from
        int glide[kMaxParams] {};                                 // [locks] samples of the return glide left (0 = none)
        int32_t lastBase[kMaxParams] {};                          // [locks] lock / knob value applied last (before mods)
        int32_t mot[kMaxParams];                                  // [motionrec] lane value, kNoValue none (Slot())
        uint32_t motSeen = 0;                                     // [motionrec] set since the last motionDone
        SlotLoad* spare = nullptr;                                // [locks] RING: a ready Unit of the slot's type (audio)
        SlotLoad* tail = nullptr;                                 // [locks] RING: the Unit ringing out (audio)
        std::atomic<SlotLoad*> spareIn { nullptr };               // [locks] UI -> audio: a new spare
        std::atomic<bool> wantSpare { false };                    // [locks] audio -> UI: build one
        float xf = 1.0f;                                          // [locks] live / tail input cross-fade 0..1
        int tailQuiet = 0;                                        // [locks] samples the tail has been silent
        int tailAge = 0;                                          // [locks] samples since the hand-over
        float tailGain = 1.0f;                                    // [locks] tail output gain (fades when killed)
        bool tailKill = false;                                    // [locks] fade the tail out now (new throw / too old / reset)
        float wet = 1.0f;
        int idleSamples = 0;
        int duckSrcParam = -1;                                    // DUCKER: index of its SOURCE param (bType1)
        std::atomic<float> mIn[2] {}, mOut[2] {}, mGr { 0.0f };    // [fxstock2] meter peaks since the UI's last take
        std::atomic<bool> mFresh { false };
        std::atomic<uint32_t> duckTrig { 0 };                     // [fxstock2] DUCKER triggers taken (UI lamp)
        std::atomic<float> lfoPh { -1.0f };                        // [unitfix3] LFO phase (TREMOLO / AUTO PAN page)
        std::atomic<float> mGrIcon { 0.0f };                       // [fxanim] GR peak for the Track Menu icon
        LiveValues live;                                          // [modvis] the values used, for the FX page (UI reads)
        uint32_t liveMask = 0;                                    // [modvis] audio: moved mask of the last applyParams
        bool liveDirty = false;                                   // [modvis] audio: something changed since the last publish
    };
    // [modvis] once per block the slot ran: the counter, and the values when anything changed (single writer per slot:
    // the core rendering this track)
    static void publishLive (Slot& sl)
    {
        sl.live.tick();
        if (! sl.liveDirty || sl.cur == nullptr || sl.cur->type == nullptr) return;
        sl.liveDirty = false;
        sl.live.publish (sl.sentV, sl.cur->type->numParams, sl.liveMask, sl.cur->seq);
    }
    static void raise (std::atomic<float>& a, float v) { if (v > a.load (std::memory_order_relaxed)) a.store (v, std::memory_order_relaxed); }
    static void publishMeters (Slot& sl, Unit* u)               // [fxstock2] audio thread, after process()
    {
        float i[2], o[2], g = 0.0f, ph;
        if (u->lfoPhase (ph)) sl.lfoPh.store (ph, std::memory_order_relaxed);   // [unitfix3]
        if (! u->meters (i, g, o)) return;
        raise (sl.mIn[0], i[0]); raise (sl.mIn[1], i[1]); raise (sl.mOut[0], o[0]); raise (sl.mOut[1], o[1]);
        if (g < sl.mGr.load (std::memory_order_relaxed)) sl.mGr.store (g, std::memory_order_relaxed);
        if (g < sl.mGrIcon.load (std::memory_order_relaxed)) sl.mGrIcon.store (g, std::memory_order_relaxed);   // [fxanim]
        sl.mFresh.store (true, std::memory_order_release);
    }
    struct ModSlot { int8_t slot = -1, k = 0; bool absolute = false; int32_t value = 0; };

    Slot slots[kTracks][kSlots];
    ModSlot mods[kTracks][kModSources];
    double sampleRate = 44100.0, bpm = 120.0;
    bool awakeT[kTracks] {};                                      // [multicore] was one mask word: tracks run on several cores
    int duckers = 0;                                              // slots holding a DUCKER (noteOn fast path)
    bool glideOn = true;                                          // [locks]
    std::atomic<int> ringOuts { 0 };                              // [locks] RING hand-overs (audio thread writes; log / tests)

    static bool ok (int t, int s, int k) { return t >= 0 && t < kTracks && s >= 0 && s < kSlots && k >= 0 && k < kMaxParams; }
    static float peak (const float* L, const float* R, int n)
    {
        float p = 0.0f;
        for (int i = 0; i < n; ++i) { const float a = std::fabs (L[i]), b = std::fabs (R[i]); p = a > p ? a : p; p = b > p ? b : p; }
        return p;
    }
    static void free (SlotLoad* l) { if (l != nullptr) { delete l->unit; delete l; } }

    void adopt (int t, int s, SlotLoad* l)
    {
        auto& sl = slots[t][s];
        if (sl.prev != nullptr && ! sl.in.retire (sl.prev)) { /* ring full: leaked (UI collects every 5 ms) */ }   // [busfx]
        sl.prev = nullptr;
        if (sl.cur != nullptr)                                    // [busfx] a type change: fade the old one out (10 ms)
        {
            if (sl.cur->unit == nullptr && l->unit == nullptr) { if (! sl.in.retire (sl.cur)) { /* leaked */ } }   // NONE -> NONE
            else { sl.prev = sl.cur; sl.prevWet = sl.wet; sl.fade = 0.0f; }
        }
        sl.cur = l;
        for (auto** x : { &sl.spare, &sl.tail })                  // [locks] RING units of the old type
            if (*x != nullptr) { if (! sl.in.retire (*x)) { /* ring full: leaked */ } *x = nullptr; }
        for (int k = 0; k < kMaxParams; ++k) { sl.local[k] = l->values[k]; sl.lock[k] = kNoValue; sl.sentV[k] = kNoValue; sl.lmode[k] = 0; sl.glide[k] = 0; sl.mot[k] = kNoValue; }   // [motionrec] mot
        sl.liveMask = 0; sl.liveDirty = true;                     // [modvis] the new load's values at its first block
        sl.wet = sl.bypass.load() ? 0.0f : 1.0f;
        sl.idleSamples = 0;
        if (sl.duckSrcParam >= 0) --duckers;
        sl.duckSrcParam = -1;
        if (l->type != nullptr && ! std::strcmp (l->type->treeName, "FxType_Ducker"))
            for (int k = 0; k < l->type->numParams; ++k)
                if (l->type->params[k].treeKey != nullptr && ! std::strcmp (l->type->params[k].treeKey, "bType1")) sl.duckSrcParam = k;
        if (sl.duckSrcParam >= 0) ++duckers;
        awakeT[t] = true;                                         // [multicore]
    }

    // [locks] RING: the live Unit becomes the tail (keeps every value it has), the spare takes the live input; the
    // slot's RING locks end (other locks stay on the live Unit, which gets every value sent afresh). false = no spare.
    bool ringOut (Slot& sl)
    {
        if (sl.spare == nullptr || sl.cur == nullptr || sl.cur->unit == nullptr) return false;
        Unit* live = sl.cur->unit;
        sl.cur->unit = sl.spare->unit;                            // same type, reset, prepared
        sl.spare->unit = live;
        sl.tail = sl.spare; sl.spare = nullptr;
        sl.xf = 0.0f; sl.tailQuiet = 0; sl.tailAge = 0; sl.tailGain = 1.0f; sl.tailKill = false;
        for (int k = 0; k < kMaxParams; ++k)
        {
            sl.sentV[k] = kNoValue; sl.glide[k] = 0;
            if (sl.lmode[k] == seq::kModeRing) { sl.lock[k] = kNoValue; sl.lmode[k] = 0; }
        }
        ringOuts.fetch_add (1, std::memory_order_relaxed);
        return true;
    }
    // [locks] a lock ends: the knob's value returns, gliding from what was last sent (continuous params only)
    void endLock (Slot& sl, int k)
    {
        const int32_t from = sl.sentV[k] != kNoValue ? sl.lastBase[k] : sl.lock[k];
        sl.lock[k] = kNoValue; sl.lmode[k] = 0;
        startReturn (sl, k, from);
    }
    // [locks] the glide back to the knob from `from` (continuous params only); [motionrec] also when a motion lane ends
    void startReturn (Slot& sl, int k, int32_t from = kNoValue)
    {
        if (from == kNoValue) from = sl.lastBase[k];
        const TypeInfo* ty = sl.cur != nullptr ? sl.cur->type : nullptr;
        const bool cont = ty != nullptr && k < ty->numParams && ty->params[k].maxValue - ty->params[k].minValue > kGlideMinRange
                          && (ty->params[k].treeKey == nullptr || ! ty->params[k].treeKey[0]);
        if (cont && glideOn && sl.sentV[k] != kNoValue) { sl.glideFrom[k] = from; sl.glide[k] = kReturnSamples; }
        else sl.glide[k] = 0;
    }
    void applyParams (int t, int s, int n)
    {
        auto& sl = slots[t][s];
        const TypeInfo* ty = sl.cur->type;
        if (ty == nullptr) return;
        // the UI's atomic bases belong to the newest published load: use them once that load is the adopted one
        // (seq read before and after the base reads: a load() in between leaves the adopted values alone)
        const uint32_t seq0 = sl.publishedSeq.load();
        int32_t b[kMaxParams];
        for (int k = 0; k < ty->numParams && k < kMaxParams; ++k) b[k] = sl.base[k].load();
        const bool fresh = seq0 == sl.cur->seq && sl.publishedSeq.load() == seq0;
        int32_t off[kMaxParams] {}, abs_[kMaxParams];
        for (auto& a : abs_) a = kNoValue;
        for (const auto& m : mods[t])
            if (m.slot == s && m.k < ty->numParams)
            {
                if (m.absolute) abs_[m.k] = m.value; else off[m.k] += m.value;
            }
        uint32_t mask = 0;                                        // [modvis]
        for (int k = 0; k < ty->numParams && k < kMaxParams; ++k)
        {
            if (fresh) sl.local[k] = b[k];
            const auto& p = ty->params[k];
            int32_t base = sl.lock[k] != kNoValue ? sl.lock[k] : sl.mot[k] != kNoValue ? sl.mot[k] : sl.local[k];   // [motionrec] a lock wins on its note
            if (sl.glide[k] > 0)
            {   // [locks] return glide: linear from glideFrom to the knob, one value per call (per piece / block)
                sl.glide[k] = n >= sl.glide[k] ? 0 : sl.glide[k] - n;
                const float f = 1.0f - (float) sl.glide[k] / (float) kReturnSamples;
                base = (int32_t) std::lround ((float) sl.glideFrom[k] + (float) (base - sl.glideFrom[k]) * f);
            }
            sl.lastBase[k] = base;
            int32_t v = abs_[k] != kNoValue ? abs_[k] : base + off[k];
            v = v < p.minValue ? p.minValue : v > p.maxValue ? p.maxValue : v;
            if (v != sl.sentV[k]) { sl.sentV[k] = v; sl.cur->unit->setParam (k, v); sl.liveDirty = true; }
            const int32_t own = sl.local[k] < p.minValue ? p.minValue : sl.local[k] > p.maxValue ? p.maxValue : sl.local[k];
            if (v != own) mask |= 1u << k;                        // [modvis] not the knob's own value
        }
        if (mask != sl.liveMask) { sl.liveMask = mask; sl.liveDirty = true; }   // [modvis]
    }
};
}
