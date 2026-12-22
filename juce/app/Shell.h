// The window and input router. Owns the pages, shows one, polls the panel every 5 ms and handles what is the same on
// every page: PLAY / STOP, pads (unless the page takes them), the gear (UTILITY) and HOME, the header (BPM from the
// running outside source, SYNC flash, BAR:BEAT:STEP and step lamps) and the status-bar sync icon.
// To add a page: add its PageId (AppContext.h), include it here and create it in the constructor.
#pragma once
#include <map>
#include <memory>
#include "Page.h"
#include "Log.h"
#include "pages/HomePage.h"
#include "pages/UtilityPage.h"
#include "pages/TrackMenuPage.h"      // [trackmenu]
#include "pages/MixerPage.h"          // [trackmenu]
#include "pages/TmMixerPage.h"        // [mixtile] TRACK MENU MIXER tile dock
#include "pages/TrackSettingPage.h"   // [trackmenu]
#include "Sequencer.h"                                   // [sequencer]
#include "pages/TmSequencePage.h"                        // [sequencer]
#include "pages/MotionPage.h"                            // [motionrec]
#include "pages/BpmQuantizePage.h"                       // [sequencer]
#include "pages/MasterKeyPage.h"                          // [integrate] MASTER KEY popup (status-bar KEY item)
#include "pages/LengthPopPage.h"                          // [lenpop] PATTERN LENGTH popup (tap BAR:BEAT:STEP)
#include "pages/GeneratePage.h"                           // [generate]
#include "pages/XyPage.h"                                 // [modmatrix]
#include "mod/XyRoute.h"                                  // [xyroute]
#include "pages/ChordsPage.h"                             // [chords]
#include "pages/ModPages.h"                               // [modmatrix]
#include "pages/ProjectPage.h"                                  // [project]
#include "pages/BrowsePage.h"                                   // [project]
#include "midi/MidiHub.h"                                             // [midi]
#include "midi/MidiInControl.h"                                       // [midiincc]
#include "pages/VoicePages.h"   // [voice]
#include "pages/FxPages.h"      // [fxframe]
#include "pages/MidiFxPage.h"   // [midifx]
#include "pages/AtSettingPage.h"  // [mod]
#include "pages/TrackTypePages.h" // [tracktypes] TRACK TYPE popup, MIDI / AS-1 pages, TOUCH STRIP SETTING
#include "strip/TouchStrip.h"     // [tracktypes] the touch strip
#include "mix/SendHint.h"         // [lfosend] SEND AMOUNT modulation that cannot be heard: status-bar hint
#include "apps/AppHost.h"         // [fxapps] UTILITY > APPS (one page slot for every app)
#include "pages/TouchCalPage.h"   // [system] UTILITY > TOUCH PANEL CALIBRATION
#include "mod/AtUi.h"             // [mod] pad pressure -> aftertouch (bus + MIDI)
#include "PadModes.h"           // [pads] pad modes, pad lamps, mute display
#include "CpuMeter.h"           // [pads] header CPU meter
#include "GpuView.h"            // [gpu] GPU drawing (no X window)
#include "System.h"             // [system] backlight, screen saver, auto standby, POWER
#include "mix/MixTree.h"          // [mixout] send / master buses, analog filter controls
#include "PanelProbe.h"           // [dsfprobe] opt-in panel RX probe (stick flag file)
#include "pages/MixFxPage.h"     // [mixout]
#include "pages/OutputPage.h"     // [mixout]
#include "pages/SamplingPages.h"  // [sampling] SAMPLING/EDIT, LIVE SAMPLING
#include "pages/ArrangerPage.h"   // [song] ARRANGER + the arrangement player
#include "pages/SongPages.h"      // [song] LFO full page, SET SCALE, SET SLICE
#include "pages/SceneManagerPage.h" // [scenes] SCENE MANAGER (PATTERN / SEQ. / TRACK, SCENE FILE)
#include "pages/RenderAudioPage.h"  // [files] PROJECT > RENDER AUDIO
#include "pages/PluginPage.h"       // [plugintrack] PLUGIN tracks: the rack + the PLUGIN page
#include "PreTest.h"                // [pretest] frame timing, temperature line, quit combo
#include "Standby.h"                // [grainpower] the power-off sequence
#include "Resume.h"                 // [powerdown] the state kept over a power-off (stock's resume)
#include "HeaderHit.h"              // [uitweaks] header items: drawn rects + grown touch zones
#ifdef SP16_TEST_FAKE_CDJ
#include <thread>
#include "sync/ProDjLinkListener.h"
#include "sync/DjLinkKeyFinder.h"                         // [djkey]
extern "C" {
#include "../../src/midi_in.h"
}
#endif

class Shell final : public juce::Component, private juce::Timer
{
   #ifdef SP16_UI_PROBE
    friend struct UiSweepAccess;                                            // [uisweep] tools/uisweep_test
   #endif
public:
    Shell (juce::Typeface::Ptr tf, AppContext& c) : renderer (tf), app (c), sequencer (c.engine, c.model)
    {
        shellFont = tf;                                                              // [uipolish] centre readout width
        padModes.selectTrack = [this] (int t) { selectTrack (t); };                       // [pads]
        padModes.repaintTiles = [this] { if (currentId == PageId::Home) repaint (juce::Rectangle<int> (18, 100, 700, 290)); };
        app.seq = &sequencer;                                                        // [sequencer]
        sequencer.repaintHeader = [this] { repaint (juce::Rectangle<int> (18, 36, 764, 50)); repaint (juce::Rectangle<int> (650, 0, 150, 26)); { repaint (lenArea()); repaint (hintArea()); } };   // [polylong] + length readout
        sequencer.shiftHeld = [this] { return app.held ("shift"); };                                       // [polylong]
        // [lengthfix] no page context for SHIFT + PATTERN any more (LENGTH > TRACK LENGTH > STEP on every page)
        // [pbplay] a step only changes BAR:BEAT:STEP (LS_L_110_1 f_9..f_15 gennum0 at 389..476, 27..42 + the header's
        // 18, 36): not the whole header strip nor the status bar icons, every step
        sequencer.repaintPosition = [this] { repaint (juce::Rectangle<int> (18 + 389, 36 + 27, 87, 15)); };
        sequencer.load (app.project);
        sequencer.setMuteMemory (! app.settings.muteMemoryScene);                    // [patmute] UTILITY MUTE MEMORY
        sequencer.onMutesSynced = [this] { if (currentId == PageId::Mixer || currentId == PageId::TmMixer) repaint(); };   // [patmute] (pads / tiles: PadModes::tick)
        if (app.project != nullptr) app.engine.setPatternQuantize (sys::patternQuantFromTree (app.project->tree));   // [system] boot project
        song.load (app.project);                                                     // [song]
        app.song = &song;
        song.setTempo = [this] (double bpm) { if (app.model.link_sync == 0) { app.manualBpm = bpm; app.engine.setTempo (bpm); app.model.bpm = bpm; repaint(); } };
        song.stopTransport = [this] { setPlaying (false); };
        song.changed = [this] { if (currentId == PageId::Arranger) repaint(); };
        app.repaint = [this] (juce::Rectangle<int> r) { repaint (r); };
        app.go = [this] (PageId id) { show (id); };
        app.motionClear = [this] (int t, int d) { openMotionClear (t, d, false); };   // [mixermotion] MIXER strip SHIFT + tap   // [mixermotion] MIXER strip SHIFT + tap
        app.motionOpen = [this] (int t, int d) { openMotion (t, d); };                // [mixermotion] tap an M mark                // [mixermotion] tap an M mark
        app.touchShown = [this] (int x, int y) { return current->touch (x, y); };   // [tidy4]
        wavelook::emitter() = &wavelook_emit;                                       // [wavelook]
        wavelook_set_dirty_hook ([] (void* sh, const image_t* im) { static_cast<Shell*> (sh)->renderer.imageChanged (im); }, this);   // [wavelook]
        fxanim::ownPicture() = &fx_own_picture;                                     // [fxanim] own icon files
        fxanim_set_dirty_hook ([] (void* sh, const image_t* im) { static_cast<Shell*> (sh)->renderer.imageChanged (im); }, this);     // [fxanim]
        app.setPlaying = [this] (bool on) { setPlaying (on); };
        pages[PageId::Home] = std::make_unique<HomePage> (app);
        pages[PageId::Utility] = std::make_unique<UtilityPage> (app);
        pages[PageId::TrackMenu] = std::make_unique<TrackMenuPage> (app);        // [trackmenu]
        pages[PageId::Mixer] = std::make_unique<MixerPage> (app);                // [trackmenu]
        pages[PageId::TrackSetting] = std::make_unique<TrackSettingPage> (app);  // [trackmenu]
        trackmenu_model_default (&app.tm, &app.model);                           // [trackmenu]
        tracks::pushMuteSolo (app);                                              // [trackmenu] project mute/solo
        tracks::pushMaster (app);                                                // [trackmenu] master volume
        mixtree::pushAll (app);                                                  // [mixout] buses
        trackmix::pushOutputs (app);                                             // [testerfix] OUT ASSIGN / HP CUE
        plugins = std::make_unique<PluginRack> (app);                            // [plugintrack] before the first
        app.plugins = plugins.get();                                             // pushTrackTypes (it syncs the rack)
        app.pluginsChanged = [this] { plugins->sync(); };
        pages[PageId::Plugin] = std::make_unique<PluginPage> (app);
        tracks::pushTrackTypes (app);                                            // [trackmenu] TRACK TYPE
        pages[PageId::TmSequence] = std::make_unique<TmSequencePage> (app);       // [sequencer]
        pages[PageId::SeqFull] = std::make_unique<TmSequencePage> (app, true);    // [tidy3]
        pages[PageId::Generate] = std::make_unique<GeneratePage> (app);           // [generate]
        pages[PageId::Xy] = std::make_unique<XyPage> (app);                       // [modmatrix] HOME > XY
        pages[PageId::Chords] = std::make_unique<ChordsPage> (app);               // [chords] TRACK MENU > SET SCALE > CHORDS
        pages[PageId::TmMod] = std::make_unique<ModDockPage> (app);               // [modmatrix] TRACK MENU MOD half
        pages[PageId::ModFull] = std::make_unique<ModFullPage> (app);             // [modmatrix] TRACK MENU > MOD
        pages[PageId::Motion] = std::make_unique<MotionPage> (app);               // [motionrec]
        pages[PageId::TmMixer] = std::make_unique<TmMixerPage> (app);             // [mixtile]
        pages[PageId::BpmQuantize] = std::make_unique<BpmQuantizePage> (app);     // [sequencer]
        {                                                                            // [integrate] MASTER KEY popup
            auto kp = std::make_unique<MasterKeyPage> (app);
            kp->close = [this] { show (keyBack); };
            pages[PageId::MasterKey] = std::move (kp);
        }
        {                                                                            // [lenpop] PATTERN LENGTH popup
            auto lp = std::make_unique<LengthPopPage> (app);
            lp->close = [this] { show (lenBack); };
            pages[PageId::LengthPop] = std::move (lp);
        }
        pages[PageId::Project] = std::make_unique<ProjectPage> (app, ProjectPage::Start::Menu);          // [project]
        pages[PageId::ProjectOpen] = std::make_unique<ProjectPage> (app, ProjectPage::Start::Open);      // [project]
        pages[PageId::ProjectName] = std::make_unique<ProjectPage> (app, ProjectPage::Start::SaveAs);    // [project]
        pages[PageId::Browse] = std::make_unique<BrowsePage> (app);                                     // [project]
        pages[PageId::TmPlayback] = std::make_unique<VoicePage> (app, VP_PLAYBACK);   // [voice]
        pages[PageId::TmAmpEnv] = std::make_unique<VoicePage> (app, VP_AMP);          // [voice]
        pages[PageId::TmLfo] = std::make_unique<VoicePage> (app, VP_LFO);             // [voice]
        pages[PageId::TmFx1] = std::make_unique<FxPage> (app, 0, false);              // [fxframe]
        pages[PageId::TmFx2] = std::make_unique<FxPage> (app, 1, false);
        pages[PageId::TmFx3] = std::make_unique<FxPage> (app, 2, false);
        pages[PageId::FxFull1] = std::make_unique<FxPage> (app, 0, true);
        for (int s = 0; s < 3; ++s)                                                       // [midifx]
        {
            pages[s == 0 ? PageId::TmMfx1 : s == 1 ? PageId::TmMfx2 : PageId::TmMfx3] = std::make_unique<MidiFxPage> (app, s, false);
            pages[s == 0 ? PageId::MfxFull1 : s == 1 ? PageId::MfxFull2 : PageId::MfxFull3] = std::make_unique<MidiFxPage> (app, s, true);
        }
        pages[PageId::FxFull2] = std::make_unique<FxPage> (app, 1, true);
        pages[PageId::FxFull3] = std::make_unique<FxPage> (app, 2, true);
        fxtree::pushAll (app);                                                        // [fxframe] project's FX slots
        // [testerfix] the startup project's MIDI FX (ARP, HARMONIZER, QUANTIZER, STRUM, HUMANIZE, CHANCE, ... every
        // slot of every scene + MASTER KEY) into the engine. Only OPEN (tracksChanged) and the MIDI FX page pushed them, so
        // a resumed project's saved ARP stayed NONE in the engine until its row was touched (tester report 2026-12-21).
        mfxui::pushAll (app);
        pages[PageId::AtSetting] = std::make_unique<AtSettingPage> (app);             // [mod]
        pages[PageId::App] = std::make_unique<AppHostPage> (app);                     // [fxapps]
        pages[PageId::RenderAudio] = std::make_unique<RenderAudioPage> (app);         // [files]
        pages[PageId::TouchCalibration] = std::make_unique<TouchCalPage> (app);       // [system]
        pages[PageId::MixFx] = std::make_unique<MixFxPage> (app);                     // [mixout]
        pages[PageId::OutputSetting] = std::make_unique<OutputPage> (app);            // [mixout]
        pages[PageId::SamplingEdit] = std::make_unique<SamplingEditPage> (app);       // [sampling]
        pages[PageId::LiveSampling] = std::make_unique<LiveSamplingPage> (app);       // [sampling]
        padModes.liveSampling = [this] { show (currentId == PageId::LiveSampling ? PageId::Home : PageId::LiveSampling); };
        padModes.leaveLiveSampling = [this] { if (currentId != PageId::LiveSampling) return false; show (PageId::Home); return true; };
        pages[PageId::TrackPop] = std::make_unique<TrackPopPage> (app);               // [tracktypes]
        pages[PageId::TmMidiNote] = std::make_unique<MidiPage> (app, 0, false);
        pages[PageId::TmMidiCc1] = std::make_unique<MidiPage> (app, 1, false);
        pages[PageId::TmMidiCc2] = std::make_unique<MidiPage> (app, 2, false);
        pages[PageId::MidiCcFull1] = std::make_unique<MidiPage> (app, 1, true);
        pages[PageId::MidiCcFull2] = std::make_unique<MidiPage> (app, 2, true);
        pages[PageId::MidiNoteFull] = std::make_unique<MidiPage> (app, 0, true);      // [tidy2]
        for (int pg : { 3, 4 })                                                       // [midicc34] MIDI CC3 / CC4
        {
            pages[pg == 3 ? PageId::TmMidiCc3 : PageId::TmMidiCc4] = std::make_unique<MidiPage> (app, pg, false);
            pages[pg == 3 ? PageId::MidiCcFull3 : PageId::MidiCcFull4] = std::make_unique<MidiPage> (app, pg, true);
        }
        pages[PageId::StripUser1] = std::make_unique<StripUserPage> (app, 0);
        pages[PageId::StripUser2] = std::make_unique<StripUserPage> (app, 1);
        touchStrip.rehit = [this] (int i)                                            // [tracktypes] REPEAT
        {   // [stockgaps] stock 1.60 (emulator 2026-12-01): each repeat hits at the pad's pressure NOW, by the strike's
            // velocity law (pressure 120 -> 40 while repeating: the next hits -9.5 -> -36 dB; VELOCITY off: no change;
            // a held note without REPEAT: no change)
            const float v = app.panel.pad_on[i] ? (float) juce::jlimit (1, 127, padsense_velocity (app.panel.pad_value[i])) / 127.0f : padVel[i];
            padModes.padUp (i); padModes.padDown (i, v, padPage(), true);              // [quantfx3] REPEAT: its own grid
        };
        midiIn.onNote = [this] (const midi::InEvent& e) { padModes.midiIn (e); };      // [quantfx3] MIDI IN live quantize / REC
        touchStrip.tapUp = [this] (int i) { if (! padDown[i]) padModes.padUp (i); };   // [leanings] REPEAT tap hit ends
        pages[PageId::Arranger] = std::make_unique<ArrangerPage> (app, song);         // [song]
        pages[PageId::LfoFull] = std::make_unique<LfoFullPage> (app, *pages[PageId::TmLfo]);   // [song]
        pages[PageId::SetScale] = std::make_unique<SetScalePage> (app);                // [song]
        pages[PageId::SetSlice] = std::make_unique<SetSlicePage> (app);                // [song]
        pages[PageId::SceneManager] = std::make_unique<SceneManagerPage> (app);        // [song]
        // [merge] scene keys: the project side swaps the scene's tracks in (Sequencer::tick runs on the UI thread);
        // SAVE: the sequencer's step edits go into the tree first
        sequencer.onSceneChange = [this] (int sc) { if (app.projects != nullptr) app.projects->switchScene (sc); };
        // [scenecut] a queued scene change brings its changed samples and BPM at its hand-over frame (BPM: only when no
        // outside tempo source leads, as Main's onSceneTempo)
        sequencer.decorate = [this] (seq::PatternSnap& s) { if (app.projects != nullptr) app.projects->decorate (s, app.model.link_sync == 0); };
        sequencer.prepareScene =[this] (int sc) { return app.projects == nullptr || app.projects->prepareScene (sc); };   // [ondemand]
        // [songx] banks: a scene of banks B-D gets its nodes (blank scenes up to it, as SCENE MANAGER's ensureScene) and
        // tracks when first picked; a follow STOP stops like the STOP key
        sequencer.ensureScene = [this] (int sc)
        {
            if (app.project == nullptr || app.projects == nullptr || sc < 0 || sc >= banks::kScenes) return false;
            const int had = app.project->numScenes;
            sceneops::ensureScene (app.project->tree, sc);
            for (int s = had; s <= sc; ++s) { app.projects->reloadScene (s); sequencer.reloadScene (s); }
            return sc < app.project->numScenes;
        };
        sequencer.onFollowStop = [this] { setPlaying (false); };
        sequencer.onFollowScene = [this] (int sc) { if (app.projects != nullptr) app.projects->preloadHint (sc); };   // [integrate]
        // [lookahead] ON DEMAND look-ahead: the arrangement's next sections, a scene follow chain's next scenes
        song.getTempo = [this] { return app.engine.getTempo(); };
        song.transportRunning = [this] { return app.engine.isPlaying(); };
        song.onLookahead = [this] (const std::vector<std::pair<int, double>>& c, double m) { if (app.projects != nullptr) app.projects->setLookahead (0, c, m); };
        sequencer.onFollowAhead = [this] (const std::vector<std::pair<int, double>>& c, double m) { if (app.projects != nullptr) app.projects->setLookahead (1, c, m); };
        song.lookahead(); sequencer.followAhead();
        if (app.projects != nullptr) app.projects->beforeSave = [this] { sequencer.flushToTree(); song.flushToTree(); plugins->saveAll(); };   // [song] [plugintrack]
        app.systemApply = [this] { applySystem(); };                                  // [system]
        app.goStandby = [this] (const char* why) { goStandby (why); };
        quit.repaint = [this] { repaint(); };                                        // [pretest]
        monitor.begin (ft_now()); monitor.sensors.start();
        applySystem();
        idle.input (app.nowSec());
        current = pages[PageId::Home].get();
        current->enter();
        showSyncIcon();
        setOpaque (true);
        setSize (SCREEN_W, SCREEN_H);
        startTimer (5);
    }

