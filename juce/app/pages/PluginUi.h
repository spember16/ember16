// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [plugintype] The PLUGIN track's UI pieces shared by the TRACK MENU hub, HOME, the PLUGIN page and SELECT PLUGIN
// (docs/PLUGINS.md "The PLUGIN hub"). UI thread only.
//   * Knobs: one instance's remote-control page (else our pager over its parameters, 6 a page) as the six dock knobs:
//     labels, values, gauges, a knob turn, SHIFT knobs 5 / 6 = slots 7 / 8, the dock tab. The page is kept per track, so
//     the hub, HOME and the PLUGIN page show the same one. The instance is looked up in the rack on every use (a scene
//     change or a new pick takes it down under us).
//   * Thumb: the PLUGIN page's last canvas, shrunk for the hub's SCREEN tile (written only by the PLUGIN page's paint,
//     which tells the renderer right there: JuceRenderer caches pictures by address).
//   * hubFill / tileFill: the rack's state of a track -> the hub model (name, maker, badge, KNOBS picture) and the HOME tile.
//   * Pending: a pick from SELECT PLUGIN is carried out one painted frame later, so LOADING is on the screen while the
//     instance is created (PluginRack::choose creates it on this thread and blocks it).
#pragma once
#include "../AppContext.h"
#include "../JuceRenderer.h"
#include "../Log.h"
#include "../TrackType.h"
#include "../Sequencer.h"                                               // [locksview] the held step
#include "../plugin/PluginRack.h"
#include "../plugin/Screen.h"                                          // [sp16conf] screen/1 knobs() bank
extern "C" {
#include "../../../src/trackmenu.h"
#include "../../../src/miditrack.h"
}

namespace plugui
{
using State = PluginRack::SlotState;

inline juce::ValueTree trackTree (AppContext& app, int t)
{
    if (app.project == nullptr) return {};
    return app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t));
}
inline plug::Instance* inst (AppContext& app, int t, bool fx)
{
    return app.plugins == nullptr ? nullptr : fx ? app.plugins->effect (t) : app.plugins->instrument (t);
}
inline int& pageOf (int t, bool fx) { static int p[2][16] {}; return p[fx ? 1 : 0][t & 15]; }
inline uint32_t gen (AppContext& app, int t, bool fx) { return app.plugins == nullptr ? 0 : app.plugins->generation (t, fx); }

// ---- a pick carried out after the next painted frame ------------------------------------------------------------------
struct Pending { bool on = false; int track = 0; bool fx = false; bool none = false; PluginRack::Entry e; unsigned paintsAt = 0; double at = 0.0; };
inline Pending& pending() { static Pending p; return p; }
inline unsigned& paints() { static unsigned n = 0; return n; }               // pages that show it count their paints
inline bool loadingPick (int t, bool fx) { const auto& p = pending(); return p.on && ! p.none && p.track == t && p.fx == fx; }
inline void choose (AppContext& app, int t, bool fx, const PluginRack::Entry* e)  // nullptr = NONE
{
    auto& p = pending();
    p = {};
    p.on = true; p.track = t; p.fx = fx; p.none = e == nullptr || e->id.isEmpty(); p.paintsAt = paints();
    p.at = juce::Time::getMillisecondCounterHiRes();
    (void) app;
    if (e != nullptr) p.e = *e;
}
// true when a pick was carried out (the caller refreshes its views; pushTrackTypes is the caller's: TrackShared.h)
inline bool runPending (AppContext& app)
{
    auto& p = pending();
    if (! p.on || app.plugins == nullptr) return false;
    if (! p.none && paints() == p.paintsAt && juce::Time::getMillisecondCounterHiRes() - p.at < 150.0) return false;   // LOADING not painted yet
                                                                           // (a page that does not show it: 150 ms)
    const auto q = p;
    p = {};
    if (q.none) { if (q.fx) app.plugins->clearFx (q.track); else app.plugins->clearInstrument (q.track); }
    else app.plugins->choose (q.track, q.e, q.fx);
    pageOf (q.track, q.fx) = 0;
    return true;
}

