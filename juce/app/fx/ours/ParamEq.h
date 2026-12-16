// [fxapps] PARAMETRIC EQ (ours, one-file effect, uid 2): four bands, FREQUENCY / GAIN / Q each.
//   knobs 1-6 = band 1 (FREQ, GAIN, Q), band 2;  SHIFT = band 3, band 4.
//   Band types (fixed, our choice for simplicity): B1 = low shelf, B2 and B3 = bells, B4 = high shelf (Q on a shelf
//   = its slope: 0.7 = no overshoot, higher = a resonant bump at the corner, limited to Q 2.0 on the shelves).
//   FREQUENCY 0..1000 = 20 Hz * 1000^(v/1000) (stock 2BAND EQ's scale), GAIN -150..150 = +-15.0 dB, Q 1..100 = 0.1..10.
// Flat by default (all gains 0 dB: bands skipped, bit-exact pass-through). Stereo-linked, coefficients glide per
// 16-sample sub-block, denormal-flushed, idle early-out. Tree: "Sp16ParamEq" (bands 1-2 in the six pairs, 3-4 in
// sp16Params); stock 1.60 shows NONE and passes audio through.
#pragma once
#include <cstdio>
#include "../FxDef.h"
#include "../FxDsp.h"
#include "../IconShapes.h"
#include "../Response.h"     // [fxvis]

namespace fx { namespace ours { namespace parEq {

constexpr int kBands = 4, kParams = 12;
inline double freqHz (int v) { return 20.0 * std::pow (1000.0, v / 1000.0); }

class Unit final : public fx::Unit
{
public:
    void prepare (double sampleRate, int) override { fs = sampleRate; reset(); }
    void reset() override
    {
        for (int b = 0; b < kBands; ++b)
        {
            bq[b].clear(); bq[b].on = false;
            lf[b].snap (targetLf (b)); db[b].snap (targetDb (b)); q[b].snap (targetQ (b));
            design (b);
        }
    }
    void setParam (int k, int value) override
    {
        if (k < 0 || k >= kParams || v[k] == value) return;
        v[k] = value;
        const int b = k / 3;
        switch (k % 3)
        {
            case 0: lf[b].target = targetLf (b); break;
            case 1: db[b].target = targetDb (b); break;
            default: q[b].target = targetQ (b); break;
        }
    }
    void process (float* L, float* R, int n) override
    {
        if (dsp::silent (L, R, n) && idleTail()) return;
        for (int s = 0; s < n; s += dsp::kSub)
        {
            const int m = n - s < dsp::kSub ? n - s : dsp::kSub;
            for (int b = 0; b < kBands; ++b)
            {
                bool c = lf[b].step(); c |= db[b].step(); c |= q[b].step();
                if (c) design (b);
                if (bq[b].on) bq[b].process (L + s, R + s, m);
            }
        }
    }
    const dsp::Svf& band (int b) const { return bq[b]; }             // tests

private:
    double fs = 44100.0;
    int v[kParams] { 233, 0, 7, 466, 0, 10, 667, 0, 10, 867, 0, 7 };    // 100 Hz, 500 Hz, 2 kHz, 8 kHz; Q 0.7 / 1.0
    dsp::Svf bq[kBands];
    dsp::Glide lf[kBands], db[kBands], q[kBands];

