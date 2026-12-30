// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Machine settings. Stock's own choices are read (never written) from its settings file, so the app honours what the
// user set on stock; our additions live in our own file next to it.
//
// Stock file /root/data/Toraiz_SP16.dat: 8-byte header, then 140-byte records {u32 id, ..., i32 value at +136}
// option strings read from the running app):
//   0x2d SYNC SOURCE SELECT       0xf0 INTERNAL, 0xf1 PRO DJ LINK, 0xf2 DIN MIDI, 0xf3 USB MIDI
//   0x16 PRO DJ LINK SYNC SETTING 0xc1 BPM SYNC, 0xc2 BEAT SYNC, 0xc3 BAR SYNC
//   0x2a MIDI OUT MODE (DIN)      0x110 + choice      0x2b MIDI OUT MODE (USB)  0x120 OUT, 0x121 OUT + MIDI IN
//   OUT, OUT + MIDI IN, OUT + USB IN, THRU (MIDI IN), THRU (USB IN)
//   [pads] 0x02 PAD CURVE -3..3 (Hard 3 .. Linear 0 .. Soft 3; outside = 0), 0x0e PAD THRESHOLD 1..16 (else 5),
//   Pad calibration /root/data/padcalibration.xml <PadCalibrationData CALIB_VALUE_PAD1..16/> (calib_pad_load
// Ours /root/data/sp16app_settings.xml: <SP16APP syncSource="ABLETON LINK" proDjLinkSync="BAR SYNC"
// midiOutDin="OUT" midiOutUsb="OUT" ... touchButtonResponse="ON RELEASE"/>. Written when
// the user changes a setting on our UTILITY page; a value there overrides stock's. Stock's file is never written, so
// stock keeps its own settings when it runs again.
#pragma once
#include "Saver.h"               // [saver] the styles' names
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <JuceHeader.h>
#include "Features.h"     // [package] package.ini starting values
#include "PreTestCore.h"   // [pretest] unit-data fallback (boot-menu sessions)
#include "mod/ModCore.h"   // [atfeel] AT feel choice tables
#include "TimeCore.h"      // [clock] NETWORK TIME names
#include "Normalize.h"     // [normalize] target / AUTO NORMALIZE names
extern "C" {
#include "../../src/theme.h"   // [theme]
}

enum class SyncSource { Internal, ProDjLink, DinMidi, UsbMidi, AbletonLink };
enum class ProDjLinkMode { Bpm, Beat, Bar };
enum class MidiOutDin { Out, OutPlusMidiIn, OutPlusUsbIn, ThruMidiIn, ThruUsbIn };    // [midi] stock order
enum class MidiOutUsb { Out, OutPlusMidiIn };                                         // [midi]