// ---- the SCREEN tile's thumbnail --------------------------------------------------------------------------------------
struct Thumb { image_t im {}; uint32_t px[TM_THUMB_W * TM_THUMB_H] {}; bool valid = false; uint32_t of = 0; bool told = true; };
inline Thumb& thumb (int t) { static Thumb th[16]; return th[t & 15]; }
// [plaits-screen] thumbnails made outside a paint (the page was left): the renderer is told before the next page paints
inline bool& thumbsUntold() { static bool u = false; return u; }
inline void tellThumbs (JuceRenderer& r)
{
    if (! thumbsUntold()) return;
    thumbsUntold() = false;
    for (int t = 0; t < 16; ++t) if (auto& th = thumb (t); ! th.told) { th.told = true; r.imageChanged (&th.im); }
}
// box-filter the w x h canvas (0xAARRGGBB) into track t's thumbnail; `of` = the instance generation it shows
inline void makeThumb (int t, const uint32_t* src, int w, int h, uint32_t of)
{
    auto& th = thumb (t);
    th.im = { TM_THUMB_W, TM_THUMB_H, th.px };
    for (int y = 0; y < TM_THUMB_H; ++y)
        for (int x = 0; x < TM_THUMB_W; ++x)
        {
            const int x0 = x * w / TM_THUMB_W, x1 = juce::jmax (x0 + 1, (x + 1) * w / TM_THUMB_W);
            const int y0 = y * h / TM_THUMB_H, y1 = juce::jmax (y0 + 1, (y + 1) * h / TM_THUMB_H);
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int sy = y0; sy < y1; sy += 2)                            // every second row / column: plenty for 1/7
                for (int sx = x0; sx < x1; sx += 2)
                {
                    const uint32_t v = src[(size_t) sy * (size_t) w + (size_t) sx];
                    r += v >> 16 & 255; g += v >> 8 & 255; b += v & 255; ++n;
                }
            th.px[y * TM_THUMB_W + x] = 0xff000000u | (r / n) << 16 | (g / n) << 8 | (b / n);
        }
    th.valid = true; th.of = of;
}

// [sp16conf] SPEC 6.2: without remote-controls pages, the parameters that are automatable, not hidden and not read-only
// (none of those: the visible, writable ones). [push2plug] a free function: the Push encoders' banks use the same list.
inline std::vector<clap_id> pagerIds (const plug::Instance* in)
{
    std::vector<clap_id> v;
    if (in == nullptr) return v;
    for (auto& p : in->paramList())
        if ((p.flags & CLAP_PARAM_IS_AUTOMATABLE) && ! (p.flags & (CLAP_PARAM_IS_HIDDEN | CLAP_PARAM_IS_READONLY))) v.push_back (p.id);
    if (v.empty())                                                         // a plug-in that flags nothing automatable: its
        for (auto& p : in->paramList())                                    // visible, writable ones (never an empty dock)
            if (! (p.flags & (CLAP_PARAM_IS_HIDDEN | CLAP_PARAM_IS_READONLY))) v.push_back (p.id);
    return v;
}

// ---- the six dock knobs ---------------------------------------------------------------------------------------------
struct Knobs
{
    int track = -1;
    bool fx = false;
    plug::Instance* bound = nullptr;
    uint32_t boundGen = 0;                                                 // the rack's generation of bound
    int page = 0, pages = 1;
    clap_id ids[8];
    juce::String pageName, labels[6];
    knob_view_t knob[6] {};
    int shown = 0;                                                         // knobs with a parameter on this page
    // [locksview] INSTRUMENT step locks: while a step is held the knobs show and turn THAT step (its lock, else the sound's
    // value), on the PLUGIN page, the TRACK MENU hub and HOME alike. lockable = red label (docs/UI_STYLE.md), locked = the
    // stock frame round the label, as on the other pages
    bool lockable[6] {}, locked[6] {};
    int step = -1;                                                         // the held step shown (-1 = the sound)

