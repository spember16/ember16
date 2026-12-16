// Time stretch with independent pitch (stock "M.TMP"): WSOLA over a stereo region, pitch by resampling inside each grain.
//   timeRate  = source samples consumed per output sample (tempo ratio)
//   pitch     = playback-rate factor inside a grain (2^(cents/1200))
// Grains are 2H long with a Hann window at 50 % overlap; each grain's start is searched within +-S of its nominal
// position for the best match with the natural continuation of the previous grain (decimated search on a lattice,
// spread over the hop: [unitfix2] the per-block cost is flat - tools/stretch_burst_test). The first grain is not faded
// in, so the sample's attack is kept.
#pragma once
#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <vector>
#include "Pcm.h"                        // [pcm] the high band read as sample - low band (native sample formats)
#ifndef STRETCH_SEQ_SUMS
#define STRETCH_SEQ_SUMS 0
#endif
#if (defined (__ARM_NEON) || defined (__ARM_NEON__)) && ! STRETCH_SEQ_SUMS && ! defined (STRETCH_NO_NEON)
#include <arm_neon.h>
#define STRETCH_NEON 1                  // [unitfix2] the unit (armv7 -mfpu=neon) and Apple silicon run the same path
#else
#define STRETCH_NEON 0
#endif

class WsolaVoice
{
public:
    static constexpr int HMAX = 2048, NMAX = 2 * HMAX;
    int H = 1024, N = 2048, S = 384;            // hop / grain / search radius, chosen per band in start()

    // [pcm] one source channel: a float band b, or (diff) the sample x (native format fmt) minus the band b = the high
    // band, computed where it is read (the same float subtraction splitBands made: bit for bit; saves the stored high
    // band = 1/3 of an M.TMP sample's memory)
    struct Chan { const float* b = nullptr; const void* x = nullptr; uint8_t fmt = 0; bool diff = false; };
    struct Src
    {
        Chan l, r;
        static Src band (const float* l, const float* r) { Src s; s.l.b = l; s.r.b = r; return s; }
        static Src high (const float* lowL, const float* lowR, const pcm::View& x)
        {
            Src s; s.l = { lowL, x.raw (0), x.fmt, true }; s.r = { lowR, x.raw (1), x.fmt, true }; return s;
        }
        int mode() const { return l.diff ? 1 + l.fmt : 0; }         // 0 = band, 1 + fmt = sample - band
    };

    // h = hop (1024 = 23 ms: tight drum hits; 2048 = 46 ms: in-tune bass), s = search radius
    // [unitfix2] flat per-block cost (the unit: M.TMP pads cost ~6 ms in the one block where both bands searched and
    // synthesised a whole grain = 4 x the 1451 us budget). Same output, bit for bit (tools/stretch_exact_test):
    //  * no grain is pre-rendered: each output sample is the overlap-add of the previous grain's tail and the current
    //    grain's head, read straight from the source (the same two terms in the same order as the old accumulator);
    //  * the similarity search for the next grain only needs this grain's start and the next nominal position, both
    //    known when this hop begins, so it runs spread over this hop's output samples (ceil (C x done / H)
    //    candidates by sample `done` of the hop) and is complete when the next hop begins.
    void start (const float* l, const float* r, double begin, double end, double timeRate_, double pitch_, int h = 1024, int s = 384)
    {
        start (Src::band (l, r), begin, end, timeRate_, pitch_, h, s);
    }
    void start (const Src& src_, double begin, double end, double timeRate_, double pitch_, int h = 1024, int s = 384)   // [pcm]
    {
        H = h; N = 2 * h; S = s;
        L = src_.l; R = src_.r; mode = src_.mode(); srcBegin = begin; srcEnd = end; timeRate = timeRate_; pitch = pitch_;
        window = hann (N);                                      // [opt] shared table (was N cos() per start)
        ds = H >= 2048 ? 8 : 4; js = H >= 2048 ? 16 : 8;
        nCand = 2 * S / ds + 1;
        setupLattice();
        nominal = begin; hop = 0; curOk = false; curStart = begin; finished = false;
        beginHop();
    }

