// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// One insert effect instance (Wave 2 contract between the FX framework and the effect DSP code).
// Plain C++ (no JUCE) so every effect can be tested on the Mac.
//
// Threads: the UI/loader thread constructs a Unit (may allocate) and calls prepare(); the audio thread then only calls
// process() / setParam() / setTempo() / reset() - these must not allocate, lock, log or touch a juce::ValueTree.
// Parameters: up to 12 per effect: index 0..5 = knobs 1-6, 6..11 = the same knobs with SHIFT held (user rule:
// one page, six knobs, SHIFT exposes more). Values are the stock stored integers (whatever range stock keeps in
// the project tree for that parameter); each effect maps them to its DSP values. Step locks / LFO / ENV / aftertouch
// modulation arrive as the same integer domain through setParam (the framework handles bases + offsets).
#pragma once
#include <cstdint>
#include "../engines/e16_effect.h"    // [rings-fx] e16_fx_key, e16_fx_monitor (plain C)

namespace fx
{
constexpr int kMaxParams = 12;
struct EchoList;

struct ParamInfo
{
    const char* name;        // dock label text as stock shows it (e.g. "TIME"), "" = unused
    int minValue, maxValue;  // stored integer range
    int defaultValue;
    const char* treeKey;     // attribute name in the project tree's insert FX node, "" if positional
    const EchoList* times = nullptr;   // [echotimes] SYNC steps through this list (DELAY / SEND DELAY TIME, fx/EchoTimes.h)
    int pickValue = kNoPick;           // [fix163] what a freshly PICKED effect starts at (pickOf); unset = defaultValue
    static constexpr int kNoPick = -0x7fffffff;
};
// [fix163] the value SELECT FX writes for an effect picked for the first time. defaultValue stays what a value that is
// not in the project reads as, so changing a pick value never changes a saved song.
inline int pickOf (const ParamInfo& p) { return p.pickValue != ParamInfo::kNoPick ? p.pickValue : p.defaultValue; }

// [lofidust] a value of ours on a STOCK effect: its treeKey is one of our side properties ("sp16x..." on the effect's node:
// unknown to stock, brought back by the re-save sidecar), a plain integer, written only while it is not the default. A
// continuous knob, unlike stock's keyed switches (bSync / bType1 / bType2).
inline bool ownKey (const ParamInfo& p)
{
    const char* k = p.treeKey;
    return k != nullptr && k[0] == 's' && k[1] == 'p' && k[2] == '1' && k[3] == '6' && k[4] == 'x';
}

// an amount whose 0 means off (LO-FI's DUST / NOISE): modulation does not switch it on
inline bool offAtZero (const ParamInfo& p) { return p.defaultValue == p.minValue && ownKey (p); }

class Unit
{
public:
    virtual ~Unit() = default;
    virtual void prepare (double sampleRate, int maxBlock) = 0;   // loader thread, before first process()
    virtual void reset() = 0;                                     // clear tails (audio thread allowed)
    // [stopkill] ALL SOUND OFF: reset() in steps of about 64 KB of clearing each (step = 0, 1, 2 ... one or more per
    // block, audio thread); true = that was the last one and the unit is as after reset(). A unit with big lines
    // overrides it so no block clears megabytes; the default is one reset().
    virtual bool resetStep (int step) { (void) step; reset(); return true; }
    virtual void setParam (int index, int value) = 0;             // audio thread
    virtual void setTempo (double bpm) { (void) bpm; }            // audio thread, every block (synced effects)
    virtual void process (float* left, float* right, int frames) = 0;   // in place, audio thread
    // [fxstock2] level meters (COMPRESSOR's IN / GR / OUT): peaks of the last process() call, linear (in / out per
    // channel) and the gain reduction in dB (<= 0). Audio thread, right after process(); false = the effect has none.
    virtual bool meters (float* inLR, float& grDb, float* outLR) { (void) inLR; (void) grDb; (void) outLR; return false; }
    // [unitfix3] LFO effects (TREMOLO / AUTO PAN): the LFO phase 0..1 after the last process() (audio thread); false = none
    virtual bool lfoPhase (float& phase) { (void) phase; return false; }
    // [lofidust] units that make sound of their own (LO-FI's DUST). generators(): bit per param that is such an
    // amount (0 = off). setRunning: the transport plays (audio thread, every block): it then sounds without input too;
    // stopped it follows the input. setSeed: before prepare()
    // (loader thread), one per slot, so two slots never make the same noise.
    virtual uint32_t generators() const { return 0; }
    virtual void setRunning (bool on) { (void) on; }
    virtual void setSeed (uint32_t seed) { (void) seed; }
    // [rings-fx] a unit that plays notes: GLOBAL KEY (audio thread, before every process() of a unit with followsKey), and
    // what its own picture shows (audio thread, after process(), only while its page is on the screen); false = nothing
    virtual bool followsKey() const { return false; }
    virtual void setKey (const e16_fx_key& key) { (void) key; }
    virtual bool monitor (e16_fx_monitor& out) { (void) out; return false; }
};

struct TypeInfo
{
    const char* treeName;    // stock effectType string, e.g. "FxType_InsertDelay"
    const char* displayName; // e.g. "DELAY"
    int numParams;
    ParamInfo params[kMaxParams];
    Unit* (*create)();       // new instance (loader thread)
};

// Registry: each effect's .h adds itself via a TypeInfo in fx/Registry.h (framework agent owns Registry.h).
}