struct MachineSettings
{
    SyncSource sync = SyncSource::Internal;
    ProDjLinkMode pdjl = ProDjLinkMode::Bpm;
    bool keyLink = false;                    // [djkey] KEY SOURCE: false MANUAL, true PRO DJ LINK (follows the master player's key)
    int masterPlayer = 0;
    MidiOutDin midiOutDin = MidiOutDin::Out;                                          // [midi]
    MidiOutUsb midiOutUsb = MidiOutUsb::Out;                                          // [midi]
    bool cpuMeter = false;                                                            // [pads] 1.0.0 (user 2026-12-15): missing = hidden
    // [clock] UTILITY > SYSTEM > DATE / TIME (ours, per unit): the status-bar clock, the time zone (TimeCore.h zones() id; POSIX
    // TZ strings: stock has no tz database), NETWORK TIME 0 AUTO / 1 ROUTER ONLY / 2 OFF (NetTime.h)
    bool showClock = true;
    juce::String timeZone = "America/Chicago";
    int netTime = 0;
    juce::StringArray recentUtility;   // [utilmenu] UTILITY > RECENT: the settings changed there last ("SECTION|LABEL"), newest first
    int gpuGraphics = 0;    // [gpu] GPU GRAPHICS 0 AUTO / 1 ON / 2 OFF (next start); gpuFb: the GPU's plane, 1 overlay fb1 / 0 fb0
    int gpuFb = 1;
    bool midiInToMidiTracks = true;   // [stockgaps2] ours: MIDI IN notes on a MIDI / AS-1 track's channel go out on it (stock: dropped)
    bool animFxIcons = true;   // [fxanim] ANIMATED FX ICONS ON / OFF (TRACK MENU FX row icons + LFO trace while playing)
    int vbanMode = 0;                    // [vban] NETWORK AUDIO: 0 OFF, 1 OUTPUTS (8 ch), 2 TRACKS (master + 4 x 8 ch)
    int usbAudioMode = 0;                // [usbaudio] USB AUDIO OUT (6.12): 0 OFF (USB MIDI only), 1 MASTER (2 ch), 2 STEMS (40 ch)
    bool vbanTwice = false;                  // [vbantwice] SEND TWICE: every packet again ~17 ms later (Wi-Fi phones; on when a PHONE is picked)
    bool vbanIdle = true;                    // [vbanidle] SLEEP WHEN SILENT: 20 min below -70 dBFS -> no packets until sound
    juce::String vbanTarget = "255.255.255.255";   // [vban] where the streams go (broadcast = every computer on the network)
    int netFormat = 0;                   // [aes67] NETWORK AUDIO FORMAT: 0 VBAN, 1 AES67 (RTP + SAP)
    int waveStyle = 1;      // [wavelook] WAVEFORM STYLE (src/wavelook.h WL_*): 0 STOCK, 1 TWO TONE (the default), [wavestyles] 3 BAND ... HEAT
    static const char* waveStyleName (int v) { static const char* n[7] = { "STOCK", "TWO TONE", "3 BAND", "OUTLINE", "BARS", "GLOW", "HEAT" }; return n[juce::jlimit (0, 6, v)]; }
    static int waveStyleFrom (const juce::String& s) { for (int i = 0; i < 7; ++i) if (s == waveStyleName (i)) return i; return 1; }
    int theme = 0;          // [theme] THEME: DARK / EMBER / NIGHT / CONTRAST / DAY (src/theme.h ids; DARK was STOCK); NIGHT also dims the pads
    static int themeFrom (const juce::String& name) { const int i = theme_find (name.toRawUTF8()); return i < 0 ? 0 : i; }
    static const char* gpuGraphicsName (int v) { static const char* n[3] = { "AUTO", "ON", "OFF" }; return n[juce::jlimit (0, 2, v)]; }
    // [filesroot] the sample preview, shared by BROWSE (its SETTING list) and FILES (its bottom strip): MONITOR 0 Master
    // + Headphones / 1 Headphones, VOLUME 0..127 (stock defaults 0 / 50: BROWSE's per-run values until now); FILES'
    // PREVIEW on / off (ours, default ON as BROWSE's)
    int previewMonitor = 0, previewVolume = 50;
    int libraryOpen = 0;                                                    // [library] BROWSE opens on: 0 FOLDERS, 1 SOUNDS
    bool filesPreview = true;
    int padCurve = 0, padThreshold = 5, padSensitivity = 5;                           // [pads] stock defaults
    bool padModeOver1s = false;                                                       // [pads] PAD MODE SELECT RESPONSE
    bool trackPadSilent = false;                                                      // [silenttrack] TRACK PAD: PLAY / SILENT
    int push2 = 0;                                                                    // [push2] PUSH 2: 0 OFF, 1 VIA BRIDGE (UDP 6990), 2 USB (on the SP-16)
    // [osc] SP16-OSC (the open OSC standard, ~/code/sp16-osc): UTILITY > NETWORK > OSC CONTROL 0 OFF (default:
    // SPEC 9.1 "off by default") / 1 FEEDBACK ONLY (input ignored) / 2 ON. Hand-edited, kept: oscPort (9016),
    // oscFeedbackPort (9017), oscUnitName (the mDNS / hello name, "SP-16"). oscDeviceId: 4 hex digits made once at
    // random (never from a MAC / serial: SPEC 4.6), written at the first OSC start.
    int oscMode = 0, oscPort = 9016, oscFeedbackPort = 9017;
    juce::String oscUnitName { "SP-16" }, oscDeviceId;
    static const char* oscModeName (int v) { static const char* n[3] = { "OFF", "FEEDBACK ONLY", "ON" }; return n[v < 0 || v > 2 ? 0 : v]; }
    int pushEncSpeed = 1;                                                             // [push2flow] Push encoder feel: 0 SLOW, 1 NORMAL (Live-like), 2 FAST
    bool pushEncAccel = true;                                                         // [push2flow] Push's fast-spin acceleration (capped) on / off
    int pushScreenAnim = 0;                                                           // [push2anim] Push screen animation: 0 FULL, 1 REDUCED, 2 OFF
    // [push2dec] PUSH SETUP + Quantize (push::Config; machine settings, never the project). pushHwSet: PAD CURVE / LED /
    // DISPLAY were changed on the Setup page once (written, and sent to Push at connect); never = Push's own values stay
    int pushPadCurve = 1, pushLedBrightness = 127, pushDisplayBrightness = 255;
    bool pushHwSet = false;
    int pushTicksPerDetent = 7, pushWorkflow = 0, pushQuantGrid = 3, pushQuantAmount = 100;   // KNOB SPEED 10/7/4, 0 TRACK 1 ROW, push::quantGridName index
    static const char* pushQuantName (int i) { static const char* n[6] = { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }; return n[juce::jlimit (0, 5, i)]; }
    void loadPush (const juce::XmlElement& x)
    {
        pushHwSet = x.hasAttribute ("pushPadCurve");
        { const auto v = x.getStringAttribute ("pushPadCurve", "NORMAL"); pushPadCurve = v == "SOFT" ? 0 : v == "HARD" ? 2 : 1; }
        pushLedBrightness = juce::jlimit (8, 127, x.getIntAttribute ("pushLedBrightness", 127));
        pushDisplayBrightness = juce::jlimit (16, 255, x.getIntAttribute ("pushDisplayBrightness", 255));
        { const auto v = x.getStringAttribute ("pushKnobSpeed", "NORMAL"); pushTicksPerDetent = v == "SLOW" ? 10 : v == "FAST" ? 4 : 7; }
        pushWorkflow = x.getStringAttribute ("pushWorkflow", "TRACK") == "ROW" ? 1 : 0;
        pushQuantGrid = 3;
        for (int i = 0; i < 6; ++i) if (x.getStringAttribute ("pushQuantizeTo") == pushQuantName (i)) pushQuantGrid = i;
        pushQuantAmount = juce::jlimit (0, 100, x.getIntAttribute ("pushQuantizeAmount", 100));
    }
    void savePush (juce::XmlElement& x) const
    {
        if (pushHwSet)
        {
            x.setAttribute ("pushPadCurve", pushPadCurve == 0 ? "SOFT" : pushPadCurve == 2 ? "HARD" : "NORMAL");
            x.setAttribute ("pushLedBrightness", pushLedBrightness);
            x.setAttribute ("pushDisplayBrightness", pushDisplayBrightness);
        }
        x.setAttribute ("pushKnobSpeed", pushTicksPerDetent >= 10 ? "SLOW" : pushTicksPerDetent <= 4 ? "FAST" : "NORMAL");
        x.setAttribute ("pushWorkflow", pushWorkflow == 1 ? "ROW" : "TRACK");
        x.setAttribute ("pushQuantizeTo", pushQuantName (pushQuantGrid));
        x.setAttribute ("pushQuantizeAmount", pushQuantAmount);
    }
    juce::String knownDevices;                                                        // [mididetect] devdet::Memory text
    // [atfeel] AFTERTOUCH SETTING feel (ours, machine-wide; mod/ModCore.h atfeel): AT SENSITIVITY 1..10, AT CURVE
    // -1 SOFT / 0 LINEAR / 1 HARD, AT THRESHOLD / AT ATTACK = choice index; defaults = 1.63's fixed feel
    bool stripSqueeze = true;                                                         // [stripsq] TOUCH STRIP ON TALKING DRUMS: SQUEEZE (its PITCH mode), else PITCH
    int atSens = 1, atCurve = 0, atThreshold = 2, atAttack = 1;
    static const char* atCurveName (int c) { return c < 0 ? "SOFT" : c > 0 ? "HARD" : "LINEAR"; }
    // XML: atSensitivity 1..10, atCurve SOFT / LINEAR / HARD, atThreshold raw units, atAttack ms (missing = default)
    void loadAtFeel (const juce::XmlElement& x)
    {
        stripSqueeze = x.getStringAttribute ("stripOnDrums", "SQUEEZE") != "PITCH";    // [stripsq]
        atSens = juce::jlimit (1, 10, x.getIntAttribute ("atSensitivity", 1));
        atCurve = x.getStringAttribute ("atCurve") == "SOFT" ? -1 : x.getStringAttribute ("atCurve") == "HARD" ? 1 : 0;
        atThreshold = nearestIndex (mod::atfeel::thrOf, mod::atfeel::kThrN, x.getIntAttribute ("atThreshold", 16));
        atAttack = nearestIndex (mod::atfeel::atkMsOf, mod::atfeel::kAtkN, x.getIntAttribute ("atAttack", 5));
    }
    void saveAtFeel (juce::XmlElement& x) const
    {
        if (! stripSqueeze) x.setAttribute ("stripOnDrums", "PITCH");
        x.setAttribute ("atSensitivity", atSens); x.setAttribute ("atCurve", atCurveName (atCurve));
        x.setAttribute ("atThreshold", mod::atfeel::thrOf (atThreshold)); x.setAttribute ("atAttack", mod::atfeel::atkMsOf (atAttack));
    }
    static int nearestIndex (int (*val) (int), int n, int v) { int b = 0; for (int i = 1; i < n; ++i) if (std::abs (val (i) - v) < std::abs (val (b) - v)) b = i; return b; }
    bool touchOnRelease = true;                  // [touch2] TOUCH BUTTON RESPONSE (ours): ON RELEASE (stock) / ON TOUCH
    bool muteMemoryScene = false;                // [patmute] MUTE MEMORY (ours): PATTERN (default, the 1.62 / 1.63 mod) / SCENE (stock)
    bool muteCut = false;                        // [ringout] MUTE (ours): RING OUT (default, bloomtone's 1.61 MIDI-mute) / CUT (stock)
    static const char* muteModeName (bool cut) { return cut ? "CUT" : "RING OUT"; }   // [ringout]
    static const char* muteMemoryName (bool scene) { return scene ? "SCENE" : "PATTERN"; }   // [patmute]
    // [scenekeys] SCENE KEYS (ours): PICK PATTERN (default, stock) / PATTERN 1 / SAME PATTERN (EMBER16 before 2.0)
    int sceneKeys = 0;
    static const char* sceneKeysName (int v) { static const char* n[3] = { "PICK PATTERN", "PATTERN 1", "SAME PATTERN" }; return n[v < 0 || v > 2 ? 0 : v]; }
    bool zeroSnap = false;                       // [sampleedit] ZERO SNAP (ours): SAMPLING/EDIT + PLAYBACK markers on zero crossings
    int liveStart = 0;                           // [qrec] LIVE SAMPLING START while playing: STEP (default, as stock) / BAR / PATTERN
    static const char* liveStartName (int v) { static const char* n[3] = { "STEP", "BAR", "PATTERN" }; return n[v < 0 || v > 2 ? 0 : v]; }
    int normTarget = norm::kDefaultTarget;       // [normalize] SAMPLING/EDIT NORMALIZE target (index into norm::kTargetDb; -1 dBFS)
    int autoNormalize = norm::kDefaultAuto;      // [normalize] AUTO NORMALIZE new takes: OFF / RESAMPLE ONLY (default) / ALL TAKES
    //   0x19 METRONOME MONITOR 0xd0 Master + Headphones / 0xd1 Headphones; 0x18 METRONOME VOLUME (number);
    //   0x06 SCREEN SAVER 0x20 ON / 0x21 OFF; 0x07 AUTO STANDBY 0x30 ON / 0x31 OFF; 0x0a CHARACTER PRIORITY 0x70..0x73
    int metroMonitor = 0, metroVolume = 100, countIn = 0;          // monitor 0 = Master + Headphones; count in bars
    //   "Master + Headphones" and clicks on MAIN 9 x 0.438 peak in 4 s at 120, ours the same on MAIN (+ PHONES; stock's
    //   PHONES stream is silent in the emulator). A unit whose stock file holds 0x19 = 0xd1 (ours read from it) is
    //   Headphones on both.
    int lcdBrightness = 3, padBrightness = 4, charPriority = 0;    // stock fallbacks: LCD 3, pads NORMAL, Default
    // [sys] CHARACTER PRIORITY: stored and shown, but it draws nothing different in ours. What stock does with it:
    //   0x70..0x73, missing = 0x70; hint table en / zh / zh / ko); a word detected as ja / zh / zh-cn / zh-tw / ko is
    //   forced to the priority's language (Default -> ja, Chinese(simplified) -> zh-cn, Chinese(traditional) -> zh-tw,
    //   Pioneer_GB18030_Kanji, zh-tw Pioneer_BIG5+HKSCS, ko Pioneer_KSX1001, every other language Pioneer_ISO8859 -
    //   18 px BDF bitmap fonts in the firmware's /usr/share/fonts/bdf (2.1 / 8.1 / 5.3 / 1.0 MB). So the setting only
    //   decides which CJK glyph set draws Han / Kana / Hangul in names (projects, samples, pad labels). Ours draws all
    //   text with decker.ttf (Latin only) and has no CJK glyph source: emulator, project "漢字テスト.prj" on the stick,
    //   our OPEN list shows 5 empty boxes + ".prj" whatever the setting - a parity gap (a lazy BDF glyph fallback read
    //   from /usr/share/fonts/bdf on the unit would close it). The BDF FAMILY_NAMEs equal the table names. Stock in the
    //   emulator with that project on the stick: the OPEN list stopped half drawn and ignored input for > 40 s (twice),
    //   so stock's CJK look is still UNVERIFIED (likely the first load of the BDF fonts; check on a unit).
    bool screenSaver = true, autoStandby = true;
    int saverStyle = 0;                          // [saver] while screenSaver is ON (Saver.h): 0 GLOW (default), 1 PADS ONLY, 2 BLACK = stock
    // [unitfix3] ANALOG FILTER (hardware): "analogFilter" AUTO (default: the loop opens on the unit, the watchdog falls back
    // to the dry path when the return stops) / OFF (forced off). The old "analogFilterLoop" key is ignored: every save
    // wrote OFF there, so it says nothing about the user's choice.
    bool analogLoop = true;
    bool sampleOnDemand = false;                 // [ondemand] SAMPLE LOADING (ours): ALL AT OPEN (default) / ON DEMAND
    // [pcm] UTILITY MAX SAMPLE LENGTH (ours): 32 s (default, stock-safe) / 64 s ("maxSampleLength" 32 / 64). Hand-edited,
    // kept on save: sampleBudgetMB (ON DEMAND budget, 0 = 256), sampleStorage ("float" = the old float storage, A/B),
    // pcm24 ("wide" = 24-bit in int32 instead of packed, A/B). All apply from the next project open / start.
    bool maxSample64 = false;
    int sampleBudgetMB = 0;
    juce::String sampleStorage, pcm24;
    juce::String screenLevel;                    // [plaits-screen] hand-edited, kept: "0".."4" / "auto [4 thresholds]" (plugin/ScreenLevel.h)
    static const char* maxSampleName (bool long64) { return long64 ? "64 sec." : "32 sec."; }
    // read before the first project opens (as readSampleOnDemand); Main applies them (applySampleSettings there)
    struct SampleSettings { bool long64 = false; int budgetMB = 0; juce::String storage, p24; };
    static SampleSettings readSampleSettings()
    {
        SampleSettings r;
        if (auto xml = feat::settingsXml (ourFile)   /* [package] */)
        {
            r.long64 = xml->getIntAttribute ("maxSampleLength", 32) == 64;
            r.budgetMB = xml->getIntAttribute ("sampleBudgetMB", 0);
            r.storage = xml->getStringAttribute ("sampleStorage"); r.p24 = xml->getStringAttribute ("pcm24");
        }
        return r;
    }
    // [pretest] hand-edited only (no UTILITY row), kept on save: threadMap (src/threads.h; "" = defaults, "off"),
    // memLock ("current" default / "all" / "off"); read before the devices open (Main.cpp), here only to keep them
    juce::String threadMap, memLock;
    juce::String audioPeriod, audioPeriods, audioProfile;   // [unitfix] hand-edited too: ALSA period 64/128/256, periods 2..4, profile 1
    juce::String audioCores { "3" }, audioCoresTune;        // [multicore] hand-edited: 1 / 2 / 3 / AUTO; "spin:150,wake:300,steal:60,min:40,force:0,keep:55,hold:3000"
                                                            // 1.0.0 (user 2026-12-15): no setting = BACKUP (3 cores, overflow)
                                                            // [xrunlog] 2.0: no setting = ALL CORES (feat::audioCoresOf)
    juce::String audioCoresMode { "balance" };              // [overflow] "overflow" (BACKUP) / "balance" (ALL CORES); always saved from 2.0
    // [overflowfix] UTILITY AUDIO CORES: 0 1 CORE (audioCores 1 / AUTO / none), 1 BACKUP (3, overflow), 2 ALL CORES (3, balance)
    static const char* audioCoresName (int v) { static const char* n[3] = { "1 CORE", "BACKUP", "ALL CORES" }; return n[v < 0 || v > 2 ? 0 : v]; }
    int audioCoresChoice() const
    {
        const int c = audioCores.trim().getIntValue();
        if (c < 2) return 0;
        return audioCoresMode.equalsIgnoreCase ("balance") ? 2 : 1;
    }
    void setAudioCoresChoice (int v)
    {
        audioCores = v == 0 ? "1" : "3";
        audioCoresMode = v == 2 ? "balance" : "overflow";    // [xrunlog] explicit (an empty mode read as BACKUP before 2.0)
    }
    // [lowlat] UTILITY AUDIO BUFFER: the ALSA period x periods (audioPeriod / audioPeriods), from the next start.
    // In order of latency (the buffer = period x periods): 0 = 128 x 2 ([buffer128]), 1 = 64 x 2 (stock, the default),
    // 2 = 48 x 2, 3 = 32 x 3, 4 = 32 x 2. The file keeps the period and the number of periods, never this index, so
    // choices saved before 128 x 2 existed mean what they meant. A hand-edited 256 shows as 128 x 2 until the row is changed.
    static constexpr int kAudioBuffers = 5, kAudioBufferDefault = 1;
    static const char* audioBufferName (int v)
    {
        static const char* n[kAudioBuffers] = { "128 x 2 (5.8 ms)", "64 x 2 (2.9 ms)", "48 x 2 (2.2 ms)", "32 x 3 (2.2 ms)", "32 x 2 (1.5 ms)" };
        return n[v < 0 || v >= kAudioBuffers ? kAudioBufferDefault : v];
    }
    int audioBufferChoice() const
    {
        const int p = audioPeriod.trim().getIntValue(), n = audioPeriods.trim().getIntValue();
        if (p == 128 || p == 256) return 0;
        if (p == 48) return 2;
        if (p == 32) return n == 3 ? 3 : 4;
        return kAudioBufferDefault;
    }
    void setAudioBufferChoice (int v)
    {
        static const int per[kAudioBuffers] = { 128, 64, 48, 32, 32 }, num[kAudioBuffers] = { 2, 2, 2, 3, 2 };
        v = v < 0 || v >= kAudioBuffers ? kAudioBufferDefault : v;
        audioPeriod = juce::String (per[v]); audioPeriods = juce::String (num[v]);
    }
    static const char* sampleLoadingName (bool onDemand) { return onDemand ? "ON DEMAND" : "ALL AT OPEN"; }
    // [ondemand] read before the first project opens (load() runs later in Main)
    static bool readSampleOnDemand()
    {
#ifdef SP16_TEST_ONDEMAND
        return true;                                                  // [lookahead] emulator test builds only
#endif
        auto xml = feat::settingsXml (ourFile)   /* [package] */;
        return xml != nullptr && xml->getStringAttribute ("sampleLoading") == sampleLoadingName (true);
    }
    int padCalib[16] { 242, 242, 242, 242, 242, 242, 242, 242, 242, 242, 242, 242, 242, 242, 242, 242 };
    bool padCalibFound = false;

