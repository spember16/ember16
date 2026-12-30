// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// What every page can reach: the engine, the loaded project, machine settings, the shared header/status model and the
// shell's services (repaint, page switching, transport). One instance, owned by the app, UI thread only.
#pragma once
#include <JuceHeader.h>
#include <functional>
#include "Engine.h"
#include "Project.h"
#include "ProjectService.h"                  // [project]
#include "Settings.h"
#include "TouchCal.h"                        // [system]
#include "LinkSync.h"
#include "sync/SyncFeed.h"
class MidiHub;                               // [midi] midi/MidiHub.h
class SamplingService;                       // [sampling] SamplingService.h
class PluginRack;                            // [plugintrack] plugin/PluginRack.h
extern "C" {
#include "../../src/sp16.h"
#include "../../src/home.h"
#include "../../src/trackmenu.h"   // [trackmenu]
}

class Sequencer;                                         // [sequencer] Sequencer.h
class SongPlayer;                                        // [song] SongPlayer.h

// Every page of the app. A page that is not built yet is simply not registered in Shell: go() to it does nothing.
enum class PageId
{
    Home, Utility,
    TrackMenu, TrackSetting, Mixer,                       // Track Menu hub, header grid icon, header mixer icon
    TmPlayback, TmAmpEnv, TmLfo, TmSequence, TmFx1, TmFx2, // Track Menu sub-pages
    Browse, SamplingEdit,                                 // Track Menu > BROWSE, > SAMPLING/EDIT
    Project, ProjectOpen, ProjectName,                    // header project icon: menu, OPEN list, name entry
    BpmQuantize,                                          // BPM/QUANTIZE popup (touch the BPM box)
    Arranger,                                             // header song icon
    TmFx3, FxFull1, FxFull2, FxFull3,                     // [fxframe] FX3 tile, full FX pages (SELECT FX = a popup on them)
    AtSetting,                                            // [mod] UTILITY > PROJECT > AFTERTOUCH SETTING
    App,                                                  // [fxapps] UTILITY > SYSTEM > APPS > the opened app (apps/AppHost.h)
    TouchCalibration,                                     // [system] UTILITY > SCREEN > TOUCH PANEL CALIBRATION
    MixFx, OutputSetting,                                 // [mixout] MIXER > MASTER/SEND FX, > OUTPUT SETTING
    LiveSampling,                                         // [sampling] SHIFT + TRACK
    // [tracktypes] TRACK TYPE / SELECT CH / BANK / PROGRAM popups over the hub, MIDI NOTE / CC1 / CC2 dock pages, the
    // MIDI CC full pages, UTILITY > PROJECT > TOUCH STRIP SETTING (USER1) / (USER2)
    TrackPop, TmMidiNote, TmMidiCc1, TmMidiCc2, MidiCcFull1, MidiCcFull2, StripUser1, StripUser2,
    LfoFull, SetSlice, SetScale, SceneManager,            // [song] LFO full page, PLAYBACK > SET SLICE / SET SCALE, SCENE MANAGER
    MasterKey,                                            // [integrate] MASTER KEY popup (status-bar KEY item)
    MidiNoteFull,                                         // [tidy2] MIDI NOTE full page (keyboard, NOTE tile 2nd tap)
    RenderAudio,                                          // [files] PROJECT > RENDER AUDIO
    TmMidiCc3, TmMidiCc4, MidiCcFull3, MidiCcFull4,       // [midicc34] MIDI CC3 / CC4 docks + full pages (ours)
    SeqFull,                                              // [tidy3] TRACK MENU > SEQUENCE full page (strip 2nd tap)
    TmMixer,                                              // [mixtile] TRACK MENU > MIXER tile dock
    TmMfx1, TmMfx2, TmMfx3, MfxFull1, MfxFull2, MfxFull3, // [midifx] MIDI / AS-1 MIDI FX rows: docks + full pages
    Plugin,                                               // [plugintrack] PLUGIN page (pages/PluginPage.h)
    Motion,                                               // [motionrec] TRACK MENU > MOTION (SHIFT + SEQUENCE tile)
    LengthPop,                                            // [lenpop] PATTERN LENGTH popup (tap BAR:BEAT:STEP)
    Generate,                                             // [generate] TRACK MENU > SEQUENCE > GENERATE
    Xy, TmMod, ModFull,                                   // [modmatrix] HOME > XY (header icon); TRACK MENU MOD block: dock, full page
    Chords,                                               // [chords] TRACK MENU > SET SCALE > CHORDS (MIDI / AS-1 tracks)
    Master,                                               // [masterpage] MASTER page (HOME meter / MIXER MASTER strip / Push Master)
    GlobalKey                                             // [globalkey] HOME > GLOBAL KEY (pages/GlobalKeyPage.h)
};