    bool isFinished() const { return finished && inHop >= H; }

    // Adds n stereo samples (scaled by gL/gR) into outL/outR. [pcm] the source read is chosen once per call
    void render (float* outL, float* outR, int n, float gL, float gR)
    {
        switch (mode)
        {
            case 1 + pcm::S16:  renderT<1 + pcm::S16> (outL, outR, n, gL, gR); break;
            case 1 + pcm::S24:  renderT<1 + pcm::S24> (outL, outR, n, gL, gR); break;
            case 1 + pcm::S24W: renderT<1 + pcm::S24W> (outL, outR, n, gL, gR); break;
            case 1 + pcm::F32:  renderT<1 + pcm::F32> (outL, outR, n, gL, gR); break;
            default:            renderT<0> (outL, outR, n, gL, gR); break;
        }
    }

private:
    // [pcm] sample k of a channel: the band, or sample - band (the multiply of a native read stays inside pcm::at)
    template <int M> static inline float rd (const Chan& c, int k)
    {
        if constexpr (M == 0) return c.b[k];
        else return pcm::at<M - 1> (c.x, k) - c.b[k];
    }
    template <int M> void renderT (float* outL, float* outR, int n, float gL, float gR)
    {
        int done = 0;
        while (done < n)
        {
            if (inHop >= H)
            {
                if (finished) return;
                ++hop; beginHopT<M>();
            }
            const int take = std::min (n - done, H - inHop);
            searchUpToT<M> (inHop + take);
            // [unitfix2] the usual chunk: both grains' reads lie inside the region -> no per-read range checks (same
            // positions, same arithmetic as src())
            const double pf = prevStart + (H + inHop) * pitch, pl = prevStart + (H + inHop + take - 1) * pitch;
            const double cf = curStart + inHop * pitch, cl = curStart + (inHop + take - 1) * pitch;
            if (prevOk && curOk && hop > 0 && inside (pf) && inside (pl) && inside (cf) && inside (cl))
            {
                for (int i = 0; i < take; ++i)
                {
                    const int j = inHop + i;
                    const double p = prevStart + (H + j) * pitch, c = curStart + j * pitch;
                    const float w = window[H + j], v = window[j];
                    const int kp = (int) p, kc = (int) c;
                    const float fp = (float) (p - kp), fc = (float) (c - kc);
                    float aL = 0.0f, aR = 0.0f;
                    const float lp0 = rd<M> (L, kp), lp1 = rd<M> (L, kp + 1), rp0 = rd<M> (R, kp), rp1 = rd<M> (R, kp + 1);   // [pcm]
                    const float lc0 = rd<M> (L, kc), lc1 = rd<M> (L, kc + 1), rc0 = rd<M> (R, kc), rc1 = rd<M> (R, kc + 1);
                    aL += (lp0 + (lp1 - lp0) * fp) * w; aR += (rp0 + (rp1 - rp0) * fp) * w;
                    aL += (lc0 + (lc1 - lc0) * fc) * v; aR += (rc0 + (rc1 - rc0) * fc) * v;
                    outL[done + i] += aL * gL;
                    outR[done + i] += aR * gR;
                }
                inHop += take; done += take;
                continue;
            }
            for (int i = 0; i < take; ++i)
            {
                const int j = inHop + i;
                float aL = 0.0f, aR = 0.0f;
                if (prevOk)                                     // the previous grain's second half
                {
                    const double p = prevStart + (H + j) * pitch;
                    const float w = window[H + j];
                    aL += src<M> (L, p) * w; aR += src<M> (R, p) * w;
                }
                if (curOk)                                      // this grain's first half
                {
                    const double p = curStart + j * pitch;
                    const float w = hop == 0 ? 1.0f : window[j];   // keep the attack of the very first grain
                    aL += src<M> (L, p) * w; aR += src<M> (R, p) * w;
                }
                outL[done + i] += aL * gL;
                outR[done + i] += aR * gR;
            }
            inHop += take; done += take;
        }
    }

