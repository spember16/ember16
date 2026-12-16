// [fxvis] The FX page / SELECT FX picker models filled from an effect's type and values: JUCE-free, so the app
// (pages/FxPages.h) and the Mac renderers (tools/render_fxpicker.cpp) draw exactly the same thing.
//   - knobs 1-6 = params 0..5 at their stored slot (stock: knob position = slot, gaps stay empty: DELAY 1,2,3,6;
//     [fixes] COMPRESSOR is the exception, stock's order via knobSlot),
//     SHIFT held = params 6..11; SHIFT marker + a dot under every knob position that has a SHIFT parameter;
//   - a step held: the shown values are that step's locks; lock frame on the label + red dot on the knob;
//   - SYNC button only where the effect's tempo sync does something on its own (see syncButton);
//   - EQ / filter response picture from Def::response (computed here, on the UI thread, when the page refreshes:
//     knob edit, step hold, SHIFT, track change; never per audio block or per frame);
//   - the picker: stock's 11 tiles on page 1 exactly as stock, every other tile (ours) on page 2+ with a marker.
#pragma once
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
extern "C" {
#include "../../../src/fxpage.h"
}
#include "Registry.h"
#include "FxHost.h"
#include "FxIcon.h"
#include "Units.h"                     // [uipolish] value text style

