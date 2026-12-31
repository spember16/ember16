// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// sp16-app on JUCE 9: our own TORAIZ SP-16 application, stock look and workflow, drawn from EMBER16's own asset set.
// Layout: AppContext.h (shared state) / Page.h (a screen) / Shell.h (window, input routing, header) / pages/*.h /
// sync/*.h (outside tempo sources) / Engine.h (audio) / Project.h (stock .prj) / src/*.c (shared C page drawing).
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <JuceHeader.h>
#include <csignal>
#include <cstring>
#include <exception>
#include <execinfo.h>
#include <unistd.h>

#include "Log.h"
#include "SessionStick.h"                            // [stickback]
#include "StickMount.h"                              // [stick612] USB drives on Linux 6.12
#include "StartLog.h"                                 // [faststart] where the start's time goes
#include "SessionLog.h"                               // [xrunlog] the quit / standby summary
#include "BootMenu.h"                                // [bootmenu] started from the community boot menu
#include "PreTest.h"                                 // [pretest] DIAG, crash report, thread roles, quit
#include "AppContext.h"
#include "Shell.h"
#include "System.h"                                  // [system] stock resume file
#include "Resume.h"                                  // [powerdown] our resume copy
#include "Splash.h"                                   // [splash]
#include "UnitMirror.h"                               // [ember16-612] the unit's files for the 6.12 build
#include "SamplingService.h"                  // [sampling]
#include "NetTime.h"                          // [clock] real date / time
#include "sync/ProDjLinkListener.h"
#include "sync/DjLinkKeyFinder.h"                       // [djkey]
#include "sync/MidiClockIn.h"

// [emergency] the build's version as the boot menu sees it (the app-info note, tools/gen_appinfo.py: 24 bytes at 76)
extern "C" const unsigned char sp16app_appinfo_note[] __attribute__((weak));
static juce::String appVersionText()
{
    if (sp16app_appinfo_note == nullptr) return "1.1.1 (build " + juce::String (__DATE__).replace ("  ", " ") + ")";
    char v[25] = {}; std::memcpy (v, sp16app_appinfo_note + 76, 24);
    return juce::String (v);
}