    bool inside (double pos) const { return ! (pos < srcBegin || pos >= srcEnd - 1); }
    template <int M> float lerp (const Chan& ch, double pos) const
    {
        const int k = (int) pos; const float f = (float) (pos - k);
        const float x0 = rd<M> (ch, k), x1 = rd<M> (ch, k + 1);
        return x0 + (x1 - x0) * f;
    }
    template <int M> float src (const Chan& ch, double pos) const
    {
        if (pos < srcBegin || pos >= srcEnd - 1) return 0.0f;
        const int k = (int) pos; const float f = (float) (pos - k);
        const float x0 = rd<M> (ch, k), x1 = rd<M> (ch, k + 1);
        return x0 + (x1 - x0) * f;
    }
    void beginHop()
    {
        switch (mode)
        {
            case 1 + pcm::S16:  beginHopT<1 + pcm::S16>(); break;
            case 1 + pcm::S24:  beginHopT<1 + pcm::S24>(); break;
            case 1 + pcm::S24W: beginHopT<1 + pcm::S24W>(); break;
            case 1 + pcm::F32:  beginHopT<1 + pcm::F32>(); break;
            default:            beginHopT<0>(); break;
        }
    }

    // [unitfix2] the search lattice for this note's pitch: step q (dividing ds), each candidate starts latStep points
    // after the previous one, its k-th point at latOff[k] (+ latFr[k] of the way to the next point)
    void setupLattice()
    {
        const int K = (H + js - 1) / js;
        nPts = K;
        useLat = false;
        candUnits = 2 * K;                                      // without the lattice: 2 src() per point
        unitsTotal = 2 * nPts + (long) nCand * candUnits;
        for (int q : { pitch == 1.0 ? ds : (H >= 2048 ? 4 : 1), 2, 4 })
        {
            if (q > ds || ds % q != 0) continue;
            const double r = js * pitch / q;
            const int reach = (int) std::floor ((K - 1) * r) + 1;
            const int n = (nCand - 1) * (ds / q) + reach + 1;
            if (n > LAT || K > HMAX / 4) continue;
            candUnits = K / 8;                                  // ~ K lattice reads + 2 sums ~ 8 src() pairs (Mac-tuned: flattest)
            latQ = q; latStep = ds / q; latReach = reach; nLat = n; latFrac = false; latStride = 0;
            unitsTotal = 2 * nPts + 2 * nLat + (long) nCand * candUnits;
            for (int k = 0; k < K; ++k)
            {
                const double x = k * r;
                latOff[k] = (int) std::floor (x);
                latFr[k] = (float) (x - latOff[k]);
                latFrac = latFrac || latFr[k] != 0.0f;
            }
            if (! latFrac && K >= 2 && latOff[1] == 2) latStride = 2;
            for (int k = 0; k < K && latStride; ++k) if (latOff[k] != 2 * k) latStride = 0;
            if (latFrac) { candUnits = K * 3 / 16; unitsTotal = 2 * nPts + 2 * nLat + (long) nCand * candUnits; }
            useLat = true;
            return;
        }
    }
    // hop k begins: grain k-1 becomes the tail, grain k starts at its searched position (grain 0: the nominal start),
    // and the search for grain k+1 is set up (it runs during this hop)
    template <int M> void beginHopT()
    {
        prevOk = curOk; prevStart = curStart;
        inHop = 0;
        if (nominal >= srcEnd) { curOk = false; finished = true; searching = false; return; }   // drain the tail
        if (hop > 0) { searchUpToT<M> (H); curStart = best; }
        else curStart = nominal;
        curOk = true;
        nominal += H * timeRate;
        searching = nominal < srcEnd;
        natural = curStart + H * pitch;                         // where this grain would have continued
        best = nominal; bestScore = -1.0e30f; ci = 0; na = 0; e1 = 1.0e-9f; latDone = 0; units = 0;
        // [unitfix2] whole read spans inside the region: no per-read range check (same values)
        spanIn = inside (natural) && inside (natural + (nPts - 1) * js * pitch);
        latIn = useLat && inside (nominal - S) && inside (nominal + (double) ((nLat - 1) * latQ - S));
    }