    static constexpr const char* stockFile = PLAT_DATA_DIR "/Toraiz_SP16.dat";
    static constexpr const char* ourFile = PLAT_DATA_DIR "/sp16app_settings.xml";
    static constexpr const char* padCalibFile = PLAT_DATA_DIR "/padcalibration.xml";       // [pads] stock's, read only

    static const char* curveName (int c)                // -3..3
    {
        static const char* n[7] = { "Hard 3", "Hard 2", "Hard 1", "Linear", "Soft 1", "Soft 2", "Soft 3" };
        return n[juce::jlimit (-3, 3, c) + 3];
    }
    static juce::String thresholdName (int v) { return v == 1 ? "1 (Low)" : v == 5 ? "5 (Default)" : v == 16 ? "16 (High)" : juce::String (v); }
    static juce::String sensitivityName (int v) { return v == 1 ? "1 (Heavy)" : v == 5 ? "5 (Default)" : v == 16 ? "16 (Light)" : juce::String (v); }
    static const char* modeSelectName (bool over) { return over ? "OVER 1sec." : "IMMEDIATELY"; }
    static const char* touchResponseName (bool onRelease) { return onRelease ? "ON RELEASE" : "ON TOUCH"; }   // [touch2]

    static const char* name (SyncSource s)
    {
        switch (s)
        {
            case SyncSource::Internal:    return "INTERNAL";
            case SyncSource::ProDjLink:   return "PRO DJ LINK";
            case SyncSource::DinMidi:     return "DIN MIDI";
            case SyncSource::UsbMidi:     return "USB MIDI";
            case SyncSource::AbletonLink: return "ABLETON LINK";
        }
        return "?";
    }
    static const char* name (MidiOutDin m)                                            // [midi]
    {
        static const char* n[] = { "OUT", "OUT + MIDI IN", "OUT + USB IN", "THRU (MIDI IN)", "THRU (USB IN)" };
        return n[juce::jlimit (0, 4, (int) m)];
    }
    static const char* name (MidiOutUsb m) { return m == MidiOutUsb::Out ? "OUT" : "OUT + MIDI IN"; }   // [midi]
    static const char* metroMonitorName (int v) { return v == 1 ? "Headphones" : "Master + Headphones"; }
    static const char* countInName (int v) { static const char* n[3] = { "OFF", "1 BAR", "2 BAR" }; return n[juce::jlimit (0, 2, v)]; }
    static const char* padBrightnessName (int v) { static const char* n[4] = { "DIMMED 3", "DIMMED 2", "DIMMED 1", "NORMAL" }; return n[juce::jlimit (1, 4, v) - 1]; }
    static const char* onOffName (bool on) { return on ? "ON" : "OFF"; }
    static const char* charPriorityName (int v)
    {
        static const char* n[4] = { "Default", "Chinese(simplified characters)", "Chinese(traditional characters)", "Korean" };
        return n[juce::jlimit (0, 3, v)];
    }