class Sp16App final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "sp16-app"; }
    const juce::String getApplicationVersion() override { return "1.1.1"; }

    void initialise (const juce::String&) override
    {
        (void) bootmenu::StickLog::get();                                    // [bootmenu] made here, not in onCrash
        pretest::Crash::install();   // [pretest] signal, PC / LR, backtrace + the maps lines to decode it, to both logs
        pretest::Crash::beforeReport() = &gpuRestoreFromSignal;            // [gpu] the screen back first, then the report
        // [gpu] a stick pull is SIGTERM (then SIGKILL after 3 s): put the screen back, then end as before (default action)
        for (int sig : { SIGTERM, SIGHUP, SIGINT }) std::signal (sig, [] (int s) { gpuRestoreFromSignal(); std::signal (s, SIG_DFL); raise (s); });
        std::set_terminate ([]
        {
            try { if (auto e = std::current_exception()) std::rethrow_exception (e); }
            catch (const std::exception& ex) { logLine (juce::String ("uncaught exception: ") + ex.what()); }
            catch (...) { logLine ("uncaught exception (unknown type)"); }
            std::abort();
        });
        bootMenuStart();                                                      // [bootmenu]
        startlog::mark ("process up, log open");                              // [faststart]
        mod::listHide() = (feat::on (feat::ExtraFxMod) ? 0u : mod::HideExtraFx)          // [package] destination lists
                        | (feat::on (feat::GrainMod) ? 0u : mod::HideGrain);
        skin_header_xy = feat::on (feat::ModMatrix) ? 1 : 0;                           // [modmatrix] the XY header icon
        hdrhit::fiveIcons() = skin_header_xy != 0;
        {   // [pretest] thread roles + memory lock first (every thread made later inherits / takes its role), then DIAG
            const auto x = feat::settingsXml()   /* [package] */;
            const auto map = x != nullptr ? x->getStringAttribute ("threadMap") : juce::String();
            // memLock default "current": with MCL_FUTURE every later thread stack is locked and resident (Linux container
            // measurement 2026-11-27: +8.3 MB RSS per default-stack thread); "all" = MCL_CURRENT | MCL_FUTURE on request
            const auto lock = x != nullptr ? x->getStringAttribute ("memLock", "current") : juce::String ("current");
            threads_configure (map.toRawUTF8());
            thread_role ("ui");
            threads_mlock (lock.toRawUTF8());
            startlog::mark ("memory lock");
            pretest::diagBlock();
            startlog::mark ("diagnostics");
           #if ! SP16_PLAT_STOCK && defined (__linux__)
            if (const char* k = std::getenv ("BOOTMENU_KERNEL"); k != nullptr && std::strcmp (k, "6.12") == 0)   // [stick612] in the background from here on
            {
                auto o = stickmount::realOps (PLAT_STICK_DIR);
                o.log = [] (const std::string& s) { logLine (juce::String (s)); };
                stick = std::make_unique<stickmount::Watcher> (std::move (o));
                stick->start();
                auto so = stickmount::realSessionOps();                  // [stickback] the stick we run from: out and back in
                so.at = PLAT_STICK_DIR; so.session = PLAT_SESSION_MOUNT; so.data = PLAT_DATA_DIR; so.leaving = [] { bootmenu::StickLog::get().away = true; }; so.log = [] (const std::string& s) { logLine (juce::String (s)); };
                own = std::make_unique<stickmount::SessionStick> (std::move (so));
                if (own->begin()) { stickmount::theSession() = own.get(); own->start(); } else own.reset();
            }
           #endif
            pretest::startupWaits();
            startlog::mark ("device waits");
            // [touchcal] the AppContext member loaded the calibration before these waits: copy the unit's files again
            // if that first copy found nothing, and load the calibration again now that /root/data is surely ready
            if (pretest::unitdata::session()) pretest::unitdata::recopyIfNeeded();
           #if SP16_PLAT_STOCK
            // [ember16-612] keep the 6.12 build's copies of the unit's calibration files current (UnitMirror.h): stock +
            // boot-menu session + a FAT data folder only; in the background. [noStock] the stock skin / font: never copied
            if (pretest::unitdata::session() && sys::onUnit() && unitmirror::isFat (PLAT_DATA_DIR))
            {
                pretest::unitdata::copyUnitData();
                const int bits = pretest::unitdata::copyResult().files;
                unitmirror::job() = std::thread ([bits]           // joined by unitmirror::stopAndJoin (quit, standby)
                {
                    thread_role ("worker");
                    unitmirror::Stats c;
                    unitmirror::syncCalibration (pretest::unitdata::kCopyDir, PLAT_DATA_DIR, pretest::unitdata::kFiles, 4, bits, c);
                    logLine (juce::String (unitmirror::describe ("6.12 copy, unit calibration -> " PLAT_DATA_DIR "/unitdata", c))
                             + (unitmirror::stopFlag().load() ? " (stopped early)" : ""));
                });
            }
           #endif
            ctx.touchCal = tcal::loadBest();
        }
        logLine (juce::SystemStats::getJUCEVersion() + " HOME starting");
        {   // [clock] the real date / time first, before the audio threads (NetTime.h): never backwards; NTP later, in the background
            const auto x = feat::settingsXml()   /* [package] */;
            int mode = 0;
            for (int i = 0; i < 3; ++i) if (x != nullptr && x->getStringAttribute ("networkTime", "AUTO") == timecore::modeName (i)) mode = i;
            nettime::Clock::get().startEarly (sys::onUnit(), (x != nullptr ? x->getStringAttribute ("timeZone", "America/Chicago") : juce::String ("America/Chicago")).toStdString(), mode);
        }
        juce::String ownSetDir;
        {   // [noStock] EMBER16 draws from its own asset set only; Pioneer's skin16 and font stay the stock firmware's
            // and are never read. Where our set is: SP16_SKIN_DIR, else <app folder>/own_assets (BOOTMENU_APP_DIR: the
            // stick / eMMC folder, also on 6.12; run_from=ram runs a copy of the binary in /tmp, so not "next to the
            // binary"), else next to the binary (a plain folder), else its parent's (the 6.12 folders keep it in bin/)
            const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
            juce::Array<juce::File> tries;
            if (const char* d = std::getenv ("SP16_SKIN_DIR"); d != nullptr && *d) tries.add (juce::File (juce::String::fromUTF8 (d)));
            else
            {
                if (feat::appDir() != juce::File()) tries.add (feat::appDir().getChildFile ("own_assets"));
                tries.add (exe.getSiblingFile ("own_assets"));
                tries.add (exe.getParentDirectory().getSiblingFile ("own_assets"));
            }
            auto isSet = [] (const juce::File& d) { return d.getChildFile ("assets.pak").existsAsFile() || d.getChildFile ("colors.csv").existsAsFile(); };
            juce::File ownDir = tries.isEmpty() ? juce::File() : tries.getFirst();
            for (auto& t : tries) if (isSet (t)) { ownDir = t; break; }
            ownSetDir = ownDir.getFullPathName();
        }
        const int setRc = skin_init (ownSetDir.toRawUTF8());
        juce::Typeface::Ptr tf;
        juce::MemoryBlock mb;
        const bool fontOk = setRc == 0 && juce::File (skin_font_path()).loadFileAsData (mb) && mb.getSize() > 1000;
        if (fontOk) tf = juce::Typeface::createSystemTypefaceFor (mb.getData(), mb.getSize());
        if (setRc == 0 && fontOk)
            logLine (juce::String ("skin: EMBER16 assets from ") + skin_own_dir()
                     + (skin_own_pack() > 0 ? " (assets.pak, " + juce::String (skin_own_pack()) + " files)" : juce::String (" (folder)"))
                     + ", font " + skin_font_path());
        else
        {   // [noStock] [emergency] no fallback: the emergency screen (plain text, a font compiled in) instead of the UI;
            // SHIFT + BACK still returns to the boot menu (Shell: every other input is ignored)
            const juce::String why = setRc == -2 ? juce::String (skin_pack_why())
                                   : setRc != 0 ? juce::String ("own_assets/assets.pak not found")
                                   : "font/ember16.ttf missing or damaged";
            const juce::String m = "FATAL: no usable EMBER16 asset set at " + ownSetDir + " (" + why
                                 + "): emergency screen. Copy the whole app folder, not the binary alone.";
            logLine (m);
            std::fprintf (stderr, "[sp16-mod] app: %s\n", m.toRawUTF8());
            emergency_build (ownSetDir.toRawUTF8(), why.toRawUTF8(), appVersionText().toRawUTF8());
        }
        startlog::mark ("clock, assets, font");
        {   // [mixout] the analog filter loop opens with the audio device (setting read early: settings.load() is later)
            const auto x = feat::settingsXml()   /* [package] */;
            // [unitfix3] default AUTO = on the unit (the emulator / other hosts never open it); analogFilter="OFF" forces it off
            const bool loop = (x == nullptr || x->getStringAttribute ("analogFilter", "AUTO") != "OFF") && sys::onUnit();
            audio_enable_loop (loop ? 1 : 0);
            logLine (juce::String ("ANALOG FILTER loop: ") + (loop ? "AUTO (unit: opens, watchdog on)" : sys::onUnit() ? "OFF (setting analogFilter=OFF)" : "off (not the unit)"));
            // [unitfix] ALSA period / periods + the per-track profile (hand-edited settings; default 64 x 2, profile off)
            audio_set_period (x != nullptr ? x->getIntAttribute ("audioPeriod", 64) : 64, x != nullptr ? x->getIntAttribute ("audioPeriods", 2) : 2);
            if (const char* ep = std::getenv ("SP16_AUDIO_PERIOD"))                // [lowlat] test runs: "32x2" overrides the setting
            {
                int p = 0, n = 2;
                if (std::sscanf (ep, "%dx%d", &p, &n) >= 1) audio_set_period (p, n);
            }
            audio_set_profile (x != nullptr && x->getIntAttribute ("audioProfile", 0) != 0 ? 1 : 0);
            logLine ("audio: settings period " + juce::String (audio_period()) + " x " + juce::String (audio_periods())
                     + (audio_profile_tracks() ? ", per-track profile ON" : ", per-track profile off"));
            // [gpu] GPU GRAPHICS, decided before any thread of ours starts (the AUTO probe forks): AUTO = probe in a
            // fresh process, ON = use it (a run-time failure still falls back), OFF / emulator / not the unit = X
            int mode = 0;
            if (x != nullptr) for (int i = 0; i < 3; ++i) if (x->getStringAttribute ("gpuGraphics") == MachineSettings::gpuGraphicsName (i)) mode = i;
            gpuFb = x != nullptr && x->getIntAttribute ("gpuFb", 1) == 0 ? 0 : 1;
            // TEST ONLY, emulator only: a file sp16_gpu_stub on the stick ("ok" / "error N" / "hang N") runs the whole
            // GPU path on a stand-in driver (gpufb_open_stub) - the emulator has no GPU; the unit never looks for it
            const juce::File stubFile (PLAT_STICK_DIR "/sp16_gpu_stub");
           #if ! SP16_PLAT_STOCK
            // [gpu612] SP16_GPU=0: CPU drawing whatever the setting; SP16_GPU=1: the GPU without the AUTO probe (as ON)
            const char* gpuEnv = std::getenv ("SP16_GPU");
            if (gpuEnv != nullptr && std::strcmp (gpuEnv, "1") == 0) mode = 1;
           #endif
            if (sys::inEmulator() && stubFile.existsAsFile())
            {
                gpuStub = stubFile.loadFileAsString().trim();
                if (gpuStub.isEmpty()) gpuStub = "ok";
                wantGpu = true; gpuFb = -1;
                logLine ("gpu: TEST stand-in driver (" + gpuStub + ")");
            }
           #if ! SP16_PLAT_STOCK
            else if (gpuEnv != nullptr && std::strcmp (gpuEnv, "0") == 0) logLine ("gpu: SP16_GPU=0 -> CPU drawing");
           #endif
            else if (mode == 2) logLine ("gpu: GPU GRAPHICS OFF");
            else if (sys::inEmulator() || ! PLAT_DISPLAY_GPU_BACKEND || ! juce::File (PLAT_GPU_DEV).exists())   // [plat]
                logLine (juce::String ("gpu: GPU GRAPHICS ") + MachineSettings::gpuGraphicsName (mode) + " -> normal drawing ("
                         + (sys::inEmulator() ? "emulator" : "no " PLAT_GPU_DEV) + ")");
            else if (mode == 1) { wantGpu = true; logLine ("gpu: GPU GRAPHICS ON (fb" + juce::String (gpuFb) + ")"); }
            else if (gpuprobe::passedBefore (gpuFb, sys::firmwareRelease()))    // [gpu] no test colours on screen
            {
                wantGpu = true;
                logLine ("gpu: GPU GRAPHICS AUTO, probe skipped (passed before for this screen, firmware and build)");
            }
            else
            {
                juce::String line;
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                wantGpu = GpuView::probe (gpuFb, line);
                if (wantGpu) gpuprobe::remember (gpuFb, sys::firmwareRelease()); else gpuprobe::forget();
                logLine ("gpu: GPU GRAPHICS AUTO, probe " + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) + " ms: " + line
                         + (wantGpu ? "" : " -> normal drawing"));
            }
        }
        startlog::mark ("GPU decision");
        // [splash] Ember16 splash on the overlay plane + the pad lamps while the rest loads (Splash.h; unit only, after
        // the GPU probe has finished with fb1; any failure = no splash)
        Splash::get().start (sys::onUnit() && gpuStub.isEmpty(), tf, "build " + juce::String (__DATE__).replace ("  ", " "),
                             feat::package().present ? feat::package().name : juce::String());
        startlog::mark ("splash on");
        const bool panel = panel_open() == 0;
        startlog::mark ("panel");
        const bool audio = audio_open() == 0;
        startlog::mark ("audio");
        blk::outFrames() = audio_period() * audio_periods();                 // [lowlat] as granted (MIDI out / Link timing)
        blk::outPeriod() = audio_period(); blk::outPeriods() = audio_periods();   // [testerfix] LIVE SAMPLING latency
        if (panel) Splash::get().panelReady();                                   // [splash]
        Splash::get().step ("audio and panel", 0.15f);
        logLine (juce::String ("panel ") + (panel ? "ok" : "MISSING") + ", audio " + (audio ? "ok" : "MISSING")
                 + ", font " + (tf != nullptr ? "ok" : "MISSING"));
        ctx.havePanel = panel; ctx.haveAudio = audio;
        if (panel) saver::lampsOut = [] (const saver::Lamps* l) { if (l != nullptr) panel_saver (&l->rgb[0][0], l->keep, l->buttons ? 1 : 0); else panel_saver (nullptr, nullptr, 0); };   // [saver]
        panelprobe::start (panel);                                              // [dsfprobe] sp16_panelprobe on the stick