    Knobs() { clear(); }
    void clear() { bound = nullptr; page = 0; pages = 1; pageName = {}; shown = 0; v1 = {}; for (auto& i : ids) i = CLAP_INVALID_ID; for (int k = 0; k < 6; ++k) { labels[k] = {}; knob[k] = {}; } }
    bool live (AppContext& app) const { return bound != nullptr && bound == inst (app, track, fx) && boundGen == gen (app, track, fx); }
    // attached to what the rack has for track t now (no instance = settled too: nothing to re-read every tick)
    bool matches (AppContext& app, int t, bool isFx) const { return track == t && fx == isFx && bound == inst (app, t, isFx) && boundGen == gen (app, t, isFx); }
    // (re)attach to track t's instance (or effect); false = none
    static unsigned& attaches() { static unsigned n = 0; return n; }      // (the UI sweep checks an idle hub stays at rest)
    bool attach (AppContext& app, int t, bool isFx, bool shift = false)
    {
        ++attaches();
        track = t; fx = isFx;
        clear();
        bound = inst (app, t, isFx);
        boundGen = gen (app, t, isFx);
        installLocks (app);                                                // [locksview]
        if (bound == nullptr) return false;
        v1 = plug::Screen::knobBankOf (bound, true);                       // [sp16conf] SPEC 6.3
        pages = v1.valid ? 1 : bound->remotePages() > 0 ? (int) bound->remotePages() : juce::jmax (1, ((int) pagerIds().size() + 5) / 6);
        setPage (pageOf (t, isFx), shift);
        return true;
    }
    void installLocks (AppContext& app)
    {
        auto on = [this, &app] { return ! fx && app.seq != nullptr && app.plugins != nullptr && ttype::of (trackTree (app, track)) == ttype::Instrument; };
        heldStep = [on, &app] { return on() && ! app.held ("shift") ? app.seq->heldStep() : -1; };
        lockRead = [this, on, &app] (clap_id id, int hs, double& v)
        {
            if (! on() || ! app.plugins->canLock (track, id)) return 0;
            return hs >= 0 && app.plugins->lockValue (track, app.seq->currentPattern(), hs, id, v) ? 2 : 1;
        };
        lockTurn = [this, &app] (clap_id id, double delta)
        {
            const int hs = heldStep();
            if (hs < 0) return false;
            app.plugins->turnLock (track, app.seq->currentPattern(), hs, id, delta);
            app.seq->stepKnobTurned();                                     // a lock edit: the key's release keeps the step on
            return true;
        };
    }
    std::function<int()> heldStep;
    std::function<int (clap_id, int, double&)> lockRead;                   // 0 = no step lock for it, 1 = none here, 2 = v is the lock
    void setPage (int p, bool shift = false)
    {
        if (bound == nullptr) return;
        page = (p % pages + pages) % pages;
        pageOf (track, fx) = page;
        for (auto& i : ids) i = CLAP_INVALID_ID;
        pageName = {};
        clap_remote_controls_page_t pg {};
        if (v1.valid)
        {   // [sp16conf] SPEC 6.3: a plug-in shown through screen/1 whose knobs() returns true: its six ids, its tab name
            for (int k = 0; k < 6; ++k) ids[k] = v1.ids[k] == SIXTEEN_SCREEN_V1_INVALID_PARAM_ID ? CLAP_INVALID_ID : v1.ids[k];
            pageName = juce::String (v1.name);
        }
        else if (bound->remotePages() > 0 && bound->remotePage ((uint32_t) page, pg))
        {
            for (int k = 0; k < 8; ++k) ids[k] = pg.param_ids[k];
            pageName = juce::String (pg.section_name).isNotEmpty() && juce::String (pg.section_name) != pg.page_name
                         ? juce::String (pg.section_name) + " / " + juce::String (pg.page_name) : juce::String (pg.page_name);
        }
        else
        {
            const auto pl = pagerIds();                                     // [sp16conf] SPEC 6.2: automatable, visible, writable
            for (int k = 0; k < 6; ++k) if (page * 6 + k < (int) pl.size()) ids[k] = pl[(size_t) (page * 6 + k)];
            pageName = "PARAMETERS";
        }
        read (shift);
    }
    // labels, values, gauges of the page (SHIFT: knobs 5 / 6 = slots 7 / 8); true when a value text changed
    // SHIFT on knobs 5 / 6 = the page's slots 7 / 8, on a page that has them; else SHIFT = fine as on 1 - 4
    int slotOf (int k, bool shift) const { return shift && k >= 4 && ids[k + 2] != CLAP_INVALID_ID ? k + 2 : k; }
    bool read (bool shift)
    {
        bool ch = false;
        shown = 0;
        const int hs = heldStep ? heldStep() : -1;                         // [locksview]
        ch |= hs != step; step = hs;
        for (int k = 0; k < 6; ++k)
        {
            const auto before = juce::String (knob[k].value);
            labels[k] = {}; knob[k] = {};
            const bool wasLocked = locked[k];
            lockable[k] = locked[k] = false;                               // [locksview]
            const int slot = slotOf (k, shift);
            if (bound == nullptr || ids[slot] == CLAP_INVALID_ID) { ch |= before.isNotEmpty(); continue; }
            const auto* p = bound->param (ids[slot]);
            if (p == nullptr) { ch |= before.isNotEmpty(); continue; }
            double v = bound->value (p->id);
            if (lockRead) { const int r = lockRead (p->id, hs, v); lockable[k] = r > 0; locked[k] = r == 2; }   // [locksview]
            ch |= wasLocked != locked[k];
            labels[k] = juce::String (p->name).toUpperCase();
            std::snprintf (knob[k].value, sizeof knob[k].value, "%s", bound->valueShown (p->id, v).c_str());   // [globalkey] "K:" = GLOBAL KEY drives it
            knob[k].gauge = p->min < 0.0 && p->max > 0.0 ? 2 : 1;
            knob[k].pos = (float) (p->max > p->min ? (v - p->min) / (p->max - p->min) : 0.0);
            knob[k].dim = (p->flags & CLAP_PARAM_IS_READONLY) ? 1 : 0;
            shown = k + 1;
            ch |= before != juce::String (knob[k].value);
        }
        return ch;
    }
    // the six knobs (enc_fast 0..5) turn the page's parameters; true when one moved
    bool turn (const panel_state_t& ps, bool shift)
    {
        if (bound == nullptr) return false;
        bool moved = false;
        for (int k = 0; k < 6; ++k)
            if (const int d = ps.enc_delta[k], q = ps.enc_fast[k]; d != 0 || q != 0)
            {
                const int slot = slotOf (k, shift);
                if (ids[slot] == CLAP_INVALID_ID) continue;
                const clap_id id = ids[slot];
                const auto* p = bound->param (id);
                if (p == nullptr || (p->flags & CLAP_PARAM_IS_READONLY)) continue;
                const double span = p->max - p->min;
                const double step = (p->flags & CLAP_PARAM_IS_STEPPED) ? 1.0 : span / (shift ? 1000.0 : 128.0);
                // [knobaccel] the faster the turn the bigger the step, the unit's own rule (src/encaccel.h) as on the other pages (it was one step a
                // click however fast: a slow poll's d >= 3 never came at 200 polls a second). SHIFT = fine, and a short choice (MODEL, VOICES): click by click
                const int a = shift || ((p->flags & CLAP_PARAM_IS_STEPPED) && span < 40.0) ? d : q;
                if (a == 0) continue;
                if (lockTurn && lockTurn (id, a * step)) { moved = true; continue; }   // [instruments] a held step: its lock
                bound->setValue (id, bound->value (id) + a * step);
                moved = true;
            }
        return moved;
    }
    // the plug-in's page requests (a tab tap on its screen, a remote-controls change); true when the page changed
    bool poll (bool shift)
    {
        if (bound == nullptr) return false;
        bool ch = false;
        if (const int sp = bound->takeSuggestedPage(); sp >= 0 && sp != page) { setPage (sp, shift); ch = true; }
        if (bound->remoteChanged() && ! v1.valid) { pages = juce::jmax (1, (int) bound->remotePages()); setPage (page, shift); ch = true; }
        if (v1.valid)                                                      // [sp16conf] the screen/1 bank follows its tabs
        {
            const auto b = plug::Screen::knobBankOf (bound, true);
            if (b.valid && (std::memcmp (b.ids, v1.ids, sizeof b.ids) != 0 || std::strcmp (b.name, v1.name) != 0)) { v1 = b; setPage (0, shift); ch = true; }
        }
        return ch;
    }
    // [sp16conf] SPEC 6.2: without remote-controls pages, the parameters that are automatable, not hidden and not read-only
    // (none of those: the visible, writable ones)
    std::vector<clap_id> pagerIds() const { return plugui::pagerIds (bound); }   // [push2plug] shared with the Push encoders
    plug::Screen::KnobBank v1;                                             // [sp16conf] valid: the encoders follow knobs()
    std::function<bool (clap_id, double)> lockTurn;                        // [instruments] true = written as a step lock
    juce::String pageText() const { return pageName.toUpperCase() + (pages > 1 ? " " + juce::String (page + 1) + "/" + juce::String (pages) : juce::String()); }
    // the dock tab: the plug-in's NAME first (that is what tells tracks apart), then the page number "n/m" when there are
    // several pages; the page's own name is on the KNOBS tile. [uipolish] (was "NAME · PAGE n/m": the name was cut to
    // "SP..." to keep the page). A name too long for the tab's 108 px ends in "..."; withName false = the page alone.
    juce::String tab (bool withName) const
    {
        if (bound == nullptr) return {};
        const juce::String num = (withName ? "  " : " ") + juce::String (page + 1) + "/" + juce::String (pages);
        auto fits = [] (const juce::String& s) { text_set_xscale (100); const int w = text_width (s.toRawUTF8(), 11); return w <= 108; };
        if (! withName)
        {   // [plughdr] "DREAMS / MACROS 1/9" is wider than the tab: the page's own name + number, never the number cut off
            if (fits (pageText()) || pages <= 1) return pageText();
            auto p = pageName.fromLastOccurrenceOf (" / ", false, false).toUpperCase();
            if (fits (p + num)) return p + num;
            while (p.length() > 1 && ! fits (p.trimEnd() + "..." + num)) p = p.dropLastCharacters (1);
            return p.trimEnd() + "..." + num;
        }
        auto nm = juce::String (bound->info().name).toUpperCase();
        const juce::String no = pages > 1 ? num : juce::String();
        if (fits (nm + no)) return nm + no;
        while (nm.length() > 1 && ! fits (nm.trimEnd() + "..." + no)) nm = nm.dropLastCharacters (1);
        return nm.trimEnd() + "..." + no;
    }
    // the dock: stock's base, values + gauges, the labels as the shared dock text label (grey: no step locks), the tab
    void walkDock (emit_fn e, void* c, const juce::String& tabText) const
    {
        knob_view_t kv[6];
        for (int k = 0; k < 6; ++k) { kv[k] = knob[k]; kv[k].label = nullptr; }
        trackmenu_walk_dock (kv, nullptr, e, c);
        for (int k = 0; k < 6; ++k) if (labels[k].isNotEmpty()) dock_text_label (e, c, labels[k].toRawUTF8(), k, lockable[k] ? 1 : 0, knob[k].dim);
        static const int CX[6] = { 11, 150, 288, 426, 564, 702 };           // [locksview] as VoicePages' locked knobs
        for (int k = 0; k < 6; ++k) if (locked[k]) skin_sliced ("p0631_recordframe", nullptr, CX[k] + 3, 405 + 7, 81, 15, e, c);
        midi_walk_dock_tab (tabText.toRawUTF8(), e, c);
    }
};

