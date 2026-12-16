// [fxstock] CHORUS, FLANGER, PHASER (stock insert bank 0, 1, 8). Our own DSP after stock's behaviour:
#pragma once
#include "StockDsp.h"

namespace fx::stock
{
// [fxstock2] stock's sync tables (emulator 2026-11-26: SYNC on, RATE swept detent by detent; the stored value is the
// index / (n - 1), saved .prj; SYNC toggles convert at the tempo: 9.5 Hz -> 1/4 -> 8.0 Hz at 120 BPM). Shown as
// num/den, the cycle length in beats (quarter notes): 1/1 = one beat = 2 Hz at 120 BPM, 16/1 = 16 beats.
inline const float kChorusSync[10] = { 16, 8, 4, 2, 1, 0.75f, 0.5f, 0.25f, 0.125f, 0.0625f };
inline const float kFlangerSync[7] = { 64, 32, 16, 8, 4, 2, 1 };
inline const float kPhaserSync[12] = { 64, 32, 16, 8, 4, 2, 1, 0.75f, 0.5f, 0.25f, 0.125f, 0.0625f };

// ---------------------------------------------------------------------------------------------------------------------
// Modulated delay (chorus / flanger core). Stock: delay(t) = off + amp * lfo, amp = WIDTH% * DELAY ms * 0.5 (in
// samples), off = amp + 0.2 sample, so the tap sweeps 0.2 .. WIDTH% * DELAY ms; L and R LFOs differ by PHASE.
// Output = dry + MIX * wet (stock sets dry gain 1.0, wet gain MIX). Ours: Hermite taps (stock: linear) and per-sample
// ramped depth, so knob moves and LFO steps do not zipper.
class ModDelayUnit : public StockUnit
{
public:
    ModDelayUnit (const TypeInfo& t, bool flanger) : StockUnit (t), isFlanger (flanger) {}
    void prepare (double sampleRate, int mb) override
    {
        sr = sampleRate; maxBlock = mb;
        line.allocate ((int) (sr * 0.012) + 8);   // chorus max 10 ms, flanger max 7 ms
        reset();
    }
    void reset() override { line.clear(); phase = 0.25f; fbL = fbR = 0; depth.snap (targetDepth()); mix.snap (norm[5]); quiet = false; sinceLoud = 0; }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        // [opt] idle early-out (StockDsp.h). CHORUS (no feedback) is exact: after a buffer length of zero input its line
        // holds only zeros, the write position is all that moves. FLANGER: its feedback carries kAntiDenormal, so it
        // idles once nothing above -120 dBFS went into the line for a buffer length.
        const bool z = allZero (l, r, n);
        if (quiet && z)
        {
            FX_OPT_IDLE();
            for (int s = 0; s < n; s += kCtl) { depth.set (targetDepth()); depth.end(); mix.set (norm[5]); mix.end(); }
            for (int i = 0; i < n; ++i) { phase += inc; if (phase >= 1.0f) phase -= 1.0f; }
            line.w = (line.w + n) & line.mask;
            return;
        }
        quiet = false;
        float loud = 0.0f;
        const float ph = phaseOffset;
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            depth.set (targetDepth()); depth.begin (m); mix.set (norm[5]); mix.begin (m);
            for (int i = 0; i < m; ++i)
            {
                const float a = depth.next(), g = mix.next();
                const float dL = 1.2f + a * (1.0f + sinCycle (phase)), dR = 1.2f + a * (1.0f + sinCycle (phase + ph));
                phase += inc; if (phase >= 1.0f) phase -= 1.0f;
                const float xl = l[s + i], xr = r[s + i];
                line.push (xl + fbL, xr + fbR);
                const float wl = line.readHermite (line.bufL, dL + 1.0f), wr = line.readHermite (line.bufR, dR + 1.0f);
                if (isFlanger) { fbL = wl * fb + kAntiDenormal; fbR = wr * fb + kAntiDenormal; if (z) loud = std::max (loud, absMax (fbL, fbR)); }
                l[s + i] = xl + g * wl; r[s + i] = xr + g * wr;
            }
            depth.end(); mix.end();
        }
        // (chorus: loud stays 0 - what it pushes is exactly the zero input)
        if (z && loud < kQuiet) { sinceLoud += n; quiet = sinceLoud > line.mask; } else sinceLoud = 0;
    }