    // Best start near `nominal` whose first half resembles the continuation of this grain. [unitfix2] The work is a
    // queue - the continuation points (a), the lattice points each next candidate needs, the candidates - done in
    // order, as many work units by sample `pos` of this hop as ceil (total x pos / H): flat over the hop.
    template <int M> void searchUpToT (int pos)
    {
        if (! searching) return;
        const long goal = (long) (((long long) unitsTotal * pos + H - 1) / H);
        while (searching && units < goal) step<M>();
    }
    template <int M> void step()
    {
        if (na < nPts)
        {
            // [opt] the continuation (a, e1) does not depend on the candidate: read it once (same values, same sums)
            const int j = na * js;
            const double p = natural + j * pitch;
            a[na] = spanIn ? lerp<M> (L, p) + lerp<M> (R, p) : src<M> (L, p) + src<M> (R, p);
            e1 += a[na] * a[na];
            ++na; units += 2;
            return;
        }
        const double target = nominal;
        if (useLat)
        {
            const int need = std::min (nLat, ci * latStep + latReach + 1);
            if (latDone < need)
            {
                const double p = target + (double) (latDone * latQ - S);
                lat[latDone] = latIn ? lerp<M> (L, p) + lerp<M> (R, p) : src<M> (L, p) + src<M> (R, p);
                ++latDone; units += 2;
                return;
            }
        }
        const int d = -S + ci * ds;
        const double cand = target + d;
        units += candUnits;
        if (++ci >= nCand) searching = false;
        if (cand < srcBegin) return;
        float score = 0.0f, e2 = 1.0e-9f;
        if (! useLat)                                           // (a pitch too high for the lattice) read every point
        {
            int k = 0;
            for (int j = 0; j < H; j += js, ++k)
            {
                const float b = src<M> (L, cand + j * pitch) + src<M> (R, cand + j * pitch);
                score += a[k] * b; e2 += b * b;
            }
        }
        else
        {
            // [unitfix2] every candidate reads the source on one lattice (step q) around the target: the mono sum
            // L + R is read once per lattice point (~600 for the low band at pitch 1) instead of once per candidate
            // and point (~45 000); pitch 1: the candidates' points are lattice points; other pitches: linear between
            // neighbours (q = 1 high band, 4 low band).
            const int ci0 = ci - 1;
            const float* m = lat + ci0 * latStep;
#if STRETCH_SEQ_SUMS     // tools/stretch_exact_test: the old summation order (pitch 1 = the old search, bit for bit)
            if (latFrac)
                for (int k = 0; k < na; ++k)
                {
                    const float* q = m + latOff[k];
                    const float b = q[0] + (q[1] - q[0]) * latFr[k];
                    score += a[k] * b; e2 += b * b;
                }
            else
                for (int k = 0; k < na; ++k)
                {
                    const float b = m[latOff[k]];
                    score += a[k] * b; e2 += b * b;
                }
#else
            // four partial sums: the sums are latency bound (a Cortex-A9 VMLA waits ~8 cycles for the previous)
            float s0 = 0, s1 = 0, s2 = 0, s3 = 0, q0 = 0, q1 = 0, q2 = 0, q3 = 0;
            int k = 0;
            if (latFrac)
            {
                auto at = [&] (int i) { const float* q = m + latOff[i]; return q[0] + (q[1] - q[0]) * latFr[i]; };
                for (; k + 4 <= na; k += 4)
                {
                    const float b0 = at (k), b1 = at (k + 1), b2 = at (k + 2), b3 = at (k + 3);
                    s0 += a[k] * b0; s1 += a[k + 1] * b1; s2 += a[k + 2] * b2; s3 += a[k + 3] * b3;
                    q0 += b0 * b0; q1 += b1 * b1; q2 += b2 * b2; q3 += b3 * b3;
                }
                for (; k < na; ++k) { const float b = at (k); s0 += a[k] * b; q0 += b * b; }
            }
            else
            {
#if STRETCH_NEON
                if (latStride == 2)                             // pitch 1 (both bands): every other lattice point
                {
                    float32x4_t vs = vdupq_n_f32 (0.0f), vq = vdupq_n_f32 (0.0f);
                    for (; k + 4 <= na; k += 4)
                    {
                        const float32x4_t b = vld2q_f32 (m + 2 * k).val[0], av = vld1q_f32 (a + k);
                        vs = vmlaq_f32 (vs, av, b); vq = vmlaq_f32 (vq, b, b);
                    }
                    s0 = vgetq_lane_f32 (vs, 0); s1 = vgetq_lane_f32 (vs, 1); s2 = vgetq_lane_f32 (vs, 2); s3 = vgetq_lane_f32 (vs, 3);
                    q0 = vgetq_lane_f32 (vq, 0); q1 = vgetq_lane_f32 (vq, 1); q2 = vgetq_lane_f32 (vq, 2); q3 = vgetq_lane_f32 (vq, 3);
                }
#endif
                for (; k + 4 <= na; k += 4)
                {
                    const float b0 = m[latOff[k]], b1 = m[latOff[k + 1]], b2 = m[latOff[k + 2]], b3 = m[latOff[k + 3]];
                    s0 += a[k] * b0; s1 += a[k + 1] * b1; s2 += a[k + 2] * b2; s3 += a[k + 3] * b3;
                    q0 += b0 * b0; q1 += b1 * b1; q2 += b2 * b2; q3 += b3 * b3;
                }
                for (; k < na; ++k) { const float b = m[latOff[k]]; s0 += a[k] * b; q0 += b * b; }
            }
            score = (s0 + s1) + (s2 + s3); e2 += (q0 + q1) + (q2 + q3);
#endif
        }
        score /= std::sqrt (e1 * e2);
        if (score > bestScore) { bestScore = score; best = cand; }
    }