    float targetLf (int b) const { return (float) std::log2 (freqHz (v[b * 3])); }
    float targetDb (int b) const { return v[b * 3 + 1] * 0.1f; }
    float targetQ (int b) const { return (v[b * 3 + 2] < 1 ? 1 : v[b * 3 + 2]) * 0.1f; }
    void design (int b)
    {
        static const dsp::Svf::Shape sh[kBands] = { dsp::Svf::LowShelf, dsp::Svf::Bell, dsp::Svf::Bell, dsp::Svf::HighShelf };
        const bool on = db[b].cur != 0.0f;
        const double qq = sh[b] == dsp::Svf::Bell ? q[b].cur : std::fmin (q[b].cur, 2.0f);   // shelf slope: Q 2 max
        if (on) bq[b].design (sh[b], fs, std::exp2 ((double) lf[b].cur), qq, db[b].cur);
        if (on != bq[b].on) bq[b].clear();
        bq[b].on = on;
    }
    bool idleTail()
    {
        float m = 0;
        for (auto& b : bq) if (b.on) m = std::fmax (m, b.stateMax());
        if (m > 1.0e-9f) return false;
        for (int b = 0; b < kBands; ++b)
        {
            bq[b].clear();
            const bool moved = lf[b].moving() || db[b].moving() || q[b].moving();
            lf[b].snap (lf[b].target); db[b].snap (db[b].target); q[b].snap (q[b].target);
            if (moved) design (b);
        }
        return true;
    }
};

inline void format (char* o, int k, int val, const int*, double)
{
    switch (k % 3)
    {
        case 0: { const double f = freqHz (val);
                  if (f >= 1000.0) std::snprintf (o, 16, "%.1fkHz", f / 1000.0); else std::snprintf (o, 16, "%dHz", (int) std::lround (f)); break; }
        case 1: if (val == 0) std::snprintf (o, 16, "0.0dB"); else std::snprintf (o, 16, "%+.1fdB", val * 0.1); break;
        default: std::snprintf (o, 16, "%.1f", val * 0.1); break;
    }
}

// [fxvis] FX page picture: the four bands as Unit::design builds them (flat bands skipped, shelf Q limited to 2)
inline bool response (const int* v, const float* hz, float* db, int n)
{
    static const dsp::Svf::Shape sh[kBands] = { dsp::Svf::LowShelf, dsp::Svf::Bell, dsp::Svf::Bell, dsp::Svf::HighShelf };
    dsp::Svf b[kBands];
    for (int k = 0; k < kBands; ++k)
    {
        if (v[k * 3 + 1] == 0) continue;
        const double q = (v[k * 3 + 2] < 1 ? 1 : v[k * 3 + 2]) * 0.1;
        b[k].design (sh[k], resp::kFs, freqHz (v[k * 3]), sh[k] == dsp::Svf::Bell ? q : std::fmin (q, 2.0), v[k * 3 + 1] * 0.1);
        b[k].on = true;
    }
    for (int i = 0; i < n; ++i)
    {
        resp::C h = 1.0;
        for (auto& s : b) h *= resp::svf (s, hz[i]);
        db[i] = resp::db (h);
    }
    return true;
}

// icon [uipolish]: the 0 dB bar with a filled boost bell (light) and a filled cut bell (dark), inside stock's icon box
inline int icon (float x, float y)
{
    using namespace fx::icon;
    if (box (x, y, 8.0f, 27.0f, 49.0f, 30.0f)) return 1;                 // 0 dB
    if (x >= 8.0f && x <= 30.0f && y < 27.0f && y >= 28.5f - 17.5f * std::exp (-(x - 19.0f) * (x - 19.0f) / 20.0f)) return 1;
    if (x >= 28.0f && x <= 49.0f && y > 30.0f && y <= 28.5f + 17.5f * std::exp (-(x - 38.5f) * (x - 38.5f) / 20.0f)) return 2;
    return 0;
}

inline const TypeInfo& type()
{
    static const TypeInfo t { "Sp16ParamEq", "PARAM EQ", kParams, {   // [uipolish] A22: one name (tile, page, rows)
        { "B1 FREQUENCY", 0, 1000, 233, "" }, { "B1 GAIN", -150, 150, 0, "" }, { "B1 Q", 1, 100, 7, "" },
        { "B2 FREQUENCY", 0, 1000, 466, "" }, { "B2 GAIN", -150, 150, 0, "" }, { "B2 Q", 1, 100, 10, "" },
        { "B3 FREQUENCY", 0, 1000, 667, "" }, { "B3 GAIN", -150, 150, 0, "" }, { "B3 Q", 1, 100, 10, "" },
        { "B4 FREQUENCY", 0, 1000, 867, "" }, { "B4 GAIN", -150, 150, 0, "" }, { "B4 Q", 1, 100, 7, "" } },
        [] () -> fx::Unit* { return new Unit(); } };
    return t;
}

inline const Def& def()
{
    static const Def d = []
    {
        Def x;
        x.type = &type();
        x.uid = 2;                                      // NEVER change: LFO ids 436..471 (fx/FxDef.h)
        x.abbr = "PEq";
        // [uipolish] A22: tile = page = row name "PARAM EQ" (displayName; "PARAMETRIC EQ" does not fit the 125 px tile)
        const char* pa[kParams] = { "1Fq", "1Gn", "1Q", "2Fq", "2Gn", "2Q", "3Fq", "3Gn", "3Q", "4Fq", "4Gn", "4Q" };
        for (int k = 0; k < kParams; ++k) x.pabbr[k] = pa[k];
        x.icon = icon;
        x.format = format;
        x.response = response;                          // [fxvis]
        return x;
    }();
    return d;
}
}}}

SP16_REGISTER_FX (ParamEq, fx::ours::parEq::def());
