// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [chop] The CHOP document (slices + per-slice processing + view) and its model for src/chop.c. UI-free (the page
// apps/ChopApp.h and tools/render_chop.cpp share it). UI thread.
#pragma once
#include "Chop.h"
extern "C" {
#include "../../src/chop.h"
#include "../../src/utility.h"
}

namespace chop
{
// a decoded window of the source for deep zoom (fewer than the pyramid's base block frames a column)
struct Region { juce::int64 a = 0; int n = 0; std::vector<float> l, r; };

// [chopslicer] the view, selection, POSITION and pad window follow stock 1.60 PLAYBACK > SET SLICE (docs/SET_SLICE.md):
//  - zoom = integer level, 0 = the whole file, x2 a big-knob detent centred on the SELECTED slice's start (clamped to the
//    file), deepest level = a span of at least 290 frames (SET SLICE's rule: 661500 frames stop at level 11); the view
//    does not follow later selections (pads, SLICE No.); the overview's zoom box is grabbed / centred by touch
//  - x = 162 + round ((f - v0) * 580 / (v1 - v0))
//  - POSITION (where ADD SLICE cuts) sits on the selected slice's start after every selection change; the knob moves it
//    inside the slice (start + 128 .. end - 128, from start + 128 when untouched); ADD on an untouched POSITION = start + 128
//  - the 16-pad window (AREA): pad k = slice window + k; AREA moves it one slice a detent (fast turns further: ours),
//    0 .. n - 1; selections never move it
struct Doc
{
    std::shared_ptr<Analysis> A;
    std::vector<juce::int64> b;                        // boundaries b[0] .. frames ([slice1] b[0] = slice 1's start, 0 unless moved)
    std::vector<Proc> proc;                            // per slice
    std::vector<unsigned char> marked;                 // per slice
    int sel = 0, window = 0, drag = -1;
    int zoom = 0;                                      // [chopslicer] 0 = whole file, x2 a level
    double f0 = 0, f1 = 0;                             // the detail view
    juce::int64 cursor = 0;                            // POSITION (= b[sel] until the knob moves it)
    bool posSet = false;                               // the POSITION knob moved it since the last selection
    double play = -1;                                  // preview position (frames), -1 none
    bool bpmUsed = false;                              // the slices came from the BPM grid: sidecars carry the tempo
    static constexpr double kMinSpan = CHV_W / 2.0;    // SET SLICE: the deepest level keeps >= 290 frames

