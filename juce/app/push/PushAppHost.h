// [push2] The real push::Host: EMBER16's live state behind the interface the Push modes use (PushHost.h). UI thread
// only. Everything goes through the paths the panel and the pages already use (Sequencer, trackmix, the engine, the
// MIDI hub); the few things only the Shell can do (select a track as the panel does, play a pad through the current pad
// mode, open a page) come in as hooks.
//
// Not wired yet (the Host default answers; the modes show "--" or dark buttons): the master key / SET
// SCALE in NOTES (C major for now), the DEVICE dock text and page buttons (encoders still reach the page as knobs),
// DEVICE + a held step (the SP-16 step key), pitch bend, the MASTER meter.
#pragma once
#include <functional>
#include "PushHost.h"
#include "PushDockTap.h"
#include "../AppContext.h"
#include "../Sequencer.h"
#include "../mix/TrackMix.h"
#include "../mod/AtUi.h"
#include "../mod/ModMatrix.h"                // [modsize] MOD SOURCE / VIA names
#include "../PadCore.h"
#include "../pages/TrackShared.h"
#include "../SongPlayer.h"                 // [push2nav] ARRANGER on Push
#include "../MasterKey.h"                  // [push2w2] Scale: MASTER KEY FOLLOW
#include "../WaveLook.h"                   // [push2anim] the PLAYBACK picture: the TWO TONE pyramid
#include "../mod/XyRoute.h"                 // [push2xy]
#include "../pages/ModPages.h"             // [push2xy] modpg::load / save (the MOD tables)

namespace push
{
class AppHost : public Host
{
public:
    AppHost (AppContext& a, Sequencer& s) : app (a), seq (s) {}
    std::function<void (int)> onSelectTrack;                   // Shell::selectTrack (silent, as the panel)
    std::function<void (int, bool, int)> onTrackPad;           // the TRACK pad path: track, down, velocity 1..127
    std::function<void (PageId)> onShowPage;
    double lastLocalInput = -1e9;                              // Shell: the SP-16's own panel was used (not Push)
    std::function<const char*()> onPageTitle;                  // [push2map] Shell: current->title()
    std::function<bool()> onPopupOpen;                         // [push2map] Shell: current->popupOpen() (a list / keyboard over the dock)
    struct WaveMemo { const void* owner = nullptr; juce::int64 n = -1; int gen = -1; bool exact = false; int8_t lo[WaveData::kMax] {}, hi[WaveData::kMax] {}; };
    mutable WaveMemo wv;                                       // [push2anim] the last PLAYBACK picture's columns
    DockTap tap;                                               // the SP-16 page's dock (OSC reads it too)
    // [pushpage] Push's own page: its dock and page counter. The Shell sets `own` while it works that page (Shell::PushScope)
    DockTap ownTap; unsigned ownGen = 0; bool own = false;
    std::function<void()> onShowOnUnit;
    const DockTap& dockShown() const { return own ? ownTap : tap; }
    unsigned genShown() const { return own ? ownGen : pageGen; }
    bool ownPage() const override { return own; }
    int loadPct() const override { return app.loadPct; }
    void showOnUnit() override { if (onShowOnUnit) onShowOnUnit(); }
    void resetTm() { tmTrack = -1; }                           // app.tm is another one now                                               // [push2map] the dock as drawn (JuceRenderer feeds it)
    unsigned pageGen = 0;                                      // [push2map] Shell::show bumps it
    std::function<PageId()> onPageId;                          // [push2nav] Shell: currentId
    std::function<int()> onPageDepth;                          // [push2nav] Shell: current->navDepth() (PLAYBACK full / AMP graph)
    std::function<void()> onBack;                              // [push2nav] Shell: the SP-16 BACK (press + release, panelButton)
    std::function<::Page*()> onPage;                             // [push2flow] Shell: the page shown (the list browser, Add Device)