    // [opt] Hann window of length n = 2h: shared tables for the app's two hops (1024 / 2048), filled at program start;
    // any other hop (Mac tests) gets its own copy in `own`
    const float* hann (int n)
    {
        if (n == 2 * 1024) return hannTables().w1;
        if (n == 2 * 2048) return hannTables().w2;
        if (! own) own.reset (new float[NMAX]);                 // never in the app (its hops are 1024 / 2048)
        fillHann (own.get(), n);
        return own.get();
    }
    static void fillHann (float* w, int n) { for (int i = 0; i < n; ++i) w[i] = 0.5f - 0.5f * std::cos (6.283185307f * (float) i / (float) n); }
    struct HannTables { float w1[2 * 1024], w2[2 * 2048]; HannTables() { fillHann (w1, 2 * 1024); fillHann (w2, 2 * 2048); } };
    static const HannTables& hannTables() { return kHann; }
    static const HannTables kHann;
    std::unique_ptr<float[]> own;

    Chan L, R;                                                  // [pcm] (was two float pointers)
    int mode = 0;                                               // [pcm] Src::mode()
    double srcBegin = 0, srcEnd = 0, timeRate = 1, pitch = 1;
    double nominal = 0;                                         // nominal source position of the next grain
    double prevStart = 0, curStart = 0;                         // grain k-1 / grain k start (source samples)
    bool prevOk = false, curOk = false, finished = true;
    int hop = 0, inHop = 0;                                     // hop k, samples of it output
    // the running search for grain k+1
    double natural = 0, best = 0;
    float bestScore = 0, e1 = 0;
    float a[HMAX / 4] {};
    bool searching = false;
    int ci = 0, na = 0, nCand = 0, ds = 4, js = 8;
    static constexpr int LAT = 6144;                            // [unitfix2] search lattice (see setupLattice)
    float lat[LAT] {};
    float latFr[HMAX / 4] {};
    int latOff[HMAX / 4] {};
    int latStride = 0;                                          // 2: candidate points = every other lattice point
    int latDone = 0, nLat = 0, latQ = 1, latStep = 1, latReach = 1, nPts = 0, candUnits = 1;
    long units = 0, unitsTotal = 0;
    bool useLat = false, latFrac = false, spanIn = false, latIn = false;
    const float* window = nullptr;
};