    PageId shownPage() const { return currentId; }

    // [project] another project (or a track's sample) is in the engine now: HOME rebuilds its tiles from it
    // [merge] OPEN / CREATE NEW: every subsystem re-reads the new project (the old one is freed after this)
    void projectChanged()
    {
        padModes.projectChanged();                                       // [pads]
        if (app.project != nullptr) app.engine.setPatternQuantize (sys::patternQuantFromTree (app.project->tree));   // [system]
        sequencer.load (app.project);                                    // [sequencer] patterns, scene, swing, quantize
        song.load (app.project);                                         // [song] arrangement ([lookahead] sends its look-ahead)
        sequencer.followAhead();                                         // [lookahead]
        if (app.midi != nullptr) app.midi->loadProject (app.project);    // [midi] switches, channels, MIDI tracks
        app.engine.setXyMask (app.project != nullptr ? xyroute::read (app.project->tree).mask() : 0xffffu);   // [xyroute]
        tracksChanged (true);
    }

    // [merge] the current scene's tracks were re-read (BROWSE assign / UNLOAD, scene change) or a new project came:
    // engine masks, MIDI tracks, the TRACK MENU block and the HOME tiles follow; edited values live in the tree, so a
    // re-read keeps them. A new project also clears the tiles first.
    void tracksChanged (bool newProject = false)
    {
        if (newProject) lenPrimed = false;                               // a loaded project's bar group: not announced
        padModes.projectChanged();                                       // [pads] mutes of this scene
        tracks::pushMuteSolo (app);                                      // [trackmenu] (per scene)
        tracks::pushMaster (app);
        mixtree::pushAll (app, ! newProject);                            // [mixout] this scene's buses ([scenecut] a bus
                                                                         // effect of the same type keeps running)
        trackmix::pushOutputs (app);                                     // [testerfix] OUT ASSIGN / HP CUE (per scene)
        tracks::pushTrackTypes (app);
        if (! newProject && app.midi != nullptr) app.midi->loadProject (app.project);   // [midi] MIDI tracks of this scene
        if (app.tm.home != nullptr) tracks::refreshTrackMenu (app);
        fxtree::pushAll (app, ! newProject);                             // [fxframe] this scene's FX slots ([scenecut]
                                                                         // same-type effects keep running)
        mfxui::pushAll (app);                                            // [midifx] this scene's MIDI FX
        if (newProject) for (auto& t : app.model.track) { t.name[0] = 0; t.type = t.ts = t.loop = t.gate = 0; }
        const bool onHome = current == pages[PageId::Home].get();
        // [opt C9] refreshed in place (was: a new HomePage object): the constructor only ran reload(), and enter()
        // re-reads tiles + dock and resets the meter clock, so the sequence below leaves the same state
        auto* home = static_cast<HomePage*> (pages[PageId::Home].get());
        if (onHome) current->leave();
        home->reload();
        if (onHome) current->enter();
        repaint();
    }

    void show (PageId id)
    {
        auto it = pages.find (id);
        if (it == pages.end() || it->second == nullptr || it->second.get() == current) return;   // not built yet / shown
        auto* next = it->second.get();
        skin_header_xy_lit = id == PageId::Xy || (id == PageId::ModFull && app.modFrom == PageId::Xy) ? 1 : 0;                 // [modmatrix] the XY header icon lit on its page
        clearPress();                                                     // [touch2] a held button belongs to its page
        if (under != nullptr)                                             // [tidy2] the BPM/QUANTIZE popup over LIVE SAMPLING
        {                                                                 // closes back onto the page it covered
            static_cast<BpmQuantizePage*> (current)->overlay = false;
            current->leave(); current = under; currentId = underId; under = nullptr;
            if (id == PageId::Home || id == currentId) { logLine (current->title()); repaint(); return; }
            if (next == current) return;
        }
        if (id == PageId::Mixer) static_cast<MixerPage*> (next)->enteredFrom (currentId);   // [uitweaks] BACK's origin
        current->leave();
        current = next;
        currentId = id;
        walker.hide();                                                    // [bigknob] our frame: shown again on a turn
        current->enter();
        fxanim::driver().pageShown();                                     // [fxanim] wait for the block to be drawn
        logLine (current->title());
        repaint();
    }

    // the sync source changed (status-bar icon)
    void showSyncIcon()
    {
        const auto src = app.settings.sync;
        app.model.sync_icon = src == SyncSource::ProDjLink ? 2 : src == SyncSource::DinMidi || src == SyncSource::UsbMidi ? 1
                            : src == SyncSource::AbletonLink ? 3 : 0;
        repaint (juce::Rectangle<int> (735, 0, 65, 26));
        current->syncIconChanged();
    }