#ifdef SP16_TEST_SPIN
        std::thread ([]                                                         // [unitfix] test build only: a FIFO thread
        {                                                                       // that never blocks, for threads_watchdog
            juce::Thread::sleep (8000);
            sched_param sp {}; sp.sched_priority = 10;
            const int r = pthread_setschedparam (pthread_self(), SCHED_FIFO, &sp);
            logLine ("TEST spin: SCHED_FIFO 10 " + juce::String (r == 0 ? "set" : "refused") + ", spinning up to 6 s");
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            int pol = SCHED_FIFO;
            while (juce::Time::getMillisecondCounterHiRes() - t0 < 6000.0) { int p2; sched_param s2; pthread_getschedparam (pthread_self(), &p2, &s2); pol = p2; if (pol != SCHED_FIFO) break; }
            logLine ("TEST spin: ended after " + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) + " ms, policy now " + juce::String (pol == SCHED_FIFO ? "SCHED_FIFO" : "SCHED_OTHER"));
        }).detach();
#endif
        home_model_default (&ctx.model);

        formats.registerBasicFormats();
        // [project] stock reopens its last project; we use our own record of it (Project.h pickProject)
        ctx.projects = &projects;
        projects.onProjectChanged = [this] { projectChanged(); };
        projects.onTracksChanged = [this] { ctx.project = projects.get(); if (shell) shell->tracksChanged(); };   // [merge]
        projects.onSceneTempo = [this] (double bpm)                          // [merge] follow the scene's BPM unless
        {                                                                   // an outside tempo source leads
            if (ctx.model.link_sync != 0) return;
            ctx.manualBpm = bpm; ctx.model.bpm = bpm;
            engine.setTempo (bpm);
            logLine ("scene tempo " + juce::String (bpm, 2) + " BPM");
        };
        projects.stopTransport = [this] { if (ctx.setPlaying) ctx.setPlaying (false); else engine.stop(); };
        sidecarWrites() = true;                                              // [integrate] stock's .wav.dat on load (Adjunct.h)
        projects.setOnDemand (MachineSettings::readSampleOnDemand());       // [ondemand] SAMPLE LOADING
        {   // [pcm] MAX SAMPLE LENGTH + the sample storage / budget knobs, before the first project decodes
            const auto ss = MachineSettings::readSampleSettings();
            logLine (ondemand::applySampleSettings (ss.long64, ss.budgetMB, ss.storage, ss.p24));
        }
        Splash::get().step ("opening the project", 0.8f, 2.5);                 // [splash] ~2 s on the unit (log 2026-12-02)
        startlog::mark ("formats, sample settings");
        if (stick != nullptr && ! stick->mounted())                             // [stick612] a project may name samples on it:
        {                                                                       // no drive plugged in = no wait
            stick->waitFor (4000);
            startlog::mark (stick->mounted() ? "USB drive (open)" : "USB drive (none)");
        }
        // [system] no record of ours yet: the project stock was on (its System/data.rsm resume copy), then the newest
        // [powerdown] the state kept at the last power-off first (Resume.h: stock's resume, our own files)
        bool resumed = false;
        juce::File f;
        {
            const resume::Store rs (resume::Store::defaultDir());
            const auto d = rs.decide (prj::lastProject());
            logLine (juce::String ("resume: ") + resume::verdictName (d.verdict) + ": " + d.why);
            if (d.verdict == resume::Verdict::restore)
            {
                const juce::File as = d.rec.original.isNotEmpty() ? juce::File (d.rec.original) : juce::File();
                rs.begin();
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                resumed = projects.loadAtStart (rs.copyFile(), &as);
                rs.end();
                logLine ("resume: " + juce::String (resumed ? "restored " : "copy unreadable, not restored: ")
                         + (as == juce::File() ? juce::String ("(new project)") : as.getFullPathName())
                         + (d.rec.unsaved ? " (unsaved changes kept, SAVE writes the original)" : " (same as the file)")
                         + " in " + juce::String (juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - t0)) + " ms");
                if (resumed) f = rs.copyFile();
                resumedUnsaved = resumed && d.rec.unsaved;
            }
        }
        if (! resumed)
            f = prj::pickProject (prj::lastProject().isNotEmpty() ? prj::lastProject() : sys::stockResumeProject());
        if (! resumed && f.existsAsFile() && ! projects.loadAtStart (f))    // remembered one unreadable: newest playable
        {
            logLine ("project " + f.getFileName() + " unreadable, trying the newest playable one");
            f = prj::pickProject ({});
        }
        if (f.existsAsFile() && (projects.get() != nullptr || projects.loadAtStart (f)))
        {
            auto& project = *projects.get();
            int used = 0;
            for (auto& t : project.tracks) used += t.used ? 1 : 0;
            logLine ("project " + f.getFileName() + ": bpm " + juce::String (project.bpm, 1) + ", " + juce::String (used)
                     + " sample tracks, pattern length " + juce::String (project.pat.length)
                     + ", " + juce::String (project.numScenes) + " scenes, " + juce::String ((int) project.samples.size())
                     + " samples decoded, missing samples " + juce::String (project.missingSamples));
            Splash::get().step (prj::lastProject().isNotEmpty() ? "project " + juce::File (prj::lastProject()).getFileNameWithoutExtension() : juce::String ("new project"), 0.85f, 0.2);   // [splash] (a resume copy: its original name)
            projectChanged();
            threads_mlock_new();                                                 // [unitfix3] lock the project's memory now
        }
        else if (projects.loadBlankAtStart())                              // [bugfix] P1-1: never run without a project
        {
            logLine ("no playable project found: a new blank project (in memory, not saved)");
            Splash::get().step ("new project", 0.85f, 0.2);
            projectChanged();
            threads_mlock_new();
        }
        else logLine ("no playable project found");
        startlog::mark ("project and samples");
        if (audio) startAudioCores();                                  // [multicore] helpers first, then the renderer
        if (audio) audio_set_renderer (&Engine::render, &engine);    // also without a project: OPEN can bring one
        if (audio) audio_set_aux (&Engine::aux, &engine);            // [mixout] PHONES + analog filter loop
        if (audio) audio_set_outs (&Engine::outs, &engine);          // [testerfix] OUT 3-8 (OUTPUT SETTING)
        if (panel) panel_set_vol_cb ([] (void* e, int v) { static_cast<Engine*> (e)->setPotLevel (v); }, &engine);   // [phonesknob] pot 1
        if (panel) panel_set_hp_cb ([] (void* w, int v) { static_cast<dsf::Writer*> (w)->hpTick (v); }, &mixtree::dsfState().writer);   // [potfeel] pot 2, every frame
        if (audio) logLine (juce::String ("audio: phones ") + (audio_phones_ok() ? "ok" : "MISSING") + ", analog filter loop "
                            + (audio_loop_ok() ? "ok" : "off"));

        startlog::mark ("audio engine on");
        settings.load();
        wavelook::setStyle (settings.waveStyle);                                 // [wavelook] WAVEFORM STYLE
        theme_set (settings.theme);                                              // [theme] before the first frame
        skin_set_day (settings.theme == THEME_DAY); wavelook::setLight (settings.theme == THEME_DAY);                              // [ownassets] DAY = our skin's light set
        logLine (juce::String ("theme: ") + theme_name (settings.theme));
        ctx.applyPadSense();                                                  // [pads] curve / threshold / sensitivity / calibration
        logLine ("pads: curve " + juce::String (settings.padCurve) + " threshold " + juce::String (settings.padThreshold)
                 + " sensitivity " + juce::String (settings.padSensitivity) + (settings.padModeOver1s ? " mode select OVER 1sec" : "")
                 + (settings.padCalibFound ? ", calibration " + juce::String (settings.padCalib[0]) + ".." : ", no padcalibration.xml (knee 242)"));
        proDjLink = std::make_unique<LinkListener> (engine, settings.pdjl);
        proDjLink->masterPick.store (settings.masterPlayer);                 // [tidy2]
        // [midi] MIDI out first (its client must exist before the input subscribes to everything else), then MIDI in
        startlog::mark ("settings");
        logLine (midiHub.open() ? "MIDI out: sequencer ok" : "MIDI out: no ALSA sequencer");
        midiHub.loadProject (ctx.project);
        engine.setMidi (&midiHub.link);
        midiHub.fxRoute = &engine.midiFx();                              // [midifx] MIDI FX live notes
        midiHub.lfoTrig = &engine.lfoLiveTriggers();                    // [lfofix] live notes -> LFO TRIGGER
        midiHub.gkRoute = &engine.globalKey();                          // [globalkey] the key stage for live notes
        ctx.midi = &midiHub;
        midiClock = std::make_unique<MidiClockIn> (engine, midiHub);
        logLine (midiClock->open() ? "MIDI in: sequencer ok" : "MIDI in: no ALSA sequencer");
        if (midiClock->ok) midiClock->startThread (juce::Thread::Priority::high);       // [midi] always reading
        sampling.start (ctx.haveAudio);                                     // [sampling] LINE IN + input stage
        ctx.sampling = &sampling;
        ctx.samplingBusy = [this] { return sampling.storageBusy(); };      // [integrate] USB mode / standby guards
        ctx.syncChanged = [this] { applySync(); if (shell) shell->showSyncIcon(); };
        ctx.audioCoresApply = [this] { if (ctx.haveAudio) startAudioCores(); };   // [overflowfix] live (MultiCore.h quiesce)
        ctx.vbanApply = [this] { applyVban(); };                                 // [vban]
        startlog::mark ("MIDI, sampling");
        applyVban();
        ctx.usbAudioApply = [this] { applyUsbAudio(); };                         // [usbaudio]
        applyUsbAudio();
        applySync();
        startlog::mark ("network audio, USB, sync");
        shell = std::make_unique<Shell> (tf, ctx);                                // [faststart] pages, engines, plug-ins: under the splash
        startlog::mark ("pages, engines, plug-ins (LOAD DONE)");
        Splash::get().loadDone();
        Splash::get().finish();                                                   // [splash] pad 16 lit, thread joined
        startlog::mark ("splash end");
        shell->splashEnded();                                                     // [faststart] LCD / lamp brightness of the settings
        bool onGpu = true;
        if (! wantGpu || ! shell->startGpu (gpuFb, gpuStub))                       // [gpu] the GPU path has no X window
        {
            if (wantGpu) gpuprobe::forget();                                       // [gpu] probe again next start
            onGpu = false;
           #if PLAT_DISPLAY_X11
            shell->addToDesktop (0);
            shell->setTopLeftPosition (0, 0);
           #else                                                                   // [ember16-612] no X server (6.12)
            if (! shell->startFb()) logLine ("display: nothing to draw on: running without a screen");
           #endif
        }
        shell->setVisible (true);
        startlog::mark (onGpu ? "GPU set-up" : "screen set-up");
        nettime::Clock::get().startWorker();                                       // [clock] network time, in the background
        // [splash] the GPU on fb1 draws over the splash; the X window (or the GPU on fb0) needs the overlay taken away,
        // once the window has had its first paint
        if (Splash::get().onFb() && ! (onGpu && gpuFb == 1)) juce::Timer::callAfterDelay (300, [] { Splash::get().hide(); });
        projects.markClean();        // [pretest] again now that the sequencer / song hold the project and beforeSave is wired
        if (resumedUnsaved) projects.markUnsaved();                         // [powerdown] a restored copy stays unsaved
       #ifdef SP16_APROF
        // [aprof] PROFILING BUILDS ONLY: SP16_AUTOPLAY=<s> presses PLAY <s> seconds after the start (the loaded project
        // plays without anyone at the unit), SP16_AUTOSTOP=<s> presses STOP that long after it
        if (const char* ap = std::getenv ("SP16_AUTOPLAY"))
        {
            const int s = juce::jlimit (1, 600, std::atoi (ap));
            const char* as = std::getenv ("SP16_AUTOSTOP");
            const int st = as != nullptr ? juce::jlimit (1, 3600, std::atoi (as)) : 0;
            logLine ("aprof: PLAY in " + juce::String (s) + " s" + (st ? ", STOP " + juce::String (st) + " s later" : juce::String()));
            juce::Timer::callAfterDelay (s * 1000, [this, st]
            {
                logLine ("aprof: PLAY");
                if (ctx.setPlaying) ctx.setPlaying (true);
                if (st) juce::Timer::callAfterDelay (st * 1000, [this] { logLine ("aprof: STOP"); if (ctx.setPlaying) ctx.setPlaying (false); });
            });
        }
       #endif
        {   // [bootmenu] no touch calibration at all (a fresh boot-menu data folder): TOUCH PANEL CALIBRATION first
            // [calcheck] ours counts only when it loads (a set that does not line up is ignored and asked for again)
            const juce::File oursFile (PLAT_DATA_DIR "/sp16app_touchcal.xml");
            const bool ours = tcal::Calibration().load (oursFile);
            if (oursFile.existsAsFile() && ! ours) logLine ("touch calibration: ours ignored (the points do not line up)");
            // [pretest] stock's user or factory file, in the stick folder or (boot-menu session) the unit's own
            pretest::unitdata::Source su, sf;
            pretest::unitdata::path ("userTouchCalibration.xml", &su);
            pretest::unitdata::path ("touchcalibration.xml", &sf);
            const bool stock = su != pretest::unitdata::Missing || sf != pretest::unitdata::Missing;
            if (! pretest::unitdata::copySummary().empty()) logLine (pretest::unitdata::copySummary());   // [touchcal]
            logLine (juce::String ("touch calibration: ours ") + (ours ? "yes" : "no") + ", stock user " + pretest::unitdata::sourceName (su)
                     + ", stock factory " + pretest::unitdata::sourceName (sf));
            logLine (juce::String ("touch calibration: using ") + ctx.touchCal.from);   // [touchcal]
            const bool hw = ctx.havePanel && ! sys::inEmulator();
            const bool open = bootmenu::autoCalibration (ours, stock, hw);
            if (! ours && ! stock)
                logLine (juce::String ("touch calibration: none found") + (open ? ", opening TOUCH PANEL CALIBRATION"
                         : hw ? "" : " (no hardware touch here: not opened)"));
            if (open) { TouchCalPage::fromStart() = true; ctx.go (PageId::TouchCalibration); }
        }
        threads_dump ("start");                                              // [pretest] every thread, as the kernel has it
        pretest::diagDisplay();
        Splash::get().coalEnd();                                                  // [coal] pad 16's lamp to the pages, before their first tick
        startlog::mark ("ready for input");
    }

    // [bootmenu] our log on the stick + one line of what the boot menu gave us (only when it started us)
    static void bootMenuStart()
    {
        (void) sessionlog::startMono();                                      // [xrunlog] the session's "up" starts here
        if (! bootmenu::active()) return;
        const auto id = bootmenu::appId();
       #if SP16_PLAT_STOCK
        const auto path = bootmenu::logPath (bootmenu::env ("BOOTMENU_STICK"), id);
       #else
        const auto path = bootmenu::logPath612 (bootmenu::env ("BOOTMENU_STICK"), id);   // [log-612] $HOME/sp16app.log
       #endif
        const bool logged = bootmenu::StickLog::get().start (path, 1u << 20, 3);   // [xrunlog] 3 rotations
        auto e = [] (const char* k) { const char* v = bootmenu::env (k); return juce::String (v != nullptr ? v : "-"); };
        char self[512] = {};
        (void) readlink ("/proc/self/exe", self, sizeof self - 1);
        logLine ("==== boot menu session: stick " + e ("BOOTMENU_STICK") + ", app " + e ("BOOTMENU_APP_ID") + " in "
                 + e ("BOOTMENU_APP_DIR") + ", unit " + e ("BOOTMENU_UNIT") + ", exe " + juce::String (self) + ", cwd "
                 + juce::File::getCurrentWorkingDirectory().getFullPathName() + ", DISPLAY " + e ("DISPLAY") + ", HOME "
                 + e ("HOME") + ", mounts " + (bootmenu::ownMounts() > 0 ? "own namespace" : bootmenu::ownMounts() == 0 ? "shared with the unit" : "unknown")
                 + ", firmware " + sys::firmwareRelease());
        logLine ("boot menu: log " + juce::String (logged ? "also in " + path : "file " + path + " could not be opened"));
        logLine (feat::describe());                                              // [package]
        if (const auto note = bootmenu::stickNote (bootmenu::env ("BOOTMENU_STICK")); ! note.empty())   // [sp16boot]
            logLine (juce::String (note));
        juce::String found;
        for (auto* f : { "Toraiz_SP16.dat", "padcalibration.xml", "touchcalibration.xml", "userTouchCalibration.xml",
                         "sp16app_settings.xml", "sp16app_touchcal.xml" })
            found << " " << f << (juce::File (juce::String (PLAT_DATA_DIR "/") + f).existsAsFile() ? " yes," : " no,");
        logLine ("boot menu: " PLAT_DATA_DIR ":" + found.dropLastCharacters (1) + "; " PLAT_EMMC_DIR " "
                 + (bootmenu::listed ("/proc/mounts", PLAT_EMMC_DIR) ? "mounted" : "NOT mounted"));
    }


    // [project] a project was opened / created / changed track samples: header, tempo, HOME tiles
    bool resumedUnsaved = false;                                            // [powerdown]
    void projectChanged()
    {
        ctx.project = projects.get();
        if (ctx.project != nullptr)
        {
            ctx.manualBpm = ctx.project->bpm;
            ctx.model.bpm = ctx.project->bpm;
            ctx.model.scene = ctx.project->scene + 1;
            ctx.model.pattern = ctx.project->pattern + 1;
            engine.setTempo (ctx.project->bpm);
        }
        if (shell) shell->projectChanged();
        projects.markClean();                                                // [pretest] the quit prompt's "unchanged"
    }

    // Run exactly the sync source chosen in SYNC SOURCE SELECT (at start and whenever the user changes it).
    void applySync()
    {
        const bool wantAbleton = settings.sync == SyncSource::AbletonLink, wantPdjl = settings.sync == SyncSource::ProDjLink;
        if (! wantAbleton && abletonLink != nullptr)
        {
            engine.setAbletonLink (nullptr);
            ctx.ableton = nullptr;
            engine.waitAudioBlock();                                    // the audio thread is done with it
            abletonLink.reset();
            logLine ("Ableton Link: off");
        }
        if (wantAbleton && abletonLink == nullptr)
        {
            try
            {
                abletonLink = std::make_unique<LinkSync> (engine.getTempo());
                abletonLink->setEnabled (true);
                engine.setAbletonLink (abletonLink.get());
                ctx.ableton = abletonLink.get();
                logLine ("Ableton Link: enabled");
            }
            catch (const std::exception& ex) { abletonLink.reset(); logLine (juce::String ("Ableton Link: not available: ") + ex.what()); }
        }
        proDjLink->setMode (settings.pdjl);
        if (wantPdjl && ! proDjLink->isThreadRunning()) proDjLink->startThread();
        if (! wantPdjl && proDjLink->isThreadRunning()) { proDjLink->stopThread (2000); logLine ("Pro DJ Link: off"); }
        const bool wantMidi = settings.sync == SyncSource::DinMidi || settings.sync == SyncSource::UsbMidi;
        midiClock->setFollow (wantMidi, settings.sync == SyncSource::UsbMidi ? "USB" : "DIN");     // [midi]
        midiHub.applyMachine (settings);                                                         // [midi]
        if (wantMidi && ! midiClock->ok) logLine ("MIDI clock in: no MIDI input, running on internal tempo");
        ctx.feed = wantPdjl ? (SyncFeed*) proDjLink.get() : wantMidi ? (SyncFeed*) midiClock.get() : nullptr;
        {   // [djkey] the key follow sends on the DJ network: only when asked for
            const bool wantKey = wantPdjl && settings.keyLink && feat::on (feat::MasterKey) && feat::on (feat::DjKey);   // [switches]
            if (! wantKey && djKey != nullptr) { ctx.djKey = nullptr; djKey.reset(); }
            if (wantKey && djKey == nullptr) { djKey = std::make_unique<DjLinkKeyFinder>(); djKey->masterPick.store (settings.masterPlayer); djKey->startThread(); ctx.djKey = djKey.get(); }
        }
        logLine (juce::String ("sync source: ") + MachineSettings::name (settings.sync)
                 + (wantPdjl ? juce::String (" (") + MachineSettings::name (settings.pdjl) + ")" : juce::String()));
    }

    void shutdown() override
    {
        unitmirror::stopAndJoin();                                          // [ember16-612] the stock-side copy, if still running
        nettime::Clock::get().stop();                                       // [clock] the last known time saved
        // [dsffix] unit 2026-11-30: SIGSEGV in sp16-audio at Engine::render+0x60 right after "quit: back to the boot menu"
        // (no "stopped" line: inside this shutdown) - the audio thread still rendered while shell.reset() destroyed what
        // the engine reads. Unhook the audio callbacks first and let the block in flight finish (bounded ~50 ms).
        if (ctx.haveAudio)
        {
            audio_set_outs (nullptr, nullptr); audio_set_aux (nullptr, nullptr); audio_set_renderer (nullptr, nullptr);
            const long b = audio_blocks();
            for (int i = 0; i < 50 && audio_blocks() < b + 2; ++i) juce::Thread::sleep (1);
        }
        shell.reset();
        ctx.djKey = nullptr; djKey.reset();                                  // [djkey]
        proDjLink.reset();
        engine.setMidi (nullptr);                                         // [midi]
        engine.setInputTap (nullptr);                                     // [sampling]
        engine.setVbanTap (nullptr);                                      // [vban]
        engine.setUsbTap (nullptr);                                       // [usbaudio]
        if (ctx.haveAudio) engine.waitAudioBlock();
        vbanSender.reset();                                               // [vban] after the block in flight
        usbSender.reset();                                                // [usbaudio] (the gadget stays: USB MIDI for the next app)
        midiClock.reset();
        midi_in_close();
        midiHub.close();                                                  // [midi] note-offs out, then the port closes
        engine.setAbletonLink (nullptr);
        if (ctx.havePanel) panel_set_vol_cb (nullptr, nullptr);      // [phonesknob]
        if (ctx.havePanel) panel_set_hp_cb (nullptr, nullptr);       // [potfeel]
        if (ctx.haveAudio) audio_set_outs (nullptr, nullptr);        // [testerfix]
        if (ctx.haveAudio) audio_set_aux (nullptr, nullptr);         // [mixout]
        if (ctx.haveAudio) audio_set_renderer (nullptr, nullptr);
        abletonLink.reset();
        if (ctx.haveAudio) audio_capture_close();                         // [sampling]
        if (ctx.haveAudio) audio_close();
        engine.stopCores();                                               // [multicore] after the audio thread ended
        if (ctx.havePanel) panel_close();
       #if SP16_PLAT_MAINLINE
        mixtree::dsfState().writer.releaseLines();                        // [hwpins] 133 / 134 <- 0 + released, in this log
       #endif
        sessionlog::summary ("quit", ctx.haveAudio, MachineSettings::audioCoresName (ctx.settings.audioCoresChoice()));   // [xrunlog]
        logLine ("stopped");
        std::fflush (stdout); std::fflush (stderr);                       // [grainpower] quit to the boot menu: our
        if (bootmenu::StickLog::get().isRunning())                        // log drained, synced and closed; fd 2 back
            if (! bootmenu::StickLog::get().stop (false)) logLine ("stick log: close timed out");   // to bootmenu.log
        stickmount::theSession() = nullptr; if (own != nullptr) own->stop();
        if (stick != nullptr) stick->stop (true);                         // [stick612] nothing left unwritten on the drive
    }