inline const WsolaVoice::HannTables WsolaVoice::kHann;

// Two-band stretch: the region is split once (zero-phase, low + high == original) at ~150 Hz; the low band is stretched
// with long grains (bass stays in tune), the high band with short grains (drum hits stay tight), then summed.
class TwoBandStretch
{
public:
    void start (const float* lowL, const float* lowR, const float* highL, const float* highR,
                double begin, double end, double timeRate, double pitch)
    {
        low.start (lowL, lowR, begin, end, timeRate, pitch, 2048, 1400);
        high.start (highL, highR, begin, end, timeRate, pitch, 1024, 384);
    }
    void render (float* L, float* R, int n, float gL, float gR) { low.render (L, R, n, gL, gR); high.render (L, R, n, gL, gR); }
    bool isFinished() const { return low.isFinished() && high.isFinished(); }
private:
    WsolaVoice low, high;
};

// Zero-phase split of one channel into low/high (high = x - low): 1-pole low-pass run forward and backward, twice.
inline void splitBands (const float* x, float* low, float* high, int n, double sampleRate, double fc = 150.0)
{
    const float a = (float) std::exp (-2.0 * 3.14159265358979 * fc / sampleRate);
    for (int i = 0; i < n; ++i) low[i] = x[i];
    for (int pass = 0; pass < 2; ++pass)
    {
        float z = 0.0f;
        for (int i = 0; i < n; ++i) { z = low[i] + a * (z - low[i]); low[i] = z; }
        z = 0.0f;
        for (int i = n - 1; i >= 0; --i) { z = low[i] + a * (z - low[i]); low[i] = z; }
    }
    for (int i = 0; i < n; ++i) high[i] = x[i] - low[i];
}

// [pcm] the low band of channel c of a (native) sample: splitBands' low, bit for bit (the high band = x - low is read
// where it is needed: WsolaVoice::Src::high)
inline void splitLow (const pcm::View& x, int c, float* low, int n, double sampleRate, double fc = 150.0)
{
    const float a = (float) std::exp (-2.0 * 3.14159265358979 * fc / sampleRate);
    x.read (c, 0, n, low);
    for (int pass = 0; pass < 2; ++pass)
    {
        float z = 0.0f;
        for (int i = 0; i < n; ++i) { z = low[i] + a * (z - low[i]); low[i] = z; }
        z = 0.0f;
        for (int i = n - 1; i >= 0; --i) { z = low[i] + a * (z - low[i]); low[i] = z; }
    }
}

