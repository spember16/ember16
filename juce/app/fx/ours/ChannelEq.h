// [fxapps] CHANNEL EQ (ours, one-file effect, uid 1): a console channel strip EQ.
//   knobs 1-6:  LO CUT (OFF, 20..600 Hz, 12 dB/oct) | LOW GAIN (shelf, +-15 dB) | MID FREQ (100 Hz..10 kHz) |
//               MID GAIN (bell, +-15 dB) | HI GAIN (shelf, +-15 dB) | OUTPUT GAIN (+-15 dB)
//   SHIFT:      HI CUT (1..20 kHz, OFF, 12 dB/oct) | LO FREQ (25..400 Hz) | MID Q (0.1..10) | HI FREQ (1..16 kHz)
// Flat by default (every gain 0 dB, cuts OFF): all bands are skipped = bit-exact pass-through. Stereo-linked (one
// coefficient set), coefficients glide per 16-sample sub-block (no zipper), denormal-flushed, idle early-out.
// Tree: InsertFxN effectType "Sp16ChannelEq", knobs 1-6 in the six [name, double] pairs, SHIFT layer in sp16Params.
// Stock 1.60 does not know the name: it shows NONE and passes audio through.
#pragma once
#include <cstdio>
#include "../FxDef.h"
#include "../FxDsp.h"
#include "../IconShapes.h"
#include "../Response.h"     // [fxvis]

namespace fx { namespace ours { namespace chanEq {

enum { LoCut, LowGain, MidFreq, MidGain, HiGain, Output, HiCut, LoFreq, MidQ, HiFreq, kParams };

inline double loCutHz (int v)  { return 20.0 * std::pow (30.0, (v - 1) / 99.0); }   // v 1..100 (0 = OFF)
inline double hiCutHz (int v)  { return 1000.0 * std::pow (20.0, v / 99.0); }       // v 0..99 (100 = OFF)
inline double midHz (int v)    { return 100.0 * std::pow (100.0, v / 100.0); }
inline double loHz (int v)     { return 25.0 * std::pow (16.0, v / 100.0); }
inline double hiHz (int v)     { return 1000.0 * std::pow (16.0, v / 100.0); }
inline double midQ (int v)     { return 0.1 * std::pow (100.0, v / 100.0); }

class Unit final : public fx::Unit
{
public:
    void prepare (double sampleRate, int) override { fs = sampleRate; reset(); }
    void reset() override
    {
        for (auto& b : band) { b.clear(); b.on = false; }
        for (int k = 0; k < 3; ++k) gainDb[k].snap (targetDb (k));
        for (int k = 0; k < 3; ++k) logF[k].snap (targetLogF (k));
        cutF[0].snap (loCutLog()); cutF[1].snap (hiCutLog());
        q.snap ((float) midQ (v[MidQ]));
        out.snap (dsp::dbToGain (v[Output] * 0.1f));
        if (v[Output] == 0) out.snap (1.0f);
        design();
    }
    void setParam (int k, int value) override
    {
        if (k < 0 || k >= kParams || v[k] == value) return;
        v[k] = value;
        if (k == LowGain || k == MidGain || k == HiGain) gainDb[k == LowGain ? 0 : k == MidGain ? 1 : 2].target = targetDb (k == LowGain ? 0 : k == MidGain ? 1 : 2);
        else if (k == MidFreq || k == LoFreq || k == HiFreq) logF[k == LoFreq ? 0 : k == MidFreq ? 1 : 2].target = targetLogF (k == LoFreq ? 0 : k == MidFreq ? 1 : 2);
        else if (k == MidQ) q.target = (float) midQ (value);
        else if (k == Output) out.target = value == 0 ? 1.0f : dsp::dbToGain (value * 0.1f);
        else if (k == LoCut) cutF[0].target = loCutLog();               // OFF <-> on switches at once, frequency glides
        else if (k == HiCut) cutF[1].target = hiCutLog();
    }
    void process (float* L, float* R, int n) override
    {
        if (dsp::silent (L, R, n) && idleTail()) return;                // idle: zeros in, zeros out
        for (int s = 0; s < n; s += dsp::kSub)
        {
            const int m = n - s < dsp::kSub ? n - s : dsp::kSub;
            bool changed = false;
            for (auto& g : gainDb) changed |= g.step();
            for (auto& f : logF) changed |= f.step();
            changed |= q.step();
            for (auto& f : cutF) changed |= f.step();
            if (changed || cutsOn[0] != (v[LoCut] > 0) || cutsOn[1] != (v[HiCut] < 100)) design();
            for (auto& b : band) if (b.on) b.process (L + s, R + s, m);
        }
        out.apply (L, R, n);
    }
    const dsp::Svf& stage (int i) const { return band[i]; }          // tests: 0 LO CUT, 1 LOW, 2 MID, 3 HIGH, 4 HI CUT

private:
    double fs = 44100.0;
    int v[kParams] { 0, 0, 50, 0, 0, 0, 100, 50, 50, 75 };
    dsp::Svf band[5];                                                 // LO CUT, LOW shelf, MID bell, HIGH shelf, HI CUT
    dsp::Glide gainDb[3], logF[3], q, cutF[2];                           // gains: LOW MID HIGH; freqs (log2 Hz): LOW MID HIGH, cuts
    bool cutsOn[2] { false, false };
    dsp::GainRamp out;

