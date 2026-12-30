// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Shared by TRACK MENU (hub + sub-pages), MIXER and TRACK SETTING: the current scene's track data in the project tree
// (stock ProjectData > SceneDataN > TrackDataM), the TRACK MENU block model refresh, track mute/solo, the master
// meter and touch handling of the TRACK MENU header/block (sub-pages call trackMenuTouch() for everything above
// their dock). UI thread only.
#pragma once
#include "../AppContext.h"
#include "../Log.h"
#include "../Sequencer.h"                    // [merge] the SEQUENCE strip shows the sequencer's live steps
#include "../midi/MidiHub.h"                 // [merge] TRACK TYPE MIDI: the hub's MIDI-track list follows
#include "../fx/FxTree.h"                    // [fxframe] FX slots: bypass to the engine
#include "../TrackType.h"                    // [tracktypes]
#include "../midi/MidiTrack.h"               // [tracktypes]
#include "../midi/As1Presets.h"              // [miditracks]
#include "../midi/CcRows.h"                  // [ccrows] MIDI hub CC1..CC4 rows
#include "../midi/GuideLib.h"                // [synthpick] the SYNTH button's name
#include "../mix/MasterTree.h"               // [masterpage] the master volume cap while MASTER is ON
#include "../WaveLook.h"                       // [wavelook]
#include "../FxAnim.h"                         // [fxanim] FX row icons
#include "../Focus.h"                          // [bigknob] selector walk
#include "../mfx/Tree.h"                       // [midifx]
#include "../MasterKey.h"                      // [midifx] ECHO SCALE
#include "../../../src/encaccel.h"              // [knobfiles] stock position-knob step
#include "PluginUi.h"                          // [plugintype] the PLUGIN hub / HOME / picker pieces
#include "../plugin/PluginNotes.h"             // [plugnotes] PLUGIN track notes: flags, NOTE THRU
#include "../mod/ModMatrix.h"                  // [modmatrix] the MOD half of the LFO cell
#include "../Features.h"
extern "C" {
#include "../../../src/trackmenu.h"
}

namespace tracks
{
inline juce::ValueTree scene (AppContext& app)
{
    if (app.project == nullptr) return {};
    // [pushpage] the node names are made once: this is asked for thousands of times a second while a Push is connected (its pad
    // colours), and building the text + looking it up in JUCE's string pool cost more than the search itself
    static const std::vector<juce::Identifier> ids = [] { std::vector<juce::Identifier> v; for (int i = 0; i < 64; ++i) v.emplace_back ("SceneData" + juce::String (i)); return v; }();
    const int sc = app.project->scene;
    return app.project->tree.getChildWithName (sc >= 0 && sc < 64 ? ids[(size_t) sc] : juce::Identifier ("SceneData" + juce::String (sc)));
}
inline juce::ValueTree track (AppContext& app, int t)
{
    static const std::vector<juce::Identifier> ids = [] { std::vector<juce::Identifier> v; for (int i = 0; i < 16; ++i) v.emplace_back ("TrackData" + juce::String (i)); return v; }();
    return scene (app).getChildWithName (t >= 0 && t < 16 ? ids[(size_t) t] : juce::Identifier ("TrackData" + juce::String (t)));
}
inline juce::ValueTree routing (AppContext& app) { return scene (app).getChildWithName ("RoutingData"); }
inline juce::UndoManager* undo() { return nullptr; }
}

// [midifx] MIDI FX rows / slots of the selected track (pages/MidiFxPage.h)
namespace mfxui
{
using tracks::track;
// [testerfix] tracks whose notes run through a MIDI FX chain: MIDI / AS-1 (kind >= 2) and PLUGIN tracks (the engine's
// mfxMidiMask = playsNotes(), PLUGIN included). The MIDI FX page's pick gate was kind >= 2 only, so a tile picked for a
// PLUGIN track closed the picker and wrote nothing (tester report 2026-12-21). FREEZE TO PATTERN and the per-pattern
// OFF stay MIDI / AS-1 only (not checked against PLUGIN steps: FreezeOps writes MIDI NOTE words).
inline bool notesTrack (const AppContext& app) { return app.tm.kind >= 2 || app.tm.plugin_track != 0; }
inline bool bypassed (const juce::ValueTree& td, int s) { const auto n = mfxtree::slotNode (td, s); return n.isValid() && (bool) n.getProperty ("bBypass", false); }
// one track's slots of one scene -> the engine (a bypassed slot = NONE there); the MASTER KEY with it (ECHO SCALE).
// Every scene keeps its own set (scene recall): the engine plays the playing scene's.
inline void pushScene (AppContext& app, int sc, int t)
{
    if (app.project == nullptr) return;
    const auto td = app.project->tree.getChildWithName ("SceneData" + juce::String (sc)).getChildWithName ("TrackData" + juce::String (t));
    auto& h = app.engine.midiFx();
    for (int s = 0; s < mfx::kSlots; ++s)
    {
        int32_t v[mfx::kParams];
        mfxtree::values (td, s, v);
        h.setSlot (sc, t, s, bypassed (td, s) ? nullptr : mfxtree::type (td, s), v);
    }
}
inline void pushKey (AppContext& app)
{
    if (app.project == nullptr) return;
    const auto k = mkey::noteKey (app.project->tree);                 // [globalkey]
    app.engine.midiFx().setKey (k.root, k.minor);
    app.engine.midiFx().setUiScene (app.project->scene);
}
inline void push (AppContext& app, int t) { if (app.project != nullptr) pushScene (app, app.project->scene, t); pushKey (app); }
inline void pushAll (AppContext& app)
{
    if (app.project == nullptr) return;
    for (int sc = 0; sc < mfx::kScenes; ++sc) for (int t = 0; t < 16; ++t) pushScene (app, sc, t);
    pushKey (app);
}
// [package] the track already has a PLUGIN FX chosen (shown even when the package hides PLUGIN FX)
inline bool pluginFxInUse (AppContext& app, int t) { return track (app, t).getProperty ("sp16xPluginFx").toString().isNotEmpty(); }
// the hub's three rows ("ARP UP", "ECHO x4", "OFF")
inline void refreshRows (AppContext& app)
{
    auto& m = app.tm;
    const auto td = track (app, app.model.selected);
    m.mfx_rows = m.kind >= 2 && feat::on (feat::MidiFx) ? 1 : 0;   // [package] MIDI FX hidden: no rows
    for (int s = 0; s < 3; ++s)
    {
        const auto* d = mfxtree::type (td, s);
        m.mfx_bypass[s] = bypassed (td, s) ? 1 : 0;
        m.mfx_uid[s] = d != nullptr ? d->uid : 0;
        // [uipolish] the row icon as the FX rows: [fxicons3] by uid (src/fxicons.h), else the code-drawn icon, NONE = stock's no-entry tile icon
        m.mfx_fn[s] = d != nullptr ? d->icon : nullptr;
        m.mfx_none[s] = d == nullptr ? 1 : 0;
        if (d == nullptr) { std::snprintf (m.mfx_text[s], sizeof m.mfx_text[s], "NONE"); continue; }   // [uipolish] stock's word (A15)
        int32_t v[mfx::kParams]; mfxtree::values (td, s, v);
        char sum[24] {};
        if (d->summary != nullptr) d->summary (sum, v);
        std::snprintf (m.mfx_text[s], sizeof m.mfx_text[s], "%s%s%s", d->rowName, sum[0] ? " " : "", sum);
    }
    if (app.seq != nullptr && m.kind >= 2 && app.seq->patternMfxOff (app.model.selected))   // [freeze] this pattern plays dry   // [freeze] this pattern plays dry
        for (int s = 0; s < 3; ++s)
        {
            m.mfx_bypass[s] = 1;
            if (mfxtree::type (td, s) != nullptr) std::snprintf (m.mfx_text[s], sizeof m.mfx_text[s], "OFF (PATTERN)");
        }
}
// [freeze] SHIFT + tap a MIDI FX row: the shown pattern's MIDI FX OFF flag of the selected track (FREEZE TO PATTERN sets it)
inline bool togglePatternOff (AppContext& app)
{
    if (app.seq == nullptr || app.tm.kind < 2) return false;
    const int t = app.model.selected;
    const bool on = ! app.seq->patternMfxOff (t);
    app.seq->setPatternMfxOff (app.seq->currentScene(), app.seq->currentPattern(), t, on);
    refreshRows (app);
    logLine ("MIDI FX track " + juce::String (t + 1) + " pattern " + juce::String (app.seq->currentPattern() + 1) + (on ? ": OFF (PATTERN)" : ": ON"));
    return true;
}
inline bool toggleBypass (AppContext& app, int s)
{
    auto td = track (app, app.model.selected);
    auto n = mfxtree::slotNode (td, s);
    if (! n.isValid()) return false;
    const bool on = ! (bool) n.getProperty ("bBypass", false);
    n.setProperty ("bBypass", on, nullptr);
    push (app, app.model.selected);
    refreshRows (app);
    logLine ("MIDI FX" + juce::String (s + 1) + " track " + juce::String (app.model.selected + 1) + " bypass " + (on ? "on" : "off"));
    return true;
}
}