    // [gpu] GPU GRAPHICS: draw through GpuView instead of an X window (Main.cpp decides); false = not usable
    bool startGpu (int fb, const juce::String& stub = {})
    {
        gpu = std::make_unique<GpuView>();
        if (! gpu->start (fb, renderer, [this] (juce::Graphics& g) { paintContent (g); }, stub))   // [theme] the shader themes
        {
            logLine ("gpu: not used: " + gpu->why);
            gpu.reset();
            return false;
        }
        logLine ("gpu: drawing on the GPU (fb" + juce::String (fb) + "), no X window");
        return true;
    }
    bool onGpu() const { return gpu != nullptr; }
    // [gpu] every repaint of the Shell and its pages comes here (pages via app.repaint): with the GPU there is no
    // window, so JUCE paints nothing and our own damage list is used
    void repaint() { countRepaint ({ 0, 0, 800, 480 }); if (gpu) gpu->damageAll(); else juce::Component::repaint(); }
    void repaint (juce::Rectangle<int> r) { countRepaint (r); if (gpu) gpu->damage (r); else juce::Component::repaint (r); }
    // [unitfix] who asks for repaints: requests per rectangle since the last alive line (top 6 logged), so a unit log
    // says what keeps a page repainting (HOME repainted 20-27 times a second on the unit)
    struct RepaintSrc { juce::Rectangle<int> r; int n = 0; };
    RepaintSrc repSrc[24]; int repOther = 0;
    void countRepaint (juce::Rectangle<int> r)
    {
        for (auto& e : repSrc) { if (e.n > 0 && e.r == r) { ++e.n; return; } }
        for (auto& e : repSrc) { if (e.n == 0) { e.r = r; e.n = 1; return; } }
        ++repOther;
    }
    juce::String takeRepaintLog()
    {
        juce::String sTop ("repaints by rect (x,y,w,h):");
        for (int k = 0; k < 6; ++k)
        {
            RepaintSrc* best = nullptr;
            for (auto& e : repSrc) if (e.n > 0 && (best == nullptr || e.n > best->n)) best = &e;
            if (best == nullptr) break;
            sTop << " " << best->n << "x(" << best->r.getX() << "," << best->r.getY() << "," << best->r.getWidth() << "," << best->r.getHeight() << ")";
            best->n = -best->n;                                              // taken
        }
        int rest = repOther;
        for (auto& e : repSrc) { if (e.n > 0) rest += e.n; e.n = 0; }
        repOther = 0;
        return sTop + (rest ? " + " + juce::String (rest) + " other" : juce::String());
    }

    static juce::Rectangle<int> lenArea() { return { 150, 218, 500, 44 }; }        // [uipolish] the centre readout box (max)
    static juce::Rectangle<int> hintArea() { return { 160, 0, 240, 26 }; }          // [lfosend] status-bar hint (was the readout's place)
    juce::Typeface::Ptr shellFont;
    bool lenShown() const                                                          // [uipolish] not over popups / calibration
    {
        return currentId != PageId::TouchCalibration && ! pageVeiled() && ! quit.shown() && usbPop.kind == POP_NONE && motionPop.kind == POP_NONE;
    }
    bool lenBackUp = false;                                                        // [lengthfix] BACK down left LENGTH
    // [uipolish] (the status-bar room rules for the readout went with it to the centre box)

    // [theme] JUCE drawing (X window, Mac sweep): the finished area is recoloured once, here. GPU mode paints through
    // GpuView (paintContent) and the theme is applied in the shader copy instead (src/gles.c). STOCK: no extra step.
    juce::Image themeBuf;
    void paint (juce::Graphics& g) override
    {
        if (theme_get() == THEME_STOCK || renderer.gpuMode()) { paintContent (g); return; }
        const auto clipR = g.getClipBounds().getIntersection (getLocalBounds());
        if (clipR.isEmpty()) return;
        if (themeBuf.getWidth() != getWidth() || themeBuf.getHeight() != getHeight())
            themeBuf = juce::Image (juce::Image::ARGB, getWidth(), getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics lg (themeBuf);
            lg.reduceClipRegion (clipR);
            lg.fillAll (juce::Colours::black);
            paintContent (lg);
        }
        {
            juce::Image::BitmapData bd (themeBuf, clipR.getX(), clipR.getY(), clipR.getWidth(), clipR.getHeight(), juce::Image::BitmapData::readWrite);
            std::vector<uint32_t> row ((size_t) clipR.getWidth());
            for (int y = 0; y < clipR.getHeight(); ++y)
            {
                auto* lp = reinterpret_cast<juce::PixelARGB*> (bd.getLinePointer (y));
                for (int x = 0; x < clipR.getWidth(); ++x) row[(size_t) x] = lp[x].getInARGBMaskOrder();
                theme_map_row (row.data(), clipR.getWidth());
                for (int x = 0; x < clipR.getWidth(); ++x)
                {
                    const uint32_t v = row[(size_t) x];
                    lp[x].setARGB (255, (juce::uint8) (v >> 16), (juce::uint8) (v >> 8), (juce::uint8) v);
                }
            }
        }
        g.drawImageAt (themeBuf, 0, 0);
    }
    void paintContent (juce::Graphics& g)
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        ft_page_name ((int) currentId, current->title()); ft_paint_begin ((int) currentId);   // [pretest] frame timing
        if (under != nullptr) under->paint (renderer, g);                // [tidy2] popup over the page it keeps alive
        current->paint (renderer, g);
        if (press.on && press.kind == Page::TouchTarget::Button && press.page == current)   // [touch2] stock: lit while held, also slid off
        {   // stock's pressed look: the button under a white veil (alpha measured on stock: GRID SNAP 0.146)
            juce::RectangleList<int> lit (press.rect);
            if (! press.hole.isEmpty()) lit.subtract (press.hole);
            renderer.fill (g, lit, juce::Colours::white.withAlpha (press.lit));      // [gpu] via the renderer
        }
        if (walker.shown && g.getClipBounds().intersects (focusArea()))          // [bigknob] our focus frame (2 px white)
        {
            const auto b = walker.drawn;
            juce::RectangleList<int> fr ({ b.x, b.y, b.w, b.h });
            fr.subtract (juce::Rectangle<int> (b.x + 2, b.y + 2, b.w - 4, b.h - 4));
            renderer.fill (g, fr, juce::Colours::white);
        }
        if (app.settings.cpuMeter && currentId != PageId::TouchCalibration)   // [pads] header CPU meter ([uipolish] not on
        {                                                                        // the white calibration screen)
            cpuMeter.paint (renderer, g);
            if (pageVeiled() && g.getClipBounds().intersects (CpuMeter::area()))   // [uipolish] the page's popup veil
                renderer.fill (g, CpuMeter::area(), juce::Colour (0x99000000u));  // covers the status bar too (stock)
        }
        if (showsKey() && g.getClipBounds().intersects (keyArea()))                   // [integrate] KEY status item
            renderer.run (g, [this] (emit_fn e, void* c) { keystatus_walk (app.model.key_code, app.model.key_name, e, c); });
        if (sendHintText.isNotEmpty() && g.getClipBounds().intersects (hintArea()))   // [lfosend] the hint in the status bar
        {   // over a black box: on long-title pages (LFO full page, AT SETTING) it covers the title's tail for the 3 s
            renderer.fill (g, juce::RectangleList<int> (juce::Rectangle<int> (160, 2, 220, 22)), juce::Colour (0xff080c08));   // the status bar colour (emulator)
            renderer.run (g, [this] (emit_fn e, void* c)
            {
                draw_op_t o {};
                o.kind = OP_TEXT; o.text = sendHintText.toRawUTF8(); o.x = 162; o.y = 21; o.w = 215; o.h = 17; o.clip_y = 6;
                o.size = 13; o.xscale = 85; o.align = 2; o.argb = 0xffe8a23au;      // the readout's font, amber (a warning)
                e (c, &o);
            });
        }
        // [uipolish] user 2026-12-07: the LENGTH / loop / BARS readout moved from the status bar to the middle of the
        // screen, a persistent semi-transparent box over the page while a mode shows it (LENGTH, TRACK LENGTH, the bar
        // group of a long pattern); not over popups / the calibration screen. Full form everywhere (room no longer
        // depends on the breadcrumb).
        if (const float k = lenShown() ? lenAlpha() : 0.0f; k > 0.0f && lenText.isNotEmpty() && g.getClipBounds().intersects (lenArea()))
        {
            const juce::String& ro = lenText;
            auto fade = [k] (juce::uint32 argb) { return (argb & 0x00ffffffu) | (juce::uint32) juce::roundToInt ((float) (argb >> 24) * k) << 24; };
            // the value large and bright, the key hint after a double space small and grey (one centred group)
            const int split = ro.indexOf ("  ");
            const juce::String main = split > 0 ? ro.substring (0, split) : ro, hint = split > 0 ? ro.substring (split).trim() : juce::String();
            auto widthOf = [this] (const juce::String& t, float size)
            {
                const juce::Font f (juce::FontOptions (shellFont).withPointHeight (size).withHorizontalScale (0.9f).withFeatureDisabled ("kern"));
                return juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, t));
            };
            const int mw = widthOf (main, 19.0f), hw = hint.isEmpty() ? 0 : widthOf (hint, 14.0f), gap = hint.isEmpty() ? 0 : 16;
            const int w = juce::jlimit (140, lenArea().getWidth(), mw + gap + hw + 56), h = 44;
            const juce::Rectangle<int> box (400 - w / 2, 240 - h / 2, w, h);
            renderer.fill (g, box, juce::Colour (fade (0xd0000000u)));                             // ~82 % black veil
            juce::RectangleList<int> edge (box);
            edge.subtract (box.reduced (1));
            renderer.fill (g, edge, juce::Colour (fade (0x55ced3deu)));                            // 1 px hairline
            const int x0 = box.getCentreX() - (mw + gap + hw) / 2;
            renderer.run (g, [&] (emit_fn e, void* c)
            {
                draw_op_t o {};
                o.kind = OP_TEXT; o.text = main.toRawUTF8(); o.x = x0; o.y = box.getCentreY() + 7; o.w = mw + 4; o.h = 22;
                o.size = 19; o.xscale = 90; o.align = 0; o.argb = fade (0xffeef1f4u);
                e (c, &o);
                if (hint.isNotEmpty())
                {
                    o.text = hint.toRawUTF8(); o.x = x0 + mw + gap; o.y = box.getCentreY() + 5; o.w = hw + 4; o.h = 16;
                    o.size = 14; o.argb = fade (0xff8a949cu);
                    e (c, &o);
                }
            });
        }
        quit.paint (renderer, g);                                                     // [pretest] quit popup
        if (usbPop.kind != POP_NONE) renderer.run (g, [this] (emit_fn e, void* c) { popup_walk (&usbPop, e, c); });   // [powerdown]
        if (motionPop.kind != POP_NONE) renderer.run (g, [this] (emit_fn e, void* c) { popup_walk (&motionPop, e, c); });   // [motionrec]
        ++paints;
        paintMs += juce::Time::getMillisecondCounterHiRes() - t0;
        ft_paint_end();                                                               // [pretest] (present starts)
    }

    // [touch2] stock button feel (docs/TOUCH_AUDIT.md G1, UTILITY > TOUCH BUTTON RESPONSE): a Button target lights
    // while the finger is on it and acts on the lift inside it (ON RELEASE, stock) or on the down (ON TOUCH); sliding off
    // cancels (stock, emulator: the gear stays lit while the finger is off it, a lift outside does nothing). List targets: a lift without moving = a tap, a vertical drag scrolls. Everything else acts on the down as
    // before (tiles, handles, graphs, TAP, NUDGE). Only the page that took the down gets the rest of the gesture.
    void mouseDown (const juce::MouseEvent& e) override { pointerDown (e.x, e.y); }        // [system] X (emulator)
    void mouseDrag (const juce::MouseEvent& e) override { pointerDrag (e.x, e.y); }
    void mouseUp (const juce::MouseEvent& e) override { pointerUp (e.x, e.y); }
    // [system] one touch path for X pointer events and the unit's raw touch panel (TouchCal.h)
    void pointerDown (int ex, int ey)
    {
        struct { int x, y; } e { ex, ey };
        logLine ("touch " + juce::String (e.x) + "," + juce::String (e.y));
        if (quit.isOpen()) { if (quit.touch (e.x, e.y) == 2) { writeResume ("discarded", "quit without saving"); pretest::Quit::quitApp(); } return; }   // [pretest] modal ([powerdown] fallback copy)
        if (motionPop.kind != POP_NONE)                                                // [motionrec] CLEAR MOTION? CANCEL / OK
        {
            char key[64] = {};
            if (popup_hit (&motionPop, e.x, e.y, key, sizeof key))
            {
                if (juce::String (key) == "bt_2_p0001_genbtn" && app.seq != nullptr)
                {
                    if (motionPopAll ? app.seq->clearMotionTrack (motionPopT) > 0 : app.seq->clearMotionLane (motionPopT, motionPopDest)) logLine ("MOTION: cleared from the dock");
                    motionPop.kind = POP_NONE; repaint();
                }
                else if (juce::String (key) == "bt_1_p0001_genbtn") { motionPop.kind = POP_NONE; repaint(); }
            }
            return;
        }
        if (app.held ("shift") && e.y >= 391 && app.seq != nullptr && ! current->popupOpen())   // [motionrec] SHIFT + tap a dock cell
        {
            int mt = -1, md = 0;
            const int cell = tracks::dockCellAt (e.x);
            if (cell >= 0 && current->motionCell (cell, mt, md) && app.seq->motionState (mt, md) != 0) { openMotionClear (mt, md, false); return; }
        }
        if (! app.held ("shift") && app.seq != nullptr && ! current->popupOpen() && currentId != PageId::Motion)   // [mixermotion] tap an M
        {
            int mt = -1, md = 0;
            if (const int cell = tracks::motionDockMark (e.x, e.y); cell >= 0 && app.seq->heldStep() < 0   // a held step: lock-mode taps
                && current->motionCell (cell, mt, md) && app.seq->motionState (mt, md) != 0) { openMotion (mt, md); return; }
            if (current->motionMarkAt (e.x, e.y, mt, md) && (md == 0 ? app.seq->motionTrackHasLanes (mt) : app.seq->motionState (mt, md) != 0))
            { openMotion (mt, md); return; }
        }
        if (usbPop.kind != POP_NONE)                                                   // [powerdown] USB STOP message: OK
        {
            char key[96];
            if (popup_hit (&usbPop, e.x, e.y, key, sizeof key) && ! std::strcmp (key, "bt_1_p0001_genbtn")) { usbPop.kind = POP_NONE; repaint(); logLine ("USB STOP: message closed"); }
            return;
        }
        userInput();                                                                   // [system] screen saver / standby
        focusTouch (e.x, e.y);                                                         // [bigknob] touch moves our focus
        focusDirty = true;
        touchOwner = nullptr;                    // [touch] only a page that took this down gets its drags / up
        clearPress();
        Page* const p = current;
        Page::TouchTarget tt;
        juce::Rectangle<int> zone;                                   // [uitweaks] where the lift counts (a header item's zone)
        headerAction = p->modal() ? 0 : headerHit (e.x, e.y, tt, true, zone);   // [touch2] the shell's own header buttons ([system] not under a modal popup)
        if (headerAction == 0) tt = p->touchTarget (e.x, e.y);
        if (headerAction == 0 && tt.kind == Page::TouchTarget::Down && ! p->modal())   // [uitweaks] then the grown zones
            headerAction = headerHit (e.x, e.y, tt, false, zone);
        if (tt.kind == Page::TouchTarget::Down)
        {
            if (p->touch (e.x, e.y)) { if (current == p) touchOwner = p; return; }   // [touch] a page switch drops the drags
            return;
        }
        press = { true, tt.kind, p, e.x, e.y, e.y, tt.rect, tt.lit, tt.hole, true, false, zone.isEmpty() ? tt.rect : zone };   // [uitweaks] zone
        if (tt.kind == Page::TouchTarget::List) return;
        repaint (tt.rect);
        if (app.settings.touchOnRelease) return;
        // ON TOUCH: act now; stay lit while held if the page is still shown
        fireButton();
        if (current != p) clearPress();
    }

    // [mod] AMP D/S node drag; [touch] drags / up go only to the page that took the down, and only while it is shown
    // (stock: the button that took the press gets its drags); up always reaches it so held states end (NUDGE)
    void pointerDrag (int ex, int ey)
    {
        struct { int x, y; } e { ex, ey };
        if (press.on)                                                              // [touch2]
        {
            if (press.page != current) { clearPress(); return; }
            if (press.kind == Page::TouchTarget::List)
            {
                if (! press.scrolling && std::abs (e.y - press.y0) >= kScrollSlop) { press.scrolling = true; press.lastY = press.y0; }
                if (press.scrolling && e.y != press.lastY) { current->listScroll (e.y - press.lastY); press.lastY = e.y; }
                return;
            }
            press.inside = press.zone.contains (e.x, e.y);              // (stock stays lit; the lift decides) [uitweaks] zone
            return;
        }
        if (touchOwner != nullptr && touchOwner == current) current->touchDrag (e.x, e.y);
    }
    // [pads] touch released: NUDGE is held only while touched (stock NudgeLBtnUp / NudgeRBtnUp); [mod] drags end
    void pointerUp (int ex, int ey)
    {
        struct { int x, y; } e { ex, ey };
        if (press.on)                                                              // [touch2]
        {
            const auto pr = press;
            clearPress();
            if (pr.page != current) return;                                        // the page changed meanwhile
            if (pr.kind == Page::TouchTarget::List) { if (! pr.scrolling) current->touch (pr.x0, pr.y0); return; }
            if (! app.settings.touchOnRelease || ! pr.zone.contains (e.x, e.y)) return;   // ON TOUCH acted already [uitweaks] zone
            press = pr;
            fireButton();
            clearPress();
            return;
        }
        if (touchOwner != nullptr) touchOwner->touchUp();
        touchOwner = nullptr;
    }

    // ---- [bigknob] the selector focus walk (Focus.h, docs/SELECTOR_AUDIT.md) --------------------------------------
    focus::Walker walker;
    bool selSwallow = false;                     // the push down went to the walk: its up too
    bool focusDirty = false;                     // a button / touch since the last poll: re-check our frame (cheap: only while shown)
    int focusPoll = 0;
    juce::Rectangle<int> focusArea() const { return { walker.drawn.x, walker.drawn.y, walker.drawn.w, walker.drawn.h }; }
    bool walkList (focus::List& l)
    {
        if (current == nullptr || under != nullptr || quit.isOpen() || ! current->focusList (l)) return false;
        return l.n > 0 && (l.shiftWalks || ! app.held ("shift"));
    }
    bool selectorTurn (int d)
    {
        focus::List l;
        if (! walkList (l)) return false;
        const auto old = focusArea(); const bool was = walker.shown;
        const int id = walker.turn ((int) currentId, l, d);
        if (l.pageDraws) { if (id != l.cur && id >= 0) current->focusMoved (id); return true; }
        if (was) repaint (old.expanded (1));
        repaint (focusArea().expanded (1));
        return true;
    }
    bool selectorPush (bool down)
    {
        if (! down) { const bool s = selSwallow; selSwallow = false; return s; }
        focus::List l;
        if (! walkList (l)) return false;
        selSwallow = true;
        const int i = walker.pushIndex ((int) currentId, l);
        if (i < 0) { if (! l.pageDraws) selectorTurn (l.reversed ? -1 : 1); return true; }   // none shown: show it (no move)
        const auto it = l.item[i];
        if (current->focusPush (it.id)) { focusResync(); return true; }
        const int cx = it.r.x + it.r.w / 2, cy = it.r.y + it.r.h / 2;               // = a tap at the item's centre
        logLine ("selector push = tap " + juce::String (cx) + "," + juce::String (cy));
        pointerDown (cx, cy); pointerUp (cx, cy);
        focusResync();
        return true;
    }
    void focusTouch (int x, int y)
    {
        focus::List l;
        if (current == nullptr || ! current->focusList (l)) return;
        const auto old = focusArea();
        if (walker.touch ((int) currentId, l, x, y)) { repaint (old.expanded (1)); repaint (focusArea().expanded (1)); }
    }
    // after an action the page may show other items (a tab, a dock): keep the frame on its item or hide it
    void focusResync()
    {
        if (! walker.shown) return;
        focus::List l;
        const auto old = focusArea();
        const int i = current->focusList (l) && ! l.pageDraws ? l.indexOf (walker.of ((int) currentId)) : -1;
        if (i < 0) walker.hide(); else walker.drawn = l.item[i].r;
        if (! walker.shown || focusArea() != old) { repaint (old.expanded (1)); if (walker.shown) repaint (focusArea().expanded (1)); }
    }

