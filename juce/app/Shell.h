// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// The window and input router. Owns the pages, shows one, polls the panel every 5 ms and handles what is the same on
// every page: PLAY / STOP, pads (unless the page takes them), the gear (UTILITY) and HOME, the header (BPM from the
// running outside source, SYNC flash, BAR:BEAT:STEP and step lamps) and the status-bar sync icon.
// To add a page: add its PageId (AppContext.h), include it here and create it in the constructor.
#pragma once
#include <sys/statvfs.h>
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <map>
#include <memory>
#include "Page.h"
#include "UiClock.h"                                                       // [optui]
#include "Log.h"
#include "SessionStick.h"                                                 // [stickback]
#include "SessionLog.h"                                                   // [xrunlog]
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
#include "pages/GlobalKeyPage.h"                          // [globalkey]
#include "GlobalKeyPlug.h"                               // [globalkey] generators
#include "pages/MasterPage.h"                             // [masterpage]
#include "pages/ModPages.h"                               // [modmatrix]
#include "pages/ProjectPage.h"                                  // [project]
#include "pages/LibraryPage.h"                                  // [library]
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
#include "apps/AppHost.h"         // [fxapps] UTILITY > SYSTEM > APPS (one page slot for every app)
#include "pages/TouchCalPage.h"   // [system] UTILITY > SCREEN > TOUCH PANEL CALIBRATION
#include "mod/AtUi.h"             // [mod] pad pressure -> aftertouch (bus + MIDI)
#include "StartLog.h"          // [faststart]
#include "PadModes.h"           // [pads] pad modes, pad lamps, mute display
#include "push/PushCore.h"       // [push2] Ableton Push 2 (UTILITY PUSH 2, off by default)
#include "push/PushAppHost.h"    // [push2]
#include "push/PushUsb.h"        // [push2] Home (a): Push on the SP-16's USB host port (Linux)
#include "osc/OscNet.h"          // [osc] SP16-OSC core profile (UTILITY NETWORK CONTROL, off by default)
#ifdef E16_VERSION
#define OSC_E16_VERSION E16_VERSION                                // [osc] /sp16/hello appVersion, mDNS appver
#else
#define OSC_E16_VERSION "dev"
#endif
#include "CpuMeter.h"           // [pads] header CPU meter
#include "NetTime.h"            // [clock] the status-bar clock
#include "GpuView.h"            // [gpu] GPU drawing (no X window)
#include "FbView.h"             // [ember16-612] CPU drawing straight to the framebuffer (Linux 6.12: no X server)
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
#include "push/PushSide.h"          // [pushpage] Push's own page and track
#include "Standby.h"                // [grainpower] the power-off sequence
#include "RateFix.h"                // [stockrates] LFO SYNC / RETRIGGER SPD of 1.x projects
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

class Shell final : public juce::Component
{
   #ifdef SP16_UI_PROBE
    friend struct UiSweepAccess;                                            // [uisweep] tools/uisweep_test
   #endif
public:
    // [push2r4] quit: Push gets its own strip / aftertouch set-up back while the carrier still runs (members die after)
    // [quitpage] the PLUGIN page lets go of its instrument first: the rack (destroyed before the pages) takes the instruments down, and the page would
    // close the picture of one that is gone (SIGSEGV at every quit from an instrument's page: no menu after it but a full restart)
    ~Shell() override { if (auto it = pages.find (PageId::Plugin); it != pages.end() && it->second != nullptr) it->second->leave(); closeJam ("quit"); app.engine.setJam (nullptr); app.jam = nullptr; app.treeChanges = nullptr; panel_wake_enable (0); panel_set_wake_fd (-1); if (push2 != nullptr) push2->attach (nullptr); }
    Shell (juce::Typeface::Ptr tf, AppContext& c) : renderer (tf), app (c), sequencer (c.engine, c.model)
    {
        app.jam = &jamRec; app.engine.setJam (&jamRec);                               // [jamrec]
        shellFont = tf;                                                              // [uipolish] centre readout width
        app.treeChanges = [this] { return padModes.treeChanges(); };                     // [optui]
        padModes.selectTrack = [this] (int t) { selectTrack (t); };                       // [pads]
        pushHost.onSelectTrack = [this] (int t) { selectTrack (t); };                     // [push2]
        pushHost.onShowOnUnit = [this] { side.wantUnit = true; };                          // [pushpage] after the scope
        pushHost.ownTap.picName = &skin_picture_name;
        pushHost.onShowPage = [this] (PageId id)
        {
            if (id == PageId::Utility && currentId == PageId::Utility) utilityPage()->toFront();   // [utilmenu] Shift + Setup again
            else app.go (id);
        };
        pushHost.onPageTitle = [this] { return current != nullptr ? current->title() : ""; };   // [push2map]
        pushHost.onPopupOpen = [this] { return current != nullptr && current->popupOpen(); };
        pushHost.onPageId = [this] { return currentId; };                                // [push2nav] the navigator
        pushHost.onPageDepth = [this] { return current != nullptr ? current->navDepth() : 0; };
        pushHost.onBack = [this]                                                          // the SP-16 BACK
        {
            if (inPush) { pushPageButton ("back", true); pushPageButton ("back", false); return; }   // [pushpage]
            panelButton ("back", true); panelButton ("back", false);
        };
        pushHost.onPage = [this] { return current; };                                     // [push2flow] list browser, Add Device
        pushHost.tap.picName = &skin_picture_name;
        app.oscInfo = [this] (int row) { return oscInfo (row); };                         // [osc] UTILITY rows
        pushHost.atUi = &atUi;                                                             // [pushat]
        pushHost.onTrackPad = [this] (int t, bool down, int v)                         // [push2] the TRACK pad path
        {
            const bool midi = app.midi != nullptr && app.midi->link.tracks[t].playsNotes();   // MIDI / AS-1 / PLUGIN (as PadModes::isMidi)
            const float f = (float) v / 127.0f;
            if (down)
            {
                if (! (midi && app.midi->pad (t, f, true))) app.engine.triggerPad (t, f);
                sequencer.padHit (t, f);
                selectTrack (t);
            }
            else
            {
                if (! (midi && app.midi->pad (t, 0.0f, false))) app.engine.releasePad (t);
                sequencer.padRelease (t);
            }
        };
        padModes.message = [this] (const juce::String& m)                                 // [padoct] SCALE held + selector
        {
            octaveMessage (m);
            if (currentId == PageId::SetScale || currentId == PageId::Plugin) repaint();   // the pads' note names / NOTES > OCTAVE
        };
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
        app.engine.setMuteRing (! app.settings.muteCut);                             // [ringout] UTILITY MUTE
        sequencer.setSceneKeys ((Sequencer::SceneKeys) app.settings.sceneKeys);        // [scenekeys] UTILITY SCENE KEYS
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
        fxanim::iconPicture() = [] (const char* tree) -> const image_t* { return fxicon_picture (fxicon_find (tree), 57, 0); };   // [fxicons3]
        fxanim::ownPicture() = &fx_own_picture;                                     // [fxanim] own icon files
        fxanim_set_dirty_hook ([] (void* sh, const image_t* im) { static_cast<Shell*> (sh)->renderer.imageChanged (im); }, this);     // [fxanim]
        skin_set_image_dirty_hook ([] (void* sh, const image_t* im) { static_cast<Shell*> (sh)->renderer.imageChanged (im); }, this);   // [assetsday]
        app.setPlaying = [this] (bool on) { setPlaying (on); };
        app.pluginTransport = [this] (bool play)                                    // [transportctl] a plug-in's
        {                                                                           // request = a press + release
            if (quitSwallow) return;                                                // of the PLAY / STOP button
            const char* b = play ? "play" : "stop";
            panelButton (b, true); panelButton (b, false);
        };
        pages[PageId::Home] = std::make_unique<HomePage> (app);
        pages[PageId::Utility] = std::make_unique<UtilityPage> (app);
        pages[PageId::TrackMenu] = std::make_unique<TrackMenuPage> (app);        // [trackmenu]
        pages[PageId::Mixer] = std::make_unique<MixerPage> (app);                // [trackmenu]
        pages[PageId::TrackSetting] = std::make_unique<TrackSettingPage> (app);  // [trackmenu]
        trackmenu_model_default (&app.tm, &app.model);                           // [trackmenu]
        tracks::pushMuteSolo (app);                                              // [trackmenu] project mute/solo
        tracks::pushMaster (app);                                                // [trackmenu] master volume
        pushMasterChain();                                                       // [masterpage]
        mixtree::pushAll (app);                                                  // [mixout] buses
        trackmix::pushOutputs (app);                                             // [testerfix] OUT ASSIGN / HP CUE
        plugins = std::make_unique<PluginRack> (app);                            // [plugintrack] before the first
        app.plugins = plugins.get();                                             // pushTrackTypes (it syncs the rack)
        app.pluginsChanged = [this] { plugins->sync(); };
        plugins->patternOf = [this] { return app.seq != nullptr ? app.seq->currentPattern() : 0; };   // [instruments] lock tables
        sequencer.say = [this] (const juce::String& m) { sendHintText = m; sendHintUntil = app.nowSec() + 2.0; repaint (lenArea()); repaint (hintArea()); };   // [notelen]
        sequencer.instLocksChanged = [this] (int t) { plugins->publishLocks (t); };                      // [instlocks]
        pages[PageId::Plugin] = std::make_unique<PluginPage> (app);
        tracks::pushTrackTypes (app);                                            // [trackmenu] TRACK TYPE
        pages[PageId::TmSequence] = std::make_unique<TmSequencePage> (app);       // [sequencer]
        pages[PageId::SeqFull] = std::make_unique<TmSequencePage> (app, true);    // [tidy3]
        pages[PageId::Generate] = std::make_unique<GeneratePage> (app);           // [generate]
        pages[PageId::Xy] = std::make_unique<XyPage> (app);                       // [modmatrix] HOME > XY
        pages[PageId::Chords] = std::make_unique<ChordsPage> (app);               // [chords] TRACK MENU > SET SCALE > CHORDS
        pages[PageId::GlobalKey] = std::make_unique<GlobalKeyPage> (app);         // [globalkey] HOME > GLOBAL KEY
        pages[PageId::Master] = std::make_unique<MasterPage> (app);               // [masterpage] MASTER page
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
        { auto l = std::make_unique<LibraryPage> (app); library = l.get(); pages[PageId::Browse] = std::move (l); }  // [library] (was BrowsePage)
                                       // [project]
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
        padModes.pickEnd = [this] { if (current != nullptr && current->padsPick()) current->padsPickEnd(); };   // [restracks]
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
        // [stripsq] the strip squeezes a talking drum on the selected track (PITCH mode; UTILITY > PLAYING turns it off)
        auto instOn = [this] (int t) -> e16::Instrument* { auto* p = app.plugins != nullptr ? app.plugins->instrument (t) : nullptr; return p != nullptr ? e16clap::instrumentOf (p->clapPlugin()) : nullptr; };
        touchStrip.squeezeOf = [this, instOn] (int t, float& top) { auto* I = app.settings.stripSqueeze ? instOn (t) : nullptr; return I != nullptr ? I->stripParam (top) : -1; };
        touchStrip.squeezeTo = [instOn] (int t, float pos) { if (auto* I = instOn (t)) I->setStrip (pos); };
        touchStrip.squeezeRec = [this, instOn] (int t, int param, float v, bool moved)
        {   // REC + PLAY: the step being recorded keeps the hand's last place on it
            auto* I = instOn (t); const int s = I != nullptr ? sequencer.recordStepOf (t) : -1;
            if (s < 0 || param >= I->paramCount()) { stripRecStep = -1; return; }
            if (s == stripRecStep && (! moved || app.nowSec() - stripRecAt < 0.03)) return;
            stripRecStep = s; stripRecAt = app.nowSec();
            app.plugins->setLockTo (t, sequencer.currentPattern(), s, I->param (param).id, std::round (v * 10.0f) * 0.1f);
        };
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
        sequencer.prepareDrop = [this] { if (app.projects != nullptr) app.projects->prepareDrop(); };   // [scenekeys]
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
        if (app.projects != nullptr) app.projects->beforeSave = [this]
        {
            sequencer.flushToTree(); song.flushToTree(); plugins->saveAll();
            if (! ratesAsk && app.project != nullptr) ratefix::markForSave (app.project->tree);   // [stockrates]
        };   // [song] [plugintrack]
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
        clock.start (5, [this] { timerCallback(); });                    // [optui]
        if (app.havePanel) panel_set_wake_fd (clock.wakeFd());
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
        if (app.midi != nullptr) app.midi->link.xyOut.set (app.project != nullptr ? xyout::read (app.project->tree) : xyout::Settings {});   // [xyout]
        gkui::publish (app);                                             // [globalkey] the new project's tables, at once
        tracksChanged (true);
        lookAtRates();                                                   // [stockrates]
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
        pushMasterChain();                                               // [masterpage] (project-level: same values every scene)
        mixtree::pushAll (app, ! newProject);                            // [mixout] this scene's buses ([scenecut] a bus
                                                                         // effect of the same type keeps running)
        trackmix::pushOutputs (app);                                     // [testerfix] OUT ASSIGN / HP CUE (per scene)
        tracks::pushTrackTypes (app);
        gkui::dirty() = true;                                            // [globalkey] FOLLOW defaults follow the track types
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
        pushProjectChanged (newProject);                                 // [pushpage]
    }