// ---- the hub model / HOME tile from the rack ----------------------------------------------------------------------------
inline int hubState (AppContext& app, int t, bool fx)
{
    const auto td = trackTree (app, t);
    if (loadingPick (t, fx)) return TM_PLUG_LOADING;
    if (td.getProperty (fx ? "sp16xPluginFx" : ttype::of (td) == ttype::Instrument ? ttype::kEngineProp : "sp16xPlugin").toString().isEmpty()) return TM_PLUG_NONE;   // [instruments]
    if (app.plugins == nullptr) return TM_PLUG_FAILED;
    switch (app.plugins->state (t, fx))
    {
        case State::Up:        return TM_PLUG_UP;
        case State::Scanning:  return TM_PLUG_LOADING;
        case State::Missing:   return TM_PLUG_NOTFOUND;
        case State::Blocked:   return TM_PLUG_BLOCKED;
        case State::NotUsable:
        case State::Failed:    return TM_PLUG_FAILED;
        case State::None:      break;
    }
    return TM_PLUG_LOADING;                                                // chosen, not synced yet
}
// the hub's PLUGIN fields of track t (name row, SCREEN / KNOBS tiles, PLUGIN FX row); k = that track's dock knobs
inline void hubFill (AppContext& app, trackmenu_model_t& m, int t, const Knobs* k)
{
    const auto td = trackTree (app, t);
    m.plug_state = hubState (app, t, false);
    m.plug_inert = m.plug_state != TM_PLUG_UP ? 1 : 0;
    const bool eng = ttype::of (td) == ttype::Instrument;                  // [instruments] the engine's props
    const auto id = td.getProperty (eng ? ttype::kEngineProp : "sp16xPlugin").toString();
    auto name = td.getProperty (eng ? "sp16xEngineName" : "sp16xPluginName").toString();
    juce::String maker;
    if (auto* in = inst (app, t, false)) { name = in->info().name; maker = in->info().vendor; }
    else if (app.plugins != nullptr)
        if (const auto* e = app.plugins->entryOf (id, td.getProperty ("sp16xPluginFile").toString())) { if (name.isEmpty()) name = e->name; maker = e->vendor; }
    if (loadingPick (t, false)) { name = pending().e.name; maker = pending().e.vendor; }   // the pick being loaded
    else if (id.isEmpty()) name = {};
    else if (name.isEmpty()) name = td.getProperty ("sp16xPluginFile").toString().upToLastOccurrenceOf (".clap", false, true);
    std::snprintf (m.plug_name, sizeof m.plug_name, "%s", name.toRawUTF8());
    std::snprintf (m.plug_maker, sizeof m.plug_maker, "%s", maker.toUpperCase().toRawUTF8());
    m.plug_page[0] = 0; m.plug_page_no = 1; m.plug_pages = 1; m.plug_nknobs = 0;
    if (k != nullptr && k->bound != nullptr && k->track == t && ! k->fx)
    {
        std::snprintf (m.plug_page, sizeof m.plug_page, "%s", k->pageName.toUpperCase().toRawUTF8());
        m.plug_page_no = k->page + 1; m.plug_pages = k->pages; m.plug_nknobs = k->shown;
        for (int i = 0; i < 6; ++i) m.plug_knob[i] = k->knob[i].pos;
    }
    const auto& th = thumb (t);
    m.plug_thumb = th.valid && inst (app, t, false) != nullptr && th.of == gen (app, t, false) ? &th.im : nullptr;
    auto fxName = td.getProperty ("sp16xPluginFxName").toString();
    if (auto* fi = inst (app, t, true)) fxName = fi->info().name;
    std::snprintf (m.plugfx_name, sizeof m.plugfx_name, "%s", td.getProperty ("sp16xPluginFx").toString().isEmpty() ? "" : fxName.toUpperCase().toRawUTF8());
    const int fs = hubState (app, t, true);
    m.plugfx_dim = m.plugfx_name[0] && ((fs != TM_PLUG_UP && fs != TM_PLUG_LOADING) || (app.plugins != nullptr && app.plugins->bypassed (t, true))) ? 1 : 0;   // [sp16conf] + BYPASS
    m.plug_bypass = app.plugins != nullptr && app.plugins->bypassed (t, false) ? 1 : 0;   // [sp16conf] SPEC 12
}
// the HOME tile's name of a PLUGIN track: the plug-in, or its state dimmed
inline void tileFill (AppContext& app, track_view_t& tv, int t)
{
    const auto td = trackTree (app, t);
    const int st = hubState (app, t, false);
    const bool eng = ttype::of (td) == ttype::Instrument;                  // [instruments]
    auto nm = td.getProperty (eng ? "sp16xEngineName" : "sp16xPluginName").toString();
    if (auto* in = inst (app, t, false)) nm = in->info().name;
    tv.name_dim = 1;
    if (st == TM_PLUG_NONE) nm = eng ? "NO INSTRUMENT" : "NO PLUGIN";
    else if (st == TM_PLUG_NOTFOUND) nm = eng ? "ENGINE MISSING" : "NOT FOUND";
    else if (st == TM_PLUG_BLOCKED) nm = "BLOCKED";
    else if (st == TM_PLUG_FAILED) nm = "NOT LOADED";
    else tv.name_dim = st == TM_PLUG_LOADING ? 1 : 0;
    std::snprintf (tv.name, sizeof tv.name, "%s", nm.toRawUTF8());
}
}