    // tracks
    int selectedTrack() const override { return app.model.selected & 15; }
    void selectTrack (int t) override { if (onSelectTrack) onSelectTrack (t & 15); }
    int trackColour (int t) const override
    {
        return look().colour[t & 15];
    }
    // [pushpage] what the pads and rows ask for all the time (Session: 64 pads, 100 times a second), read once per change of
    // the project's tree or the scene
    struct Look { uint32_t gen = 0; int scene = -1; uint8_t colour[16] {}; uint16_t mute = 0, solo = 0; };
    const Look& look() const
    {
        if (app.seq != nullptr) app.seq->syncMutes();                      // [patmute] first, as trackmix::muted
        const uint32_t g = app.treeGen(); const int sc = app.project != nullptr ? app.project->scene : -1;
        if (g != 0 && g == lk.gen && sc == lk.scene) return lk;
        lk.gen = g; lk.scene = sc; lk.mute = lk.solo = 0;
        for (int t = 0; t < 16; ++t)
        {
            const auto td = tracks::track (app, t);
            const int c = (int) td.getProperty ("colourIndex", -1);
            lk.colour[t] = (uint8_t) (c >= 0 && c <= 15 ? c : t);
            if ((bool) td.getProperty ("muteSetting", false)) lk.mute |= (uint16_t) (1u << t);
            if ((bool) td.getProperty ("soloSetting", false)) lk.solo |= (uint16_t) (1u << t);
        }
        return lk;
    }
    mutable Look lk;
    bool trackMuted (int t) const override { return (look().mute >> (t & 15) & 1u) != 0; }
    void setTrackMuted (int t, bool on) override { trackmix::setMuteSolo (app, t & 15, on, trackmix::soloed (app, t & 15)); mixDirty = true; }
    bool trackSoloed (int t) const override { return (look().solo >> (t & 15) & 1u) != 0; }
    void toggleSolo (int t) override { tracks::toggleTrackFlag (app, t & 15, "soloSetting"); mixDirty = true; }
    void trackPad (int t, bool down, int v) override { if (down) atStrike (t, v); if (onTrackPad) onTrackPad (t & 15, down, v); }
    // [pushat] pad pressure: the held pads go to mod::AtUi, which works them with the SP-16's own (Shell::pollPanel): bus, MIDI out
    // CHANNEL / POLY, AFTERTOUCH SETTING, MUTE, the way back. Value 0 = the pad is up
    mod::AtUi* atUi = nullptr;
    mod::PushAt at[mod::kPushAts]; int nAt = 0;
    void setAt (int t, int note, int v)
    {
        int i = 0; while (i < nAt && ! (at[i].track == t && at[i].note == note)) ++i;
        if (v <= 0) { if (i < nAt) at[i] = at[--nAt]; return; }
        if (i == nAt) { if (nAt >= mod::kPushAts) return; at[nAt++] = { t, note, 0 }; }
        at[i].value = v * 1023 / 127;
    }
    void atStrike (int t, int v) { if (atUi != nullptr && (app.midi == nullptr || ! app.midi->link.tracks[t & 15].isMidi.load())) atUi->strike (app, t & 15, v * 1023 / 127); }
    void trackPressure (int t, int v) override { setAt (t & 15, -1, v); }
    void notePressure (int t, int note, int v) override { setAt (t & 15, note, v); }
    void pressureOff() override { nAt = 0; atListSlot = -1; }
    const char* lfoShape (int t) const override { return songui::shapeShown (vtree::lfoShape (tracks::track (app, t & 15).getChildWithName ("LfoData").getProperty ("type", "Sine").toString())); }   // [pushlook2]
    int atRaw (int t) const override { return atUi != nullptr ? atUi->raw (t) * 1000 / 1023 : 0; }
    int atNow (int t) const override { return atUi != nullptr ? (int) std::lround (atUi->shown (t) * 1000.0f) : 0; }
    TrackKind trackKind (int t) const override
    {
        const auto& m = app.model.track[t & 15];
        return m.plugin ? TrackKind::Plugin : m.type >= 2 ? TrackKind::Midi : m.type == 1 ? TrackKind::Thru : TrackKind::Sample;
    }
    // transport
    bool playing() const override { return app.engine.isPlaying(); }
    bool recording() const override { return seq.isRecording(); }
    double bpm() const override { return app.engine.getTempo(); }
    double beats() const override { return app.engine.positionSteps() / 4.0; }
    // patterns
    int currentPattern() const override { return seq.currentPattern(); }
    int queuedPattern() const override { return seq.tracksLaunchPending() ? -1 : seq.queuedPatternNow(); }
    bool patternHasSteps (int k) const override { return seq.patternHasSteps (seq.currentScene(), k & 63); }
    bool trackHasSteps (int k, int t) const override { return seq.trackStepMask (seq.currentScene(), k & 63, t & 15) != 0; }
    int trackSource (int t) const override { return seq.trackSource (t & 15); }
    void selectPattern (int k) override { seq.selectPatternNow (k & 63); }
    // [push2map] Session clip launch: track t plays pattern k's steps from the next pass (TRACK follow hand-over)
    bool launchTrack (int t, int k) override { return seq.launchTrack (t & 15, k == kStopClip ? Sequencer::kStopSrc : k & 63); }   // [push2nav] + Stop Clip
    int trackLaunchQueued (int t) const override { return seq.trackLaunchQueued (t & 15); }
    void clearTrackSteps (int k, int t) override { seq.editUndoPoint (seq.currentScene(), k & 63); seq.clearSteps (seq.currentScene(), k & 63, t & 15, 0, 16); }   // [push2w2] + undo
    // steps
    int patternLength() const override { return seq.patternLength(); }
    void setPatternBars (int bars) override { seq.setPatternLength (bars * 16); }
    bool stepIsOn (int t, int s) const override { return seq.stepIsOn (t & 15, s); }
    bool stepHasLocks (int t, int s) const override
    {
        if (! seq.stepIsOn (t & 15, s)) return false;
        for (int id = 0; id <= 0x16; ++id) if (id != 4 && seq.stepParam (t & 15, s, id) != seq::kNoLock) return true;
        for (int k = 0; k < 3; ++k) if (seq.mixLock (t & 15, s, k) >= 0) return true;
        return false;
    }
    bool stepFaint (int t, int s) const override
    {
        const int p = seq.stepProb (t & 15, s);
        return (p != pads::kProbNone && p != pads::kProbAlways) || seq.stepFlags (t & 15, s) == 0xb;
    }
    void toggleStep (int t, int s) override { stepUndoPoint(); seq.toggleStepAt (t, s); }   // [push2lanes] + undo
    void clearStepLocks (int t, int s) override { seq.clearStepLocksAt (t, s); }
    int playStep (int t) const override { return seq.trackPlayStep (t & 15); }
    int trackRate (int t) const override { return seq.trackRate (t & 15); }
    void setTrackRate (int t, int r) override { seq.setTrackRate (t & 15, r); }
    // globals
    bool canUndo() const override { return seq.canUndoRecording() || seq.canUndoEdit(); }
    void undo() override { if (seq.editUndoNewer()) seq.undoEdit(); else seq.undoRecording(); }   // [push2w2] the newer point first
    bool metronomeOn() const override { return app.engine.metronome().on.load(); }
    void toggleMetronome() override { auto& m = app.engine.metronome(); m.on.store (! m.on.load()); }
    void tapTempo() override
    {   // as the BPM page's TAP: the average of the last taps, reset after 2 s; not while Link / a clock leads
        const double now = app.nowSec();
        if (now - lastTap > 2.0) nTaps = 0;
        lastTap = now;
        taps[nTaps++ % 8] = now;
        if (nTaps < 2 || app.model.link_sync) return;
        const int n = std::min (nTaps, 8);
        double first = 1e300, last = -1e300;
        for (int i = 0; i < n; ++i) { first = std::min (first, taps[i]); last = std::max (last, taps[i]); }
        if (last > first) app.editBpm (60.0 * (n - 1) / (last - first));
    }
    void nudgeBpm (double d) override { app.editBpm (app.manualBpm + d); }
    void nudgeSwing (int d) override { seq.setSwingPercent (seq.swingPercent() + d); }
    int swingPercent() const override { return (int) seq.swingPercent(); }
    int masterVolume() const override { return app.project == nullptr ? -1 : tracks::masterVolume (app); }   // [masterpage] in effect
    int masterVolumeMax() const override { return tracks::masterVolumeMax (app); }
    void nudgeMaster (int d) override
    {
        if (app.project == nullptr) return;
        tracks::nudgeMasterVolume (app, d);                    // [masterpage] capped at 100 (0 dB) while MASTER is ON
        mixDirty = true;                                       // [push2flow]
    }
    // the SP-16 screen
    void showPage (Page p) override
    {
        if (! onShowPage || own) return;                       // [pushpage] a pad mode moves no page: Device comes back to where it was
        switch (p)
        {
            case Page::SceneManager: onShowPage (PageId::SceneManager); break;
            case Page::SeqFull: onShowPage (PageId::SeqFull); break;
            case Page::TrackMenu: onShowPage (PageId::TrackMenu); break;
            case Page::Mixer: onShowPage (PageId::Mixer); break;
            case Page::Arranger: onShowPage (PageId::Arranger); break;      // [push2nav]
        }
    }
    double localInputAge() const override { return own ? 1e9 : app.nowSec() - lastLocalInput; }   // [pushpage] the SP-16's panel has no say in Push's own page
    const char* pageTitle() const override { return onPageTitle ? onPageTitle() : ""; }
    unsigned displayGeneration() const override { return dockShown().generation + genShown() * 7919u + (own ? 0x20000000u : 0u) + (onPopupOpen && onPopupOpen() ? 0x40000000u : 0u); }
    bool dock (Dock& d) const override { return ! (onPopupOpen && onPopupOpen()) && dockShown().dock (d); }
    // [modsize] the destination knobs (LFO DESTINATION / DEST 2, AMP ENVELOPE ENV DEST, MOD DESTINATION) and the MOD
    // page's SOURCE / VIA step through a fixed list: Push draws every name of it at one size (no per-name shrinking)
    const std::vector<std::string>* valueList (int k) const override
    {
        const int b = blockOfPage (pageId());
        if (b != TM_LFO && b != TM_AMP && b != TM_MOD) return nullptr;
        const char* l = dockShown().label (k);
        if (! std::strcmp (l, "DESTINATION") || ! std::strcmp (l, "DEST 2") || ! std::strcmp (l, "ENV DEST")) return &mod::shortNameSet();
        if (b == TM_MOD && (! std::strcmp (l, "SOURCE") || ! std::strcmp (l, "VIA")))
        {
            static const std::vector<std::string> src = [] {
                std::vector<std::string> v { "-" };
                for (int i = 0; i < mod::mx::kSrcCount; ++i) v.push_back (mod::mx::srcName (i));
                return v;
            }();
            return &src;
        }
        return nullptr;
    }
    // [push2anim] the Push PLAYBACK picture: the whole file as min / max columns (wavelook's pyramid, worker-built and
    // cached: no scan on the UI thread once it is there), START / END / LOOP START, the engine's playhead. Read only;
    // recomputed only when the sample or the pyramid changes.
    bool sampleWave (int t, WaveData& w) const override
    {
        if (app.project == nullptr) return false;
        const auto& tr = app.project->tracks[t & 15];
        const juce::int64 n = tr.audio.getNumSamples();
        if (! tr.used || n <= 0 || tr.sample == nullptr) return false;
        const int g = wavelook::cache().gen();
        if (wv.owner != tr.sample.get() || wv.n != n || wv.gen != g || ! wv.exact)
        {
            wl_col_t c[WaveData::kMax];
            wv.exact = wavelook::columns (tr.sample, tr.audio, n, 0.0, (double) n, WaveData::kMax, true, 0.0f, c, nullptr);
            float top = 1.0e-6f;
            for (const auto& x : c) if (x.mn <= x.mx) top = juce::jmax (top, std::abs (x.mn), std::abs (x.mx));
            for (int i = 0; i < WaveData::kMax; ++i)
            {
                const bool e = c[i].mn > c[i].mx;
                wv.hi[i] = (int8_t) (e ? 0 : juce::jlimit (-127, 127, (int) (c[i].mx / top * 127.0f)));
                wv.lo[i] = (int8_t) (e ? 0 : juce::jlimit (-127, 127, (int) (c[i].mn / top * 127.0f)));
            }
            wv.owner = tr.sample.get(); wv.n = n; wv.gen = g;
        }
        w.n = WaveData::kMax;
        std::memcpy (w.lo, wv.lo, sizeof w.lo); std::memcpy (w.hi, wv.hi, sizeof w.hi);
        const auto at = [n] (juce::int64 f) { return (int) juce::jlimit<juce::int64> (0, 1000, f * 1000 / n); };
        w.start = at (tr.start); w.end = at (tr.start + juce::jmax<juce::int64> (0, tr.length));
        w.loop = tr.loop ? at (tr.loopStart) : -1;
        return true;
    }
    int samplePlayPos (int t) const override
    {
        if (app.project == nullptr) return -1;
        const juce::int64 n = app.project->tracks[t & 15].audio.getNumSamples();
        const int f = app.engine.trackPlayFrame (t & 15);
        return f < 0 || n <= 0 ? -1 : (int) juce::jlimit<juce::int64> (0, 1000, (juce::int64) f * 1000 / n);
    }
    // NOTES: sample tracks pitched as SCALE pad mode (semitones from 60), MIDI tracks as live notes
    bool noteInRange (int t, int note) const override
    {
        if (trackKind (t) == TrackKind::Midi || trackKind (t) == TrackKind::Plugin) return true;
        const int ts = app.model.track[t & 15].ts;                       // 1 RESMPL: no pitch; 2 M.TMP +-12; else +-24
        const int lim = ts == 1 ? 0 : ts == 2 ? 12 : 24;
        return std::abs (note - 60) <= lim;
    }
    void playNote (int t, int note, bool down, int vel) override
    {
        t &= 15;
        if (down) atStrike (t, vel);                                         // [pushat]
        if (trackKind (t) == TrackKind::Midi || trackKind (t) == TrackKind::Plugin)
        {
            if (app.midi != nullptr) app.midi->liveNote (t, note, down ? vel : 0);
            return;
        }
        if (down) { lastNote[t] = note; app.engine.triggerPitched (t, (note - 60) * 100, (float) vel / 127.0f); seq.padHit (t, (float) vel / 127.0f); }
        else if (note == lastNote[t]) { app.engine.releasePad (t); seq.padRelease (t); }   // one voice: only the newest note's release counts (PadModes)
    }
    int lastNote[16] {};
    // the tile's name (HOME): the sample, MIDI CH.n, the plug-in / instrument; an empty track = TRACK nn
    void trackName (int t, char* out, int n) const override
    {
        const auto& tv = app.model.track[t & 15];
        if (tv.name[0]) std::snprintf (out, (size_t) n, "%s", tv.name); else Host::trackName (t, out, n);
    }
    // a track's level, 0..1000 = -60 .. +6 dB; falls about 26 dB a second. Asked several times a frame: read once per 20 ms
    int meterLevel (int t) const override
    {
        if (t < 0 || t > 15) return 0;
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (const double dt = now - meterAt[t]; dt >= 20.0)
        {
            const float p = app.engine.takePushPeak (t);
            const float v = p > 1.0e-3f ? juce::jlimit (0.0f, 1000.0f, (20.0f * std::log10 (p) + 60.0f) * (1000.0f / 66.0f)) : 0.0f;
            meterNow[t] = juce::jmax (v, meterNow[t] - (float) juce::jmin (dt, 1000.0) * 0.4f, 0.0f);
            meterAt[t] = now;
        }
        return (int) meterNow[t];
    }
    mutable double meterAt[16] {};
    mutable float meterNow[16] {};
    // MIX: VOLUME / PAN / SEND of any track (trackmix: MIDI tracks become CC 7 / 10 / 91)
    // [push2flow] all six MIX tabs live (OUTPUTS = OUT ASSIGN in the steps of the ASSIGN MODE, PRE/POST = the SEND point,
    // COLOR = the track colour); a MIDI track has no audio output: OUTPUTS / PRE/POST unchanged there
    int assignIndex (int t) const
    {
        const auto& l = trackmix::assignList (app);
        for (int k = 0; k < (int) l.size(); ++k) if (l[(size_t) k] == trackmix::assign (app, t & 15)) return k;
        return 0;
    }
    int mixValue (int t, MixParam p) const override
    {
        switch (p)
        {
            case MixParam::Volume: return trackmix::volume (app, t & 15);
            case MixParam::Pan: return trackmix::pan (app, t & 15);
            case MixParam::Send: return trackmix::send (app, t & 15);
            case MixParam::Colour: return trackColour (t);
            case MixParam::Output: return assignIndex (t);
            case MixParam::PrePost: return mixtree::sendPost (app, t & 15) ? 1 : 0;
            default: return defaultMixRange (p).def;
        }
    }
    MixRange mixRange (MixParam p) const override
    {
        MixRange r = defaultMixRange (p);
        if (p == MixParam::Pan) r.hi = 64;
        if (p == MixParam::Output) r.hi = (int) trackmix::assignList (app).size() - 1;
        return r;
    }
    void mixText (int t, MixParam p, char* out, int n) const override
    {
        if (p == MixParam::Output) { std::snprintf (out, (size_t) n, "%s", trackmix::isMidi (app, t & 15) ? "--" : trackmix::assignNames()[trackmix::assign (app, t & 15)]); return; }
        if (p == MixParam::PrePost) { std::snprintf (out, (size_t) n, "%s", mixtree::sendPost (app, t & 15) ? "POST" : "PRE"); return; }
        if (p == MixParam::Colour) { std::snprintf (out, (size_t) n, "#%02d", trackColour (t) + 1); return; }
        std::snprintf (out, (size_t) n, "%d", mixValue (t, p));
    }
    bool mixDirty = false;                                     // [push2flow] Push changed a mix value: the Shell re-reads the page
    void setMixValue (int t, MixParam p, int v) override
    {
        t &= 15;
        if (p == MixParam::Volume || p == MixParam::Pan || p == MixParam::Send) mixDirty |= trackmix::set (app, t, (int) p, v);
        else if (p == MixParam::Output)
        {
            const auto& l = trackmix::assignList (app);
            if (trackmix::isMidi (app, t) || v < 0 || v >= (int) l.size() || l[(size_t) v] == trackmix::assign (app, t)) return;
            trackmix::setAssign (app, t, l[(size_t) v]); mixDirty = true;
        }
        else if (p == MixParam::PrePost)
        {
            if (trackmix::isMidi (app, t) || (v != 0) == mixtree::sendPost (app, t)) return;
            mixtree::setSendPost (app, t, v != 0); mixDirty = true;
        }
        else if (p == MixParam::Colour && app.project != nullptr)
        {
            const int c = juce::jlimit (0, 15, v);
            if (c == trackColour (t)) return;
            tracks::track (app, t).setProperty ("colourIndex", c, nullptr);
            app.project->tracks[t].colour = c;
            tracks::refreshTile (app, t);
            mixDirty = true;
        }
    }
    // DEVICE: the TRACK MENU blocks as the navigator lists them ([push2nav]: read from the model)
    int deviceBlocks (DeviceBlock* out, int max) const override
    {
        NavBlock b[16]; const int n = navBlocks (b, 16);
        int k = 0;
        for (; k < n && k < max; ++k) { std::snprintf (out[k].name, sizeof out[k].name, "%s", b[k].name); out[k].bypassed = b[k].bypassed; }
        return k;
    }
    int currentBlock() const override { return navBlockShown(); }
    void openBlock (int i, bool) override
    {
        if (i < 0) { if (onShowPage) onShowPage (PageId::MixFx); return; }   // Master in DEVICE: MASTER / SEND FX
        navPress (i, false);
    }
    void openMaster() override { if (onShowPage) onShowPage (PageId::Master); }   // [masterpage]
    void toggleBypass (int i) override
    {
        NavBlock b[16]; const int n = navBlocks (b, 16);
        if (i >= 0 && i < n) { tracks::toggleBypassOf (app, b[i].id); tracks::refreshTrackMenu (app); if (app.repaint) app.repaint ({ 0, 0, SCREEN_W, SCREEN_H }); }
    }