    juce::int64 frames() const { return A != nullptr ? A->src.frames : 0; }
    int count() const { return juce::jmax (0, (int) b.size() - 1); }
    void reset (std::shared_ptr<Analysis> a)
    {
        A = std::move (a);
        b = { 0, frames() }; proc.assign (1, {}); marked.assign (1, 0);
        sel = 0; window = 0; drag = -1; zoom = 0; f0 = 0; f1 = (double) frames(); cursor = 0; posSet = false; play = -1; bpmUsed = false;
    }
    void setBounds (std::vector<juce::int64> nb)       // a new slicing: processing / marks start fresh
    {
        b = std::move (nb);
        proc.assign ((size_t) count(), {}); marked.assign ((size_t) count(), 0);
        select (juce::jlimit (0, count() - 1, sel));
        window = juce::jlimit (0, juce::jmax (0, count() - 1), window);
    }
    int sliceAt (juce::int64 f) const
    {
        const auto it = std::upper_bound (b.begin(), b.end(), f);
        return juce::jlimit (0, count() - 1, (int) (it - b.begin()) - 1);
    }
    // [chopslicer] select slice k: POSITION back on its start (stock); the view and the pad window stay
    void select (int k)
    {
        sel = juce::jlimit (0, juce::jmax (0, count() - 1), k);
        cursor = count() > 0 ? b[(size_t) sel] : 0; posSet = false;
    }
    // where ADD SLICE cuts: POSITION, or the selected start + 128 when the knob has not moved it (stock)
    juce::int64 addPoint() const { return posSet ? cursor : (count() > 0 ? b[(size_t) sel] + kMinLen : 0); }
    // POSITION knob: d units of step frames inside the selected slice (start + 128 .. end - 128)
    bool movePosition (int d, juce::int64 step)
    {
        if (count() <= 0) return false;
        const juce::int64 a = b[(size_t) sel] + kMinLen, z = b[(size_t) sel + 1] - kMinLen;
        if (z < a) return false;
        const juce::int64 from = posSet ? cursor : a;
        cursor = juce::jlimit (a, z, from + (juce::int64) d * step); posSet = true;
        return true;
    }
    // AREA: the pad window one slice (0 .. n - 1)
    void moveWindow (int d) { window = juce::jlimit (0, juce::jmax (0, count() - 1), window + d); }   // d = detents (accelerated)
    int padSlice (int pad) const { const int k = window + pad; return pad >= 0 && pad < 16 && k < count() ? k : -1; }
    bool canAdd (juce::int64 at) const
    {
        const int k = sliceAt (at);
        return count() < kMaxSlices && at >= b[(size_t) k] + kMinLen && at <= b[(size_t) k + 1] - kMinLen;
    }
    // cut the slice under `at`: both halves keep its processing and mark; the new (right) one is selected (stock)
    bool add (juce::int64 at)
    {
        if (! canAdd (at)) return false;
        const int k = sliceAt (at);
        b.insert (b.begin() + k + 1, at);
        proc.insert (proc.begin() + k + 1, proc[(size_t) k]);
        marked.insert (marked.begin() + k + 1, marked[(size_t) k]);
        select (k + 1);
        return true;
    }
    // join slice k to the previous one (k > 0): the boundary at its start goes
    bool remove (int k)
    {
        if (k <= 0 || k >= count()) return false;
        b.erase (b.begin() + k);
        proc.erase (proc.begin() + k); marked.erase (marked.begin() + k);
        select (k - 1);
        window = juce::jlimit (0, juce::jmax (0, count() - 1), window);
        return true;
    }
    // move boundary k (0 .. count - 1), clamped between its neighbours; [slice1] k = 0 = slice 1's start: 0 .. slice 2's
    // start - 128 (the frames before it belong to no slice; nothing is deleted)
    void move (int k, juce::int64 f)
    {
        if (k < 0 || k >= count()) return;
        b[(size_t) k] = juce::jlimit (k == 0 ? (juce::int64) 0 : b[(size_t) k - 1] + kMinLen, b[(size_t) k + 1] - kMinLen, f);
        if (! posSet || cursor < b[(size_t) sel] || cursor > b[(size_t) sel + 1]) { cursor = b[(size_t) sel]; posSet = false; }
    }
    // the slices an action covers: the marked ones, else the selected one
    std::vector<int> targets (bool allWhenNoneMarked = false) const
    {
        std::vector<int> t;
        for (int k = 0; k < count(); ++k) if (marked[(size_t) k]) t.push_back (k);
        if (t.empty()) { if (allWhenNoneMarked) for (int k = 0; k < count(); ++k) t.push_back (k); else t.push_back (sel); }
        return t;
    }
    int markedCount() const { int n = 0; for (auto m : marked) n += m != 0; return n; }
    double seconds (int k) const { return A != nullptr && k >= 0 && k < count() ? (double) (b[(size_t) k + 1] - b[(size_t) k]) / A->src.rate : 0.0; }