protected:
    float targetDepth() const { return amp; }
    void update()
    {
        dirty = false;
        // RATE (slot 0): free = stock index range * scale; sync = beats from the sync table at the project tempo
        float hz;
        if (raw[6] != 0)
        {
            const SyncTable t = isFlanger ? SyncTable { kFlangerSync, 7 } : SyncTable { kChorusSync, 10 };
            hz = (float) (bpm / 60.0) / syncBeats (t, norm[0]);
        }
        else hz = isFlanger ? 0.01f * stepIndex (norm[0], 1, 101)
                            : 0.1f * stepIndex (norm[0], 1, 101);
        inc = hz / (float) sr;
        const float widthPct = (float) stepIndex (norm[1], 0, 101);                      // 0..100 %
        const float phaseDeg = (float) stepIndex (norm[2], 0, 181);                      // 0..180 degrees
        const float delayMs = isFlanger ? 0.1f * stepIndex (norm[3], 1, 71)
                                        : 0.1f * stepIndex (norm[3], 10, 101);
        amp = widthPct * delayMs * 0.01f * (float) sr * 0.001f * 0.5f;
        phaseOffset = phaseDeg / 360.0f;   // UNVERIFIED unit: stock passes PHASE/180 to its LFO's phase setter
        if (isFlanger) fb = 0.01f * (float) stepIndex (norm[4], 0, 100);
    }
    DelayLine line;
    Ramp depth, mix;
    float phase = 0, inc = 0, amp = 0, phaseOffset = 0, fb = 0, fbL = 0, fbR = 0;
    bool isFlanger, quiet = false;
    int sinceLoud = 0;
};

// slot names are stock's tree keys; ParamInfo.name = stock's dock label text
inline Unit* createChorus();
inline Unit* createFlanger();
inline Unit* createPhaser();

inline const TypeInfo kChorusType {
    "Chorus", "CHORUS", 7,
    // defaults = stock's values on select (untouched CHORUS row of "Demo 01 ... stockfx.prj": 19/99, 1, 0, 0, 0, 0)
    { { "RATE", 1, 100, 20, "" },            // ChorusRate      0.1..10.0 Hz (sync: 10 note values)
      { "WIDTH", 0, 100, 100, "" },          // ChorusWidth     %
      { "PHASE", 0, 180, 0, "" },            // ChorusPhase     degrees
      { "DELAY", 10, 100, 10, "" },          // ChorusDelay     x0.1 ms
      { "", 0, 99, 0, "" },                  // "FlangerFeedback" (stock's key and 0..99 grid, ignored by the chorus DSP)
      { "MIX RATIO", 0, 100, 0, "" },        // ChorusMixRatio (stock selects with MIX 0)
      { "SYNC", 0, 1, 0, "bSync" } },
    createChorus };

inline const TypeInfo kFlangerType {
    "Flanger", "FLANGER", 7,
    { { "RATE", 1, 100, 20, "" },            // FlangerRate     0.01..1.00 Hz (sync: 7 note values); [fxstock2] stock 0.20
      { "WIDTH", 0, 100, 100, "" },
      { "PHASE", 0, 180, 0, "" },            // key spelled "FlangersPhase" by stock
      { "DELAY", 1, 70, 1, "" },             // x0.1 ms ([fxstock2] stock 0.1)
      { "FEEDBACK", 0, 99, 0, "" },          // % ([fxstock2] stock 0)
      { "MIX RATIO", 0, 100, 0, "" },        // [fxstock2] stock selects dry (MIX 0)
      { "SYNC", 0, 1, 0, "bSync" } },
    createFlanger };

inline Unit* createChorus() { return new ModDelayUnit (kChorusType, false); }
inline Unit* createFlanger() { return new ModDelayUnit (kFlangerType, true); }