namespace tracks
{

// [multitrack] a MIDI / AS-1 track's tile / strip name: NOTES TO "T1 CH.2" (a dead route: "T1 CH.2 --", *dead set), else
// stock's "MIDI CH.n" / "MIDI CH.OFF" (the stored MIDI OUT channel)
inline void midiName (AppContext& app, int t, char* out, size_t n, bool* dead = nullptr)
{
    if (dead != nullptr) *dead = false;
    if (const auto r = plugnotes::routeOf (app, t); r.valid())
    {
        const bool live = plugnotes::routeLive (app, t);
        std::snprintf (out, n, "%s%s", noteroute::label (r).toRawUTF8(), live ? "" : " --");
        if (dead != nullptr) *dead = ! live;
        return;
    }
    const int ch = app.midi != nullptr ? app.midi->outChannel (t) : t;
    if (ch >= 0) std::snprintf (out, n, "MIDI CH.%d", ch + 1); else std::snprintf (out, n, "MIDI CH.OFF");
}
// The tile view of one track on HOME (colour, type badge) from the tree.
inline void refreshTile (AppContext& app, int t)
{
    auto td = track (app, t);
    if (! td.isValid()) return;
    const int c = (int) td.getProperty ("colourIndex", t);
    app.model.track[t].color = skin_color (51 + (c >= 0 && c < 16 ? c : t));
    const auto ty = ttype::of (td);                                         // [tracktypes] AS-1 shows MIDI badges
    app.model.track[t].type = ty == ttype::Thru ? 1 : ttype::isMidiFamily (ty) ? 2 : 0;
    app.model.track[t].plugin = ty == ttype::Instrument ? 2 : ty == ttype::Plugin ? 1 : 0;   // [instruments] 2 = INSTRUMENT                // [uipolish] A4: the PLUGIN badge
    app.model.track[t].name_dim = 0;                                         // [plugintype] (PLUGIN: tileFill)
    if (ttype::isMidiFamily (ty) && app.midi != nullptr)                    // stock: the tile / track box read MIDI CH.n
    {
        bool dead = false;
        midiName (app, t, app.model.track[t].name, sizeof app.model.track[t].name, &dead);   // [multitrack] or T1 CH.2
        app.model.track[t].name_dim = dead ? 1 : 0;
    }
    else if (ty == ttype::Thru) app.model.track[t].name[0] = 0;
    else if (ttype::isPluginLike (ty))                                      // [plugintrack] the plug-in's name
    {
        plugui::tileFill (app, app.model.track[t], t);                      // [plugintype] or its state, dimmed
        app.model.track[t].ts = app.model.track[t].loop = app.model.track[t].gate = 0;
    }
}

// [tracktypes] what the TRACK MENU popup page (pages/TrackTypePages.h) shows, and where it goes back to
struct PopRequest { enum Mode { TrackType, SelectCh, Bank, Program, PluginSelect, SynthSelect, NotesTo } mode = TrackType; PageId back = PageId::TrackMenu; };   // [plugintype] PluginSelect [multitrack] NotesTo
inline PopRequest& popRequest() { static PopRequest r[2]; return r[sp16_offscreen ? 1 : 0]; }     // [pushpage] one for the SP-16, one for Push's own page (these three)

// [plugintrack] what the PLUGIN page opens with: SELECT PLUGIN at once, the track's PLUGIN FX instead of its instrument
struct PluginRequest { bool select = false, fx = false; };
inline PluginRequest& pluginRequest() { static PluginRequest r[2]; return r[sp16_offscreen ? 1 : 0]; }

// [plugintype] the hub's / HOME's dock knobs of the selected PLUGIN track (PluginUi.h; the PLUGIN page has its own)
inline plugui::Knobs& hubKnobs() { static plugui::Knobs k[2]; return k[sp16_offscreen ? 1 : 0]; }
// the dock shows the plug-in's knobs: a PLUGIN track's SCREEN / KNOBS tile focused (hub), or the track selected (HOME)
inline bool plugDock (const trackmenu_model_t& m) { return m.plugin_track && ! m.plug_inert && (m.focus == TM_PLAYBACK || m.focus == TM_AMP); }

// BYPASS mode is per track in stock (byte +0x40e1 + track): kept here, UI state only (not saved)
inline bool* bypassModes() { static bool b[16] {}; return b; }

// [opt C9] PLAYBACK thumbnail columns, cached per (sample, region): refreshTrackMenu runs on every enter, track change,
// voice-page knob turn, BROWSE assign and scene change; the scan below (stride 4 over the region) only runs when a
// track's sample or start / length changed. The sample is held weakly (a freed sample's address can come back after
// OPEN).
// sample draws at 1/4 height, an L-only stereo sample draws a flat line): min / max per column of START .. END at the
// sample's own scale (JUCE AudioThumbnail, vertical zoom 1.0), the RIGHT channel of a stereo file (drawChannel
// channel 1), the channel of a mono one. (Before: |peak| of both channels, normalised to the region's peak.)
struct WaveThumb
{
    std::weak_ptr<SampleData> sample;
    const SampleData* raw = nullptr;
    juce::int64 start = -1, length = -1;
    float wave[TM_WAVE_N], wmin[TM_WAVE_N];
};
inline WaveThumb* waveThumbs() { static WaveThumb w[32]; return w; }
inline int& waveThumbNext() { static int n = 0; return n; }
inline int& waveThumbScans() { static int n = 0; return n; }      // scans actually run (log / measurement)
inline void stockThumbScan (const TrackInfo& tr, float* mx, float* mn)
{
    const auto& a = tr.audio;
    const int dc = a.getNumChannels() > 1 ? 1 : 0;                                  // [pcm] native: getSample
    const juce::int64 len = juce::jmin (tr.length, (juce::int64) a.getNumSamples() - tr.start);   // [touch] LENGTH may run past the file (stock)
    for (int x = 0; x < TM_WAVE_N; ++x)
    {
        const auto s0 = tr.start + len * x / TM_WAVE_N, s1 = juce::jmax (s0 + 1, tr.start + len * (x + 1) / TM_WAVE_N);
        float hi = -1.0e9f, lo = 1.0e9f;
        for (auto s = s0; s < s1 && s < a.getNumSamples(); s += 4) { const float d = a.getSample (dc, s); hi = juce::jmax (hi, d); lo = juce::jmin (lo, d); }
        if (hi < lo) hi = lo = 0.0f;
        mx[x] = juce::jlimit (-1.0f, 1.0f, hi); mn[x] = juce::jlimit (-1.0f, 1.0f, lo);
    }
}
inline const WaveThumb& waveThumbFor (const TrackInfo& tr)
{
    auto* c = waveThumbs();
    for (int i = 0; i < 32; ++i)
        if (c[i].raw != nullptr && c[i].raw == tr.sample.get() && c[i].start == tr.start && c[i].length == tr.length
            && c[i].sample.lock().get() == tr.sample.get())
            return c[i];
    auto& w = c[waveThumbNext()];
    waveThumbNext() = (waveThumbNext() + 1) % 32;
    stockThumbScan (tr, w.wave, w.wmin);
    w.sample = tr.sample; w.raw = tr.sample.get(); w.start = tr.start; w.length = tr.length;
    ++waveThumbScans();
    return w;
}

// [locks] the dock cell (knob position 0..5) under x, -1 = between cells (stock LS_L_120 cells at 11, 150, .. 87 wide)
inline int dockCellAt (int x)
{
    static const int cx[6] = { 11, 150, 288, 426, 564, 702 };
    for (int i = 0; i < 6; ++i) if (x >= cx[i] - 6 && x < cx[i] + 93) return i;
    return -1;
}
// [fix163] a tap on the LFO dock that opens a destination list: 1 = DESTINATION (knob 6), 2 = DEST 2 (SHIFT + DESTINATION as
// 1.63, or the DEST 2 box itself, knob 4), 0 = none. Not while a step is held (a lock gesture).
inline int lfoDestTap (AppContext& app, int x, int y)
{
    if (y < 391 || (app.seq != nullptr && app.seq->heldStep() >= 0)) return 0;
    const int c = dockCellAt (x);
    return c == 5 ? (app.held ("shift") ? 2 : 1) : c == 3 ? 2 : 0;
}
// [mixermotion] the dock motion badge's touch zone (cell under x, -1 = none): 32 x 28 around the 16 x 12 badge under
// the gauge (that part of a cell had no tap of its own; hold step + tap keeps the lock-mode cycle, SHIFT + tap = CLEAR)
inline int motionDockMark (int x, int y)
{
    static const int cx[6] = { 11, 150, 288, 426, 564, 702 };
    if (y < 452) return -1;
    for (int i = 0; i < 6; ++i) if (x >= cx[i] + TM_MOTION_BADGE_X - 8 && x < cx[i] + TM_MOTION_BADGE_X + 24) return i;
    return -1;
}
// [grain] TIME STRETCH of a SAMPLE track: 0 OFF, 1 RESMPL, 2 M.TMP, 3 GRAIN, [wave] 4 WAVE. [fix163] One place for the
// two pages that turn it (HOME knob 4, SET SCALE knob 2): a GRAIN / WAVE track parks stock's mode at Off, so reading the
// mode alone says OFF, and writing it alone leaves the track in GRAIN.
inline int stretchOf (const ProjectInfo& p, int t)
{
    const auto& s = p.tracks[t].stretch;
    return vtree::isWave (p, t) ? 4 : vtree::isGrain (p, t) ? 3 : s == "Resample" ? 1 : s == "MT" ? 2 : 0;
}
inline const char* stretchShown (int i) { static const char* n[5] = { "OFF", "RESMPL", "M.TMP", "GRAIN", "WAVE" }; return n[juce::jlimit (0, 4, i)]; }
// OFF -> RESMPL -> M.TMP -> GRAIN (our 1.63 order) -> [wave] WAVE, one step per turn event like 1.63's knob. GRAIN / WAVE
// park stock's stretchMode at Off (stock opens the project with TIME STRETCH OFF); see vtree::setGrain / setWave.
// UNVERIFIED: stock's own step rate for this knob. Returns true when it changed.
inline bool stepStretch (AppContext& app, int t, int d)
{
    auto* p = app.project;
    if (p == nullptr) return false;
    auto& tr = p->tracks[t];
    const int cur = stretchOf (*p, t);
    const int top = feat::on (feat::Grain) ? 4 : 2;                       // [package] GRAIN / WAVE hidden: stock's three
    if (cur > top && d > 0) return false;                                 // a GRAIN track stays until turned down
    const int nxt = cur > top ? top : juce::jlimit (0, top, cur + (d > 0 ? 1 : -1));
    if (nxt == cur) return false;
    static const char* mode[3] = { "Off", "Resample", "MT" };
    if (nxt == 4) vtree::setWave (*p, t, true);                      // (switches GRAIN off)
    else if (nxt == 3) { if (cur == 4) vtree::setWave (*p, t, false); vtree::setGrain (*p, t, true); }
    else
    {
        if (vtree::isGrain (*p, t)) vtree::setGrain (*p, t, false);
        if (vtree::isWave (*p, t)) vtree::setWave (*p, t, false);
        tr.stretch = mode[nxt];
        vtree::set (*p, t, "PlaybackData", "stretchMode", tr.stretch);
    }
    app.model.track[t].ts = nxt;
    app.engine.trackChanged (t);
    // [merge] M.TMP needs the sample's band split (made at load only for M.TMP tracks): split it in the background
    if (nxt == 2 && app.projects != nullptr) app.projects->splitTrack (t);
    return true;
}

// The TRACK MENU block model (app.tm) for the selected track: FX slots, bypass flags, thumbnails, steps.
// [seqmarks] the TRACK MENU SEQUENCE strip of the selected track from the sequencer: on / off of the pattern, and for
inline bool refreshStrip (AppContext& app)
{
    auto* sq = app.seq;
    if (sq == nullptr) return false;
    auto& m = app.tm;
    const int t = app.model.selected & 15;
    const auto& d = sq->trackDefaults (t);
    const int n = juce::jlimit (1, seq::kMaxSteps, sq->patternLength()), bar = sq->shownBar() & 15;   // [polylong] 16 bars
    bool ch = n != m.nsteps || bar != m.strip_bar;
    m.nsteps = n; m.strip_bar = bar;
    if (const unsigned mm = sq->motionStepMask (t, bar * 16, 16); mm != m.motion_mask) { m.motion_mask = mm; ch = true; }   // [motionrec]
    // [tidy3] stock draws on-steps past a shortened pattern length too (check2_strip_len8.png: Length 8, steps 9 / 13
    // marked in the normal colour), so every on step of the shown bar is marked
    const int held = sq->heldStep();
    int lock = 0;
    const bool own = sq->trackHasLength (t);                           // [polylong] outside the track's loop: dimmed
    const int la = sq->trackStart (t), le = la + sq->trackLength (t);
    for (int s = 0; s < seq::kMaxSteps; ++s)
    {
        const int on = sq->stepIsOn (t, s) ? 1 : 0;
        const unsigned char out = own && on && (s < la || s >= le) ? 1 : 0;
        ch = ch || out != m.step_out[s];
        m.step_out[s] = out;
        short off = 0;
        unsigned char rt = 0, sh = 0;
        if (on && s / 16 == bar)
        {
            const int32_t o = sq->stepParam (t, s, 10), c = sq->stepParam (t, s, 0xb), f = sq->stepFlags (t, s);
            off = (short) juce::jlimit (-999, 999, o == seq::kNoLock ? d.offset : (int) o);
            rt = (c == seq::kNoLock ? d.retrigCount : (int) c) >= 2 ? 1 : 0;
            sh = f == 0xb ? 1 : f == 8 ? 2 : 0;
        }
        ch = ch || on != m.steps[s] || off != m.step_off[s] || rt != m.step_retrig[s] || sh != m.step_shade[s];
        m.steps[s] = on; m.step_off[s] = off; m.step_retrig[s] = rt; m.step_shade[s] = sh;
    }
    // [tidy3] stock (check2_seq_steplock_held.png vs S_f03_tm_held5.png): while a held step has a SEQUENCE lock
    // (OFFSET 10 / RETRIGGER CNT 0xb / SPD 0xc) the strip tile is drawn selected (blue); bit k = that knob's lock
    if (held >= 0)
        for (int k = 0; k < 3; ++k)
            if (sq->stepParam (t, held, 10 + k) != seq::kNoLock) lock |= 1 << k;
    ch = ch || lock != m.seq_lock;
    m.seq_lock = lock;
    {   // [mixtile] the MIXER tile is drawn selected while the held step has a VOLUME / PAN / SEND lock (ids 0xd..0xf; a
        // MIDI / AS-1 track's words there are CC1 locks: not shown; THRU has no steps); repainted here (the caller repaints the strip only)
        int ml = 0;
        if (held >= 0 && app.model.track[t].type == 0)
            for (int k = 0; k < 3; ++k) if (sq->stepParam (t, held, 0xd + k) != seq::kNoLock) ml |= 1 << k;
        if (held >= 0 && app.model.track[t].type == 2)                      // [midimixer] MIDI MIXER locks
            for (int k = 0; k < 3; ++k) if (sq->mixLock (t, held, k) >= 0) ml |= 1 << k;
        if (ml != m.mix_lock) { m.mix_lock = ml; int x, y, w, h; trackmenu_layout (&m); trackmenu_tile_bounds (TM_MIXER, &x, &y, &w, &h); if (app.repaint) app.repaint ({ x, y, w, h }); }   // [fxtiles]
    }
    return ch;
}

// and MIXER by the id, FX1 / FX2 only while that slot holds the destination's effect; FX3 and DEST 2 are ours.
inline unsigned lfoArrow (const juce::ValueTree& td, int dest)
{
    if (dest >= 10 && dest <= 13) return TM_TO_PLAYBACK;
    if (dest >= 20 && dest <= 23) return TM_TO_AMP;
    if (dest >= 30 && dest <= 32) return TM_TO_MIXER;
    fx::DestRef r;
    if (! fx::decodeDest (dest, r) || r.slot < 0 || r.slot > 2) return 0;
    const auto* ty = fxtree::type (td.getChildWithName ("InsertFx" + juce::String (r.slot)));
    return ty != nullptr && std::strcmp (ty->treeName, r.treeName) == 0 ? TM_TO_FX1 << r.slot : 0;
}
inline void refreshTrackMenu (AppContext& app)
{
    auto& m = app.tm;
    m.bypass_mode = bypassModes()[app.model.selected & 15] ? 1 : 0;
    m.home = &app.model;
    const int t = app.model.selected;
    m.motion_rec = ! feat::on (feat::Motion) || app.seq == nullptr ? 0 : app.seq->motionTrack (t) ? 2 : 1;   // [motionswitch]
    auto td = track (app, t);
    // [fxframe] our 1.63: SAMPLE / THRU tracks show three FX rows (FX3 = InsertFx2, missing = NONE); MIDI keeps two
    m.nfx = td.getProperty ("trackMode", "Sample").toString() == "Midi" ? 2 : 3;
    m.mfx_rows = 0;                                                          // [midifx] set below for MIDI / AS-1
    {   // [tracktypes] the type's block
        const auto ty = ttype::of (td);
        m.kind = ttype::isPluginLike (ty) ? 0 : (int) ty;                          // [plugintrack] the SAMPLE block
        m.plugin_track = ty == ttype::Instrument ? 2 : ty == ttype::Plugin ? 1 : 0;   // [instruments] 2 = INSTRUMENT
        m.plugfx_hide = feat::on (feat::PluginFx) || mfxui::pluginFxInUse (app, app.model.selected) ? 0 : 1;   // [package] an effect already there stays
        if (m.plugin_track) refreshTile (app, t);                           // [uipolish] A4: HOME's reload writes the sample's name / M.TMP back
        if (m.mix_midi != (ttype::isMidiFamily (ty) ? 1 : 0)) { m.mix_midi = ttype::isMidiFamily (ty) ? 1 : 0; m.mix_vel = 0.0f; m.mix_held = m.mix_stuck = 0; }   // [midimixer]
        m.soft_limit = app.project != nullptr && (bool) app.project->tree.getProperty ("bSoftLimitter", false) ? 1 : 0;   // [integrate]
        m.midi_ch = app.midi != nullptr ? app.midi->outChannel (t) + 1 : t + 1;   // [multitrack] the stored channel (a routed track sends none)
        {   // [multitrack] NOTES TO: the button, the strip text, the CC rows of a routed track (nothing goes out)
            static char notesTos[2][24];                                       // [pushpage] each side's own text (m keeps the pointer)
            char (&notesTo)[24] = notesTos[sp16_offscreen ? 1 : 0];
            m.notes_to = nullptr; m.notes_to_dead = 0; m.route[0] = 0;
            if (ty == ttype::Midi)
            {
                const auto r = plugnotes::routeOf (app, t);
                const bool live = r.valid() && plugnotes::routeLive (app, t);
                if (r.valid()) std::snprintf (notesTo, sizeof notesTo, "T%d PLUGIN", r.track + 1); else std::snprintf (notesTo, sizeof notesTo, "MIDI OUT");
                m.notes_to = notesTo;
                m.notes_to_dead = r.valid() && ! live ? 1 : 0;
                if (r.valid()) midiName (app, t, m.route, sizeof m.route);
            }
        }
        auto o = td.getChildWithName ("MidiTrackData").getChildWithName ("MidiOtherData");
        m.bank_msb = juce::jlimit (0, 127, (int) o.getProperty ("bankselmsb", 0));
        m.bank_lsb = juce::jlimit (0, 127, (int) o.getProperty ("banksellsb", 0));
        m.program = juce::jlimit (0, 127, (int) o.getProperty ("programchange", 0));
        m.preset = nullptr;
        if (ty == ttype::As1)
        {
            m.bank_msb = juce::jlimit (0, 9, m.bank_lsb); m.program = juce::jlimit (0, 98, m.program);
            m.preset = as1presets::name (m.bank_msb, m.program);
        }
        if (m.kind >= 2) ccrows::fill (m, td);                                  // [ccrows]
        if (m.route[0])                                                         // [multitrack] phase 1: CCs not to the plug-in
            for (int s = 0; s < 4; ++s) { std::snprintf (m.cc_text[s], sizeof m.cc_text[s], "TO PLUG-IN: OFF"); m.cc_active[s] = 0; m.cc_bypass[s] = 1; }
        {   // [synthpick] the SYNTH button (MIDI tracks): the picked guide's synth, "NONE"
            static std::string synthNames[2];
            std::string& synthName = synthNames[sp16_offscreen ? 1 : 0];        // [pushpage]
            m.synth = nullptr;
            if (ty == ttype::Midi)
            {
                const auto rel = guide::trackGuide (td);
                const auto* g = guide::of (td);
                synthName = g != nullptr ? g->device : rel.isNotEmpty() ? rel.fromLastOccurrenceOf ("/", false, false).upToLastOccurrenceOf (".", false, false).toStdString() : std::string ("NONE");
                for (auto& ch : synthName) ch = (char) std::toupper ((unsigned char) ch);
                m.synth = synthName.c_str();
            }
        }
    }
    for (int s = 0; s < TM_MAX_FX; ++s)
    {
        auto fx = td.getChildWithName ("InsertFx" + juce::String (s));
        const auto type = fxtree::typeName (fx);                           // [airwindows] loaded effects: our side data
        m.fx_type[s] = trackmenu_fx_index (type.toRawUTF8());
        m.fx_name[s] = fx::rowName (type.toRawUTF8());                     // [fxapps] ours without a stock picture
        if (fxtree::missingName (fx).isNotEmpty()) m.fx_name[s] = "MISSING";   // [airwindows] its folder is not here (the FX page names it)
        m.bypass_fx[s] = (bool) fx.getProperty ("bBypass", false);
        fxanim::baseFor (type.toRawUTF8(), m.fx_src[s], m.fx_fn[s], m.fx_kind[s]);   // [fxanim] the row icon
    }
    auto amp = td.getChildWithName ("AmpEnvelopeData");
    m.amp_attack = (float) (double) amp.getProperty ("attackNorm", 0.0);
    m.amp_hold = (float) (double) amp.getProperty ("holdNorm", 1.0);
    m.amp_release = (float) (double) amp.getProperty ("releaseNorm", 0.0);
    m.bypass_amp = (bool) amp.getProperty ("bBypass", false);
    auto lfo = td.getChildWithName ("LfoData");
    m.amp_decay = juce::jlimit (0, 127, (int) lfo.getProperty ("ampDecay", 0)) / 127.0f;      // [mod] A-H-D-S-R
    m.amp_sustain = juce::jlimit (0, 127, (int) lfo.getProperty ("ampSustain", 0)) / 127.0f;
    const auto lt = lfo.getProperty ("type").toString();
    m.lfo_type = lt == "Triangle" ? 1 : lt == "Saw" ? 2 : lt == "Square" ? 3 : 0;   // names other than Sine UNVERIFIED
    m.bypass_lfo = (bool) lfo.getProperty ("bypass", false);
    m.lfo_to = 0;                                            // [fix163] the arrows from the LFO tile
    if (m.kind < 2 && ! m.plugin_track)
        for (const char* pr : { "destination", "destination2" }) m.lfo_to |= lfoArrow (td, (int) lfo.getProperty (pr, 0));
    {   // [modmatrix] SAMPLE tracks: the LFO cell splits into LFO over MOD; the MOD half shows the rows in use
        m.mod_split = feat::on (feat::ModMatrix) && (m.kind == 0 || m.kind >= 2) && ! m.plugin_track ? 1 : 0;   // [modmidi] + MIDI / AS-1
        trackmenu_layout (&m);                                               // [fxtiles] layout B with the split cell
        const auto tb = mod::mx::fromText (lfo.getProperty ("sp16appMod").toString().toRawUTF8());
        int used = 0, pad = 0;
        for (const auto& r : tb.r) if (r.dest != mod::None) { ++used; if ((r.src >= 0 && r.src <= 3) || (r.via >= 0 && r.via <= 3)) ++pad; }
        m.mod_rows = used; m.mod_pad = pad;
        if (! m.mod_split && m.focus == TM_MOD) m.focus = TM_LFO;
    }
    m.bypass_play = (bool) td.getChildWithName ("PlaybackData").getProperty ("bBypass", false);
    m.nwave = 0;
    m.nsteps = 16;
    std::fill (std::begin (m.steps), std::end (m.steps), 0);
    m.strip_bar = 0;                                         // [seqmarks]
    std::fill (std::begin (m.step_off), std::end (m.step_off), (short) 0);
    std::fill (std::begin (m.step_retrig), std::end (m.step_retrig), (unsigned char) 0);
    std::fill (std::begin (m.step_shade), std::end (m.step_shade), (unsigned char) 0);
    if (auto* p = app.project)
    {
        const auto& tr = p->tracks[t];
        if (tr.used && tr.length > 0 && ! m.plugin_track && ! sp16_offscreen)    // PLAYBACK thumbnail: peak per column of the region
        {
            if (tr.sample != nullptr)                        // [opt C9] cached per sample + region
            {
                const auto& w = waveThumbFor (tr);
                std::memcpy (m.wave, w.wave, sizeof m.wave); std::memcpy (m.wmin, w.wmin, sizeof m.wmin);
            }
            else stockThumbScan (tr, m.wave, m.wmin);       // no shared sample (fillTrack always attaches one when used)
            m.wminmax = 1;                                   // [pbplay]
            m.nwave = TM_WAVE_N;
            m.wl = nullptr;
            m.tgain = 1.0f;
            if (wavelook::on())                              // [wavelook] TWO TONE: START .. END
            {
                const juce::int64 n = tr.audio.getNumSamples(), len = juce::jmin (tr.length, n - tr.start);
                if (len > 0)
                {
                    m.wl = wavelook::emitter();
                    // [pbplay] normalised like the STOCK style above (the user's pick, 2026-11-27): gain = 1 / the region's
                    // peak over both channels (floor 1e-6, as the scan), from the same columns without the minimum
                    // line; the minimum line is then asked for at 0.04 / gain so it stays 0.04 of the lane once scaled
                    wavelook::columns (tr.sample, tr.audio, n, (double) tr.start, (double) (tr.start + len), TM_WAVE_N, true, 0.0f, m.twave, nullptr);
                    float top = 1.0e-6f;
                    for (int x = 0; x < TM_WAVE_N; ++x)
                        if (m.twave[x].mn <= m.twave[x].mx) top = juce::jmax (top, std::abs (m.twave[x].mn), std::abs (m.twave[x].mx));
                    m.tgain = 1.0f / top;
                    wavelook::columns (tr.sample, tr.audio, n, (double) tr.start, (double) (tr.start + len), TM_WAVE_N, true, 0.04f / m.tgain, m.twave, nullptr);
                }
            }
        }
        if (app.seq != nullptr) refreshStrip (app);          // [merge] the playing scene/pattern incl. unsaved edits
        else
        {
            m.nsteps = p->pat.length;
            for (int s = 0; s < p->pat.length && s < 64; ++s) m.steps[s] = p->pat.on[t][s] ? 1 : 0;
        }
    }
    mfxui::refreshRows (app);                                                // [midifx] MIDI / AS-1: the MIDI FX rows
    if (m.plugin_track)                                                      // [plugintype] the PLUGIN block
    {
        auto& k = hubKnobs();
        if (! k.matches (app, t, false)) k.attach (app, t, false, app.held ("shift"));
        plugui::hubFill (app, m, t, &k);
        const int f = m.focus;                                               // the focus is shared by every track's hub
        if (f < 0 || f == TM_BROWSE || f == TM_SAMPLING || (f >= TM_MFX1 && f <= TM_MFX3) || ((f == TM_PLAYBACK || f == TM_AMP) && m.plug_inert))
            m.focus = m.plug_inert ? TM_FX1 : TM_PLAYBACK;                   // (trackmenu.c plug_tile_shown)
    }
    else if (m.focus == TM_PLUGFX) m.focus = TM_FX1;
}

// Mute / solo masks from the tree (TrackData muteSetting / soloSetting) to the engine.
inline void pushMuteSolo (AppContext& app)
{
    if (app.seq != nullptr) app.seq->syncMutes();          // [patmute] a hand-over the tree has not seen yet comes first
    uint32_t mute = 0, solo = 0;
    for (int t = 0; t < 16; ++t)
    {
        auto td = track (app, t);
        if ((bool) td.getProperty ("muteSetting", false)) mute |= 1u << t;
        if ((bool) td.getProperty ("soloSetting", false)) solo |= 1u << t;
    }
    app.engine.setMuteSolo (mute, solo);    // [trackmenu] Engine
}

// TRACK TYPE of every track to the engine (only SAMPLE tracks play their sample).
inline void pushTrackTypes (AppContext& app)
{
    uint32_t mask = 0, thru = 0, plug = 0;
    for (int t = 0; t < 16; ++t)
    {
        const auto td = track (app, t);
        const auto mode = td.getProperty ("trackMode", "Sample").toString();
        if (ttype::isPluginLike (ttype::of (td))) plug |= 1u << t;               // [plugintrack] not a sample player
        else if (mode == "Sample") mask |= 1u << t;
        if (mode.equalsIgnoreCase (ttype::modeString (ttype::Thru))) thru |= 1u << t;   // [integrate]
    }
    app.engine.setSampleTracks (mask);
    app.engine.setThruTracks (thru);                                    // [integrate] LINE IN through the chain
    app.engine.setPluginTracks (plug);                                  // [plugintrack]
    plugnotes::push (app);                                              // [plugnotes] MIDI note path flags + NOTE THRU
    if (app.pluginsChanged) app.pluginsChanged();                       // [plugintrack] instances follow the tree
}

// [plugintype] a SELECT PLUGIN pick, one painted frame later (PluginUi.h): carried out from the Shell's tick
inline bool runPluginPending (AppContext& app)
{
    const int t = plugui::pending().track;
    if (! plugui::runPending (app)) return false;
    pushTrackTypes (app);
    refreshTile (app, t);
    if (t == app.model.selected) refreshTrackMenu (app);
    if (app.repaint) app.repaint ({ 0, 0, SCREEN_W, SCREEN_H });
    return true;
}

inline void toggleTrackFlag (AppContext& app, int t, const char* prop)
{
    if (app.seq != nullptr) app.seq->syncMutes();          // [patmute]
    auto td = track (app, t);
    if (! td.isValid()) return;
    const bool on = ! (bool) td.getProperty (prop, false);
    td.setProperty (prop, on, undo());
    pushMuteSolo (app);
    logLine ("track " + juce::String (t + 1) + " " + prop + " " + (on ? "on" : "off"));
}

// [masterpage 2026-12-20] while the MASTER page's chain is ON the master volume stops at 100 (0 dB, unity): the chain
// runs before the volume, so the CEILING holds at the output. OFF = 0..127 as before (the stored value untouched).
constexpr int kMasterUnity = 100;
inline int masterVolumeMax (AppContext& app)
{
    return app.project != nullptr && mastertree::read (app.project->tree).on ? kMasterUnity : 127;
}
// the master volume in effect (what the knobs show): the stored value, capped while MASTER is ON
inline int masterVolume (AppContext& app)
{
    if (app.project == nullptr) return 100;
    return juce::jmin ((int) app.project->tree.getProperty ("masterVolume", 100), masterVolumeMax (app));
}
// Master volume (ProjectData masterVolume) to the engine.
inline void pushMaster (AppContext& app)
{
    if (app.project == nullptr) return;
    app.engine.setMasterVolume (masterVolume (app));                         // [trackmenu] Engine ([masterpage] capped)
}
// a master volume edit (every knob / Push / OSC path): from the value in effect, within 0..masterVolumeMax; true =
// held at the MASTER cap (the knob shows MAX)
inline bool nudgeMasterVolume (AppContext& app, int d)
{
    if (app.project == nullptr) return false;
    const int mx = masterVolumeMax (app), v = juce::jlimit (0, mx, masterVolume (app) + d);
    app.project->tree.setProperty ("masterVolume", v, nullptr);
    pushMaster (app);
    return mx < 127 && d > 0 && v >= mx;
}

// [knobaccel] a value knob: the faster it turns the further each click goes (slow 1, then 2, 4 and 7). It was "3 clicks in one poll = x4", which
// never came at 200 polls a second, so LFO, AMP, GRAIN, MASTER, pressure, strip and CC knobs crept at any speed. HOME, MIXER, the effects and
// the instruments use the unit's own rule (enc_fast). now < 0 = the clock; calls within one poll share its speed.
inline int accel (int d, double now = -1.0)
{
    static double at = -10.0, rate = 0.0; static bool up = true;
    if (d == 0) return 0;
    if (std::abs (d) >= 3) return d * 4;
    if (now < 0.0) now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (const double dt = now - at; dt > 0.003 || dt < 0.0)
    {
        const bool on = dt > 0.0 && dt < 0.2 && (d > 0) == up; at = now; up = d > 0;
        rate = on ? rate + 0.4 * (std::abs (d) / dt - rate) : 0.0;                                     // clicks a second
    }
    return d * (rate < 13.0 ? 1 : rate < 21.0 ? 2 : rate < 32.0 ? 4 : 7);
}

// [knobfiles] stock's frame-position knob step (EP085_Main_R): each unit of the ACCELERATED encoder value (panel
// round (5 x shown frames / W) frames = 5 pixels of the waveform at the current zoom; SHIFT = 1 frame. W = 581 on
inline juce::int64 posKnobStep (double shownFrames, double w, bool fine) { return (juce::int64) encaccel_pos_step (shownFrames, w, fine ? 1 : 0); }

// [optui] the rows of a two-channel level meter that draw differently now: bar = (int) (v + 0.5) rows from the foot, peak marker =
// 2 rows from row (int) (peak + 0.5) down (from 2 on; src/home.c walk_meter, src/mixer.c bar). Empty = the same picture:
// nothing is repainted (it was: any move of half a pixel, and always the whole column).
struct MeterRows
{
    int lo = 1 << 20, hi = -1;                                              // rows above the foot, hi exclusive
    void add (float b0, float p0, float b1, float p1, int h)
    {
        const auto px = [h] (float v) { return juce::jlimit (0, h, (int) (v + 0.5f)); };
        const int o = px (b0), n = px (b1), po = px (p0), pn = px (p1);
        if (o != n) { lo = juce::jmin (lo, o, n); hi = juce::jmax (hi, o, n); }
        if (po != pn)
            for (const int p : { po, pn }) if (p >= 2) { lo = juce::jmin (lo, p - 2); hi = juce::jmax (hi, p); }
    }
    juce::Rectangle<int> rect (int x, int w, int bottom) const { return hi < 0 ? juce::Rectangle<int>() : juce::Rectangle<int> (x, bottom - hi, w, hi - lo); }
};

constexpr double kMeterMs = 33.0;                                           // every page's level meters: about 30 steps a second
// The master meter (same movement as HOME), stepped every `ms`; the area to repaint (empty = its picture is the same)
inline juce::Rectangle<int> stepMasterMeter (AppContext& app, double& last, double ms = kMeterMs)
{
    if (sp16_offscreen) return {};                                          // [pushpage] the peaks are the SP-16 page's
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (now - last < ms) return {};
    const float dt = (float) juce::jmin (0.1, (now - last) / 1000.0);
    last = now;
    float pk[2];
    app.engine.takeMeterPeaks (pk[0], pk[1]);
    MeterRows rows;
    for (int c = 0; c < 2; ++c)
    {
        const float mdb = pk[c] > 1.0e-6f ? 20000.0f * std::log10 (pk[c]) : -100000.0f;
        const float b0 = app.model.meter[c], p0 = app.model.peak[c];
        meter_step (&app.model.meter[c], &app.model.peak[c], meter_px (mdb), dt);
        rows.add (b0, p0, app.model.meter[c], app.model.peak[c], METER_H);
    }
    return rows.rect (METER_X0, METER_X1 + METER_W - METER_X0, METER_BOTTOM);
}
inline juce::Rectangle<int> masterMeterArea() { return { METER_X0, METER_BOTTOM - METER_H - 2, METER_X1 + METER_W - METER_X0, METER_H + 4 }; }

// The page a TRACK MENU tile opens (stock: first tap = select + its parameters).
inline PageId pageOf (int focus, int kind = 0, bool plugin = false)
{
    // [plugintype] PLUGIN hub: SCREEN / KNOBS show the plug-in's knobs in the hub's own dock (again = the PLUGIN page),
    // the PLUGIN FX row opens on a tap only (a selector walk over it stays on the hub)
    if (plugin && (focus == TM_BROWSE || focus == TM_SAMPLING || focus == TM_PLAYBACK || focus == TM_AMP || focus == TM_PLUGFX))
        return PageId::TrackMenu;
    if (kind >= 2)                                                          // [tracktypes] MIDI / AS-1 tiles
        return focus == TM_PLAYBACK ? PageId::TmMidiNote : focus == TM_AMP ? PageId::TmMidiCc1 : focus == TM_FX1 ? PageId::TmMidiCc2
             : focus == TM_FX2 ? PageId::TmMidiCc3 : focus == TM_FX3 ? PageId::TmMidiCc4                   // [ccrows] rows
             : focus == TM_LFO ? PageId::TmLfo : focus == TM_SEQUENCE ? PageId::TmSequence
             : focus == TM_MIXER ? PageId::TmMixer                          // SET SCALE: hub button; [mixtile] MIXER
             : focus == TM_MFX1 ? PageId::TmMfx1 : focus == TM_MFX2 ? PageId::TmMfx2 : focus == TM_MFX3 ? PageId::TmMfx3   // [midifx]
             : PageId::TrackMenu;
    switch (focus)
    {
        case TM_BROWSE:   return PageId::Browse;
        case TM_SAMPLING: return PageId::SamplingEdit;
        case TM_PLAYBACK: return PageId::TmPlayback;
        case TM_AMP:      return PageId::TmAmpEnv;
        case TM_FX1:      return PageId::TmFx1;
        case TM_FX2:      return PageId::TmFx2;
        case TM_LFO:      return PageId::TmLfo;
        case TM_SEQUENCE: return PageId::TmSequence;
        case TM_FX3:      return PageId::TmFx3;                // [fxframe]
        case TM_MIXER:    return PageId::TmMixer;              // [mixtile]
        case TM_MOD:      return PageId::TmMod;                // [modmatrix]
        default:          return PageId::TrackMenu;
    }
}

// TRACK TYPE: stock's list popup SAMPLE / THRU / MIDI / TORAIZ AS-1 (stock screen tt_picker: cursor on the current
// type; selector turns, press sets; no confirmation on an empty track). setTrackType applies a pick.
inline void setTrackType (AppContext& app, ttype::Type ty)
{
    const int t = app.model.selected;
    auto td = track (app, t);
    if (! td.isValid() || ttype::of (td) == ty) return;
    if (ttype::isPluginLike (ttype::of (td)) && ! ttype::isPluginLike (ty) && app.seq != nullptr) app.seq->clearPlugNoteWords (t);   // [plugnotes] ([instruments] PLUGIN <-> INSTRUMENT keeps them)
    if (ty != ttype::Midi) td.removeProperty ("sp16xNoteRoute", nullptr);   // [multitrack] NOTES TO: MIDI tracks only (AS-1 / SAMPLE / THRU / PLUGIN clear it)
    const bool modeChanged = ttype::write (td, ty);
    if (modeChanged)
    {
        miditrack::resetForMode (td, ty == ttype::As1);
        if (app.seq != nullptr) app.seq->clearMidiModeLocks (t);
    }
    if (app.seq != nullptr) app.seq->dropMotionTrack (app.seq->currentScene(), t);   // [motionrec] user 2026-12-01 (logged)
    const juce::String next = ttype::modeString (ty);
    if (app.project) app.project->tracks[t].mode = next;
    pushTrackTypes (app);                                   // the engine plays samples of SAMPLE tracks only
    if (app.midi != nullptr) app.midi->loadProject (app.project);   // [merge] MIDI tracks send notes (re-read, panics)
    if (modeChanged) { miditrack::pushNote (app.midi, t, td); miditrack::sendBankProgram (app.midi, t, td); }   // [miditracks] stock sends BANK / PROGRAM 0
    refreshTile (app, t);
    refreshTrackMenu (app);
    logLine ("track " + juce::String (t + 1) + " TRACK TYPE " + ttype::listName (ty));
}

inline bool toggleBypassOf (AppContext& app, int focus)
{
    auto td = track (app, app.model.selected);
    juce::ValueTree n;
    const char* prop = "bBypass";
    if (const int ms = trackmenu_mfx_slot (focus); ms >= 0) return mfxui::toggleBypass (app, ms);   // [midifx]
    if (app.tm.plugin_track && (focus == TM_PLAYBACK || focus == TM_AMP || focus == TM_PLUGFX))   // [sp16conf] SCREEN / KNOBS = the plug-in,
    {                                                                                          // PLUGIN FX = its effect (SPEC 12 BYPASS)
        const bool ok = app.plugins != nullptr && app.plugins->toggleBypass (app.model.selected, focus == TM_PLUGFX);
        if (ok) refreshTrackMenu (app);
        return ok;
    }
    if (app.tm.kind >= 2)                                                   // [tracktypes] MIDI: CC1 / CC2 MidiBypassFlg (0 / 1)
    {
        const int cp = trackmenu_cc_page (focus);                           // [ccrows] CC3 / CC4 rows: our nodes, same flag
        if (cp == 0 && focus != TM_LFO) return false;
        if (focus != TM_LFO)
        {
            auto c = cp >= 3 ? miditrack::ccMake (td, cp) : miditrack::cc (td, cp);
            if (! c.isValid()) return false;
            const int on = (int) c.getProperty ("MidiBypassFlg", 0) ? 0 : 1;
            c.setProperty ("MidiBypassFlg", on, undo());
            logLine (juce::String ("bypass ") + c.getType().toString() + (on ? " on" : " off") + " (MIDI CC sends: UNVERIFIED effect)");
            refreshTrackMenu (app);
            return true;
        }
    }
    if (focus == TM_AMP) n = td.getChildWithName ("AmpEnvelopeData");
    else if (const int fs = trackmenu_fx_slot (focus); fs >= 0 && fs < app.tm.nfx)        // [fxframe] FX1..FX3
    {
        n = td.getChildWithName ("InsertFx" + juce::String (fs));
        if (! n.isValid() && fs == 2) n = fxtree::node (app, app.model.selected, 2, true);
    }
    else if (focus == TM_LFO) { n = td.getChildWithName ("LfoData"); prop = "bypass"; }
    if (! n.isValid()) return false;
    const bool on = ! (bool) n.getProperty (prop, false);
    n.setProperty (prop, on, undo());
    if (const int fs = trackmenu_fx_slot (focus); fs >= 0) fxtree::setBypass (app, app.model.selected, fs);   // [fxframe]
    refreshTrackMenu (app);
    logLine (juce::String ("bypass ") + n.getType().toString() + " " + (on ? "on" : "off"));
    return true;
}

// Touches above the dock on every TRACK MENU screen (hub and sub-pages). Returns true when handled. The back icon goes
// to `back` (hub: HOME; sub-pages: the hub).
// [touch2] what trackMenuTouch would act on, as a stock button: back icon / TRACK TYPE / BYPASS (lit 0.146) or a block
// tile (TrackMenuNormalBtnParts: pressed look on down, focus on release; lit 0.113 measured on stock)
// (stock, emulator: a tile's frame lights, its 7 px inset picture box below the 31 px title stays dark)
inline bool trackMenuButton (AppContext& app, int x, int y, juce::Rectangle<int>& r, float& lit, juce::Rectangle<int>& hole)
{
    lit = 0.146f;
    hole = {};
    if (trackmenu_hit_motionrec (&app.tm, x, y)) { r = { TM_MREC_X, TM_MREC_Y, TM_MREC_W, TM_MREC_H }; return true; }   // [motionswitch]
    int f = TM_NONE;
    if (! (trackmenu_hit_back (x, y) || trackmenu_hit_tracktype (x, y) || trackmenu_hit_bypass (x, y) || trackmenu_hit_typebtn (&app.tm, x, y)))
    {
        if ((f = trackmenu_hit (&app.tm, x, y)) == TM_NONE) return false;
        lit = 0.113f;
    }
    r = { sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] };
    if ((f == TM_PLAYBACK || f == TM_AMP || f == TM_LFO || f == TM_MIXER) && r.getHeight() == 96)   // [mixtile] MIXER too
        hole = r.withTrimmedLeft (7).withTrimmedRight (7).withTrimmedTop (31).withTrimmedBottom (7);   // [plugintype] was merged into the comment above
    return true;
}

