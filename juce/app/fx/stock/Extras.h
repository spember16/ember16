// [fxstock] NOT STOCK. RING MOD, TREMOLO, AUTO PAN, AUTO WAH, LIMITER: stock 1.60 has only their names / tile
// pictures (p1315..p1318, p1326, p2105..p2108, p2116) and, for LIMITER, the master soft-limiter view
// there is no stock DSP or stored parameter set to match. These are our own small designs; parameters are ours.
// Tree names: the Track Menu table's strings ("RingMod", "Tremolo", "AutoPan", "AutoWah") and stock's "FxType_Limiter".
#pragma once
#include "StockDsp.h"

namespace fx::stock
{
inline const float kLfoSync[8] = { 0.25f, 0.5f, 1, 2, 4, 8, 16, 32 };   // beats per cycle (ours)

// rate knob shared by our LFO effects: free 0.05..20 Hz (log, 0..100), sync 8 note values
inline float lfoHz (bool sync, float n, double bpm) { return sync ? (float) (bpm / 60.0) / syncBeats ({ kLfoSync, 8 }, n) : 0.05f * std::pow (400.0f, n); }

// ---- RING MOD: carrier sine FREQUENCY (20 Hz .. 5 kHz log), optional LFO wobble of the carrier, MIX crossfade
class RingModUnit : public StockUnit
{
public:
    explicit RingModUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double s, int mb) override { sr = s; maxBlock = mb; reset(); }
    void reset() override { ph = lph = 0; dirty = true; }
    void process (float* l, float* r, int n) override
    {
        if (dirty) { dirty = false; f0 = 20.0f * std::pow (250.0f, norm[0]); lInc = lfoHz (raw[6] != 0, norm[2], bpm) / (float) sr; wob = norm[1]; }
        const bool z = allZero (l, r, n);                                   // [opt] exact: 0 in = 0 out, oscillators only
        if (z) FX_OPT_IDLE();
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            lph += lInc * m; lph -= std::floor (lph);
            const float inc = f0 * std::pow (2.0f, wob * 2.0f * sinCycle (lph)) / (float) sr;   // +-2 octaves wobble
            if (z) { for (int i = 0; i < m; ++i) { ph += inc; if (ph >= 1) ph -= 1; } mix.set (norm[5]); mix.end(); continue; }
            mix.set (norm[5]); mix.begin (m);
            for (int i = s; i < s + m; ++i)
            {
                const float c = sinCycle (ph), w = mix.next(); ph += inc; if (ph >= 1) ph -= 1;
                l[i] = l[i] * (1 - w) + w * l[i] * c; r[i] = r[i] * (1 - w) + w * r[i] * c;
            }
            mix.end();
        }
    }
private:
    float ph = 0, lph = 0, f0 = 440, lInc = 0, wob = 0; Ramp mix;
};

// ---- TREMOLO / AUTO PAN: one LFO (sine -> square by SHAPE), gain or pan, stereo phase for tremolo
// [unitfix3] the TREMOLO / AUTO PAN wave (sine morphing to square by SHAPE) and the gains it gives, shared with the FX
// page's picture (fx/FxPageModel.h fillLfo)
inline float lfoWave (float p, float shape) { const float v = sinCycle (p); const float sq = v >= 0 ? 1.0f : -1.0f; return v + (sq - v) * shape; }
class LfoGainUnit : public StockUnit
{
public:
    LfoGainUnit (const TypeInfo& t, bool pan) : StockUnit (t), isPan (pan) {}
    void prepare (double s, int mb) override { sr = s; maxBlock = mb; reset(); }
    void reset() override { ph = 0; gL.snap (1); gR.snap (1); dirty = true; }
    void process (float* l, float* r, int n) override
    {
        if (dirty) { dirty = false; inc = lfoHz (raw[6] != 0, norm[0], bpm) / (float) sr; }
        const float depth = norm[1], shape = norm[2], spread = isPan ? 0.5f : norm[3] * 0.5f;
        const bool z = allZero (l, r, n);
        if (z) FX_OPT_IDLE();
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            ph += inc * m; ph -= std::floor (ph);
            auto wave = [shape] (float p) { return lfoWave (p, shape); };
            const float a = wave (ph), b = isPan ? -a : wave (ph + spread);
            // [unitfix3] clamped: sinCycle overshoots 1 by a hair at the peak, and sqrt of the tiny negative gave a NaN
            // every half cycle at DEPTH 100 (the engine's NaN guard then zeroed the track's piece and reset its FX)
            if (isPan) { gL.set (std::sqrt (std::max (0.0f, 0.5f * (1 - depth * a)))); gR.set (std::sqrt (std::max (0.0f, 0.5f * (1 - depth * b)))); }
            else { gL.set (1 - depth * 0.5f * (1 + a)); gR.set (1 - depth * 0.5f * (1 + b)); }
            if (z) { gL.end(); gR.end(); continue; }                        // [opt] exact: 0 x gain = 0
            gL.begin (m); gR.begin (m);
            const float k = isPan ? 1.41421356f : 1.0f;
            for (int i = s; i < s + m; ++i) { l[i] *= gL.next() * k; r[i] *= gR.next() * k; }
            gL.end(); gR.end();
        }
    }
    bool lfoPhase (float& p) override { p = ph; return true; }            // [unitfix3] page animation