// ---------------------------------------------------------------------------------------------------------------------
// tan-domain  t = tLow + (tHigh - tLow) * lfo^3, a = (t - 1)/(t + 1), recomputed per block and ramped), feedback
// itself is (input + all-pass)/2 to make notches. UNVERIFIED: stage count (6 here), how WIDTH sets tLow.
class PhaserUnit : public StockUnit
{
public:
    static constexpr int kStages = 6;
    PhaserUnit (const TypeInfo& t) : StockUnit (t) {}
    void prepare (double sampleRate, int mb) override { sr = sampleRate; maxBlock = mb; dirty = true; reset(); }
    void reset() override
    {
        std::memset (zl, 0, sizeof (zl)); std::memset (zr, 0, sizeof (zr)); fbl = fbr = 0; phase = 0.25f;
        if (dirty) update();
        aL = aR = coefAt (phase); mixR.snap (norm[5]); quiet = false;
    }
    void process (float* l, float* r, int n) override
    {
        if (dirty) update();
        const bool z = allZero (l, r, n);                                   // [opt] idle early-out (StockDsp.h)
        const bool skip = quiet && z;
        if (skip) FX_OPT_IDLE();
        for (int s = 0; s < n; s += kCtl)
        {
            const int m = std::min (kCtl, n - s);
            phase += inc * (float) m; phase -= std::floor (phase);
            const float tl = coefAt (phase), tr = coefAt (phase + phaseOff);
            if (skip) { mixR.set (norm[5]); mixR.end(); aL = tl; aR = tr; continue; }   // the sweep keeps moving
            const float dl = (tl - aL) / (float) m, dr = (tr - aR) / (float) m;
            mixR.set (norm[5]); mixR.begin (m);
            for (int i = 0; i < m; ++i)
            {
                aL += dl; aR += dr;
                const float g = mixR.next();
                const float xl = l[s + i], xr = r[s + i];
                float yl = xl + fbl * fb, yr = xr + fbr * fb;
                for (int k = 0; k < kStages; ++k)
                {
                    const float ol = aL * yl + zl[k]; zl[k] = yl - aL * ol; yl = ol;
                    const float orr = aR * yr + zr[k]; zr[k] = yr - aR * orr; yr = orr;
                }
                fbl = yl + kAntiDenormal; fbr = yr + kAntiDenormal;
                l[s + i] = xl * (1.0f - g) + g * 0.5f * (xl + yl);
                r[s + i] = xr * (1.0f - g) + g * 0.5f * (xr + yr);
            }
            mixR.end(); aL = tl; aR = tr;
        }
        if (skip) return;
        if (z)
        {
            float mx = absMax (fbl, fbr);
            for (int k = 0; k < kStages; ++k) mx = std::max (mx, absMax (zl[k], zr[k]));
            quiet = mx < kQuietState;
        }
        else quiet = false;
    }
private:
    float coefAt (float ph) const
    {
        const float u = 0.5f + 0.5f * sinCycle (ph), t = tLow + (tHigh - tLow) * u * u * u;
        return (t - 1.0f) / (t + 1.0f);
    }
    void update()
    {
        dirty = false;
        float hz;
        if (raw[6] != 0) hz = (float) (bpm / 60.0) / syncBeats ({ kPhaserSync, 12 }, norm[0]);
        else hz = 0.01f * stepIndex (norm[0], 1, 1001);
        inc = hz / (float) sr;
        const float topHz = std::min (300.0f * std::pow (60.0f, stepIndex (norm[3], 0, 257) / 256.0f), (float) sr * 0.45f);
        const float width = 0.01f * stepIndex (norm[1], 0, 101);
        const float lowHz = std::max (20.0f, topHz * std::pow (0.01f, width));        // UNVERIFIED: WIDTH = sweep span (0..2 decades)
        tHigh = std::tan (kPi * topHz / (float) sr); tLow = std::tan (kPi * lowHz / (float) sr);
        phaseOff = 0.5f * (stepIndex (norm[2], 0, 181) / 180.0f);
        fb = 0.01f * stepIndex (norm[4], 0, 100);
    }
    float zl[kStages] {}, zr[kStages] {}, fbl = 0, fbr = 0, phase = 0, inc = 0, aL = 0, aR = 0;
    float tLow = 0.01f, tHigh = 0.1f, phaseOff = 0, fb = 0;
    Ramp mixR;
    bool quiet = false;
};

inline const TypeInfo kPhaserType {
    "FxType_Phaser", "PHASER", 7,
    { { "RATE", 1, 1000, 200, "" },          // 0.01..10.00 Hz (sync: 12 note values); [fxstock2] stock 2.00
      { "WIDTH", 0, 100, 100, "" },
      { "PHASE", 0, 180, 0, "" },
      { "FREQUENCY", 0, 256, 256, "" },    // 300 Hz * 60^(v/256) = 300..18000 Hz ([fxstock2] stock 18000)
      { "FEEDBACK", 0, 99, 0, "" },   // [fxstock2] stock 0
      { "MIX RATIO", 0, 100, 0, "" },   // [fxstock2] stock 0
      { "SYNC", 0, 1, 0, "bSync" } },
    createPhaser };
inline Unit* createPhaser() { return new PhaserUnit (kPhaserType); }
}
