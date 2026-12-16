// UTILITY: stock's settings list (src/utility.c draws it). Big encoder moves the cursor; press = edit in place,
// turn cycles the choices, press again sets it; BACK cancels an edit or leaves. Rows are only the settings our app
// really has: add a row to the table in fill() (label, choices, get, set, name) when a feature lands.
//   PROJECT SETTING (COMMON), TOUCH STRIP SETTING (...), PROJECT SETTING (MIDI IN): CLOCK, START/STOP/CONTINUE,
//   NOTE/CC, CHANNEL MAPPING, CHANNEL MAPPING RESET, SONG POSITION; PROJECT SETTING (MIDI OUT): CLOCK,
//   START/STOP/CONTINUE, NOTE/CC, (a popup row), SONG POSITION; MACHINE SETTING: SYNC SOURCE SELECT, MIDI OUT MODE (DIN),
//   MIDI OUT MODE (USB), PRO DJ LINK SYNC SETTING, PAD CURVE, ... (private/ref/stock_utility_sync.png).
// [midi] Ours: the MIDI IN / OUT switches (ENABLE / DISABLE, kept in the project's MidiSettingData, saved with it) and
// both MIDI OUT MODE rows. CHANNEL MAPPING (a 16-track popup) is not built yet; the project's channel maps are honoured.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../midi/MidiHub.h"
#include "../apps/AppRegistry.h"   // [fxapps] UTILITY > APPS
#include "../System.h"               // [system] USB MASS STORAGE MODE, INFORMATION
#include "../BootMenu.h"             // [bootmenu] USB MASS STORAGE MODE in a boot-menu session
#include "../WaveLook.h"             // [wavelook] WAVEFORM STYLE
#include "../Vban.h"                 // [vban] NETWORK AUDIO
#include "../NetFind.h"              // [vban] SEND TO: computers found on the network
#include "../mix/MixTree.h"          // [busboth] BUS FX (MASTER + SEND)
#include <functional>
#include <vector>
extern "C" {
#include "../../../src/utility.h"
#include "../../../src/project.h"   // [system] stock's popups (USB MASS STORAGE MODE)
}

class UtilityPage final : public Page
{
public:
    using Page::Page;

    const char* title() const override { return "UTILITY"; }

    void enter() override
    {
        finder.start();                                                    // [vban] SEND TO
        fill();
        // [system] stock (emulator 2026-11-26): the first visit opens on the first setting row, later visits on the row
        // left last (was: SYNC SOURCE SELECT every time)
        if (lastRow < 0 || lastRow >= util.n || util.rows[lastRow].header)
        { util.cursor = 0; while (util.cursor < util.n - 1 && util.rows[util.cursor].header) ++util.cursor; util.top = 0; }
        else util.cursor = lastRow;
        util.editing = 0; (void) rowSync;
        if (returnRow >= 0 && returnRow < util.n) { util.cursor = returnRow; utility_scroll_to_cursor (&util); }   // back from a sub-page
        returnRow = -1;
        utility_scroll_to_cursor (&util);
        utility_scroll_to_cursor (&util);
    }

    bool modal() const override { return pop.kind != POP_NONE || mapOpen; }     // [system] USB popups
    bool wantsPads() const override { return pop.kind != POP_NONE || mapOpen; } // [system] no pad plays under them
    void leave() override { lastRow = util.cursor; if (util.editing) cancelEdit(); finder.stop(); }   // [system]
    // [vban] SEND TO: new computers found -> the row's list grows (never while it is being edited)
    void tick() override
    {
        if (++findTicks < 100) return;                                     // every 0.5 s
        findTicks = 0;
        if (finder.version() == findSeen || (util.editing && util.cursor == sendToRow)) return;
        findSeen = finder.version();
        rebuildTargets (false);
        showValues();
        repaintList();
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c) { utility_walk (&util, e, c); if (mapOpen) walkMap (e, c); if (pop.kind != POP_NONE) popup_walk (&pop, e, c); });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (pop.kind != POP_NONE)                                          // [system] USB popups are modal: BACK = CANCEL,
        {                                                                  // OK by touch only, every other button swallowed
            if (! std::strcmp (n, "back")) popupButton (0);
            return true;
        }
        if (mapOpen)                                                  // [tidy2] press = edit / set, BACK = cancel / close
        {
            if (! std::strcmp (n, "selector")) { if (mapEdit >= 0) setMap (mapEdit, mapVal); else { mapEdit = mapCur; mapVal = mapCh (mapEdit); } repaintAll(); }
            else if (! std::strcmp (n, "back")) { if (mapEdit >= 0) mapEdit = -1; else mapOpen = false; repaintAll(); }
            return true;
        }
        if (! std::strcmp (n, "selector")) { press(); return true; }
        if (! std::strcmp (n, "back")) { if (util.editing) cancelEdit(); else app.go (PageId::Home); return true; }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (mapOpen)                                                  // [tidy2]
        {
            if (const int d = ps.enc_delta[6])
            {
                if (mapEdit >= 0) mapVal = juce::jlimit (-1, 15, mapVal + d);
                else mapCur = juce::jlimit (0, 15, mapCur + d);
                mapTop = juce::jlimit (mapCur - 13, mapCur, mapTop);
                repaintAll();
            }
            return;
        }
        if (pop.kind != POP_NONE) return; if (const int d = ps.enc_delta[6]) turn (d); }

    bool touch (int x, int y) override
    {
        if (mapOpen)                                                  // [tidy2] a row = cursor; outside = close
        {
            if (sp16_in (x, y, 650, 25, 40, 36) || ! sp16_in (x, y, 110, 25, 580, 433)) { mapEdit = -1; mapOpen = false; repaintAll(); }   // X / outside
            else if (mapEdit < 0 && x >= 113 && x < 675 && y >= 62 && y < 62 + 14 * 28) { mapCur = mapTop + (y - 62) / 28; repaintAll(); }
            return true;
        }
        if (pop.kind != POP_NONE)                                          // [system]
        {
            char key[96];
            if (popup_hit (&pop, x, y, key, sizeof key))                    // [sys] stock's sized popups
                popupButton (pop.kind == POP_CONFIRM && std::strstr (key, "_2") != nullptr ? 1 : 0);   // UNVERIFIED key names
            return true;
        }
        const int r = utility_row_at (&util, y);
        if (r < 0 || util.rows[r].header || x < 18 || x >= 768) return false;
        if (util.editing && r == util.cursor) press();                     // tap the row being edited: set it
        else { if (util.editing) cancelEdit(); util.cursor = r; repaintList(); }
        return true;
    }

    // [touch2] rows: tap on the lift (as before), drag scrolls (ours; stock lists are not touchable)
    TouchTarget touchTarget (int x, int y) override
    {
        if (pop.kind != POP_NONE)                                          // [system] popup buttons
        {
            char key[96];
            if (! popup_hit (&pop, x, y, key, sizeof key)) return TouchTarget {};   // [sys]
            return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        }
        if (mapOpen) return TouchTarget {};                           // [tidy2] the list underneath does not scroll
        return utility_row_at (&util, y) >= 0 && x >= 18 && x < 768 ? TouchTarget::list() : TouchTarget {};
    }
    void listScroll (int dy) override { if (dragRows (listAcc, dy, util.top, util.n, UTIL_VISIBLE)) repaint ({ 18, 143, 764, 309 }); }