// the focused tile's own action, as a tap on it). Shared by the hub and every dock page (Focus.h): the tiles in
// trackmenu_focus_step order with their touch boxes, the focus drawn by the block (stock's 3fcs frame). Docks:
// PLAYBACK / AMP / FX / LFO / SEQUENCE / MIXER / MIDI NOTE / CC; BROWSE and SAMPLING/EDIT have none (stock: an empty
// dock), so the hub shows them focused.
inline void tileBox (const trackmenu_model_t& m, int f, int& x, int& y, int& w, int& h)
{
    trackmenu_focus_box (&m, f, &x, &y, &w, &h);                  // [bugfix] (src/trackmenu.c): the split LFO tile = its half
}
inline bool hubFocusList (AppContext& app, focus::List& l)
{
    auto& m = app.tm;
    if (m.home == nullptr) return false;
    l.pageDraws = true; l.wrap = true; l.shiftWalks = true;        // stock's handler reads no SHIFT
    if (plugDock (m)) l.shiftWalks = false;                        // [plugintype] SHIFT + selector = the plug-in's next knob page
    l.cur = m.focus;
    int f = TM_NONE;
    for (int k = 0; k < TM_FOCUS_COUNT; ++k)
    {
        f = trackmenu_focus_step (&m, f, 1);
        if (f == TM_NONE || l.indexOf (f) >= 0) break;
        int x, y, w, h; tileBox (m, f, x, y, w, h);
        l.add (x, y, w, h, f);
    }
    return l.n > 0;
}
inline void hubFocusMoved (AppContext& app, int f)
{
    auto& m = app.tm;
    m.focus = f;
    logLine ("TRACK MENU selector focus " + juce::String (f));
    const bool dock = f != TM_BROWSE && f != TM_SAMPLING;
    app.go (dock ? pageOf (f, m.kind, m.plugin_track != 0) : PageId::TrackMenu);
    app.repaint ({ 0, 0, SCREEN_W, SCREEN_H });
}

