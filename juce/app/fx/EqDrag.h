// [eqtouch] Touch drag of band handles on the 2 BAND EQ (1-2), PARAMETRIC EQ (1-4), and CHANNEL EQ (LC/L/M/H/HC)
// response curve. Plain C++ (no JUCE), shared between insert FX pages (pages/FxPages.h) and the bus FX page
// (pages/MixFxPage.h). Coordinate conversion uses src/fxpage.c (fxpage_eq_hit / fxpage_eq_pos / fxpage_eq_from_pos)
// and band mapping uses fxvis::eq* (FxPageModel.h) so touch and drawing stay locked to the exact same math.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "FxPageModel.h"

namespace fxvis
{
struct EqDrag
{
    int band = -1;                         // 0..FXEQ_MAX-1 while dragging, -1 = none
    const fx::TypeInfo* type = nullptr;    // effect type locked at begin() (prevents stale drag across scene/type switch)
    int scene = -1;                        // project scene locked at begin()
    int track = -1;                        // selected track (insert) or -1 (bus)
    bool master = false;                   // bus mode (MASTER vs SEND) locked at begin()
    int heldStep = -1;                     // held sequencer step locked at begin() (-1 = editing track/bus base)
    bool hasGain = true;                   // false for frequency-only bands (2 BAND EQ LPF/HPF, CHANNEL EQ LO/HI CUT)
    bool changed = false;                  // true once any parameter changed during this drag (for end-of-drag log)
    float grabDx = 0.0f, grabDy = 0.0f;
    int downX = 0, downY = 0;
    bool moving = false;

    bool active() const { return band >= 0 && type != nullptr; }
    void end() { band = -1; type = nullptr; scene = -1; track = -1; master = false; heldStep = -1; changed = false; }

    static int bandCount (const fx::TypeInfo* ty) { return fxvis::eqBandCount (ty); }
    static bool supports (const fx::TypeInfo* ty) { return bandCount (ty) > 0; }
    static int freqParam (const fx::TypeInfo& ty, int b) { return fxvis::eqFreqParam (ty, b); }
    static int gainParam (const fx::TypeInfo& ty, int b) { return fxvis::eqGainParam (ty, b); }
    static bool bandHasGain (const fx::TypeInfo& ty, int b, const int32_t* shown) { return fxvis::eqBandHasGain (ty, b, shown); }

    // Verify the active drag still matches the live effect, scene, track, bus mode, held step, and band bounds.
    bool matches (const fx::TypeInfo* ty, int curScene, int curTrack, bool curMaster, int curHeld = -1) const
    {
        if (! active() || ty == nullptr || ty != type) return false;
        if (curScene != scene || curTrack != track || curMaster != master || curHeld != heldStep) return false;
        const int kf = freqParam (*ty, band), kg = gainParam (*ty, band);
        if (kf < 0 || kf >= ty->numParams) return false;
        if (hasGain && (kg < 0 || kg >= ty->numParams)) return false;
        return true;
    }

    // True when an external edit (e.g. hardware encoder) changes a parameter that anchors this active drag:
    // the dragged band's freq/gain, or CHANNEL EQ's OUTPUT GAIN (which shifts the handle's Y baseline).
    // Unrelated parameters (such as band Q) do not conflict, so two-handed "hold band + dial Q" stays smooth.
    bool conflictsWithParam (const fx::TypeInfo& ty, int paramIdx) const
    {
        if (! active() || &ty != type) return false;
        if (paramIdx == freqParam (ty, band)) return true;
        if (hasGain && paramIdx == gainParam (ty, band)) return true;
        if (const int o = fxvis::eqOutParam (ty); o >= 0 && paramIdx == o) return true;
        return false;
    }

    // Grab the nearest handle within hit radius (22 px) on vm. The grab offset is recorded against the band's true
    // set/shown parameter position (not the clamped/spread or LFO-modulated drawn position) so grabbing an edge-clamped,
    // resting-spread, or modulated handle never jumps on touch-down or move.
    bool begin (const fxpage_model_t& vm, const fx::TypeInfo& ty, const int32_t* shown, int x, int y,
                int curScene = 0, int curTrack = -1, bool curMaster = false, int curHeld = -1)
    {
        end();
        const int nb = bandCount (&ty);
        if (nb <= 0) return false;
        const int b = fxpage_eq_hit (&vm, x, y);
        if (b < 0 || b >= nb) return false;
        const int kf = freqParam (ty, b), kg = gainParam (ty, b);
        const bool hg = bandHasGain (ty, b, shown);
        if (kf < 0 || kf >= ty.numParams) return false;
        if (hg && (kg < 0 || kg >= ty.numParams)) return false;
        band = b;
        type = &ty;
        scene = curScene;
        track = curTrack;
        master = curMaster;
        heldStep = curHeld;
        hasGain = hg;
        const float fn = fxvis::handleX (vm, ty, b, shown);
        const float db = fxvis::eqBandGainDb (ty, b, shown, hg);
        float tx = 0.0f, tyPos = 0.0f;
        fxpage_h_pos (&vm, b, fn, db, &tx, &tyPos);
        downX = x; downY = y; moving = false;
        grabDx = (float) x - tx;
        grabDy = (float) y - tyPos;
        return true;
    }