private:
    struct Row
    {
        const char* label;
        bool header = false;
        int choices = 0;                                   // 0 = read-only
        std::function<int()> get;
        std::function<void (int)> set;                     // the user set a new value
        std::function<const char* (int)> name;
        std::function<void()> open;                        // [mod] a row that opens a page (press)
        bool live = false;                                 // [system] stock applies each turn (LCD, volume, ...)
        std::function<juce::String()> info;                // [system] read-only value (Version No., DISK SPACE)
    };
    std::vector<Row> rows;
    // [vban] SEND TO choices: [0] = ALL (broadcast / multicast), the current target, then the computers found
    netfind::Finder finder;
    std::vector<juce::String> tgtAddr;
    std::vector<std::string> tgtName;
    int sendToRow = -1, findTicks = 0, findSeen = -1;
    void rebuildTargets (bool forFill)
    {
        const auto& s = app.settings;
        const auto found = finder.list();
        tgtAddr.assign (1, "255.255.255.255");
        tgtName.assign (1, s.netFormat == 1 ? "ALL (MULTICAST)" : "ALL (BROADCAST)");
        auto label = [] (const netfind::Found& f) { return ((f.host.isNotEmpty() ? f.host.substring (0, 18) + " " : f.ip + " ") + "(" + f.apps + ")").toStdString(); };
        bool haveCur = s.vbanTarget == "255.255.255.255";
        for (auto& f : found) if (f.ip == s.vbanTarget) haveCur = true;
        if (! haveCur) { tgtAddr.push_back (s.vbanTarget); tgtName.push_back (s.vbanTarget.toStdString()); }   // set before, not found (yet)
        for (auto& f : found) { tgtAddr.push_back (f.ip); tgtName.push_back (label (f)); }
        if (! forFill && sendToRow >= 0 && sendToRow < (int) rows.size()) rows[(size_t) sendToRow].choices = (int) tgtAddr.size();
    }
    utility_model_t util {};
    int editChoice = 0, rowSync = 0, editOrig = 0, returnRow = -1, lastRow = -1;

    void header (const char* l) { Row r; r.label = l; r.header = true; rows.push_back (r); }
    void choice (const char* l, int n, std::function<int()> g, std::function<void (int)> s, std::function<const char* (int)> nm)
    {
        Row r; r.label = l; r.choices = n; r.get = std::move (g); r.set = std::move (s); r.name = std::move (nm);
        rows.push_back (r);
    }

    void fill()
    {
        rows.clear();
        auto& s = app.settings;
        auto machineChanged = [this]
        {
            if (! app.settings.saveOurs()) logLine ("settings not saved");
            if (app.syncChanged) app.syncChanged();
        };
        if (app.project != nullptr)                                         // [tracktypes] stock's first rows, [system] PATTERN QUANTIZE (stock row 4)
        {
            header ("PROJECT SETTING (COMMON)");
            Row u1; u1.label = "TOUCH STRIP SETTING (USER1)"; u1.open = [this] { app.go (PageId::StripUser1); }; rows.push_back (u1);
            Row u2; u2.label = "TOUCH STRIP SETTING (USER2)"; u2.open = [this] { app.go (PageId::StripUser2); }; rows.push_back (u2);
            static const char* pr[3] = { "2 Bipolar Semitones", "4 Bipolar Semitones", "12 Bipolar Semitones" };
            static const int cents[3] = { 200, 400, 1200 };              // stock save: RibbonData > PitchSetting +-cents
            choice ("TOUCH STRIP SETTING (PITCH RANGE)", 3,
                    [this] { const int t = (int) app.project->tree.getChildWithName ("RibbonData").getChildWithName ("PitchSetting").getProperty ("topCent", 200);
                             return t >= 1200 ? 2 : t >= 400 ? 1 : 0; },
                    [this] (int v) { auto ps = app.project->tree.getOrCreateChildWithName ("RibbonData", nullptr).getOrCreateChildWithName ("PitchSetting", nullptr);
                                     ps.setProperty ("topCent", cents[v], nullptr); ps.setProperty ("bottomCent", -cents[v], nullptr); },
                    [] (int v) { return pr[juce::jlimit (0, 2, v)]; });
            choice ("PATTERN QUANTIZE", 3, [this] { return sys::patternQuantFromTree (app.project->tree); },
                    [this] (int v) { app.project->tree.setProperty ("patternQuantizeUnit", sys::patternQuantCode (v), nullptr);
                                     app.engine.setPatternQuantize (v); },
                    [] (int v) { return sys::patternQuantName (v); });
            // [busboth] ours, per project (ProjectData sp16BusFx): BOTH plays the MASTER and the SEND effect together
            static const char* bb[2] = { "STOCK (ONE AT A TIME)", "BOTH (NOT ON STOCK 1.60)" };
            choice ("BUS FX (MASTER + SEND)", 2, [this] { return mixtree::both (app) ? 1 : 0; },
                    [this] (int v) { mixtree::setBoth (app, v == 1); }, [] (int v) { return bb[juce::jlimit (0, 1, v)]; });
        }
        if (app.midi != nullptr && app.midi->haveProject())                 // [midi] PROJECT SETTING (MIDI IN) / (MIDI OUT)
        {
            static const char* sw[4] = { "CLOCK", "START/STOP/CONTINUE", "NOTE/CC", "SONG POSITION" };
            static const char* en[2] = { "ENABLE", "DISABLE" };
            for (int dir = 0; dir < 2; ++dir)
            {
                header (dir ? "PROJECT SETTING (MIDI OUT)" : "PROJECT SETTING (MIDI IN)");
                for (int i = 0; i < 4; ++i)
                {
                    if (dir == 0 && i == 3)
                    {
                        Row m; m.label = "CHANNEL MAPPING"; m.open = [this] { openMap(); }; rows.push_back (m);
                        Row r; r.label = "CHANNEL MAPPING RESET"; r.open = [this] { askReset(); }; rows.push_back (r);
                    }
                    choice (sw[i], 2, [this, dir, i] { return app.midi->getSwitch (dir, i) ? 0 : 1; },
                            [this, dir, i] (int v) { app.midi->setSwitch (dir, i, v == 0); },
                            [] (int v) { return en[v]; });
                }
            }
        }
        if (app.project != nullptr)                                         // [mod] our 1.63 project pad setting
        {
            header ("PROJECT SETTING (PADS)");
            Row at; at.label = "AFTERTOUCH SETTING"; at.open = [this] { app.go (PageId::AtSetting); }; rows.push_back (at);
        }
        header ("MACHINE SETTING");
        rowSync = (int) rows.size();
        choice ("SYNC SOURCE SELECT", (int) SyncSource::AbletonLink + 1, [&s] { return (int) s.sync; },
                [&s, machineChanged] (int v) { s.sync = (SyncSource) v; machineChanged(); },
                [] (int v) { return MachineSettings::name ((SyncSource) v); });
        choice ("MIDI OUT MODE (DIN)", (int) MidiOutDin::ThruUsbIn + 1, [&s] { return (int) s.midiOutDin; },        // [midi]
                [&s, machineChanged] (int v) { s.midiOutDin = (MidiOutDin) v; machineChanged(); },
                [] (int v) { return MachineSettings::name ((MidiOutDin) v); });
        choice ("MIDI OUT MODE (USB)", (int) MidiOutUsb::OutPlusMidiIn + 1, [&s] { return (int) s.midiOutUsb; },   // [midi]
                [&s, machineChanged] (int v) { s.midiOutUsb = (MidiOutUsb) v; machineChanged(); },
                [] (int v) { return MachineSettings::name ((MidiOutUsb) v); });
        // [stockgaps2] ours: MIDI IN notes on a MIDI / AS-1 track's channel go out on that track (ON, our default) or are
        // dropped as on stock 1.60 (OFF: e.g. a keyboard that also feeds the synth itself)
        choice ("MIDI IN TO MIDI TRACKS", 2, [&s] { return s.midiInToMidiTracks ? 0 : 1; },
                [&s, machineChanged] (int v) { s.midiInToMidiTracks = v == 0; machineChanged();
                                               logLine (juce::String ("MIDI IN to MIDI tracks ") + MachineSettings::onOffName (s.midiInToMidiTracks)); },
                [] (int v) { return MachineSettings::onOffName (v == 0); });
        choice ("PRO DJ LINK SYNC SETTING", 3, [&s] { return (int) s.pdjl; },
                [&s, machineChanged] (int v) { s.pdjl = (ProDjLinkMode) v; machineChanged(); },
                [] (int v) { return MachineSettings::name ((ProDjLinkMode) v); });
        {   // [pads audit] stock MACHINE SETTING pad rows (same order and choice texts as stock; stock's file is read,
            // changes go to our XML): PAD CURVE, PAD THRESHOLD, PAD SENSITIVITY, PAD MODE SELECT RESPONSE
            static const struct Names
            {
                juce::String thr[16], sens[16];
                Names() { for (int i = 0; i < 16; ++i) { thr[i] = MachineSettings::thresholdName (i + 1); sens[i] = MachineSettings::sensitivityName (i + 1); } }
            } nm;
            auto padChanged = [this]
            {
                app.applyPadSense();
                if (! app.settings.saveOurs()) logLine ("settings not saved");
                logLine ("pads: curve " + juce::String (app.settings.padCurve) + " threshold " + juce::String (app.settings.padThreshold)
                         + " sensitivity " + juce::String (app.settings.padSensitivity) + " mode select "
                         + MachineSettings::modeSelectName (app.settings.padModeOver1s));
            };
            choice ("PAD CURVE", 7, [&s] { return s.padCurve + 3; }, [&s, padChanged] (int v) { s.padCurve = v - 3; padChanged(); },
                    [] (int v) { return MachineSettings::curveName (v - 3); });
            choice ("PAD THRESHOLD", 16, [&s] { return s.padThreshold - 1; }, [&s, padChanged] (int v) { s.padThreshold = v + 1; padChanged(); },
                    [] (int v) { return nm.thr[juce::jlimit (0, 15, v)].toRawUTF8(); });
            choice ("PAD SENSITIVITY", 16, [&s] { return s.padSensitivity - 1; }, [&s, padChanged] (int v) { s.padSensitivity = v + 1; padChanged(); },
                    [] (int v) { return nm.sens[juce::jlimit (0, 15, v)].toRawUTF8(); });
            choice ("PAD MODE SELECT RESPONSE", 2, [&s] { return s.padModeOver1s ? 1 : 0; }, [&s, padChanged] (int v) { s.padModeOver1s = v == 1; padChanged(); },
                    [] (int v) { return MachineSettings::modeSelectName (v == 1); });
            // [silenttrack] (user 2026-12-15, as DriftOS's TRACK MODE SILENT): TRACK pad mode selects without a sound
            choice ("TRACK PAD", 2, [&s] { return s.trackPadSilent ? 1 : 0; }, [&s, padChanged] (int v) { s.trackPadSilent = v == 1; padChanged(); },
                    [] (int v) { return v == 1 ? "SILENT" : "PLAY"; });
        }
        {   // [system] stock's MACHINE SETTING rows after the pad rows, stock order and texts (UtilityViewController
            auto sysChanged = [this] (const char* what)
            {
                if (! app.settings.saveOurs()) logLine ("settings not saved");
                if (app.systemApply) app.systemApply();
                logLine (juce::String ("system: ") + what);
            };
            static const struct Nums { juce::String v[128]; Nums() { for (int i = 0; i < 128; ++i) v[i] = juce::String (i); } } num;
            choice ("METRONOME MONITOR", 2, [&s] { return s.metroMonitor; },
                    [&s, sysChanged] (int v) { s.metroMonitor = v; sysChanged ("metronome monitor"); },
                    [] (int v) { return MachineSettings::metroMonitorName (v); });
            choice ("METRONOME VOLUME", 128, [&s] { return s.metroVolume; },
                    [&s, sysChanged] (int v) { s.metroVolume = v; sysChanged ("metronome volume"); },
                    [] (int v) { return num.v[juce::jlimit (0, 127, v)].toRawUTF8(); });
            rows.back().live = true;
            choice ("COUNT IN", 3, [&s] { return s.countIn; },
                    [&s, sysChanged] (int v) { s.countIn = v; sysChanged ("count in"); },
                    [] (int v) { return MachineSettings::countInName (v); });
            rows.back().live = true;
            choice ("LCD BRIGHTNESS", 5, [&s] { return s.lcdBrightness - 1; },
                    [&s, sysChanged] (int v) { s.lcdBrightness = v + 1; sysChanged ("LCD brightness"); },
                    [] (int v) { return num.v[juce::jlimit (1, 5, v + 1)].toRawUTF8(); });
            rows.back().live = true;
            choice ("PAD/BUTTON BRIGHTNESS", 4, [&s] { return s.padBrightness - 1; },
                    [&s, sysChanged] (int v) { s.padBrightness = v + 1; sysChanged ("pad/button brightness"); },
                    [] (int v) { return MachineSettings::padBrightnessName (v + 1); });
            rows.back().live = true;
            choice ("SCREEN SAVER", 2, [&s] { return s.screenSaver ? 0 : 1; },
                    [&s, sysChanged] (int v) { s.screenSaver = v == 0; sysChanged ("screen saver"); },
                    [] (int v) { return MachineSettings::onOffName (v == 0); });
            choice ("AUTO STANDBY", 2, [&s] { return s.autoStandby ? 0 : 1; },
                    [&s, sysChanged] (int v) { s.autoStandby = v == 0; sysChanged ("auto standby"); },
                    [] (int v) { return MachineSettings::onOffName (v == 0); });
            Row cal; cal.label = "TOUCH PANEL CALIBRATION"; cal.open = [this] { app.go (PageId::TouchCalibration); };
            rows.push_back (cal);
            choice ("CHARACTER PRIORITY", 4, [&s] { return s.charPriority; },
                    [&s, sysChanged] (int v) { s.charPriority = v; sysChanged ("character priority"); },
                    [] (int v) { return MachineSettings::charPriorityName (v); });
        }
        // [touch2] ours: when an on-screen button acts. ON RELEASE = stock (lit on touch, acts on the lift inside it,
        // sliding off cancels); ON TOUCH = acts on the touch. Tiles, TAP, NUDGE and drags act on the touch in both.
        choice ("TOUCH BUTTON RESPONSE", 2, [&s] { return s.touchOnRelease ? 0 : 1; },
                [this, &s] (int v) { s.touchOnRelease = v == 0; if (! s.saveOurs()) logLine ("settings not saved");
                                     logLine (juce::String ("touch button response ") + MachineSettings::touchResponseName (s.touchOnRelease)); },
                [] (int v) { return MachineSettings::touchResponseName (v == 0); });
        // [patmute] ours: PATTERN = every pattern remembers its own track mutes ([patsolo] and solos; switching patterns
        // stores the leaving one's, restores the entering one's; a pattern never left keeps the live ones), SCENE = stock
        choice ("MUTE / SOLO MEMORY", 2, [&s] { return s.muteMemoryScene ? 1 : 0; },
                [this, &s] (int v) { s.muteMemoryScene = v == 1; if (! s.saveOurs()) logLine ("settings not saved");
                                     if (app.seq != nullptr) app.seq->setMuteMemory (! s.muteMemoryScene); },
                [] (int v) { return MachineSettings::muteMemoryName (v == 1); });
        // [ondemand] ours: ALL AT OPEN decodes every scene at open (as before); ON DEMAND the current scene first, the
        // rest in the background under a memory budget (SceneLoader.h). Takes effect at the next project open.
        choice ("SAMPLE LOADING", 2, [&s] { return s.sampleOnDemand ? 1 : 0; },
                [this, &s] (int v) { s.sampleOnDemand = v == 1; if (! s.saveOurs()) logLine ("settings not saved");
                                     if (app.projects != nullptr) app.projects->setOnDemand (s.sampleOnDemand);
                                     logLine (juce::String ("sample loading ") + MachineSettings::sampleLoadingName (s.sampleOnDemand)
                                              + " (from the next project open)"); },
                [] (int v) { return MachineSettings::sampleLoadingName (v == 1); });
        // [overflowfix] ours: AUDIO CORES = 1 CORE (everything on core 1), BACKUP (core 1 keeps what fits in 55 % of
        // the block; cores 3 / 2 take only the rest), ALL CORES (tracks spread evenly over cores 1-3). Live: the audio
        // thread drops to 1 core for the switch (MultiCore.h quiesce), the output stays bit-identical.
        choice ("AUDIO CORES", 3, [&s] { return s.audioCoresChoice(); },
                [this, &s] (int v) { s.setAudioCoresChoice (v); if (! s.saveOurs()) logLine ("settings not saved");
                                     logLine (juce::String ("audio cores ") + MachineSettings::audioCoresName (v) + " (switching now)");
                                     if (app.audioCoresApply) app.audioCoresApply(); },
                [] (int v) { return MachineSettings::audioCoresName (v); });
        // [pcm] ours: the longest sample BROWSE / FILES / SAMPLING / LIVE SAMPLING / CHOP take: 32 sec. (stock-safe
        // default) / 64 sec. (SAVE notes samples over 32 s; stock 1.60 played 64 s in the emulator)
        choice ("MAX SAMPLE LENGTH", 2, [&s] { return s.maxSample64 ? 1 : 0; },
                [this, &s] (int v) { s.maxSample64 = v == 1; if (! s.saveOurs()) logLine ("settings not saved");
                                     logLine (ondemand::applySampleSettings (s.maxSample64, s.sampleBudgetMB, s.sampleStorage, s.pcm24)); },
                [] (int v) { return MachineSettings::maxSampleName (v == 1); });
        // [vban] ours: the SP-16's audio to a computer over the network (VBAN: Voicemeeter and other VBAN apps)
        if (feat::on (feat::Emberline) || s.vbanMode != 0)                               // [switches] (a running send stays visible)
        {
            header ("NETWORK AUDIO");
            choice ("SEND", 3, [&s] { return s.vbanMode; },
                    [this, &s] (int v) { s.vbanMode = v; if (! s.saveOurs()) logLine ("settings not saved");
                                         logLine (juce::String ("network audio send ") + vban::modeName (v)); if (app.vbanApply) app.vbanApply(); },
                    [] (int v) { return vban::modeName (v); });
            // [aes67] VBAN (Voicemeeter, EMBER16 Bridge) or AES67-style RTP with SAP announcements (EMBER16 Bridge, AES67 apps)
            choice ("FORMAT", 2, [&s] { return s.netFormat; },
                    [this, &s] (int v) { s.netFormat = v; if (! s.saveOurs()) logLine ("settings not saved");
                                         logLine (juce::String ("network audio format ") + (v == 1 ? "AES67" : "VBAN")); if (app.vbanApply) app.vbanApply(); },
                    [] (int v) { static const char* n[2] = { "VBAN", "AES67 (RTP)" }; return n[v & 1]; });
            // [vban] SEND TO: ALL, or a computer found on the network (VBAN identification ping: Voicemeeter, EMBER16
            // Bridge) shown by its name; the list refreshes while UTILITY is shown (no keyboard on the unit for an address)
            sendToRow = (int) rows.size();
            rebuildTargets (true);
            choice ("SEND TO", (int) tgtAddr.size(),
                    [this, &s] { for (size_t i = 0; i < tgtAddr.size(); ++i) if (tgtAddr[i] == s.vbanTarget) return (int) i; return 0; },
                    [this, &s] (int v) { if (v < 0 || v >= (int) tgtAddr.size()) return;
                                         s.vbanTarget = tgtAddr[(size_t) v]; if (! s.saveOurs()) logLine ("settings not saved");
                                         logLine ("network audio send to " + s.vbanTarget + " (" + juce::String (tgtName[(size_t) v]) + ")");
                                         if (app.vbanApply) app.vbanApply(); },
                    [this] (int v) { return v >= 0 && v < (int) tgtName.size() ? tgtName[(size_t) v].c_str() : ""; });
            // [vbanidle] stop sending after 20 minutes of silence, start again with the first sound (OFF above = never send)
            choice ("SLEEP WHEN SILENT", 2, [&s] { return s.vbanIdle ? 0 : 1; },
                    [this, &s] (int v) { s.vbanIdle = v == 0; if (! s.saveOurs()) logLine ("settings not saved");
                                         logLine (juce::String ("network audio sleep when silent ") + (v == 0 ? "20 MIN" : "NEVER")); if (app.vbanApply) app.vbanApply(); },
                    [] (int v) { static const char* n[2] = { "20 MIN", "NEVER" }; return n[v & 1]; });
            { Row r; r.label = "THIS SP-16"; r.info = [] { const auto a = vban::localAddress(); return a.isEmpty() ? juce::String ("NO NETWORK") : a; }; rows.push_back (r); }
        }
        header ("DISPLAY");                                                              // [pads] 1.63 CPU meter
        // [theme] ours (user 2026-12-08): the screen's look, shown at once; NIGHT also dims the pads / buttons
        choice ("THEME", THEME_COUNT, [&s] { return s.theme; },
                [this, &s] (int v) { s.theme = v; theme_set (v); if (! s.saveOurs()) logLine ("settings not saved");
                                     if (app.systemApply) app.systemApply();
                                     logLine (juce::String ("theme ") + theme_name (v)); repaintAll(); },
                [] (int v) { return theme_name (v); });
        choice ("CPU METER", 2, [&s] { return s.cpuMeter ? 0 : 1; },
                [this, &s] (int v) { s.cpuMeter = v == 0; if (! s.saveOurs()) logLine ("settings not saved");
                                     logLine (s.cpuMeter ? "CPU meter on" : "CPU meter off"); repaintAll(); },
                [] (int v) { static const char* en[2] = { "ENABLE", "DISABLE" }; return en[v]; });
        // [gpu] ours: AUTO tests the GPU at start (fallback: normal drawing), ON uses it, OFF never; next start
        choice ("GPU GRAPHICS", 3, [&s] { return s.gpuGraphics; },
                [this, &s] (int v) { s.gpuGraphics = v; if (! s.saveOurs()) logLine ("settings not saved");
                                     logLine (juce::String ("GPU graphics ") + MachineSettings::gpuGraphicsName (v) + " (from the next start)"); },
                [] (int v) { return MachineSettings::gpuGraphicsName (v); });
        // [wavelook] ours: the waveform views' look, STOCK (stock 1.60) or TWO TONE (peak + loudness, our 1.63 line)
        choice ("WAVEFORM STYLE", 2, [&s] { return s.waveStyle; },
                [this, &s] (int v) { s.waveStyle = v; wavelook::style() = v; wavelook::cache().bump(); if (! s.saveOurs()) logLine ("settings not saved");
                                     logLine (juce::String ("waveform style ") + MachineSettings::waveStyleName (v)); },
                [] (int v) { return MachineSettings::waveStyleName (v); });
        // [fxanim] ours: TRACK MENU FX row icons animate from their effect's settings + the LFO tile's live trace, while
        // playing (our 1.63 line); OFF = still icons
        choice ("ANIMATED FX ICONS", 2, [&s] { return s.animFxIcons ? 0 : 1; },
                [this, &s] (int v) { s.animFxIcons = v == 0; if (! s.saveOurs()) logLine ("settings not saved");
                                     logLine (s.animFxIcons ? "animated FX icons on" : "animated FX icons off"); },
                [] (int v) { return MachineSettings::onOffName (v == 0); });
        if (apps::list().n > 0)                                                          // [fxapps] one-file apps
        {
            header ("APPS");
            for (int i = 0; i < apps::list().n; ++i)
            {
                if (apps::hidden (i)) continue;                                      // [package]
                Row a; a.label = apps::list().a[i]->name;
                a.open = [this, i] { apps::pending() = i; app.go (PageId::App); };
                rows.push_back (a);
            }
        }
        header ("SYSTEM");                                                               // [system]
        { Row usb; usb.label = "USB MASS STORAGE MODE"; usb.open = [this] { usbConfirm(); }; rows.push_back (usb); }
        header ("INFORMATION");
        Row ver; ver.label = "Version No.";
        ver.info = [] { return sys::firmwareRelease() + " / sp16-app " + juce::JUCEApplicationBase::getInstance()->getApplicationVersion(); };                 // [system] stock: /tmp/release.txt
        rows.push_back (ver);
        { Row ds; ds.label = "DISK SPACE"; ds.info = [] { return sys::diskSpace(); }; rows.push_back (ds); }   // [system]

        util.home = &app.model;
        if ((int) rows.size() > UTIL_MAX_ROWS)                                       // [lead] never drop rows silently
            logLine ("UTILITY: " + juce::String ((int) rows.size()) + " rows, only " + juce::String (UTIL_MAX_ROWS) + " shown: raise UTIL_MAX_ROWS");
        util.n = juce::jmin ((int) rows.size(), UTIL_MAX_ROWS);
        for (int r = 0; r < util.n; ++r)
        {
            util.rows[r] = {};
            util.rows[r].label = rows[(size_t) r].label;
            util.rows[r].header = rows[(size_t) r].header ? 1 : 0;
        }
        for (int r = 0; r < util.n; ++r)                                                 // [system] read-only values
            if (rows[(size_t) r].info) std::snprintf (util.rows[r].value, sizeof util.rows[r].value, "%s", rows[(size_t) r].info().toRawUTF8());
        showValues();
    }

    void showValues()
    {
        for (int r = 0; r < util.n; ++r)
        {
            auto& row = rows[(size_t) r];
            if (row.choices == 0) continue;
            const int v = util.editing && util.cursor == r ? editChoice : row.get();
            std::snprintf (util.rows[r].value, sizeof util.rows[r].value, "%s", row.name (v));
        }
    }

    void repaintList() { utility_scroll_to_cursor (&util); repaint ({ 18, 143, 764, 309 }); }

    bool editable (int r) const { return r >= 0 && r < util.n && rows[(size_t) r].choices > 0; }

    void turn (int d)
    {
        if (util.editing)
        {
            editChoice = juce::jlimit (0, rows[(size_t) util.cursor].choices - 1, editChoice + d);   // in place, like stock
            if (rows[(size_t) util.cursor].live && editChoice != rows[(size_t) util.cursor].get()) rows[(size_t) util.cursor].set (editChoice);   // [system]
            showValues();
            repaintList();
            return;
        }
        int r = util.cursor;
        for (int steps = std::abs (d); steps > 0; --steps)
        {
            int k = r + (d > 0 ? 1 : -1);
            while (k >= 0 && k < util.n && util.rows[k].header) k += d > 0 ? 1 : -1;      // headers are not selectable
            if (k < 0 || k >= util.n) break;
            r = k;
        }
        if (r != util.cursor) { util.cursor = r; repaintList(); }
    }

    void press()
    {
        if (util.cursor >= 0 && util.cursor < util.n && rows[(size_t) util.cursor].open) { returnRow = util.cursor; rows[(size_t) util.cursor].open(); return; }   // [mod]
        if (! editable (util.cursor)) return;
        auto& row = rows[(size_t) util.cursor];
        if (! util.editing)
        {
            util.editing = 1;
            editChoice = editOrig = row.get();
            repaintList();
            return;
        }
        util.editing = 0;                                                  // press again: set it
        if (editChoice != row.get() || (row.live && editChoice != editOrig))   // [system] live rows: set already
        {
            row.set (editChoice);
            logLine (juce::String ("set ") + row.label + ": " + row.name (editChoice));
        }
        showValues();
        repaintList();
    }

    popup_t pop {};
    bool usbActive = false;
    // ---- [tidy2] PROJECT SETTING (MIDI IN) CHANNEL MAPPING: list popup "CH MAPPING SETTING", one row per track with
    // Row text / OFF choice / edit look UNVERIFIED against a stock capture.
    bool mapOpen = false, resetAsk = false;
    int mapEdit = -1, mapVal = 0, mapCur = 0, mapTop = 0;
    int mapCh (int t)
    {
        if (app.project == nullptr) return t;
        auto in = app.project->tree.getChildWithName ("MidiSettingData").getChildWithName ("Input");
        if (auto* a = in.getProperty ("channelNo").getArray(); a != nullptr && t < a->size()) return juce::jlimit (-1, 15, (int) (*a)[t]);
        return t;
    }
    void setMap (int t, int ch)                                        // t -1: all tracks back to track n <- CH.n
    {
        mapEdit = -1;
        if (app.project == nullptr) return;
        auto in = app.project->tree.getOrCreateChildWithName ("MidiSettingData", nullptr).getOrCreateChildWithName ("Input", nullptr);
        juce::Array<juce::var> a;
        if (auto* arr = in.getProperty ("channelNo").getArray()) a = *arr;
        while (a.size() < 16) a.add (a.size());
        if (t < 0) for (int i = 0; i < 16; ++i) a.set (i, i); else a.set (t, ch);
        in.setProperty ("channelNo", juce::var (a), nullptr);
        if (app.midi != nullptr) app.midi->loadProject (app.project);
    }
    // stock S22..S24 (emulator 2026-11-26): two columns TRACKn | CH.n, cursor triangle on the label, on the value while
    // editing (the SETTING popup look), X closes, 14 of 16 rows + scrollbar, popup at y 25
    void walkMap (emit_fn e, void* c)
    {
        static char lab[16][8], val[16][8];
        const char* lp[16]; const char* vp[16];
        for (int t = 0; t < 16; ++t)
        {
            const int ch = t == mapEdit ? mapVal : mapCh (t);
            std::snprintf (lab[t], sizeof lab[t], "TRACK%d", t + 1);
            if (ch < 0) std::snprintf (val[t], sizeof val[t], "OFF"); else std::snprintf (val[t], sizeof val[t], "CH.%d", ch + 1);
            lp[t] = lab[t]; vp[t] = val[t];
        }
        utility_popup_walk_at ("CH MAPPING SETTING", lp, vp, 16, mapCur, mapEdit >= 0, 25, mapTop, 14, e, c);
        walkEchoRisk (e, c);                                                          // [midiincc]
    }
    // [midiincc] (ours) a row whose IN channel is the OUT channel of another MIDI / AS-1 track: "! = MIDI TRACK n OUT"
    // after the channel (a synth echoing that track's CCs / notes would reach this track). midiin::echoRiskTrack.
    void walkEchoRisk (emit_fn e, void* c)
    {
        if (app.midi == nullptr) return;
        int8_t in[16], out[16]; uint32_t mid = 0;
        for (int t = 0; t < 16; ++t)
        {
            in[t] = (int8_t) (t == mapEdit ? mapVal : mapCh (t));
            out[t] = app.midi->link.cfg.chOut[t].load();
            if (app.midi->link.tracks[t].isMidi.load()) mid |= 1u << t;
        }
        static char txt[16][24];
        const int top = juce::jlimit (0, 2, mapTop), ry = 25 + UPOP_ROW_Y - UPOP_Y;
        for (int t = top; t < top + 14 && t < 16; ++t)
        {
            const int m = midiin::echoRiskTrack (t, in, out, mid);
            if (m < 0) continue;
            std::snprintf (txt[t], sizeof txt[t], "! = MIDI TRACK %d OUT", m + 1);
            draw_op_t o {};
            o.kind = OP_TEXT; o.text = txt[t]; o.x = 492; o.y = ry + (t - top) * UTIL_ROW_H + UTIL_TEXT_BASE; o.w = 178; o.h = UTIL_ROW_H;
            o.clip_y = ry + (t - top) * UTIL_ROW_H; o.size = UTIL_TEXT_SIZE; o.xscale = 80; o.argb = 0xffe8a33au; o.ellipsis = 1;
            e (c, &o);
        }
    }
    void openMap() { mapOpen = true; mapEdit = -1; mapCur = mapTop = 0; repaintAll(); }
    void askReset()
    {
        pop = {}; resetAsk = true;
        pop.kind = POP_CONFIRM; pop.title = "CH MAPPING RESET";
        pop.lines[0] = "Are you sure?";                                // UNVERIFIED line (stock string not read)
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
        repaintAll();
    }
    void usbConfirm()
    {
        pop = {};
        // [usbms] the real unit refuses at once (before the confirm, before the transport stops or anything is
        // unmounted): see bootmenu::massStorageRule. The emulator keeps stock's flow (commands logged, not run).
        if (const auto rule = bootmenu::massStorageRule (bootmenu::active(), sys::onUnit()); rule != bootmenu::MassStorage::allowed)
        {
            pop.kind = POP_MESSAGE; pop.title = "USB MASS STORAGE MODE";
            pop.lines[0] = "Not available in SP-16 APP yet.";
            pop.lines[1] = "Quit SP-16 APP and use";
            pop.lines[2] = "USB MASS STORAGE MODE on stock.";
            pop.buttons[0] = "OK";
            logLine (juce::String ("USB mass storage: refused, ") + bootmenu::massStorageWhy (rule));
            repaintAll();
            return;
        }
        pop.kind = POP_CONFIRM; pop.title = "USB MASS STORAGE MODE";
        pop.lines[0] = "Playback will stop and operation will be disabled.";
        pop.lines[1] = "Would you like to continue ?";
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK";
        repaintAll();
    }
    void popupButton (int i)
    {
        if (usbActive) { if (i == 0) { pop.kind = POP_NONE; usbStop(); repaintAll(); } return; }   // CONNECTING: CANCEL only
        if (pop.kind == POP_CONFIRM && resetAsk)                           // [tidy2] CHANNEL MAPPING RESET
        {
            pop.kind = POP_NONE; resetAsk = false;
            if (i == 1) { setMap (-1, 0); logLine ("UTILITY: CHANNEL MAPPING RESET"); }
            repaintAll();
            return;
        }
        if (pop.kind == POP_CONFIRM)
        {
            pop.kind = POP_NONE;
            if (i == 1) usbStart();
            repaintAll();
            return;
        }
        if (pop.kind == POP_MESSAGE && usbActive) usbStop();
        pop.kind = POP_NONE;
        repaintAll();
    }
    void usbStart()
    {
        if (app.setPlaying) app.setPlaying (false);
        app.engine.stopPreview();
        auto refuse = [this] (const char* why)
        {
            pop = {}; pop.kind = POP_MESSAGE; pop.title = "USB MASS STORAGE MODE";
            pop.lines[0] = "Internal storage is busy."; pop.buttons[0] = "OK";
            logLine (juce::String ("USB mass storage: refused, ") + why);
        };
        if (app.projects != nullptr && app.projects->busy()) { refuse ("a project load / save is running"); return; }
        if (app.samplingBusy && app.samplingBusy()) { refuse ("a sampling take or WAV write is running"); return; }   // [integrate]
        if (sys::onUnit())
        {
            // the script exports /dev/mmcblk0 even when its own umount failed: unmount and check first, run it only
            // when /mnt/emmc is really gone (ours: stricter than stock)
            // [usbms] never on the unit for now (usbConfirm refuses first; this is the second lock)
            if (const auto rule = bootmenu::massStorageRule (bootmenu::active(), true); rule != bootmenu::MassStorage::allowed)
            { refuse (bootmenu::massStorageWhy (rule)); return; }
            sys::runShell ("sync; umount /mnt/emmc");
            if (sys::emmcMounted()) { refuse ("/mnt/emmc still mounted"); return; }
            sys::runShell ("/root/pdj/usb_gadget.sh mass_storage probe");
        }
        else logLine ("USB mass storage: emulator, not run: /root/pdj/usb_gadget.sh mass_storage probe");
        usbActive = true;
        pop = {}; pop.kind = POP_CONFIRM; pop.title = "USB MASS STORAGE MODE";   // CANCEL only: LS_L_152_2 [sys]
        pop.lines[0] = ""; pop.lines[1] = ">>> CONNECTING >>>"; pop.lines[2] = "";   // [sys] stock's 6 lines (capture)
        pop.lines[3] = "Please safely remove USB device on computer";
        pop.lines[4] = "before disconnecting cable. To exit USB MASS";
        pop.lines[5] = "STORAGE MODE, tap CANCEL.";
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = nullptr;
        logLine ("USB mass storage: on");
    }
    void usbStop()
    {
        usbActive = false;
        if (sys::onUnit()) sys::runShell ("/root/pdj/usb_gadget.sh midi probe");
        else logLine ("USB mass storage: emulator, not run: /root/pdj/usb_gadget.sh midi probe");
        logLine ("USB mass storage: off");
        fill();                                                            // DISK SPACE again (stock re-reads it)
        showValues();
        // stock then reloads the project ("LOAD PROJECT / LOADING........"): the computer may have changed its files
        // (UNVERIFIED whether stock reloads from the file or keeps unsaved edits; we reload the file like it looks)
        if (app.projects != nullptr && app.project != nullptr && app.project->file.existsAsFile())
        {
            pop = {}; pop.kind = POP_PROGRESS; pop.title = "LOAD PROJECT"; pop.lines[0] = "LOADING........";
            repaintAll();
            app.projects->open (app.project->file, [this] (bool ok, const juce::String& msg)
            {
                pop.kind = POP_NONE; repaintAll();
                logLine (ok ? juce::String ("USB mass storage: project reloaded") : "USB mass storage: reload failed: " + msg);
            });
        }
    }

    void cancelEdit()
    {
        if (util.editing && editable (util.cursor) && rows[(size_t) util.cursor].live && rows[(size_t) util.cursor].get() != editOrig)
            rows[(size_t) util.cursor].set (editOrig);                     // [system] a live row goes back
        util.editing = 0; showValues(); repaintList();
    }
};