    void show (PageId id)
    {
        if (inPush) { showPush (id); return; }                            // [pushpage]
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
        if (id == PageId::Utility) utilityPage()->enteredFrom (currentId);                  // [utilmenu] BACK's origin
        if (id == PageId::Master && currentId != PageId::Master && currentId != PageId::Utility && currentId != PageId::BpmQuantize && currentId != PageId::MasterKey) app.masterFrom = currentId;   // [masterpage] BACK = the opener
        current->leave();
        current = next;
        currentId = id;
        walker.hide();                                                    // [bigknob] our frame: shown again on a turn
        current->enter();
        fxanim::driver().pageShown();                                     // [fxanim] wait for the block to be drawn
        pushHost.tap.clear(); ++pushHost.pageGen;                         // [push2map] the Push DEVICE display follows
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
    // [faststart] the splash has ended (Main.cpp): the LCD and lamp brightness of the settings now, not in the middle of
    // its animation (the Shell is built while it runs)
    void splashEnded() { if (! screenOurs) { screenOurs = true; applySystem(); } }
    // [ember16-612] the CPU path without X (Linux 6.12): Shell::paint into memory, copied to /dev/fb0 (FbView.h)
    bool startFb()
    {
        fbv = std::make_unique<FbView>();
        if (! fbv->start ([this] (juce::Graphics& g) { paint (g); }))
        {
            logLine ("display: no framebuffer: " + fbv->why);
            fbv.reset();
            return false;
        }
        return true;
    }
    bool onFb() const { return fbv != nullptr; }
    // [gpu] every repaint of the Shell and its pages comes here (pages via app.repaint): with the GPU there is no
    // window, so JUCE paints nothing and our own damage list is used
    // [saver] asleep, nothing of the page shows: what it asks for is dropped (waking paints all of it), so the unit rests
    bool asleep() const { return ember.covers (app.nowSec()); }
    void repaint() { if (inPush) { side.dirty = true; return; } if (asleep()) return; busyAt = app.nowSec(); countRepaint ({ 0, 0, 800, 480 }); if (gpu) gpu->damageAll(); else if (fbv) fbv->damageAll(); else juce::Component::repaint(); }
    void repaint (juce::Rectangle<int> r) { if (inPush) { side.dirty |= r.getBottom() > 391; return; } if (asleep()) return; if (r != CpuMeter::area()) busyAt = app.nowSec(); countRepaint (r); if (gpu) gpu->damage (r); else if (fbv) fbv->damage (r); else juce::Component::repaint (r); }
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
        if (! theme_frame_pass (theme_get()) || renderer.gpuMode() || emergency_active() || ember.covers (app.nowSec())) { paintContent (g); return; }
        const auto clipR = g.getClipBounds().getIntersection (getLocalBounds());
        if (clipR.isEmpty()) return;
        if (themeBuf.getWidth() != getWidth() || themeBuf.getHeight() != getHeight())
            themeBuf = juce::Image (juce::Image::ARGB, getWidth(), getHeight(), true, juce::SoftwareImageType());
       #if ! SP16_PLAT_STOCK
        // [fb612] the 6.12 CPU path paints a list of boxes (FbView): paint and recolour those, not their bounding box
        // (the HOME meter + the dock = most of the screen as one box)
        if (const auto* rl = fb612::region(); rl != nullptr && rl->getBounds() == g.getClipBounds())
        {
            {
                juce::Graphics lg (themeBuf);
                lg.reduceClipRegion (*rl);
                lg.fillAll (juce::Colours::black);
                paintContent (lg);
            }
            std::vector<uint32_t> row ((size_t) clipR.getWidth());
            for (const auto& r0 : *rl)
            {
                const auto r = r0.getIntersection (getLocalBounds());
                if (r.isEmpty()) continue;
                juce::Image::BitmapData bd (themeBuf, r.getX(), r.getY(), r.getWidth(), r.getHeight(), juce::Image::BitmapData::readWrite);
                for (int y = 0; y < r.getHeight(); ++y)
                {
                    auto* lp = reinterpret_cast<juce::PixelARGB*> (bd.getLinePointer (y));
                    for (int x = 0; x < r.getWidth(); ++x) row[(size_t) x] = lp[x].getInARGBMaskOrder();
                    theme_map_row (row.data(), r.getWidth());
                    for (int x = 0; x < r.getWidth(); ++x)
                    {
                        const uint32_t v = row[(size_t) x];
                        lp[x].setARGB (255, (juce::uint8) (v >> 16), (juce::uint8) (v >> 8), (juce::uint8) v);
                    }
                }
            }
            g.drawImageAt (themeBuf, 0, 0);
            return;
        }
       #endif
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
        if (emergency_active())                                          // [emergency] own_assets missing / damaged
        {
            renderer.frameStart();
            renderer.run (g, [] (emit_fn e, void* c) { emergency_walk (e, c); });
            return;
        }
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        ft_page_name ((int) currentId, current->title()); ft_paint_begin ((int) currentId);   // [pretest] frame timing
        if (ember.covers (app.nowSec())) { renderer.frameStart(); saverPaint (g); ++paints; ft_paint_end(); return; }      // [saver] nothing of the page shows
        renderer.frameStart();                                           // [assetsday] the text-contrast grounds start over
        if (skin_day()) renderer.fill (g, g.getClipBounds(), juce::Colours::black);   // [ownassets] DAY: the screen's ground (light)
        plugui::tellThumbs (renderer);                                    // [plaits-screen]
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
        if (clockShown >= 0 && g.getClipBounds().intersects (clockArea()))             // [clock] HH:MM, dim, left of the
        {                                                                                // CPU meter (or of the lamps without it)
            const auto r = clockArea();
            std::snprintf (clockText, sizeof clockText, "%s", timecore::hhmm (nettime::Clock::get().localNow()).c_str());
            renderer.run (g, [this, r] (emit_fn e, void* c)
            {
                draw_op_t o {};
                o.kind = OP_TEXT; o.text = clockText; o.x = r.getX(); o.y = 21; o.w = r.getWidth(); o.h = 17; o.clip_y = 6;
                o.align = 2; o.size = 14; o.xscale = 85; o.argb = 0xff5a6973u;           // the CPU meter's label grey and font
                e (c, &o);
            });
            if (pageVeiled()) renderer.fill (g, r, juce::Colour (0x99000000u));          // [uipolish] veiled with the page
        }
        if (jamShown >= 0 && g.getClipBounds().intersects (jamArea()))                 // [jamrec]
        {
            const auto r = jamArea();
            std::snprintf (jamText, sizeof jamText, "JAM %s", jam::timeText (jamRec.length()).toRawUTF8());
            renderer.fill (g, r, juce::Colour (0xff080c08));                              // over the end of a long title
            renderer.run (g, [this, r] (emit_fn e, void* c)
            {
                draw_op_t o {};
                o.kind = OP_TEXT; o.text = jamText; o.x = r.getX(); o.y = 21; o.w = r.getWidth() - 2; o.h = 17; o.clip_y = 6;
                o.align = 2; o.size = 14; o.xscale = 85; o.argb = 0xffff5a50u;
                e (c, &o);
            });
            if (pageVeiled()) renderer.fill (g, r, juce::Colour (0x99000000u));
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
        else if (const auto sct = sequencer.sceneChoiceText (true); sct.isNotEmpty() && lenShown() && g.getClipBounds().intersects (hintArea()))
        {   // ends 4 px before the KEY item: clear of "HOME > TRACK MENU > SEQUENCE" (to x 265)
            // [scenekeys] a chosen scene stays here until its pattern is picked and plays (the centre readout goes after 2 s)
            const juce::Font f (juce::FontOptions (shellFont).withPointHeight (13.0f).withHorizontalScale (0.85f).withFeatureDisabled ("kern"));
            const int w = juce::jmin (215, juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, sct)) + 6);
            renderer.fill (g, juce::RectangleList<int> (juce::Rectangle<int> (396 - w, 2, w + 2, 22)), juce::Colour (0xff080c08));
            renderer.run (g, [&] (emit_fn e, void* c)
            {
                draw_op_t o {};
                o.kind = OP_TEXT; o.text = sct.toRawUTF8(); o.x = 396 - w; o.y = 21; o.w = w; o.h = 17; o.clip_y = 6;
                o.size = 13; o.xscale = 85; o.align = 2; o.argb = 0xffe8a23au;
                e (c, &o);
            });
        }
        // [uipolish] user 2026-12-07: the LENGTH / loop / BARS readout moved from the status bar to the middle of the
        // screen, a persistent semi-transparent box over the page while a mode shows it (LENGTH, TRACK LENGTH, the bar
        // group of a long pattern); not over popups / the calibration screen. Full form everywhere (room no longer
        // depends on the breadcrumb).
        if (const float k = octOn && lenShown() ? lenAlpha() : 0.0f; k > 0.0f)            // [padoct]
        {
            if (g.getClipBounds().intersects (octArea())) renderer.run (g, [this, k] (emit_fn e, void* c) { walkOctave (e, c, k); });
        }
        else if (const float k = lenShown() ? lenAlpha() : 0.0f; k > 0.0f && lenText.isNotEmpty() && g.getClipBounds().intersects (lenArea()))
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
        if (ember.on()) saverPaint (g);                                               // [saver] falling asleep, waking: over the page
        ++paints;
        paintMs += juce::Time::getMillisecondCounterHiRes() - t0;
        ft_paint_end();                                                               // [pretest] (present starts)
    }

    // [touch2] stock button feel (docs/TOUCH_AUDIT.md G1, UTILITY > PLAYING > TOUCH BUTTON RESPONSE): a Button target lights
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
        if (emergency_active()) return;                                   // [emergency] nothing to touch
        if (ember.covers (app.nowSec())) { userInput(); return; }         // [saver] a touch on the hidden page only wakes it (pads, knobs and buttons work at once)
        if (push2 != nullptr) push2->dropShiftLatch ("SP-16 screen touched");   // [push2nav] a touch is never SHIFT + touch
        if (quit.isOpen()) { if (quit.touch (e.x, e.y) == 2) { writeResume ("discarded", "quit without saving"); pretest::Quit::quitApp(); } return; }   // [pretest] modal ([powerdown] fallback copy)
        if (motionPop.kind != POP_NONE)                                                // [motionrec] CLEAR MOTION? CANCEL / OK
        {
            char key[64] = {};
            if (popup_hit (&motionPop, e.x, e.y, key, sizeof key))
            {
                if (ratesAsk)                                                              // [stockrates]
                {
                    if (juce::String (key) == "bt_1_p0001_genbtn") answerRates (false);
                    else if (juce::String (key) == "bt_2_p0001_genbtn") answerRates (true);
                    return;
                }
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
        if (jamShown >= 0 && jamArea().expanded (4).contains (e.x, e.y) && ! current->modal())   // [jamrec] the time: to STOP JAM
        { if (currentId != PageId::RenderAudio) show (PageId::RenderAudio); return; }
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
        if (emergency_active()) return;                                   // [emergency]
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
        if (emergency_active()) return;                                   // [emergency]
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
        if (! walkList (l) || (inPush && ! l.pageDraws)) return false;              // [pushpage] a walk nobody can see: the page's own selector instead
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
        if (! walkList (l) || (inPush && ! l.pageDraws)) return false;
        selSwallow = true;
        const int i = walker.pushIndex ((int) currentId, l);
        if (i < 0) { if (! l.pageDraws) selectorTurn (l.reversed ? -1 : 1); return true; }   // none shown: show it (no move)
        const auto it = l.item[i];
        if (inPush)                                                                 // [pushpage] a tap on Push's own page
        {
            if (! current->focusPush (it.id) && current->touch (it.r.x + it.r.w / 2, it.r.y + it.r.h / 2)) current->touchUp();
            return true;
        }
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
    push::Side side { nullptr };                                                  // [pushpage] (its pages go with ours)
    std::unique_ptr<PluginRack> plugins;                                            // [plugintrack] (destroyed before the pages)
    Page* current = nullptr;
    PageId currentId = PageId::Home;
    bool inPush = false, pushOwn = true;                                          // pushOwn false = Push mirrors the SP-16's page (tests)
    bool unitStale = false; double unitReadAt = -1.0; int unitKind = -1;          // Push changed something the SP-16's page may show
    push::AppHost pushHost { app, sequencer };                                    // [push2]
    std::unique_ptr<push::NetTransport> pushNet;                                   // [push2] (UTILITY PUSH 2 on)
    std::unique_ptr<push::Core> push2;
   #if defined (__linux__)
    std::unique_ptr<push::UsbHostTransport> pushUsb;                              // [push2] Home (a)
   #endif
    double pushInputSeen = -1e9;
    int pushOn = 0;
    // [osc] SP16-OSC (osc/OscServer.h): the server lives with the Shell, its socket thread (oscNet) only while UTILITY
    // OSC CONTROL is not OFF. oscPanel = OSC's keys / knobs / pads, merged into the 5 ms panel state like Push's.
    osc::Server oscSrv;
    push::Panel oscPanel { &AppContext::buttonIndex };
    std::unique_ptr<osc::Net> oscNet;                                              // after oscSrv: stopped first
    int oscRunMode = 0, oscRunPort = 0, oscFill = 0, oscClientsSeen = 0;
    bool oscXyAuto = false;                                                        // the pad was moved without /xy/touch
    double oscXyAt = 0.0;
    bool pushLocal = false;                                                       // [push2nav] the SP-16's own input this poll
    uint8_t rawPrev[PANEL_BUTTONS] {};                                            // [push2] the SP-16's own buttons, last poll
    const int scaleButton = juce::jmax (0, AppContext::buttonIndex ("scale"));      // [padoct]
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
        // [optui] what it looks at is all in the project's tree and the selected track: again when one of them changed
        const uint32_t gen = padModes.treeChanges();
        const bool look = ! loading && (gen != hintSeen || app.model.selected != hintSel);
        if (look) { hintSeen = gen; hintSel = app.model.selected; }
        if (const auto m = ! look ? juce::String() : sendHints.poll (app); m.isNotEmpty())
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
    // [padoct] OCTAVE while SCALE is held (user 2026-12-21: "doesn't come through clearly when I scan through"): a readout of its
    // own. Solid, always the same size and place: the voice, one big number, and where it sits between -4 and +4.
    bool octOn = false, octNone = false;                        // octNone: this track has no octave (DRUM MAP, THRU)
    int octVal = 0;
    static juce::Rectangle<int> octArea() { return { 230, 142, 340, 196 }; }
    juce::Rectangle<int> centreArea() const { return octOn ? octArea() : lenArea(); }
    void octaveMessage (const juce::String& m)                  // "BASS · OCTAVE -1" / "DRUM MAP · NO OCTAVE"
    {
        if (! octOn) repaint (lenArea());
        octOn = true; octNone = m.endsWith ("NO OCTAVE");
        octVal = octNone ? 0 : padoct::get (app, app.model.selected);
        lenText = m; lenUntil = app.nowSec() + kLenHold;
        repaint (octArea());
    }
    void octEnd() { if (octOn) { repaint (octArea()); octOn = false; } }   // another readout takes the middle
    void walkOctave (emit_fn e, void* c, float k) const
    {
        auto fade = [k] (juce::uint32 argb) { return (argb & 0x00ffffffu) | (juce::uint32) juce::roundToInt ((float) (argb >> 24) * k) << 24; };
        auto fill = [&] (int x, int y, int w, int h, juce::uint32 col) { draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = fade (col); e (c, &o); };
        auto text = [&] (const juce::String& t, int x, int y, int w, int size, juce::uint32 col)
        { draw_op_t o {}; const auto u = t.toStdString(); o.kind = OP_TEXT; o.text = u.c_str(); o.x = x; o.y = y; o.w = w; o.h = size; o.size = size; o.xscale = 90; o.align = 1; o.ellipsis = 1; o.argb = fade (col); e (c, &o); };
        const auto b = octArea();
        fill (b.getX(), b.getY(), b.getWidth(), b.getHeight(), 0xff0b0e11u);
        for (int s = 0; s < 2; ++s) { fill (b.getX(), s ? b.getBottom() - 2 : b.getY(), b.getWidth(), 2, 0xffced3deu); fill (s ? b.getRight() - 2 : b.getX(), b.getY(), 2, b.getHeight(), 0xffced3deu); }
        const auto dot = juce::String::fromUTF8 (" \xc2\xb7 ");
        text (lenText.upToFirstOccurrenceOf (dot, false, false), b.getX() + 12, b.getY() + 34, b.getWidth() - 24, 22, 0xffced3deu);
        if (octNone) { text ("NO OCTAVE", b.getX() + 12, b.getY() + 112, b.getWidth() - 24, 34, 0xffffffffu); return; }
        text (padoct::text (octVal), b.getX() + 12, b.getY() + 118, b.getWidth() - 24, 76, 0xffffffffu);
        text ("OCTAVE", b.getX() + 12, b.getY() + 141, b.getWidth() - 24, 15, 0xff9aa6b2u);
        for (int v = -padoct::kMax; v <= padoct::kMax; ++v)        // the nine steps; 0 stands taller, the current one lit
        {
            const bool on = v == octVal; const int x = b.getCentreX() + v * 34, h = on ? 18 : v == 0 ? 12 : 6;
            fill (x - (on ? 13 : 12), b.getBottom() - 15 - h, on ? 26 : 24, h, on ? 0xffffffffu : v == 0 ? 0xff6b7680u : 0xff3a434cu);
        }
    }
    juce::String lenLast;                                       // the readout as the sequencer gives it now ("" = none)
    bool lenPrimed = false;                                     // user 2026-12-08: no "BAR 1-4/8" at start-up / project load
    void lenTick()
    {
        const auto ro = lenShown() ? sequencer.lengthReadout (false) : juce::String();
        const double now = app.nowSec();
        if (! lenPrimed) { lenPrimed = true; lenLast = ro; return; }   // the first readout is taken silently
        if (ro != lenLast && lenLast.isEmpty() && ro.startsWith ("BARS "))
        {   // [uxsweep] a pattern that just became long (CHORDS WRITE TO PATTERN, a paste) is not announced: the page's
            // own message ("WROTE 7 CHORDS ...") sits in the same centre spot; BAR group changes after it still show
            lenLast = ro;
        }
        else if (ro != lenLast)
        {
            lenLast = ro;
            if (ro.isNotEmpty()) { octEnd(); lenText = ro; lenUntil = now + kLenHold; }
            else if (! octOn) lenUntil = juce::jmin (lenUntil, now);   // the mode ended: fade out from here
            repaint (centreArea());
        }
        else if (lenText.isNotEmpty() && now > lenUntil)
        {
            if (now - lenUntil < kLenFade + 0.05) repaint (centreArea());   // fading
            else { lenText = {}; repaint (centreArea()); octOn = false; }
        }
    }
    // [integrate] MASTER KEY status item (user 2026-11-26): every page with the stock status bar, left of the CPU meter;
    // not over popups (BPM/QUANTIZE, modal ones: their page is dimmed), TOUCH PANEL CALIBRATION or an opened app
    PageId keyBack = PageId::Home;
    juce::String keyShown { "?" };
    static juce::Rectangle<int> keyArea() { return { 399, 4, 96, 20 }; }
    // [clock] the status-bar clock: HH:MM right-aligned 4 px left of the CPU meter (x 498) or, without it, of MIDI IN
    // (x 606); only once the time is real (NTP this power cycle), never an estimate; not on the calibration screen
    // [jamrec] REC JAM: "JAM" and the running time in red where the clock is (which waits), on every page; a tap opens RENDER
    // AUDIO, where STOP JAM is. When it ends: a popup with the file, or why it stopped by itself
    jam::Recorder jamRec;
    int jamShown = -1; char jamText[16] {};
    juce::String jamLine1, jamLine2;
    juce::Rectangle<int> jamArea() const { return app.settings.cpuMeter ? juce::Rectangle<int> (414, 2, 82, 22) : juce::Rectangle<int> (518, 2, 82, 22); }
    void jamTick()
    {
        const int s = jamRec.running() && currentId != PageId::TouchCalibration ? (int) (jamRec.length() / jam::kRate) : -1;
        if (s != jamShown) { jamShown = s; repaint (juce::Rectangle<int> (414, 2, 82, 22)); repaint (juce::Rectangle<int> (518, 2, 82, 22)); }
        if (const auto e = jamRec.finished(); e != jam::End::None) jamEnded (e, true);
    }
    void jamEnded (jam::End e, bool say)
    {
        const auto f = jamRec.file();
        const auto name = f.getFileName() + (jamRec.parts() > 1 ? "  (" + juce::String (jamRec.parts()) + " files)" : juce::String());
        const char* const why = e == jam::End::DriveFull ? "The USB drive is full." : e == jam::End::WriteError ? "The USB drive stopped answering." : e == jam::End::CannotOpen ? "Cannot write to the USB drive." : "";
        logLine ("jam: ended" + juce::String (*why ? " (" : "") + why + (*why ? ")" : "") + ", " + jam::timeText (jamRec.length()) + ", " + f.getFullPathName()
                 + (jamRec.lostFrames() > 0 ? ", " + juce::String (jamRec.lostFrames()) + " frames silent (drive too slow)" : juce::String()));
        if (! say || usbPop.kind != POP_NONE) return;
        jamLine1 = e == jam::End::Stopped ? "Saved on the USB drive (" + jam::timeText (jamRec.length()) + "):" : juce::String (why);
        jamLine2 = f == juce::File() ? juce::String() : e == jam::End::Stopped ? name : "Kept so far: " + name;
        std::memset (&usbPop, 0, sizeof usbPop);
        usbPop.kind = POP_MESSAGE; usbPop.title = "REC JAM"; usbPop.buttons[0] = "OK";
        usbPop.lines[0] = jamLine1.toRawUTF8(); usbPop.lines[1] = jamLine2.toRawUTF8();
        if (e == jam::End::Stopped && jamRec.lostFrames() > 0) usbPop.lines[2] = "The drive was too slow: it has short gaps.";
        repaint();
    }
    // standby, USB STOP, quit: the file is closed before the drive is
    void closeJam (const char* why)
    {
        if (! jamRec.busy()) return;
        const bool ok = jamRec.stopNow (6000);
        logLine (juce::String ("jam: stopped for ") + why + (ok ? "" : ", NOT closed in time"));
        if (const auto e = jamRec.finished(); e != jam::End::None) jamEnded (e, false);
    }
    juce::Rectangle<int> clockArea() const { return app.settings.cpuMeter ? juce::Rectangle<int> (444, 4, 50, 20) : juce::Rectangle<int> (548, 4, 50, 20); }
    long long clockShown = -1; bool clockCpu = false; char clockText[16] {};
    void clockTick()
    {
        auto& c = nettime::Clock::get();
        const long long k = app.settings.showClock && ! jamRec.running() && c.synced() && currentId != PageId::TouchCalibration ? c.now() / 60 : -1;
        if (k == clockShown && clockCpu == app.settings.cpuMeter) return;
        repaint (juce::Rectangle<int> (444, 4, 50, 20)); repaint (juce::Rectangle<int> (548, 4, 50, 20));
        clockShown = k; clockCpu = app.settings.cpuMeter;
    }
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
    // [globalkey] the KEY / ON / WRITTEN IN to the engine every 100 ms (a KEY from BPM/QUANTIZE, the popup or PRO DJ LINK:
    // the engine plays it from the next bar); the whole tables (scene / pattern keys, FOLLOW / MODE: a track type or SET
    // SCALE change moves a FOLLOW default) when a page marked them, and once a second anyway
    uint32_t gkSeen = 0xffffffffu, gkPublished = 0xffffffffu; bool gkOn = false;                 // [optui] PadModes::treeChanges
    uint32_t keySeen = 0xffffffffu, hintSeen = 0xffffffffu; int hintSel = -1;
    void gkTick()
    {
        if (app.project == nullptr) return;
        // [optui] the tree is read again only when it changed: the KEY at once, the whole tables within the second; the generators'
        // own state (a key edited on a plug-in's screen) every 100 ms while GLOBAL KEY is on, else once a second
        const uint32_t gen = padModes.treeChanges();
        const bool on = gen != gkSeen || gkOn ? (gkOn = gkey::isOn (app.project->tree)) : false;
        if (gkui::dirty() || (on && gen != gkPublished && due (200, 10))) { gkui::publish (app); gkPublished = gen; }
        else if (gen != gkSeen) gkey::publishCfg (app.project->tree, app.engine.globalKey());
        if (on || gen != gkSeen || due (200, 10)) gkplug::tick (app);        // generators: their own key params / engines
        gkSeen = gen;
    }
    void keyTick()
    {
        const uint32_t gen = padModes.treeChanges();
        if (gen == keySeen) return;                                          // [optui]
        keySeen = gen;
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
    // [masterpage] the MASTER page's chain settings of this project (EMBER16 side data; none = off) to the engine
    void pushMasterChain() { app.engine.bus().master.set (app.project != nullptr ? mastertree::read (app.project->tree) : mix::MasterSettings {}); }
    bool showsHomeHeader (PageId id) const
    {
        return (id == PageId::ModFull && app.modFrom == PageId::Xy)              // [modmatrix] HOME > XY > MOD: PROJECT etc.
            || id == PageId::Home || id == PageId::Utility || id == PageId::Mixer || id == PageId::TrackSetting
            || id == PageId::AtSetting                                               // [mod]
            || id == PageId::StripUser1 || id == PageId::StripUser2                 // [tracktypes]
            || id == PageId::Arranger || id == PageId::SceneManager                  // [song]
            || id == PageId::OutputSetting || id == PageId::MixFx                    // user 2026-12-11: PROJECT dead on OUTPUT SETTING
            || id == PageId::Master                                                  // [masterpage]
            || id == PageId::Xy;                                                     // [modmatrix]
    }
    panel_state_t prev {};
    bool padDown[16] {};
    mod::AtUi atUi;                                                                // [mod]
    strip::TouchStrip touchStrip;                                                  // [tracktypes]
    float padVel[16] {};                                                           // [tracktypes] REPEAT re-hits
    size_t lastPeers = 0;
    int paints = 0, ticks = 0;
    double lastTickAt = 0.0;                                                     // [optui]
    int lastRingSpares = 0, lastRingOuts = 0;                                    // [locks] RING log
    double paintMs = 0;

    // [optui] 5 ms ticks while anything happens; one every 20 ms after a second in which nothing did: stopped, no input held or
    // touched, nothing repainted but the CPU number, no Push / OSC / project job. A touched control (panel.c writes the
    // wake descriptor), and whatever a tick finds, brings the 5 ms back at once.
    static constexpr int kTickMs = 5, kQuietStep = 4;
    UiClock clock;
    double busyAt = 0.0;
    int step = 1;                                                                    // 5 ms ticks this call stands for
    bool due (int every, int phase = 0) const                                        // one of them is tick `phase` of `every`
    {
        for (int i = 0; i < step; ++i) if ((ticks + i) % every == phase) return true;
        return false;
    }
    // [optui] nothing on: the first seconds after the start, or a quiet spell (not while playing: core 0 is then full)
    bool warm = true; unsigned warmGen = 0; int warmIcon = 0; bool shaped = false;
    bool mayWarm (double now) const { return firstPicture && ! app.engine.isPlaying() && ! app.engine.isCountingIn() && now - inputAt > 0.3; }
    double inputAt = 0.0;                                                            // the last touch / button (userInput)
    // the dock as drawn is copied for Push / OSC (every op of every paint looked at): only while one of them is there to read it
    bool tapForced = false;                                                          // tests: always
    void tapDock()
    {
        const bool want = tapForced || (push2 != nullptr && push2->connected() && ! ownPage()) || (oscNet != nullptr && oscSrv.clientCount.load (std::memory_order_relaxed) > 0);
        if (want == (renderer.dockTap != nullptr)) return;
        renderer.dockTap = want ? &pushHost.tap : nullptr;
        pushHost.tap.clear();
        if (want) repaint();                                                        // filled by the next picture
    }
    void pace (double now)
    {
        const bool run = app.engine.isPlaying() || app.engine.isCountingIn() || app.engine.isWaitingForDownbeat()
                         || (push2 != nullptr && push2->connected()) || oscNet != nullptr || ! firstPicture || quit.shown() || standingBy || standbyWaiting != nullptr
                         || (app.projects != nullptr && app.projects->busy()) || (app.samplingBusy && app.samplingBusy()) || sequencer.isRecording();
        bool held = (app.panel.strip_value & 0x8000) != 0 || (app.panel.n_touch > 0 && juce::jmin (app.panel.touch[app.panel.n_touch - 1].x, app.panel.touch[app.panel.n_touch - 1].y) > PANEL_TOUCH_IDLE);
        for (int i = 0; i < 16 && ! held; ++i) held = app.panel.pad_on[i] != 0;      // a finger on a pad: its aftertouch is read every 5 ms
        static const int pw = AppContext::buttonIndex ("power");                    // (reads 1 all the time on the unit)
        for (int i = 0; i < PANEL_BUTTONS && ! held; ++i) held = app.panel.buttons[i] != 0 && i != pw;
        if (run || held || touchStrip.busy()) busyAt = now;
        const bool quiet = clock.wakeFd() >= 0 && app.havePanel && now - busyAt > 1.0;
        panel_wake_enable (quiet ? 1 : 0);
        clock.setPeriod (quiet ? kTickMs * kQuietStep : kTickMs);
    }

    LibraryPage* library = nullptr;                                                  // [library]
    void timerCallback()
    {
        app.tickNow = 0.0;
        const double tickAt = app.nowSec();
        app.tickNow = tickAt;                                                        // [optui] one clock reading per tick (a system call on the unit)
        struct EndTick { AppContext& a; ~EndTick() { a.tickNow = 0.0; } } endTick { app };
        step = clock.periodMs() > kTickMs && tickAt - lastTickAt > 0.0125 ? kQuietStep : 1;
        lastTickAt = tickAt;
        pushTick();                                                                  // [push2] before the panel merge
        oscTick();                                                                   // [osc] likewise
        tapDock();                                                                   // [optui]
        if (app.havePanel) pollPanel();
        monitor.tick (app.nowSec());                                                     // [pretest] 5 s frame / temp line
        tickSystem();                                                                // [system]
        updateSync();
        if (app.engine.isPlaying() != (app.model.playing != 0) && ! app.engine.isCountingIn()) showTransport (app.engine.isPlaying());   // [system] count in   // started/stopped from outside
        sequencer.tick (app.nowSec(), app.havePanel);                                // [sequencer] steps, lamps, position
        padModes.tick (app.nowSec(), app.havePanel);                                 // [pads] pad lamps, mute display
        if (cpuMeter.tick (app.engine, app.nowSec()) && app.settings.cpuMeter) repaint (CpuMeter::area());   // [pads]
        app.loadPct = cpuMeter.loadPct();                                            // [plaits-screen]
        if (due (20)) { jamTick(); clockTick(); }                                            // [clock]
        if (app.midi != nullptr) updateMidiIcons (app.nowSec());                    // [midiicons]
        if (due (20) && library != nullptr && current != library) library->readAhead (app.nowSec(), app.engine.isPlaying());   // [library]
        if (due (20)) keyTick();
        if (due (20, 10)) gkTick();                                              // [globalkey]
        if (due (5)) djKeyTick();                                             // [djkey]                                              // [integrate] KEY status item
        if (due (40, 7)) sendHintTick();                                         // [lfosend] every 200 ms
        if (due (6, 3)) lenTick();                                               // [uipolish] ~33 checks a second
        midiIn.tick (app, &sequencer, currentId == PageId::SamplingEdit || currentId == PageId::LiveSampling || (app.samplingBusy && app.samplingBusy()),   // [midiincc]
                     [this] (uint32_t mask) { if ((mask >> (app.model.selected & 15) & 1u) || currentId == PageId::Home || currentId == PageId::Mixer) current->midiEdited(); });
        const PageId tickFrom = currentId;
        current->tick();
        pushSideTick (currentId != tickFrom && push2 != nullptr && push2->inputAt() > pushHost.lastLocalInput);                                                              // [pushpage]
        plugins->tick();                                                             // [plugintrack] scans, timers, callbacks
        if (plugnotes::capture().tick (app)) current->midiEdited();                  // [plugnotes] CAPTURE: notes -> steps
        tracks::runPluginPending (app);                                              // [plugintype] a SELECT PLUGIN pick
        // [lfoanim] not on the LFO full page: it drives its own picture from the same LFO watch (the tile's driver would
        // keep switching the watch off there, its block never draws)
        fxanim::driver().tick (app, std::strncmp (current->title(), "TRACK MENU", 10) == 0 && currentId != PageId::LfoFull, cpuMeter.loadPct(),   // [fxanim]
                               [this] (juce::Rectangle<int> r) { repaint (r); });
        if (due (4) && app.tm.home != nullptr && std::strncmp (current->title(), "TRACK MENU", 10) == 0
            && currentId != PageId::LfoFull                                          // [lfoanim] no strip there (it sat in the
            && tracks::refreshStrip (app))                                           // graph: every step forced a full paint)                                           // [seqmarks] stock re-reads the strip's
            repaint (juce::Rectangle<int> (28, 338, 744, 30));
        if (under != nullptr) under->tick();                                         // [tidy2] the take keeps running
        if (due (8, 3)) app.engine.fxHost().collect();                                               // [fxframe] free retired FX
        if (const int sb = app.engine.fxHost().sparesBuilt; sb != lastRingSpares) { lastRingSpares = sb; logLine ("FX: RING spare units built " + juce::String (sb)); }   // [locks]
        if (due (400)) if (const int ro = app.engine.fxHost().ringOutCount(); ro != lastRingOuts) { lastRingOuts = ro; logLine ("FX: RING hand-overs " + juce::String (ro)); }
        if (due (8, 7)) app.engine.bus().collect();                                                  // [mixout]
        mixtree::tick (app, padModes.treeChanges());                                                         // [mixout] analog filter controls
        panelprobe::tick (app.nowSec());                                             // [dsfprobe]
        {   // [metertheme] meters: Ableton blue while following Link, EMBERLINE ember while sending; both = ember bar +
            // blue peak marker
            const bool following = app.engine.isLinkFollowing(), ember = app.engine.emberlineSending();
            const int body = ember ? 2 : following ? 1 : 0, peak = following ? 1 : body;
            if (body != g_meter_body || peak != g_meter_peak) { meter_theme_set (body, peak); repaint(); }
        }
        if (app.ableton != nullptr && due (50))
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
        if (warmGen != skin_generation()) { warmGen = skin_generation(); warm = true; }
        if (warm && ! shaped && shellFont != nullptr && mayWarm (tickAt))                                    // [optui] JUCE's first text measurement sets up its font: the
        {                                                                            // first letter in SAVE AS, the first LENGTH readout took it
            shaped = true;
            (void) juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (shellFont).withPointHeight (19.0f).withHorizontalScale (0.9f).withFeatureDisabled ("kern")), "A");
        }
        else if (warm && mayWarm (tickAt)) warm = skin_warm() != 0 || utility_icon_picture (warmIcon++) != nullptr;   // [optui] what the pages will need, 1 step a tick
        if (gpu) gpuTick();                                                          // [gpu]
        else if (fbv) fbv->tick (app.nowSec(), cpuMeter.loadPct(), app.haveAudio ? audio_xruns() : 0);   // [ember16-612]
        if (! firstPicture) watchFirstPicture();                                     // [faststart]
        const int was = ticks;
        ticks += step;
        const bool alive = ticks / 2000 != was / 2000;                               // every 10 s
        pace (tickAt);                                                               // [optui]
        if (alive)
            logLine ("alive: paints " + juce::String (paints) + " avg paint ms " + juce::String (paintMs / juce::jmax (1, paints), 2)
                     + " audio blocks " + juce::String ((juce::int64) (app.haveAudio ? audio_blocks() : 0))
                     + " xruns " + juce::String ((juce::int64) (app.haveAudio ? audio_xruns() : 0))
                     + " capture xruns " + juce::String ((juce::int64) audio_capture_xruns()) + " glitches " + juce::String ((juce::int64) audio_capture_glitches())   // [sampling]
                     + " " + cpuMeter.takeLog()                                                         // [pads]
                     + " reopens " + juce::String ((juce::int64) (audio_reopens (0) + audio_reopens (1) + audio_reopens (2) + audio_reopens (3)))   // [pretest]
                     + " " + vban::sessionAlive());                                                     // [netpace]
        if (alive)                                                       // [unitfix] panel / strip readers,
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
        if (alive)                                                       // [opt] what the gates / caches saved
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
    std::unique_ptr<FbView> fbv;                                             // [ember16-612]
    void gpuTick()
    {
        if (! gpu->failed())
        {
            // [picture] not under a popup (its frame would lose the theme), and NIGHT dims the picture as everything
            const auto* pp = currentId == PageId::Plugin && lenShown() && theme_get() != THEME_NIGHT ? dynamic_cast<PluginPage*> (current) : nullptr;
            gpu->picture (ember.covers (app.nowSec()) ? juce::Rectangle<int> (0, 0, SCREEN_W, SCREEN_H) : pp != nullptr ? pp->pictureBox() : juce::Rectangle<int>());   // [saver]
            gpu->tick (app.nowSec(), cpuMeter.loadPct(), app.haveAudio ? audio_xruns() : 0, ! warm && mayWarm (app.nowSec()));
            return;
        }
        logLine ("gpu: FAILED (" + gpu->reason() + "): falling back to the normal drawing");
        gpuprobe::forget();                                                  // [gpu] the next start probes again
        gpu->stop();
        gpu.reset();
        if (PLAT_DISPLAY_SW_PRESENT && startFb()) { repaint(); return; }     // [ember16-612] no X: the framebuffer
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


    // one panel button edge (pollPanel; [transportctl] a plug-in's PLAY / STOP press comes through here as well)
    void panelButton (const char* n, bool down)
    {
        logLine (juce::String ("button ") + n + (down ? " down" : " up"));
        if (padModes.button (n, down, app.held ("shift"))) return;    // [pads] TRACK MUTE SLICE SCALE MODE HOLD
        focusDirty = true;                                               // [bigknob] the page may change: resync below
        if (! std::strcmp (n, "selector") && selectorPush (down)) return;   // [bigknob] focus walk push
        if (down && ! std::strcmp (n, "back") && ! app.held ("shift") && sequencer.clearHeldStepLocks() >= 0)   // [testerfix] hold
        { repaint(); return; }                                     // a step + BACK = clear that step's locks
        if (! std::strcmp (n, "back") && (down ? (lenBackUp = sequencer.leaveLength()) : std::exchange (lenBackUp, false)))
        { repaint(); return; }                                     // [lengthfix] BACK leaves LENGTH / TRACK LENGTH (ours;
                                                                     // stock 1.60 BACK does not); its release is ours too
        if (current->button (n, down)) return;                     // the page first
#ifndef SP16_TEST_FAKE_CDJ
        if (sequencer.button (n, down, app.held ("shift"))) return;  // [sequencer] steps, BAR, PATTERN, SCENE, REC
#else
        if (std::strcmp (n, "rec") && sequencer.button (n, down, app.held ("shift"))) return;
#endif
        if (! down) return;
        if (! std::strcmp (n, "play")) setPlaying (true);
        else if (! std::strcmp (n, "stop"))
        {   // [stopkill] STOP while stopped (the unit's STOP, Push, OSC: all press "stop" here) = ALL SOUND OFF; the first
            // STOP stays as it was (an external MIDI STOP never comes here: tails ring as before)
            const bool wasStopped = ! app.engine.isPlaying() && ! app.engine.isCountingIn();
            setPlaying (false);
            if (wasStopped) allSoundOff();
        }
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

    void pollPanel()
    {
        const PageId pollFrom = currentId;                                          // [pushpage]
        panel_state_t ps;
        panel_take (&ps);
        if (push2 != nullptr)                                                        // [push2] Push = a second panel
        {
            bool local = ps.n_pad_events > 0 || ps.n_touch > 0;                      // the SP-16's own input (screen follow, [push2nav] touch too),
            for (int i = 0; i < PANEL_BUTTONS && ! local; ++i) local = ps.buttons[i] != rawPrev[i];   // before the merge
            for (int i = 0; i < 7 && ! local; ++i) local = ps.enc_delta[i] != 0;
            std::memcpy (rawPrev, ps.buttons, sizeof rawPrev);
            if (local) pushHost.lastLocalInput = app.nowSec();
            pushLocal = local;                                                       // [push2nav]
            side.in = {};
            push2->panel.merge (ps, ownPage() ? &side.in : nullptr);                 // [pushpage]
        }
        if (oscNet != nullptr || oscPanel.active()) oscPanel.merge (ps);             // [osc] OSC = a third panel (after Push's
        app.panel = ps;                                                              // local-input test: not the SP-16's own)
        if (push2 != nullptr && push2->shiftLatched())                              // [push2nav] Page > latched the SHIFT
        {                                                                            // layer: app.panel only (no edge, never
            static const int si = AppContext::buttonIndex ("shift");                        // the quit poll); the SP-16's own panel
            if (pushLocal && ! ownPage()) push2->dropShiftLatch ("SP-16 panel used");               // used = the layer is dropped
            else if (si >= 0) (ownPage() ? side.in : app.panel).buttons[si] = 1;
        }
        if (ownPage() && push2->panel.needsShift())                                  // [pushpage] Shift + Record = SP-16 SHIFT + TRACK ...
        {
            static const int si = AppContext::buttonIndex ("shift");
            if (si >= 0) app.panel.buttons[si] = 1;
        }
        if (push2 != nullptr && push2->panel.shiftLayerThisPoll())                  // [push2] DEVICE bank 2: SHIFT held for
        {                                                                            // this poll's knobs, never a SHIFT edge
            static const int si = AppContext::buttonIndex ("shift");
            if (si >= 0) (ownPage() ? side.in : app.panel).buttons[si] = 1;
        }
        {                                                                            // [pretest] SHIFT + BACK 2 s: quit
            static const int si = AppContext::buttonIndex ("shift"), bi = AppContext::buttonIndex ("back");
            const auto act = quit.poll (si >= 0 && ps.buttons[si], bi >= 0 && ps.buttons[bi], app.nowSec(),
                                        [this] { return ! emergency_active() && app.projects != nullptr && app.projects->isModified(); },
                                        [this] { return (app.projects != nullptr && app.projects->busy()) || (app.samplingBusy && app.samplingBusy()); });
            if (act == pretest::Quit::QuitNow) { pretest::Quit::quitApp(); prev = ps; return; }
            quitSwallow = act == pretest::Quit::Swallow;                             // buttons dropped, touch goes on
            if (emergency_active()) { prev = ps; return; }                          // [emergency] SHIFT + BACK only
#ifdef SP16_TEST_CRASH_KEY
            static const int hi = AppContext::buttonIndex ("home");
            if (si >= 0 && hi >= 0 && ps.buttons[si] && ps.buttons[hi]) pretest::Monitor::crashNow();   // test builds
#endif
#ifdef SP16_TEST_STANDBY_KEY
            {                                                                        // [grainpower] test builds: SHIFT +
                static const int mi = AppContext::buttonIndex ("mode");                     // MODE = the POWER button (the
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
            static const int pw = AppContext::buttonIndex ("power");
            if (pw >= 0 && power.feed (ps.buttons[pw], app.nowSec())) goStandby ("POWER button");
            static const int us = AppContext::buttonIndex ("usb_stop");                     // [powerdown] USB STOP held 1.5 s
            mixtree::lampState().stopHeld = us >= 0 && ps.buttons[us] != 0;                  // [usblamp] it flashes until the drive can go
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
            if (ps.buttons[i] == prev.buttons[i] || quitSwallow) continue;   // [pretest] quitSwallow
            const char* n = panel_button_name (i);
            if (n[0] == '?') continue;
            panelButton (n, ps.buttons[i] != 0);
        }
        // [pads audit] pads as stock senses them (src/padsense.h, per 3 ms RX frame: the unit's calibration, PAD
        // THRESHOLD / SENSITIVITY / CURVE, press / release debounce); every press and release in order
        for (int e = 0; e < ps.n_pad_events; ++e)
        {
            const int i = ps.pad_events[e].pad;
            if (i < 0 || i > 15) continue;
            if (ps.pad_events[e].down && ! padDown[i])
            {
                int pv = push2 != nullptr ? push2->panel.velocity (e) : -1;          // [push2] Push's own velocity
                if (pv < 0) pv = oscPanel.velocity (e);                              // [osc] an OSC pad's velocity
                const int vel = pv >= 0 ? pv : padsense_velocity (ps.pad_events[e].value);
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
            mod::PadKeys keys; padModes.padKeys (keys);                              // [atpoly] SCALE pads: each its own keys
            atUi.poll (app, ps, padDown, padTrack, padModes.treeChanges(), pushHost.at, push2 != nullptr ? pushHost.nAt : 0, &keys);   // [pushat] + Push's pads
        }
        {                                                                            // [pushpage] Push's strip works Push's track (and lets go there)
            // (a value kept by HOLD or still running back stays Push's until the SP-16's own strip is touched)
            const bool finger = ownPage() && push2->panel.stripHeld();
            pushStrip = finger || (ownPage() && pushStrip && touchStrip.busy() && (ps.strip_value & 0x8000) == 0);
            const bool push = pushStrip || stripWas;
            stripWas = finger;
            const int sel = app.model.selected;
            if (push) app.model.selected = side.selected;
            touchStrip.poll (app, ps, padDown);                                      // [tracktypes] touch strip
            app.model.selected = sel;
        }
        if (ps.enc_delta[6] != 0 && ps.buttons[scaleButton] && padModes.scaleTurn (ps.enc_delta[6]))   // [padoct] SCALE held: the pads' octave,
        { ps.enc_delta[6] = 0; ps.enc_fast[6] = 0; ps.enc_fast_n[6] = 0; }                             // before the walk and the page
        if (ps.enc_delta[6] != 0 && selectorTurn (ps.enc_delta[6])) { ps.enc_delta[6] = 0; ps.enc_fast[6] = 0; ps.enc_fast_n[6] = 0; }   // [bigknob]
        current->encoders (ps);
        // [bigknob] after buttons / touches, and while our frame is shown every 10th poll (50 ms): a page may change its view
        // a little after the input (the SELECT FX picker opens on the next tick)
        if (focusDirty || (walker.shown && ++focusPoll >= 10)) { focusDirty = false; focusPoll = 0; focusResync(); }
        prev = ps;
        if (side.follow) pushSettle (currentId != pollFrom && ! pushLocal);
        pushPoll();                                                                  // [pushpage]
    }

    // ---- [pushpage] Push's own page and track (push/PushSide.h) ----------------------------------------------------
    bool pushStrip = false, stripWas = false;
    int stripRecStep = -1; double stripRecAt = 0;                    // [stripsq]
    bool ownPage() const { return pushOwn && ! side.follow && (inPush || side.current != nullptr) && push2 != nullptr; }
    void swapSides()
    {
        std::swap (current, side.current); std::swap (currentId, side.id);
        std::swap (app.model.selected, side.selected);
        std::swap (app.tm, side.tm);
        for (int k = 0; k < 6; ++k) std::swap (app.model.knob[k], side.knob[k]);
        std::swap (app.panel, side.panel);
        std::swap (app.xyFrom, side.xyFrom); std::swap (app.keyFrom, side.keyFrom); std::swap (app.masterFrom, side.masterFrom); std::swap (app.modFrom, side.modFrom);
        std::swap (app.reopenPlaybackDetail, side.reopenDetail);
        std::swap (walker, side.walker); std::swap (selSwallow, side.selSwallow); std::swap (focusDirty, side.focusDirty);
    }
    struct PushScope
    {
        Shell& s; const bool on;
        explicit PushScope (Shell& x) : s (x), on (x.ownPage() && ! x.inPush && x.side.current != nullptr)
        {
            if (! on) return;
            s.sequencer.hideHeld = s.side.selected != s.app.model.selected;          // a step held on the SP-16: Push's page only on the same track
            s.swapSides(); s.inPush = true; s.pushHost.own = true; sp16_offscreen = 1;
        }
        ~PushScope()
        {
            if (! on) return;
            s.swapSides(); s.inPush = false; s.pushHost.own = false; sp16_offscreen = 0;
            s.sequencer.hideHeld = false;
        }
        PushScope (const PushScope&) = delete;
    };
    Page* pushPage (PageId id)
    {
        if (auto it = side.pages.find (id); it != side.pages.end()) return it->second.get();
        std::unique_ptr<Page> p;
        switch (id)
        {
            case PageId::Home: p = std::make_unique<HomePage> (app); break;
            case PageId::TrackMenu: p = std::make_unique<TrackMenuPage> (app); break;
            case PageId::Mixer: p = std::make_unique<MixerPage> (app); break;
            case PageId::TrackSetting: p = std::make_unique<TrackSettingPage> (app); break;
            case PageId::TrackPop: p = std::make_unique<TrackPopPage> (app); break;
            case PageId::TmPlayback: p = std::make_unique<VoicePage> (app, VP_PLAYBACK); break;
            case PageId::TmAmpEnv: p = std::make_unique<VoicePage> (app, VP_AMP); break;
            case PageId::TmLfo: p = std::make_unique<VoicePage> (app, VP_LFO); break;
            case PageId::LfoFull: p = std::make_unique<LfoFullPage> (app, *pushPage (PageId::TmLfo)); break;
            case PageId::TmMod: p = std::make_unique<ModDockPage> (app); break;
            case PageId::ModFull: p = std::make_unique<ModFullPage> (app); break;
            case PageId::TmSequence: case PageId::SeqFull: p = std::make_unique<TmSequencePage> (app, id == PageId::SeqFull); break;
            case PageId::Generate: p = std::make_unique<GeneratePage> (app); break;
            case PageId::Motion: p = std::make_unique<MotionPage> (app); break;
            case PageId::TmMixer: p = std::make_unique<TmMixerPage> (app); break;
            case PageId::TmFx1: case PageId::TmFx2: case PageId::TmFx3:
                p = std::make_unique<FxPage> (app, id == PageId::TmFx1 ? 0 : id == PageId::TmFx2 ? 1 : 2, false); break;
            case PageId::FxFull1: case PageId::FxFull2: case PageId::FxFull3:
                p = std::make_unique<FxPage> (app, id == PageId::FxFull1 ? 0 : id == PageId::FxFull2 ? 1 : 2, true); break;
            case PageId::TmMfx1: case PageId::TmMfx2: case PageId::TmMfx3:
                p = std::make_unique<MidiFxPage> (app, id == PageId::TmMfx1 ? 0 : id == PageId::TmMfx2 ? 1 : 2, false); break;
            case PageId::MfxFull1: case PageId::MfxFull2: case PageId::MfxFull3:
                p = std::make_unique<MidiFxPage> (app, id == PageId::MfxFull1 ? 0 : id == PageId::MfxFull2 ? 1 : 2, true); break;
            case PageId::TmMidiNote: case PageId::MidiNoteFull: p = std::make_unique<MidiPage> (app, 0, id == PageId::MidiNoteFull); break;
            case PageId::TmMidiCc1: case PageId::MidiCcFull1: p = std::make_unique<MidiPage> (app, 1, id == PageId::MidiCcFull1); break;
            case PageId::TmMidiCc2: case PageId::MidiCcFull2: p = std::make_unique<MidiPage> (app, 2, id == PageId::MidiCcFull2); break;
            case PageId::TmMidiCc3: case PageId::MidiCcFull3: p = std::make_unique<MidiPage> (app, 3, id == PageId::MidiCcFull3); break;
            case PageId::TmMidiCc4: case PageId::MidiCcFull4: p = std::make_unique<MidiPage> (app, 4, id == PageId::MidiCcFull4); break;
            case PageId::SetScale: p = std::make_unique<SetScalePage> (app); break;
            case PageId::SetSlice: p = std::make_unique<SetSlicePage> (app); break;
            case PageId::Chords: p = std::make_unique<ChordsPage> (app); break;
            case PageId::GlobalKey: p = std::make_unique<GlobalKeyPage> (app); break;
            case PageId::Xy: p = std::make_unique<XyPage> (app); break;
            case PageId::Master: p = std::make_unique<MasterPage> (app); break;
            case PageId::MixFx: p = std::make_unique<MixFxPage> (app); break;
            case PageId::OutputSetting: p = std::make_unique<OutputPage> (app); break;
            case PageId::SceneManager: p = std::make_unique<SceneManagerPage> (app); break;
            case PageId::Arranger: p = std::make_unique<ArrangerPage> (app, song); break;
            default: return nullptr;
        }
        return (side.pages[id] = std::move (p)).get();
    }
    // app.go inside a scope
    void showPush (PageId id)
    {
        if (id == PageId::Plugin && ! tracks::pluginRequest().select)
        { logLine ("push2: the plug-in's screen is on the SP-16 only (its knobs are on Push's encoders)"); return; }
        if (! push::Side::owns (id)) { side.wantShared = true; side.want = id; return; }   // on the SP-16, once the scope is over
        Page* next = pushPage (id);
        if (next == nullptr || next == current) return;
        if (id == PageId::Mixer) static_cast<MixerPage*> (next)->enteredFrom (currentId);
        if (id == PageId::Master && currentId != PageId::Master) app.masterFrom = currentId;
        current->leave();
        current = next; currentId = id;
        walker.hide();
        current->enter();
        pushHost.ownTap.clear(); ++pushHost.ownGen;
        side.dirty = true;
        logLine (juce::String ("push2: page ") + current->title() + ", track " + juce::String ((app.model.selected & 15) + 1));
    }
    void pushStart()                                                                 // Push is there: it begins where the SP-16 is
    {
        side.selected = app.model.selected;
        side.tm = app.tm;
        side.id = push::Side::owns (currentId) && ! current->popupOpen() && currentId != PageId::TrackPop ? currentId : PageId::TrackMenu;
        side.xyFrom = side.keyFrom = PageId::Home; side.masterFrom = PageId::Mixer; side.modFrom = PageId::TmMod; side.reopenDetail = false;
        side.panel = {}; side.in = {}; side.backWas = side.selWas = side.shiftWas = 0;
        side.follow = side.wantShared = side.wantUnit = false;
        side.renderer.dockTap = &pushHost.ownTap;
        sp16_offscreen = 1;                                                          // made as Push's (no meters, own texts)
        side.current = pushPage (side.id);
        sp16_offscreen = 0;
        if (side.current == nullptr) return;
        PushScope sc (*this);
        pushHost.resetTm();
        current->enter();
        pushHost.ownTap.clear(); ++pushHost.ownGen;
        side.gen = padModes.treeChanges(); side.kind = trackKindKey (app.model.selected);
        side.dirty = true;
        logLine (juce::String ("push2: own page ") + current->title() + ", track " + juce::String ((app.model.selected & 15) + 1));
    }
    void pushStop()
    {
        if (side.current == nullptr) return;
        side.follow = false;
        { PushScope sc (*this); if (sc.on) current->leave(); }
        side.current = nullptr;
        pushHost.resetTm();
    }
    int trackKindKey (int t) const { const auto& m = app.model.track[t & 15]; return m.type * 4 + m.plugin; }
    void pushPageButton (const char* n, bool down)                                   // in a scope
    {
        if (! std::strcmp (n, "selector") && selectorPush (down)) return;
        current->button (n, down);
    }
    // Push's knobs, selector, BACK and SHIFT of this poll on its own page
    void pushPoll()
    {
        if (! ownPage() || side.current == nullptr) return;
        static const int bi = AppContext::buttonIndex ("back"), li = AppContext::buttonIndex ("selector"), si = AppContext::buttonIndex ("shift");
        const uint8_t b = bi >= 0 ? side.in.buttons[bi] : 0, l = li >= 0 ? side.in.buttons[li] : 0, h = si >= 0 ? side.in.buttons[si] : 0;
        bool any = b != side.backWas || l != side.selWas || h != side.shiftWas;
        for (int k = 0; k < 7 && ! any; ++k) any = side.in.enc_delta[k] != 0;
        side.panel = side.in;
        if (! any) return;
        const uint32_t g0 = padModes.treeChanges();
        {
            PushScope sc (*this);
            if (h != side.shiftWas) { side.shiftWas = h; current->button ("shift", h != 0); }
            if (b != side.backWas) { side.backWas = b; pushPageButton ("back", b != 0); }
            if (l != side.selWas) { side.selWas = l; pushPageButton ("selector", l != 0); }
            auto ps = side.in;
            if (ps.enc_delta[6] != 0 && selectorTurn (ps.enc_delta[6])) { ps.enc_delta[6] = 0; ps.enc_fast[6] = 0; ps.enc_fast_n[6] = 0; }
            current->encoders (ps);
        }
        pushEdited (g0, false);
        pushSettle (true);
    }
    // something in the project changed while Push's code ran: the SP-16's page shows it (at most 20 times a second)
    void pushEdited (uint32_t g0, bool anyTrack)
    {
        const uint32_t g = padModes.treeChanges();
        if (g == g0) return;
        side.gen = g;                                                                // Push's page made it itself
        if (anyTrack || side.selected == app.model.selected || ! push::Side::trackPage (currentId)) unitStale = true;
    }
    // what Push asked for that is the SP-16's: a page that exists once, Shift + Device; and the end of the first
    void pushSettle (bool byPush)
    {
        if (side.current == nullptr || inPush) return;
        if (side.wantUnit) { side.wantUnit = false; if (! side.follow) pushOnUnit(); }
        if (side.wantShared)
        {
            side.wantShared = false;
            if (! side.follow)
            {
                side.backId = currentId; side.backSel = app.model.selected;
                if (side.want == PageId::Plugin) { sp16_offscreen = 1; const auto rq = tracks::pluginRequest(); tracks::pluginRequest() = {}; sp16_offscreen = 0; tracks::pluginRequest() = rq; }
                selectTrack (side.selected);
                show (side.want);
                side.follow = currentId == side.want;
                side.want = currentId;
                pushHost.resetTm();
                if (side.follow) logLine (juce::String ("push2: ") + current->title() + " opened on the SP-16");
                else { selectTrack (side.backSel); show (side.backId); }
            }
        }
        if (! side.follow || currentId == side.want) return;
        if (! push::Side::owns (currentId) && byPush) { side.want = currentId; return; }   // on to another of them
        const PageId landed = currentId;
        const int sel = app.model.selected;
        side.follow = false;
        pushHost.resetTm();
        if (byPush)                                                                  // Push left it: the SP-16 goes back to its own
        {
            side.selected = sel;
            if (push::Side::owns (side.backId)) { selectTrack (side.backSel); show (side.backId); }
            PushScope sc (*this);
            tracks::refreshTrackMenu (app);
            if (push::Side::owns (landed)) showPush (landed);
        }
        side.dirty = true;
        ++pushHost.ownGen;
        logLine ("push2: own page again");
    }
    void pushOnUnit()                                                                // Shift + Device: the SP-16 goes to Push's track and page
    {
        const PageId id = side.id == PageId::TrackPop ? PageId::TrackMenu : side.id;
        const bool detail = (id == PageId::TmPlayback || id == PageId::TmAmpEnv) && side.current->navDepth() > 0;
        app.xyFrom = side.xyFrom; app.keyFrom = side.keyFrom; app.masterFrom = side.masterFrom; app.modFrom = side.modFrom;
        selectTrack (side.selected);
        tracks::refreshTrackMenu (app);
        show (id);
        int x, y, w, h;
        if (detail && currentId == id && current->navDepth() == 0 && trackmenu_focus_box (&app.tm, id == PageId::TmPlayback ? TM_PLAYBACK : TM_AMP, &x, &y, &w, &h))
            current->touch (x + w / 2, y + h / 2);
        unitStale = true;
        logLine (juce::String ("push2: Push's page on the SP-16: ") + current->title() + ", track " + juce::String ((app.model.selected & 15) + 1));
    }
    void pushProjectChanged (bool newProject)
    {
        if (side.current == nullptr) return;
        if (side.follow) return;                                                     // the SP-16's page is refreshed by the caller
        PushScope sc (*this);
        if (! sc.on) return;
        pushHost.resetTm();
        tracks::refreshTrackMenu (app);
        current->leave();
        if (newProject) if (auto it = side.pages.find (PageId::TrackMenu); it != side.pages.end() && currentId != PageId::Home) { current = it->second.get(); currentId = PageId::TrackMenu; }
        if (currentId == PageId::Home) static_cast<HomePage*> (current)->reload();
        current->enter();
        side.gen = padModes.treeChanges(); side.kind = trackKindKey (app.model.selected);
        side.dirty = true; ++pushHost.ownGen;
    }
    void pushSideTick (bool byPush)                                                  // byPush: the SP-16's page just moved on by itself, after Push's input
    {
        if (side.current == nullptr) return;
        const double now = app.nowSec();
        if (unitStale && now - unitReadAt > 0.05)                                    // the SP-16's page after Push's edits
        {
            unitStale = false; unitReadAt = now;
            const int k = trackKindKey (app.model.selected);
            if (k != unitKind && unitKind >= 0 && push::Side::trackPage (currentId) && currentId != PageId::TrackMenu) { tracks::refreshTrackMenu (app); show (PageId::TrackMenu); }
            else current->treeEdited();
            repaint();
        }
        unitKind = trackKindKey (app.model.selected);
        pushSettle (byPush);
        if (! ownPage() || ! (side.dirty || due (4, 1))) return;
        PushScope sc (*this);
        if (! sc.on) return;
        if (const uint32_t g = padModes.treeChanges(); g != side.gen && now - side.readAt > 0.05)
        {   // the SP-16 (or MIDI IN, a scene, UNDO) changed the project
            side.gen = g; side.readAt = now;
            if (const int k = trackKindKey (app.model.selected); k != side.kind)
            {
                side.kind = k; tracks::refreshTrackMenu (app); pushHost.resetTm();
                if (push::Side::trackPage (currentId)) { if (currentId == PageId::TrackMenu) current->enter(); else showPush (PageId::TrackMenu); }
            }
            else if (! current->popupOpen()) current->treeEdited();
        }
        else if (g == side.gen) side.kind = trackKindKey (app.model.selected);
        if (due (4, 1)) current->tick();
        if (! side.dirty || now - side.walkedAt < 0.03 || ! push2->connected()) return;
        side.dirty = false; side.walkedAt = now; ++side.walks;
        if (side.clipOnly.isNull()) side.clipOnly = juce::Image (juce::Image::SingleChannel, SCREEN_W, SCREEN_H, false, juce::SoftwareImageType());
        juce::Graphics g (side.clipOnly);
        g.reduceClipRegion (0, 391, SCREEN_W, SCREEN_H - 391);
        pushHost.ownTap.frameStart();
        current->paint (side.renderer, g);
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
        auto& m = app.engine.metronome();
        m.volume.store (app.settings.metroVolume);
        m.headphonesOnly.store (app.settings.metroMonitor == 1);
        static bool once = false;                                         // [system] check the mount probe once
        if (! once) { once = true; logLine (juce::String ("system: " PLAT_EMMC_DIR " mounted: ") + (sys::emmcMounted() ? "yes" : "no")
                                            + (sys::inEmulator() ? " (emulator)" : "")); }
        if (! screenOurs) return;                                         // [faststart] built under the splash: levels later
        if (! idle.dark) backlight.set (app.settings.lcdBrightness);
        // [theme] NIGHT dims the pads and buttons to the dimmest level (DIMMED 3) without touching the saved setting
        if (app.havePanel) panel_set_brightness (theme_get() == THEME_NIGHT ? 1 : app.settings.padBrightness);
    }
    bool screenOurs = false;                                             // [faststart] splashEnded() was called
    // [faststart] once, when the first picture of ours is on the screen (GPU: its swap done): the start log's last line
    bool firstPicture = false;
    void watchFirstPicture()
    {
        if (firstPicture || (gpu != nullptr ? gpu->framesShown() : fbv != nullptr ? fbv->framesShown() : 1L) < 1) return;
        firstPicture = true;
        startlog::finish ("first picture");
    }
    // [push2] UTILITY PUSH 2 = VIA BRIDGE: the Push layer listens on UDP 6990 for the EMBERLINE Bridge; OFF = nothing
    // exists (no socket, no thread, no work per tick)
    void pushTick()
    {
        const int want = app.settings.push2;
        if (want != pushOn && push2 != nullptr)                                     // off, or another carrier
        {
            pushStop();                                                              // [pushpage]
            push2->attach (nullptr);
            push2.reset(); pushNet.reset();
           #if defined (__linux__)
            pushUsb.reset();
           #endif
            logLine ("push2: off");
        }
        pushOn = want;
        if (want != 0 && push2 == nullptr)
        {
            push::Transport* t = nullptr;
            if (want == 1)
            {
                pushNet = std::make_unique<push::NetTransport>();
                if (! pushNet->start()) { logLine ("push2: UDP 6990 not available"); pushNet.reset(); app.settings.push2 = pushOn = 0; return; }
                t = pushNet.get();
                logLine ("push2: listening for the EMBERLINE Bridge on UDP 6990");
            }
           #if defined (__linux__)
            else if (want == 2)
            {
                pushUsb = std::make_unique<push::UsbHostTransport>();
                pushUsb->start();
                t = pushUsb.get();
                logLine ("push2: waiting for a Push 2 on the USB host port");
            }
           #endif
            if (t == nullptr) { app.settings.push2 = pushOn = 0; return; }
            push2 = std::make_unique<push::Core> (pushHost, &AppContext::buttonIndex);
            push2->log = [] (const char* l) { logLine (l); };                       // [push2map] push2: lines
            {   // [push2dec] the saved PUSH SETUP + Quantize values (EMBER16's own settings file), once; Push's pages
                // change them in push2->cfg and onSettingsSave writes them back
                auto& c = push2->cfg; const auto& st = app.settings;
                c.padCurve = st.pushPadCurve; c.ledBrightness = st.pushLedBrightness; c.displayBrightness = st.pushDisplayBrightness; c.hwSet = st.pushHwSet;
                c.ticksPerDetent = st.pushTicksPerDetent; c.sessionLaunch = st.pushWorkflow == 1 ? push::Config::SessionLaunch::WholePattern : push::Config::SessionLaunch::OneTrack;
                c.quantGrid = st.pushQuantGrid; c.quantAmount = st.pushQuantAmount;
            }
            push2->onSettingsSave = [this]
            {
                const auto& c = push2->cfg; auto& st = app.settings;
                st.pushPadCurve = c.padCurve; st.pushLedBrightness = c.ledBrightness; st.pushDisplayBrightness = c.displayBrightness; st.pushHwSet = c.hwSet;
                st.pushTicksPerDetent = c.ticksPerDetent; st.pushWorkflow = c.sessionLaunch == push::Config::SessionLaunch::WholePattern ? 1 : 0;
                st.pushQuantGrid = c.quantGrid; st.pushQuantAmount = c.quantAmount;
                logLine (st.saveOurs() ? "push2: PUSH SETUP / QUANTIZE saved" : "settings not saved");
            };
            repaint();
            push2->attach (t);
        }
        if (push2 == nullptr) return;
        push2->cfg.encSpeed = (push::Config::EncSpeed) juce::jlimit (0, 2, app.settings.pushEncSpeed);   // [push2flow] the encoder feel
        push2->cfg.encAccel = app.settings.pushEncAccel;
        push2->cfg.screenAnim = (push::Config::ScreenAnim) juce::jlimit (0, 2, app.settings.pushScreenAnim);   // [push2anim] FULL / REDUCED / OFF
        const bool was = push2->connected();
        const uint32_t g0 = padModes.treeChanges();
        const PageId from = currentId;
        if (push2->rests()) return;                                                  // [pushpage] nothing held, nothing arrived: every other tick
        {
            PushScope sc (*this);                                                    // [pushpage]
            push2->tick (app.nowSec());
        }
        if (side.current != nullptr) { pushEdited (g0, true); pushSettle (currentId != from); }
        if (! push2->connected()) pushStop();
        else if (pushOwn && side.current == nullptr) pushStart();
        if (pushHost.mixDirty && side.current != nullptr) { pushHost.mixDirty = false; unitStale = true; }
        if (pushHost.mixDirty)                                                       // [push2flow] Push changed a mix value: the page
        {                                                                            // shown re-reads it (MIXER strips, docks: as MIDI IN CC)
            pushHost.mixDirty = false;
            if (current != nullptr) current->midiEdited();
        }
        if (push2->connected() != was) logLine (push2->connected() ? (pushOn == 2 ? "push2: Push connected (USB)" : "push2: Push connected (via Bridge)") : "push2: Push released");
        if (push2->inputAt() > pushInputSeen) { pushInputSeen = push2->inputAt(); userInput(); }   // Push use wakes the screen
    }
    // ---- [osc] SP16-OSC core (docs: ~/code/sp16-osc SPEC.md / ADDRESS_MAP.md / EMBER16_IMPL.md phase 1) -------------
    // UI thread, every 5 ms tick. OFF: no socket, no thread, nothing here but the setting compare. ON: drain the command
    // ring into the panel's own paths (keys / knobs / pads through oscPanel = the hardware path; mixer, tempo, scene,
    // pattern through push::AppHost = the paths Push and the pages use); fill the state for the osc thread at 30 Hz,
    // and only while a client is known (no client = no work here).
    static juce::String oscNewId()
    {
        uint8_t b[2] {};
        if (FILE* f = std::fopen ("/dev/urandom", "rb")) { if (std::fread (b, 1, 2, f) != 2) b[0] = b[1] = 0; std::fclose (f); }
        if (b[0] == 0 && b[1] == 0) { const auto t = (uint32_t) juce::Time::getHighResolutionTicks(); b[0] = (uint8_t) t; b[1] = (uint8_t) (t >> 8); }
        return juce::String::toHexString (b, 2, 0).toLowerCase();
    }
    void oscTick()
    {
        auto& st = app.settings;
        if (oscNet != nullptr && (st.oscMode == 0 || st.oscPort != oscRunPort))
        {
            oscNet.reset();                                                          // stops the thread, drops every client
            oscApply();                                                              // their pads / XY are released
            oscPanel.releaseAll();
            app.engine.xy().touch.store (false);
            logLine ("osc: off");
        }
        if (st.oscMode != 0 && oscNet == nullptr)
        {
            if (st.oscDeviceId.isEmpty()) { st.oscDeviceId = oscNewId(); if (! st.saveOurs()) logLine ("settings not saved"); }
            std::snprintf (oscSrv.appVersion, sizeof oscSrv.appVersion, "%s", OSC_E16_VERSION);
            std::snprintf (oscSrv.unitName, sizeof oscSrv.unitName, "%s", st.oscUnitName.toRawUTF8());
            std::snprintf (oscSrv.deviceId, sizeof oscSrv.deviceId, "%s", st.oscDeviceId.toRawUTF8());
            oscSrv.feedbackPort = st.oscFeedbackPort;
            auto n = std::make_unique<osc::Net> (oscSrv);
            n->port = st.oscPort;
            auto& sv = n->svc;
            std::snprintf (sv.instance, sizeof sv.instance, "%s (%s)", oscSrv.unitName, oscSrv.appName);
            std::snprintf (sv.host, sizeof sv.host, "sp16-%s", oscSrv.deviceId);
            sv.port = (uint16_t) st.oscPort;
            const juce::String txt[] = { "txtvers=1", "spec=0.1", "app=EMBER16", juce::String ("appver=") + juce::String (OSC_E16_VERSION).upToFirstOccurrenceOf ("+", false, false),
                                         "profiles=core", juce::String ("id=") + st.oscDeviceId, "pair=0" };
            for (const auto& t : txt) std::snprintf (sv.txt[sv.ntxt++], sizeof sv.txt[0], "%s", t.toRawUTF8());
            n->log = [] (const char* l) { logLine (l); };
            if (! n->start()) { logLine ("osc: UDP " + juce::String (st.oscPort) + " not available"); st.oscMode = 0; return; }
            oscNet = std::move (n);
            oscRunPort = st.oscPort;
            logLine ("osc: listening on UDP " + juce::String (st.oscPort) + ", feedback to " + juce::String (st.oscFeedbackPort)
                     + ", sp16-" + st.oscDeviceId + ".local" + (oscNet->mdnsRunning() ? "" : " (no mDNS)"));
        }
        if (oscNet == nullptr) return;
        oscSrv.mode.store (st.oscMode, std::memory_order_relaxed);
        oscSrv.loadHigh.store (cpuMeter.loadPct() >= 80, std::memory_order_relaxed);   // SPEC 6.5 load shedding
        oscRunMode = st.oscMode;
        oscApply();
        if (oscXyAuto && app.nowSec() - oscXyAt > 0.3) { oscXyAuto = false; app.engine.xy().touch.store (false); }
        const int clients = oscSrv.clientCount.load (std::memory_order_relaxed);
        if (clients > 0 && (oscClientsSeen == 0 || ++oscFill >= 6))               // 30 Hz, only with a client; at once
        {                                                                          // for the first (the server waits for it)
            oscFill = 0;
            oscFillState (oscSrv.snapshot.back());
            oscSrv.snapshot.publish();
        }
        oscClientsSeen = clients;
    }
    void oscApply()
    {
        osc::Cmd c;
        bool any = false;
        while (oscSrv.takeCmd (c))
        {
            any = true;
            const int n = c.n & 15;
            auto press = [this] (const char* b) { oscPanel.button (b, true); oscPanel.button (b, false); };
            auto bpmShown = [this] { app.model.bpm = app.manualBpm; repaint (bpmArea()); };
            switch (c.kind)
            {
                case osc::Cmd::Play: if ((c.v > 0) != app.engine.isPlaying()) press (c.v > 0 ? "play" : "stop"); break;
                case osc::Cmd::Stop: press ("stop"); break;
                case osc::Cmd::Toggle: press (app.engine.isPlaying() ? "stop" : "play"); break;
                case osc::Cmd::Rec: if ((c.v > 0) != sequencer.isRecording()) press ("rec"); break;
                case osc::Cmd::Bpm: app.editBpm (c.v); bpmShown(); break;
                case osc::Cmd::BpmDelta: app.editBpm (app.manualBpm + c.v); bpmShown(); break;
                case osc::Cmd::Tap: pushHost.tapTempo(); bpmShown(); break;
                case osc::Cmd::SelectTrack: selectTrack (n); break;
                case osc::Cmd::Mute: pushHost.setTrackMuted (n, c.v > 0); break;
                case osc::Cmd::Solo: if ((c.v > 0) != trackmix::soloed (app, n)) pushHost.toggleSolo (n); break;
                case osc::Cmd::Volume: pushHost.setMixValue (n, push::MixParam::Volume, (int) std::lround (c.v * 127.0f)); break;
                case osc::Cmd::Pan: pushHost.setMixValue (n, push::MixParam::Pan, (int) std::lround (c.v * 128.0f) - 64); break;
                case osc::Cmd::Send: pushHost.setMixValue (n, push::MixParam::Send, (int) std::lround (c.v * 127.0f)); break;
                case osc::Cmd::Master: { const int m = pushHost.masterVolume(); if (m >= 0) pushHost.nudgeMaster ((int) std::lround (c.v * 127.0f) - m); break; }
                case osc::Cmd::Pad: oscPanel.pad (n, c.v > 0, juce::jlimit (1, 127, (int) std::lround (c.v * 127.0f))); break;
                case osc::Cmd::PadHit: oscPanel.pad (n, true, juce::jlimit (1, 127, (int) std::lround (c.v * 127.0f))); oscPanel.pad (n, false, 1); break;
                case osc::Cmd::Scene: if (c.n < pushHost.sceneCount()) sequencer.goScene (c.n); break;   // [scenekeys] always at once, the same pattern number
                case osc::Cmd::Pattern: if (c.n >= 0 && c.n < 64) pushHost.selectPattern (c.n); break;
                case osc::Cmd::KnobDelta: oscPanel.detent (c.n, (int) std::lround (c.v)); break;
                case osc::Cmd::EncDelta: oscPanel.detent (6, (int) std::lround (c.v)); break;
                case osc::Cmd::EncPush: press ("selector"); break;
                case osc::Cmd::XyX: case osc::Cmd::XyY:
                {
                    auto& p = app.engine.xy();
                    (c.kind == osc::Cmd::XyX ? p.x : p.y).store (juce::jlimit (0.0f, 1.0f, c.v));
                    p.depth.store (1.0f);                                                 // [merge] no Push pad pressure left on an OSC move
                    if (! p.touch.load()) { p.touch.store (true); oscXyAuto = true; }   // a pad without /xy/touch (OSC/PILOT):
                    if (oscXyAuto) oscXyAt = app.nowSec();                                // a finger until 300 ms without a move
                    break;
                }
                case osc::Cmd::XyTouch: oscXyAuto = false; if (c.v > 0) app.engine.xy().depth.store (1.0f); app.engine.xy().touch.store (c.v > 0); break;   // [merge] full DEPTH, as the SP-16 finger
            }
        }
        if (! any) return;
        if (pushHost.mixDirty) { pushHost.mixDirty = false; if (current != nullptr) current->midiEdited(); }
        userInput();                                                                 // OSC use wakes the screen, as Push
        repaint();
    }
    void oscFillState (osc::State& s)
    {
        s.playing = app.engine.isPlaying() ? 1 : 0;
        s.rec = sequencer.isRecording() ? 1 : 0;
        s.bpm = (float) app.engine.getTempo();
        s.locked = app.engine.isLinkFollowing() || app.model.link_sync != 0 || app.model.bpm_dim != 0 ? 1 : 0;
        s.bar = app.model.bar; s.beat = app.model.beat; s.step = app.model.step;
        std::snprintf (s.posText, sizeof s.posText, "%d.%d.%d", s.bar, s.beat, s.step);
        s.selected = (app.model.selected & 15) + 1;
        for (int t = 0; t < osc::kTracks; ++t)
        {
            auto& o = s.track[t];
            std::snprintf (o.name, sizeof o.name, "%s", app.model.track[t].name);
            o.color = (int32_t) (app.model.track[t].color & 0xffffffu);
            static const char* types[ttype::kCount] = { "SAMPLE", "THRU", "MIDI", "AS-1", "PLUGIN", "INSTRUMENT" };
            std::snprintf (o.type, sizeof o.type, "%s", types[ttype::clampType (ttype::of (tracks::track (app, t)))]);
            o.mute = trackmix::muted (app, t) ? 1 : 0;
            o.solo = trackmix::soloed (app, t) ? 1 : 0;
            o.volume = (float) juce::jlimit (0, 127, trackmix::volume (app, t)) / 127.0f;
            o.pan = (float) (juce::jlimit (-64, 64, trackmix::pan (app, t)) + 64) / 128.0f;
            o.send = (float) juce::jlimit (0, 127, trackmix::send (app, t)) / 127.0f;
            s.pad[t] = padDown[t] ? padVel[t] : 0.0f;
        }
        const int mv = pushHost.masterVolume();
        s.master = (float) (mv < 0 ? 100 : mv) / 127.0f;
        static const char* modes[] = { "PLAY", "TRACK", "MUTE", "SLICE", "SCALE" };
        std::snprintf (s.padMode, sizeof s.padMode, "%s", modes[juce::jlimit (0, 4, (int) padModes.mode())]);
        s.scene = pushHost.currentScene() + 1; s.sceneCount = pushHost.sceneCount(); s.sceneQueued = pushHost.queuedScene() + 1;
        s.pattern = pushHost.currentPattern() + 1; s.patternCount = 64; s.patternQueued = pushHost.queuedPattern() + 1;
        std::snprintf (s.page, sizeof s.page, "%s", current != nullptr ? current->title() : "");
        push::Dock d;
        const bool dock = pushHost.dock (d);
        for (int k = 0; k < osc::kKnobs; ++k)
        {
            std::snprintf (s.knobLabel[k], sizeof s.knobLabel[k], "%s", dock ? d.name[k] : "");
            std::snprintf (s.knobText[k], sizeof s.knobText[k], "%s", dock ? d.value[k] : "");
        }
        auto& p = app.engine.xy();
        s.xyX = p.shownX.load (std::memory_order_relaxed); s.xyY = p.shownY.load (std::memory_order_relaxed);
        s.xyTouch = p.touch.load (std::memory_order_relaxed) ? 1 : 0;
    }
    juce::String oscInfo (int row) const                                         // UTILITY rows (<= 39 characters)
    {
        if (oscNet == nullptr) return "--";
        if (row == 1) return juce::String (oscSrv.clientCount.load()) + "  (FEEDBACK TO " + juce::String (app.settings.oscFeedbackPort) + ")";
        if (row == 2) return "sp16-" + app.settings.oscDeviceId + ".local";
        uint32_t ip[4]; const int n = osc::Net::lanAddresses (ip, 4);
        if (n == 0) return "NO NETWORK";
        return juce::String ((int) (ip[0] >> 24)) + "." + juce::String ((int) (ip[0] >> 16 & 255)) + "." + juce::String ((int) (ip[0] >> 8 & 255))
               + "." + juce::String ((int) (ip[0] & 255)) + " : " + juce::String (oscRunPort);
    }
    void userInput()
    {
        inputAt = app.nowSec();                                      // [optui] mayWarm
        if (idle.input (app.nowSec()))
        {
            if (ember.on()) { ember.wake (app.nowSec()); saverAt = 0.0; }   // [saver] the fire catches; the touch itself works as always
            backlight.set (app.settings.lcdBrightness); logLine ("screen saver off");
        }
    }
    // [saver] Saver.h: the lamps every tick (20 ms when nothing happens), GLOW's picture 7 to 13 times a second (Core::every; waking: every 30 ms), none while the
    // engine is busy. Its repaints do not count as activity (the slow ticks stay).
    saver::Core ember;
    image_t emberIm {};
    double saverAt = 0.0, lampsAt = 0.0;
    bool emberFresh = false;
    long emberFrames = 0; double emberMs = 0.0;
    void saverDamage() { if (gpu) gpu->damageAll(); else if (fbv) fbv->damageAll(); else juce::Component::repaint(); }
    void saverEnd()
    {
        if (saver::lampsOut != nullptr) saver::lampsOut (nullptr);
        if (emberFrames > 0) logLine ("screen saver: " + juce::String (emberFrames) + " pictures, " + juce::String (emberMs / (double) emberFrames, 2) + " ms each");
        emberFrames = 0; emberMs = 0.0; ember.stop(); app.asleep = PicScreen::resting() = false; repaint();
    }
    void saverTick()
    {
        if (! ember.on()) return;
        const double now = app.nowSec();
        if (standingBy || emergency_active() || ! ember.tick (now)) { saverEnd(); return; }
        app.asleep = PicScreen::resting() = ember.covers (now);
        if (ember.waking() || now - lampsAt >= 0.038)                     // 25 a second is smooth for a breath
        {
            lampsAt = now; saver::Lamps l;
            ember.lamps (now, l);
            if (saver::lampsOut != nullptr) saver::lampsOut (&l);
        }
        if (! ember.waking())                                             // GLOW: a dim backlight, PADS ONLY: stock's dark level
        {
            const double u = (now - ember.since()) / saver::Core::kSleep; const int user = app.settings.lcdBrightness, low = juce::jmin (user, 2);
            backlight.set (u >= 1.0 ? (ember.style() == saver::Glow ? low : 0) : juce::jlimit (low, user, user - (int) (u * (user - low + 1))));
        }
        const bool heavy = cpuMeter.loadPct() >= 60;
        if (ember.waking() && (heavy || app.engine.isPlaying())) { saverEnd(); return; }   // PLAY woke it: the page at once
        if (ember.style() != saver::Glow) { if (! ember.covers (now) && now - saverAt >= 0.03) { saverAt = now; saverDamage(); } return; }
        if (now - saverAt < ember.every (now) || heavy) return;
        saverAt = now;
        const auto t = juce::Time::getMillisecondCounterHiRes();
        ember.picture (now); emberFresh = true;
        emberMs += juce::Time::getMillisecondCounterHiRes() - t; ++emberFrames;
        saverDamage();
    }
    void saverPaint (juce::Graphics& g)
    {
        const double now = app.nowSec();
        if (ember.style() != saver::Glow)
        {
            const double a = ember.waking() ? 0.0 : juce::jlimit (0.0, 1.0, (now - ember.since()) / (saver::Core::kSleep * 0.75));
            draw_op_t o {}; o.kind = OP_FILL; o.w = SCREEN_W; o.h = SCREEN_H; o.argb = (uint32_t) juce::roundToInt (255.0 * a) << 24;
            if (a > 0.0) renderer.run (g, [&o] (emit_fn e, void* c) { e (c, &o); });
            return;
        }
        emberIm.w = saver::Core::W; emberIm.h = saver::Core::H; emberIm.px = const_cast<uint32_t*> (ember.pixels());
        if (emberIm.px == nullptr || emberFrames == 0) return;
        if (emberFresh) { renderer.imageChanged (&emberIm); emberFresh = false; }
        draw_op_t o {}; o.kind = OP_IMAGE; o.im = &emberIm; o.zoom = saver::Core::ZOOM; o.w = SCREEN_W; o.h = SCREEN_H; o.opacity = 100;
        renderer.run (g, [&o] (emit_fn e, void* c) { e (c, &o); });
    }
    // [stickback] the stick we run from went out / came back (SessionStick.h does the mounts): what the app does about it
    int stickMsg = 0, stickShown = 0; bool stickStopped = false, stickLockTold = false; double stickLockAt = 0.0, stickPopAt = 0.0;
    void stickTick()
    {
        auto* st = stickmount::theSession();
        if (st == nullptr || standingBy) return;
        if (const int n = st->take(); n != stickmount::SessionStick::None)
        {
            auto& log = bootmenu::StickLog::get();
            if (n == stickmount::SessionStick::Out) { log.away = true; stickStopped = usbReadOnly; stickMsg = stickStopped ? 0 : n; }   // after USB STOP the user knows
            else
            {
                usbReadOnly = false; stickLockTold = false; stickMsg = n;
                if (n == stickmount::SessionStick::Back)
                {
                    if (log.isRunning()) log.away = false;
                    else { log.away = false; log.start (bootmenu::logPath (bootmenu::env ("BOOTMENU_STICK"), bootmenu::appId()), 1u << 20, 3); }   // USB STOP had closed it
                    if (! app.settings.saveOurs()) logLine ("settings not saved");         // what was changed meanwhile
                }
                if (app.projects != nullptr) app.projects->driveBack();
                if (app.plugins != nullptr) app.plugins->rescan();
                juce::File (PLAT_STICK_DIR "/updates").findChildFiles (juce::File::findFiles, false, "*.zip").size() > 0 && n == stickmount::SessionStick::Back ? (void) (stickMsg = 4) : (void) 0;
            }
        }
        // damaged (Linux then only reads it: pulled while something was written) or write protected: said once, not at the first failed SAVE
        if (const double now = app.nowSec(); st->here() && ! usbReadOnly && ! stickLockTold && now >= stickLockAt)
        {
            stickLockAt = now + 5.0; struct statvfs v {};
            if (::statvfs (PLAT_STICK_DIR, &v) == 0 && (v.f_flag & ST_RDONLY) != 0) { stickLockTold = true; stickMsg = 5; logLine ("stick: read-only (damaged or write protected): nothing can be saved to it"); }
        }
        // our own message still open: the newer one takes its place (nobody taps OK in the middle of a set); "is in" goes by itself
        if (usbPop.kind == POP_NONE) stickShown = 0;
        const bool ours = stickShown != 0 && usbPop.kind == POP_MESSAGE && usbPop.title != nullptr && (std::strstr (usbPop.title, "STICK") != nullptr || std::strstr (usbPop.title, "UPDATE FOUND") != nullptr);
        if (ours && stickMsg == 0 && stickShown == 2 && app.nowSec() - stickPopAt > 4.0) { usbPop.kind = POP_NONE; stickShown = 0; repaint(); return; }
        if (stickMsg == 0 || (usbPop.kind != POP_NONE && ! ours) || quit.shown() || (app.projects != nullptr && app.projects->busy())) return;
        std::memset (&usbPop, 0, sizeof usbPop);
        usbPop.kind = POP_MESSAGE; usbPop.buttons[0] = "OK";
        usbPop.title = stickMsg == 1 ? "THE STICK IS OUT" : stickMsg == 4 ? "UPDATE FOUND" : stickMsg == 5 ? "CHECK THE STICK" : "THE STICK IS IN";
        usbPop.lines[0] = stickMsg == 1 ? "EMBER16 keeps playing." : stickMsg == 2 ? "Your projects and samples are here again." : stickMsg == 3 ? "This is another stick." : stickMsg == 5 ? "Nothing can be saved to it." : "There is an update on the stick.";
        usbPop.lines[1] = stickMsg == 1 ? "Put it back in to save to it." : stickMsg == 2 ? "You can save to it." : stickMsg == 3 ? "Your settings are not saved to it." : stickMsg == 5 ? "SAVE AS > SAVE keeps your song in the SP-16." : "To install it, save and switch off and on.";
        if (stickMsg == 5) usbPop.lines[2] = "Then repair the stick on a computer.";
        stickShown = stickMsg; stickPopAt = app.nowSec(); stickMsg = 0; repaint();
    }
    void tickSystem()
    {
        stickTick();
        if (idle.tick (app.nowSec(), app.settings.screenSaver, app.settings.autoStandby, app.engine.isPlaying()) > 0)
        {
            if (app.settings.saverStyle == saver::Black || emergency_active()) backlight.set (0);
            else { ember.start (app.nowSec(), app.settings.saverStyle); saverAt = 0.0; }   // [saver]
            logLine (juce::String ("screen saver on (") + saver::styleName (app.settings.saverStyle) + ")");
        }
        saverTick();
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
        closeJam ("standby");                                               // [jamrec]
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
                sessionlog::summary ("standby", app.haveAudio, MachineSettings::audioCoresName (app.settings.audioCoresChoice()));   // [xrunlog]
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
        unitmirror::stopAndJoin();                                       // [ember16-612] its files closed before the remounts
        nettime::Clock::get().save(); nettime::Clock::get().hold (true);   // [clock] the last time saved, no write during the remounts
        StandbyOps o (app);
        standby::run (o);
        nettime::Clock::get().hold (false);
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
    // [stockrates] RateFix.h: a project from EMBER16 1.x with LFO SYNC speeds / RETRIGGER SPD locks: asked once, modal
    bool ratesAsk = false;
    void lookAtRates()
    {
        if (ratesAsk) { ratesAsk = false; motionPop.kind = POP_NONE; }                      // the project before this one
        if (app.project == nullptr) return;
        const auto r = ratefix::look (app.project->tree);
        if (r.marked || ! r.any()) return;
        const auto what = juce::String (r.lfos) + " synced LFO(s), " + juce::String (r.locks) + " RETRIGGER SPD lock(s), " + juce::String (r.lfoLocks)
                        + " LFO SPEED lock(s), " + juce::String (r.rolls) + " GENERATE roll(s)";
        if (! r.ask()) { logLine ("rates: " + what + ", no trace of EMBER16: played as stock"); return; }
        if (r.values() == 0) { answerRates (false); return; }                              // rolls only: 1.x's for certain
        logLine ("rates: " + what + ", EMBER16 1.x or stock: asking");
        std::snprintf (motionPopLine, sizeof motionPopLine, r.values() == 1 ? "%d speed plays differently from 1.x." : "%d speeds play differently from 1.x.", r.values());
        motionPop = {}; motionPop.kind = POP_CONFIRM; motionPop.title = "LFO SYNC / RETRIGGER SPD";
        motionPop.lines[0] = motionPopLine;
        motionPop.lines[1] = "Set on the SP-16: choose SP-16.";
        motionPop.lines[2] = "Set in EMBER16: choose EMBER16 1.x.";
        motionPop.buttons[0] = "SP-16"; motionPop.buttons[1] = "EMBER16 1.x";
        ratesAsk = true;
        repaint();
    }
    void answerRates (bool keepOld)
    {
        ratesAsk = false; motionPop.kind = POP_NONE;
        if (app.project == nullptr) return;
        if (app.projects != nullptr && app.projects->stopTransport) app.projects->stopTransport();
        sequencer.flushToTree();
        const auto r = ratefix::run (app.project->tree, keepOld ? ratefix::Do::all : ratefix::Do::rolls);
        logLine (juce::String ("rates: ") + (keepOld ? "EMBER16 1.x speeds kept, " + juce::String (r.values()) + " value(s) rewritten" : juce::String ("as the SP-16"))
                 + ", " + juce::String (r.rolls) + " roll(s) rewritten (written on SAVE)");
        projectChanged();
        repaint();
    }
    void openMotionClear (int t, int dest, bool all)
    {
        if (ratesAsk) return;                                                              // [stockrates] that question first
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
        for (auto& t : standby::roTargets (table)) if (t.dir.rfind (PLAT_MEDIA_DIR, 0) == 0) sticks.push_back (t);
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
        closeJam ("USB STOP");                                              // [jamrec]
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
            usbReadOnly = true;                                             // (for the log line above only)
            mixtree::lampState().usbStopped = true;                         // stock: the USB lamp goes off
            usbPop.lines[0] = "The USB stick can be removed now.";
            usbPop.lines[1] = "Nothing can be saved to it any more.";
            usbPop.lines[2] = bootmenu::onStick() ? "EMBER16 keeps playing without it." : "";   // [sp16boot] not on the eMMC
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

    // [stopkill] the second STOP: every sound ends (Engine::killAllSound: a 10 ms fade, then every tail cleared), the
    // MIDI tracks get ALL NOTES OFF + ALL SOUND OFF on their channels, the FILES / BROWSE previews stop. No message (user 2026-12-21)
    void allSoundOff()
    {
        app.engine.killAllSound();
        if (app.midi != nullptr) app.midi->soundOff();
        fprev::shared().stop();
        logLine ("STOP while stopped: ALL SOUND OFF");
    }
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
            case PageId::OutputSetting: case PageId::MixFx: case PageId::Xy: case PageId::TmMod: case PageId::ModFull: case PageId::Chords: case PageId::Master: case PageId::GlobalKey:   // [modmatrix] [chords] [masterpage] [globalkey]
            case PageId::TrackMenu: case PageId::TmPlayback: case PageId::TmAmpEnv: case PageId::TmLfo: case PageId::TmSequence:
            case PageId::TmFx1: case PageId::TmFx2: case PageId::TmFx3: case PageId::TmMixer: case PageId::TmMidiNote:
            case PageId::TmMidiCc1: case PageId::TmMidiCc2: case PageId::TmMidiCc3: case PageId::TmMidiCc4:
            case PageId::FxFull1: case PageId::FxFull2: case PageId::FxFull3: case PageId::LfoFull: case PageId::SeqFull: case PageId::Generate:
            case PageId::MidiCcFull1: case PageId::MidiCcFull2: case PageId::MidiCcFull3: case PageId::MidiCcFull4:
            case PageId::TmMfx1: case PageId::TmMfx2: case PageId::TmMfx3:                       // [midifx]
            case PageId::MfxFull1: case PageId::MfxFull2: case PageId::MfxFull3:
            case PageId::MidiNoteFull: case PageId::SetSlice: case PageId::SetScale: case PageId::Browse: case PageId::SamplingEdit:
            case PageId::Project:
            case PageId::Plugin:                                                   // [hdrplug] user 2026-12-19: the PLUGIN page draws the TRACK MENU header (BPM box, SCENE / PATTERN, BAR:BEAT:STEP): taps work there too
                return true;
            default: return false;
        }
    }
    UtilityPage* utilityPage() { return static_cast<UtilityPage*> (pages[PageId::Utility].get()); }   // [utilmenu]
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
            case 1:                                                                                        // gear
                if (currentId == PageId::Utility && utilityPage()->toFront()) break;                       // [utilmenu] a list: the front page
                show (currentId == PageId::Utility ? PageId::Home : PageId::Utility); break;
            case 2: show (currentId == PageId::TrackSetting ? PageId::Home : PageId::TrackSetting); break; // [trackmenu]
            case 3: show (currentId == PageId::Mixer ? PageId::Home : PageId::Mixer); break;               // [trackmenu] ([masterpage] no SHIFT entry: user 2026-12-20)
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