    // The pages take every pixel of a finger on a handle (Page::touchFluid; the usual 3 px steps are 1 dB here), so a tap must
    // not move it: true = the finger has not left the spot yet
    static constexpr int kTapPx = 6;          // (tcal::Gesture::kSlop: a held finger wobbles that much on the unit)
    bool resting (int x, int y)
    {
        if (! moving && std::abs (x - downX) < kTapPx && std::abs (y - downY) < kTapPx) return true;
        moving = true;
        return false;
    }

    // Map finger (x, y) to clamped integer parameter values for the grabbed band.
    // outDb is CHANNEL EQ's OUTPUT GAIN offset in dB (0 for other EQs) so handle Y stays aligned with the curve.
    void valuesAt (const fxpage_model_t& vm, const fx::TypeInfo& ty, int x, int y,
                   int32_t& outFreq, int32_t& outGain, float outDb = 0.0f) const
    {
        if (! active() || band >= bandCount (&ty)) return;
        const int kf = freqParam (ty, band), kg = gainParam (ty, band);
        if (kf < 0 || kf >= ty.numParams) return;
        float fn = 0.0f, db = 0.0f;
        fxpage_h_from_pos (&vm, band, (float) x - grabDx, (float) y - grabDy, &fn, &db);
        outFreq = fxvis::handleFromX (vm, ty, band, fn);
        if (hasGain && kg >= 0 && kg < ty.numParams)
            outGain = fxvis::eqGainFromDb (ty, band, db, outDb);
    }

    // Compact live readout inside the curve box while dragging (e.g. "B1 420 Hz +6.5 dB", "MID 1.0 kHz +4.5 dB", "LC 80 Hz": spelled as the dock's values).
    // Bounded precision specifiers keep the formatted string <= 26 bytes (always fits in 32-byte eq_drag_text).
    static void formatReadout (char* out, int cap, const fx::TypeInfo& ty, int b, const int32_t* shown, bool withGain, double bpm)
    {
        if (out == nullptr || cap <= 0) return;
        if (b < 0 || b >= bandCount (&ty)) { out[0] = 0; return; }
        const int kf = freqParam (ty, b), kg = gainParam (ty, b);
        if (kf < 0 || kf >= ty.numParams) { out[0] = 0; return; }
        const bool showGain = withGain && kg >= 0 && kg < ty.numParams;
        char fb[24] {}, gb[24] {};
        if (&ty == &fx::stock::kEq2BandType)
        {
            const double hz = 20.0 * std::pow (1000.0, std::clamp (shown[kf], 0, 1000) / 1000.0);
            if (hz >= 1000.0) std::snprintf (fb, sizeof fb, "%.1f kHz", hz / 1000.0);
            else std::snprintf (fb, sizeof fb, "%d Hz", (int) std::lround (hz));
            if (showGain)
            {
                const int g = std::clamp (shown[kg], -30, 15);
                if (g == 0) std::snprintf (gb, sizeof gb, "0 dB");
                else std::snprintf (gb, sizeof gb, "%+d dB", g);
            }
        }
        else
        {
            fxvis::valueText (fb, (int) sizeof fb, ty, kf, shown[kf], shown, bpm);
            if (showGain) fxvis::valueText (gb, (int) sizeof gb, ty, kg, shown[kg], shown, bpm);
        }
        if (fxvis::eqIsFilter (ty))                                              // [fxpic] "998 Hz  Q 3.6"
        {
            const double hz = 20.0 * std::pow (1000.0, std::clamp (shown[kf], 0, 1000) / 1000.0);
            if (hz >= 1000.0) std::snprintf (fb, sizeof fb, "%.1f kHz", hz / 1000.0); else std::snprintf (fb, sizeof fb, "%d Hz", (int) std::lround (hz));
            if (showGain) std::snprintf (out, (size_t) cap, "%.10s   Q %.1f", fb, shown[kg] * 0.1); else std::snprintf (out, (size_t) cap, "%.10s", fb);
            return;
        }
        if (fxvis::eqIsChannelEq (ty))
        {
            static const char* const kPfx[5] = { "LC", "LO", "MID", "HI", "HC" };
            const char* pfx = kPfx[b];
            if (showGain) std::snprintf (out, (size_t) cap, "%.3s %.10s %.10s", pfx, fb, gb);
            else std::snprintf (out, (size_t) cap, "%.3s %.10s", pfx, fb);
            return;
        }
        if (fxvis::picOf (ty) != PIC_NONE && showGain) { std::snprintf (out, (size_t) cap, "%.9s %.8s  %.9s %.8s", ty.params[kf].name, fb, ty.params[kg].name, gb); return; }
        if (fxvis::picOf (ty) != PIC_NONE) { std::snprintf (out, (size_t) cap, "%.14s %.10s", ty.params[kf].name, fb); return; }   // [fxpic]
        const int num = (b & 3) + 1;
        if (showGain) std::snprintf (out, (size_t) cap, "B%d %.10s %.10s", num, fb, gb);
        else std::snprintf (out, (size_t) cap, "B%d %.10s", num, fb);
    }
};
}