    static const char* name (ProDjLinkMode m) { return m == ProDjLinkMode::Bpm ? "BPM SYNC" : m == ProDjLinkMode::Beat ? "BEAT SYNC" : "BAR SYNC"; }

    void load()
    {
        juce::MemoryBlock mb;
        if (juce::File (pretest::unitdata::path ("Toraiz_SP16.dat").c_str()).loadFileAsData (mb) && mb.getSize() >= 8 + 140)   // [pretest] stick copy, else the unit's (read only)
        {
            auto* d = static_cast<const uint8_t*> (mb.getData());
            for (size_t off = 8; off + 140 <= mb.getSize(); off += 140)
            {
                const uint32_t id = juce::ByteOrder::littleEndianInt (d + off);
                const int value = (int) juce::ByteOrder::littleEndianInt (d + off + 136);
                if (id == 0x2d && value >= 0xf0 && value <= 0xf3) sync = (SyncSource) (value - 0xf0);
                if (id == 0x16 && value >= 0xc1 && value <= 0xc3) pdjl = (ProDjLinkMode) (value - 0xc1);
                if (id == 0x2a && value >= 0x110 && value <= 0x114) midiOutDin = (MidiOutDin) (value - 0x110);   // [midi]
                if (id == 0x2b && value >= 0x120 && value <= 0x121) midiOutUsb = (MidiOutUsb) (value - 0x120);   // [midi]
                if (id == 0x02) padCurve = value >= -3 && value <= 3 ? value : 0;                              // [pads]
                if (id == 0x0e) padThreshold = value >= 1 && value <= 16 ? value : 5;
                if (id == 0x0f) padSensitivity = value >= 1 && value <= 16 ? value : 5;
                if (id == 0x11) padModeOver1s = value == 0x61;
                if (id == 0x19 && (value == 0xd0 || value == 0xd1)) metroMonitor = value - 0xd0;            // [system]
                if (id == 0x18 && value >= 0 && value <= 127) metroVolume = value;
                if (id == 0x13 && value >= 0x90 && value <= 0x92) countIn = value - 0x90;
                if (id == 0x05 && value >= 1 && value <= 5) lcdBrightness = value;
                if (id == 0x2f && value >= 1 && value <= 4) padBrightness = value;
                if (id == 0x06 && (value == 0x20 || value == 0x21)) screenSaver = value == 0x20;
                if (id == 0x07 && (value == 0x30 || value == 0x31)) autoStandby = value == 0x30;
                if (id == 0x0a && value >= 0x70 && value <= 0x73) charPriority = value - 0x70;
            }
        }
        if (auto xml = feat::settingsXml (ourFile)   /* [package] */)
        {
            for (int i = 0; i <= (int) SyncSource::AbletonLink; ++i)
                if (xml->getStringAttribute ("syncSource") == name ((SyncSource) i)) sync = (SyncSource) i;
            for (int i = 0; i <= (int) ProDjLinkMode::Bar; ++i)
                if (xml->getStringAttribute ("proDjLinkSync") == name ((ProDjLinkMode) i)) pdjl = (ProDjLinkMode) i;
            for (int i = 0; i <= (int) MidiOutDin::ThruUsbIn; ++i)                                       // [midi]
                if (xml->getStringAttribute ("midiOutDin") == name ((MidiOutDin) i)) midiOutDin = (MidiOutDin) i;
            for (int i = 0; i <= (int) MidiOutUsb::OutPlusMidiIn; ++i)                                   // [midi]
                if (xml->getStringAttribute ("midiOutUsb") == name ((MidiOutUsb) i)) midiOutUsb = (MidiOutUsb) i;
            cpuMeter = xml->getStringAttribute ("cpuMeter", "DISABLE") != "DISABLE";                  // [pads] default off (1.0.0)
            showClock = xml->getStringAttribute ("clock", "ON") != "OFF";                                  // [clock]
            timeZone = xml->getStringAttribute ("timeZone", "America/Chicago");
            for (int i = 0; i < 3; ++i) if (xml->getStringAttribute ("networkTime", "AUTO") == timecore::modeName (i)) netTime = i;
            recentUtility = juce::StringArray::fromTokens (xml->getStringAttribute ("utilityRecent"), ";", "");   // [utilmenu]
            recentUtility.removeEmptyStrings();
            for (int i = 0; i < 3; ++i) if (xml->getStringAttribute ("gpuGraphics") == gpuGraphicsName (i)) gpuGraphics = i;   // [gpu]
            gpuFb = xml->getIntAttribute ("gpuFb", 1) == 0 ? 0 : 1;                                   // [gpu]
            waveStyle = waveStyleFrom (xml->getStringAttribute ("waveformStyle", "TWO TONE"));          // [wavelook]
            theme = themeFrom (xml->getStringAttribute ("theme", "DARK"));   // "STOCK" (old files) = DARK                                // [theme]
            // [noStock] an old file's skin="STOCK" / "OWN" is ignored: EMBER16 always draws from its own set
            animFxIcons = xml->getStringAttribute ("animatedFxIcons", "ON") != "OFF";                  // [fxanim]
            {   // [usbaudio]
                const auto u = xml->getStringAttribute ("usbAudioOut", "OFF");
                usbAudioMode = u == "MASTER" ? 1 : u == "STEMS" ? 2 : 0;
            }
            {   // [vban]
                const auto m = xml->getStringAttribute ("vbanSend", "OFF");
                vbanMode = m == "OUTPUTS" ? 1 : m == "TRACKS" ? 2 : 0;
                vbanTarget = xml->getStringAttribute ("vbanTarget", "255.255.255.255").trim();
                if (vbanTarget.isEmpty()) vbanTarget = "255.255.255.255";
                vbanIdle = xml->getStringAttribute ("vbanSleep", "20 MIN") != "NEVER";      // [vbanidle]
                vbanTwice = xml->getBoolAttribute ("vbanTwice", false);                    // [vbantwice]
                netFormat = xml->getStringAttribute ("netFormat", "VBAN") == "AES67" ? 1 : 0;   // [aes67]
            }
            midiInToMidiTracks = xml->getStringAttribute ("midiInToMidiTracks", "ON") != "OFF";        // [stockgaps2]
            masterPlayer = juce::jlimit (0, 4, xml->getIntAttribute ("masterPlayer", 0));             // [tidy2]
            keyLink = xml->getStringAttribute ("keySource", "MANUAL") == "PRO DJ LINK";                // [djkey]
            if (xml->hasAttribute ("padCurve")) padCurve = juce::jlimit (-3, 3, xml->getIntAttribute ("padCurve"));
            if (xml->hasAttribute ("padThreshold")) padThreshold = juce::jlimit (1, 16, xml->getIntAttribute ("padThreshold"));
            if (xml->hasAttribute ("padSensitivity")) padSensitivity = juce::jlimit (1, 16, xml->getIntAttribute ("padSensitivity"));
            if (xml->hasAttribute ("padModeSelect")) padModeOver1s = xml->getStringAttribute ("padModeSelect") == modeSelectName (true);
            trackPadSilent = xml->getStringAttribute ("trackPad", "PLAY") == "SILENT";                // [silenttrack]
            { const auto v = xml->getStringAttribute ("push2", "OFF"); push2 = v == "BRIDGE" ? 1 : v == "USB" ? 2 : 0; }   // [push2]
            for (int i = 0; i < 3; ++i) if (xml->getStringAttribute ("oscControl", "OFF") == oscModeName (i)) oscMode = i;   // [osc]
            oscPort = juce::jlimit (1024, 65535, xml->getIntAttribute ("oscPort", 9016));
            oscFeedbackPort = juce::jlimit (1024, 65535, xml->getIntAttribute ("oscFeedbackPort", 9017));
            oscUnitName = xml->getStringAttribute ("oscUnitName", "SP-16").substring (0, 40);
            if (oscUnitName.trim().isEmpty()) oscUnitName = "SP-16";
            oscDeviceId = xml->getStringAttribute ("oscDeviceId").toLowerCase().retainCharacters ("0123456789abcdef").substring (0, 8);
            if (oscDeviceId.length() < 4) oscDeviceId = {};
            { const auto v = xml->getStringAttribute ("pushEncSpeed", "NORMAL"); pushEncSpeed = v == "SLOW" ? 0 : v == "FAST" ? 2 : 1; }   // [push2flow]
            pushEncAccel = xml->getStringAttribute ("pushEncAccel", "ON") != "OFF";
            { const auto v = xml->getStringAttribute ("pushScreenAnim", "FULL"); pushScreenAnim = v == "OFF" ? 2 : v == "REDUCED" ? 1 : 0; }   // [push2anim]
            loadPush (*xml);                                                                             // [push2dec]
            knownDevices = xml->getStringAttribute ("knownDevices");                                   // [mididetect]
            loadAtFeel (*xml);                                                                           // [atfeel]
            touchOnRelease = xml->getStringAttribute ("touchButtonResponse", touchResponseName (true)) != touchResponseName (false);   // [touch2]
            for (int i = 0; i < 3; ++i) if (xml->getStringAttribute ("sceneKeys", sceneKeysName (0)) == sceneKeysName (i)) sceneKeys = i;   // [scenekeys]
            muteMemoryScene = xml->getStringAttribute ("muteMemory", muteMemoryName (false)) == muteMemoryName (true);   // [patmute]
            muteCut = xml->getStringAttribute ("muteMode", muteModeName (false)) == muteModeName (true);   // [ringout]
            zeroSnap = xml->getStringAttribute ("zeroSnap", "OFF") == "ON";                              // [sampleedit]
            normTarget = norm::targetFromName (xml->getStringAttribute ("normalizeTarget").toRawUTF8());   // [normalize] missing = -1 dBFS
            { const auto v = xml->getStringAttribute ("liveSamplingStart"); liveStart = v == "PATTERN" ? 2 : v == "BAR" ? 1 : 0; }   // [qrec]
            autoNormalize = norm::autoFromName (xml->getStringAttribute ("autoNormalize").toRawUTF8());    // [normalize] missing = RESAMPLE ONLY
            previewMonitor = xml->getStringAttribute ("previewMonitor") == metroMonitorName (1) ? 1 : 0;   // [filesroot]
            previewVolume = juce::jlimit (0, 127, xml->getIntAttribute ("previewVolume", 50));
            filesPreview = xml->getStringAttribute ("filesPreview", "ON") != "OFF";
            libraryOpen = xml->getStringAttribute ("libraryOpen") == "SOUNDS" ? 1 : 0;   // [library]
            if (xml->hasAttribute ("metronomeMonitor")) metroMonitor = xml->getStringAttribute ("metronomeMonitor") == metroMonitorName (1) ? 1 : 0;   // [system]
            if (xml->hasAttribute ("metronomeVolume")) metroVolume = juce::jlimit (0, 127, xml->getIntAttribute ("metronomeVolume"));
            if (xml->hasAttribute ("countIn")) countIn = juce::jlimit (0, 2, xml->getIntAttribute ("countIn"));
            if (xml->hasAttribute ("lcdBrightness")) lcdBrightness = juce::jlimit (1, 5, xml->getIntAttribute ("lcdBrightness"));
            if (xml->hasAttribute ("padButtonBrightness")) padBrightness = juce::jlimit (1, 4, xml->getIntAttribute ("padButtonBrightness"));
            if (xml->hasAttribute ("screenSaver")) screenSaver = xml->getStringAttribute ("screenSaver") != "OFF";
            { const auto v = xml->getStringAttribute ("screenSaverStyle"); saverStyle = v == saver::styleName (1) ? 1 : v == saver::styleName (2) ? 2 : 0; }   // [saver]
            if (xml->hasAttribute ("autoStandby")) autoStandby = xml->getStringAttribute ("autoStandby") != "OFF";
            if (xml->hasAttribute ("characterPriority")) charPriority = juce::jlimit (0, 3, xml->getIntAttribute ("characterPriority"));
            analogLoop = xml->getStringAttribute ("analogFilter", "AUTO") != "OFF";                    // [unitfix3]
            sampleOnDemand = xml->getStringAttribute ("sampleLoading") == sampleLoadingName (true);   // [ondemand]
            maxSample64 = xml->getIntAttribute ("maxSampleLength", 32) == 64;                         // [pcm]
            sampleBudgetMB = xml->getIntAttribute ("sampleBudgetMB", 0);
            screenLevel = xml->getStringAttribute ("screenLevel");
            sampleStorage = xml->getStringAttribute ("sampleStorage"); pcm24 = xml->getStringAttribute ("pcm24");
            threadMap = xml->getStringAttribute ("threadMap"); memLock = xml->getStringAttribute ("memLock");   // [pretest]
            audioPeriod = xml->getStringAttribute ("audioPeriod"); audioPeriods = xml->getStringAttribute ("audioPeriods");   // [unitfix]
            audioProfile = xml->getStringAttribute ("audioProfile");
            audioCoresTune = xml->getStringAttribute ("audioCoresTune");                                                      // [multicore]
            {   // [xrunlog] the one rule (Features.h): no audioCores = ALL CORES, a saved choice is kept
                const auto ac = feat::audioCoresOf (xml.get());
                audioCores = ac.cores; audioCoresMode = ac.balance ? "balance" : "overflow";
            }
        }
        if (auto cal = juce::XmlDocument::parse (juce::File (pretest::unitdata::path ("padcalibration.xml").c_str())))   // [pads] [pretest] stick, else the unit's
        {
            padCalibFound = true;
            for (int i = 0; i < 16; ++i)                    // stock: a missing attribute reads 0
                padCalib[i] = juce::jlimit (0, 1023, cal->getIntAttribute ("CALIB_VALUE_PAD" + juce::String (i + 1), 0));
        }
    }