private:
    bool isPan; float ph = 0, inc = 0; Ramp gL, gR;
};

// ---- AUTO WAH: envelope follower sweeping a resonant band-pass (state-variable), MIX crossfade
class AutoWahUnit : public StockUnit
{
public:
    explicit AutoWahUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double s, int mb) override { sr = s; maxBlock = mb; reset(); }
    void reset() override { env = 0; b1l = b2l = b1r = b2r = 0; quiet = false; }
    void process (float* l, float* r, int n) override
    {
        const float sens = dbToGain (norm[0] * 36.0f), fLo = 100.0f * std::pow (10.0f, norm[1]), range = norm[2] * 5.0f;   // octaves
        const float q = 0.7f + 9.3f * norm[3], damp = 1.0f / q, w = norm[5];
        const float atk = 1 - std::exp (-1 / (0.003f * (float) sr)), rel = 1 - std::exp (-1 / (0.15f * (float) sr));
        const bool z = allZero (l, r, n);                                   // [opt] idle early-out (StockDsp.h)
        const bool skip = quiet && z;
        if (skip) FX_OPT_IDLE();
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            float pk = 0; for (int i = s; i < s + m; ++i) pk = std::max (pk, std::max (std::fabs (l[i]), std::fabs (r[i])));
            env += (pk > env ? atk : rel) * (float) m * (pk - env); env = clampf (env, 0, 4);
            if (skip) continue;                                             // the envelope follower keeps falling
            const float f = std::min (fLo * std::pow (2.0f, range * clampf (env * sens, 0, 1)), (float) sr * 0.24f);
            const float g = 2.0f * std::sin (kPi * f / (float) sr);
            for (int i = s; i < s + m; ++i)
            {   // Chamberlin SVF, band output
                const float xl = l[i], xr = r[i];
                const float hl = xl - b2l - damp * b1l; b1l += g * hl + kAntiDenormal; b2l += g * b1l;
                const float hr = xr - b2r - damp * b1r; b1r += g * hr + kAntiDenormal; b2r += g * b1r;
                l[i] = xl * (1 - w) + w * b1l; r[i] = xr * (1 - w) + w * b1r;
            }
        }
        if (! skip) quiet = z && std::max (absMax (b1l, b2l), absMax (b1r, b2r)) < kQuietState;
    }
private:
    float env = 0, b1l = 0, b2l = 0, b1r = 0, b2r = 0;
    bool quiet = false;
};

// ---- LIMITER: stereo-linked peak limiter with 1.5 ms look-ahead (brick-wall at CEILING), release, input GAIN
class LimiterUnit : public StockUnit
{
public:
    explicit LimiterUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double s, int mb) override { sr = s; maxBlock = mb; la = std::max (1, (int) (sr * 0.0015)); line.allocate (la + 4); reset(); }
    void reset() override { line.clear(); g = 1; hold = 0; holdGain = 1; zeroRun = 0; }
    void process (float* l, float* r, int n) override
    {
        const float in = dbToGain ((float) raw[0]), ceil = dbToGain ((float) raw[1] * 0.1f);
        const float rel = std::exp (-1.0f / ((float) raw[2] * 0.001f * (float) sr));
        // [opt] exact idle: after more than the look-ahead of zero input, no hold, holdGain 1 and a gain the release step
        // leaves where it is (1, or the float just below it that the step can no longer move), every sample reads a
        // zero the line already holds: output exactly 0, nothing moves (checked with this block's RELEASE)
        const bool z = allZero (l, r, n);
        if (z && zeroRun > la && hold == 0 && holdGain == 1.0f && ! (holdGain < g) && release (g, holdGain, rel) == g)
        { mIn[0] = mIn[1] = mOut[0] = mOut[1] = 0.0f; grDb = 0.0f; FX_OPT_IDLE(); return; }
        float pi0 = 0, pi1 = 0, po0 = 0, po1 = 0, gmin = 1.0f;          // [unitfix3] meters (IN before GAIN, GR, OUT)
        const float atkStep = 1.0f / (float) la;
        for (int i = 0; i < n; ++i)
        {
            const float xl = l[i] * in, xr = r[i] * in, pk = std::max (std::fabs (xl), std::fabs (xr));
            const float need = pk > ceil ? ceil / pk : 1.0f;
            if (need < holdGain) { holdGain = need; hold = la; }      // new peak: hold its gain while it crosses the delay
            else if (hold > 0) --hold;
            else holdGain = need;
            // fall: reach the held gain before the peak leaves the look-ahead; rise: exponential release
            if (holdGain < g) g -= std::max ((g - holdGain) / (float) std::max (1, hold), atkStep * (g - holdGain));
            else g = release (g, holdGain, rel);
            line.push (xl, xr);
            const float dl = line.bufL[(line.w - 1 - la) & line.mask], dr = line.bufR[(line.w - 1 - la) & line.mask];
            pi0 = std::max (pi0, std::fabs (l[i])); pi1 = std::max (pi1, std::fabs (r[i]));
            l[i] = clampf (dl * g, -ceil, ceil); r[i] = clampf (dr * g, -ceil, ceil);
            po0 = std::max (po0, std::fabs (l[i])); po1 = std::max (po1, std::fabs (r[i])); gmin = std::min (gmin, g);
        }
        mIn[0] = pi0; mIn[1] = pi1; mOut[0] = po0; mOut[1] = po1;
        grDb = gmin < 1.0f ? 20.0f * std::log10 (std::max (gmin, 1.0e-6f)) : 0.0f;
        if (z) zeroRun = std::min (zeroRun + n, 1 << 30); else zeroRun = 0;
    }
    bool meters (float* inLR, float& gr, float* outLR) override       // [unitfix3] the COMPRESSOR's IN / GR / OUT
    {
        inLR[0] = mIn[0]; inLR[1] = mIn[1]; outLR[0] = mOut[0]; outLR[1] = mOut[1]; gr = grDb;
        return true;
    }