private:
    JuceRenderer renderer;
    AppContext& app;
    Sequencer sequencer;                                                             // [sequencer]
    MidiInControl midiIn;                                                            // [midiincc] MIDI IN CC / bank select
    SongPlayer song { sequencer };                                                   // [song]
    std::map<PageId, std::unique_ptr<Page>> pages;
    std::unique_ptr<PluginRack> plugins;                                            // [plugintrack] (destroyed before the pages)
    Page* current = nullptr;
    PageId currentId = PageId::Home;
    PadModes padModes { app, sequencer };                                           // [pads] TRACK/MUTE/SLICE/SCALE
    CpuMeter cpuMeter;                                                              // [pads]
    // [lfosend] SEND AMOUNT modulation that cannot be heard (mix/SendHint.h): shown ~3 s in the status bar, logged
    sendhint::Monitor sendHints;
    juce::String sendHintText;
    double sendHintUntil = 0.0;
    void sendHintTick()
    {
        const double now = app.nowSec();
        // not while a project loads (its popup) nor on the PROJECT pages: the hint waits until HOME shows
        const bool loading = (app.projects != nullptr && app.projects->busy()) || currentId == PageId::Project
                             || currentId == PageId::ProjectOpen || currentId == PageId::ProjectName;
        if (const auto m = loading ? juce::String() : sendHints.poll (app); m.isNotEmpty())
        {
            sendHintText = m; sendHintUntil = now + 3.0;
            logLine ("SEND AMOUNT modulation, track " + juce::String (sendHints.track + 1) + ": NOT AUDIBLE - " + m);
            { repaint (lenArea()); repaint (hintArea()); }
        }
        else if (sendHintText.isNotEmpty() && now >= sendHintUntil) { sendHintText = {}; { repaint (lenArea()); repaint (hintArea()); } }
    }
    // [uipolish] the centre readout (user 2026-12-07: "keep it up for 2 seconds max"): it appears when its text changes
    // (LENGTH / TRACK LENGTH entered, BAR presses, a new length, the bar group of a long pattern), stays 2 s after the
    // last change, then fades out over 0.3 s; any change brings it back at once. Checked every tick (cheap string).
    juce::String lenText;
    double lenUntil = -10.0;
    static constexpr double kLenHold = 2.0, kLenFade = 0.3;
    float lenAlpha() const
    {
        const double t = app.nowSec() - lenUntil;
        return t <= 0.0 ? 1.0f : t >= kLenFade ? 0.0f : (float) (1.0 - t / kLenFade);
    }
    juce::String lenLast;                                       // the readout as the sequencer gives it now ("" = none)
    bool lenPrimed = false;                                     // user 2026-12-08: no "BAR 1-4/8" at start-up / project load
    void lenTick()
    {
        const auto ro = lenShown() ? sequencer.lengthReadout (false) : juce::String();
        const double now = app.nowSec();
        if (! lenPrimed) { lenPrimed = true; lenLast = ro; return; }   // the first readout is taken silently
        if (ro != lenLast)
        {
            lenLast = ro;
            if (ro.isNotEmpty()) { lenText = ro; lenUntil = now + kLenHold; }
            else lenUntil = juce::jmin (lenUntil, now);         // the mode ended: fade out from here
            repaint (lenArea());
        }
        else if (lenText.isNotEmpty() && now > lenUntil)
        {
            if (now - lenUntil < kLenFade + 0.05) repaint (lenArea());   // fading
            else { lenText = {}; repaint (lenArea()); }
        }
    }
    // [integrate] MASTER KEY status item (user 2026-11-26): every page with the stock status bar, left of the CPU meter;
    // not over popups (BPM/QUANTIZE, modal ones: their page is dimmed), TOUCH PANEL CALIBRATION or an opened app
    PageId keyBack = PageId::Home;
    juce::String keyShown { "?" };
    static juce::Rectangle<int> keyArea() { return { 399, 4, 96, 20 }; }
    // [uipolish] the shown page has a popup / veil over it (the CPU meter is drawn after the page: dim it the same way)
    bool pageVeiled() const
    {
        return currentId == PageId::BpmQuantize || currentId == PageId::TrackPop || currentId == PageId::MasterKey || currentId == PageId::LengthPop
            || (current != nullptr && current->popupOpen());
    }
    bool showsKey() const
    {
        return false                                                                        // [bpmkey] KEY lives in BPM/QUANTIZE now (user 2026-12-14)
            && feat::on (feat::MasterKey)                                                   // [package]
            && currentId != PageId::TouchCalibration && currentId != PageId::BpmQuantize   // [uipolish] apps show it too   // popup over a
            && currentId != PageId::TrackPop && current != nullptr && ! current->popupOpen();                                                             // dimmed page
    }
    // the popup leaves the page (leave / enter): not where leaving cancels work - SAMPLING/EDIT (a recording), LIVE
    // SAMPLING (finalises a take), BROWSE (stops the preview)
    bool keyTapOk() const
    {
        return currentId != PageId::SamplingEdit && currentId != PageId::LiveSampling && currentId != PageId::Browse;
    }
    // [djkey] KEY SOURCE = PRO DJ LINK: the master player's key -> the project's MASTER KEY (UI thread; once per change)
    int djKeySeen = 0;
    DjLinkKeyFinder* djKeyFor = nullptr;
    void djKeyTick()
    {
        auto* f = app.djKey;
        if (f != djKeyFor) { djKeyFor = f; djKeySeen = 0; }              // a new finder counts from 0 again (LINK off / on)
        if (f == nullptr || app.project == nullptr) return;
        f->masterPick.store (app.settings.masterPlayer);
        const int s = f->seq.load();
        if (s == djKeySeen) return;
        djKeySeen = s;
        const mkey::Key k { f->keyRoot.load(), f->keyMinor.load() };
        if (! k.on()) return;
        const auto cur = mkey::read (app.project->tree);
        if (cur.on() && cur.root == k.root && cur.minor == k.minor) return;
        const int n = mkey::set (app.project->tree, k);
        mkey::show (app.model, k);
        app.engine.midiFx().setKey (k.root, k.minor);
        char code[8]; mkey::camelotCode (k, code, sizeof code);
        logLine (juce::String ("master key ") + juce::String (code) + " " + mkey::standardName (k) + " from PRO DJ LINK player " + juce::String (f->fromPlayer.load())
                 + " (" + juce::String (n) + " track values)");
        repaint (juce::Rectangle<int> (0, 0, SCREEN_W, SCREEN_H));
    }
    void keyTick()
    {
        const auto k = app.project != nullptr ? mkey::read (app.project->tree) : mkey::Key {};
        char code[8]; mkey::camelotCode (k, code, sizeof code);
        const juce::String now = k.on() ? juce::String (code) : juce::String();
        if (now == keyShown) return;
        keyShown = now;
        mkey::show (app.model, k);
        repaint (keyArea());
    }
    PageId lenBack = PageId::Home;                                  // [lenpop]
    void openLength()
    {
        auto it = pages.find (PageId::LengthPop);
        if (it == pages.end() || currentId == PageId::LengthPop || app.seq == nullptr) return;
        static_cast<LengthPopPage*> (it->second.get())->under = current;
        lenBack = currentId;
        show (PageId::LengthPop);
    }
    void openKey()
    {
        auto it = pages.find (PageId::MasterKey);
        if (it == pages.end() || currentId == PageId::MasterKey || ! feat::on (feat::MasterKey)) return;   // [package]
        static_cast<MasterKeyPage*> (it->second.get())->under = current;
        keyBack = currentId;
        show (PageId::MasterKey);
    }
    bool showsHomeHeader (PageId id) const
    {
        return (id == PageId::ModFull && app.modFrom == PageId::Xy)              // [modmatrix] HOME > XY > MOD: PROJECT etc.
            || id == PageId::Home || id == PageId::Utility || id == PageId::Mixer || id == PageId::TrackSetting
            || id == PageId::AtSetting                                               // [mod]
            || id == PageId::StripUser1 || id == PageId::StripUser2                 // [tracktypes]
            || id == PageId::Arranger || id == PageId::SceneManager                  // [song]
            || id == PageId::OutputSetting || id == PageId::MixFx                    // user 2026-12-11: PROJECT dead on OUTPUT SETTING
            || id == PageId::Xy;                                                     // [modmatrix]
    }
    panel_state_t prev {};
    bool padDown[16] {};
    mod::AtUi atUi;                                                                // [mod]
    strip::TouchStrip touchStrip;                                                  // [tracktypes]
    float padVel[16] {};                                                           // [tracktypes] REPEAT re-hits
    size_t lastPeers = 0;
    int paints = 0, ticks = 0;
    int lastRingSpares = 0, lastRingOuts = 0;                                    // [locks] RING log
    double paintMs = 0;

    void timerCallback() override
    {
        if (app.havePanel) pollPanel();
        monitor.tick (ft_now());                                                     // [pretest] 5 s frame / temp line
        tickSystem();                                                                // [system]
        updateSync();
        if (app.engine.isPlaying() != (app.model.playing != 0) && ! app.engine.isCountingIn()) showTransport (app.engine.isPlaying());   // [system] count in   // started/stopped from outside
        sequencer.tick (app.nowSec(), app.havePanel);                                // [sequencer] steps, lamps, position
        padModes.tick (app.nowSec(), app.havePanel);                                 // [pads] pad lamps, mute display
        if (cpuMeter.tick (app.engine, app.nowSec()) && app.settings.cpuMeter) repaint (CpuMeter::area());   // [pads]
        if (app.midi != nullptr) updateMidiIcons (app.nowSec());                    // [midiicons]
        if (ticks % 20 == 0) keyTick();
        if (ticks % 5 == 0) djKeyTick();                                             // [djkey]                                              // [integrate] KEY status item
        if (ticks % 40 == 7) sendHintTick();                                         // [lfosend] every 200 ms
        if (ticks % 6 == 3) lenTick();                                               // [uipolish] ~33 checks a second
        midiIn.tick (app, &sequencer, currentId == PageId::SamplingEdit || currentId == PageId::LiveSampling || (app.samplingBusy && app.samplingBusy()),   // [midiincc]
                     [this] (uint32_t mask) { if ((mask >> (app.model.selected & 15) & 1u) || currentId == PageId::Home || currentId == PageId::Mixer) current->midiEdited(); });
        current->tick();
        plugins->tick();                                                             // [plugintrack] scans, timers, callbacks
        tracks::runPluginPending (app);                                              // [plugintype] a SELECT PLUGIN pick
        fxanim::driver().tick (app, std::strncmp (current->title(), "TRACK MENU", 10) == 0, cpuMeter.loadPct(),   // [fxanim]
                               [this] (juce::Rectangle<int> r) { repaint (r); });
        if ((ticks & 3) == 0 && app.tm.home != nullptr && std::strncmp (current->title(), "TRACK MENU", 10) == 0
            && tracks::refreshStrip (app))                                           // [seqmarks] stock re-reads the strip's
            repaint (juce::Rectangle<int> (28, 338, 744, 30));
        if (under != nullptr) under->tick();                                         // [tidy2] the take keeps running
        app.engine.fxHost().collect();                                               // [fxframe] free retired FX
        if (const int sb = app.engine.fxHost().sparesBuilt; sb != lastRingSpares) { lastRingSpares = sb; logLine ("FX: RING spare units built " + juce::String (sb)); }   // [locks]
        if (ticks % 400 == 0) if (const int ro = app.engine.fxHost().ringOutCount(); ro != lastRingOuts) { lastRingOuts = ro; logLine ("FX: RING hand-overs " + juce::String (ro)); }
        app.engine.bus().collect();                                                  // [mixout]
        mixtree::tick (app);                                                         // [mixout] analog filter controls
        panelprobe::tick (app.nowSec());                                             // [dsfprobe]
        {   // [metertheme] meters: Ableton blue while following Link, EMBERLINE ember while sending; both = ember bar +
            // blue peak marker
            const bool following = app.engine.isLinkFollowing(), ember = app.engine.emberlineSending();
            const int body = ember ? 2 : following ? 1 : 0, peak = following ? 1 : body;
            if (body != g_meter_body || peak != g_meter_peak) { meter_theme_set (body, peak); repaint(); }
        }
        if (app.ableton != nullptr && ticks % 50 == 0)
        {
            const auto np = app.ableton->peers();
            if (np != lastPeers)
            {
                lastPeers = np;
                logLine ("Ableton Link: " + juce::String ((int) np) + " peer(s)" + (np > 0 ? ", following the session's tempo" : ""));
                app.engine.setLinkFollow (np > 0);                                 // [linkfollow] Live leads
                app.model.bpm_dim = (np > 0 || app.model.link_sync != 0) ? 1 : 0;  // greyed like stock's outside tempo
                repaint (bpmArea());
            }
        }
        else if (app.ableton == nullptr && app.engine.isLinkFollowing())
        {   // SYNC SOURCE moved away from Ableton Link mid-session: the BPM is ours again (not greyed)
            app.engine.setLinkFollow (false); lastPeers = 0;
            app.model.bpm_dim = app.model.link_sync != 0 ? 1 : 0;
            repaint (bpmArea());
        }
        if (gpu) gpuTick();                                                          // [gpu]
        if (++ticks % 2000 == 0)
            logLine ("alive: paints " + juce::String (paints) + " avg paint ms " + juce::String (paintMs / juce::jmax (1, paints), 2)
                     + " audio blocks " + juce::String ((juce::int64) (app.haveAudio ? audio_blocks() : 0))
                     + " xruns " + juce::String ((juce::int64) (app.haveAudio ? audio_xruns() : 0))
                     + " capture xruns " + juce::String ((juce::int64) audio_capture_xruns()) + " glitches " + juce::String ((juce::int64) audio_capture_glitches())   // [sampling]
                     + " " + cpuMeter.takeLog()                                                         // [pads]
                     + " reopens " + juce::String ((juce::int64) (audio_reopens (0) + audio_reopens (1) + audio_reopens (2) + audio_reopens (3))));   // [pretest]
        if (ticks % 2000 == 0)                                                       // [unitfix] panel / strip readers,
        {                                                                            // audio profile, repaint sources
            char pl[1024];                                                 // [unitfix3] + top tracks, [multicore] + cores
            if (app.havePanel) { panel_stats_line (pl, (int) sizeof pl); logLine (pl); }
            if (app.haveAudio) { audio_stats_line (pl, (int) sizeof pl); logLine (pl); }
            if (app.haveAudio)                                                         // [opt] which tracks ran their chain
            {
                const uint32_t m = app.engine.takeChainMask();
                juce::String s;
                for (int t = 0; t < 16; ++t) if (m >> t & 1u) s << " " << (t + 1);
                logLine ("audio: tracks running their FX since the last line:" + (s.isEmpty() ? juce::String (" none") : s));
            }
            logLine (takeRepaintLog());
            for (auto& l : plugins->logLines()) logLine (l);                         // [plugintrack] per-instance cost
        }
        if (ticks % 2000 == 0)                                                       // [opt] what the gates / caches saved
        {
            auto* mx = static_cast<MixerPage*> (pages[PageId::Mixer].get());
            logLine ("opt: ticks " + juce::String (ticks) + " pad lamp frames " + juce::String (padModes.recomputes)
                     + " step lamp frames " + juce::String (sequencer.recomputes) + ", snapshots " + juce::String (sequencer.snapPublishes)
                     + " track decodes " + juce::String (sequencer.snapTracksDecoded) + ", thumbnail scans " + juce::String (tracks::waveThumbScans())
                     + ", mixer band px " + juce::String ((juce::int64) mx->bandPixels)
                     + (app.midi != nullptr ? ", MIDI sender sleeps " + juce::String ((juce::int64) app.midi->link.out.sleepCount())
                                              + " producer wakes " + juce::String ((juce::int64) app.midi->link.out.wakeCount()) : juce::String()));
            logLine ("fxanim: " + juce::String (app.settings.animFxIcons ? "on" : "off") + " frames " + juce::String ((juce::int64) fxanim::driver().frames)   // [fxanim]
                     + " frozen ticks (load >= 70 %) " + juce::String ((juce::int64) fxanim::driver().frozenTicks) + " icons drawn " + juce::String ((juce::int64) fxanim_rasters)
                     + " fx page live frames " + juce::String ((juce::int64) fxanim::driver().liveFrames) + " frozen " + juce::String ((juce::int64) fxanim::driver().liveFrozen));   // [modvis]
            auto& wc = wavelook::cache();                                            // [wavelook] repaint gate + pyramids
            logLine ("wavelook: style " + juce::String (MachineSettings::waveStyleName (wavelook::style())) + " pictures drawn "
                     + juce::String ((juce::int64) wavelook_rasters) + " of " + juce::String ((juce::int64) wavelook_emits) + " shown, pyramids "
                     + juce::String (wc.builds.load()) + " (" + juce::String (wc.totalFrames.load() > 0 ? wc.totalMs.load() * 2646000.0 / (double) wc.totalFrames.load() : 0.0, 1)
                     + " ms per stereo minute, last " + juce::String (wc.lastMs.load(), 1) + " ms)");
        }
    }

    // [gpu] a frame when something changed; a GPU failure falls back to JUCE / X drawing (or stops if there is no X)
    std::unique_ptr<GpuView> gpu;
    void gpuTick()
    {
        if (! gpu->failed())
        {
            gpu->tick (app.nowSec(), cpuMeter.loadPct(), app.haveAudio ? audio_xruns() : 0);
            return;
        }
        logLine ("gpu: FAILED (" + gpu->reason() + "): falling back to the normal drawing");
        gpuprobe::forget();                                                  // [gpu] the next start probes again
        gpu->stop();
        gpu.reset();
        if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() == nullptr)
        {
            logLine ("gpu: no X display to fall back to: stopping the app");
            juce::JUCEApplicationBase::quit();
            return;
        }
        addToDesktop (0);
        setTopLeftPosition (0, 0);
        setVisible (true);
        repaint();
    }


    void pollPanel()
    {
        panel_state_t ps;
        panel_take (&ps);
        app.panel = ps;
        {                                                                            // [pretest] SHIFT + BACK 2 s: quit
            const int si = AppContext::buttonIndex ("shift"), bi = AppContext::buttonIndex ("back");
            const auto act = quit.poll (si >= 0 && ps.buttons[si], bi >= 0 && ps.buttons[bi], ft_now(),
                                        [this] { return app.projects != nullptr && app.projects->isModified(); },
                                        [this] { return (app.projects != nullptr && app.projects->busy()) || (app.samplingBusy && app.samplingBusy()); });
            if (act == pretest::Quit::QuitNow) { pretest::Quit::quitApp(); prev = ps; return; }
            quitSwallow = act == pretest::Quit::Swallow;                             // buttons dropped, touch goes on
#ifdef SP16_TEST_CRASH_KEY
            const int hi = AppContext::buttonIndex ("home");
            if (si >= 0 && hi >= 0 && ps.buttons[si] && ps.buttons[hi]) pretest::Monitor::crashNow();   // test builds
#endif
#ifdef SP16_TEST_STANDBY_KEY
            {                                                                        // [grainpower] test builds: SHIFT +
                const int mi = AppContext::buttonIndex ("mode");                     // MODE = the POWER button (the
                if (si >= 0 && mi >= 0 && ps.buttons[si] && ps.buttons[mi]) goStandby ("TEST key SHIFT + MODE");   // emulator has none)
            }
#endif
        }
        {                                                                            // [system] any input wakes the
            bool any = ps.n_pad_events > 0;                                          // screen saver and restarts the
            for (int i = 0; i < PANEL_BUTTONS && ! any; ++i)                         // standby timer (stock: buttons,
                if (ps.buttons[i] != prev.buttons[i] && std::strcmp (panel_button_name (i), "power")) any = true;   // encoders, pads, pots)
            for (int i = 0; i < 7 && ! any; ++i) any = ps.enc_delta[i] != 0;
            for (int i = 0; i < 3 && ! any; ++i) any = std::abs (ps.pots[i] - potSeen[i]) > 4;   // pot jitter +-2 LSB
            if (any) { for (int i = 0; i < 3; ++i) potSeen[i] = ps.pots[i]; userInput(); }
            const int pw = AppContext::buttonIndex ("power");
            if (pw >= 0 && power.feed (ps.buttons[pw], app.nowSec())) goStandby ("POWER button");
            const int us = AppContext::buttonIndex ("usb_stop");                     // [powerdown] USB STOP held 1.5 s
            if (us >= 0 && usbStopHold.feed (ps.buttons[us] != 0, app.nowSec())) usbStop();
        }
        if (hwTouch)                                                                 // [system] the unit's touch panel
            for (int i = 0; i < ps.n_touch; ++i)
            {
                app.rawTouch = { ps.touch[i].x, ps.touch[i].y };
                const auto fe = touchFilter.feed (app.touchCal, ps.touch[i].x, ps.touch[i].y);
                const auto& g = touchGesture;                                  // [touchtap] median, tap slop, deadband
                switch (touchGesture.feed (fe, touchFilter.at))
                {
                    case tcal::Filter::Down:
                        touchGesture.fluid = current != nullptr && current->touchFluid (g.at.x, g.at.y);   // XY pad
                        pointerDown (g.at.x, g.at.y); break;
                    case tcal::Filter::Move: pointerDrag (g.at.x, g.at.y); break;
                    case tcal::Filter::Up:   pointerUp (g.at.x, g.at.y); break;
                    default: break;
                }
            }
        for (int i = 0; i < PANEL_BUTTONS; ++i)
        {
            const char* n = panel_button_name (i);
            if (ps.buttons[i] == prev.buttons[i] || n[0] == '?' || quitSwallow) continue;   // [pretest] quitSwallow
            const bool down = ps.buttons[i] != 0;
            logLine (juce::String ("button ") + n + (down ? " down" : " up"));
            if (padModes.button (n, down, app.held ("shift"))) continue;    // [pads] TRACK MUTE SLICE SCALE MODE HOLD
            focusDirty = true;                                               // [bigknob] the page may change: resync below
            if (! std::strcmp (n, "selector") && selectorPush (down)) continue;   // [bigknob] focus walk push
            if (down && ! std::strcmp (n, "back") && ! app.held ("shift") && sequencer.clearHeldStepLocks() >= 0)   // [testerfix] hold
            { repaint(); continue; }                                     // a step + BACK = clear that step's locks
            if (! std::strcmp (n, "back") && (down ? (lenBackUp = sequencer.leaveLength()) : std::exchange (lenBackUp, false)))
            { repaint(); continue; }                                     // [lengthfix] BACK leaves LENGTH / TRACK LENGTH (ours;
                                                                         // stock 1.60 BACK does not); its release is ours too
            if (current->button (n, down)) continue;                     // the page first
#ifndef SP16_TEST_FAKE_CDJ
            if (sequencer.button (n, down, app.held ("shift"))) continue;  // [sequencer] steps, BAR, PATTERN, SCENE, REC
#else
            if (std::strcmp (n, "rec") && sequencer.button (n, down, app.held ("shift"))) continue;
#endif
            if (! down) continue;
            if (! std::strcmp (n, "play")) setPlaying (true);
            else if (! std::strcmp (n, "stop")) setPlaying (false);
            else if (! std::strcmp (n, "home") && app.held ("shift") && (currentId == PageId::Home || currentId == PageId::Utility) && under == nullptr)
                show (currentId == PageId::Home ? PageId::Utility : PageId::Home);   // [stockgaps] SHIFT + HOME = UTILITY (stock
                                                                                      // 1.60 emulator: on HOME; on UTILITY back
                                                                                      // HOME; other pages: as HOME)
            else if (! std::strcmp (n, "home"))
            {   // [uitweaks] BPM/QUANTIZE over a page: HOME closes it, then the page gets HOME as if pressed there (stock,
                // emulator: HOME); LIVE SAMPLING: back to it, as before
                const bool twice = under != nullptr && underId != PageId::LiveSampling;
                show (PageId::Home);
                if (twice && ! current->button ("home", true)) show (PageId::Home);
            }
            else if (! std::strcmp (n, "active")) mixtree::toggleActive (app);
#ifdef SP16_TEST_FAKE_CDJ
            else if (! std::strcmp (n, "rec") && app.held ("shift")) midiTest();                            // [midi]
            else if (! std::strcmp (n, "rec") && app.settings.sync == SyncSource::ProDjLink) startFakeCdj (126.40, 12.0);
            else if (! std::strcmp (n, "rec")) std::thread ([] { logLine ("TEST: MIDI clock 123.45 for 10 s");
                                                                  midi_test_send_clock (123.45, 10.0); logLine ("TEST: MIDI clock sent"); }).detach();
#endif
        }
        // [pads audit] pads as stock senses them (src/padsense.h, per 3 ms RX frame: the unit's calibration, PAD
        // THRESHOLD / SENSITIVITY / CURVE, press / release debounce); every press and release in order
        for (int e = 0; e < ps.n_pad_events; ++e)
        {
            const int i = ps.pad_events[e].pad;
            if (i < 0 || i > 15) continue;
            if (ps.pad_events[e].down && ! padDown[i])
            {
                const int vel = padsense_velocity (ps.pad_events[e].value);
                logLine ("pad " + juce::String (i + 1) + " hit vel " + juce::String (vel));
                if (const int at = padModes.padTrack (i, padPage()); at >= 0)       // [mod] AT at the strike
                    app.engine.modBus().setPressure (at, mod::AtUi::pressure01 (app.settings, ps.pad_events[e].value));   // [atfeel]
                padDown[i] = true;
                padVel[i] = (float) vel / 127.0f;                                // [tracktypes]
                if (touchStrip.defersPress (app) && padModes.padTrack (i, padPage()) >= 0 && ! app.held ("shift") && ! app.held ("pattern"))
                { touchStrip.deferred (app, i); logLine ("pad " + juce::String (i + 1) + ": REPEAT while playing, first hit on the grid"); }   // [leanings] stock
                else padModes.padDown (i, (float) vel / 127.0f, padPage());    // [pads] per pad mode (+ MIDI, REC)
            }
            else if (! ps.pad_events[e].down && padDown[i])
            {
                padDown[i] = false;
                if (auto* pp = padPage()) pp->padUp (i);                     // [chords] pages that take the pads
                padModes.padUp (i);                                          // [pads] releases what that pad started
            }
        }
        {                                                                            // [mod] aftertouch, [merge] per
            int padTrack[16];                                                        // pad mode: SLICE / SCALE = the
            for (int i = 0; i < 16; ++i) padTrack[i] = padModes.padTrack (i, padPage());   // selected track
            atUi.poll (app, ps, padDown, padTrack);
        }
        touchStrip.poll (app, ps, padDown);                                          // [tracktypes] touch strip
        if (ps.enc_delta[6] != 0 && selectorTurn (ps.enc_delta[6])) { ps.enc_delta[6] = 0; ps.enc_fast[6] = 0; ps.enc_fast_n[6] = 0; }   // [bigknob]
        current->encoders (ps);
        // [bigknob] after buttons / touches, and while our frame is shown every 10th poll (50 ms): a page may change its view
        // a little after the input (the SELECT FX picker opens on the next tick)
        if (focusDirty || (walker.shown && ++focusPoll >= 10)) { focusDirty = false; focusPoll = 0; focusResync(); }
        prev = ps;
    }

    // ---- [system] LCD / pad brightness, screen saver, auto standby, POWER --------------------------------------
    sys::Backlight backlight;
    sys::IdleRules idle;
    sys::PowerButton power;
    int potSeen[3] {};
    tcal::Filter touchFilter;
    tcal::Gesture touchGesture;                                 // [touchtap] TouchCal.h
    const bool hwTouch = ! sys::inEmulator();                 // the emulator delivers touches as X pointer events
    bool standingBy = false;
    const char* standbyWaiting = nullptr;
    void applySystem()
    {
        static bool once = false;                                         // [system] check the mount probe once
        if (! once) { once = true; logLine (juce::String ("system: /mnt/emmc mounted: ") + (sys::emmcMounted() ? "yes" : "no")
                                            + (sys::inEmulator() ? " (emulator)" : "")); }
        if (! idle.dark) backlight.set (app.settings.lcdBrightness);
        // [theme] NIGHT dims the pads and buttons to the dimmest level (DIMMED 3) without touching the saved setting
        if (app.havePanel) panel_set_brightness (theme_get() == THEME_NIGHT ? 1 : app.settings.padBrightness);
        auto& m = app.engine.metronome();
        m.volume.store (app.settings.metroVolume);
        m.headphonesOnly.store (app.settings.metroMonitor == 1);
    }
    void userInput()
    {
        if (idle.input (app.nowSec())) { backlight.set (app.settings.lcdBrightness); logLine ("screen saver off"); }
    }
    void tickSystem()
    {
        if (idle.tick (app.nowSec(), app.settings.screenSaver, app.settings.autoStandby, app.engine.isPlaying()) > 0)
        {
            backlight.set (0);
            logLine ("screen saver on");
        }
        if (idle.standbyDue && ! standingBy) goStandby ("AUTO STANDBY (4 h without input)");
        if (standbyWaiting != nullptr && ! standingBy) goStandby (standbyWaiting);
    }
    // Standby: transport off, our settings and the project record on disk, then [grainpower] the clean power-off
    // (Standby.h: silence, HARD MUTE, log closed, sync + read-only remounts) and TX 0x67 bit 0 (the sub-MCU cuts the
    // power on the unit; the emulator has no power stage). [powerdown] Stock asks nothing: it keeps the whole project state
    void goStandby (const char* why)
    {
        if (standingBy) return;
        if ((app.projects != nullptr && app.projects->busy())              // a save / load is writing: wait for it
            || (app.samplingBusy && app.samplingBusy()))                   // [integrate] + a take / WAV write
        {
            if (! standbyWaiting) logLine (juce::String ("standby: waiting for project / sampling I/O (") + why + ")");
            standbyWaiting = why; return;
        }
        standingBy = true;
        logLine (juce::String ("standby: ") + why);
        setPlaying (false);
        if (! app.settings.saveOurs()) logLine ("settings not saved");
        writeResume ("resume", why);                                        // [powerdown] stock keeps the state silently
        runStandby();                                                       // [grainpower]
    }

    // [powerdown] the resume copy (Resume.h): "resume" at POWER / AUTO STANDBY / USB STOP, "discarded" at a quit without
    // saving. Every time, saved or not (stock writes data.rsm at every standby); "unsaved" is only a flag in the record.
    void writeResume (const char* state, const juce::String& why)
    {
        auto* p = app.projects != nullptr ? app.projects->get() : nullptr;
        if (p == nullptr) { logLine ("resume: no project open, nothing kept"); return; }
        if (app.projects->busy()) { logLine ("resume: project I/O still running, nothing kept"); return; }
        const bool unsaved = app.projects->isModified();                   // flushes the sequencer into the tree too
        auto payload = prj::serialise (p->tree);
        int takes = 0;                                                      // unsaved LIVE SAMPLING takes: not on disk
        for (int sc = 0; sc < p->numScenes; ++sc)
            for (int t = 0; t < 16; ++t) takes += p->scenes[sc].tracks[t].file.getFullPathName().contains ("/LiveRec/") ? 1 : 0;
        const auto n = payload.getSize();
        const auto r = resume::writeBounded (resume::Store (resume::Store::defaultDir()), std::move (payload), p->trailer, p->file,
                                             unsaved, state, prj::lastProject(), why);
        logLine (juce::String ("resume: ") + state + " copy of " + (p->file == juce::File() ? juce::String ("a new project") : p->file.getFileName())
                 + (unsaved ? " (unsaved changes)" : " (same as the file)") + ", " + juce::String ((juce::int64) n) + " bytes: "
                 + (! r.finished ? juce::String ("NOT finished within 2 s, skipped") : r.err.isEmpty() ? juce::String ("written") : "NOT written: " + r.err)
                 + " in " + juce::String (juce::roundToInt (r.ms)) + " ms" + (takes > 0 ? ", " + juce::String (takes) + " unsaved LIVE SAMPLING take(s) not kept" : juce::String()));
    }
    // [grainpower] audio silent -> HARD MUTE -> log closed -> sync + sticks / eMMC read-only -> standby bit (Standby.h)
    struct StandbyOps : standby::Ops
        {
            AppContext& app;
            bool bm;
            std::string logFile;
            explicit StandbyOps (AppContext& a) : app (a), bm (bootmenu::active() && bootmenu::StickLog::get().isRunning())
            { if (bm) logFile = bootmenu::logPath (bootmenu::env ("BOOTMENU_STICK"), bootmenu::appId()); }
            bool fadeAudio() override { return ! app.haveAudio || audio_fade_out (200) != 0; }
            void hardMute() override { if (app.havePanel) panel_request_hard_mute (0x53544259u); }
            bool waitMuteSent() override
            {
                if (! app.havePanel) return false;
                const unsigned f0 = panel_tx_frames();                     // two frames after the mute: one carried it
                const double t0 = juce::Time::getMillisecondCounterHiRes();   // (unit: 10 .. 20 ms; bounded for slow hosts)
                while (panel_tx_frames() - f0 < 2 && juce::Time::getMillisecondCounterHiRes() - t0 < 500.0) juce::Thread::sleep (1);
                logLine ("standby: " + juce::String (panel_tx_frames() - f0) + " panel frames in "
                         + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 1) + " ms after the mute");
                return panel_tx_frames() - f0 >= 2;
            }
            void log (const std::string& t) override { logLine (juce::String (t)); }
            std::string mountsTable() override
            {
                std::string t; bootmenu::readTable ("/proc/self/mounts", t);
#ifdef SP16_TEST_STANDBY_KEY
                for (auto& l : juce::StringArray::fromLines (juce::String (t))) if (l.isNotEmpty()) logLine ("standby: TEST mount " + l);
#endif
                return t;
            }
            bool closeLog() override
            {
                if (! bm) { logLine ("standby: no stick log in this session (stderr stays)"); return false; }
                return bootmenu::StickLog::get().stop (true, true);         // fds 1 / 2 -> /dev/null, file synced + closed
            }
            void syncAll() override { ::sync(); }
            int remount (const standby::Target& t) override { return standby::remountReadOnly (t); }
            void lateNote (const std::string& t) override                  // the filesystem is still writable here
            {
                if (logFile.empty()) return;
                const int fd = ::open (logFile.c_str(), O_WRONLY | O_APPEND | O_CLOEXEC);
                if (fd < 0) return;
                const std::string l = "[sp16-mod] app: " + t + "\n";
                (void) ::write (fd, l.data(), l.size());
                bootmenu::syncFd (fd);
                ::close (fd);
            }
            void requestStandby() override { if (app.havePanel) panel_request_standby (0x53544259u); }
            // [powerdown] holders of a filesystem (Standby.h): cwd off the sticks, scan by device, ours released
            void leaveDirs() override { if (::chdir ("/") != 0) logLine ("standby: chdir / failed"); }
            // [cleanoff] the boot menu's runner keeps <folder>/bootmenu.log open for writing: on the eMMC that kept the whole drive
            // writable at every POWER (unit log 2026-12-22: "remount read-only /mnt/emmc failed ... held by runner.sh"), so the power
            // went away under an open file, which can leave a damaged FAT that Linux later locks read-only: "CANNOT SAVE
            // PROJECT FILE". It moves its log to RAM when asked, as for USB STOP
            void releaseMenuLog (const std::vector<std::string>& dirs) override
            {
                if (! bootmenu::active()) return;
                const int r = bootmenu::releaseRunnerLog (dirs);
                logLine (juce::String ("standby: boot menu log ") + (r > 0 ? "released" : r == 0 ? "NOT released in time" : "not released: an older boot image"));
            }
            std::vector<standby::Holder> holders (const standby::Target& t) override
            {
                struct stat st {};
                if (::stat (t.dir.c_str(), &st) != 0) return {};
                return standby::scanHolders ("/proc", st.st_dev, standby::devMajor (st.st_dev), standby::devMinor (st.st_dev), (int) ::getpid());
            }
            bool mayRelease = true;                                           // USB STOP: no (the app keeps running)
            int releaseOwnHolders (const std::vector<standby::Holder>& h) override { return mayRelease ? standby::releaseOwn (h) : 0; }
            void pauseMs (int ms) override { juce::Thread::sleep (ms); }
            std::string logFilePath() override { return logFile; }           // [sp16boot] its home is remounted last
        };
    void runStandby()
    {
        StandbyOps o (app);
        standby::run (o);
    }

    // the stick, which unmounts it). Ours: the app may run from that stick (boot menu: our data folder, the log, maybe
    // samples / plug-ins), so ours makes it READ-ONLY instead of unmounting: everything keeps reading from it (samples
    // loaded on demand still play), nothing is written any more, and pulling it is then safe. Before: the resume copy
    // (so pulling it keeps the state, as a power-off), our settings, the log closed. The stick stays read-only until it
    // is pulled (the boot menu then stops ours; the stock software starts) or the unit is switched off.
    sys::HoldButton usbStopHold { 1.5 };
    popup_t usbPop {};
    // [motionrec] CLEAR MOTION confirm (SHIFT + tap a dock cell; the MOTION page uses its own)
    popup_t motionPop {};
    int motionPopT = 0, motionPopDest = 0; bool motionPopAll = false;
    char motionPopLine[64] {};
    void openMotion (int t, int dest)
    {
        if (t < 0 || t > 15) return;
        auto* mp = static_cast<MotionPage*> (pages[PageId::Motion].get());
        if (mp == nullptr) return;
        app.model.selected = t;
        mp->openAt (dest, currentId);
        logLine ("MOTION: opened from a mark (track " + juce::String (t + 1) + ", dest " + juce::String (dest) + ")");
        show (PageId::Motion);
    }