private:
    // [multicore] audioCores (hand-edited settings XML: 1 / 2 / 3 / AUTO; AUTO = 1 core for now, see below) and audioCoresTune; the helpers' roles audio_help1 / audio_help2 come from threadMap (src/threads.h)
    // [vban] NETWORK AUDIO (UTILITY): the sender follows the setting; the old one lives until the audio thread let go
    std::unique_ptr<vban::Tap> vbanSender;
    // [usbaudio] USB AUDIO OUT (UTILITY, 6.12 only): the gadget follows the setting (MIDI always, + UAC2 2 / 40 ch); a
    // change re-enumerates the device. The stream (writer thread) lives until the audio thread let go of it.
    std::unique_ptr<usbaudio::Tap> usbSender;
    int usbGadgetCh = -1;                                                 // the channel count the gadget was built with
    void applyUsbAudio()
    {
        engine.setUsbTap (nullptr);
        if (usbSender != nullptr) { if (ctx.haveAudio) { engine.waitAudioBlock(); engine.waitAudioBlock(); } usbSender.reset(); }
       #if SP16_PLAT_MAINLINE
        const int mode = ctx.settings.usbAudioMode, ch = usbaudio::channels (mode);
        if (usbaudio::gadget::udcName().isEmpty()) { if (mode != 0) logLine ("usb audio: no USB-B device controller (kernel)"); return; }
        if (ch != usbGadgetCh) { usbaudio::gadget::up (ch); usbGadgetCh = ch; }
        if (ch == 0 || ! ctx.haveAudio) return;
        usbSender = std::make_unique<usbaudio::Tap> (mode);
        engine.setUsbTap (usbSender.get());
        logLine (juce::String ("usb audio out ") + usbaudio::modeName (mode));
       #endif
    }
    void applyVban()
    {
        engine.setVbanTap (nullptr);
        if (vbanSender != nullptr) { if (ctx.haveAudio) { engine.waitAudioBlock(); engine.waitAudioBlock(); } vbanSender.reset(); logLine ("vban: off"); }
        const auto& s = ctx.settings;
        if (s.vbanMode == vban::Off || ! ctx.haveAudio) return;
        if (sys::onUnit()) vbanNetwork();
        vbanSender = std::make_unique<vban::Tap> (s.vbanMode, s.vbanTarget, vban::kPort, s.netFormat == 1 ? vban::Tap::Rtp : vban::Tap::Vban);
        vbanSender->setIdleSeconds (s.vbanIdle ? 20.0 * 60.0 : 0.0);           // [vbanidle]
        vbanSender->setTwice (s.vbanTwice);                                    // [vbantwice]
        engine.setVbanTap (vbanSender.get());
    }
    // the unit boots with a fixed 192.168.1.103 on eth0 (seen 2026-12-06): ask the network's DHCP once (background), so
    // the SP-16 is on the computer's network; the fixed address stays when there is no DHCP
    static void vbanNetwork()
    {
        const auto a = vban::localAddress();
        if (a.isNotEmpty() && a != "192.168.1.103") { logLine ("vban: eth0 " + a); return; }
        if (auto* f = std::fopen ("/tmp/sp16_udhcpc.sh", "w"))
        {
            std::fputs ("#!/bin/sh\n[ \"$1\" = bound -o \"$1\" = renew ] && /sbin/ifconfig $interface $ip netmask ${subnet:-255.255.255.0}\nexit 0\n", f);
            std::fclose (f);
        }
        sys::runShell ("( chmod +x /tmp/sp16_udhcpc.sh; ifconfig eth0 up; udhcpc -i eth0 -s /tmp/sp16_udhcpc.sh -t 6 -T 2 -n -q ) </dev/null >/dev/null 2>&1 &");
        logLine ("vban: eth0 " + (a.isEmpty() ? juce::String ("has no address") : a) + ": asking the network's DHCP");
    }
    void startAudioCores()
    {
        const auto x = feat::settingsXml()   /* [package] */;
        const auto ac = feat::audioCoresOf (x.get());                         // [xrunlog] the one rule: no setting = ALL CORES
        const juce::String want = ac.cores.toUpperCase();
        mc::Config cfg;
        juce::String tune = x != nullptr ? x->getStringAttribute ("audioCoresTune") : juce::String();
       #ifdef SP16_APROF
        if (const char* e = std::getenv ("SP16_MC_TUNE")) tune << "," << e;            // [lazywake] profiling A/B (e.g. hold:3000,sample:4,watch:0)
       #endif
        if (tune.isNotEmpty())
            for (const auto& kv : juce::StringArray::fromTokens (tune, ",", ""))
            {
                const auto k = kv.upToFirstOccurrenceOf (":", false, false).trim();
                const int v = kv.fromFirstOccurrenceOf (":", false, false).getIntValue();
                if (k == "spin") cfg.spinUs = juce::jlimit (0, 1000, v);
                else if (k == "wake") cfg.wakeUs = juce::jlimit (20, 1400, v);
                else if (k == "steal") cfg.stealPct = juce::jlimit (5, 95, v);
                else if (k == "min") cfg.minParUs = juce::jlimit (0, 1000, v);
                else if (k == "force") cfg.force = v != 0;
                else if (k == "keep") cfg.keepPct = juce::jlimit (5, 95, v);                // [overflow]
                else if (k == "hold") cfg.holdMs = juce::jlimit (0, 60000, v);
                else if (k == "sample") cfg.sampleEvery = juce::jlimit (1, 256, v);           // [lazywake]
                else if (k == "watch") cfg.watchPct = juce::jlimit (0, 100, v);
            }
        // [overflow] audioCoresMode: OVERFLOW (BACKUP: the audio thread keeps what fits in keep %, helpers are backup)
        // or "balance" (ALL CORES: the even split; [xrunlog] the 2.0 default)
        cfg.overflow = ! ac.balance;                                          // [xrunlog] (was: no file = OVERFLOW on AUTO = 1 core)
        // [lowlat] a block below 64 frames: BACKUP runs as ALL CORES. The audio thread's non-track work (~230 us a block on
        // the unit: loop / PHONES I/O, prep, sequencer, master) hardly shrinks with the block, so "keep what fits, helpers
        // only for the rest" left too little room. Unit 2026-12-18, a heavy song at 32 x 2, 5 min each: BACKUP keep 55
        // = 184 blocks over the period + xruns, keep 35 = 90 blocks, ALL CORES = 2 blocks, 0 xruns, avg 280 us (39 %).
        if (cfg.overflow && audio_period() < 64)
        {
            cfg.overflow = false;
            logLine ("audio: multicore: period " + juce::String (audio_period()) + ": BACKUP runs as ALL CORES (small blocks)");
        }
        int online = 0;
        for (unsigned m = threads_online(); m != 0; m &= m - 1) ++online;
        // AUTO = 1 core until the unit A/B passes (first unit run: panel / lamp threads starved by a FIFO thread on
        // cores 2-3; the FIFO 79 helpers run there next to the SCHED_OTHER panel / MIDI threads). Multi-core only when
        // the setting asks for 2 / 3. After the A/B, AUTO's rule becomes: juce::jlimit (1, 3, online - 1)
        int asked = want == "1" || want == "2" || want == "3" ? want.getIntValue() : 1;
#ifdef SP16_TEST_MC
        // TEST BUILD ONLY (EXTRA_DEFS=-DSP16_TEST_MC=1, the emulator has one core): 3 cores forced onto shared cores,
        // every piece handed out round-robin - the helper path runs in every block
        { static bool once = false; if (! once) { once = true; mcSelfTest(); } }
        asked = 3; cfg.force = true; cfg.minParUs = 0; cfg.spread = true;
#endif
        char why[160] = "";
        const int got = engine.startCores (asked, cfg, why, (int) sizeof why);
        const auto& pl = engine.corePool();
        juce::String line = "audio: multicore: setting " + want + " -> " + juce::String (got) + (got == 1 ? " core" : " cores")
                          + " (asked " + juce::String (asked) + ", " + juce::String (online) + " online)";
        if (got > 1)
        {
            line << (cfg.overflow ? ", mode OVERFLOW keep " + juce::String (cfg.keepPct) + " %, hold " + juce::String (cfg.holdMs) + " ms (helpers only for what does not fit, never spin)" : juce::String (", mode BALANCE"))
                 << ", lazy wake: costs timed 1 block in " << cfg.sampleEvery << ", overrun watch from " << cfg.watchPct << " % of keep";   // [lazywake]
            for (int w = 1; w < got; ++w)
            {
                char cores[32]; threads_format_cores (pl.helperMask (w), cores, (int) sizeof cores);
                line << ", helper " << w << " = audio_help" << pl.helperRole (w) << " cores " << cores << " FZ " << pl.helperFtz (w);
            }
            line << "; spin " << (cfg.overflow ? 0 : cfg.spinUs) << " us then futex, steal after " << cfg.wakeUs << " us asleep or " << cfg.stealPct
                 << " % of the block, inline below " << cfg.minParUs << " us" << (cfg.force ? ", FORCED (shared cores allowed)" : "")
                 << "; clock_gettime " << juce::String (pl.clockNs(), 0) << " ns, spin step " << juce::String (pl.spinCalNsPerIter(), 1) << " ns";
        }
        if (why[0]) line << " - " << why;
        logLine (line);
    }