inline bool trackMenuTouch (AppContext& app, int x, int y, PageId back = PageId::Home)
{
    auto& m = app.tm;
    if (trackmenu_hit_back (x, y)) { app.go (back); return true; }
    if (trackmenu_hit_motionrec (&m, x, y) && app.seq != nullptr)            // [motionswitch] this track's MOTION REC
    {
        app.seq->setMotionTrack (app.model.selected, m.motion_rec != 2);
        m.motion_rec = app.seq->motionTrack (app.model.selected) ? 2 : 1;
        app.repaint ({ TM_MREC_X, TM_MREC_Y, TM_MREC_W, TM_MREC_H });
        return true;
    }
    if (trackmenu_hit_tracktype (x, y)) { popRequest() = { PopRequest::TrackType, back == PageId::Home ? PageId::TrackMenu : back }; app.go (PageId::TrackPop); return true; }
    if (const int b = trackmenu_hit_typebtn (&m, x, y))                     // [tracktypes] MIDI / THRU hub buttons
    {
        if (b == 4)
        {   // [integrate] THRU SOFT LIMITER: stock saves it as ProjectData bSoftLimitter (emulator 2026-11-26: THRU track,
            // lamp on, SAVE -> bSoftLimitter True); the same switch as mixout's limiter after the master volume (where
            // stock's LimitterController sits in the chain is UNVERIFIED)
            m.soft_limit = ! m.soft_limit;
            if (app.project != nullptr) app.project->tree.setProperty ("bSoftLimitter", m.soft_limit != 0, nullptr);   // = mixtree::setLimiter
            app.engine.bus().setSoftLimiter (m.soft_limit != 0);
            logLine (juce::String ("THRU SOFT LIMITER ") + (m.soft_limit ? "on" : "off") + " (bSoftLimitter)");
            app.repaint ({ 566, 118, 100, 50 });
            return true;
        }
        if (b == 5) { app.go (PageId::SetScale); return true; }   // [miditracks] MIDI hub SET SCALE (SongPages.h SetScalePage)
        if (b == 6) { popRequest() = { PopRequest::PluginSelect, PageId::TrackMenu }; app.go (PageId::TrackPop); return true; }   // [plugintype] SELECT PLUGIN
        if (b == 7) { popRequest() = { PopRequest::SynthSelect, PageId::TrackMenu }; app.go (PageId::TrackPop); return true; }   // [synthpick] SYNTH
        if (b == 8) { popRequest() = { PopRequest::NotesTo, PageId::TrackMenu }; app.go (PageId::TrackPop); return true; }   // [multitrack] NOTES TO
        popRequest() = { b == 1 ? PopRequest::SelectCh : b == 2 ? PopRequest::Bank : PopRequest::Program, PageId::TrackMenu };
        app.go (PageId::TrackPop);
        return true;
    }
    if (trackmenu_hit_bypass (x, y))
    {
        m.bypass_mode = ! m.bypass_mode;
        bypassModes()[app.model.selected & 15] = m.bypass_mode != 0;
        logLine (juce::String ("BYPASS mode ") + (m.bypass_mode ? "on" : "off"));
        // [unitfix3] stock (emulator 2026-11-27, st_tm_byp.png): BYPASS mode = only the white indicator bar on the BYPASS
        // button, bypassed blocks dimmed after a tap. The unit showed nothing (cause UNVERIFIED: CPU path and the Mac GPU
        // path draw the bar identically to stock); the whole screen is repainted now as insurance
        app.repaint ({ 0, 0, SCREEN_W, SCREEN_H });
        return true;
    }
    const int f = trackmenu_hit (&m, x, y);
    if (f == TM_NONE) return false;
    if (trackmenu_mfx_slot (f) >= 0 && app.held ("shift") && feat::on (feat::Freeze) && mfxui::togglePatternOff (app))   // [freeze] [package]
    {
        m.focus = f;
        app.repaint ({ 18, 108, 764, 274 });
        return true;
    }
    if (m.bypass_mode)                           // stock: toggle that block's bypass and select it, never open a page
    {
        toggleBypassOf (app, f);
        m.focus = f;
        app.repaint ({ 18, 108, 764, 274 });
        return true;
    }
    if (m.plugin_track && (f == TM_PLAYBACK || f == TM_AMP))               // [plugintype] SCREEN / KNOBS: the hub's dock
    {                                                                         // shows the plug-in's knobs; again = its page
        const bool again = f == m.focus && back == PageId::Home;
        m.focus = f;
        logLine ("TRACK MENU focus " + juce::String (f) + (again ? " (PLUGIN page)" : ""));
        if (again) { pluginRequest() = {}; app.go (PageId::Plugin); return true; }
        refreshTrackMenu (app);
        app.go (PageId::TrackMenu);
        app.repaint ({ 0, 0, SCREEN_W, SCREEN_H });
        return true;
    }
    if (m.plugin_track && f == TM_PLUGFX && ! m.plugfx_hide)                // [plugintype] PLUGIN FX row: its picker / page [package]
    {
        m.focus = f; pluginRequest() = { false, true }; app.go (PageId::Plugin); return true;
    }
    if (f == TM_SEQUENCE && app.held ("shift") && feat::on (feat::Motion))   // [motionrec] SHIFT + SEQUENCE tile: MOTION [package]
    {
        m.focus = f; app.go (PageId::Motion); return true;
    }
    if (trackmenu_fx_slot (f) >= 0 && app.held ("shift") && feat::on (feat::PluginFx))   // [plugintrack] SHIFT + FX tile: PLUGIN FX [package]
    {
        m.focus = f; pluginRequest() = { false, true }; app.go (PageId::Plugin); return true;
    }
    const bool again = f == m.focus;
    m.focus = f;
    logLine ("TRACK MENU focus " + juce::String (f));
    app.repaint ({ 0, 0, SCREEN_W, SCREEN_H });
    const PageId to = pageOf (f, m.kind, m.plugin_track != 0);
    app.go (to);                                 // a sub-page that is not built yet: we stay on the hub, tile focused
    // [tidy4] stock remembers the focus when the TRACK MENU is left: back on the hub, a tap on the focused tile is its
    // second tap (the full page: PLAYBACK, AMP, FX, LFO, SEQUENCE, MIDI NOTE / CC); crawl: MIDI / AS-1 / THRU hubs
    // [mixtile] nor for MIXER: the hub's focus is remembered, so a "second" tap there would skip the tile's dock (PRE/POST,
    // OUT ASSIGN, MUTE/SOLO are not on the MIXER page); the dock's own tile tap opens the MIXER page
    if (again && back == PageId::Home && to != PageId::TrackMenu && f != TM_BROWSE && f != TM_SAMPLING && f != TM_MIXER && app.touchShown) app.touchShown (x, y);   // hub only
    return true;
}
}