public:
    void openMotionClear (int t, int dest, bool all)
    {
        char ln[64] = "", sn[16] = "";
        if (all) std::snprintf (motionPopLine, sizeof motionPopLine, "ALL OF TRACK %d", t + 1);
        else { mod::destNames (dest, ln, sizeof ln, sn, sizeof sn); std::snprintf (motionPopLine, sizeof motionPopLine, "%s", ln[0] ? ln : "THIS PARAMETER"); }
        motionPop = {}; motionPop.kind = POP_CONFIRM; motionPop.title = "CLEAR MOTION"; motionPop.lines[0] = motionPopLine;
        motionPop.lines[1] = "Are you sure?";
        motionPop.buttons[0] = "CANCEL"; motionPop.buttons[1] = "OK";
        motionPopT = t; motionPopDest = dest; motionPopAll = all;
        repaint();
        logLine (juce::String ("MOTION: clear ") + juce::String (motionPopLine) + "? (track " + juce::String (t + 1) + ")");
    }
private:
    bool usbReadOnly = false;
    void usbStop()
    {
        std::string table; bootmenu::readTable ("/proc/self/mounts", table);
        std::vector<standby::Target> sticks;
        for (auto& t : standby::roTargets (table)) if (t.dir.rfind ("/media/", 0) == 0) sticks.push_back (t);
        if (standingBy || sticks.empty())
        {
            logLine (juce::String ("USB STOP held 1.5 s: ") + (usbReadOnly ? "the stick is read-only already" : "no writable stick mounted") + ", nothing to do");
            return;
        }
        if ((app.projects != nullptr && app.projects->busy()) || (app.samplingBusy && app.samplingBusy()))
        {
            logLine ("USB STOP held 1.5 s: project / sampling I/O running, not now");
            std::memset (&usbPop, 0, sizeof usbPop);
            usbPop.kind = POP_MESSAGE; usbPop.title = "USB STOP";
            usbPop.lines[0] = "The USB stick is being written to."; usbPop.lines[1] = "Try again when it has finished.";
            usbPop.buttons[0] = "OK";
            repaint();
            return;
        }
        juce::String list;
        for (auto& t : sticks) list << " " << t.dir;
        logLine ("USB STOP held 1.5 s: making" + list + " read-only");
        writeResume ("resume", "USB STOP");
        if (! app.settings.saveOurs()) logLine ("settings not saved");
        StandbyOps o (app);
        o.mayRelease = false;                       // a file of ours still being written: "still in use", never cut off
        o.leaveDirs();
        // [sp16boot] our log is closed only when it lives on one of these sticks (boot menu on the eMMC: it stays open)
        bool logThere = false;
        for (auto& t : sticks) logThere = logThere || (o.bm && standby::holdsLog (t.dir, o.logFile));
        // [usbstop] the boot menu's runner holds bootmenu.log on the stick: ask it to move that log to RAM first
        if (bootmenu::active())
        {
            std::vector<std::string> dirs;
            for (auto& t : sticks) dirs.push_back (t.dir);
            const int r = bootmenu::releaseRunnerLog (dirs);
            logLine (juce::String ("USB STOP: boot menu log ") + (r > 0 ? "released (or not on the stick)" : r == 0 ? "NOT released in time" : "not released: an older boot image"));
        }
        const bool closed = logThere && o.closeLog();
        auto note = [&] (const std::string& t) { if (closed) o.lateNote (t); else logLine (juce::String (t)); };
        o.syncAll();
        int left = 0;
        for (auto& t : sticks) left += standby::remountWithRelease (o, t, note) != 0 ? 1 : 0;
        std::memset (&usbPop, 0, sizeof usbPop);
        usbPop.kind = POP_MESSAGE; usbPop.title = "USB STOP"; usbPop.buttons[0] = "OK";
        if (left == 0)
        {
            usbReadOnly = true;
            mixtree::lampState().usbStopped = true;                         // stock: the USB lamp goes off
            usbPop.lines[0] = "The USB stick can be removed now.";
            usbPop.lines[1] = "Nothing can be saved to it any more.";
            usbPop.lines[2] = bootmenu::onStick() ? "EMBER16 stops when you remove it." : "";   // [sp16boot] not on the eMMC
            if (! closed) logLine ("USB STOP:" + list + " read-only, safe to pull");
        }
        else
        {
            usbPop.lines[0] = "The USB stick is still in use.";
            usbPop.lines[1] = "Do not remove it now.";
            if (closed && bootmenu::active())                              // our log back on (the stick stays writable)
                bootmenu::StickLog::get().start (bootmenu::logPath (bootmenu::env ("BOOTMENU_STICK"), bootmenu::appId()), 1u << 20);
            logLine ("USB STOP: " + juce::String (left) + " stick(s) left writable (holders in the log above)");
        }
        repaint();
    }

    // [pads] select a track from the panel (TRACK pad mode): HOME's dock follows, other pages read model.selected
    void selectTrack (int t)
    {
        if (t == app.model.selected) return;
        app.model.selected = t;
        if (currentId == PageId::Home) current->enter();
        repaint();
        logLine ("track " + juce::String (t + 1) + " selected");
    }