// Hit positions (source samples) for transient locking: energy jumps in 256-sample blocks, at least 40 ms apart.
// [pcm] L / R = anything with float operator[] (float pointers, or a native sample's reader below)
template <class Ch>
inline std::vector<double> findOnsetsT (const Ch& l, const Ch& r, int n, double sampleRate)
{
    const int B = 256;
    std::vector<float> e;
    for (int i = 0; i + B <= n; i += B)
    {
        float s = 0.0f;
        for (int j = i; j < i + B; ++j) s += l[j] * l[j] + r[j] * r[j];
        e.push_back (s);
    }
    float peak = 1.0e-12f;
    for (float v : e) peak = std::max (peak, v);
    std::vector<double> out;
    const double minGap = 0.040 * sampleRate;
    for (size_t k = 3; k < e.size(); ++k)
    {
        const float before = (e[k - 1] + e[k - 2] + e[k - 3]) / 3.0f;
        if (e[k] > 0.01f * peak && e[k] > 4.0f * before + 1.0e-9f)
        {
            // refine inside the block: first sample above 30 % of the block's peak
            const int b0 = (int) k * B;
            float bp = 0.0f;
            for (int j = b0; j < b0 + B; ++j) bp = std::max (bp, std::abs (l[j]) + std::abs (r[j]));
            int at = b0;
            while (at < b0 + B && std::abs (l[at]) + std::abs (r[at]) < 0.3f * bp) ++at;
            const double pos = std::max (0, at - 32);
            if (out.empty() || pos - out.back() > minGap) out.push_back (pos);
        }
    }
    return out;
}
inline std::vector<double> findOnsets (const float* l, const float* r, int n, double sampleRate) { return findOnsetsT (l, r, n, sampleRate); }
struct PcmChan { const void* p; int fmt; float operator[] (int64_t i) const { return pcm_at (p, fmt, i); } };   // [pcm]
inline std::vector<double> findOnsets (const pcm::View& x, int n, double sampleRate)
{
    if (x.fmt == pcm::F32) return findOnsetsT (x.floats (0), x.floats (1), n, sampleRate);
    return findOnsetsT (PcmChan { x.raw (0), x.fmt }, PcmChan { x.raw (1), x.fmt }, n, sampleRate);
}

// Transient-locked stretch of one band: the region is cut at the hits; each piece is stretched on its own (WSOLA,
// attack unfaded) and placed exactly where the stretched timeline puts its hit; pieces join with a 5 ms crossfade.
// A piece never reads past the next hit, so pitched-up drums cannot double their attacks.
class LockedStretch
{
public:
    void start (const float* l, const float* r, const std::vector<double>* hits, double begin, double end,
                double timeRate_, double pitch_, int h, int s, bool audible_ = true)
    {
        start (WsolaVoice::Src::band (l, r), hits, begin, end, timeRate_, pitch_, h, s, audible_);
    }
    void start (const WsolaVoice::Src& src_, const std::vector<double>* hits, double begin, double end,          // [pcm]
                double timeRate_, double pitch_, int h, int s, bool audible_ = true)
    {
        src = src_; timeRate = timeRate_; pitch = pitch_; H = h; S = s; regionEnd = end; audible = audible_;
        // [opt] the cuts = begin, the hits inside (begin + 1, end - 1), end; read in place from `hits` (no copy: this
        // runs on the audio thread). findOnsets returns rising positions, so the hits inside are one run.
        hitv = hits; cutBegin = begin; cutEnd = end; hit0 = 0; nCuts = 2;
        if (hits)
        {
            const int nh = (int) hits->size();
            while (hit0 < nh && ! ((*hits)[(size_t) hit0] > begin + 1)) ++hit0;
            for (int k = hit0; k < nh && (*hits)[(size_t) k] < end - 1; ++k) ++nCuts;
        }
        seg = -1; cur = 0; done = false; xf = 0;
        nextSegment();
    }
    bool isFinished() const { return done; }