#ifdef SP16_TEST_MC
    // TEST BUILD: an offline bit compare on this CPU (FZ, compiler, threads): two Engines on the loaded project with
    // REVERB / TAPE ECHO inserts on every track, pads hit every 150 blocks; 1 core vs 3 (forced, every piece handed
    // out), rendered here with the audio thread's FZ set as it is there. One log line.
    void mcSelfTest()
    {
        auto* p = projects.get();
        if (p == nullptr) { logLine ("TEST multicore self-test: no project"); return; }
#if defined(__arm__)
        unsigned saved; __asm__ volatile ("vmrs %0, fpscr" : "=r" (saved));
#endif
        mc::setFtz();
        auto a = std::make_unique<Engine>(), b = std::make_unique<Engine>();
        for (Engine* e : { a.get(), b.get() })
        {
            e->setProject (p);
            const char* names[2] = { "Reverb", "TapeEcho" };
            for (int t = 0; t < 16; ++t)
                for (int sl = 0; sl < 2; ++sl)
                    if (const fx::TypeInfo* ty = fx::find (names[sl]))
                    {
                        int32_t v[fx::kMaxParams] {};
                        for (int k = 0; k < ty->numParams; ++k) v[k] = ty->params[k].defaultValue;
                        e->fxHost().load (t, sl, ty, v, false);
                    }
            e->fxHost().collect();
        }
        mc::Config cfg; cfg.force = true; cfg.minParUs = 0; cfg.spread = true;
        const int cores = b->startCores (3, cfg);
        float L1[64], R1[64], L2[64], R2[64];
        long diff = 0, first = -1; double energy = 0.0; float mx = 0.0f;
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        const int blocks = 2000;
        for (int blk = 0; blk < blocks; ++blk)
        {
            if (blk % 150 == 0) for (int t = 0; t < 16; ++t) { a->triggerPad (t, 0.9f); b->triggerPad (t, 0.9f); }
            Engine::render (a.get(), L1, R1, 64);
            Engine::render (b.get(), L2, R2, 64);
            for (int i = 0; i < 64; ++i)
            {
                energy += (double) L1[i] * L1[i];
                if (std::memcmp (&L1[i], &L2[i], 4) != 0 || std::memcmp (&R1[i], &R2[i], 4) != 0)
                { ++diff; if (first < 0) first = blk * 64 + i; mx = std::max (mx, std::max (std::abs (L1[i] - L2[i]), std::abs (R1[i] - R2[i]))); }
            }
        }
        const long steals = b->corePool().stealCount();
        b->stopCores();
        logLine ("TEST multicore self-test: " + juce::String (blocks) + " blocks, 1 core vs " + juce::String (cores) + " cores: "
                 + (diff == 0 ? juce::String ("BIT-IDENTICAL") : juce::String (diff) + " samples DIFFER (first " + juce::String (first) + ", max " + juce::String (mx) + ")")
                 + ", energy " + juce::String (energy, 2) + ", steals " + juce::String (steals) + ", FZ " + juce::String (mc::ftzOn())
                 + ", " + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) + " ms");