    float targetDb (int b) const { return (b == 0 ? v[LowGain] : b == 1 ? v[MidGain] : v[HiGain]) * 0.1f; }
    float targetLogF (int b) const { return (float) std::log2 (b == 0 ? loHz (v[LoFreq]) : b == 1 ? midHz (v[MidFreq]) : hiHz (v[HiFreq])); }

    float loCutLog() const { return (float) std::log2 (loCutHz (v[LoCut] > 0 ? v[LoCut] : 1)); }
    float hiCutLog() const { return (float) std::log2 (hiCutHz (v[HiCut] < 100 ? v[HiCut] : 99)); }
    void designCuts()
    {
        const bool lo = v[LoCut] > 0, hi = v[HiCut] < 100;
        if (lo) band[0].design (dsp::Svf::HighPass, fs, std::exp2 ((double) cutF[0].cur), 0.7071, 0.0);
        if (hi) band[4].design (dsp::Svf::LowPass, fs, std::exp2 ((double) cutF[1].cur), 0.7071, 0.0);
        if (lo != band[0].on) band[0].clear();
        if (hi != band[4].on) band[4].clear();
        band[0].on = cutsOn[0] = lo; band[4].on = cutsOn[1] = hi;
    }
    void design()
    {
        designCuts();
        static const dsp::Svf::Shape sh[3] = { dsp::Svf::LowShelf, dsp::Svf::Bell, dsp::Svf::HighShelf };
        for (int b = 0; b < 3; ++b)
        {
            auto& bq = band[b + 1];
            const bool on = gainDb[b].cur != 0.0f;                       // exactly 0 dB = skipped (bit exact)
            if (on) bq.design (sh[b], fs, std::exp2 ((double) logF[b].cur), b == 1 ? (double) q.cur : 0.7071, gainDb[b].cur);
            if (on != bq.on) bq.clear();
            bq.on = on;
        }
    }
    bool idleTail()
    {
        float m = 0;
        for (auto& b : band) if (b.on) m = std::fmax (m, b.stateMax());
        if (m > 1.0e-9f) return false;
        for (auto& b : band) b.clear();
        bool moved = false;                                              // nothing sounds: settle the glides now
        for (auto& g : gainDb) { moved |= g.moving(); g.snap (g.target); }
        for (auto& f : logF) { moved |= f.moving(); f.snap (f.target); }
        moved |= q.moving(); q.snap (q.target);
        for (auto& f : cutF) { moved |= f.moving(); f.snap (f.target); }
        out.snap (out.target);
        if (moved) design();
        return true;
    }
};

inline void format (char* o, int k, int val, const int*, double)
{
    auto hz = [o] (double f) { if (f >= 1000.0) std::snprintf (o, 16, "%.1fkHz", f / 1000.0); else std::snprintf (o, 16, "%dHz", (int) std::lround (f)); };
    switch (k)
    {
        case LoCut:  if (val <= 0) std::snprintf (o, 16, "OFF"); else hz (loCutHz (val)); break;
        case HiCut:  if (val >= 100) std::snprintf (o, 16, "OFF"); else hz (hiCutHz (val)); break;
        case MidFreq: hz (midHz (val)); break;
        case LoFreq: hz (loHz (val)); break;
        case HiFreq: hz (hiHz (val)); break;
        case MidQ:   std::snprintf (o, 16, "%.2f", midQ (val)); break;
        default:     std::snprintf (o, 16, "%+.1fdB", val * 0.1); if (val == 0) std::snprintf (o, 16, "0.0dB"); break;
    }
}

// icon [uipolish]: the filled response of a channel strip (low cut, mid bump, high shelf) cut into its three bands
// (dark gaps), inside stock's 42 x 37 icon box
inline int icon (float x, float y)
{
    using namespace fx::icon;
    auto top = [] (float a)
    {
        const float lc = a < 17.0f ? (17.0f - a) * 1.9f : 0.0f;          // low cut slope
        const float bump = 17.0f * std::exp (-(a - 28.5f) * (a - 28.5f) / 36.0f);
        const float shelf = 9.0f / (1.0f + std::exp (-(a - 42.0f) * 0.7f));
        return std::fmax (kBoxY0 + 1.0f, 29.0f + lc - bump - shelf);
    };
    if (! under (x, y, 8.0f, 49.0f, 45.0f, top)) return 0;
    if ((x > 20.5f && x < 22.5f) || (x > 34.5f && x < 36.5f)) return 2; // band edges
    return 1;
}

// [fxvis] FX page picture: the settled response of the five stages + OUTPUT GAIN, designed as Unit::design does
inline bool response (const int* v, const float* hz, float* db, int n)
{
    const double fs = resp::kFs;
    dsp::Svf b[5];
    if (v[LoCut] > 0) { b[0].design (dsp::Svf::HighPass, fs, loCutHz (v[LoCut]), 0.7071, 0.0); b[0].on = true; }
    if (v[HiCut] < 100) { b[4].design (dsp::Svf::LowPass, fs, hiCutHz (v[HiCut]), 0.7071, 0.0); b[4].on = true; }
    static const dsp::Svf::Shape sh[3] = { dsp::Svf::LowShelf, dsp::Svf::Bell, dsp::Svf::HighShelf };
    const int gk[3] = { LowGain, MidGain, HiGain };
    const double f[3] = { loHz (v[LoFreq]), midHz (v[MidFreq]), hiHz (v[HiFreq]) };
    for (int i = 0; i < 3; ++i)
        if (v[gk[i]] != 0) { b[i + 1].design (sh[i], fs, f[i], i == 1 ? midQ (v[MidQ]) : 0.7071, v[gk[i]] * 0.1); b[i + 1].on = true; }
    const float out = (float) (v[Output] * 0.1);
    for (int i = 0; i < n; ++i)
    {
        resp::C h = 1.0;
        for (auto& s : b) h *= resp::svf (s, hz[i], fs);
        db[i] = resp::db (h) + out;
    }
    return true;
}

inline const TypeInfo& type()
{
    static const TypeInfo t { "Sp16ChannelEq", "CHANNEL EQ", kParams, {
        { "LO CUT", 0, 100, 0, "" }, { "LOW GAIN", -150, 150, 0, "" }, { "MID FREQ", 0, 100, 50, "" },
        { "MID GAIN", -150, 150, 0, "" }, { "HI GAIN", -150, 150, 0, "" }, { "OUTPUT GAIN", -150, 150, 0, "" },
        { "HI CUT", 0, 100, 100, "" }, { "LO FREQ", 0, 100, 50, "" }, { "MID Q", 0, 100, 50, "" },
        { "HI FREQ", 0, 100, 75, "" } }, [] () -> fx::Unit* { return new Unit(); } };
    return t;
}

inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.type = &type();
        x.uid = 1;                                      // NEVER change: LFO ids 400..435 (fx/FxDef.h)
        x.abbr = "CEq";
        const char* pa[kParams] = { "LCt", "Lo", "MFq", "Mid", "Hi", "Out", "HCt", "LFq", "MQ", "HFq" };
        for (int k = 0; k < kParams; ++k) x.pabbr[k] = pa[k];
        x.icon = icon;
        x.format = format;
        x.response = response;                          // [fxvis]
        return x;
    }();
    return d;
}
}}}

SP16_REGISTER_FX (ChannelEq, fx::ours::chanEq::def());