namespace fxvis
{
constexpr int32_t kNoLock = INT32_MIN;          // lockVal[i]: no lock on the held step (or no step held)

inline bool isSyncFlag (const fx::ParamInfo& p) { return p.treeKey != nullptr && ! std::strcmp (p.treeKey, "bSync"); }

// [uipolish] C3: a list-type param of our effects (TRANSIENT CLIP): both ends format as words ("OFF" / "ON"), not a
// number and not the SYNC flag (that is the SYNC button). User rule: a pick from a list = a page box opening a
// drop-down (FXCTL_LIST), never a knob; it leaves the knob row / dock (like 2 BAND EQ's TYPE boxes: no step lock).
inline uint32_t listMaskOf (const fx::TypeInfo& ty)
{
    uint32_t m = 0;
    const auto* x = fx::extra (ty.treeName);
    if (! fx::isOurs (&ty) || x == nullptr || x->format == nullptr) return 0;
    for (int i = 0; i < ty.numParams && i < 32; ++i)
    {
        if (! ty.params[i].name[0] || isSyncFlag (ty.params[i])) continue;
        int a[fx::kMaxParams] {};
        char lo[24] {}, hi[24] {};
        x->format (lo, i, ty.params[i].minValue, a, 120.0);
        x->format (hi, i, ty.params[i].maxValue, a, 120.0);
        auto word = [] (const char* s) { return s[0] >= 'A' && s[0] <= 'Z'; };
        if (word (lo) && word (hi)) m |= 1u << i;
    }
    return m;
}
inline bool listParam (const fx::TypeInfo& ty, int i)
{
    // per-type mask, worked out once (UI thread: knobParam / pageControl run on every live frame)
    static const fx::TypeInfo* key[64] {};
    static uint32_t mask[64] {};
    static int n = 0;
    if (i < 0 || i >= ty.numParams || i >= 32) return false;
    for (int k = 0; k < n; ++k) if (key[k] == &ty) return (mask[k] >> i & 1u) != 0;
    const uint32_t m = listMaskOf (ty);
    if (n < 64) { key[n] = &ty; mask[n] = m; ++n; }
    return (m >> i & 1u) != 0;
}
inline bool hasListParam (const fx::TypeInfo& ty)
{
    for (int i = 0; i < ty.numParams; ++i) if (listParam (ty, i)) return true;
    return false;
}
// [fxstock2] stock's on-page controls per type (src/fxpage.h FXCTL_*); their params (6, 7) leave the SHIFT knob layer:
// one editor per value (stock reaches them only on the page)
inline int pageControl (const fx::TypeInfo& ty)
{
    if (hasListParam (ty)) return FXCTL_LIST;                       // [uipolish]
    if (&ty == &fx::stock::kEq2BandType) return FXCTL_EQ;
    if (&ty == &fx::stock::kMultiModeFilterType) return FXCTL_MMF;
    if (&ty == &fx::stock::kLoFiType) return FXCTL_LOFI;
    if (&ty == &fx::stock::kCompressorType) return FXCTL_COMP;
    if (&ty == &fx::stock::kDuckerType) return FXCTL_DUCK;
    if (&ty == &fx::stock::kLimiterType) return FXCTL_LIM;          // [unitfix3] GR meter (ours)
    return FXCTL_NONE;
}
// stock's page title (G8: the picker tiles keep FILTER / 2 BAND EQ)
inline const char* pageName (const fx::TypeInfo& ty)
{
    if (&ty == &fx::stock::kEq2BandType) return "2 BAND EQ";
    if (&ty == &fx::stock::kMultiModeFilterType) return "MULTI MODE FILTER";
    return ty.displayName;
}
// [fixes] knob position k (0..5) -> stored param slot. Identity (knob position = slot) except COMPRESSOR, which shows
// stock's order RATIO, ATTACK, RELEASE, THRESHOLD, GAIN, MIX RATIO (stock_compressor.png; user 2026-11-26: the one
// exception to "knob order never changes"). Only the page / dock placement moves: the stored slots, tree keys, step-lock
// lanes / ids and LFO dest offsets stay keyed by the param slot (THRESHOLD = slot 0 = offset 32 = lock id 0x17).
inline int knobSlot (const fx::TypeInfo& ty, int k)
{
    static const signed char kComp[6] = { 1, 2, 3, 0, 4, 5 };
    static const signed char kDist[6] = { 0, 2, 3, 1, 4, 5 };     // [unitfix] stored DRIVE TONE LO HI DYN MIX, knobs DRIVE LO HI TONE DYN MIX
    if (&ty == &fx::stock::kCompressorType && k >= 0 && k < 6) return kComp[k];
    if (&ty == &fx::stock::kDistortionType && k >= 0 && k < 6) return kDist[k];
    return k;
}
inline bool knobParam (const fx::TypeInfo& ty, int i)
{
    return i >= 0 && i < ty.numParams && ty.params[i].name[0] && ! isSyncFlag (ty.params[i]) && ! listParam (ty, i)   // [uipolish]
        && ! (i >= 6 && pageControl (ty) != FXCTL_NONE && pageControl (ty) != FXCTL_LIST);
}
inline bool syncOn (const fx::TypeInfo& ty, const int32_t* all)
{
    if (all == nullptr) return false;
    for (int i = 0; i < ty.numParams; ++i) if (isSyncFlag (ty.params[i])) return all[i] != 0;
    return false;
}
// a stock param that steps through a note table while SYNC is on (fx::stock::syncSpec)
inline bool syncStepped (const fx::TypeInfo& ty, int k, const int32_t* all)
{
    fx::stock::SyncSpec sp;
    return syncOn (ty, all) && fx::stock::syncSpec (&ty, k, sp);
}

// [unitfix3] knob steps (user 2026-11-27, option C): fine when turned SLOWLY, coarse when turned quickly - the speed
// picks the step, no button needed; on a type WITHOUT a SHIFT layer SHIFT also forces fine (bonus; on layered types
// SHIFT keeps showing params 6..11). Units = the panel's detents after stock's encoder acceleration (enc_fast,
// src/encaccel.h: a very fast flick still multiplies on top). Speed: KnobSpeed below, from the raw detents' timing:
// t = 0 at <= 6 detents a second, 1 at >= 40, log in between; the step goes geometrically from fine (t 0) to coarse (t 1).
//   - linear: fine = range / 1000 (at least 1: 0..100 and 0..1000 knobs move 1 per slow detent), coarse = range / 30
//     (full range in ~30 quick detents, 1-1.5 turns), never below fine (BIT DEPTH 0..17: 1 at any speed).
//   - time knobs with a wide range (DUCKER ATTACK / RELEASE, COMPRESSOR ATTACK / RELEASE, LIMITER RELEASE):
//     proportional, fine max (2.5 % of the value, range / 4000), coarse max (25 %, range / 400): DUCKER RELEASE
//     0.1 ms .. 8 s in ~25 quick detents, 0.5 ms a slow detent around 20 ms.
//   - stock grid knobs (DUCKER CURVE 5s, DISTORTION DRIVE 1.0s, fx::stock::gridSteps): 1 grid point slow, 2 fast.
//   - SYNC note tables (RATE / TIME with SYNC on): one entry per detent at any speed (stock).
inline bool timeKnob (const fx::TypeInfo& ty, int k)
{
    if (&ty == &fx::stock::kDuckerType) return k == 0 || k == 2;
    if (&ty == &fx::stock::kCompressorType) return k == 2 || k == 3;
    if (&ty == &fx::stock::kLimiterType) return k == 2;
    return false;
}
// speed 0 (slow = fine) .. 1 (quick = coarse) of one knob from its raw detents (UI thread, every panel poll)
struct KnobSpeed
{
    double last = -1.0;
    float rate = 0.0f;                         // detents a second, smoothed
    float update (int rawDetents, double nowSec)
    {
        if (rawDetents == 0) return speed();
        const double dt = last < 0.0 ? 1.0 : nowSec - last;
        last = nowSec;
        const int n = rawDetents < 0 ? -rawDetents : rawDetents;
        if (dt > 0.25) rate = 0.0f;                                    // a pause: the next detent is a slow one
        else rate = 0.5f * rate + 0.5f * (float) (n / std::max (dt, 0.002));
        return speed();
    }
    float speed() const
    {
        if (rate <= 6.0f) return 0.0f;
        if (rate >= 40.0f) return 1.0f;
        return (float) (std::log (rate / 6.0) / std::log (40.0 / 6.0));
    }
};
inline int32_t stepValue (const fx::TypeInfo& ty, int k, int32_t cur, int units, float speed)
{
    const auto& p = ty.params[k];
    const int range = p.maxValue - p.minValue;
    if (units == 0 || range <= 0) return cur;
    const double t = std::clamp (speed, 0.0f, 1.0f);
    double fine, coarse;
    if (timeKnob (ty, k))
    {
        const double v = std::max (0, cur - p.minValue);
        fine = std::max (v * 0.025, range / 4000.0);
        coarse = std::max (v * 0.25, range / 400.0);
    }
    else { fine = std::max (1.0, range / 1000.0); coarse = std::max (fine, range / 30.0); }
    const double step = fine * std::pow (coarse / fine, t);
    const int st = std::max (1, (int) (step + 0.5));
    const long long nv = (long long) cur + (long long) st * units;
    return (int32_t) std::clamp<long long> (nv, p.minValue, p.maxValue);
}
inline int gridPoints (float speed) { return speed >= 0.5f ? 2 : 1; }   // grid knobs: 1 point slow, 2 quick

// the effect has knob parameters on the SHIFT layer (6..11; the SYNC flag is the page button, not a knob)
inline bool hasShiftLayer (const fx::TypeInfo& ty)
{
    for (int i = 6; i < ty.numParams; ++i) if (knobParam (ty, i)) return true;
    return false;
}

inline int syncParam (const fx::TypeInfo& ty)
{
    for (int i = 0; i < ty.numParams; ++i) if (isSyncFlag (ty.params[i])) return i;
    return -1;
}

// SYNC button shown: every type with a bSync flag reads it in its DSP (DELAY / CHORUS / FLANGER / PHASER / DUCKER /
// TAPE ECHO / TREMOLO / AUTO PAN time or rate; RING MOD its carrier-wobble LFO RATE). User 2026-11-26: keep it on RING
// MOD too (synced wobble), so the button shows wherever the flag exists.
inline bool syncButton (const fx::TypeInfo& ty) { return syncParam (ty) >= 0; }

// stock's dock shows bare numbers (fx1_full_delay.png: TIME 500, FEEDBACK 70, HI CUT 100, MIX RATIO 0; no unit
// strings or unit pictures found in stock). User 2026-11-26: bare numbers on every stock type; the converted value of
// fx::stock::format is kept, its unit suffix dropped (kHz -> Hz number). Names (LPF, PEAK, TRACK 3 ..) stay.
inline void stripUnit (char* s, size_t cap)
{
    const size_t n = std::strlen (s);
    auto ends = [&] (const char* u) { const size_t m = std::strlen (u); return n > m && ! std::strcmp (s + n - m, u); };
    if (ends ("kHz")) { const double v = std::atof (s) * 1000.0; std::snprintf (s, cap, "%.0f", v); return; }
    for (const char* u : { "Hz", "dB", "ms", "bit" })
        if (ends (u) && (s[n - std::strlen (u) - 1] >= '0' && s[n - std::strlen (u) - 1] <= '9')) { s[n - std::strlen (u)] = 0; return; }
}

// the value as shown: our effects' own text (Def::format), stock units (fx::stock::format), DELAY plain integers
inline void valueText (char* out, int n, const fx::TypeInfo& ty, int k, int32_t v, const int32_t* all, double bpm)
{
    if (const auto* x = fx::extra (ty.treeName); x != nullptr && x->format != nullptr)
    {
        char b[24] {};
        int a[fx::kMaxParams] {};
        for (int i = 0; i < ty.numParams && i < fx::kMaxParams; ++i) a[i] = all != nullptr ? all[i] : 0;
        x->format (b, k, v, a, bpm);
        fxunits::tidy (b, sizeof b);                                 // [uipolish] C2: "250 ms", never "+0"
        std::snprintf (out, (size_t) n, "%s", b);
        return;
    }
    // stock types: stock's converted value without a unit (DELAY: the plain integers, as fx1_full_delay.png)
    if (! fx::isOurs (&ty))
    {
        if (syncStepped (ty, k, all)) { fx::stock::syncText (&ty, k, (int) v, out, n); return; }   // [fxstock2] 1/1, 8/1, 0.24
        const bool plain = &ty == &fx::stock::kInsertDelayType && k < ty.numParams && ! ty.params[k].treeKey[0];
        if (! plain)
        {
            char b[24] {};
            fx::stock::format (&ty, k, (int) v, b, (int) sizeof b);
            stripUnit (b, sizeof b);
            std::snprintf (out, (size_t) n, "%s", b);
            return;
        }
    }
    std::snprintf (out, (size_t) n, "%d", (int) v);
}

// response picture of these values (curve_on = 0 when the type has none / says no)
inline void fillCurve (fxpage_model_t& vm, const fx::TypeInfo& ty, const int32_t* shown)
{
    vm.curve_on = 0;
    const auto* d = fx::extra (ty.treeName);
    if (d == nullptr || d->response == nullptr) return;
    // [fxstock2] the box right of stock's buttons (stock leaves x 330 .. 782 free), LO-FI's right of its bracket;
    // [uipolish] C5: every graph in that column (FXCURVE_X / _W), right edge on the panel margin
    const int ctl = pageControl (ty);
    vm.curve_x = ctl == FXCTL_LOFI ? 622 : FXCURVE_X;
    vm.curve_w = ctl == FXCTL_LOFI ? 160 : FXCURVE_W;
    const int N = vm.curve_w - 2;
    vm.curve_n = N;
    static float hz[FXCURVE_N];
    static int hzN = 0;
    if (hzN != N) { for (int i = 0; i < N; ++i) hz[i] = 20.0f * std::pow (1000.0f, (float) i / (float) (N - 1)); hzN = N; }
    int v[fx::kMaxParams] {};
    for (int i = 0; i < ty.numParams && i < fx::kMaxParams; ++i) v[i] = shown[i];
    // memo: a refresh without a value change (SHIFT, step without locks, track switch back) reuses the last picture
    static const fx::TypeInfo* lastTy = nullptr;
    static int lastV[fx::kMaxParams];
    static bool lastOn = false;
    static float lastDb[FXCURVE_N];
    static int lastN = 0;
    if (lastTy != &ty || lastN != N || std::memcmp (lastV, v, sizeof v) != 0)
    {
        lastOn = d->response (v, hz, lastDb, N);
        lastN = N;
        lastTy = &ty;
        std::memcpy (lastV, v, sizeof v);
    }
    if (lastOn) std::memcpy (vm.curve_db, lastDb, sizeof lastDb);
    vm.curve_on = lastOn ? 1 : 0;
}

// [fxstock2] DUCKER envelope graph (stock_ducker.png / _sync.png): t = 0 at column 0, 659 columns = ATTACK max + RELEASE
// max (9 s free; 36 sixteenths synced); the level falls by DEPTH over ATTACK and recovers over RELEASE with the DSP's
// curves (fx/stock/Dynamics.h), then stays at 0 to the right edge. level 0 = top (no ducking), 1 = bottom.
// [uipolish] A17: a polyline (fxpage.c strokes it): one point per column + the exact attack peak and release end, so a
// 30 ms attack (2 columns) still reaches DEPTH and the line has no jogs
inline void fillDuckGraph (fxpage_model_t& vm, const fx::TypeInfo& ty, const int32_t* v)
{
    using namespace fx::stock;
    static int32_t memo[fx::kMaxParams];                          // [modvis] live frames: recompute only on a change
    static float memoX[FXDUCK_PTS], memoL[FXDUCK_PTS];
    static int memoN = 0;
    static bool memoOn = false;
    if (memoOn && std::memcmp (memo, v, sizeof memo) == 0)
    { std::memcpy (vm.duck_x, memoX, sizeof memoX); std::memcpy (vm.duck_l, memoL, sizeof memoL); vm.duck_n = memoN; return; }
    const bool sync = v[6] != 0;
    float a, r, total;
    if (sync) { a = duckSyncAttack (syncIndex (&ty, 0, v[0])); r = duckSyncRelease (syncIndex (&ty, 2, v[2])); total = 36.0f; }
    else { a = v[0] * 0.1f; r = std::max (0.1f, v[2] * 0.1f); total = 9000.0f; }
    const float depth = std::clamp (v[5], 0, 100) / 100.0f;
    auto shape = [] (float x, float n)                            // stock's (c^x - 1) / (c - 1), c = 100^(2n - 1)
    {
        const float c = std::pow (100.0f, 2.0f * n - 1.0f);
        return std::fabs (c - 1.0f) < 1.0e-3f ? x : (std::pow (c, x) - 1.0f) / (c - 1.0f);
    };
    const float nA = normOf (ty.params[1], v[1]), nR = normOf (ty.params[3], v[3]);
    const float colT = total / (float) (FXDUCK_W - 1);            // time of one column
    auto level = [&] (float t)
    {
        if (t < a) return depth * shape (a > 0.0f ? t / a : 1.0f, nA);
        if (t < a + r) return depth * (1.0f - shape ((t - a) / r, nR));
        return 0.0f;
    };
    int n = 0;
    auto add = [&] (float x, float l) { if (n < FXDUCK_PTS) { vm.duck_x[n] = x; vm.duck_l[n] = l; ++n; } };
    const float xa = a / colT, xr = (a + r) / colT;
    bool peak = false, end = false;
    for (int i = 0; i < FXDUCK_W; ++i)
    {
        const float x = (float) i;
        if (! peak && xa <= x) { if (xa < x) add (xa, depth); peak = true; }        // the exact peak (DEPTH)
        if (! end && xr <= x) { if (xr < x) add (xr, 0.0f); end = true; }           // the release end
        add (x, level (x * colT));
    }
    vm.duck_n = n;
    std::memcpy (memo, v, sizeof memo); std::memcpy (memoX, vm.duck_x, sizeof memoX); std::memcpy (memoL, vm.duck_l, sizeof memoL);
    memoN = n; memoOn = true;   // [modvis]
}

// [unitfix3] TREMOLO / AUTO PAN: one cycle of the LFO as the DSP computes it (fx/stock/Extras.h LfoGainUnit): TREMOLO =
// the L gain (top = full level) and, with PHASE > 0, the R gain at half strength; AUTO PAN = the position (L top, R
// bottom). vm.lfo_dot is the page's (the live phase); -1 here.
inline bool lfoType (const fx::TypeInfo& ty) { return &ty == &fx::stock::kTremoloType || &ty == &fx::stock::kAutoPanType; }
inline void fillLfo (fxpage_model_t& vm, const fx::TypeInfo& ty, const int32_t* v)
{
    vm.lfo_on = 0; vm.lfo_dot = -1.0f; vm.lfo_pan = 0;
    if (! lfoType (ty)) return;
    const bool pan = &ty == &fx::stock::kAutoPanType;
    const float depth = fx::stock::normOf (ty.params[1], v[1]), shape = fx::stock::normOf (ty.params[2], v[2]);
    const float spread = pan ? 0.0f : fx::stock::normOf (ty.params[3], v[3]) * 0.5f;
    const int N = FXCURVE_N;
    for (int i = 0; i < N; ++i)
    {
        const float p = (float) i / (float) (N - 1);
        const float a = fx::stock::lfoWave (p, shape);
        if (pan) { vm.lfo_a[i] = 0.5f * (1.0f + depth * a); vm.lfo_b[i] = -1.0f; }
        else
        {
            vm.lfo_a[i] = depth * 0.5f * (1.0f + a);
            vm.lfo_b[i] = spread > 0.0f ? depth * 0.5f * (1.0f + fx::stock::lfoWave (p + spread, shape)) : -1.0f;
        }
    }
    if (vm.lfo_b[0] < 0.0f) vm.lfo_b[0] = -1.0f;
    vm.lfo_on = 1; vm.lfo_pan = pan ? 1 : 0;
}

// [fxstock2] the page controls' state from the values (box pictures, lit buttons, hidden knob pictures, markers)
// [modvis] pic = the values the pictures show (the live ones while modulated; nullptr = v): threshold / gain markers and
// the DUCKER graph follow them, the boxes and buttons stay the set values
inline void fillControls (fxpage_model_t& vm, const fx::TypeInfo& ty, const int32_t* v, const int32_t* pic = nullptr)
{
    if (pic == nullptr) pic = v;
    vm.ctl = pageControl (ty);
    vm.box1 = vm.box2 = nullptr;
    vm.box1_text[0] = vm.box2_text[0] = 0;
    vm.sel_a = vm.sel_b = vm.sel_c = 0;
    vm.knob_hidden = 0;
    vm.src_track = 0;
    vm.n_list = 0;                                                 // [uipolish]
    static const char* const kEq[5] = { "p5605_loshelf", "p5604_hishelf", "p5603_peak", "p5602_lpf", "p5601_hpf" };
    static const char* const kFilt[3] = { "p5602_lpf", "p5601_hpf", "p5611_bpf" };
    static const char* const kTrack[16] = { "p5801_track1", "p5802_track2", "p5803_track3", "p5804_track4", "p5805_track5",
        "p5806_track6", "p5807_track7", "p5808_track8", "p5809_track9", "p5810_track10", "p5811_track11", "p5812_track12",
        "p5813_track13", "p5814_track14", "p5815_track15", "p5816_track16" };
    switch (vm.ctl)
    {
        case FXCTL_EQ: vm.box1 = kEq[std::clamp (v[6], 0, 4)]; vm.box2 = kEq[std::clamp (v[7], 0, 4)]; break;
        case FXCTL_MMF: vm.box1 = v[6] >= 0 && v[6] <= 2 ? kFilt[v[6]] : "p5606_off"; vm.sel_a = v[7] == 1; vm.sel_b = v[7] != 1; break;
        case FXCTL_LOFI: vm.box1 = v[6] >= 0 && v[6] <= 2 ? kFilt[v[6]] : "p5606_off"; vm.sel_a = v[7] == 0; vm.sel_b = v[7] != 0; break;
        case FXCTL_COMP:
            vm.sel_a = v[7] == 0; vm.sel_b = v[7] != 0; vm.sel_c = v[6] != 0;
            vm.knob_hidden = 0x18;                                 // knobs 4, 5: the meters (stock)
            vm.thr_db = (float) pic[0]; vm.gain_db = (float) pic[4];
            break;
        case FXCTL_LIM:                                            // [unitfix3] knobs 4-5 are free: the meters there
            vm.knob_hidden = 0x18;
            vm.thr_db = (float) pic[1] * 0.1f - (float) pic[0];    // IN level where limiting starts
            vm.gain_db = (float) pic[1] * 0.1f;                     // CEILING on OUT
            break;
        case FXCTL_DUCK:
            vm.src_track = std::clamp (v[7], 0, 16);
            vm.src_color = vm.src_track > 0 && vm.home != nullptr ? vm.home->track[vm.src_track - 1].color : 0xffe73429u;
            if (vm.src_track > 0) vm.box1 = kTrack[vm.src_track - 1];
            else std::snprintf (vm.box1_text, sizeof vm.box1_text, "NONE");
            vm.knob_hidden = 0x3f;                                 // the graph instead of knob pictures (stock)
            fillDuckGraph (vm, ty, pic);
            break;
        case FXCTL_LIST:                                           // [uipolish] C3: one box per list param
            for (int i = 0; i < ty.numParams && vm.n_list < FXLIST_MAX; ++i)
                if (listParam (ty, i))
                {
                    auto& b = vm.list[vm.n_list++];
                    b.caption = ty.params[i].name; b.param = i;
                    valueText (b.value, (int) sizeof b.value, ty, i, v[i], v, 120.0);
                }
            break;
        default: break;
    }
}

// knobs, SHIFT marker / dots, lock markers, SYNC, curve. values = the slot's base values; lockVal[i] = the held step's
// lock of param i (kNoLock = none; nullptr = no step held). shiftHeld = SHIFT is down. vm.home/tm/name/icon: the page's.
// [modvis] live = the values the DSP uses now (fx::Host::liveValues) and liveMask its moved bits, nullptr = none: a knob
// whose param is in the mask gets the live marker (live_on / live_pos; its value text stays the set value), and the
// pictures (curve, LFO wave, markers, DUCKER graph) are drawn from the live values. With nullptr (or mask 0) the page is
// exactly as before.
// [uipolish] A18: a gauge / knob is bipolar (lit from the centre) only where the SHOWN 0 is the true centre of the range
// (EQ gains -15..15, DUCKER CURVE -100..100 on 0..127); GAIN -30..15, THRESHOLD -52..0, CEILING -12..0 fill from the left
inline bool zeroCentred (const fx::TypeInfo& ty, int i, const int32_t* all, double bpm)
{
    const auto& p = ty.params[i];
    if (p.maxValue - p.minValue < 2) return false;
    auto num = [&] (int32_t v, double& out)
    {
        char b[24] {};
        valueText (b, (int) sizeof b, ty, i, v, all, bpm);
        char* e = nullptr;
        out = std::strtod (b, &e);
        return e != b;
    };
    double lo = 0, mid = 0, mid2 = 0;
    const int32_t m = p.minValue + (p.maxValue - p.minValue) / 2;
    return num (p.minValue, lo) && lo < 0.0 && ((num (m, mid) && mid == 0.0) || (num (m + 1, mid2) && mid2 == 0.0));
}
inline void fillPage (fxpage_model_t& vm, const fx::TypeInfo* ty, const int32_t* values, const int32_t* lockVal,
                      bool shiftHeld, int slot, double bpm, const int32_t* live = nullptr, uint32_t liveMask = 0)
{
    for (auto& k : vm.knob) k = {};
    vm.has_sync = vm.sync_on = 0;
    vm.shift_layer = 0;
    vm.curve_on = 0;
    vm.ctl = FXCTL_NONE; vm.knob_hidden = 0;                                // [fxstock2]
    vm.lfo_on = 0;                                                          // [unitfix3]
    if (ty == nullptr) return;
    const bool layer = hasShiftLayer (*ty);
    const int base = layer && shiftHeld ? 6 : 0;
    vm.shift_layer = layer ? (shiftHeld ? 2 : 1) : 0;
    int32_t shown[fx::kMaxParams] {};
    for (int i = 0; i < ty->numParams && i < fx::kMaxParams; ++i)
        shown[i] = lockVal != nullptr && lockVal[i] != kNoLock ? lockVal[i] : values[i];
    if (live == nullptr) liveMask = 0;                                      // [modvis]
    int32_t pic[fx::kMaxParams] {};
    for (int i = 0; i < ty->numParams && i < fx::kMaxParams; ++i)
        pic[i] = (liveMask >> i & 1u) ? std::clamp (live[i], ty->params[i].minValue, ty->params[i].maxValue) : shown[i];
    for (int k = 0; k < 6; ++k)
    {
        auto& kv = vm.knob[k];
        kv.shift_dot = layer && knobParam (*ty, 6 + knobSlot (*ty, k)) ? 1 : 0;
        const int i = base + knobSlot (*ty, k);                         // [fixes]
        if (! knobParam (*ty, i)) continue;
        const auto& p = ty->params[i];
        const bool lockable = slot < 2 && i < 6;
        kv.used = 1;
        kv.lockable = lockable ? 1 : 0;
        kv.framed = kv.locked = lockVal != nullptr && lockVal[i] != kNoLock ? 1 : 0;
        if (const char* lp = fx::labelPicture (p.name, lockable)) std::snprintf (kv.label_pic, sizeof kv.label_pic, "%s", lp);
        std::snprintf (kv.label, sizeof kv.label, "%s", p.name);
        valueText (kv.value, (int) sizeof kv.value, *ty, i, shown[i], shown, bpm);
        kv.pos = (float) fx::toNorm (p, shown[i]);
        if ((liveMask >> i & 1u) && pic[i] != shown[i]) { kv.live_on = 1; kv.live_pos = (float) fx::toNorm (p, pic[i]); }   // [modvis]
        kv.bipolar = zeroCentred (*ty, i, shown, bpm) && (fx::isOurs (ty) || ! vm.full) ? 1 : 0;   // [fxstock2] stock's full-page FX knobs: from the start, no centre mark
    }
    const int sp = syncParam (*ty);
    // [stockgaps] COMPRESSOR: its bSync flag is stock's LOOK AHEAD, a button on the MASTER/SEND page only (stock's insert
    // page has none); the page draws LOOK AHEAD (p5180_ahead) in the SYNC button's place
    if (sp >= 0 && syncButton (*ty) && ! (pageControl (*ty) == FXCTL_COMP && ! vm.bus)) { vm.has_sync = 1; vm.sync_on = values[sp] != 0; }
    fillCurve (vm, *ty, pic);                                               // [modvis] pictures: the live values
    fillControls (vm, *ty, shown, pic);                                     // [fxstock2]
    fillLfo (vm, *ty, pic);                                                 // [unitfix3]
}

// [modvis] The live values on the page (FX1..3 full pages and the TRACK MENU FX docks), one call per frame from the
// page's tick (already gated: 20 frames a second, not frozen, ANIMATED FX ICONS on, page shown, no popup / picker / held
// step). got / snap / ran = fx::Host::liveValues. Refills the model from the set values + the live ones only when the
// live values changed, and returns the boxes to repaint (knobs or dock bars whose marker moved, the curve, the LFO wave,
// the meters' markers, the DUCKER graph) in rects (at most kLiveRects). A slot whose block counter stood still for
// kLiveStale seconds (asleep: nothing sounds) or whose values equal the knobs shows the plain page again.
constexpr int kLiveRects = 10;
constexpr double kLiveStale = 0.3;
struct LiveState
{
    bool on = false;                         // the page shows live values now
    fx::LiveValues::Snap snap;               // the shown ones
    uint32_t ran = 0;
    bool seen = false;
    double ranAt = -1.0e9;
    const int32_t* values() const { return on ? snap.v : nullptr; }
    uint32_t mask() const { return on ? snap.moved : 0u; }
};
inline int liveUpdate (fxpage_model_t& vm, LiveState& ls, const fx::TypeInfo* ty, const int32_t* values, bool shiftHeld,
                       int slot, double bpm, bool got, const fx::LiveValues::Snap& snap, uint32_t ran, double now,
                       int rects[kLiveRects][4])
{
    if (! ls.seen) { ls.seen = true; ls.ran = ran; }                   // the first look: a counter, not yet a sign of life
    else if (ran != ls.ran) { ls.ran = ran; ls.ranAt = now; }
    const bool live = ty != nullptr && got && snap.moved != 0 && now - ls.ranAt < kLiveStale;
    if (! live && ! ls.on) return 0;
    if (live && ls.on && snap.moved == ls.snap.moved && std::memcmp (snap.v, ls.snap.v, sizeof snap.v) == 0) return 0;
    static fxpage_model_t old;                                       // UI thread only (12 KB: not on the stack)
    old = vm;
    ls.on = live;
    if (live) ls.snap = snap;
    const float dot = vm.lfo_dot;
    fillPage (vm, ty, values, nullptr, shiftHeld, slot, bpm, ls.values(), ls.mask());
    if (vm.lfo_on) vm.lfo_dot = dot;
    int n = 0;
    auto add = [&] (int x, int y, int w, int h) { if (n < kLiveRects) { rects[n][0] = x; rects[n][1] = y; rects[n][2] = w; rects[n][3] = h; ++n; } };
    for (int k = 0; k < 6; ++k)
    {
        const auto &a = old.knob[k], &b = vm.knob[k];
        if (a.live_on == b.live_on && (! b.live_on || std::fabs (a.live_pos - b.live_pos) * 300.0f < 0.25f) && a.used == b.used) continue;
        int r[4];
        if (vm.full) { if (vm.knob_hidden >> k & 1) continue; fxpage_knob_box (&vm, k, r); }
        else fxpage_dockbar_box (k, r);
        add (r[0], r[1], r[2], r[3]);
    }
    if (! vm.full) return n;                                         // the dock: no pictures
    if (vm.curve_on != old.curve_on || (vm.curve_on && std::memcmp (vm.curve_db, old.curve_db, sizeof vm.curve_db) != 0))
    { int r[4]; fxpage_curve_box (&vm, r); add (r[0], r[1], r[2], r[3]); }
    if (vm.lfo_on && (std::memcmp (vm.lfo_a, old.lfo_a, sizeof vm.lfo_a) != 0 || std::memcmp (vm.lfo_b, old.lfo_b, sizeof vm.lfo_b) != 0))
        add (FXCURVE_X - 16, FXCURVE_Y, FXCURVE_W + 20, FXCURVE_H);
    if ((vm.ctl == FXCTL_COMP || vm.ctl == FXCTL_LIM) && (vm.thr_db != old.thr_db || vm.gain_db != old.gain_db)) add (440, 276, 190, 96);
    if (vm.ctl == FXCTL_DUCK && (vm.duck_n != old.duck_n || std::memcmp (vm.duck_l, old.duck_l, sizeof vm.duck_l) != 0
                                 || std::memcmp (vm.duck_x, old.duck_x, sizeof vm.duck_x) != 0)) add (95, 255, 690, 120);
    return n;
}

// stock's own tile (picker page 1): NONE and the ten stock insert effects
inline bool stockTile (const char* treeName) { return ! std::strcmp (treeName, "Off") || fx::stockDef (treeName) != nullptr; }

// the SELECT FX picker in fx::insertPickerOrder() (stock 11, then ours), page 1 = the stock tiles; opens on the page of
// the committed type. tiles[i] = tree name of tile i.
// [package] extraFx = false (package "Our extra effects" off): only the stock tiles. Ours are a suffix of the order, so
// tile indexes stay as they were; a slot holding a hidden type opens on NONE (the effect itself keeps playing).
inline void fillPicker (fxpicker_model_t& pm, const char* cur, const char** tiles = nullptr, bool extraFx = true)
{
    pm = {};
    int p1 = 0;
    bool stockRun = true;
    for (const char* tn : fx::insertPickerOrder())
    {
        if (pm.n >= FXPICK_MAX) break;
        if (! extraFx && ! stockTile (tn)) break;                  // [package]
        const auto* ty = fx::find (tn);
        const auto* ex = fx::extra (tn);
        const int i = pm.n++;
        if (tiles != nullptr) tiles[i] = tn;
        pm.caption[i] = ! std::strcmp (tn, "FxType_2BandEQ") ? "2 BAND EQ"          // [merge] stock tile text
                      : ex != nullptr && ex->tileName != nullptr ? ex->tileName
                      : ty != nullptr ? ty->displayName : trackmenu_fx_name (trackmenu_fx_index (tn));
        // [uipolish] a code-drawn icon (Def::icon) wins over a stock picture (AUTO WAH / TREMOLO: stock's spare art
        // doubled AUTO PAN's / overran the icon box)
        pm.code[i] = ! std::strcmp (tn, "Off") ? 0 : ex != nullptr && ex->icon == nullptr ? ex->pickerCode : -1;
        pm.own_icon[i] = pm.code[i] < 0 ? fx::iconImage (ex) : nullptr;
        const bool st = stockTile (tn);
        pm.ours[i] = st ? 0 : 1;                                   // (no marker drawn any more: [uipolish] A22)
        if (stockRun && st) p1 = i + 1; else stockRun = false;
        if (cur != nullptr && ! std::strcmp (cur, tn)) pm.current = i;
    }
    if (cur == nullptr || ! cur[0] || ! std::strcmp (cur, "Off")) pm.current = 0;
    pm.page1 = p1;
    pm.page = fxpicker_page_of (&pm, pm.current);
}
}
