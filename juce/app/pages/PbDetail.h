// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [touch] TRACK MENU > PLAYBACK full page state (stock LS_L_500, docs/TOUCH_AUDIT.md B4): the shown time range (zoom),
// sample <-> screen x, the waveform columns, the grid, and stock's region rules for the S / L / E handles. Drawing is
// the C walker src/pbdetail.c; the page (VoicePages.h) owns the touches and the writes. UI thread only.
#pragma once
#include <JuceHeader.h>
#include "../Project.h"
#include "../WaveLook.h"                 // [wavelook]
extern "C" {
#include "../../../src/pbdetail.h"
}

namespace pbd
{
constexpr juce::int64 kMinLength = 128;        // stock: E dragged onto S stops at LENGTH 128; loop start <= end - 128

// stock's region rules (emulator, TOUCH_AUDIT B4), shared by the knobs and the handles
struct Region { juce::int64 start = 0, loopStart = 0, length = 0; };
inline juce::int64 endOf (const Region& r, juce::int64 frames) { return std::min (r.start + r.length, frames); }
// START: 0 .. frames - 128; LENGTH kept (the end moves with START); LOOP START pushed up to START
inline void setStart (Region& r, juce::int64 frames, juce::int64 s)
{
    r.start = juce::jlimit<juce::int64> (0, std::max<juce::int64> (0, frames - kMinLength), s);
    if (r.loopStart < r.start) r.loopStart = r.start;
}
// END (E handle): LENGTH = end - START, at least 128; LOOP START pulled down to end - 128
inline void setEnd (Region& r, juce::int64 frames, juce::int64 e)
{
    r.length = std::max (kMinLength, std::min (e, frames) - r.start);
    r.loopStart = juce::jlimit (r.start, std::max (r.start, r.start + r.length - kMinLength), r.loopStart);
}
inline void setLength (Region& r, juce::int64 frames, juce::int64 len) { setEnd (r, frames, r.start + std::max<juce::int64> (kMinLength, len)); }
// LOOP START: START .. end - 128
inline void setLoop (Region& r, juce::int64 frames, juce::int64 l)
{
    r.loopStart = juce::jlimit (r.start, std::max (r.start, endOf (r, frames) - kMinLength), l);
}

// [tidy4] REVERSE (stock 1.60, emulator + a stock save): the stored region stays startSample / lengthSample /
// loopStartSample (left edge, as forward), the page shows it mirrored: S at the region end, E at its start, START =
// start + length, LOOP START = end - (loop - start). The knobs and handles act on what is shown with the forward rules
// (START keeps LENGTH, LENGTH keeps START = the right end, LOOP inside): they run on the region flipped in the file
// (x -> frames - x, loop offset kept), which is its own inverse. Stock check: START +3 detents moved START only (LOOP
// START kept), LENGTH -3 moved the left edge (startSample 17179 = 661500 - 644321 in the saved file).
inline Region flip (const Region& r, juce::int64 frames)
{
    Region o;
    o.length = endOf (r, frames) - r.start;
    o.start = frames - (r.start + o.length);
    o.loopStart = o.start + (r.loopStart - r.start);
    return o;
}
inline juce::int64 shownLoop (const Region& r, juce::int64 frames) { return endOf (r, frames) - (r.loopStart - r.start); }

struct View
{
    double v0 = 0, v1 = 1;                     // shown frames [v0, v1)
    int zoom = 0;                              // 0 = whole file; each level halves the range (stock: x2 per detent)
    juce::int64 frames = 1;
    // [audiopass] pbd::columns' STOCK memo (detail, overview): lives with the view, so a new page / model starts empty
    struct Memo { const void* m = nullptr; const void* c0 = nullptr; const void* c1 = nullptr; juce::int64 n = -1; int nch = -1; uint64_t sig = 0; double v0 = -1, v1 = -1; bool ok = false; };
    mutable Memo md, mo;
    void reset (juce::int64 n)
    {
        if (n != frames || v1 <= v0) { frames = std::max<juce::int64> (1, n); zoom = 0; }
        frames = std::max<juce::int64> (1, n);
        setZoom (zoom, centre());
    }
    double centre() const { return 0.5 * (v0 + v1); }
    double span() const { return v1 - v0; }
    double minSpan = PBD_W / 4.0;                                              // UNVERIFIED stock's last level ([setslice] per view)
    void setZoom (int z, double c)
    {
        zoom = std::max (0, z);
        double w = (double) frames / std::pow (2.0, zoom);
        while (zoom > 0 && w < minSpan) { --zoom; w = (double) frames / std::pow (2.0, zoom); }
        double a = c - w * 0.5;
        a = juce::jlimit (0.0, std::max (0.0, (double) frames - w), a);
        v0 = a; v1 = a + w;
    }
    void centreAt (double c) { setZoom (zoom, c); }
    float x (double t) const { return (float) (PBD_X + (t - v0) * PBD_W / span()); }          // detail
    double t (float xx) const { return v0 + (xx - PBD_X) * span() / PBD_W; }
    float ox (double tt) const { return (float) (PBD_X + tt * PBD_W / (double) frames); }       // overview
    double ot (float xx) const { return (xx - PBD_X) * (double) frames / PBD_W; }
};

inline int px (float f) { return (int) std::floor (f + 0.5f); }

// the waveform columns of the detail (per channel min/max) and the overview (peak), from the track's audio
inline void columns (const TrackInfo& tr, const View& v, pbdetail_model_t& m)
{
    const int nch = tr.audio.getNumChannels();
    const juce::int64 n = tr.audio.getNumSamples();
    m.stereo = nch > 1 ? 1 : 0;
    m.wl = nullptr;
    if (wavelook::on() && n > 0)                // [wavelook] TWO TONE: its own columns (gated), the stock ones not needed
    {
        m.wl = wavelook::emitter();
        const void* c0 = tr.audio.raw (0);                                  // [pcm]
        if (! wavelook::unchanged (WLS_PB_DETAIL, tr.sample.get(), c0, n, v.v0, v.v1, m.stereo + 1))
            wavelook::memo (WLS_PB_DETAIL).exact = wavelook::columns (tr.sample, tr.audio, n, v.v0, v.v1, PBD_W, ! m.stereo, 0.012f, m.tdet[0], m.tdet[1]);
        if (! wavelook::unchanged (WLS_PB_OVER, tr.sample.get(), c0, n, 0.0, (double) n, PBD_W))
            wavelook::memo (WLS_PB_OVER).exact = wavelook::columns (tr.sample, tr.audio, n, 0.0, (double) n, PBD_W, true, 0.03f, m.tov, nullptr);
        return;
    }
    // [audiopass] the STOCK columns are kept while their inputs hold (the page paints at 25 fps while GRAIN / WAVE marks
    // move: the unit 2026-11-29 spent ~37 ms a paint here on an 846,720-frame sample = these scans, ~0.36 ms on the Mac).
    // Key (kept in the View): the model, the buffer (channel pointers, length, a 64-point content signature), the shown range. The same
    // inputs give the same columns, so the pixels do not change (tools/pbcost_test).
    auto& md = v.md; auto& mo = v.mo;
    const void* const c0 = n > 0 ? tr.audio.raw (0) : nullptr;               // [pcm] native storage: read via getSample
    const void* const c1 = n > 0 && nch > 1 ? tr.audio.raw (1) : c0;
    const auto& au = tr.audio;
    uint64_t sig = 1469598103934665603ull;
    if (n > 0)
        for (int k = 0; k < 64; ++k)
        {
            const juce::int64 i = n * k / 64;
            const float fa = au.getSample (0, i), fb = au.getSample (nch > 1 ? 1 : 0, i);
            uint32_t a, b; std::memcpy (&a, &fa, 4); std::memcpy (&b, &fb, 4);
            sig = (sig ^ a) * 1099511628211ull; sig = (sig ^ b) * 1099511628211ull;
        }
    const auto same = [&] (const View::Memo& e, double f0, double f1) { return e.ok && e.m == &m && e.c0 == c0 && e.c1 == c1 && e.n == n && e.nch == nch && e.sig == sig && e.v0 == f0 && e.v1 == f1; };
    const auto keep = [&] (View::Memo& e, double f0, double f1) { e.m = &m; e.c0 = c0; e.c1 = c1; e.n = n; e.nch = nch; e.sig = sig; e.v0 = f0; e.v1 = f1; e.ok = true; };
    m.ov_minmax = 1;
    if (! same (md, v.v0, v.v1))
    {
    keep (md, v.v0, v.v1);
    for (int x = 0; x < PBD_W; ++x)
    {
        const juce::int64 a = (juce::int64) std::floor (v.t ((float) (PBD_X + x))), b = std::max (a + 1, (juce::int64) std::floor (v.t ((float) (PBD_X + x + 1))));
        m.dhas[x] = 0;
        for (int c = 0; c < 2; ++c) { m.dmin[c][x] = 0; m.dmax[c][x] = 0; }
        if (n <= 0 || b <= 0 || a >= n) continue;
        m.dhas[x] = 1;
        const juce::int64 s0 = std::max<juce::int64> (0, a), s1 = std::min (n, b);
        const juce::int64 step = std::max<juce::int64> (1, (s1 - s0) / 256);     // bounded work per column
        for (int c = 0; c < std::min (2, nch); ++c)
        {
            float lo = au.getSample (c, s0), hi = lo;
            for (auto s = s0; s < s1; s += step) { const float d = au.getSample (c, s); lo = std::min (lo, d); hi = std::max (hi, d); }
            m.dmin[c][x] = juce::jlimit (-1.0f, 1.0f, lo); m.dmax[c][x] = juce::jlimit (-1.0f, 1.0f, hi);
        }
    }
    }
    if (same (mo, 0.0, (double) n)) return;                                     // [audiopass] the overview: the whole file
    keep (mo, 0.0, (double) n);
    // stereo file (the channel of a mono one) at the sample's scale (vertical zoom 1.0)
    const int oc = nch > 1 ? 1 : 0;                                             // [pcm]
    for (int x = 0; x < PBD_W; ++x)
    {
        const juce::int64 a = n * x / PBD_W, b = std::min (n, std::max (a + 1, n * (x + 1) / PBD_W));
        const juce::int64 step = std::max<juce::int64> (1, (b - a) / 256);         // bounded work per column
        float hi = -1.0e9f, lo = 1.0e9f;
        for (auto s = a; s < b; s += step) { const float d = au.getSample (oc, s); hi = std::max (hi, d); lo = std::min (lo, d); }
        if (hi < lo) hi = lo = 0.0f;
        m.omax[x] = juce::jlimit (-1.0f, 1.0f, hi); m.omin[x] = juce::jlimit (-1.0f, 1.0f, lo);
        m.opk[x] = std::min (1.0f, std::max (std::abs (hi), std::abs (lo)));
    }
}

// GRID SNAP's lines: the track's slice grid (SliceData nGrids equal parts of the whole file, as stock draws them on
// mastress; custom "grids" arrays not read: UNVERIFIED) -> frames
inline int gridFrames (juce::int64 frames, int nGrids, juce::int64* out, int max)
{
    const int n = juce::jlimit (1, max, nGrids);
    int k = 0;
    for (int i = 1; i < n && k < max; ++i) out[k++] = (juce::int64) std::nearbyint ((double) frames * i / n);   // [knobfiles] stock: rounded, ties to even
    return k;
}
inline juce::int64 snap (juce::int64 t, juce::int64 frames, const juce::int64* g, int n)
{
    juce::int64 lo = 0, hi = frames;
    for (int i = 0; i < n; ++i) { if (g[i] <= t) lo = std::max (lo, g[i]); else hi = std::min (hi, g[i]); }
    return (t - lo) < (hi - t) ? lo : hi;
}

inline juce::int64 gridNext (const juce::int64* g, int n, juce::int64 t) { for (int i = 0; i < n; ++i) if (g[i] > t) return g[i]; return n > 0 ? g[n - 1] : t; }
inline juce::int64 gridPrev (const juce::int64* g, int n, juce::int64 t) { for (int i = n - 1; i >= 0; --i) if (g[i] < t) return g[i]; return n > 0 ? g[0] : t; }
// the grid points incl. the file start / end (stock: 0 and the end are points), mirrored (x -> frames - x, kept ascending) for a REVERSE region
inline int gridPoints (juce::int64 frames, int nGrids, bool mirrored, juce::int64* out, int max)
{
    if (max < 2) return 0;
    const int g = juce::jlimit (1, max - 1, nGrids);              // stock keeps the points in seconds: whole frames by
    int n = 0;                                                     // rounding, ties to even (661500 / 16: x5 = 206719, x6 = 248062)
    for (int i = 0; i <= g; ++i) out[n++] = (juce::int64) std::nearbyint ((double) frames * i / g);   // ties to even
    if (mirrored)
    {
        for (int i = 0; i < n; ++i) out[i] = frames - out[i];
        std::reverse (out, out + n);
    }
    return n;
}
// stock's GRID SNAP knob rules on a (flipped when REVERSE) region; d = the event's direction in that space
inline void snapKnob (Region& r, juce::int64 frames, int k, int d, const juce::int64* g, int n)
{
    if (k == 1)
    {
        juce::int64 v = d > 0 ? gridNext (g, n, r.start) : gridPrev (g, n, r.start);
        if (n >= 2) v = std::min (v, g[n - 2]);
        setStart (r, frames, v);
    }
    else if (k == 2) setLoop (r, frames, d > 0 ? gridNext (g, n, r.loopStart) : gridPrev (g, n, r.loopStart));
    else
    {
        const juce::int64 e = r.start + r.length;                 // unclipped (stock: START moved, LENGTH kept, past the
        juce::int64 v = d > 0 ? gridNext (g, n, e) : gridPrev (g, n, e);   // file end: -1 -> the file end)
        if (v < r.start + 1) v = gridNext (g, n, r.start);
        setEnd (r, frames, v);
    }
}
}
