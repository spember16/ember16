// SPDX-License-Identifier: MIT
// Original algorithms: Copyright (c) 2018 Chris Johnson (Airwindows), MIT licence (LICENSE)
// EMBER16 port:        Copyright (C) 2026 the EMBER16 authors
//
// Six Airwindows effects rewritten for a 1 GHz Cortex-A9: Air4, DeBess, Acceleration2, BassKit, Gatelope, Galactic. Each is one struct template on its sample type `T` (audio path; the unit build uses float) so the
// tests can run the same code in double and tell a porting mistake (the double build must null against upstream) from
// what single precision costs (the float build's residual). See COST.md / tools/airwindows_test.sh for the numbers.
//
// Common differences from upstream, all of them:
//   - no 32-bit floating-point dither on the output and no noise in place of silence (upstream adds both, below
//     -140 dBFS); silence in = silence out once the tail is over. Where upstream uses that noise generator as part of
//     the sound (BassKit's fuzz, Galactic's drift) the same generator runs here;
//   - parameters glide over 256 samples (Sm) instead of jumping at the next block, and "off" settings pass bit-exact;
//   - gain / filter maths that needs it stays double (named at each place).
// Plain C++14, no allocation, no globals.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define AW_NEON 1
#endif

namespace aw
{
constexpr int kGlide = 256;                      // samples a parameter takes to arrive (5.8 ms)
constexpr double kPi = 3.141592653589793238;

template <class T> inline T absT (T x) { return x < T (0) ? -x : x; }
template <class T> inline T minT (T a, T b) { return a < b ? a : b; }
template <class T> inline T maxT (T a, T b) { return a > b ? a : b; }

// a parameter gliding linearly to its target; exact once it has arrived
template <class T> struct Sm
{
    T cur = 0, target = 0, inc = 0;
    int left = 0;
    void snap (T v) { cur = target = v; left = 0; }
    void to (T v) { if (v == target) return; target = v; left = kGlide; inc = (v - cur) / T (kGlide); }
    void snap() { cur = target; left = 0; }
    bool moving() const { return left > 0; }
    T next() { if (left > 0) { cur += inc; if (--left == 0) cur = target; } return cur; }
    template <bool MV> T at() { return MV ? next() : cur; }     // MV false: a loop entered with nothing moving
};
// every effect runs one of two copies of its sample loop: with gliding parameters, or (nearly always) without
#define AW_PROCESS(anyMoving) \
    void process (float* L, float* R, int n) { if (off()) return; if (anyMoving) loop<true> (L, R, n); else loop<false> (L, R, n); }

inline uint32_t xorshift (uint32_t x) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }

// ---------------------------------------------------------------------------------------------------------------------
// Air4: splits off the top with a Kalman-style predictor, scales it (AIR) and the rest (GROUND), then a slew limiter
// (DARK) on the result, mixed by RATIO. A .. D = upstream's 0..1 parameters.
template <class T> struct Air
{
    struct Ch { T p1 = 0, p2 = 0, p3 = 0, p4 = 0, s2 = 0, s3 = 0, s4 = 0, avg = 0, out = 0, gain = 0, last = 0; };
    Ch c[2];
    Sm<T> air, gnd, thr, dep, on;
    T os = 1, gainMax = T (0.3);

    void init (double sr) { os = T (sr / 44100.0); gainMax = T (0.3 * std::sqrt (sr / 44100.0)); }
    void reset() { c[0] = c[1] = Ch(); air.snap(); gnd.snap(); thr.snap(); dep.snap(); on.snap(); }
    void set (double A, double B, double C, double D, bool active)
    {
        double g = A * 2.0;
        if (g > 1.0) g = std::pow (g, 3.0 + std::sqrt ((double) os));
        air.to ((T) g); gnd.to ((T) (B * 2.0)); thr.to ((T) (C * C / (double) os)); dep.to ((T) D); on.to (active ? T (1) : T (0));
    }
    static inline T cosSmall (T x)               // cos on 0 .. 1 (upstream: cos(last * last), |last| <= 1), error < 3e-8
    {
        const T y = x * x;
        return T (1) + y * (T (-0.5) + y * (T (1.0 / 24) + y * (T (-1.0 / 720) + y * (T (1.0 / 40320) - y * T (1.0 / 3628800)))));
    }
    inline T one (Ch& s, T x, T ag, T gg, T th, T dp)
    {
        // upstream keeps pvS / accS / acc2S arrays; written out, only these differences survive
        const T s4 = s.p4 - s.p3, s3 = s.p3 - s.p2, s2 = s.p2 - s.p1, s1 = s.p1 - x;
        const T a3 = s4 - s3, a2 = s3 - s2, a1 = s2 - s1, b2 = a3 - a2, b1 = a2 - a1;
        s.out = -(s.p1 + s3 + b2 - ((b2 + b1) * T (0.5)));
        s.gain = s.gain * T (0.5) + absT (x - s.out) * T (0.5);
        if (s.gain > gainMax) s.gain = gainMax;
        s.p4 = s.p3; s.p3 = s.p2; s.p2 = s.p1; s.p1 = s.gain * s.out + x;
        T g = x - ((s.out * T (0.5)) + (x * (T (0.457) - (T (0.017) * os))));
        const T t = (g + s.avg) * T (0.5); s.avg = g; g = t;
        T y = ((x - g) * ag) + (g * gg);
        T v = maxT (T (-1), minT (T (1), y));
        if (dp > T (0))
        {
            const T sinew = th * cosSmall (s.last * s.last);
            if (v - s.last > sinew) v = s.last + sinew;
            if (s.last - v > sinew) v = s.last - sinew;
            y = y * (T (1) - dp) + v * dp;
        }
        s.last = v;
        return y;
    }
    bool off() const { return on.cur == T (0) && ! on.moving(); }     // AIR 0 and GROUND 0: untouched
    AW_PROCESS (air.moving() || gnd.moving() || thr.moving() || dep.moving() || on.moving())
    template <bool MV> void loop (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const T ag = air.template at<MV>(), gg = gnd.template at<MV>(), th = thr.template at<MV>(), dp = dep.template at<MV>(), w = on.template at<MV>();
            const T l = L[i], r = R[i], yl = one (c[0], l, ag, gg, th, dp), yr = one (c[1], r, ag, gg, th, dp);
            if (w == T (1)) { L[i] = (float) yl; R[i] = (float) yr; }
            else { L[i] = (float) (l + (yl - l) * w); R[i] = (float) (r + (yr - r) * w); }
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------------
// DeBess: "ess" = many slews in a row that all change quickly; the gain of what is above a one-pole low-pass is divided
// by a smoothed ratio. Upstream rebuilds its two 40-entry tables per sample; every entry is a function of the last few
// samples only, so here they are histories (one new value per sample) and the per-sample work is one product.
template <class T> struct DeEss
{
    static constexpr int kN = 64;                // history length (>= 40), written twice so a window is contiguous
    struct Ch
    {
        T x1 = 0, d1 = 0, p1 = 0;                // last sample, last slew, last product of two slews
        T q[2 * kN] = {};                        // |p[t] - p[t-1]|, q[w + kN] mirrors q[w]
        T p[2 * kN] = {};
        T iirA = 0, iirB = 0, ratA = 1, ratB = 1;
    };
    Ch c[2];
    int w = 0;
    bool flip = false;
    double sharp = 20.0;
    Sm<T> inten, depth, filt, mon;
    double os = 1;

    void init (double sr) { os = sr / 44100.0; }
    void reset() { c[0] = c[1] = Ch(); w = 0; flip = false; inten.snap(); depth.snap(); filt.snap(); mon.snap(); }
    void set (double A, double B, double C, double D, bool listen)
    {
        inten.to ((T) (std::pow (A, 5) * (8192.0 / os)));
        sharp = B * 40.0; if (sharp < 2.0) sharp = 2.0;
        depth.to ((T) (1.0 / (C + 0.0001)));
        filt.to ((T) D);
        mon.to (listen ? T (1) : T (0));
    }
    // product over v[0..n) of min(1, v * k)
    static inline double product (const double* v, int n, double k) { double s = 1; for (int i = 0; i < n; ++i) { const double m = v[i] * k; if (m < 1.0) s *= m; } return s; }
    static inline float product (const float* v, int n, float k)
    {
        float s = 1.0f; int i = 0;
#if AW_NEON
        if (n >= 4)
        {
            const float32x4_t one = vdupq_n_f32 (1.0f); float32x4_t a = one;
            for (; i + 4 <= n; i += 4) a = vmulq_f32 (a, vminq_f32 (one, vmulq_n_f32 (vld1q_f32 (v + i), k)));
            float32x2_t b = vmul_f32 (vget_low_f32 (a), vget_high_f32 (a));
            s = vget_lane_f32 (b, 0) * vget_lane_f32 (b, 1);
        }
#endif
        for (; i < n; ++i) { const float m = v[i] * k; if (m < 1.0f) s *= m; }
        return s;
    }
    inline T sense (Ch& s, T x, int N, T k, T in)
    {
        const T d = x - s.x1; s.x1 = x;
        const T p = d * (s.d1 / T (1.3)); s.d1 = d;          // m[2] of upstream: (this slew) x (the one before)
        const T q = absT (p - s.p1); s.p1 = p;
        s.q[w] = s.q[w + kN] = q; s.p[w] = s.p[w + kN] = p;
        const T m1 = d * (d / T (1.3)), m2 = N >= 3 ? p : T (0);
        const T first = absT (m1 - m2) * k;
        if (in == T (0)) return T (0);                       // INTENSITY 0
        T r = first; if (first < T (1)) r *= first;           // x = 1 counts twice in upstream (start value and loop)
        if (N >= 3)
        {
            if (N >= 4) r *= product (&s.q[w + kN - (N - 4)], N - 3, k);     // x = 2 .. N-2
            const T last = absT (s.p[w + kN - (N - 3)]) * k;                   // x = N-1: its neighbour is never filled
            if (last < T (1)) r *= last;
        }
        r = T (1) + in * in * r;
        return r > in ? in : r;
    }
    bool off()                                     // INTENSITY 0, its last reduction gone, not listening: untouched
    {
        if (inten.cur != T (0) || inten.moving() || mon.cur != T (0) || mon.moving()) return false;
        for (auto& s : c) if (s.ratA > T (0.5) || s.ratB > T (0.5)) return false;
        return true;
    }
    AW_PROCESS (inten.moving() || depth.moving() || filt.moving() || mon.moving())
    template <bool MV> void loop (float* L, float* R, int n)
    {
        const int N = (int) sharp;
        const T k = (T) (sharp * sharp), sp = (T) (0.1 / sharp);
        for (int i = 0; i < n; ++i)
        {
            const T in = inten.template at<MV>(), dep = depth.template at<MV>(), f = filt.template at<MV>(), mo = mon.template at<MV>();
            T io[2] = { L[i], R[i] };
            for (int ch = 0; ch < 2; ++ch)
            {
                Ch& s = c[ch];
                const T x = io[ch], se = sense (s, x, N, k, in);
                T y = x;
                if (flip)
                {
                    s.iirA += (x - s.iirA) * f;
                    s.ratA += (se - s.ratA) * sp; if (s.ratA > dep) s.ratA = dep;
                    if (s.ratA > T (1)) y = s.iirA + ((x - s.iirA) / s.ratA);
                }
                else
                {
                    s.iirB += (x - s.iirB) * f;
                    s.ratB += (se - s.ratB) * sp; if (s.ratB > dep) s.ratB = dep;
                    if (s.ratA > T (1)) y = s.iirB + ((x - s.iirB) / s.ratB);     // (tests ratA, as upstream)
                }
                if (mo != T (0)) y = y + ((x - y) - y) * mo;           // LISTEN: what is being removed
                io[ch] = y;
            }
            L[i] = (float) io[0]; R[i] = (float) io[1];
            flip = ! flip;
            w = (w + 1) & (kN - 1);
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------------
// Acceleration2: where the slew itself changes fast, cross-fades to a low-passed copy.
template <class T> struct Accel
{
    struct Bq { T a0 = 0, a1 = 0, a2 = 0, b1 = 0, b2 = 0, z1[2] = {}, z2[2] = {};
        void design (double f)                    // Butterworth low-pass, f = cutoff / rate
        {
            const double K = std::tan (kPi * f), nrm = 1.0 / (1.0 + K / 0.7071 + K * K);
            a0 = (T) (K * K * nrm); a1 = (T) (2.0 * K * K * nrm); a2 = a0; b1 = (T) (2.0 * (K * K - 1.0) * nrm); b2 = (T) ((1.0 - K / 0.7071 + K * K) * nrm);
        }
        inline T run (int c, T x) { const T y = x * a0 + z1[c]; z1[c] = x * a1 - y * b1 + z2[c]; z2[c] = x * a2 - y * b2; return y; } };
    Bq a, b;
    T h[2][64] = {};
    int w = 0, sp = 2;
    double sr = 44100;
    Sm<T> lim, wet, on;
    double designed = -1;

    void init (double rate)
    {
        sr = rate; sp = (int) (1.73 * rate / 44100.0) + 1; if (sp > 16) sp = 16;
        b.design (20000.0 / sr); redesign();
    }
    void redesign() { designed = (double) lim.cur; a.design ((20000.0 * (1.0 - designed * 0.618033988749894848204586)) / sr); }
    void reset()
    {
        for (auto* q : { &a, &b }) for (int c = 0; c < 2; ++c) q->z1[c] = q->z2[c] = 0;
        std::memset (h, 0, sizeof h); w = 0; lim.snap(); wet.snap(); on.snap(); redesign();
    }
    void set (double A, double B, bool active) { lim.to ((T) A); wet.to ((T) B); on.to (active ? T (1) : T (0)); }
    bool off() const { return on.cur == T (0) && ! on.moving(); }     // LIMIT 0: untouched
    AW_PROCESS (lim.moving() || wet.moving() || on.moving())
    template <bool MV> void loop (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const T A = lim.template at<MV>();
            if (MV && lim.moving() ? (lim.left & 15) == 0 : (double) A != designed) redesign();
            const T I = A * A * A * T (32), I2 = I * I, we = wet.template at<MV>() * on.template at<MV>();
            const T io[2] = { L[i], R[i] };
            T o[2];
            for (int c = 0; c < 2; ++c)
            {
                const T x = io[c], smooth = a.run (c, x);
                T* s = h[c]; s[w] = x;
                const T d1 = x - s[(w - sp) & 63], d2 = s[(w - sp) & 63] - s[(w - 2 * sp) & 63];
                T se = I2 * absT (d1 * absT (d1) - d2 * absT (d2));
                if (se > T (1)) se = T (1);
                const T y = b.run (c, x * (T (1) - se) + smooth * se);
                o[c] = we == T (1) ? y : y * we + x * (T (1) - we);
            }
            L[i] = (float) o[0]; R[i] = (float) o[1];
            w = (w + 1) & 63;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------------
// BassKit: a mono low-passed copy drives a saturating resonance (BASS) and a frequency divider (SUB, an octave down).
template <class T> struct Bass
{
    T drvA = 0, drvB = 0, drvC = 0, drvD = 0, drvE = 0, drvF = 0, hp[22] = {}, hw = 0, hx = 0, hy = 0, hz = 0;
    T head[3] = {}, sub[3] = {}, gate = 1;
    bool wasNeg = false, octave = false;
    int turn = -1;                                // upstream's bflip: 0 on the very first sample only, then 1, 2, 3, 1 ..
    uint32_t fpd = 0x5EED1234u;
    Sm<T> drive, freq, bass, subG;
    double os = 1;

    void init (double sr) { os = sr / 44100.0; }
    void reset() { const uint32_t f = fpd; const Sm<T> a = drive, b = freq, c = bass, d = subG; const double o = os; *this = Bass(); fpd = f; os = o; drive = a; freq = b; bass = c; subG = d; drive.snap(); freq.snap(); bass.snap(); subG.snap(); }
    void set (double A, double B, double C, double D)
    {
        const double c = C * 2.0 - 1.0, d = D * 2.0 - 1.0;
        drive.to ((T) (A * 0.1)); freq.to ((T) (((B * 0.1) + 0.02) / os));
        bass.to ((T) (c * std::fabs (c))); subG.to ((T) (d * std::fabs (d) * 4.0));
    }
    // towards 0 when the input is gone. Upstream's steps over 0 and back for ever (0.00001 of hiss that never ends): once
    // the input has been exactly silent for a while (`stop`), what is left of that size becomes 0
    int silentFor = 0;
    static inline void choke (T& v, T clamp, bool stop) { if (stop && absT (v) <= clamp) { v = 0; return; } if (v > T (0)) v -= clamp; if (v < T (0)) v += clamp; }
    static inline T turnOne (T* v, int k, T in, T f, T rnd, T inv, T clamp, bool stop)
    {
        T x = v[k] + in;
        x -= x * x * x * f;
        v[k] = x;
        x = inv * x + rnd * (v[(k + 1) % 3] + v[(k + 2) % 3]);
        choke (x, clamp, stop);
        return v[k] = x;
    }
    bool off()                                     // BASS 0 and SUB 0: untouched
    {
        if (bass.cur != T (0) || subG.cur != T (0) || bass.moving() || subG.moving()) return false;
        if (turn >= 0) reset();
        return true;
    }
    AW_PROCESS (drive.moving() || freq.moving() || bass.moving() || subG.moving())
    template <bool MV> void loop (float* L, float* R, int n)
    {
        constexpr T k441 = T (1.0 / 44.1), kU = T (0.111 / 4294967295.0);
        for (int i = 0; i < n; ++i)
        {
            const T dg = drive.template at<MV>(), f = freq.template at<MV>(), a = f * k441, bg = bass.template at<MV>(), sg = subG.template at<MV>();
            T x = (T (L[i]) + T (R[i])) * T (0.5);
            drvA += (x - drvA) * f; x = drvA;
            drvB += (x - drvB) * f; x = drvB;
            gate += absT (x * T (10)) - T (0.001);
            gate = gate > T (1) ? T (1) : gate < T (0) ? T (0) : gate;
            const T clamp = (T (1) - gate) * T (0.00001);
            const bool none = L[i] == 0.0f && R[i] == 0.0f, stop = none && silentFor > 4096;
            silentFor = none ? minT (silentFor + 1, 1 << 20) : 0;
            const T zero = none ? T (-2.5e-8) : T (0);
            if (x > zero) { if (wasNeg) octave = ! octave; wasNeg = false; } else wasNeg = true;   // (in silence upstream feeds itself noise with a mean of 2.5e-8: silence counts as up)
            T rnd = T (fpd) * kU;
            const T inv = T (1) - rnd;
            rnd *= T (0.5);
            for (int s = 0; s < 22; ++s) { hp[s] += (x - hp[s]) * a; x -= hp[s]; }
            T hb = 0;
            if (turn >= 0) hb = turnOne (head, turn, x * dg, f, rnd, inv, clamp, stop);
            hw += (hb - hw) * a; hb -= hw;
            hx += (hb - hx) * a; hb -= hx;
            T sb = hb;
            hy += (sb - hy) * a; sb -= hy;
            drvC += (sb - drvC) * f; sb = drvC;
            drvD += (sb - drvD) * f; sb = drvD;
            sb = absT (sb); if (! octave) sb = -sb;
            if (turn >= 0) sb = turnOne (sub, turn, sb, f, rnd, inv, clamp, stop);
            hz += (sb - hz) * f; sb = hz;
            drvE += (sb - drvE) * a; sb = drvE;
            drvF += (sb - drvF) * a; sb = drvF;
            const T add = hb * bg + sb * sg;
            if (add != T (0)) { L[i] = (float) (T (L[i]) + add); R[i] = (float) (T (R[i]) + add); }
            turn = turn >= 2 ? 0 : turn + 1;
            fpd = xorshift (fpd);
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------------
// Gatelope: under the threshold a low-pass closes downwards and a high-pass opens upwards, each at its own speed.
// The two control values move by parts in a million per sample: double (they are two multiplies).
template <class T> struct Gate
{
    struct Ch { T lpA = 0, lpB = 0, hpA = 0, hpB = 0; };
    Ch c[2];
    double treb = 1.0, bas = 0.0, trebK = 1.0, basK = 1.0, atk = 0.003;
    bool flip = false, wasOpen = true, wasPass = true;
    Sm<T> thr, wet;
    double os = 1;
    // the gate opens within one sample (upstream, right for a hit). When it is the THRESHOLD knob / lock that opens it,
    // the step is spread over kSoft samples: `gap` = what was heard minus what comes, fading out
    static constexpr int kSoft = 128;
    T gap[2] = {}, lastY[2] = {};
    int soft = 0, recent = 0;                        // recent: samples left in which an opening counts as the knob's

    void init (double sr) { os = sr / 44100.0; }
    void reset() { c[0] = c[1] = Ch(); treb = 1.0; bas = 0.0; flip = false; wasOpen = wasPass = true; soft = recent = 0; gap[0] = gap[1] = lastY[0] = lastY[1] = 0; thr.snap(); wet.snap(); }
    void set (double A, double B, double C, double D, double E)
    {
        thr.to ((T) (A * A));
        trebK = 1.0 / (1.0 + (1.0 - B) * (1.0 - B) / 4196.0 / os);
        basK = 1.0 / (1.0 + (1.0 - C) * (1.0 - C) / 8192.0 / os);
        atk = (D * D * D * 3.0 + 0.003) / os;
        wet.to ((T) E);
    }
    bool off()                                     // THRESHOLD 0 never closes: untouched
    {
        if (thr.cur != T (0) || thr.moving() || soft > 0) return false;
        treb = 2.0; bas = 0.0; wasOpen = wasPass = true; soft = recent = 0;
        return true;
    }
    AW_PROCESS (thr.moving() || wet.moving())
    template <bool MV> void loop (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const T th = thr.template at<MV>(), we = wet.template at<MV>(), x[2] = { L[i], R[i] };
            const T hi = maxT (absT (x[0]), absT (x[1]));
            const bool open = hi > th || th == T (0);             // THRESHOLD 0 never closes (upstream: its noise floor)
            if (open)
            {
                double sp = atk - (double) hi * atk * 0.5; if (sp < 0.0) sp = 0.0;
                treb += sp; if (treb > 2.0) treb = 2.0;
                bas -= 2.0 * sp; if (bas < 0.0) bas = 0.0;
                for (int k = 0; k < 2; ++k) { c[k].lpA = c[k].lpB = x[k]; c[k].hpA = c[k].hpB = 0; }
            }
            else
            {
                treb = (treb - bas) * trebK + bas;
                bas = (bas - treb) * basK + treb;
            }
            const T tf = (T) treb;
            if (bas > 1.0) bas = 1.0;
            const T bf = (T) bas;
            const bool pass = treb > bas;
            T y[2];
            for (int k = 0; k < 2; ++k)
            {
                T& lp = flip ? c[k].lpA : c[k].lpB; T& hp = flip ? c[k].hpA : c[k].hpB;
                if (tf >= T (1)) lp = x[k]; else lp += (x[k] - lp) * tf;
                if (bf > T (0)) hp += (x[k] - hp) * bf; else hp = 0;
                y[k] = pass ? lp - hp : T (0);
            }
            if (MV && thr.moving()) recent = 8192; else if (recent > 0) --recent;
            if (recent > 0 && ((pass && ! wasPass) || (open && ! wasOpen))) { soft = kSoft; for (int k = 0; k < 2; ++k) gap[k] = lastY[k] - y[k]; }
            wasOpen = open; wasPass = pass;
            if (soft > 0) { const T g = T (soft) / T (kSoft); --soft; y[0] += gap[0] * g; y[1] += gap[1] * g; }
            lastY[0] = y[0]; lastY[1] = y[1];
            if (we == T (1)) { L[i] = (float) y[0]; R[i] = (float) y[1]; }
            else { L[i] = (float) (x[0] + (y[0] - x[0]) * we); R[i] = (float) (x[1] + (y[1] - x[1]) * we); }
            flip = ! flip;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------------
// Galactic: three rows of four delay lines per side, each row mixed by (x - sum of the others), the sides fed back
// crossed; a slow random vibrato in front. REPLACE 0 = nothing in, nothing lost: it holds.
// L and R of a line sit next to each other in memory (one cache line serves both). A line is "empty" until it has been
// written once round since the last clear (`age`), so clearing half a megabyte costs nothing.
template <class T> struct V2 { T l, r; };
template <class T> inline V2<T> operator+ (V2<T> a, V2<T> b) { return { a.l + b.l, a.r + b.r }; }
template <class T> inline V2<T> operator- (V2<T> a, V2<T> b) { return { a.l - b.l, a.r - b.r }; }

template <class T> struct Space
{
    static constexpr int kLines = 12;
    // lengths at SIZE 1.77 + 0.1 = 1.87; order I J K L, A B C D, E F G H
    static constexpr double kLen (int k) { constexpr double t[kLines] = { 3407, 1823, 859, 331, 4801, 2909, 1153, 461, 7607, 4217, 2269, 1597 }; return t[k]; }
    static constexpr int kMax (int k) { constexpr int t[kLines] = { 6400, 3416, 1616, 624, 8984, 5448, 2160, 872, 14232, 7896, 4248, 2992 }; return t[k]; }
    static constexpr int kTotal = 6400 + 3416 + 1616 + 624 + 8984 + 5448 + 2160 + 872 + 14232 + 7896 + 4248 + 2992;
    V2<T> buf[kTotal];
    V2<T> pre[257];
    int base[kLines], pos[kLines], len[kLines];
    int age = 0, preAge = 0, countM = 1;
    V2<T> fb[4], a, b;
    double vibS = 0, vibC = 1, vib = 3.0, stepS = 0, stepC = 1, rateNow = -1, oldfpd = 429496.7295;
    uint32_t fpd = 0x1F2E3D4Cu;
    Sm<T> regen, atten, low, wet;
    Sm<double> drift;
    double size = -1, sizeWant = 1.87, os = 1;
    int fade = 0;                                 // > 0: samples of the output fade-out before a SIZE change, < 0: fade-in
    static constexpr int kFade = 441;
    // EMBER16's level (user 2026-12-21): the wet sound + 8.3 dB, measured so that it is as loud as EMBER16's own REVERB
    // (keys 8.9 dB, drums 7.7 dB quieter before; tools/airwindows_level.sh). It sits behind the loop, so what is held does
    // not change. The room can pile up far over its input: above 0.7 the wet sound bends towards 1.0 and never passes it.
    static constexpr T makeup() { return T (2.6); }
    static inline T ceiling (T x)
    {
        const T a = absT (x);
        if (a <= T (0.7)) return x;
        const T d = a - T (0.7), y = T (0.7) + T (0.3) * d / (d + T (0.3));
        return x < T (0) ? -y : y;
    }
    T inside = 0;                                 // the loudest the room itself was in the last block (it may ring at MIX 0)

    // upstream starts the vibrato at 3.0 rad with a "speed" of 429496.7: its first sample jumps past 2 pi and wraps
    void init (double sr)
    {
        os = sr / 44100.0; vibS = std::sin (vib); vibC = std::cos (vib);
        int at = 0;
        for (int k = 0; k < kLines; ++k) { base[k] = at; at += kMax (k); }
        applySize();
    }
    void applySize()
    {
        size = sizeWant;
        for (int k = 0; k < kLines; ++k) { len[k] = (int) (kLen (k) * size); if (len[k] > kMax (k) - 1) len[k] = kMax (k) - 1; pos[k] = 0; }
        age = 0;
        for (auto& f : fb) f = { 0, 0 };
    }
    void reset()
    {
        applySize(); fade = 0; preAge = 0; countM = 1; a = b = { 0, 0 };
        regen.snap(); atten.snap(); low.snap(); wet.snap(); drift.snap();
    }
    void set (double A, double B, double C, double D, double E)
    {
        const double rg = 0.0625 + ((1.0 - A) * 0.0625), lp = 1.00001 - (1.0 - B);
        regen.to ((T) rg); atten.to ((T) ((1.0 - (rg / 0.125)) * 1.333)); low.to ((T) (lp * lp / std::sqrt (os)));
        drift.to (C * C * C * 0.001);
        wet.to ((T) (1.0 - (1.0 - E) * (1.0 - E) * (1.0 - E)));
        const double s = D * 1.77 + 0.1;
        if (s != sizeWant) { sizeWant = s; if (fade <= 0) fade = kFade + (fade < 0 ? fade : 0); if (fade <= 0) fade = 1; }
    }
    inline V2<T> line (int k, V2<T> in)           // write, step, read what was written len samples ago
    {
        V2<T>* p = buf + base[k];
        p[pos[k]] = in;
        if (++pos[k] > len[k]) pos[k] = 0;
        return age >= len[k] ? p[pos[k]] : V2<T> { 0, 0 };
    }
    static inline void mix4 (V2<T>* x)
    {   // x[i] - (sum of the other three) = 2 x[i] - sum
        const V2<T> s = (x[0] + x[1]) + (x[2] + x[3]);
        for (int i = 0; i < 4; ++i) x[i] = (x[i] + x[i]) - s;
    }
    inline void vibrato (double dr)
    {
        const double step = oldfpd * dr;
        vib += step;
        if (vib > kPi * 2.0) { vib = 0.0; oldfpd = 0.4294967295 + (fpd * 0.0000000000618); vibS = 0.0; vibC = 1.0; rateNow = -1; return; }
        // sin / cos of the running angle by rotation (upstream: two sin() per sample); wraps re-seed it
        if (step != rateNow) { rateNow = step; stepS = std::sin (step); stepC = std::cos (step); }
        const double s = vibS * stepC + vibC * stepS;
        vibC = vibC * stepC - vibS * stepS; vibS = s;
    }
    inline T preRead (double off, bool right) const
    {
        const int o = (int) off; const T f = (T) (off - o);
        int s0 = countM + o, s1 = s0 + 1;
        if (s0 > 256) s0 -= 257;
        if (s1 > 256) s1 -= 257;
        if (preAge >= 257) return right ? pre[s0].r * (T (1) - f) + pre[s1].r * f : pre[s0].l * (T (1) - f) + pre[s1].l * f;
        auto get = [&] (int s) -> T { int ago = countM - 1 - s; if (ago < 0) ago += 257; return ago >= preAge ? T (0) : right ? pre[s].r : pre[s].l; };
        return get (s0) * (T (1) - f) + get (s1) * f;                    // just cleared: older slots are empty
    }
    bool off() const { return false; }              // MIX 0 still fills the room
    AW_PROCESS (regen.moving() || atten.moving() || low.moving() || wet.moving() || drift.moving())
    template <bool MV> void loop (float* L, float* R, int n)
    {
        inside = 0;
        for (int i = 0; i < n; ++i)
        {
            const T rg = regen.template at<MV>(), at = atten.template at<MV>(), lp = low.template at<MV>(), we = wet.template at<MV>(), xl = L[i], xr = R[i];
            vibrato (drift.template at<MV>());
            pre[countM] = { xl * at, xr * at };
            if (++countM > 256) countM = 0;
            if (preAge < 257) ++preAge;
            const T il = preRead ((vibS + 1.0) * 127.0, false), ir = preRead ((vibC + 1.0) * 127.0, true);
            a.l += (il - a.l) * lp; a.r += (ir - a.r) * lp;
            V2<T> x[4];
            for (int k = 0; k < 4; ++k) x[k] = line (k, { a.l + fb[k].r * rg, a.r + fb[k].l * rg });
            mix4 (x);
            for (int k = 0; k < 4; ++k) x[k] = line (4 + k, x[k]);
            mix4 (x);
            for (int k = 0; k < 4; ++k) x[k] = line (8 + k, x[k]);
            const V2<T> sum = (x[0] + x[1]) + (x[2] + x[3]);
            mix4 (x);
            for (int k = 0; k < 4; ++k) fb[k] = x[k];
            if (age < 1 << 20) ++age;
            b.l += (sum.l * T (0.125) - b.l) * lp; b.r += (sum.r * T (0.125) - b.r) * lp;
            T w = we;
            if (fade != 0)
            {   // a SIZE change: the wet fades out, the lines start empty at the new length, it fades back in
                if (fade > 0) { w = we * T (fade) / T (kFade); if (--fade == 0) { applySize(); a = b = { 0, 0 }; fade = -kFade; } }
                else { w = we * T (kFade + fade) / T (kFade); ++fade; }
            }
            inside = maxT (inside, maxT (absT (b.l), absT (b.r)));
            const T yl = ceiling (b.l * makeup()), yr = ceiling (b.r * makeup());
            if (w == T (1)) { L[i] = (float) yl; R[i] = (float) yr; }
            else { L[i] = (float) (yl * w + xl * (T (1) - we)); R[i] = (float) (yr * w + xr * (T (1) - we)); }
            fpd = xorshift (fpd);
        }
    }
};
}