    bool saveOurs() const
    {
        juce::XmlElement x ("SP16APP");
        x.setAttribute ("syncSource", name (sync));
        x.setAttribute ("proDjLinkSync", name (pdjl));
        x.setAttribute ("midiOutDin", name (midiOutDin));                             // [midi]
        x.setAttribute ("midiOutUsb", name (midiOutUsb));                             // [midi]
        x.setAttribute ("cpuMeter", cpuMeter ? "ENABLE" : "DISABLE");                 // [pads]
        x.setAttribute ("clock", onOffName (showClock));                                 // [clock]
        x.setAttribute ("timeZone", timeZone);
        x.setAttribute ("networkTime", timecore::modeName (netTime));
        if (! recentUtility.isEmpty()) x.setAttribute ("utilityRecent", recentUtility.joinIntoString (";"));   // [utilmenu]
        x.setAttribute ("gpuGraphics", gpuGraphicsName (gpuGraphics));                // [gpu]
        if (gpuFb != 1) x.setAttribute ("gpuFb", gpuFb);                              // [gpu]
        x.setAttribute ("waveformStyle", waveStyleName (waveStyle));                  // [wavelook]
        x.setAttribute ("vbanSend", vbanMode == 1 ? "OUTPUTS" : vbanMode == 2 ? "TRACKS" : "OFF");   // [vban]
        x.setAttribute ("usbAudioOut", usbAudioMode == 1 ? "MASTER" : usbAudioMode == 2 ? "STEMS" : "OFF");   // [usbaudio]
        x.setAttribute ("vbanTarget", vbanTarget);                                    // [vban]
        x.setAttribute ("vbanSleep", vbanIdle ? "20 MIN" : "NEVER");                   // [vbanidle]
        x.setAttribute ("vbanTwice", vbanTwice);                                       // [vbantwice]
        x.setAttribute ("netFormat", netFormat == 1 ? "AES67" : "VBAN");              // [aes67]
        x.setAttribute ("theme", theme_name (theme));                                  // [theme]
        x.setAttribute ("animatedFxIcons", animFxIcons ? "ON" : "OFF");               // [fxanim]
        x.setAttribute ("midiInToMidiTracks", onOffName (midiInToMidiTracks));        // [stockgaps2]
        if (masterPlayer != 0) x.setAttribute ("masterPlayer", masterPlayer);          // [tidy2]
        x.setAttribute ("keySource", keyLink ? "PRO DJ LINK" : "MANUAL");              // [djkey]
        x.setAttribute ("padCurve", padCurve);                                        // [pads] stock's file untouched
        x.setAttribute ("padThreshold", padThreshold);
        x.setAttribute ("padSensitivity", padSensitivity);
        x.setAttribute ("padModeSelect", modeSelectName (padModeOver1s));
        x.setAttribute ("trackPad", trackPadSilent ? "SILENT" : "PLAY");              // [silenttrack]
        x.setAttribute ("push2", push2 == 1 ? "BRIDGE" : push2 == 2 ? "USB" : "OFF");   // [push2]
        x.setAttribute ("oscControl", oscModeName (oscMode));                         // [osc]
        if (oscPort != 9016) x.setAttribute ("oscPort", oscPort);
        if (oscFeedbackPort != 9017) x.setAttribute ("oscFeedbackPort", oscFeedbackPort);
        if (oscUnitName != "SP-16") x.setAttribute ("oscUnitName", oscUnitName);
        if (oscDeviceId.isNotEmpty()) x.setAttribute ("oscDeviceId", oscDeviceId);
        x.setAttribute ("pushEncSpeed", pushEncSpeed == 0 ? "SLOW" : pushEncSpeed == 2 ? "FAST" : "NORMAL");   // [push2flow]
        x.setAttribute ("pushEncAccel", pushEncAccel ? "ON" : "OFF");
        x.setAttribute ("pushScreenAnim", pushScreenAnim == 2 ? "OFF" : pushScreenAnim == 1 ? "REDUCED" : "FULL");   // [push2anim]
        savePush (x);                                                                 // [push2dec]
        if (knownDevices.isNotEmpty()) x.setAttribute ("knownDevices", knownDevices);   // [mididetect]
        x.setAttribute ("touchButtonResponse", touchResponseName (touchOnRelease));  // [touch2]
        saveAtFeel (x);                                                               // [atfeel]
        x.setAttribute ("sceneKeys", sceneKeysName (sceneKeys));                    // [scenekeys]
        x.setAttribute ("muteMemory", muteMemoryName (muteMemoryScene));             // [patmute]
        x.setAttribute ("muteMode", muteModeName (muteCut));                         // [ringout]
        x.setAttribute ("zeroSnap", zeroSnap ? "ON" : "OFF");                         // [sampleedit]
        x.setAttribute ("normalizeTarget", norm::targetName (normTarget));            // [normalize]
        x.setAttribute ("liveSamplingStart", liveStartName (liveStart));             // [qrec]
        x.setAttribute ("autoNormalize", norm::autoName (autoNormalize));             // [normalize]
        x.setAttribute ("previewMonitor", metroMonitorName (previewMonitor));         // [filesroot]
        x.setAttribute ("previewVolume", previewVolume);
        x.setAttribute ("filesPreview", onOffName (filesPreview));
        x.setAttribute ("libraryOpen", libraryOpen ? "SOUNDS" : "FOLDERS");           // [library]
        x.setAttribute ("metronomeMonitor", metroMonitorName (metroMonitor));       // [system]
        x.setAttribute ("metronomeVolume", metroVolume);
        x.setAttribute ("countIn", countIn);
        x.setAttribute ("lcdBrightness", lcdBrightness);
        x.setAttribute ("padButtonBrightness", padBrightness);
        x.setAttribute ("screenSaver", onOffName (screenSaver));
        x.setAttribute ("screenSaverStyle", saver::styleName (saverStyle));          // [saver]
        x.setAttribute ("autoStandby", onOffName (autoStandby));
        x.setAttribute ("characterPriority", charPriority);
        x.setAttribute ("analogFilter", analogLoop ? "AUTO" : "OFF");                // [unitfix3]
        x.setAttribute ("sampleLoading", sampleLoadingName (sampleOnDemand));        // [ondemand]
        x.setAttribute ("maxSampleLength", maxSample64 ? 64 : 32);                   // [pcm]
        if (sampleBudgetMB > 0) x.setAttribute ("sampleBudgetMB", sampleBudgetMB);    // [pcm] hand-edited, kept
        if (sampleStorage.isNotEmpty()) x.setAttribute ("sampleStorage", sampleStorage);
        if (pcm24.isNotEmpty()) x.setAttribute ("pcm24", pcm24);
        if (screenLevel.isNotEmpty()) x.setAttribute ("screenLevel", screenLevel);     // [plaits-screen]
        if (threadMap.isNotEmpty()) x.setAttribute ("threadMap", threadMap);           // [pretest] kept
        if (memLock.isNotEmpty()) x.setAttribute ("memLock", memLock);
        if (audioPeriod.isNotEmpty()) x.setAttribute ("audioPeriod", audioPeriod);      // [unitfix] kept
        if (audioPeriods.isNotEmpty()) x.setAttribute ("audioPeriods", audioPeriods);
        if (audioProfile.isNotEmpty()) x.setAttribute ("audioProfile", audioProfile);
        if (audioCores.isNotEmpty()) x.setAttribute ("audioCores", audioCores);            // [multicore] kept
        if (audioCoresTune.isNotEmpty()) x.setAttribute ("audioCoresTune", audioCoresTune);
        if (audioCoresMode.isNotEmpty()) x.setAttribute ("audioCoresMode", audioCoresMode);   // [overflow] kept
        return x.writeTo (juce::File (ourFile));
    }
};