    void render (float* outL, float* outR, int n, float gL, float gR)
    {
        int i = 0;
        while (i < n && ! done)
        {
            if (posInSeg >= segLenOut && ! nextSegment()) break;
            const int take = (int) std::min<long> ((long) (n - i), segLenOut - posInSeg);
            float aL[64] = {}, aR[64] = {}, bL[64] = {}, bR[64] = {};
            const int m = std::min (take, 64);
            v[cur].render (aL, aR, m, 1.0f, 1.0f);
            if (xf > 0) v[1 - cur].render (bL, bR, m, 1.0f, 1.0f);
            for (int k = 0; k < m; ++k)
            {
                float fa = 1.0f, fb = 0.0f;
                if (xf > 0) { fa = 1.0f - (float) xf / XF; fb = (float) xf / XF; --xf; }
                outL[i + k] += (aL[k] * fa + bL[k] * fb) * gL;
                outR[i + k] += (aR[k] * fa + bR[k] * fb) * gR;
            }
            i += m; posInSeg += m;
        }
    }
    // [opt] a note that can never be heard (started with audible = false): the same piece / crossfade timing as
    // render(), so isFinished() turns true in the same block, without any WSOLA work
    void skip (int n)
    {
        int i = 0;
        while (i < n && ! done)
        {
            if (posInSeg >= segLenOut && ! nextSegment()) break;
            const int m = (int) std::min<long> ((long) std::min (n - i, 64), segLenOut - posInSeg);
            xf = std::max (0, xf - m);
            i += m; posInSeg += m;
        }
    }

private:
    static constexpr int XF = 220;                          // 5 ms crossfade between pieces

    bool nextSegment()
    {
        ++seg;
        if (seg + 1 >= nCuts) { done = true; return false; }
        const double a = cut (seg), b = cut (seg + 1);
        // output length of this piece = where the stretched timeline puts the next hit
        const long startOut = (long) std::llround ((a - cutBegin) / timeRate);
        const long endOut = (long) std::llround ((b - cutBegin) / timeRate);
        segLenOut = std::max (1L, endOut - startOut);
        posInSeg = 0;
        if (seg > 0) { cur = 1 - cur; xf = XF; }            // previous piece fades out over 5 ms
        // the piece may run on a little past its end so the crossfade has material; it never reads the next hit
        if (audible) v[cur].start (src, a, std::min (regionEnd, b + XF * pitch), timeRate, pitch, H, S);
        return true;
    }

    double cut (int k) const { return k == 0 ? cutBegin : k == nCuts - 1 ? cutEnd : (*hitv)[(size_t) (hit0 + k - 1)]; }

    WsolaVoice::Src src;                                    // [pcm]
    const std::vector<double>* hitv = nullptr;
    double cutBegin = 0, cutEnd = 0;
    int hit0 = 0, nCuts = 2;
    double timeRate = 1, pitch = 1, regionEnd = 0;
    int H = 1024, S = 384, seg = -1, cur = 0, xf = 0;
    long segLenOut = 0, posInSeg = 0;
    bool done = true, audible = true;
    WsolaVoice v[2];
};

// Both bands transient-locked on the same hits.
class LockedTwoBand
{
public:
    void start (const float* lowL, const float* lowR, const float* highL, const float* highR, const std::vector<double>* hits,
                double begin, double end, double timeRate, double pitch, bool audible = true)
    {
        low.start (lowL, lowR, hits, begin, end, timeRate, pitch, 2048, 1400, audible);
        high.start (highL, highR, hits, begin, end, timeRate, pitch, 1024, 384, audible);
    }
    // [pcm] the app's form: only the low band is stored; the high band = the sample x - low, read on the fly
    void start (const float* lowL, const float* lowR, const pcm::View& x, const std::vector<double>* hits,
                double begin, double end, double timeRate, double pitch, bool audible = true)
    {
        low.start (WsolaVoice::Src::band (lowL, lowR), hits, begin, end, timeRate, pitch, 2048, 1400, audible);
        high.start (WsolaVoice::Src::high (lowL, lowR, x), hits, begin, end, timeRate, pitch, 1024, 384, audible);
    }
    void render (float* L, float* R, int n, float gL, float gR) { low.render (L, R, n, gL, gR); high.render (L, R, n, gL, gR); }
    void skip (int n) { low.skip (n); high.skip (n); }                    // [opt] see LockedStretch::skip
    bool isFinished() const { return low.isFinished() && high.isFinished(); }
private:
    LockedStretch low, high;
};