#if defined(__arm__)
        __asm__ volatile ("vmsr fpscr, %0" : : "r" (saved));
#endif
    }
#endif
    MachineSettings settings;
    juce::AudioFormatManager formats;
    Engine engine;
    ProjectService projects { engine, formats };                    // [project] owns the loaded project
    MidiHub midiHub;                                                      // [midi]
    SamplingService sampling { engine };                                  // [sampling]
    AppContext ctx { engine, nullptr, settings };
    std::unique_ptr<LinkListener> proDjLink;
    std::unique_ptr<DjLinkKeyFinder> djKey;                              // [djkey]
    std::unique_ptr<MidiClockIn> midiClock;
    std::unique_ptr<LinkSync> abletonLink;
    std::unique_ptr<Shell> shell;
    std::unique_ptr<stickmount::SessionStick> own;                              // [stickback]
    std::unique_ptr<stickmount::Watcher> stick;                                // [stick612] Linux 6.12 only
    bool wantGpu = false;                                                 // [gpu]
    juce::String gpuStub;
    int gpuFb = 1;
};

// [gpu] our own main (START_JUCE_APPLICATION's, plus): `<exe> --gpu-probe N` = the GPU GRAPHICS AUTO probe, run by
// GpuView::probe in a fresh process (fork + exec): no JUCE, no audio, one line on stdout, exit code 0 = usable
JUCE_CREATE_APPLICATION_DEFINE (Sp16App)
int main (int argc, char* argv[])
{
    if (argc >= 3 && std::strcmp (argv[1], "--gpu-probe") == 0)
    {
        char line[1024];
        const int rc = gpufb_probe (std::atoi (argv[2]), line, (int) sizeof line);
        std::printf ("%s\n", line);
        std::fflush (stdout);
        return rc;
    }
    if (argc >= 3 && std::strcmp (argv[1], "--clap-probe") == 0) return plug::probeChild (argv[2]);   // [plugintrack] PluginRack scan
    if (argc >= 5 && std::strcmp (argv[1], "--key-learn") == 0) return keylearn::learnChild (argv[2], argv[3], argv[4]);   // [keylearn] KeyEar
    plat_storage_prepare();                       // [ember16-612] 6.12: /root/data -> $HOME etc. (stock: nothing), before any path use
    juce::JUCEApplicationBase::createInstance = &juce_CreateApplication;
    const int rc = juce::JUCEApplicationBase::main (argc, (const char**) argv);
    plat_storage_finish();                        // [emmc612] 6.12, stick session: the internal drive written out and closed
    return rc;
}