private:
    static inline float release (float g, float target, float rel) { return target + (g - target) * rel; }
    float mIn[2] {}, mOut[2] {}, grDb = 0.0f;
    DelayLine line; int la = 64, hold = 0, zeroRun = 0; float g = 1, holdGain = 1;
};

inline Unit* createRingMod(); inline Unit* createTremolo(); inline Unit* createAutoPan(); inline Unit* createAutoWah(); inline Unit* createLimiter();
inline const TypeInfo kRingModType { "RingMod", "RING MOD", 7,
    { { "FREQUENCY", 0, 100, 50, "" }, { "DEPTH", 0, 100, 0, "" }, { "RATE", 0, 100, 40, "" }, { "", 0, 1, 0, "" }, { "", 0, 1, 0, "" },
      { "MIX RATIO", 0, 100, 100, "" }, { "SYNC", 0, 1, 0, "bSync" } }, createRingMod };
inline const TypeInfo kTremoloType { "Tremolo", "TREMOLO", 7,
    { { "RATE", 0, 100, 60, "" }, { "DEPTH", 0, 100, 100, "" }, { "SHAPE", 0, 100, 0, "" }, { "PHASE", 0, 100, 0, "" }, { "", 0, 1, 0, "" },
      { "", 0, 1, 0, "" }, { "SYNC", 0, 1, 0, "bSync" } }, createTremolo };
inline const TypeInfo kAutoPanType { "AutoPan", "AUTO PAN", 7,
    { { "RATE", 0, 100, 50, "" }, { "DEPTH", 0, 100, 100, "" }, { "SHAPE", 0, 100, 0, "" }, { "", 0, 1, 0, "" }, { "", 0, 1, 0, "" },
      { "", 0, 1, 0, "" }, { "SYNC", 0, 1, 0, "bSync" } }, createAutoPan };
inline const TypeInfo kAutoWahType { "AutoWah", "AUTO WAH", 6,
    { { "SENS", 0, 100, 50, "" }, { "FREQUENCY", 0, 100, 30, "" }, { "RANGE", 0, 100, 70, "" }, { "RESONANCE", 0, 100, 50, "" }, { "", 0, 1, 0, "" },
      { "MIX RATIO", 0, 100, 100, "" } }, createAutoWah };
// [merge] stored as "Sp16Limiter", NOT stock's "FxType_Limiter": stock 1.60 has that string plus an FxLimiterView /
// has no insert effect behind it. RingMod / Tremolo / AutoPan / AutoWah are strings stock never uses as tree names.
inline const TypeInfo kLimiterType { "Sp16Limiter", "LIMITER", 3,
    { { "GAIN", 0, 24, 0, "" },              // input drive dB
      { "CEILING", -120, 0, -3, "" },        // x0.1 dB
      { "RELEASE", 5, 1000, 100, "" } },     // ms
    createLimiter };
inline Unit* createRingMod() { return new RingModUnit (kRingModType); }
inline Unit* createTremolo() { return new LfoGainUnit (kTremoloType, false); }
inline Unit* createAutoPan() { return new LfoGainUnit (kAutoPanType, true); }
inline Unit* createAutoWah() { return new AutoWahUnit (kAutoWahType); }
inline Unit* createLimiter() { return new LimiterUnit (kLimiterType); }
}