    // ---- [push2nav] the page navigator ----------------------------------------------------------------------------
    // The blocks = the TRACK MENU tiles the selected track's hub shows (trackmenu_focus_step: the model decides per track
    // type), BROWSE and SAMPLING/EDIT left out (Browse / Clip buttons), MIXER last (as the approved order).
    // [push2flow] the user: "the layout of the scroll and the selectors not matching the device (CC1 -> CC2 -> CC3)".
    // The blocks = the TRACK MENU tiles in the SP-16 selector's own walk order (trackmenu_focus_step = the hub as drawn,
    // row by row), BROWSE and SAMPLING/EDIT (SET SCALE) left out (the Browse / Clip buttons); y = the tile's top (Up /
    // Down scroll by the hub's rows). Then the hub's own buttons as blocks: TYPE (TRACK TYPE), PLUGIN (SELECT PLUGIN,
    // PLUGIN tracks), CHANNEL (SELECT CH, MIDI / AS-1 tracks).
    static constexpr int kType = -10, kSelPlugin = -11, kSelCh = -12;
    int navBlocks (NavBlock* out, int max) const override
    {
        syncTm();
        int ids[TM_FOCUS_COUNT + 3], n = 0, f = TM_NONE;
        for (int k = 0; k < TM_FOCUS_COUNT; ++k)
        {
            f = trackmenu_focus_step (&app.tm, f, 1);
            if (f == TM_NONE) break;
            bool seen = false; for (int j = 0; j < n; ++j) seen |= ids[j] == f;
            if (seen) break;
            if (f != TM_BROWSE && f != TM_SAMPLING) ids[n++] = f;
        }
        ids[n++] = kType;
        if (app.tm.plugin_track) ids[n++] = kSelPlugin;
        else if (app.tm.kind >= 2) ids[n++] = kSelCh;
        int k = 0;
        for (; k < n && k < max; ++k)
        {
            out[k] = {};
            out[k].id = ids[k];
            std::snprintf (out[k].name, sizeof out[k].name, "%s", blockName (ids[k]));
            out[k].bypassed = bypassedOf (ids[k]);
            int x, y, w, h;
            out[k].y = ids[k] >= 0 && trackmenu_focus_box (&app.tm, ids[k], &x, &y, &w, &h) ? y : 1000;
        }
        return k;
    }
    int navBlockShown() const override
    {
        const int f = blockOfShown();
        if (f < 0) return -1;
        NavBlock b[16]; const int n = navBlocks (b, 16);
        for (int i = 0; i < n; ++i) if (b[i].id == f) return i;
        return -1;
    }
    bool navTrackPage() const override { return blockOfPage (pageId()) != kNotTrack; }
    int navDepth() const override
    {
        switch (pageId())
        {
            case PageId::FxFull1: case PageId::FxFull2: case PageId::FxFull3: case PageId::LfoFull: case PageId::ModFull:
            case PageId::MidiCcFull1: case PageId::MidiCcFull2: case PageId::MidiCcFull3: case PageId::MidiCcFull4:
            case PageId::MidiNoteFull: case PageId::MfxFull1: case PageId::MfxFull2: case PageId::MfxFull3:
            case PageId::SeqFull: case PageId::Plugin: return 1;
            case PageId::Generate: case PageId::Motion: case PageId::SetSlice: case PageId::Chords: return 2;
            case PageId::SetScale: return app.tm.kind >= 2 ? 1 : 2;      // (PLUGIN / INSTRUMENT: PLUGIN page > NOTES) MIDI: the hub's SET SCALE button; SAMPLE: PLAYBACK full >
            case PageId::TmPlayback: case PageId::TmAmpEnv: return onPageDepth ? onPageDepth() : 0;   // PLAYBACK full / AMP graph
            default: return 0;
        }
    }
    void navPress (int i, bool pushShift) override
    {
        NavBlock b[16]; const int n = navBlocks (b, 16);
        if (i < 0 || i >= n) return;
        const int f = b[i].id;
        if (f == kType) { openTrackType(); return; }                          // [push2flow] the hub's own buttons
        if (f == kSelPlugin || f == kSelCh)
        {
            if (! onShowPage) return;
            tracks::popRequest() = { f == kSelPlugin ? tracks::PopRequest::PluginSelect : tracks::PopRequest::SelectCh, PageId::TrackMenu };
            onShowPage (PageId::TrackPop);
            return;
        }
        const bool shift = pushShift || app.held ("shift");
        if (! shift && navBlockShown() == i && pageId() != PageId::TrackMenu)   // [push2flow] a hub focus (selector) = a first tap
        {
            if (navDepth() > 0) return;                                       // its full page is shown already
            int x, y, w, h;                                                   // again: the SP-16's second tap on the tile
            if (app.touchShown && trackmenu_focus_box (&app.tm, f, &x, &y, &w, &h)) app.touchShown (x + w / 2, y + h / 2);
            return;
        }
        // the first tap (SHIFT: SHIFT + tile; Push Shift pressed in this same tick is not in app.panel yet: held for the tap)
        const int si = AppContext::buttonIndex ("shift");
        const bool setShift = shift && si >= 0 && ! app.panel.buttons[si];
        if (setShift) app.panel.buttons[si] = 1;
        hubTap (f);
        if (setShift) app.panel.buttons[si] = 0;
    }
    void navBack() override { if (onBack) onBack(); }
    // [pushlook2] the picture and name of the effect the page shows
    bool fxPicture (FxPic& p) const override { ::Page* q = onPage ? onPage() : nullptr; return q != nullptr && q->pushPicture (p); }
    const char* fxName() const override { ::Page* q = onPage ? onPage() : nullptr; return q != nullptr ? q->pushName() : ""; }
    // [pushctl] the shown page's own buttons (Page::pushControls)
    int pageButtons (PageButton* out, int max, char* notice = nullptr, int n = 0) const override
    {
        if (notice != nullptr && n > 0) notice[0] = 0;
        ::Page* p = onPage ? onPage() : nullptr;
        ::Page::PushControl c[::Page::kPushControls] {};
        const char* q = nullptr;
        if (p == nullptr || ! p->pushControls (c, &q)) return 0;
        if (notice != nullptr && n > 0 && q != nullptr) std::snprintf (notice, (size_t) n, "%s", q);
        const int k = std::min (max, (int) ::Page::kPushControls);
        for (int i = 0; i < k; ++i)
        {
            out[i] = {};
            if (c[i].id == 0) continue;
            std::snprintf (out[i].name, sizeof out[i].name, "%s", c[i].name); std::snprintf (out[i].value, sizeof out[i].value, "%s", c[i].value);
            out[i].lit = c[i].lit; out[i].list = c[i].list; out[i].dim = c[i].dim;
        }
        return k;
    }
    void pressPageButton (int i, bool pushShift = false) override
    {
        ::Page* p = onPage ? onPage() : nullptr;
        ::Page::PushControl c[::Page::kPushControls] {};
        if (p == nullptr || i < 0 || i >= ::Page::kPushControls || ! p->pushControls (c, nullptr) || c[i].id == 0 || c[i].dim) return;
        const int si = AppContext::buttonIndex ("shift");                    // as navPress: held for this press
        const bool setShift = pushShift && si >= 0 && ! app.panel.buttons[si];
        if (setShift) app.panel.buttons[si] = 1;
        p->pushControl (c[i].id);
        if (setShift) app.panel.buttons[si] = 0;
    }
    void navGo (Nav where) override
    {
        switch (where)
        {
            case Nav::TrackMenu: if (onShowPage) onShowPage (PageId::TrackMenu); break;
            case Nav::Mixer: if (onShowPage && ! own) onShowPage (PageId::Mixer); break;      // [pushpage] MIX / SCENE OVERVIEW are drawn by Push itself: its page stays
            case Nav::Browse: hubTap (TM_BROWSE); break;
            case Nav::Clip: hubTap (TM_SAMPLING); break;                       // SAMPLING/EDIT (MIDI / AS-1: SET SCALE)
            case Nav::Utility: if (onShowPage) onShowPage (PageId::Utility); break;
            case Nav::SceneManager: if (onShowPage && ! own) onShowPage (PageId::SceneManager); break;
            case Nav::Arranger: if (onShowPage) onShowPage (PageId::Arranger); break;
            case Nav::Home: if (onShowPage) onShowPage (PageId::Home); break;      // [push2flow]
            case Nav::Sequence: hubTap (TM_SEQUENCE); break;                   // [push2w2] Clip = the track's SEQUENCE dock
            case Nav::TrackMixer: hubTap (TM_MIXER); break;                    // [push2w2] Mix again = the track's MIXER dock
        }
    }
    // ---- [push2flow] HOME, the list browser, Add Device ----
    bool navShown (Nav w) const override
    {
        const PageId id = pageId();
        switch (w)
        {
            case Nav::Home: return id == PageId::Home;
            case Nav::TrackMenu: return id == PageId::TrackMenu;
            case Nav::Mixer: return id == PageId::Mixer;
            case Nav::Browse: return id == PageId::Browse;
            case Nav::Clip: return id == PageId::SamplingEdit || (id == PageId::SetScale && app.tm.kind >= 2);
            case Nav::Utility: return id == PageId::Utility;
            case Nav::SceneManager: return id == PageId::SceneManager;
            case Nav::Arranger: return id == PageId::Arranger;
            case Nav::Sequence: return id == PageId::TmSequence;           // [push2w2]
            case Nav::TrackMixer: return id == PageId::TmMixer;
        }
        return false;
    }
    // ---- [pushlook2] AFTERTOUCH SETTING on Push (PushAt.h): the properties pages/AtSettingPage.h writes, its choices and its rules
    juce::ValueTree ribbonNode() const { return app.project != nullptr ? app.project->tree.getOrCreateChildWithName ("RibbonData", nullptr) : juce::ValueTree(); }
    static juce::String atKey (const char* what, int i) { return juce::String ("modAt") + what + juce::String (i); }
    bool atSlot (int i, AtSlotInfo& s) const override
    {
        if (app.project == nullptr || i < 0 || i >= mod::kAtSlots) return false;
        const auto r = mod::ribbon (app.project);
        s = {};
        s.dest = (int) r.getProperty (atKey ("Dest", i), 0);
        if (s.dest == mod::None) { s.dest = 0; return true; }
        mod::atRange (s.dest, s.lo, s.hi);
        s.bottom = (int) r.getProperty (atKey ("Bottom", i), s.lo); s.top = (int) r.getProperty (atKey ("Top", i), s.hi);
        std::snprintf (s.name, sizeof s.name, "%s", modui::shortName (s.dest).toRawUTF8());
        if (s.dest == mod::Pitch) std::snprintf (s.unit, sizeof s.unit, " st");
        const int own = mod::slotReleaseMs (r, i);
        if (own > 0) mod::atfeel::timeText (s.release, sizeof s.release, own); else std::snprintf (s.release, sizeof s.release, "PAGE");
        return true;
    }
    void atSetDest (int i, int dest)
    {
        auto r = ribbonNode();
        if (! r.isValid() || i < 0 || i >= mod::kAtSlots) return;
        int lo = 0, hi = 127; mod::atRange (dest, lo, hi);
        r.setProperty (atKey ("Dest", i), dest, nullptr); r.setProperty (atKey ("Bottom", i), lo, nullptr); r.setProperty (atKey ("Top", i), hi, nullptr);   // a new parameter: its full range
        if (dest == mod::None) r.removeProperty (atKey ("Release", i), nullptr);
        mixDirty = true;                                                   // (the SP-16's page, if it shows this)
        logLine (juce::String ("push2: AFTERTOUCH SETTING slot ") + juce::String (i + 1) + " = " + (dest ? modui::longName (dest) : juce::String ("DELETE")));
    }
    void atClear (int i) override { AtSlotInfo s; if (atSlot (i, s) && s.dest != 0) atSetDest (i, mod::None); }
    void atNudge (int i, int what, int d) override
    {
        AtSlotInfo s; auto r = ribbonNode();
        if (! r.isValid() || ! atSlot (i, s) || s.dest == 0) return;
        if (what == 2)
        {
            const int own = mod::slotReleaseMs (r, i), k = juce::jlimit (0, mod::atfeel::kRelN, (own > 0 ? 1 + mod::atfeel::relIndexOf (own) : 0) + d);
            if (k == 0) r.removeProperty (atKey ("Release", i), nullptr); else r.setProperty (atKey ("Release", i), mod::atfeel::relMsOf (k - 1), nullptr);
        }
        else r.setProperty (atKey (what == 1 ? "Bottom" : "Top", i), juce::jlimit (s.lo, s.hi, (what == 1 ? s.bottom : s.top) + d), nullptr);
        mixDirty = true;
    }
    bool atDest (int t) const override { return (int) tracks::track (app, t & 15).getChildWithName ("LfoData").getProperty ("atDestination", 0) != 0; }
    int atFeelAt (int k) const
    {
        const auto& s = app.settings;
        return k == 0 ? s.atSens - 1 : k == 1 ? s.atCurve + 1 : k == 2 ? s.atThreshold : k == 3 ? s.atAttack : mod::atfeel::relIndexOf (mod::pageReleaseMs (mod::ribbon (app.project)));
    }
    static int atFeelN (int k) { using namespace mod::atfeel; return k == 0 ? kSensN : k == 1 ? 3 : k == 2 ? kThrN : k == 3 ? kAtkN : kRelN; }
    void atFeel (int k, char* out, int n, int& pos) const override
    {
        using namespace mod::atfeel;
        const int v = atFeelAt (k);
        pos = k == 1 ? -1 : v * 1000 / std::max (1, atFeelN (k) - 1);
        if (k == 0) std::snprintf (out, (size_t) n, "%d", v + 1);
        else if (k == 1) std::snprintf (out, (size_t) n, "%s", v == 0 ? "SOFT" : v == 2 ? "HARD" : "LINEAR");
        else if (k == 2) std::snprintf (out, (size_t) n, "%d", thrOf (v));
        else if (k == 3 && v == 0) std::snprintf (out, (size_t) n, "INSTANT");
        else timeText (out, n, k == 3 ? atkMsOf (v) : relMsOf (v));
    }
    void atFeelSet (int k, int v)
    {
        auto& s = app.settings;
        v = juce::jlimit (0, atFeelN (k) - 1, v);
        if (k == 0) s.atSens = v + 1; else if (k == 1) s.atCurve = v - 1; else if (k == 2) s.atThreshold = v; else if (k == 3) s.atAttack = v;
        else if (auto r = ribbonNode(); r.isValid())
        {
            const int ms = mod::atfeel::relMsOf (v);
            if (ms == mod::atfeel::kRelDefaultMs) r.removeProperty ("modAtRelease", nullptr); else r.setProperty ("modAtRelease", ms, nullptr);   // default: no extra saved
        }
        mixDirty = true;
    }
    void atFeelNudge (int k, int d) override { if (k >= 0 && k < 5) atFeelSet (k, atFeelAt (k) + d); }
    void atFeelReset() override { atFeelSet (0, 0); atFeelSet (1, 1); atFeelSet (2, mod::atfeel::kThrDefault); atFeelSet (3, mod::atfeel::kAtkDefault); atFeelSet (4, mod::atfeel::relIndexOf (mod::atfeel::kRelDefaultMs)); atFeelSave(); }
    void atFeelSave() override { if (! app.settings.saveOurs()) logLine ("settings not saved"); }
    void atFeelCurve (int16_t* out, int n, int& dead) const override
    {
        const auto f = mod::AtUi::feelOf (app.settings);
        for (int i = 0; i < n; ++i) out[i] = (int16_t) std::lround (f.pressure (i * 1023 / std::max (1, n - 1)) * 1000.0f);
        dead = mod::atfeel::thrOf (app.settings.atThreshold) * 1000 / 1023;
    }
    // the parameters as a list on Push alone (no page of the SP-16 opens): the SP-16 page's own list (mod::destList)
    int atListSlot = -1, atListCur = 0;
    std::vector<int> atRows;
    void atPick (int i) override
    {
        if (app.project == nullptr || i < 0 || i >= mod::kAtSlots) return;
        AtSlotInfo s; atSlot (i, s);
        int ids[mod::kMaxDests]; const int n = mod::destList (2, ids, mod::kMaxDests);
        atRows.assign (ids, ids + n);
        atListCur = 0;
        for (int k = 0; k < (int) atRows.size(); ++k) if (atRows[(size_t) k] == s.dest) atListCur = k;
        atListSlot = i;
    }
    bool listOpen (ListInfo& i) const override
    {
        if (atListSlot >= 0)
        {
            std::snprintf (i.title, sizeof i.title, "AFTERTOUCH SLOT %d", atListSlot + 1);
            i.n = (int) atRows.size(); i.cursor = atListCur;
            return true;
        }
        ::Page* p = onPage ? onPage() : nullptr;
        ::Page::PushList l;
        if (p == nullptr || ! p->pushList (l)) return false;
        std::snprintf (i.title, sizeof i.title, "%s", l.title != nullptr ? l.title : "");
        i.n = l.n; i.cursor = l.cursor;
        return true;
    }
    void listRow (int r, char* out, int n, bool& ok) const override
    {
        ok = false; if (n > 0) out[0] = 0;
        if (atListSlot >= 0)
        {
            if (r >= 0 && r < (int) atRows.size()) { ok = true; const int d = atRows[(size_t) r]; std::snprintf (out, (size_t) n, "%s", d == mod::None ? "NONE" : modui::longName (d).toRawUTF8()); }
            return;
        }
        if (::Page* p = onPage ? onPage() : nullptr) p->pushListRow (r, out, n, ok);
    }
    void listMove (int r) override { if (atListSlot >= 0) { atListCur = juce::jlimit (0, juce::jmax (0, (int) atRows.size() - 1), r); return; } if (::Page* p = onPage ? onPage() : nullptr) p->pushListMove (r); }
    void listChoose() override { if (atListSlot >= 0) { const int i = atListSlot; atListSlot = -1; if (atListCur < (int) atRows.size()) atSetDest (i, atRows[(size_t) atListCur]); return; } if (::Page* p = onPage ? onPage() : nullptr) p->pushListChoose(); }
    void listCancel() override { if (atListSlot >= 0) { atListSlot = -1; return; } if (::Page* p = onPage ? onPage() : nullptr) p->pushListCancel(); }
    // the FX slot Add Device fills: the shown FX block (FX1-3, MIDI FX1-3, PLUGIN FX), else the first empty one of the
    // track (SAMPLE / THRU / PLUGIN: FX1-3 then PLUGIN FX; MIDI / AS-1: MIDI FX1-3); TM_NONE = none
    int addDeviceSlot() const
    {
        syncTm();
        const auto& m = app.tm;
        NavBlock b[16]; const int n = navBlocks (b, 16);
        auto listed = [&] (int f) { for (int i = 0; i < n; ++i) if (b[i].id == f) return true; return false; };
        auto isFx = [] (int f) { return f == TM_FX1 || f == TM_FX2 || f == TM_FX3 || f == TM_PLUGFX || trackmenu_mfx_slot (f) >= 0; };
        auto empty = [&] (int f)
        {
            if (const int s = trackmenu_mfx_slot (f); s >= 0) return m.mfx_none[s] != 0;
            if (f == TM_PLUGFX) return m.plugfx_name[0] == 0;
            const int s = trackmenu_fx_slot (f);
            return s >= 0 && m.fx_type[s] == 0 && m.fx_name[s] == nullptr;
        };
        const int shown = blockOfShown();
        if (shown >= 0 && isFx (shown) && listed (shown)) return shown;
        for (int f : { (int) TM_FX1, (int) TM_FX2, (int) TM_FX3, (int) TM_MFX1, (int) TM_MFX2, (int) TM_MFX3, (int) TM_PLUGFX })
            if (listed (f) && empty (f)) return f;
        return TM_NONE;
    }
    bool canAddDevice() const override { return addDeviceSlot() != TM_NONE; }
    bool addDevice (char* what, int n) override
    {
        const int f = addDeviceSlot();
        if (f == TM_NONE) { std::snprintf (what, (size_t) n, "no empty FX slot on this track"); return false; }
        std::snprintf (what, (size_t) n, "%s", blockName (f));
        // the slot's full page: the SP-16's first tap on its tile (the dock), then the second (the full page)
        if (blockOfShown() != f) hubTap (f);
        int x, y, w, h;
        if (blockOfShown() == f && navDepth() == 0 && app.touchShown && trackmenu_focus_box (&app.tm, f, &x, &y, &w, &h))
            app.touchShown (x + w / 2, y + h / 2);                             // as navPress: the tile's second tap
        ::Page* p = onPage ? onPage() : nullptr;
        if (p == nullptr || ! p->pushOpenPicker()) { std::snprintf (what, (size_t) n, "%s: its picker did not open", blockName (f)); return false; }
        std::snprintf (what, (size_t) n, "%s SELECT", blockName (f));
        return true;
    }
    unsigned navKey() const override                                       // [pushpage] navCrumb's inputs
    {
        unsigned h = (unsigned) pageId() * 64u + (unsigned) (app.tm.focus + 1);
        h = h * 4u + (unsigned) navDepth(); h = h * 16u + (unsigned) (app.model.selected & 15);
        return h * 32u + (unsigned) (app.tm.kind * 4 + app.tm.plugin_track) + 1u;
    }
    void navCrumb (char* out, int n) const override
    {
        const PageId id = pageId();
        const int f = blockOfPage (id);
        if (f == kNotTrack) { std::snprintf (out, (size_t) n, "%s", pageTitle()); return; }
        const int t = app.model.selected & 15, d = navDepth(), sf = blockOfShown();
        const char* blk = sf >= 0 ? blockName (sf) : "TRACK MENU";
        if (id == PageId::Browse) blk = "BROWSE";
        if (id == PageId::SamplingEdit) blk = "SAMPLING/EDIT";
        const char* title = pageTitle();
        const char* leaf = std::strrchr (title, '>');
        char extra[40] = "";
        if (d >= 2 && leaf != nullptr) std::snprintf (extra, sizeof extra, " > %s", leaf + 2);
        std::snprintf (out, (size_t) n, "TRACK %d > %s%s%s", t + 1, blk, d >= 1 ? " > FULL" : "", extra);
    }
    // [push2flow] the sibling page Page < > would open (PageId::Home = none): one table for the move and the lights
    PageId subTarget (int dir) const
    {
        const PageId id = pageId();
        const bool gen = feat::on (feat::Euclid) || seq.euclidOn (app.model.selected & 15);
        if (id == PageId::SeqFull && dir > 0 && gen) return PageId::Generate;
        if (id == PageId::Generate && dir < 0) return PageId::SeqFull;
        if (app.tm.kind == 0 && ! app.tm.plugin_track)
        {   // PLAYBACK full > SET SLICE > SET SCALE (the full page's own buttons)
            if (id == PageId::TmPlayback && navDepth() == 1 && dir > 0) return PageId::SetSlice;
            if (id == PageId::SetSlice && dir > 0) return PageId::SetScale;
            if (id == PageId::SetScale && dir < 0) return PageId::SetSlice;
            if (id == PageId::SetSlice && dir < 0) return PageId::TmPlayback;
        }
        return PageId::Home;
    }
    bool navSubPageExists (int dir) const override { return subTarget (dir) != PageId::Home; }
    bool navSubPage (int dir) override
    {
        const PageId to = subTarget (dir);
        if (to == PageId::Home || ! onShowPage) return false;
        if (to == PageId::TmPlayback) app.reopenPlaybackDetail = true;
        onShowPage (to);
        return true;
    }
    // [push2flow] Add Track: TRACK TYPE of the selected track (the hub's TRACK TYPE button)
    bool canTrackType() const override { return true; }
    bool openTrackType() override
    {
        if (! onShowPage) return false;
        tracks::popRequest() = { tracks::PopRequest::TrackType, PageId::TrackMenu };
        onShowPage (PageId::TrackPop);
        return true;
    }
    unsigned pageSerial() const override { return own ? 0x80000000u + ownGen : pageGen; }
    // ---- [push2nav] SHIFT pass-throughs ----
    void stopSound (int t) override
    {   // as PadModes SHIFT + pad (stock stopSound(track, true)): no hit, the track's sound stops
        t &= 15;
        app.engine.releasePad (t);
        app.engine.cutPad (t);
        if (app.midi != nullptr && app.midi->link.tracks[t].playsNotes()) app.midi->pad (t, 0.0f, false);
        logLine ("push2: SHIFT+pad: track " + juce::String (t + 1) + " sound stopped");
    }
    void copyPasteStep (int t, int s) override { if (app.project != nullptr) seq.editUndoPoint (sc(), seq.currentPattern()); seq.copyPasteStepAt (t, s); }   // [push2w2] undo (the paste)
    void endCopyPaste() override { seq.endStepCopy(); }                                 // [fix163]
    bool trackStopped (int t) const override { return seq.trackStopped (t & 15); }
    bool canStopTrack() const override { return app.engine.isPlaying(); }   // [push2nav] a stop works while playing
    // ---- [push2nav] scenes ----
    int sceneCount() const override { return app.project != nullptr ? std::max (1, std::min (64, app.project->numScenes)) : 16; }
    int currentScene() const override { return seq.currentScene(); }
    int queuedScene() const override { const int q = seq.queuedSceneNow(); return q != seq.currentScene() ? q : -1; }
    bool sceneUsed (int s) const override
    {   // the scan reads the tree: at most every 0.5 s
        const double now = app.nowSec();
        if (now - usedAt > 0.5 || now < usedAt) { usedMask = seq.usedScenesMask(); usedAt = now; }
        return (usedMask >> (s & 63) & 1u) != 0;
    }
    void goScene (int s) override { seq.chooseScene (s & 63); }   // [scenekeys] as the SP-16 SCENE key
    int waitingScene() const override { return seq.waitingScene(); }
    int waitingPattern() const override { return seq.waitingPattern(); }
    void pickPattern (int k) override { seq.pickPattern (k & 63); }
    void cancelSceneChoice() override { seq.cancelSceneChoice(); }
    void stayInScene() override { seq.stayInScene(); }
    bool patternTrackSteps (int sc, int k, int t) const override { return seq.trackStepMask (sc & 63, k & 63, t & 15) != 0; }
    // ---- [push2nav] SONG / ARRANGER ----
    int songSize() const override { return app.song != nullptr ? app.song->arrangement.size() : 0; }
    SongEntry songEntry (int i) const override
    {
        SongEntry e;
        if (app.song == nullptr || i < 0 || i >= app.song->arrangement.size()) return e;
        const auto& s = app.song->arrangement.s[(size_t) i];
        e.scene = s.scene; e.pattern = s.pattern; e.repeat = s.repeat; e.bpm = s.bpm;
        return e;
    }
    int songCursor() const override { return app.song != nullptr ? app.song->uiCursor : 0; }
    void setSongCursor (int i) override { if (app.song != nullptr) app.song->uiCursor = juce::jlimit (0, songSize(), i); }
    int songPlaying() const override { return app.song != nullptr && app.engine.isPlaying() ? app.song->playingSection() : -1; }
    int songJumpQueued() const override { return app.song != nullptr ? app.song->jumpQueued() : -1; }
    bool songOn() const override { return app.song != nullptr && app.song->isOn(); }
    void songJump (int i) override { if (app.song != nullptr) app.song->jump (i); }
    void songToggle() override
    {   // as the page's ARRANGEMENT button: nothing while the arrangement is empty (stock)
        if (app.song == nullptr || (app.song->arrangement.size() == 0 && ! app.song->isOn())) return;
        app.song->setOn (! app.song->isOn());
        if (app.repaint) app.repaint ({ 0, 0, SCREEN_W, SCREEN_H });
        mixDirty = true;                                       // [pushpage] the SP-16's page too
    }
    // ---- [push2w2] wave 2: Push's edit buttons. Each edit takes Sequencer::editUndoPoint first (Push Undo). ----
    int sc() const { return seq.currentScene(); }
    bool canEdit() const override { return app.project != nullptr; }
    int nextEmptyPattern (int k) const override { return seq.nextEmptyPattern (sc(), k & 63); }
    bool duplicatePattern (int from, int to, int clearTrack, bool select) override
    {
        if (app.project == nullptr || (from & 63) == (to & 63)) return false;
        seq.editUndoPoint (sc(), to & 63, select ? from & 63 : -1);
        seq.copyPattern (sc(), from & 63, sc(), to & 63);
        if (clearTrack >= 0) seq.clearSteps (sc(), to & 63, clearTrack & 15, 0, 16);
        if (select) seq.selectPatternNow (to & 63);
        return true;
    }
    bool copyClip (int kf, int tf, int kt, int tt, bool wholeClip) override
    {
        if (app.project == nullptr || ((kf & 63) == (kt & 63) && (tf & 15) == (tt & 15))) return false;
        seq.editUndoPoint (sc(), kt & 63);
        if (wholeClip) seq.copyClipMeter (sc(), kf & 63, tf & 15, kt & 63, tt & 15);   // [push2dec] the clip's loop / RATE (+ Length into an empty slot)
        seq.copySteps (sc(), kf & 63, tf & 15, 0, 16, sc(), kt & 63, tt & 15, 0);
        logLine ("push2: clip track " + juce::String ((tf & 15) + 1) + " pattern " + juce::String ((kf & 63) + 1) + " copied to track " + juce::String ((tt & 15) + 1) + " pattern " + juce::String ((kt & 63) + 1));
        return true;
    }
    bool clearPatternAt (int k) override { if (app.project == nullptr) return false; seq.editUndoPoint (sc(), k & 63); seq.clearPattern (sc(), k & 63); return true; }
    void copyBar (int t, int a, int b) override
    {
        if (app.project == nullptr || a == b) return;
        seq.editUndoPoint (sc(), seq.currentPattern());
        seq.copySteps (sc(), seq.currentPattern(), t & 15, a, 1, sc(), seq.currentPattern(), t & 15, b);
    }
    void clearBar (int t, int b) override { if (app.project == nullptr) return; seq.editUndoPoint (sc(), seq.currentPattern()); seq.clearSteps (sc(), seq.currentPattern(), t & 15, b, 1); }
    void clearStep (int t, int s) override
    {
        if (app.project == nullptr) return;
        seq.editUndoPoint (sc(), seq.currentPattern());
        seq.clearStepLocksAt (t & 15, s);
        if (seq.stepIsOn (t & 15, s)) seq.toggleStepAt (t & 15, s);
    }
    bool doublePattern() override
    {
        const int len = seq.patternLength();
        if (app.project == nullptr || len * 2 > 256) return false;
        seq.editUndoPoint (sc(), seq.currentPattern());
        seq.setPatternLength (len * 2);
        return true;
    }
    void setPatternSteps (int n) override
    {
        if (app.project == nullptr || n == seq.patternLength()) return;
        seq.editUndoPoint (sc(), seq.currentPattern());
        seq.setPatternLength (n);
    }
    int trackLoopStart (int t) const override { return seq.trackStart (t & 15); }
    int trackLoopLength (int t) const override { return seq.trackLength (t & 15); }
    void setTrackLoop (int t, int start, int len) override { seq.setTrackLoop (t & 15, start, len); }
    void setStepVelocity (int t, int s, int v) override { seq.setStepParam (t & 15, s, 4, juce::jlimit (1, 127, v)); }
    bool motionArmed() const override { return seq.motionTrack (app.model.selected); }   // [motionswitch] the selected track's MOTION REC
    void setMotionArmed (bool on) override { seq.setMotionTrack (app.model.selected, on); }
    bool hasMotion (int t) const override { return seq.motionTrackHasLanes (t & 15); }
    int clearMotion (int t) override
    {
        if (app.project == nullptr || ! seq.motionTrackHasLanes (t & 15)) return 0;
        seq.editUndoPoint (sc(), seq.currentPattern());
        return seq.clearMotionTrack (t & 15);
    }
    int quantizeClip (int k, int t, double gridBeats, int amountPct) override   // [push2dec] one undo point (whole pattern)
    {
        if (app.project == nullptr) return -1;
        if (seq.quantizeSteps (sc(), k & 63, t & 15, gridBeats, amountPct, false) == 0) return 0;   // nothing to move: the undo point stays
        seq.editUndoPoint (sc(), k & 63);
        return seq.quantizeSteps (sc(), k & 63, t & 15, gridBeats, amountPct);
    }
    int recQuantize() const override { return seq.quantize(); }
    void setRecQuantize (int q) override { seq.setQuantize (q); }
    void setSwingPercent (int v) override { seq.setSwingPercent (v); }
    // SCALE: the selected track's stock ScaleSetting (MIDI / AS-1 / PLUGIN: ScaleSettingMidi scaleTypeMidi + rootNote;
    // SAMPLE: ScaleSetting scaleType, root = the track's own pitch, so no root here), as SET SCALE writes it
    juce::ValueTree scaleNode() const
    {
        const auto k = trackKind (app.model.selected & 15);
        return tracks::track (app, app.model.selected & 15).getChildWithName (k == TrackKind::Midi || k == TrackKind::Plugin ? "ScaleSettingMidi" : "ScaleSetting");
    }
    bool midiScale() const { const auto k = trackKind (app.model.selected & 15); return k == TrackKind::Midi || k == TrackKind::Plugin; }
    bool scaleEditable() const override { return scaleNode().isValid(); }
    int scaleType() const override
    {
        const auto n = scaleNode();
        return n.isValid() ? pads::scaleIndex (n.getProperty (midiScale() ? "scaleTypeMidi" : "scaleType", "Chromatic").toString().toRawUTF8()) : 1;
    }
    void setScaleType (int i) override
    {
        auto n = scaleNode();
        if (! n.isValid()) return;
        i = juce::jlimit (0, 21, i);
        n.setProperty (midiScale() ? "scaleTypeMidi" : "scaleType", pads::kScales[i].id, nullptr);
        logLine (juce::String ("push2: SET SCALE ") + pads::kScales[i].id);
        if (app.repaint) app.repaint ({ 0, 0, SCREEN_W, SCREEN_H });
    }
    int scaleRoot() const override { const auto n = scaleNode(); return midiScale() && n.isValid() ? ((int) n.getProperty ("rootNote", 60)) % 12 : 0; }
    int scaleMask() const override { const auto& d = pads::kScales[juce::jlimit (0, 21, scaleType())]; int m = 0; for (int i = 0; i < d.n; ++i) m |= 1 << d.deg[i]; return m; }
    const char* scaleName() const override { static const char* n[22] = { "CHROMATIC", "MAJOR", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYDIAN", "MINOR", "LOCRIAN", "MAJ PENTA", "MIN PENTA", "WHOLE TONE", "DIMINISH", "COMB DIM", "ALTERED", "MAJ BLUES", "MIN BLUES", "BHAIRAV", "GAMANASRAMA", "TODI", "HAWAIIAN", "RYUKYU", "MIYAKOBUSHI" }; return n[juce::jlimit (0, 21, scaleType())]; }
    void setScaleRoot (int r) override
    {   // the MIDI root note keeps its octave (stock rootNote 0..108); a MASTER KEY FOLLOW track stops following (the
        // user picked a root by hand, as turning SET SCALE's knob 4 off)
        auto n = scaleNode();
        if (! midiScale() || ! n.isValid()) return;
        const int was = (int) n.getProperty ("rootNote", 60);
        n.setProperty ("rootNote", juce::jlimit (0, 108, was - was % 12 + (r % 12 + 12) % 12), nullptr);
        if (scaleFollowsKey()) tracks::track (app, app.model.selected & 15).getChildWithName ("ScaleSetting").setProperty ("keyFollow", 0, nullptr);   // the flag lives on ScaleSetting (SetScalePage, MasterKey.h)
        logLine ("push2: SET SCALE root " + juce::String ((r % 12 + 12) % 12));
        if (app.repaint) app.repaint ({ 0, 0, SCREEN_W, SCREEN_H });
    }
    bool scaleRootEditable() const override { return midiScale() && scaleNode().isValid(); }
    bool scaleFollowsKey() const override
    {   // MasterKey.h: a master key is set and this track follows it (ScaleSetting keyFollow; absent = follow unless Chromatic)
        if (app.project == nullptr || ! mkey::read (app.project->tree).on()) return false;
        const auto td = tracks::track (app, app.model.selected & 15);
        return mkey::follows (td.getChildWithName ("ScaleSetting"), scaleNode(), midiScale() ? "scaleTypeMidi" : "scaleType");
    }
    // [push2lanes] the melodic sequencer on MIDI / AS-1, PLUGIN (its note steps) and SAMPLE tracks (the PITCH lock)
    bool canStepNotes (int t) const override { const auto k = trackKind (t); return k == TrackKind::Midi || k == TrackKind::Plugin || k == TrackKind::Sample; }
    bool stepNotesMono (int t) const override { return trackKind (t) == TrackKind::Sample; }
    int stepNotes (int t, int s, int* out, int max) const override
    {
        switch (trackKind (t))
        {
            case TrackKind::Midi: return seq.midiStepNotes (t & 15, s, out, max);
            case TrackKind::Plugin: return seq.plugStepNotes (t & 15, s, out, max);
            case TrackKind::Sample: { const int n = seq.sampleStepNote (t & 15, s); if (n < 0 || max <= 0) return 0; out[0] = n; return 1; }
            default: return 0;
        }
    }
    void toggleStepNote (int t, int s, int note, int vel) override
    {
        if (! canStepNotes (t) || app.project == nullptr) return;
        stepUndoPoint();
        switch (trackKind (t))
        {
            case TrackKind::Midi: seq.toggleMidiStepNote (t & 15, s, note, vel); break;
            case TrackKind::Plugin: seq.togglePlugStepNote (t & 15, s, note, vel); break;
            default: seq.toggleSampleStepNote (t & 15, s, note, vel); break;
        }
    }
    int stepVelocity (int t, int s) const override
    {
        const auto k = trackKind (t);
        const int32_t v = k == TrackKind::Midi || k == TrackKind::Plugin ? seq.noteParam (t & 15, s, 4) : seq.stepParam (t & 15, s, 4);
        return v == seq::kNoLock || v < 1 || v > 127 ? 127 : (int) v;
    }
    // [push2lanes] STEP DETAIL's STEP OFF: its undo point is the hold's (StepDetail), not a second one
    void setStepOff (int t, int s) override { if (seq.stepIsOn (t & 15, s)) seq.toggleStepAt (t & 15, s); }
    void stepUndoPoint() override
    {
        if (app.project == nullptr || (group && groupTaken)) return;
        seq.editUndoPoint (sc(), seq.currentPattern());
        groupTaken = group;
    }
    void editGroup (bool on) override { group = on; groupTaken = false; }
    bool group = false, groupTaken = false;
    bool canCapture (int t) const override { return trackKind (t) == TrackKind::Plugin; }
    bool captureOn (int t) const override { return plugnotes::capture().mode[t & 15] != 0; }
    void setCapture (int t, bool on) override { if (canCapture (t)) plugnotes::capture().setMode (app, t & 15, on ? 1 : 0); }
    bool canSustain (int t) const override { return app.midi != nullptr && trackKind (t) == TrackKind::Midi && app.midi->trackChannel (t & 15) >= 0; }   // [push2lanes] its own test (canStepNotes now covers SAMPLE / PLUGIN)
    void sustain (int t, bool on) override
    {
        if (! canSustain (t)) return;
        const uint8_t m[3] { (uint8_t) (0xb0 | (app.midi->trackChannel (t & 15) & 15)), 64, (uint8_t) (on ? 127 : 0) };
        app.midi->link.out.uiSend (m, 3);
    }
    double repeatBeats() const override { return app.engine.trackPhaseBeats(); }
    int repeatSwing() const override { return app.engine.getSwing(); }
    // STEP DETAIL: native locks of the step (stock ids)
    static int lockId (StepParam p)
    {
        switch (p)
        {
            case StepParam::Pitch: return 0; case StepParam::Start: return 1; case StepParam::Length: return 3;
            case StepParam::Velocity: return 4; case StepParam::Offset: return 10; case StepParam::RetrigCount: return 0xb;
            case StepParam::RetrigSpeed: return 0xc; default: return -1;
        }
    }
    // [push2lanes] a MIDI / AS-1 / PLUGIN track's note words: NOTE (id 0, the root), VELOCITY (id 4), GATE = LENGTH in
    // quarter steps (id 6), through Sequencer::noteParam / setNoteParam (stock MIDI tags; PLUGIN: our words)
    bool noteTrack (int t) const { const auto k = trackKind (t); return k == TrackKind::Midi || k == TrackKind::Plugin; }
    static int noteId (StepParam p) { return p == StepParam::Pitch ? 0 : p == StepParam::Velocity ? 4 : p == StepParam::Length ? 6 : -1; }
    int pitchLimit (int t) const { const int ts = app.model.track[t & 15].ts; return ts == 1 ? 0 : ts == 2 ? 12 : 24; }   // noteInRange
    // Editable: PROBABILITY (PadCore.h index 1..44, 0 = none) on every track; SAMPLE / THRU: VELOCITY (id 4, none = 127)
    // and OFFSET (id 10, 1/192 beat, +-47), [push2lanes] SAMPLE: PITCH (semitones over the track's PITCH, the range of
    // the pads); MIDI / AS-1 / PLUGIN: NOTE, VELOCITY, GATE. START / LENGTH / RETRIG on samples are shown, not edited.
    bool stepParamEditable (StepParam p) const override
    {
        if (p == StepParam::Probability) return true;
        const int t = app.model.selected & 15;
        if (noteTrack (t)) return noteId (p) >= 0;
        const bool sample = trackKind (t) == TrackKind::Sample || trackKind (t) == TrackKind::Thru;
        return (sample && (p == StepParam::Velocity || p == StepParam::Offset)) || (trackKind (t) == TrackKind::Sample && p == StepParam::Pitch && pitchLimit (t) > 0);
    }
    int stepParamValue (int t, int s, StepParam p) const override
    {
        if (p == StepParam::Probability) return seq.stepProb (t & 15, s);
        if (noteTrack (t) && noteId (p) >= 0)
        {
            const int32_t v = seq.noteParam (t & 15, s, noteId (p));
            if (v == seq::kNoLock) return p == StepParam::Velocity ? 127 : p == StepParam::Pitch ? 60 : 0;
            return v;
        }
        const int32_t v = seq.stepParam (t & 15, s, lockId (p));
        if (v == seq::kNoLock) return p == StepParam::Velocity ? 127 : 0;
        if (p == StepParam::Pitch) return (int) std::lround ((v - seq.trackCents (t & 15)) / 100.0);   // [push2lanes] over the track's PITCH
        return v;
    }
    bool stepParamLocked (int t, int s, StepParam p) const override
    {
        if (p == StepParam::Probability) return seq.stepProb (t & 15, s) != pads::kProbNone;
        if (noteTrack (t) && noteId (p) >= 0) return seq.noteParam (t & 15, s, noteId (p)) != seq::kNoLock;
        return seq.stepParam (t & 15, s, lockId (p)) != seq::kNoLock;
    }
    void nudgeStepParam (int t, int s, StepParam p, int d) override
    {
        if (! stepParamEditable (p)) return;
        if (p == StepParam::Probability)
        {
            // [pushprob] as knob 6 on the unit: down from 10 % = "--" again (user 2026-12-23: it stopped at 10 %), and
            // down from "--" stays there (it jumped to 8:8)
            seq.setStepProb (t & 15, s, pads::probStepEdit (seq.stepProb (t & 15, s), seq.trackProb (t & 15), d));
            seq.stepKnobTurned();
            return;
        }
        if (noteTrack (t))
        {   // [push2lanes] NOTE 0..127, VELOCITY 1..127, GATE 1..4096 quarter steps (unlocked GATE starts at 1 step)
            int v = stepParamValue (t, s, p);
            if (p == StepParam::Length && ! stepParamLocked (t, s, p)) v = 4;
            const int lo = p == StepParam::Pitch ? 0 : 1, hi = p == StepParam::Pitch || p == StepParam::Velocity ? 127 : 4096;
            seq.setNoteParam (t & 15, s, noteId (p), juce::jlimit (lo, hi, v + d));
            seq.stepKnobTurned();
            return;
        }
        const int v = stepParamValue (t, s, p) + d;
        if (p == StepParam::Pitch)
        {   // [push2lanes] SAMPLE PITCH: semitones over the track's PITCH, inside the pads' range; 0 = no lock
            const int lim = pitchLimit (t), st = juce::jlimit (-lim, lim, v);
            seq.setStepParam (t & 15, s, 0, st == 0 ? seq::kNoLock : seq.trackCents (t & 15) + st * 100);
        }
        else seq.setStepParam (t & 15, s, lockId (p), p == StepParam::Velocity ? juce::jlimit (1, 127, v) : juce::jlimit (-47, 47, v));
        seq.stepKnobTurned();
    }
    void clearStepParam (int t, int s, StepParam p) override   // [push2w2] Delete + touched encoder
    {
        if (app.project != nullptr) seq.editUndoPoint (sc(), seq.currentPattern());
        if (p == StepParam::Probability) { seq.setStepProb (t & 15, s, 0); return; }
        if (noteTrack (t) && noteId (p) >= 0) { if (p != StepParam::Pitch) seq.setNoteParam (t & 15, s, noteId (p), seq::kNoLock); return; }   // [push2lanes] a note step keeps its NOTE
        if (const int id = lockId (p); id >= 0) seq.setStepParam (t & 15, s, id, seq::kNoLock);
    }
    void stepParamText (int t, int s, StepParam p, char* out, int n) const override
    {
        if (p == StepParam::Probability) { pads::probName (seq.stepProb (t & 15, s), out, n); return; }
        if (! stepParamLocked (t, s, p)) { std::snprintf (out, (size_t) n, "--"); return; }
        const int v = stepParamValue (t, s, p);
        if (noteTrack (t) && p == StepParam::Pitch)
        {
            static const char* k[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            std::snprintf (out, (size_t) n, "%s%d", k[v % 12], v / 12 - 1);   // as the NOTES display (noteName: 60 = C4)
        }
        else if (noteTrack (t) && p == StepParam::Length) std::snprintf (out, (size_t) n, v % 4 ? "%d.%d ST" : "%d ST", v / 4, 25 * (v % 4));
        else if (p == StepParam::Pitch) std::snprintf (out, (size_t) n, "%+d ST", v);
        else std::snprintf (out, (size_t) n, "%d", v);
    }
    // ---- [push2plug] a plug-in's parameters on the Push encoders (PushPlug.h). The instance is looked up on every call
    // (a scene change or a new pick takes it down under us); UI thread = the CLAP main thread; edits go through the
    // instance's UI -> audio ring (Instance::setValue), as the SP-16 KNOBS page's.
    bool plugShown (PlugShown& s) const override
    {
        int t = -1; bool fx = false;
        plug::Instance* in = plugShownInst (t, fx);
        if (in == nullptr) return false;
        s = {};
        std::snprintf (s.name, sizeof s.name, "%s", in->info().name.c_str());
        s.track = t; s.fx = fx;
        s.instance = (uint32_t) ((uintptr_t) in >> 4) ^ (plugui::gen (app, t, fx) * 2654435761u);
        uint32_t h = in->paramsSerial() * 31u + in->remotePages() * 7u + (uint32_t) in->paramList().size();
        const auto v1 = plug::Screen::knobBankOf (in, true);
        if (v1.valid) { h = h * 131u + 1u; for (auto id : v1.ids) h = h * 31u + id; for (const char* c = v1.name; *c; ++c) h = h * 31u + (uint8_t) *c; }
        s.serial = h;
        return true;
    }
    int plugParamCount() const override
    {
        int t; bool fx; auto* in = plugShownInst (t, fx);
        if (in == nullptr) return 0;
        listed = plugui::pagerIds (in);
        return (int) in->paramList().size();
    }
    bool plugParamInfo (int i, PlugParamInfo& o) const override
    {
        int t; bool fx; auto* in = plugShownInst (t, fx);
        if (in == nullptr || i < 0 || i >= (int) in->paramList().size()) return false;
        const auto& p = in->paramList()[(size_t) i];
        o = {};
        o.id = p.id;
        std::snprintf (o.name, sizeof o.name, "%s", p.name.c_str());
        std::snprintf (o.module, sizeof o.module, "%s", p.module.c_str());
        o.min = p.min; o.max = p.max; o.def = p.def;
        o.stepped = (p.flags & (CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM)) != 0;
        o.readonly = (p.flags & CLAP_PARAM_IS_READONLY) != 0;
        o.listed = std::find (listed.begin(), listed.end(), p.id) != listed.end();
        return true;
    }
    // the favourites: the screen/1 knob bank (SPEC 6.3), else the remote-controls pages (as the SP-16 KNOBS page)
    int plugPageCount() const override
    {
        int t; bool fx; auto* in = plugShownInst (t, fx);
        if (in == nullptr) return 0;
        if (plug::Screen::knobBankOf (in, true).valid) return 1;
        return (int) in->remotePages();
    }
    bool plugPage (int i, PlugPage& o) const override
    {
        int t; bool fx; auto* in = plugShownInst (t, fx);
        if (in == nullptr || i < 0) return false;
        o = {};
        const auto v1 = plug::Screen::knobBankOf (in, true);
        if (v1.valid)
        {
            if (i != 0) return false;
            for (int k = 0; k < 6; ++k) o.ids[k] = v1.ids[k] == SIXTEEN_SCREEN_V1_INVALID_PARAM_ID ? kNoParam : v1.ids[k];
            std::snprintf (o.name, sizeof o.name, "%s", v1.name);
            return true;
        }
        clap_remote_controls_page_t pg {};
        if (! in->remotePage ((uint32_t) i, pg)) return false;
        for (int k = 0; k < 8; ++k) o.ids[k] = pg.param_ids[k];
        const juce::String sec (pg.section_name), nm (pg.page_name);
        std::snprintf (o.name, sizeof o.name, "%s", (sec.isNotEmpty() && sec != nm ? sec + " / " + nm : nm).toRawUTF8());
        return true;
    }
    double plugValue (uint32_t id) const override
    {
        int t; bool fx; auto* in = plugShownInst (t, fx);
        return in != nullptr && in->param (id) != nullptr ? in->value (id) : 0.0;
    }
    void plugValueText (uint32_t id, double v, char* out, int n) const override
    {
        int t; bool fx; auto* in = plugShownInst (t, fx);
        std::snprintf (out, (size_t) n, "%s", in != nullptr ? in->valueShown (id, v).c_str() : "");   // [globalkey] "K:" mark
    }
    void plugSetValue (uint32_t id, double v) override
    {
        int t; bool fx; auto* in = plugShownInst (t, fx);
        if (in == nullptr) return;
        const auto* p = in->param (id);
        if (p == nullptr || (p->flags & CLAP_PARAM_IS_READONLY) || ! std::isfinite (v)) return;
        in->setValue (id, v);                                                  // (the SP-16 PLUGIN page / hub re-read their dock
                                                                               //  every 0.1 s: they show it too)
    }
private:
    static constexpr int kNotTrack = -2;
    PageId pageId() const { return onPageId ? onPageId() : PageId::Home; }
    // the TRACK MENU tile a page belongs to (TM_*), TM_NONE = the hub itself, kNotTrack = not a TRACK MENU page
    int blockOfPage (PageId id) const
    {
        switch (id)
        {
            case PageId::TrackMenu: return TM_NONE;
            case PageId::TmPlayback: case PageId::SetSlice: case PageId::TmMidiNote: case PageId::MidiNoteFull: return TM_PLAYBACK;
            case PageId::SetScale: case PageId::Chords: return app.tm.kind >= 2 ? TM_NONE : app.tm.plugin_track ? app.tm.focus : TM_PLAYBACK;   // [padoct] from the PLUGIN page
            case PageId::TmAmpEnv: case PageId::TmMidiCc1: case PageId::MidiCcFull1: return TM_AMP;
            case PageId::TmFx1: case PageId::FxFull1: case PageId::TmMidiCc2: case PageId::MidiCcFull2: return TM_FX1;
            case PageId::TmFx2: case PageId::FxFull2: case PageId::TmMidiCc3: case PageId::MidiCcFull3: return TM_FX2;
            case PageId::TmFx3: case PageId::FxFull3: case PageId::TmMidiCc4: case PageId::MidiCcFull4: return TM_FX3;
            case PageId::TmLfo: case PageId::LfoFull: return TM_LFO;
            case PageId::TmSequence: case PageId::SeqFull: case PageId::Generate: case PageId::Motion: return TM_SEQUENCE;
            case PageId::TmMixer: return TM_MIXER;
            case PageId::TmMod: case PageId::ModFull: return TM_MOD;
            case PageId::TmMfx1: case PageId::MfxFull1: return TM_MFX1;
            case PageId::TmMfx2: case PageId::MfxFull2: return TM_MFX2;
            case PageId::TmMfx3: case PageId::MfxFull3: return TM_MFX3;
            case PageId::Plugin: return app.tm.focus;
            case PageId::Browse: return TM_BROWSE;
            case PageId::SamplingEdit: return TM_SAMPLING;
            default: return kNotTrack;
        }
    }
    // the block the shown page belongs to (TM_*), -1 none. A PLUGIN hub with SCREEN / KNOBS focused shows that block's
    // knobs in its own dock: that block.
    int blockOfShown() const
    {
        const int f = blockOfPage (pageId());
        if (f == TM_NONE && app.tm.focus != TM_NONE && app.tm.focus != TM_BROWSE && app.tm.focus != TM_SAMPLING) return app.tm.focus;   // [push2flow] the hub's focus (selector walk)
        return f >= 0 ? f : -1;
    }
    const char* blockName (int f) const
    {
        const bool midi = app.tm.kind >= 2, plug = app.tm.plugin_track != 0;
        switch (f)
        {
            case TM_PLAYBACK: return midi ? "NOTE" : plug ? "SCREEN" : "PLAYBACK";
            case TM_AMP: return midi ? "CC1" : plug ? "KNOBS" : "AMP";
            case TM_FX1: return midi ? "CC2" : "FX1";
            case TM_FX2: return midi ? "CC3" : "FX2";
            case TM_FX3: return midi ? "CC4" : "FX3";
            case TM_PLUGFX: return "PLUGIN FX";
            case TM_MFX1: return "MIDI FX1";
            case TM_MFX2: return "MIDI FX2";
            case TM_MFX3: return "MIDI FX3";
            case TM_MIXER: return "MIXER";
            case TM_LFO: return "LFO";
            case TM_MOD: return "MOD";
            case TM_SEQUENCE: return "SEQ";
            case TM_BROWSE: return "BROWSE";
            case TM_SAMPLING: return midi ? "SET SCALE" : "SAMPLING";
            case kType: return "TYPE";                                         // [push2flow]
            case kSelPlugin: return "PLUGIN";
            case kSelCh: return "CHANNEL";
            default: return "";
        }
    }
    bool bypassedOf (int f) const
    {
        const auto& m = app.tm;
        if (f == TM_PLAYBACK) return m.bypass_play != 0 && m.kind < 2;
        if (f == TM_AMP) return m.bypass_amp != 0 && m.kind < 2;
        if (f == TM_LFO) return m.bypass_lfo != 0;
        if (const int fs = trackmenu_fx_slot (f); fs >= 0 && m.kind < 2) return m.bypass_fx[fs] != 0;
        return false;
    }
    // the TRACK MENU model follows the selected track (a track change made off the hub)
    void syncTm() const
    {
        if (tmTrack == (app.model.selected & 15) && tmKind == app.model.track[app.model.selected & 15].type) return;
        tmTrack = app.model.selected & 15; tmKind = app.model.track[tmTrack].type;
        tracks::refreshTrackMenu (app);
    }
    // the SP-16's own tap on tile f of the TRACK MENU hub (a first tap: the tile's dock; with SHIFT held, SHIFT + tile)
    bool hubTap (int f)
    {
        syncTm();
        if (! app.touchShown || ! onShowPage) return false;
        if (pageId() != PageId::TrackMenu) onShowPage (PageId::TrackMenu);
        int x, y, w, h;
        if (! trackmenu_focus_box (&app.tm, f, &x, &y, &w, &h)) return false;
        const int keepBypass = app.tm.bypass_mode;
        app.tm.bypass_mode = 0;                                    // BYPASS mode would toggle the block, not open it
        if (app.tm.focus == f) app.tm.focus = TM_NONE;             // a first tap, never the tile's second tap
        app.touchShown (x + w / 2, y + h / 2);
        app.tm.bypass_mode = keepBypass;
        return true;
    }
    // [push2plug] the plug-in instance of the block shown: SCREEN / KNOBS of a PLUGIN track (its instrument), PLUGIN FX
    // (its effect), the PLUGIN page (the one it shows); only when it is up
    plug::Instance* plugShownInst (int& t, bool& fx) const
    {
        if (app.plugins == nullptr) return nullptr;
        syncTm();
        t = app.model.selected & 15;
        if (pageId() == PageId::Plugin) fx = tracks::pluginRequest().fx || ! app.tm.plugin_track;
        else
        {
            const int f = blockOfShown();
            if (f == TM_PLUGFX) fx = true;
            else if ((f == TM_PLAYBACK || f == TM_AMP) && app.tm.plugin_track) fx = false;
            else return nullptr;
        }
        if (app.plugins->state (t, fx) != PluginRack::SlotState::Up) return nullptr;
        return plugui::inst (app, t, fx);
    }
    // ---- [push2r4] round 4
public:
    int phonesVolume() const override { return app.project == nullptr ? -1 : (int) mixtree::root (app).getProperty ("headphoneVolume", 127); }
    void nudgePhones (int d) override
    {
        if (app.project == nullptr) return;
        mixtree::setHeadphones (app, juce::jlimit (0, 127, phonesVolume() + d));
        mixDirty = true;                                       // OUTPUT page re-reads it
    }
    int countInStep() const override { return app.engine.countInStep(); }
    int countInSteps() const override { return app.engine.countInSteps(); }
    bool stepIsOnIn (int k, int t, int s) const override
    {
        if ((k & 63) == seq.currentPattern()) return seq.stepIsOn (t & 15, s);
        return s >= 0 && s < 64 && (seq.trackStepMask (seq.currentScene(), k & 63, t & 15) >> s & 1u) != 0;
    }
    bool trackSounding (int t) const override { return (app.engine.soundingTracks() >> (t & 15) & 1u) != 0; }
    int stripMode() const override
    {
        if ((app.stripMode & 3) == 0 && app.settings.stripSqueeze && app.plugins != nullptr)       // [stripsq] on a talking drum the strip squeezes: a bar, no spring (as USER)
            if (auto* p = app.plugins->instrument (selectedTrack() & 15)) if (auto* I = e16clap::instrumentOf (p->clapPlugin())) { float top = 0; if (I->stripParam (top) >= 0) return 2; }
        return app.stripMode & 3;
    }
    bool stripHold() const override { return app.stripHold; }
    // the mark: page id, the TRACK MENU block shown and its depth (dock 0 / full page 1), so a full page comes back full
    int navMark() const override { const int b = navBlockShown(); return (int) pageId() * 256 + (b < 0 || b > 62 ? 0 : b + 1) * 4 + std::min (3, navDepth()); }
    void navReturn (int mark) override
    {
        if (mark < 0 || ! onShowPage) return;
        if (mark == navMark()) return;
        const auto pid = (PageId) (mark / 256);
        const int blk = mark / 4 % 64 - 1, depth = mark % 4;
        if (pid != pageId()) onShowPage (pid);
        if (depth >= 1 && navDepth() == 0 && blk >= 0 && navBlockShown() == blk) navPress (blk, false);   // the dock -> its full page
    }
private:
    mutable std::vector<clap_id> listed;                       // [push2plug] the pager's list (plugParamCount)
    mutable int tmTrack = -1, tmKind = -1;
    mutable uint64_t usedMask = 0; mutable double usedAt = -1e9;
    AppContext& app;
    Sequencer& seq;
    double taps[8] {}, lastTap = -1e9;
    int nTaps = 0;
#include "PushAppHostFeat.inc"                                       // [push2xy] XY / EUCLID / MOD
};
} // namespace push