struct AppContext
{
    Engine& engine;
    ProjectInfo* project = nullptr;          // nullptr when no playable project was found
    MachineSettings& settings;
    bool havePanel = false, haveAudio = false;
    bool asleep = false;                     // [saver] the screen saver covers the page: live pictures stand still
    int loadPct = 0;                         // [plaits-screen] the header CPU meter's load, percent (Shell, every tick)
    ProjectService* projects = nullptr;      // [project] open / save / delete / sample assign (owns *project)

    // Shared screen model: header (BPM, scene, pattern, position), status bar (title, sync icon, transport) and the
    // HOME tiles + dock. Pages that show the header draw from it (home_walk_header / home_decide).
    home_model_t model {};

    // [trackmenu] TRACK MENU block state shared by the hub and its sub-pages (focus, BYPASS mode, FX slot list,
    // thumbnails): pages/TrackShared.h refreshTrackMenu() fills it from the tree, trackmenu_walk_*() draw it.
    trackmenu_model_t tm {};

    // Tempo set on the unit (encoder). While an outside source leads, model.bpm shows that source's tempo instead.
    double manualBpm = 120.0;
    double flashUntil = 0.0;                 // SYNC label flashing until (s): encoder turned while locked
    class DjLinkKeyFinder* djKey = nullptr;  // [djkey] running only while KEY SOURCE = PRO DJ LINK under PRO DJ LINK sync
    SyncFeed* feed = nullptr;                // the running outside source (Pro DJ Link / MIDI clock), if any
    LinkSync* ableton = nullptr;             // Ableton Link, when chosen
    Sequencer* seq = nullptr;                // [sequencer] step sequencer (owned by the shell)
    MidiHub* midi = nullptr;                 // [midi] MIDI in/out (pads on MIDI tracks, UTILITY MIDI rows)
    jam::Recorder* jam = nullptr;            // [jamrec] REC JAM (owned by the shell)
    SamplingService* sampling = nullptr;     // [sampling] input, recorder, record buffer, WAV writer
    // [sampling2] LIVE SAMPLING pad / TRACK lamps (PadModes::lamps): page shown since enterAt; rec = the track whose take
    // runs (blinks from recAt), -1 none. Stock (emulator): pads dark 225 ms, all red 225 / off 225 / red 225 ms, then
    // each track with content in its normal colour (the selection not bright), the recording pad blinking 240 / 240 ms;
    // the TRACK lamp blinks full / off 240 / 240 ms (full first) from the entry.
    struct LiveLamps { bool on = false; double enterAt = 0; int rec = -1; double recAt = 0; } liveLamps;
    // [restracks] a page's pad picker (Page::padsPick): the picked pads lit in their track colour, the others dark
    struct PickLamps { bool on = false; uint32_t in = 0; } pickLamps;
    // [integrate] true while sampling writes a WAV (background writer) or a take is armed / recording: USB MASS
    // STORAGE refuses and standby waits, like for project I/O (set by Main, nullptr = never busy)
    std::function<bool()> samplingBusy;
    SongPlayer* song = nullptr;              // [song] the arrangement (ARRANGER, PLAY with ARRANGEMENT on)
    PageId xyFrom = PageId::Home;            // [modmatrix] where XY's BACK returns (HOME, or the MOD table's XY PAD button)
    PageId keyFrom = PageId::Home;           // [globalkey] where GLOBAL KEY's BACK returns (the page that opened it)
    PageId masterFrom = PageId::Mixer;       // [masterpage] where the MASTER page's BACK returns (the page that opened it)
    juce::String utilityRow;                 // [utilmenu] the row UTILITY opens on next, "SECTION|LABEL" (UtilityPage::openRow), then empty
    PageId modFrom = PageId::TmMod;          // [modmatrix] where the MOD table's BACK returns (XY or the TRACK MENU MOD dock)
    int openLfoDest = 0;                     // [fix163] the LFO full page opens with the list of DESTINATION (1) / DEST 2 (2)
    bool reopenPlaybackDetail = false;       // [song] BACK from SET SLICE / SET SCALE: the PLAYBACK full page again
    // [setslice] per track: the slice a SLICE pad last played = SET SLICE's selected slice (stock keeps one value at
    // SLICE No. knob / a tap writes it back). UI thread only (PadModes, SetSlicePage).
    int sliceSel[16] {};

