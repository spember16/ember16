// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [pushpage] Push's own page and own selected track (user 2026-12-22: Push open on track 5's REVERB while the SP-16
// stays on track 3's PLAYBACK; no lock, no mode: whoever navigates moves only itself).
//
// How: the pages, the navigator (PushAppHost.h) and everything they call read ONE place for "where am I": the Shell's
// current page and AppContext's selected track, TRACK MENU model, held buttons and BACK targets. Push has its own set of
// all of them (this struct) and its own page objects. Shell::PushScope swaps the two sets for as long as Push's code
// runs (UI thread only, nothing else runs meanwhile), so no page had to learn about a second user. Push's page is never
// drawn: sp16_offscreen is 1 in the scope, the walkers then only make the parameter dock, which goes to DockTap.
//
// Not for every page: what records, loads files or sets up the machine exists once (owns() below). Push opening one of
// those opens it on the SP-16, works it there as before (follow), and leaving it puts the SP-16 back where it was.
#pragma once
#include <map>
#include <memory>
#include "../Page.h"
#include "../Focus.h"
#include "../JuceRenderer.h"

namespace push
{
struct Side
{
    explicit Side (juce::Typeface::Ptr tf) : renderer (tf) { renderer.tapOnly = true; }

    // ---- the other set: swapped with the live one inside a PushScope (outside it is Push's, inside the SP-16's)
    ::Page* current = nullptr;                          // nullptr: no Push / not started
    PageId id = PageId::TrackMenu;
    int selected = 0;
    trackmenu_model_t tm {};
    knob_view_t knob[6] {};                           // HOME's dock (home_model_t)
    panel_state_t panel {};                           // what Push holds: SHIFT, its knobs of this poll
    PageId xyFrom = PageId::Home, keyFrom = PageId::Home, masterFrom = PageId::Mixer, modFrom = PageId::TmMod;
    bool reopenDetail = false;
    focus::Walker walker;
    bool selSwallow = false, focusDirty = false;

    // ---- Push's own
    std::map<PageId, std::unique_ptr<::Page>> pages;    // made when first opened
    JuceRenderer renderer;                            // tapOnly
    juce::Image clipOnly;                             // a Graphics needs a target; nothing is drawn into it
    panel_state_t in {};                              // Push's page input of this poll (Panel::merge)
    uint8_t backWas = 0, selWas = 0, shiftWas = 0;
    bool dirty = false;                               // the dock may look different: walk it
    double walkedAt = -1.0, readAt = -1.0;
    uint32_t gen = 0;                                 // project tree changes Push's page has seen
    int kind = -1;                                    // its track's type then
    unsigned walks = 0;                               // log / tests

    // ---- a page that exists once: Push works the SP-16's (follow), `want` = asked for inside a scope
    bool follow = false, wantShared = false, wantUnit = false;
    PageId want = PageId::Home, backId = PageId::Home;
    int backSel = 0;

    static bool owns (PageId p)
    {
        switch (p)
        {
            case PageId::Utility: case PageId::Browse: case PageId::SamplingEdit: case PageId::LiveSampling:
            case PageId::Project: case PageId::ProjectOpen: case PageId::ProjectName: case PageId::RenderAudio:
            case PageId::BpmQuantize: case PageId::MasterKey: case PageId::LengthPop: case PageId::AtSetting: case PageId::App:
            case PageId::TouchCalibration: case PageId::StripUser1: case PageId::StripUser2: case PageId::Plugin: return false;
            default: return true;
        }
    }
    // one track's page: another track's edits do not show on it
    static bool trackPage (PageId p)
    {
        switch (p)
        {
            case PageId::Home: case PageId::Mixer: case PageId::TrackSetting: case PageId::SceneManager: case PageId::Arranger:
            case PageId::MixFx: case PageId::OutputSetting: case PageId::Master: case PageId::GlobalKey: case PageId::Xy: return false;
            default: return true;
        }
    }
};
} // namespace push
