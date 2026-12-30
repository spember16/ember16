// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [grain] The GRAIN waveform animation: one amber line per live grain (brightness = its window) and a cyan line at the
// cloud's position, as 1.63 drew them. 25 frames a second while the shown track's cloud plays; cleared 250 ms after
// its last block. Any page showing a waveform of the track can use it: marks.tick (app, repaintFn, views, n) in tick(),
// marks.walk (e, c) after the waveform is drawn, marks.stop (app) in leave().
// [wave] On a WAVE track the same views show the table: an amber band over the source span of the frame being played
// and a cyan line at the exact position, while the note plays.
// [grainpower] Every mark goes through the view the waveform columns were made for (src/wavemarks.h: the inverse of
// wavelook_columns' column edges, absolute file frames): the Track Menu PLAYBACK thumbnail (START .. END of the track,
// not the playing note's region, which slices / step locks / LFO START move), and on the PLAYBACK full page the detail
// (the zoom range) + the overview (the whole file). Before: the note's region over the thumbnail rectangle, drawn at
// the thumbnail's place on the full page too (over the left buttons, off the waveform).
#pragma once
#include "../AppContext.h"
#include "../VoiceTree.h"
#include <algorithm>
extern "C" {
#include "../../../src/wavemarks.h"
#include "../../../src/pbdetail.h"
}

class GrainMarks
{
public:
    static constexpr int kMaxViews = 2;
    // the Track Menu PLAYBACK thumbnail (LS_L_300 da_1 at 45,229 92x37): START .. START + LENGTH clamped to the file,
    // as TrackShared's thumbnail columns (both styles)
    static wm_view_t thumbView (const TrackInfo& tr)
    {
        const juce::int64 n = tr.audio.getNumSamples(), len = juce::jmin (tr.length, n - tr.start);
        wm_view_t v { 45, 229, 92, 37, (double) tr.start, (double) (tr.start + juce::jmax<juce::int64> (0, len)) };
        return v;
    }
    // the PLAYBACK full page: detail lanes (110..309, mono or stereo) over [v0, v1), overview over the whole file
    static wm_view_t detailView (double v0, double v1) { return { PBD_X, PBD_LANE_Y0, PBD_W, PBD_LANE_Y1 + PBD_LANE_H - PBD_LANE_Y0, v0, v1 }; }
    static wm_view_t overviewView (double frames) { return { PBD_X, PBD_OV_Y, PBD_W, PBD_OV_H, 0.0, frames }; }

    template <class Repaint>
    void tick (AppContext& app, Repaint&& repaint, const wm_view_t* views, int nv)
    {
        if (sp16_offscreen) return;                              // [pushpage] the watch is the SP-16 page's
        const double now = app.nowSec();
        if (now - lastAnim < 0.04) return;
        lastAnim = now;
        nv = juce::jlimit (0, kMaxViews, nv);
        const int t = app.model.selected;
        const bool wave = app.project != nullptr && vtree::isWave (*app.project, t);               // [wave]
        const bool want = wave || (app.project != nullptr && vtree::isGrain (*app.project, t));
        app.engine.watchGrain (want ? t : -1);
        int n = 0;
        wm_mark_t mk[kMax];
        if (wave)
        {
            wav::View wv;
            if (app.engine.readWave (wv) && wv.active && wv.frames > 0)
            {
                if (wv.block != lastBlock) { lastBlock = wv.block; lastMove = now; }
                if (now - lastMove < 0.25)
                {
                    // the table's source (Engine::waveTable / wav::build): the track's region, FRAME SIZE's frame length,
                    // the frames picked evenly when there are more than the table holds
                    const auto& tr = app.project->tracks[t];
                    const juce::int64 total = tr.audio.getNumSamples();
                    const juce::int64 st = juce::jlimit<juce::int64> (0, juce::jmax<juce::int64> (0, total - 2), tr.start);
                    juce::int64 len = tr.length;
                    if (len < 2 || st + len > total) len = total - st;
                    const juce::int64 fl = len >= 2 ? wav::frameLen (vtree::waveKnob (*app.project, t, wav::FrameSize), len) : 0;
                    if (fl >= 2)
                    {
                        const juce::int64 all = juce::jmax<juce::int64> (1, len / fl);
                        for (int k = 0; k < nv; ++k) n += wm_wave (&views[k], st, fl, all, wv.frames, wv.pos, mk + n, kMax - n);
                    }
                }
            }
        }
        else if (want)
        {
            grn::View v;
            if (app.engine.readGrain (v) && v.active && v.len > 0)
            {
                if (v.block != lastBlock) { lastBlock = v.block; lastMove = now; }
                if (now - lastMove < 0.25)                   // the voice still renders (else: stopped, clear)
                    for (int k = 0; k < nv; ++k) n += wm_grains (&views[k], v.head, v.pos, v.alpha, v.ng, mk + n, kMax - n);
            }
        }
        bool same = n == count;
        for (int i = 0; same && i < n; ++i)
            same = mk[i].x == marks[i].x && mk[i].y == marks[i].y && mk[i].w == marks[i].w && mk[i].argb == marks[i].argb;
        if (same) return;
        for (int i = 0; i < count; ++i) repaint (juce::Rectangle<int> (marks[i].x, marks[i].y, marks[i].w, marks[i].h));   // old
        for (int i = 0; i < n; ++i) repaint (juce::Rectangle<int> (mk[i].x, mk[i].y, mk[i].w, mk[i].h));                     // new
        count = n;
        std::copy (mk, mk + n, marks);
    }

    void walk (emit_fn e, void* c) const
    {
        for (int i = 0; i < count; ++i)
        {
            draw_op_t o {};
            o.kind = OP_FILL; o.x = marks[i].x; o.y = marks[i].y; o.w = marks[i].w; o.h = marks[i].h; o.argb = marks[i].argb;
            e (c, &o);
        }
    }

    void stop (AppContext& app) { if (! sp16_offscreen) app.engine.watchGrain (-1); count = 0; }
    void clear() { count = 0; }                                  // the views changed (page switch): drop the old marks

private:
    static constexpr int kMax = kMaxViews * (grn::NG + 1);
    wm_mark_t marks[kMax] {};
    int count = 0;
    uint32_t lastBlock = 0;
    double lastMove = 0.0, lastAnim = 0.0;
};