    // [pads] touch-strip mode (MODE button: 0 PITCH, 1 REPEAT, 2 USER1, 3 USER2) and HOLD; lamps by PadModes, the
    // strip's function is the modulation side's
    int stripMode = 0;
    bool stripHold = false;

    // the latest panel state (pages read held buttons, e.g. SHIFT)
    panel_state_t panel {};

    // services, set by the shell / app
    std::function<void (juce::Rectangle<int>)> repaint;
    std::function<void (PageId)> go;
    std::function<void (int, int)> motionClear;          // [mixermotion] the Shell's CLEAR MOTION confirm for (track, dest)
    std::function<void (int, int)> motionOpen;           // [mixermotion] MOTION page on (track, dest; 0 = first lane), BACK = here
    std::function<bool (int, int)> touchShown;  // [tidy4] the shown page's touch (TRACK MENU: a focused tile's 2nd tap)
    std::function<void()> syncChanged;       // a sync setting changed: the app switches sources
    std::function<void (bool)> setPlaying;
    std::function<void (bool)> pluginTransport;        // [transportctl] a plug-in's PLAY (true) / STOP press (Shell: button path)
    std::function<void()> systemApply;                  // [system] LCD / pad brightness, metronome routing changed
    std::function<void()> audioCoresApply;              // [overflowfix] UTILITY AUDIO CORES changed: helpers restarted live
    std::function<void()> vbanApply;                    // [vban] UTILITY NETWORK AUDIO changed: the sender restarted
    std::function<juce::String (int)> oscInfo;          // [osc] UTILITY NETWORK CONTROL rows: 0 the address, 1 the clients
    std::function<void()> usbAudioApply;                // [usbaudio] UTILITY USB AUDIO OUT changed: gadget + stream rebuilt
    std::function<void()> pluginsChanged;               // [plugintrack] TRACK TYPE / plug-in picks changed: PluginRack::sync
    PluginRack* plugins = nullptr;                    // [plugintrack] plugin/PluginRack.h (owned by the shell)
    std::function<void (const char*)> goStandby;        // [system] standby now (USB / UTILITY / POWER)
    tcal::Calibration touchCal = tcal::loadBest();      // [system] raw touch -> screen (unit only)
    tcal::Point rawTouch;                               // [system] the latest raw touch reading (calibration page)

    static int buttonIndex (const char* name)
    {
        for (int i = 0; i < PANEL_BUTTONS; ++i) if (! std::strcmp (panel_button_name (i), name)) return i;
        return -1;
    }
    // [pads] the stock pad-sensing settings + the unit's calibration -> the panel's per-frame pad sensing
    void applyPadSense() const
    {
        panel_set_pad_sense (settings.padCurve, settings.padThreshold, settings.padSensitivity, settings.padCalib);
    }
    bool held (const char* name) const { const int i = buttonIndex (name); return i >= 0 && panel.buttons[i] != 0; }
    std::function<uint32_t()> treeChanges;   // [optui] counts the changes of the open project's tree (PadModes::treeChanges); unset = not known
    uint32_t treeGen() const { return treeChanges ? treeChanges() : 0; }   // 0 = read the tree
    double tickNow = 0.0;                    // [optui] the Shell tick's time while it runs (0 = read the clock)
    double nowSec() const { return tickNow > 0.0 ? tickNow : juce::Time::getMillisecondCounterHiRes() / 1000.0; }

    // [merge] a tempo set on the unit (HOME encoder, BPM/QUANTIZE popup, TAP): engine + the project tree, so SAVE keeps
    // it. Stock: the scene's own bpm when it has one (> 0), else ProjectData projectBpm (UNVERIFIED which one stock's
    // encoder writes when the scene has none: we keep the scene at 0 = "follow the project").
    void editBpm (double bpm)
    {
        if (engine.isLinkFollowing()) return;              // [linkfollow] the BPM is greyed: Ableton Live sets it
        manualBpm = juce::jlimit (20.0, 300.0, std::round (bpm * 100.0) / 100.0);
        engine.setTempo (manualBpm);
        if (project == nullptr) return;
        project->bpm = manualBpm;
        auto sc = project->tree.getChildWithName ("SceneData" + juce::String (project->scene));
        if (sc.isValid() && (double) sc.getProperty ("bpm", 0.0) > 0.0) sc.setProperty ("bpm", manualBpm, nullptr);
        else project->tree.setProperty ("projectBpm", manualBpm, nullptr);
    }
};
