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

namespace fx
{
constexpr int kMaxParams = 12;

struct ParamInfo
{
    const char* name;        // dock label text as stock shows it (e.g. "TIME"), "" = unused
    int minValue, maxValue;  // stored integer range
    int defaultValue;
    const char* treeKey;     // attribute name in the project tree's insert FX node, "" if positional
};

class Unit
{
public:
    virtual ~Unit() = default;
    virtual void prepare (double sampleRate, int maxBlock) = 0;   // loader thread, before first process()
    virtual void reset() = 0;                                     // clear tails (audio thread allowed)
    virtual void setParam (int index, int value) = 0;             // audio thread
    virtual void setTempo (double bpm) { (void) bpm; }            // audio thread, every block (synced effects)
    virtual void process (float* left, float* right, int frames) = 0;   // in place, audio thread
    // [fxstock2] level meters (COMPRESSOR's IN / GR / OUT): peaks of the last process() call, linear (in / out per
    // channel) and the gain reduction in dB (<= 0). Audio thread, right after process(); false = the effect has none.
    virtual bool meters (float* inLR, float& grDb, float* outLR) { (void) inLR; (void) grDb; (void) outLR; return false; }
    // [unitfix3] LFO effects (TREMOLO / AUTO PAN): the LFO phase 0..1 after the last process() (audio thread); false = none
    virtual bool lfoPhase (float& phase) { (void) phase; return false; }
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
