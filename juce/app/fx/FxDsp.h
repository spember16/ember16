// [fxapps] Small DSP pieces shared by the one-file effects (fx/ours/*.h): parameter smoothing, state-variable filters (RBJ
// responses) with stereo-linked coefficients, the silent-block test. Plain C++, audio-thread safe (no allocation, no locks).
#pragma once
#include <cmath>
#include <cstring>

namespace fx { namespace dsp {

constexpr int kSub = 16;                       // control sub-block: coefficients are recomputed at most every 16 samples
constexpr float kTiny = 1.0e-15f;              // state below this is flushed to zero (denormal guard)

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }

// true when every sample of both channels is exactly 0 (the host feeds zeros when the voice is silent)
inline bool silent (const float* L, const float* R, int n)
{
    for (int i = 0; i < n; ++i) if (L[i] != 0.0f || R[i] != 0.0f) return false;
    return true;
}

// One parameter gliding to its target per control sub-block (time constant ~ 20 ms at 44.1 kHz with kSub 16);
// lands exactly on the target (so "flat" is bit exact again once the knob stops).
struct Glide
{
    float cur = 0.0f, target = 0.0f;
    float eps = 1.0e-4f;                       // snap distance (in the parameter's own unit)
    void snap (float v) { cur = target = v; }
    bool moving() const { return cur != target; }
    bool step()                                // one sub-block; true = the value changed
    {
        if (cur == target) return false;
        cur += (target - cur) * 0.55f;         // ~ 2 sub-blocks per e-fold: 16 * 2 / 44.1 kHz ~ 0.7 ms .. full move ~ 15 ms
        if (std::fabs (target - cur) < eps) cur = target;
        return true;
    }
};

// Second-order filter in the trapezoidal state-variable form (A. Simper, Cytomic "SvfLinearTrapOptimised2"): the
// same responses as the RBJ cookbook bell / shelves / 12 dB cuts (bilinear, prewarped at f), but it stays stable and
// well-behaved while its coefficients move every sub-block (a direct-form biquad blew up to x10^4 in the
// "random knob every block" test). One coefficient set for both channels (stereo-linked).
struct Svf
{
    float a1 = 1, a2 = 0, a3 = 0, m0 = 1, m1 = 0, m2 = 0;
    float l1 = 0, l2 = 0, r1 = 0, r2 = 0;               // ic1eq / ic2eq per channel
    bool on = false;                                     // false = identity, skipped (the band is flat / the cut is OFF)

    void clear() { l1 = l2 = r1 = r2 = 0.0f; }
    void process (float* L, float* R, int n)
    {
        float c1 = l1, c2 = l2, d1 = r1, d2 = r2;
        for (int i = 0; i < n; ++i)
        {
            const float x = L[i], v3 = x - c2, v1 = a1 * c1 + a2 * v3, v2 = c2 + a2 * c1 + a3 * v3;
            c1 = 2 * v1 - c1; c2 = 2 * v2 - c2; L[i] = m0 * x + m1 * v1 + m2 * v2;
            const float y = R[i], w3 = y - d2, w1 = a1 * d1 + a2 * w3, w2 = d2 + a2 * d1 + a3 * w3;
            d1 = 2 * w1 - d1; d2 = 2 * w2 - d2; R[i] = m0 * y + m1 * w1 + m2 * w2;
        }
        l1 = std::fabs (c1) < kTiny ? 0.0f : c1; l2 = std::fabs (c2) < kTiny ? 0.0f : c2;
        r1 = std::fabs (d1) < kTiny ? 0.0f : d1; r2 = std::fabs (d2) < kTiny ? 0.0f : d2;
    }
    float stateMax() const { return std::fmax (std::fmax (std::fabs (l1), std::fabs (l2)), std::fmax (std::fabs (r1), std::fabs (r2))); }

    enum Shape { Bell, LowShelf, HighShelf, HighPass, LowPass };
    void design (Shape s, double fs, double f, double q, double gainDb)
    {
        f = std::fmin (std::fmax (f, 10.0), 0.45 * fs);
        const double A = std::pow (10.0, gainDb / 40.0), t = std::tan (3.14159265358979323846 * f / fs);
        double g = t, k = 1.0 / q, M0 = 1, M1 = 0, M2 = 0;
        switch (s)
        {
            case Bell:      k = 1.0 / (q * A); M1 = k * (A * A - 1); break;
            case LowShelf:  g = t / std::sqrt (A); M1 = k * (A - 1); M2 = A * A - 1; break;
            case HighShelf: g = t * std::sqrt (A); M0 = A * A; M1 = k * (1 - A) * A; M2 = 1 - A * A; break;
            case HighPass:  M1 = -k; M2 = -1; break;
            default:        M0 = 0; M2 = 1; break;
        }
        const double A1 = 1.0 / (1.0 + g * (g + k)), A2 = g * A1, A3 = g * A2;
        a1 = (float) A1; a2 = (float) A2; a3 = (float) A3; m0 = (float) M0; m1 = (float) M1; m2 = (float) M2;
    }
};

// Linear gain ramp over a block (output level / mix): no zipper when the knob moves, exact when still.
struct GainRamp
{
    float cur = 1.0f, target = 1.0f;
    void snap (float v) { cur = target = v; }
    // y = x * g (g ramps to target over this block)
    void apply (float* L, float* R, int n)
    {
        if (cur == target)
        {
            if (cur == 1.0f) return;
            for (int i = 0; i < n; ++i) { L[i] *= cur; R[i] *= cur; }
            return;
        }
        const float d = (target - cur) / (float) n;
        float g = cur;
        for (int i = 0; i < n; ++i) { g += d; L[i] *= g; R[i] *= g; }
        cur = std::fabs (target - g) < 1.0e-6f ? target : g;
    }
};
}}