#ifdef SP16_TEST_FAKE_CDJ
    // [midi] TEST BUILDS ONLY (SHIFT + REC): listen to our OUT ports for 6 s while notes 0..3 come into our input
    // (tracks 1..4 play), the transport runs for 4 s (START, clock, STOP) and every MIDI track sends its note.
    void midiTest()
    {
        logLine ("TEST: MIDI out monitor 6 s + notes in + transport 4 s");
        std::thread ([] { int c[4]; midi_test_monitor (6.0, c); }).detach();
        std::thread ([] { juce::Thread::sleep (300); midi_test_send_notes(); logLine ("TEST: notes in sent"); }).detach();
        juce::Timer::callAfterDelay (500, [this] { setPlaying (true);
                                                    if (app.midi) for (int t = 0; t < 16; ++t) app.midi->pad (t, 0.8f, true); });
        juce::Timer::callAfterDelay (800, [this] { if (app.midi) for (int t = 0; t < 16; ++t) app.midi->pad (t, 0.0f, false); });
        juce::Timer::callAfterDelay (4500, [this] { setPlaying (false); });
    }
#endif

    void setPlaying (bool on)
    {
        if (on && ! app.engine.isPlaying()) song.aboutToPlay();                 // [song] arrangement: from section 1
        // [system] COUNT IN (UTILITY): REC armed + PLAY from stop -> that many bars of clicks first (UNVERIFIED: stock
        // may also count in for a REC pressed while stopped only; we follow "recording armed when PLAY starts")
        if (on && ! app.engine.isPlaying() && sequencer.isRecording() && app.settings.countIn > 0)
        {
            app.engine.playCountIn (app.settings.countIn);
            logLine ("count in " + juce::String (app.settings.countIn) + " bar(s)");
        }
        else if (on) app.engine.play(); else app.engine.stop();
        if (! on) song.stopped();                    // [song] after the stop (re-cues section 1); not in showTransport
        logLine (on ? "play" : "stop");
        showTransport (on);
    }

    void showTransport (bool on)
    {
        app.model.playing = on;
        if (app.havePanel) panel_set_mono_level (7, on ? 2 : 1);   // [unitfix2] stock: dim when stopped (Sequencer::transportLamps)
        repaint (juce::Rectangle<int> (690, 0, 60, 26));                 // the play icon in the status bar
        if (! on) sequencer.transportStopped();                              // [sequencer]
    }

    static juce::Rectangle<int> bpmArea() { return { 96, 38, 72, 46 }; }       // BPM label + value box
    // [midiicons] status-bar MIDI IN / OUT icons: lit ~150 ms after traffic (midi::ActivityLamp); repaint on change only
    midi::ActivityLamp midiInLamp, midiOutLamp;
    void updateMidiIcons (double now)
    {
        const bool a = midiInLamp.tick (app.midi->link.inAct.load (std::memory_order_relaxed), now);
        const bool b = midiOutLamp.tick (app.midi->link.out.outActivity(), now);
        if (! a && ! b) return;
        app.model.midi_in = midiInLamp.lit ? 1 : 0; app.model.midi_out = midiOutLamp.lit ? 1 : 0;
        repaint (juce::Rectangle<int> (MIDI_ICONS_X, MIDI_ICONS_Y, MIDI_ICONS_W, MIDI_ICONS_H));
    }
    Page* touchOwner = nullptr;                                                   // [touch] the page that took the down

    // ---- [touch2] the held button / list gesture -----------------------------------------------------------------
    static constexpr int kScrollSlop = 10;                                        // px before a list touch is a drag
    struct Press
    {
        bool on = false;
        Page::TouchTarget::Kind kind = Page::TouchTarget::Down;
        Page* page = nullptr;
        int x0 = 0, y0 = 0, lastY = 0;
        juce::Rectangle<int> rect;
        float lit = 0.0f;
        juce::Rectangle<int> hole;
        bool inside = false, scrolling = false;
        juce::Rectangle<int> zone;                                                // [uitweaks] the lift's rect (= rect, or a header zone)
    } press;
    Page* under = nullptr;                                                        // [tidy2] page kept alive under BPM/QUANTIZE
    PageId underId = PageId::Home;
    Page* padPage() const { return under != nullptr ? under : current; }
    int headerAction = 0;                                                         // 1..5 below, 0 = the page's
    void clearPress()
    {
        if (press.on && press.kind == Page::TouchTarget::Button) repaint (press.rect);
        press = {};
    }
    void fireButton()
    {
        if (headerAction != 0) { runHeader (headerAction); return; }
        Page* const p = press.page;
        if (p->touch (press.x0, press.y0) && current == p) p->touchUp();          // a button has no drags: done
    }
    // the header icons the shell owns (stock IGuiButtons): gear / grid / mixer (screens with the HOME header), the
    // project icon and the BPM + QUANTIZE boxes (HOME)
    // [uitweaks] which header items this screen has (bit = hdrhit id); exact: the drawn / stock rects only, else the
    // grown touch zones (HeaderHit.h); zoneOut = the rect a lift must land in (ON RELEASE)
    unsigned headerItems() const
    {
        unsigned on = 0;
        if (current != nullptr && current->popupOpen()) return 0;        // a pop-up / drop-down is open: it owns the screen
                                                                          // (user 2026-12-14: SEARCH sat over live header icons)
        if (showsHomeHeader (currentId)) on |= 1u << hdrhit::Gear | 1u << hdrhit::Grid | 1u << hdrhit::Mixer | 1u << hdrhit::Song;
        if (showsHomeHeader (currentId) && hdrhit::fiveIcons()) on |= 1u << hdrhit::Xy;                // [modmatrix]
        // [arrfix] user 2026-12-08: "on arrangement mode project icon doesnt work": every screen that draws the HOME
        // header draws the project icon (stock's ARRANGER capture too), so it opens PROJECT there as well; BACK returns
        if (showsHomeHeader (currentId)) on |= 1u << hdrhit::Project;
        if (bpmBoxPage (currentId) && ! current->popupOpen()) on |= 1u << hdrhit::BpmQ;   // [tidy2] [uitweaks] every page with the box
        // [song] SCENE / PATTERN box -> SCENE MANAGER: [hdrall] (user 2026-12-14 "scene pattern doesnt work when i am on the
        // bpm quant page - we need to make sure all those headers are available everywhere") on every page that draws
        // the box (every BPM-box page) and on BPM / QUANTIZE itself (was HOME and SCENE MANAGER only)
        if (currentId == PageId::Home || currentId == PageId::SceneManager || bpmBoxPage (currentId) || currentId == PageId::BpmQuantize)
            on |= 1u << hdrhit::Scene;
        if (currentId == PageId::BpmQuantize)                            // [hdrall] the BPM box closes it, the readout = LENGTH
        {
            on |= 1u << hdrhit::BpmQ;
            if (feat::on (feat::LengthPop)) on |= 1u << hdrhit::Pos;
        }
        if (showsKey() && keyTapOk()) on |= 1u << hdrhit::Key;                                          // [integrate]
        // [lenpop] the BAR:BEAT:STEP readout: on the pages with the BPM box, not LIVE SAMPLING (leaving it ends a take)
        if (bpmBoxPage (currentId) && currentId != PageId::LiveSampling && ! current->popupOpen() && feat::on (feat::LengthPop)) on |= 1u << hdrhit::Pos;   // [switches]
        return on;
    }
    // [uitweaks] stock (emulator 2026-11-29, scratchpad uitweaks/probe_st_*.txt): the header BPM + QUANTIZE box opens
    // BPM/QUANTIZE on every page that shows it (MIXER, UTILITY, TRACK SETTING, ARRANGER, TRACK MENU and its docks, ...),
    // and BACK / X returns to that page; before, ours only on HOME and LIVE SAMPLING (+ the SEQUENCE dock's own box)
    static bool bpmBoxPage (PageId id)
    {
        switch (id)
        {
            case PageId::Home: case PageId::LiveSampling: case PageId::Utility: case PageId::Mixer: case PageId::TrackSetting:
            case PageId::AtSetting: case PageId::StripUser1: case PageId::StripUser2: case PageId::Arranger: case PageId::SceneManager:
            case PageId::OutputSetting: case PageId::MixFx: case PageId::Xy: case PageId::TmMod: case PageId::ModFull: case PageId::Chords:   // [modmatrix] [chords]
            case PageId::TrackMenu: case PageId::TmPlayback: case PageId::TmAmpEnv: case PageId::TmLfo: case PageId::TmSequence:
            case PageId::TmFx1: case PageId::TmFx2: case PageId::TmFx3: case PageId::TmMixer: case PageId::TmMidiNote:
            case PageId::TmMidiCc1: case PageId::TmMidiCc2: case PageId::TmMidiCc3: case PageId::TmMidiCc4:
            case PageId::FxFull1: case PageId::FxFull2: case PageId::FxFull3: case PageId::LfoFull: case PageId::SeqFull: case PageId::Generate:
            case PageId::MidiCcFull1: case PageId::MidiCcFull2: case PageId::MidiCcFull3: case PageId::MidiCcFull4:
            case PageId::TmMfx1: case PageId::TmMfx2: case PageId::TmMfx3:                       // [midifx]
            case PageId::MfxFull1: case PageId::MfxFull2: case PageId::MfxFull3:
            case PageId::MidiNoteFull: case PageId::SetSlice: case PageId::SetScale: case PageId::Browse: case PageId::SamplingEdit:
            case PageId::Project:
                return true;
            default: return false;
        }
    }
    int headerHit (int x, int y, Page::TouchTarget& tt, bool exact, juce::Rectangle<int>& zoneOut) const
    {
        const int i = hdrhit::hit (headerItems(), x, y, exact);
        if (i == hdrhit::None) return 0;
        const auto l = hdrhit::lit (i), z = hdrhit::zone (i);
        tt = Page::TouchTarget::button ({ l.x, l.y, l.w, l.h });
        zoneOut = juce::Rectangle<int> (z.x, z.y, z.w, z.h).getUnion (tt.rect);
        return i;
    }
    void runHeader (int a)
    {
        if (currentId == PageId::BpmQuantize && (a == 5 || a == 9))
        {   // [hdrall] from BPM / QUANTIZE: the BPM box closes it; BAR:BEAT:STEP closes it, then opens PATTERN LENGTH
            if (under != nullptr) show (underId); else show (PageId::Home);
            if (a == 5) return;
        }
        switch (a)
        {
            case 1: show (currentId == PageId::Utility ? PageId::Home : PageId::Utility); break;           // gear
            case 2: show (currentId == PageId::TrackSetting ? PageId::Home : PageId::TrackSetting); break; // [trackmenu]
            case 3: show (currentId == PageId::Mixer ? PageId::Home : PageId::Mixer); break;               // [trackmenu]
            case 4:                                                                                        // [project]
                static_cast<ProjectPage*> (pages[PageId::Project].get())->backTo = currentId;              // [arrfix]
                show (PageId::Project); break;
            case 5:
                if (currentId != PageId::Home)                       // [tidy2] stock opens it over LIVE SAMPLING, a take
                {                                                     // keeps running (no leave: leaving finalises a take)
                                                                      // [uitweaks] and over every page with the box: BACK / X = that page
                    clearPress();
                    under = current; underId = currentId;
                    current = pages[PageId::BpmQuantize].get(); currentId = PageId::BpmQuantize;
                    static_cast<BpmQuantizePage*> (current)->overlay = true;
                    current->enter(); logLine (current->title()); repaint();
                }
                else show (PageId::BpmQuantize);
                break;     // [sequencer] BPM; [touch] the QUANTIZE box too (B1.5)
            case 6: show (currentId == PageId::Arranger ? PageId::Home : PageId::Arranger); break;          // [song]
            case 7: show (currentId == PageId::SceneManager ? PageId::Home : PageId::SceneManager); break;  // [song] (UNVERIFIED: stock's second tap)
            case 8: openKey(); break;                                                                       // [integrate]
            case 9: openLength(); break;                                                                    // [lenpop]
            case 10: show (currentId == PageId::Xy ? PageId::Home : PageId::Xy); break;                     // [modmatrix] XY
            default: break;
        }
    }

    // Follow the outside source while its beats arrive (SYNC label, greyed BPM, its tempo); when it stops, carry on at
    // its last tempo. SYNC flashes when the encoder is turned while locked.
    void updateSync()
    {
        auto& m = app.model;
        auto* f = app.feed;
        const double now = app.nowSec();
        const bool synced = f != nullptr && now - f->lastBeatSec.load() < f->timeoutSec;
        if (synced != (m.link_sync != 0))
        {
            m.link_sync = synced ? 1 : 0;
            m.bpm_dim = (synced || app.engine.isLinkFollowing()) ? 1 : 0; // stock greys the BPM when it comes from outside
            if (f == nullptr || ! f->drivesTransport) app.engine.setLinkSynced (synced);   // else it starts/stops us itself
            if (! synced)
            {
                if (f != nullptr) if (const double last = f->bpm.load(); last > 0.0) app.manualBpm = std::round (last * 100.0) / 100.0;
                app.engine.setTempo (app.manualBpm);
            }
            logLine (synced ? juce::String (f->name) + ": following device " + juce::String (f->device.load())
                            : juce::String ("sync lost, own tempo"));
            repaint (bpmArea());
        }
        int blink = 0;
        if (synced && now < app.flashUntil) blink = (int) ((app.flashUntil - now) / 0.15) % 2 == 1;
        if (blink != m.sync_blink) { m.sync_blink = blink; repaint (bpmArea()); }
        // [linkbpm] Ableton Link: the engine plays the session's tempo (LinkSync), so the header shows it and the BPM
        // edits start from it (manualBpm followed it), not from the tempo set before Link joined (unit 2026-12-16:
        // the SP-16 played Live's 120 while the header still said 123)
        if (! synced && app.ableton != nullptr)
            if (const double lt = std::round (app.engine.getTempo() * 100.0) / 100.0; lt > 0.0 && std::abs (lt - app.manualBpm) >= 0.01) app.manualBpm = lt;
        const double shown = std::round ((synced ? f->bpm.load() : app.manualBpm) * 100.0) / 100.0;
        if (shown != m.bpm) { m.bpm = shown; repaint (bpmArea()); }
    }
    // [pretest] frame timing on the CPU path: JUCE calls VBlank listeners just before its own deferred repaint, so
    // doing that repaint here (same moment, same cadence) lets the present (JUCE's 16-bit convert + XPutImage after
    // Shell::paint) be timed: it runs from ft_paint_end to the return below. The GPU path calls the ft_* hooks itself.
    pretest::Monitor monitor;
    pretest::Quit quit;
    bool quitSwallow = false;
    void presentTimed()
    {
        if (auto* peer = getPeer()) { peer->performAnyPendingRepaintsNow(); ft_present_end(); }
    }
    juce::VBlankAttachment vblank { this, [this] { presentTimed(); } };
};