    // ---- [chopslicer] view (SET SLICE: pbd::View::setZoom's rule on CHOP's 162 / 580 geometry)
    // level z centred at c, kept inside the file; levels deeper than kMinSpan allows step back
    void setZoom (int z, double c)
    {
        const double n = (double) juce::jmax<juce::int64> (1, frames());
        zoom = juce::jmax (0, z);
        double w = n / std::pow (2.0, zoom);
        while (zoom > 0 && w < kMinSpan) { --zoom; w = n / std::pow (2.0, zoom); }
        f0 = juce::jlimit (0.0, juce::jmax (0.0, n - w), c - w * 0.5);
        f1 = f0 >= n - w ? n : f0 + w;
    }
    // the big knob: x2 a detent (one level per event, as stock) about the selected slice's start
    bool zoomStep (int d)
    {
        const int z = zoom;
        setZoom (zoom + (d > 0 ? 1 : d < 0 ? -1 : 0), count() > 0 ? (double) b[(size_t) sel] : 0.0);
        return zoom != z;
    }
    // ours (CHOP menu ZOOM TO SLICE): the deepest level that shows the whole selected slice, centred on it
    void zoomToSlice()
    {
        if (count() <= 0) return;
        const double a = (double) b[(size_t) sel], e = (double) b[(size_t) sel + 1], n = (double) juce::jmax<juce::int64> (1, frames());
        int z = 0;
        while (n / std::pow (2.0, z + 1) >= (e - a) * 1.05 && n / std::pow (2.0, z + 1) >= kMinSpan) ++z;
        setZoom (z, (a + e) * 0.5);
    }
    void scrollBy (double frames_)
    {
        const double w = f1 - f0, n = (double) frames();
        f0 = juce::jlimit (0.0, juce::jmax (0.0, n - w), f0 + frames_); f1 = f0 >= n - w ? n : f0 + w;
    }
    double framesPerPx() const { return (f1 - f0) / CHV_W; }
    int toX (double f) const { return CHV_X + (int) std::floor ((f - f0) * CHV_W / (f1 - f0) + 0.5); }    // stock: round
    int ovX (double f) const { return CHV_X + (int) std::floor (f * CHV_W / juce::jmax (1.0, (double) frames()) + 0.5); }
    juce::int64 fromX (int x) const { return juce::jlimit<juce::int64> (0, frames(), (juce::int64) (f0 + (x - CHV_X) * framesPerPx())); }
    // overview touch (stock SetSliceWaveWidgetController): a finger down inside the zoom box grabs it (offset kept),
    // outside it centres the box on the finger; moving pans. Zoom 0: no effect. grab = finger frame - box start.
    double grab = 0;
    void overviewDown (int x)
    {
        if (zoom == 0) return;
        const double f = (double) (x - CHV_X) * (double) frames() / CHV_W, w = f1 - f0;
        if (f >= f0 && f < f1) grab = f - f0;
        else { grab = w * 0.5; scrollBy (f - grab - f0); }
    }
    void overviewDrag (int x)
    {
        if (zoom == 0) return;
        const double f = (double) (x - CHV_X) * (double) frames() / CHV_W;
        scrollBy (f - grab - f0);
    }
    bool needsRegion() const { return A != nullptr && framesPerPx() < A->peaks.B; }
};

// [chopslicer] the OPEN list in FILES' three columns (apps/FilesApp.h): name | value ("FOLDER" on a folder row, the size
// on a file) | a folder's item count right-aligned in the value cell (grey, counted by dircount, FILES' hidden /
// companion rules). The count's draw op for visible row i (UTILITY list geometry: value cell x 429, 324 wide).
inline juce::String listValue (const juce::File& f) { return f.isDirectory() ? juce::String ("FOLDER") : fops::sizeText (f.getSize()); }
inline draw_op_t listCountOp (int i, const char* text)
{
    draw_op_t o {};
    o.kind = OP_TEXT; o.text = text; o.x = 429; o.y = UTIL_Y0 + i * UTIL_ROW_H + UTIL_TEXT_BASE; o.w = 324; o.h = UTIL_ROW_H;
    o.clip_y = UTIL_Y0 + i * UTIL_ROW_H; o.size = UTIL_TEXT_SIZE; o.xscale = UTIL_TEXT_XSCALE; o.align = 2; o.argb = 0xff5a6973u;
    return o;
}

inline juce::String timeText (double secs, bool ms = true)
{
    const int m = (int) (secs / 60.0);
    const double s = secs - m * 60.0;
    return juce::String (m) + ":" + juce::String (s, ms ? 3 : 1).paddedLeft ('0', ms ? 6 : 4);
}

// the page model. reg: the decoded window when the view needs it (else the pyramid draws it, coarser)
inline void fillModel (chop_model_t& m, const Doc& d, const Region* reg, home_model_t* home, juce::String& name, juce::String& info)
{
    std::memset (&m, 0, sizeof m);
    m.home = home;
    m.drag = -1; m.cursor_x = m.ov_cursor_x = m.play_x = m.ov_play_x = -1;
    if (d.A == nullptr) return;
    const auto& S = d.A->src;
    m.have = 1;
    m.stereo = S.ch > 1;
    name = S.file.getFileName();
    m.name = name.toRawUTF8();
    m.info = info.toRawUTF8();
    const double n = (double) S.frames;
    const bool mono = ! m.stereo;
    if (reg != nullptr && d.needsRegion() && reg->n > 0 && (double) reg->a <= d.f0 && (double) (reg->a + reg->n) >= d.f1)
    {
        const float* ch[2] = { reg->l.data(), reg->r.data() };
        wavelook_columns (nullptr, ch, 2, reg->n, d.f0 - (double) reg->a, d.f1 - (double) reg->a, CHV_W, mono ? 1 : 0, 0.012f, 0, m.det[0], m.det[1]);
    }
    else d.A->peaks.columns (d.f0, d.f1, CHV_W, mono, 0.012f, m.det[0], m.det[1]);
    d.A->peaks.columns (0.0, n, CHV_W, true, 0.03f, m.ov, nullptr);
    m.nslices = d.count(); m.sel = d.sel; m.window = d.window; m.drag = d.drag;
    m.marked = d.marked.data();
    static std::vector<unsigned char> pf;
    pf.assign ((size_t) d.count(), 0);
    for (int k = 0; k < d.count(); ++k) pf[(size_t) k] = d.proc[(size_t) k].identity() ? 0 : 1;
    m.processed = pf.data();
    // [chopslicer] detail lines: the slice starts inside the view (stock: no line at the file end; at most CH_MAXL;
    // closer than 2 px merge, except the selected slice's own lines)
    const int k0 = d.sliceAt ((juce::int64) d.f0);
    int lastX = -100;
    for (int k = k0; k < d.count() && m.nlines < CH_MAXL; ++k)
    {
        const double f = (double) d.b[(size_t) k];
        if (f > d.f1) break;
        if (f < d.f0) continue;
        const int x = d.toX (f);
        if (x >= CHV_X + CHV_W) break;
        if (x - lastX < 2 && k != d.sel && k != d.sel + 1) continue;
        m.line_x[m.nlines] = x; m.line_k[m.nlines] = k; ++m.nlines; lastX = x;
    }
    auto clampX = [] (int x) { return juce::jlimit (CHV_X, CHV_X + CHV_W, x); };
    auto ox = [&] (double f) { return juce::jlimit (CHV_X, CHV_X + CHV_W, d.ovX (f)); };
    if (d.zoom > 0) { m.ov_box_x0 = ox (d.f0) - 2; m.ov_box_x1 = ox (d.f1) + 1; }   // stock: round (ox (v0)) - 2 .. round (ox (v1)) + 1
    else { m.ov_box_x0 = 160; m.ov_box_x1 = 743; }
    if (d.count() > 0)
    {
        const double a = (double) d.b[(size_t) d.sel], z = (double) d.b[(size_t) d.sel + 1];
        if (z > d.f0 && a < d.f1) { m.sel_x0 = clampX (d.toX (a)); m.sel_x1 = clampX (d.toX (z)); }
        for (int k = 0; k < d.count(); ++k) m.ov_mark[juce::jmin (CHV_W - 1, ox ((double) d.b[(size_t) k]) - CHV_X)] = 1;
        m.ov_sel_x0 = ox (a); m.ov_sel_x1 = juce::jmax (m.ov_sel_x0 + 1, ox (z));
        if (d.window >= 0 && d.window < d.count())                      // the 16-pad window bar
        {
            const int e = juce::jmin (d.window + 16, d.count());
            const double wa = (double) d.b[(size_t) d.window], wz = (double) d.b[(size_t) e];
            if (wz > d.f0 && wa < d.f1) { m.win_x0 = clampX (d.toX (wa)); m.win_x1 = clampX (d.toX (wz)); }
            m.ov_win_x0 = ox (wa); m.ov_win_x1 = juce::jmax (m.ov_win_x0 + 1, ox (wz));
            for (int k = d.window; k < e; ++k) m.ov_pad_x[m.ov_pad_n++] = ox ((double) d.b[(size_t) k]);
        }
        if ((double) d.cursor >= d.f0 && (double) d.cursor <= d.f1) m.cursor_x = d.toX ((double) d.cursor);
        m.ov_cursor_x = ox ((double) d.cursor);
        if (d.play >= 0)
        {
            if (d.play >= d.f0 && d.play <= d.f1) m.play_x = d.toX (d.play);
            m.ov_play_x = ox (d.play);
        }
    }
    m.can_add = d.canAdd (d.addPoint());
    m.can_delete = d.sel > 0;
}

// ---------------------------------------------------------------- a settings / action popup in UTILITY's look
// (utility_popup_walk_at: title bar, label | value rows, the cursor, press = edit in place / run an action)
struct Sheet
{
    struct Row { juce::String label, value; int id = 0; bool action = false; };
    juce::String title;
    std::vector<Row> rows;
    int cursor = 0, top = 0;
    bool editing = false, open = false;
    static constexpr int kVis = 9;
    int vis() const { return juce::jmin (kVis, (int) rows.size()); }
    int y0() const { return juce::jmax (25, 230 - (37 + vis() * UTIL_ROW_H) / 2); }
    void add (const juce::String& l, const juce::String& v, int id, bool action = false) { rows.push_back ({ l, v, id, action }); }
    int id() const { return cursor >= 0 && cursor < (int) rows.size() ? rows[(size_t) cursor].id : -1; }
    void move (int d)
    {
        cursor = juce::jlimit (0, juce::jmax (0, (int) rows.size() - 1), cursor + (d > 0 ? 1 : d < 0 ? -1 : 0));
        if (cursor < top) top = cursor;
        if (cursor >= top + vis()) top = cursor - vis() + 1;
    }
    // row under the finger (-1 elsewhere inside, -2 outside, -3 the close X)
    int rowAt (int x, int y) const
    {
        const int Y = y0(), ry = Y + UPOP_ROW_Y - UPOP_Y;
        if (x >= 650 && x < 690 && y >= Y && y < Y + 36) return -3;
        if (x < UPOP_X || x >= UPOP_X + 580 || y < Y || y >= ry + vis() * UTIL_ROW_H + 4) return -2;
        if (x >= 113 && x < 675 && y >= ry && y < ry + vis() * UTIL_ROW_H) return juce::jmin ((int) rows.size() - 1, top + (y - ry) / UTIL_ROW_H);
        return -1;
    }
    void walk (emit_fn e, void* c) const
    {
        std::vector<const char*> l, v;
        for (auto& r : rows) { l.push_back (r.label.toRawUTF8()); v.push_back (r.value.toRawUTF8()); }
        utility_popup_walk_at (title.toRawUTF8(), l.data(), v.data(), (int) rows.size(), cursor, editing ? 1 : 0, y0(), top, vis(), e, c);
    }
};
}
